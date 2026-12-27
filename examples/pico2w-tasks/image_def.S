/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

/*
 * The IMAGE_DEF block that the RP2350 boot ROM looks for in the image. The ROM
 * reads the block, sees a RISC-V executable, and starts hart 0 at the entry
 * point with the given stack pointer. Without the ENTRY_POINT item it would
 * start at the lowest address of the image with sp = 0xf0000000.
 *
 * The selected linker script puts this section first.
 */
#ifdef PICO2W_BOOT_FLASH
#define PICO2W_BOOT_ENTRY _flash_start
#else
#define PICO2W_BOOT_ENTRY _start
#endif

  .section .image_def, "a"
  .balign 4
  .word 0xffffded3  /* block start marker */
  .word 0x11010142  /* IMAGE_TYPE: executable, RISC-V, RP2350 */
  .word 0x00000344  /* ENTRY_POINT item, 3 words */
  .word PICO2W_BOOT_ENTRY /* pc */
  .word _stack_end  /* sp */
  .word 0x000004ff  /* last item, the items take 4 words */
  .word 0x00000000  /* offset of the next block: this block alone, a loop */
  .word 0xab123579  /* block end marker */
