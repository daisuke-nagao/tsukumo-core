/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The forced wait on the target: tk_sus_tsk() on a task that is ready, and in a
// handler on the task it interrupted. A task that is suspended does not run
// again, however long the others sleep. Every case ends the tasks it suspended,
// as nothing resumes them yet.
//
// The order in which the calls check their arguments, the queues a task leaves
// and the state of the tasks around are checked on the PC
// (test/host/test_task_suspend.c).
//
// The suite also runs on the host clock, so a time is only waited for, never
// measured.

#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"
#include "task.h"

enum { BEHIND_CASE = 6, DELAY_MS = 20, LIMIT_MS = 100, ALARM_MS = 10 };
_Static_assert(BEHIND_CASE > TEST_CASE_PRIORITY,
               "this child runs only while the case blocks");

// The kernel's limit on nested forced-wait requests (TK_SUSPEND_MAXCNT),
// written out on purpose: a test that used the constant would pass whatever its
// value.
enum { SUSPEND_LIMIT = 4095 };

static ID own_id(void) { return (ID)(current - tkmc_tcbs) + 1; }

static volatile UINT s_entries;
static volatile UW s_progress;

static void spin(void *arg) {
  (void)arg;
  ++s_entries;
  for (;;) {
    ++s_progress;
  }
}

// The child is ready, and would run as soon as the case blocks. Suspended, it
// does not run, however long the case sleeps.
static void tk_sus_tsk_keeps_ready_task_from_running(void) {
  s_entries = 0;
  const ID id = test_spawn(spin, BEHIND_CASE, NULL);
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, test_task_state(id));

  TEST_ASSERT_EQUAL(E_OK, tk_sus_tsk(id));
  TEST_ASSERT_EQUAL_UINT(TTS_SUS, test_task_state(id));
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(DELAY_MS));
  TEST_ASSERT_EQUAL_UINT(0, s_entries);
  TEST_ASSERT_EQUAL_UINT(TTS_SUS, test_task_state(id));

  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(id));
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(id));
}

static volatile BOOL s_handled;
static volatile ID s_victim;
static volatile ID s_interrupted;
static volatile ER s_suspend_result;
static volatile UINT s_seen_state;
static volatile UW s_progress_in_handler;

static void suspend_interrupted_task(void *exinf) {
  (void)exinf;
  s_interrupted = (ID)(current - tkmc_tcbs) + 1;
  s_suspend_result = tk_sus_tsk(s_victim);
  T_RTSK seen;
  if (tk_ref_tsk(s_victim, &seen) == E_OK) {
    s_seen_state = seen.tskstat;
  }
  s_progress_in_handler = s_progress;
  s_handled = TRUE;
}

// The case sleeps, so the spinner runs and the alarm handler interrupts it. The
// handler suspends the spinner, which is the running task, and sees it as
// suspended. The switch at the end of the handler goes to the next ready task,
// so the spinner makes no progress after the handler. The case cannot show that
// the call asks for that switch: the runner sleeps one tick at a time and asks
// for a switch in every tick too. The PC unit tests count the requests.
static void tk_sus_tsk_in_alarm_handler_stops_task_it_interrupted(void) {
  s_handled = FALSE;
  s_progress = 0;
  s_interrupted = 0;
  s_suspend_result = E_SYS;
  s_seen_state = 0;
  s_victim = test_spawn(spin, BEHIND_CASE, NULL);
  const ID almid =
      tk_cre_alm(&(T_CALM){.exinf = NULL,
                           .almatr = TA_HLNG,
                           .almhdr = (FP)suspend_interrupted_task});
  TEST_ASSERT_GREATER_THAN(0, almid);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, ALARM_MS));

  TEST_ASSERT_EQUAL(E_TMOUT, tk_slp_tsk(LIMIT_MS));
  TEST_ASSERT_TRUE(s_handled);
  TEST_ASSERT_EQUAL_INT(s_victim, s_interrupted);
  TEST_ASSERT_EQUAL(E_OK, s_suspend_result);
  TEST_ASSERT_EQUAL_UINT(TTS_SUS, s_seen_state);
  T_RTSK state;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(s_victim, &state));
  TEST_ASSERT_EQUAL_UINT(TTS_SUS, state.tskstat);
  TEST_ASSERT_EQUAL_INT(1, state.suscnt);
  TEST_ASSERT_GREATER_THAN_UINT32(0, s_progress_in_handler);
  TEST_ASSERT_EQUAL_UINT32(s_progress_in_handler, s_progress);

  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(s_victim));
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(s_victim));
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(almid));
}

