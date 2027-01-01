/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "spin_with_registers.h"

/*
 * UW test_spin_with_registers(volatile UW *flag, UW deadline,
 *                              volatile UB *reg, UB value)
 *
 * The spin of spin_with_registers.h, armed by a byte store.
 */
  SPIN test_spin_with_registers, sb

/*
 * UW test_spin_with_temporaries(volatile UW *flag, UW deadline,
 *                                volatile UB *reg, UB value)
 *
 * The same spin with the roles exchanged: the wait uses s0 to s5, and ra, t0,
 * t1, a0 and a1 hold the patterns. Their patterns follow those of the other spin,
 * which can still be in t2 to t6 here: a register restored from the slot of
 * another one must show.
 */
  .global test_spin_with_temporaries, @function
  .balign 4
test_spin_with_temporaries:
  addi sp, sp, -8*TKMC_REGBYTES
  TKMC_REG_S ra, 0*TKMC_REGBYTES(sp)
  TKMC_REG_S s0, 1*TKMC_REGBYTES(sp)
  TKMC_REG_S s1, 2*TKMC_REGBYTES(sp)
  TKMC_REG_S s2, 3*TKMC_REGBYTES(sp)
  TKMC_REG_S s3, 4*TKMC_REGBYTES(sp)
  TKMC_REG_S s4, 5*TKMC_REGBYTES(sp)
  TKMC_REG_S s5, 6*TKMC_REGBYTES(sp)

  mv s0, a0
  mv s1, a1
  li s4, TKM_BOARD_MTIME_ADDRESS

  PATTERN ra, 23
  PATTERN t0, 24
  PATTERN t1, 25
  PATTERN a0, 26
  PATTERN a1, 27

  sb a3, 0(a2)
2:
  lw s5, 0(s0)
  bnez s5, 3f
  lw s5, 0(s4)
  TIME_MINUS_DEADLINE s5, s1
  bltz s5, 2b
  li s5, -0x80000000
  j 4f
3:
  li s5, 0
4:
  CHECK ra, 23, 0, s5, s2, s3
  CHECK t0, 24, 1, s5, s2, s3
  CHECK t1, 25, 2, s5, s2, s3
  CHECK a0, 26, 3, s5, s2, s3
  CHECK a1, 27, 4, s5, s2, s3
  mv a0, s5

  TKMC_REG_L ra, 0*TKMC_REGBYTES(sp)
  TKMC_REG_L s0, 1*TKMC_REGBYTES(sp)
  TKMC_REG_L s1, 2*TKMC_REGBYTES(sp)
  TKMC_REG_L s2, 3*TKMC_REGBYTES(sp)
  TKMC_REG_L s3, 4*TKMC_REGBYTES(sp)
  TKMC_REG_L s4, 5*TKMC_REGBYTES(sp)
  TKMC_REG_L s5, 6*TKMC_REGBYTES(sp)
  addi sp, sp, 8*TKMC_REGBYTES
  ret
