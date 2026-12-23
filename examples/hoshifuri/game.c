/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "game.h"

#define SEED_IF_ZERO 0x2545F491u
#define SPAWN_PERCENT 45
#define STAR_ONE_IN 4
#define STAR_POINTS 10
#define FLASH_FRAMES 4

// The same xorshift32 on the PC and on the target, so that a seed replays.
static UW next(Game *g) {
  UW x = g->rng;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  g->rng = x;
  return x;
}

static void clear_field(Game *g) {
  for (INT r = 0; r < GAME_H; r++) {
    for (INT c = 0; c < GAME_W; c++) {
      g->cell[r][c] = CELL_EMPTY;
    }
  }
}

static void start_round(Game *g) {
  clear_field(g);
  g->x = GAME_W / 2;
  g->lives = GAME_LIVES;
  g->score = 0;
  g->frames = 0;
  g->flash = 0;
  g->phase = PHASE_PLAY;
}

void game_init(Game *g, UW seed) {
  start_round(g);
  g->best = 0;
  g->rng = seed != 0 ? seed : SEED_IF_ZERO;
  g->phase = PHASE_TITLE;
}

UINT game_level(const Game *g) {
  UW level = 1 + g->score / GAME_LEVEL_SCORE;
  return level > GAME_MAX_LEVEL ? GAME_MAX_LEVEL : (UINT)level;
}

// Settles what is under the player and returns TRUE if that ended the round.
static BOOL touch(Game *g) {
  UB *c = &g->cell[GAME_H - 1][g->x];
  if (*c == CELL_STAR) {
    g->score += STAR_POINTS;
    *c = CELL_EMPTY;
  } else if (*c == CELL_ROCK) {
    *c = CELL_EMPTY;
    g->lives -= 1;
    g->flash = FLASH_FRAMES;
    if (g->lives <= 0) {
      g->phase = PHASE_OVER;
      if (g->score > g->best) {
        g->best = g->score;
      }
      return TRUE;
    }
  }
  return FALSE;
}

static void fall(Game *g) {
  for (INT c = 0; c < GAME_W; c++) {
    if (g->cell[GAME_H - 1][c] == CELL_ROCK) {
      g->score += 1;
    }
  }
  for (INT r = GAME_H - 1; r >= 1; r--) {
    for (INT c = 0; c < GAME_W; c++) {
      g->cell[r][c] = g->cell[r - 1][c];
    }
  }
  for (INT c = 0; c < GAME_W; c++) {
    g->cell[0][c] = CELL_EMPTY;
  }
  if (next(g) % 100 < SPAWN_PERCENT) {
    UW col = next(g) % GAME_W;
    g->cell[0][col] = (next(g) % STAR_ONE_IN == 0) ? CELL_STAR : CELL_ROCK;
  }
}

void game_step(Game *g, UINT in) {
  if (g->phase != PHASE_PLAY) {
    if (in & GAME_IN_START) {
      start_round(g);
    }
    return;
  }

  if (g->flash > 0) {
    g->flash -= 1;
  }

  UINT dir = in & (GAME_IN_LEFT | GAME_IN_RIGHT);
  if (dir == GAME_IN_LEFT && g->x > 0) {
    g->x -= 1;
  } else if (dir == GAME_IN_RIGHT && g->x < GAME_W - 1) {
    g->x += 1;
  }
  if (touch(g)) {
    return;
  }

  g->frames += 1;
  if (g->frames % ((GAME_MAX_LEVEL + 1) - game_level(g)) == 0) {
    fall(g);
  }
  touch(g);
}
