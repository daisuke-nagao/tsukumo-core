/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "cyclic.h"
#include <tk/dbgspt.h>

#include "context.h"
#include "dsname.h"
#include "fpu.h"
#include "object_id.h"
#include "timer.h"

// The cyclic handler control blocks, the slot of ID n at index n - 1.
CYCCB tkmc_cyccbs[CFN_MAX_CYCID];
_Static_assert(CFN_MAX_CYCID < TKMC_NOEXS_MASK,
               "CFN_MAX_CYCID must be less than TKMC_NOEXS_MASK (0x80000000).");

void tkmc_init_cyccb(void) {
  for (UINT i = 0; i < CFN_MAX_CYCID; ++i) {
    tkmc_cyccbs[i] = (CYCCB){.cycid = (ID)((i + 1) | TKMC_NOEXS_MASK)};
  }
}

static BOOL exists(const CYCCB *cyccb) {
  return (cyccb->cycid & TKMC_NOEXS_MASK) == 0;
}

// TA_ASM handlers are called the same way: as a function that takes exinf.
static void call_handler(const CYCCB *cyccb) {
  ((void (*)(void *))cyccb->cychdr)(cyccb->exinf);
}

/*
 * Run the handler in the task-independent portion from a task, as the timer
 * trap would: the calls it makes see an ISR, the FPU is off, and the switches
 * they ask for wait until interrupts are enabled again. Interrupts must be
 * disabled.
 */
static void call_handler_as_isr(const CYCCB *cyccb) {
  const UW fs = tkmc_fpu_disable();
  tkmc_isr_depth += 1;
  call_handler(cyccb);
  tkmc_isr_depth -= 1;
  tkmc_fpu_enable(fs);
}

static const ATR VALID_CYCATR = TA_HLNG | TA_STA | TA_PHS | TKMC_DSNAME_ATR;

// The shortest cycle in us that tk_cre_cyc_u() takes: the 1 ms that
// tk_cre_cyc() takes, so that a handler is called at most 10 times for one
// tick. The longest is INT64_MAX us, which keeps a due time from wrapping.
enum { MIN_CYCLE_US = 1000 };

/**
 * @brief Create a cyclic handler; the checks after the ones of the packet.
 *
 * The first activation is due cycphs_us after the next tick edge, as the call
 * can come at any time before that edge, and each later one cyctim_us after
 * the time the one before was due. With TA_STA and a cycphs_us of 0 the first
 * call is made before this returns, in the task-independent portion with
 * interrupts disabled, on the stack of the calling task, which must have room
 * for the handler. A handler must not turn interrupts on: neither the timer
 * trap that calls it nor this call can take a nested trap.
 *
 * dsname is the name in the packet, or NULL without object names.
 *
 * @return The ID, or E_CTX in an ISR, then E_LIMIT when every slot is used. A
 *         refusal changes nothing. The lowest free ID is used.
 */
static ID create_cyclic(void *exinf, ATR cycatr, FP cychdr, UD cyctim_us,
                        UD cycphs_us, CONST UB *dsname) {
  if (tkmc_in_isr()) {
    return E_CTX;
  }

  UINT intsts;
  DI(intsts);
  CYCCB *cyccb = NULL;
  for (UINT i = 0; i < CFN_MAX_CYCID; ++i) {
    if (!exists(&tkmc_cyccbs[i])) {
      cyccb = &tkmc_cyccbs[i];
      break;
    }
  }
  if (cyccb == NULL) {
    EI(intsts);
    return E_LIMIT;
  }

  const ID cycid = cyccb->cycid & ~TKMC_NOEXS_MASK;
  const UD first = tkmc_now_us() + TKMC_TICK_US + cycphs_us;
  *cyccb = (CYCCB){.cycid = cycid,
                   .exinf = exinf,
                   .cycatr = cycatr,
                   .cychdr = cychdr,
                   .cyctim_us = cyctim_us,
                   .active = (cycatr & TA_STA) != 0,
                   .next_us = first};
#if TKM_USE_DSNAME
  // Before the first call, in which the handler may refer to its name.
  if ((cycatr & TA_DSNAME) != 0) {
    tkmc_copy_dsname(cyccb->dsname, dsname);
  }
#else
  (void)dsname;
#endif
  if (cyccb->active && cycphs_us == 0) {
    cyccb->next_us = first + cyctim_us;
    call_handler_as_isr(cyccb);
  }
  EI(intsts);
  return cycid;
}

