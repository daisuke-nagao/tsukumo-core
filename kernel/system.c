/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "context.h"
#include "dispatch.h"
#include "task.h"
#include <tk/dbgspt.h>

/**
 * @brief Refer to the ID of the running task.
 *
 * Any context may call it, with interrupts disabled too. An ISR gets the task
 * that it interrupted, which is still the running task until the switch at the
 * end of the handler.
 *
 * @return The ID of the running task, or 0 before the first task starts.
 */
ID tk_get_tid(void) {
  // No DI(): current changes only when the CPU leaves the running task for
  // another one, and a task that was switched out finds itself current again
  // when it resumes.
  return current != NULL ? current->tskid : 0;
}

/**
 * @brief Refer to the kernel version.
 *
 * Writes into pk_rver the packet T_RVER describes: spver is the version of the
 * specification that the kernel follows, and maker, prid, prver and prno are 0
 * because the kernel has no such information of its own.
 *
 * Not a wait call: a task may call it, with interrupts disabled too; it
 * changes nothing.
 *
 * @param pk_rver Where to write the version.
 * @return E_OK; E_PAR for a NULL pk_rver; E_CTX from an ISR. A refusal writes
 *         nothing into pk_rver.
 */
ER tk_ref_ver(T_RVER *pk_rver) {
  if (pk_rver == NULL) {
    return E_PAR;
  }
  if (tkmc_in_isr()) {
    return E_CTX;
  }
  pk_rver->maker = 0;
  pk_rver->prid = 0;
  pk_rver->spver = (UH)((TK_SPECVER_MAGIC << 12) | TK_SPECVER);
  pk_rver->prver = 0;
  for (UINT i = 0; i < sizeof pk_rver->prno / sizeof pk_rver->prno[0]; ++i) {
    pk_rver->prno[i] = 0;
  }
  return E_OK;
}

/**
 * @brief Refer to the state of the system.
 *
 * Writes into pk_rsys the packet T_RSYS describes. sysstat is TSS_INDP alone in
 * an ISR and before the first task starts; in a task it is TSS_TSK, with
 * TSS_DDSP added while dispatch is disabled, TSS_DINT while interrupts are
 * disabled and TSS_QTSK while the task is in an event function that
 * tk_evt_ssy() called. runtskid is the running task (for an ISR, the task it
 * interrupted). schedtskid is the task that should be running: the first one of
 * the ready queue of the best priority. It differs from runtskid while a task
 * that outranks the running one is ready and the switch to it has not happened
 * yet, as it does not while dispatch is disabled. Each is 0 when there is no
 * such task.
 *
 * Not a wait call: any context may call it, with interrupts disabled too; it
 * changes nothing.
 *
 * @param pk_rsys Where to write the state.
 * @return E_OK; E_PAR for a NULL pk_rsys. A refusal writes nothing into
 *         pk_rsys.
 */
ER tk_ref_sys(T_RSYS *pk_rsys) {
  if (pk_rsys == NULL) {
    return E_PAR;
  }
  UINT intsts = 0;
  DI(intsts); // Also tells whether interrupts were enabled, for TSS_DINT.
  const TCB *scheduled = tkmc_get_highest_priority_task();
  const BOOL task_part = !tkmc_in_isr() && current != NULL;
  pk_rsys->sysstat = TSS_INDP;
  if (task_part) {
    pk_rsys->sysstat = TSS_TSK | (tkmc_dispatch_disabled ? TSS_DDSP : 0) |
                       (isDI(intsts) ? TSS_DINT : 0) |
                       (current->qtskcnt != 0 ? TSS_QTSK : 0);
  }
  pk_rsys->runtskid = current != NULL ? current->tskid : 0;
  pk_rsys->schedtskid = scheduled != NULL ? scheduled->tskid : 0;
  EI(intsts);
  return E_OK;
}

/**
 * @brief Rotate the ready tasks of one priority.
 *
 * Moves the first task of the ready queue of tskpri to the end of the queue,
 * and asks for a switch if the task that should run is not the running one. A
 * task that passes its own priority (or TPRI_RUN) so gives the CPU to the next
 * task of that priority. A queue of fewer than two tasks stays as it is, and
 * that is no error. TPRI_RUN stands for the priority of the running task (for
 * an ISR, of the task it interrupted); before the first task there is none,
 * and nothing happens.
 *
 * Not a wait call: any context may call it, with interrupts disabled too.
 *
 * @param tskpri TPRI_RUN, or a priority from 1 to CFN_MAX_PRI.
 * @return E_OK; E_PAR for any other tskpri.
 */
