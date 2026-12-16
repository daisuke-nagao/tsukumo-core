/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "fixed_memory_pool.h"

#include "context.h"
#include "object_id.h"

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
 * TA_DSNAME included (TA_RNG0 to TA_RNG3 are accepted, as the kernel has one
 * protection level); E_NOSPT without TA_USERBUF, as the kernel cannot allocate
 * the buffer; E_PAR for a count or a size below 1, a size that is no multiple
 * of the size of a pointer, a pool of more than INT_MAX bytes, a bufptr that is
 * NULL or no multiple of the size of a pointer, or a pool that runs past the
 * end of the address space; E_CTX in an ISR; E_LIMIT when no pool is left. A
 * refusal changes nothing.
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
                                  TA_RNG1 | TA_RNG2 | TA_RNG3;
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
