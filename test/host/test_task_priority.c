/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <limits.h>
#include <stdint.h>
#include <string.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"

enum { LEVEL_A = 3, LEVEL_B = 6, LEVEL_C = 9 };

static T_MSG s_msg;
static unsigned char s_bytes[8];
static unsigned char s_ring[12];

static void assert_priorities(ID tskid, PRI tskpri, PRI tskbpri) {
  T_RTSK packet = host_refer(tskid);
  TEST_ASSERT_EQUAL_INT(tskpri, packet.tskpri);
  TEST_ASSERT_EQUAL_INT(tskbpri, packet.tskbpri);
}

static void
test_tk_chg_pri_refuses_in_order_id_then_priority_then_existence(void) {
  ID existing = host_make_task(LEVEL_B);
  host_set_current(existing);
  ID missing = existing == CFN_MAX_TSKID ? existing - 1 : existing + 1;

  enum { LITERAL, EXISTING, MISSING };
  static const struct {
    const char *name;
    int which;
    ID id; // Used by LITERAL
    PRI tskpri;
    ER expected;
  } rows[] = {
      {"a negative ID", LITERAL, -1, LEVEL_A, E_ID},
      {"the smallest ID", LITERAL, INT_MIN, LEVEL_A, E_ID},
      {"an ID past the table", LITERAL, CFN_MAX_TSKID + 1, LEVEL_A, E_ID},
      {"a bad ID with a bad priority", LITERAL, CFN_MAX_TSKID + 1, -1, E_ID},
      {"a negative priority", EXISTING, 0, -1, E_PAR},
      {"the smallest priority", EXISTING, 0, INT_MIN, E_PAR},
      {"a priority past the lowest", EXISTING, 0, CFN_MAX_PRI + 1, E_PAR},
      {"the largest priority", EXISTING, 0, INT_MAX, E_PAR},
      {"a bad priority for a missing task", MISSING, 0, CFN_MAX_PRI + 1, E_PAR},
      {"a task that does not exist", MISSING, 0, LEVEL_A, E_NOEXS},
      {"TPRI_INI for a task that does not exist", MISSING, 0, TPRI_INI,
       E_NOEXS},
  };
  host_snapshot_t before;
  host_take_snapshot(&before);
  // Each refusal is made with interrupts on and with a task's interrupts off,
  // and leaves them as the caller had them.
  for (UINT i = 0; i < 2 * HOST_COUNT(rows); ++i) {
    const BOOL interrupts_off = i >= HOST_COUNT(rows);
    const UINT row = i % HOST_COUNT(rows);
    ID id = rows[row].id;
    if (rows[row].which == EXISTING) {
      id = existing;
    } else if (rows[row].which == MISSING) {
      id = missing;
    }
    host_context_t entered = host_enter(FALSE, interrupts_off);
    const ER result = tk_chg_pri(id, rows[row].tskpri);
    TEST_ASSERT_EQUAL_MESSAGE(interrupts_off, !host_interrupts_enabled(),
                              rows[row].name);
    host_leave(entered);
    TEST_ASSERT_EQUAL_MESSAGE(rows[row].expected, result, rows[row].name);
  }
  host_assert_unchanged(&before, "a refused tk_chg_pri changes nothing");
  host_check_kernel_state();
}

static void test_tk_chg_pri_accepts_tsk_self_only_from_a_task(void) {
  TEST_ASSERT_EQUAL(E_ID, tk_chg_pri(TSK_SELF, LEVEL_A));

  ID other = host_make_task(LEVEL_A);
  ID self = host_make_task(LEVEL_B);
  host_set_current(self);
  host_context_t entered = host_enter(TRUE, FALSE);
  TEST_ASSERT_EQUAL(E_ID, tk_chg_pri(TSK_SELF, LEVEL_A));
  host_leave(entered);
  assert_priorities(self, LEVEL_B, LEVEL_B);

  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(TSK_SELF, LEVEL_C));
  assert_priorities(self, LEVEL_C, LEVEL_C);
  assert_priorities(other, LEVEL_A, LEVEL_A);
  host_check_kernel_state();
}

static void test_tk_chg_pri_moves_a_ready_task_behind_its_new_peers(void) {
  ID peer_one = host_make_task(LEVEL_A);
  ID peer_two = host_make_task(LEVEL_A);
  ID mover = host_make_task(LEVEL_B);
  host_set_current(peer_one);

  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(mover, LEVEL_A));
  assert_priorities(mover, LEVEL_A, LEVEL_A);
  TEST_ASSERT_TRUE(tkmc_list_empty(&tkmc_ready_queue[LEVEL_B - 1]));
  TEST_ASSERT_EQUAL_PTR(host_tcb(peer_one), host_first_ready(LEVEL_A));
  TEST_ASSERT_EQUAL_PTR(host_tcb(mover), host_last_ready(LEVEL_A));
  TEST_ASSERT_EQUAL_PTR(
      host_tcb(peer_two),
      tkmc_list_entry(host_tcb(peer_one)->head.next, TCB, head));
  host_check_kernel_state();
}

