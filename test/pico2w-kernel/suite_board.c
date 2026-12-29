/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The console and the end of a run of the suites on the Raspberry Pi Pico 2 W.

#include <tk/tkernel.h>

#include "board.h"
#include "finish.h"
#include "putstring.h"
#include "suite_board.h"

// A fatal error can be reported before usermain() has set the board up. In
// .data, which _start does not clear: regression.c starts the kernel again for
// each suite, and a second board_init() would halt mtime for a moment and reset
// the pin of the UART.
static BOOL s_board_is_ready __attribute__((__section__(".data"))) = FALSE;

void prepare_suite_board(void) {
  if (!s_board_is_ready) {
    board_init();
    s_board_is_ready = TRUE;
  }
}

void test_board_putc(INT c) {
  prepare_suite_board();
  if (c == '\n') {
    board_putc('\r');
  }
  board_putc((char)c);
}

// The FIFO and the shift register of UART0 are empty when BUSY is 0.
void flush_suite_board(void) {
  enum { UART0_FR = 0x40070018, UART_FR_BUSY = 1 << 3 };
  while (in_w(UART0_FR) & UART_FR_BUSY) {
  }
}

// The summary line that Unity has printed is the result.
__attribute__((__noreturn__)) void stop_suite_board(UW failures) {
  (void)failures;
  __asm__ volatile("csrci mstatus, 8");
  for (;;) {
    __asm__ volatile("wfi");
  }
}

// An image of one suite. regression.c has its own, which goes on to the next.
__attribute__((__weak__, __noreturn__)) void test_board_exit(UW failures) {
  stop_suite_board(failures);
}
