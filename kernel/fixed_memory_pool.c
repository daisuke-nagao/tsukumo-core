/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "fixed_memory_pool.h"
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

MPFCB tkmc_mpfcbs[CFN_MAX_MPFID];
_Static_assert(CFN_MAX_MPFID < TKMC_NOEXS_MASK,
               "CFN_MAX_MPFID must be less than TKMC_NOEXS_MASK (0x80000000).");
tkmc_list_head tkmc_free_mpfcb;

void tkmc_init_mpfcb(void) {
  tkmc_init_list_head(&tkmc_free_mpfcb);

  for (int i = 0; i < CFN_MAX_MPFID; ++i) {
    MPFCB *mpfcb = &tkmc_mpfcbs[i];
    *mpfcb = (MPFCB){
        .mpfid = (i + 1) | TKMC_NOEXS_MASK,
    };
    tkmc_init_list_head(&mpfcb->free_link);
    tkmc_init_list_head(&mpfcb->wait_queue);
    tkmc_list_add_tail(&mpfcb->free_link, &tkmc_free_mpfcb);
  }
}

// Whether bufptr can hold mpfcnt blocks of blfsz bytes that each take a link:
// there is a block, the block size and the address are multiples of the link
// size, the pool is at most INT_MAX bytes (so that its size is computed without
// overflow where a pointer has 32 bits), and its end does not wrap around the
// address space.
static BOOL can_hold_pool(SZ mpfcnt, SZ blfsz, const void *bufptr) {
  if (mpfcnt <= 0 || blfsz <= 0 || blfsz % (SZ)sizeof(tkmc_free_block) != 0 ||
      mpfcnt > __INT_MAX__ / blfsz) {
    return FALSE;
  }
  const tkmc_uintptr_t begin = (tkmc_uintptr_t)bufptr;
  const tkmc_uintptr_t bytes = (tkmc_uintptr_t)mpfcnt * (tkmc_uintptr_t)blfsz;
  return begin != 0 && begin % sizeof(tkmc_free_block) == 0 &&
         bytes <= TKMC_UINTPTR_MAX - begin;
}

/**
 * @brief Creates a fixed-size memory pool.
 *
 * The pool is a buffer of the caller's, which TA_USERBUF says: mpfcnt blocks
 * of blfsz bytes at bufptr. Creation does not touch it, and the kernel writes
 * only the link of a free block, in its first word.
 *
 * @return The pool ID on success, or an error code in this order: E_PAR for a
 * NULL packet; E_RSATR for an attribute bit the kernel does not support,
 * TA_DSNAME included without TKM_USE_DSNAME (TA_RNG0 to TA_RNG3 are accepted,
 * as the kernel has one protection level); E_NOSPT without TA_USERBUF, as the
 * kernel cannot allocate the buffer; E_PAR for a count or a size below 1, a
 * size that is no multiple of the size of a pointer, a pool of more than
 * INT_MAX bytes, a bufptr that is NULL or no multiple of the size of a pointer,
 * or a pool that runs past the end of the address space; E_CTX in an ISR;
 * E_LIMIT when no pool is left. A refusal changes nothing.
 */
ID tk_cre_mpf(CONST T_CMPF *pk_cmpf) {
  if (pk_cmpf == NULL) {
    return E_PAR;
  }
  // Each field is read once, so a packet that changes during the call cannot
  // get a value past the checks.
  void *const exinf = pk_cmpf->exinf;
  const ATR mpfatr = pk_cmpf->mpfatr;
  const SZ mpfcnt = pk_cmpf->mpfcnt;
  const SZ blfsz = pk_cmpf->blfsz;
  void *const bufptr = pk_cmpf->bufptr;

  static const ATR VALID_MPFATR = TA_TPRI | TA_USERBUF | TA_NODISWAI | TA_RNG0 |
                                  TA_RNG1 | TA_RNG2 | TA_RNG3 | TKMC_DSNAME_ATR;
  if ((mpfatr & ~VALID_MPFATR) != 0) {
    return E_RSATR;
  }
  if ((mpfatr & TA_USERBUF) == 0) {
    return E_NOSPT;
  }
  if (!can_hold_pool(mpfcnt, blfsz, bufptr)) {
    return E_PAR;
  }
  if (tkmc_in_isr()) {
    return E_CTX;
  }

  UINT intsts = 0;
  DI(intsts);

  ID mpfid = (ID)E_LIMIT;
  if (!tkmc_list_empty(&tkmc_free_mpfcb)) {
    MPFCB *mpfcb = tkmc_list_first_entry(&tkmc_free_mpfcb, MPFCB, free_link);
    tkmc_list_del(&mpfcb->free_link);
    tkmc_init_list_head(&mpfcb->free_link);

    mpfid = mpfcb->mpfid & ~TKMC_NOEXS_MASK;
    mpfcb->mpfid = mpfid;
    mpfcb->exinf = exinf;
    mpfcb->mpfatr = mpfatr;
    TKMC_KEEP_DSNAME(mpfcb, mpfatr, pk_cmpf);
    mpfcb->mpfcnt = mpfcnt;
    mpfcb->blfsz = blfsz;
    mpfcb->bufptr = bufptr;
    mpfcb->frbcnt = mpfcnt;
    mpfcb->carved = 0;
    mpfcb->freelist = NULL;
  }

  EI(intsts);
  return mpfid;
}

