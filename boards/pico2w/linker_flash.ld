/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

/*
 * Linker script for Flash/XIP boot on the Raspberry Pi Pico 2 W (RP2350,
 * Hazard3 core 0). The boot ROM loads the image into Flash and starts at the
 * IMAGE_DEF entry point. flash_start.S copies initialized data to SRAM before
 * the kernel startup clears .bss and sets up the stacks.
 */
OUTPUT_ARCH("riscv")

ENTRY(_flash_start)

MEMORY
{
  flash (rx) : ORIGIN = 0x10000000, LENGTH = 4M
  /* Main SRAM banks and the two scratch banks, contiguous. */
  ram (wxa) : ORIGIN = 0x20000000, LENGTH = 520K
}

SECTIONS
{
  .text : {
    KEEP(*(.image_def))
    *(.reset)
    *(.text .text.*)
  } >flash

  .rodata : {
    . = ALIGN(16);
    *(.rodata .rodata.*)
    *(.srodata .srodata.*)
    . = ALIGN(4);
  } >flash

  /* Keep initialized .data and .sdata contiguous for the startup copy. */
  .data : {
    . = ALIGN(16);
    PROVIDE(_data_start = .);
    *(.data .data.*)
    . = ALIGN(16);
    PROVIDE(__global_pointer$ = . + 0x800);
    *(.sdata .sdata.*)
    . = ALIGN(4);
    PROVIDE(_data_end = .);
  } >ram AT>flash
  PROVIDE(_data_load = LOADADDR(.data));
  ASSERT(_data_load % 4 == 0, "the initial values are not word aligned")

  .sbss (NOLOAD) : {
    . = ALIGN(16);
    PROVIDE(_bss_start = .);
    *(.sbss .sbss.*)
  } >ram

  .bss (NOLOAD) : {
    . = ALIGN(16);
    *(.bss .bss.*)
    *(COMMON)
    /* start.S clears the area a word at a time. */
    . = ALIGN(4);
    PROVIDE(_bss_end = .);
  } >ram

  /* The boot stack and the interrupt stack of the kernel, with the order and the
   * guard of boards/qemu-virt/linker.ld, which explains them. The interrupt
   * stack is larger than there, because Xh3irq has 15 priorities that can nest
   * and the PLIC has 7. Its size is in three scripts that must agree: this one,
   * the linker.ld here and test/pico2w-kernel/qemu-xh3irq/linker.ld, with
   * which the tests measure its use. */
  .stack (NOLOAD) : {
    . = ALIGN(16);
    PROVIDE(_stack_start = .);
    . = . + 1024;
    PROVIDE(_stack_end = .);
  } >ram

  .isr_stack (NOLOAD) : {
    . = ALIGN(16);
    PROVIDE(_isr_stack_guard = .);
    . = . + 16;
    PROVIDE(_isr_stack_start = .);
    . = . + 5120;
    PROVIDE(_isr_stack_end = .);
  } >ram
  ASSERT(_isr_stack_end - _isr_stack_start == 5120,
         "the interrupt stack is not 5120 bytes")
  ASSERT(_isr_stack_start - _isr_stack_guard == 16,
         "the guard below the interrupt stack is not 16 bytes")
  ASSERT(_isr_stack_guard >= _stack_end,
         "the interrupt stack is not above the boot stack")
}
