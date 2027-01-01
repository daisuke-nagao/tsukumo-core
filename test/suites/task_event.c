/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Task events on the target: what tk_wai_tev() gives a task whose wait ends, by
// tk_sig_tev(), by tk_rel_wai() or by its time limit, and which events the task
// keeps; tk_sig_tev() in an alarm handler; and that a task starts again without
// the events of its last run. The PC cannot check the value that a woken task
// gets: its fake schedule() never runs a task on after a wake-up. The order of
// the checks, the queues and the task states are checked on the PC
// (test/host/test_task_event.c). Every case ends the tasks it made.

#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"

enum { CHILD_PRIORITY = 2 };
_Static_assert(CHILD_PRIORITY < TEST_CASE_PRIORITY,
               "the child must run before its parent resumes");

// A child that waits has a time limit, so that a wait that nothing ends fails
// an assert and does not hang the suite.
enum { WAIT_LIMIT_MS = 2000 };

// The result of a call that has not returned.
enum { RESULT_UNSET = 0x7fffffff };

// The task events as the bits that tk_wai_tev() and tk_ref_tsk() use.
enum {
  EV1 = 0x01,
  EV2 = 0x02,
  EV3 = 0x04,
  EV8 = 0x80,
  EV_1_TO_7 = 0x7f,
  EV_ALL = 0xff
};

static volatile INT s_result;
static volatile UINT s_left;

// Sends each event of pattern to the task, in the order of the event numbers,
// and returns the first error.
static ER send_events(ID tskid, UINT pattern) {
  for (INT event = 1; event <= 8; ++event) {
    if ((pattern & (1U << (event - 1))) != 0) {
      const ER ercd = tk_sig_tev(tskid, event);
      if (ercd != E_OK) {
        return ercd;
      }
    }
  }
  return E_OK;
}

typedef struct {
  const char *name;
  UINT pending;  // The events the child sets for itself before it waits.
  UINT waiptn;   // What it waits for: none of the pending events.
  UW factor;     // What tk_ref_tsk() shows while the child waits.
  UINT early;    // The events the case sends first. None is awaited.
  UINT release;  // The event whose send ends the wait.
  UINT returned; // What tk_wai_tev() returns to the child.
  UINT left;     // The events the child has after the call.
} release_row_t;

// Not const: test_spawn() takes a row as its argument, as a void *.
static release_row_t s_rows[] = {
    {.name = "an awaited event",
     .pending = 0,
     .waiptn = EV1,
     .factor = TTW_EV1,
     .early = 0,
     .release = EV1,
     .returned = EV1,
     .left = 0},
    {.name = "an event that is set and not awaited",
     .pending = EV2,
     .waiptn = EV1 | EV3,
     .factor = TTW_EV1 | TTW_EV3,
     .early = 0,
     .release = EV3,
     .returned = EV2 | EV3,
     .left = EV2},
    {.name = "events that are sent and not awaited",
     .pending = 0,
     .waiptn = EV3,
     .factor = TTW_EV3,
     .early = EV1 | EV2,
     .release = EV3,
     .returned = EV1 | EV2 | EV3,
     .left = EV1 | EV2},
    {.name = "event 8 with the events 1 to 7 set",
     .pending = EV_1_TO_7,
     .waiptn = EV8,
     .factor = TTW_EV8,
     .early = 0,
     .release = EV8,
     .returned = EV_ALL,
     .left = EV_1_TO_7},
    {.name = "every event awaited",
     .pending = 0,
     .waiptn = EV_ALL,
     .factor = TTW_EV1 | TTW_EV2 | TTW_EV3 | TTW_EV4 | TTW_EV5 | TTW_EV6 |
               TTW_EV7 | TTW_EV8,
     .early = 0,
     .release = EV8,
     .returned = EV8,
     .left = 0},
};

// Waits, then records the result and the events that the task has after it.
static void wait_and_record(UINT waiptn) {
  s_result = tk_wai_tev(waiptn, WAIT_LIMIT_MS);
  T_RTSK own;
  s_left = tk_ref_tsk(TSK_SELF, &own) == E_OK ? own.tskevent : RESULT_UNSET;
}

// After its wait the child only records: the case checks what it recorded.
static void set_events_wait_and_record(void *arg) {
  const release_row_t *row = arg;
  TEST_ASSERT_EQUAL(E_OK, send_events(TSK_SELF, row->pending));
  wait_and_record(row->waiptn);
  test_checkpoint();
}