static ER ref_mpf(ID mpfid, T_RMPF *pk_rmpf, BOOL isr_ok);

/**
 * @brief Refers to the state of a fixed-size memory pool.
 *
 * Writes into pk_rmpf: exinf as created; wtsk, the first task waiting for a
 * block, or 0; and frbcnt, the number of free blocks. One of the two is 0.
 * Not a wait call: a task with interrupts disabled, and the start-up code
 * before the first task, may call it.
 *
 * @return E_OK; E_ID for an ID out of range, then E_PAR for a NULL pk_rmpf,
 * then E_CTX in an ISR, then E_NOEXS if the pool does not exist. A refusal
 * writes nothing into pk_rmpf.
 */
ER tk_ref_mpf(ID mpfid, T_RMPF *pk_rmpf) {
  return ref_mpf(mpfid, pk_rmpf, FALSE);
}

// The work of tk_ref_mpf(), and of td_ref_mpf() when isr_ok: an ISR is
// refused only when it is not.
static ER ref_mpf(ID mpfid, T_RMPF *pk_rmpf, BOOL isr_ok) {
  if (!tkmc_id_in_range(mpfid, CFN_MAX_MPFID)) {
    return E_ID;
  }
  if (pk_rmpf == NULL) {
    return E_PAR;
  }
  if (!isr_ok && tkmc_in_isr()) {
    return E_CTX;
  }

  const MPFCB *mpfcb = &tkmc_mpfcbs[mpfid - 1];
  UINT intsts = 0;
  DI(intsts);
  if ((mpfcb->mpfid & TKMC_NOEXS_MASK) != 0) {
    EI(intsts);
    return E_NOEXS;
  }

  pk_rmpf->exinf = mpfcb->exinf;
  pk_rmpf->wtsk = tkmc_first_waiter_id(&mpfcb->wait_queue);
  pk_rmpf->frbcnt = mpfcb->frbcnt;
  EI(intsts);
  return E_OK;
}

// Refers to the state of the object as tk_ref_mpf() does, and an ISR may call
// it. See docs/kernel/behavior.md#debugger-support.
ER td_ref_mpf(ID mpfid, TD_RMPF *pk_rmpf) {
  return ref_mpf(mpfid, pk_rmpf, TRUE);
}

