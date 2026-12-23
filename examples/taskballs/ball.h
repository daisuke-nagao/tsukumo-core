/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A1D418_ADB6_7730_9962_E97D87C65982
#define UUID_01A1D418_ADB6_7730_9962_E97D87C65982

#include <tk/typedef.h>

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

// A ball that bounces inside a w by h area. It knows nothing of the kernel or
// the screen, so that the PC tests can run it.

typedef struct {
  INT x, y;   // Centre, in pixels.
  INT vx, vy; // Pixels per step.
  INT r;      // Radius, in pixels.
} Ball;

/// Moves b by one step of its velocity inside the area 0..w-1 by 0..h-1. A ball
/// that would cross an edge is reflected off it: the part of the step beyond
/// the edge is mirrored back and that velocity component changes sign. If b
/// starts with r <= x <= w-1-r and r <= y <= h-1-r and each velocity component
/// is smaller in magnitude than the room it moves in (w-1-2r, h-1-2r), it stays
/// within those bounds.
void ball_step(Ball *b, INT w, INT h);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A1D418_ADB6_7730_9962_E97D87C65982 */
