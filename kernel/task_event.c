/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <tk/tkernel.h>

#include "task.h"

// The task events are numbered 1 to 8, and the event n is bit n - 1 of tskevent
// (and of the packet that tk_ref_tsk() fills).
enum { EVENT_COUNT = 8 };

/**
 * @brief Send a task event to a task.
 *
 * Sets the event among those that occurred in the task. Only whether an event
 * occurred is kept, so a signal of an event that is already set changes
 * nothing.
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
  }
  EI(intsts);
  return ercd;
}
