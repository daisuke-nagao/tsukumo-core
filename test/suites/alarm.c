/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Alarm handlers on the target: the real timer trap calls a started handler
// once, no earlier than its time, in the task-independent portion with
// interrupts off, and the alarm is stopped by then; a task it wakes runs only
// after the handler returns; a time of 0 calls the handler inside tk_sta_alm()
// the same way; a stopped, deleted or never started alarm is not called;
// tk_cre_alm() and tk_del_alm() are refused with E_CTX in a handler;
// tk_ref_alm() reports the state and the time left from a task and from the
// handler; a handler starts itself again and stops another alarm; tk_sta_alm()
// replaces the time of a started alarm; a start made while ticks are pending
// counts them.
// The exact schedule is checked by the PC unit tests (test_alarm.c).
//
// The suite also runs on the host clock, so counts are checked as ranges. A run
// of calls that must finish before an alarm comes due is made with interrupts
// off, so that a stalled host cannot take a timer interrupt in between.

#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "runner.h"

enum { CHILD_PRIORITY = 2, ALARM_MS = 50, WATCH_MS = 300 };
_Static_assert(CHILD_PRIORITY < TEST_CASE_PRIORITY,
               "the woken child must preempt the case");

// A failed assert ends the case where it stands, so a run of calls made with
// interrupts off notes the first error here instead, and the case checks it
// after interrupts are on again.
static ER s_first_error;

static void note(ER result) {
  if (s_first_error == E_OK) {
    s_first_error = result;
  }
}

static volatile UINT s_calls;
static volatile BOOL s_all_in_isr;
static volatile BOOL s_any_irq_on;
static void *volatile s_exinf;
static volatile UW s_call_mtime;

static void reset_record(void) {
  s_calls = 0;
  s_all_in_isr = TRUE;
  s_any_irq_on = FALSE;
  s_exinf = NULL;
  s_call_mtime = 0;
}

static void record(void *exinf) {
  s_calls = s_calls + 1;
  s_exinf = exinf;
  s_call_mtime = test_mtime();
  if (!tkmc_in_isr()) {
    s_all_in_isr = FALSE;
  }
  if (test_irq_enabled()) {
    s_any_irq_on = TRUE;
  }
}

static ID create_with(FP handler, void *exinf) {
  CONST T_CALM pk = {.exinf = exinf, .almatr = TA_HLNG, .almhdr = handler};
  const ID almid = tk_cre_alm(&pk);
  TEST_ASSERT_GREATER_THAN(0, almid);
  return almid;
}

static ID create(FP handler) { return create_with(handler, (void *)0x5a5a); }

static void check_record(void) {
  TEST_ASSERT_EQUAL_PTR((void *)0x5a5a, s_exinf);
  TEST_ASSERT_TRUE_MESSAGE(s_all_in_isr, "a handler ran outside an ISR");
  TEST_ASSERT_FALSE_MESSAGE(s_any_irq_on, "a handler ran with interrupts on");
}

// The time of the call counts from the operating time at the start, and the due
// time has one tick added, so the call comes more than almtim after the start
// however the start falls in a tick; a stalled host makes it later, not
// earlier.
static void check_not_before_time(UW started_at, RELTIM almtim) {
  TEST_ASSERT_TRUE_MESSAGE((UW)(s_call_mtime - started_at) >=
                               almtim * TEST_MTIME_PER_MS,
                           "the handler was called before its time");
}

static void alarm_handler_runs_once_in_timer_trap_after_its_time(void) {
  reset_record();
  const ID almid = create((FP)record);
  // From mid-tick, a call one tick too early is half a tick short of the time.
  test_mtime_mid_tick();
  const UW started_at = test_mtime();
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, ALARM_MS));
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_calls >= 1, 1000));
  check_not_before_time(started_at, ALARM_MS);
  check_record();

  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(WATCH_MS));
  TEST_ASSERT_EQUAL_UINT_MESSAGE(1, s_calls, "the handler was called again");
  T_RALM ralm = {.lfttim = 77, .almstat = 0x55};
  TEST_ASSERT_EQUAL(E_OK, tk_ref_alm(almid, &ralm));
  TEST_ASSERT_EQUAL_UINT_MESSAGE(TALM_STP, ralm.almstat,
                                 "the alarm stayed started after its call");
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(almid));
}

