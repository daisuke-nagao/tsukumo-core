/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A2730F_2333_71E2_A1A2_38E0641348BC
#define UUID_01A2730F_2333_71E2_A1A2_38E0641348BC

#include <tk/tkernel.h>

#include "list.h"

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

struct TCB;
typedef struct MTXCB {
  tkmc_list_head free_link;
  ID mtxid;
  void *exinf;
  ATR mtxatr;
  PRI ceilpri; // Read only under TA_CEILING
  // The task that holds the mutex, or NULL. A held mutex is on the held_mtx
  // list of its holder, through held_link. Unlocking hands the mutex to the
  // first waiter, so a mutex without a holder has no waiter.
  struct TCB *holder;
  tkmc_list_head held_link;
  // The tasks waiting to lock it, in the order they began, or under every
  // protocol but TA_TFIFO by priority and then in the order they began.
  tkmc_list_head wait_queue;
#if TKM_USE_DSNAME
  UB dsname[8]; // The DS object name; valid only with TA_DSNAME in mtxatr.
#endif
} MTXCB;

extern MTXCB tkmc_mtxcbs[CFN_MAX_MTXID];
extern tkmc_list_head tkmc_free_mtxcb;

extern void tkmc_init_mtxcb(void);

// The priority the task has under the strict rule of the specification: the
// highest of its base priority, the ceilings of the TA_CEILING mutexes it
// holds, and the priority of the first waiter of each TA_INHERIT mutex it
// holds. Interrupts must be disabled.
extern PRI tkmc_mtx_priority(struct TCB *tcb);

// The task waits for a TA_INHERIT mutex and its priority has changed (and its
// place in the wait queue with it): the holder follows, and so on along the
// holders that wait for mutexes. Does nothing for any other task. Interrupts
// must be disabled.
extern void tkmc_mtx_waiter_priority_changed(struct TCB *waiter);

// A task left the wait queue of the mutex without getting it (time limit,
// tk_rel_wai, tk_dis_wai): the holder of a TA_INHERIT mutex no longer has it to
// follow. Interrupts must be disabled.
extern void tkmc_mtx_wait_left(MTXCB *mtxcb);

// Whether the task may take bpri as its base priority: not above (in rank) the
// ceiling of a TA_CEILING mutex that it holds or waits for. Interrupts must be
// disabled.
extern BOOL tkmc_mtx_allows_base_priority(struct TCB *tcb, PRI bpri);

// Unlocks every mutex the task holds, each going to its first waiter (whose
// wait ends). Called when a task ends. Interrupts must be disabled. The caller
// schedules.
extern void tkmc_mtx_unlock_all(struct TCB *tcb);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A2730F_2333_71E2_A1A2_38E0641348BC */
