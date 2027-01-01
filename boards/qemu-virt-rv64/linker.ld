/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

/*
 * boards/qemu-virt/linker.ld with larger stacks: an RV64 register takes twice
 * the room of an RV32 one. Keep the rest of the two files alike.
 */

OUTPUT_ARCH("riscv")

ENTRY(_start)

MEMORY
{
  ram   (wxa) : ORIGIN = 0x80000000, LENGTH = 520K
}

SECTIONS
{
  .text : {
    *(.reset)
    *(.text .text.*)
  } >ram AT>ram

  .rodata : {
    . = ALIGN(16);
    *(.rodata .rodata.*)
    *(.note.* )
  } >ram AT>ram

  .data : {
    . = ALIGN(16);
    *(.data .data.*)
  } >ram AT>ram

  .sdata : {
    . = ALIGN(16);
    PROVIDE( __global_pointer$ = . + 0x800 );
    *(.sdata .sdata.*)
  } >ram AT>ram

  .sbss (NOLOAD) : {
    . = ALIGN(16);
    PROVIDE(_bss_start = .);
    *(.sbss .sbss.*)
  } >ram AT>ram

  .bss (NOLOAD) :{
    . = ALIGN(16);
    *(.bss .bss.*)
    PROVIDE(_bss_end = .);
  } >ram AT>ram

  .stack (NOLOAD) : {
    . = ALIGN(16);
    PROVIDE(_stack_start = .);
    . = . + 2048;
    PROVIDE(_stack_end = .);
  } >ram AT>ram

  /*
   * The stack the C parts of the trap entries run on (see start.S). It comes
   * after .stack and not before .bss: a stack grows down, so an overflow runs
   * into the section below. Below this one that is the boot stack, which is not
   * used after boot and which the fatal exception entry takes anew; below .bss
   * it would corrupt the kernel's tables.
   *
   * The 16 bytes at _isr_stack_guard, just below _isr_stack_start, are the
   * guard: an overflow writes them first. With TKERNEL_CHECK_ISR_STACK (CMake,
   * on by default) the start code fills them and each trap exit that goes back
   * to a task checks them, also the one in the TKMC_RET_INT_ASM macro, and
   * stops the system if they changed (start.S, interrupt.h, isr_guard.h). The
   * guard is outside the 4096 bytes, so the stack keeps its size and a suite
   * that paints the stack leaves the guard alone. It finds an overflow only
   * after the trap has run, and only one that wrote into these 16 bytes: a
   * write that skips over them goes unseen. Configure with
   * -DTKERNEL_CHECK_ISR_STACK=OFF to build without it. See "Interrupt stack"
   * in docs/kernel/interrupts.md.
   *
   * Strictly increasing priorities 1 through 7 permit seven nesting levels.
   * Each nested entry needs a 256 byte trap frame and a 48 byte context, plus
   * the handler's call frames. The outer trap frame is on the task stack.
   * The interrupt-depth suites measure the tested handlers and check the
   * boundary. See docs/developer/notes/deep-interrupt-nesting-validation.md
   * for written high-water, reserved stack bounds and configuration limits.
   */
  .isr_stack (NOLOAD) : {
    . = ALIGN(16);
    PROVIDE(_isr_stack_guard = .);
    . = . + 16;
    PROVIDE(_isr_stack_start = .);
    . = . + 4096;
    PROVIDE(_isr_stack_end = .);
  } >ram AT>ram
  ASSERT(_isr_stack_end - _isr_stack_start == 4096,
         "the interrupt stack is not 4096 bytes")
  ASSERT(_isr_stack_start - _isr_stack_guard == 16,
         "the guard below the interrupt stack is not 16 bytes")
  ASSERT(_isr_stack_guard >= _stack_end,
         "the interrupt stack is not above the boot stack")
}
