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

static _Alignas(16) UINT s_stack[256];
static T_MSG s_msg;
static unsigned char s_bytes[8];
static unsigned char s_ring[12];

static T_RTSK refer(ID tskid) {
  T_RTSK packet;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(tskid, &packet));
  return packet;
}

static void assert_priorities(ID tskid, PRI tskpri, PRI tskbpri) {
  T_RTSK packet = refer(tskid);
  TEST_ASSERT_EQUAL_INT(tskpri, packet.tskpri);
  TEST_ASSERT_EQUAL_INT(tskbpri, packet.tskbpri);
}

static void entry(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
}

static ID create_dormant_task(PRI itskpri) {
  ID id = tk_cre_tsk(&(T_CTSK){.exinf = NULL,
                               .tskatr = TA_HLNG | TA_USERBUF,
                               .task = (FP)entry,
                               .itskpri = itskpri,
                               .stksz = sizeof(s_stack),
                               .bufptr = s_stack});
  TEST_ASSERT_GREATER_THAN(0, id);
  return id;
}

// The task at the head of the ready queue of a priority.
static TCB *first_ready(PRI tskpri) {
  return tkmc_list_first_entry(&tkmc_ready_queue[tskpri - 1], TCB, head);
}

// The task at the end of the ready queue of a priority.
static TCB *last_ready(PRI tskpri) {
  return tkmc_list_entry(tkmc_ready_queue[tskpri - 1].prev, TCB, head);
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
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    ID id = rows[i].id;
    if (rows[i].which == EXISTING) {
      id = existing;
    } else if (rows[i].which == MISSING) {
      id = missing;
    }
    TEST_ASSERT_EQUAL_MESSAGE(rows[i].expected, tk_chg_pri(id, rows[i].tskpri),
                              rows[i].name);
  }
  host_assert_unchanged(&before, "a refused tk_chg_pri changes nothing");
}

static void test_tk_chg_pri_accepts_tsk_self_only_from_a_task(void) {
  TEST_ASSERT_EQUAL(E_ID, tk_chg_pri(TSK_SELF, LEVEL_A));

  ID self = host_make_task(LEVEL_B);
  host_set_current(self);
  host_context_t entered = host_enter(TRUE, FALSE);
  TEST_ASSERT_EQUAL(E_ID, tk_chg_pri(TSK_SELF, LEVEL_A));
  host_leave(entered);
  assert_priorities(self, LEVEL_B, LEVEL_B);

  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(TSK_SELF, LEVEL_C));
  assert_priorities(self, LEVEL_C, LEVEL_C);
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
  TEST_ASSERT_EQUAL_PTR(host_tcb(peer_one), first_ready(LEVEL_A));
  TEST_ASSERT_EQUAL_PTR(host_tcb(mover), last_ready(LEVEL_A));
  TEST_ASSERT_EQUAL_PTR(
      host_tcb(peer_two),
      tkmc_list_entry(host_tcb(peer_one)->head.next, TCB, head));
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
}

static void test_tk_chg_pri_works_from_a_handler_on_another_task(void) {
  ID running = host_make_task(LEVEL_B);
  ID ready = host_make_task(LEVEL_C);
  host_set_current(running);
  host_context_t entered = host_enter(TRUE, FALSE);
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(ready, LEVEL_A));
  host_leave(entered);
  assert_priorities(ready, LEVEL_A, LEVEL_A);
  TEST_ASSERT_EQUAL_PTR(host_tcb(ready), next);
  host_check_kernel_state();
}

