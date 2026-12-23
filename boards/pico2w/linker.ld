/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

/*
 * Linker script for the Raspberry Pi Pico 2 W (RP2350, Hazard3 core 0). The
 * whole image lives in SRAM and a UF2 file loads it through BOOTSEL, so nothing
 * is copied at start-up. The boot ROM looks for an IMAGE_DEF block from the
 * lowest address of the UF2 file, so .image_def comes first.
 *
 * This board has no tsukumo_board.h yet: the directory cannot be given to the
 * kernel as TSUKUMO_BOARD_DIR until it has one.
 */
OUTPUT_ARCH("riscv")

ENTRY(_start)

MEMORY
{
  /* Main SRAM banks and the two scratch banks, contiguous. */
  ram (wxa) : ORIGIN = 0x20000000, LENGTH = 520K
}

SECTIONS
{
  .text : {
    KEEP(*(.image_def))
    *(.text .text.*)
  } >ram

  .rodata : {
    . = ALIGN(16);
    *(.rodata .rodata.*)
    *(.srodata .srodata.*)
  } >ram

  .data : {
    . = ALIGN(16);
    *(.data .data.*)
  } >ram

  .sdata : {
    . = ALIGN(16);
    PROVIDE(__global_pointer$ = . + 0x800);
    *(.sdata .sdata.*)
  } >ram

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

  /* The stack takes the top of the SRAM and grows down. The assertion counts
   * only the sections named above: one that this script does not name would be
   * placed after them, outside the check. */
  _stack_end = ORIGIN(ram) + LENGTH(ram);
  ASSERT(_bss_end + 4K <= _stack_end, "the image leaves less than 4 KiB of stack")
}
