/*
 * SPDX-FileCopyrightText: 2024 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */
#include "address.h"
#include "isr_guard.h"
#include <tk/asm/rv32/interrupt.h>

/*
 * The frame that a trap pushes on the stack of the task it interrupts: room
 * for 32 registers (128 bytes on RV32, 256 on RV64), which are the registers in
 * the order below, the resume address (mepc) as number 28, and the rest unused
 * except number 29, where the outermost external trap keeps the mie it masked
 * while it runs, and on RV64 number 31 (see external_interrupt). A task is
 * switched out as this frame and resumed from it, so every trap entry that can
 * switch must build and unwind the same one.
 * It is the layout of StashedRegisters in kernel/task.h, which kernel/task.c
 * also uses to build the first frame of a task; __launch_task, below, resumes
 * one without a trap.
 *
 * SAVE_FRAME changes sp and t0 only: t0 is saved first, then carries mepc.
 * ENTER_ISR, below, changes s0 and sp after it.
 */
  .macro SAVE_FRAME
  addi sp, sp, -32*TKMC_REGBYTES

  TKMC_REG_S ra, 0*TKMC_REGBYTES(sp)
  TKMC_REG_S t0, 1*TKMC_REGBYTES(sp)
  TKMC_REG_S t1, 2*TKMC_REGBYTES(sp)
  TKMC_REG_S t2, 3*TKMC_REGBYTES(sp)
  TKMC_REG_S s0, 4*TKMC_REGBYTES(sp)
  TKMC_REG_S s1, 5*TKMC_REGBYTES(sp)
  TKMC_REG_S a0, 6*TKMC_REGBYTES(sp)
  TKMC_REG_S a1, 7*TKMC_REGBYTES(sp)
  TKMC_REG_S a2, 8*TKMC_REGBYTES(sp)
  TKMC_REG_S a3, 9*TKMC_REGBYTES(sp)
  TKMC_REG_S a4, 10*TKMC_REGBYTES(sp)
  TKMC_REG_S a5, 11*TKMC_REGBYTES(sp)
  TKMC_REG_S a6, 12*TKMC_REGBYTES(sp)
  TKMC_REG_S a7, 13*TKMC_REGBYTES(sp)
  TKMC_REG_S s2, 14*TKMC_REGBYTES(sp)
  TKMC_REG_S s3, 15*TKMC_REGBYTES(sp)
  TKMC_REG_S s4, 16*TKMC_REGBYTES(sp)
  TKMC_REG_S s5, 17*TKMC_REGBYTES(sp)
  TKMC_REG_S s6, 18*TKMC_REGBYTES(sp)
  TKMC_REG_S s7, 19*TKMC_REGBYTES(sp)
  TKMC_REG_S s8, 20*TKMC_REGBYTES(sp)
  TKMC_REG_S s9, 21*TKMC_REGBYTES(sp)
  TKMC_REG_S s10, 22*TKMC_REGBYTES(sp)
  TKMC_REG_S s11, 23*TKMC_REGBYTES(sp)
  TKMC_REG_S t3, 24*TKMC_REGBYTES(sp)
  TKMC_REG_S t4, 25*TKMC_REGBYTES(sp)
  TKMC_REG_S t5, 26*TKMC_REGBYTES(sp)
  TKMC_REG_S t6, 27*TKMC_REGBYTES(sp)

  csrr t0, mepc
  TKMC_REG_S t0, 28*TKMC_REGBYTES(sp)
  .endm

/* Pops the frame at sp, mepc included, and leaves sp above it. */
  .macro RESTORE_FRAME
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
  .endm

/*
 * Turns the FPU off. Every trap that interrupts a task does, so that a
 * floating-point instruction in a handler stops the system instead of changing
 * a register of the task. Changes t0.
 */
  .macro FPU_OFF
#ifdef TKERNEL_SUPPORT_FPU
  li t0, 3<<13
  csrc mstatus, t0
#endif
  .endm

