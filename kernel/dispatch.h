/*
 * SPDX-FileCopyrightText: 2025 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_0195A180_E38C_74B5_9314_CA66B708899A
#define UUID_0195A180_E38C_74B5_9314_CA66B708899A

#include "asm/rv32/address.h"
#include "context.h"
#include "task.h"
#include <tk/tkernel.h>

#define tkmc_compiler_barrier() asm volatile("" ::: "memory")

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

// Defined in start.c and called to switch tasks on the way out of a trap (by
// the trap entries in start.S, and by tkmc_ret_int_from_sp() in
// intctl_plic.h, where tk_ret_int() goes); returns the frame to resume. The
// QEMU suites that wrap it declare their wrappers with __typeof__(schedule), so
// that a wrapper of another type fails to compile: void * and void ** come back
// the same way on RV32, so no test run would show the difference.
extern void *schedule(void *sp);

// Asks for a task switch, by raising the machine software interrupt. The trap
// that serves the request comes when interrupts are enabled. Interrupts must be
// disabled: a trap taken inside would clear the request that the loop waits
// for.
static inline void dispatch(void) {
  tkmc_compiler_barrier();
  out_w(TKM_BOARD_MSIP_ADDRESS, TKM_BOARD_MSIP_SET);
#ifdef __riscv
  // mip shows the request later than the write (Hazard3 has a register between
  // the two). Without the wait, a caller that enables interrupts and disables
  // them again could go on before the switch, and read the result of a wait
  // that has not ended.
  enum { MIP_MSIP = 1 << 3 };
  UW pending;
  do {
    asm volatile("csrr %0, mip" : "=r"(pending));
  } while ((pending & MIP_MSIP) == 0);
#endif
  tkmc_compiler_barrier();
}

// Picks the task to run next, after a call that may have changed the ready
// queues, and asks for the switch if it is not the running task. Before the
// first task, with no current task, it does neither: the start-up code picks
// the first task and switches to it. Nor does it while dispatch is disabled:
// tk_ena_dsp() picks the task then. Interrupts must be disabled. Inline: the
// timer handler and the mailbox and message buffer calls that the cost suites
// measure call it.
static inline void tkmc_dispatch_if_needed(void) {
  if (current == NULL || tkmc_dispatch_disabled) {
    return;
  }
  next = tkmc_get_highest_priority_task();
  if (next != current) {
    dispatch();
  }
}

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_0195A180_E38C_74B5_9314_CA66B708899A */
