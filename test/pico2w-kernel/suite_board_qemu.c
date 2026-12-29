/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// suite_board.c for QEMU virt, which needs no preparation and sends each
// character at once.

// The console and the end of a run of the QEMU suites do the work here.
#undef TEST_BOARD_HOOKS

#include "finish.h"
#include "putstring.h"
#include "suite_board.h"

void prepare_suite_board(void) {}

void flush_suite_board(void) {}

__attribute__((__noreturn__)) void stop_suite_board(UW failures) {
  test_exit(failures);
}

extern void test_board_putc(INT c);
void test_board_putc(INT c) { tkmc_putchar(c); }
