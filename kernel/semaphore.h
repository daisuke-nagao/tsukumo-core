/*
 * SPDX-FileCopyrightText: 2025 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_0195ECC8_7D68_710E_9F8F_8F0218E85157
#define UUID_0195ECC8_7D68_710E_9F8F_8F0218E85157

#include <tk/tkernel.h>

#include "list.h"

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

typedef struct SEMCB {
  tkmc_list_head wait_queue; // Wait queue
  ID semid;                  // Semaphore ID
  void *exinf;               // Extended information
  ATR sematr;                // Semaphore attributes
  INT semcnt;                // Current semaphore count
  INT maxsem;                // Maximum semaphore count
  UD generation; // A released lock waiter may outlive the object ID.
#if TKM_USE_DSNAME
  UB dsname[8]; // The DS object name; valid only with TA_DSNAME in sematr.
#endif
} SEMCB;

extern void tkmc_init_semcb(void);

// Enter with interrupts disabled. Restores the state saved by the caller.
extern void tkmc_wait_lock(FastLock *lock, UINT intsts);

// Gives the units of the semaphore to the tasks that wait for them, from the
// head of the queue, as far as the units go: under TA_FIRST the first request
// the units do not cover stops it, under TA_CNT such a request is skipped.
// Interrupts must be disabled. The caller schedules.
extern void tkmc_sem_serve_waiters(SEMCB *semcb);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_0195ECC8_7D68_710E_9F8F_8F0218E85157 */