/**
 * @brief Deletes a fixed-size memory pool.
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
ER tk_del_mpf(ID mpfid) {
  if (!tkmc_id_in_range(mpfid, CFN_MAX_MPFID)) {
    return E_ID;
  }
  if (tkmc_in_isr()) {
    return E_CTX;
  }

  MPFCB *mpfcb = &tkmc_mpfcbs[mpfid - 1];
  UINT intsts = 0;
  DI(intsts);
  if ((mpfcb->mpfid & TKMC_NOEXS_MASK) != 0) {
    EI(intsts);
    return E_NOEXS;
  }

  // The queue must be empty when the control block goes back to the free list:
  // tk_cre_mpf() does not reset it.
  BOOL released = FALSE;
  while (!tkmc_list_empty(&mpfcb->wait_queue)) {
    tkmc_complete_wait(
        tkmc_list_first_entry(&mpfcb->wait_queue, TCB, winfo.wait_queue),
        E_DLT);
    released = TRUE;
  }

  mpfcb->mpfid = mpfid | TKMC_NOEXS_MASK;
  tkmc_list_add_tail(&mpfcb->free_link, &tkmc_free_mpfcb);
  if (released) {
    tkmc_dispatch_if_needed();
  }

  EI(intsts);
  return E_OK;
}

static ER get_mpf_ticks(ID mpfid, void **p_blf, D tmout) {
  if (!tkmc_id_in_range(mpfid, CFN_MAX_MPFID)) {
    return E_ID;
  }
  if (p_blf == NULL || tmout < TMO_FEVR) {
    return E_PAR;
  }

  MPFCB *mpfcb = &tkmc_mpfcbs[mpfid - 1];
  UINT intsts = 0;
  DI(intsts);
  if (!tkmc_can_block(intsts)) {
    EI(intsts);
    return E_CTX;
  }
  if ((mpfcb->mpfid & TKMC_NOEXS_MASK) != 0) {
    EI(intsts);
    return E_NOEXS;
  }
  if (tkmc_wait_disabled(current, TTW_MPF, mpfcb->mpfatr)) {
    EI(intsts);
    return E_DISWAI;
  }

  if (mpfcb->frbcnt == 0) {
    if (tmout == TMO_POL) {
      EI(intsts);
      return E_TMOUT;
    }
    current->winfo.fixed_memory_pool.p_blf = p_blf;
    tkmc_insert_waiter(&mpfcb->wait_queue, current,
                       (mpfcb->mpfatr & TA_TPRI) != 0);
    tkmc_start_wait(tmout, TTW_MPF, mpfid, mpfcb->mpfatr);
    EI(intsts);

    // The task runs again here when its wait is over.
    DI(intsts);
    const ER ercd = tkmc_take_wakeup_cause(current);
    EI(intsts);
    return ercd;
  }

  // A block that was given back goes first; else the next one never handed out.
  tkmc_free_block *const block = mpfcb->freelist;
  if (block != NULL) {
    mpfcb->freelist = block->next;
    *p_blf = block;
  } else {
    *p_blf = (UB *)mpfcb->bufptr + mpfcb->carved * mpfcb->blfsz;
    ++mpfcb->carved;
  }
  --mpfcb->frbcnt;

  EI(intsts);
  return E_OK;
}

/**
 * @brief Takes a block from a fixed-size memory pool.
 *
 * Writes the start address of a free block to *p_blf. The block is not cleared,
 * and its contents are not defined. The call is for a task that may wait, so it
 * is refused even when a block is free if the caller could not wait (see
 * tk_slp_tsk()). When no block is free, a poll (TMO_POL) returns E_TMOUT, and
 * any other call waits for tmout ms, counted as in tk_slp_tsk(), or for ever
 * (TMO_FEVR). The waiting tasks queue in the order they came, or under TA_TPRI
 * by priority, behind the waiters of their own priority.
 *
 * @return E_OK; E_ID for an ID out of range, then E_PAR for a NULL p_blf or a
 * tmout below TMO_FEVR, then E_CTX in an ISR, with interrupts or dispatch
 * disabled, or with no current task, then E_NOEXS if the pool does not exist,
 * then E_DISWAI if the caller disabled TTW_MPF with tk_dis_wai() and the pool
 * was not made with TA_NODISWAI. E_DISWAI is checked before the blocks are
 * looked at, so a call that could succeed at once, or a poll, is refused too.
 * A wait ends with E_TMOUT when tmout has run out, with E_RLWAI when
 * tk_rel_wai() ended it, with E_DISWAI when tk_dis_wai() ended it, or with
 * E_DLT when tk_del_mpf() deleted the pool. Only E_OK writes *p_blf, and a
 * refusal changes nothing.
 */
ER tk_get_mpf(ID mpfid, void **p_blf, TMO tmout) {
  return get_mpf_ticks(mpfid, p_blf, tkmc_timeout_ticks(tmout));
}

/**
 * @brief Returns a block to a fixed-size memory pool.
 *
 * The pool takes the block back, so a task must not use it after the call. If
 * tasks wait for a block, the first waiter gets this one at once, in the
 * pointer it gave to tk_get_mpf(): its wait ends with E_OK, and a task switch
 * is requested if it should run before the caller. Otherwise the pool writes
 * its link in the first word of the block and counts the block as free. A block
 * released twice is not detected: the pool would hand it out twice.
 *
 * @return E_OK; E_ID for an ID out of range, then E_PAR for a NULL blf, then
 * E_CTX in an ISR, then E_NOEXS if the pool does not exist, then E_PAR if blf
 * is not the start of a block the pool has handed out. A refusal changes
 * nothing.
 */
