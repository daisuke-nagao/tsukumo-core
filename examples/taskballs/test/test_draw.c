/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unity.h>

#include "draw.h"

#define BACKGROUND 0x00112233u
#define COLOR 0x00FF8040u
#define GUARD 64
#define GUARD_FILL 0xDEADBEEFu

void setUp(void) {}
void tearDown(void) {}

static uint32_t rng = 0x2545F491u;

static uint32_t next(void) {
  rng ^= rng << 13;
  rng ^= rng >> 17;
  rng ^= rng << 5;
  return rng;
}

// Uniform-enough value in [lo, hi].
static int between(int lo, int hi) {
  return lo + (int)(next() % (uint32_t)(hi - lo + 1));
}

// A w by h buffer in the middle of memory that is filled with a sentinel, so
// that a write outside the buffer shows up in the guard.
typedef struct {
  UW mem[GUARD + 40 * 30 + GUARD];
  UW *fb;
} Canvas;

static void canvas_init(Canvas *c, int w, int h) {
  for (size_t i = 0; i < sizeof c->mem / sizeof c->mem[0]; i++) {
    c->mem[i] = GUARD_FILL;
  }
  c->fb = c->mem + GUARD;
  for (int i = 0; i < w * h; i++) {
    c->fb[i] = BACKGROUND;
  }
}

static void assert_guard_untouched(const Canvas *c, int w, int h) {
  for (int i = 0; i < GUARD; i++) {
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(GUARD_FILL, c->mem[i], "guard below");
  }
  for (int i = GUARD + w * h; i < GUARD + GUARD + 40 * 30; i++) {
    TEST_ASSERT_EQUAL_HEX32_MESSAGE(GUARD_FILL, c->mem[i], "guard above");
  }
}

// Brute force over the whole buffer: set iff in the circle.
static void assert_disc(const Canvas *c, int w, int h, int cx, int cy, int r) {
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      int64_t dx = x - cx;
      int64_t dy = y - cy;
      int inside = r >= 0 && dx * dx + dy * dy <= (int64_t)r * r;
      char msg[96];
      snprintf(msg, sizeof msg, "pixel (%d,%d) of disc (%d,%d) r=%d", x, y, cx,
               cy, r);
      TEST_ASSERT_EQUAL_HEX32_MESSAGE(inside ? COLOR : BACKGROUND,
                                      c->fb[y * w + x], msg);
    }
  }
  assert_guard_untouched(c, w, h);
}

static Canvas canvas;

static void check_disc(int w, int h, int cx, int cy, int r) {
  canvas_init(&canvas, w, h);
  draw_disc(canvas.fb, w, h, cx, cy, r, COLOR);
  assert_disc(&canvas, w, h, cx, cy, r);
}

void test_disc_inside_the_buffer_sets_exactly_the_pixels_within_r(void) {
  check_disc(40, 30, 20, 15, 12);
  check_disc(40, 30, 20, 15, 1);
  check_disc(40, 30, 7, 22, 5);
}

void test_disc_of_radius_zero_is_the_centre_pixel(void) {
  check_disc(40, 30, 13, 9, 0);
  check_disc(40, 30, 0, 0, 0);
  check_disc(40, 30, 39, 29, 0);
}

void test_disc_of_radius_zero_off_the_buffer_draws_nothing(void) {
  check_disc(40, 30, -1, 5, 0);
  check_disc(40, 30, 40, 5, 0);
  check_disc(40, 30, 5, -1, 0);
  check_disc(40, 30, 5, 30, 0);
}

void test_negative_radius_draws_nothing(void) {
  check_disc(40, 30, 20, 15, -1);
  check_disc(40, 30, 20, 15, -100);
}

void test_disc_partly_off_each_edge_is_clipped(void) {
  check_disc(40, 30, -3, 15, 8); // left
  check_disc(40, 30, 43, 15, 8); // right
  check_disc(40, 30, 20, -3, 8); // top
  check_disc(40, 30, 20, 33, 8); // bottom
  check_disc(40, 30, -2, -2, 8); // top-left corner
  check_disc(40, 30, 41, 31, 8); // bottom-right corner
  check_disc(40, 30, 0, 29, 12); // on the corner pixel
}

void test_disc_that_just_misses_or_just_touches_the_buffer(void) {
  check_disc(40, 30, -5, 15, 5); // touches the left column at one pixel
  check_disc(40, 30, -6, 15, 5); // misses it
  check_disc(40, 30, 44, 15, 5); // touches the right column
  check_disc(40, 30, 45, 15, 5); // misses it
}

void test_disc_wholly_off_the_buffer_draws_nothing(void) {
  check_disc(40, 30, -100, 15, 12);
  check_disc(40, 30, 32767, 15, 12);
  check_disc(40, 30, 20, -32767, 12);
  check_disc(40, 30, 20, 32767, 12);
  check_disc(40, 30, -32767, 32767, 12);
}

// The squares and sums peak here: r and |dy| both at the bound of the contract.
void test_disc_at_the_largest_allowed_values_is_exact(void) {
  check_disc(40, 30, 20, 32767, 32767);
  check_disc(40, 30, 32767, 32767, 32767);
  check_disc(40, 30, -32767, -32767, 32767);
}

