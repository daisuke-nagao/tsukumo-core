/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <limits.h>
#include <string.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"

enum { POISON = 0xA5 };

static UINT s_exinf;

// A packet that a call that writes into it changes.
static T_RTSK poisoned(void) {
  T_RTSK packet;
  memset(&packet, POISON, sizeof(packet));
  return packet;
}

static void assert_untouched(const T_RTSK *packet, const char *where) {
  const T_RTSK expected = poisoned();
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(&expected, packet, sizeof(expected), where);
}

static T_RTSK refer(ID tskid) {
  T_RTSK packet = poisoned();
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(tskid, &packet));
  return packet;
}

// A task that is not suspended has no forced-wait request. One that no call
// disabled a wait for or sent an event has no wait mask and no event. The
// kernel has no task exception, so texmask is 0 in every state.
static void assert_no_suspension_mask_event_or_exception(const T_RTSK *packet) {
  TEST_ASSERT_EQUAL_INT(0, packet->suscnt);
  TEST_ASSERT_EQUAL_UINT32(0, packet->waitmask);
  TEST_ASSERT_EQUAL_UINT(0, packet->texmask);
  TEST_ASSERT_EQUAL_UINT(0, packet->tskevent);
}

static void test_tk_ref_tsk_reports_a_dormant_task(void) {
  ID id = host_create_dormant_task(HOST_LOW_PRIORITY, &s_exinf);
  host_run_idle_task();

  T_RTSK packet = refer(id);
  TEST_ASSERT_EQUAL_PTR(&s_exinf, packet.exinf);
  TEST_ASSERT_EQUAL_INT(HOST_LOW_PRIORITY, packet.tskpri);
  TEST_ASSERT_EQUAL_INT(HOST_LOW_PRIORITY, packet.tskbpri);
  TEST_ASSERT_EQUAL_UINT(TTS_DMT, packet.tskstat);
  TEST_ASSERT_EQUAL_UINT32(0, packet.tskwait);
  TEST_ASSERT_EQUAL_INT(0, packet.wid);
  TEST_ASSERT_EQUAL_INT(0, packet.wupcnt);
  assert_no_suspension_mask_event_or_exception(&packet);
}

static void test_tk_ref_tsk_tells_running_from_ready(void) {
  ID running = host_make_task(HOST_HIGH_PRIORITY);
  ID ready = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(running);

  T_RTSK packet = refer(running);
  TEST_ASSERT_EQUAL_UINT(TTS_RUN, packet.tskstat);
  TEST_ASSERT_EQUAL_INT(HOST_HIGH_PRIORITY, packet.tskpri);
  TEST_ASSERT_EQUAL_INT(HOST_HIGH_PRIORITY, packet.tskbpri);
  TEST_ASSERT_EQUAL_UINT32(0, packet.tskwait);
  TEST_ASSERT_EQUAL_INT(0, packet.wid);
  assert_no_suspension_mask_event_or_exception(&packet);

  packet = refer(ready);
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, packet.tskstat);
  TEST_ASSERT_EQUAL_INT(HOST_LOW_PRIORITY, packet.tskpri);
  TEST_ASSERT_EQUAL_UINT32(0, packet.tskwait);
  TEST_ASSERT_EQUAL_INT(0, packet.wid);
  host_check_kernel_state();
}

static void test_tk_ref_tsk_counts_queued_wakeup_requests(void) {
  ID target = host_make_task(HOST_LOW_PRIORITY);
  ID caller = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(caller);

  TEST_ASSERT_EQUAL_INT(0, refer(target).wupcnt);
  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(target));
  TEST_ASSERT_EQUAL_INT(1, refer(target).wupcnt);
  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(target));
  TEST_ASSERT_EQUAL_INT(2, refer(target).wupcnt);
}

// One row per way a task waits: how the task enters the wait, and the wait
// factor and object ID that tk_ref_tsk must report for it.
typedef struct {
  const char *name;
  UINT tskwait;
  ID (*wait)(void); // Blocks the running task; returns the object's ID, or 0.
} wait_row_t;

static UINT s_flgptn;
static T_MSG *s_msg;
static unsigned char s_message[4];
static unsigned char s_received[8];

