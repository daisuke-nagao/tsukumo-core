/*
 * SPDX-FileCopyrightText: 2025 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "task.h"
#include "context.h"
#include "dispatch.h"
#include "dsname.h"
#include "fpu.h"
#include "memset.h"
#include "message_buffer.h"
#include "mutex.h"
#include "object_id.h"
#include "panic.h"
#include "power.h"
#include "semaphore.h"
#include "variable_memory_pool.h"
#include <tk/dbgspt.h>

// The hook routines of td_hok_dsp(). A switch runs with interrupts disabled, so
// it sees the pair that a td_hok_dsp() call sets under DI whole or not at all.
static volatile FP s_hook_exec;
static volatile FP s_hook_stop;

/* Array of Task Control Blocks (TCBs) for managing tasks */
TCB tkmc_tcbs[CFN_MAX_TSKID];
ID tkmc_idle_id;

/* List of free TCBs available for allocation */
tkmc_list_head tkmc_free_tcb;

/* Array of ready queues, one for each priority level */
tkmc_list_head tkmc_ready_queue[CFN_MAX_PRI];

/* Pointer to the currently running task */
TCB *current = NULL;

/* Pointer to the next task to be scheduled */
TCB *next = NULL;

/*
 * Defaults of the calls that the task code makes into the semaphore, message
 * buffer, variable-size memory pool and mutex modules, and that the dispatcher
 * makes into the task exception module. The modules are linked only when the
 * application calls one of their APIs (see tkmc_init_flgcb() in start.c), and
 * these weak definitions let task.c refer to them without linking them: when a
 * module is linked, its strong definition replaces the default here.
 *
 * Without a module, no task waits for its objects and no task holds a mutex,
 * so the calls that follow a wait or a release have nothing to do, and the
 * mutex calls that tk_chg_pri() makes answer for a task with no mutex. Without
 * the task exception module, no task has a handler to start, so a task
 * resumes from its own frame.
 *
 * Do not make these definitions strong, or move them out of this file: a
 * default in another object file is itself taken out of the library, in an
 * order that decides which definition the linker keeps.
 */
__attribute__((weak)) void tkmc_sem_serve_waiters(SEMCB *semcb) { (void)semcb; }

__attribute__((weak)) BOOL tkmc_mbf_send_waiting_messages(MBFCB *mbfcb) {
  (void)mbfcb;
  return FALSE;
}

__attribute__((weak)) BOOL tkmc_mpl_serve_waiters(MPLCB *mplcb) {
  (void)mplcb;
  return FALSE;
}

__attribute__((weak)) PRI tkmc_mtx_priority(TCB *tcb) { return tcb->bpri; }

__attribute__((weak)) void tkmc_mtx_waiter_priority_changed(TCB *waiter) {
  (void)waiter;
}

__attribute__((weak)) void tkmc_mtx_wait_left(MTXCB *mtxcb) { (void)mtxcb; }

__attribute__((weak)) BOOL tkmc_mtx_allows_base_priority(TCB *tcb, PRI bpri) {
  (void)tcb;
  (void)bpri;
  return TRUE;
}

__attribute__((weak)) void tkmc_mtx_unlock_all(TCB *tcb) { (void)tcb; }

__attribute__((weak)) void tkmc_detach_device_calls(ID tskid) { (void)tskid; }

__attribute__((weak)) void tkmc_release_device_lock(ID tskid) { (void)tskid; }

__attribute__((weak)) void tkmc_abort_device_requests(TCB *tcb,
                                                      UINT restore_interrupts) {
  (void)tcb;
  (void)restore_interrupts;
}

__attribute__((weak)) void *tkmc_resume_frame(TCB *tcb, void *sp) {
  (void)tcb;
  return sp;
}

// Clears everything but tskid, which a TCB keeps for its whole life.
static void reset_tcb(TCB *tcb) {
  tcb->tskpri = 0;
  tcb->bpri = 0;
  tcb->itskpri = 0;
  tcb->tskstat = 0;
  tcb->tskwait = 0;
  tcb->wid = 0;
  tcb->sp = NULL;
  tcb->initial_sp = NULL;
  tcb->stack_end = NULL;
  tcb->stksz = 0;
  tcb->task = NULL;
  tcb->exinf = NULL;
  tcb->delay_ticks = 0;
  tcb->wupcause = E_OK;
  tcb->wupcnt = 0;
  tcb->suscnt = 0;
  tcb->waitmask = 0;
  tcb->tskevent = 0;
  tcb->tskatr = 0;
  tcb->texhdr = NULL;
  tcb->texmask = 0;
  tcb->pendtex = 0;
  tcb->texrun = -1;
  tcb->qtskcnt = 0;
  tcb->svc_hook_depth = 0;
  tcb->devlock_waiting = FALSE;
  tkmc_memset(&tcb->winfo, 0, sizeof(tcb->winfo));

  tkmc_init_list_head(&tcb->head);
  tkmc_init_list_head(&tcb->winfo.wait_queue);
  tkmc_init_list_head(&tcb->held_mtx);
}

static void release_task_resources(TCB *tcb) {
  tkmc_release_device_lock(tcb->tskid);
  tkmc_mtx_unlock_all(tcb);
  // Not only for a task in a driver function: a task that is between two of
  // them can own a descriptor that tk_opn_dev() or tk_cls_dev() has not
  // finished.
  tkmc_detach_device_calls(tcb->tskid);
}

// What a task gives up when it becomes dormant: the handler of its task
// exceptions, the codes it enabled, the codes raised for the handler, and the
// handler that had started and not ended, and the tk_evt_ssy() calls that had
// not returned.
static void clear_task_exception(TCB *tcb) {
  tcb->texhdr = NULL;
  tcb->texmask = 0;
  tcb->pendtex = 0;
  tcb->texrun = -1;
  tcb->qtskcnt = 0;
}

// Checks the task ID of tk_sta_tsk(), tk_wup_tsk(), tk_rel_wai(), tk_del_tsk(),
// tk_ter_tsk(), tk_sus_tsk(), tk_rsm_tsk() and tk_frsm_tsk(), none of which
// accepts TSK_SELF. From a task, with interrupts on or off, 0 names the calling
// task, which none of them may act on: E_OBJ, as CHECK_TSKID of the reference
// implementation returns. An ISR and the code before the first task have no
// task of their own, so there 0 is out of range: E_ID.
static ER check_tskid(ID tskid) {
  if (tskid == TSK_SELF && current != NULL && !tkmc_in_isr()) {
    return E_OBJ;
  }
  return tkmc_id_in_range(tskid, CFN_MAX_TSKID) ? E_OK : E_ID;
}

ER tkmc_check_tskid_or_self(ID tskid) {
  if (tskid == TSK_SELF) {
    return current != NULL && !tkmc_in_isr() ? E_OK : E_ID;
  }
  return tkmc_id_in_range(tskid, CFN_MAX_TSKID) ? E_OK : E_ID;
}

#if TKM_USE_DSNAME
ER tkmc_tsk_dsname(ID tskid, UB **name) {
  TCB *const tcb = &tkmc_tcbs[tskid - 1];
  return tkmc_find_dsname(tcb->tskstat != TTS_NOEXS, tcb->tskatr, tcb->dsname,
                          name);
}
#endif

// The RISC-V ABI keeps sp 16 byte aligned. tk_cre_tsk() refuses a stack whose
// end is not, and does not round the end down instead: the stack the caller
// gets would be smaller than the size it asked for, with no word of it.
#define STACK_ALIGN 16

// <stdint.h> is out of reach (-nostdinc), and UINT is 32 bits on the PC tests
// too, where the overflow of a stack end has to be checked at the width of the
// pointers.
typedef __UINTPTR_TYPE__ tkmc_uintptr_t;
#define TKMC_UINTPTR_MAX (~(tkmc_uintptr_t)0)

