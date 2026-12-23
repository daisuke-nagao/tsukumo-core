/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

/*
 * Entry of hart 0 after the boot ROM. The ROM leaves gp and mtvec as its own
 * and traps into a silent wfi loop, so both are set here. A trap before mtvec
 * is set stays silent. One after it calls trap_report(), which prints mcause
 * and mepc once the UART is set up; before that the UART is still in reset
 * and the report may not appear.
 */
  .section .text
  .global _start
_start:
  .option push
  .option norelax
  la gp, __global_pointer$
  .option pop
  la sp, _stack_end
  la t0, trap_entry
  csrw mtvec, t0

  la t0, _bss_start
  la t1, _bss_end
1:
  bgeu t0, t1, 2f
  sw zero, 0(t0)
  addi t0, t0, 4
  j 1b
2:
  call main
3:
  wfi
  j 3b

  /* mtvec in direct mode needs a 4-byte aligned address. */
  .balign 4
trap_entry:
  la sp, _stack_end
  csrr a0, mcause
  csrr a1, mepc
  call trap_report
4:
  wfi
  j 4b
