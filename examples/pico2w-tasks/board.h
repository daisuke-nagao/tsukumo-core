/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A2A64E_AD3A_7021_B111_E1D30ED9EF88
#define UUID_01A2A64E_AD3A_7021_B111_E1D30ED9EF88

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

/// Sets up the clocks, the tick generator of the machine timer and the serial
/// port. Can be called again at any time, with interrupts on or off: a report
/// of a fatal error does not know how far the first call came. A repeated call
/// drops the characters that the serial port has not sent yet.
extern void board_init(void);

/// Sends one character. Waits while the transmit FIFO is full. Needs
/// board_init().
extern void board_putc(char c);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A2A64E_AD3A_7021_B111_E1D30ED9EF88 */
