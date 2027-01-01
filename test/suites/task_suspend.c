/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The forced wait on the target: tk_sus_tsk() on a task that is ready, on a
// task that sleeps, and in a handler on the task it interrupted, and
// tk_rsm_tsk() and tk_frsm_tsk() that let the task go on. A task that is
// suspended does not run, however long the others sleep, until it is resumed,
// and one that sleeps when it is suspended is not made ready when its sleep
// ends. Every case ends the tasks it made.
//
// The order in which the calls check their arguments, the queues a task leaves
// or joins, the switches the calls ask for and the state of the tasks around
// are checked on the PC (test/host/test_task_suspend.c).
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
// suspended. Returns the alarm, which the case deletes.
static ID let_alarm_suspend_spinner(void) {
  s_handled = FALSE;
  s_entries = 0;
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
  return almid;
}

// The switch at the end of the handler goes to the next ready task, so the
// spinner makes no progress after the handler. The case cannot show that the
// call asks for that switch: the runner sleeps one tick at a time and asks for
// a switch in every tick too. The PC unit tests count the requests, and the
// last case of this suite looks at the switch before a tick can come.
static void tk_sus_tsk_in_alarm_handler_stops_task_it_interrupted(void) {
  const ID almid = let_alarm_suspend_spinner();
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
static _Alignas(16) UW s_stack[256 * TEST_STACK_SCALE];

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
  const ER result = tk_sus_tsk(tkmc_idle_id);
  if (result == E_OK) {
    TEST_ASSERT_EQUAL(E_OK, tk_rsm_tsk(tkmc_idle_id));
  }
  TEST_ASSERT_EQUAL(E_OBJ, result);
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, test_task_state(tkmc_idle_id));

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

// A task suspended twice stays suspended after the first call, so it does not
// run while the case sleeps, and runs after the second.
static void tk_rsm_tsk_undoes_one_request_at_a_time(void) {
  s_entries = 0;
  const ID id = test_spawn(spin, BEHIND_CASE, NULL);
  TEST_ASSERT_EQUAL(E_OK, tk_sus_tsk(id));
  TEST_ASSERT_EQUAL(E_OK, tk_sus_tsk(id));

  TEST_ASSERT_EQUAL(E_OK, tk_rsm_tsk(id));
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(DELAY_MS));
  TEST_ASSERT_EQUAL_UINT(0, s_entries);
  TEST_ASSERT_EQUAL_UINT(TTS_SUS, test_task_state(id));

  TEST_ASSERT_EQUAL(E_OK, tk_rsm_tsk(id));
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(DELAY_MS));
  TEST_ASSERT_EQUAL_UINT(1, s_entries);

  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(id));
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(id));
}

enum { NESTED_REQUESTS = 3 };

static void tk_frsm_tsk_undoes_every_request_at_once(void) {
  s_entries = 0;
  const ID id = test_spawn(spin, BEHIND_CASE, NULL);
  for (INT count = 0; count < NESTED_REQUESTS; ++count) {
    TEST_ASSERT_EQUAL_MESSAGE(E_OK, tk_sus_tsk(id), "a request to suspend");
  }

  TEST_ASSERT_EQUAL(E_OK, tk_frsm_tsk(id));
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(DELAY_MS));
  TEST_ASSERT_EQUAL_UINT(1, s_entries);
  T_RTSK state;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(id, &state));
  TEST_ASSERT_EQUAL_INT(0, state.suscnt);

  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(id));
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(id));
}

// The spinner goes on from where the handler stopped it: its counter continues,
// and it does not enter its function again.
static void tk_rsm_tsk_continues_task_suspended_in_alarm_handler(void) {
  const ID almid = let_alarm_suspend_spinner();
  TEST_ASSERT_EQUAL_UINT(1, s_entries);

  TEST_ASSERT_EQUAL(E_OK, tk_rsm_tsk(s_victim));
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(DELAY_MS));
  TEST_ASSERT_GREATER_THAN_UINT32(s_progress_in_handler, s_progress);
  TEST_ASSERT_EQUAL_UINT(1, s_entries);

  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(s_victim));
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(s_victim));
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(almid));
}

static volatile ER s_rsm_result;
static volatile ER s_frsm_result;

static void resume_victim(void *exinf) {
  (void)exinf;
  s_rsm_result = tk_rsm_tsk(s_victim);
  s_frsm_result = tk_frsm_tsk(s_victim);
  s_handled = TRUE;
}