/*
 * Initialize the Task Control Block (TCB) system.
 * - Sets up the free TCB list and ready queues.
 * - Prepares each TCB with default values and adds them to the free list.
 */
void tkmc_init_tcb(void) {
  s_hook_exec = NULL;
  s_hook_stop = NULL;
  tkmc_idle_id = 0;
  tkmc_svc_hook_init();

  /* Initialize the free TCB list */
  tkmc_init_list_head(&tkmc_free_tcb);

  /* Initialize each TCB and add it to the free list */
  for (int i = 0; i < sizeof(tkmc_tcbs) / sizeof(tkmc_tcbs[0]); ++i) {
    TCB *tcb = &tkmc_tcbs[i];

    reset_tcb(tcb);
    tcb->tskid = i + 1; // Assign a unique task ID

    /* Add the TCB to the free list */
    tkmc_list_add_tail(&tcb->head, &tkmc_free_tcb);
  }

  /* Initialize the ready queues for each priority level */
  for (int i = 0; i < sizeof(tkmc_ready_queue) / sizeof(tkmc_ready_queue[0]);
       ++i) {
    tkmc_init_list_head(&tkmc_ready_queue[i]);
  }
}

/*
 * Create a new task.
 * - Allocates a TCB from the free list.
 * - Configures the TCB with the provided task attributes.
 * - Checks the stack the caller gives, and reserves the room for the initial
 *   context in it (the context itself is built by tk_sta_tsk).
 *
 * Parameters:
 * - pk_ctsk: Pointer to the task creation structure containing task attributes.
 *
 * Returns:
 * - Task ID of the newly created task, or an error code if creation fails:
 *   E_PAR for a NULL packet, entry or buffer, a priority outside
 *   1..CFN_MAX_PRI, a stack of at most the 128 byte saved frame (and the 144
 *   byte FpuContext with TA_FPU), a stack that runs past the end of the address
 *   space, or one that does not end on a 16 byte boundary; E_RSATR for an
 *   attribute the kernel does not know (TA_SSTKSZ included, and TA_FPU without
 *   TKERNEL_SUPPORT_FPU); E_NOSPT for TA_USERSTACK or a missing TA_USERBUF.
 *   Both attribute errors are checked before the parameters, E_RSATR first;
 *   E_LIMIT when no TCB is free. A refused call changes nothing.
 *
 * The size check only tells that the frame fits. How deep the task can go
 * below it is up to the caller, who must also leave room for the kernel: an
 * interrupt saves a frame of sizeof(StashedRegisters) bytes on the stack of
 * the task it interrupts and runs its handler on the interrupt stack, so every
 * stack needs that frame below the task's deepest point and nothing more. A
 * task with a task exception handler also needs the room that
 * tkmc_resume_frame() takes below that frame to start the handler (see
 * kernel/task_exception.c).
 */
ID tk_cre_tsk(CONST T_CTSK *pk_ctsk) {
  if (pk_ctsk == NULL) {
    return E_PAR;
  }
  // Each field is read once, so a packet that changes during the call cannot
  // get a value past the checks. The attribute checks precede parameter checks.
  const ATR tskatr = pk_ctsk->tskatr;
  const FP task = pk_ctsk->task;
  void *const bufptr = pk_ctsk->bufptr;
  const PRI itskpri = pk_ctsk->itskpri;
  const SZ stksz = pk_ctsk->stksz;
  void *const exinf = pk_ctsk->exinf;
  // Recognize TA_USERSTACK so it reaches the E_NOSPT check below.
  // TA_SSTKSZ is reserved here and therefore returns E_RSATR.
  static const ATR VALID_TSKATR = TA_ASM | TA_HLNG | TA_USERSTACK | TA_USERBUF |
                                  TA_RNG0 | TA_RNG1 | TA_RNG2 | TA_RNG3 |
                                  TKMC_DSNAME_ATR | TKMC_FPU_ATR;

  /* Validate task attributes */
  if ((tskatr & ~VALID_TSKATR) != 0) {
    return E_RSATR; // Invalid attribute
  }

  // Neither a separate user stack nor automatic stack allocation is supported.
  if ((tskatr & TA_USERSTACK) != 0 || (tskatr & TA_USERBUF) == 0) {
    return E_NOSPT;
  }

  if (task == NULL || bufptr == NULL) {
    return E_PAR;
  }
  if (itskpri < 1 || itskpri > CFN_MAX_PRI) {
    return E_PAR; // tkmc_ready_queue[itskpri - 1] would be out of range
  }
  const SZ reserved = (SZ)sizeof(StashedRegisters) + tkmc_fpu_reserve(tskatr);
  if (stksz <= reserved) {
    // The frame must fit with room left. This also rules out a negative size.
    return E_PAR;
  }
  const tkmc_uintptr_t stack_begin = (tkmc_uintptr_t)bufptr;
  const tkmc_uintptr_t stack_size = (tkmc_uintptr_t)stksz;
  if (stack_size > TKMC_UINTPTR_MAX - stack_begin) {
    return E_PAR; // The end would wrap around the address space
  }
  if ((stack_begin + stack_size) % STACK_ALIGN != 0) {
    return E_PAR;
  }
  /* Calculate stack boundaries */
  UB *stack_end = (UB *)(stack_begin + stack_size);
  UB *const buffer_end = stack_end;

  ID new_id = E_LIMIT; // Stays so when no TCB is free
  UINT intsts = 0;

  /* Disable interrupts to ensure atomic access to the free list */
  DI(intsts);
  if (!tkmc_list_empty(&tkmc_free_tcb)) {
    /* Allocate a TCB from the free list */
    TCB *new_tcb = tkmc_list_first_entry(&tkmc_free_tcb, TCB, head);
    tkmc_list_del(&new_tcb->head);
    reset_tcb(new_tcb); // Also makes the unlinked head a valid empty list

    new_id = new_tcb->tskid;

    /* Initialize the TCB for the new task */
    stack_end -= reserved; // Reserve the initial context

    new_tcb->tskstat = TTS_DMT;      // Set initial task state
    new_tcb->tskatr = tskatr;        // Kept for tk_def_tex()
    new_tcb->sp = stack_end;         // Set stack pointer
    new_tcb->initial_sp = stack_end; // Store initial stack pointer
    new_tcb->stack_end = buffer_end;
    new_tcb->stksz = stksz;
    new_tcb->task = task;      // Assign task function
    new_tcb->tskpri = itskpri; // Assign task priority
    new_tcb->bpri = itskpri;
    new_tcb->itskpri = itskpri;
    new_tcb->exinf = exinf; // Store user-defined extended information
    TKMC_KEEP_DSNAME(new_tcb, tskatr, pk_ctsk);
  }

  /* Re-enable interrupts */
  EI(intsts);
  return new_id;
}

/*
 * Retrieve the highest-priority task from the ready queues.
 * - Searches the ready queues in order of priority.
 * - Returns the first task found in a non-empty queue.
 *
 * Returns:
 * - Pointer to the highest-priority TCB, or NULL if no tasks are ready.
 */
TCB *tkmc_get_highest_priority_task(void) {
  for (int i = 0; i < sizeof(tkmc_ready_queue) / sizeof(tkmc_ready_queue[0]);
       ++i) {
    if (!tkmc_list_empty(&tkmc_ready_queue[i])) {
      return tkmc_list_first_entry(&tkmc_ready_queue[i], TCB, head);
    }
  }
  return NULL; // No tasks are ready
}

// See task.h. Not inline: no cost suite measures a wait entry, so one copy of
// the walk beats a copy at each caller.
void tkmc_insert_waiter(tkmc_list_head *queue, TCB *tcb, BOOL by_priority) {
  tkmc_list_head *before = queue;
  if (by_priority) {
    TCB *pos;
    tkmc_list_for_each_entry(pos, queue, winfo.wait_queue) {
      if (tcb->tskpri < pos->tskpri) {
        before = &pos->winfo.wait_queue;
        break;
      }
    }
  }
  tkmc_list_add_tail(&tcb->winfo.wait_queue, before);
  tcb->winfo.queue = queue;
  tcb->winfo.by_priority = by_priority;
}

