/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <tk/asm/rv32/interrupt.h>

  .text
  .global asm_task_di_ret_entry, @function
  .balign 4
asm_task_di_ret_entry:
  addi sp, sp, -16
  TKMC_REG_S ra, 8(sp)
  call asm_task_di_ret_capture
  TKMC_REG_L ra, 8(sp)
  addi sp, sp, 16
  csrci mstatus, 8
  ret