// A handler may suspend the task it interrupted but may not resume a task.
static void tk_rsm_tsk_and_tk_frsm_tsk_refuse_calls_from_alarm_handler(void) {
  s_handled = FALSE;
  s_entries = 0;
  s_rsm_result = E_SYS;
  s_frsm_result = E_SYS;
  s_victim = test_spawn(spin, BEHIND_CASE, NULL);
  TEST_ASSERT_EQUAL(E_OK, tk_sus_tsk(s_victim));
  const ID almid = tk_cre_alm(
      &(T_CALM){.exinf = NULL, .almatr = TA_HLNG, .almhdr = (FP)resume_victim});
  TEST_ASSERT_GREATER_THAN(0, almid);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, ALARM_MS));

  TEST_ASSERT_EQUAL(E_TMOUT, tk_slp_tsk(LIMIT_MS));
  TEST_ASSERT_TRUE(s_handled);
  TEST_ASSERT_EQUAL(E_CTX, s_rsm_result);
  TEST_ASSERT_EQUAL(E_CTX, s_frsm_result);
  TEST_ASSERT_EQUAL_UINT(0, s_entries);
  T_RTSK state;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(s_victim, &state));
  TEST_ASSERT_EQUAL_UINT(TTS_SUS, state.tskstat);
  TEST_ASSERT_EQUAL_INT(1, state.suscnt);

  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(s_victim));
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(s_victim));
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(almid));
}

// The two calls take an ID and nothing else, so one list serves both.
static const struct {
  const char *name;
  ER (*call)(ID);
} s_resumes[] = {{"tk_rsm_tsk", tk_rsm_tsk}, {"tk_frsm_tsk", tk_frsm_tsk}};

// What a task is told when it resumes what is not suspended: its own ID and
// TSK_SELF, a dormant task and a ready one are E_OBJ, an ID out of range E_ID,
// and a task that does not exist E_NOEXS. The ready task stays ready.
static void
tk_rsm_tsk_and_tk_frsm_tsk_refuse_bad_calls_and_change_nothing(void) {
  const ID unused = CFN_MAX_TSKID;
  T_RTSK state;
  TEST_ASSERT_EQUAL(E_NOEXS, tk_ref_tsk(unused, &state));
  const ID dormant = create_dormant_task();
  const ID ready = test_spawn(spin, BEHIND_CASE, NULL);

  for (UINT i = 0; i < sizeof(s_resumes) / sizeof(s_resumes[0]); ++i) {
    const char *name = s_resumes[i].name;
    ER (*const call)(ID) = s_resumes[i].call;
    TEST_ASSERT_EQUAL_MESSAGE(E_OBJ, call(TSK_SELF), name);
    TEST_ASSERT_EQUAL_MESSAGE(E_OBJ, call(own_id()), name);
    TEST_ASSERT_EQUAL_MESSAGE(E_ID, call(-1), name);
    TEST_ASSERT_EQUAL_MESSAGE(E_ID, call(CFN_MAX_TSKID + 1), name);
    TEST_ASSERT_EQUAL_MESSAGE(E_NOEXS, call(unused), name);
    TEST_ASSERT_EQUAL_MESSAGE(E_OBJ, call(dormant), name);
    TEST_ASSERT_EQUAL_MESSAGE(E_OBJ, call(ready), name);
  }
  TEST_ASSERT_EQUAL_UINT(TTS_DMT, test_task_state(dormant));
  TEST_ASSERT_EQUAL_UINT(TTS_RDY, test_task_state(ready));
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(ready, &state));
  TEST_ASSERT_EQUAL_INT(0, state.suscnt);

  TEST_ASSERT_EQUAL(E_OK, tk_ter_tsk(ready));
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(ready));
  TEST_ASSERT_EQUAL(E_OK, tk_del_tsk(dormant));
}

static volatile BOOL s_after_start;

// Runs while the case is out. It sees the case suspended, resumes it, and finds
// that the case has run again by the time tk_rsm_tsk() returns.
static void resume_case(void *arg) {
  (void)arg;
  T_RTSK seen;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(s_victim, &seen));
  TEST_ASSERT_EQUAL_UINT(TTS_SUS, seen.tskstat);
  TEST_ASSERT_FALSE(s_after_start);

  TEST_ASSERT_EQUAL(E_OK, tk_rsm_tsk(s_victim));
  TEST_ASSERT_TRUE(s_after_start);
  test_checkpoint();
}

// tk_sta_alm() with a time of 0 calls the handler at once, on the stack of the
// case, so the case is the task the handler interrupts. The handler suspends
// it: it stops before its next statement, and the child, which has a lower
// priority, runs. The case outranks the child, so it runs again as soon as the
// child resumes it. The checks follow the calls with no wait between them, so
// the tick of the runner, which makes a switch every time, has no time to hide
// a request that the kernel left out.
static void tk_sus_tsk_and_tk_rsm_tsk_stop_and_restart_task_at_once(void) {
  s_handled = FALSE;
  s_after_start = FALSE;
  s_interrupted = 0;
  s_suspend_result = E_SYS;
  s_seen_state = 0;
  s_victim = own_id();
  test_spawn(resume_case, BEHIND_CASE, NULL);
  const ID almid =
      tk_cre_alm(&(T_CALM){.exinf = NULL,
                           .almatr = TA_HLNG,
                           .almhdr = (FP)suspend_interrupted_task});
  TEST_ASSERT_GREATER_THAN(0, almid);

  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, 0));
  s_after_start = TRUE;
  test_join_expect(1);

  TEST_ASSERT_TRUE(s_handled);
  TEST_ASSERT_EQUAL_INT(s_victim, s_interrupted);
  TEST_ASSERT_EQUAL(E_OK, s_suspend_result);
  TEST_ASSERT_EQUAL_UINT(TTS_SUS, s_seen_state);
  T_RTSK state;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(TSK_SELF, &state));
  TEST_ASSERT_EQUAL_UINT(TTS_RUN, state.tskstat);
  TEST_ASSERT_EQUAL_INT(0, state.suscnt);

  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(almid));
}

