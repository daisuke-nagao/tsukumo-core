/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// A task exception handler runs in its task, between two instructions of it,
// and no switch of the task saves the floating-point registers. Each case here
// lets a handler change all of them, and looks at what the task finds.
//
// The case is itself the TA_FPU task that is interrupted. It spins, and a child
// above it raises the exception. The child has TA_FPU and values of its own, so
// the kernel must give the case its registers back before it starts the
// handler.

#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"
#include "spin_with_fpu.h"

enum {
  RAISER_PRIORITY = TEST_CASE_PRIORITY - 1,
  OTHER_TASK_PRIORITY = TEST_CASE_PRIORITY + 1,
  CODE_0 = 1 << 0,
  CODE_2 = 1 << 2,
  CODE_3 = 1 << 3,
  LIMIT_MS = 2000,
  TASK_PATTERN = 0x41000000,
  HANDLER_PATTERN = 0x42000000,
  OTHER_PATTERN = 0x43000000,
  TOWARD_ZERO_INEXACT = 0x21,
  ALL_FLAGS_UPWARD = 0x7f,
};

static volatile UW s_done;
static volatile UINT s_handlers;
static volatile UINT s_raised_codes;
static volatile BOOL s_raiser_waits;
static volatile UB s_spins;
static ID s_case;
static UW s_seen[TEST_FPU_WORDS];

static void check_seen(UW pattern, UW fcsr) {
  for (UINT i = 0; i < 32; ++i) {
    TEST_ASSERT_EQUAL_HEX32(pattern + i, s_seen[i]);
  }
  TEST_ASSERT_EQUAL_HEX32(fcsr, s_seen[32]);
}

// Waits until the case spins, and raises the codes on it. Then it ends, or
// waits first: the kernel resumes the case in another way after each.
static void raising_task(void *arg) {
  (void)arg;
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_spins, LIMIT_MS));
  test_change_fpu(OTHER_PATTERN, ALL_FLAGS_UPWARD);
  for (INT code = 0; code < 32; ++code) {
    if ((s_raised_codes >> code) & 1U) {
      TEST_ASSERT_EQUAL_INT(E_OK, tk_ras_tex(s_case, code));
    }
  }
  if (s_raiser_waits) {
    TEST_ASSERT_EQUAL_INT(E_OK, tk_dly_tsk(5));
  }
  test_checkpoint();
}

// Spins over the handlers of codes, which handler is for, and checks that it
// had its registers back after them. The last handler ends the spin.
static void spin_over_handlers(void (*handler)(INT), UINT codes) {
  s_done = 0;
  s_spins = 0;
  s_handlers = 0;
  s_raised_codes = codes;
  s_case = tk_get_tid();
  TEST_ASSERT_EQUAL_INT(
      E_OK, tk_def_tex(TSK_SELF,
                       &(T_DTEX){.texatr = TA_HLNG, .texhdr = (FP)handler}));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ena_tex(TSK_SELF, codes));
  test_spawn_fpu(raising_task, RAISER_PRIORITY, NULL);
  const UW deadline = test_mtime() + LIMIT_MS * TEST_MTIME_PER_MS;
  TEST_ASSERT_EQUAL_HEX32(0,
                          test_spin_with_fpu(&s_done, deadline, TASK_PATTERN,
                                             TOWARD_ZERO_INEXACT, &s_spins, 1));
}

static void changing_handler(INT texcd) {
  (void)texcd;
  test_read_fpu(s_seen);
  ++s_handlers;
  test_change_fpu(HANDLER_PATTERN, ALL_FLAGS_UPWARD);
  s_done = 1;
}

// The handler starts with the registers of the task, as a call in it would.
static void spin_over_changing_handler(BOOL raiser_waits) {
  s_raiser_waits = raiser_waits;
  spin_over_handlers(changing_handler, CODE_2);
  s_raiser_waits = FALSE;
  TEST_ASSERT_EQUAL_UINT(1, s_handlers);
  check_seen(TASK_PATTERN, TOWARD_ZERO_INEXACT);
  test_join_expect(1);
}

static void exception_handler_does_not_change_registers(void) {
  spin_over_changing_handler(FALSE);
}

static void handler_started_as_raiser_waits_does_not_change_registers(void) {
  spin_over_changing_handler(TRUE);
}

static volatile UW s_handler_result;

static void waiting_handler(INT texcd) {
  (void)texcd;
  ++s_handlers;
  s_handler_result = test_delay_with_fpu(10, HANDLER_PATTERN, ALL_FLAGS_UPWARD);
  s_done = 1;
}