// See task.h.
void tkmc_change_priority(TCB *tcb, PRI tskpri, BOOL to_the_end) {
  tcb->tskpri = tskpri;
  if (tcb->tskstat == TTS_RDY || tcb->tskstat == TTS_RUN) {
    tkmc_list_del(&tcb->head);
    if (to_the_end || tcb->tskstat != TTS_RUN) {
      tkmc_list_add_tail(&tcb->head, &tkmc_ready_queue[tskpri - 1]);
    } else {
      tkmc_list_add(&tcb->head, &tkmc_ready_queue[tskpri - 1]);
    }
    return;
  }
  if (!tkmc_is_waiting(tcb) || tkmc_list_empty(&tcb->winfo.wait_queue) ||
      !tcb->winfo.by_priority) {
    return; // A dormant task, or a wait that has no order of priority.
  }

  tkmc_list_del(&tcb->winfo.wait_queue);
  tkmc_insert_waiter(tcb->winfo.queue, tcb, TRUE);
  // The task may now be the first of its queue. The first waiter is the one
  // that holds the others back, so a wait queue that holds waiters back may
  // have a waiter that can go on.
  if (tcb->tskwait == TTW_SEM) {
    SEMCB *semcb = tcb->winfo.semaphore.semcb;
    if ((semcb->sematr & TA_CNT) == 0) {
      tkmc_sem_serve_waiters(semcb);
    }
  } else if (tcb->tskwait == TTW_SMBF) {
    (void)tkmc_mbf_send_waiting_messages(tcb->winfo.message_buffer.mbfcb);
  } else if (tcb->tskwait == TTW_MPL) {
    (void)tkmc_mpl_serve_waiters(tcb->winfo.variable_memory_pool.mplcb);
  }
}

// Whether a task that leaves a wait with cause goes without what it waited for,
// while the object stays: its time limit ran out, or tk_rel_wai() or
// tk_dis_wai() ended the wait. Not E_OK, which is a task that got it, and not
// E_DLT, which is an object that goes with every waiter.
static BOOL leaves_unserved(ER cause) {
  return cause == E_TMOUT || cause == E_RLWAI || cause == E_DISWAI;
}

/*
 * End the wait of a task and make it ready, or suspended if it was waiting and
 * suspended (see task.h).
 *
 * Every way a wait ends goes through here: the time limit, a signal or a set,
 * a delete, tk_rel_wai(), tk_dis_wai(), tk_wup_tsk(). The task must leave every
 * queue the wait put it on at the moment the wait ends. If it stayed on the
 * wait queue of an object, a signal that comes before the task runs again would
 * find it there and make it ready a second time.
 *
 * Whether the task is on the timer queue is told by its head being on a queue,
 * not by delay_ticks: a wait for ever has no timer entry.
 */
void tkmc_complete_wait(TCB *tcb, ER cause) {
  const UINT tskwait = tcb->tskwait;
  const BOOL unserved = leaves_unserved(cause);
  // The message buffer of which the task is the first sender, if it leaves
  // without its message sent, looked at before it leaves the queue (see
  // below).
  MBFCB *first_of = NULL;
  if (tskwait == TTW_SMBF && unserved) {
    MBFCB *mbfcb = tcb->winfo.message_buffer.mbfcb;
    if (mbfcb->send_queue.next == &tcb->winfo.wait_queue) {
      first_of = mbfcb;
    }
  }
  // The same for the variable-size memory pool of which the task is the first
  // waiter.
  MPLCB *first_of_pool = NULL;
  if (tskwait == TTW_MPL && unserved) {
    MPLCB *mplcb = tcb->winfo.variable_memory_pool.mplcb;
    if (mplcb->wait_queue.next == &tcb->winfo.wait_queue) {
      first_of_pool = mplcb;
    }
  }
  if (!tkmc_list_empty(&tcb->head)) {
    tkmc_list_del(&tcb->head);
  }
  if (!tkmc_list_empty(&tcb->winfo.wait_queue)) {
    tkmc_list_del(&tcb->winfo.wait_queue);
    tkmc_init_list_head(&tcb->winfo.wait_queue);
  }

  tcb->delay_ticks = 0;
  tcb->tskwait = 0;
  tcb->wupcause = cause;
  if (tcb->tskstat == TTS_WAS) {
    // A task that is suspended is on no queue, with a ring of its own for
    // tk_ter_tsk() to leave (see tk_sus_tsk()).
    tcb->tskstat = TTS_SUS;
    tkmc_init_list_head(&tcb->head);
  } else {
    tcb->tskstat = TTS_RDY;
    tkmc_list_add_tail(&tcb->head, &tkmc_ready_queue[tcb->tskpri - 1]);
  }

  // The count that Lock() or MLock*() added for the waiter goes with the wait,
  // here, where the wait ends: the task may never run again to take it back
  // (tk_ter_tsk()), and a lock that counts it stays on the slow path for ever.
  // A Lock() waiter that got the lock keeps its count as that of the holder; a
  // released one adds it again if it retries.
  if (tskwait == TTW_SEM && cause != E_OK &&
      tcb->winfo.semaphore.fastlock != NULL) {
    --tcb->winfo.semaphore.fastlock->cnt;
  }
  if (tskwait == TTW_FLG && tcb->winfo.event_flag.fastmlock != NULL) {
    --tcb->winfo.event_flag.fastmlock->wai;
  }

  // A semaphore waiter that leaves without its units may have held back the
  // waiters behind it (TA_FIRST); they get the units now. Not after E_OK: the
  // task took its units, and the signal that served it serves the rest. Not
  // after E_DLT: the semaphore is being deleted with every waiter. Not under
  // TA_CNT either: no request there is one the units cover (tk_wai_sem() takes
  // them at once, tk_sig_sem() serves every request they cover), so a waiter
  // that leaves frees nobody, and the walk would only cost time in the timer
  // interrupt, as long as the wait queue.
  if (tskwait == TTW_SEM && unserved) {
    SEMCB *semcb = tcb->winfo.semaphore.semcb;
    if ((semcb->sematr & TA_CNT) == 0) {
      tkmc_sem_serve_waiters(semcb);
    }
  }

  // The first sender of a message buffer that leaves without its message
  // sent held back the senders behind it: no message goes ahead of another.
  // They go on now, while they fit. Not after E_OK: the call that sent the
  // message sends the rest. Not after E_DLT: the buffer is being deleted with
  // every sender. Not for a sender behind the first: the first stays, and its
  // message still does not fit, or it would have been sent. Calling the send
  // for it as well would change nothing, but would cost each of the time-outs
  // that one timer interrupt ends (see
  // docs/developer/notes/timer-delay-budget.md).
  if (first_of != NULL) {
    (void)tkmc_mbf_send_waiting_messages(first_of);
  }

  // The first waiter of a variable-size memory pool that leaves without a
  // block held back the waiters behind it: the first waiter has the first claim
  // on memory. The next one has its turn now. Not after E_OK: the call that
  // served the task serves the rest. Not after E_DLT: the pool is being deleted
  // with every waiter, and none may get a block. Not for a waiter behind the
  // first: the first stays, and its request still does not fit, so the call
  // would only cost time in the timer interrupt (see
  // docs/developer/notes/timer-delay-budget.md).
  if (first_of_pool != NULL) {
    (void)tkmc_mpl_serve_waiters(first_of_pool);
  }

  // A mutex waiter that leaves without the mutex no longer lifts the holder.
  // Not after E_OK: the waiter is the new holder. Not after E_DLT: the mutex
  // is being deleted, and tk_del_mtx() looks after the holder.
  if (tskwait == TTW_MTX && unserved) {
    tkmc_mtx_wait_left(tcb->winfo.mutex.mtxcb);
  }
}

