/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The machine of the suite xh3irq on the Raspberry Pi Pico 2 W: UART0 and alarm
// 0 of TIMER0, which is IRQ 0.

#include <tk/tkernel.h>

#include "board.h"
#include "finish.h"
#include "putstring.h"
#include "xh3irq_board.h"

#define REG(address) (*(volatile UW *)(address))
#define RESETS_RESET REG(0x40020000u)
#define RESETS_RESET_DONE REG(0x40020008u)
#define RESETS_TIMER0 (1u << 23)
#define TICKS_TIMER0_CTRL REG(0x40108018u)
#define TICKS_TIMER0_CYCLES REG(0x4010801cu)
#define TIMER0_BASE 0x400b0000u
#define TIMER0_ALARM0 REG(TIMER0_BASE + 0x10)
#define TIMER0_ARMED REG(TIMER0_BASE + 0x20)
#define TIMER0_TIMERAWL REG(TIMER0_BASE + 0x28)
#define TIMER0_INTR REG(TIMER0_BASE + 0x3c)
#define TIMER0_INTE REG(TIMER0_BASE + 0x40)
#define TIMER0_INTS REG(TIMER0_BASE + 0x48)
#define ALARM0_BIT 1u

// TIMER0 out of reset, counting microseconds of the 12 MHz clk_ref, with the
// interrupt of alarm 0 on. The generator must be stopped while CYCLES changes.
static void timer0_init(void) {
  RESETS_RESET |= RESETS_TIMER0;
  RESETS_RESET &= ~RESETS_TIMER0;
  while (!(RESETS_RESET_DONE & RESETS_TIMER0)) {
  }
  TICKS_TIMER0_CTRL = 0;
  TICKS_TIMER0_CYCLES = 12;
  TICKS_TIMER0_CTRL = 1;
  TIMER0_INTE = ALARM0_BIT;
}

UW alarm_time(void) { return TIMER0_TIMERAWL; }

void stop_alarm(void) { TIMER0_ARMED = ALARM0_BIT; }

UW set_alarm(UW delay_us) {
  UINT intsts;
  DI(intsts);
  const UW due = TIMER0_TIMERAWL + delay_us;
  TIMER0_ALARM0 = due;
  EI(intsts);
  return due;
}

// The register is read back, so that the request is down when this returns: a
// handler that returned earlier could be entered again for the same alarm.
void clear_alarm(void) {
  TIMER0_INTR = ALARM0_BIT;
  (void)TIMER0_INTR;
}

BOOL alarm_is_pending(void) { return (TIMER0_INTS & ALARM0_BIT) != 0; }

// A fatal error can be reported before usermain() has set the board up.
static BOOL s_board_is_ready;

static void prepare_board(void) {
  if (!s_board_is_ready) {
    board_init();
    s_board_is_ready = TRUE;
  }
}

void test_board_putc(INT c) {
  prepare_board();
  if (c == '\n') {
    board_putc('\r');
  }
  board_putc((char)c);
}

// The summary line that Unity has printed is the result.
__attribute__((__noreturn__)) void test_board_exit(UW failures) {
  (void)failures;
  __asm__ volatile("csrci mstatus, 8");
  for (;;) {
    __asm__ volatile("wfi");
  }
}

void xh3irq_board_init(void) {
  prepare_board();
  timer0_init();
}
