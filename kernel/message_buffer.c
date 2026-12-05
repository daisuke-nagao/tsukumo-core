/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "message_buffer.h"
#include "context.h"
#include "list.h"
#include "object_id.h"

#include <tk/tkernel.h>

MBFCB tkmc_mbfcbs[CFN_MAX_MBFID];
_Static_assert(CFN_MAX_MBFID < TKMC_NOEXS_MASK,
               "CFN_MAX_MBFID must be less than TKMC_NOEXS_MASK (0x80000000).");
tkmc_list_head tkmc_free_mbfcb;

void tkmc_init_mbfcb(void) {
  tkmc_init_list_head(&tkmc_free_mbfcb);

  for (int i = 0; i < CFN_MAX_MBFID; ++i) {
    MBFCB *mbfcb = &tkmc_mbfcbs[i];
    *mbfcb = (MBFCB){
        .mbfid = (i + 1) | TKMC_NOEXS_MASK,
    };
    tkmc_init_list_head(&mbfcb->free_link);
    tkmc_list_add_tail(&mbfcb->free_link, &tkmc_free_mbfcb);
  }
}

ID tk_cre_mbf(CONST T_CMBF *pk_cmbf) {
  if (pk_cmbf == NULL) {
    return E_PAR;
  }

  const ATR mbfatr = pk_cmbf->mbfatr;
  static const ATR VALID_MBFATR = TA_TPRI | TA_USERBUF;
  if ((mbfatr & ~VALID_MBFATR) != 0) {
    return E_RSATR;
  }
  if ((mbfatr & TA_USERBUF) == 0) {
    return E_NOSPT;
  }

  const SZ bufsz = pk_cmbf->bufsz;
  const INT maxmsz = pk_cmbf->maxmsz;
  void *const bufptr = bufsz == 0 ? NULL : pk_cmbf->bufptr;
  if (bufsz < 0 || maxmsz <= 0 || (bufsz != 0 && bufptr == NULL)) {
    return E_PAR;
  }
  if (tkmc_in_isr()) {
    return E_CTX;
  }

  UINT intsts = 0;
  DI(intsts);

  ID mbfid = (ID)E_LIMIT;
  if (!tkmc_list_empty(&tkmc_free_mbfcb)) {
    MBFCB *mbfcb = tkmc_list_first_entry(&tkmc_free_mbfcb, MBFCB, free_link);
    tkmc_list_del(&mbfcb->free_link);
    tkmc_init_list_head(&mbfcb->free_link);

    mbfid = mbfcb->mbfid & ~TKMC_NOEXS_MASK;
    mbfcb->mbfid = mbfid;
    mbfcb->exinf = pk_cmbf->exinf;
    mbfcb->mbfatr = mbfatr;
    mbfcb->bufsz = bufsz;
    mbfcb->maxmsz = maxmsz;
    mbfcb->bufptr = bufptr;
  }

  EI(intsts);
  return mbfid;
}

ER tk_del_mbf(ID mbfid) {
  if (!tkmc_id_in_range(mbfid, CFN_MAX_MBFID)) {
    return E_ID;
  }
  if (tkmc_in_isr()) {
    return E_CTX;
  }

  MBFCB *mbfcb = &tkmc_mbfcbs[mbfid - 1];
  UINT intsts = 0;
  DI(intsts);

  if ((mbfcb->mbfid & TKMC_NOEXS_MASK) != 0) {
    EI(intsts);
    return E_NOEXS;
  }

  mbfcb->mbfid = mbfid | TKMC_NOEXS_MASK;
  mbfcb->exinf = NULL;
  mbfcb->mbfatr = 0;
  mbfcb->bufsz = 0;
  mbfcb->maxmsz = 0;
  mbfcb->bufptr = NULL;
  tkmc_init_list_head(&mbfcb->free_link);
  tkmc_list_add_tail(&mbfcb->free_link, &tkmc_free_mbfcb);

  EI(intsts);
  return E_OK;
}