/*
 * Start a task.
 * - Moves the task from the TTS_DMT state to the TTS_RDY state.
 * - Adds the task to the appropriate ready queue based on its priority.
 * - Resets the stack pointer to the initial value before execution.
 *
 * Parameters:
 * - tskid: Task ID of the task to start.
 * - stacd: Start code passed to the task.
 *
 * Returns:
 * - E_OK on success, or an error code if the task cannot be started.
 * - E_OBJ for TSK_SELF (0) from a task, and E_ID for it from an ISR or before
 *   the first task (see check_tskid()).
 */
ER tk_sta_tsk(ID tskid, INT stacd) {
  const ER idcheck = check_tskid(tskid);
  if (idcheck != E_OK) {
    return idcheck;
  }
  TCB *tcb = tkmc_tcbs + tskid - 1;
  UINT intsts = 0;

  /* Disable interrupts to ensure atomic state changes */
  DI(intsts);
  if (tcb->tskstat == TTS_NOEXS) {
    EI(intsts);
    return E_NOEXS; // Task does not exist
  }
  if (tcb->tskstat != TTS_DMT) {
    EI(intsts);
    return E_OBJ; // Task is not in the TTS_DMT state
  }

  /* Reset stack pointer to initial value */
  tcb->sp = tcb->initial_sp;

  tcb->tskwait = 0;
  tcb->delay_ticks = 0;
  tcb->wupcnt = 0;
  tcb->tskevent = 0;
  tcb->wupcause = E_OK;
  tkmc_memset(&tcb->winfo, 0, sizeof(tcb->winfo));
  tkmc_init_list_head(&tcb->winfo.wait_queue);

  /* The previous run used this frame as ordinary stack space. */
  PRI tskpri = tcb->tskpri;
  StashedRegisters *regs = (StashedRegisters *)tcb->sp;
  for (UINT i = 0; i < sizeof(regs->array) / sizeof(regs->array[0]); ++i) {
    regs->array[i] = 0xdeadbeef;
  }
  // Returning tasks enter the public wrapper at the saved return address.
  regs->registers.ra = (tkm_ureg)tkmc_svc_public_tk_ext_tsk;
  regs->registers.mepc = (tkm_ureg)tcb->task;
  // Converted from INT at once, which extends the sign on RV64: its ABI wants
  // an int argument so.
  regs->registers.a0 = (tkm_ureg)stacd;
  regs->registers.a1 = (tkm_ureg)tcb->exinf;
  tkmc_fpu_init_context(tcb);
  tcb->tskstat = TTS_RDY;
  tkmc_init_list_head(&tcb->head);
  tkmc_list_add_tail(&tcb->head, &tkmc_ready_queue[tskpri - 1]);

  tkmc_dispatch_if_needed();
  EI(intsts);
  return E_OK;
}

/**
 * @brief Delete a dormant task.
 *
 * The TCB goes back to the free list, so tk_cre_tsk() can hand it, and the ID,
 * out again. The stack buffer belongs to the caller throughout.
 *
 * The specification's context table marks the task-independent portion ×. An
 * ISR gets E_CTX after the ID check, as for tk_chg_pri().
 *
 * @param tskid The task. TSK_SELF is not accepted (see check_tskid()).
 * @return E_OK; E_ID for an ID out of range, and for TSK_SELF from an ISR or
 *         before the first task; E_OBJ for TSK_SELF from a task, and for a task
 *         that is not dormant; E_CTX in an ISR; E_NOEXS. The checks run in
 *         this order. A refusal changes nothing.
 */
ER tk_del_tsk(ID tskid) {
  const ER idcheck = check_tskid(tskid);
  if (idcheck != E_OK) {
    return idcheck;
  }
  if (tkmc_in_isr()) {
    return E_CTX;
  }
  TCB *tcb = &tkmc_tcbs[tskid - 1];

  ER ercd = E_OK;
  UINT intsts = 0;
  DI(intsts);
  if (tcb->tskstat == TTS_NOEXS) {
    ercd = E_NOEXS;
  } else if (tcb->tskstat != TTS_DMT) {
    ercd = E_OBJ;
  } else {
    tcb->tskstat = TTS_NOEXS;
    tkmc_list_add_tail(&tcb->head, &tkmc_free_tcb);
  }
  EI(intsts);
  return ercd;
}

UINT tkmc_lowpow_disables;

BOOL tkmc_idle_can_halt(void) {
  // tk_chg_pri may move idle off CFN_MAX_PRI, so use its current priority.
  // The queue contains idle; matching ends mean it contains no peer.
  const tkmc_list_head *queue = &tkmc_ready_queue[current->tskpri - 1];
  return tkmc_lowpow_disables == 0 &&
         tkmc_get_highest_priority_task() == current &&
         queue->next == queue->prev;
}

/*
 * Yield the CPU to allow other tasks to run.
 * - Moves the current task to the end of its ready queue.
 * - Triggers a context switch if another task is selected.
 */
void tkmc_yield(void) {
  UINT intsts = 0;

  /* Disable interrupts to ensure atomic operations */
  DI(intsts);
  // Read after the DI: the idle task calls this with interrupts on, and a
  // task that runs before the DI may change its priority with tk_chg_pri().
  TCB *tmp = current;
  tkmc_list_del(&tmp->head);
  tkmc_list_add_tail(&tmp->head, &tkmc_ready_queue[tmp->tskpri - 1]);

  tkmc_dispatch_if_needed();
  EI(intsts);
}

void tkmc_force_dispatch(void) {
  const TCB *from = current;
  next->tskstat = TTS_RUN;
  current = next;
  if (from != NULL && from != next) {
    tkmc_run_dispatch_hooks(from, next);
  }
  tkmc_fpu_switch(NULL, next);
  void *sp = tkmc_resume_frame(current, current->sp);
  __launch_task(&sp);
}

/*
 * Terminate the current task.
 * - Moves the task to the TTS_DMT state, and clears the wait factors that
 *   tk_dis_wai() disabled for it.
 * - Switches to the next ready task with interrupts still disabled, and throws
 *   the context of the ending task away.
 * - Requires a current task, interrupts and dispatch enabled, and execution
 *   outside an ISR. An invalid call stops with a context failure before
 *   changing task state.
 *
 * Not done: a switch request (dispatch()) and EI(), as a task that blocks
 * makes. An interrupt that is pending then runs first, with the ended task
 * still current: its handler can start the task again, and the switch that
 * follows would save the old context over the new start.
 */
void tk_ext_tsk(void) {
  UINT intsts = 0;

  /* Disable interrupts to ensure atomic operations */
  DI(intsts);

  if (!tkmc_can_block(intsts)) {
    tkmc_fatal_context(TKMC_CONTEXT_EXT_TSK);
  }
  TCB *tmp = current;

  // The mutexes it holds go to the tasks waiting for them, which may outrank
  // the next task chosen below.
  release_task_resources(tmp);

  /* Remove the current task from the ready queue */
  tkmc_list_del(&tmp->head);

  /* Set the task state to "dormant" */
  tmp->tskstat = TTS_DMT;
  tmp->tskwait = 0;
  // A priority that tk_chg_pri() set lasts until the task ends, and so do the
  // wait factors that tk_dis_wai() disabled.
  tmp->tskpri = tmp->bpri = tmp->itskpri;
  tmp->waitmask = 0;
  clear_task_exception(tmp);
  tmp->svc_hook_depth = 0;

  next = tkmc_get_highest_priority_task();
  tkmc_force_dispatch();
}

