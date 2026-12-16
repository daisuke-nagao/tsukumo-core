/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Task events on the target: what tk_wai_tev() gives a task whose wait
// tk_sig_tev() ends, and which events the task keeps. The PC cannot check the
// value: its fake schedule() never runs a task on after a wake-up. The order of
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

static const test_case_t s_cases[] = {
    CASE(tk_wai_tev_returns_events_at_release_and_leaves_unawaited_events_set),
};

TEST_SUITE_MAIN("task-event", s_cases, 5000)
