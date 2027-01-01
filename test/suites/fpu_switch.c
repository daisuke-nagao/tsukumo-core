/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Each TA_FPU task has floating-point registers of its own. Two tasks hold
// different values, rounding modes and flags while the kernel switches between
// them: by force, where an interrupt takes the CPU from a task that spins, and
// where a task waits.

#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"
#include "spin_with_fpu.h"

_Static_assert(TK_SUPPORT_FPU == TRUE, "the kernel has the FPU");

enum {
  LOW_PRIORITY = TEST_CASE_PRIORITY + 2,
  HIGH_PRIORITY = TEST_CASE_PRIORITY + 1,
  PERIOD_MS = 10,
  WAKEUPS = 10,
  LIMIT_MS = 2000,
  // fcsr: the rounding mode is in bits 5 to 7, the flags are in bits 0 to 4.
  TOWARD_ZERO_INEXACT = 0x21,
  UPWARD_DIVIDE_BY_ZERO = 0x68,
  TOWARD_ZERO = 1 << 5,
  UPWARD = 3 << 5,
};

typedef struct {
  UW pattern;
  UW fcsr;
} registers_t;

static volatile UW s_done;

// Never gives the CPU away until s_done is set.
static void spinning_task(void *arg) {
  const registers_t *r = arg;
  const UW deadline = test_mtime() + LIMIT_MS * TEST_MTIME_PER_MS;
  TEST_ASSERT_EQUAL_HEX32(
      0, test_spin_with_fpu(&s_done, deadline, r->pattern, r->fcsr, NULL, 0));
  test_checkpoint();
}

static void sleeping_task(void *arg) {
  const registers_t *r = arg;
  for (UINT i = 0; i < WAKEUPS; ++i) {
    TEST_ASSERT_EQUAL_HEX32(
        0, test_delay_with_fpu(PERIOD_MS, r->pattern, r->fcsr));
  }
  s_done = 1;
  test_checkpoint();
}

static void run_forced_switches(const registers_t *low,
                                const registers_t *high) {
  s_done = 0;
  test_spawn_fpu(spinning_task, LOW_PRIORITY, (void *)low);
  test_spawn_fpu(sleeping_task, HIGH_PRIORITY, (void *)high);
}

static void forced_switch_keeps_registers(void) {
  static const registers_t low = {0x41000000, 0};
  static const registers_t high = {0x42000000, 0};
  run_forced_switches(&low, &high);
  test_join_expect(2);
}

static const registers_t s_low = {0x41000000, TOWARD_ZERO_INEXACT};
static const registers_t s_high = {0x42000000, UPWARD_DIVIDE_BY_ZERO};

static void forced_switch_keeps_rounding_and_flags(void) {
  run_forced_switches(&s_low, &s_high);
  test_join_expect(2);
}

static void voluntary_wait_keeps_registers(void) {
  test_spawn_fpu(sleeping_task, LOW_PRIORITY, (void *)&s_low);
  test_spawn_fpu(sleeping_task, HIGH_PRIORITY, (void *)&s_high);
  test_join_expect(2);
}

// Without TA_FPU. It runs between the other two, and over the spinning one.
static void integer_task(void *arg) {
  (void)arg;
  for (UINT i = 0; i < WAKEUPS; ++i) {
    TEST_ASSERT_EQUAL_INT(E_OK, tk_dly_tsk(PERIOD_MS));
  }
  test_checkpoint();
}

static void integer_task_between_fpu_tasks(void) {
  run_forced_switches(&s_low, &s_high);
  test_spawn(integer_task, HIGH_PRIORITY, NULL);
  test_join_expect(3);
}

typedef struct {
  UW rounding;
  UW third;
} division_t;

// 1.0 / 3.0 under the rounding mode that the task set before the switch.
static void dividing_task(void *arg) {
  const division_t *expected = arg;
  __asm__ volatile("csrw fcsr, %0" : : "r"(expected->rounding));
  for (UINT i = 0; i < WAKEUPS; ++i) {
    TEST_ASSERT_EQUAL_INT(E_OK, tk_dly_tsk(PERIOD_MS));
    volatile float one = 1.0f;
    volatile float three = 3.0f;
    const union {
      float value;
      UW word;
    } third = {one / three};
    TEST_ASSERT_EQUAL_HEX32(expected->third, third.word);
  }
  test_checkpoint();
}

static void rounding_mode_changes_the_result(void) {
  static const division_t low = {TOWARD_ZERO, 0x3eaaaaaa};
  static const division_t high = {UPWARD, 0x3eaaaaab};
  test_spawn_fpu(dividing_task, LOW_PRIORITY, (void *)&low);
  test_spawn_fpu(dividing_task, HIGH_PRIORITY, (void *)&high);
  test_join_expect(2);
}

static const test_case_t s_cases[] = {
    CASE(forced_switch_keeps_registers),
    CASE(forced_switch_keeps_rounding_and_flags),
    CASE(voluntary_wait_keeps_registers),
    CASE(integer_task_between_fpu_tasks),
    CASE(rounding_mode_changes_the_result),
};

TEST_SUITE_MAIN("fpu-switch", s_cases, 5000)
