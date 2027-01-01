/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Only a TA_FPU task may use the FPU. A task without the attribute, and an
// interrupt handler even over a TA_FPU task, would change the registers of the
// task that owns them, so the kernel keeps the FPU off there and a
// floating-point instruction stops the system. FPU_IN_HANDLER chooses which of
// the two this ELF does. The verdict comes from the replaced tkmc_panic() in
// test/panic_hook.c.

#include <tk/tkernel.h>

#include "panic_expect.h"
#include "runner.h"

// mtval holds the instruction itself.
static void use_fpu(void) {
  panic_expect.mcause = ILLEGAL_INSTRUCTION;
  __asm__ volatile("la t0, 1f\n"
                   "sw t0, %0\n"
                   "lw t0, 0(t0)\n"
                   "sw t0, %1\n"
                   ".balign 4\n"
                   "1: fmv.w.x f0, zero\n"
                   : "=m"(panic_expect.mepc), "=m"(panic_expect.mtval)
                   :
                   : "t0");
}

#if FPU_IN_HANDLER

static void handler(void *exinf) {
  (void)exinf;
  use_fpu();
}

static void fpu_instruction_in_a_handler_stops_system(void) {
  tk_cre_cyc(&(T_CCYC){.cycatr = TA_HLNG | TA_STA | TA_PHS,
                       .cychdr = (FP)handler,
                       .cyctim = 20,
                       .cycphs = 20});
  // The task may use the FPU, before the handler runs and while it does.
  __asm__ volatile("1: fmv.w.x f0, zero\n"
                   "j 1b");
}

static const test_case_t s_cases[] = {
    CASE_FPU(fpu_instruction_in_a_handler_stops_system),
};

#else

static void fpu_instruction_in_a_task_without_ta_fpu_stops_system(void) {
  use_fpu();
}

static const test_case_t s_cases[] = {
    CASE(fpu_instruction_in_a_task_without_ta_fpu_stops_system),
};

#endif

TEST_SUITE_MAIN("panic-fpu", s_cases, 2000)