/*
 * Terminate and delete the current task.
 * - Moves the task to the TTS_NOEXS state.
 * - Returns the task to the free list for reuse.
 * - Switches to the next ready task as tk_ext_tsk() does, for the same reason:
 *   a handler could otherwise create a task in the freed TCB before the switch.
 * - Requires the same context as tk_ext_tsk(). An invalid call stops before
 *   changing task state or returning the TCB to the free list.
 */
void tk_exd_tsk(void) {
  UINT intsts = 0;

  /* Disable interrupts to ensure atomic operations */
  DI(intsts);

  if (!tkmc_can_block(intsts)) {
    tkmc_fatal_context(TKMC_CONTEXT_EXD_TSK);
  }
  TCB *tmp = current;

  release_task_resources(tmp);

  /* Remove the current task from the ready queue */
  tkmc_list_del(&tmp->head);

  /* Set the task state to "non-existent" */
  tmp->tskstat = TTS_NOEXS;

  /* Return the task to the free list */
  tkmc_list_add_tail(&tmp->head, &tkmc_free_tcb);

  next = tkmc_get_highest_priority_task();
  tkmc_force_dispatch();
}

/**
 * @brief Terminate a task other than the caller.
 *
 * The task becomes dormant at the priority of tk_cre_tsk(), whatever state it
 * was in, and the wait factors that tk_dis_wai() disabled for it are cleared
 * (tk_ext_tsk() does the same). A waiting task leaves what it waits for and its
 * time limit, as for tk_rel_wai(), and then goes no further. A suspended task
 * loses its forced-wait requests. What the task took (units of a semaphore,
 * memory) stays taken. A task in Lock() or MLock*() that holds no lock is not
 * counted by the lock any more (see tkmc_complete_wait()).
 *
 * The specification's context table marks the task-independent portion ×, and
 * an ISR gets E_CTX after the ID check. The interrupted task could be the
 * target: the switch at the end of the handler would save the context of a
 * dormant task over a restart that came before it, the race that tk_ext_tsk()
 * avoids by switching at once.
 *
 * @param tskid The task. TSK_SELF is not accepted (see check_tskid()).
 * @return E_OK; E_ID for an ID out of range, and for TSK_SELF from an ISR or
 *         before the first task; E_OBJ for TSK_SELF from a task, for the
 *         calling task, idle or a dormant task; E_CTX in an ISR; E_NOEXS. The
 *         checks run in this order. A refusal changes nothing.
 */
ER tk_ter_tsk(ID tskid) {
  const ER idcheck = check_tskid(tskid);
  if (idcheck != E_OK) {
    return idcheck;
  }
  if (tkmc_in_isr()) {
    return E_CTX;
  }
  TCB *tcb = &tkmc_tcbs[tskid - 1];

  ER ercd = E_OK;
  UINT intsts = 0;
  DI(intsts);
  if (tcb->tskstat == TTS_NOEXS) {
    ercd = E_NOEXS;
  } else if (tcb->tskstat == TTS_DMT || tcb == current ||
             tskid == tkmc_idle_id) {
    ercd = E_OBJ;
  } else {
    if (tkmc_is_waiting(tcb)) {
      // With E_RLWAI, the cause tk_rel_wai() gives, so that a waiter that held
      // others back (a semaphore request, a message of a message buffer, a
      // request for a block of a variable-size memory pool) lets them go on.
      // The task is ready for a moment, or suspended if it was waiting and
      // suspended, and is taken off its ring below.
      tkmc_complete_wait(tcb, E_RLWAI);
    }
    tkmc_list_del(&tcb->head);
    // The mutexes it holds go to the tasks waiting for them, which may outrank
    // the caller.
    release_task_resources(tcb);
    tcb->tskstat = TTS_DMT;
    tcb->tskpri = tcb->bpri = tcb->itskpri;
    tcb->waitmask = 0;
    tcb->suscnt = 0;
    clear_task_exception(tcb);
    tcb->svc_hook_depth = 0;
    // The task may have been the one chosen for a switch that is pending.
    tkmc_dispatch_if_needed();
  }
  EI(intsts);
  return ercd;
}

/*
 * Release a waiting task.
 * - Moves the specified task from the TTS_WAI state to the TTS_RDY state, or
 *   from TTS_WAS to TTS_SUS: a task that is also suspended is not ready.
 * - Removes the task from the waiting queue and adds it to the appropriate
 *   ready queue (not for a task that stays suspended).
 * - Triggers a context switch if a higher-priority task is ready.
 * - Leaves the task's queued wakeup requests for its next tk_slp_tsk().
 * - Releasing the first sender of a message buffer sends the messages behind
 *   it that fit, with interrupts disabled (see tkmc_complete_wait()).
 * - Releasing the first waiter of a variable-size memory pool gives the
 *   waiters behind it the blocks that the free memory holds, in the same way.
 *
 * Parameters:
 * - tskid: Task ID of the task to be released.
 *
 * Returns:
 * - E_OK on success.
 * - E_ID if the task ID is invalid, or is TSK_SELF (0) from an ISR or before
 *   the first task.
 * - E_NOEXS if the task does not exist.
 * - E_OBJ for TSK_SELF from a task, and if the task does not wait (TTS_WAI or
 *   TTS_WAS), or is the running task and the caller is not an ISR. An ISR may
 *   release the task it interrupted: that task can already be waiting, if the
 *   ISR came after its wait call asked for the switch and before the switch was
 *   taken (see tk_wup_tsk()).
 */
ER tk_rel_wai(ID tskid) {
  const ER idcheck = check_tskid(tskid);
  if (idcheck != E_OK) {
    return idcheck;
  }
  TCB *tcb = &tkmc_tcbs[tskid - 1];

  ER ercd = E_OK;
  UINT intsts = 0;

  // Disable interrupts to prevent race conditions
  DI(intsts);

  // Validate the state of the task before proceeding
  if (tcb->tskstat == TTS_NOEXS) {
    ercd = E_NOEXS; // Task does not exist
  } else if (tcb == current && !tkmc_in_isr()) {
    ercd = E_OBJ; // A task cannot release itself
  } else if (!tkmc_is_waiting(tcb)) {
    ercd = E_OBJ; // Task is not in a waiting state
  }

  if (ercd == E_OK) {
    tkmc_complete_wait(tcb, E_RLWAI);

    tkmc_dispatch_if_needed();
  }

  // Re-enable interrupts after making changes
  EI(intsts);

  return ercd;
}

/*
 * Wake up another task.
 * - Ends the wait of a task that sleeps in tk_slp_tsk without queuing a
 *   request: the task is ready, or suspended if it was waiting and suspended.
 * - Otherwise queues one request for a ready, running, suspended or waiting
 *   task, up to TK_WAKEUP_MAXCNT. Other kinds of wait are not released.
 * - Queued requests are cleared when the task is created or started, and by
 *   tk_can_wup(), and used up one at a time by tk_slp_tsk().
 *
 * Parameters:
 * - tskid: ID of the task to wake up. TSK_SELF (0) is not accepted (see
 *   check_tskid() and docs/kernel/api-support-status.md).
 *
 * Returns:
 * - E_OK on success.
 * - E_ID if the task ID is out of range, 0 included from an ISR or before the
 *   first task.
 * - E_NOEXS if the task does not exist.
 * - E_OBJ for TSK_SELF from a task, and if the task is dormant, or is the
 *   running task and the caller is not an ISR. Nothing changes. The caller is
 *   an ISR when the RV32 trap entries say so (tkmc_in_isr()), whatever MIE is:
 *   a task that called DI() is still a task and cannot queue a request for
 *   itself. An ISR has interrupted the running task, so it may queue a request
 *   for it, also a handler that has turned interrupts on (see
 *   docs/kernel/interrupts.md).
 * - E_QOVR if the queued count is already TK_WAKEUP_MAXCNT. Nothing changes.
 */
