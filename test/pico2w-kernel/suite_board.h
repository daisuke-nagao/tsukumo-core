/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A2BBF8_4DF5_70D2_8AAE_620E1B56F527
#define UUID_01A2BBF8_4DF5_70D2_8AAE_620E1B56F527

#include <tk/tkernel.h>

// Prepares the clocks, mtime and UART0 of the board once.
void prepare_suite_board(void);

// Waits until the last character that was printed has left the board.
void flush_suite_board(void);

// Ends the run after the last suite.
__attribute__((__noreturn__)) void stop_suite_board(UW failures);

#endif /* UUID_01A2BBF8_4DF5_70D2_8AAE_620E1B56F527 */
