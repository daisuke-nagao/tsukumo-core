/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "variable_memory_pool.h"
#include <tk/dbgspt.h>

#include "context.h"
#include "dispatch.h"
#include "dsname.h"
#include "object_id.h"
#include "task.h"
#include "timer.h"

// <stdint.h> is out of reach (-nostdinc), and the pointers of the PC tests are
// wider than UW: the arithmetic on addresses is done at their width.
typedef __UINTPTR_TYPE__ tkmc_uintptr_t;
#define TKMC_UINTPTR_MAX (~(tkmc_uintptr_t)0)

MPLCB tkmc_mplcbs[CFN_MAX_MPLID];
_Static_assert(CFN_MAX_MPLID < TKMC_NOEXS_MASK,
               "CFN_MAX_MPLID must be less than TKMC_NOEXS_MASK (0x80000000).");
tkmc_list_head tkmc_free_mplcb;

void tkmc_init_mplcb(void) {
  tkmc_init_list_head(&tkmc_free_mplcb);

  for (int i = 0; i < CFN_MAX_MPLID; ++i) {
    MPLCB *mplcb = &tkmc_mplcbs[i];
    *mplcb = (MPLCB){
        .mplid = (i + 1) | TKMC_NOEXS_MASK,
    };
    tkmc_init_list_head(&mplcb->free_link);
    tkmc_init_list_head(&mplcb->wait_queue);
    tkmc_list_add_tail(&mplcb->free_link, &tkmc_free_mplcb);
  }
}

// Whether bufptr can be a pool of mplsz bytes: a header and the smallest block
// fit, the size and the address are multiples of the unit of the areas, and the
// end does not wrap around the address space.
static BOOL can_hold_pool(SZ mplsz, const void *bufptr) {
  if (mplsz < 2 * TKMC_MPL_UNIT || mplsz % TKMC_MPL_UNIT != 0) {
    return FALSE;
  }
  const tkmc_uintptr_t begin = (tkmc_uintptr_t)bufptr;
  return begin != 0 && begin % TKMC_MPL_UNIT == 0 &&
         (tkmc_uintptr_t)mplsz <= TKMC_UINTPTR_MAX - begin;
}

// The areas of a pool, from the start of its buffer to the end. The area after
// the last one does not exist: next_area() returns NULL there.
static tkmc_area *first_area(const MPLCB *mplcb) { return mplcb->bufptr; }

static tkmc_area *next_area(const MPLCB *mplcb, tkmc_area *area) {
  UB *const next = (UB *)area + area->size;
  return next < (UB *)mplcb->bufptr + mplcb->mplsz ? (tkmc_area *)next : NULL;
}

/**
 * @brief Creates a variable-size memory pool.
 *
 * The pool is a buffer of the caller's, which TA_USERBUF says: mplsz bytes at
 * bufptr. Creation writes the header of the one free area that spans the
 * buffer, in its first 8 bytes, and nothing else.
 *
 * @return The pool ID on success, or an error code in this order: E_PAR for a
 * NULL packet; E_RSATR for an attribute bit the kernel does not support,
 * TA_DSNAME included without TKM_USE_DSNAME (TA_RNG0 to TA_RNG3 are accepted,
 * as the kernel has one protection level); E_NOSPT without TA_USERBUF, as the
 * kernel cannot allocate the buffer; E_PAR for an mplsz below 16 or that is no
 * multiple of 8, a bufptr that is NULL or no multiple of 8, or a pool that runs
 * past the end of the address space; E_CTX in an ISR; E_LIMIT when no pool is
 * left. A refusal changes nothing, the buffer included.
 */
