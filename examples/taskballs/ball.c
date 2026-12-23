/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "ball.h"

// Moves one coordinate by v inside r..size-1-r and returns the new position;
// *v changes sign when the step is mirrored off an edge.
static INT step_axis(INT pos, INT *v, INT size, INT r) {
  INT low = r;
  INT high = size - 1 - r;

  pos += *v;
  if (pos < low) {
    pos = 2 * low - pos;
    *v = -*v;
  } else if (pos > high) {
    pos = 2 * high - pos;
    *v = -*v;
  }
  return pos;
}

void ball_step(Ball *b, INT w, INT h) {
  b->x = step_axis(b->x, &b->vx, w, b->r);
  b->y = step_axis(b->y, &b->vy, h, b->r);
}
