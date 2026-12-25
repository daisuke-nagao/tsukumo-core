/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "asm/rv32/address.h"

/* Model a firmware handoff with external interrupts locally enabled,
   interrupts on and a software interrupt pending. A cold QEMU reset would hide
   a kernel that leaves MEIE unchanged, or that takes a trap before the first
   task runs. */
  .section .reset, "ax", @progbits
  .global minimal_boot, @function
  .balign 4
minimal_boot:
  li t0, TKM_BOARD_MSIP_ADDRESS
  li t1, TKM_BOARD_MSIP_SET
  sw t1, 0(t0)
  li t0, 1<<11
  csrs mie, t0
  csrsi mstatus, 8
  j _start
