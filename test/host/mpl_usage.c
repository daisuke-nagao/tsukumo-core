/*
 * SPDX-FileCopyrightText: 2027 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Prints how large a pool the method of TKM_MPL_ALLOCATOR needs, as a
// percentage of the bytes that the blocks held at the peak. Not a test: the
// figures are in docs/developer/notes/allocator-comparison.md. For each pattern
// of sizes and each seed it looks by halving, down to 64 bytes, for the
// smallest pool in which a fixed series of random calls never fails.

#include <stdio.h>
#include <stdlib.h>

#include "mpl_allocator.h"

enum { LIVE = 48, CALLS = 20000, SEEDS = 10, LARGEST_POOL = 1 << 20 };

static _Alignas(16) UB s_buffer[LARGEST_POOL];
static UW s_random;
static UW s_peak;

static UW next_random(void) {
  s_random ^= s_random << 13;
  s_random ^= s_random >> 17;
  s_random ^= s_random << 5;
  return s_random;
}

static UW any_8_to_128(void) { return 8 + next_random() % 121; }
static UW messages(void) {
  const UW kind = next_random() % 100;
  return kind < 80   ? 16 + next_random() % 49
         : kind < 95 ? 256 + next_random() % 345
                     : 1536;
}
static UW powers_of_2(void) { return 32U << next_random() % 6; }
static UW powers_of_2_less_8(void) { return powers_of_2() - 8; }
static UW any_8_to_2048(void) { return 8 + next_random() % 2041; }
static UW always_48(void) { return 48; }

static BOOL calls_never_fail(SZ mplsz, UW (*next_size)(void), UW seed) {
  if (tkmc_mpl_max_block(mplsz) == 0) {
    return FALSE;
  }
  MPLCB pool = {.mplsz = mplsz, .bufptr = s_buffer};
  tkmc_mpl_make(&pool);
  void *blks[LIVE] = {0};
  UW sizes[LIVE];
  UW live = 0;
  s_random = seed;
  s_peak = 0;
  for (UINT i = 0; i < CALLS; ++i) {
    const UW k = next_random() % LIVE;
    if (blks[k] != NULL) {
      if (!tkmc_mpl_give(&pool, blks[k])) {
        abort(); // The pool would seem to need more than it does.
      }
      blks[k] = NULL;
      live -= sizes[k];
      continue;
    }
    sizes[k] = next_size();
    if ((SZ)sizes[k] > tkmc_mpl_max_block(mplsz)) {
      return FALSE;
    }
    blks[k] = tkmc_mpl_take(&pool, (SZ)sizes[k]);
    if (blks[k] == NULL) {
      return FALSE;
    }
    live += sizes[k];
    s_peak = live > s_peak ? live : s_peak;
  }
  return TRUE;
}

static void measure(const char *name, UW (*next_size)(void)) {
  double sum = 0;
  double sum_of_peaks = 0;
  double worst = 0;
  for (UW seed = 1; seed <= SEEDS; ++seed) {
    const UW start = (seed * 2654435761U) | 1;
    SZ fails = 0;
    SZ works = LARGEST_POOL;
    while (works - fails > 64) {
      const SZ middle = (fails + works) / 2 / 8 * 8;
      if (calls_never_fail(middle, next_size, start)) {
        works = middle;
      } else {
        fails = middle;
      }
    }
    if (!calls_never_fail(works, next_size, start)) {
      abort(); // No pool was large enough, so s_peak is not the peak.
    }
    const double percent = 100.0 * works / s_peak;
    sum += percent;
    sum_of_peaks += s_peak;
    worst = percent > worst ? percent : worst;
  }
  printf("  %-20s %5.0f %4.0f %4.0f\n", name, sum_of_peaks / SEEDS, sum / SEEDS,
         worst);
}

int main(void) {
  printf("TKM_MPL_ALLOCATOR %d: mean peak of live bytes, and pool / peak in "
         "%%, mean and worst of %d seeds\n",
         TKM_MPL_ALLOCATOR, SEEDS);
  measure("any-8-to-128", any_8_to_128);
  measure("messages", messages);
  measure("powers-of-2", powers_of_2);
  measure("powers-of-2-less-8", powers_of_2_less_8);
  measure("any-8-to-2048", any_8_to_2048);
  measure("always-48", always_48);
  return 0;
}
