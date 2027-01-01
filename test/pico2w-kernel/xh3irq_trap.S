/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

/*
 * The traps of the hart, before the kernel gets them. xh3irq_vectors stands in
 * for the vector table of the kernel: the entry of an interrupt moves the
 * priority of the model as Xh3irq does, then goes on in the kernel's entry. The
 * mret instructions of the kernel's trap handlers are jumps to xh3irq_mret_stub.
 *
 * Every entry works on a stack of its own, whose top is in mscratch, which the
 * kernel does not use: the interrupt stack then holds what it holds on the
 * board. One stack is enough, because interrupts are off in all of them.
 *
 * xh3irq_trap serves the synchronous exceptions. The registers x1 to x31 are in
 * words 1 to 31, xh3irq_emulate() reads and writes them there, and the code goes
 * on after the instruction of 4 bytes that raised the exception.
 *
 * Inside a trap of the kernel this exception overwrites mepc and the MPIE and
 * MPP bits of mstatus. external_interrupt in start.S saves mepc before it calls
 * C, sets MPP before mret, and had MIE on when it was taken, so the MPIE of 1
 * that mret leaves here is right. tkmc_restore_external_interrupt_frame and
 * TKMC_RET_INT_ASM set mepc and mstatus after their last access to Xh3irq. The
 * timer and software entries do not set MPP: a cyclic or an alarm handler must
 * not touch Xh3irq in a program that uses this.
 */

/* Moves to the stack of the model and saves x1 to x31 there, xN in word N. */
  .macro SAVE_ALL
  csrrw sp, mscratch, sp       /* sp: the model's stack, mscratch: the old sp */
  addi sp, sp, -32*4
  .irp n, 1, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
  sw x\n, \n*4(sp)
  .endr
  csrr t0, mscratch
  sw t0, 2*4(sp)
  .endm

/* Undoes SAVE_ALL: every register, sp and mscratch are as before it. */
  .macro RESTORE_ALL
  .irp n, 1, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
  lw x\n, \n*4(sp)
  .endr
  addi sp, sp, 32*4
  csrrw sp, mscratch, sp
  .endm

  .text
  .global xh3irq_trap
  .balign 4
xh3irq_trap:
  SAVE_ALL

  mv a0, sp
  csrr a1, mcause
  csrr a2, mepc
  csrr a3, mtval
  call xh3irq_emulate

  csrr t0, mepc
  addi t0, t0, 4
  csrw mepc, t0
  RESTORE_ALL
  mret

/* The entry of one interrupt: tells the model, then goes on in the kernel. */
  .macro TRAP_ENTRY name, function
  .balign 4
\name:
  SAVE_ALL
  call \function
  RESTORE_ALL
  .balign 4
  .global \name\()_exit
\name\()_exit:
  .word 0x00000013             /* write_jump() puts a jump here at start-up */
  .endm

  TRAP_ENTRY software_entry, xh3irq_enter_other
  TRAP_ENTRY timer_entry, xh3irq_enter_other
  TRAP_ENTRY external_entry, xh3irq_on_external

/* The kernel's mret jumps here. */
  .global xh3irq_mret_stub
  .balign 4
xh3irq_mret_stub:
  SAVE_ALL
  call xh3irq_on_mret
  RESTORE_ALL
  mret

/* One jump of 4 bytes for each cause; norvc keeps them at 4 bytes. */
  .global xh3irq_vectors
  .balign 64
  .option push
  .option norvc
xh3irq_vectors:
  .rept 3
  j xh3irq_trap                /* 0 to 2 */
  .endr
  j software_entry             /* 3 */
  .rept 3
  j xh3irq_trap                /* 4 to 6 */
  .endr
  j timer_entry                /* 7 */
  .rept 3
  j xh3irq_trap                /* 8 to 10 */
  .endr
  j external_entry             /* 11 */
  .rept 4
  j xh3irq_trap                /* 12 to 15 */
  .endr
  .option pop