/*
 * The C parts of a trap (the handler and schedule()) run on their own stack,
 * not on the stack of the task the trap interrupted. SAVE_FRAME has already
 * put the task's frame on its own stack, so a task is still switched out as
 * that frame; only what the C code pushes goes elsewhere. The task stacks then
 * need room for the frame and nothing more, however deep a handler
 * calls. (A task with a task exception handler also needs the room to start
 * it: see tkmc_resume_frame() in kernel/task_exception.c.)
 *
 * ENTER_ISR counts the trap in tkmc_isr_depth (set before C runs, so the
 * handler and schedule() see tkmc_in_isr()), keeps the task's frame in s0 and
 * moves sp to the top of the interrupt stack. s0 is saved in the frame and
 * C code leaves it as it found it, so it holds the frame until the trap
 * leaves. It is the one register this macro changes besides sp and t0..t1.
 * LEAVE_ISR takes the trap off the count; sp must already be the frame of the
 * task that resumes. The timer and software entries use these two as they
 * are, because no trap is taken inside them; external_interrupt, which can
 * be interrupted, does the same by hand and keeps sp when the count says it
 * is already on the interrupt stack.
 *
 * Not done: mscratch holding the top of the interrupt stack, swapped with sp on
 * entry. That is for entries that must find a stack before they have saved
 * anything; here SAVE_FRAME needs only sp, so the task's own stack is the
 * place to start from.
 */
  .macro ENTER_ISR
  la t0, tkmc_isr_depth
  lw t1, 0(t0)
  addi t1, t1, 1
  sw t1, 0(t0)
  mv s0, sp
  la sp, _isr_stack_end
  FPU_OFF
  .endm

  .macro LEAVE_ISR
  la t0, tkmc_isr_depth
  lw t1, 0(t0)
  addi t1, t1, -1
  sw t1, 0(t0)
  .endm

/*
 * Clears the software interrupt, which is the request to switch tasks. Every
 * trap entry that serves the request clears it with this macro. Changes t0 and
 * t1.
 */
  .macro CLEAR_SWITCH_REQUEST
  li t0, TKM_BOARD_MSIP_ADDRESS
  li t1, TKM_BOARD_MSIP_CLEAR
  sw t1, 0(t0)
  .endm

/*
 * Branches to label if no switch is requested. Bit 0 of the register is the
 * request; a board may keep something else in the other bits (tsukumo_board.h).
 * Changes t0 and t1.
 */
  .macro BRANCH_IF_NO_SWITCH_REQUEST label
  li t0, TKM_BOARD_MSIP_ADDRESS
  lw t1, 0(t0)
  andi t1, t1, 1
  beqz t1, \label
  .endm

/*
 * void __launch_task(void **sp): resumes the task whose frame is at *sp, as a
 * trap exit would, and saves nothing of the context that calls it. It starts
 * the first task, and switches away from a task that ends
 * (tkmc_force_dispatch() in task.c), whose context is thrown away. It also
 * resumes the frame that a task exception handler was started over, when the
 * handler returns (tkmc_tex_run() in task_exception.c); the context of the
 * handler is thrown away.
 *
 * Interrupts must be off, and stay off until mret, which turns them on: every
 * frame there is to resume had them on (a trap saves a frame only when it is
 * taken, and a new task starts with them on). MPP is set to machine mode for
 * the reason given at external_interrupt below.
 *
 * Not done: a jump to the saved mepc instead of mret. The jump needs a register
 * to hold the address, which then cannot be given back to the task, and it
 * leaves interrupts as the caller had them.
 *
 * In .text, not in .reset: the machine starts at the first byte of .reset.
 */
  .text
  .global __launch_task, @function
  .balign 4
__launch_task:
  TKMC_REG_L sp, 0(a0)
  /* The task that ends may have had the FPU, and the next one may not. */
  FPU_OFF
  TKMC_FPU_FOR_TASK
  li t0, (3<<11) | (1<<7)
  csrs mstatus, t0
  RESTORE_FRAME
  mret

  /* Called with MIE off, at boot by tkmc_init_intctl(). */
  .global tkmc_enable_external_interrupt, @function
  .balign 4
tkmc_enable_external_interrupt:
  li t0, 1<<11
  csrs mie, t0
  ret

  .global tkmc_restore_external_interrupt_frame, @function
  .balign 4
tkmc_restore_external_interrupt_frame:
  mv sp, a0
#if defined(TKERNEL_CHECK_ISR_STACK) || defined(TKERNEL_SUPPORT_FPU)
  /* tkmc_ret_int_from_sp() has taken this trap off the count already. */
  la t0, tkmc_isr_depth
  lw t0, 0(t0)
  bnez t0, 1f
  TKMC_CHECK_ISR_STACK
  TKMC_FPU_FOR_TASK
