/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

/*
 * boards/qemu-virt/linker.ld, which explains the two stacks, with the interrupt
 * stack of boards/pico2w/linker.ld: the suites for Xh3irq nest 15 handlers and
 * have to show that the stack of the board is large enough.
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
    . = . + 1024;
    PROVIDE(_stack_end = .);
  } >ram AT>ram

  .isr_stack (NOLOAD) : {
    . = ALIGN(16);
    PROVIDE(_isr_stack_guard = .);
    . = . + 16;
    PROVIDE(_isr_stack_start = .);
    . = . + 5120;
    PROVIDE(_isr_stack_end = .);
  } >ram AT>ram
  ASSERT(_isr_stack_end - _isr_stack_start == 5120,
         "the interrupt stack is not 5120 bytes")
  ASSERT(_isr_stack_start - _isr_stack_guard == 16,
         "the guard below the interrupt stack is not 16 bytes")
  ASSERT(_isr_stack_guard >= _stack_end,
         "the interrupt stack is not above the boot stack")
}