/**
 * @brief Create a cyclic handler, with the times in ms; see create_cyclic().
 *
 * @param pk_ccyc exinf, cycatr (TA_HLNG or TA_ASM, with TA_STA and TA_PHS),
 *        cychdr (not NULL), cyctim (1 to UINT_MAX ms) and cycphs (any value,
 *        also above cyctim). Each field is read once.
 * @return The ID, or E_PAR for a NULL packet, then E_RSATR for another
 *         attribute (TA_DSNAME included without TKM_USE_DSNAME), then E_PAR
 *         for a NULL handler or a cyctim of 0, then the refusals of
 *         create_cyclic().
 */
ID tk_cre_cyc(CONST T_CCYC *pk_ccyc) {
  if (pk_ccyc == NULL) {
    return E_PAR;
  }
  const ATR cycatr = pk_ccyc->cycatr;
  if ((cycatr & ~VALID_CYCATR) != 0) {
    return E_RSATR;
  }
  const FP cychdr = pk_ccyc->cychdr;
  const RELTIM cyctim = pk_ccyc->cyctim;
  const RELTIM cycphs = pk_ccyc->cycphs;
  if (cychdr == NULL || cyctim == 0) {
    return E_PAR;
  }
  return create_cyclic(pk_ccyc->exinf, cycatr, cychdr, (UD)cyctim * 1000,
                       (UD)cycphs * 1000, TKMC_PACKET_DSNAME(pk_ccyc));
}

/**
 * @brief Create a cyclic handler, with the times in us; see create_cyclic().
 *
 * @param pk_ccyc_u exinf, cycatr (as for tk_cre_cyc()), cychdr (not NULL),
 *        cyctim_u (1000 to INT64_MAX us) and cycphs_u (0 to INT64_MAX us, also
 *        above cyctim_u). Each field is read once.
 * @return As tk_cre_cyc(), with E_PAR for a cyctim_u or cycphs_u out of range.
 */
ID tk_cre_cyc_u(CONST T_CCYC_U *pk_ccyc_u) {
  if (pk_ccyc_u == NULL) {
    return E_PAR;
  }
  const ATR cycatr = pk_ccyc_u->cycatr;
  if ((cycatr & ~VALID_CYCATR) != 0) {
    return E_RSATR;
  }
  const FP cychdr = pk_ccyc_u->cychdr;
  const RELTIM_U cyctim_u = pk_ccyc_u->cyctim_u;
  const RELTIM_U cycphs_u = pk_ccyc_u->cycphs_u;
  if (cychdr == NULL || cyctim_u < MIN_CYCLE_US ||
      cyctim_u > (UD)__INT64_MAX__ || cycphs_u > (UD)__INT64_MAX__) {
    return E_PAR;
  }
  return create_cyclic(pk_ccyc_u->exinf, cycatr, cychdr, cyctim_u, cycphs_u,
                       TKMC_PACKET_DSNAME(pk_ccyc_u));
}

/**
 * @brief Delete a cyclic handler. It is not called again.
 *
 * @return E_OK; E_ID for an ID out of range, then E_CTX in an ISR, then
 *         E_NOEXS if it is not created. A refusal changes nothing.
 */
ER tk_del_cyc(ID cycid) {
  if (!tkmc_id_in_range(cycid, CFN_MAX_CYCID)) {
    return E_ID;
  }
  if (tkmc_in_isr()) {
    return E_CTX;
  }
  CYCCB *cyccb = &tkmc_cyccbs[cycid - 1];

  UINT intsts;
  DI(intsts);
  if (!exists(cyccb)) {
    EI(intsts);
    return E_NOEXS;
  }
  *cyccb = (CYCCB){.cycid = (ID)(cycid | TKMC_NOEXS_MASK)};
  EI(intsts);
  return E_OK;
}

