/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <tk/dbgspt.h>
#include <tk/tkernel.h>

#include "context.h"
#include "dispatch.h"
#include "fpu.h"
#include "memset.h"
#include "task.h"
#include "task_exception.h"

// The task exceptions of a task are the codes 0 to 31, and the code n is bit n
// of every pattern: texptn of tk_ena_tex() and tk_dis_tex(), texmask of
// tk_ref_tex() and tk_ref_tsk(), and pendtex of tk_ref_tex(). tk_ras_tex()
// takes the number n.
//
// A raised code waits in pendtex until the dispatcher is about to run the task:
// tkmc_resume_frame() then starts the handler, in the task. A handler that has
// started and not ended (TCB.texrun) holds the codes back, as startable_codes()
// tells, until tk_end_tex() ends it. So does a task in a quasi-task part (a
// subsystem event, device driver, or SVC hook): the outermost callback asks for
// the start when it returns.

/**
 * @brief Define the task exception handler of a task, replace it, or remove it.
 *
 * Every code is disabled afterwards, whatever it was before: the codes that
 * were enabled are lost with the old handler, and so are the codes that were
 * raised and are not yet handled. A task that becomes dormant loses its
 * handler too, but a dormant task may be given one, which tk_sta_tsk() leaves.
 *
 * The specification refuses a task made with TA_RNG0 (E_OBJ). The kernel runs
 * the four protection levels alike, so the rule only tells which tasks may have
 * a handler: those made with TA_RNG1 to TA_RNG3. It refuses the removal of a
 * handler in the same way.
 *
 * The specification's context table marks the task-independent portion ×. An
 * ISR gets E_CTX after the arguments are checked, as for tk_chg_pri().
 *
 * @param tskid The task, or TSK_SELF from a task.
 * @param pk_dtex The handler: texatr (TA_HLNG or TA_ASM, which are called the
 *        same way) and texhdr, not NULL. NULL removes the handler. Each field
 *        is read once.
 * @return E_OK; E_ID for an ID out of range, and for TSK_SELF from an ISR or
 *         before the first task; E_RSATR for another attribute, then E_PAR for
 *         a NULL handler in the packet; E_CTX in an ISR; E_NOEXS; E_OBJ for a
 *         task made with TA_RNG0. They are checked in this order. A refusal
 *         changes nothing.
 */
ER tk_def_tex(ID tskid, CONST T_DTEX *pk_dtex) {
  const ER idcheck = tkmc_check_tskid_or_self(tskid);
  if (idcheck != E_OK) {
    return idcheck;
  }
  FP texhdr = NULL;
  if (pk_dtex != NULL) {
    static const ATR VALID_TEXATR = TA_HLNG;
    const ATR texatr = pk_dtex->texatr;
    texhdr = pk_dtex->texhdr;
    if ((texatr & ~VALID_TEXATR) != 0) {
      return E_RSATR;
    }
    if (texhdr == NULL) {
      return E_PAR;
    }
  }
  if (tkmc_in_isr()) {
    return E_CTX;
  }

  UINT intsts = 0;
  DI(intsts);
  TCB *tcb = tskid == TSK_SELF ? current : &tkmc_tcbs[tskid - 1];
  ER ercd = E_OK;
  if (tcb->tskstat == TTS_NOEXS) {
    ercd = E_NOEXS;
  } else if ((tcb->tskatr & TA_RNG3) == TA_RNG0) {
    ercd = E_OBJ;
  } else {
    tcb->texhdr = texhdr;
    tcb->texmask = 0;
    tcb->pendtex = 0;
  }
  EI(intsts);
  return ercd;
}

// tk_ena_tex() and tk_dis_tex(): they differ in what they do to texmask.
static ER change_enabled_codes(ID tskid, UINT texptn, BOOL enable) {
  const ER idcheck = tkmc_check_tskid_or_self(tskid);
  if (idcheck != E_OK) {
    return idcheck;
  }
  if (tkmc_in_isr()) {
    return E_CTX;
  }

  UINT intsts = 0;
  DI(intsts);
  TCB *tcb = tskid == TSK_SELF ? current : &tkmc_tcbs[tskid - 1];
  ER ercd = E_OK;
  if (tcb->tskstat == TTS_NOEXS || tcb->texhdr == NULL) {
    ercd = E_NOEXS;
  } else if (enable) {
    tcb->texmask |= texptn;
  } else {
    tcb->texmask &= ~texptn;
    tcb->pendtex &= ~texptn;
  }
  EI(intsts);
  return ercd;
}

