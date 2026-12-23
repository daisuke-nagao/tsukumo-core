/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unity.h>

#include "game.h"

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define BOTTOM (GAME_H - 1)
#define SEED_ZERO_REPLACEMENT 0x2545F491u

static Game g;

void setUp(void) {}
void tearDown(void) {}

// A round in progress on an empty field, the player in the middle.
static void playing(UW seed) {
  game_init(&g, seed);
  g.phase = PHASE_PLAY;
}

// Steps that fall on the next call (the interval is 5 at level 1).
static void next_step_falls(void) { g.frames = 4; }

static void assert_field_empty(void) {
  for (int r = 0; r < GAME_H; r++)
    for (int c = 0; c < GAME_W; c++)
      TEST_ASSERT_EQUAL_INT_MESSAGE(CELL_EMPTY, g.cell[r][c], "field cell");
}

static uint32_t xorshift32(uint32_t x) {
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  return x;
}

// Row of the lowest object in column 0, which a marker rock placed there
// stays, because everything spawned later enters above it.
static int marker_row(void) {
  for (int r = GAME_H - 1; r >= 0; r--)
    if (g.cell[r][0] != CELL_EMPTY)
      return r;
  return -1;
}

void test_init_makes_an_empty_title_screen_with_full_lives(void) {
  memset(&g, 0xA5, sizeof g);
  game_init(&g, 1234);
  assert_field_empty();
  TEST_ASSERT_EQUAL_INT(GAME_W / 2, g.x);
  TEST_ASSERT_EQUAL_INT(GAME_LIVES, g.lives);
  TEST_ASSERT_EQUAL_UINT32(0, g.score);
  TEST_ASSERT_EQUAL_UINT32(0, g.best);
  TEST_ASSERT_EQUAL_UINT32(0, g.frames);
  TEST_ASSERT_EQUAL_UINT8(0, g.flash);
  TEST_ASSERT_EQUAL_UINT8(PHASE_TITLE, g.phase);
  TEST_ASSERT_EQUAL_UINT32(1234, g.rng);
}

void test_init_replaces_a_zero_seed_so_the_rng_never_sticks_at_zero(void) {
  game_init(&g, 0);
  TEST_ASSERT_EQUAL_UINT32(SEED_ZERO_REPLACEMENT, g.rng);
}

// Dirties g the way a finished round would, in the given phase.
static void dirty(GamePhase phase) {
  playing(777);
  g.cell[3][4] = CELL_ROCK;
  g.cell[BOTTOM][0] = CELL_STAR;
  g.x = 3;
  g.lives = 1;
  g.score = 99;
  g.best = 40;
  g.frames = 7;
  g.flash = 2;
  g.phase = phase;
}

void test_start_begins_a_round_from_title_or_over_and_keeps_best_and_rng(void) {
  static const GamePhase phases[] = {PHASE_TITLE, PHASE_OVER};
  for (size_t i = 0; i < COUNT(phases); i++) {
    dirty(phases[i]);
    game_step(&g, GAME_IN_START | GAME_IN_LEFT);
    assert_field_empty();
    TEST_ASSERT_EQUAL_INT(GAME_W / 2, g.x);
    TEST_ASSERT_EQUAL_INT(GAME_LIVES, g.lives);
    TEST_ASSERT_EQUAL_UINT32(0, g.score);
    TEST_ASSERT_EQUAL_UINT32(0, g.frames);
    TEST_ASSERT_EQUAL_UINT8(0, g.flash);
    TEST_ASSERT_EQUAL_UINT8(PHASE_PLAY, g.phase);
    TEST_ASSERT_EQUAL_UINT32(40, g.best);
    TEST_ASSERT_EQUAL_UINT32(777, g.rng);
  }
}

void test_title_and_over_ignore_everything_but_start(void) {
  static const GamePhase phases[] = {PHASE_TITLE, PHASE_OVER};
  for (size_t i = 0; i < COUNT(phases); i++) {
    dirty(phases[i]);
    Game before;
    memcpy(&before, &g, sizeof g);
    game_step(&g, GAME_IN_LEFT | GAME_IN_RIGHT);
    game_step(&g, GAME_IN_LEFT);
    game_step(&g, 0);
    TEST_ASSERT_EQUAL_MEMORY(&before, &g, sizeof g);
  }
}

