/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "keys.h"

enum { ST_GROUND = 0, ST_ESC, ST_CSI, ST_SS3 };

#define ESC 0x1B

static Key ground(KeyDecoder *d, UB byte) {
  switch (byte) {
  case 'a':
  case 'A':
  case 'h':
    return KEY_LEFT;
  case 'd':
  case 'D':
  case 'l':
    return KEY_RIGHT;
  case ' ':
  case '\r':
  case '\n':
    return KEY_START;
  case 'p':
  case 'P':
    return KEY_PAUSE;
  case 'q':
  case 'Q':
    return KEY_QUIT;
  case ESC:
    d->state = ST_ESC;
    return KEY_NONE;
  default:
    return KEY_NONE;
  }
}

static Key arrow(UB final) {
  return final == 'D' ? KEY_LEFT : final == 'C' ? KEY_RIGHT : KEY_NONE;
}

void keys_init(KeyDecoder *d) { d->state = ST_GROUND; }

Key keys_feed(KeyDecoder *d, UB byte) {
  switch (d->state) {
  case ST_ESC:
    // Any byte that opens no sequence is an ordinary key typed after a stray
    // ESC, not a sequence to swallow.
    if (byte == '[') {
      d->state = ST_CSI;
      return KEY_NONE;
    }
    if (byte == 'O') {
      d->state = ST_SS3;
      return KEY_NONE;
    }
    d->state = ST_GROUND;
    return ground(d, byte);
  case ST_CSI:
    if (byte >= 0x20 && byte <= 0x3F) {
      return KEY_NONE;
    }
    d->state = ST_GROUND;
    if (byte >= 0x40 && byte <= 0x7E) {
      return arrow(byte);
    }
    if (byte == ESC) {
      d->state = ST_ESC;
    }
    return KEY_NONE;
  case ST_SS3:
    d->state = byte == ESC ? ST_ESC : ST_GROUND;
    return arrow(byte);
  default:
    return ground(d, byte);
  }
}
