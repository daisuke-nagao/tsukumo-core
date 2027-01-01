/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "mutex.h"
#include <tk/dbgspt.h>

#include "context.h"
#include "dispatch.h"
#include "dsname.h"
#include "list.h"
#include "object_id.h"
#include "task.h"
#include "timer.h"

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
    tkmc_init_list_head(&mtxcb->held_link);
    tkmc_init_list_head(&mtxcb->wait_queue);
    tkmc_list_add_tail(&mtxcb->free_link, &tkmc_free_mtxcb);
  }
}

// Whether the wait queue is in the order of priority: under every protocol
// but TA_TFIFO.
static BOOL waits_by_priority(const MTXCB *mtxcb) {
  return (mtxcb->mtxatr & TA_CEILING) != TA_TFIFO;
}

static BOOL has_ceiling(const MTXCB *mtxcb) {
  return (mtxcb->mtxatr & TA_CEILING) == TA_CEILING;
}

static BOOL inherits(const MTXCB *mtxcb) {
  return (mtxcb->mtxatr & TA_CEILING) == TA_INHERIT;
}

// Whether the mutex can change the priority of its holder.
static BOOL affects_priority(const MTXCB *mtxcb) {
  return inherits(mtxcb) || has_ceiling(mtxcb);
}

PRI tkmc_mtx_priority(TCB *tcb) {
  PRI tskpri = tcb->bpri;
  MTXCB *mtxcb;
  tkmc_list_for_each_entry(mtxcb, &tcb->held_mtx, held_link) {
    if (has_ceiling(mtxcb) && mtxcb->ceilpri < tskpri) {
      tskpri = mtxcb->ceilpri;
    } else if (inherits(mtxcb) && !tkmc_list_empty(&mtxcb->wait_queue)) {
      // The queue is in the order of priority: the first waiter is the best.
      const PRI waiter =
          tkmc_list_first_entry(&mtxcb->wait_queue, TCB, winfo.wait_queue)
              ->tskpri;
      if (waiter < tskpri) {
        tskpri = waiter;
      }
    }
  }
  return tskpri;
}

// The holder of the TA_INHERIT mutex that the task waits for, or NULL.
static TCB *inherited_holder(const TCB *tcb) {
  if (!tkmc_is_waiting(tcb) || tcb->tskwait != TTW_MTX) {
    return NULL;
  }
  const MTXCB *mtxcb = tcb->winfo.mutex.mtxcb;
  return inherits(mtxcb) ? mtxcb->holder : NULL;
}

BOOL tkmc_mtx_allows_base_priority(TCB *tcb, PRI bpri) {
  MTXCB *mtxcb;
  tkmc_list_for_each_entry(mtxcb, &tcb->held_mtx, held_link) {
    if (has_ceiling(mtxcb) && bpri < mtxcb->ceilpri) {
      return FALSE;
    }
  }
  if (tkmc_is_waiting(tcb) && tcb->tskwait == TTW_MTX) {
    mtxcb = tcb->winfo.mutex.mtxcb;
    if (has_ceiling(mtxcb) && bpri < mtxcb->ceilpri) {
      return FALSE;
    }
  }
  return TRUE;
}

// Gives the task the priority that the mutexes it holds call for. A running
// task keeps the processor against the tasks of its new level. A task that
// waits for a TA_INHERIT mutex has its place in the queue changed, and the
// holder of that mutex is next. The walk ends where a priority does not
// change. Tasks that wait for each other (a deadlock) change no priority more
// than once around, but the count is bounded anyway: no chain is longer than
// the number of tasks.
static void update_priority(TCB *tcb) {
  for (UINT depth = 0; tcb != NULL && depth < CFN_MAX_TSKID; ++depth) {
    const PRI tskpri = tkmc_mtx_priority(tcb);
    if (tskpri == tcb->tskpri) {
      return;
    }
    tkmc_change_priority(tcb, tskpri, FALSE);
    tcb = inherited_holder(tcb);
  }
}