1:
#endif
  andi a1, a1, 0x88
  csrs mie, a1
  li t0, 3<<11
  csrs mstatus, t0
  RESTORE_FRAME
  mret

  .section .reset, "ax", @progbits
  .global _start, @function
  .balign 4
_start:
  /* Firmware may leave MIE set. Interrupts stay off until the first task
     runs, which turns them on (see tkmc_start() in kernel/start.c). */
  csrci mstatus, 8
  FPU_OFF

  .option norelax
  la gp, __global_pointer$
  .option relax

  /* Pass a0 (hart ID on QEMU virt) and a1 (dtb) through to tkmc_start.
     Use t0 for the vector setup to preserve both. */
  la t0, trap_handlers
  addi t0, t0, 1
  csrw mtvec, t0

  /* Firmware may leave MEIE set. Only the linked interrupt management
     module may enable external interrupts, after initializing the interrupt
     controller. */
  li t0, 1<<11
  csrc mie, t0
  li t0, (1<<3) | (1<<7)
  csrs mie, t0

  la sp, _stack_end

#ifdef TKERNEL_CHECK_ISR_STACK
  la t0, _isr_stack_guard
  li t1, TKMC_ISR_STACK_GUARD_WORD
  sw t1, 0(t0)
  sw t1, 4(t0)
  sw t1, 8(t0)
  sw t1, 12(t0)
#endif

  call tkmc_start
1:
  wfi
  j 1b

  .balign 4
mtrap_handler:
  SAVE_FRAME
  ENTER_ISR

  CLEAR_SWITCH_REQUEST

  /*
   * Always call schedule(): it is the request itself that brought us here.
   * While dispatch is disabled it returns the frame it was given, and the
   * interrupted task goes on.
   */
  mv a0, s0
  call schedule
  mv sp, a0

  TKMC_CHECK_ISR_STACK
  LEAVE_ISR
  TKMC_FPU_FOR_TASK
  RESTORE_FRAME
  mret

  /*
   * A wait that the timer ends calls dispatch(), which raises MSIP. Taking
   * that as a second trap after mret would save and restore the frame twice,
   * so the switch is made here instead: MSIP is read once after the handler,
   * and if it is up, cleared and served as mtrap_handler does.
   *
   * Not done: have tkmc_timer_handler return whether to switch, which would
   * change a contract that the host tests and test/suites/wakeup_context.c
   * rely on; nor compare next with current here, which would make this code
   * depend on every write to next in the C files being paired with dispatch().
   * MSIP is the request itself, from any source, also one raised before this
   * trap, which is served here as well.
   *
   * The timer trap is never nested, so there is no branch for a depth other
   * than 0: it is taken with MIE on only when no handler has interrupts on,
   * and external_interrupt masks it while one has. The cyclic and alarm
   * handlers it calls must not turn interrupts on.
   */
  .balign 4
timer_interrupt:
  SAVE_FRAME
  ENTER_ISR

  call tkmc_timer_handler

  BRANCH_IF_NO_SWITCH_REQUEST 1f
  CLEAR_SWITCH_REQUEST
  mv a0, s0
  call schedule
  mv sp, a0
  j 2f
1:
  mv sp, s0
2:
  TKMC_CHECK_ISR_STACK
  LEAVE_ISR
  TKMC_FPU_FOR_TASK
  RESTORE_FRAME
  mret

  /*
   * External interrupts may nest only when a handler enables mstatus.MIE; the
   * PLIC threshold, or the priority that Xh3irq keeps for the hart, admits only
   * sources above the active source's priority. The outer trap masks
   * MTIE/MSIE and saves those mie bits as register 29 of the frame. They remain
   * masked until the outermost exit, where an MSIP request is dispatched once.
   * Nested traps stay on the ISR stack and leave scheduling to the outer exit.
   * Timer/software nesting is unsupported.
   *
   * Each trap gets a context record of TKMC_IRQCTX_SIZE bytes below its saved
   * frame (or below the ISR stack top for the outer trap). C prepare returns
   * before a raw ASM entry so no C dispatcher frame is live when that handler
   * starts. TA_HLNG handlers
   * return through C finish; TA_ASM handlers use tk_ret_int or the public direct
   * return macro, and must disable MIE before exit. A TA_HLNG handler may return
   * with MIE on, so MIE is cleared as soon as it returns: finish, the dispatch
   * at the outermost exit and the frame restore must not be interrupted, and
   * mret gives the interrupted code its MIE back from MPIE. Every mret sets MPP
   * to machine mode, because a nested mret otherwise leaves the outer handler
   * unable to access kernel memory.
   *
   * Not done: leaving MIE off at the end of tkmc_finish_external_interrupt. It
   * restores the caller's MIE on every path, tk_ret_int's included, and the
   * window between the handler's return and its DI would stay open. Nor
   * clearing MIE at .Lexternal_epilog, which finish reaches only afterwards.
   */
  .balign 4
