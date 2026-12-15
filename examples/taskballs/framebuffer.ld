/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

/*
 * The framebuffer of TASKBALLS. The demo links with the board's linker.ld and
 * then with this script, which adds a region and a section to it.
 */

MEMORY
{
  /*
   * Room for the framebuffer that ramfb reads from guest RAM. It is apart from
   * the board's ram (520 KB at 0x80000000) so that the 1.2 MB buffer does not
   * have to fit next to the kernel, and above it so that the kernel can grow
   * into the gap. QEMU's virt machine has 128 MB of RAM unless -m says
   * otherwise.
   */
  vram  (rw)  : ORIGIN = 0x80100000, LENGTH = 2M
}

SECTIONS
{
  /*
   * Objects placed with __attribute__((section(".framebuffer"))). NOLOAD and
   * outside .bss, so the kernel does not clear it at boot: the demo fills it.
   */
  .framebuffer (NOLOAD) : {
    . = ALIGN(4096);
    *(.framebuffer .framebuffer.*)
  } >vram
}
