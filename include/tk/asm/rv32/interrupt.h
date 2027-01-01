/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A1D5FE_C1A4_7E72_B4E2_B3322A1E0993
#define UUID_01A1D5FE_C1A4_7E72_B4E2_B3322A1E0993

#include <tsukumo_board.h>

/*
 * The size of a register in bytes, the instructions that load and store one,
 * and the layout of the context record, shared with kernel/intctl.h. The first
 * four members of the record are pointers, as wide as a register. The others
 * have 32 bits on both, and lw and sw access them. SAVED_THRESHOLD is the
 * priority threshold of a PLIC, or MEICONTEXT of Xh3irq.
 */
#if defined(__riscv) && __riscv_xlen == 64
#define TKMC_REGBYTES 8
#define TKMC_REG_L ld
#define TKMC_REG_S sd
#define TKMC_IRQCTX_PREVIOUS 0
#define TKMC_IRQCTX_FRAME 8
#define TKMC_IRQCTX_ENTRY_SP 16
#define TKMC_IRQCTX_HANDLER 24
#define TKMC_IRQCTX_DEPTH 32
#define TKMC_IRQCTX_INTNO 36
#define TKMC_IRQCTX_SAVED_THRESHOLD 40
#define TKMC_IRQCTX_KIND 44
#define TKMC_IRQCTX_SIZE 48
#else
#define TKMC_REGBYTES 4
#define TKMC_REG_L lw
#define TKMC_REG_S sw
#define TKMC_IRQCTX_PREVIOUS 0
#define TKMC_IRQCTX_FRAME 4
#define TKMC_IRQCTX_ENTRY_SP 8
#define TKMC_IRQCTX_HANDLER 12
#define TKMC_IRQCTX_DEPTH 16
#define TKMC_IRQCTX_INTNO 20
#define TKMC_IRQCTX_SAVED_THRESHOLD 24
#define TKMC_IRQCTX_KIND 28
#define TKMC_IRQCTX_SIZE 32
#endif

#define TKMC_INTERRUPT_KIND_NONE 0
#define TKMC_INTERRUPT_KIND_HLNG 1
#define TKMC_INTERRUPT_KIND_ASM 2
#define TKMC_INTERRUPT_KIND_MASK 3
#define TKMC_INTERRUPT_COMPLETED 4

#define TKMC_ISR_STACK_GUARD_WORD 0x15a5c0de

/* The PLIC. Its base is the board's (tsukumo_board.h); C checks the
 * offsets against address.h. */
#ifdef TKM_BOARD_PLIC_BASE_ADDRESS
#define TKMC_PLIC_BASE_ADDRESS TKM_BOARD_PLIC_BASE_ADDRESS
#define TKMC_PLIC_ENABLE_OFFSET 0x2000
#define TKMC_PLIC_THRESHOLD_OFFSET 0x200000
#define TKMC_PLIC_CLAIM_OFFSET 0x200004
#endif

#ifdef __ASSEMBLER__

// clang-format off
/* The saved task frame must be at sp. Its restore reloads t0 through t2. */
.macro TKMC_CHECK_ISR_STACK
#ifdef TKERNEL_CHECK_ISR_STACK
  la t0, _isr_stack_guard
  li t1, TKMC_ISR_STACK_GUARD_WORD
  lw t2, 0(t0)
  bne t2, t1, 98f
  lw t2, 4(t0)
  bne t2, t1, 98f
  lw t2, 8(t0)
  bne t2, t1, 98f
  lw t2, 12(t0)
  beq t2, t1, 99f
98:
  tail tkmc_isr_stack_overflow
99:
#endif
.endm

/* Turns the FPU on if the task that is about to resume may use it. Every exit to
 * a task has this after its last C call, and no exit to an interrupt handler
 * has it: the FPU is off in handlers. Changes t1 only. */
.macro TKMC_FPU_FOR_TASK
#ifdef TKERNEL_SUPPORT_FPU
  la t1, tkmc_fpu_fs
  lw t1, 0(t1)
  csrs mstatus, t1
#endif
.endm

#if defined(TKM_BOARD_PLIC_BASE_ADDRESS) ||                                    \
    defined(TKM_BOARD_XH3IRQ_SOURCE_COUNT)
/* The valid path returns inline without a C exit call or dispatch. */
.macro TKMC_RET_INT_ASM
  la t0, tkmc_active_interrupt_context
  TKMC_REG_L t0, 0(t0)
  beqz t0, 9f

  lw t1, TKMC_IRQCTX_KIND(t0)
  andi t1, t1, TKMC_INTERRUPT_KIND_MASK
  li t2, TKMC_INTERRUPT_KIND_ASM
  bne t1, t2, 9f
  lw t1, TKMC_IRQCTX_DEPTH(t0)
  la t2, tkmc_isr_depth
  lw t2, 0(t2)
  bne t1, t2, 9f
  TKMC_REG_L t1, TKMC_IRQCTX_ENTRY_SP(t0)
  bne t1, sp, 9f
  lw t1, TKMC_IRQCTX_INTNO(t0)
#ifdef TKM_BOARD_XH3IRQ_SOURCE_COUNT
  /* 0 is an interrupt number there, and "no interrupt" is 0xffffffff. */
  bltz t1, 9f
#else
  beqz t1, 9f
#endif
  TKMC_REG_L t1, TKMC_IRQCTX_FRAME(t0)
  beqz t1, 9f
  la t1, current
  TKMC_REG_L t1, 0(t1)
  beqz t1, 9f
  csrr t1, mstatus
  andi t1, t1, 8
  bnez t1, 9f

