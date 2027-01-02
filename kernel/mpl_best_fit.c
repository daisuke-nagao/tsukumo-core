/*
 * SPDX-FileCopyrightText: 2027 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "mpl_allocator.h"

#if TKM_MPL_ALLOCATOR == TKM_MPL_BEST_FIT

// TKM_MPL_BEST_FIT: the smallest free area that fits. Every call walks the
// areas from the start of the buffer, so its time grows with the number of
// areas, which mplsz / 16 bounds.

// The areas of a pool, from the start of its buffer to the end. The area after
// the last one does not exist: next_area() returns NULL there.
static tkmc_area *first_area(const MPLCB *mplcb) { return mplcb->bufptr; }

static tkmc_area *next_area(const MPLCB *mplcb, tkmc_area *area) {
  UB *const next = (UB *)area + area->size;
  return next < (UB *)mplcb->bufptr + mplcb->mplsz ? (tkmc_area *)next : NULL;
}

// The bytes of the area that holds a block of blksz bytes: the header, and the
// block rounded up to a unit, so that the area after it starts at a multiple of
// the unit too. blksz is at most the size of the pool less a header, so the sum
// is at most the size of the pool and does not overflow.
static UW area_size_for(SZ blksz) {
  return TKMC_MPL_UNIT +
         ((UW)blksz + TKMC_MPL_UNIT - 1) / TKMC_MPL_UNIT * TKMC_MPL_UNIT;
}

// The smallest free area of at least `size` bytes, and the one at the lowest
// address among equals. The smaller of two areas that fit may lie behind the
// larger, so the walk ends early only at an area of exactly `size` bytes. The
// end of the pool is taken before the loop: with next_area(), the break keeps
// the compiler from moving that computation out of the loop, and every area
// costs a few instructions more.
static tkmc_area *find_free_area(const MPLCB *mplcb, UW size) {
  const UB *const end = (const UB *)mplcb->bufptr + mplcb->mplsz;
  tkmc_area *best = NULL;
  for (tkmc_area *area = first_area(mplcb); (const UB *)area < end;
       area = (tkmc_area *)((UB *)area + area->size)) {
    if (area->used == 0 && area->size >= size &&
        (best == NULL || area->size < best->size)) {
      best = area;
      if (area->size == size) {
        break; // No smaller area fits.
      }
    }
  }
  return best;
}

// Makes the first `size` bytes of a free area an area in use. The rest is left
// as a free area, unless it is too small to hold a header and the smallest
// block: then the area in use keeps it.
static void use_area(tkmc_area *area, UW size) {
  const UW rest = area->size - size;
  if (rest >= 2 * TKMC_MPL_UNIT) {
    *(tkmc_area *)((UB *)area + size) = (tkmc_area){.size = rest, .used = 0};
    area->size = size;
  }
  area->used = 1;
}

SZ tkmc_mpl_max_block(SZ mplsz) {
  return mplsz < 2 * TKMC_MPL_UNIT ? 0 : mplsz - TKMC_MPL_UNIT;
}

void tkmc_mpl_make(MPLCB *mplcb) {
  *first_area(mplcb) = (tkmc_area){.size = (UW)mplcb->mplsz, .used = 0};
}

void *tkmc_mpl_take(MPLCB *mplcb, SZ blksz) {
  const UW size = area_size_for(blksz);
  tkmc_area *const area = find_free_area(mplcb, size);
  if (area == NULL) {
    return NULL;
  }
  use_area(area, size);
  return (UB *)area + TKMC_MPL_UNIT;
}

BOOL tkmc_mpl_give(MPLCB *mplcb, void *blk) {
  tkmc_area *previous = NULL;
  tkmc_area *area = first_area(mplcb);
  while (area != NULL && (UB *)area + TKMC_MPL_UNIT != (UB *)blk) {
    previous = area;
    area = next_area(mplcb, area);
  }
  if (area == NULL || area->used == 0) {
    return FALSE;
  }
  area->used = 0;
  const tkmc_area *const next = next_area(mplcb, area);
  if (next != NULL && next->used == 0) {
    area->size += next->size;
  }
  if (previous != NULL && previous->used == 0) {
    previous->size += area->size;
  }
  return TRUE;
}

BOOL tkmc_mpl_trim(MPLCB *mplcb, void *blk, SZ blksz) {
  tkmc_area *area = first_area(mplcb);
  while (area != NULL && (UB *)area + TKMC_MPL_UNIT != (UB *)blk) {
    area = next_area(mplcb, area);
  }
  if (area == NULL || area->used == 0) {
    return FALSE;
  }
  const UW size = area_size_for(blksz);
  if (area->size >= size + 2 * TKMC_MPL_UNIT) {
    tkmc_area *const next = next_area(mplcb, area);
    UW rest = area->size - size;
    if (next != NULL && next->used == 0) {
      rest += next->size;
    }
    area->size = size;
    *(tkmc_area *)((UB *)area + size) = (tkmc_area){.size = rest, .used = 0};
  }
  return TRUE;
}

void tkmc_mpl_count(const MPLCB *mplcb, SZ *frsz, SZ *maxsz) {
  *frsz = 0;
  *maxsz = 0;
  for (tkmc_area *area = first_area(mplcb); area != NULL;
       area = next_area(mplcb, area)) {
    if (area->used == 0) {
      const SZ block_bytes = (SZ)area->size - TKMC_MPL_UNIT;
      *frsz += block_bytes;
      if (block_bytes > *maxsz) {
        *maxsz = block_bytes;
      }
    }
  }
}

#endif
