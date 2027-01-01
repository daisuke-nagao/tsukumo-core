/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The floating-point instructions that the compiler makes for an application
// run on the FPU. The results are compared as 32-bit words. The accrued
// exception flags are the proof that an instruction did the work: a software
// division leaves fcsr as it is.

#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"

enum {
  // IEEE 754 single-precision words.
  ZERO = 0x00000000,
  ONE = 0x3f800000,
  THREE = 0x40400000,
  INFINITY_WORD = 0x7f800000,
  THIRD_TO_NEAREST = 0x3eaaaaab,
  THIRD_TOWARD_ZERO = 0x3eaaaaaa,
  // fcsr: the rounding mode is in bits 5 to 7, the flags are in bits 0 to 4.
  FCSR_ROUNDING_SHIFT = 5,
  ROUND_TO_NEAREST = 0,
  ROUND_TOWARD_ZERO = 1,
  FLAG_INEXACT = 0x01,
  FLAG_DIVIDE_BY_ZERO = 0x08,
};

typedef union {
  UW word;
  float value;
} float_word_t;

typedef struct {
  UW quotient;
  UW fcsr;
} division_t;

// The division has to stay between the two accesses to fcsr, which the compiler
// does not know to depend on it. The volatile reads of the operands and the
// volatile write of the result hold it there, and they keep the compiler from
// working out the quotient itself.
static division_t divide(UW dividend, UW divisor, UW rounding) {
  volatile UW operands[2] = {dividend, divisor};
  volatile UW result;
  float_word_t a, b, quotient;
  division_t division;
  __asm__ volatile("csrw fcsr, %0" : : "r"(rounding << FCSR_ROUNDING_SHIFT));
  a.word = operands[0];
  b.word = operands[1];
  quotient.value = a.value / b.value;
  result = quotient.word;
  __asm__ volatile("csrr %0, fcsr" : "=r"(division.fcsr));
  division.quotient = result;
  return division;
}

static void division_rounds_to_nearest(void) {
  division_t division = divide(ONE, THREE, ROUND_TO_NEAREST);
  TEST_ASSERT_EQUAL_HEX32(THIRD_TO_NEAREST, division.quotient);
  TEST_ASSERT_EQUAL_HEX32(FLAG_INEXACT, division.fcsr);
}

static void division_rounds_toward_zero(void) {
  division_t division = divide(ONE, THREE, ROUND_TOWARD_ZERO);
  TEST_ASSERT_EQUAL_HEX32(THIRD_TOWARD_ZERO, division.quotient);
  TEST_ASSERT_EQUAL_HEX32(
      (ROUND_TOWARD_ZERO << FCSR_ROUNDING_SHIFT) | FLAG_INEXACT, division.fcsr);
}

static void division_by_zero_sets_flag(void) {
  division_t division = divide(ONE, ZERO, ROUND_TO_NEAREST);
  TEST_ASSERT_EQUAL_HEX32(INFINITY_WORD, division.quotient);
  TEST_ASSERT_EQUAL_HEX32(FLAG_DIVIDE_BY_ZERO, division.fcsr);
}

#if TKERNEL_FPU_FLEN == 64

static void double_division_rounds_to_nearest(void) {
  volatile double one = 1.0;
  volatile double three = 3.0;
  volatile union {
    double value;
    UW words[2];
  } third;
  UW fcsr;
  __asm__ volatile("csrw fcsr, zero");
  third.value = one / three;
  __asm__ volatile("csrr %0, fcsr" : "=r"(fcsr));
  TEST_ASSERT_EQUAL_HEX32(0x3fd55555, third.words[1]);
  TEST_ASSERT_EQUAL_HEX32(0x55555555, third.words[0]);
  TEST_ASSERT_EQUAL_HEX32(FLAG_INEXACT, fcsr);
}

#endif

static const test_case_t s_cases[] = {
    CASE_FPU(division_rounds_to_nearest),
    CASE_FPU(division_rounds_toward_zero),
    CASE_FPU(division_by_zero_sets_flag),
#if TKERNEL_FPU_FLEN == 64
    CASE_FPU(double_division_rounds_to_nearest),
#endif
};

TEST_SUITE_MAIN("fpu-smoke", s_cases, 2000)
