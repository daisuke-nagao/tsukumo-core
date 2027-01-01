/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// How many instructions a task switch takes with and without the floating-point
// registers, from before tk_wup_tsk() in the task that wakes the other to the
// first instructions of the woken one. That holds one switch, and the two
// stretches that disable interrupts, so it must stay inside the budget of the
// cost suites. docs/developer/notes/fpu-switch-cost.md has the results.

#include <tk/tkernel.h>
#include <unity.h>

#include "cost.h"
#include "putstring.h"
#include "runner.h"

enum {
  WAKER_PRIORITY = TEST_CASE_PRIORITY + 2,
  SLEEPER_PRIORITY = TEST_CASE_PRIORITY + 1,
  SAMPLES = 10,
  // f0 to f31 and fcsr: the stores of a save, or the loads of a restore.
  REGISTERS = 33,
};

static volatile UW s_start;
static volatile UW s_max;
static volatile ID s_sleeper;

static void sleeper(void *arg) {
  (void)arg;
  for (UINT i = 0; i < SAMPLES; ++i) {
    const ER ercd = tk_slp_tsk(TMO_FEVR);
    const UW cost = test_instret() - s_start;
    TEST_ASSERT_EQUAL_INT(E_OK, ercd);
    if (cost > s_max) {
      s_max = cost;
    }
  }
  test_checkpoint();
}

static void waker(void *arg) {
  (void)arg;
  for (UINT i = 0; i < SAMPLES; ++i) {
    // Begins right after a tick, so that no other one falls into the sample.
    TEST_ASSERT_EQUAL_INT(E_OK, tk_dly_tsk(1));
    TEST_ASSERT_EQUAL_UINT(TTS_WAI, test_task_state(s_sleeper));
    s_start = test_instret();
    TEST_ASSERT_EQUAL_INT(E_OK, tk_wup_tsk(s_sleeper));
  }
  test_checkpoint();
}

typedef ID (*spawn_t)(void (*fn)(void *), PRI prio, void *arg);

static UW measure(const char *name, spawn_t spawn_waker,
                  spawn_t spawn_sleeper) {
  s_max = 0;
  s_sleeper = spawn_sleeper(sleeper, SLEEPER_PRIORITY, NULL);
  spawn_waker(waker, WAKER_PRIORITY, NULL);
  test_join();
  putstring("fpu-cost: ");
  putstring(name);
  putstring(" max ");
  UnityPrintNumberUnsigned(s_max);
  putstring("\n");
  TEST_ASSERT_GREATER_THAN_UINT32(0, s_max);
  return s_max;
}

// The name says who wakes whom: I is a task without TA_FPU, F one with it.
static void switch_cost_stays_within_budget(void) {
  TEST_ASSERT_LESS_OR_EQUAL_UINT32(BUDGET_INSTRUCTIONS,
                                   measure("II", test_spawn, test_spawn));
  TEST_ASSERT_LESS_OR_EQUAL_UINT32(BUDGET_INSTRUCTIONS,
                                   measure("IF", test_spawn, test_spawn_fpu));
  TEST_ASSERT_LESS_OR_EQUAL_UINT32(BUDGET_INSTRUCTIONS,
                                   measure("FI", test_spawn_fpu, test_spawn));
  TEST_ASSERT_LESS_OR_EQUAL_UINT32(
      BUDGET_INSTRUCTIONS, measure("FF", test_spawn_fpu, test_spawn_fpu));
  test_join_expect(8);
}

static void integer_switch_does_not_save_or_restore(void) {
  const UW integer = measure("II", test_spawn, test_spawn);
  const UW with_save = measure("FI", test_spawn_fpu, test_spawn);
  const UW with_restore = measure("IF", test_spawn, test_spawn_fpu);
  TEST_ASSERT_GREATER_OR_EQUAL_UINT32(integer + REGISTERS, with_save);
  TEST_ASSERT_GREATER_OR_EQUAL_UINT32(integer + REGISTERS, with_restore);
}

static const test_case_t s_cases[] = {
    CASE(switch_cost_stays_within_budget),
    CASE(integer_switch_does_not_save_or_restore),
};

TEST_SUITE_MAIN("fpu-cost", s_cases, 5000)