void test_the_player_moves_one_column_stops_at_the_walls_and_ignores_start(
    void) {
  static const struct {
    INT x;
    UINT in;
    INT want;
  } cases[] = {
      {5, GAME_IN_LEFT, 4},
      {5, GAME_IN_RIGHT, 6},
      {5, GAME_IN_LEFT | GAME_IN_RIGHT, 5},
      {5, 0, 5},
      {5, GAME_IN_START, 5},
      {0, GAME_IN_LEFT, 0},
      {GAME_W - 1, GAME_IN_RIGHT, GAME_W - 1},
      {0, GAME_IN_RIGHT, 1},
      {GAME_W - 1, GAME_IN_LEFT, GAME_W - 2},
  };
  for (size_t i = 0; i < COUNT(cases); i++) {
    playing(1);
    g.x = cases[i].x;
    game_step(&g, cases[i].in);
    char msg[32];
    snprintf(msg, sizeof msg, "case #%zu", i);
    TEST_ASSERT_EQUAL_INT_MESSAGE(cases[i].want, g.x, msg);
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(PHASE_PLAY, g.phase, msg);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(1, g.frames, msg);
  }
}

void test_moving_onto_a_star_catches_it_for_ten_points(void) {
  playing(1);
  g.cell[BOTTOM][g.x + 1] = CELL_STAR;
  game_step(&g, GAME_IN_RIGHT);
  TEST_ASSERT_EQUAL_UINT32(10, g.score);
  TEST_ASSERT_EQUAL_UINT8(CELL_EMPTY, g.cell[BOTTOM][g.x]);
  TEST_ASSERT_EQUAL_INT(GAME_LIVES, g.lives);
}

void test_a_star_that_falls_onto_the_player_is_caught(void) {
  playing(1);
  g.cell[BOTTOM - 1][g.x] = CELL_STAR;
  next_step_falls();
  game_step(&g, 0);
  TEST_ASSERT_EQUAL_UINT32(10, g.score);
  TEST_ASSERT_EQUAL_UINT8(CELL_EMPTY, g.cell[BOTTOM][g.x]);
}

// Only the last life ends the step early: a hit that leaves lives still lets
// the field fall in the same step.
void test_moving_onto_a_rock_costs_a_life_flashes_and_the_step_goes_on(void) {
  playing(1);
  g.cell[BOTTOM][g.x - 1] = CELL_ROCK;
  g.cell[0][0] = CELL_ROCK; // Marker: falls one row if the step goes on.
  next_step_falls();
  game_step(&g, GAME_IN_LEFT);
  TEST_ASSERT_EQUAL_INT(GAME_LIVES - 1, g.lives);
  TEST_ASSERT_EQUAL_UINT8(4, g.flash);
  TEST_ASSERT_EQUAL_UINT8(CELL_EMPTY, g.cell[BOTTOM][g.x]);
  TEST_ASSERT_EQUAL_UINT32(0, g.score);
  TEST_ASSERT_EQUAL_UINT8(PHASE_PLAY, g.phase);
  TEST_ASSERT_EQUAL_UINT32(5, g.frames);
  TEST_ASSERT_EQUAL_INT(1, marker_row());
}

void test_a_rock_that_falls_on_the_player_costs_a_life_and_flashes(void) {
  playing(1);
  g.cell[BOTTOM - 1][g.x] = CELL_ROCK;
  next_step_falls();
  game_step(&g, 0);
  TEST_ASSERT_EQUAL_INT(GAME_LIVES - 1, g.lives);
  TEST_ASSERT_EQUAL_UINT8(4, g.flash);
  TEST_ASSERT_EQUAL_UINT8(CELL_EMPTY, g.cell[BOTTOM][g.x]);
  TEST_ASSERT_EQUAL_UINT32(0, g.score);
  TEST_ASSERT_EQUAL_UINT8(PHASE_PLAY, g.phase);
}

void test_the_flash_counts_down_one_per_play_step(void) {
  playing(1);
  g.flash = 4;
  game_step(&g, 0);
  TEST_ASSERT_EQUAL_UINT8(3, g.flash);
  game_step(&g, 0);
  game_step(&g, 0);
  game_step(&g, 0);
  game_step(&g, 0);
  TEST_ASSERT_EQUAL_UINT8(0, g.flash);
}

void test_each_rock_that_leaves_the_bottom_row_scores_one_and_a_star_none(
    void) {
  playing(1);
  g.x = 10;
  g.cell[BOTTOM][0] = CELL_ROCK;
  g.cell[BOTTOM][1] = CELL_STAR;
  g.cell[BOTTOM][2] = CELL_ROCK;
  next_step_falls();
  game_step(&g, 0);
  TEST_ASSERT_EQUAL_UINT32(2, g.score);
  TEST_ASSERT_EQUAL_INT(GAME_LIVES, g.lives);
  TEST_ASSERT_EQUAL_UINT8(CELL_EMPTY, g.cell[BOTTOM][0]);
  TEST_ASSERT_EQUAL_UINT8(CELL_EMPTY, g.cell[BOTTOM][1]);
  TEST_ASSERT_EQUAL_UINT8(CELL_EMPTY, g.cell[BOTTOM][2]);
}

