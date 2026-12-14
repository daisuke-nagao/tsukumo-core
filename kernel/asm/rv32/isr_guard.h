/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A25459_47D2_7763_8AF3_3441DFC83ACA
#define UUID_01A25459_47D2_7763_8AF3_3441DFC83ACA

#include <tk/asm/rv32/interrupt.h>

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

/*
 * The guard below the interrupt stack (the board's linker.ld):
 * TKMC_ISR_STACK_GUARD_BYTES at _isr_stack_guard, each word
 * TKMC_ISR_STACK_GUARD_WORD. With TKERNEL_CHECK_ISR_STACK the start code writes
 * it, and each outermost return checks it (start.S and the public assembly
 * interrupt header).
 *
 * The word is neither 0, which a skipped write would leave in RAM that the
 * loader cleared, nor the paint of test/isr_stack.h.
 */
#define TKMC_ISR_STACK_GUARD_BYTES 16

/*
 * The mcause that tkmc_fatal_trap() records when the guard is found broken.
 * 24 is the first exception code that the RISC-V privileged specification
 * leaves for custom use, so no trap of the CPU reports it; the interrupt bit
 * is clear. mepc is then the resume address of the frame the exit was about to
 * resume, and mtval is _isr_stack_guard.
 */
#define TKMC_TRAP_ISR_STACK_OVERFLOW 24

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A25459_47D2_7763_8AF3_3441DFC83ACA */
