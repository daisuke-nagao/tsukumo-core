/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// tk_set_pow(): the requests that forbid and allow the idle task to stop the
// CPU with low_pow() are counted, and the idle task halts only when every
// request that forbids it has been undone (tkmc_idle_can_halt()). The call that
// suspends runs off_pow() with interrupts and the timer interrupt off, puts
// both back as they were, and does not touch the count. low_pow() is called by
// the idle task in assembly and is checked by the QEMU suite.

#include <limits.h>

#include <tk/tkernel.h>
#include <unity.h>

#include "fakes.h"
#include "power.h"
#include "task.h"

// The running task is the only task there is, as the idle task is when every
// other task waits.
static void run_idle_task_only(void) {
  host_set_current(host_make_task(HOST_LOW_PRIORITY));
}

static void test_a_powmode_that_is_not_defined_is_e_par_in_every_context(void) {
  static const UINT modes[] = {0, 4, 100, UINT_MAX};
  for (UINT i = 0; i < sizeof modes / sizeof modes[0]; ++i) {
    TEST_ASSERT_EQUAL(E_PAR, tk_set_pow(modes[i])); // No task yet.
    run_idle_task_only();
    TEST_ASSERT_EQUAL(E_PAR, tk_set_pow(modes[i]));
    host_context_t entered = host_enter(TRUE, FALSE);
    TEST_ASSERT_EQUAL(E_PAR, tk_set_pow(modes[i]));
    host_leave(entered);
    // A refused call changes nothing and calls nothing.
    TEST_ASSERT_EQUAL_UINT(0, host_off_pow_calls);
    TEST_ASSERT_EQUAL_UINT(0, tkmc_lowpow_disables);
    host_reset();
  }
}

static void test_a_call_from_an_isr_or_before_the_first_task_is_e_ctx(void) {
  static const UINT modes[] = {TPW_DOSUSPEND, TPW_DISLOWPOW, TPW_ENALOWPOW};
  for (UINT i = 0; i < sizeof modes / sizeof modes[0]; ++i) {
    TEST_ASSERT_EQUAL(E_CTX, tk_set_pow(modes[i]));
    run_idle_task_only();
    host_context_t entered = host_enter(TRUE, FALSE);
    TEST_ASSERT_EQUAL(E_CTX, tk_set_pow(modes[i]));
    host_leave(entered);
    TEST_ASSERT_EQUAL_UINT(0, host_off_pow_calls);
    TEST_ASSERT_EQUAL_UINT(0, tkmc_lowpow_disables);
    host_reset();
  }
}

static void test_the_idle_task_halts_by_default(void) {
  run_idle_task_only();
  TEST_ASSERT_TRUE(tkmc_idle_can_halt());
}

static void test_forbidding_low_power_stops_the_idle_task_from_halting(void) {
  run_idle_task_only();
  TEST_ASSERT_EQUAL(E_OK, tk_set_pow(TPW_DISLOWPOW));
  TEST_ASSERT_FALSE(tkmc_idle_can_halt());
  TEST_ASSERT_EQUAL(E_OK, tk_set_pow(TPW_ENALOWPOW));
  TEST_ASSERT_TRUE(tkmc_idle_can_halt());
}

static void test_each_forbidding_request_needs_its_own_allowing_request(void) {
  run_idle_task_only();
  for (UINT i = 0; i < 3; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_set_pow(TPW_DISLOWPOW));
  }
  for (UINT i = 0; i < 2; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_set_pow(TPW_ENALOWPOW));
    TEST_ASSERT_FALSE(tkmc_idle_can_halt());
  }
  TEST_ASSERT_EQUAL(E_OK, tk_set_pow(TPW_ENALOWPOW));
  TEST_ASSERT_TRUE(tkmc_idle_can_halt());
}

static void test_allowing_with_no_forbidding_request_is_e_obj(void) {
  run_idle_task_only();
  TEST_ASSERT_EQUAL(E_OBJ, tk_set_pow(TPW_ENALOWPOW));
  // The count did not go below 0: one request of each kind balance.
  TEST_ASSERT_EQUAL(E_OK, tk_set_pow(TPW_DISLOWPOW));
  TEST_ASSERT_FALSE(tkmc_idle_can_halt());
  TEST_ASSERT_EQUAL(E_OK, tk_set_pow(TPW_ENALOWPOW));
  TEST_ASSERT_TRUE(tkmc_idle_can_halt());
}

// The specification asks for a count of 255 at least.
_Static_assert(TKMC_LOWPOW_DISABLES_MAX >= 255,
               "the specification asks for 255 pending requests at least");