ID tk_cre_mpl(CONST T_CMPL *pk_cmpl) {
  if (pk_cmpl == NULL) {
    return E_PAR;
  }
  // Each field is read once, so a packet that changes during the call cannot
  // get a value past the checks.
  void *const exinf = pk_cmpl->exinf;
  const ATR mplatr = pk_cmpl->mplatr;
  const SZ mplsz = pk_cmpl->mplsz;
  void *const bufptr = pk_cmpl->bufptr;

  static const ATR VALID_MPLATR = TA_TPRI | TA_USERBUF | TA_NODISWAI | TA_RNG0 |
                                  TA_RNG1 | TA_RNG2 | TA_RNG3 | TKMC_DSNAME_ATR;
  if ((mplatr & ~VALID_MPLATR) != 0) {
    return E_RSATR;
  }
  if ((mplatr & TA_USERBUF) == 0) {
    return E_NOSPT;
  }
  if (!can_hold_pool(mplsz, bufptr)) {
    return E_PAR;
  }
  if (tkmc_in_isr()) {
    return E_CTX;
  }

  UINT intsts = 0;
  DI(intsts);

  ID mplid = (ID)E_LIMIT;
  if (!tkmc_list_empty(&tkmc_free_mplcb)) {
    MPLCB *mplcb = tkmc_list_first_entry(&tkmc_free_mplcb, MPLCB, free_link);
    tkmc_list_del(&mplcb->free_link);
    tkmc_init_list_head(&mplcb->free_link);

    mplid = mplcb->mplid & ~TKMC_NOEXS_MASK;
    mplcb->mplid = mplid;
    mplcb->exinf = exinf;
    mplcb->mplatr = mplatr;
    TKMC_KEEP_DSNAME(mplcb, mplatr, pk_cmpl);
    mplcb->mplsz = mplsz;
    mplcb->bufptr = bufptr;
    *(tkmc_area *)bufptr = (tkmc_area){.size = (UW)mplsz, .used = 0};
  }

  EI(intsts);
  return mplid;
}

static ER ref_mpl(ID mplid, T_RMPL *pk_rmpl, BOOL isr_ok);

/**
 * @brief Refers to the state of a variable-size memory pool.
 *
 * Writes into pk_rmpl: exinf as created; wtsk, the first task waiting for a
 * block, or 0; frsz, the bytes that blocks can take from all the free areas
 * together; and maxsz, the size of the largest block that a call to tk_get_mpl
 * could take at once. A block takes a header of 8 bytes besides its own, which
 * frsz and maxsz leave out of the free areas. Not a wait call: a task with
 * interrupts disabled, and the start-up code before the first task, may call
 * it.
 *
 * @return E_OK; E_ID for an ID out of range, then E_PAR for a NULL pk_rmpl,
 * then E_CTX in an ISR, then E_NOEXS if the pool does not exist. A refusal
 * writes nothing into pk_rmpl.
 */
ER tk_ref_mpl(ID mplid, T_RMPL *pk_rmpl) {
  return ref_mpl(mplid, pk_rmpl, FALSE);
}

// The work of tk_ref_mpl(), and of td_ref_mpl() when isr_ok: an ISR is
// refused only when it is not.
static ER ref_mpl(ID mplid, T_RMPL *pk_rmpl, BOOL isr_ok) {
  if (!tkmc_id_in_range(mplid, CFN_MAX_MPLID)) {
    return E_ID;
  }
  if (pk_rmpl == NULL) {
    return E_PAR;
  }
  if (!isr_ok && tkmc_in_isr()) {
    return E_CTX;
  }

  const MPLCB *mplcb = &tkmc_mplcbs[mplid - 1];
  UINT intsts = 0;
  DI(intsts);
  if ((mplcb->mplid & TKMC_NOEXS_MASK) != 0) {
    EI(intsts);
    return E_NOEXS;
  }

  pk_rmpl->exinf = mplcb->exinf;
  pk_rmpl->wtsk = tkmc_first_waiter_id(&mplcb->wait_queue);
  SZ frsz = 0;
  SZ maxsz = 0;
  for (tkmc_area *area = first_area(mplcb); area != NULL;
       area = next_area(mplcb, area)) {
    if (area->used == 0) {
      const SZ block_bytes = (SZ)area->size - TKMC_MPL_UNIT;
      frsz += block_bytes;
      if (block_bytes > maxsz) {
        maxsz = block_bytes;
      }
    }
  }
  pk_rmpl->frsz = frsz;
  pk_rmpl->maxsz = maxsz;
  EI(intsts);
  return E_OK;
}

// Refers to the state of the object as tk_ref_mpl() does, and an ISR may call
// it. See docs/kernel/behavior.md#debugger-support.
ER td_ref_mpl(ID mplid, TD_RMPL *pk_rmpl) {
  return ref_mpl(mplid, pk_rmpl, TRUE);
}

/**
 * @brief Deletes a variable-size memory pool.
 *
 * The buffer is the application's again, and the kernel does not touch it:
 * blocks that tasks still hold are not tracked and need not be returned. The
 * tasks that wait for a block end their wait with E_DLT, and a task switch is
 * requested if one of them should run before the caller. Interrupts are
 * disabled for a time that grows with the number of waiting tasks, at most
 * CFN_MAX_TSKID.
 *
 * @return E_OK; E_ID for an ID out of range, then E_CTX in an ISR, then
 * E_NOEXS if the pool does not exist. A refusal changes nothing.
 */
