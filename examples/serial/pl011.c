/*
 * SPDX-FileCopyrightText: 2027 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "pl011.h"

#include <device/dev_ser.h>
#include <sys/ioport.h>

enum {
  BASE = 0x40070000,
  DR = BASE + 0x00,
  FR = BASE + 0x18,
  IBRD = BASE + 0x24,
  FBRD = BASE + 0x28,
  LCR_H = BASE + 0x2c,
  CR = BASE + 0x30,
  IMSC = BASE + 0x38,
  ICR = BASE + 0x44,
  INTNO = 33, // UART0_IRQ.
  CLOCK_HZ = 12000000,
};

enum { DR_FE = 0x100, DR_PE = 0x200, DR_OE = 0x800 };
enum { FR_BUSY = 0x08, FR_RX_EMPTY = 0x10, FR_TX_FULL = 0x20 };
enum { LCR_BREAK = 0x01, LCR_FIFO = 0x10 };
enum { CR_ENABLE_TX_RX = 0x301 };
// The receive timeout reports the bytes that are too few for the FIFO level.
enum { INT_RECEIVE = 0x50, INT_TRANSMIT = 0x20, INT_ALL = 0x7ff };

// The DEV_SER_MODE_ bits of the frame are those of LCR_H.
enum {
  LCR_FRAME = DEV_SER_MODE_8BIT | DEV_SER_MODE_2STOP | DEV_SER_MODE_PEVEN
};

static ER configure(UW mode, UW speed) {
  // The even parity has the bit of the odd one and one of its own, which means
  // nothing alone.
  const UW even_only = DEV_SER_MODE_PEVEN & ~DEV_SER_MODE_PODD;
  if ((mode & ~(UW)LCR_FRAME) != 0 || !(mode & DEV_SER_MODE_7BIT) ||
      (mode & DEV_SER_MODE_PEVEN) == even_only || speed == 0 ||
      speed > CLOCK_HZ / 16) {
    return E_PAR;
  }
  // The divisor in units of 1/64.
  const UW divisor = (CLOCK_HZ * 4u + speed / 2) / speed;
  if (divisor >> 6 > 0xffff) {
    return E_PAR;
  }
  out_w(CR, 0);
  out_w(IBRD, divisor >> 6);
  out_w(FBRD, divisor & 0x3f);
  out_w(LCR_H, mode | LCR_FIFO); // Also takes over the divisor.
  out_w(ICR, INT_ALL);
  out_w(IMSC, INT_RECEIVE);
  out_w(CR, CR_ENABLE_TX_RX);
  return E_OK;
}

static void stop(void) { out_w(IMSC, 0); }

static INT receive(UW *errors) {
  if (in_w(FR) & FR_RX_EMPTY) {
    return -1;
  }
  const UW data = in_w(DR);
  *errors |= (data & DR_FE ? DEV_SER_ERR_FE : 0) |
             (data & DR_PE ? DEV_SER_ERR_PE : 0) |
             (data & DR_OE ? DEV_SER_ERR_OE : 0);
  return (INT)(data & 0xff);
}

static BOOL send(UB byte) {
  if (in_w(FR) & FR_TX_FULL) {
    return FALSE;
  }
  out_w(DR, byte);
  return TRUE;
}

// The interrupt comes when the FIFO drains past its level, so it can only be
// waited for after send() has found the FIFO full.
static void transmit_interrupt(BOOL on) {
  out_w(IMSC, INT_RECEIVE | (on ? INT_TRANSMIT : 0));
}

static BOOL idle(void) { return !(in_w(FR) & FR_BUSY); }

static void set_break(BOOL on) {
  out_w(LCR_H, (in_w(LCR_H) & ~(UW)LCR_BREAK) | (on ? LCR_BREAK : 0));
}

const SerHw pl011 = {.intno = INTNO,
                     .level = 1,
                     .configure = configure,
                     .stop = stop,
                     .receive = receive,
                     .send = send,
                     .transmit_interrupt = transmit_interrupt,
                     .idle = idle,
                     .set_break = set_break};