// See cyclic.h. A started handler is called once for each of its times that is
// due, also several times in one interrupt when it came late or the cycle is
// shorter than a tick, so that the calls average the cycle.
void tkmc_run_cyclic_handlers(UD now_us) {
  for (UINT i = 0; i < CFN_MAX_CYCID; ++i) {
    CYCCB *cyccb = &tkmc_cyccbs[i];
    if (!exists(cyccb)) {
      continue;
    }
    // The block is read again after each call: the handler can stop, restart
    // or refer to itself. The next time is set before the call, so it sees
    // the time after the one it is called for.
    while (cyccb->next_us <= now_us) {
      // The barrier keeps the compiler from turning the loop of a stopped
      // handler into a 64-bit division, which the kernel does not link; see
      // docs/developer/notes/rv32-64-bit-division-runtime.md.
      UD next = cyccb->next_us + cyccb->cyctim_us;
      asm volatile("" : "+r"(next));
      cyccb->next_us = next;
      if (cyccb->active) {
        call_handler(cyccb);
      }
    }
  }
}

// The first time of the handler's cycle after now_us: the next time of a
// stopped handler, whose times up to now_us have passed without a call.
// See tkmc_run_cyclic_handlers() for the barrier.
static UD first_time_after(const CYCCB *cyccb, UD now_us) {
  UD next = cyccb->next_us;
  while (next <= now_us) {
    next += cyccb->cyctim_us;
    asm volatile("" : "+r"(next));
  }
  return next;
}

/**
 * @brief Start a cyclic handler.
 *
 * With TA_PHS the handler keeps the cycle counted since its creation: the next
 * call is at the first time of that cycle after the operating time, ticks still
 * pending included, and a started handler is left as it is. Without TA_PHS the
 * cycle starts again, started or not: the next call is due one cycle after the
 * next tick edge. An ISR may call it.
 *
 * @return E_OK; E_ID for an ID out of range, then E_NOEXS if it is not
 *         created. A refusal changes nothing.
 */
ER tk_sta_cyc(ID cycid) {
  if (!tkmc_id_in_range(cycid, CFN_MAX_CYCID)) {
    return E_ID;
  }
  CYCCB *cyccb = &tkmc_cyccbs[cycid - 1];

  UINT intsts;
  DI(intsts);
  if (!exists(cyccb)) {
    EI(intsts);
    return E_NOEXS;
  }
  if ((cyccb->cycatr & TA_PHS) == 0) {
    cyccb->next_us = tkmc_now_us() + TKMC_TICK_US + cyccb->cyctim_us;
  } else if (!cyccb->active) {
    cyccb->next_us = first_time_after(cyccb, tkmc_now_us());
  }
  cyccb->active = TRUE;
  EI(intsts);
  return E_OK;
}

/**
 * @brief Stop a cyclic handler: it is not called until it is started again.
 * Its cycle goes on being counted. An ISR may call it.
 *
 * @return E_OK, also for a handler that is stopped already; E_ID for an ID out
 *         of range, then E_NOEXS if it is not created. A refusal changes
 *         nothing.
 */
ER tk_stp_cyc(ID cycid) {
  if (!tkmc_id_in_range(cycid, CFN_MAX_CYCID)) {
    return E_ID;
  }
  CYCCB *cyccb = &tkmc_cyccbs[cycid - 1];

  UINT intsts;
  DI(intsts);
  if (!exists(cyccb)) {
    EI(intsts);
    return E_NOEXS;
  }
  cyccb->active = FALSE;
  EI(intsts);
  return E_OK;
}

/**
 * @brief Refer to the state of a cyclic handler: its exinf, its status
 * (TCYC_STA or TCYC_STP) and the time left, the time from the next tick edge
 * to the next due time, or 0 when that edge is at or after it. The next due
 * time of a stopped handler is after the operating time, ticks still pending
 * included, as those times pass without a call; a started one is called for
 * them. A handler that refers to itself sees the time after the call it is in.
 * An ISR may call it.
 *
 * @param left_us Where to write the time left, in us.
 * @return E_OK; E_ID for an ID out of range, then E_NOEXS if it is not
 *         created. A refusal writes nothing.
 */
