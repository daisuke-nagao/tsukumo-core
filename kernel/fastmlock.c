/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <sys/interrupt.h>
#include <tk/tkernel.h>

// The fast multi-lock: one lock for each bit of UINT, held in flg, and an event
// flag that a task waits on while its bit is held. wai counts the tasks in
// MLock*(), so that MUnlock() sets the event flag only if one may be waiting.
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

// Sets the bit and returns whether it was set before.
static BOOL test_and_set(FastMLock *lock, INT no) {
  const UINT mask = (UINT)1 << no;
  UINT intsts;
  DI(intsts);
  const BOOL was_set = (lock->flg & mask) != 0;
  lock->flg |= mask;
  EI(intsts);
  return was_set;
}

// Counts the caller as a waiter and returns the ID of the event flag it will
// wait on, or 0 if the lock was deleted since the caller checked it.
static ID enter_waiter(FastMLock *lock) {
  UINT intsts;
  DI(intsts);
  const ID id = lock->id;
  if (id > 0) {
    lock->wai++;
  }
  EI(intsts);
  return id;
}

// Takes the caller off the waiter count, unless the lock it counted itself in
// was deleted: the control block may belong to a lock created again, which a
// task that was released or timed out before the delete must not touch.
static void leave_waiter(FastMLock *lock, ID id) {
  UINT intsts;
  DI(intsts);
  if (lock->id == id) {
    lock->wai--;
  }
  EI(intsts);
}

// tmout_u is used instead of tmout when micro is TRUE.
static ER lock_number(FastMLock *lock, INT no, BOOL micro, TMO tmout,
                      TMO_U tmout_u) {
  if (!usable(lock, no) || (micro ? tmout_u < TMO_FEVR : tmout < TMO_FEVR)) {
    return E_PAR;
  }
  const ID id = enter_waiter(lock);
  if (id <= 0) {
    return E_PAR;
  }
  ER ercd = E_OK;
  if (test_and_set(lock, no)) {
    const UINT ptn = (UINT)1 << no;
    UINT flgptn;
    ercd = micro ? tk_wai_flg_u(id, ptn, TWF_ORW | TWF_BITCLR, &flgptn, tmout_u)
                 : tk_wai_flg(id, ptn, TWF_ORW | TWF_BITCLR, &flgptn, tmout);
  }
  // The lock was deleted before the wait began: its event flag is gone.
  if (ercd == E_NOEXS || ercd == E_ID) {
    ercd = E_DLT;
  }
  leave_waiter(lock, id);
  return ercd;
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
  const ER ercd = tk_del_flg(lock->id);
  if (ercd < E_OK) {
    return ercd;
  }
  lock->id = 0;
  return E_OK;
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
ER MLock(FastMLock *lock, INT no) {
  return lock_number(lock, no, FALSE, TMO_FEVR, 0);
}

/**
 * @brief MLock() that gives up after tmout ms, with E_TMOUT.
 *
 * @param tmout TMO_POL, TMO_FEVR or a number of ms; E_PAR for a smaller value.
 */
ER MLockTmo(FastMLock *lock, INT no, TMO tmout) {
  return lock_number(lock, no, FALSE, tmout, 0);
}

/** @brief MLockTmo() with the time limit in us. */
ER MLockTmo_u(FastMLock *lock, INT no, TMO_U tmout_u) {
  return lock_number(lock, no, TRUE, 0, tmout_u);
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
  const BOOL contended = lock->wai != 0;
  if (!contended) {
    lock->flg &= ~mask;
  }
  EI(intsts);
  return contended ? tk_set_flg(lock->id, mask) : E_OK;
}