// The child outranks the case, so it waits before test_spawn() returns and has
// run on before the send that ends its wait returns: what the case reads then
// is what the child saw.
static void
tk_wai_tev_returns_events_at_release_and_leaves_unawaited_events_set(void) {
  for (UINT i = 0; i < sizeof(s_rows) / sizeof(s_rows[0]); ++i) {
    release_row_t *row = &s_rows[i];
    s_result = RESULT_UNSET;
    s_left = RESULT_UNSET;
    const ID child =
        test_spawn(set_events_wait_and_record, CHILD_PRIORITY, row);
    T_RTSK waiting;
    const ER referred = tk_ref_tsk(child, &waiting);

    const ER early_sent = send_events(child, row->early);
    const INT after_early = s_result;
    const ER release_sent = send_events(child, row->release);
    const INT after_release = s_result;

    test_join_expect(i + 1);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, referred, row->name);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(TTS_WAI, waiting.tskstat, row->name);
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(row->factor, waiting.tskwait, row->name);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(row->pending, waiting.tskevent, row->name);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, early_sent, row->name);
    TEST_ASSERT_EQUAL_MESSAGE(RESULT_UNSET, after_early, row->name);
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, release_sent, row->name);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(row->returned, after_release, row->name);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(row->left, s_left, row->name);
  }
}

// A child that waits for event 1 with event 2 set. Its wait ends in another way
// than by the release above, or after a pause.
static release_row_t s_waiter = {.name = "a waiter for event 1",
                                 .pending = EV2,
                                 .waiptn = EV1,
                                 .factor = TTW_EV1};

static void tk_wai_tev_returns_e_rlwai_after_tk_rel_wai_and_keeps_events(void) {
  s_result = RESULT_UNSET;
  s_left = RESULT_UNSET;
  const ID child =
      test_spawn(set_events_wait_and_record, CHILD_PRIORITY, &s_waiter);
  const INT before = s_result;

  const ER released = tk_rel_wai(child);

  const INT after = s_result;
  test_join_expect(1);
  TEST_ASSERT_EQUAL(RESULT_UNSET, before);
  TEST_ASSERT_EQUAL(E_OK, released);
  TEST_ASSERT_EQUAL(E_RLWAI, after);
  TEST_ASSERT_EQUAL_HEX(EV2, s_left);
}

// A wait that nobody ends returns E_TMOUT, and not before its time limit. Only
// a lower bound is checked: a stalled host makes the wait longer, never
// shorter.
enum { TIMEOUT_MS = 50 };

static void tk_wai_tev_times_out_not_before_limit_and_keeps_events(void) {
  TEST_ASSERT_EQUAL(E_OK, send_events(TSK_SELF, EV2));

  const UW start = test_mtime_mid_tick();
  const INT result = tk_wai_tev(EV1, TIMEOUT_MS);
  const UW elapsed = (UW)(test_mtime() - start);

  T_RTSK own;
  const ER referred = tk_ref_tsk(TSK_SELF, &own);
  TEST_ASSERT_EQUAL(E_TMOUT, result);
  TEST_ASSERT_GREATER_OR_EQUAL_UINT32(TIMEOUT_MS * TEST_MTIME_PER_MS, elapsed);
  TEST_ASSERT_EQUAL(E_OK, referred);
  TEST_ASSERT_EQUAL_HEX(TTS_RUN, own.tskstat);
  TEST_ASSERT_EQUAL_HEX32(0, own.tskwait);
  TEST_ASSERT_EQUAL_HEX(EV2, own.tskevent);
}

// A task that waits for events and is suspended is released into the suspended
// state: it gets the events, and runs on, only when it is resumed.
static void
tk_sig_tev_leaves_released_task_suspended_if_it_was_suspended(void) {
  s_result = RESULT_UNSET;
  s_left = RESULT_UNSET;
  const ID child =
      test_spawn(set_events_wait_and_record, CHILD_PRIORITY, &s_waiter);
  const ER suspended = tk_sus_tsk(child);
  const ER sent = send_events(child, EV1);
  const INT while_suspended = s_result;
  T_RTSK after_send;
  const ER referred = tk_ref_tsk(child, &after_send);

  const ER resumed = tk_rsm_tsk(child);

  const INT after_resume = s_result;
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_OK, suspended);
  TEST_ASSERT_EQUAL(E_OK, sent);
  TEST_ASSERT_EQUAL(RESULT_UNSET, while_suspended);
  TEST_ASSERT_EQUAL(E_OK, referred);
  TEST_ASSERT_EQUAL_HEX(TTS_SUS, after_send.tskstat);
  TEST_ASSERT_EQUAL_HEX32(0, after_send.tskwait);
  TEST_ASSERT_EQUAL(E_OK, resumed);
  TEST_ASSERT_EQUAL_HEX(EV1 | EV2, after_resume);
  TEST_ASSERT_EQUAL_HEX(EV2, s_left);
}

