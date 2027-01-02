/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A28A39_8EF1_74B5_BBF5_5F93CF120D6B
#define UUID_01A28A39_8EF1_74B5_BBF5_5F93CF120D6B

#include <tk/tkernel.h>

#include "list.h"

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

// The buffer of a best-fit pool (mpl_best_fit.c) is a run of areas, from its
// first byte to its last. Each area, free or not, starts with this header, and
// the block of a task follows the header. The header says how far the area
// reaches, so the next area starts `size` bytes on; the kernel finds the areas
// by walking from the start of the buffer, and keeps no other list of them. The
// type may alias any object, like a character type: a header is written over
// memory that a task used as whatever type it liked, and an access that the
// optimizer took for another type could be moved past those writes where a call
// is inlined (see uw_any.h).
typedef struct tkmc_area {
  UW size; // Bytes of the area, header included: a multiple of TKMC_MPL_UNIT
  UW used; // Not 0 while a task holds the block of the area
} __attribute__((may_alias)) tkmc_area;

// The unit of the sizes and the addresses of the areas, and the size of the
// header. A block starts at a multiple of it, as the buffer does.
enum { TKMC_MPL_UNIT = 8 };
_Static_assert(sizeof(tkmc_area) == TKMC_MPL_UNIT,
               "a header must be as long as the unit of the areas");

typedef struct MPLCB {
  tkmc_list_head free_link; // On tkmc_free_mplcb while the pool does not exist
  ID mplid;
  void *exinf;
  ATR mplatr;
  SZ mplsz;     // Bytes of the buffer
  void *bufptr; // The buffer: the areas and the records of the pool
  // The tasks waiting for a block, in the order they began, or under TA_TPRI by
  // priority and then in the order they began.
  tkmc_list_head wait_queue;
#if TKM_USE_DSNAME
  UB dsname[8]; // The DS object name; valid only with TA_DSNAME in mplatr.
#endif
} MPLCB;

extern MPLCB tkmc_mplcbs[CFN_MAX_MPLID];
extern tkmc_list_head tkmc_free_mplcb;

extern void tkmc_init_mplcb(void);

// Gives free areas to the waiting tasks, the first waiter first, for as long as
// the request of the first waiter fits, and ends the wait of each of those
// tasks. A waiter behind one whose request does not fit stays, though its own
// request would fit: the first waiter has the first claim on memory. Returns
// whether it served a task. Called after a release frees memory, when another
// task becomes the first waiter without a block for the one before it, and with
// TKM_MPL_SYS_HEAP after a take (tk_get_mpl()). Interrupts must be disabled.
// The caller schedules, unless it outranks every waiter.
extern BOOL tkmc_mpl_serve_waiters(MPLCB *mplcb);

// Cuts the block blk of the pool down to blksz bytes in place and frees the
// rest of its area, as tk_rel_mpl() frees a block: waiters are served and a
// switch is requested. E_OK also when too little is left over to free. See
// variable_memory_pool.c.
extern ER tkmc_mpl_shrink(ID mplid, void *blk, SZ blksz);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A28A39_8EF1_74B5_BBF5_5F93CF120D6B */
