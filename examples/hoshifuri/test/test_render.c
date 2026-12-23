/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <unity.h>

#include "game.h"
#include "render.h"

enum {
  T = RENDER_TOP_ROW,
  FW = GAME_W,
  FH = GAME_H,
  LAST_ROW = T + FH + 3, // The help line.
  ROWS = 32,
  COLS = 100
};

void setUp(void) {}
void tearDown(void) {}

/* A tiny terminal: it understands only the sequences the renderer may use and
 * counts anything else as an error, so that a stray byte fails the test. */

typedef struct {
  char ch;
  int fg;   // 0 for the default color, else the SGR code 31..36.
  int bold; // 0 or 1.
} Cell;

typedef struct {
  Cell cell[ROWS][COLS]; // 1-based: row 0 and column 0 are unused.
  int touched[ROWS];
  int errors;
} Term;

static void term_put(Term *t, int *row, int *col, char ch, int fg, int bold) {
  if (*row < 1 || *row >= ROWS || *col < 1 || *col >= COLS || ch < ' ' ||
      ch > '~') {
    t->errors++;
    return;
  }
  Cell *c = &t->cell[*row][*col];
  c->ch = ch;
  c->fg = fg;
  c->bold = bold;
  t->touched[*row] = 1;
  (*col)++;
}

static void term_run(Term *t, const char *p, UINT n) {
  memset(t, 0, sizeof *t);
  for (int r = 0; r < ROWS; r++)
    for (int c = 0; c < COLS; c++)
      t->cell[r][c].ch = ' ';
  int row = 1, col = 1, fg = 0, bold = 0;
  UINT i = 0;
  while (i < n) {
    if (p[i] != '\033') {
      term_put(t, &row, &col, p[i++], fg, bold);
      continue;
    }
    if (++i >= n || p[i] != '[') {
      t->errors++;
      return;
    }
    int param[4] = {0}, count = 0, digits = 0;
    for (i++; i < n && ((p[i] >= '0' && p[i] <= '9') || p[i] == ';'); i++) {
      if (p[i] == ';') {
        if (++count >= 4) {
          t->errors++;
          return;
        }
      } else {
        param[count] = param[count] * 10 + (p[i] - '0');
        digits = 1;
      }
    }
    if (i >= n) {
      t->errors++;
      return;
    }
    int nparam = digits ? count + 1 : 0;
    char final = p[i++];
    if (final == 'H') {
      row = nparam > 0 && param[0] ? param[0] : 1;
      col = nparam > 1 && param[1] ? param[1] : 1;
    } else if (final == 'K') {
      if (nparam != 0 || row < 1 || row >= ROWS) {
        t->errors++;
        continue;
      }
      for (int c = col; c < COLS; c++) {
        t->cell[row][c].ch = ' ';
        t->cell[row][c].fg = 0;
        t->cell[row][c].bold = 0;
      }
      t->touched[row] = 1;
    } else if (final == 'm') {
      if (nparam == 0)
        fg = bold = 0;
      for (int k = 0; k < nparam; k++) {
        if (param[k] == 0)
          fg = bold = 0;
        else if (param[k] == 1)
          bold = 1;
        else if (param[k] >= 31 && param[k] <= 36)
          fg = param[k];
        else
          t->errors++;
      }
    } else {
      t->errors++;
    }
  }
}

static char frame_buf[RENDER_CAP];

static UINT draw(Term *t, const Game *g, BOOL paused) {
  UINT n = render_frame(g, paused, frame_buf, sizeof frame_buf);
  TEST_ASSERT_TRUE(n <= sizeof frame_buf);
  term_run(t, frame_buf, n);
  return n;
}

static Game game_in(GamePhase phase) {
  Game g;
  memset(&g, 0, sizeof g);
  g.x = FW / 2;
  g.lives = GAME_LIVES;
  g.rng = 1;
  g.phase = (UB)phase;
  return g;
}

static uint32_t rng_state = 2463534242u;
static uint32_t next_random(void) {
  rng_state ^= rng_state << 13;
  rng_state ^= rng_state >> 17;
  rng_state ^= rng_state << 5;
  return rng_state;
}

