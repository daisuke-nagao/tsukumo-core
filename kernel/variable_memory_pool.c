/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "variable_memory_pool.h"

#include "context.h"
#include "object_id.h"
#include "task.h"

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

/**
 * @brief Creates a variable-size memory pool.
 *
 * The pool is a buffer of the caller's, which TA_USERBUF says: mplsz bytes at
 * bufptr. Creation writes the header of the one free area that spans the
 * buffer, in its first 8 bytes, and nothing else.
 *
 * @return The pool ID on success, or an error code in this order: E_PAR for a
 * NULL packet; E_RSATR for an attribute bit the kernel does not support,
 * TA_DSNAME included (TA_RNG0 to TA_RNG3 are accepted, as the kernel has one
 * protection level); E_NOSPT without TA_USERBUF, as the kernel cannot allocate
 * the buffer; E_PAR for an mplsz below 16 or that is no multiple of 8, a bufptr
 * that is NULL or no multiple of 8, or a pool that runs past the end of the
 * address space; E_CTX in an ISR; E_LIMIT when no pool is left. A refusal
 * changes nothing, the buffer included.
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
                                  TA_RNG1 | TA_RNG2 | TA_RNG3;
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
    mplcb->mplsz = mplsz;
    mplcb->bufptr = bufptr;
    *(tkmc_area *)bufptr = (tkmc_area){.size = (UW)mplsz, .used = 0};
  }

  EI(intsts);
  return mplid;
}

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
  if (!tkmc_id_in_range(mplid, CFN_MAX_MPLID)) {
    return E_ID;
  }
  if (pk_rmpl == NULL) {
    return E_PAR;
  }
  if (tkmc_in_isr()) {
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
  // Nothing takes a block yet, so the pool is the one free area of creation.
  pk_rmpl->frsz = mplcb->mplsz - TKMC_MPL_UNIT;
  pk_rmpl->maxsz = pk_rmpl->frsz;
  EI(intsts);
  return E_OK;
}

/**
 * @brief Deletes a variable-size memory pool.
 *
 * The buffer is the application's again, and the kernel does not touch it:
 * blocks that tasks still hold are not tracked and need not be returned.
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

  mplcb->mplid = mplid | TKMC_NOEXS_MASK;
  tkmc_list_add_tail(&mplcb->free_link, &tkmc_free_mplcb);

  EI(intsts);
  return E_OK;
}
