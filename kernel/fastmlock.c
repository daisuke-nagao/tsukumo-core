/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <sys/interrupt.h>
#include <tk/tkernel.h>

#include "event_flag.h"
#include "timer.h"

// The fast multi-lock: one lock for each bit of UINT, held in flg, and an event
// flag that a task waits on while its bit is held. wai counts the tasks that
// wait in MLock*(), so that MUnlock() sets the event flag only if one may be
// waiting; the kernel adds the task as the wait begins and takes it off as the
// wait ends, however it ends, as the task may never run again.
// When one may, MUnlock() keeps the bit held and sets the same bit of the event
// flag: the bit of the event flag is a token that the first task to wait for
// that number takes (TWF_BITCLR), and that task holds the number without
// trying again. The specification has the head of the queue acquire the lock;
// clearing the bit instead, as the reference implementation does, lets a task
// that runs first take the number again, so a waiter can starve and a time
// limit never ends. A token that no task waits for (the waiters wait for other
// numbers, or timed out) stays and is taken by the next task that finds the
// number held.

enum { LOCK_NUMBERS = sizeof(UINT) * 8 };

static BOOL usable(const FastMLock *lock, INT no) {
  return lock != NULL && lock->id > 0 && no >= 0 && no < LOCK_NUMBERS;
}

static ER lock_number(FastMLock *lock, INT no, D ticks) {
  UINT intsts;
  DI(intsts);
  if (!usable(lock, no) || ticks < TMO_FEVR) {
    EI(intsts);
    return E_PAR;
  }
  const UINT mask = (UINT)1 << no;
  if ((lock->flg & mask) != 0) {
    return tkmc_wait_mlock(lock, mask, ticks, intsts);
  }
  lock->flg |= mask;
  EI(intsts);
  return E_OK;
}

/**
 * @brief Create a fast multi-lock with every lock number free. It takes an
 * event flag of the system.
 *
 * @param lock Control block of the caller, which it must not touch afterwards.
 * @param name Kept in the control block; may be NULL.
 * @return E_OK; E_LIMIT when no event flag is left.
 */
ER CreateMLock(FastMLock *lock, CONST UB *name) {
  const ID flgid =
      tk_cre_flg(&(T_CFLG){.flgatr = TA_TPRI | TA_WMUL | TA_NODISWAI});
  if (flgid < E_OK) {
    return flgid;
  }
  lock->id = flgid;
  lock->wai = 0;
  lock->flg = 0;
  lock->name = name;
  return E_OK;
}

/**
 * @brief Delete a fast multi-lock. A task that waits for it is released with
 * E_DLT.
 *
 * @return E_OK; E_PAR for a NULL lock and for one that is not created or is
 *   deleted.
 */
ER DeleteMLock(FastMLock *lock) {
  if (lock == NULL || lock->id <= 0) {
    return E_PAR;
  }
  UINT intsts;
  DI(intsts);
  const ER ercd = tk_del_flg(lock->id);
  if (ercd == E_OK) {
    lock->id = 0;
  }
  EI(intsts);
  return ercd;
}

/**
 * @brief Take lock number no of a fast multi-lock, waiting while another task
 * holds that number, in the order of task priority. The other numbers do not
 * matter. tk_dis_wai() neither refuses nor ends the wait.
 *
 * @param no 0 to the bit width of UINT minus 1.
 * @return E_OK; E_PAR for a NULL lock, one that is not created or is deleted, a
 *   number out of range; E_DLT if the lock is deleted while waiting; E_RLWAI if
 *   the wait is released; and what the wait returns when it cannot happen, such
 *   as E_CTX in the task-independent portion.
 */
ER MLock(FastMLock *lock, INT no) { return lock_number(lock, no, TMO_FEVR); }

/**
 * @brief MLock() that gives up after tmout ms, with E_TMOUT.
 *
 * @param tmout TMO_POL, TMO_FEVR or a number of ms; E_PAR for a smaller value.
 */
ER MLockTmo(FastMLock *lock, INT no, TMO tmout) {
  return lock_number(lock, no, tkmc_timeout_ticks(tmout));
}

/** @brief MLockTmo() with the time limit in us. */
ER MLockTmo_u(FastMLock *lock, INT no, TMO_U tmout_u) {
  return lock_number(lock, no, tkmc_timeout_ticks_u(tmout_u));
}

/**
 * @brief Give lock number no back; the first task that waits for that number
 * holds it from now on, though it has not run yet. Any task may give it back.
 *
 * @return E_OK; E_PAR for a NULL lock, one that is not created or is deleted, a
 *   number out of range.
 */
ER MUnlock(FastMLock *lock, INT no) {
  if (!usable(lock, no)) {
    return E_PAR;
  }
  const UINT mask = (UINT)1 << no;
  UINT intsts;
  DI(intsts);
  ER result = E_OK;
  if (lock->wai != 0) {
    result = tk_set_flg(lock->id, mask);
  } else {
    lock->flg &= ~mask;
  }
  EI(intsts);
  return result;
}