// The text of terminal row r, from column 1, without trailing spaces.
static const char *row_text(const Term *t, int r) {
  static char s[COLS];
  for (int c = 1; c < COLS; c++)
    s[c - 1] = t->cell[r][c].ch;
  s[COLS - 1] = 0;
  for (int c = COLS - 2; c >= 0 && s[c] == ' '; c--)
    s[c] = 0;
  return s;
}

// The cell in field row fr (0-based) at interior column ic (0-based).
static const Cell *field_cell(const Term *t, int fr, int ic) {
  return &t->cell[T + 1 + fr][2 + ic];
}

static void expect_cell(const Cell *c, char ch, int fg, int bold,
                        const char *what) {
  char msg[128];
  snprintf(msg, sizeof msg, "%s: glyph", what);
  TEST_ASSERT_EQUAL_CHAR_MESSAGE(ch, c->ch, msg);
  snprintf(msg, sizeof msg, "%s: color", what);
  TEST_ASSERT_EQUAL_INT_MESSAGE(fg, c->fg, msg);
  snprintf(msg, sizeof msg, "%s: bold", what);
  TEST_ASSERT_EQUAL_INT_MESSAGE(bold, c->bold, msg);
}

static const char *const phase_name[] = {"TITLE", "PLAY", "OVER"};

/* ---- frame layout ---- */

void test_each_line_is_a_cursor_move_to_its_row_and_ends_with_reset_and_erase(
    void) {
  for (int phase = PHASE_TITLE; phase <= PHASE_OVER; phase++) {
    Game g = game_in((GamePhase)phase);
    g.cell[3][4] = CELL_ROCK;
    g.cell[FH - 1][2] = CELL_STAR;
    Term t;
    UINT n = draw(&t, &g, FALSE);
    TEST_ASSERT_TRUE_MESSAGE(n > 0, phase_name[phase]);

    int row = T;
    UINT i = 0;
    while (i < n) {
      char want[16];
      int k = snprintf(want, sizeof want, "\033[%d;1H", row);
      TEST_ASSERT_TRUE_MESSAGE(i + (UINT)k <= n &&
                                   !memcmp(frame_buf + i, want, (size_t)k),
                               phase_name[phase]);
      i += (UINT)k;
      UINT j = i;
      while (j + 3 <= n && memcmp(frame_buf + j, "\033[K", 3))
        j++;
      TEST_ASSERT_TRUE_MESSAGE(j + 3 <= n && j - i >= 4 &&
                                   !memcmp(frame_buf + j - 4, "\033[0m", 4),
                               phase_name[phase]);
      i = j + 3;
      row++;
    }
    TEST_ASSERT_EQUAL_INT_MESSAGE(LAST_ROW + 1, row, phase_name[phase]);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, t.errors, phase_name[phase]);
  }
}

void test_only_rows_top_to_help_are_written_and_row_1_is_left_alone(void) {
  for (int phase = PHASE_TITLE; phase <= PHASE_OVER; phase++) {
    Game g = game_in((GamePhase)phase);
    Term t;
    draw(&t, &g, TRUE);
    for (int r = 0; r < ROWS; r++)
      TEST_ASSERT_EQUAL_INT_MESSAGE(r >= T && r <= LAST_ROW, t.touched[r],
                                    phase_name[phase]);
  }
}