void test_a_fall_moves_every_row_down_by_one(void) {
  playing(1);
  g.x = 10;
  g.cell[2][3] = CELL_ROCK;
  g.cell[7][8] = CELL_STAR;
  next_step_falls();
  game_step(&g, 0);
  TEST_ASSERT_EQUAL_UINT8(CELL_ROCK, g.cell[3][3]);
  TEST_ASSERT_EQUAL_UINT8(CELL_STAR, g.cell[8][8]);
  TEST_ASSERT_EQUAL_UINT8(CELL_EMPTY, g.cell[2][3]);
  TEST_ASSERT_EQUAL_UINT8(CELL_EMPTY, g.cell[7][8]);
}

void test_the_field_falls_exactly_every_interval_steps_and_faster_per_level(
    void) {
  static const struct {
    UW score;
    int interval;
  } cases[] = {{0, 5},   {49, 5},  {50, 4},  {99, 4},  {100, 3},
               {150, 2}, {200, 1}, {250, 1}, {9999, 1}};
  for (size_t i = 0; i < COUNT(cases); i++) {
    playing(99);
    g.x = 10;
    g.score = cases[i].score;
    g.cell[0][0] = CELL_ROCK;
    for (int step = 1; step <= 10; step++) {
      game_step(&g, 0);
      char msg[48];
      snprintf(msg, sizeof msg, "score %u, step %d", (unsigned)cases[i].score,
               step);
      TEST_ASSERT_EQUAL_INT_MESSAGE(step / cases[i].interval, marker_row(),
                                    msg);
    }
  }
}

void test_the_interval_follows_the_level_reached_by_this_steps_move(void) {
  playing(1);
  g.score = 49; // Level 1 (interval 5) until the star below makes it 59.
  g.cell[BOTTOM][g.x + 1] = CELL_STAR;
  g.cell[5][0] = CELL_ROCK;
  g.frames = 3; // Falls at frame 4 only on level 2 or higher.
  game_step(&g, GAME_IN_RIGHT);
  TEST_ASSERT_EQUAL_UINT32(59, g.score);
  TEST_ASSERT_EQUAL_UINT8(CELL_ROCK, g.cell[6][0]);
}

void test_the_last_life_ends_the_round_keeps_the_higher_best_and_skips_the_fall(
    void) {
  static const struct {
    UW score;
    UW best;
    UW want_best;
  } cases[] = {{30, 10, 30}, {30, 100, 100}};
  for (size_t i = 0; i < COUNT(cases); i++) {
    playing(1);
    g.lives = 1;
    g.score = cases[i].score;
    g.best = cases[i].best;
    g.cell[BOTTOM][g.x + 1] = CELL_ROCK;
    g.cell[5][0] = CELL_ROCK;
    next_step_falls();
    game_step(&g, GAME_IN_RIGHT);
    TEST_ASSERT_EQUAL_UINT8(PHASE_OVER, g.phase);
    TEST_ASSERT_EQUAL_INT(0, g.lives);
    TEST_ASSERT_EQUAL_UINT32(cases[i].want_best, g.best);
    TEST_ASSERT_EQUAL_UINT8(CELL_ROCK, g.cell[5][0]);
    TEST_ASSERT_EQUAL_UINT32(4, g.frames);
  }
}

void test_a_fatal_rock_that_arrives_by_the_fall_counts_the_points_of_that_fall(
    void) {
  playing(1);
  g.lives = 1;
  g.score = 5;
  g.cell[BOTTOM - 1][g.x] = CELL_ROCK;
  g.cell[BOTTOM][0] = CELL_ROCK; // Dodged by the same fall: one more point.
  next_step_falls();
  game_step(&g, 0);
  TEST_ASSERT_EQUAL_UINT8(PHASE_OVER, g.phase);
  TEST_ASSERT_EQUAL_UINT32(6, g.score);
  TEST_ASSERT_EQUAL_UINT32(6, g.best);
}

void test_a_finished_round_stays_over_until_start(void) {
  playing(1);
  g.lives = 1;
  g.cell[BOTTOM][g.x + 1] = CELL_ROCK;
  game_step(&g, GAME_IN_RIGHT);
  TEST_ASSERT_EQUAL_UINT8(PHASE_OVER, g.phase);
  game_step(&g, 0);
  TEST_ASSERT_EQUAL_UINT8(PHASE_OVER, g.phase);
  game_step(&g, GAME_IN_START);
  TEST_ASSERT_EQUAL_UINT8(PHASE_PLAY, g.phase);
}

