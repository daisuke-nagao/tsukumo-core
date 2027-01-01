/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "message_buffer.h"
#include "context.h"
#include "dispatch.h"
#include "dsname.h"
#include "list.h"
#include "object_id.h"
#include "task.h"
#include "timer.h"
#include <tk/dbgspt.h>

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
    tkmc_init_list_head(&mbfcb->recv_queue);
    tkmc_init_list_head(&mbfcb->send_queue);
    tkmc_list_add_tail(&mbfcb->free_link, &tkmc_free_mbfcb);
  }
}

ID tk_cre_mbf(CONST T_CMBF *pk_cmbf) {
  if (pk_cmbf == NULL) {
    return E_PAR;
  }

  const ATR mbfatr = pk_cmbf->mbfatr;
  static const ATR VALID_MBFATR =
      TA_TPRI | TA_USERBUF | TA_NODISWAI | TKMC_DSNAME_ATR;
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
    TKMC_KEEP_DSNAME(mbfcb, mbfatr, pk_cmbf);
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

// Ends the wait of every task on queue with E_DLT.
static void release_all(tkmc_list_head *queue) {
  while (!tkmc_list_empty(queue)) {
    tkmc_complete_wait(tkmc_list_first_entry(queue, TCB, winfo.wait_queue),
                       E_DLT);
  }
}

/**
 * @brief Delete a message buffer.
 *
 * Tasks waiting to send to it or to receive from it end their wait with
 * E_DLT; the messages of the senders are not sent. Messages still in the ring
 * are discarded; the ring's memory is the application's again. Interrupts are
 * disabled for a time that grows with the number of waiting tasks, at most
 * CFN_MAX_TSKID.
 *
 * @return E_OK; E_ID; E_CTX in an ISR; E_NOEXS.
 */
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

  release_all(&mbfcb->recv_queue);
  release_all(&mbfcb->send_queue);

  mbfcb->mbfid = mbfid | TKMC_NOEXS_MASK;
  mbfcb->exinf = NULL;
  mbfcb->mbfatr = 0;
  mbfcb->bufsz = 0;
  mbfcb->maxmsz = 0;
  mbfcb->bufptr = NULL;
  // The ring's free size and positions are left: tk_cre_mbf() sets them. The
  // wait queues are empty again, for the next buffer in this block.
  tkmc_init_list_head(&mbfcb->free_link);
  tkmc_list_add_tail(&mbfcb->free_link, &tkmc_free_mbfcb);

  tkmc_dispatch_if_needed();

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

// Not tkmc_memcpy(): the PC unit tests build the kernel without memcpy.c,
// whose memcpy alias would clash with the C library's.
static void copy_bytes(UB *dst, CONST UB *src, INT n) {
  for (INT i = 0; i < n; ++i) {
    dst[i] = src[i];
  }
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

// Writes a message that fits into the ring, after its size.
static void ring_put(MBFCB *mbfcb, CONST UB *msg, INT msgsz) {
  UB header[HEADER_BYTES] = {(UB)msgsz, (UB)(msgsz >> 8), (UB)(msgsz >> 16),
                             (UB)(msgsz >> 24)};
  ring_write(mbfcb, header, HEADER_BYTES);
  ring_write(mbfcb, msg, msgsz);
  mbfcb->frbufsz -= HEADER_BYTES + msgsz;
}

// Takes the oldest message out of a ring that is not empty, into msg, and
// returns its size.
static INT ring_get(MBFCB *mbfcb, UB *msg) {
  UB header[HEADER_BYTES];
  ring_read(mbfcb, header, HEADER_BYTES);
  const INT msgsz = (INT)((UW)header[0] | (UW)header[1] << 8 |
                          (UW)header[2] << 16 | (UW)header[3] << 24);
  ring_read(mbfcb, msg, msgsz);
  mbfcb->frbufsz += HEADER_BYTES + msgsz;
  return msgsz;
}

// See message_buffer.h. A later message, though it would fit, does not go
// ahead of the first that does not: the order of the send queue is the order
// the messages go into the ring.
BOOL tkmc_mbf_send_waiting_messages(MBFCB *mbfcb) {
  BOOL sent = FALSE;
  while (!tkmc_list_empty(&mbfcb->send_queue)) {
    TCB *tcb = tkmc_list_first_entry(&mbfcb->send_queue, TCB, winfo.wait_queue);
    const INT msgsz = tcb->winfo.message_buffer.msgsz;
    if (!fits(mbfcb, msgsz)) {
      break;
    }
    ring_put(mbfcb, tcb->winfo.message_buffer.sndmsg, msgsz);
    tkmc_complete_wait(tcb, E_OK);
    sent = TRUE;
  }
  return sent;
}

// Whether a send that no receiver waits for may write its message into the
// ring now: it fits, and the send would be the first in the send queue. Under
// TA_TPRI a send of a higher priority than the first sender would go ahead of
// it; any other goes behind the senders there and may not take the room before
// them.
static BOOL may_send_at_once(CONST MBFCB *mbfcb, INT msgsz) {
  if (!tkmc_list_empty(&mbfcb->send_queue)) {
    const TCB *first =
        tkmc_list_first_entry(&mbfcb->send_queue, TCB, winfo.wait_queue);
    if ((mbfcb->mbfatr & TA_TPRI) == 0 || current->tskpri >= first->tskpri) {
      return FALSE;
    }
  }
  return fits(mbfcb, msgsz);
}

static ER snd_mbf_ticks(ID mbfid, CONST void *msg, INT msgsz, D tmout) {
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
  if (tkmc_wait_disabled(current, TTW_SMBF, mbfcb->mbfatr)) {
    EI(intsts);
    return E_DISWAI;
  }
  // After the size check: the receiver's buffer holds maxmsz bytes.
  if (!tkmc_list_empty(&mbfcb->recv_queue)) {
    TCB *tcb = tkmc_list_first_entry(&mbfcb->recv_queue, TCB, winfo.wait_queue);
    copy_bytes(tcb->winfo.message_buffer.msg, msg, msgsz);
    tcb->winfo.message_buffer.msgsz = msgsz;
    tkmc_complete_wait(tcb, E_OK);
    tkmc_dispatch_if_needed();
    EI(intsts);
    return E_OK;
  }
  if (may_send_at_once(mbfcb, msgsz)) {
    ring_put(mbfcb, msg, msgsz);
    EI(intsts);
    return E_OK;
  }
  if (tmout == TMO_POL) {
    EI(intsts);
    return E_TMOUT;
  }

  current->winfo.message_buffer.mbfcb = mbfcb;
  current->winfo.message_buffer.sndmsg = msg;
  current->winfo.message_buffer.msgsz = msgsz;
  tkmc_insert_waiter(&mbfcb->send_queue, current,
                     (mbfcb->mbfatr & TA_TPRI) != 0);
  tkmc_start_wait(tmout, TTW_SMBF, mbfid, mbfcb->mbfatr);
  EI(intsts);

  DI(intsts);
  const ER ercd = tkmc_take_wakeup_cause(current);
  current->winfo.message_buffer.sndmsg = NULL;
  EI(intsts);
  return ercd;
}

/**
 * @brief Send a message to a message buffer.
 *
 * When a task waits to receive, copies the message straight into the buffer
 * of the first one, whatever the size of the ring, and ends its wait.
 * Otherwise copies msgsz bytes from msg into the ring, after its size, when
 * they fit and no task waits to send before this one (under TA_TPRI, none of
 * the same or a higher priority). Otherwise the task waits to send, in the
 * order it began or under TA_TPRI by priority, until its message goes on: a
 * receive takes it or makes room for it, or the senders before it leave. msg
 * must stay valid while the task waits.
 * tmout is TMO_POL, TMO_FEVR, or 1 to INT_MAX ms, counted as in tk_slp_tsk().
 *
 * @return E_OK when the message was copied; E_ID; E_PAR for msgsz <= 0, a
 *         NULL msg or tmout below TMO_FEVR; E_CTX if there is no current
 *         task, execution is in an ISR, or interrupts or dispatch are disabled
 *         (see tk_slp_tsk()), checked before the buffer is looked at; E_NOEXS;
 *         E_PAR for msgsz above maxmsz, after E_NOEXS because it needs the
 *         buffer; E_DISWAI if the caller disabled TTW_SMBF with tk_dis_wai()
 *         and the buffer was not made with TA_NODISWAI, checked after that
 *         E_PAR, so a message that a waiting receiver would take, one that fits
 *         into the ring and a poll are refused too, and a wait that
 *         tk_dis_wai() ends returns it as well; E_TMOUT at once for
 *         TMO_POL when the message would wait, or when tmout runs out; E_RLWAI
 *         after tk_rel_wai(); E_DLT when the buffer is deleted. Only E_OK sends
 *         the message, and a refusal changes nothing.
 */
ER tk_snd_mbf(ID mbfid, CONST void *msg, INT msgsz, TMO tmout) {
  return snd_mbf_ticks(mbfid, msg, msgsz, tkmc_timeout_ticks(tmout));
}

// Waits until a send copies a message into msg, and returns its size or why
// the wait ended. Interrupts are disabled on entry, and intsts is what DI()
// saved; they are restored on return.
static INT wait_to_receive(MBFCB *mbfcb, void *msg, D tmout, UINT intsts) {
  current->winfo.message_buffer.msg = msg;
  current->winfo.message_buffer.msgsz = 0;
  tkmc_insert_waiter(&mbfcb->recv_queue, current, FALSE);
  tkmc_start_wait(tmout, TTW_RMBF, mbfcb->mbfid, mbfcb->mbfatr);
  EI(intsts);

  DI(intsts);
  const ER ercd = tkmc_take_wakeup_cause(current);
  const INT msgsz = current->winfo.message_buffer.msgsz;
  current->winfo.message_buffer.msg = NULL;
  EI(intsts);
  return ercd == E_OK ? msgsz : ercd;
}

static INT rcv_mbf_ticks(ID mbfid, void *msg, D tmout) {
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
  if (tkmc_wait_disabled(current, TTW_RMBF, mbfcb->mbfatr)) {
    EI(intsts);
    return E_DISWAI;
  }

  INT msgsz;
  BOOL woke = FALSE;
  if (mbfcb->frbufsz != mbfcb->bufsz) {
    msgsz = ring_get(mbfcb, msg);
  } else if (!tkmc_list_empty(&mbfcb->send_queue)) {
    TCB *tcb = tkmc_list_first_entry(&mbfcb->send_queue, TCB, winfo.wait_queue);
    msgsz = tcb->winfo.message_buffer.msgsz;
    copy_bytes(msg, tcb->winfo.message_buffer.sndmsg, msgsz);
    tkmc_complete_wait(tcb, E_OK);
    woke = TRUE;
  } else if (tmout == TMO_POL) {
    EI(intsts);
    return E_TMOUT;
  } else {
    return wait_to_receive(mbfcb, msg, tmout, intsts);
  }

  if (tkmc_mbf_send_waiting_messages(mbfcb)) {
    woke = TRUE;
  }
  if (woke) {
    tkmc_dispatch_if_needed();
  }
  EI(intsts);
  return msgsz;
}

/**
 * @brief Receive a message from a message buffer.
 *
 * Copies the oldest message into msg, which must hold maxmsz bytes; only the
 * bytes of the message are written. When the ring is empty and a task waits
 * to send, its message is the oldest: it is copied straight from the first
 * sender, whatever the size of the ring. When neither holds a message the task
 * waits, in the order it began, for a send to copy one into msg. A receive
 * then sends the messages of the waiting senders that fit into the ring, in
 * their order, up to the first that does not; interrupts are disabled for a
 * time that grows with the bytes and the number of those senders. tmout is
 * TMO_POL, TMO_FEVR, or 1 to INT_MAX ms, counted as in tk_slp_tsk().
 *
 * @return The size of the message; E_ID; E_PAR for a NULL msg or tmout below
 *         TMO_FEVR; E_CTX as for tk_snd_mbf(); E_NOEXS; E_DISWAI if the caller
 *         disabled TTW_RMBF with tk_dis_wai() and the buffer was not made with
 *         TA_NODISWAI, so a message in the ring, one that a waiting sender
 *         would give and a poll are refused too, and a wait that tk_dis_wai()
 *         ends returns it as well; E_TMOUT at once for TMO_POL
 *         when there is no message, or when tmout runs out; E_RLWAI after
 *         tk_rel_wai(); E_DLT when the buffer is deleted. Only a message that
 *         was received writes msg, and a refusal changes nothing.
 */
INT tk_rcv_mbf(ID mbfid, void *msg, TMO tmout) {
  return rcv_mbf_ticks(mbfid, msg, tkmc_timeout_ticks(tmout));
}

// The size of the oldest message in a ring that is not empty, read without
// taking the message.
static INT ring_peek_size(CONST MBFCB *mbfcb) {
  CONST UB *const ring = mbfcb->bufptr;
  SZ pos = mbfcb->head;
  UW msgsz = 0;
  for (INT i = 0; i < HEADER_BYTES; ++i) {
    msgsz |= (UW)ring[pos] << (8 * i);
    if (++pos == mbfcb->bufsz) {
      pos = 0;
    }
  }
  return (INT)msgsz;
}

static ER ref_mbf(ID mbfid, T_RMBF *pk_rmbf, BOOL isr_ok);

/**
 * @brief Refer to the state of a message buffer.
 *
 * Writes into pk_rmbf: exinf and maxmsz as created; wtsk and stsk, the first
 * task waiting to receive and the first waiting to send, or 0; msgsz, the size
 * of the message the next receive takes: the oldest message in the ring, or
 * when the ring is empty the message of the first waiting sender, or 0 when
 * there is neither; and frbufsz, the free bytes of the ring, in which each
 * message takes its 4-byte size and its body. It is not a wait call: a task
 * may call it with interrupts disabled, and the start-up code before the
 * first task.
 *
 * @return E_OK; E_ID; E_PAR for a NULL pk_rmbf; E_CTX in an ISR; E_NOEXS. A
 *         refusal writes nothing into pk_rmbf.
 */
ER tk_ref_mbf(ID mbfid, T_RMBF *pk_rmbf) {
  return ref_mbf(mbfid, pk_rmbf, FALSE);
}

// The work of tk_ref_mbf(), and of td_ref_mbf() when isr_ok: an ISR is
// refused only when it is not.
static ER ref_mbf(ID mbfid, T_RMBF *pk_rmbf, BOOL isr_ok) {
  if (!tkmc_id_in_range(mbfid, CFN_MAX_MBFID)) {
    return E_ID;
  }
  if (pk_rmbf == NULL) {
    return E_PAR;
  }
  if (!isr_ok && tkmc_in_isr()) {
    return E_CTX;
  }

  MBFCB *mbfcb = &tkmc_mbfcbs[mbfid - 1];
  UINT intsts = 0;
  DI(intsts);
  if ((mbfcb->mbfid & TKMC_NOEXS_MASK) != 0) {
    EI(intsts);
    return E_NOEXS;
  }

  INT msgsz = 0;
  if (mbfcb->frbufsz != mbfcb->bufsz) {
    msgsz = ring_peek_size(mbfcb);
  } else if (!tkmc_list_empty(&mbfcb->send_queue)) {
    // As tk_rcv_mbf() takes it from the first sender.
    msgsz = tkmc_list_first_entry(&mbfcb->send_queue, TCB, winfo.wait_queue)
                ->winfo.message_buffer.msgsz;
  }
  pk_rmbf->exinf = mbfcb->exinf;
  pk_rmbf->wtsk = tkmc_first_waiter_id(&mbfcb->recv_queue);
  pk_rmbf->stsk = tkmc_first_waiter_id(&mbfcb->send_queue);
  pk_rmbf->msgsz = msgsz;
  pk_rmbf->frbufsz = mbfcb->frbufsz;
  pk_rmbf->maxmsz = mbfcb->maxmsz;
  EI(intsts);
  return E_OK;
}

// Refers to the state of the object as tk_ref_mbf() does, and an ISR may call
// it. See docs/kernel/behavior.md#debugger-support.
ER td_ref_mbf(ID mbfid, TD_RMBF *pk_rmbf) {
  return ref_mbf(mbfid, pk_rmbf, TRUE);
}

/** @brief tk_snd_mbf() with a time limit in microseconds; see
 * tkmc_timeout_ticks_u() for how the limit is counted. */
ER tk_snd_mbf_u(ID mbfid, CONST void *msg, INT msgsz, TMO_U tmout_u) {
  return snd_mbf_ticks(mbfid, msg, msgsz, tkmc_timeout_ticks_u(tmout_u));
}

/** @brief tk_rcv_mbf() with a time limit in microseconds; see
 * tkmc_timeout_ticks_u() for how the limit is counted. */
INT tk_rcv_mbf_u(ID mbfid, void *msg, TMO_U tmout_u) {
  return rcv_mbf_ticks(mbfid, msg, tkmc_timeout_ticks_u(tmout_u));
}

#if TKM_USE_DSNAME
ER tkmc_mbf_dsname(ID mbfid, UB **name) {
  MBFCB *const mbfcb = &tkmc_mbfcbs[mbfid - 1];
  return tkmc_find_dsname((mbfcb->mbfid & TKMC_NOEXS_MASK) == 0, mbfcb->mbfatr,
                          mbfcb->dsname, name);
}
#endif

// Refers to the message buffer IDs in use, in ascending order. See
// docs/kernel/behavior.md#debugger-support.
INT td_lst_mbf(ID list[], INT nent) {
  if (!tkmc_id_list_valid(list, nent)) {
    return E_PAR;
  }
  INT count = 0;
  UINT intsts = 0;
  DI(intsts);
  for (UINT i = 0; i < CFN_MAX_MBFID; ++i) {
    if ((tkmc_mbfcbs[i].mbfid & TKMC_NOEXS_MASK) == 0) {
      tkmc_id_list_add(list, nent, &count, tkmc_mbfcbs[i].mbfid);
    }
  }
  EI(intsts);
  return count;
}

// Refers to the tasks that wait to send to the message buffer, from the head of
// the wait queue. See docs/kernel/behavior.md#debugger-support.
INT td_smbf_que(ID mbfid, ID list[], INT nent) {
  if (!tkmc_id_in_range(mbfid, CFN_MAX_MBFID)) {
    return E_ID;
  }
  if (!tkmc_id_list_valid(list, nent)) {
    return E_PAR;
  }
  const MBFCB *cb = &tkmc_mbfcbs[mbfid - 1];
  UINT intsts = 0;
  DI(intsts);
  INT count = E_NOEXS;
  if ((cb->mbfid & TKMC_NOEXS_MASK) == 0) {
    count = tkmc_waiter_ids(&cb->send_queue, list, nent);
  }
  EI(intsts);
  return count;
}

// Refers to the tasks that wait to receive from the message buffer, from the
// head of the wait queue. See docs/kernel/behavior.md#debugger-support.
INT td_rmbf_que(ID mbfid, ID list[], INT nent) {
  if (!tkmc_id_in_range(mbfid, CFN_MAX_MBFID)) {
    return E_ID;
  }
  if (!tkmc_id_list_valid(list, nent)) {
    return E_PAR;
  }
  const MBFCB *cb = &tkmc_mbfcbs[mbfid - 1];
  UINT intsts = 0;
  DI(intsts);
  INT count = E_NOEXS;
  if ((cb->mbfid & TKMC_NOEXS_MASK) == 0) {
    count = tkmc_waiter_ids(&cb->recv_queue, list, nent);
  }
  EI(intsts);
  return count;
}

#define TKMC_SVC_WRAP_MESSAGE_BUFFER
#include "svc_trace_wrappers.h"
