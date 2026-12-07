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

enum { HEADER_BYTES = 4 };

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
    mbfcb->frbufsz = bufsz;
    mbfcb->head = 0;
    mbfcb->tail = 0;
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
  // The ring's free size and positions are left: tk_cre_mbf() sets them.
  tkmc_init_list_head(&mbfcb->free_link);
  tkmc_list_add_tail(&mbfcb->free_link, &tkmc_free_mbfcb);

  EI(intsts);
  return E_OK;
}

// Byte by byte, wrapping at the end of the ring: neither the message nor
// bufptr need be aligned (TK_ALLOW_MISALIGN is false), and a word access at an
// odd offset would trap.
static void ring_write(MBFCB *mbfcb, CONST UB *src, INT n) {
  UB *const ring = mbfcb->bufptr;
  SZ pos = mbfcb->tail;
  for (INT i = 0; i < n; ++i) {
    ring[pos] = src[i];
    if (++pos == mbfcb->bufsz) {
      pos = 0;
    }
  }
  mbfcb->tail = pos;
}

static void ring_read(MBFCB *mbfcb, UB *dst, INT n) {
  CONST UB *const ring = mbfcb->bufptr;
  SZ pos = mbfcb->head;
  for (INT i = 0; i < n; ++i) {
    dst[i] = ring[pos];
    if (++pos == mbfcb->bufsz) {
      pos = 0;
    }
  }
  mbfcb->head = pos;
}

// Whether a message of msgsz (> 0) bytes fits in the free space with its size.
// Not 4 + msgsz <= frbufsz: that overflows INT for msgsz near INT_MAX, and
// maxmsz may be that large. frbufsz - 4 cannot overflow, as frbufsz >= 0, and
// is negative when even the size does not fit.
static BOOL fits(CONST MBFCB *mbfcb, INT msgsz) {
  return msgsz <= mbfcb->frbufsz - HEADER_BYTES;
}

/**
 * @brief Send a message to a message buffer.
 *
 * Copies msgsz bytes from msg into the ring, after its size, when they fit.
 * tmout is TMO_POL, TMO_FEVR, or 1 to INT_MAX ms.
 *
 * @return E_OK when the message was copied; E_ID; E_PAR for msgsz <= 0, a
 *         NULL msg or tmout below TMO_FEVR; E_CTX if there is no current
 *         task, execution is in an ISR, or interrupts are disabled (see
 *         tk_slp_tsk()), checked before the buffer is looked at; E_NOEXS;
 *         E_PAR for msgsz above maxmsz, after E_NOEXS because it needs the
 *         buffer; when the message does not fit, E_TMOUT for TMO_POL and
 *         E_NOSPT for any other tmout: send waits are not implemented yet.
 *         A refusal changes nothing.
 */
ER tk_snd_mbf(ID mbfid, CONST void *msg, INT msgsz, TMO tmout) {
  if (!tkmc_id_in_range(mbfid, CFN_MAX_MBFID)) {
    return E_ID;
  }
  if (msgsz <= 0 || msg == NULL || tmout < TMO_FEVR) {
    return E_PAR;
  }
  MBFCB *mbfcb = &tkmc_mbfcbs[mbfid - 1];
  UINT intsts = 0;

  DI(intsts);
  if (!tkmc_can_block(intsts)) {
    EI(intsts);
    return E_CTX;
  }
  if ((mbfcb->mbfid & TKMC_NOEXS_MASK) != 0) {
    EI(intsts);
    return E_NOEXS;
  }
  if (msgsz > mbfcb->maxmsz) {
    EI(intsts);
    return E_PAR;
  }
  if (!fits(mbfcb, msgsz)) {
    EI(intsts);
    return tmout == TMO_POL ? E_TMOUT : E_NOSPT;
  }

  UB header[HEADER_BYTES] = {(UB)msgsz, (UB)(msgsz >> 8), (UB)(msgsz >> 16),
                             (UB)(msgsz >> 24)};
  ring_write(mbfcb, header, HEADER_BYTES);
  ring_write(mbfcb, msg, msgsz);
  mbfcb->frbufsz -= HEADER_BYTES + msgsz;

  EI(intsts);
  return E_OK;
}

/**
 * @brief Receive a message from a message buffer.
 *
 * Copies the oldest message into msg, which must hold maxmsz bytes; only the
 * bytes of the message are written. tmout is TMO_POL, TMO_FEVR, or 1 to
 * INT_MAX ms.
 *
 * @return The size of the message; E_ID; E_PAR for a NULL msg or tmout below
 *         TMO_FEVR; E_CTX as for tk_snd_mbf(); E_NOEXS; when the ring is
 *         empty, E_TMOUT for TMO_POL and E_NOSPT for any other tmout:
 *         receive waits are not implemented yet. A refusal changes nothing.
 */
INT tk_rcv_mbf(ID mbfid, void *msg, TMO tmout) {
  if (!tkmc_id_in_range(mbfid, CFN_MAX_MBFID)) {
    return E_ID;
  }
  if (msg == NULL || tmout < TMO_FEVR) {
    return E_PAR;
  }
  MBFCB *mbfcb = &tkmc_mbfcbs[mbfid - 1];
  UINT intsts = 0;

  DI(intsts);
  if (!tkmc_can_block(intsts)) {
    EI(intsts);
    return E_CTX;
  }
  if ((mbfcb->mbfid & TKMC_NOEXS_MASK) != 0) {
    EI(intsts);
    return E_NOEXS;
  }
  if (mbfcb->frbufsz == mbfcb->bufsz) {
    EI(intsts);
    return tmout == TMO_POL ? E_TMOUT : E_NOSPT;
  }

  UB header[HEADER_BYTES];
  ring_read(mbfcb, header, HEADER_BYTES);
  const INT msgsz = (INT)((UW)header[0] | (UW)header[1] << 8 |
                          (UW)header[2] << 16 | (UW)header[3] << 24);
  ring_read(mbfcb, msg, msgsz);
  mbfcb->frbufsz += HEADER_BYTES + msgsz;

  EI(intsts);
  return msgsz;
}
