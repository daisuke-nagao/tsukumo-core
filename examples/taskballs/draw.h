/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A1D418_ADC7_7AD1_A9F6_594D6CA36779
#define UUID_01A1D418_ADC7_7AD1_A9F6_594D6CA36779

#include <tk/typedef.h>

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

// Drawing into a framebuffer of 32-bit XRGB8888 pixels (0x00RRGGBB), w pixels
// a row with no padding. The functions know nothing of the device that shows
// the buffer.

/// Sets every pixel whose centre is within r of (cx, cy), that is with
/// (x-cx)^2 + (y-cy)^2 <= r^2, to color. Pixels outside 0..w-1 by 0..h-1 are
/// skipped, so the disc may lie partly or wholly off the buffer. r < 0 draws
/// nothing. cx, cy and r must be within -32767..32767, so that the squares and
/// their sums fit in the 32-bit arithmetic that draws the disc.
void draw_disc(UW *fb, INT w, INT h, INT cx, INT cy, INT r, UW color);

/// Darkens the n pixels of fb: each of the R, G and B channels c becomes
/// c - ceil(c / 8), so that any color reaches black after enough calls. The
/// unused top byte becomes 0.
void draw_dim(UW *fb, UINT n);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A1D418_ADC7_7AD1_A9F6_594D6CA36779 */