static ER refer_cyclic(ID cycid, void **exinf, UD *left_us, UINT *cycstat) {
  const CYCCB *cyccb = &tkmc_cyccbs[cycid - 1];

  UINT intsts;
  DI(intsts);
  if (!exists(cyccb)) {
    EI(intsts);
    return E_NOEXS;
  }
  const UD now_us = tkmc_now_us();
  const UD next =
      cyccb->active ? cyccb->next_us : first_time_after(cyccb, now_us);
  const UD edge = now_us + TKMC_TICK_US;
  *exinf = cyccb->exinf;
  *left_us = next > edge ? next - edge : 0;
  *cycstat = cyccb->active ? TCYC_STA : TCYC_STP;
  EI(intsts);
  return E_OK;
}

/**
 * @brief Refer to a cyclic handler, with the time left in ms: rounded up, and
 * UINT_MAX if it is more. See refer_cyclic().
 *
 * @return As refer_cyclic(), with E_PAR for a NULL pk_rcyc after E_ID.
 */
ER tk_ref_cyc(ID cycid, T_RCYC *pk_rcyc) {
  if (!tkmc_id_in_range(cycid, CFN_MAX_CYCID)) {
    return E_ID;
  }
  if (pk_rcyc == NULL) {
    return E_PAR;
  }
  void *exinf;
  UD left_us;
  UINT cycstat;
  const ER ercd = refer_cyclic(cycid, &exinf, &left_us, &cycstat);
  if (ercd == E_OK) {
    *pk_rcyc = (T_RCYC){.exinf = exinf,
                        .lfttim = (RELTIM)tkmc_us_to_ms(left_us, 0xffffffffu),
                        .cycstat = cycstat};
  }
  return ercd;
}

/**
 * @brief Refer to a cyclic handler, with the time left in us. See
 * refer_cyclic().
 *
 * @return As refer_cyclic(), with E_PAR for a NULL pk_rcyc_u after E_ID.
 */
ER tk_ref_cyc_u(ID cycid, T_RCYC_U *pk_rcyc_u) {
  if (!tkmc_id_in_range(cycid, CFN_MAX_CYCID)) {
    return E_ID;
  }
  if (pk_rcyc_u == NULL) {
    return E_PAR;
  }
  void *exinf;
  UD left_us;
  UINT cycstat;
  const ER ercd = refer_cyclic(cycid, &exinf, &left_us, &cycstat);
  if (ercd == E_OK) {
    *pk_rcyc_u =
        (T_RCYC_U){.exinf = exinf, .lfttim_u = left_us, .cycstat = cycstat};
  }
  return ercd;
}

// Refers to the cyclic handler IDs in use, in ascending order. See
// docs/kernel/behavior.md#debugger-support.
INT td_lst_cyc(ID list[], INT nent) {
  if (!tkmc_id_list_valid(list, nent)) {
    return E_PAR;
  }
  INT count = 0;
  UINT intsts = 0;
  DI(intsts);
  for (UINT i = 0; i < CFN_MAX_CYCID; ++i) {
    if ((tkmc_cyccbs[i].cycid & TKMC_NOEXS_MASK) == 0) {
      tkmc_id_list_add(list, nent, &count, tkmc_cyccbs[i].cycid);
    }
  }
  EI(intsts);
  return count;
}

// Refers to the state of the object as tk_ref_cyc() does. See
// docs/kernel/behavior.md#debugger-support.
ER td_ref_cyc(ID cycid, TD_RCYC *pk_rcyc) { return tk_ref_cyc(cycid, pk_rcyc); }

#if TKM_USE_DSNAME
ER tkmc_cyc_dsname(ID cycid, UB **name) {
  CYCCB *const cyccb = &tkmc_cyccbs[cycid - 1];
  return tkmc_find_dsname(exists(cyccb), cyccb->cycatr, cyccb->dsname, name);
}
#endif

// Refers to the state of the object as tk_ref_cyc_u() does. See
// docs/kernel/behavior.md#debugger-support.
ER td_ref_cyc_u(ID cycid, TD_RCYC_U *pk_rcyc_u) {
  return tk_ref_cyc_u(cycid, pk_rcyc_u);
}

#define TKMC_SVC_WRAP_CYCLIC
#include "svc_trace_wrappers.h"