ER tk_wup_tsk(ID tskid) {
  const ER idcheck = check_tskid(tskid);
  if (idcheck != E_OK) {
    return idcheck;
  }

  // Get the TCB for the specified task ID
  TCB *tcb = &tkmc_tcbs[tskid - 1];

  ER ercd = E_OK;
  UINT intsts = 0;

  // Disable interrupts to ensure atomic operations
  DI(intsts);

  // Check the task state
  UINT tskstat = tcb->tskstat;
  if (tcb == current && !tkmc_in_isr()) {
    ercd = E_OBJ; // A task cannot wake itself, with interrupts on or off
  } else if (tskstat == TTS_NOEXS) {
    ercd = E_NOEXS; // Task does not exist
  } else if (tskstat == TTS_DMT) {
    ercd = E_OBJ; // A dormant task takes no request
  } else if (tkmc_is_waiting(tcb) && tcb->tskwait == TTW_SLP) {
    // If the task is waiting to sleep, end its wait (normal wake-up): it is
    // ready, or stays suspended if it was waiting and suspended
    tkmc_complete_wait(tcb, E_OK);

    tkmc_dispatch_if_needed();
  } else if (tcb->wupcnt < TK_WAKEUP_MAXCNT) {
    // Queue a wake-up for every other task: ready, running, suspended, or
    // waiting for something but sleep
    tcb->wupcnt += 1;
  } else {
    ercd = E_QOVR; // Wakeup count overflow
  }

  // Re-enable interrupts
  EI(intsts);

  return ercd;
}

/**
 * @brief Cancel the queued wake-up requests of a task.
 *
 * Returns how many requests tk_wup_tsk() has queued for the task, and sets the
 * count to 0: the next tk_slp_tsk() of the task waits, and tk_wup_tsk() has the
 * whole room for requests again. It changes nothing else, so the task keeps its
 * state and no task switch follows.
 *
 * The specification's context table marks the task-independent portion ×, and
 * an ISR gets E_CTX after the ID check, as for tk_chg_pri().
 *
 * @param tskid The task, or TSK_SELF from a task.
 * @return The number of requests that were queued; E_ID for an ID out of range,
 *         and for TSK_SELF from an ISR or before the first task; E_CTX in an
 *         ISR; E_NOEXS; E_OBJ for a dormant task. The checks run in this order.
 *         A refusal changes nothing.
 */
INT tk_can_wup(ID tskid) {
  const ER idcheck = tkmc_check_tskid_or_self(tskid);
  if (idcheck != E_OK) {
    return idcheck;
  }
  if (tkmc_in_isr()) {
    return E_CTX;
  }

  UINT intsts = 0;
  DI(intsts);
  TCB *tcb = tskid == TSK_SELF ? current : &tkmc_tcbs[tskid - 1];
  INT result;
  if (tcb->tskstat == TTS_NOEXS) {
    result = E_NOEXS;
  } else if (tcb->tskstat == TTS_DMT) {
    result = E_OBJ;
  } else {
    result = (INT)tcb->wupcnt;
    tcb->wupcnt = 0;
  }
  EI(intsts);
  return result;
}

/**
 * @brief Suspend a task other than the caller.
 *
 * The task enters the forced wait state (SUSPENDED): a ready or running task
 * leaves its ready queue, so no switch chooses it. A task that waits enters
 * WAITING-SUSPENDED (TTS_WAS): it keeps its wait, its queues and its time
 * limit, and when the wait ends it is suspended, not ready. Its priorities and
 * its queued wake-up requests do not change. Each call adds a request, up to
 * TK_SUSPEND_MAXCNT.
 *
 * Any context may call it. An ISR may suspend the task it interrupted, and the
 * switch at the end of the handler then goes to the next ready task. That task
 * may have called a wait call whose switch is not taken yet (see
 * tk_wup_tsk()): it is then waiting and suspended. Not while dispatch is
 * disabled: the running task cannot leave the running state then.
 *
 * @param tskid The task. TSK_SELF is not accepted (see check_tskid()).
 * @return E_OK; E_ID for an ID out of range, and for TSK_SELF from an ISR or
 *         before the first task; E_NOEXS; E_OBJ for TSK_SELF from a task, for
 *         the calling task, idle or a dormant task; E_CTX for the running task
 *         from an ISR while dispatch is disabled; E_QOVR when
 *         TK_SUSPEND_MAXCNT requests are queued. The checks run in this order.
 *         A refusal changes nothing.
 */
ER tk_sus_tsk(ID tskid) {
  const ER idcheck = check_tskid(tskid);
  if (idcheck != E_OK) {
    return idcheck;
  }
  TCB *tcb = &tkmc_tcbs[tskid - 1];

  ER ercd = E_OK;
  UINT intsts = 0;
  DI(intsts);
  if (tcb->tskstat == TTS_NOEXS) {
    ercd = E_NOEXS;
  } else if (tcb->tskstat == TTS_DMT || tskid == tkmc_idle_id ||
             (tcb == current && !tkmc_in_isr())) {
    ercd = E_OBJ;
  } else if (tcb == current && tkmc_dispatch_disabled) {
    // Only an ISR gets here: a task that names itself is refused above.
    ercd = E_CTX;
  } else if (tcb->suscnt >= TK_SUSPEND_MAXCNT) {
    ercd = E_QOVR;
  } else {
    if (tcb->tskstat == TTS_RDY || tcb->tskstat == TTS_RUN) {
      // A suspended task is on no queue. It keeps a ring of its own, which
      // tk_ter_tsk() leaves, as tkmc_list_del() poisons the node.
      tkmc_list_del(&tcb->head);
      tkmc_init_list_head(&tcb->head);
      tcb->tskstat = TTS_SUS;
      // The task may have been the one chosen for a switch that is pending, or
      // the one that an ISR has interrupted.
      tkmc_dispatch_if_needed();
    } else if (tcb->tskstat == TTS_WAI) {
      // The wait goes on, on the queues it is on: no switch is needed, as the
      // task is not ready. The end of the wait leaves the task suspended.
      tcb->tskstat = TTS_WAS;
    }
    tcb->suscnt += 1;
  }
  EI(intsts);
  return ercd;
}

// tk_rsm_tsk() and tk_frsm_tsk() differ only in how many requests they undo.
static ER resume_task(ID tskid, BOOL all_requests) {
  const ER idcheck = check_tskid(tskid);
  if (idcheck != E_OK) {
    return idcheck;
  }
  if (tkmc_in_isr()) {
    return E_CTX;
  }
  TCB *tcb = &tkmc_tcbs[tskid - 1];

  ER ercd = E_OK;
  UINT intsts = 0;
  DI(intsts);
  if (tcb->tskstat == TTS_NOEXS) {
    ercd = E_NOEXS;
  } else if (tcb == current || (tcb->tskstat & TTS_SUS) == 0) {
    // The calling task is refused even when an alarm handler has suspended it
    // while its interrupts were off, and it still runs. A dormant task is too.
    ercd = E_OBJ;
  } else {
    tcb->suscnt = all_requests ? 0 : tcb->suscnt - 1;
    if (tcb->suscnt == 0) {
      if (tcb->tskstat == TTS_WAS) {
        tcb->tskstat = TTS_WAI; // Still on its queues: the wait goes on.
      } else {
        tcb->tskstat = TTS_RDY;
        tkmc_list_add_tail(&tcb->head, &tkmc_ready_queue[tcb->tskpri - 1]);
        tkmc_dispatch_if_needed();
      }
    }
  }
  EI(intsts);
  return ercd;
}