void test_disc_covering_the_whole_buffer_fills_it(void) {
  check_disc(40, 30, 20, 15, 1000);
  check_disc(40, 30, -10, 40, 1000);
  check_disc(40, 30, 20, 15, 32767);
}

// One reference check over many random discs, most of them partly off an edge.
void test_random_discs_match_the_brute_force_reference(void) {
  for (int i = 0; i < 2000; i++) {
    int w = between(1, 40);
    int h = between(1, 30);
    int r = between(-2, 40);
    check_disc(w, h, between(-r - 5, w + r + 5), between(-r - 5, h + r + 5), r);
  }
}

// The dimmed channel, from the contract: c - ceil(c / 8).
static UW dimmed(UW c) { return c - (c + 7) / 8; }

static UW dimmed_pixel(UW p) {
  return dimmed(p >> 16 & 0xFF) << 16 | dimmed(p >> 8 & 0xFF) << 8 |
         dimmed(p & 0xFF);
}

void test_dim_gives_the_documented_values_for_a_channel(void) {
  UW px[] = {0x000000, 0x010101, 0x080808, 0x090909, 0xFFFFFF};
  draw_dim(px, 5);
  TEST_ASSERT_EQUAL_HEX32(0x000000, px[0]);
  TEST_ASSERT_EQUAL_HEX32(0x000000, px[1]);
  TEST_ASSERT_EQUAL_HEX32(0x070707, px[2]);
  TEST_ASSERT_EQUAL_HEX32(0x070707, px[3]);
  TEST_ASSERT_EQUAL_HEX32(0xDFDFDF, px[4]);
}

// Each channel takes all 256 values while the other two vary and the unused
// top byte is set, so that a carry or borrow between channels shows.
void test_dim_darkens_each_channel_alone_and_clears_the_top_byte(void) {
  for (int shift = 0; shift <= 16; shift += 8) {
    for (int round = 0; round < 8; round++) {
      UW in[256];
      UW out[256];
      for (UW c = 0; c < 256; c++) {
        UW p = next() & ~(0xFFu << shift);
        in[c] = out[c] = p | c << shift;
      }
      draw_dim(out, 256);
      for (UW c = 0; c < 256; c++) {
        char msg[64];
        snprintf(msg, sizeof msg, "channel shift %d value %u", shift,
                 (unsigned)c);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(dimmed_pixel(in[c]), out[c], msg);
      }
    }
  }
}

void test_dim_of_zero_pixels_touches_nothing(void) {
  UW px[4] = {0xFF010203, 0x04050607, 0x08090A0B, 0x0C0D0E0F};
  UW copy[4];
  memcpy(copy, px, sizeof px);
  draw_dim(px, 0);
  TEST_ASSERT_EQUAL_HEX32_ARRAY(copy, px, 4);
}

void test_dim_changes_only_the_first_n_pixels(void) {
  Canvas *c = &canvas;
  canvas_init(c, 40, 30);
  for (int i = 0; i < 40 * 30; i++) {
    c->fb[i] = next();
  }
  UW before[40 * 30];
  memcpy(before, c->fb, sizeof before);
  draw_dim(c->fb, 100);
  for (int i = 0; i < 40 * 30; i++) {
    TEST_ASSERT_EQUAL_HEX32(i < 100 ? dimmed_pixel(before[i]) : before[i],
                            c->fb[i]);
  }
  assert_guard_untouched(c, 40, 30);
}

// Each call lowers every non-zero channel by at least one, and by a factor of
// 7/8 or better, so 255 is below 1 after the k calls counted here.
void test_repeated_dimming_reaches_black_within_a_computed_bound(void) {
  int bound = 0;
  for (double v = 255; v >= 1; v *= 7.0 / 8) {
    bound++;
  }
  UW px = 0xFFFFFF;
  for (int calls = 0; calls < bound; calls++) {
    UW last = px;
    draw_dim(&px, 1);
    TEST_ASSERT_TRUE_MESSAGE(px < last || last == 0,
                             "a lit pixel must get darker");
  }
  TEST_ASSERT_EQUAL_HEX32(0, px);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_disc_inside_the_buffer_sets_exactly_the_pixels_within_r);
  RUN_TEST(test_disc_of_radius_zero_is_the_centre_pixel);
  RUN_TEST(test_disc_of_radius_zero_off_the_buffer_draws_nothing);
  RUN_TEST(test_negative_radius_draws_nothing);
  RUN_TEST(test_disc_partly_off_each_edge_is_clipped);
  RUN_TEST(test_disc_that_just_misses_or_just_touches_the_buffer);
  RUN_TEST(test_disc_wholly_off_the_buffer_draws_nothing);
  RUN_TEST(test_disc_at_the_largest_allowed_values_is_exact);
  RUN_TEST(test_disc_covering_the_whole_buffer_fills_it);
  RUN_TEST(test_random_discs_match_the_brute_force_reference);
  RUN_TEST(test_dim_gives_the_documented_values_for_a_channel);
  RUN_TEST(test_dim_darkens_each_channel_alone_and_clears_the_top_byte);
  RUN_TEST(test_dim_of_zero_pixels_touches_nothing);
  RUN_TEST(test_dim_changes_only_the_first_n_pixels);
  RUN_TEST(test_repeated_dimming_reaches_black_within_a_computed_bound);
  return UNITY_END();
}
