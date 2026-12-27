/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

  .section .reset, "ax", @progbits
  .global _flash_start, @function
  .balign 4
_flash_start:
  .option push
  .option norelax   /* gp is not set until _start */
  la t0, _data_load
  la t1, _data_start
  la t2, _data_end
  .option pop
1:
  bgeu t1, t2, 2f
  lw t3, 0(t0)
  sw t3, 0(t1)
  addi t0, t0, 4
  addi t1, t1, 4
  j 1b
2:
  tail _start
