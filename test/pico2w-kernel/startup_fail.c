/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Replaces the weak functions of the kernel that stop the system without a
// word, so that a run of a suite on the board says what ended it.
// test/panic_fail.c does it for a fatal trap.

#include <tk/tkernel.h>

#include "finish.h"
#include "panic.h"
#include "putstring.h"

__attribute__((__noreturn__)) void tkmc_startup_panic(tkmc_startup_stage stage,
                                                      ER error) {
  putstring(":FAIL: startup failed stage=");
  puthex((UW)stage);
  putstring(" error=");
  puthex((UW)error);
  putstring("\n");
  test_exit(1);
}

__attribute__((__noreturn__)) void tkmc_context_panic(tkmc_context_api api) {
  putstring(":FAIL: call from an invalid context api=");
  puthex((UW)api);
  putstring("\n");
  test_exit(1);
}
