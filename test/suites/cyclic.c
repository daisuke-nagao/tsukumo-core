/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Cyclic handlers on the target: the real timer trap calls a started handler
// every cycle, in the task-independent portion with interrupts off, and a task
// it wakes runs only after the handler returns; a handler created with TA_STA
// and a phase of 0 is called inside tk_cre_cyc() the same way; a deleted one
// is not called again; one that stops itself is not called until a task
// starts it again; tk_cre_cyc() and tk_del_cyc() refuse a handler with E_CTX;
// tk_ref_cyc() reports the time left from a task and from the handler; a
// handler starts another; tk_sta_cyc() keeps the phase only with TA_PHS, and
// does not call a handler for a time that passed while it was stopped.
// The exact schedule is checked by the PC unit tests (test_cyclic.c).
//
// The suite also runs on the host clock, so counts are checked as ranges.

#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "runner.h"

enum { CHILD_PRIORITY = 2, CYCLE_MS = 30, PHASE_MS = 20, WATCH_MS = 300 };
_Static_assert(CHILD_PRIORITY < TEST_CASE_PRIORITY,
               "the woken child must preempt the case");

static volatile UINT s_calls;
static volatile BOOL s_all_in_isr;
static volatile BOOL s_any_irq_on;
static void *volatile s_exinf;

static void reset_record(void) {
  s_calls = 0;
  s_all_in_isr = TRUE;
  s_any_irq_on = FALSE;
  s_exinf = NULL;
}

static void record(void *exinf) {
  s_calls = s_calls + 1;
  s_exinf = exinf;
  if (!tkmc_in_isr()) {
    s_all_in_isr = FALSE;
  }
  if (test_irq_enabled()) {
    s_any_irq_on = TRUE;
  }
}

static ID create(ATR cycatr, FP handler, RELTIM cyctim, RELTIM cycphs) {
  CONST T_CCYC pk = {.exinf = (void *)0x5a5a,
                     .cycatr = cycatr,
                     .cychdr = handler,
                     .cyctim = cyctim,
                     .cycphs = cycphs};
  const ID cycid = tk_cre_cyc(&pk);
  TEST_ASSERT_GREATER_THAN(0, cycid);
  return cycid;
}

static void check_record(void) {
  TEST_ASSERT_EQUAL_PTR((void *)0x5a5a, s_exinf);
  TEST_ASSERT_TRUE_MESSAGE(s_all_in_isr, "a handler ran outside an ISR");
  TEST_ASSERT_FALSE_MESSAGE(s_any_irq_on, "a handler ran with interrupts on");
}

// Counted from the operating time t at the creation, the handler is due at
// t + 30, t + 60, ... ms, so up to the operating time u after the deletion it
// is due at most (u - t) / 30 times, however long a stalled host made the
// delay. The delay ends at a tick at least WATCH_MS after t, and the trap
// of that tick calls the handler for each time due up to it before the task
// runs, so it is called at least WATCH_MS / 30 times.
static void cyclic_handler_runs_every_cycle_in_timer_trap(void) {
  reset_record();
  test_mtime_mid_tick();
  SYSTIM before, after;
  TEST_ASSERT_EQUAL(E_OK, tk_get_otm(&before));
  const ID cycid = create(TA_HLNG | TA_STA, (FP)record, CYCLE_MS, PHASE_MS);
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(WATCH_MS));
  TEST_ASSERT_EQUAL(E_OK, tk_del_cyc(cycid));
  TEST_ASSERT_EQUAL(E_OK, tk_get_otm(&after));
  const UINT calls = s_calls;
  TEST_ASSERT_TRUE_MESSAGE(calls >= WATCH_MS / CYCLE_MS,
                           "the handler missed a time");
  TEST_ASSERT_TRUE_MESSAGE(calls <= (after.lo - before.lo) / CYCLE_MS,
                           "the handler was called too often");
  check_record();

  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(100));
  TEST_ASSERT_EQUAL_UINT_MESSAGE(calls, s_calls,
                                 "a deleted handler was called");
}