void test_steps_without_a_fall_do_not_draw_random_numbers(void) {
  playing(4321);
  game_step(&g, 0);
  TEST_ASSERT_EQUAL_UINT32(4321, g.rng);
  assert_field_empty();
}

void test_a_fall_spawns_by_the_documented_sequence_of_random_draws(void) {
  int none = 0, rocks = 0, stars = 0;
  for (uint32_t seed = 1; seed <= 300; seed++) {
    playing(seed);
    g.x = 10;
    next_step_falls();
    game_step(&g, 0);

    uint32_t r = xorshift32(seed);
    int col = -1;
    GameCell kind = CELL_EMPTY;
    if (r % 100 < 45) {
      r = xorshift32(r);
      col = (int)(r % GAME_W);
      r = xorshift32(r);
      kind = (r % 4 == 0) ? CELL_STAR : CELL_ROCK;
    }
    if (kind == CELL_EMPTY)
      none++;
    else if (kind == CELL_ROCK)
      rocks++;
    else
      stars++;

    char msg[32];
    snprintf(msg, sizeof msg, "seed %u", (unsigned)seed);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(r, g.rng, msg);
    for (int c = 0; c < GAME_W; c++)
      TEST_ASSERT_EQUAL_UINT8_MESSAGE(c == col ? kind : CELL_EMPTY,
                                      g.cell[0][c], msg);
    for (int row = 1; row < GAME_H; row++)
      for (int c = 0; c < GAME_W; c++)
        TEST_ASSERT_EQUAL_UINT8_MESSAGE(CELL_EMPTY, g.cell[row][c], msg);
  }
  // The seeds must exercise every branch, or the loop proves little.
  TEST_ASSERT_GREATER_THAN_INT(0, none);
  TEST_ASSERT_GREATER_THAN_INT(0, rocks);
  TEST_ASSERT_GREATER_THAN_INT(0, stars);
}

void test_the_level_rises_every_fifty_points_up_to_the_cap(void) {
  static const struct {
    UW score;
    UINT level;
  } cases[] = {{0, 1},   {49, 1},     {50, 2},         {149, 3},
               {150, 4}, {199, 4},    {200, 5},        {249, 5},
               {250, 5}, {100000, 5}, {0xFFFFFFFFu, 5}};
  for (size_t i = 0; i < COUNT(cases); i++) {
    game_init(&g, 1);
    g.score = cases[i].score;
    char msg[32];
    snprintf(msg, sizeof msg, "score %u", (unsigned)cases[i].score);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(cases[i].level, game_level(&g), msg);
  }
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_init_makes_an_empty_title_screen_with_full_lives);
  RUN_TEST(test_init_replaces_a_zero_seed_so_the_rng_never_sticks_at_zero);
  RUN_TEST(test_start_begins_a_round_from_title_or_over_and_keeps_best_and_rng);
  RUN_TEST(test_title_and_over_ignore_everything_but_start);
  RUN_TEST(
      test_the_player_moves_one_column_stops_at_the_walls_and_ignores_start);
  RUN_TEST(test_moving_onto_a_star_catches_it_for_ten_points);
  RUN_TEST(test_a_star_that_falls_onto_the_player_is_caught);
  RUN_TEST(test_moving_onto_a_rock_costs_a_life_flashes_and_the_step_goes_on);
  RUN_TEST(test_a_rock_that_falls_on_the_player_costs_a_life_and_flashes);
  RUN_TEST(test_the_flash_counts_down_one_per_play_step);
  RUN_TEST(
      test_each_rock_that_leaves_the_bottom_row_scores_one_and_a_star_none);
  RUN_TEST(test_a_fall_moves_every_row_down_by_one);
  RUN_TEST(
      test_the_field_falls_exactly_every_interval_steps_and_faster_per_level);
  RUN_TEST(test_the_interval_follows_the_level_reached_by_this_steps_move);
  RUN_TEST(
      test_the_last_life_ends_the_round_keeps_the_higher_best_and_skips_the_fall);
  RUN_TEST(
      test_a_fatal_rock_that_arrives_by_the_fall_counts_the_points_of_that_fall);
  RUN_TEST(test_a_finished_round_stays_over_until_start);
  RUN_TEST(test_steps_without_a_fall_do_not_draw_random_numbers);
  RUN_TEST(test_a_fall_spawns_by_the_documented_sequence_of_random_draws);
  RUN_TEST(test_the_level_rises_every_fifty_points_up_to_the_cap);
  return UNITY_END();
}
