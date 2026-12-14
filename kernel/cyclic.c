/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "cyclic.h"

#include "context.h"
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
 * trap would: the calls it makes see an ISR, and the switches they ask for wait
 * until interrupts are enabled again. Interrupts must be disabled.
 */
static void call_handler_as_isr(const CYCCB *cyccb) {
  tkmc_isr_depth += 1;
  call_handler(cyccb);
  tkmc_isr_depth -= 1;
}

/**
 * @brief Create a cyclic handler.
 *
 * The first activation is due cycphs ms after the next tick edge, as the call
 * can come at any time before that edge, and each later one cyctim ms after
 * the time the one before was due. With TA_STA and a cycphs of 0 the first
 * call is made before this returns, in the task-independent portion with
 * interrupts disabled, on the stack of the calling task, which must have room
 * for the handler. A handler must not turn interrupts on: neither the timer
 * trap that calls it nor this call can take a nested trap.
 *
 * @param pk_ccyc exinf, cycatr (TA_HLNG or TA_ASM, with TA_STA and TA_PHS),
 *        cychdr (not NULL), cyctim (1 to UINT_MAX ms) and cycphs (any value,
 *        also above cyctim). Each field is read once.
 * @return The ID, or E_PAR for a NULL packet, then E_RSATR for another
 *         attribute (TA_DSNAME included), then E_PAR for a NULL handler or a
 *         cyctim of 0, then E_CTX in an ISR, then E_LIMIT when every slot is
 *         used. A refusal changes nothing. The lowest free ID is used.
 */
ID tk_cre_cyc(CONST T_CCYC *pk_ccyc) {
  if (pk_ccyc == NULL) {
    return E_PAR;
  }
  const ATR cycatr = pk_ccyc->cycatr;
  static const ATR VALID_CYCATR = TA_HLNG | TA_STA | TA_PHS;
  if ((cycatr & ~VALID_CYCATR) != 0) {
    return E_RSATR;
  }
  const FP cychdr = pk_ccyc->cychdr;
  const RELTIM cyctim = pk_ccyc->cyctim;
  const RELTIM cycphs = pk_ccyc->cycphs;
  if (cychdr == NULL || cyctim == 0) {
    return E_PAR;
  }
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
  const UD first = tkmc_now_ms() + TKMC_TICK_MS + cycphs;
  *cyccb = (CYCCB){.cycid = cycid,
                   .exinf = pk_ccyc->exinf,
                   .cycatr = cycatr,
                   .cychdr = cychdr,
                   .cyctim = cyctim,
                   .active = (cycatr & TA_STA) != 0,
                   .next_ms = first};
  if (cyccb->active && cycphs == 0) {
    cyccb->next_ms = first + cyctim;
    call_handler_as_isr(cyccb);
  }
  EI(intsts);
  return cycid;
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
void tkmc_run_cyclic_handlers(UD now_ms) {
  for (UINT i = 0; i < CFN_MAX_CYCID; ++i) {
    CYCCB *cyccb = &tkmc_cyccbs[i];
    if (!exists(cyccb)) {
      continue;
    }
    // The block is read again after each call: the handler can stop, restart
    // or refer to itself. The next time is set before the call, so it sees
    // the time after the one it is called for.
    while (cyccb->next_ms <= now_ms) {
      // The barrier keeps the compiler from turning the loop of a stopped
      // handler into a 64-bit division, which the kernel does not link; see
      // docs/developer/notes/rv32-64-bit-division-runtime.md.
      UD next = cyccb->next_ms + cyccb->cyctim;
      asm volatile("" : "+r"(next));
      cyccb->next_ms = next;
      if (cyccb->active) {
        call_handler(cyccb);
      }
    }
  }
}

// The first time of the handler's cycle after now_ms: the next time of a
// stopped handler, whose times up to now_ms have passed without a call.
// See tkmc_run_cyclic_handlers() for the barrier.
static UD first_time_after(const CYCCB *cyccb, UD now_ms) {
  UD next = cyccb->next_ms;
  while (next <= now_ms) {
    next += cyccb->cyctim;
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
 * cycle starts again, started or not: the next call is due cyctim ms after the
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
    cyccb->next_ms = tkmc_now_ms() + TKMC_TICK_MS + cyccb->cyctim;
  } else if (!cyccb->active) {
    cyccb->next_ms = first_time_after(cyccb, tkmc_now_ms());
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
 * @brief Refer to the state of a cyclic handler.
 *
 * Writes into pk_rcyc: exinf as created; cycstat, TCYC_STA or TCYC_STP; and
 * lfttim, the ms from the next tick edge to the next due time, or 0 when that
 * edge is at or after it. The next due time of a stopped handler is after the
 * operating time, ticks still pending included, as those times pass without a
 * call; a started one is called for them. A handler that refers to itself
 * sees the time after the call it is in.
 * An ISR may call it.
 *
 * @return E_OK; E_ID for an ID out of range, then E_PAR for a NULL pk_rcyc,
 *         then E_NOEXS if it is not created. A refusal writes nothing into
 *         pk_rcyc.
 */
ER tk_ref_cyc(ID cycid, T_RCYC *pk_rcyc) {
  if (!tkmc_id_in_range(cycid, CFN_MAX_CYCID)) {
    return E_ID;
  }
  if (pk_rcyc == NULL) {
    return E_PAR;
  }
  const CYCCB *cyccb = &tkmc_cyccbs[cycid - 1];

  UINT intsts;
  DI(intsts);
  if (!exists(cyccb)) {
    EI(intsts);
    return E_NOEXS;
  }
  const UD now_ms = tkmc_now_ms();
  const UD next =
      cyccb->active ? cyccb->next_ms : first_time_after(cyccb, now_ms);
  const UD edge = now_ms + TKMC_TICK_MS;
  *pk_rcyc = (T_RCYC){.exinf = cyccb->exinf,
                      .lfttim = next > edge ? (RELTIM)(next - edge) : 0,
                      .cycstat = cyccb->active ? TCYC_STA : TCYC_STP};
  EI(intsts);
  return E_OK;
}
