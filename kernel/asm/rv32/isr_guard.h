/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A25459_47D2_7763_8AF3_3441DFC83ACA
#define UUID_01A25459_47D2_7763_8AF3_3441DFC83ACA

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

/*
 * The guard below the interrupt stack (linker.ld): TKMC_ISR_STACK_GUARD_BYTES
 * at _isr_stack_guard, each word TKMC_ISR_STACK_GUARD_WORD. With
 * TKERNEL_CHECK_ISR_STACK the start code writes it, and every trap exit through
 * the kernel that goes back to a task checks it (start.S). Macros, not enums,
 * because start.S includes this file too.
 *
 * The word is neither 0, which a skipped write would leave in RAM that the
 * loader cleared, nor the paint of test/isr_stack.h.
 */
#define TKMC_ISR_STACK_GUARD_BYTES 16
#define TKMC_ISR_STACK_GUARD_WORD 0x15a5c0de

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
