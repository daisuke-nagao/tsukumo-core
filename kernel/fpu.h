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

/// f0 to f31 and fcsr of a TA_FPU task that is not running. It lies at the top
/// of the stack of the task, above the first frame. Aligned to 16 bytes, so
/// that the frame below it stays so.
typedef struct FpuContext {
  UW f[32];
  UW fcsr;
} __attribute__((aligned(16))) FpuContext;
_Static_assert(sizeof(FpuContext) == 144,
               "FpuContext must be 33 words, padded to 144 bytes");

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

#else

#define TKMC_FPU_ATR 0U

static inline SZ tkmc_fpu_reserve(ATR tskatr) {
  (void)tskatr;
  return 0;
}
static inline void tkmc_fpu_init_context(const TCB *tcb) { (void)tcb; }

#endif

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A2D10F_D544_7B31_9284_72FA2B227DFB */
