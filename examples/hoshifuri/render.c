/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "render.h"

typedef enum { COL_NONE, COL_ROCK, COL_STAR, COL_PLAYER, COL_HIT } Color;

static const char *const sgr[] = {"", "\033[31m", "\033[1;33m", "\033[1;36m",
                                  "\033[1;31m"};

// The frame is counted past cap but written only up to it, so that the caller
// gets the prefix that fits and the length check is in one place.
typedef struct {
  char *buf;
  UINT cap;
  UINT len;
  Color color;
} Out;

static void put(Out *o, char ch) {
  if (o->len < o->cap)
    o->buf[o->len] = ch;
  o->len++;
}

static void put_str(Out *o, const char *s) {
  for (; *s; s++)
    put(o, *s);
}

// Pads with spaces to width; a wider number is written in full.
static void put_uint(Out *o, UW v, int width) {
  char digits[10];
  int n = 0;
  do {
    digits[n++] = (char)('0' + v % 10);
    v /= 10;
  } while (v);
  for (int i = n; i < width; i++)
    put(o, ' ');
  while (n > 0)
    put(o, digits[--n]);
}

// Changing color goes through a reset: the bold of one color must not leak
// into the next.
static void put_colored(Out *o, char ch, Color color) {
  if (color != o->color) {
    if (o->color != COL_NONE)
      put_str(o, "\033[0m");
    put_str(o, sgr[color]);
    o->color = color;
  }
  put(o, ch);
}

static void begin_line(Out *o, int row) {
  put_str(o, "\033[");
  put_uint(o, (UW)row, 0);
  put_str(o, ";1H");
  o->color = COL_NONE;
}

static void end_line(Out *o) {
  put_str(o, "\033[0m\033[K");
  o->color = COL_NONE;
}

static void put_border(Out *o, int row) {
  begin_line(o, row);
  put(o, '+');
  for (int i = 0; i < 2 * GAME_W; i++)
    put(o, '-');
  put(o, '+');
  end_line(o);
}

static UINT str_len(const char *s) {
  UINT n = 0;
  while (s[n])
    n++;
  return n;
}

// The message shown over field row r, or 0 for none.
static const char *message_at(const Game *g, BOOL paused, int r) {
  switch (g->phase) {
  case PHASE_TITLE:
    if (r == GAME_H / 2 - 2)
      return "H O S H I F U R I";
    if (r == GAME_H / 2)
      return "catch * dodge @";
    if (r == GAME_H / 2 + 2)
      return "press SPACE";
    break;
  case PHASE_OVER:
    if (r == GAME_H / 2 - 1)
      return "GAME OVER";
    if (r == GAME_H / 2 + 1)
      return "press SPACE";
    break;
  case PHASE_PLAY:
    if (paused && r == GAME_H / 2)
      return "PAUSED";
    break;
  }
  return 0;
}

static void put_field_row(Out *o, const Game *g, BOOL paused, int r) {
  const char *msg = message_at(g, paused, r);
  UINT msg_len = msg ? str_len(msg) : 0;
  UINT msg_start = msg ? (2 * GAME_W - msg_len) / 2 : 0;

  begin_line(o, RENDER_TOP_ROW + 1 + r);
  put_colored(o, '|', COL_NONE);
  for (UINT i = 0; i < 2 * GAME_W; i++) {
    int c = (int)(i / 2);
    char ch = ' ';
    Color color = COL_NONE;
    if (msg && i >= msg_start && i < msg_start + msg_len) {
      ch = msg[i - msg_start];
    } else if (i % 2 == 0) {
      if (g->cell[r][c] == CELL_ROCK) {
        ch = '@';
        color = COL_ROCK;
      } else if (g->cell[r][c] == CELL_STAR) {
        ch = '*';
        color = COL_STAR;
      }
      if (g->phase == PHASE_PLAY && r == GAME_H - 1 && c == g->x) {
        ch = g->flash > 0 ? 'X' : 'A';
        color = g->flash > 0 ? COL_HIT : COL_PLAYER;
      }
    }
    put_colored(o, ch, color);
  }
  put_colored(o, '|', COL_NONE);
  end_line(o);
}

static void put_status(Out *o, const Game *g) {
  UW level = 1 + g->score / GAME_LEVEL_SCORE;
  if (level > GAME_MAX_LEVEL)
    level = GAME_MAX_LEVEL;
  begin_line(o, RENDER_TOP_ROW + GAME_H + 2);
  put_str(o, "SCORE ");
  put_uint(o, g->score, 5);
  put_str(o, "  BEST ");
  put_uint(o, g->best, 5);
  put_str(o, "  LIVES ");
  put_uint(o, g->lives > 0 ? (UW)g->lives : 0, 1);
  put_str(o, "  LV ");
  put_uint(o, level, 1);
  end_line(o);
}

UINT render_frame(const Game *g, BOOL paused, char *buf, UINT cap) {
  Out o = {buf, cap, 0, COL_NONE};
  put_border(&o, RENDER_TOP_ROW);
  for (int r = 0; r < GAME_H; r++)
    put_field_row(&o, g, paused, r);
  put_border(&o, RENDER_TOP_ROW + GAME_H + 1);
  put_status(&o, g);
  begin_line(&o, RENDER_TOP_ROW + GAME_H + 3);
  put_str(&o, "A/D or arrows: move  SPACE: start  P: pause  Q: quit");
  end_line(&o);
  return o.len < cap ? o.len : cap;
}