static ID wait_to_sleep(void) {
  HOST_EXPECT_WAIT(tk_slp_tsk(TMO_FEVR));
  return 0;
}

static ID wait_to_delay(void) {
  HOST_EXPECT_WAIT(tk_dly_tsk(HOST_WAIT_MS));
  return 0;
}

static ID wait_for_semaphore(void) {
  ID semid = host_create_semaphore();
  HOST_EXPECT_WAIT(tk_wai_sem(semid, 1, TMO_FEVR));
  return semid;
}

static ID wait_for_event_flag(void) {
  ID flgid = tk_cre_flg(&(T_CFLG){.exinf = NULL, .flgatr = TA_TFIFO});
  TEST_ASSERT_GREATER_THAN(0, flgid);
  HOST_EXPECT_WAIT(tk_wai_flg(flgid, 1, TWF_ANDW, &s_flgptn, TMO_FEVR));
  return flgid;
}

static ID wait_for_mailbox(void) {
  ID mbxid = tk_cre_mbx(&(T_CMBX){.exinf = NULL, .mbxatr = TA_TFIFO});
  TEST_ASSERT_GREATER_THAN(0, mbxid);
  HOST_EXPECT_WAIT(tk_rcv_mbx(mbxid, &s_msg, TMO_FEVR));
  return mbxid;
}

static ID create_unbuffered_message_buffer(void) {
  ID mbfid = tk_cre_mbf(&(T_CMBF){.exinf = NULL,
                                  .mbfatr = TA_TFIFO | TA_USERBUF,
                                  .bufsz = 0,
                                  .maxmsz = sizeof(s_message),
                                  .bufptr = NULL});
  TEST_ASSERT_GREATER_THAN(0, mbfid);
  return mbfid;
}

static ID wait_to_send(void) {
  ID mbfid = create_unbuffered_message_buffer();
  HOST_EXPECT_WAIT(tk_snd_mbf(mbfid, s_message, sizeof(s_message), TMO_FEVR));
  return mbfid;
}

static ID wait_to_receive(void) {
  ID mbfid = create_unbuffered_message_buffer();
  HOST_EXPECT_WAIT(tk_rcv_mbf(mbfid, s_received, TMO_FEVR));
  return mbfid;
}

static ID wait_for_semaphore_with_limit(void) {
  ID semid = host_create_semaphore();
  HOST_EXPECT_WAIT(tk_wai_sem(semid, 1, HOST_WAIT_MS));
  return semid;
}

static ID wait_to_receive_with_limit(void) {
  ID mbfid = create_unbuffered_message_buffer();
  HOST_EXPECT_WAIT(tk_rcv_mbf(mbfid, s_received, HOST_WAIT_MS));
  return mbfid;
}

// Another task holds the mutex that the running task then waits for.
static ID wait_for_mutex(void) {
  ID mtxid = tk_cre_mtx(&(T_CMTX){.mtxatr = TA_TFIFO});
  TEST_ASSERT_GREATER_THAN(0, mtxid);
  const ID waiter = (ID)(current - tkmc_tcbs) + 1;
  host_set_current(host_make_task(HOST_LOW_PRIORITY));
  TEST_ASSERT_EQUAL(E_OK, tk_loc_mtx(mtxid, TMO_FEVR));
  host_set_current(waiter);
  HOST_EXPECT_WAIT(tk_loc_mtx(mtxid, TMO_FEVR));
  return mtxid;
}

static const wait_row_t s_waits[] = {
    {"tk_slp_tsk", TTW_SLP, wait_to_sleep},
    {"tk_dly_tsk", TTW_DLY, wait_to_delay},
    {"tk_wai_sem", TTW_SEM, wait_for_semaphore},
    {"tk_wai_flg", TTW_FLG, wait_for_event_flag},
    {"tk_rcv_mbx", TTW_MBX, wait_for_mailbox},
    {"tk_snd_mbf", TTW_SMBF, wait_to_send},
    {"tk_rcv_mbf", TTW_RMBF, wait_to_receive},
    {"tk_loc_mtx", TTW_MTX, wait_for_mutex},
    {"tk_wai_sem with a limit", TTW_SEM, wait_for_semaphore_with_limit},
    {"tk_rcv_mbf with a limit", TTW_RMBF, wait_to_receive_with_limit},
};

