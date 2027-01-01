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
  MSTATUS_FS = 3 << 13,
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

#if TKERNEL_FPU_FLEN == 64

typedef struct {
  double step;
  double sum;
} sum_t;

static double add_repeatedly(double step) {
  double sum = 0.0;
  for (UINT i = 0; i < 10000; ++i) {
    sum += step;
  }
  return sum;
}

static volatile UINT s_wrong_sums;

static void check_sum(const sum_t *expected) {
  if (add_repeatedly(expected->step) != expected->sum) {
    ++s_wrong_sums;
  }
}

static void adding_task(void *arg) {
  while (!s_done) {
    check_sum(arg);
  }
  test_checkpoint();
}

// Takes the CPU from adding_task() in the middle of a sum.
static void sleeping_adding_task(void *arg) {
  for (UINT i = 0; i < WAKEUPS; ++i) {
    TEST_ASSERT_EQUAL_INT(E_OK, tk_dly_tsk(PERIOD_MS));
    check_sum(arg);
  }
  s_done = 1;
  test_checkpoint();
}

// The case works out the sums itself, before there is a task to switch to.
static void double_values_survive_forced_switch(void) {
  static sum_t low = {.step = 0.1}, high = {.step = 1.0 / 3.0};
  low.sum = add_repeatedly(low.step);
  high.sum = add_repeatedly(high.step);
  s_done = 0;
  s_wrong_sums = 0;
  test_spawn_fpu(adding_task, LOW_PRIORITY, &low);
  test_spawn_fpu(sleeping_adding_task, HIGH_PRIORITY, &high);
  test_join_expect(2);
  TEST_ASSERT_EQUAL_UINT(0, s_wrong_sums);
}

#endif

static T_COP0REG s_found;

// Sleeps with its own values, and reads what it has when it wakes.
static void task_that_sleeps_once(void *arg) {
  (void)arg;
  test_change_fpu(s_low.pattern, s_low.fcsr);
  const ER slept = tk_slp_tsk(TMO_FEVR);
  test_read_fpu(&s_found);
  TEST_ASSERT_EQUAL_INT(E_OK, slept);
  test_checkpoint();
}

static void set_cpr_changes_a_waiting_task(void) {
  const ID id = test_spawn_fpu(task_that_sleeps_once, HIGH_PRIORITY, NULL);
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(test_task_state(id) == TTS_WAI, LIMIT_MS));
  T_COPREGS registers;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_get_cpr(id, 0, &registers));
  test_assert_fpu(s_low.pattern, s_low.fcsr, &registers.cop0);
  const tkm_freg f8 = test_fpu_value(s_high.pattern, 8);
  registers.cop0.f[8] = f8;
  registers.cop0.fcsr = s_high.fcsr;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_set_cpr(id, 0, &registers));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_wup_tsk(id));
  test_join_expect(1);
  TEST_ASSERT_EQUAL_HEX32_ARRAY(&f8, &s_found.f[8], TEST_FPU_REGISTER_WORDS);
  s_found.f[8] = test_fpu_value(s_low.pattern, 8);
  test_assert_fpu(s_low.pattern, s_high.fcsr, &s_found);
}

static ID s_inner;
static volatile UINT s_handler_runs;
static volatile UW s_handler_fs;

static UW read_fs(void) {
  UW mstatus;
  __asm__ volatile("csrr %0, mstatus" : "=r"(mstatus));
  return mstatus & MSTATUS_FS;
}

static void handler(void *exinf) {
  (void)exinf;
  ++s_handler_runs;
  s_handler_fs |= read_fs();
}

static void handler_that_calls_another(void *exinf) {
  handler(exinf);
  (void)tk_sta_alm(s_inner, 0);
  handler(exinf);
}

static ID create_alarm(void (*function)(void *)) {
  const ID id =
      tk_cre_alm(&(T_CALM){.almatr = TA_HLNG, .almhdr = (FP)function});
  TEST_ASSERT_GREATER_THAN(0, id);
  return id;
}

// The handlers run in the call, and not in a trap. The case has TA_FPU.
static void handler_called_by_a_task_has_no_fpu(void) {
  s_inner = create_alarm(handler);
  const ID outer = create_alarm(handler_that_calls_another);
  s_handler_runs = 0;
  s_handler_fs = 0;
  T_COP0REG after_alarm;
  T_COP0REG after_cyclic;

  test_change_fpu(s_low.pattern, s_low.fcsr);
  const ER started = tk_sta_alm(outer, 0);
  test_read_fpu(&after_alarm);
  const ID cyclic = tk_cre_cyc(&(T_CCYC){.cycatr = TA_HLNG | TA_STA | TA_PHS,
                                         .cychdr = (FP)handler,
                                         .cyctim = LIMIT_MS,
                                         .cycphs = 0});
  test_read_fpu(&after_cyclic);

  TEST_ASSERT_EQUAL_INT(E_OK, started);
  TEST_ASSERT_GREATER_THAN(0, cyclic);
  TEST_ASSERT_EQUAL_UINT(4, s_handler_runs);
  TEST_ASSERT_EQUAL_HEX32(0, s_handler_fs);
  test_assert_fpu(s_low.pattern, s_low.fcsr, &after_alarm);
  test_assert_fpu(s_low.pattern, s_low.fcsr, &after_cyclic);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_del_cyc(cyclic));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_del_alm(outer));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_del_alm(s_inner));
}

static const test_case_t s_cases[] = {
    CASE(forced_switch_keeps_registers),
    CASE(forced_switch_keeps_rounding_and_flags),
    CASE(voluntary_wait_keeps_registers),
    CASE(integer_task_between_fpu_tasks),
    CASE(rounding_mode_changes_the_result),
#if TKERNEL_FPU_FLEN == 64
    CASE_FPU(double_values_survive_forced_switch),
#endif
    CASE(set_cpr_changes_a_waiting_task),
    CASE_FPU(handler_called_by_a_task_has_no_fpu),
};

TEST_SUITE_MAIN("fpu-switch", s_cases, 5000)
