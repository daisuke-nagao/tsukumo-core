/*
 * SPDX-FileCopyrightText: 2025 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "semaphore.h"
#include <tk/dbgspt.h>

#include "context.h"
#include "dispatch.h"
#include "dsname.h"
#include "object_id.h"
#include "task.h"
#include "timer.h"

// Array of semaphore control blocks
SEMCB tkmc_semcbs[CFN_MAX_SEMID];
_Static_assert(CFN_MAX_SEMID < TKMC_NOEXS_MASK,
               "CFN_MAX_SEMID must be less than TKMC_NOEXS_MASK (0x80000000).");
// Free list that holds semaphore control blocks that are not yet allocated
static tkmc_list_head tkmc_free_semcb;

/**
 * @brief Initializes the semaphore control block table.
 *
 * This function sets up all semaphore control blocks (SEMCB) by:
 * - Initializing each SEMCB with a unique semid marked as non-existent
 *   (using TKMC_NOEXS_MASK).
 * - Initializing the wait queue for each SEMCB.
 * - Adding each SEMCB to the free list for later allocation.
 */
void tkmc_init_semcb(void) {
  tkmc_init_list_head(&tkmc_free_semcb);

  for (int i = 0; i < CFN_MAX_SEMID; ++i) {
    SEMCB *semcb = &tkmc_semcbs[i];
    *semcb = (SEMCB){
        // Set semid to (i+1) and mark as non-existent initially.
        .semid = (i + 1) | TKMC_NOEXS_MASK,
        .exinf = NULL, // Extended information (user data), initially NULL.
        .sematr = 0,   // Semaphore attributes; will be set on creation.
        .semcnt = 0,   // Current resource count, initially 0.
        .maxsem = 0,   // Maximum resource count, initially 0.
    };
    // Initialize the wait queue list head for each semaphore.
    tkmc_init_list_head(&semcb->wait_queue);
    // Add the semaphore control block's wait queue to the free list.
    tkmc_list_add_tail(&semcb->wait_queue, &tkmc_free_semcb);
  }
}

/**
 * @brief Creates a semaphore object.
 *
 * This function allocates a semaphore control block (SEMCB) from the free list,
 * validates the given semaphore attributes and counts, and initializes the
 * SEMCB with the provided creation parameters. The semaphore is marked as
 * allocated by removing the TKMC_NOEXS_MASK from its semid.
 *
 * @param pk_csem Pointer to a creation parameter structure containing:
 *                - sematr  : Semaphore attribute flags.
 *                - isemcnt : Initial resource count, 0 to maxsem.
 *                - maxsem  : Maximum allowable resource count, 1 to
 *                            TK_SEMAPHORE_MAXCNT.
 *                - exinf   : Extended user information.
 * @return Semaphore identifier on success, or an error code: E_PAR for a NULL
 * packet (before any access or allocation), then E_RSATR for an
 * attribute the kernel does not support, then E_PAR for a count out of range,
 * then E_LIMIT when no semaphore is left. A refusal changes nothing.
 */
ID tk_cre_sem(CONST T_CSEM *pk_csem) {
  if (pk_csem == NULL) {
    return E_PAR;
  }
  // Each field is read once, so a packet that changes during the call cannot
  // get a value past the checks.
  const ATR sematr = pk_csem->sematr;
  const INT isemcnt = pk_csem->isemcnt;
  const INT maxsem = pk_csem->maxsem;

  // Define valid attribute mask (combination of supported attributes)
  static const ATR VALID_SEMATR =
      TA_TFIFO | TA_TPRI | TA_CNT | TA_FIRST | TA_NODISWAI | TKMC_DSNAME_ATR;

  // Check for invalid attribute bits
  if ((sematr & ~VALID_SEMATR) != 0) {
    return E_RSATR; // Return error if invalid attribute bits are set.
  }

  // tk_sig_sem() relies on 0 <= semcnt <= maxsem to compare without overflow.
  if (maxsem < 1 || maxsem > TK_SEMAPHORE_MAXCNT || isemcnt < 0 ||
      isemcnt > maxsem) {
    return E_PAR;
  }

  UINT intsts = 0;
  SEMCB *new_semcb = NULL;
  ID new_semid = 0;

  DI(intsts); // Disable interrupts to protect shared data.

  if (!tkmc_list_empty(&tkmc_free_semcb)) {
    // Allocate a new SEMCB from the free list.
    new_semcb = tkmc_list_first_entry(&tkmc_free_semcb, SEMCB, wait_queue);
    tkmc_list_del(&new_semcb->wait_queue);
    tkmc_init_list_head(&new_semcb->wait_queue);

    // Remove the TKMC_NOEXS_MASK to mark the semaphore as allocated.
    new_semid = new_semcb->semid & ~TKMC_NOEXS_MASK;
    new_semcb->semid = new_semid;
    ++new_semcb->generation;

    // Initialize semaphore control block with parameters provided.
    new_semcb->exinf = pk_csem->exinf;
    new_semcb->sematr = sematr;
    TKMC_KEEP_DSNAME(new_semcb, sematr, pk_csem);
    new_semcb->semcnt = isemcnt;
    new_semcb->maxsem = maxsem;
  } else {
    new_semid = (ID)E_LIMIT; // No available SEMCB found.
  }

  EI(intsts); // Restore interrupts.

  return new_semid;
}