/**
 * @brief Enable task exceptions: add the codes of texptn to those that are
 * enabled.
 *
 * A pattern of 0 changes nothing. Every pattern is valid, as a code is a bit.
 * A dormant task can have codes enabled.
 *
 * The specification's context table marks the task-independent portion ×. An
 * ISR gets E_CTX after the ID is checked, as for tk_chg_pri().
 *
 * @param tskid The task, or TSK_SELF from a task.
 * @param texptn The codes: an OR of one bit for each, bit n for code n.
 * @return E_OK; E_ID for an ID out of range, and for TSK_SELF from an ISR or
 *         before the first task; E_CTX in an ISR; E_NOEXS for a task that does
 *         not exist and for one without a handler. They are checked in this
 *         order. A refusal changes nothing.
 */
ER tk_ena_tex(ID tskid, UINT texptn) {
  return change_enabled_codes(tskid, texptn, TRUE);
}

/**
 * @brief Disable task exceptions: take the codes of texptn away from those that
 * are enabled.
 *
 * A code of texptn that was raised and whose handler has not started is dropped
 * too: enabling it again does not bring it back.
 *
 * The checks and the context are those of tk_ena_tex().
 *
 * @param tskid The task, or TSK_SELF from a task.
 * @param texptn The codes: an OR of one bit for each, bit n for code n.
 * @return As tk_ena_tex().
 */
ER tk_dis_tex(ID tskid, UINT texptn) {
  return change_enabled_codes(tskid, texptn, FALSE);
}

static ER ref_tex(ID tskid, T_RTEX *pk_rtex, BOOL isr_ok);

/**
 * @brief Refer to the task exceptions of a task.
 *
 * Writes into pk_rtex the state the packet T_RTEX describes: texmask is the
 * codes that are enabled, and pendtex the codes that are raised and whose
 * handler has not started. A task without a handler has no code of either kind.
 * A dormant task may have some enabled, and has none raised.
 *
 * The specification's context table marks the task-independent portion ×. An
 * ISR gets E_CTX after the arguments are checked, as for tk_chg_pri().
 *
 * @param tskid The task, or TSK_SELF from a task.
 * @param pk_rtex Where to write the state.
 * @return E_OK; E_ID for an ID out of range, and for TSK_SELF from an ISR or
 *         before the first task; E_PAR for a NULL pk_rtex; E_CTX in an ISR;
 *         E_NOEXS for a task that does not exist. They are checked in this
 *         order. A refusal writes nothing into pk_rtex.
 */
ER tk_ref_tex(ID tskid, T_RTEX *pk_rtex) {
  return ref_tex(tskid, pk_rtex, FALSE);
}

// The work of tk_ref_tex(), and of td_ref_tex() when isr_ok: an ISR is refused
// only when it is not.
static ER ref_tex(ID tskid, T_RTEX *pk_rtex, BOOL isr_ok) {
  const ER idcheck = tkmc_check_tskid_or_self(tskid);
  if (idcheck != E_OK) {
    return idcheck;
  }
  if (pk_rtex == NULL) {
    return E_PAR;
  }
  if (!isr_ok && tkmc_in_isr()) {
    return E_CTX;
  }

  UINT intsts = 0;
  DI(intsts);
  const TCB *tcb = tskid == TSK_SELF ? current : &tkmc_tcbs[tskid - 1];
  ER ercd = E_OK;
  if (tcb->tskstat == TTS_NOEXS) {
    ercd = E_NOEXS;
  } else {
    pk_rtex->pendtex = tcb->pendtex;
    pk_rtex->texmask = tcb->texmask;
  }
  EI(intsts);
  return ercd;
}

