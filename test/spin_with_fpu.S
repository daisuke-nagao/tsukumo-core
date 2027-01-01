/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

/* See spin_with_fpu.h. */
#include "asm/rv32/address.h"
#include "spin_with_fpu.h"
#include "spin_with_registers.h"

#if TKERNEL_FPU_FLEN == 64
#define FPU_S fsd
#define FPU_L fld
#define FPU_BYTES 8
#else
#define FPU_S fsw
#define FPU_L flw
#define FPU_BYTES 4
#endif

  .macro EACH_REGISTER do, pattern
  .irp n, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, \
          20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
  \do \n, \pattern
  .endr
  .endm

  /* The values go through the 8 bytes at sp, as RV32 has no instruction that
   * moves 64 bits between integer registers and a floating-point one. */
  .macro LOAD_ONE n, pattern
  addi t0, \pattern, \n
  sw t0, 0(sp)
#if TKERNEL_FPU_FLEN == 64
  li t0, TEST_FPU_UPPER_HALF + \n
  sw t0, 4(sp)
#endif
  FPU_L f\n, 0(sp)
  .endm

  .macro CHECK_ONE n, pattern
  FPU_S f\n, 0(sp)
  addi t0, \pattern, \n
  lw t1, 0(sp)
  bne t0, t1, 1f
#if TKERNEL_FPU_FLEN == 64
  li t0, TEST_FPU_UPPER_HALF + \n
  lw t1, 4(sp)
  bne t0, t1, 1f
#endif
  j 2f
1:
  ori a0, a0, 1 /* TEST_FPU_REGISTER_CHANGED */
2:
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
  addi sp, sp, -16
  LOAD_FPU a2, a3
  beqz a4, 1f
  sb a5, 0(a4)
1:
  li t0, TKM_BOARD_MTIME_ADDRESS
2:
  lw t1, 0(a0)
  bnez t1, 3f
  lw t1, 0(t0)
  TIME_MINUS_DEADLINE t1, a1
  bltz t1, 2b
  li a0, 4 /* TEST_FPU_WAIT_FAILED */
  j 4f
3:
  li a0, 0
4:
  CHECK_FPU a2, a3
  addi sp, sp, 16
  ret

  .global test_delay_with_fpu, @function
  .balign 4
test_delay_with_fpu:
  addi sp, sp, -(16 + 4*TKMC_REGBYTES)
  TKMC_REG_S ra, (16 + 0*TKMC_REGBYTES)(sp)
  TKMC_REG_S s0, (16 + 1*TKMC_REGBYTES)(sp)
  TKMC_REG_S s1, (16 + 2*TKMC_REGBYTES)(sp)
  mv s0, a1
  mv s1, a2
  LOAD_FPU s0, s1
  call tk_dly_tsk
  snez a0, a0
  slli a0, a0, 2 /* TEST_FPU_WAIT_FAILED */
  CHECK_FPU s0, s1
  TKMC_REG_L ra, (16 + 0*TKMC_REGBYTES)(sp)
  TKMC_REG_L s0, (16 + 1*TKMC_REGBYTES)(sp)
  TKMC_REG_L s1, (16 + 2*TKMC_REGBYTES)(sp)
  addi sp, sp, 16 + 4*TKMC_REGBYTES
  ret

  .macro STORE_ONE n, registers
  FPU_S f\n, \n*FPU_BYTES(\registers)
  .endm

  .global test_read_fpu, @function
  .balign 4
test_read_fpu:
  csrr t0, fcsr
  sw t0, 32*FPU_BYTES(a0)
  EACH_REGISTER STORE_ONE, a0
  ret
