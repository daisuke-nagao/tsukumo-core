/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <sys/interrupt.h>
#include <tk/tkernel.h>

// The fast lock: a count in the control block of the caller and a binary
// semaphore. cnt is -1 while the lock is free, and each Lock() adds 1, so a
// Lock() that makes it positive finds the lock held and waits on the
// semaphore. Unlock() takes 1 off, and a count that was positive had a task
// that waits or is about to, so it signals the semaphore. A Lock() that finds
// the lock free never enters the kernel. A Lock() whose wait fails (the task
// was released from the wait, or the lock deleted) leaves its count behind, as
// the specification does not give Lock() a way to report that. The semaphore
// has TA_NODISWAI, so a task that banned waits with tk_dis_wai() still waits
// for the lock: the refusal could not be reported either, and Lock() would
// return at once into the critical section of the holder.

static INT increment(FastLock *lock) {
  UINT intsts;
  DI(intsts);
  const INT count = ++lock->cnt;
  EI(intsts);
  return count;
}

// Returns the count before the decrement.
static INT decrement(FastLock *lock) {
  UINT intsts;
  DI(intsts);
  const INT count = lock->cnt--;
  EI(intsts);
  return count;
}

/**
 * @brief Create a fast lock, free. It takes a semaphore of the system.
 *
 * @param lock Control block of the caller, which it must not touch afterwards.
 * @param name Kept in the control block; may be NULL.
 * @return E_OK; E_LIMIT when no semaphore is left.
 */
ER CreateLock(FastLock *lock, CONST UB *name) {
  const ID semid = tk_cre_sem(
      &(T_CSEM){.sematr = TA_TPRI | TA_NODISWAI, .isemcnt = 0, .maxsem = 1});
  if (semid < E_OK) {
    return semid;
  }
  lock->id = semid;
  lock->cnt = -1;
  lock->name = name;
  return E_OK;
}

/**
 * @brief Delete a fast lock. A task that waits for it is released with E_DLT,
 * which Lock() does not report. Nothing is checked.
 */
void DeleteLock(FastLock *lock) {
  if (lock->id > 0) {
    tk_del_sem(lock->id);
  }
  lock->id = 0;
}

/**
 * @brief Take a fast lock, waiting in the order of task priority while another
 * task holds it. Nothing is checked. The specification marks the call as
 * unavailable in the task-independent portion; a call there that finds the
 * lock held cannot wait, returns at once without the lock and leaves its count
 * behind.
 */
void Lock(FastLock *lock) {
  if (increment(lock) > 0) {
    tk_wai_sem(lock->id, 1, TMO_FEVR);
  }
}

/**
 * @brief Give a fast lock back; the first task that waits for it takes it.
 * Any task may give it back. Nothing is checked.
 */
void Unlock(FastLock *lock) {
  if (decrement(lock) > 0) {
    tk_sig_sem(lock->id, 1);
  }
}