// Refers to the task exceptions of a task as tk_ref_tex() does, and an ISR may
// call it (TSK_SELF is still an error there). See
// docs/kernel/behavior.md#debugger-support.
ER td_ref_tex(ID tskid, TD_RTEX *pk_rtex) {
  return ref_tex(tskid, pk_rtex, TRUE);
}

// The codes whose handler may start in the task now. When no handler has
// started, or the last one has ended, every raised code may. Otherwise only
// code 0 may, over the handler of another code. It never waits while the
// handler of code 0 runs: tk_ras_tex() ignores that raise. None may while the
// task is in a quasi-task part, code 0 included.
static UINT startable_codes(const TCB *tcb) {
  if (tcb->qtskcnt != 0) {
    return 0;
  }
  return tcb->texrun < 0 ? tcb->pendtex : tcb->pendtex & 1U;
}

// The code with the highest priority in a pattern that is not empty.
static INT lowest_code(UINT codes) {
  INT texcd = 0;
  while ((codes & (1U << texcd)) == 0) {
    ++texcd;
  }
  return texcd;
}

/**
 * @brief Raise a task exception.
 *
 * A code that the task has enabled becomes pending: pendtex of tk_ref_tex()
 * shows it until the handler starts for it. A second raise of a pending code is
 * the same request. A code that the task has not enabled is ignored: nothing is
 * kept, and the call returns E_OK. So is code 0 while the handler of code 0 has
 * started and not ended, because the task ends in that handler. The raise does
 * not end the wait of a task that waits.
 *
 * The handler starts when the task runs. When the caller raises a code on
 * itself, that is before the call returns, unless a handler that has started
 * and not ended holds the code back: it lets in code 0 only. A task in the
 * event function of tk_evt_ssy() holds back every code, code 0 included, until
 * the outermost call returns.
 *
 * The specification refuses the call from the task-independent portion and in
 * the dispatch-disabled state. This kernel counts a task with interrupts
 * disabled as the second, and refuses a call before the first task, as it does
 * the wait calls.
 *
 * @param tskid The task, or TSK_SELF from a task.
 * @param texcd The code: 0 to 31.
 * @return E_OK; E_ID for an ID out of range, and for TSK_SELF from an ISR or
 *         before the first task; E_PAR for a code outside 0 to 31; E_CTX in an
 *         ISR, with interrupts or dispatch disabled, and before the first task;
 *         E_NOEXS for a task that does not exist; E_OBJ for a dormant task;
 *         E_NOEXS for a task without a handler. They are checked in this order.
 *         A refusal changes nothing.
 */
ER tk_ras_tex(ID tskid, INT texcd) {
  const ER idcheck = tkmc_check_tskid_or_self(tskid);
  if (idcheck != E_OK) {
    return idcheck;
  }
  if (texcd < 0 || texcd >= (INT)(8 * sizeof(UINT))) {
    return E_PAR;
  }

  UINT intsts = 0;
  DI(intsts);
  if (!tkmc_can_block(intsts)) {
    EI(intsts);
    return E_CTX;
  }
  TCB *tcb = tskid == TSK_SELF ? current : &tkmc_tcbs[tskid - 1];
  ER ercd = E_OK;
  if (tcb->tskstat == TTS_NOEXS) {
    ercd = E_NOEXS;
  } else if (tcb->tskstat == TTS_DMT) {
    ercd = E_OBJ;
  } else if (tcb->texhdr == NULL) {
    ercd = E_NOEXS;
  } else {
    if (texcd != 0 || tcb->texrun != 0) {
      const UINT texbit = 1U << texcd;
      if ((tcb->texmask & texbit) != 0) {
        tcb->pendtex |= texbit;
        tkmc_abort_device_requests(tcb, intsts);
      }
    }
    if (tcb == current && startable_codes(tcb) != 0) {
      // The trap that EI() takes serves this request, and the handler starts
      // before the call returns. Nothing changed the ready queues, so next is
      // still this task: tkmc_dispatch_if_needed() would not ask for a trap
      // that switches to the same task, and there is no task to pick.
      dispatch();
    }
  }
  EI(intsts);
  return ercd;
}

