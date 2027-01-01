/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

/* See spin_with_fpu.h. */
#include "asm/rv32/address.h"

  .macro EACH_REGISTER do, pattern
  .irp n, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, \
          20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
  \do \n, \pattern
  .endr
  .endm

  .macro LOAD_ONE n, pattern
  addi t0, \pattern, \n
  fmv.w.x f\n, t0
  .endm

  .macro CHECK_ONE n, pattern
  addi t0, \pattern, \n
  fmv.x.w t1, f\n
  beq t0, t1, 1f
  ori a0, a0, 1 /* TEST_FPU_REGISTER_CHANGED */
1:
  .endm

  /* Change t0 and t1. */
  .macro LOAD_FPU pattern, fcsr
  EACH_REGISTER LOAD_ONE, \pattern
  csrw fcsr, \fcsr
  .endm

  /* Sets the bits of a0 for what does not hold its value. */
  .macro CHECK_FPU pattern, fcsr
  csrr t0, fcsr
  beq t0, \fcsr, 1f
  ori a0, a0, 2 /* TEST_FPU_FCSR_CHANGED */
1:
  EACH_REGISTER CHECK_ONE, \pattern
  .endm

  .text
  .global test_spin_with_fpu, @function
  .balign 4
test_spin_with_fpu:
  LOAD_FPU a2, a3
  beqz a4, 1f
  sb a5, 0(a4)
1:
  li t0, TKM_BOARD_MTIME_ADDRESS
2:
  lw t1, 0(a0)
  bnez t1, 3f
  lw t1, 0(t0)
  sub t1, t1, a1
  bltz t1, 2b
  li a0, 4 /* TEST_FPU_WAIT_FAILED */
  j 4f
3:
  li a0, 0
4:
  CHECK_FPU a2, a3
  ret

  .global test_delay_with_fpu, @function
  .balign 4
test_delay_with_fpu:
  addi sp, sp, -16
  sw ra, 0(sp)
  sw s0, 4(sp)
  sw s1, 8(sp)
  mv s0, a1
  mv s1, a2
  LOAD_FPU s0, s1
  call tk_dly_tsk
  snez a0, a0
  slli a0, a0, 2 /* TEST_FPU_WAIT_FAILED */
  CHECK_FPU s0, s1
  lw ra, 0(sp)
  lw s0, 4(sp)
  lw s1, 8(sp)
  addi sp, sp, 16
  ret

  .macro STORE_ONE n, values
  fmv.x.w t0, f\n
  sw t0, \n*4(\values)
  .endm

  .global test_read_fpu, @function
  .balign 4
test_read_fpu:
  csrr t0, fcsr
  sw t0, 32*4(a0)
  EACH_REGISTER STORE_ONE, a0
  ret
