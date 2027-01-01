/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <tk/dbgspt.h>
#include <tk/tkernel.h>

#include "fpu.h"
#include "regops.h"
#include "task.h"

// The FPU is the coprocessor 0 (TA_FPU is TA_COP0), and there is no other.
enum { FPU_COPNO = 0 };

// fcsr has the exception flags in bits 0 to 4 and the rounding mode above them.
// The modes 5 and 6 are reserved, 7 is no mode for fcsr, and the bits above the
// mode are 0, so the whole rest of the word is a mode or is wrong.
enum { FCSR_MODE_SHIFT = 5, FCSR_LAST_MODE = 4 };

// The order of the checks is that of tk_get_reg(), with the coprocessor and the
// packet after the ID, where they need no look at the task.
static ER find_task(ID tskid, INT copno, const void *packet, TCB **tcb) {
  const ER ercd = tkmc_regops_find_task(tskid, FALSE, tcb);
  if (ercd != E_OK) {
    return ercd;
  }
  return copno == FPU_COPNO && packet != NULL ? E_OK : E_PAR;
}

// Called with interrupts disabled. The attribute stays as long as the task
// exists, so it comes after the state.
static ER state_error(const TCB *tcb) {
  const ER ercd = tkmc_regops_state_error(tcb);
  if (ercd != E_OK) {
    return ercd;
  }
  return (tcb->tskatr & TA_FPU) != 0 ? E_OK : E_PAR;
}

ER tk_get_cpr(ID tskid, INT copno, T_COPREGS *pk_copregs) {
  TCB *tcb = NULL;
  ER ercd = find_task(tskid, copno, pk_copregs, &tcb);
  if (ercd != E_OK) {
    return ercd;
  }

  UINT intsts = 0;
  DI(intsts);
  ercd = state_error(tcb);
  if (ercd == E_OK) {
    pk_copregs->cop0 = tkmc_fpu_context(tcb)->registers;
  }
  EI(intsts);
  return ercd;
}

ER tk_set_cpr(ID tskid, INT copno, CONST T_COPREGS *pk_copregs) {
  TCB *tcb = NULL;
  ER ercd = find_task(tskid, copno, pk_copregs, &tcb);
  if (ercd != E_OK) {
    return ercd;
  }

  UINT intsts = 0;
  DI(intsts);
  ercd = state_error(tcb);
  if (ercd == E_OK) {
    if ((pk_copregs->cop0.fcsr >> FCSR_MODE_SHIFT) > FCSR_LAST_MODE) {
      ercd = E_PAR;
    } else {
      tkmc_fpu_context(tcb)->registers = pk_copregs->cop0;
    }
  }
  EI(intsts);
  return ercd;
}

#define TKMC_SVC_WRAP_FPU_REGOPS
#include "svc_trace_wrappers.h"