// FastLock passes its saved status to keep the generation check and wait
// atomic, and itself, so that the end of the wait takes back its count. Public
// calls validate their arguments before disabling interrupts.
static ER wai_sem_ticks(ID semid, INT cnt, D tmout, const UINT *saved,
                        FastLock *fastlock) {
  UINT intsts = 0;
  if (saved != NULL) {
    intsts = *saved;
  } else {
    if (!tkmc_id_in_range(semid, CFN_MAX_SEMID)) {
      return E_ID;
    }
    if (cnt <= 0 || tmout < TMO_FEVR) {
      return E_PAR;
    }
    DI(intsts);
  }
  SEMCB *const semcb = &tkmc_semcbs[semid - 1];
  if (!tkmc_can_block(intsts)) {
    EI(intsts);
    return E_CTX;
  }

  // Check if the semaphore object exists by verifying TKMC_NOEXS_MASK.
  if ((semcb->semid & TKMC_NOEXS_MASK) != 0) {
    EI(intsts);
    return E_NOEXS;
  }
  if (cnt > semcb->maxsem) {
    EI(intsts);
    return E_PAR;
  }
  if (tkmc_wait_disabled(current, TTW_SEM, semcb->sematr)) {
    EI(intsts);
    return E_DISWAI;
  }

  // Immediate check: sufficient resources, and no waiter that comes first. A
  // check of the count alone let a small request pass the head of a TA_FIRST
  // queue again and again. Refusing whenever a task waits is not right either:
  // under TA_TPRI a request that outranks the head would be queued ahead of it.
  BOOL may_take = semcb->semcnt >= cnt;
  if (may_take && !tkmc_list_empty(&semcb->wait_queue) &&
      (semcb->sematr & TA_CNT) == 0) {
    const TCB *head =
        tkmc_list_first_entry(&semcb->wait_queue, TCB, winfo.wait_queue);
    may_take = (semcb->sematr & TA_TPRI) != 0 && current->tskpri < head->tskpri;
  }
  if (may_take) {
    semcb->semcnt -= cnt;
    EI(intsts);
    return E_OK;
  }

  // If polling is requested (non-blocking), return timeout immediately.
  if (tmout == TMO_POL) {
    EI(intsts);
    return E_TMOUT;
  }

  TCB *tcb = current;

  // Configure the waiting parameters for the task.
  tcb->winfo.semaphore.semcnt = cnt;
  tcb->winfo.semaphore.semcb = semcb;
  tcb->winfo.semaphore.fastlock = fastlock;

  // Reset the task's wait queue link for safety.
  tkmc_init_list_head(&tcb->winfo.wait_queue); // safety

  tkmc_insert_waiter(&semcb->wait_queue, tcb, (semcb->sematr & TA_TPRI) != 0);

  tkmc_start_wait(tmout, TTW_SEM, semcb->semid, semcb->sematr);

  EI(intsts);

  // After the wait, re-disable interrupts and fetch the wakeup cause.
  DI(intsts);
  ER ercd = tkmc_take_wakeup_cause(current);
  EI(intsts);

  return ercd;
}