// A suspended task is on no ready queue, so a new priority only changes what it
// is: the task joins the queue of that priority when it resumes.
static void
test_tk_chg_pri_on_suspended_task_takes_effect_when_it_resumes(void) {
  ID caller = host_make_task(LEVEL_B);
  ID target = host_make_task(LEVEL_C);
  host_set_current(caller);
  TEST_ASSERT_EQUAL(E_OK, tk_sus_tsk(target));
  const UINT requests = host_write_count(HOST_MSIP);

  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(target, LEVEL_A));
  assert_priorities(target, LEVEL_A, LEVEL_A);
  TEST_ASSERT_EQUAL_UINT(TTS_SUS, host_refer(target).tskstat);
  TEST_ASSERT_TRUE(tkmc_list_empty(&tkmc_ready_queue[LEVEL_A - 1]));
  TEST_ASSERT_TRUE(tkmc_list_empty(&tkmc_ready_queue[LEVEL_C - 1]));
  TEST_ASSERT_EQUAL_UINT(requests, host_write_count(HOST_MSIP));
  host_check_kernel_state();

  TEST_ASSERT_EQUAL(E_OK, tk_rsm_tsk(target));
  TEST_ASSERT_EQUAL_PTR(host_tcb(target), host_first_ready(LEVEL_A));
  TEST_ASSERT_TRUE(tkmc_list_empty(&tkmc_ready_queue[LEVEL_C - 1]));
  TEST_ASSERT_EQUAL_PTR(host_tcb(target), next);
  TEST_ASSERT_EQUAL_UINT(requests + 1, host_write_count(HOST_MSIP));
  host_check_kernel_state();
}

static void
test_tk_chg_pri_raising_a_ready_task_above_the_running_one_switches(void) {
  ID running = host_make_task(LEVEL_B);
  ID ready = host_make_task(LEVEL_C);
  host_set_current(running);
  host_arm_wait();
  const UINT requests = host_write_count(HOST_MSIP);
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(ready, LEVEL_A));
  TEST_ASSERT_EQUAL_PTR(host_tcb(ready), next);
  TEST_ASSERT_EQUAL_UINT(requests + 1, host_write_count(HOST_MSIP));
  host_disarm_wait();
  host_check_kernel_state();
}

static void
test_tk_chg_pri_lowering_the_running_task_below_a_ready_one_switches(void) {
  ID running = host_make_task(LEVEL_A);
  ID ready = host_make_task(LEVEL_B);
  host_set_current(running);
  host_arm_wait();
  const UINT requests = host_write_count(HOST_MSIP);
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(running, LEVEL_C));
  TEST_ASSERT_EQUAL_PTR(host_tcb(ready), next);
  TEST_ASSERT_EQUAL_UINT(requests + 1, host_write_count(HOST_MSIP));
  host_disarm_wait();
  host_check_kernel_state();
}

// The call that gives up the processor: the task's own priority, to the end of
// its level.
static void test_tk_chg_pri_to_the_same_priority_yields_to_peers(void) {
  ID running = host_make_task(LEVEL_B);
  ID peer = host_make_task(LEVEL_B);
  host_set_current(running);
  host_arm_wait();
  const UINT requests = host_write_count(HOST_MSIP);
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(TSK_SELF, LEVEL_B));
  TEST_ASSERT_EQUAL_PTR(host_tcb(peer), next);
  TEST_ASSERT_EQUAL_UINT(requests + 1, host_write_count(HOST_MSIP));
  host_disarm_wait();
  host_check_kernel_state();
}

static void test_tk_chg_pri_without_peers_does_not_switch(void) {
  ID running = host_make_task(LEVEL_B);
  host_make_task(LEVEL_C);
  host_set_current(running);
  host_arm_wait();
  const UINT requests = host_write_count(HOST_MSIP);
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(TSK_SELF, LEVEL_B));
  TEST_ASSERT_EQUAL_UINT(requests, host_write_count(HOST_MSIP));
  host_disarm_wait();
  host_check_kernel_state();
}

// The specification does not let the task-independent portion call it. The
// checks of the arguments come first, as for the other calls it refuses there,
// and a refusal changes nothing.
static void test_tk_chg_pri_from_a_handler_checks_arguments_then_refuses(void) {
  ID running = host_make_task(LEVEL_B);
  ID ready = host_make_task(LEVEL_C);
  host_set_current(running);
  ID missing = ready == CFN_MAX_TSKID ? ready - 1 : ready + 1;
  TEST_ASSERT_EQUAL_UINT(TTS_NOEXS, host_tcb(missing)->tskstat);

  enum { LITERAL, READY, RUNNING, MISSING };
  static const struct {
    const char *name;
    int which;
    ID id; // Used by LITERAL
    PRI tskpri;
    ER expected;
  } rows[] = {
      {"an ID past the table", LITERAL, CFN_MAX_TSKID + 1, LEVEL_A, E_ID},
      {"TSK_SELF", LITERAL, TSK_SELF, LEVEL_A, E_ID},
      {"a priority past the lowest", READY, 0, CFN_MAX_PRI + 1, E_PAR},
      {"a task and a priority that are valid", READY, 0, LEVEL_A, E_CTX},
      {"TPRI_INI", READY, 0, TPRI_INI, E_CTX},
      {"the interrupted task", RUNNING, 0, LEVEL_A, E_CTX},
      {"a task that does not exist", MISSING, 0, LEVEL_A, E_CTX},
  };
  host_snapshot_t before;
  host_take_snapshot(&before);
  host_context_t entered = host_enter(TRUE, FALSE);
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    ID id = rows[i].id;
    if (rows[i].which == READY) {
      id = ready;
    } else if (rows[i].which == RUNNING) {
      id = running;
    } else if (rows[i].which == MISSING) {
      id = missing;
    }
    TEST_ASSERT_EQUAL_MESSAGE(rows[i].expected, tk_chg_pri(id, rows[i].tskpri),
                              rows[i].name);
  }
  host_leave(entered);
  host_assert_unchanged(&before, "a refused tk_chg_pri changes nothing");
  host_check_kernel_state();
}