void test_the_field_is_framed_by_a_border_in_every_phase(void) {
  char edge[2 * FW + 3];
  edge[0] = '+';
  memset(edge + 1, '-', 2 * FW);
  edge[2 * FW + 1] = '+';
  edge[2 * FW + 2] = 0;

  for (int phase = PHASE_TITLE; phase <= PHASE_OVER; phase++) {
    Game g = game_in((GamePhase)phase);
    Term t;
    draw(&t, &g, FALSE);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(edge, row_text(&t, T), phase_name[phase]);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(edge, row_text(&t, T + FH + 1),
                                     phase_name[phase]);
    for (int fr = 0; fr < FH; fr++) {
      int row = T + 1 + fr;
      expect_cell(&t.cell[row][1], '|', 0, 0, "left bar");
      expect_cell(&t.cell[row][2 * FW + 2], '|', 0, 0, "right bar");
      TEST_ASSERT_EQUAL_INT_MESSAGE(2 * FW + 2, (int)strlen(row_text(&t, row)),
                                    "nothing right of the field");
    }
    for (int c = 1; c <= 2 * FW + 2; c++) {
      expect_cell(&t.cell[T][c], t.cell[T][c].ch, 0, 0, "top border");
      expect_cell(&t.cell[T + FH + 1][c], t.cell[T + FH + 1][c].ch, 0, 0,
                  "bottom border");
    }
  }
}

/* ---- field contents ---- */

void test_a_rock_is_drawn_red_at_its_cell(void) {
  static const int at[][2] = {
      {0, 0}, {5, 7}, {FH - 2, FW - 1}, {0, FW - 1}, {FH - 1, 3}};
  for (size_t i = 0; i < sizeof at / sizeof at[0]; i++) {
    Game g = game_in(PHASE_PLAY);
    g.cell[at[i][0]][at[i][1]] = CELL_ROCK;
    Term t;
    draw(&t, &g, FALSE);
    expect_cell(field_cell(&t, at[i][0], 2 * at[i][1]), '@', 31, 0, "rock");
    expect_cell(field_cell(&t, at[i][0], 2 * at[i][1] + 1), ' ', 0, 0,
                "space after the rock");
    int rocks = 0;
    for (int fr = 0; fr < FH; fr++)
      for (int ic = 0; ic < 2 * FW; ic++)
        rocks += field_cell(&t, fr, ic)->ch == '@';
    TEST_ASSERT_EQUAL_INT(1, rocks);
  }
}

void test_a_star_is_drawn_bold_yellow_at_its_cell(void) {
  static const int at[][2] = {
      {0, 0}, {5, 7}, {FH - 2, FW - 1}, {0, FW - 1}, {FH - 1, 3}};
  for (size_t i = 0; i < sizeof at / sizeof at[0]; i++) {
    Game g = game_in(PHASE_PLAY);
    g.cell[at[i][0]][at[i][1]] = CELL_STAR;
    Term t;
    draw(&t, &g, FALSE);
    expect_cell(field_cell(&t, at[i][0], 2 * at[i][1]), '*', 33, 1, "star");
    expect_cell(field_cell(&t, at[i][0], 2 * at[i][1] + 1), ' ', 0, 0,
                "space after the star");
    int stars = 0;
    for (int fr = 0; fr < FH; fr++)
      for (int ic = 0; ic < 2 * FW; ic++)
        stars += field_cell(&t, fr, ic)->ch == '*';
    TEST_ASSERT_EQUAL_INT(1, stars);
  }
}

void test_every_cell_of_a_random_field_shows_its_glyph_and_color(void) {
  for (int n = 0; n < 50; n++) {
    Game g = game_in(PHASE_PLAY);
    for (int r = 0; r < FH; r++)
      for (int c = 0; c < FW; c++)
        g.cell[r][c] = (UB)(next_random() % 3);
    g.x = (INT)(next_random() % FW);
    g.flash = (UB)(next_random() % 3);
    Term t;
    draw(&t, &g, FALSE);
    TEST_ASSERT_EQUAL_INT(0, t.errors);
    for (int r = 0; r < FH; r++)
      for (int c = 0; c < FW; c++) {
        char what[48];
        snprintf(what, sizeof what, "game %d cell (%d,%d)", n, r, c);
        char ch = ' ';
        int fg = 0, bold = 0;
        if (g.cell[r][c] == CELL_ROCK) {
          ch = '@';
          fg = 31;
        }
        if (g.cell[r][c] == CELL_STAR) {
          ch = '*';
          fg = 33;
          bold = 1;
        }
        if (r == FH - 1 && c == g.x) {
          ch = g.flash ? 'X' : 'A';
          fg = g.flash ? 31 : 36;
          bold = 1;
        }
        expect_cell(field_cell(&t, r, 2 * c), ch, fg, bold, what);
        expect_cell(field_cell(&t, r, 2 * c + 1), ' ', 0, 0, what);
      }
  }
}

