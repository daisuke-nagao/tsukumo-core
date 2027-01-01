/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "alarm.h"
#include <tk/dbgspt.h>

#include "context.h"
#include "dsname.h"
#include "fpu.h"
#include "object_id.h"
#include "timer.h"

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

// TA_ASM handlers are called the same way: as a function that takes exinf.
static void call_handler(const ALMCB *almcb) {
  ((void (*)(void *))almcb->almhdr)(almcb->exinf);
}

/*
 * Run the handler in the task-independent portion from a task, as the timer
 * trap would: the calls it makes see an ISR, the FPU is off, and the switches
 * they ask for wait until interrupts are enabled again. Interrupts must be
 * disabled.
 */
static void call_handler_as_isr(const ALMCB *almcb) {
  const UW fs = tkmc_fpu_disable();
  tkmc_isr_depth += 1;
  call_handler(almcb);
  tkmc_isr_depth -= 1;
  tkmc_fpu_enable(fs);
}

/**
 * @brief Create an alarm handler, stopped.
 *
 * @param pk_calm exinf, almatr (TA_HLNG or TA_ASM) and almhdr (not NULL). Each
 *        field is read once.
 * @return The ID, or E_PAR for a NULL packet, then E_RSATR for another
 *         attribute (TA_DSNAME included without TKM_USE_DSNAME), then E_PAR
 *         for a NULL handler, then E_CTX in an ISR, then E_LIMIT when every
 *         slot is used. A refusal changes nothing. The lowest free ID is used.
 */
