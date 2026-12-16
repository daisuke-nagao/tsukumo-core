/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A19136_FEE9_7893_9BDD_1562393FACCE
#define UUID_01A19136_FEE9_7893_9BDD_1562393FACCE

#include "task.h"

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

// How many trap entries the CPU is inside: the RV32 timer, external-interrupt
// and dispatch trap entries add 1 on entry and take it off before the task
// resumes. It is above 1 only in an external interrupt that a handler with
// interrupts on lets a source of a higher priority interrupt (see
// docs/kernel/interrupts.md). Internal to the kernel: callers ask
// tkmc_in_isr().
// Single hart only.
extern volatile UINT tkmc_isr_depth;

static inline BOOL tkmc_in_isr(void) { return tkmc_isr_depth != 0; }

// Whether dispatch is disabled: tk_dis_dsp() sets it and tk_ena_dsp() clears
// it. It does not count, so one tk_ena_dsp() enables dispatch after any number
// of tk_dis_dsp(). A task that outranks the running one does not preempt it
// while this is set (see tkmc_dispatch_if_needed() in dispatch.h). Single hart
// only; written with interrupts disabled.
extern volatile BOOL tkmc_dispatch_disabled;

// Whether the caller may give up the processor: a task with interrupts enabled
// and dispatch enabled. Interrupts disabled or an ISR running (the switch is
// taken only when the trap returns or interrupts come back on), no running task
// and dispatch disabled (no other task may take the processor) all say no.
// intsts is the interrupt state saved on API entry, before DI().
static inline BOOL tkmc_can_block(UINT intsts) {
  return !isDI(intsts) && current != NULL && !tkmc_in_isr() &&
         !tkmc_dispatch_disabled;
}

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A19136_FEE9_7893_9BDD_1562393FACCE */