void tkmc_mtx_waiter_priority_changed(TCB *waiter) {
  update_priority(inherited_holder(waiter));
}

void tkmc_mtx_wait_left(MTXCB *mtxcb) {
  if (inherits(mtxcb) && mtxcb->holder != NULL) {
    update_priority(mtxcb->holder);
  }
}

// Makes tcb the holder of a mutex that has none. Interrupts must be disabled.
// The priority of a task always is the one that its mutexes call for, and a
// mutex without a protocol calls for none, so it leaves the priority right.
static void lock(MTXCB *mtxcb, TCB *tcb) {
  mtxcb->holder = tcb;
  tkmc_list_add_tail(&mtxcb->held_link, &tcb->held_mtx);
  if (affects_priority(mtxcb)) {
    update_priority(tcb);
  }
}

// Takes the mutex from its holder, and gives it to the first waiter, if any,
// whose wait ends (it is ready, or suspended if it is also suspended).
// Interrupts must be disabled. The caller schedules. The holder gets the
// priority of the mutexes it still holds, unless it is ending (reprice FALSE)
// or the mutex does not affect it.
static void unlock(MTXCB *mtxcb, BOOL reprice) {
  TCB *const holder = mtxcb->holder;
  tkmc_list_del(&mtxcb->held_link);
  tkmc_init_list_head(&mtxcb->held_link);
  mtxcb->holder = NULL;
  if (reprice && affects_priority(mtxcb)) {
    update_priority(holder);
  }
  if (!tkmc_list_empty(&mtxcb->wait_queue)) {
    TCB *first =
        tkmc_list_first_entry(&mtxcb->wait_queue, TCB, winfo.wait_queue);
    tkmc_complete_wait(first, E_OK);
    lock(mtxcb, first);
  }
}

void tkmc_mtx_unlock_all(TCB *tcb) {
  while (!tkmc_list_empty(&tcb->held_mtx)) {
    unlock(tkmc_list_first_entry(&tcb->held_mtx, MTXCB, held_link), FALSE);
  }
}

// The protocol is the two low bits of mtxatr (TA_TFIFO, TA_TPRI, TA_INHERIT,
// TA_CEILING). Without object names (TKM_USE_DSNAME) TA_DSNAME is reserved.
static const ATR VALID_MTXATR = TA_CEILING | TA_NODISWAI | TKMC_DSNAME_ATR;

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
    TKMC_KEEP_DSNAME(mtxcb, mtxatr, pk_cmtx);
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

  // Every waiter gets E_DLT, and the holder no longer holds the mutex.
  while (!tkmc_list_empty(&mtxcb->wait_queue)) {
    tkmc_complete_wait(
        tkmc_list_first_entry(&mtxcb->wait_queue, TCB, winfo.wait_queue),
        E_DLT);
  }
  if (mtxcb->holder != NULL) {
    TCB *const holder = mtxcb->holder;
    tkmc_list_del(&mtxcb->held_link);
    tkmc_init_list_head(&mtxcb->held_link);
    mtxcb->holder = NULL;
    update_priority(holder);
  }

  mtxcb->mtxid |= TKMC_NOEXS_MASK;
  mtxcb->exinf = NULL;
  mtxcb->mtxatr = 0;
  mtxcb->ceilpri = 0;
  tkmc_list_add_tail(&mtxcb->free_link, &tkmc_free_mtxcb);

  tkmc_dispatch_if_needed();
  EI(intsts);
  return E_OK;
}

