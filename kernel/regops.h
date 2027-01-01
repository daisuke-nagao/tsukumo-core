/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The checks that the calls on the registers of a task share. They are inline,
// so that neither file with such calls links the other.

#ifndef UUID_01A2D10F_D54C_77E2_A731_BF238CA2BF22
#define UUID_01A2D10F_D54C_77E2_A731_BF238CA2BF22

#include <tk/tkernel.h>

#include "context.h"
#include "object_id.h"
#include "task.h"

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

// The check order is that of the reference implementation: the context, the
// ID, then the task. TSK_SELF names the calling task, which is refused; an ISR
// has none, so for it TSK_SELF is an ID like any other that is out of range.
// The td_ calls pass isr_ok: a debugger calls them from an ISR, which they do
// not refuse with E_CTX.
static inline ER tkmc_regops_find_task(ID tskid, BOOL isr_ok, TCB **tcb) {
  const BOOL in_isr = tkmc_in_isr();
  if (in_isr && !isr_ok) {
    return E_CTX;
  }
  if (tskid == TSK_SELF && !in_isr && current != NULL) {
    return E_OBJ;
  }
  if (!tkmc_id_in_range(tskid, CFN_MAX_TSKID)) {
    return E_ID;
  }
  *tcb = &tkmc_tcbs[tskid - 1];
  return E_OK;
}

// Called with interrupts disabled for a task that is not the caller.
static inline ER tkmc_regops_state_error(const TCB *tcb) {
  if (tcb->tskstat == TTS_NOEXS) {
    return E_NOEXS;
  }
  // A dormant task has no saved registers: tk_sta_tsk() makes them.
  if (tcb->tskstat == TTS_DMT || tcb == current) {
    return E_OBJ;
  }
  return E_OK;
}

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A2D10F_D54C_77E2_A731_BF238CA2BF22 */
