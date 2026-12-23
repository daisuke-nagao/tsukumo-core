/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A1D3E9_F271_7372_8335_39FC3F0F818B
#define UUID_01A1D3E9_F271_7372_8335_39FC3F0F818B

#include <tk/typedef.h>

#include "game.h"

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

// Draws a Game as ANSI terminal output. Terminal row 1 belongs to the clock and
// is never written here; the frame starts at row RENDER_TOP_ROW.

enum {
  RENDER_TOP_ROW = 2, // Terminal row of the top border.
  RENDER_CAP = 8192   // A buffer of this size always holds a whole frame.
};

/// Writes the screen for g into buf: the field with its border, the status
/// line, the help line, and the message of the phase (or of a pause when paused
/// is TRUE in PHASE_PLAY). Returns the number of bytes written, never more than
/// cap; the output has no terminating NUL.
UINT render_frame(const Game *g, BOOL paused, char *buf, UINT cap);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A1D3E9_F271_7372_8335_39FC3F0F818B */
