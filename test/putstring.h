/*
 * SPDX-FileCopyrightText: 2025 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef UUID_0194511A_FCFC_7A1D_B75D_151971DE4900
#define UUID_0194511A_FCFC_7A1D_B75D_151971DE4900

#include <tk/tkernel.h>

#include "finish.h"
#include "qemu_virt.h"

// TEST_BOARD_HOOKS is for a program that runs on another board than QEMU virt:
// it defines the output of a character and, for finish.h, the end of the run.
#ifdef TEST_BOARD_HOOKS
extern void test_board_putc(INT c);
static inline void tkmc_putchar(INT c) { test_board_putc(c); }
#else
static inline void tkmc_putchar(INT c) { out_w(UART_BASE, c); }
#endif

static inline void putstring(const char *str) {
  while (*str != '\0') {
    tkmc_putchar(*str);
    ++str;
  }
}

// Prints a register as 8 hex digits, or 16 on RV64, for the tests that report
// an address or a CSR.
static inline void puthex(tkm_ureg value) {
  static const char digits[] = "0123456789abcdef";
  for (int shift = 8 * (int)sizeof(value) - 4; shift >= 0; shift -= 4) {
    tkmc_putchar(digits[(value >> shift) & 0xf]);
  }
}

// Prints prefix and what on one line and ends the run with status 1. prefix
// holds the ":FAIL:" that ctest looks for.
static inline __attribute__((__noreturn__)) void test_fail(const char *prefix,
                                                           const char *what) {
  putstring(prefix);
  putstring(what);
  putstring("\n");
  test_exit(1);
}

#endif /* UUID_0194511A_FCFC_7A1D_B75D_151971DE4900 */