// Runs while the handler waits.
static void other_task(void *arg) {
  (void)arg;
  const UW deadline = test_mtime() + LIMIT_MS * TEST_MTIME_PER_MS;
  TEST_ASSERT_EQUAL_HEX32(
      0, test_spin_with_fpu(&s_done, deadline, OTHER_PATTERN, 0, NULL, 0));
  test_checkpoint();
}

static void handler_that_waits_keeps_both_contexts(void) {
  s_handler_result = TEST_FPU_WAIT_FAILED;
  test_spawn_fpu(other_task, OTHER_TASK_PRIORITY, NULL);
  spin_over_handlers(waiting_handler, CODE_2);
  TEST_ASSERT_EQUAL_HEX32(0, s_handler_result);
  TEST_ASSERT_EQUAL_UINT(1, s_handlers);
  test_join_expect(2);
}

static volatile INT s_next_code;

// The handler of code 2 ends itself, so that the handler of code 3 starts over
// it, before tk_end_tex() returns.
static void ending_handler(INT texcd) {
  ++s_handlers;
  if (texcd != 2) {
    test_change_fpu(OTHER_PATTERN, 0);
    return;
  }
  test_change_fpu(HANDLER_PATTERN, ALL_FLAGS_UPWARD);
  const INT next_code = tk_end_tex(TRUE);
  test_read_fpu(s_seen);
  s_next_code = next_code;
  s_done = 1;
}

static void end_tex_starts_next_handler(void) {
  s_next_code = -1;
  spin_over_handlers(ending_handler, CODE_2 | CODE_3);
  TEST_ASSERT_EQUAL_INT(3, s_next_code);
  TEST_ASSERT_EQUAL_UINT(2, s_handlers);
  check_seen(HANDLER_PATTERN, ALL_FLAGS_UPWARD);
  test_join_expect(1);
}

static _Alignas(16) UW s_stack[512];

// The handler of code 0 starts over that of code 2, and ends the task.
static void nesting_handler(INT texcd) {
  ++s_handlers;
  test_change_fpu(HANDLER_PATTERN, ALL_FLAGS_UPWARD);
  if (texcd == 2) {
    (void)tk_ras_tex(TSK_SELF, 0);
  }
  tk_ext_tsk();
}

static void raise_on_first_start(INT stacd, void *exinf) {
  (void)exinf;
  test_read_fpu(s_seen);
  if (stacd == 0) {
    (void)tk_def_tex(
        TSK_SELF, &(T_DTEX){.texatr = TA_HLNG, .texhdr = (FP)nesting_handler});
    (void)tk_ena_tex(TSK_SELF, CODE_0 | CODE_2);
    (void)tk_ras_tex(TSK_SELF, 2);
  }
  tk_ext_tsk();
}

static void task_ended_in_nested_handler_restarts_from_zero(void) {
  s_handlers = 0;
  const ID id =
      tk_cre_tsk(&(T_CTSK){.tskatr = TA_HLNG | TA_USERBUF | TA_RNG1 | TA_FPU,
                           .task = (FP)raise_on_first_start,
                           .itskpri = RAISER_PRIORITY,
                           .stksz = sizeof(s_stack),
                           .bufptr = s_stack});
  TEST_ASSERT_GREATER_THAN(0, id);
  // The task runs above the case, so it has ended when each call returns.
  TEST_ASSERT_EQUAL_INT(E_OK, tk_sta_tsk(id, 0));
  TEST_ASSERT_EQUAL_UINT(2, s_handlers);
  s_seen[0] = 1;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_sta_tsk(id, 1));
  TEST_ASSERT_EACH_EQUAL_HEX32(0, s_seen, TEST_FPU_WORDS);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_del_tsk(id));
}

// A task made with TA_RNG0 may not have a handler.
#define CASE_FPU_RNG1(fn) {#fn, fn, TA_FPU | TA_RNG1}

static const test_case_t s_cases[] = {
    CASE_FPU_RNG1(exception_handler_does_not_change_registers),
    CASE_FPU_RNG1(handler_started_as_raiser_waits_does_not_change_registers),
    CASE_FPU_RNG1(handler_that_waits_keeps_both_contexts),
    CASE_FPU_RNG1(end_tex_starts_next_handler),
    CASE(task_ended_in_nested_handler_restarts_from_zero),
};

TEST_SUITE_MAIN("fpu-exception", s_cases, 5000)