// A task for the case that creates one itself, which never starts it.
static _Alignas(16) UW s_stack[256];

static void never_started(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
}

static ID create_dormant_task(void) {
  const ID id = tk_cre_tsk(&(T_CTSK){.exinf = NULL,
                                     .tskatr = TA_HLNG | TA_USERBUF,
                                     .task = (FP)never_started,
                                     .itskpri = BEHIND_CASE,
                                     .stksz = sizeof(s_stack),
                                     .bufptr = s_stack});
  TEST_ASSERT_GREATER_THAN(0, id);
  return id;
}

// What a task is told when it asks for what is not allowed: its own ID and
// TSK_SELF are E_OBJ, an ID out of range E_ID, a task that does not exist
// E_NOEXS, and a dormant task E_OBJ. The caller goes on running, so it was not
// suspended.
static void tk_sus_tsk_refuses_bad_calls_and_changes_nothing(void) {
  const ID unused = CFN_MAX_TSKID;
  T_RTSK state;
  TEST_ASSERT_EQUAL(E_NOEXS, tk_ref_tsk(unused, &state));
  const ID dormant = create_dormant_task();

  TEST_ASSERT_EQUAL(E_OBJ, tk_sus_tsk(TSK_SELF));
  TEST_ASSERT_EQUAL(E_OBJ, tk_sus_tsk(own_id()));
  TEST_ASSERT_EQUAL(E_ID, tk_sus_tsk(-1));
  TEST_ASSERT_EQUAL(E_ID, tk_sus_tsk(CFN_MAX_TSKID + 1));
  TEST_ASSERT_EQUAL(E_NOEXS, tk_sus_tsk(unused));
  TEST_ASSERT_EQUAL(E_OBJ, tk_sus_tsk(dormant));
  TEST_ASSERT_EQUAL_UINT(TTS_DMT, test_task_state(dormant));
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(TSK_SELF, &state));
  TEST_ASSERT_EQUAL_UINT(TTS_RUN, state.tskstat);
  TEST_ASSERT_EQUAL_INT(0, state.suscnt);

  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(dormant));
}

// Each call adds a request, up to the limit. The one past it is refused, and
// the task keeps the requests it has.
static void tk_sus_tsk_refuses_request_beyond_nesting_limit(void) {
  const ID id = test_spawn(spin, BEHIND_CASE, NULL);
  for (INT count = 1; count <= SUSPEND_LIMIT; ++count) {
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_sus_tsk(id),
                              "a request within the limit");
  }

  TEST_ASSERT_EQUAL(E_QOVR, tk_sus_tsk(id));
  T_RTSK state;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(id, &state));
  TEST_ASSERT_EQUAL_UINT(TTS_SUS, state.tskstat);
  TEST_ASSERT_EQUAL_INT(SUSPEND_LIMIT, state.suscnt);

  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(id));
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(id));
}

static const test_case_t s_cases[] = {
    CASE(tk_sus_tsk_keeps_ready_task_from_running),
    CASE(tk_sus_tsk_in_alarm_handler_stops_task_it_interrupted),
    CASE(tk_sus_tsk_refuses_bad_calls_and_changes_nothing),
    CASE(tk_sus_tsk_refuses_request_beyond_nesting_limit),
};

TEST_SUITE_MAIN("task-suspend", s_cases, 5000)
