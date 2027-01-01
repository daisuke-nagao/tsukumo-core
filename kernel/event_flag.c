/*
 * SPDX-FileCopyrightText: 2025 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <tk/dbgspt.h>
#include <tk/tkernel.h>

#include "context.h"
#include "dispatch.h"
#include "dsname.h"
#include "event_flag.h"
#include "object_id.h"
#include "task.h"
#include "timer.h"

// Event flag control block table
FLGCB tkmc_flgcbs[CFN_MAX_FLGID];
_Static_assert(CFN_MAX_FLGID < TKMC_NOEXS_MASK,
               "CFN_MAX_FLGID must be less than TKMC_NOEXS_MASK (0x80000000).");

// Free list of unused event flag control blocks
static tkmc_list_head tkmc_free_flgcb;

/**
 * @brief Initialize the event flag control block table.
 *
 * Set up all FLGCBs as unallocated and add them to the free list.
 */
void tkmc_init_flgcb(void) {
  tkmc_init_list_head(&tkmc_free_flgcb);

  for (int i = 0; i < sizeof(tkmc_flgcbs) / sizeof(tkmc_flgcbs[0]); ++i) {
    FLGCB *flgcb = &tkmc_flgcbs[i];

    // Initialize all fields with default values and mark as non-existent
    *flgcb = (FLGCB){
        .flgid = (i + 1) | TKMC_NOEXS_MASK,
        .exinf = NULL,
        .flgatr = 0,
        .flgptn = 0,
    };
    tkmc_init_list_head(&flgcb->wait_queue);

    // Add to free list
    tkmc_list_add_tail(&flgcb->wait_queue, &tkmc_free_flgcb);
  }
}

/**
 * @brief Create an event flag object.
 *
 * @param pk_cflg Pointer to the creation parameter structure
 * @return ID of the created flag, or E_PAR for a NULL packet (before any
 * access or allocation), E_RSATR for unsupported attributes, E_LIMIT when no
 * flag is left. A refusal changes nothing.
 */
ID tk_cre_flg(CONST T_CFLG *pk_cflg) {
  if (pk_cflg == NULL) {
    return E_PAR;
  }
  const ATR flgatr = pk_cflg->flgatr;
  static const ATR VALID_FLGATR =
      TA_TFIFO | TA_TPRI | TA_WSGL | TA_WMUL | TA_NODISWAI | TKMC_DSNAME_ATR;

  // Check if attribute contains any invalid bits
  if ((flgatr & ~VALID_FLGATR) != 0) {
    return E_RSATR;
  }

  UINT intsts = 0;
  FLGCB *new_flgcb = NULL;
  ID new_flgid = 0;
  DI(intsts); // Disable interrupts to access shared structures

  if (tkmc_list_empty(&tkmc_free_flgcb) == FALSE) {
    // Allocate a FLGCB from the free list
    new_flgcb = tkmc_list_first_entry(&tkmc_free_flgcb, FLGCB, wait_queue);
    tkmc_list_del(&new_flgcb->wait_queue);
    tkmc_init_list_head(&new_flgcb->wait_queue);

    // Update flag ID to mark as valid
    new_flgid = new_flgcb->flgid & ~TKMC_NOEXS_MASK;

    new_flgcb->flgid = new_flgid;
    new_flgcb->exinf = pk_cflg->exinf;
    new_flgcb->flgatr = flgatr; // The checked value, not a second read.
    TKMC_KEEP_DSNAME(new_flgcb, flgatr, pk_cflg);
    new_flgcb->flgptn = pk_cflg->iflgptn;
  } else {
    // No available FLGCBs
    new_flgid = (ID)E_LIMIT;
  }

  EI(intsts); // Restore interrupts

  return new_flgid;
}

/**
 * @brief Delete an event flag.
 *
 * Tasks that wait for the flag are released with E_DLT, and a task switch is
 * requested if one of them should run before the caller. The call is allowed
 * from a handler and with interrupts disabled.
 */