void tkmc_wait_lock(FastLock *lock, UINT intsts) {
  const ID semid = lock->id;
  if (!tkmc_id_in_range(semid, CFN_MAX_SEMID)) {
    EI(intsts);
    return;
  }
  SEMCB *const cb = &tkmc_semcbs[semid - 1];
  const UD generation = cb->generation;
  // The end of a released wait took the count of the task back; the retry adds
  // it again, and finds the lock free if the holder gave it back meanwhile. A
  // lock deleted meanwhile has id 0 or the ID of a new lock in the same control
  // block, and a new lock that got the same ID has a new generation: the count
  // then belongs to another lock, and the retry must not touch it.
  while (wai_sem_ticks(semid, 1, TMO_FEVR, &intsts, lock) == E_RLWAI) {
    DI(intsts);
    if (cb->generation != generation || lock->id != semid || ++lock->cnt <= 0) {
      EI(intsts);
      return;
    }
  }
}

/**
 * @brief Wait (pend) on a semaphore.
 *
 * This function causes the current task to wait for the specified number of
 * semaphore resources. It performs parameter validation, checks for immediate
 * availability, and if necessary, enqueues the task in the semaphore's wait
 * queue. For polling (non-blocking) requests, it returns immediately if
 * resources are insufficient. When resources become available or on timeout,
 * the task is resumed.
 *
 * A request takes the resources at once only if enough are left and no waiter
 * comes before it. Under TA_CNT, any request may take them. Under TA_FIRST, a
 * request that finds tasks waiting takes nothing at once, unless the semaphore
 * is TA_TPRI and the task has a strictly higher priority than the first
 * waiter. A request that may not take the resources is refused like one that
 * finds too few: E_TMOUT for a poll, a wait otherwise.
 *
 * @param semid Semaphore identifier.
 * @param cnt Number of resources requested.
 * @param tmout Timeout period (TMO_POL for polling; TMO_FEVR for infinite wait
 * or 1 to INT_MAX ms for finite timeout, counted as in tk_slp_tsk()).
 * @return E_OK upon success, or an error code like E_ID, E_PAR, E_TMOUT, or
 * E_NOEXS. E_PAR also for a cnt above the maximum of the semaphore, after
 * E_NOEXS: such a request could only wait for ever. E_CTX if interrupts or
 * dispatch are disabled, no current task exists or execution is in an ISR (see
 * tk_slp_tsk()): checked before the semaphore is looked at, so even a request
 * that could succeed at once is refused and nothing is changed.
 * E_DISWAI if the caller disabled TTW_SEM with tk_dis_wai() and the semaphore
 * was not made with TA_NODISWAI: checked after E_PAR for the count, so a
 * request that could succeed at once, or poll, is refused and nothing is
 * changed. A wait that tk_dis_wai() ends returns E_DISWAI too.
 */
ER tk_wai_sem(ID semid, INT cnt, TMO tmout) {
  return wai_sem_ticks(semid, cnt, tkmc_timeout_ticks(tmout), NULL, NULL);
}

/**
 * @brief Signals a semaphore to release resources.
 *
 * This function releases (returns) a given number of resources back to the
 * semaphore. It first validates the input and ensures that releasing the
 * requested count does not exceed the semaphore's maximum limit. Then, it
 * iterates over the wait queue, checking if any waiting tasks can have their
 * resource requests satisfied with the newly available resources. Each task
 * whose request is met is:
 *   - Removed from the wait queue.
 *   - Removed from the timer queue if a timeout was pending.
 *   - Its wait ends (wakeup cause set to E_OK): the task goes to its ready
 *     queue, or becomes suspended if it was waiting and suspended.
 *   - Its resource requirement is subtracted from the semaphore count.
 * Finally, if a higher-priority task is ready, a dispatch is requested.
 *
 * @param semid Semaphore identifier.
 * @param cnt Number of resources to release.
 * @return E_OK on success, or an error code such as E_ID, E_PAR, E_NOEXS, or
 * E_QOVR. E_QOVR when the count plus cnt would exceed the maximum, counted
 * before any unit goes to a waiter, even one that would take them at once; the
 * refusal changes neither the count nor the waiters.
 */