external_interrupt:
  SAVE_FRAME

  la t0, tkmc_isr_depth
  lw t1, 0(t0)
  addi t1, t1, 1
  sw t1, 0(t0)
  mv s0, sp
#if defined(TKERNEL_CHECK_ISR_STACK) && __riscv_xlen == 64
  /* The frame of a nested trap may be the first thing below the interrupt
   * stack. Its registers 29 to 31, which nothing else writes, would then hide
   * the 16 bytes of the guard. On RV32 they have 12 bytes, and mepc reaches the
   * guard. */
  sd zero, 31*TKMC_REGBYTES(s0)
#endif
  li t0, 1
  bne t1, t0, 1f
  la sp, _isr_stack_end
  li t1, (1<<3) | (1<<7)
  csrrc t1, mie, t1
  TKMC_REG_S t1, 29*TKMC_REGBYTES(s0)
  FPU_OFF
1:
  addi sp, sp, -TKMC_IRQCTX_SIZE
  mv a0, sp
  mv a1, s0
  call tkmc_prepare_external_interrupt

  lw t0, TKMC_IRQCTX_INTNO(sp)
#ifdef TKM_BOARD_XH3IRQ_SOURCE_COUNT
  /* 0 is an interrupt number there, and "no interrupt" is 0xffffffff. */
  bltz t0, .Lexternal_epilog
#else
  beqz t0, .Lexternal_epilog
#endif
  lw t1, TKMC_IRQCTX_KIND(sp)
  andi t1, t1, TKMC_INTERRUPT_KIND_MASK
  beqz t1, .Lexternal_default
  li t2, TKMC_INTERRUPT_KIND_HLNG
  beq t1, t2, .Lexternal_hlng
  li t2, TKMC_INTERRUPT_KIND_ASM
  beq t1, t2, .Lexternal_asm
  j tkmc_invalid_ret_int

.Lexternal_hlng:
  lw a0, TKMC_IRQCTX_INTNO(sp)
  TKMC_REG_L t0, TKMC_IRQCTX_HANDLER(sp)
  jalr ra, t0, 0
  csrci mstatus, 8
  mv a0, sp
  call tkmc_finish_external_interrupt
  j .Lexternal_epilog

.Lexternal_default:
  mv a0, sp
  call tkmc_finish_external_interrupt
  j .Lexternal_epilog

.Lexternal_asm:
  lw a0, TKMC_IRQCTX_INTNO(sp)
  TKMC_REG_L a1, TKMC_IRQCTX_FRAME(sp)
  TKMC_REG_L t0, TKMC_IRQCTX_HANDLER(sp)
  la ra, .Linvalid_asm_return
  jr t0
.Linvalid_asm_return:
  j tkmc_invalid_ret_int

.Lexternal_epilog:

  la t0, tkmc_isr_depth
  lw t1, 0(t0)
  li t0, 1
  bne t1, t0, 4f

  BRANCH_IF_NO_SWITCH_REQUEST 2f
  CLEAR_SWITCH_REQUEST
  mv a0, s0
  call schedule
  mv sp, a0
  j 3f
2:
  mv sp, s0
3:
  TKMC_CHECK_ISR_STACK
  TKMC_REG_L t0, 29*TKMC_REGBYTES(s0)
  andi t0, t0, (1<<3) | (1<<7)
  csrs mie, t0
  li t0, 3<<11
  csrs mstatus, t0
  LEAVE_ISR
  TKMC_FPU_FOR_TASK
  RESTORE_FRAME
  mret