ER tk_del_flg(ID flgid) {
  if (!tkmc_id_in_range(flgid, CFN_MAX_FLGID)) {
    return E_ID;
  }
  FLGCB *flgcb = &tkmc_flgcbs[flgid - 1];
  UINT intsts = 0;
  DI(intsts);

  if ((flgcb->flgid & TKMC_NOEXS_MASK) != 0) {
    EI(intsts);
    return E_NOEXS;
  }

  // Release the waiters first: the wait queue head is about to become a link
  // of the free list, and a waiter still linked to it would later be unlinked
  // from the free list (by its time limit, for one), which corrupts it.
  BOOL released = FALSE;
  while (!tkmc_list_empty(&flgcb->wait_queue)) {
    tkmc_complete_wait(
        tkmc_list_first_entry(&flgcb->wait_queue, TCB, winfo.wait_queue),
        E_DLT);
    released = TRUE;
  }

  flgcb->flgid |= TKMC_NOEXS_MASK;
  flgcb->exinf = NULL;
  flgcb->flgatr = 0;
  flgcb->flgptn = 0;
  tkmc_list_add_tail(&flgcb->wait_queue, &tkmc_free_flgcb);

  if (released) {
    tkmc_dispatch_if_needed();
  }

  EI(intsts);
  return E_OK;
}

/**
 * @brief Check if the flag pattern matches the waiting pattern and mode.
 *
 * @param flgptn Current flag pattern
 * @param waiptn Waiting pattern
 * @param wfmode Waiting mode (AND/OR)
 * @return TRUE if condition is met
 */
static BOOL check_ptn(UINT flgptn, UINT waiptn, UINT wfmode) {
  BOOL cond;
  // Check if the waiting pattern is a subset of the flag pattern
  if ((wfmode & TWF_ORW) != 0) {
    // Check if any bits in the waiting pattern are set in the flag pattern
    cond = (flgptn & waiptn) != 0;
  } else {
    // Check if all bits in the waiting pattern are set in the flag pattern
    cond = (flgptn & waiptn) == waiptn;
  }
  return cond ? TRUE : FALSE;
}

static ER wait_flg_locked(FLGCB *flgcb, UINT waiptn, UINT wfmode,
                          UINT *p_flgptn, D tmout, UINT intsts,
                          FastMLock *fastmlock) {
  ER ercd = E_OK;
  if (!tkmc_can_block(intsts)) {
    EI(intsts);
    return E_CTX;
  }

  // Check existence
  if ((flgcb->flgid & TKMC_NOEXS_MASK) != 0) {
    EI(intsts);
    return E_NOEXS;
  }

  if (tkmc_wait_disabled(current, TTW_FLG, flgcb->flgatr)) {
    EI(intsts);
    return E_DISWAI;
  }

  // A flag that allows one waiter refuses a second task outright.
  if ((flgcb->flgatr & TA_WMUL) == 0 && !tkmc_list_empty(&flgcb->wait_queue)) {
    EI(intsts);
    return E_OBJ;
  }

  UINT flgptn = flgcb->flgptn;

  // Immediate condition check
  if (check_ptn(flgptn, waiptn, wfmode) != FALSE) {
    *p_flgptn = flgptn;

    // Clear pattern if requested
    if ((wfmode & TWF_CLR) != 0) {
      flgcb->flgptn = 0;
    } else if ((wfmode & TWF_BITCLR) != 0) {
      flgcb->flgptn &= ~waiptn;
    }

    EI(intsts);
    return E_OK;
  }

  // No wait requested (polling)
  if (tmout == TMO_POL) {
    EI(intsts);
    return E_TMOUT;
  }

  TCB *tcb = current;

  // Setup wait parameters
  tcb->winfo.event_flag.waiptn = waiptn;
  tcb->winfo.event_flag.wfmode = wfmode;
  tcb->winfo.event_flag.flgptn = 0;
  tcb->winfo.event_flag.fastmlock = fastmlock;
  if (fastmlock != NULL) {
    ++fastmlock->wai; // The end of the wait takes it back.
  }

  tkmc_init_list_head(&tcb->winfo.wait_queue); // For safety

  tkmc_insert_waiter(&flgcb->wait_queue, tcb, (flgcb->flgatr & TA_TPRI) != 0);

  tkmc_start_wait(tmout, TTW_FLG, flgcb->flgid, flgcb->flgatr);

  EI(intsts);

  // Wait here until resumed by event or timeout
  DI(intsts);
  ercd = ((volatile TCB *)current)->wupcause;
  if (ercd == E_OK) {
    *p_flgptn = current->winfo.event_flag.flgptn;
  }
  current->wupcause = E_OK;
  EI(intsts);

  return ercd;
}