ER tk_sig_sem(ID semid, INT cnt) {
  // Validate input parameters.
  if (!tkmc_id_in_range(semid, CFN_MAX_SEMID)) {
    return E_ID;
  }
  if (cnt <= 0) {
    return E_PAR;
  }

  SEMCB *semcb = &tkmc_semcbs[semid - 1];

  UINT intsts = 0;
  DI(intsts);

  // Confirm that the semaphore object exists (i.e. is allocated).
  if ((semcb->semid & TKMC_NOEXS_MASK) != 0) {
    EI(intsts);
    return E_NOEXS;
  }

  // Check that releasing cnt resources does not exceed the maximum resource
  // limit. The count is checked before any of it goes to the waiters, and the
  // difference cannot overflow, as tk_cre_sem() keeps 0 <= semcnt <= maxsem.
  if (cnt > semcb->maxsem - semcb->semcnt) {
    EI(intsts);
    return E_QOVR; // Overflow error
  }

  // Increase the semaphore's resource count.
  semcb->semcnt += cnt;
  tkmc_sem_serve_waiters(semcb);

  tkmc_dispatch_if_needed();
  EI(intsts);

  return E_OK;
}

/*
 * See semaphore.h. Also called when a waiter leaves without its units (its
 * time limit, tk_rel_wai(), tk_dis_wai()): under TA_FIRST it may have held
 * back the waiters behind it. Not under TA_CNT: the walk would find nothing,
 * as every request the units covered was served when they were signalled (see
 * tkmc_complete_wait()).
 */
void tkmc_sem_serve_waiters(SEMCB *semcb) {
  TCB *pos, *n;
  // Traverse the wait queue safely; tasks are examined in FIFO order.
  tkmc_list_for_each_entry_safe(pos, n, &semcb->wait_queue, winfo.wait_queue) {
    INT req = pos->winfo.semaphore.semcnt;
    // If resources are insufficient for the waiting task...
    if (semcb->semcnt < req) {
      // If the semaphore attribute TA_CNT is not set, break out of the loop.
      if ((semcb->sematr & TA_CNT) == 0) {
        break;
      } else {
        // Otherwise, continue checking the next waiting task.
        continue;
      }
    }

    // Its request is satisfied: take it off the wait queue and the timer
    // queue, and end its wait (ready, or suspended if it is also suspended).
    tkmc_complete_wait(pos, E_OK);

    // Subtract the assigned resources from the semaphore count.
    semcb->semcnt -= req;

    // If resources have been depleted, exit the loop.
    if (semcb->semcnt <= 0) {
      break;
    }
  }
}

/**
 * @brief Deletes a semaphore object.
 *
 * This function deallocates a semaphore control block (SEMCB) and marks it as
 * non-existent. It clears the semaphore attributes and counts, and adds the
 * SEMCB back to the free list for future allocation. The function also
 * validates the semaphore ID and checks if the semaphore object exists before
 * proceeding with the deletion.
 *
 * Tasks that wait for the semaphore are released with E_DLT, and a task switch
 * is requested if one of them should run before the caller.
 *
 */
ER tk_del_sem(ID semid) {
  // Validate the semaphore ID.
  if (!tkmc_id_in_range(semid, CFN_MAX_SEMID)) {
    return E_ID;
  }
  SEMCB *semcb = &tkmc_semcbs[semid - 1];
  UINT intsts = 0;
  DI(intsts);

  // Check if the semaphore object exists (i.e. is allocated).
  if ((semcb->semid & TKMC_NOEXS_MASK) != 0) {
    EI(intsts);
    return E_NOEXS;
  }

  // Release everyone who waits, with the cause that says the semaphore was
  // deleted. This comes first: the wait queue head is about to become a link of
  // the free list, and a waiter that was still linked to it would be unlinked
  // from the free list later (by its time limit, for one), which corrupts it.
  BOOL released = FALSE;
  while (!tkmc_list_empty(&semcb->wait_queue)) {
    TCB *tcb = tkmc_list_first_entry(&semcb->wait_queue, TCB, winfo.wait_queue);
    tkmc_complete_wait(tcb, E_DLT);
    released = TRUE;
  }

  // Mark the semaphore as non-existent by setting the TKMC_NOEXS_MASK.
  semcb->semid |= TKMC_NOEXS_MASK;

  // Clear the semaphore attributes and counts.
  semcb->exinf = NULL;
  semcb->sematr = 0;
  semcb->semcnt = 0;
  semcb->maxsem = 0;

  // Add the semaphore control block back to the free list.
  tkmc_list_add_tail(&semcb->wait_queue, &tkmc_free_semcb);

  // The released tasks may outrank the one that deleted the semaphore.
  if (released) {
    tkmc_dispatch_if_needed();
  }

  EI(intsts);
  return E_OK;
}

