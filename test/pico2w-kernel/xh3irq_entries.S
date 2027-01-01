/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <tk/asm/rv32/interrupt.h>

/*
 * The TA_ASM entry of the suites xh3irq and xh3irq-depth: xh3irq_asm_callback()
 * runs the handler and returns nonzero to leave by the direct return, 0 to leave
 * through tk_ret_int.
 */
  .text
  .global xh3irq_asm_entry, @function
  .balign 4
xh3irq_asm_entry:
  mv s0, sp
  call xh3irq_asm_callback
  mv sp, s0
  beqz a0, 1f
  TKMC_RET_INT_ASM
1:
  tail tk_ret_int