ID tk_cre_alm(CONST T_CALM *pk_calm) {
  if (pk_calm == NULL) {
    return E_PAR;
  }
  const ATR almatr = pk_calm->almatr;
  static const ATR VALID_ALMATR = TA_HLNG | TKMC_DSNAME_ATR;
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
  TKMC_KEEP_DSNAME(almcb, almatr, pk_calm);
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

// See alarm.h. A started handler is stopped before its call, so that it can
// start itself again.
void tkmc_run_alarm_handlers(UD now_us) {
  for (UINT i = 0; i < CFN_MAX_ALMID; ++i) {
    // A block is read when the scan reaches it, after the calls for the slots
    // before it: those handlers can start or stop this alarm.
    ALMCB *almcb = &tkmc_almcbs[i];
    if (exists(almcb) && almcb->active && almcb->due_us <= now_us) {
      almcb->active = FALSE;
      call_handler(almcb);
    }
  }
}

/**
 * @brief Start an alarm handler: it is called once, almtim_us after the next
 * tick edge, as the call can come at any time before that edge, and stopped.
 *
 * A started handler is started again: the time it has is replaced. With an
 * almtim_us of 0 the handler is stopped, and called before this returns, in
 * the task-independent portion with interrupts disabled, on the stack of the
 * caller, which must have room for the handler. A handler must not turn
 * interrupts on: neither the timer trap that calls it nor this call can take a
 * nested trap. An ISR may call it. A time that the operating time cannot reach
 * (UD, with the edge added) is the last time there is: the handler is not
 * called.
 *
 * @return E_OK; E_ID for an ID out of range, then E_NOEXS if it is not
 *         created. A refusal changes nothing.
 */
static ER start_alarm(ID almid, UD almtim_us) {
  if (!tkmc_id_in_range(almid, CFN_MAX_ALMID)) {
    return E_ID;
  }
  ALMCB *almcb = &tkmc_almcbs[almid - 1];

  UINT intsts;
  DI(intsts);
  if (!exists(almcb)) {
    EI(intsts);
    return E_NOEXS;
  }
  if (almtim_us == 0) {
    almcb->active = FALSE;
    call_handler_as_isr(almcb);
  } else {
    const UD edge = tkmc_now_us() + TKMC_TICK_US;
    const UD due = edge + almtim_us;
    almcb->due_us = due < edge ? ~(UD)0 : due;
    almcb->active = TRUE;
  }
  EI(intsts);
  return E_OK;
}

/** @brief Start an alarm handler with a time of 0 to UINT_MAX ms; see
 * start_alarm(). */
ER tk_sta_alm(ID almid, RELTIM almtim) {
  return start_alarm(almid, (UD)almtim * 1000);
}

/** @brief Start an alarm handler with a time in us; see start_alarm(). */
ER tk_sta_alm_u(ID almid, RELTIM_U almtim_u) {
  return start_alarm(almid, almtim_u);
}

/**
 * @brief Stop an alarm handler: it is not called until it is started again. An
 * ISR may call it.
 *
 * @return E_OK, also for a handler that is stopped already; E_ID for an ID out
 *         of range, then E_NOEXS if it is not created. A refusal changes
 *         nothing.
 */
ER tk_stp_alm(ID almid) {
  if (!tkmc_id_in_range(almid, CFN_MAX_ALMID)) {
    return E_ID;
  }
  ALMCB *almcb = &tkmc_almcbs[almid - 1];

  UINT intsts;
  DI(intsts);
  if (!exists(almcb)) {
    EI(intsts);
    return E_NOEXS;
  }
  almcb->active = FALSE;
  EI(intsts);
  return E_OK;
}

/**
 * @brief Refer to the state of an alarm handler: its exinf, its status
 * (TALM_STA or TALM_STP) and the time left, for a started handler the time
 * from the next tick edge to its call, or 0 when that edge is at or after it,
 * as the next timer interrupt calls it, and 0 for a stopped one. A handler is
 * stopped before it is called, so one that refers to itself sees TALM_STP. An
 * ISR may call it.
 *
 * @param left_us Where to write the time left, in us.
 * @return E_OK; E_ID for an ID out of range, then E_NOEXS if it is not
 *         created. A refusal writes nothing.
 */
static ER refer_alarm(ID almid, void **exinf, UD *left_us, UINT *almstat) {
  const ALMCB *almcb = &tkmc_almcbs[almid - 1];

  UINT intsts;
  DI(intsts);
  if (!exists(almcb)) {
    EI(intsts);
    return E_NOEXS;
  }
  const UD edge = tkmc_now_us() + TKMC_TICK_US;
  *exinf = almcb->exinf;
  *left_us = almcb->active && almcb->due_us > edge ? almcb->due_us - edge : 0;
  *almstat = almcb->active ? TALM_STA : TALM_STP;
  EI(intsts);
  return E_OK;
}

/**
 * @brief Refer to an alarm handler, with the time left in ms: rounded up, and
 * UINT_MAX if it is more. See refer_alarm().
 *
 * @return As refer_alarm(), with E_PAR for a NULL pk_ralm after E_ID.
 */
ER tk_ref_alm(ID almid, T_RALM *pk_ralm) {
  if (!tkmc_id_in_range(almid, CFN_MAX_ALMID)) {
    return E_ID;
  }
  if (pk_ralm == NULL) {
    return E_PAR;
  }
  void *exinf;
  UD left_us;
  UINT almstat;
  const ER ercd = refer_alarm(almid, &exinf, &left_us, &almstat);
  if (ercd == E_OK) {
    *pk_ralm = (T_RALM){.exinf = exinf,
                        .lfttim = (RELTIM)tkmc_us_to_ms(left_us, 0xffffffffu),
                        .almstat = almstat};
  }
  return ercd;
}

/**
 * @brief Refer to an alarm handler, with the time left in us. See
 * refer_alarm().
 *
 * @return As refer_alarm(), with E_PAR for a NULL pk_ralm_u after E_ID.
 */
ER tk_ref_alm_u(ID almid, T_RALM_U *pk_ralm_u) {
  if (!tkmc_id_in_range(almid, CFN_MAX_ALMID)) {
    return E_ID;
  }
  if (pk_ralm_u == NULL) {
    return E_PAR;
  }
  void *exinf;
  UD left_us;
  UINT almstat;
  const ER ercd = refer_alarm(almid, &exinf, &left_us, &almstat);
  if (ercd == E_OK) {
    *pk_ralm_u =
        (T_RALM_U){.exinf = exinf, .lfttim_u = left_us, .almstat = almstat};
  }
  return ercd;
}

// Refers to the alarm handler IDs in use, in ascending order. See
// docs/kernel/behavior.md#debugger-support.
INT td_lst_alm(ID list[], INT nent) {
  if (!tkmc_id_list_valid(list, nent)) {
    return E_PAR;
  }
  INT count = 0;
  UINT intsts = 0;
  DI(intsts);
  for (UINT i = 0; i < CFN_MAX_ALMID; ++i) {
    if ((tkmc_almcbs[i].almid & TKMC_NOEXS_MASK) == 0) {
      tkmc_id_list_add(list, nent, &count, tkmc_almcbs[i].almid);
    }
  }
  EI(intsts);
  return count;
}

// Refers to the state of the object as tk_ref_alm() does. See
// docs/kernel/behavior.md#debugger-support.
ER td_ref_alm(ID almid, TD_RALM *pk_ralm) { return tk_ref_alm(almid, pk_ralm); }

#if TKM_USE_DSNAME
ER tkmc_alm_dsname(ID almid, UB **name) {
  ALMCB *const almcb = &tkmc_almcbs[almid - 1];
  return tkmc_find_dsname(exists(almcb), almcb->almatr, almcb->dsname, name);
}
#endif

// Refers to the state of the object as tk_ref_alm_u() does. See
// docs/kernel/behavior.md#debugger-support.
ER td_ref_alm_u(ID almid, TD_RALM_U *pk_ralm_u) {
  return tk_ref_alm_u(almid, pk_ralm_u);
}

#define TKMC_SVC_WRAP_ALARM
#include "svc_trace_wrappers.h"