static void stopped_deleted_and_never_started_alarms_are_not_called(void) {
  reset_record();
  const ID stopped = create((FP)record);
  const ID deleted = create((FP)record);
  const ID never_started = create((FP)record);
  s_first_error = E_OK;
  UINT intsts;
  DI(intsts);
  note(tk_sta_alm(stopped, ALARM_MS));
  note(tk_sta_alm(deleted, ALARM_MS));
  note(tk_stp_alm(stopped));
  note(tk_del_alm(deleted));
  EI(intsts);
  TEST_ASSERT_EQUAL(E_OK, s_first_error);
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(WATCH_MS));
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(stopped));
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(never_started));
  TEST_ASSERT_EQUAL_UINT(0, s_calls);
}

// The child sleeps; the handler wakes it and then marks that it has returned.
// The child runs only after the handler is done (delayed dispatch), both from
// the timer trap and from the call inside tk_sta_alm().
static ID s_child;
static volatile BOOL s_handler_done;
static volatile BOOL s_child_saw_done;
static volatile ER s_wakeup_result;

static void wake_child(void *exinf) {
  (void)exinf;
  s_handler_done = FALSE;
  s_wakeup_result = tk_wup_tsk(s_child);
  s_handler_done = TRUE;
}

static void sleeping_child(void *arg) {
  (void)arg;
  TEST_ASSERT_EQUAL(E_OK, tk_slp_tsk(TMO_FEVR));
  s_child_saw_done = s_handler_done;
  test_checkpoint();
}

static void check_delayed_dispatch(RELTIM almtim) {
  s_child_saw_done = FALSE;
  s_wakeup_result = E_SYS;
  s_child = test_spawn(sleeping_child, CHILD_PRIORITY, NULL);
  const ID almid = create((FP)wake_child);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, almtim));
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(almid));
  TEST_ASSERT_EQUAL(E_OK, s_wakeup_result);
  TEST_ASSERT_TRUE_MESSAGE(s_child_saw_done,
                           "the woken task ran before the handler returned");
}

static void alarm_handler_wakeup_waits_until_timer_handler_returns(void) {
  check_delayed_dispatch(ALARM_MS);
}

static void tk_sta_alm_calls_zero_time_handler_before_return_as_isr(void) {
  reset_record();
  const ID almid = create((FP)record);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, 0));
  TEST_ASSERT_EQUAL_UINT(1, s_calls);
  check_record();
  TEST_ASSERT_FALSE(tkmc_in_isr());
  TEST_ASSERT_TRUE(test_irq_enabled());
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(WATCH_MS));
  TEST_ASSERT_EQUAL_UINT_MESSAGE(1, s_calls, "the handler was called again");
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(almid));

  check_delayed_dispatch(0);
}

// tk_cre_alm() and tk_del_alm() from a handler: refused, with nothing made or
// removed.
static volatile ER s_created, s_deleted;
static volatile BOOL s_refusals_done;

static void create_and_delete(void *exinf) {
  CONST T_CALM pk = {.almatr = TA_HLNG, .almhdr = (FP)record};
  s_created = tk_cre_alm(&pk);
  s_deleted = tk_del_alm((ID)(UW)exinf);
  s_refusals_done = TRUE;
}

static void alarm_create_and_delete_are_refused_in_handler(void) {
  s_refusals_done = FALSE;
  s_created = E_SYS;
  s_deleted = E_SYS;
  const ID almid = create_with((FP)create_and_delete, (void *)1);
  TEST_ASSERT_EQUAL(1, almid); // The handler deletes the ID in exinf.
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, 10));
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_refusals_done, 1000));
  TEST_ASSERT_EQUAL(E_CTX, s_created);
  TEST_ASSERT_EQUAL(E_CTX, s_deleted);
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(almid));
  TEST_ASSERT_EQUAL(E_NOEXS, tk_del_alm(2));
}