void test_the_player_is_drawn_on_the_bottom_row_in_cyan_or_flashing_red(void) {
  static const int xs[] = {0, FW / 2, FW - 1};
  static const int flashes[] = {0, 1, 3};
  for (size_t i = 0; i < sizeof xs / sizeof xs[0]; i++)
    for (size_t j = 0; j < sizeof flashes / sizeof flashes[0]; j++) {
      Game g = game_in(PHASE_PLAY);
      g.x = xs[i];
      g.flash = (UB)flashes[j];
      Term t;
      draw(&t, &g, FALSE);
      expect_cell(field_cell(&t, FH - 1, 2 * xs[i]), flashes[j] ? 'X' : 'A',
                  flashes[j] ? 31 : 36, 1, "player");
    }
}

void test_the_player_covers_a_rock_in_its_cell(void) {
  Game g = game_in(PHASE_PLAY);
  g.x = 6;
  g.cell[FH - 1][6] = CELL_ROCK;
  Term t;
  draw(&t, &g, FALSE);
  expect_cell(field_cell(&t, FH - 1, 12), 'A', 36, 1, "player over rock");
}

void test_no_player_is_drawn_outside_play(void) {
  for (int phase = PHASE_TITLE; phase <= PHASE_OVER; phase += 2) {
    Game g = game_in((GamePhase)phase);
    g.x = 4;
    g.flash = 2;
    Term t;
    draw(&t, &g, FALSE);
    for (int ic = 0; ic < 2 * FW; ic++)
      expect_cell(field_cell(&t, FH - 1, ic), ' ', 0, 0, phase_name[phase]);
  }
}

/* ---- status and help lines ---- */

void test_the_status_line_shows_score_best_lives_and_level(void) {
  static const struct {
    UW score, best;
    INT lives;
    const char *line;
  } cases[] = {
      {0, 0, 3, "SCORE     0  BEST     0  LIVES 3  LV 1"},
      {49, 120, 2, "SCORE    49  BEST   120  LIVES 2  LV 1"},
      {50, 120, 2, "SCORE    50  BEST   120  LIVES 2  LV 2"},
      {100, 7, 1, "SCORE   100  BEST     7  LIVES 1  LV 3"},
      {199, 7, 1, "SCORE   199  BEST     7  LIVES 1  LV 4"},
      {200, 7, 1, "SCORE   200  BEST     7  LIVES 1  LV 5"},
      {1000, 99999, 0, "SCORE  1000  BEST 99999  LIVES 0  LV 5"},
      {123456, 1234567, 3, "SCORE 123456  BEST 1234567  LIVES 3  LV 5"},
  };
  for (int phase = PHASE_TITLE; phase <= PHASE_OVER; phase++)
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
      Game g = game_in((GamePhase)phase);
      g.score = cases[i].score;
      g.best = cases[i].best;
      g.lives = cases[i].lives;
      Term t;
      draw(&t, &g, FALSE);
      TEST_ASSERT_EQUAL_STRING_MESSAGE(cases[i].line, row_text(&t, T + FH + 2),
                                       cases[i].line);
    }
}

void test_the_help_line_lists_the_keys_in_every_phase(void) {
  for (int phase = PHASE_TITLE; phase <= PHASE_OVER; phase++) {
    Game g = game_in((GamePhase)phase);
    Term t;
    draw(&t, &g, FALSE);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(
        "A/D or arrows: move  SPACE: start  P: pause  Q: quit",
        row_text(&t, T + FH + 3), phase_name[phase]);
  }
}

/* ---- messages ---- */

typedef struct {
  GamePhase phase;
  BOOL paused;
  struct {
    int row;
    const char *text;
  } msg[3];
} MessageCase;

