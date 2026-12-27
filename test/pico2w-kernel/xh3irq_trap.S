/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

/*
 * Where xh3irq_qemu.c sends the synchronous exceptions of the hart. The
 * registers go to the stack of the interrupted code, x1 to x31 in words 1 to
 * 31, xh3irq_emulate() reads and writes them there, and the code goes on after
 * the instruction of 4 bytes that raised the exception.
 *
 * Inside a trap of the kernel this exception overwrites mepc and the MPIE and
 * MPP bits of mstatus. external_interrupt in start.S saves mepc before it calls
 * C, sets MPP before mret, and had MIE on when it was taken, so the MPIE of 1
 * that mret leaves here is right. The timer and software entries do not set
 * MPP: a cyclic or an alarm handler must not touch Xh3irq in a program that
 * uses this.
 */
  .text
  .global xh3irq_trap
  .balign 4
xh3irq_trap:
  addi sp, sp, -32*4
  .irp n, 1, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
  sw x\n, \n*4(sp)
  .endr
  addi t0, sp, 32*4
  sw t0, 2*4(sp)

  mv a0, sp
  csrr a1, mcause
  csrr a2, mepc
  csrr a3, mtval
  call xh3irq_emulate

  csrr t0, mepc
  addi t0, t0, 4
  csrw mepc, t0
  .irp n, 1, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
  lw x\n, \n*4(sp)
  .endr
  addi sp, sp, 32*4
  mret
