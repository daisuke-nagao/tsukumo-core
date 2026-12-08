/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// A real UART PLIC interrupt breaks an inner guard word in its raw handler.
// The public inline return must stop before it resumes this task. Timer and
// software interrupts stay masked, and the handler disables the UART source, so
// a later trap cannot hide a missing check in TKMC_RET_INT_ASM.

#include <tk/tkernel.h>

#include "asm/rv32/isr_guard.h"
#include "panic_expect.h"
#include "putstring.h"
#include "qemu_virt.h"

extern unsigned char _isr_stack_guard[];
extern void panic_isr_stack_asm_entry(void);

static const char s_case_name[] = "public_asm_return_with_broken_guard_stops";

void usermain(int _a0) {
  (void)_a0;

  CONST T_DINT dint = {
      .intatr = TA_ASM,
      .inthdr = (FP)panic_isr_stack_asm_entry,
  };
  ER defined = tk_def_int(UART_IRQ, &dint);
  if (defined != E_OK) {
    test_fail(":panic-isr-stack-asm:FAIL:", "tk_def_int failed");
  }

  panic_expect.mcause = TKMC_TRAP_ISR_STACK_OVERFLOW;
  panic_expect.mtval = (UW)_isr_stack_guard;
  panic_expect.case_name = s_case_name;

  // Leave only machine external interrupts enabled. If the inline return
  // misses the broken guard, the task cannot take a later timer or software
  // trap that reports the same failure.
  __asm__ volatile("csrc mie, %0" : : "r"(MIE_TIMER_AND_SOFTWARE) : "memory");

  EnableInt(UART_IRQ, PLIC_LOWEST_LEVEL);
  putstring("RUN ");
  putstring(s_case_name);
  putstring("\n");

  // The UART's THRE request becomes pending on the IER write. The next
  // instruction is also the expected task resume PC in the panic record.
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