static const MessageCase message_cases[] = {
    {PHASE_TITLE,
     FALSE,
     {{FH / 2 - 2, "H O S H I F U R I"},
      {FH / 2, "catch * dodge @"},
      {FH / 2 + 2, "press SPACE"}}},
    {PHASE_TITLE,
     TRUE,
     {{FH / 2 - 2, "H O S H I F U R I"},
      {FH / 2, "catch * dodge @"},
      {FH / 2 + 2, "press SPACE"}}},
    {PHASE_OVER,
     FALSE,
     {{FH / 2 - 1, "GAME OVER"}, {FH / 2 + 1, "press SPACE"}}},
    {PHASE_OVER,
     TRUE,
     {{FH / 2 - 1, "GAME OVER"}, {FH / 2 + 1, "press SPACE"}}},
    {PHASE_PLAY, TRUE, {{FH / 2, "PAUSED"}}},
    {PHASE_PLAY, FALSE, {{0}}},
};

// A message replaces what the field shows under it, even a rock, in the
// default color, and leaves every other cell of the field as it was.
void test_a_message_is_centered_over_the_field_and_covers_what_is_under_it(
    void) {
  for (size_t i = 0; i < sizeof message_cases / sizeof message_cases[0]; i++)
    for (int fill = CELL_EMPTY; fill <= CELL_ROCK; fill++) {
      const MessageCase *mc = &message_cases[i];
      char what[64];
      snprintf(what, sizeof what, "case %u fill %d", (unsigned)i, fill);

      Game g = game_in(mc->phase);
      memset(g.cell, fill, sizeof g.cell);
      Term t;
      draw(&t, &g, mc->paused);
      TEST_ASSERT_EQUAL_INT_MESSAGE(0, t.errors, what);

      // The player's row is checked by its own tests.
      for (int fr = 0; fr < FH - 1; fr++) {
        const char *text = NULL;
        for (int k = 0; k < 3; k++)
          if (mc->msg[k].text && mc->msg[k].row == fr)
            text = mc->msg[k].text;
        int start = text ? (2 * FW - (int)strlen(text)) / 2 : 0;
        int len = text ? (int)strlen(text) : 0;
        for (int ic = 0; ic < 2 * FW; ic++) {
          const Cell *c = field_cell(&t, fr, ic);
          if (ic >= start && ic < start + len) {
            TEST_ASSERT_EQUAL_CHAR_MESSAGE(text[ic - start], c->ch, what);
            TEST_ASSERT_EQUAL_INT_MESSAGE(0, c->fg, what);
          } else if (ic % 2 == 0 && fill == CELL_ROCK) {
            expect_cell(c, '@', 31, 0, what);
          } else {
            expect_cell(c, ' ', 0, 0, what);
          }
        }
      }
    }
}

void test_paused_shows_only_in_play(void) {
  for (int phase = PHASE_TITLE; phase <= PHASE_OVER; phase++)
    for (int paused = 0; paused <= 1; paused++) {
      Game g = game_in((GamePhase)phase);
      Term t;
      draw(&t, &g, (BOOL)paused);
      int found = 0;
      for (int r = 1; r < ROWS; r++)
        found |= strstr(row_text(&t, r), "PAUSED") != NULL;
      TEST_ASSERT_EQUAL_INT_MESSAGE(phase == PHASE_PLAY && paused, found,
                                    phase_name[phase]);
    }
}

/* ---- capacity ---- */

void test_the_worst_case_field_fits_in_render_cap_whole(void) {
  for (int phase = PHASE_TITLE; phase <= PHASE_OVER; phase++) {
    Game g = game_in((GamePhase)phase);
    for (int r = 0; r < FH; r++)
      for (int c = 0; c < FW; c++)
        g.cell[r][c] = (UB)((r + c) % 2 ? CELL_ROCK : CELL_STAR);
    g.flash = 9;
    g.score = 0xFFFFFFFFu;
    g.best = 0xFFFFFFFFu;
    Term t;
    UINT n = draw(&t, &g, TRUE);
    TEST_ASSERT_TRUE_MESSAGE(n < RENDER_CAP, phase_name[phase]);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, t.errors, phase_name[phase]);
    for (int fr = 0; fr < FH; fr++) {
      expect_cell(&t.cell[T + 1 + fr][1], '|', 0, 0, "left bar");
      expect_cell(&t.cell[T + 1 + fr][2 * FW + 2], '|', 0, 0, "right bar");
    }
    TEST_ASSERT_EQUAL_STRING_MESSAGE(
        "A/D or arrows: move  SPACE: start  P: pause  Q: quit",
        row_text(&t, T + FH + 3), phase_name[phase]);
  }
}