// A change made while the task is dormant stays until the task ends, so the
// next start uses it.
static void test_tk_chg_pri_on_a_dormant_task_is_used_by_the_next_start(void) {
  ID id = create_dormant_task(LEVEL_B);
  host_run_idle_task();
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(id, LEVEL_A));
  assert_priorities(id, LEVEL_A, LEVEL_A);
  TEST_ASSERT_EQUAL_UINT(TTS_DMT, refer(id).tskstat);

  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(id, 0));
  assert_priorities(id, LEVEL_A, LEVEL_A);
  TEST_ASSERT_EQUAL_PTR(host_tcb(id), first_ready(LEVEL_A));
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
  HOST_EXPECT_WAIT(tk_wai_flg(flgid, 1, TWF_ANDW, &ptn, TMO_FEVR));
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
    PRI new_pri;               // What the second one is changed to
    BOOL second_wakes;         // Whether it then wakes first
  } rows[] = {
      {"raised above the first", LEVEL_B, LEVEL_C, LEVEL_A, TRUE},
      {"raised to the level of the first, so it stays behind", LEVEL_B, LEVEL_C,
       LEVEL_B, FALSE},
      {"lowered below the first", LEVEL_A, LEVEL_B, LEVEL_C, FALSE},
  };
  for (UINT i = 0; i < HOST_COUNT(rows); ++i) {
    host_reset();
    ID semid = create_semaphore(TA_TPRI, 0);
    ID first = wait_as(rows[i].first_pri, wait_for_one_unit, semid);
    ID second = wait_as(rows[i].second_pri, wait_for_one_unit, semid);
    host_set_current(host_make_task(CFN_MAX_PRI));

    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_chg_pri(second, rows[i].new_pri),
                              rows[i].name);
    host_check_kernel_state();
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_sig_sem(semid, 1), rows[i].name);
    TEST_ASSERT_EQUAL_MESSAGE(rows[i].second_wakes, is_ready(second),
                              rows[i].name);
    TEST_ASSERT_EQUAL_MESSAGE(!rows[i].second_wakes, is_ready(first),
                              rows[i].name);
  }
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

  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(small, LEVEL_A));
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
}

// host_check_kernel_state() fails when a priority-ordered queue is out of
// order, which is what the two changes would leave behind if the kernel kept
// the tasks where they were.
static void test_tk_chg_pri_keeps_a_priority_ordered_flag_queue_in_order(void) {
  ID flgid = tk_cre_flg(
      &(T_CFLG){.exinf = NULL, .flgatr = TA_TPRI | TA_WMUL, .iflgptn = 0});
  TEST_ASSERT_GREATER_THAN(0, flgid);
  ID first = wait_as(LEVEL_B, wait_for_the_flag, flgid);
  wait_as(LEVEL_C, wait_for_the_flag, flgid);
  ID third = wait_as(LEVEL_C, wait_for_the_flag, flgid);
  host_set_current(host_make_task(CFN_MAX_PRI));

  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(third, LEVEL_A));
  host_check_kernel_state();
  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(first, LEVEL_C));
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

  TEST_ASSERT_EQUAL(E_OK, tk_chg_pri(small, LEVEL_A));
  TEST_ASSERT_EQUAL(E_OK, tk_ref_mbf(mbfid, &state));
  TEST_ASSERT_EQUAL_INT(big, state.stsk);
  TEST_ASSERT_EQUAL_UINT(free_before - 5, state.frbufsz);
  TEST_ASSERT_TRUE(is_ready(small));
  TEST_ASSERT_EQUAL(E_OK, host_tcb(small)->wupcause);
  TEST_ASSERT_FALSE(is_ready(big));
  host_check_kernel_state();
}

void run_task_priority_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_tk_chg_pri_refuses_in_order_id_then_priority_then_existence);
  RUN_TEST(test_tk_chg_pri_accepts_tsk_self_only_from_a_task);
  RUN_TEST(test_tk_chg_pri_moves_a_ready_task_behind_its_new_peers);
  RUN_TEST(test_tk_chg_pri_raising_a_ready_task_above_the_running_one_switches);
  RUN_TEST(
      test_tk_chg_pri_lowering_the_running_task_below_a_ready_one_switches);
  RUN_TEST(test_tk_chg_pri_to_the_same_priority_yields_to_peers);
  RUN_TEST(test_tk_chg_pri_without_peers_does_not_switch);
  RUN_TEST(test_tk_chg_pri_works_from_a_handler_on_another_task);
  RUN_TEST(test_tk_chg_pri_on_a_dormant_task_is_used_by_the_next_start);
  RUN_TEST(test_tk_chg_pri_with_tpri_ini_restores_the_creation_priority);
  RUN_TEST(test_tk_chg_pri_reorders_a_priority_ordered_semaphore_queue);
  RUN_TEST(test_tk_chg_pri_leaves_a_fifo_semaphore_queue_alone);
  RUN_TEST(test_tk_chg_pri_serves_a_semaphore_waiter_that_now_comes_first);
  RUN_TEST(test_tk_chg_pri_reorders_a_priority_ordered_mailbox_queue);
  RUN_TEST(test_tk_chg_pri_keeps_a_priority_ordered_flag_queue_in_order);
  RUN_TEST(test_tk_chg_pri_sends_the_message_of_a_sender_that_now_comes_first);
}