static ER loc_mtx_ticks(ID mtxid, D tmout) {
  if (!tkmc_id_in_range(mtxid, CFN_MAX_MTXID)) {
    return E_ID;
  }
  if (tmout < TMO_FEVR) {
    return E_PAR;
  }

  MTXCB *mtxcb = &tkmc_mtxcbs[mtxid - 1];
  UINT intsts = 0;
  DI(intsts);
  if (!tkmc_can_block(intsts)) {
    EI(intsts);
    return E_CTX;
  }
  if ((mtxcb->mtxid & TKMC_NOEXS_MASK) != 0) {
    EI(intsts);
    return E_NOEXS;
  }

  TCB *tcb = current;
  if (tkmc_wait_disabled(tcb, TTW_MTX, mtxcb->mtxatr)) {
    EI(intsts);
    return E_DISWAI;
  }
  if (mtxcb->holder == tcb) {
    EI(intsts);
    return E_ILUSE;
  }
  if (has_ceiling(mtxcb) && tcb->bpri < mtxcb->ceilpri) {
    EI(intsts);
    return E_ILUSE;
  }
  if (mtxcb->holder == NULL) {
    lock(mtxcb, tcb);
    EI(intsts);
    return E_OK;
  }
  if (tmout == TMO_POL) {
    EI(intsts);
    return E_TMOUT;
  }

  tcb->winfo.mutex.mtxcb = mtxcb;
  tkmc_init_list_head(&tcb->winfo.wait_queue);
  tkmc_insert_waiter(&mtxcb->wait_queue, tcb, waits_by_priority(mtxcb));
  if (inherits(mtxcb)) {
    update_priority(mtxcb->holder);
  }
  tkmc_start_wait(tmout, TTW_MTX, mtxid, mtxcb->mtxatr);
  EI(intsts);

  // After the wait, re-disable interrupts and fetch the wakeup cause.
  DI(intsts);
  ER ercd = tkmc_take_wakeup_cause(current);
  EI(intsts);
  return ercd;
}

/**
 * @brief Lock a mutex, waiting for it if another task holds it.
 *
 * Under TA_CEILING the holder runs at the ceiling of the mutex if that is above
 * its priority, until it unlocks it.
 *
 * @param mtxid The mutex.
 * @param tmout TMO_POL, TMO_FEVR or a limit in milliseconds, counted as in
 *        tk_slp_tsk().
 * @return E_OK; E_ID; E_PAR for a tmout below TMO_FEVR; E_CTX with interrupts
 *         or dispatch disabled, without a task or in an ISR, checked before the
 *         mutex is looked at (see tk_wai_sem()); E_NOEXS; E_DISWAI if the
 *         caller disabled TTW_MTX with tk_dis_wai() and the mutex was not made
 *         with TA_NODISWAI, checked before E_ILUSE, so a free mutex and a poll
 *         are refused too, and a wait that tk_dis_wai() ends returns it as
 *         well; E_ILUSE when the caller holds the mutex already, or its base
 *         priority is above the ceiling of a TA_CEILING mutex (also for
 *         TMO_POL); E_TMOUT for a poll of a held mutex or a limit that ran
 *         out; E_RLWAI; E_DLT. A refusal changes nothing.
 */
ER tk_loc_mtx(ID mtxid, TMO tmout) {
  return loc_mtx_ticks(mtxid, tkmc_timeout_ticks(tmout));
}

/**
 * @brief Unlock a mutex the caller holds. The first waiter, if any, gets it.
 *
 * @return E_OK; E_ID; E_CTX in an ISR; E_NOEXS; E_ILUSE when the caller does
 *         not hold the mutex (also with no task). Not a wait call, so a task
 *         with interrupts disabled may call it. A refusal changes nothing.
 */
ER tk_unl_mtx(ID mtxid) {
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
  if (current == NULL || mtxcb->holder != current) {
    EI(intsts);
    return E_ILUSE;
  }

  unlock(mtxcb, TRUE);
  tkmc_dispatch_if_needed();
  EI(intsts);
  return E_OK;
}

static ER ref_mtx(ID mtxid, T_RMTX *pk_rmtx, BOOL isr_ok);

/**
 * @brief Refer to the state of a mutex.
 *
 * Writes into pk_rmtx: exinf as created, htsk (the holder, or 0) and wtsk (the
 * task that the next unlock serves, or 0). Not a wait call: a task with
 * interrupts disabled may call it, and so may start-up code before the first
 * task.
 *
 * @return E_OK; E_ID; E_PAR for a NULL pk_rmtx; E_CTX in an ISR; E_NOEXS. A
 *         refusal writes nothing into pk_rmtx.
 */
