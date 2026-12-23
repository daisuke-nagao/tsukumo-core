/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "draw.h"

void draw_disc(UW *fb, INT w, INT h, INT cx, INT cy, INT r, UW color) {
  if (r < 0) {
    return;
  }

  // Clip the rows first, so a disc far off the buffer costs nothing.
  INT y0 = cy - r < 0 ? 0 : cy - r;
  INT y1 = cy + r > h - 1 ? h - 1 : cy + r;
  for (INT y = y0; y <= y1; y++) {
    INT dy = y - cy;
    // O(r) per row is cheap enough at the radii used and needs no square root.
    INT half = r;
    while (half * half + dy * dy > r * r) {
      half--;
    }
    INT x0 = cx - half < 0 ? 0 : cx - half;
    INT x1 = cx + half > w - 1 ? w - 1 : cx + half;
    for (INT x = x0; x <= x1; x++) {
      fb[y * w + x] = color;
    }
  }
}

// Works on the three channels at once. c - ceil(c / 8) is c minus (c >> 3)
// plus one more when the low three bits are not zero; adding 7 to those bits
// cannot carry out of its byte, and no channel borrows because ceil(c / 8) is
// at most c.
void draw_dim(UW *fb, UINT n) {
  for (UINT i = 0; i < n; i++) {
    UW p = fb[i] & 0x00FFFFFF;
    UW whole = p >> 3 & 0x001F1F1F;
    UW part = ((p & 0x00070707) + 0x00070707) >> 3 & 0x00010101;
    fb[i] = p - (whole + part);
  }
}