// A change made while the task is dormant stays until the task ends, so the
// next start uses it.
static void test_tk_chg_pri_on_a_dormant_task_is_used_by_the_next_start(void) {
  ID id = host_create_dormant_task(LEVEL_B, NULL);
  host_run_idle_task();
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(id, LEVEL_A));
  assert_priorities(id, LEVEL_A, LEVEL_A);
  TEST_ASSERT_EQUAL_UINT(TTS_DMT, host_refer(id).tskstat);

  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(id, 0));
  assert_priorities(id, LEVEL_A, LEVEL_A);
  TEST_ASSERT_EQUAL_PTR(host_tcb(id), host_first_ready(LEVEL_A));
  host_check_kernel_state();
}

// TPRI_INI goes back to the priority of tk_cre_tsk.
static void test_tk_chg_pri_with_tpri_ini_restores_the_creation_priority(void) {
  ID id = host_make_task(LEVEL_B);
  host_make_task(LEVEL_C);
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(id, LEVEL_A));
  assert_priorities(id, LEVEL_A, LEVEL_A);
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(id, TPRI_INI));
  assert_priorities(id, LEVEL_B, LEVEL_B);
  host_check_kernel_state();
}

// A task of the priority, waiting for what the callback waits for.
static ID wait_as(PRI tskpri, void (*wait)(ID), ID object) {
  ID id = host_make_task(tskpri);
  host_set_current(id);
  wait(object);
  return id;
}

static void wait_for_one_unit(ID semid) {
  HOST_EXPECT_WAIT(tk_wai_sem(semid, 1, TMO_FEVR));
}

static void wait_for_three_units(ID semid) {
  HOST_EXPECT_WAIT(tk_wai_sem(semid, 3, TMO_FEVR));
}

static void wait_for_a_message(ID mbxid) {
  T_MSG *received;
  HOST_EXPECT_WAIT(tk_rcv_mbx(mbxid, &received, TMO_FEVR));
}

static void wait_for_the_flag(ID flgid) {
  UINT ptn;
  HOST_EXPECT_WAIT(tk_wai_flg(flgid, 1, TWF_ANDW | TWF_CLR, &ptn, TMO_FEVR));
}

static void wait_to_send_one_byte(ID mbfid) {
  HOST_EXPECT_WAIT(tk_snd_mbf(mbfid, s_bytes, 1, TMO_FEVR));
}

static void wait_to_send_four_bytes(ID mbfid) {
  HOST_EXPECT_WAIT(tk_snd_mbf(mbfid, s_bytes, 4, TMO_FEVR));
}

static ID create_semaphore(ATR sematr, INT isemcnt) {
  ID semid = tk_cre_sem(&(T_CSEM){
      .exinf = NULL, .sematr = sematr, .isemcnt = isemcnt, .maxsem = 4});
  TEST_ASSERT_GREATER_THAN(0, semid);
  return semid;
}

static BOOL is_ready(ID tskid) { return host_tcb(tskid)->tskstat == TTS_RDY; }

// The semaphore wakes the waiter at the head: a change of priority has to
// change who that is, and a task moved to a level behind the tasks already
// there.
static void test_tk_chg_pri_reorders_a_priority_ordered_semaphore_queue(void) {
  static const struct {
    const char *name;
    PRI first_pri, second_pri; // The waiters, in the order they began to wait
    BOOL change_first;         // Which of them is changed
    PRI new_pri;               // What it is changed to
    BOOL second_wakes;         // Whether the second then wakes first
  } rows[] = {
      {"second raised above the first", LEVEL_B, LEVEL_C, FALSE, LEVEL_A, TRUE},
      {"second raised to the level of the first, so it stays behind", LEVEL_B,
       LEVEL_C, FALSE, LEVEL_B, FALSE},
      {"first lowered below the second", LEVEL_A, LEVEL_B, TRUE, LEVEL_C, TRUE},
      {"first lowered to the level of the second, so it goes behind", LEVEL_A,
       LEVEL_B, TRUE, LEVEL_B, TRUE},
      {"first set to its own level, so it goes behind the second", LEVEL_B,
       LEVEL_B, TRUE, LEVEL_B, TRUE},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    host_reset();
    ID semid = create_semaphore(TA_TPRI, 0);
    ID first = wait_as(rows[i].first_pri, wait_for_one_unit, semid);
    ID second = wait_as(rows[i].second_pri, wait_for_one_unit, semid);
    host_set_current(host_make_task(CFN_MAX_PRI));

    TEST_ASSERT_EQUAL_MESSAGE(
        E_OK,
        tk_chg_pri(rows[i].change_first ? first : second, rows[i].new_pri),
        rows[i].name);
    host_check_kernel_state();
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_sig_sem(semid, 1), rows[i].name);
    TEST_ASSERT_EQUAL_MESSAGE(rows[i].second_wakes, is_ready(second),
                              rows[i].name);
    TEST_ASSERT_EQUAL_MESSAGE(!rows[i].second_wakes, is_ready(first),
                              rows[i].name);
  }
}