ER tk_rel_mpf(ID mpfid, void *blf) {
  if (!tkmc_id_in_range(mpfid, CFN_MAX_MPFID)) {
    return E_ID;
  }
  if (blf == NULL) {
    return E_PAR;
  }
  if (tkmc_in_isr()) {
    return E_CTX;
  }

  MPFCB *mpfcb = &tkmc_mpfcbs[mpfid - 1];
  UINT intsts = 0;
  DI(intsts);
  if ((mpfcb->mpfid & TKMC_NOEXS_MASK) != 0) {
    EI(intsts);
    return E_NOEXS;
  }

  // The offset wraps for an address below the buffer, and is then too large.
  const tkmc_uintptr_t offset =
      (tkmc_uintptr_t)blf - (tkmc_uintptr_t)mpfcb->bufptr;
  const tkmc_uintptr_t blfsz = (tkmc_uintptr_t)mpfcb->blfsz;
  if (offset % blfsz != 0 || offset / blfsz >= (tkmc_uintptr_t)mpfcb->carved) {
    EI(intsts);
    return E_PAR;
  }

  if (tkmc_list_empty(&mpfcb->wait_queue)) {
    tkmc_free_block *const block = blf;
    block->next = mpfcb->freelist;
    mpfcb->freelist = block;
    ++mpfcb->frbcnt;
  } else {
    // The pool has no free block while a task waits: the block goes to the
    // first waiter, and the free count stays 0.
    TCB *const waiter =
        tkmc_list_first_entry(&mpfcb->wait_queue, TCB, winfo.wait_queue);
    *waiter->winfo.fixed_memory_pool.p_blf = blf;
    tkmc_complete_wait(waiter, E_OK);
    tkmc_dispatch_if_needed();
  }

  EI(intsts);
  return E_OK;
}

/** @brief tk_get_mpf() with a time limit in microseconds; see
 * tkmc_timeout_ticks_u() for how the limit is counted. */
ER tk_get_mpf_u(ID mpfid, void **p_blf, TMO_U tmout_u) {
  return get_mpf_ticks(mpfid, p_blf, tkmc_timeout_ticks_u(tmout_u));
}

#if TKM_USE_DSNAME
ER tkmc_mpf_dsname(ID mpfid, UB **name) {
  MPFCB *const mpfcb = &tkmc_mpfcbs[mpfid - 1];
  return tkmc_find_dsname((mpfcb->mpfid & TKMC_NOEXS_MASK) == 0, mpfcb->mpfatr,
                          mpfcb->dsname, name);
}
#endif

// Refers to the fixed-size memory pool IDs in use, in ascending order. See
// docs/kernel/behavior.md#debugger-support.
INT td_lst_mpf(ID list[], INT nent) {
  if (!tkmc_id_list_valid(list, nent)) {
    return E_PAR;
  }
  INT count = 0;
  UINT intsts = 0;
  DI(intsts);
  for (UINT i = 0; i < CFN_MAX_MPFID; ++i) {
    if ((tkmc_mpfcbs[i].mpfid & TKMC_NOEXS_MASK) == 0) {
      tkmc_id_list_add(list, nent, &count, tkmc_mpfcbs[i].mpfid);
    }
  }
  EI(intsts);
  return count;
}

// Refers to the tasks that wait to get a block of the fixed-size memory pool,
// from the head of the wait queue. See
// docs/kernel/behavior.md#debugger-support.
INT td_mpf_que(ID mpfid, ID list[], INT nent) {
  if (!tkmc_id_in_range(mpfid, CFN_MAX_MPFID)) {
    return E_ID;
  }
  if (!tkmc_id_list_valid(list, nent)) {
    return E_PAR;
  }
  const MPFCB *cb = &tkmc_mpfcbs[mpfid - 1];
  UINT intsts = 0;
  DI(intsts);
  INT count = E_NOEXS;
  if ((cb->mpfid & TKMC_NOEXS_MASK) == 0) {
    count = tkmc_waiter_ids(&cb->wait_queue, list, nent);
  }
  EI(intsts);
  return count;
}

#define TKMC_SVC_WRAP_FIXED_MEMORY_POOL
#include "svc_trace_wrappers.h"
