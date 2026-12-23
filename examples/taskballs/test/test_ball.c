/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdint.h>
#include <stdio.h>
#include <unity.h>

#include "ball.h"

void setUp(void) {}
void tearDown(void) {}

static uint32_t xorshift32(uint32_t x) {
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  return x;
}

static void assert_ball(INT x, INT y, INT vx, INT vy, const Ball *b) {
  TEST_ASSERT_EQUAL_INT_MESSAGE(x, b->x, "x");
  TEST_ASSERT_EQUAL_INT_MESSAGE(y, b->y, "y");
  TEST_ASSERT_EQUAL_INT_MESSAGE(vx, b->vx, "vx");
  TEST_ASSERT_EQUAL_INT_MESSAGE(vy, b->vy, "vy");
}

// Area 100 by 80 and radius 10: x stays within 10..89, y within 10..69.
#define W 100
#define H 80
#define R 10

void test_a_step_without_edge_contact_moves_by_exactly_the_velocity(void) {
  Ball b = {50, 40, 7, -3, R};
  ball_step(&b, W, H);
  assert_ball(57, 37, 7, -3, &b);
}

void test_a_ball_that_would_cross_the_left_edge_is_mirrored_and_turns_right(
    void) {
  Ball b = {12, 40, -5, 0, R}; // 7 is 3 short of 10, so it ends at 13.
  ball_step(&b, W, H);
  assert_ball(13, 40, 5, 0, &b);
}

void test_a_ball_that_would_cross_the_right_edge_is_mirrored_and_turns_left(
    void) {
  Ball b = {86, 40, 5, 0, R}; // 91 is 2 past 89, so it ends at 87.
  ball_step(&b, W, H);
  assert_ball(87, 40, -5, 0, &b);
}

void test_a_ball_that_would_cross_the_top_edge_is_mirrored_and_turns_down(
    void) {
  Ball b = {50, 11, 0, -4, R}; // 7 is 3 short of 10, so it ends at 13.
  ball_step(&b, W, H);
  assert_ball(50, 13, 0, 4, &b);
}

void test_a_ball_that_would_cross_the_bottom_edge_is_mirrored_and_turns_up(
    void) {
  Ball b = {50, 66, 0, 6, R}; // 72 is 3 past 69, so it ends at 66.
  ball_step(&b, W, H);
  assert_ball(50, 66, 0, -6, &b);
}

void test_landing_exactly_on_a_bound_keeps_the_velocity(void) {
  Ball b = {15, 15, -5, -5, R};
  ball_step(&b, W, H);
  assert_ball(10, 10, -5, -5, &b);

  b = (Ball){84, 64, 5, 5, R};
  ball_step(&b, W, H);
  assert_ball(89, 69, 5, 5, &b);
}

void test_the_axes_reflect_independently_in_one_step(void) {
  Ball b = {88, 11, 4, -4, R}; // x: 92 -> 86, y: 7 -> 13.
  ball_step(&b, W, H);
  assert_ball(86, 13, -4, 4, &b);
}

static uint32_t rng = 0x9E3779B9u;

static INT next(INT n) {
  rng = xorshift32(rng);
  return (INT)(rng % (uint32_t)n);
}

// Invariant of the header: a ball that starts within its bounds and moves
// slower than the room it has never leaves them, however long it runs. The
// speed is kept and the ball does move, so that standing still would not pass.
void test_a_ball_with_valid_start_and_speed_stays_within_bounds_forever(void) {
  for (int trial = 0; trial < 500; trial++) {
    INT w = 10 + next(300);
    INT h = 10 + next(300);
    INT r = next((w < h ? w : h) / 2);
    INT room_x = w - 1 - 2 * r;
    INT room_y = h - 1 - 2 * r;
    if (room_x < 2 || room_y < 2) {
      continue;
    }
    Ball b = {r + next(room_x + 1), r + next(room_y + 1),
              next(2 * room_x - 1) - (room_x - 1),
              next(2 * room_y - 1) - (room_y - 1), r};
    INT speed_x = b.vx < 0 ? -b.vx : b.vx;
    INT speed_y = b.vy < 0 ? -b.vy : b.vy;
    INT x0 = b.x;
    INT y0 = b.y;
    int moved_x = 0;
    int moved_y = 0;
    for (int step = 0; step < 300; step++) {
      ball_step(&b, w, h);
      moved_x |= b.x != x0;
      moved_y |= b.y != y0;
      INT vx = b.vx < 0 ? -b.vx : b.vx;
      INT vy = b.vy < 0 ? -b.vy : b.vy;
      if (b.x < r || b.x > w - 1 - r || b.y < r || b.y > h - 1 - r ||
          vx != speed_x || vy != speed_y) {
        char msg[96];
        snprintf(msg, sizeof msg, "trial %d step %d: (%d,%d) w=%d h=%d r=%d",
                 trial, step, (int)b.x, (int)b.y, (int)w, (int)h, (int)r);
        TEST_FAIL_MESSAGE(msg);
      }
    }
    TEST_ASSERT_TRUE_MESSAGE(moved_x || speed_x == 0, "x never moved");
    TEST_ASSERT_TRUE_MESSAGE(moved_y || speed_y == 0, "y never moved");
  }
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_a_step_without_edge_contact_moves_by_exactly_the_velocity);
  RUN_TEST(
      test_a_ball_that_would_cross_the_left_edge_is_mirrored_and_turns_right);
  RUN_TEST(
      test_a_ball_that_would_cross_the_right_edge_is_mirrored_and_turns_left);
  RUN_TEST(
      test_a_ball_that_would_cross_the_top_edge_is_mirrored_and_turns_down);
  RUN_TEST(
      test_a_ball_that_would_cross_the_bottom_edge_is_mirrored_and_turns_up);
  RUN_TEST(test_landing_exactly_on_a_bound_keeps_the_velocity);
  RUN_TEST(test_the_axes_reflect_independently_in_one_step);
  RUN_TEST(test_a_ball_with_valid_start_and_speed_stays_within_bounds_forever);
  return UNITY_END();
}
