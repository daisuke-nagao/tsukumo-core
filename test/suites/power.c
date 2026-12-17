/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// tk_set_pow() and the idle task on the target. The suite defines low_pow()
// and off_pow(), as a board does, so that it sees when the kernel calls them
// and in what state. The idle task calls low_pow() with interrupts disabled
// while every other task waits, and stops calling it while a
// tk_set_pow(TPW_DISLOWPOW) is pending. TPW_DOSUSPEND runs off_pow() with
// interrupts and the machine timer interrupt off, and both are on again when
// it returns, with the ticks going on. The count of requests, the errors and
// the other contexts are checked by the PC unit tests (test_power.c).

#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"

enum { SLEEP_MS = 100, MIE_MTIE = 1u << 7 };

static volatile UINT s_low_pow_calls;
static volatile UINT s_low_pow_with_interrupts_on;

// The weak low_pow() of the kernel does the same: wait for an interrupt.
void low_pow(void) {
  s_low_pow_calls = s_low_pow_calls + 1;
  if (test_irq_enabled()) {
    s_low_pow_with_interrupts_on = s_low_pow_with_interrupts_on + 1;
  }
  __asm__ volatile("wfi");
}

static volatile UINT s_off_pow_calls;
static volatile BOOL s_off_pow_saw_interrupts_on;
static volatile BOOL s_off_pow_saw_timer_interrupt_on;

// Returns at once, as a suspend does when its resume cause is already there.
void off_pow(void) {
  s_off_pow_calls = s_off_pow_calls + 1;
  s_off_pow_saw_interrupts_on = test_irq_enabled();
  s_off_pow_saw_timer_interrupt_on = (test_read_mie() & MIE_MTIE) != 0;
}

static void sleep_ms(UINT ms) { TEST_ASSERT_EQUAL(E_OK, tk_dly_tsk(ms)); }

static void idle_calls_low_pow_with_interrupts_off_while_tasks_wait(void) {
  sleep_ms(1);
  s_low_pow_calls = 0;
  s_low_pow_with_interrupts_on = 0;
  sleep_ms(SLEEP_MS);
  TEST_ASSERT_GREATER_THAN_UINT_MESSAGE(0, s_low_pow_calls,
                                        "idle did not call low_pow()");
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, s_low_pow_with_interrupts_on,
                                 "low_pow() ran with interrupts on");
}

static void idle_does_not_call_low_pow_while_it_is_forbidden(void) {
  TEST_ASSERT_EQUAL(E_OK, tk_set_pow(TPW_DISLOWPOW));
  sleep_ms(1);
  s_low_pow_calls = 0;
  sleep_ms(SLEEP_MS);
  const UINT calls_while_forbidden = s_low_pow_calls;
  TEST_ASSERT_EQUAL(E_OK, tk_set_pow(TPW_ENALOWPOW));
  sleep_ms(SLEEP_MS);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(
      0, calls_while_forbidden, "idle called low_pow() though it is forbidden");
  TEST_ASSERT_GREATER_THAN_UINT_MESSAGE(0, s_low_pow_calls,
                                        "idle did not call low_pow() again");
}

static void suspend_runs_off_pow_with_interrupts_and_timer_off(void) {
  s_off_pow_calls = 0;
  const UW mie_before = test_read_mie();
  TEST_ASSERT_TRUE(test_irq_enabled());
  TEST_ASSERT_TRUE_MESSAGE((mie_before & MIE_MTIE) != 0,
                           "the timer interrupt is off before the call");
  TEST_ASSERT_EQUAL(E_OK, tk_set_pow(TPW_DOSUSPEND));
  TEST_ASSERT_EQUAL_UINT(1, s_off_pow_calls);
  TEST_ASSERT_FALSE_MESSAGE(s_off_pow_saw_interrupts_on,
                            "off_pow() ran with interrupts on");
  TEST_ASSERT_FALSE_MESSAGE(s_off_pow_saw_timer_interrupt_on,
                            "off_pow() ran with the timer interrupt on");
  TEST_ASSERT_TRUE(test_irq_enabled());
  TEST_ASSERT_EQUAL_HEX32(mie_before, test_read_mie());
  // The ticks go on: a sleep ends.
  sleep_ms(2);
}

static void suspend_keeps_a_masked_timer_interrupt_masked(void) {
  // Ticks that fall due meanwhile are counted when the interrupt is enabled
  // again, so the case needs none.
  __asm__ volatile("csrc mie, %0" ::"r"((UW)MIE_MTIE) : "memory");
  const ER ercd = tk_set_pow(TPW_DOSUSPEND);
  const UW mie_after = test_read_mie();
  __asm__ volatile("csrs mie, %0" ::"r"((UW)MIE_MTIE) : "memory");
  TEST_ASSERT_EQUAL(E_OK, ercd);
  TEST_ASSERT_EQUAL_HEX32_MESSAGE(0, mie_after & MIE_MTIE,
                                  "the suspend enabled the timer interrupt");
}

static volatile ER s_handler_result;
static volatile UINT s_handler_calls;

static void powmode_handler(void *exinf) {
  (void)exinf;
  s_handler_result = tk_set_pow(TPW_DISLOWPOW);
  s_handler_calls = s_handler_calls + 1;
}

static void tk_set_pow_from_a_handler_is_e_ctx_and_changes_nothing(void) {
  s_handler_calls = 0;
  s_handler_result = E_OK;
  const ID almid =
      tk_cre_alm(&(T_CALM){.almatr = TA_HLNG, .almhdr = (FP)powmode_handler});
  TEST_ASSERT_GREATER_THAN(0, almid);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, 10));
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_handler_calls >= 1, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(almid));
  TEST_ASSERT_EQUAL(E_CTX, s_handler_result);
  // No request is pending: an allowing request is E_OBJ.
  TEST_ASSERT_EQUAL(E_OBJ, tk_set_pow(TPW_ENALOWPOW));
}

static const test_case_t s_cases[] = {
    CASE(idle_calls_low_pow_with_interrupts_off_while_tasks_wait),
    CASE(idle_does_not_call_low_pow_while_it_is_forbidden),
    CASE(suspend_runs_off_pow_with_interrupts_and_timer_off),
    CASE(suspend_keeps_a_masked_timer_interrupt_masked),
    CASE(tk_set_pow_from_a_handler_is_e_ctx_and_changes_nothing),
};

TEST_SUITE_MAIN("power", s_cases, 5000)