static void test_the_count_of_forbidding_requests_reaches_its_limit(void) {
  run_idle_task_only();
  for (UINT i = 0; i < TKMC_LOWPOW_DISABLES_MAX; ++i) {
    TEST_ASSERT_EQUAL(E_OK, tk_set_pow(TPW_DISLOWPOW));
  }
  TEST_ASSERT_EQUAL(E_QOVR, tk_set_pow(TPW_DISLOWPOW));
  TEST_ASSERT_EQUAL_UINT(TKMC_LOWPOW_DISABLES_MAX, tkmc_lowpow_disables);
  for (UINT i = 0; i < TKMC_LOWPOW_DISABLES_MAX; ++i) {
    TEST_ASSERT_FALSE(tkmc_idle_can_halt());
    TEST_ASSERT_EQUAL(E_OK, tk_set_pow(TPW_ENALOWPOW));
  }
  TEST_ASSERT_TRUE(tkmc_idle_can_halt());
  TEST_ASSERT_EQUAL(E_OBJ, tk_set_pow(TPW_ENALOWPOW));
}

static void test_suspend_runs_off_pow_with_interrupts_and_timer_off(void) {
  run_idle_task_only();
  TEST_ASSERT_TRUE(host_interrupts_enabled());
  TEST_ASSERT_TRUE(host_timer_interrupt_enabled);
  TEST_ASSERT_EQUAL(E_OK, tk_set_pow(TPW_DOSUSPEND));
  TEST_ASSERT_EQUAL_UINT(1, host_off_pow_calls);
  TEST_ASSERT_FALSE(host_off_pow_saw_interrupts_enabled);
  TEST_ASSERT_FALSE(host_off_pow_saw_timer_interrupt_enabled);
  TEST_ASSERT_TRUE(host_interrupts_enabled());
  TEST_ASSERT_TRUE(host_timer_interrupt_enabled);
}

static void test_suspend_gives_back_the_interrupt_state_of_the_caller(void) {
  run_idle_task_only();
  UINT intsts = 0;
  DI(intsts);
  TEST_ASSERT_FALSE(host_interrupts_enabled());
  TEST_ASSERT_EQUAL(E_OK, tk_set_pow(TPW_DOSUSPEND));
  TEST_ASSERT_EQUAL_UINT(1, host_off_pow_calls);
  TEST_ASSERT_FALSE(host_interrupts_enabled());
  EI(intsts);
}

static void test_suspend_leaves_a_timer_interrupt_that_was_off_off(void) {
  run_idle_task_only();
  host_timer_interrupt_enabled = FALSE;
  TEST_ASSERT_EQUAL(E_OK, tk_set_pow(TPW_DOSUSPEND));
  TEST_ASSERT_EQUAL_UINT(1, host_off_pow_calls);
  TEST_ASSERT_FALSE(host_timer_interrupt_enabled);
}

static void test_suspend_does_not_change_the_count_of_requests(void) {
  run_idle_task_only();
  TEST_ASSERT_EQUAL(E_OK, tk_set_pow(TPW_DISLOWPOW));
  TEST_ASSERT_EQUAL(E_OK, tk_set_pow(TPW_DOSUSPEND));
  TEST_ASSERT_EQUAL_UINT(1, tkmc_lowpow_disables);
  TEST_ASSERT_FALSE(tkmc_idle_can_halt());
  TEST_ASSERT_EQUAL(E_OK, tk_set_pow(TPW_ENALOWPOW));
  TEST_ASSERT_TRUE(tkmc_idle_can_halt());
  TEST_ASSERT_EQUAL(E_OK, tk_set_pow(TPW_DOSUSPEND));
  TEST_ASSERT_EQUAL_UINT(0, tkmc_lowpow_disables);
}

static void test_the_requests_that_count_do_not_run_off_pow(void) {
  run_idle_task_only();
  TEST_ASSERT_EQUAL(E_OK, tk_set_pow(TPW_DISLOWPOW));
  TEST_ASSERT_EQUAL(E_OK, tk_set_pow(TPW_ENALOWPOW));
  TEST_ASSERT_EQUAL_UINT(0, host_off_pow_calls);
  TEST_ASSERT_TRUE(host_timer_interrupt_enabled);
}

void run_power_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_a_powmode_that_is_not_defined_is_e_par_in_every_context);
  RUN_TEST(test_a_call_from_an_isr_or_before_the_first_task_is_e_ctx);
  RUN_TEST(test_the_idle_task_halts_by_default);
  RUN_TEST(test_forbidding_low_power_stops_the_idle_task_from_halting);
  RUN_TEST(test_each_forbidding_request_needs_its_own_allowing_request);
  RUN_TEST(test_allowing_with_no_forbidding_request_is_e_obj);
  RUN_TEST(test_the_count_of_forbidding_requests_reaches_its_limit);
  RUN_TEST(test_suspend_runs_off_pow_with_interrupts_and_timer_off);
  RUN_TEST(test_suspend_gives_back_the_interrupt_state_of_the_caller);
  RUN_TEST(test_suspend_leaves_a_timer_interrupt_that_was_off_off);
  RUN_TEST(test_suspend_does_not_change_the_count_of_requests);
  RUN_TEST(test_the_requests_that_count_do_not_run_off_pow);
}