ER tk_ref_mtx(ID mtxid, T_RMTX *pk_rmtx) {
  return ref_mtx(mtxid, pk_rmtx, FALSE);
}

// The work of tk_ref_mtx(), and of td_ref_mtx() when isr_ok: an ISR is
// refused only when it is not.
static ER ref_mtx(ID mtxid, T_RMTX *pk_rmtx, BOOL isr_ok) {
  if (!tkmc_id_in_range(mtxid, CFN_MAX_MTXID)) {
    return E_ID;
  }
  if (pk_rmtx == NULL) {
    return E_PAR;
  }
  if (!isr_ok && tkmc_in_isr()) {
    return E_CTX;
  }

  MTXCB *mtxcb = &tkmc_mtxcbs[mtxid - 1];
  UINT intsts = 0;
  DI(intsts);
  if ((mtxcb->mtxid & TKMC_NOEXS_MASK) != 0) {
    EI(intsts);
    return E_NOEXS;
  }

  pk_rmtx->exinf = mtxcb->exinf;
  pk_rmtx->htsk = mtxcb->holder != NULL ? mtxcb->holder->tskid : 0;
  pk_rmtx->wtsk = tkmc_first_waiter_id(&mtxcb->wait_queue);
  EI(intsts);
  return E_OK;
}

// Refers to the state of the object as tk_ref_mtx() does, and an ISR may call
// it. See docs/kernel/behavior.md#debugger-support.
ER td_ref_mtx(ID mtxid, TD_RMTX *pk_rmtx) {
  return ref_mtx(mtxid, pk_rmtx, TRUE);
}

#if TKM_USE_DSNAME
ER tkmc_mtx_dsname(ID mtxid, UB **name) {
  MTXCB *const mtxcb = &tkmc_mtxcbs[mtxid - 1];
  return tkmc_find_dsname((mtxcb->mtxid & TKMC_NOEXS_MASK) == 0, mtxcb->mtxatr,
                          mtxcb->dsname, name);
}
#endif

/** @brief tk_loc_mtx() with a time limit in microseconds; see
 * tkmc_timeout_ticks_u() for how the limit is counted. */
ER tk_loc_mtx_u(ID mtxid, TMO_U tmout_u) {
  return loc_mtx_ticks(mtxid, tkmc_timeout_ticks_u(tmout_u));
}

// Refers to the mutex IDs in use, in ascending order. See
// docs/kernel/behavior.md#debugger-support.
INT td_lst_mtx(ID list[], INT nent) {
  if (!tkmc_id_list_valid(list, nent)) {
    return E_PAR;
  }
  INT count = 0;
  UINT intsts = 0;
  DI(intsts);
  for (UINT i = 0; i < CFN_MAX_MTXID; ++i) {
    if ((tkmc_mtxcbs[i].mtxid & TKMC_NOEXS_MASK) == 0) {
      tkmc_id_list_add(list, nent, &count, tkmc_mtxcbs[i].mtxid);
    }
  }
  EI(intsts);
  return count;
}

// Refers to the tasks that wait to lock the mutex, from the head of the wait
// queue. See docs/kernel/behavior.md#debugger-support.
INT td_mtx_que(ID mtxid, ID list[], INT nent) {
  if (!tkmc_id_in_range(mtxid, CFN_MAX_MTXID)) {
    return E_ID;
  }
  if (!tkmc_id_list_valid(list, nent)) {
    return E_PAR;
  }
  const MTXCB *cb = &tkmc_mtxcbs[mtxid - 1];
  UINT intsts = 0;
  DI(intsts);
  INT count = E_NOEXS;
  if ((cb->mtxid & TKMC_NOEXS_MASK) == 0) {
    count = tkmc_waiter_ids(&cb->wait_queue, list, nent);
  }
  EI(intsts);
  return count;
}

#define TKMC_SVC_WRAP_MUTEX
#include "svc_trace_wrappers.h"