/**
 * @brief Undo one forced-wait request of a task.
 *
 * The task stays suspended while requests remain. After the last one it is
 * ready again, at the end of the ready queue of its priority: it ranks behind
 * the ready tasks of that level, as the specification says of a resumed task.
 * Its priorities and its queued wake-up requests are what the suspension left,
 * and a resumed task that outranks the caller gets the processor. A task that
 * waits and is suspended waits again, as it did, if its wait has not ended: it
 * was never ready, so no switch follows.
 *
 * An ISR may not call it (the specification's context table). It still gets
 * the specification's E_ID for TSK_SELF, and the arguments are checked before
 * E_CTX, as for the other calls that an ISR may not make.
 *
 * @param tskid The task. TSK_SELF is not accepted (see check_tskid()).
 * @return E_OK; E_ID for an ID out of range, and for TSK_SELF from an ISR or
 *         before the first task; E_CTX in an ISR; E_NOEXS; E_OBJ for TSK_SELF
 *         from a task, for the calling task named by its ID, and for a task
 *         that is not suspended (a dormant task, a ready one, one that waits
 *         and is not suspended).
 *         The checks run in this order. A refusal changes nothing.
 */
ER tk_rsm_tsk(ID tskid) { return resume_task(tskid, FALSE); }

/**
 * @brief Undo every forced-wait request of a task.
 *
 * As tk_rsm_tsk(), but the task is ready again whatever number of requests it
 * had.
 *
 * @param tskid The task. TSK_SELF is not accepted (see check_tskid()).
 * @return As tk_rsm_tsk().
 */
ER tk_frsm_tsk(ID tskid) { return resume_task(tskid, TRUE); }

// What td_ref_tsk() reads of a task besides the packet of tk_ref_tsk().
typedef struct {
  FP task;
  SZ stksz;
  void *istack;
} TaskLayout;

static ER ref_tsk(ID tskid, T_RTSK *pk_rtsk, TaskLayout *layout);

/**
 * @brief Refer to the state of a task.
 *
 * Writes into pk_rtsk the state the packet T_RTSK describes. suscnt is the
 * number of forced-wait requests, 0 unless the task is suspended. waitmask is
 * what tk_dis_wai() disabled. tskevent is the task events that occurred
 * (tk_sig_tev()), 0 for a dormant task. texmask is the task exceptions that are
 * enabled (tk_ena_tex()), also for a dormant task, which can have some. tskwait
 * and wid are 0 unless the task waits
 * (TTS_WAI, or TTS_WAS for one that is also suspended), and wupcnt is 0 for a
 * dormant task. A task that waits for an object made with TA_NODISWAI has
 * TTS_NODISWAI added to its tskstat; no other state has it.
 * An ISR that asks about the task it interrupted gets
 * TTS_RUN, even if that task has called a wait call that asked for the switch
 * and is not yet switched out (see tk_wup_tsk()), but not when the task is
 * suspended.
 *
 * Not a wait call: any context may call it, with interrupts disabled too; it
 * changes nothing.
 *
 * @param tskid The task, or TSK_SELF from a task.
 * @param pk_rtsk Where to write the state.
 * @return E_OK; E_ID for an ID out of range, and for TSK_SELF from an ISR or
 *         before the first task; E_PAR for a NULL pk_rtsk; E_NOEXS for a task
 *         that does not exist. A refusal writes nothing into pk_rtsk.
 */
ER tk_ref_tsk(ID tskid, T_RTSK *pk_rtsk) {
  return ref_tsk(tskid, pk_rtsk, NULL);
}

// The work of tk_ref_tsk(), and of td_ref_tsk() when layout is not NULL. The
// two are one read under one DI() so that the layout is that of the task whose
// state is given.
static ER ref_tsk(ID tskid, T_RTSK *pk_rtsk, TaskLayout *layout) {
  const ER idcheck = tkmc_check_tskid_or_self(tskid);
  if (idcheck != E_OK) {
    return idcheck;
  }
  if (pk_rtsk == NULL) {
    return E_PAR;
  }

  const BOOL in_isr = tkmc_in_isr();
  UINT intsts = 0;
  DI(intsts);
  const TCB *tcb = tskid == TSK_SELF ? current : &tkmc_tcbs[tskid - 1];
  UINT tskstat = tcb->tskstat;
  if (tskstat == TTS_NOEXS) {
    EI(intsts);
    return E_NOEXS;
  }
  if (in_isr && tcb == current && (tskstat & TTS_SUS) == 0) {
    tskstat = TTS_RUN;
  }
  pk_rtsk->exinf = tcb->exinf;
  pk_rtsk->tskpri = tcb->tskpri;
  pk_rtsk->tskbpri = tcb->bpri;
  const BOOL waits = (tskstat & TTS_WAI) != 0;
  pk_rtsk->tskstat = waits && tcb->nodiswai ? tskstat | TTS_NODISWAI : tskstat;
  pk_rtsk->tskwait = waits ? tcb->tskwait : 0;
  pk_rtsk->wid = waits ? tcb->wid : 0;
  pk_rtsk->wupcnt = tskstat == TTS_DMT ? 0 : (INT)tcb->wupcnt;
  pk_rtsk->suscnt = (INT)tcb->suscnt;
  pk_rtsk->waitmask = tcb->waitmask;
  pk_rtsk->texmask = tcb->texmask;
  pk_rtsk->tskevent = tskstat == TTS_DMT ? 0 : tcb->tskevent;
  if (layout != NULL) {
    layout->task = tcb->task;
    layout->stksz = tcb->stksz;
    layout->istack = tcb->stack_end;
  }
  EI(intsts);
  return E_OK;
}

// Refers to a task as tk_ref_tsk() does, and gives its start address and stack
// too. See docs/kernel/behavior.md#debugger-support.
ER td_ref_tsk(ID tskid, TD_RTSK *pk_rtsk) {
  const ER idcheck = tkmc_check_tskid_or_self(tskid);
  if (idcheck != E_OK) {
    return idcheck;
  }
  if (pk_rtsk == NULL) {
    return E_PAR;
  }
  T_RTSK base;
  TaskLayout layout;
  const ER ercd = ref_tsk(tskid, &base, &layout);
  if (ercd != E_OK) {
    return ercd;
  }
  // Field by field: a struct copy may call memcpy(), which the kernel has no
  // other use for here.
  pk_rtsk->exinf = base.exinf;
  pk_rtsk->tskpri = base.tskpri;
  pk_rtsk->tskbpri = base.tskbpri;
  pk_rtsk->tskstat = base.tskstat;
  pk_rtsk->tskwait = base.tskwait;
  pk_rtsk->wid = base.wid;
  pk_rtsk->wupcnt = base.wupcnt;
  pk_rtsk->suscnt = base.suscnt;
  pk_rtsk->waitmask = base.waitmask;
  pk_rtsk->texmask = base.texmask;
  pk_rtsk->tskevent = base.tskevent;
  pk_rtsk->task = layout.task;
  pk_rtsk->stksz = layout.stksz;
  pk_rtsk->istack = layout.istack;
  return E_OK;
}

/**
 * @brief Change the base priority of a task.
 *
 * The task gets the new priority as its current one too, and goes to the end of
 * the ready queue of that priority, or of the wait queue that is in the order
 * of priority (see tkmc_change_priority()). So a task that passes its own
 * priority gives up the processor to the tasks of its level. The change lasts
 * until the task ends, and a dormant task starts with it.
 *
 * A task that a mutex keeps above the new base priority runs at the priority
 * that the mutexes give it, and does not yield: the specification applies the
 * change of order only when the current priority is the base priority.
 *
 * An ISR may not call it (the specification's context table). It still gets
 * the specification's E_ID for TSK_SELF, and the arguments are checked before
 * E_CTX, as for the other calls that an ISR may not make.
 *
 * @param tskid The task, or TSK_SELF from a task.
 * @param tskpri 1 to CFN_MAX_PRI, or TPRI_INI for the priority of tk_cre_tsk().
 *
 * @return E_OK; E_ID for an ID out of range, and for TSK_SELF from an ISR or
 *         before the first task; E_PAR for a priority out of range; E_CTX in an
 *         ISR; E_NOEXS; E_ILUSE for a priority above the ceiling of a
 *         TA_CEILING mutex that the task holds or waits for. They are checked
 *         in this order. A refusal changes nothing.
 */