static void test_tk_ref_tsk_reports_the_wait_factor_and_object(void) {
  for (UINT i = 0; i < HOST_COUNT(s_waits); ++i) {
    host_reset();
    // The first object of each kind has ID 1, so the waiter is the second task.
    ID other = host_make_task(HOST_LOW_PRIORITY);
    ID waiter = host_make_task(HOST_HIGH_PRIORITY);
    host_set_current(waiter);
    ID objid = s_waits[i].wait();
    host_set_current(other);
    // wid is an object ID, so a kernel that reported the task's own ID could
    // not pass unless the two happened to match.
    TEST_ASSERT_NOT_EQUAL_INT_MESSAGE(waiter, objid, s_waits[i].name);

    T_RTSK packet = refer(waiter);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_WAI, packet.tskstat, s_waits[i].name);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(s_waits[i].tskwait, packet.tskwait,
                                     s_waits[i].name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(objid, packet.wid, s_waits[i].name);
    assert_no_suspension_mask_event_or_exception(&packet);
    host_check_kernel_state();
  }
}

// The task that a wait call has put to sleep but that the switch has not taken
// out yet is still the running one, and an interrupt handler that looks at it
// sees it as the specification says: running, waiting for nothing.
static void
test_tk_ref_tsk_in_handler_reports_interrupted_task_as_running(void) {
  ID interrupted = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(interrupted);
  ID semid = host_create_semaphore();
  HOST_EXPECT_WAIT(tk_wai_sem(semid, 1, TMO_FEVR));
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(interrupted)->tskstat);

  host_context_t entered = host_enter(TRUE, FALSE);
  T_RTSK packet = refer(interrupted);
  host_leave(entered);

  TEST_ASSERT_EQUAL_UINT(TTS_RUN, packet.tskstat);
  TEST_ASSERT_EQUAL_UINT32(0, packet.tskwait);
  TEST_ASSERT_EQUAL_INT(0, packet.wid);
}

// A task that asks about itself with 0 gets its own state; with no task of its
// own, a handler and the start-up code get E_ID.
static void test_tk_ref_tsk_accepts_tsk_self_only_from_a_task(void) {
  T_RTSK packet = poisoned();
  TEST_ASSERT_EQUAL(E_ID, tk_ref_tsk(TSK_SELF, &packet));
  assert_untouched(&packet, "before the first task");

  ID self = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(self);
  packet = refer(TSK_SELF);
  TEST_ASSERT_EQUAL_UINT(TTS_RUN, packet.tskstat);
  TEST_ASSERT_EQUAL_INT(HOST_HIGH_PRIORITY, packet.tskpri);

  host_context_t entered = host_enter(TRUE, FALSE);
  packet = poisoned();
  TEST_ASSERT_EQUAL(E_ID, tk_ref_tsk(TSK_SELF, &packet));
  host_leave(entered);
  assert_untouched(&packet, "from a handler");
}

// TSK_SELF names the running task in every context of a task, interrupts on or
// off, and no task from a handler.
static void test_tk_ref_tsk_tsk_self_in_each_context(void) {
  // The caller is not task 1, and each task has a priority of its own.
  host_make_task(HOST_LOW_PRIORITY);
  ID self = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(self);
  for (UINT mode = 0; mode < 4; ++mode) {
    const BOOL in_isr = (mode & 1) != 0;
    host_context_t entered = host_enter(in_isr, (mode & 2) != 0);
    T_RTSK packet = poisoned();
    const ER ercd = tk_ref_tsk(TSK_SELF, &packet);
    host_leave(entered);
    TEST_ASSERT_EQUAL_MESSAGE(in_isr ? E_ID : E_OK, ercd, "TSK_SELF");
    if (!in_isr) {
      TEST_ASSERT_EQUAL_INT_MESSAGE(HOST_HIGH_PRIORITY, packet.tskpri,
                                    "TSK_SELF");
    }
  }
}