// A waiter that is also suspended keeps its place in a queue of priority order,
// and moves with its priority. The signal serves the one that now heads the
// queue, and that one leaves the wait suspended, not ready.
static void
test_tk_chg_pri_reorders_semaphore_queue_with_waiting_suspended_task(void) {
  const ID semid = create_semaphore(TA_TPRI, 0);
  const ID first = wait_as(LEVEL_B, wait_for_one_unit, semid);
  const ID second = wait_as(LEVEL_C, wait_for_one_unit, semid);
  host_set_current(host_make_task(CFN_MAX_PRI));
  TEST_ASSERT_EQUAL(E_OK, tk_sus_tsk(second));
  TEST_ASSERT_EQUAL_UINT(TTS_WAS, host_refer(second).tskstat);

  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(second, LEVEL_A));
  host_check_kernel_state();
  TEST_ASSERT_EQUAL(E_OK, tk_sig_sem(semid, 1));
  TEST_ASSERT_EQUAL_UINT(TTS_SUS, host_refer(second).tskstat);
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_refer(first).tskstat);
  host_check_kernel_state();
}

static void test_tk_chg_pri_leaves_a_fifo_semaphore_queue_alone(void) {
  ID semid = create_semaphore(TA_TFIFO, 0);
  ID first = wait_as(LEVEL_B, wait_for_one_unit, semid);
  ID second = wait_as(LEVEL_C, wait_for_one_unit, semid);
  host_set_current(host_make_task(CFN_MAX_PRI));

  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(second, LEVEL_A));
  TEST_ASSERT_EQUAL(E_OK, tk_sig_sem(semid, 1));
  TEST_ASSERT_TRUE(is_ready(first));
  TEST_ASSERT_FALSE(is_ready(second));
  host_check_kernel_state();
}

// Under TA_FIRST a waiter that does not fit holds back those behind it. Putting
// one that fits in front of it serves it at once.
static void
test_tk_chg_pri_serves_a_semaphore_waiter_that_now_comes_first(void) {
  ID semid = create_semaphore(TA_TPRI | TA_FIRST, 1);
  ID big = wait_as(LEVEL_B, wait_for_three_units, semid);
  ID small = wait_as(LEVEL_C, wait_for_one_unit, semid);
  host_set_current(host_make_task(CFN_MAX_PRI));
  TEST_ASSERT_FALSE(is_ready(big));
  TEST_ASSERT_FALSE(is_ready(small));
  host_tcb(small)->wupcause = E_SYS;

  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(small, LEVEL_A));
  TEST_ASSERT_TRUE(is_ready(small));
  TEST_ASSERT_FALSE(is_ready(big));
  TEST_ASSERT_EQUAL(E_OK, host_tcb(small)->wupcause);
  TEST_ASSERT_EQUAL_PTR(host_tcb(small), next);
  host_check_kernel_state();
}

// The head that holds the others back can also be the task that changes.
static void
test_tk_chg_pri_serves_a_semaphore_waiter_when_the_blocking_head_gives_way(
    void) {
  ID semid = create_semaphore(TA_TPRI | TA_FIRST, 1);
  ID big = wait_as(LEVEL_A, wait_for_three_units, semid);
  ID small = wait_as(LEVEL_B, wait_for_one_unit, semid);
  host_set_current(host_make_task(CFN_MAX_PRI));
  TEST_ASSERT_FALSE(is_ready(small));
  host_tcb(small)->wupcause = E_SYS;

  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(big, LEVEL_C));
  TEST_ASSERT_TRUE(is_ready(small));
  TEST_ASSERT_FALSE(is_ready(big));
  TEST_ASSERT_EQUAL(E_OK, host_tcb(small)->wupcause);
  host_check_kernel_state();
}

static void test_tk_chg_pri_reorders_a_priority_ordered_mailbox_queue(void) {
  ID mbxid = tk_cre_mbx(&(T_CMBX){.exinf = NULL, .mbxatr = TA_TPRI});
  TEST_ASSERT_GREATER_THAN(0, mbxid);
  ID first = wait_as(LEVEL_B, wait_for_a_message, mbxid);
  ID second = wait_as(LEVEL_C, wait_for_a_message, mbxid);
  host_set_current(host_make_task(CFN_MAX_PRI));

  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(second, LEVEL_A));
  host_check_kernel_state();
  TEST_ASSERT_EQUAL(E_OK, tk_snd_mbx(mbxid, &s_msg));
  TEST_ASSERT_TRUE(is_ready(second));
  TEST_ASSERT_FALSE(is_ready(first));
  host_check_kernel_state();
}

static void
test_tk_chg_pri_lowering_the_first_mailbox_waiter_passes_it_on(void) {
  ID mbxid = tk_cre_mbx(&(T_CMBX){.exinf = NULL, .mbxatr = TA_TPRI});
  TEST_ASSERT_GREATER_THAN(0, mbxid);
  ID first = wait_as(LEVEL_A, wait_for_a_message, mbxid);
  ID second = wait_as(LEVEL_B, wait_for_a_message, mbxid);
  host_set_current(host_make_task(CFN_MAX_PRI));

  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(first, LEVEL_C));
  host_check_kernel_state();
  TEST_ASSERT_EQUAL(E_OK, tk_snd_mbx(mbxid, &s_msg));
  TEST_ASSERT_TRUE(is_ready(second));
  TEST_ASSERT_FALSE(is_ready(first));
  host_check_kernel_state();
}

// With TWF_CLR the first waiter to wake clears the pattern, so the others stay
// asleep: the flag shows who the kernel thinks is first.
static void test_tk_chg_pri_reorders_a_priority_ordered_flag_queue(void) {
  ID flgid = tk_cre_flg(
      &(T_CFLG){.exinf = NULL, .flgatr = TA_TPRI | TA_WMUL, .iflgptn = 0});
  TEST_ASSERT_GREATER_THAN(0, flgid);
  ID first = wait_as(LEVEL_B, wait_for_the_flag, flgid);
  ID second = wait_as(LEVEL_C, wait_for_the_flag, flgid);
  host_set_current(host_make_task(CFN_MAX_PRI));

  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(second, LEVEL_A));
  host_check_kernel_state();
  TEST_ASSERT_EQUAL(E_OK, tk_set_flg(flgid, 1));
  TEST_ASSERT_TRUE(is_ready(second));
  TEST_ASSERT_FALSE(is_ready(first));
  host_check_kernel_state();
}