/**
 * @brief Refer to the state of a semaphore.
 *
 * Writes into pk_rsem: exinf as created, wtsk (the task at the head of the wait
 * queue, or 0) and semcnt (the current count). Not a wait call: a task with
 * interrupts disabled, a handler and start-up code before the first task may
 * call it.
 *
 * @return E_OK; E_ID for an ID out of range, then E_PAR for a NULL pk_rsem,
 *         then E_NOEXS if the semaphore does not exist. A refusal writes
 *         nothing into pk_rsem.
 */
ER tk_ref_sem(ID semid, T_RSEM *pk_rsem) {
  if (!tkmc_id_in_range(semid, CFN_MAX_SEMID)) {
    return E_ID;
  }
  if (pk_rsem == NULL) {
    return E_PAR;
  }
  const SEMCB *semcb = &tkmc_semcbs[semid - 1];
  UINT intsts = 0;
  DI(intsts);

  if ((semcb->semid & TKMC_NOEXS_MASK) != 0) {
    EI(intsts);
    return E_NOEXS;
  }

  pk_rsem->exinf = semcb->exinf;
  pk_rsem->wtsk = tkmc_first_waiter_id(&semcb->wait_queue);
  pk_rsem->semcnt = semcb->semcnt;
  EI(intsts);
  return E_OK;
}

/** @brief tk_wai_sem() with a time limit in microseconds; see
 * tkmc_timeout_ticks_u() for how the limit is counted. */
ER tk_wai_sem_u(ID semid, INT cnt, TMO_U tmout_u) {
  return wai_sem_ticks(semid, cnt, tkmc_timeout_ticks_u(tmout_u), NULL, NULL);
}

// Refers to the semaphore IDs in use, in ascending order. See
// docs/kernel/behavior.md#debugger-support.
INT td_lst_sem(ID list[], INT nent) {
  if (!tkmc_id_list_valid(list, nent)) {
    return E_PAR;
  }
  INT count = 0;
  UINT intsts = 0;
  DI(intsts);
  for (UINT i = 0; i < CFN_MAX_SEMID; ++i) {
    if ((tkmc_semcbs[i].semid & TKMC_NOEXS_MASK) == 0) {
      tkmc_id_list_add(list, nent, &count, tkmc_semcbs[i].semid);
    }
  }
  EI(intsts);
  return count;
}

// Refers to the state of the object as tk_ref_sem() does. See
// docs/kernel/behavior.md#debugger-support.
ER td_ref_sem(ID semid, TD_RSEM *pk_rsem) { return tk_ref_sem(semid, pk_rsem); }

#if TKM_USE_DSNAME
ER tkmc_sem_dsname(ID semid, UB **name) {
  SEMCB *const semcb = &tkmc_semcbs[semid - 1];
  return tkmc_find_dsname((semcb->semid & TKMC_NOEXS_MASK) == 0, semcb->sematr,
                          semcb->dsname, name);
}
#endif

// Refers to the tasks that wait to get units of the semaphore, from the head of
// the wait queue. See docs/kernel/behavior.md#debugger-support.
INT td_sem_que(ID semid, ID list[], INT nent) {
  if (!tkmc_id_in_range(semid, CFN_MAX_SEMID)) {
    return E_ID;
  }
  if (!tkmc_id_list_valid(list, nent)) {
    return E_PAR;
  }
  const SEMCB *cb = &tkmc_semcbs[semid - 1];
  UINT intsts = 0;
  DI(intsts);
  INT count = E_NOEXS;
  if ((cb->semid & TKMC_NOEXS_MASK) == 0) {
    count = tkmc_waiter_ids(&cb->wait_queue, list, nent);
  }
  EI(intsts);
  return count;
}

#define TKMC_SVC_WRAP_SEMAPHORE
#include "svc_trace_wrappers.h"