ER tk_del_mpl(ID mplid) {
  if (!tkmc_id_in_range(mplid, CFN_MAX_MPLID)) {
    return E_ID;
  }
  if (tkmc_in_isr()) {
    return E_CTX;
  }

  MPLCB *mplcb = &tkmc_mplcbs[mplid - 1];
  UINT intsts = 0;
  DI(intsts);
  if ((mplcb->mplid & TKMC_NOEXS_MASK) != 0) {
    EI(intsts);
    return E_NOEXS;
  }

  // The queue must be empty when the control block goes back to the free list:
  // tk_cre_mpl() does not reset it.
  BOOL released = FALSE;
  while (!tkmc_list_empty(&mplcb->wait_queue)) {
    tkmc_complete_wait(
        tkmc_list_first_entry(&mplcb->wait_queue, TCB, winfo.wait_queue),
        E_DLT);
    released = TRUE;
  }

  mplcb->mplid = mplid | TKMC_NOEXS_MASK;
  tkmc_list_add_tail(&mplcb->free_link, &tkmc_free_mplcb);
  if (released) {
    tkmc_dispatch_if_needed();
  }

  EI(intsts);
  return E_OK;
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

// Whether a task that asked now would be the first waiter, and so may take
// memory: nobody waits, or the queue is in the order of priority and the task
// has a higher priority (a smaller number) than the first waiter.
static BOOL would_be_first(const MPLCB *mplcb, const TCB *caller) {
  if (tkmc_list_empty(&mplcb->wait_queue)) {
    return TRUE;
  }
  const TCB *const first =
      tkmc_list_first_entry(&mplcb->wait_queue, TCB, winfo.wait_queue);
  return (mplcb->mplatr & TA_TPRI) != 0 && caller->tskpri < first->tskpri;
}

// See variable_memory_pool.h.
BOOL tkmc_mpl_serve_waiters(MPLCB *mplcb) {
  BOOL served = FALSE;
  while (!tkmc_list_empty(&mplcb->wait_queue)) {
    TCB *const waiter =
        tkmc_list_first_entry(&mplcb->wait_queue, TCB, winfo.wait_queue);
    const UW size = area_size_for(waiter->winfo.variable_memory_pool.blksz);
    tkmc_area *const area = find_free_area(mplcb, size);
    if (area == NULL) {
      break;
    }
    use_area(area, size);
    *waiter->winfo.variable_memory_pool.p_blk = (UB *)area + TKMC_MPL_UNIT;
    tkmc_complete_wait(waiter, E_OK);
    served = TRUE;
  }
  return served;
}

static ER get_mpl_ticks(ID mplid, SZ blksz, void **p_blk, D tmout) {
  if (!tkmc_id_in_range(mplid, CFN_MAX_MPLID)) {
    return E_ID;
  }
  if (p_blk == NULL || blksz < 1 || tmout < TMO_FEVR) {
    return E_PAR;
  }

  MPLCB *mplcb = &tkmc_mplcbs[mplid - 1];
  UINT intsts = 0;
  DI(intsts);
  if (!tkmc_can_block(intsts)) {
    EI(intsts);
    return E_CTX;
  }
  if ((mplcb->mplid & TKMC_NOEXS_MASK) != 0) {
    EI(intsts);
    return E_NOEXS;
  }
  if (blksz > mplcb->mplsz - TKMC_MPL_UNIT) {
    EI(intsts);
    return E_PAR;
  }
  if (tkmc_wait_disabled(current, TTW_MPL, mplcb->mplatr)) {
    EI(intsts);
    return E_DISWAI;
  }

  const UW size = area_size_for(blksz);
  tkmc_area *const area =
      would_be_first(mplcb, current) ? find_free_area(mplcb, size) : NULL;
  if (area == NULL) {
    if (tmout == TMO_POL) {
      EI(intsts);
      return E_TMOUT;
    }
    current->winfo.variable_memory_pool = (VariableMemoryPoolInfo){
        .p_blk = p_blk, .blksz = blksz, .mplcb = mplcb};
    tkmc_insert_waiter(&mplcb->wait_queue, current,
                       (mplcb->mplatr & TA_TPRI) != 0);
    tkmc_start_wait(tmout, TTW_MPL, mplid, mplcb->mplatr);
    EI(intsts);

    // The task runs again here when its wait is over.
    DI(intsts);
    const ER ercd = tkmc_take_wakeup_cause(current);
    EI(intsts);
    return ercd;
  }

  use_area(area, size);
  *p_blk = (UB *)area + TKMC_MPL_UNIT;

  EI(intsts);
  return E_OK;
}

/**
 * @brief Takes a block from a variable-size memory pool.
 *
 * Writes the start address of a block of at least blksz bytes to *p_blk. The
 * address is a multiple of 8. The block is not cleared, so it holds whatever it
 * held. The call is for a task that may wait, so it is refused even when
 * memory is free if the caller could not wait (see tk_slp_tsk()). When no free
 * area is large enough, a poll (TMO_POL) returns E_TMOUT, and any other call
 * waits for tmout ms, counted as in tk_slp_tsk(), or for ever (TMO_FEVR). The
 * waiting tasks queue in the order they came, or under TA_TPRI by priority,
 * behind the waiters of their own priority.
 *
 * The first waiter has the first claim on memory, as the specification
 * requires, so a task that finds tasks waiting does not take a block ahead of
 * them, even one that a free area could hold: it waits, and a poll returns
 * E_TMOUT. It takes a block at once only if it would be the first waiter,
 * which under TA_TPRI is a task of a higher priority than the first waiter's.
 *
 * @return E_OK; E_ID for an ID out of range, then E_PAR for a NULL p_blk, a
 * blksz below 1 or a tmout below TMO_FEVR, then E_CTX in an ISR, with
 * interrupts or dispatch disabled, or with no current task, then E_NOEXS if the
 * pool does not exist, then E_PAR if blksz is more than the pool can ever
 * hold, its size less the 8 bytes of a header (the specification names E_PAR
 * for tmout only: a task would wait for ever otherwise), then E_DISWAI if the
 * caller disabled TTW_MPL with tk_dis_wai() and the pool was not made with
 * TA_NODISWAI. E_DISWAI is checked before the free areas are looked at, so a
 * call that could succeed at once, or a poll, is refused too. A wait ends with
 * E_OK when tk_rel_mpl() gave the task its block, with E_TMOUT when tmout has
 * run out, with E_RLWAI when tk_rel_wai() ended it, with E_DISWAI when
 * tk_dis_wai() ended it, or with E_DLT when tk_del_mpl() deleted the pool. Only
 * E_OK writes *p_blk, and a refusal changes nothing.
 */
ER tk_get_mpl(ID mplid, SZ blksz, void **p_blk, TMO tmout) {
  return get_mpl_ticks(mplid, blksz, p_blk, tkmc_timeout_ticks(tmout));
}

/**
 * @brief Returns a block to a variable-size memory pool.
 *
 * The pool takes the block back, so a task must not use it after the call. The
 * area of the block joins the free areas that touch it, so that the pool offers
 * their sizes together as one block. The pool finds the block by walking its
 * headers, which lie between the blocks: a task must write only inside its own
 * block, since the pool does not check the headers and a spoiled one can make a
 * call walk the areas wrongly.
 *
 * The free memory then goes to the tasks that wait for a block, the first
 * waiter first, for as long as the request of the first waiter fits: each of
 * them gets its block, and its wait ends with E_OK. A task behind a first
 * waiter whose request does not fit waits on, though its own request would fit
 * (see tk_get_mpl()). A task switch is requested if one of them should run
 * before the caller. Interrupts are disabled for a time that grows with the
 * number of areas, once for each task served.
 *
 * @return E_OK; E_ID for an ID out of range, then E_PAR for a NULL blk, then
 * E_CTX in an ISR, then E_NOEXS if the pool does not exist, then E_PAR if blk
 * is not the start of a block that the pool has handed out and that is still
 * out. A block that came back is refused too, unless the pool has handed the
 * same address out again. A refusal changes nothing.
 */
ER tk_rel_mpl(ID mplid, void *blk) {
  if (!tkmc_id_in_range(mplid, CFN_MAX_MPLID)) {
    return E_ID;
  }
  if (blk == NULL) {
    return E_PAR;
  }
  if (tkmc_in_isr()) {
    return E_CTX;
  }

  MPLCB *mplcb = &tkmc_mplcbs[mplid - 1];
  UINT intsts = 0;
  DI(intsts);
  if ((mplcb->mplid & TKMC_NOEXS_MASK) != 0) {
    EI(intsts);
    return E_NOEXS;
  }

  tkmc_area *previous = NULL;
  tkmc_area *area = first_area(mplcb);
  while (area != NULL && (UB *)area + TKMC_MPL_UNIT != (UB *)blk) {
    previous = area;
    area = next_area(mplcb, area);
  }
  if (area == NULL || area->used == 0) {
    EI(intsts);
    return E_PAR;
  }

  area->used = 0;
  const tkmc_area *const next = next_area(mplcb, area);
  if (next != NULL && next->used == 0) {
    area->size += next->size;
  }
  if (previous != NULL && previous->used == 0) {
    previous->size += area->size;
  }

  if (tkmc_mpl_serve_waiters(mplcb)) {
    tkmc_dispatch_if_needed();
  }

  EI(intsts);
  return E_OK;
}

/**
 * @brief Cuts the block of a pool down to blksz bytes in place, and frees the
 * rest of its area.
 *
 * The freed bytes join the free area that follows the block, if one does, and
 * go to the waiting tasks as tk_rel_mpl() does (the first waiter first, a task
 * switch requested if one should run before the caller). The block keeps its
 * address and the bytes below blksz. If the freed rest would be less than a
 * header and the smallest block, the area keeps it and E_OK is returned. The
 * rules for the context and for interrupts are those of tk_rel_mpl().
 *
 * @return E_OK; E_ID for an ID out of range, then E_PAR for a NULL blk or a
 * blksz below 1, then E_CTX in an ISR, then E_NOEXS if the pool does not exist,
 * then E_PAR for a blksz more than the pool can ever hold, or if blk is not the
 * start of a block that is out. A refusal changes nothing.
 */
ER tkmc_mpl_shrink(ID mplid, void *blk, SZ blksz) {
  if (!tkmc_id_in_range(mplid, CFN_MAX_MPLID)) {
    return E_ID;
  }
  if (blk == NULL || blksz < 1) {
    return E_PAR;
  }
  if (tkmc_in_isr()) {
    return E_CTX;
  }

  MPLCB *mplcb = &tkmc_mplcbs[mplid - 1];
  UINT intsts = 0;
  DI(intsts);
  if ((mplcb->mplid & TKMC_NOEXS_MASK) != 0) {
    EI(intsts);
    return E_NOEXS;
  }
  if (blksz > mplcb->mplsz - TKMC_MPL_UNIT) {
    EI(intsts);
    return E_PAR;
  }

  tkmc_area *area = first_area(mplcb);
  while (area != NULL && (UB *)area + TKMC_MPL_UNIT != (UB *)blk) {
    area = next_area(mplcb, area);
  }
  if (area == NULL || area->used == 0) {
    EI(intsts);
    return E_PAR;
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
    if (tkmc_mpl_serve_waiters(mplcb)) {
      tkmc_dispatch_if_needed();
    }
  }

  EI(intsts);
  return E_OK;
}

/** @brief tk_get_mpl() with a time limit in microseconds; see
 * tkmc_timeout_ticks_u() for how the limit is counted. */
ER tk_get_mpl_u(ID mplid, SZ blksz, void **p_blk, TMO_U tmout_u) {
  return get_mpl_ticks(mplid, blksz, p_blk, tkmc_timeout_ticks_u(tmout_u));
}

#if TKM_USE_DSNAME
ER tkmc_mpl_dsname(ID mplid, UB **name) {
  MPLCB *const mplcb = &tkmc_mplcbs[mplid - 1];
  return tkmc_find_dsname((mplcb->mplid & TKMC_NOEXS_MASK) == 0, mplcb->mplatr,
                          mplcb->dsname, name);
}
#endif

// Refers to the variable-size memory pool IDs in use, in ascending order. See
// docs/kernel/behavior.md#debugger-support.
INT td_lst_mpl(ID list[], INT nent) {
  if (!tkmc_id_list_valid(list, nent)) {
    return E_PAR;
  }
  INT count = 0;
  UINT intsts = 0;
  DI(intsts);
  for (UINT i = 0; i < CFN_MAX_MPLID; ++i) {
    if ((tkmc_mplcbs[i].mplid & TKMC_NOEXS_MASK) == 0) {
      tkmc_id_list_add(list, nent, &count, tkmc_mplcbs[i].mplid);
    }
  }
  EI(intsts);
  return count;
}

// Refers to the tasks that wait to get a block of the variable-size memory
// pool, from the head of the wait queue. See
// docs/kernel/behavior.md#debugger-support.
INT td_mpl_que(ID mplid, ID list[], INT nent) {
  if (!tkmc_id_in_range(mplid, CFN_MAX_MPLID)) {
    return E_ID;
  }
  if (!tkmc_id_list_valid(list, nent)) {
    return E_PAR;
  }
  const MPLCB *cb = &tkmc_mplcbs[mplid - 1];
  UINT intsts = 0;
  DI(intsts);
  INT count = E_NOEXS;
  if ((cb->mplid & TKMC_NOEXS_MASK) == 0) {
    count = tkmc_waiter_ids(&cb->wait_queue, list, nent);
  }
  EI(intsts);
  return count;
}

#define TKMC_SVC_WRAP_VARIABLE_MEMORY_POOL
#include "svc_trace_wrappers.h"