static ID create_small_ring(void) {
  ID mbfid = tk_cre_mbf(&(T_CMBF){.exinf = NULL,
                                  .mbfatr = TA_TPRI | TA_USERBUF,
                                  .bufsz = sizeof(s_ring),
                                  .maxmsz = 4,
                                  .bufptr = s_ring});
  TEST_ASSERT_GREATER_THAN(0, mbfid);
  return mbfid;
}

// A ring of 12 bytes holds a message of 1 byte (5 bytes used). Then a message
// of 4 bytes (8 bytes) does not fit, one of 1 byte (5 bytes) does. The sender
// of the larger one is at the head and holds the other back; raising the other
// sends its message at once.
static void
test_tk_chg_pri_sends_the_message_of_a_sender_that_now_comes_first(void) {
  ID mbfid = create_small_ring();
  host_set_current(host_make_task(LEVEL_A));
  TEST_ASSERT_EQUAL(E_OK, tk_snd_mbf(mbfid, s_bytes, 1, TMO_POL));
  ID big = wait_as(LEVEL_B, wait_to_send_four_bytes, mbfid);
  ID small = wait_as(LEVEL_C, wait_to_send_one_byte, mbfid);
  host_set_current(host_make_task(CFN_MAX_PRI));
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(big)->tskstat);
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(small)->tskstat);

  T_RMBF state;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_mbf(mbfid, &state));
  TEST_ASSERT_EQUAL_INT(big, state.stsk);
  const SZ free_before = state.frbufsz;

  host_tcb(small)->wupcause = E_SYS;
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(small, LEVEL_A));
  TEST_ASSERT_EQUAL(E_OK, tk_ref_mbf(mbfid, &state));
  TEST_ASSERT_EQUAL_INT(big, state.stsk);
  TEST_ASSERT_EQUAL_UINT(free_before - 5, state.frbufsz);
  TEST_ASSERT_TRUE(is_ready(small));
  TEST_ASSERT_EQUAL(E_OK, host_tcb(small)->wupcause);
  TEST_ASSERT_FALSE(is_ready(big));
  host_check_kernel_state();
}

// A sender that comes first but whose message does not fit sends nothing, and
// the ones behind it stay where they are.
static void
test_tk_chg_pri_sends_nothing_when_the_new_first_sender_does_not_fit(void) {
  ID mbfid = create_small_ring();
  host_set_current(host_make_task(LEVEL_A));
  TEST_ASSERT_EQUAL(E_OK, tk_snd_mbf(mbfid, s_bytes, 1, TMO_POL));
  ID first_big = wait_as(LEVEL_B, wait_to_send_four_bytes, mbfid);
  ID second_big = wait_as(LEVEL_C, wait_to_send_four_bytes, mbfid);
  host_set_current(host_make_task(CFN_MAX_PRI));

  T_RMBF before;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_mbf(mbfid, &before));
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(second_big, LEVEL_A));
  T_RMBF after;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_mbf(mbfid, &after));
  TEST_ASSERT_EQUAL_INT(second_big, after.stsk);
  TEST_ASSERT_EQUAL_UINT(before.frbufsz, after.frbufsz);
  TEST_ASSERT_FALSE(is_ready(first_big));
  TEST_ASSERT_FALSE(is_ready(second_big));
  host_check_kernel_state();
}

// The head that holds the others back can also be the sender that changes:
// the one behind it then sends its message.
static void
test_tk_chg_pri_sends_the_message_of_a_sender_behind_a_head_that_gives_way(
    void) {
  ID mbfid = create_small_ring();
  host_set_current(host_make_task(LEVEL_A));
  TEST_ASSERT_EQUAL(E_OK, tk_snd_mbf(mbfid, s_bytes, 1, TMO_POL));
  ID big = wait_as(LEVEL_A, wait_to_send_four_bytes, mbfid);
  ID small = wait_as(LEVEL_B, wait_to_send_one_byte, mbfid);
  host_set_current(host_make_task(CFN_MAX_PRI));
  TEST_ASSERT_FALSE(is_ready(small));

  T_RMBF state;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_mbf(mbfid, &state));
  TEST_ASSERT_EQUAL_INT(big, state.stsk);
  const SZ free_before = state.frbufsz;

  host_tcb(small)->wupcause = E_SYS;
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(big, LEVEL_C));
  TEST_ASSERT_EQUAL(E_OK, tk_ref_mbf(mbfid, &state));
  TEST_ASSERT_EQUAL_INT(big, state.stsk);
  TEST_ASSERT_EQUAL_UINT(free_before - 5, state.frbufsz);
  TEST_ASSERT_TRUE(is_ready(small));
  TEST_ASSERT_EQUAL(E_OK, host_tcb(small)->wupcause);
  TEST_ASSERT_FALSE(is_ready(big));
  host_check_kernel_state();
}

static void wait_to_sleep_forever(ID unused) {
  (void)unused;
  HOST_EXPECT_WAIT(tk_slp_tsk(TMO_FEVR));
}

static void wait_to_delay(ID unused) {
  (void)unused;
  HOST_EXPECT_WAIT(tk_dly_tsk(HOST_WAIT_MS));
}

