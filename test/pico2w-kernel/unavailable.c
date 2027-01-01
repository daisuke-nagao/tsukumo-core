/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Refers to every API of the interrupt management and of the physical timers.
// The declarations are there on every board. For the Raspberry Pi Pico 2 W,
// which supports them all, the program has to link (available.elf). Without an
// interrupt controller the link must fail for each of them (unavailable.elf):
// no-plic-unavailable in test/CMakeLists.txt lists the symbols that the linker
// has to report.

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
