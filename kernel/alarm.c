/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "alarm.h"

#include "context.h"
#include "object_id.h"

// The alarm handler control blocks, the slot of ID n at index n - 1.
ALMCB tkmc_almcbs[CFN_MAX_ALMID];
_Static_assert(CFN_MAX_ALMID < TKMC_NOEXS_MASK,
               "CFN_MAX_ALMID must be less than TKMC_NOEXS_MASK (0x80000000).");

void tkmc_init_almcb(void) {
  for (UINT i = 0; i < CFN_MAX_ALMID; ++i) {
    tkmc_almcbs[i] = (ALMCB){.almid = (ID)((i + 1) | TKMC_NOEXS_MASK)};
  }
}

static BOOL exists(const ALMCB *almcb) {
  return (almcb->almid & TKMC_NOEXS_MASK) == 0;
}

/**
 * @brief Create an alarm handler, stopped.
 *
 * @param pk_calm exinf, almatr (TA_HLNG or TA_ASM) and almhdr (not NULL). Each
 *        field is read once.
 * @return The ID, or E_PAR for a NULL packet, then E_RSATR for another
 *         attribute (TA_DSNAME included), then E_PAR for a NULL handler, then
 *         E_CTX in an ISR, then E_LIMIT when every slot is used. A refusal
 *         changes nothing. The lowest free ID is used.
 */
ID tk_cre_alm(CONST T_CALM *pk_calm) {
  if (pk_calm == NULL) {
    return E_PAR;
  }
  const ATR almatr = pk_calm->almatr;
  static const ATR VALID_ALMATR = TA_HLNG;
  if ((almatr & ~VALID_ALMATR) != 0) {
    return E_RSATR;
  }
  const FP almhdr = pk_calm->almhdr;
  if (almhdr == NULL) {
    return E_PAR;
  }
  if (tkmc_in_isr()) {
    return E_CTX;
  }

  UINT intsts;
  DI(intsts);
  ALMCB *almcb = NULL;
  for (UINT i = 0; i < CFN_MAX_ALMID; ++i) {
    if (!exists(&tkmc_almcbs[i])) {
      almcb = &tkmc_almcbs[i];
      break;
    }
  }
  if (almcb == NULL) {
    EI(intsts);
    return E_LIMIT;
  }

  const ID almid = almcb->almid & ~TKMC_NOEXS_MASK;
  *almcb = (ALMCB){.almid = almid,
                   .exinf = pk_calm->exinf,
                   .almatr = almatr,
                   .almhdr = almhdr};
  EI(intsts);
  return almid;
}

/**
 * @brief Delete an alarm handler. It is not called again.
 *
 * @return E_OK; E_ID for an ID out of range, then E_CTX in an ISR, then
 *         E_NOEXS if it is not created. A refusal changes nothing.
 */
ER tk_del_alm(ID almid) {
  if (!tkmc_id_in_range(almid, CFN_MAX_ALMID)) {
    return E_ID;
  }
  if (tkmc_in_isr()) {
    return E_CTX;
  }
  ALMCB *almcb = &tkmc_almcbs[almid - 1];

  UINT intsts;
  DI(intsts);
  if (!exists(almcb)) {
    EI(intsts);
    return E_NOEXS;
  }
  *almcb = (ALMCB){.almid = (ID)(almid | TKMC_NOEXS_MASK)};
  EI(intsts);
  return E_OK;
}