// An alarm handler, which the real timer trap calls in the task-independent
// portion. It sends events to a child that waits for them.
enum { ALARM_MS = 50 };

static ID s_target;
static volatile BOOL s_handler_done;
static volatile BOOL s_waiter_saw_done;
static volatile ER s_handler_sent;
static volatile ER s_handler_self_sent;

// Sends the two events that the child waits for, one after the other, and then
// an event to TSK_SELF, which is no task in a handler.
static void send_events_in_handler(void *exinf) {
  (void)exinf;
  s_handler_done = FALSE;
  s_handler_sent = send_events(s_target, EV1 | EV2);
  s_handler_self_sent = tk_sig_tev(TSK_SELF, 1);
  s_handler_done = TRUE;
}

static void wait_for_both_events_and_record(void *arg) {
  (void)arg;
  wait_and_record(EV1 | EV2);
  s_waiter_saw_done = s_handler_done;
  test_checkpoint();
}

// The first event ends the wait, and the child runs only after the handler
// returns. The second event reaches a child that is ready and has not run yet:
// the child gets the events as they were at the release, and the second event
// stays set.
static void
tk_sig_tev_in_alarm_handler_releases_task_after_handler_returns(void) {
  s_result = RESULT_UNSET;
  s_left = RESULT_UNSET;
  s_waiter_saw_done = FALSE;
  s_handler_sent = E_SYS;
  s_handler_self_sent = E_SYS;
  s_target = test_spawn(wait_for_both_events_and_record, CHILD_PRIORITY, NULL);
  CONST T_CALM pk = {
      .exinf = NULL, .almatr = TA_HLNG, .almhdr = (FP)send_events_in_handler};
  const ID almid = tk_cre_alm(&pk);
  TEST_ASSERT_GREATER_THAN(0, almid);

  const ER started = tk_sta_alm(almid, ALARM_MS);
  test_join_expect(1);

  const ER deleted = tk_del_alm(almid);
  TEST_ASSERT_EQUAL(E_OK, started);
  TEST_ASSERT_EQUAL(E_OK, deleted);
  TEST_ASSERT_EQUAL(E_OK, s_handler_sent);
  TEST_ASSERT_EQUAL(E_ID, s_handler_self_sent);
  TEST_ASSERT_TRUE_MESSAGE(s_waiter_saw_done,
                           "the released task ran before the handler returned");
  TEST_ASSERT_EQUAL_HEX(EV1, s_result);
  TEST_ASSERT_EQUAL_HEX(EV2, s_left);
}

static _Alignas(16) UW s_stack[256 * TEST_STACK_SCALE];

static volatile UINT s_runs;
static volatile UINT s_events_at_entry;

// Records the events it starts with, sets an event for itself, and returns
// through the ra that tk_sta_tsk() set, which is tk_ext_tsk().
static void record_events_set_one_and_end(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  T_RTSK own;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(TSK_SELF, &own));
  s_events_at_entry = own.tskevent;
  TEST_ASSERT_EQUAL(E_OK, tk_sig_tev(TSK_SELF, 3));
  ++s_runs;
}

// The task outranks the case, so it has ended when tk_sta_tsk() returns.
static void tk_sta_tsk_starts_task_without_events_of_its_last_run(void) {
  enum { RUNS = 2 };
  s_runs = 0;
  const ID id = tk_cre_tsk(&(T_CTSK){.exinf = NULL,
                                     .tskatr = TA_HLNG | TA_USERBUF,
                                     .task = (FP)record_events_set_one_and_end,
                                     .itskpri = CHILD_PRIORITY,
                                     .stksz = sizeof(s_stack),
                                     .bufptr = s_stack});
  TEST_ASSERT_GREATER_THAN(0, id);
  for (UINT run = 1; run <= RUNS; ++run) {
    s_events_at_entry = EV_ALL; // The task writes it, and it must be 0.

    TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(id, 0));

    TEST_ASSERT_EQUAL_UINT(run, s_runs);
    TEST_ASSERT_EQUAL_HEX(0, s_events_at_entry);
  }
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(id));
}

static const test_case_t s_cases[] = {
    CASE(tk_wai_tev_returns_events_at_release_and_leaves_unawaited_events_set),
    CASE(tk_wai_tev_returns_e_rlwai_after_tk_rel_wai_and_keeps_events),
    CASE(tk_wai_tev_times_out_not_before_limit_and_keeps_events),
    CASE(tk_sig_tev_leaves_released_task_suspended_if_it_was_suspended),
    CASE(tk_sig_tev_in_alarm_handler_releases_task_after_handler_returns),
    CASE(tk_sta_tsk_starts_task_without_events_of_its_last_run),
};

TEST_SUITE_MAIN("task-event", s_cases, 5000)