// A handler that starts its own alarm again from the timer trap is called
// again, until it stops doing so.
static ID s_self;
static volatile ER s_restart_result;

static void restart_until_third_call(void *exinf) {
  record(exinf);
  if (s_calls < 3) {
    const ER result = tk_sta_alm(s_self, 10);
    if (result != E_OK) {
      s_restart_result = result;
    }
  }
}

static void alarm_handler_starts_itself_again_from_timer_trap(void) {
  reset_record();
  s_restart_result = E_OK;
  s_self = create((FP)restart_until_third_call);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(s_self, 10));
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_calls >= 3, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(WATCH_MS));
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(s_self));
  TEST_ASSERT_EQUAL(E_OK, s_restart_result);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(3, s_calls, "a stopped alarm was called");
  check_record();
}

// A handler in the timer trap stops another alarm that is due later. The
// stopper is started first, with the shorter time, and both starts are made
// with interrupts off, so the target is never due before the stopper whatever
// time a stalled host takes between the starts. The stopper is created first,
// so it has the lower ID: it stops the target before the scan reaches it even
// when a stalled host makes both due in the same tick.
static ID s_target;
static volatile BOOL s_stopper_done;
static volatile ER s_stop_result;

static void stop_target(void *exinf) {
  (void)exinf;
  s_stop_result = tk_stp_alm(s_target);
  s_stopper_done = TRUE;
}

static void alarm_handler_stops_another_alarm_from_timer_trap(void) {
  reset_record();
  s_stopper_done = FALSE;
  s_stop_result = E_SYS;
  const ID stopper = create((FP)stop_target);
  s_target = create((FP)record);
  s_first_error = E_OK;
  UINT intsts;
  DI(intsts);
  note(tk_sta_alm(stopper, 10));
  note(tk_sta_alm(s_target, ALARM_MS));
  EI(intsts);
  TEST_ASSERT_EQUAL(E_OK, s_first_error);
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_stopper_done, 1000));
  T_RALM ralm = {.lfttim = 77, .almstat = 0x55};
  const ER ref_result = tk_ref_alm(s_target, &ralm);
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(WATCH_MS));
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(stopper));
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(s_target));
  TEST_ASSERT_EQUAL(E_OK, s_stop_result);
  TEST_ASSERT_EQUAL(E_OK, ref_result);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(TALM_STP, ralm.almstat,
                                 "the alarm was still started");
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, s_calls, "the stopped alarm was called");
}

// tk_ref_alm() from a task and from the handler itself in the timer trap. A
// stalled host can make a tick pending or an interrupt late, which shortens
// the time left until the due time passes, so the checks leave a second of
// margin.
static volatile ER s_ref_result;
static T_RALM s_ref_in_handler;

static void refer_to_itself(void *exinf) {
  record(exinf);
  s_ref_result = tk_ref_alm(s_self, &s_ref_in_handler);
}

static void tk_ref_alm_reports_state_and_time_left_in_task_and_handler(void) {
  reset_record();
  test_mtime_mid_tick();
  const ID almid = create((FP)record);
  T_RALM ralm = {.exinf = NULL, .lfttim = 77, .almstat = 0x55};
  TEST_ASSERT_EQUAL(E_OK, tk_ref_alm(almid, &ralm));
  TEST_ASSERT_EQUAL_PTR((void *)0x5a5a, ralm.exinf);
  TEST_ASSERT_EQUAL_UINT(TALM_STP, ralm.almstat);
  TEST_ASSERT_EQUAL_UINT(0, ralm.lfttim);

  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, 10000));
  TEST_ASSERT_EQUAL(E_OK, tk_ref_alm(almid, &ralm));
  TEST_ASSERT_EQUAL_UINT(TALM_STA, ralm.almstat);
  TEST_ASSERT_TRUE_MESSAGE(ralm.lfttim <= 10000 && ralm.lfttim >= 9000,
                           "the time left is not the time given");
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(200));
  TEST_ASSERT_EQUAL(E_OK, tk_ref_alm(almid, &ralm));
  TEST_ASSERT_TRUE_MESSAGE(ralm.lfttim <= 9800,
                           "the time left did not go down");
  TEST_ASSERT_EQUAL(E_OK, tk_stp_alm(almid));
  TEST_ASSERT_EQUAL(E_OK, tk_ref_alm(almid, &ralm));
  TEST_ASSERT_EQUAL_UINT(TALM_STP, ralm.almstat);
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(almid));

  s_ref_result = E_SYS;
  s_ref_in_handler = (T_RALM){.lfttim = 77, .almstat = 0x55};
  s_self = create((FP)refer_to_itself);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(s_self, 20));
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_calls >= 1, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(s_self));
  TEST_ASSERT_EQUAL(E_OK, s_ref_result);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(TALM_STP, s_ref_in_handler.almstat,
                                 "the handler saw its alarm started");
  TEST_ASSERT_EQUAL_UINT(0, s_ref_in_handler.lfttim);
  check_record();
}