static void wait_to_receive_bytes(ID mbfid) {
  HOST_EXPECT_WAIT(tk_rcv_mbf(mbfid, s_bytes, TMO_FEVR));
}

static ID create_fifo_message_buffer(SZ bufsz) {
  ID mbfid = tk_cre_mbf(&(T_CMBF){.exinf = NULL,
                                  .mbfatr = TA_TFIFO | TA_USERBUF,
                                  .bufsz = bufsz,
                                  .maxmsz = 4,
                                  .bufptr = bufsz == 0 ? NULL : s_ring});
  TEST_ASSERT_GREATER_THAN(0, mbfid);
  return mbfid;
}

// A wait that no priority orders only gets the new priority; the check of
// host_check_kernel_state() fails on a queue or an order the kernel recorded
// for it wrongly. Both flag waiters are on a TA_TFIFO queue, so lowering the
// first leaves it first.
static void
test_tk_chg_pri_only_changes_the_priority_of_unordered_waiters(void) {
  const ID semid = create_semaphore(TA_TFIFO, 0);
  const ID flgid = tk_cre_flg(
      &(T_CFLG){.exinf = NULL, .flgatr = TA_TFIFO | TA_WMUL, .iflgptn = 0});
  TEST_ASSERT_GREATER_THAN(0, flgid);
  const ID mbxid = tk_cre_mbx(&(T_CMBX){.exinf = NULL, .mbxatr = TA_TFIFO});
  TEST_ASSERT_GREATER_THAN(0, mbxid);
  const ID sendmbfid = create_fifo_message_buffer(sizeof(s_ring));
  const ID recvmbfid = create_fifo_message_buffer(0);
  host_set_current(host_make_task(LEVEL_A));
  TEST_ASSERT_EQUAL(E_OK, tk_snd_mbf(sendmbfid, s_bytes, 4, TMO_POL));

  const struct {
    const char *name;
    void (*wait)(ID);
    ID object;
  } rows[] = {
      {"tk_slp_tsk", wait_to_sleep_forever, 0},
      {"tk_dly_tsk", wait_to_delay, 0},
      {"a TA_TFIFO semaphore", wait_for_one_unit, semid},
      {"a TA_TFIFO flag", wait_for_the_flag, flgid},
      {"a TA_TFIFO mailbox", wait_for_a_message, mbxid},
      {"a TA_TFIFO sender", wait_to_send_four_bytes, sendmbfid},
      {"a receiver", wait_to_receive_bytes, recvmbfid},
  };
  ID waiters[HOST_COUNT(rows)];
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    waiters[i] = wait_as(LEVEL_B, rows[i].wait, rows[i].object);
  }
  const ID second_flag_waiter = wait_as(LEVEL_B, wait_for_the_flag, flgid);
  host_set_current(host_make_task(CFN_MAX_PRI));

  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_chg_pri(waiters[i], LEVEL_C),
                              rows[i].name);
    assert_priorities(waiters[i], LEVEL_C, LEVEL_C);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_WAI, host_tcb(waiters[i])->tskstat,
                                   rows[i].name);
    host_check_kernel_state();
  }
  TEST_ASSERT_EQUAL(E_OK, tk_set_flg(flgid, 1));
  TEST_ASSERT_TRUE(is_ready(waiters[3]));
  TEST_ASSERT_FALSE(is_ready(second_flag_waiter));
  host_check_kernel_state();
}

// A task that waited on a priority-ordered queue and was woken keeps the record
// of that wait. When it sleeps for something else and its priority changes, it
// must not be put back on the old queue, where the next signal would wake it.
static void test_tk_chg_pri_does_not_requeue_a_sleeper_that_once_waited(void) {
  ID semid = create_semaphore(TA_TPRI, 0);
  ID sleeper = wait_as(LEVEL_B, wait_for_one_unit, semid);
  ID signaller = host_make_task(CFN_MAX_PRI);
  host_set_current(signaller);
  TEST_ASSERT_EQUAL(E_OK, tk_sig_sem(semid, 1));
  TEST_ASSERT_TRUE(is_ready(sleeper));
  host_set_current(sleeper);
  wait_to_sleep_forever(0);
  host_set_current(signaller);

  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(sleeper, LEVEL_A));
  assert_priorities(sleeper, LEVEL_A, LEVEL_A);
  host_check_kernel_state();
  TEST_ASSERT_EQUAL(E_OK, tk_sig_sem(semid, 1));
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(sleeper)->tskstat);
  TEST_ASSERT_EQUAL_UINT(TTW_SLP, host_tcb(sleeper)->tskwait);
}

// What a task decides in a call it makes, it decides by its priority at the
// time, not the one it was created with. The waiter at the head of a priority-
// ordered queue holds the request back; a task that now outranks it gets in.
static void test_a_raised_task_goes_ahead_of_the_head_in_tk_wai_sem(void) {
  ID semid = create_semaphore(TA_TPRI | TA_FIRST, 0);
  wait_as(LEVEL_B, wait_for_three_units, semid);
  host_set_current(host_make_task(CFN_MAX_PRI));
  TEST_ASSERT_EQUAL(E_OK, tk_sig_sem(semid, 1));

  ID raised = host_make_task(LEVEL_C);
  host_set_current(raised);
  TEST_ASSERT_EQUAL(E_TMOUT, tk_wai_sem(semid, 1, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(raised, LEVEL_A));
  TEST_ASSERT_EQUAL(E_OK, tk_wai_sem(semid, 1, TMO_POL));
  host_check_kernel_state();
}

static void
test_a_raised_task_goes_ahead_of_the_first_sender_in_tk_snd_mbf(void) {
  ID mbfid = create_small_ring();
  host_set_current(host_make_task(LEVEL_A));
  TEST_ASSERT_EQUAL(E_OK, tk_snd_mbf(mbfid, s_bytes, 1, TMO_POL));
  wait_as(LEVEL_B, wait_to_send_four_bytes, mbfid);

  ID raised = host_make_task(LEVEL_C);
  host_set_current(raised);
  TEST_ASSERT_EQUAL(E_TMOUT, tk_snd_mbf(mbfid, s_bytes, 1, TMO_POL));
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(raised, LEVEL_A));
  TEST_ASSERT_EQUAL(E_OK, tk_snd_mbf(mbfid, s_bytes, 1, TMO_POL));
  host_check_kernel_state();
}

