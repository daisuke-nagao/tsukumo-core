/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A28A39_69CE_78B6_8F3A_7256302CA2F0
#define UUID_01A28A39_69CE_78B6_8F3A_7256302CA2F0

#include <tk/tkernel.h>

#include "list.h"

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

// A free block keeps the link to the next free block in its first word, so a
// pool needs no memory besides its blocks. The type may alias any object, like
// a character type: the application wrote the block as whatever type it used,
// and a link access that the optimizer took for another type could be moved
// past those writes where a call is inlined (see uw_any.h).
typedef struct tkmc_free_block {
  struct tkmc_free_block *next;
} __attribute__((may_alias)) tkmc_free_block;

typedef struct MPFCB {
  tkmc_list_head free_link; // On tkmc_free_mpfcb while the pool does not exist
  ID mpfid;
  void *exinf;
  ATR mpfatr;
  SZ mpfcnt;
  SZ blfsz;
  void *bufptr;
  // The blocks are numbered from 0, block i at bufptr + i * blfsz. Those from
  // `carved` on were never handed out and hold nothing of the kernel's;
  // `freelist` links the released ones, the last released first. frbcnt is the
  // number of free blocks, of both kinds.
  SZ frbcnt;
  SZ carved;
  tkmc_free_block *freelist;
  // The tasks waiting for a block, in the order they began, or under TA_TPRI by
  // priority and then in the order they began. A task waits only while no block
  // is free, and a release hands its block to the first of them, so a block is
  // free or a task waits, never both.
  tkmc_list_head wait_queue;
#if TKM_USE_DSNAME
  UB dsname[8]; // The DS object name; valid only with TA_DSNAME in mpfatr.
#endif
} MPFCB;

extern MPFCB tkmc_mpfcbs[CFN_MAX_MPFID];
extern tkmc_list_head tkmc_free_mpfcb;

extern void tkmc_init_mpfcb(void);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A28A39_69CE_78B6_8F3A_7256302CA2F0 */
