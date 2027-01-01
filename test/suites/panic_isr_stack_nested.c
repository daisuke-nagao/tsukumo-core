/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// A handler has used the whole interrupt stack, to its last byte, when an
// interrupt of a higher priority nests. The frame of the nested trap is then
// the first thing below the stack, where the guard is, so it must break the
// guard, and the exit of the outer trap must stop the system. No other code
// writes the guard: what the nested trap calls lies below the frame.
//
// The timer and software interrupts stay masked, and both handlers turn their
// source off, so no later trap can report the overflow instead.

#include <tk/tkernel.h>

#include "asm/rv32/isr_guard.h"
#include "panic_expect.h"
#include "putstring.h"
#include "qemu_virt.h"

extern unsigned char _isr_stack_guard[];

static volatile UW s_inner_ran;

static void inner(UINT intno) {
  (void)intno;
  rtc_quiet();
  s_inner_ran = 1;
}

static void outer(UINT intno) {
  (void)intno;
  out_b(UART_IER, 0);
  rtc_set_alarm();
  out_w(RTC_IRQ_ENABLED, 1);
  // s1 and s2 survive the nested trap, so they keep the stack pointer and the
  // address of the flag. The stack is given back before C runs again.
  __asm__ volatile("mv s1, sp\n"
                   "mv s2, %0\n"
                   "la sp, _isr_stack_start\n"
                   "csrsi mstatus, 8\n"
                   "1: lw t0, 0(s2)\n"
                   "beqz t0, 1b\n"
                   "csrci mstatus, 8\n"
                   "mv sp, s1\n"
                   :
                   : "r"(&s_inner_ran)
                   : "t0", "s1", "s2", "memory");
}

void usermain(int _a0) {
  (void)_a0;

  CONST T_DINT outer_dint = {.intatr = TA_HLNG, .inthdr = (FP)outer};
  CONST T_DINT inner_dint = {.intatr = TA_HLNG, .inthdr = (FP)inner};
  if (tk_def_int(UART_IRQ, &outer_dint) != E_OK ||
      tk_def_int(RTC_IRQ, &inner_dint) != E_OK) {
    test_fail(":panic-isr-stack-nested:FAIL:", "tk_def_int failed");
  }

  panic_expect.mcause = TKMC_TRAP_ISR_STACK_OVERFLOW;
  panic_expect.mtval = (UW)_isr_stack_guard;

  __asm__ volatile("csrc mie, %0" : : "r"(MIE_TIMER_AND_SOFTWARE) : "memory");

  EnableInt(RTC_IRQ, PLIC_LOWEST_LEVEL + 1);
  EnableInt(UART_IRQ, PLIC_LOWEST_LEVEL);

  // The next instruction after the store is where the trap would resume.
  __asm__ volatile("la t0, 1f\n"
                   "sw t0, %0\n"
                   "li t0, %1\n"
                   "li t1, %2\n"
                   "sb t1, 0(t0)\n"
                   "1: j 1b\n"
                   : "=m"(panic_expect.mepc)
                   : "i"(UART_IER), "i"(IER_THRE)
                   : "t0", "t1", "memory");
}
