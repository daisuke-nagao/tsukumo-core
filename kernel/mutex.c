/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "mutex.h"

#include "context.h"
#include "list.h"
#include "object_id.h"

#include <tk/tkernel.h>

MTXCB tkmc_mtxcbs[CFN_MAX_MTXID];
_Static_assert(CFN_MAX_MTXID < TKMC_NOEXS_MASK,
               "CFN_MAX_MTXID must be less than TKMC_NOEXS_MASK (0x80000000).");
tkmc_list_head tkmc_free_mtxcb;

void tkmc_init_mtxcb(void) {
  tkmc_init_list_head(&tkmc_free_mtxcb);

  for (int i = 0; i < CFN_MAX_MTXID; ++i) {
    MTXCB *mtxcb = &tkmc_mtxcbs[i];
    *mtxcb = (MTXCB){
        .mtxid = (i + 1) | TKMC_NOEXS_MASK,
    };
    tkmc_init_list_head(&mtxcb->free_link);
    tkmc_list_add_tail(&mtxcb->free_link, &tkmc_free_mtxcb);
  }
}

// The protocol is the two low bits of mtxatr (TA_TFIFO, TA_TPRI, TA_INHERIT,
// TA_CEILING). The kernel supports neither TA_DSNAME nor TA_NODISWAI, so they
// are reserved.
static const ATR VALID_MTXATR = TA_CEILING;

/**
 * @brief Create a mutex.
 *
 * @param pk_cmtx The creation packet. ceilpri is read only under TA_CEILING.
 * @return The mutex ID. Otherwise E_PAR for a NULL packet, then E_RSATR for an
 *         attribute the kernel does not support, then E_PAR for a ceiling
 *         outside 1 to CFN_MAX_PRI under TA_CEILING, then E_CTX in an ISR, then
 *         E_LIMIT when no mutex is left. A refusal changes nothing.
 */
ID tk_cre_mtx(CONST T_CMTX *pk_cmtx) {
  if (pk_cmtx == NULL) {
    return E_PAR;
  }

  // Each field is read once, so a packet that changes during the call cannot
  // get a value past the checks.
  const ATR mtxatr = pk_cmtx->mtxatr;
  const PRI ceilpri = pk_cmtx->ceilpri;
  if ((mtxatr & ~VALID_MTXATR) != 0) {
    return E_RSATR;
  }
  if ((mtxatr & TA_CEILING) == TA_CEILING &&
      (ceilpri < 1 || ceilpri > CFN_MAX_PRI)) {
    return E_PAR;
  }
  if (tkmc_in_isr()) {
    return E_CTX;
  }

  UINT intsts = 0;
  DI(intsts);

  ID mtxid = (ID)E_LIMIT;
  if (!tkmc_list_empty(&tkmc_free_mtxcb)) {
    MTXCB *mtxcb = tkmc_list_first_entry(&tkmc_free_mtxcb, MTXCB, free_link);
    tkmc_list_del(&mtxcb->free_link);
    tkmc_init_list_head(&mtxcb->free_link);

    mtxid = mtxcb->mtxid & ~TKMC_NOEXS_MASK;
    mtxcb->mtxid = mtxid;
    mtxcb->exinf = pk_cmtx->exinf;
    mtxcb->mtxatr = mtxatr;
    mtxcb->ceilpri = ceilpri;
  }

  EI(intsts);
  return mtxid;
}

/**
 * @brief Delete a mutex.
 *
 * @return E_OK; E_ID; E_CTX in an ISR; E_NOEXS. A refusal changes nothing.
 */
ER tk_del_mtx(ID mtxid) {
  if (!tkmc_id_in_range(mtxid, CFN_MAX_MTXID)) {
    return E_ID;
  }
  if (tkmc_in_isr()) {
    return E_CTX;
  }

  MTXCB *mtxcb = &tkmc_mtxcbs[mtxid - 1];
  UINT intsts = 0;
  DI(intsts);

  if ((mtxcb->mtxid & TKMC_NOEXS_MASK) != 0) {
    EI(intsts);
    return E_NOEXS;
  }

  mtxcb->mtxid |= TKMC_NOEXS_MASK;
  mtxcb->exinf = NULL;
  mtxcb->mtxatr = 0;
  mtxcb->ceilpri = 0;
  tkmc_list_add_tail(&mtxcb->free_link, &tkmc_free_mtxcb);

  EI(intsts);
  return E_OK;
}