static ER wai_flg_ticks(ID flgid, UINT waiptn, UINT wfmode, UINT *p_flgptn,
                        D tmout) {
  // Basic validation
  if (!tkmc_id_in_range(flgid, CFN_MAX_FLGID)) {
    return E_ID;
  }
  if (p_flgptn == NULL || waiptn == 0) {
    return E_PAR;
  }

  static const UINT VALID_WFMODE = TWF_ANDW | TWF_ORW | TWF_CLR | TWF_BITCLR;
  if ((wfmode & ~VALID_WFMODE) != 0 ||
      (wfmode & (TWF_CLR | TWF_BITCLR)) == (TWF_CLR | TWF_BITCLR)) {
    return E_PAR;
  }
  if (tmout < TMO_FEVR) {
    return E_PAR;
  }

  FLGCB *flgcb = &tkmc_flgcbs[flgid - 1];

  UINT intsts = 0;
  DI(intsts);
  return wait_flg_locked(flgcb, waiptn, wfmode, p_flgptn, tmout, intsts, NULL);
}

ER tkmc_wait_mlock(FastMLock *lock, UINT mask, D ticks, UINT intsts) {
  const ID id = lock->id;
  if (!tkmc_id_in_range(id, CFN_MAX_FLGID)) {
    EI(intsts);
    return E_PAR;
  }
  UINT pattern;
  const ER result =
      wait_flg_locked(&tkmc_flgcbs[id - 1], mask, TWF_ORW | TWF_BITCLR,
                      &pattern, ticks, intsts, lock);
  return result == E_NOEXS ? E_DLT : result;
}

/**
 * @brief Wait for event flag.
 *
 * tmout is TMO_POL, TMO_FEVR, or 1 to INT_MAX ms, counted as in tk_slp_tsk().
 *
 * A NULL p_flgptn is E_PAR, after the ID range check but before any context,
 * existence, single-waiter or pattern check, even for a poll. Nothing changes.
 *
 * With valid arguments, returns E_CTX if interrupts or dispatch are disabled,
 * no current task exists or execution is in an ISR (see tk_slp_tsk()), before
 * looking at the flag. Even a pattern that is already set is refused; nothing
 * changes and *p_flgptn is not written.
 *
 * Returns E_DISWAI if the caller disabled TTW_FLG with tk_dis_wai() and the
 * flag was not made with TA_NODISWAI. That check follows E_NOEXS and comes
 * before the single-waiter check (E_OBJ), the pattern and the poll: even a
 * pattern that is already set, a poll and a second task on a TA_WSGL flag are
 * refused, and nothing changes. A wait that tk_dis_wai() ends returns E_DISWAI
 * too.
 *
 * Returns E_OBJ when a task already waits for a flag that allows one waiter
 * (TA_WSGL). That check too comes before the pattern: a set pattern does not
 * let the second task pass, nor does a poll, and the pattern stays as it is.
 */
ER tk_wai_flg(ID flgid, UINT waiptn, UINT wfmode, UINT *p_flgptn, TMO tmout) {
  return wai_flg_ticks(flgid, waiptn, wfmode, p_flgptn,
                       tkmc_timeout_ticks(tmout));
}

/**
 * @brief Set bits in the event flag and wake up waiting tasks if matched.
 */
ER tk_set_flg(ID flgid, UINT setptn) {
  if (!tkmc_id_in_range(flgid, CFN_MAX_FLGID)) {
    return E_ID;
  }

  FLGCB *flgcb = &tkmc_flgcbs[flgid - 1];
  UINT intsts = 0;
  DI(intsts);

  if ((flgcb->flgid & TKMC_NOEXS_MASK) != 0) {
    EI(intsts);
    return E_NOEXS;
  }

  // Update flag bits
  flgcb->flgptn |= setptn;

  if (!tkmc_list_empty(&flgcb->wait_queue)) {
    TCB *tcb, *n;

    // Check each waiting task and wake up if condition met
    tkmc_list_for_each_entry_safe(tcb, n, &flgcb->wait_queue,
                                  winfo.wait_queue) {
      if (check_ptn(flgcb->flgptn, tcb->winfo.event_flag.waiptn,
                    tcb->winfo.event_flag.wfmode)) {
        tcb->winfo.event_flag.flgptn = flgcb->flgptn;

        // Optional clearing of flags
        if (tcb->winfo.event_flag.wfmode & TWF_CLR) {
          flgcb->flgptn = 0;
        } else if (tcb->winfo.event_flag.wfmode & TWF_BITCLR) {
          flgcb->flgptn &= ~(tcb->winfo.event_flag.waiptn);
        }

        // Take the task off the wait queue and the timer queue, and end its
        // wait (ready, or suspended if it is also suspended).
        tkmc_complete_wait(tcb, E_OK);
      }
    }

    tkmc_dispatch_if_needed();
  }

  EI(intsts);

  return E_OK;
}

/**
 * @brief Clear bits of the event flag: the pattern becomes flgptn & clrptn.
 *
 * As μT-Kernel defines it, clrptn names the bits to keep; the bits that are 0
 * in clrptn are cleared. To clear bit 0, pass ~0x1.
 */
