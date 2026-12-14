/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The application of the consumer test. It defines usermain(), which the kernel
// library leaves to the application, and checks that it was built with the
// board it chose (the tsukumo_board.h and the linker script of that board's
// directory) and that the kernel was built with the board and the configuration
// it chose. The board allows PLIC priorities up to 6 where QEMU virt allows 7,
// and the application's tsukumo_config.h allows one cyclic handler where the
// default allows four.

#include <tk/tkernel.h>

#include <tsukumo_board.h>

#include "finish.h"
#include "putstring.h"

#ifndef CONSUMER_BOARD_MARKER
#error "tsukumo_board.h is not the one of the consumer's board"
#endif

// The application reads the same configuration as the kernel.
_Static_assert(CFN_MAX_CYCID == 1,
               "the application does not read the consumer's tsukumo_config.h");

// Defined by the linker script of the consumer's board (PROVIDE), as an
// address; only that script makes the application link.
extern char consumer_board_marker[];

static void cyclic_handler(void *exinf) { (void)exinf; }

void usermain(INT stacd) {
  (void)stacd;
  if ((UW)consumer_board_marker != 0x600d) {
    test_fail(":FAIL:",
              "the linker script of the consumer's board is not used");
  }

  // EnableInt() writes nothing for a priority above the highest of the board,
  // so the priority register of the source shows which board the kernel read.
  // Source 1 is no device that QEMU raises here.
  const UW priority_of_source_1 =
      PLIC_BASE_ADDRESS + PLIC_PRIORITY_OFFSET + 4 * 1;
  EnableInt(1, 7);
  if (in_w(priority_of_source_1) != 0) {
    test_fail(":FAIL:", "the kernel did not read the consumer's board");
  }
  EnableInt(1, 6);
  if (in_w(priority_of_source_1) != 6) {
    test_fail(":FAIL:", "EnableInt() refuses a priority that the board allows");
  }
  DisableInt(1);

  const T_CCYC pk = {.exinf = NULL,
                     .cycatr = TA_HLNG,
                     .cychdr = (FP)cyclic_handler,
                     .cyctim = 100,
                     .cycphs = 0};
  if (tk_cre_cyc(&pk) <= 0) {
    test_fail(":FAIL:", "the first cyclic handler is refused");
  }
  if (tk_cre_cyc(&pk) != E_LIMIT) {
    test_fail(":FAIL:", "CFN_MAX_CYCID of the consumer's config is not used");
  }
  putstring("CONSUMER OK\n");
  test_exit(0);
}
