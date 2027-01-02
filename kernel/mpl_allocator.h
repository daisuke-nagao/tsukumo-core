/*
 * SPDX-FileCopyrightText: 2027 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A2D520_390B_7861_A3B7_9CD73CE68BAF
#define UUID_01A2D520_390B_7861_A3B7_9CD73CE68BAF

#include "variable_memory_pool.h"

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

// What the calls of variable_memory_pool.c need from the code that manages the
// free memory of a pool. Interrupts must be disabled, except for
// tkmc_mpl_max_block().

// The largest block that an unused pool of mplsz bytes can always give, or 0 if
// mplsz is too small for a pool.
extern SZ tkmc_mpl_max_block(SZ mplsz);
extern void tkmc_mpl_make(MPLCB *mplcb);
// The start of a block of at least blksz bytes, or NULL. Here and in
// tkmc_mpl_trim(), blksz is from 1 to tkmc_mpl_max_block(mplcb->mplsz).
extern void *tkmc_mpl_take(MPLCB *mplcb, SZ blksz);
// Takes a block back, and joins it to the free memory on both sides of it.
// FALSE, and nothing has changed, if blk is not a block that is out.
extern BOOL tkmc_mpl_give(MPLCB *mplcb, void *blk);
// Frees what a block has above blksz bytes, if that is enough for a block.
// FALSE as for tkmc_mpl_give().
extern BOOL tkmc_mpl_trim(MPLCB *mplcb, void *blk, SZ blksz);
// maxsz: a tkmc_mpl_take() of this size succeeds now.
extern void tkmc_mpl_count(const MPLCB *mplcb, SZ *frsz, SZ *maxsz);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A2D520_390B_7861_A3B7_9CD73CE68BAF */