ER tk_clr_flg(ID flgid, UINT clrptn) {
  if (!tkmc_id_in_range(flgid, CFN_MAX_FLGID)) {
    return E_ID;
  }
  FLGCB *flgcb = &tkmc_flgcbs[flgid - 1];
  UINT intsts = 0;
  DI(intsts);

  if ((flgcb->flgid & TKMC_NOEXS_MASK) != 0) {
    EI(intsts);
    return E_NOEXS;
  }

  flgcb->flgptn &= clrptn;

  EI(intsts);
  return E_OK;
}

/**
 * @brief Refer to the state of an event flag.
 *
 * Writes into pk_rflg: exinf as created, wtsk (the task at the head of the wait
 * queue, or 0) and flgptn (the current pattern). Not a wait call: a task with
 * interrupts disabled, a handler and start-up code before the first task may
 * call it.
 *
 * @return E_OK; E_ID for an ID out of range, then E_PAR for a NULL pk_rflg,
 *         then E_NOEXS if the flag does not exist. A refusal writes nothing
 *         into pk_rflg.
 */
ER tk_ref_flg(ID flgid, T_RFLG *pk_rflg) {
  if (!tkmc_id_in_range(flgid, CFN_MAX_FLGID)) {
    return E_ID;
  }
  if (pk_rflg == NULL) {
    return E_PAR;
  }
  const FLGCB *flgcb = &tkmc_flgcbs[flgid - 1];
  UINT intsts = 0;
  DI(intsts);

  if ((flgcb->flgid & TKMC_NOEXS_MASK) != 0) {
    EI(intsts);
    return E_NOEXS;
  }

  pk_rflg->exinf = flgcb->exinf;
  pk_rflg->wtsk = tkmc_first_waiter_id(&flgcb->wait_queue);
  pk_rflg->flgptn = flgcb->flgptn;
  EI(intsts);
  return E_OK;
}

/** @brief tk_wai_flg() with a time limit in microseconds; see
 * tkmc_timeout_ticks_u() for how the limit is counted. */
ER tk_wai_flg_u(ID flgid, UINT waiptn, UINT wfmode, UINT *p_flgptn,
                TMO_U tmout_u) {
  return wai_flg_ticks(flgid, waiptn, wfmode, p_flgptn,
                       tkmc_timeout_ticks_u(tmout_u));
}

// Refers to the event flag IDs in use, in ascending order. See
// docs/kernel/behavior.md#debugger-support.
INT td_lst_flg(ID list[], INT nent) {
  if (!tkmc_id_list_valid(list, nent)) {
    return E_PAR;
  }
  INT count = 0;
  UINT intsts = 0;
  DI(intsts);
  for (UINT i = 0; i < CFN_MAX_FLGID; ++i) {
    if ((tkmc_flgcbs[i].flgid & TKMC_NOEXS_MASK) == 0) {
      tkmc_id_list_add(list, nent, &count, tkmc_flgcbs[i].flgid);
    }
  }
  EI(intsts);
  return count;
}

// Refers to the state of the object as tk_ref_flg() does. See
// docs/kernel/behavior.md#debugger-support.
ER td_ref_flg(ID flgid, TD_RFLG *pk_rflg) { return tk_ref_flg(flgid, pk_rflg); }

#if TKM_USE_DSNAME
ER tkmc_flg_dsname(ID flgid, UB **name) {
  FLGCB *const flgcb = &tkmc_flgcbs[flgid - 1];
  return tkmc_find_dsname((flgcb->flgid & TKMC_NOEXS_MASK) == 0, flgcb->flgatr,
                          flgcb->dsname, name);
}
#endif

// Refers to the tasks that wait for the event flag, from the head of the
// wait queue. See docs/kernel/behavior.md#debugger-support.
INT td_flg_que(ID flgid, ID list[], INT nent) {
  if (!tkmc_id_in_range(flgid, CFN_MAX_FLGID)) {
    return E_ID;
  }
  if (!tkmc_id_list_valid(list, nent)) {
    return E_PAR;
  }
  const FLGCB *cb = &tkmc_flgcbs[flgid - 1];
  UINT intsts = 0;
  DI(intsts);
  INT count = E_NOEXS;
  if ((cb->flgid & TKMC_NOEXS_MASK) == 0) {
    count = tkmc_waiter_ids(&cb->wait_queue, list, nent);
  }
  EI(intsts);
  return count;
}

#define TKMC_SVC_WRAP_EVENT_FLAG
#include "svc_trace_wrappers.h"