static volatile TMO s_sleep_limit;
static volatile ER s_sleep_result;
static volatile BOOL s_woke;

// Sleeps for the limit, and records how the sleep ended.
static void sleep_and_record(void *arg) {
  (void)arg;
  s_sleep_result = tk_slp_tsk(s_sleep_limit);
  s_woke = TRUE;
}

// A child that sleeps, suspended while it sleeps. The case waits first, so that
// the child, which has a lower priority, runs and begins to sleep.
static ID suspend_sleeper(TMO limit) {
  s_woke = FALSE;
  s_sleep_result = E_SYS;
  s_sleep_limit = limit;
  const ID id = test_spawn(sleep_and_record, BEHIND_CASE, NULL);
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(DELAY_MS));
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, test_task_state(id));
  TEST_ASSERT_EQUAL(E_OK, tk_sus_tsk(id));
  TEST_ASSERT_EQUAL_UINT(TTS_WAS, test_task_state(id));
  return id;
}

// The wakeup ends the wait of the sleeper, which is then suspended and not
// ready: it does not run, however long the case sleeps, until it is resumed. It
// returns from tk_slp_tsk() with the result of the wakeup.
static void
tk_wup_tsk_ends_wait_of_suspended_sleeper_and_task_stays_suspended(void) {
  const ID id = suspend_sleeper(TMO_FEVR);

  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(id));
  TEST_ASSERT_EQUAL_UINT(TTS_SUS, test_task_state(id));
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(DELAY_MS));
  TEST_ASSERT_FALSE(s_woke);
  TEST_ASSERT_EQUAL_UINT(TTS_SUS, test_task_state(id));

  TEST_ASSERT_EQUAL(E_OK, tk_rsm_tsk(id));
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(DELAY_MS));
  TEST_ASSERT_TRUE(s_woke);
  TEST_ASSERT_EQUAL(E_OK, s_sleep_result);
}

// The time limit passes while the sleeper is suspended, with the same result
// for the task: it stays suspended, and tk_slp_tsk() returns E_TMOUT once it is
// resumed.
static void
tk_slp_tsk_time_limit_passes_for_suspended_sleeper_and_task_stays_suspended(
    void) {
  const ID id = suspend_sleeper(LIMIT_MS);

  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(LIMIT_MS + DELAY_MS));
  TEST_ASSERT_EQUAL_UINT(TTS_SUS, test_task_state(id));
  TEST_ASSERT_FALSE(s_woke);

  TEST_ASSERT_EQUAL(E_OK, tk_rsm_tsk(id));
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(DELAY_MS));
  TEST_ASSERT_TRUE(s_woke);
  TEST_ASSERT_EQUAL(E_TMOUT, s_sleep_result);
}

// A resume that comes before the wait has ended gives the wait back: the
// sleeper goes on sleeping, and a wakeup that comes later ends the sleep.
static void tk_rsm_tsk_returns_suspended_sleeper_to_sleep(void) {
  const ID id = suspend_sleeper(TMO_FEVR);

  TEST_ASSERT_EQUAL(E_OK, tk_rsm_tsk(id));
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, test_task_state(id));
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(DELAY_MS));
  TEST_ASSERT_FALSE(s_woke);

  TEST_ASSERT_EQUAL(E_OK, tk_wup_tsk(id));
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(DELAY_MS));
  TEST_ASSERT_TRUE(s_woke);
  TEST_ASSERT_EQUAL(E_OK, s_sleep_result);
}

static const test_case_t s_cases[] = {
    CASE(tk_sus_tsk_keeps_ready_task_from_running),
    CASE(tk_sus_tsk_in_alarm_handler_stops_task_it_interrupted),
    CASE(tk_sus_tsk_refuses_bad_calls_and_changes_nothing),
    CASE(tk_sus_tsk_refuses_request_beyond_nesting_limit),
    CASE(tk_rsm_tsk_undoes_one_request_at_a_time),
    CASE(tk_frsm_tsk_undoes_every_request_at_once),
    CASE(tk_rsm_tsk_continues_task_suspended_in_alarm_handler),
    CASE(tk_rsm_tsk_and_tk_frsm_tsk_refuse_calls_from_alarm_handler),
    CASE(tk_rsm_tsk_and_tk_frsm_tsk_refuse_bad_calls_and_change_nothing),
    CASE(tk_sus_tsk_and_tk_rsm_tsk_stop_and_restart_task_at_once),
    CASE(tk_wup_tsk_ends_wait_of_suspended_sleeper_and_task_stays_suspended),
    CASE(
        tk_slp_tsk_time_limit_passes_for_suspended_sleeper_and_task_stays_suspended),
    CASE(tk_rsm_tsk_returns_suspended_sleeper_to_sleep),
};

TEST_SUITE_MAIN("task-suspend", s_cases, 5000)
