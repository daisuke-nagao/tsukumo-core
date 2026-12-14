/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The application of the consumer test. It defines usermain(), which the kernel
// library leaves to the application, and checks that it was built with the
// board it chose: board.h from that board's directory, and the linker script
// of that directory, and the kernel with the configuration it chose: the
// application's tsukumo_config.h allows one cyclic handler where the default
// allows four.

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

static void cyclic_handler(void *exinf) { (void)exinf; }

void usermain(INT stacd) {
  (void)stacd;
  if ((UW)consumer_board_marker != 0x600d) {
    test_fail(":FAIL:",
              "the linker script of the consumer's board is not used");
  }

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
