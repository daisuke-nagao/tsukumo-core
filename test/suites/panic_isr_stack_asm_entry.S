/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <tk/asm/rv32/interrupt.h>

  .text
  .global panic_isr_stack_asm_entry, @function
  .balign 4
panic_isr_stack_asm_entry:
  /* Keep the request from retriggering if the guard check is removed. */
  /* a0 is the PLIC source number at a raw TA_ASM entry. */
  call DisableInt

  /* Word 1 is inside the guard, away from both stack boundaries. */
  la t0, _isr_stack_guard
  li t1, TKMC_ISR_STACK_GUARD_WORD
  not t1, t1
  sw t1, 4(t0)
  TKMC_RET_INT_ASM