ER tk_rot_rdq(PRI tskpri) {
  if (tskpri < TPRI_RUN || tskpri > CFN_MAX_PRI) {
    return E_PAR;
  }
  UINT intsts = 0;
  DI(intsts);
  if (tskpri == TPRI_RUN && current != NULL) {
    tskpri = current->tskpri;
  }
  if (tskpri != TPRI_RUN) {
    tkmc_list_head *queue = &tkmc_ready_queue[tskpri - 1];
    // Two or more tasks: an empty queue and a queue of one both end at
    // themselves.
    if (queue->next != queue->prev) {
      tkmc_list_head *first = queue->next;
      tkmc_list_del(first);
      tkmc_list_add_tail(first, queue);
      tkmc_dispatch_if_needed();
    }
  }
  EI(intsts);
  return E_OK;
}

/**
 * @brief Disable dispatch.
 *
 * While dispatch is disabled, a task that outranks the running one does not
 * preempt it, whether an ISR or the running task made that task ready: the
 * switch waits for tk_ena_dsp(). Interrupts stay enabled, so handlers still
 * run. The running task cannot give up the processor itself either: a wait
 * call returns E_CTX, and tk_ext_tsk() and tk_exd_tsk() stop with a context
 * failure. The calls do not nest: calling it again changes nothing, and one
 * tk_ena_dsp() enables dispatch however many calls came before.
 *
 * Not a wait call: a task may call it, with interrupts disabled too.
 *
 * @return E_OK; E_CTX from an ISR and before the first task starts.
 */
ER tk_dis_dsp(void) {
  if (tkmc_in_isr() || current == NULL) {
    return E_CTX;
  }
  UINT intsts = 0;
  // The flag is one store. DI() and EI() are here because, as compiler
  // barriers, they keep the caller's memory accesses on their side of the call
  // even where link-time optimization inlines it.
  DI(intsts);
  tkmc_dispatch_disabled = TRUE;
  EI(intsts);
  return E_OK;
}

/**
 * @brief Enable dispatch.
 *
 * Ends the state that tk_dis_dsp() began, and asks for the switch to the task
 * that should run if it is not the running one. Does nothing when dispatch is
 * enabled already.
 *
 * Not a wait call: a task may call it, with interrupts disabled too.
 *
 * @return E_OK; E_CTX from an ISR and before the first task starts.
 */
ER tk_ena_dsp(void) {
  if (tkmc_in_isr() || current == NULL) {
    return E_CTX;
  }
  UINT intsts = 0;
  DI(intsts);
  if (tkmc_dispatch_disabled) {
    tkmc_dispatch_disabled = FALSE;
    tkmc_dispatch_if_needed();
  }
  EI(intsts);
  return E_OK;
}

// Refers to the state of the system as tk_ref_sys() does. See
// docs/kernel/behavior.md#debugger-support.
ER td_ref_sys(TD_RSYS *pk_rsys) { return tk_ref_sys(pk_rsys); }

// The kernel has no DS object names (TK_SUPPORT_DSNAME is false), so no object
// has one to refer to or set. Both calls give E_NOSPT before they look at the
// arguments, as the reference implementation does without object names. See
// docs/kernel/behavior.md#debugger-support.
ER td_ref_dsname(UINT type, ID id, UB *dsname) {
  (void)type;
  (void)id;
  (void)dsname;
  return E_NOSPT;
}
ER td_set_dsname(UINT type, ID id, CONST UB *dsname) {
  (void)type;
  (void)id;
  (void)dsname;
  return E_NOSPT;
}

// The kernel has no system call entry or extended SVC handler to hook: a
// tk_ call is a plain C call. The call gives E_NOSPT and sets nothing, so the
// application knows that no enter() or leave() will run. See
// docs/kernel/behavior.md#debugger-support.
ER td_hok_svc(CONST TD_HSVC *hsvc) {
  (void)hsvc;
  return E_NOSPT;
}
