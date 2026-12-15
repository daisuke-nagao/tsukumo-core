/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

/* Model a firmware handoff with external interrupts locally enabled.
   A cold QEMU reset would hide a kernel that leaves MEIE unchanged. */
  .section .reset, "ax", @progbits
  .global minimal_boot, @function
  .balign 4
minimal_boot:
  li t0, 1<<11
  csrs mie, t0
  j _start