static void cyclic_handler_without_ta_sta_is_not_called(void) {
  reset_record();
  const ID cycid = create(TA_HLNG, (FP)record, 10, 0);
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(100));
  TEST_ASSERT_EQUAL(E_OK, tk_del_cyc(cycid));
  TEST_ASSERT_EQUAL_UINT(0, s_calls);
}

// The child sleeps; the handler wakes it and then marks that it has returned.
// The child runs only after the handler is done (delayed dispatch), both from
// the timer trap and from the call inside tk_cre_cyc().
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

static void check_delayed_dispatch(RELTIM cycphs) {
  s_child_saw_done = FALSE;
  s_wakeup_result = E_SYS;
  s_child = test_spawn(sleeping_child, CHILD_PRIORITY, NULL);
  const ID cycid = create(TA_HLNG | TA_STA, (FP)wake_child, 1000, cycphs);
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_OK, tk_del_cyc(cycid));
  TEST_ASSERT_EQUAL(E_OK, s_wakeup_result);
  TEST_ASSERT_TRUE_MESSAGE(s_child_saw_done,
                           "the woken task ran before the handler returned");
}

static void cyclic_handler_wakeup_waits_until_timer_handler_returns(void) {
  check_delayed_dispatch(PHASE_MS);
}

static void tk_cre_cyc_calls_zero_phase_handler_before_return_as_isr(void) {
  reset_record();
  const ID cycid = create(TA_HLNG | TA_STA, (FP)record, 1000, 0);
  TEST_ASSERT_EQUAL_UINT(1, s_calls);
  check_record();
  TEST_ASSERT_FALSE(tkmc_in_isr());
  TEST_ASSERT_TRUE(test_irq_enabled());
  TEST_ASSERT_EQUAL(E_OK, tk_del_cyc(cycid));

  check_delayed_dispatch(0);
}

// tk_cre_cyc() and tk_del_cyc() from a handler: refused, with nothing made or
// removed.
static volatile ER s_created, s_deleted;
static volatile BOOL s_refusals_done;

static void create_and_delete(void *exinf) {
  if (s_refusals_done) {
    return;
  }
  CONST T_CCYC pk = {.cycatr = TA_HLNG, .cychdr = (FP)record, .cyctim = 10};
  s_created = tk_cre_cyc(&pk);
  s_deleted = tk_del_cyc((ID)(UW)exinf);
  s_refusals_done = TRUE;
}

static void cyclic_create_and_delete_are_refused_in_handler(void) {
  s_refusals_done = FALSE;
  s_created = E_SYS;
  s_deleted = E_SYS;
  CONST T_CCYC pk = {.exinf = (void *)1,
                     .cycatr = TA_HLNG | TA_STA,
                     .cychdr = (FP)create_and_delete,
                     .cyctim = 10,
                     .cycphs = 10};
  const ID cycid = tk_cre_cyc(&pk);
  TEST_ASSERT_EQUAL(1, cycid); // The handler deletes the ID in exinf.
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_refusals_done, 1000));
  TEST_ASSERT_EQUAL(E_CTX, s_created);
  TEST_ASSERT_EQUAL(E_CTX, s_deleted);
  TEST_ASSERT_EQUAL(E_OK, tk_del_cyc(cycid));
  TEST_ASSERT_EQUAL(E_NOEXS, tk_del_cyc(2));
}

// tk_stp_cyc() in the handler itself, from the timer trap, stops the calls;
// tk_sta_cyc() from a task starts them again.
static ID s_self;
static volatile ER s_stop_result;

static void stop_on_third_call(void *exinf) {
  record(exinf);
  if (s_calls == 3) {
    s_stop_result = tk_stp_cyc(s_self);
  }
}