4:
  mv sp, s0
  li t0, 3<<11
  csrs mstatus, t0
  LEAVE_ISR
  RESTORE_FRAME
  mret

  /*
   * Synchronous exceptions (illegal instruction, access fault, ebreak, ...). In
   * vectored mode they all enter at vector 0, whatever their cause. No
   * exception here is recoverable, so the system stops and reports the cause.
   *
   * Not done: returning with mepc advanced by 4. That is wrong for compressed
   * instructions (2 bytes) and for faults that must be retried, and with mepc
   * unchanged mret runs the faulting instruction again for ever, which is what
   * this handler replaces.
   *
   * The stack is taken anew: the exception may be a stack overflow.
   */
  .balign 4
sync_exception_handler:
  la sp, _stack_end
  csrr a0, mcause
  csrr a1, mepc
  csrr a2, mtval
  call tkmc_fatal_trap
1:
  wfi
  j 1b

#ifdef TKERNEL_CHECK_ISR_STACK
  /*
   * The guard below the interrupt stack was found broken (TKMC_CHECK_ISR_STACK),
   * with sp at the frame the exit was about to resume. Interrupts are off. The
   * stack is taken anew, as for a synchronous exception, and the system stops
   * through tkmc_fatal_trap() with the cause TKMC_TRAP_ISR_STACK_OVERFLOW, the
   * frame's resume address and the guard's address.
   */
  .balign 4
  .globl tkmc_isr_stack_overflow
tkmc_isr_stack_overflow:
  TKMC_REG_L a1, 28*TKMC_REGBYTES(sp)
  la sp, _stack_end
  li a0, TKMC_TRAP_ISR_STACK_OVERFLOW
  la a2, _isr_stack_guard
  call tkmc_fatal_trap
1:
  wfi
  j 1b
#endif

  /*
   * Defaults of the calls that external_interrupt makes into the interrupt
   * management module (intctl.c).
   * The module is linked only when the application calls one of its APIs, and
   * these weak definitions let this file refer to the calls without linking it:
   * when the module is linked, its strong definitions replace them. Without
   * the module no handler is defined, and MEIE is not set (see
   * tkmc_enable_external_interrupt), so nothing reaches them. They stop the
   * system in case something does.
   *
   * Do not make these definitions strong, or move them out of this file: a
   * default in another object file is itself taken out of the library, in an
   * order that decides which definition the linker keeps.
   */
  .weak tkmc_prepare_external_interrupt
  .weak tkmc_finish_external_interrupt
  .weak tkmc_invalid_ret_int
  .type tkmc_prepare_external_interrupt, @function
  .type tkmc_finish_external_interrupt, @function
  .type tkmc_invalid_ret_int, @function
  .balign 4
tkmc_prepare_external_interrupt:
tkmc_finish_external_interrupt:
tkmc_invalid_ret_int:
1:
  wfi
  j 1b

  .balign 4
default_handler:
  mret

  /*
   * 64 bytes for the 16 entries: Hazard3 ORs the offset of the entry into the
   * base in mtvec, so the base must have none of those bits set.
   */
  .balign 64
trap_handlers:
  j sync_exception_handler /* 0: Synchronous exceptions */
  .balign 4
  j default_handler    /* 1: Supervisor software interrupt */
  .balign 4
  j default_handler    /* 2: Reserved */
  .balign 4
  j mtrap_handler      /* 3: Machine software interrupt (MSIP) */
  .balign 4
  j default_handler    /* 4: Reserved */
  .balign 4
  j default_handler    /* 5: Reserved */
  .balign 4
  j default_handler    /* 6: Reserved */
  .balign 4
  j timer_interrupt    /* 7: Machine timer interrupt (MTIP) */
  .balign 4
  j default_handler    /* 8: Reserved */
  .balign 4
  j default_handler    /* 9: Supervisor external interrupt */
  .balign 4
  j default_handler    /* 10: Reserved */
  .balign 4
  j external_interrupt /* 11: Machine external interrupt (MEIP) */
  .balign 4
  j default_handler    /* 12: Reserved */
  .balign 4
  j default_handler    /* 13: Reserved */
  .balign 4
  j default_handler    /* 14: Reserved */
  .balign 4
  j default_handler    /* 15: Reserved */