#ifdef TKM_BOARD_XH3IRQ_SOURCE_COUNT
  /* mret lowers the priority of the hart by what MEICONTEXT holds. A nested
   * interrupt has changed it. Xh3irq has no completion. */
  lw t1, TKMC_IRQCTX_SAVED_THRESHOLD(t0)
  csrw 0xbe5, t1
#else
  /* The saved threshold must be restored before PLIC completion. */
  lw t1, TKMC_IRQCTX_SAVED_THRESHOLD(t0)
  li t2, TKMC_PLIC_BASE_ADDRESS + TKMC_PLIC_THRESHOLD_OFFSET
  sw t1, 0(t2)

  /* Complete once while enabled, then restore the handler's source state. */
  lw t1, TKMC_IRQCTX_KIND(t0)
  andi t1, t1, TKMC_INTERRUPT_COMPLETED
  bnez t1, 8f
  lw t2, TKMC_IRQCTX_INTNO(t0)
  srli t3, t2, 5
  slli t3, t3, 2
  li t6, TKMC_PLIC_BASE_ADDRESS + TKMC_PLIC_ENABLE_OFFSET
  add t3, t3, t6
  lw t4, 0(t3)
  andi t5, t2, 31
  li t6, 1
  sll t5, t6, t5
  or t6, t4, t5
  sw t6, 0(t3)
  li t6, TKMC_PLIC_BASE_ADDRESS + TKMC_PLIC_CLAIM_OFFSET
  sw t2, 0(t6)
  lw t1, TKMC_IRQCTX_KIND(t0)
  ori t1, t1, TKMC_INTERRUPT_COMPLETED
  sw t1, TKMC_IRQCTX_KIND(t0)
  and t6, t4, t5
  bnez t6, 8f
  not t5, t5
  and t4, t4, t5
  sw t4, 0(t3)
8:
#endif
  TKMC_REG_L t1, TKMC_IRQCTX_PREVIOUS(t0)
  la t2, tkmc_active_interrupt_context
  TKMC_REG_S t1, 0(t2)
  la t1, tkmc_isr_depth
  lw t2, 0(t1)
  addi t2, t2, -1
  sw t2, 0(t1)

  /* Only the outer trap masked MSIE/MTIE, recorded in register 29 of the
   * frame. */
  TKMC_REG_L sp, TKMC_IRQCTX_FRAME(t0)
  lw t1, TKMC_IRQCTX_DEPTH(t0)
  li t2, 1
  bne t1, t2, 7f
  TKMC_CHECK_ISR_STACK
  TKMC_REG_L t2, 29*TKMC_REGBYTES(sp)
  andi t2, t2, 0x88
  csrs mie, t2
  TKMC_FPU_FOR_TASK
7:
  li t1, 3<<11
  csrs mstatus, t1

  TKMC_REG_L t0, 28*TKMC_REGBYTES(sp)
  csrw mepc, t0
  TKMC_REG_L t6, 27*TKMC_REGBYTES(sp)
  TKMC_REG_L t5, 26*TKMC_REGBYTES(sp)
  TKMC_REG_L t4, 25*TKMC_REGBYTES(sp)
  TKMC_REG_L t3, 24*TKMC_REGBYTES(sp)
  TKMC_REG_L s11, 23*TKMC_REGBYTES(sp)
  TKMC_REG_L s10, 22*TKMC_REGBYTES(sp)
  TKMC_REG_L s9, 21*TKMC_REGBYTES(sp)
  TKMC_REG_L s8, 20*TKMC_REGBYTES(sp)
  TKMC_REG_L s7, 19*TKMC_REGBYTES(sp)
  TKMC_REG_L s6, 18*TKMC_REGBYTES(sp)
  TKMC_REG_L s5, 17*TKMC_REGBYTES(sp)
  TKMC_REG_L s4, 16*TKMC_REGBYTES(sp)
  TKMC_REG_L s3, 15*TKMC_REGBYTES(sp)
  TKMC_REG_L s2, 14*TKMC_REGBYTES(sp)
  TKMC_REG_L a7, 13*TKMC_REGBYTES(sp)
  TKMC_REG_L a6, 12*TKMC_REGBYTES(sp)
  TKMC_REG_L a5, 11*TKMC_REGBYTES(sp)
  TKMC_REG_L a4, 10*TKMC_REGBYTES(sp)
  TKMC_REG_L a3, 9*TKMC_REGBYTES(sp)
  TKMC_REG_L a2, 8*TKMC_REGBYTES(sp)
  TKMC_REG_L a1, 7*TKMC_REGBYTES(sp)
  TKMC_REG_L a0, 6*TKMC_REGBYTES(sp)
  TKMC_REG_L s1, 5*TKMC_REGBYTES(sp)
  TKMC_REG_L s0, 4*TKMC_REGBYTES(sp)
  TKMC_REG_L t2, 3*TKMC_REGBYTES(sp)
  TKMC_REG_L t1, 2*TKMC_REGBYTES(sp)
  TKMC_REG_L t0, 1*TKMC_REGBYTES(sp)
  TKMC_REG_L ra, 0*TKMC_REGBYTES(sp)
  addi sp, sp, 32*TKMC_REGBYTES
  mret

9:
  j tkmc_invalid_ret_int
.endm
#endif
// clang-format on

#endif /* __ASSEMBLER__ */

#endif /* UUID_01A1D5FE_C1A4_7E72_B4E2_B3322A1E0993 */