static void cyclic_handler_stops_itself_and_task_starts_it_again(void) {
  reset_record();
  s_stop_result = E_SYS;
  s_self = create(TA_HLNG | TA_STA, (FP)stop_on_third_call, 10, 10);
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_calls >= 3, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(100));
  TEST_ASSERT_EQUAL(E_OK, s_stop_result);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(3, s_calls, "a stopped handler was called");

  TEST_ASSERT_EQUAL(E_OK, tk_sta_cyc(s_self));
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(100));
  TEST_ASSERT_EQUAL(E_OK, tk_del_cyc(s_self));
  TEST_ASSERT_TRUE_MESSAGE(s_calls > 3, "a started handler was not called");
  check_record();
}

// tk_ref_cyc() from a task and from the handler itself in the timer trap. A
// stalled host can make a tick pending or an interrupt late, which shortens
// the time left until the due time passes, so the checks leave a second of
// margin.
static volatile ER s_ref_result;
static T_RCYC s_ref_in_handler;

static void refer_to_itself(void *exinf) {
  record(exinf);
  if (s_calls == 1) {
    s_ref_result = tk_ref_cyc(s_self, &s_ref_in_handler);
  }
}

static void tk_ref_cyc_reports_time_left_in_task_and_handler(void) {
  reset_record();
  test_mtime_mid_tick();
  const ID stopped = create(TA_HLNG, (FP)record, 10000, 10000);
  T_RCYC rcyc = {0};
  TEST_ASSERT_EQUAL(E_OK, tk_ref_cyc(stopped, &rcyc));
  TEST_ASSERT_EQUAL_PTR((void *)0x5a5a, rcyc.exinf);
  TEST_ASSERT_EQUAL_UINT(TCYC_STP, rcyc.cycstat);
  TEST_ASSERT_TRUE_MESSAGE(rcyc.lfttim <= 10000 && rcyc.lfttim >= 9000,
                           "the time left is not the phase");
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(200));
  TEST_ASSERT_EQUAL(E_OK, tk_ref_cyc(stopped, &rcyc));
  TEST_ASSERT_TRUE_MESSAGE(rcyc.lfttim <= 9800,
                           "the time left did not go down");
  TEST_ASSERT_EQUAL(E_OK, tk_del_cyc(stopped));

  s_ref_result = E_SYS;
  s_self = create(TA_HLNG | TA_STA, (FP)refer_to_itself, CYCLE_MS, PHASE_MS);
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_calls >= 1, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_del_cyc(s_self));
  TEST_ASSERT_EQUAL(E_OK, s_ref_result);
  TEST_ASSERT_EQUAL_UINT(TCYC_STA, s_ref_in_handler.cycstat);
  TEST_ASSERT_TRUE_MESSAGE(s_ref_in_handler.lfttim <= CYCLE_MS - 10,
                           "the handler did not see its next cycle");
  check_record();
}

// A handler starts another, stopped one from the timer trap.
static ID s_target;
static volatile ER s_start_result;

static void start_target(void *exinf) {
  (void)exinf;
  if (s_start_result == E_SYS) {
    s_start_result = tk_sta_cyc(s_target);
  }
}

static void cyclic_handler_starts_another_handler(void) {
  reset_record();
  s_start_result = E_SYS;
  s_target = create(TA_HLNG, (FP)record, 10, 10);
  const ID starter = create(TA_HLNG | TA_STA, (FP)start_target, 10, 10);
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_calls >= 2, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_del_cyc(starter));
  TEST_ASSERT_EQUAL(E_OK, tk_del_cyc(s_target));
  TEST_ASSERT_EQUAL(E_OK, s_start_result);
  check_record();
}

