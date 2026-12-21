/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <sys/interrupt.h>
#include <tk/tkernel.h>

#include "semaphore.h"

// The fast lock: a count in the control block of the caller and a binary
// semaphore. cnt is -1 while the lock is free, and each Lock() adds 1, so a
// Lock() that makes it positive finds the lock held and waits on the
// semaphore. Unlock() takes 1 off, and a count that was positive had a task
// that waits, so it signals the semaphore, which hands the lock to that task. A
// Lock() that finds the lock free never enters the kernel. A wait that ends
// without the lock (tk_rel_wai(), DeleteLock(), tk_ter_tsk()) takes the count
// of the task back at once, as the task may never run again; a task that
// tk_rel_wai() released adds it again and retries, because Lock() cannot report
// failure. The semaphore
// has TA_NODISWAI, so a task that banned waits with tk_dis_wai() still waits
// for the lock: the refusal could not be reported either, and Lock() would
// return at once into the critical section of the holder.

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
  UINT intsts;
  DI(intsts);
  const ID id = lock->id;
  lock->id = 0;
  if (id > 0) {
    tk_del_sem(id);
  }
  EI(intsts);
}

/**
 * @brief Take a fast lock, waiting in the order of task priority while another
 * task holds it. Nothing is checked. The specification marks the call as
 * unavailable in the task-independent portion; a call there that finds the
 * lock held cannot wait, returns at once without the lock and leaves its count
 * behind.
 */
void Lock(FastLock *lock) {
  UINT intsts;
  DI(intsts);
  if (++lock->cnt > 0) {
    tkmc_wait_lock(lock, intsts);
  } else {
    EI(intsts);
  }
}

/**
 * @brief Give a fast lock back; the first task that waits for it takes it.
 * Any task may give it back. Nothing is checked.
 */
void Unlock(FastLock *lock) {
  UINT intsts;
  DI(intsts);
  if (lock->cnt-- > 0) {
    tk_sig_sem(lock->id, 1);
  }
  EI(intsts);
}
