/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Task events on the target: what tk_wai_tev() gives a task whose wait ends, by
// tk_sig_tev(), by tk_rel_wai() or by its time limit, and which events the task
// keeps. The PC cannot check the value: its fake schedule() never runs a task
// on after a wake-up. The order of the checks, the queues and the task states
// are checked on the PC (test/host/test_task_event.c). Every case ends the
// tasks it made.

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

// After its wait the child only records: the case checks what it recorded.
static void set_events_wait_and_record(void *arg) {
  const release_row_t *row = arg;
  TEST_ASSERT_EQUAL(E_OK, send_events(TSK_SELF, row->pending));
  s_result = tk_wai_tev(row->waiptn, WAIT_LIMIT_MS);
  T_RTSK own;
  s_left = tk_ref_tsk(TSK_SELF, &own) == E_OK ? own.tskevent : RESULT_UNSET;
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

static const test_case_t s_cases[] = {
    CASE(tk_wai_tev_returns_events_at_release_and_leaves_unawaited_events_set),
    CASE(tk_wai_tev_returns_e_rlwai_after_tk_rel_wai_and_keeps_events),
    CASE(tk_wai_tev_times_out_not_before_limit_and_keeps_events),
    CASE(tk_sig_tev_leaves_released_task_suspended_if_it_was_suspended),
};

TEST_SUITE_MAIN("task-event", s_cases, 5000)
