/*
 * SPDX-FileCopyrightText: 2027 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "ns16550.h"

#include <device/dev_ser.h>
#include <sys/ioport.h>

// The registers are bytes.
enum {
  BASE = 0x10000000,
  DATA = BASE,    // RBR and THR; the low byte of the divisor with DLAB.
  IER = BASE + 1, // The high byte of the divisor with DLAB.
  LCR = BASE + 3,
  MCR = BASE + 4,
  LSR = BASE + 5,
  INTNO = 10, // The PLIC source.
  CLOCK_HZ = 3686400,
};

enum { IER_RECEIVE = 0x01, IER_TRANSMIT = 0x02 };
enum {
  LCR_7BIT = 0x02,
  LCR_8BIT = 0x03,
  LCR_2STOP = 0x04,
  LCR_PODD = 0x08,
  LCR_PEVEN = 0x18,
  LCR_BREAK = 0x40,
  LCR_DLAB = 0x80,
};
enum { MCR_DTR_RTS = 0x03 };
enum {
  LSR_READY = 0x01,
  LSR_OE = 0x02,
  LSR_PE = 0x04,
  LSR_FE = 0x08,
  LSR_THR_EMPTY = 0x20,
  LSR_IDLE = 0x40,
};

// Reading LSR clears its error bits, so the ones of a byte that is still in the
// UART are kept here for receive().
static UB s_line_errors;

static UB line_status(void) {
  const UB lsr = in_b(LSR);
  s_line_errors |= lsr & (LSR_OE | LSR_PE | LSR_FE);
  return lsr;
}

// The DEV_SER_MODE_ bits in those of LCR, or 0 for a mode that the UART cannot
// do. It has no flow control of its own.
static UB line_control(UW mode) {
  UB lcr;
  switch (mode & (DEV_SER_MODE_7BIT | DEV_SER_MODE_8BIT)) {
  case DEV_SER_MODE_7BIT:
    lcr = LCR_7BIT;
    break;
  case DEV_SER_MODE_8BIT:
    lcr = LCR_8BIT;
    break;
  default:
    return 0;
  }
  switch (mode & (DEV_SER_MODE_PODD | DEV_SER_MODE_PEVEN)) {
  case DEV_SER_MODE_PNON:
    break;
  case DEV_SER_MODE_PODD:
    lcr |= LCR_PODD;
    break;
  case DEV_SER_MODE_PEVEN:
    lcr |= LCR_PEVEN;
    break;
  default:
    return 0;
  }
  if (mode & DEV_SER_MODE_2STOP) {
    lcr |= LCR_2STOP;
  }
  const UW known = DEV_SER_MODE_8BIT | DEV_SER_MODE_2STOP | DEV_SER_MODE_PEVEN;
  return mode & ~known ? 0 : lcr;
}

// The divisor nearest to the speed, or 0 when that is more than 2% away.
static UW divisor(UW speed) {
  if (speed == 0 || speed > CLOCK_HZ / 16) {
    return 0;
  }
  const UW value = (CLOCK_HZ / 16 + speed / 2) / speed;
  const UW actual = CLOCK_HZ / 16 / value;
  const UW error = actual > speed ? actual - speed : speed - actual;
  return value > 0xffff || error > speed / 50 ? 0 : value;
}

static ER configure(UW mode, UW speed) {
  const UB lcr = line_control(mode);
  const UW div = divisor(speed);
  if (lcr == 0 || div == 0) {
    return E_PAR;
  }
  out_b(LCR, lcr | LCR_DLAB);
  out_b(DATA, (UB)div);
  out_b(IER, (UB)(div >> 8));
  out_b(LCR, lcr);
  out_b(MCR, MCR_DTR_RTS);
  s_line_errors = 0;
  out_b(IER, IER_RECEIVE);
  return E_OK;
}

static void stop(void) { out_b(IER, 0); }

static INT receive(UW *errors) {
  if (!(line_status() & LSR_READY)) {
    return -1;
  }
  *errors |= (s_line_errors & LSR_OE ? DEV_SER_ERR_OE : 0) |
             (s_line_errors & LSR_PE ? DEV_SER_ERR_PE : 0) |
             (s_line_errors & LSR_FE ? DEV_SER_ERR_FE : 0);
  s_line_errors = 0;
  return in_b(DATA);
}

// The FIFO stays off: to turn it on drops a byte that came before the open,
// such as a key that was typed while the program started.
static BOOL send(UB byte) {
  if (!(line_status() & LSR_THR_EMPTY)) {
    return FALSE;
  }
  out_b(DATA, byte);
  return TRUE;
}

static void transmit_interrupt(BOOL on) {
  out_b(IER, IER_RECEIVE | (on ? IER_TRANSMIT : 0));
}

static BOOL idle(void) { return (line_status() & LSR_IDLE) != 0; }

static void set_break(BOOL on) {
  out_b(LCR, (UB)((in_b(LCR) & ~LCR_BREAK) | (on ? LCR_BREAK : 0)));
}

const SerHw ns16550 = {.intno = INTNO,
                       .level = 1,
                       .configure = configure,
                       .stop = stop,
                       .receive = receive,
                       .send = send,
                       .transmit_interrupt = transmit_interrupt,
                       .idle = idle,
                       .set_break = set_break};

void ns16550_report(const char *text) {
  for (; *text != '\0'; text++) {
    while (!(in_b(LSR) & LSR_THR_EMPTY)) {
    }
    out_b(DATA, (UB)*text);
  }
}
