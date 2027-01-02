/*
 * SPDX-FileCopyrightText: 2027 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// UART0 of the RP2350, a PL011, for ser_register(). Before the open, the
// application must release UART0 and its pins from reset and run clk_peri at 12
// MHz.

#ifndef UUID_01A2D499_DD3C_7ED0_8FEA_06E9EF60E7CD
#define UUID_01A2D499_DD3C_7ED0_8FEA_06E9EF60E7CD

#include "ser.h"

extern const SerHw pl011;

#endif /* UUID_01A2D499_DD3C_7ED0_8FEA_06E9EF60E7CD */
