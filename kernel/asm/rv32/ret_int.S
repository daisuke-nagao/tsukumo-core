/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

/*
 * tk_ret_int() has an object file of its own, so that an application that calls
 * it links the interrupt management module (intctl.c), where
 * tkmc_ret_int_from_sp() is, and so reaches the fatal stop for a call made
 * outside a TA_ASM handler. In start.S it would refer to that module from the
 * file that is always linked.
 */
  .text
  .global tk_ret_int, @function
  .balign 4
tk_ret_int:
  mv a0, sp
  tail tkmc_ret_int_from_sp
