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
// default allows four. It also turns on the DS object names, which are off by
// default, so this is the test of the names on RV32.

#include <tk/dbgspt.h>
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
_Static_assert(TK_SUPPORT_DSNAME, "the service profile has no object names");

#if __riscv_xlen == 32
// The layout of the packets that the specification gives.
_Static_assert(__builtin_offsetof(T_CTSK, dsname) == 20, "T_CTSK");
_Static_assert(__builtin_offsetof(T_CMBF, dsname) == 16, "T_CMBF");
_Static_assert(__builtin_offsetof(T_CMBF, bufptr) == 24, "T_CMBF");
_Static_assert(__builtin_offsetof(T_CMPL, dsname) == 12, "T_CMPL");
_Static_assert(__builtin_offsetof(T_CCYC, dsname) == 20, "T_CCYC");
#endif

// Defined by the linker script of the consumer's board (PROVIDE), as an
// address; only that script makes the application link.
extern char consumer_board_marker[];

static void cyclic_handler(void *exinf) { (void)exinf; }

// The cyclic handler was created with the name "cyc_name".
static void check_object_names(ID cycid) {
  static const char expected[] = "cyc_name";
  UB name[9];
  for (UINT i = 0; i < sizeof name; ++i) {
    name[i] = 0xa5;
  }
  if (td_ref_dsname(TN_CYC, cycid, name) != E_OK) {
    test_fail(":FAIL:", "td_ref_dsname() refuses a named cyclic handler");
  }
  for (UINT i = 0; i < sizeof name; ++i) {
    if (name[i] != (UB)expected[i]) {
      test_fail(":FAIL:", "td_ref_dsname() reads another name");
    }
  }
  // The initial task has no name.
  if (td_set_dsname(TN_TSK, TSK_SELF, name) != E_OBJ) {
    test_fail(":FAIL:", "td_set_dsname() names a task without TA_DSNAME");
  }
  // No call of this application links the mutex module.
  if (td_ref_dsname(TN_MTX, 1, name) != E_NOEXS) {
    test_fail(":FAIL:", "td_ref_dsname() finds a mutex");
  }
}

void usermain(INT stacd) {
  (void)stacd;
  if ((tkm_ureg)consumer_board_marker != 0x600d) {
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
                     .cycatr = TA_HLNG | TA_DSNAME,
                     .cychdr = (FP)cyclic_handler,
                     .cyctim = 100,
                     .cycphs = 0,
                     .dsname = {'c', 'y', 'c', '_', 'n', 'a', 'm', 'e'}};
  const ID cycid = tk_cre_cyc(&pk);
  if (cycid <= 0) {
    test_fail(":FAIL:", "the first cyclic handler is refused");
  }
  if (tk_cre_cyc(&pk) != E_LIMIT) {
    test_fail(":FAIL:", "CFN_MAX_CYCID of the consumer's config is not used");
  }
  check_object_names(cycid);
  putstring("CONSUMER OK\n");
  test_exit(0);
}
