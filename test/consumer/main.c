/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The application of the consumer test. It defines usermain(), which the kernel
// library leaves to the application, and checks that it was built with the
// board it chose: board.h from that board's directory, and the linker script
// of that directory.

#include <tk/tkernel.h>

#include <board.h>

#include "finish.h"
#include "putstring.h"

#ifndef CONSUMER_BOARD_MARKER
#error "board.h is not the one of the consumer's board"
#endif

// Defined by the linker script of the consumer's board (PROVIDE), as an
// address; only that script makes the application link.
extern char consumer_board_marker[];

void usermain(INT stacd) {
  (void)stacd;
  if ((UW)consumer_board_marker != 0x600d) {
    test_fail(":FAIL:",
              "the linker script of the consumer's board is not used");
  }
  putstring("CONSUMER OK\n");
  test_exit(0);
}
