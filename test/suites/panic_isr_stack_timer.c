/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The timer handler writes over the guard below the interrupt stack, as a
// handler that overflows the stack would. The exit of the timer trap must stop
// the system and report the overflow (TKMC_TRAP_ISR_STACK_OVERFLOW), the
// address the trap was about to resume, and the guard's address. Before the
// check existed, the trap returned and the case spun until its time limit.
// The verdict comes from the replaced tkmc_panic() in test/panic_hook.c.
//
// The guard stays broken, so a later exit of another kind (the switch request
// of a waking runner task) would stop the system with the same record. The
// next call of the handler therefore spoils the expected cause: only the exit
// of the trap that broke the guard can report what the case expects.

#include <tk/tkernel.h>

#include "asm/rv32/address.h"
#include "asm/rv32/isr_guard.h"
#include "panic_expect.h"
#include "runner.h"

extern unsigned char _isr_stack_guard[];

extern void __real_tkmc_timer_handler(void);

enum { IDLE, ARMED, BROKEN };
static volatile UW s_state = IDLE;

// Breaks the word next to the stack, which an overflow reaches first, in a
// tick that asks for no switch: the exit then resumes the case, at the address
// the case expects.
void __wrap_tkmc_timer_handler(void) {
  if (s_state == BROKEN) {
    panic_expect.mcause = 0;
  }
  __real_tkmc_timer_handler();
  if (s_state == ARMED && in_w(TKM_BOARD_MSIP_ADDRESS) == 0) {
    volatile UW *guard = (volatile UW *)_isr_stack_guard;
    guard[TKMC_ISR_STACK_GUARD_BYTES / 4 - 1] = ~TKMC_ISR_STACK_GUARD_WORD;
    s_state = BROKEN;
  }
}

static void timer_trap_exit_with_broken_guard_stops_system(void) {
  panic_expect.mcause = TKMC_TRAP_ISR_STACK_OVERFLOW;
  panic_expect.mtval = (UW)_isr_stack_guard;
  // The case spins at 1, with interrupts on, from the moment the handler is
  // told to break the guard; the timer trap resumes there.
  __asm__ volatile("la t0, 1f\n"
                   "sw t0, %0\n"
                   "li t0, %2\n"
                   "sw t0, %1\n"
                   "1: j 1b\n"
                   : "=m"(panic_expect.mepc), "=m"(s_state)
                   : "i"(ARMED)
                   : "t0");
}

static const test_case_t s_cases[] = {
    CASE(timer_trap_exit_with_broken_guard_stops_system),
};

TEST_SUITE_MAIN("panic-isr-stack-timer", s_cases, 2000)
