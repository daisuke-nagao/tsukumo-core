/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The floating-point registers of tasks created with TA_FPU. In a kernel
// without TKERNEL_SUPPORT_FPU, tk_cre_tsk() refuses the attribute and every
// function here does nothing.

#ifndef UUID_01A2D10F_D544_7B31_9284_72FA2B227DFB
#define UUID_01A2D10F_D544_7B31_9284_72FA2B227DFB

#include <tk/tkernel.h>

#include "task.h"

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

#ifdef TKERNEL_SUPPORT_FPU

/// What tk_cre_tsk() accepts for the FPU.
#define TKMC_FPU_ATR TA_FPU

/// f0 to f31 and fcsr of a TA_FPU task that is not running. Those of the
/// running task are in the CPU, and what is here is old. It lies at the top
/// of the stack of the task, above the first frame. Aligned to 16 bytes, so
/// that the frame below it stays so.
typedef struct FpuContext {
  T_COP0REG registers;
} __attribute__((aligned(16))) FpuContext;
_Static_assert(
    sizeof(FpuContext) == (TKERNEL_FPU_FLEN == 64 ? 272 : 144),
    "FpuContext must be 32 registers and a word, padded to 16 bytes");

/// The bytes at the top of the stack that a task with these attributes keeps
/// for its FpuContext: 0 without TA_FPU.
static inline SZ tkmc_fpu_reserve(ATR tskatr) {
  return (tskatr & TA_FPU) != 0 ? (SZ)sizeof(FpuContext) : 0;
}

/// The context of a TA_FPU task.
static inline FpuContext *tkmc_fpu_context(const TCB *tcb) {
  return (FpuContext *)tcb->stack_end - 1;
}

/// Clears the context of a task that starts, if it has one.
extern void tkmc_fpu_init_context(const TCB *tcb);

/// f0 to f31 and fcsr, to and from *context. They turn the FPU on while they
/// run and leave it off. Interrupts must be disabled.
extern void tkmc_fpu_save(FpuContext *context);
extern void tkmc_fpu_restore(const FpuContext *context);

/// Turns the FPU off for a handler that the kernel calls without a trap, and
/// returns what tkmc_fpu_enable() needs to put it back as it was: 0 if it was
/// off already.
extern UW tkmc_fpu_disable(void);
extern void tkmc_fpu_enable(UW fs);

/// Gives the FPU registers of the CPU to the task that runs next. from is the
/// task that runs until now, or NULL when its registers are thrown away.
/// Interrupts must be disabled, and the FPU stays off until the exit to the
/// task turns it on (TKMC_FPU_FOR_TASK).
extern void tkmc_fpu_switch(const TCB *from, const TCB *to);

/// Puts the registers of the running TA_FPU task below record, and returns the
/// address that the next item goes below: record itself for any other task.
/// The registers must be in the CPU, and interrupts disabled.
extern void *tkmc_fpu_push(const TCB *tcb, void *record);

/// Gives the running task back what tkmc_fpu_push() put below record.
extern void tkmc_fpu_pop(const TCB *tcb, const void *record);

/// What the exit to the current task sets in mstatus: the FS field if the task
/// has TA_FPU, or 0.
extern UW tkmc_fpu_fs;

#else

#define TKMC_FPU_ATR 0U

static inline SZ tkmc_fpu_reserve(ATR tskatr) {
  (void)tskatr;
  return 0;
}
static inline void tkmc_fpu_init_context(const TCB *tcb) { (void)tcb; }
static inline UW tkmc_fpu_disable(void) { return 0; }
static inline void tkmc_fpu_enable(UW fs) { (void)fs; }
static inline void tkmc_fpu_switch(const TCB *from, const TCB *to) {
  (void)from;
  (void)to;
}
static inline void *tkmc_fpu_push(const TCB *tcb, void *record) {
  (void)tcb;
  return record;
}
static inline void tkmc_fpu_pop(const TCB *tcb, const void *record) {
  (void)tcb;
  (void)record;
}

#endif

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A2D10F_D544_7B31_9284_72FA2B227DFB */