// Whatever the cap, the frame is a prefix of the full frame and no byte past
// the cap is touched. The heap buffer is exactly cap + 1 bytes, so ASan sees an
// overrun as well as the guard byte.
void test_a_small_cap_writes_exactly_cap_bytes_of_the_frame_and_nothing_more(
    void) {
  Game g = game_in(PHASE_PLAY);
  for (int r = 0; r < FH; r++)
    for (int c = 0; c < FW; c++)
      g.cell[r][c] = (UB)((r * 7 + c * 3) % 3);
  static char full[RENDER_CAP];
  UINT total = render_frame(&g, TRUE, full, sizeof full);
  TEST_ASSERT_TRUE(total > 0 && total < RENDER_CAP);

  for (UINT cap = 0; cap <= total + 2; cap++) {
    unsigned char *buf = malloc(cap + 1);
    TEST_ASSERT_NOT_NULL(buf);
    memset(buf, 0xA5, cap + 1);
    UINT n = render_frame(&g, TRUE, (char *)buf, cap);
    UINT want = cap < total ? cap : total;
    char msg[32];
    snprintf(msg, sizeof msg, "cap %u", (unsigned)cap);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(want, n, msg);
    if (want)
      TEST_ASSERT_EQUAL_MEMORY_MESSAGE(full, buf, want, msg);
    for (UINT i = want; i <= cap; i++)
      TEST_ASSERT_EQUAL_HEX8_MESSAGE(0xA5, buf[i], msg);
    free(buf);
  }
}

void test_the_output_never_contains_a_nul(void) {
  for (int n = 0; n < 60; n++) {
    Game g = game_in((GamePhase)(n % 3));
    for (int r = 0; r < FH; r++)
      for (int c = 0; c < FW; c++)
        g.cell[r][c] = (UB)(next_random() % 3);
    g.x = (INT)(next_random() % FW);
    g.flash = (UB)(next_random() % 2);
    g.score = next_random() % 1000;
    UINT len = render_frame(&g, (BOOL)(n % 2), frame_buf, sizeof frame_buf);
    TEST_ASSERT_TRUE(len > 0);
    TEST_ASSERT_NULL(memchr(frame_buf, 0, len));
  }
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(
      test_each_line_is_a_cursor_move_to_its_row_and_ends_with_reset_and_erase);
  RUN_TEST(test_only_rows_top_to_help_are_written_and_row_1_is_left_alone);
  RUN_TEST(test_the_field_is_framed_by_a_border_in_every_phase);
  RUN_TEST(test_a_rock_is_drawn_red_at_its_cell);
  RUN_TEST(test_a_star_is_drawn_bold_yellow_at_its_cell);
  RUN_TEST(test_every_cell_of_a_random_field_shows_its_glyph_and_color);
  RUN_TEST(test_the_player_is_drawn_on_the_bottom_row_in_cyan_or_flashing_red);
  RUN_TEST(test_the_player_covers_a_rock_in_its_cell);
  RUN_TEST(test_no_player_is_drawn_outside_play);
  RUN_TEST(test_the_status_line_shows_score_best_lives_and_level);
  RUN_TEST(test_the_help_line_lists_the_keys_in_every_phase);
  RUN_TEST(
      test_a_message_is_centered_over_the_field_and_covers_what_is_under_it);
  RUN_TEST(test_paused_shows_only_in_play);
  RUN_TEST(test_the_worst_case_field_fits_in_render_cap_whole);
  RUN_TEST(
      test_a_small_cap_writes_exactly_cap_bytes_of_the_frame_and_nothing_more);
  RUN_TEST(test_the_output_never_contains_a_nul);
  return UNITY_END();
}
