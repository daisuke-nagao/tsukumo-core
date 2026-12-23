/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A1D3E9_F263_7493_A7F5_68B5A2BCF9B6
#define UUID_01A1D3E9_F263_7493_A7F5_68B5A2BCF9B6

#include <tk/typedef.h>

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

// The rules of HOSHIFURI, a falling-objects game: rocks and stars fall down a
// field, the player moves along its bottom row, catches stars and dodges
// rocks. The rules know nothing of the kernel or the terminal, so that the PC
// tests can run them.

enum {
  GAME_W = 20,          // Columns of the field.
  GAME_H = 16,          // Rows of the field. The player is on row GAME_H - 1.
  GAME_LIVES = 3,       // Lives at the start of a round.
  GAME_MAX_LEVEL = 5,   // game_level() never exceeds this.
  GAME_LEVEL_SCORE = 50 // Points from one level to the next.
};

typedef enum { CELL_EMPTY = 0, CELL_ROCK, CELL_STAR } GameCell;

typedef enum { PHASE_TITLE = 0, PHASE_PLAY, PHASE_OVER } GamePhase;

// The input of one frame, as bits. Several may be set at once.
enum {
  GAME_IN_LEFT = 1u << 0,
  GAME_IN_RIGHT = 1u << 1,
  GAME_IN_START = 1u << 2
};

typedef struct {
  UB cell[GAME_H][GAME_W]; // GameCell values; row 0 is the top.
  INT x;                   // Column of the player, 0 to GAME_W - 1.
  INT lives;
  UW score;
  UW best;   // Highest score of a finished round since game_init().
  UW frames; // Play steps since the round started, but for one that ends it
             // by a hit before the fall.
  UW rng;    // xorshift32 state, never 0.
  UB phase;  // GamePhase.
  UB flash;  // Frames left of the flash that shows a hit.
} Game;

/// Puts g in PHASE_TITLE with an empty field, the player in column GAME_W / 2,
/// GAME_LIVES lives, every counter 0, and the random state seeded from seed
/// (a seed of 0 is replaced by a fixed nonzero value).
void game_init(Game *g, UW seed);

/// Advances g by one frame with the input bits in.
void game_step(Game *g, UINT in);

/// Returns the level of the round, 1 to GAME_MAX_LEVEL: 1 + score /
/// GAME_LEVEL_SCORE, capped. A higher level makes things fall faster.
UINT game_level(const Game *g);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A1D3E9_F263_7493_A7F5_68B5A2BCF9B6 */