// A task that comes later is ranked against the priority a waiter has now, not
// the one it was created with. A waiter that was raised above the newcomer
// stays ahead of it.
static void test_a_later_task_queues_behind_a_raised_waiter(void) {
  ID semid = create_semaphore(TA_TPRI, 0);
  ID raised = wait_as(LEVEL_C, wait_for_one_unit, semid);
  ID signaller = host_make_task(CFN_MAX_PRI);
  host_set_current(signaller);
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(raised, LEVEL_A));
  ID later = wait_as(LEVEL_B, wait_for_one_unit, semid);
  host_set_current(signaller);

  TEST_ASSERT_EQUAL(E_OK, tk_sig_sem(semid, 1));
  TEST_ASSERT_TRUE(is_ready(raised));
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(later)->tskstat);
  host_check_kernel_state();
}

// The head of a TA_FIRST queue that was raised above a task holds that task
// back, though the task outranks the priority the head was created with.
static void test_a_raised_head_holds_back_a_task_in_tk_wai_sem(void) {
  ID semid = create_semaphore(TA_TPRI | TA_FIRST, 0);
  ID head = wait_as(LEVEL_C, wait_for_three_units, semid);
  ID signaller = host_make_task(CFN_MAX_PRI);
  host_set_current(signaller);
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(head, LEVEL_A));
  TEST_ASSERT_EQUAL(E_OK, tk_sig_sem(semid, 1));

  host_set_current(host_make_task(LEVEL_B));
  TEST_ASSERT_EQUAL(E_TMOUT, tk_wai_sem(semid, 1, TMO_POL));
  host_check_kernel_state();
}

static void test_a_raised_first_sender_holds_back_a_task_in_tk_snd_mbf(void) {
  ID mbfid = create_small_ring();
  host_set_current(host_make_task(LEVEL_A));
  TEST_ASSERT_EQUAL(E_OK, tk_snd_mbf(mbfid, s_bytes, 1, TMO_POL));
  ID first = wait_as(LEVEL_C, wait_to_send_four_bytes, mbfid);
  host_set_current(host_make_task(CFN_MAX_PRI));
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(first, LEVEL_A));

  host_set_current(host_make_task(LEVEL_B));
  TEST_ASSERT_EQUAL(E_TMOUT, tk_snd_mbf(mbfid, s_bytes, 1, TMO_POL));
  host_check_kernel_state();
}

// TSK_SELF names the running task in every context of a task, and no task from
// a handler, which may not call tk_chg_pri at all.
static void test_tk_chg_pri_tsk_self_in_each_context(void) {
  // The caller is not task 1, and not the task that is next in line.
  ID other = host_make_task(LEVEL_A);
  ID self = host_make_task(LEVEL_B);
  host_set_current(self);
  for (UINT mode = 0; mode < 4; ++mode) {
    const BOOL in_isr = (mode & 1) != 0;
    const BOOL interrupts_off = (mode & 2) != 0;
    host_context_t entered = host_enter(in_isr, interrupts_off);
    const ER by_self = tk_chg_pri(TSK_SELF, LEVEL_C);
    // The call leaves interrupts as the caller had them.
    TEST_ASSERT_EQUAL_MESSAGE(interrupts_off, !host_interrupts_enabled(),
                              "TSK_SELF");
    host_leave(entered);
    TEST_ASSERT_EQUAL_MESSAGE(in_isr ? E_ID : E_OK, by_self, "TSK_SELF");
    assert_priorities(self, in_isr ? LEVEL_B : LEVEL_C,
                      in_isr ? LEVEL_B : LEVEL_C);
    assert_priorities(other, LEVEL_A, LEVEL_A);

    host_context_t by_id_context = host_enter(in_isr, interrupts_off);
    const ER by_id = tk_chg_pri(self, LEVEL_B);
    TEST_ASSERT_EQUAL_MESSAGE(interrupts_off, !host_interrupts_enabled(),
                              "the task's ID");
    host_leave(by_id_context);
    TEST_ASSERT_EQUAL_MESSAGE(in_isr ? E_CTX : E_OK, by_id, "the task's ID");
    assert_priorities(self, LEVEL_B, LEVEL_B);
  }
  host_check_kernel_state();
}

