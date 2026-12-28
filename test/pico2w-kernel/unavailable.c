/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Refers to every API of the interrupt management and of the physical timers.
// The declarations are there on every board, and the link must fail for each
// API that the board does not support: all of them without an interrupt
// controller, and those that need a PLIC on the Raspberry Pi Pico 2 W.
// no-plic-unavailable and pico2w-kernel-unavailable in test/CMakeLists.txt list
// the symbols that the linker has to report.

#include <tk/tkernel.h>

__attribute__((used)) static const FP s_unavailable[] = {
    (FP)tk_def_int,
    (FP)tk_ret_int,
    (FP)EnableInt,
    (FP)DisableInt,
    (FP)CheckInt,
    (FP)ClearInt,
    (FP)EndOfInt,
    (FP)SetCtrlIntLevel,
    (FP)GetCtrlIntLevel,
    (FP)StartPhysicalTimer,
    (FP)StopPhysicalTimer,
    (FP)GetPhysicalTimerCount,
    (FP)DefinePhysicalTimerHandler,
    (FP)GetPhysicalTimerConfig};

void usermain(INT stacd) { (void)stacd; }