static void
test_tk_ref_tsk_refuses_in_order_id_then_packet_then_existence(void) {
  ID existing = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(existing);
  ID missing = existing == CFN_MAX_TSKID ? existing - 1 : existing + 1;
  TEST_ASSERT_EQUAL_UINT(TTS_NOEXS, host_tcb(missing)->tskstat);

  static const struct {
    const char *name;
    BOOL id_is_existing;
    ID id;
    BOOL null_packet;
    ER expected;
  } rows[] = {
      {"a negative ID", FALSE, -1, FALSE, E_ID},
      {"the smallest ID", FALSE, INT_MIN, FALSE, E_ID},
      {"an ID past the table", FALSE, CFN_MAX_TSKID + 1, FALSE, E_ID},
      {"the largest ID", FALSE, INT_MAX, FALSE, E_ID},
      {"a bad ID with no packet", FALSE, CFN_MAX_TSKID + 1, TRUE, E_ID},
      {"no packet", TRUE, 0, TRUE, E_PAR},
      {"no packet for a missing task", FALSE, 0, TRUE, E_PAR},
      {"a task that does not exist", FALSE, 0, FALSE, E_NOEXS},
  };
  host_snapshot_t before;
  host_take_snapshot(&before);
  // Each refusal is made with interrupts on and with a task's interrupts off,
  // and leaves them as the caller had them.
  for (UINT i = 0; i < 2 * HOST_COUNT(rows); ++i) {
    const BOOL interrupts_off = i >= HOST_COUNT(rows);
    const UINT row = i % HOST_COUNT(rows);
    ID id = rows[row].id;
    if (rows[row].id_is_existing) {
      id = existing;
    } else if (id == 0) {
      id = missing;
    }
    T_RTSK packet = poisoned();
    host_context_t entered = host_enter(FALSE, interrupts_off);
    const ER result = tk_ref_tsk(id, rows[row].null_packet ? NULL : &packet);
    TEST_ASSERT_EQUAL_MESSAGE(interrupts_off, !host_interrupts_enabled(),
                              rows[row].name);
    host_leave(entered);
    TEST_ASSERT_EQUAL_MESSAGE(rows[row].expected, result, rows[row].name);
    assert_untouched(&packet, rows[row].name);
  }
  host_assert_unchanged(&before, "a refused tk_ref_tsk changes nothing");
  host_check_kernel_state();
}

// Not a wait call: any context may ask, and it changes nothing.
static void test_tk_ref_tsk_works_in_every_context_and_changes_nothing(void) {
  ID target = host_make_task(HOST_LOW_PRIORITY);
  ID caller = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(caller);
  host_snapshot_t before;
  host_take_snapshot(&before);

  for (UINT mode = 0; mode < 4; ++mode) {
    const BOOL in_isr = (mode & 1) != 0;
    const BOOL interrupts_off = (mode & 2) != 0;
    host_context_t entered = host_enter(in_isr, interrupts_off);
    T_RTSK packet = refer(target);
    TEST_ASSERT_EQUAL(interrupts_off, !host_interrupts_enabled());
    host_leave(entered);
    TEST_ASSERT_EQUAL_UINT(TTS_RDY, packet.tskstat);
    host_assert_unchanged(&before, "tk_ref_tsk changes nothing");
  }
  host_check_kernel_state();
}

void run_task_ref_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_tk_ref_tsk_reports_a_dormant_task);
  RUN_TEST(test_tk_ref_tsk_tells_running_from_ready);
  RUN_TEST(test_tk_ref_tsk_counts_queued_wakeup_requests);
  RUN_TEST(test_tk_ref_tsk_reports_the_wait_factor_and_object);
  RUN_TEST(test_tk_ref_tsk_in_handler_reports_interrupted_task_as_running);
  RUN_TEST(test_tk_ref_tsk_accepts_tsk_self_only_from_a_task);
  RUN_TEST(test_tk_ref_tsk_tsk_self_in_each_context);
  RUN_TEST(test_tk_ref_tsk_refuses_in_order_id_then_packet_then_existence);
  RUN_TEST(test_tk_ref_tsk_works_in_every_context_and_changes_nothing);
}