// A second start with another time replaces the first, whichever is longer.
// The four starts are made with interrupts off, so that a stalled host cannot
// let `later` come due before its time is replaced.
static volatile UINT s_counts[2];

// exinf is the index of the counter.
static void count_calls(void *exinf) {
  const UW index = (UW)exinf;
  s_counts[index] = s_counts[index] + 1;
}

static void tk_sta_alm_replaces_the_time_of_a_started_alarm(void) {
  s_counts[0] = 0;
  s_counts[1] = 0;
  const ID sooner = create_with((FP)count_calls, (void *)0);
  const ID later = create_with((FP)count_calls, (void *)1);
  s_first_error = E_OK;
  UINT intsts;
  DI(intsts);
  note(tk_sta_alm(sooner, 10000));
  note(tk_sta_alm(later, ALARM_MS));
  note(tk_sta_alm(sooner, ALARM_MS));
  note(tk_sta_alm(later, 10000));
  EI(intsts);
  TEST_ASSERT_EQUAL(E_OK, s_first_error);
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_counts[0] >= 1, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(WATCH_MS));
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(sooner));
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(later));
  TEST_ASSERT_EQUAL_UINT_MESSAGE(1, s_counts[0],
                                 "the shorter time did not replace the longer");
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, s_counts[1],
                                 "the longer time did not replace the shorter");
}

// A task keeps interrupts disabled for 100 ms, so that ticks are pending when
// it starts the alarm: the time counts from the operating time with those
// ticks, so the handler is not called for the time that passed before the
// start, at the first interrupt after interrupts are enabled again.
static void tk_sta_alm_counts_ticks_that_are_pending(void) {
  reset_record();
  const ID almid = create((FP)record);
  SYSTIM before, now;
  TEST_ASSERT_EQUAL(E_OK, tk_get_otm(&before));
  UINT intsts;
  DI(intsts);
  ER otm_result;
  do {
    otm_result = tk_get_otm(&now);
  } while (otm_result == E_OK && now.lo - before.lo < 100);
  const UW started_at = test_mtime();
  const ER start_result = tk_sta_alm(almid, ALARM_MS);
  EI(intsts);
  TEST_ASSERT_EQUAL(E_OK, otm_result);
  TEST_ASSERT_EQUAL(E_OK, start_result);
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_calls >= 1, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(almid));
  check_not_before_time(started_at, ALARM_MS);
  check_record();
}

static const test_case_t s_cases[] = {
    CASE(alarm_handler_runs_once_in_timer_trap_after_its_time),
    CASE(stopped_deleted_and_never_started_alarms_are_not_called),
    CASE(alarm_handler_wakeup_waits_until_timer_handler_returns),
    CASE(tk_sta_alm_calls_zero_time_handler_before_return_as_isr),
    CASE(alarm_create_and_delete_are_refused_in_handler),
    CASE(alarm_handler_starts_itself_again_from_timer_trap),
    CASE(alarm_handler_stops_another_alarm_from_timer_trap),
    CASE(tk_ref_alm_reports_state_and_time_left_in_task_and_handler),
    CASE(tk_sta_alm_replaces_the_time_of_a_started_alarm),
    CASE(tk_sta_alm_counts_ticks_that_are_pending),
};

TEST_SUITE_MAIN("alarm", s_cases, 5000)
