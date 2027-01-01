/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Waits with known values in every floating-point register, and checks them
// afterwards. They are written in assembly because under the ilp32 ABI a C
// function may change any of these registers, and the compiler then saves what
// it needs itself, which would hide a kernel that does not.
//
// The value of fn is pattern + n. A register of 64 bits has that in the lower
// half and TEST_FPU_UPPER_HALF + n in the upper one: no float, whose upper half
// is all ones, and so no value that survives a save of 32 bits.

#ifndef UUID_01A2D10F_D548_7EA3_9DD3_E705585ADF86
#define UUID_01A2D10F_D548_7EA3_9DD3_E705585ADF86

#define TEST_FPU_UPPER_HALF 0x40080000

#ifndef __ASSEMBLER__

#include <tk/tkernel.h>
#include <unity.h>

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

/// What the waits return, as an OR.
enum {
  TEST_FPU_REGISTER_CHANGED = 1,
  TEST_FPU_FCSR_CHANGED = 2,
  TEST_FPU_WAIT_FAILED = 4,
};

/// Puts the values of pattern in f0 to f31 and fcsr in fcsr, waits for *flag to
/// become nonzero, and compares. The wait fails when the machine timer reaches
/// deadline first. Once the registers hold their values it stores value at
/// *reg, which arms an interrupt, unless reg is NULL.
extern UW test_spin_with_fpu(volatile UW *flag, UW deadline, UW pattern,
                             UW fcsr, volatile UB *reg, UB value);

/// The same around tk_dly_tsk(ms). The wait fails if that returns an error.
extern UW test_delay_with_fpu(RELTIM ms, UW pattern, UW fcsr);

/// Puts the values of pattern in f0 to f31 and fcsr in fcsr, and returns at
/// once.
static inline void test_change_fpu(UW pattern, UW fcsr) {
  volatile UW flag = 1;
  (void)test_spin_with_fpu(&flag, 0, pattern, fcsr, NULL, 0);
}

/// Stores f0 to f31 and then fcsr. A task that calls this before anything else
/// sees what it starts with.
extern void test_read_fpu(T_COP0REG *registers);

/// How many words a register takes: the checks compare words, as Unity has no
/// 64-bit asserts on RV32.
enum { TEST_FPU_REGISTER_WORDS = TKERNEL_FPU_FLEN / 32 };

/// The value of fn.
static inline tkm_freg test_fpu_value(UW pattern, UINT n) {
  return (tkm_freg)((UD)(TEST_FPU_UPPER_HALF + n) << 32 | (pattern + n));
}

/// Checks registers for the values of pattern and for fcsr.
static inline void test_assert_fpu(UW pattern, UW fcsr,
                                   const T_COP0REG *registers) {
  for (UINT n = 0; n < 32; ++n) {
    const tkm_freg expected = test_fpu_value(pattern, n);
    TEST_ASSERT_EQUAL_HEX32_ARRAY(&expected, &registers->f[n],
                                  TEST_FPU_REGISTER_WORDS);
  }
  TEST_ASSERT_EQUAL_HEX32(fcsr, registers->fcsr);
}

/// Checks registers for 0 in all of them.
static inline void test_assert_fpu_is_zero(const T_COP0REG *registers) {
  TEST_ASSERT_EACH_EQUAL_HEX32(0, registers->f, 32 * TEST_FPU_REGISTER_WORDS);
  TEST_ASSERT_EQUAL_HEX32(0, registers->fcsr);
}

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* __ASSEMBLER__ */

#endif /* UUID_01A2D10F_D548_7EA3_9DD3_E705585ADF86 */
