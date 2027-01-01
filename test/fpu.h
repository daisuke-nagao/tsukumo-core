/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A2D10F_D53F_7860_AEF3_23CA1AAFD088
#define UUID_01A2D10F_D53F_7860_AEF3_23CA1AAFD088

/// Lets the calling task use floating-point instructions (mstatus.FS). The
/// kernel does not turn the FPU on, and does not save its registers, so only
/// one task of a suite may use them. Does nothing in a build without them.
static inline void test_turn_fpu_on(void) {
#ifdef __riscv_flen
  __asm__ volatile("csrs mstatus, %0" : : "r"(3 << 13));
#endif
}

#endif /* UUID_01A2D10F_D53F_7860_AEF3_23CA1AAFD088 */
