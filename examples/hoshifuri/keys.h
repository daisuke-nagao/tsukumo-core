/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A1D3E9_F26B_72C1_A4A8_B4F964BEF9CA
#define UUID_01A1D3E9_F26B_72C1_A4A8_B4F964BEF9CA

#include <tk/typedef.h>

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

// Turns the bytes a terminal sends into game keys, one byte at a time. Arrow
// keys arrive as escape sequences of several bytes, so the decoder keeps state
// between calls.

typedef enum {
  KEY_NONE = 0,
  KEY_LEFT,
  KEY_RIGHT,
  KEY_START,
  KEY_PAUSE,
  KEY_QUIT
} Key;

typedef struct {
  UB state; // Private to keys.c.
} KeyDecoder;

/// Puts d in its initial state, outside any escape sequence.
void keys_init(KeyDecoder *d);

/// Feeds one byte to d and returns the key it completes, or KEY_NONE.
Key keys_feed(KeyDecoder *d, UB byte);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A1D3E9_F26B_72C1_A4A8_B4F964BEF9CA */