// Two stopped handlers with a 2000 ms phase and a 10000 ms cycle, started
// 100 ms after their creation: with TA_PHS the next call stays at the phase,
// at most 1900 ms away; without it the cycle starts again, about 10000 ms
// away. The bounds hold unless the host stalls for about a second.
static void tk_sta_cyc_keeps_phase_only_with_ta_phs(void) {
  test_mtime_mid_tick();
  const ID kept = create(TA_HLNG | TA_PHS, (FP)record, 10000, 2000);
  const ID reset = create(TA_HLNG, (FP)record, 10000, 2000);
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(100));
  TEST_ASSERT_EQUAL(E_OK, tk_sta_cyc(kept));
  TEST_ASSERT_EQUAL(E_OK, tk_sta_cyc(reset));
  T_RCYC kept_state = {.lfttim = 0xffffffffu}, reset_state = {.lfttim = 0};
  TEST_ASSERT_EQUAL(E_OK, tk_ref_cyc(kept, &kept_state));
  TEST_ASSERT_EQUAL(E_OK, tk_ref_cyc(reset, &reset_state));
  TEST_ASSERT_EQUAL(E_OK, tk_del_cyc(kept));
  TEST_ASSERT_EQUAL(E_OK, tk_del_cyc(reset));
  TEST_ASSERT_TRUE_MESSAGE(kept_state.lfttim <= 1900,
                           "TA_PHS did not keep the phase");
  TEST_ASSERT_TRUE_MESSAGE(
      reset_state.lfttim >= 9000 && reset_state.lfttim <= 10000,
      "the start without TA_PHS did not start the cycle again");
}

// A task keeps interrupts disabled past the first due time of a stopped
// TA_PHS handler, so that tick is still pending when it refers to and starts
// the handler: the time passed without a call, so the next due time is a cycle
// later, and the start does not call the handler for the passed time.
static void tk_sta_cyc_with_ta_phs_skips_time_passed_in_pending_tick(void) {
  reset_record();
  test_mtime_mid_tick();
  const ID cycid = create(TA_HLNG | TA_PHS, (FP)record, 10000, 20);
  SYSTIM before, now;
  TEST_ASSERT_EQUAL(E_OK, tk_get_otm(&before)); // At most 30 ms before due.
  UINT intsts;
  DI(intsts);
  ER otm_result;
  do {
    otm_result = tk_get_otm(&now);
  } while (otm_result == E_OK && now.lo - before.lo < 100);
  T_RCYC rcyc = {.lfttim = 0};
  const ER ref_result = tk_ref_cyc(cycid, &rcyc);
  const ER start_result = tk_sta_cyc(cycid);
  EI(intsts);
  TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(50));
  TEST_ASSERT_EQUAL(E_OK, tk_del_cyc(cycid));
  TEST_ASSERT_EQUAL(E_OK, otm_result);
  TEST_ASSERT_EQUAL(E_OK, ref_result);
  TEST_ASSERT_EQUAL(E_OK, start_result);
  TEST_ASSERT_TRUE_MESSAGE(rcyc.lfttim >= 9000 && rcyc.lfttim <= 10000,
                           "the passed time was reported as due");
  TEST_ASSERT_EQUAL_UINT_MESSAGE(
      0, s_calls, "the start called the handler for a passed time");
}

static const test_case_t s_cases[] = {
    CASE(cyclic_handler_runs_every_cycle_in_timer_trap),
    CASE(cyclic_handler_without_ta_sta_is_not_called),
    CASE(cyclic_handler_wakeup_waits_until_timer_handler_returns),
    CASE(tk_cre_cyc_calls_zero_phase_handler_before_return_as_isr),
    CASE(cyclic_create_and_delete_are_refused_in_handler),
    CASE(cyclic_handler_stops_itself_and_task_starts_it_again),
    CASE(tk_ref_cyc_reports_time_left_in_task_and_handler),
    CASE(cyclic_handler_starts_another_handler),
    CASE(tk_sta_cyc_keeps_phase_only_with_ta_phs),
    CASE(tk_sta_cyc_with_ta_phs_skips_time_passed_in_pending_tick),
};

TEST_SUITE_MAIN("cyclic", s_cases, 5000)