ER tk_chg_pri(ID tskid, PRI tskpri) {
  const ER idcheck = tkmc_check_tskid_or_self(tskid);
  if (idcheck != E_OK) {
    return idcheck;
  }
  if (tskpri != TPRI_INI && (tskpri < 1 || tskpri > CFN_MAX_PRI)) {
    return E_PAR;
  }
  if (tkmc_in_isr()) {
    return E_CTX;
  }

  UINT intsts = 0;
  DI(intsts);
  TCB *tcb = tskid == TSK_SELF ? current : &tkmc_tcbs[tskid - 1];
  if (tcb->tskstat == TTS_NOEXS) {
    EI(intsts);
    return E_NOEXS;
  }
  if (tskpri == TPRI_INI) {
    tskpri = tcb->itskpri;
  }
  if (!tkmc_mtx_allows_base_priority(tcb, tskpri)) {
    EI(intsts);
    return E_ILUSE;
  }
  tcb->bpri = tskpri;
  const PRI effective = tkmc_mtx_priority(tcb);
  if (effective == tskpri) {
    tkmc_change_priority(tcb, tskpri, TRUE);
  } else if (effective != tcb->tskpri) {
    tkmc_change_priority(tcb, effective, FALSE);
  }
  tkmc_mtx_waiter_priority_changed(tcb);
  tkmc_dispatch_if_needed();
  EI(intsts);
  return E_OK;
}

// The bits tk_dis_wai() takes: the wait factors of the header, and TTX_SVC. The
// reserved factors (TTW_CAL, TTW_ACP, TTW_RDV) are not among them: no call of
// this kernel waits for them.
static const UW VALID_WAITMASK =
    TTW_SLP | TTW_DLY | TTW_SEM | TTW_FLG | TTW_MBX | TTW_MTX | TTW_SMBF |
    TTW_RMBF | TTW_MPF | TTW_MPL | TTW_EV1 | TTW_EV2 | TTW_EV3 | TTW_EV4 |
    TTW_EV5 | TTW_EV6 | TTW_EV7 | TTW_EV8 | TTX_SVC;

/**
 * @brief Disable the waits of a task for the wait factors in waitmask.
 *
 * The factors are added to those that earlier calls disabled, until
 * tk_ena_wai() clears them all. A task that waits for one of them leaves the
 * wait with E_DISWAI, as after tk_rel_wai() with E_RLWAI: it is ready, or
 * suspended if it was also suspended, and the waiters it held back go on. A
 * wait for an object made with TA_NODISWAI is not ended.
 *
 * The specification's context table marks the task-independent portion ×. An
 * ISR gets E_CTX after the arguments are checked, as for tk_chg_pri().
 *
 * @param tskid The task, or TSK_SELF from a task.
 * @param waitmask The factors: TTW_xxx and TTX_SVC, or'd.
 * @return What the task waits for after the call, in the bits of tskwait of
 *         tk_ref_tsk(): 0 if it does not wait, and for a task that this call
 *         released. Otherwise E_ID for an ID out of range, and for TSK_SELF
 *         from an ISR or before the first task; E_PAR for a bit that is not a
 *         wait factor of the header or TTX_SVC; E_CTX in an ISR; E_NOEXS. They
 *         are checked in this order. A refusal changes nothing.
 */
INT tk_dis_wai(ID tskid, UW waitmask) {
  const ER idcheck = tkmc_check_tskid_or_self(tskid);
  if (idcheck != E_OK) {
    return idcheck;
  }
  if ((waitmask & ~VALID_WAITMASK) != 0) {
    return E_PAR;
  }
  if (tkmc_in_isr()) {
    return E_CTX;
  }

  UINT intsts = 0;
  DI(intsts);
  TCB *tcb = tskid == TSK_SELF ? current : &tkmc_tcbs[tskid - 1];
  if (tcb->tskstat == TTS_NOEXS) {
    EI(intsts);
    return E_NOEXS;
  }
  tcb->waitmask |= waitmask;
  if (tkmc_is_waiting(tcb) && (tcb->tskwait & waitmask) != 0 &&
      !tcb->nodiswai) {
    tkmc_complete_wait(tcb, E_DISWAI);
    tkmc_dispatch_if_needed();
  }
  const INT tskwait = tkmc_is_waiting(tcb) ? (INT)tcb->tskwait : 0;
  EI(intsts);
  return tskwait;
}

/**
 * @brief Enable the waits of a task: clear every factor tk_dis_wai() disabled.
 *
 * The checks and the context are those of tk_dis_wai().
 *
 * @param tskid The task, or TSK_SELF from a task.
 * @return E_OK; E_ID for an ID out of range, and for TSK_SELF from an ISR or
 *         before the first task; E_CTX in an ISR; E_NOEXS. They are checked in
 *         this order. A refusal changes nothing.
 */
ER tk_ena_wai(ID tskid) {
  const ER idcheck = tkmc_check_tskid_or_self(tskid);
  if (idcheck != E_OK) {
    return idcheck;
  }
  if (tkmc_in_isr()) {
    return E_CTX;
  }

  UINT intsts = 0;
  DI(intsts);
  TCB *tcb = tskid == TSK_SELF ? current : &tkmc_tcbs[tskid - 1];
  if (tcb->tskstat == TTS_NOEXS) {
    EI(intsts);
    return E_NOEXS;
  }
  tcb->waitmask = 0;
  EI(intsts);
  return E_OK;
}

// Refers to the task IDs in use, in ascending order. See
// docs/kernel/behavior.md#debugger-support.
INT td_lst_tsk(ID list[], INT nent) {
  if (!tkmc_id_list_valid(list, nent)) {
    return E_PAR;
  }
  INT count = 0;
  UINT intsts = 0;
  DI(intsts);
  for (UINT i = 0; i < CFN_MAX_TSKID; ++i) {
    if (tkmc_tcbs[i].tskstat != TTS_NOEXS) {
      tkmc_id_list_add(list, nent, &count, (ID)(i + 1));
    }
  }
  EI(intsts);
  return count;
}

// Refers to the tasks that can run at one priority, from the first of the ready
// queue: the running task and the ready ones. See
// docs/kernel/behavior.md#debugger-support.
INT td_rdy_que(PRI pri, ID list[], INT nent) {
  if (pri < 1 || pri > CFN_MAX_PRI) {
    return E_PAR;
  }
  if (!tkmc_id_list_valid(list, nent)) {
    return E_PAR;
  }
  INT count = 0;
  const TCB *tcb;
  UINT intsts = 0;
  DI(intsts);
  tkmc_list_for_each_entry(tcb, &tkmc_ready_queue[pri - 1], head) {
    tkmc_id_list_add(list, nent, &count, tcb->tskid);
  }
  EI(intsts);
  return count;
}

// Sets the routines that run when a task stops and another starts, or clears
// them with NULL. The routines are copied, so hdsp need not outlive the call.
// See docs/kernel/behavior.md#debugger-support.
ER td_hok_dsp(CONST TD_HDSP *hdsp) {
  UINT intsts = 0;
  DI(intsts);
  s_hook_exec = hdsp != NULL ? hdsp->exec : NULL;
  s_hook_stop = hdsp != NULL ? hdsp->stop : NULL;
  EI(intsts);
  return E_OK;
}

void tkmc_run_dispatch_hooks(const TCB *from, const TCB *to) {
  const FP stop = s_hook_stop;
  const FP exec = s_hook_exec;
  if (stop != NULL) {
    ((void (*)(ID, UINT))stop)(from->tskid, from->tskstat);
  }
  if (exec != NULL) {
    ((void (*)(ID))exec)(to->tskid);
  }
}

#define TKMC_SVC_WRAP_TASK
#include "svc_trace_wrappers.h"
