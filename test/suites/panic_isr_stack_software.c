/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The guard below the interrupt stack is broken, and a software interrupt (the
// switch request) is taken. The exit of that trap must stop the system and
// report the overflow (TKMC_TRAP_ISR_STACK_OVERFLOW), the address the trap was
// about to resume, and the guard's address. The case breaks the guard's lowest
// word, the timer suite its highest. Before the check existed, the trap
// returned and the case spun until its time limit. The verdict comes from the
// replaced tkmc_panic() in test/panic_hook.c.
//
// The guard stays broken, so a later exit (the next timer tick) would stop the
// system with the same record. The first instruction the trap resumes at
// therefore spoils the expected cause, and the timer interrupt stays masked in
// mie until then: no timer trap can find the guard first or be taken at that
// address, and only the exit of the software trap can report what the case
// expects.

#include <tk/tkernel.h>

#include "asm/rv32/address.h"
#include "asm/rv32/isr_guard.h"
#include "panic_expect.h"
#include "runner.h"

extern unsigned char _isr_stack_guard[];

enum {
  MIE_TIMER = 1u << 7, // The mie bit of the machine timer interrupt.
  MSIP_RAISE = 1,      // Raises the software interrupt when written to MSIP.
};

static void software_trap_exit_with_broken_guard_stops_system(void) {
  panic_expect.mcause = TKMC_TRAP_ISR_STACK_OVERFLOW;
  panic_expect.mtval = (UW)_isr_stack_guard;
  // mie is not part of a trap frame, so the mask holds through the trap; with
  // the timer masked, the software interrupt is the only trap taken when
  // interrupts come back on, and it resumes at 1.
  __asm__ volatile("csrci mstatus, 8\n"
                   "li t0, %4\n"
                   "csrc mie, t0\n"
                   "la t0, 1f\n"
                   "sw t0, %0\n"
                   "la t0, _isr_stack_guard\n"
                   "sw zero, 0(t0)\n"
                   "li t0, %2\n"
                   "li t1, %3\n"
                   "sw t1, 0(t0)\n"
                   "csrsi mstatus, 8\n"
                   "1: sw zero, %1\n"
                   "li t0, %4\n"
                   "csrs mie, t0\n"
                   "2: j 2b\n"
                   : "=m"(panic_expect.mepc), "=m"(panic_expect.mcause)
                   : "i"(TKM_BOARD_MSIP_ADDRESS), "i"(MSIP_RAISE),
                     "i"(MIE_TIMER)
                   : "t0", "t1", "memory");
}

static const test_case_t s_cases[] = {
    CASE(software_trap_exit_with_broken_guard_stops_system),
};

TEST_SUITE_MAIN("panic-isr-stack-software", s_cases, 2000)
