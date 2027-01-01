/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Waits with known values in every floating-point register, and checks them
// afterwards. They are written in assembly because under the ilp32 ABI a C
// function may change any of these registers, and the compiler then saves what
// it needs itself, which would hide a kernel that does not.

#ifndef UUID_01A2D10F_D548_7EA3_9DD3_E705585ADF86
#define UUID_01A2D10F_D548_7EA3_9DD3_E705585ADF86

#include <tk/tkernel.h>

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

/// What the waits return, as an OR.
enum {
  TEST_FPU_REGISTER_CHANGED = 1,
  TEST_FPU_FCSR_CHANGED = 2,
  TEST_FPU_WAIT_FAILED = 4,
};

/// Puts pattern + n in fn and fcsr in fcsr, waits for *flag to become nonzero,
/// and compares. The wait fails when the machine timer reaches deadline first.
/// Once the registers hold their values it stores value at *reg, which arms an
/// interrupt, unless reg is NULL.
extern UW test_spin_with_fpu(volatile UW *flag, UW deadline, UW pattern,
                             UW fcsr, volatile UB *reg, UB value);

/// The same around tk_dly_tsk(ms). The wait fails if that returns an error.
extern UW test_delay_with_fpu(RELTIM ms, UW pattern, UW fcsr);

/// Puts pattern + n in fn and fcsr in fcsr, and returns at once.
static inline void test_change_fpu(UW pattern, UW fcsr) {
  volatile UW flag = 1;
  (void)test_spin_with_fpu(&flag, 0, pattern, fcsr, NULL, 0);
}

/// Stores f0 to f31 and then fcsr. A task that calls this before anything else
/// sees what it starts with.
enum { TEST_FPU_WORDS = 33 };
extern void test_read_fpu(UW values[TEST_FPU_WORDS]);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A2D10F_D548_7EA3_9DD3_E705585ADF86 */
