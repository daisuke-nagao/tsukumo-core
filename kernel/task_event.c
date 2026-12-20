/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <tk/tkernel.h>

#include "context.h"
#include "dispatch.h"
#include "task.h"
#include "timer.h"

// The task events are numbered 1 to 8. The event n is bit n - 1 of tskevent, of
// the packet that tk_ref_tsk() fills and of the pattern of tk_wai_tev().
//
// A task that waits for events has the wait factor of each of them: its pattern
// moved up by EVENT_WAIT_SHIFT places has the bits TTW_EV1 to TTW_EV8.
enum {
  EVENT_COUNT = 8,
  ALL_EVENTS = (1 << EVENT_COUNT) - 1,
  EVENT_WAIT_SHIFT = 16
};

/**
 * @brief Send a task event to a task.
 *
 * Sets the event among those that occurred in the task. Only whether an event
 * occurred is kept, so a signal of an event that is already set changes
 * nothing.
 *
 * A task that waits in tk_wai_tev() for this event ends its wait: the events it
 * awaited are cleared, and its call returns the events that had occurred, this
 * one included, as they were before the clear. A task that waits for other
 * events, or for anything else, only gets the event.
 *
 * Any context may call it, with interrupts disabled too: it is not a wait
 * call.
 *
 * @param tskid The task, or TSK_SELF from a task.
 * @param tskevt The event number, 1 to 8.
 * @return E_OK; E_ID for an ID out of range, and for TSK_SELF from an ISR or
 *         before the first task; E_PAR for an event number outside 1 to 8;
 *         E_NOEXS; E_OBJ for a dormant task. The checks run in this order. A
 *         refusal changes nothing.
 */
ER tk_sig_tev(ID tskid, INT tskevt) {
  const ER idcheck = tkmc_check_tskid_or_self(tskid);
  if (idcheck != E_OK) {
    return idcheck;
  }
  if (tskevt < 1 || tskevt > EVENT_COUNT) {
    return E_PAR;
  }

  UINT intsts = 0;
  DI(intsts);
  TCB *tcb = tskid == TSK_SELF ? current : &tkmc_tcbs[tskid - 1];
  ER ercd = E_OK;
  if (tcb->tskstat == TTS_NOEXS) {
    ercd = E_NOEXS;
  } else if (tcb->tskstat == TTS_DMT) {
    ercd = E_OBJ;
  } else {
    tcb->tskevent |= 1U << (tskevt - 1);
    const UINT awaited = tkmc_is_waiting(tcb)
                             ? (tcb->tskwait >> EVENT_WAIT_SHIFT) & ALL_EVENTS
                             : 0;
    if ((tcb->tskevent & awaited) != 0) {
      tcb->winfo.task_event.tevptn = tcb->tskevent;
      tcb->tskevent &= ~awaited;
      tkmc_complete_wait(tcb, E_OK);
      tkmc_dispatch_if_needed();
    }
  }
  EI(intsts);
  return ercd;
}

static INT wai_tev_ticks(UINT waiptn, D tmout) {
  if (waiptn == 0 || (waiptn & ~(UINT)ALL_EVENTS) != 0 || tmout < TMO_FEVR) {
    return E_PAR;
  }

  UINT intsts = 0;
  DI(intsts);
  if (!tkmc_can_block(intsts)) {
    EI(intsts);
    return E_CTX;
  }

  TCB *tcb = current;
  if (tkmc_wait_disabled(tcb, waiptn << EVENT_WAIT_SHIFT, 0)) {
    EI(intsts);
    return E_DISWAI;
  }
  const UINT occurred = tcb->tskevent;
  if ((occurred & waiptn) != 0) {
    tcb->tskevent = occurred & ~waiptn;
    EI(intsts);
    return (INT)occurred;
  }
  if (tmout == TMO_POL) {
    EI(intsts);
    return E_TMOUT;
  }

  tkmc_start_wait(tmout, waiptn << EVENT_WAIT_SHIFT, 0, 0);
  EI(intsts);

  // The task runs again when its wait is over.
  DI(intsts);
  INT result = tkmc_take_wakeup_cause(tcb);
  if (result == E_OK) {
    result = (INT)tcb->winfo.task_event.tevptn;
  }
  EI(intsts);
  return result;
}

/**
 * @brief Wait until one of the task events in waiptn has occurred.
 *
 * If one has, the call does not wait: it clears the events in waiptn and
 * returns the events that had occurred before it cleared them, those not in
 * waiptn included. Otherwise it waits, for at most tmout, with the wait factor
 * of each event in waiptn (TTW_EV1 to TTW_EV8) and no object. The wait ends
 * when tk_sig_tev() sends one of those events, and the call returns the events
 * that had occurred as above.
 *
 * @param waiptn The events to wait for: an OR of one bit for each, bit n - 1
 *        for event n.
 * @param tmout TMO_POL, TMO_FEVR, or a time limit in ms, counted as in
 *        tk_slp_tsk().
 * @return The events that had occurred; E_PAR for a waiptn that is 0 or has a
 *         bit above bit 7, and for a tmout below TMO_FEVR; E_CTX if interrupts
 *         are disabled, no current task exists, dispatch is disabled or
 *         execution is in an ISR (see tk_slp_tsk()); E_DISWAI if the caller
 *         disabled the wait factor of an event in waiptn with tk_dis_wai(),
 *         even when an event in waiptn has occurred, and even for TMO_POL, and
 *         when tk_dis_wai() does that while the task waits; E_TMOUT when tmout
 *         ran out, and at once for TMO_POL when no awaited event occurred;
 *         E_RLWAI after tk_rel_wai(). The checks run in this order. A refusal
 *         changes nothing, and so does a failed poll.
 */
INT tk_wai_tev(UINT waiptn, TMO tmout) {
  return wai_tev_ticks(waiptn, tkmc_timeout_ticks(tmout));
}

/** @brief tk_wai_tev() with a time limit in microseconds; see
 * tkmc_timeout_ticks_u() for how the limit is counted. */
INT tk_wai_tev_u(UINT waiptn, TMO_U tmout_u) {
  return wai_tev_ticks(waiptn, tkmc_timeout_ticks_u(tmout_u));
}

#define TKMC_SVC_WRAP_TASK_EVENT
#include "svc_trace_wrappers.h"