/**
 * @brief End the task exception handler that runs in the calling task, or take
 * in the next raised code.
 *
 * Returns the pending code with the highest priority, which is the lowest
 * number, or 0 if none is pending. With enatex FALSE and a code pending, the
 * handler does not end: the request of that code is gone, and the caller goes
 * on as the handler of that code. In every other case the handler has ended.
 * With enatex TRUE the pending codes stay, and the handler of the lowest starts
 * before the call returns, or when the caller enables interrupts if it has
 * disabled them.
 *
 * The kernel knows that a handler runs from TCB.texrun, the code of the handler
 * that has started and not ended. A handler that returns without this call
 * leaves it set, so a later call from the task ends that handler. The call
 * works with interrupts or dispatch disabled, and leaves both as they were.
 *
 * The specification's context table marks the task-independent portion ×, and
 * it refuses the call from anything but a handler, and from the handler of code
 * 0, which ends only with tk_ext_tsk() or tk_exd_tsk(). Their detection is left
 * to the implementation.
 *
 * @param enatex TRUE to end the handler even if a code is pending, FALSE to
 *        take a pending code in instead.
 * @return The code, 0 to 31, or 0; E_CTX in an ISR, before the first task, and
 *         when no handler has started or the last one has ended, and in the
 *         handler of code 0. A refusal changes nothing.
 */
INT tk_end_tex(BOOL enatex) {
  UINT intsts = 0;
  DI(intsts);
  if (tkmc_in_isr() || current == NULL || current->texrun <= 0) {
    EI(intsts);
    return E_CTX;
  }
  const UINT pending = current->pendtex;
  const INT texcd = pending != 0 ? lowest_code(pending) : 0;
  if (!enatex && pending != 0) {
    current->pendtex = pending & ~(1U << texcd);
    current->texrun = texcd;
  } else {
    current->texrun = -1;
    if (pending != 0) {
      // The trap that EI() takes serves this request, as in tk_ras_tex().
      dispatch();
    }
  }
  EI(intsts);
  return texcd;
}

/*
 * Starts the handler of the lowest startable code in the task that is about to
 * run, and returns the frame that runs it; sp if no code may start. sp is the
 * frame the task stopped at, and stays as it is. Below it go a record of what
 * the handler may overwrite (TexSavedWait, and the floating-point registers of
 * a TA_FPU task), and the frame that the trap exit pops to enter
 * tkmc_tex_run(). The record stays until the handler returns. The frame is off
 * the stack once tkmc_tex_run() runs, which uses the same bytes again.
 *
 * Everything else is as the task left it: the handler is a call that the task
 * makes between two of its instructions, and when it returns the task goes on
 * from sp.
 */
void *tkmc_resume_frame(TCB *tcb, void *sp) {
  const UINT startable = startable_codes(tcb);
  if (startable == 0) {
    return sp;
  }
  const INT texcd = lowest_code(startable);
  tcb->pendtex &= ~(1U << texcd);
  tcb->texrun = texcd;

  TexSavedWait *saved = (TexSavedWait *)sp - 1;
  saved->wupcause = tcb->wupcause;
  saved->winfo = tcb->winfo;
  StashedRegisters *entry = (StashedRegisters *)tkmc_fpu_push(tcb, saved) - 1;
  tkmc_memset(entry, 0, sizeof(*entry));
  entry->registers.mepc = (tkm_ureg)tkmc_tex_run;
  entry->registers.a0 = (tkm_ureg)texcd;
  entry->registers.a1 = (tkm_ureg)tcb->texhdr;
  entry->registers.a2 = (tkm_ureg)saved;
  return entry;
}

void tkmc_tex_restore(TexSavedWait *saved) {
  current->wupcause = saved->wupcause;
  current->winfo = saved->winfo;
  current->sp = saved + 1;
}

void tkmc_tex_run(INT texcd, FP texhdr, TexSavedWait *saved) {
  ((void (*)(INT))texhdr)(texcd);
  UINT intsts = 0;
  DI(intsts);
  (void)intsts;
  tkmc_tex_restore(saved);
  tkmc_fpu_pop(current, saved);
  __launch_task(&current->sp);
}

#define TKMC_SVC_WRAP_TASK_EXCEPTION
#include "svc_trace_wrappers.h"