// The bounds of the priority range are valid targets, and a task moved there
// goes behind the tasks already there.
static void test_tk_chg_pri_accepts_the_highest_and_the_lowest_priority(void) {
  ID peer_top = host_make_task(1);
  ID peer_bottom = host_make_task(CFN_MAX_PRI);
  ID mover = host_make_task(LEVEL_B);
  host_set_current(host_make_task(CFN_MAX_PRI));

  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(mover, 1));
  assert_priorities(mover, 1, 1);
  TEST_ASSERT_EQUAL_PTR(host_tcb(mover), host_last_ready(1));
  TEST_ASSERT_EQUAL_PTR(host_tcb(peer_top), host_first_ready(1));
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(mover, CFN_MAX_PRI));
  assert_priorities(mover, CFN_MAX_PRI, CFN_MAX_PRI);
  TEST_ASSERT_EQUAL_PTR(host_tcb(mover), host_last_ready(CFN_MAX_PRI));
  TEST_ASSERT_TRUE(host_in_queue(&tkmc_ready_queue[CFN_MAX_PRI - 1],
                                 &host_tcb(peer_bottom)->head));
  host_check_kernel_state();
}

// tk_chg_pri can move the idle task off the lowest priority, and idle must
// still not halt while a task of its own priority is ready.
static void test_idle_halts_only_when_no_peer_shares_its_priority(void) {
  ID idle = host_make_task(LEVEL_B);
  host_set_current(idle);
  TEST_ASSERT_TRUE(tkmc_idle_can_halt());

  host_make_task(LEVEL_B);
  TEST_ASSERT_FALSE(tkmc_idle_can_halt());
  host_check_kernel_state();
}

static ID s_idle;

// A task that an interrupt let run just before idle's DI() raises idle.
static void a_task_raises_idle(void) {
  ID mover = host_make_task(LEVEL_A);
  host_set_current(mover);
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(s_idle, LEVEL_B));
  wait_to_sleep_forever(0);
  host_set_current(s_idle);
}

// The idle task runs tkmc_yield() with interrupts on. A tk_chg_pri() that comes
// in before the interrupts go off moves idle, and idle must go to the end of
// the queue of the priority it has now.
static void test_tkmc_yield_queues_idle_at_the_priority_it_has_at_the_di(void) {
  s_idle = host_make_task(LEVEL_C);
  host_set_current(s_idle);
  host_run_before_next_di(a_task_raises_idle);

  tkmc_yield();
  assert_priorities(s_idle, LEVEL_B, LEVEL_B);
  host_check_kernel_state();
}

void run_task_priority_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_idle_halts_only_when_no_peer_shares_its_priority);
  RUN_TEST(test_tkmc_yield_queues_idle_at_the_priority_it_has_at_the_di);
  RUN_TEST(test_tk_chg_pri_tsk_self_in_each_context);
  RUN_TEST(test_tk_chg_pri_accepts_the_highest_and_the_lowest_priority);
  RUN_TEST(test_tk_chg_pri_refuses_in_order_id_then_priority_then_existence);
  RUN_TEST(test_tk_chg_pri_accepts_tsk_self_only_from_a_task);
  RUN_TEST(test_tk_chg_pri_moves_a_ready_task_behind_its_new_peers);
  RUN_TEST(test_tk_chg_pri_on_suspended_task_takes_effect_when_it_resumes);
  RUN_TEST(test_tk_chg_pri_raising_a_ready_task_above_the_running_one_switches);
  RUN_TEST(
      test_tk_chg_pri_lowering_the_running_task_below_a_ready_one_switches);
  RUN_TEST(test_tk_chg_pri_to_the_same_priority_yields_to_peers);
  RUN_TEST(test_tk_chg_pri_without_peers_does_not_switch);
  RUN_TEST(test_tk_chg_pri_from_a_handler_checks_arguments_then_refuses);
  RUN_TEST(test_tk_chg_pri_on_a_dormant_task_is_used_by_the_next_start);
  RUN_TEST(test_tk_chg_pri_with_tpri_ini_restores_the_creation_priority);
  RUN_TEST(test_tk_chg_pri_reorders_a_priority_ordered_semaphore_queue);
  RUN_TEST(
      test_tk_chg_pri_reorders_semaphore_queue_with_waiting_suspended_task);
  RUN_TEST(test_tk_chg_pri_leaves_a_fifo_semaphore_queue_alone);
  RUN_TEST(test_tk_chg_pri_serves_a_semaphore_waiter_that_now_comes_first);
  RUN_TEST(
      test_tk_chg_pri_serves_a_semaphore_waiter_when_the_blocking_head_gives_way);
  RUN_TEST(test_tk_chg_pri_reorders_a_priority_ordered_mailbox_queue);
  RUN_TEST(test_tk_chg_pri_lowering_the_first_mailbox_waiter_passes_it_on);
  RUN_TEST(test_tk_chg_pri_reorders_a_priority_ordered_flag_queue);
  RUN_TEST(test_tk_chg_pri_only_changes_the_priority_of_unordered_waiters);
  RUN_TEST(
      test_tk_chg_pri_sends_nothing_when_the_new_first_sender_does_not_fit);
  RUN_TEST(
      test_tk_chg_pri_sends_the_message_of_a_sender_behind_a_head_that_gives_way);
  RUN_TEST(test_tk_chg_pri_sends_the_message_of_a_sender_that_now_comes_first);
  RUN_TEST(test_tk_chg_pri_does_not_requeue_a_sleeper_that_once_waited);
  RUN_TEST(test_a_raised_task_goes_ahead_of_the_head_in_tk_wai_sem);
  RUN_TEST(test_a_raised_task_goes_ahead_of_the_first_sender_in_tk_snd_mbf);
  RUN_TEST(test_a_later_task_queues_behind_a_raised_waiter);
  RUN_TEST(test_a_raised_head_holds_back_a_task_in_tk_wai_sem);
  RUN_TEST(test_a_raised_first_sender_holds_back_a_task_in_tk_snd_mbf);
}
