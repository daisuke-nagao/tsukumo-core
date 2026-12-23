/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Refers to every API that needs a PLIC. The declarations are there on every
// board, and on a board without a PLIC the link must fail for each of them.
// pico2w-kernel-unavailable in test/CMakeLists.txt lists the symbols that the
// linker has to report.

#include <tk/tkernel.h>

__attribute__((used)) static const FP s_unavailable[] = {
    (FP)tk_def_int, (FP)tk_ret_int,      (FP)EnableInt,
    (FP)DisableInt, (FP)CheckInt,        (FP)ClearInt,
    (FP)EndOfInt,   (FP)SetCtrlIntLevel, (FP)GetCtrlIntLevel};

void usermain(INT stacd) { (void)stacd; }
