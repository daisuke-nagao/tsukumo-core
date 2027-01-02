/*
 * SPDX-FileCopyrightText: 2027 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// DI() and EI() that also measure the longest section with interrupts disabled,
// in instructions. With TSUKUMO_TEST_MEASURE_DI the kernel is compiled with
// this header in front of every C file (-include), so no kernel source changes.

#ifndef UUID_01A2D27F_3B00_7B43_9F46_A757AAADB1B2
#define UUID_01A2D27F_3B00_7B43_9F46_A757AAADB1B2

#include <sys/interrupt.h>

// Weak, because every file that includes this header defines them.
__attribute__((weak)) UW test_di_start;
__attribute__((weak)) UW test_di_longest; // A suite may set it back to 0.

static inline UW test_di_instret(void) {
  UW v;
  asm volatile("csrr %0, minstret" : "=r"(v));
  return v;
}

#undef DI
#undef EI

// Interrupts that were already disabled mean an outer section, whose start must
// stay.
#define DI(intsts)                                                             \
  do {                                                                         \
    asm volatile("csrrci %0, mstatus, %1"                                      \
                 : "=r"(intsts)                                                \
                 : "i"(MSTATUS_MIE)                                            \
                 : "memory");                                                  \
    if (((intsts) & MSTATUS_MIE) != 0) {                                       \
      test_di_start = test_di_instret();                                       \
    }                                                                          \
    intsts |= ~MSTATUS_MIE;                                                    \
  } while (0)

// The section is measured before the interrupts are enabled, so that no
// interrupt handler counts as a part of it.
#define EI(intsts)                                                             \
  do {                                                                         \
    if ((intsts) == 0 || ((intsts) & MSTATUS_MIE) != 0) {                      \
      UW test_di_used = test_di_instret() - test_di_start;                     \
      if (test_di_used > test_di_longest) {                                    \
        test_di_longest = test_di_used;                                        \
      }                                                                        \
      asm volatile("csrsi mstatus, %0" ::"i"(MSTATUS_MIE) : "memory");         \
    } else {                                                                   \
      asm volatile("csrci mstatus, %0" ::"i"(MSTATUS_MIE) : "memory");         \
    }                                                                          \
  } while (0)

#endif /* UUID_01A2D27F_3B00_7B43_9F46_A757AAADB1B2 */
