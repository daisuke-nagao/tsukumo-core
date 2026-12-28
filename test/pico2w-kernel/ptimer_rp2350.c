/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Makes TIMER1 of the Raspberry Pi Pico 2 W ready for the physical timers, as
// an application must before it uses one: out of reset, and counting
// microseconds of the 12 MHz clk_ref. The generator must be stopped while
// CYCLES changes.

#include <tk/tkernel.h>

#include "suite_board.h"

#define REG(address) (*(volatile UW *)(address))
#define RESETS_RESET REG(0x40020000u)
#define RESETS_RESET_DONE REG(0x40020008u)
#define RESETS_TIMER1 (1u << 24)
#define TICKS_TIMER1_CTRL REG(0x40108024u)
#define TICKS_TIMER1_CYCLES REG(0x40108028u)

void ptimer_board_init(void) {
  prepare_suite_board();
  RESETS_RESET |= RESETS_TIMER1;
  RESETS_RESET &= ~RESETS_TIMER1;
  while (!(RESETS_RESET_DONE & RESETS_TIMER1)) {
  }
  TICKS_TIMER1_CTRL = 0;
  TICKS_TIMER1_CYCLES = 12;
  TICKS_TIMER1_CTRL = 1;
}
