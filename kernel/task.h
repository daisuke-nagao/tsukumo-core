/*
 * SPDX-FileCopyrightText: 2025 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01948452_C50C_7B25_A131_C2733EF5E067
#define UUID_01948452_C50C_7B25_A131_C2733EF5E067

#include <tk/tkernel.h>

#include "list.h"
#include "object_id.h"

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

typedef struct EventFlagInfo {
  UINT waiptn;
  UINT wfmode;
  UINT flgptn;
  FastMLock *fastmlock; // The multi-lock that MLock*() waits on, else NULL.
                        // The end of the wait takes back its count of waiters.
} EventFlagInfo;

struct SEMCB;
typedef struct SemaphoreInfo {
  INT semcnt;
  struct SEMCB *semcb; // The semaphore waited for; a waiter that leaves it
                       // unserved must hand its place on to the next one.
  FastLock *fastlock;  // The fast lock that Lock() waits on, else NULL. The
                       // end of the wait without the lock takes back its count.
} SemaphoreInfo;

struct T_MSG;
typedef struct MailboxInfo {
  struct T_MSG *msg;
} MailboxInfo;

struct MBFCB;
typedef struct MessageBufferInfo {
  void *msg;           // Where a receiver's message goes.
  CONST void *sndmsg;  // The message a sender waits to send.
  struct MBFCB *mbfcb; // The buffer a sender waits to send to.
  INT msgsz; // The size of the message a send copied to a receiver, or of the
             // one a sender waits to send.
} MessageBufferInfo;

struct MTXCB;
typedef struct MutexInfo {
  struct MTXCB *mtxcb; // The mutex waited for.
} MutexInfo;

typedef struct TaskEventInfo {
  UINT tevptn; // The events that had occurred when the wait ended, before the
               // ones the task awaited were cleared: what tk_wai_tev() returns.
} TaskEventInfo;

typedef struct FixedMemoryPoolInfo {
  void **p_blf; // Where tk_rel_mpf() puts the block it gives to the waiter.
} FixedMemoryPoolInfo;

struct MPLCB;
typedef struct VariableMemoryPoolInfo {
  void **p_blk;        // Where the call that serves the waiter puts the block.
  SZ blksz;            // The size of the block the waiter asks for.
  struct MPLCB *mplcb; // The pool waited for; a first waiter that leaves it
                       // unserved hands its claim on to the next one.
} VariableMemoryPoolInfo;

typedef struct WaitInfo {
  tkmc_list_head wait_queue;
  // The queue wait_queue is linked on and whether it is in the order of
  // priority, kept by tkmc_insert_waiter() so that a change of priority can put
  // the task in its new place. Valid while wait_queue is linked.
  tkmc_list_head *queue;
  BOOL by_priority;
  union {
    EventFlagInfo event_flag;
    SemaphoreInfo semaphore;
    MailboxInfo mailbox;
    MessageBufferInfo message_buffer;
    MutexInfo mutex;
    TaskEventInfo task_event;
    FixedMemoryPoolInfo fixed_memory_pool;
    VariableMemoryPoolInfo variable_memory_pool;
  };
} WaitInfo;

/* Task Control Block */
typedef struct TCB {
  tkmc_list_head head;
  ID tskid;
  PRI tskpri;  // Current priority; the ready queue and the wait queues use it.
  PRI bpri;    // Base priority; tskpri is never lower (a greater number).
  PRI itskpri; // The priority given to tk_cre_tsk(). A task that ends goes back
               // to it, whatever tk_chg_pri() set.
  UINT tskstat;
  UW tskwait;
  ID wid; // The object waited for; valid only while tskwait is not 0.
  // Whether that object was made with TA_NODISWAI, so that tk_dis_wai() does
  // not end the wait and tk_ref_tsk() reports TTS_NODISWAI; valid only while
  // tskwait is not 0.
  BOOL nodiswai;
  void *sp;
  void *initial_sp;
  void *
      stack_end; // The end of the buffer tk_cre_tsk() was given (td_ref_tsk()).
  SZ stksz;      // The size of that buffer.
  FP task;
  void *exinf;
  UD delay_ticks;
  ER wupcause;
  UINT wupcnt;
  UINT suscnt; // The tk_sus_tsk() calls that no tk_rsm_tsk() has undone: not 0
               // exactly when the state is TTS_SUS or TTS_WAS.
  UW waitmask; // The wait factors that tk_dis_wai() disabled (TTW_xxx and
               // TTX_SVC).
  UINT tskevent; // The task events that occurred, bit n - 1 for event n. A
                 // dormant task has none, whatever this holds: tk_sta_tsk()
                 // clears it, and tk_ref_tsk() reports 0 until then.
  ATR tskatr;    // The attribute tk_cre_tsk() was given.
  FP texhdr;     // The task exception handler (tk_def_tex()), or NULL. A task
                 // that becomes dormant loses it, and a dormant task may be
                 // given one: tk_sta_tsk() leaves it.
  UINT texmask;  // The task exceptions that are enabled, bit n for code n. 0
                 // while texhdr is NULL.
  UINT pendtex;  // The task exceptions that are raised and whose handler has
                 // not started, bit n for code n. Always within texmask.
  INT texrun;    // The code of the handler that has started and not ended, or
                 // -1 for none. A handler that returned without tk_end_tex()
                 // has not ended. A task that becomes dormant loses it.
  UINT qtskcnt;  // Quasi-task calls that have not returned
                 // (they nest). The task runs in a quasi-task part while it is
                 // not 0. A task that becomes dormant loses it.
  BOOL devlock_waiting; // The task counts in tkmc_devlock.waiters. Set and
                        // cleared with that count, and cleared when the task
                        // ends.
  WaitInfo winfo;
  tkmc_list_head held_mtx; // The mutexes the task holds (MTXCB.held_link).
  UINT svc_hook_depth; // A blocked hook must not suppress another task's calls.
#if TKM_USE_DSNAME
  UB dsname[8]; // The DS object name; valid only with TA_DSNAME in tskatr.
#endif
} TCB;

// Whether the task waits for something, a time or an object. TTS_WAS is TTS_WAI
// with the bit of TTS_SUS added, and waits in the same way: it is on the same
// queues, and the same calls end its wait.
static inline BOOL tkmc_is_waiting(const TCB *tcb) {
  return (tcb->tskstat & TTS_WAI) != 0;
}

// Whether tk_dis_wai() forbids the wait that the task is about to enter for
// tskwait (a TTW_xxx): the task disabled the factor, and the object it waits on
// was not made with TA_NODISWAI (objatr is its attribute, 0 for a wait that has
// no object). A call that may enter a wait asks before it looks at the object,
// so that it refuses even when it could succeed at once.
static inline BOOL tkmc_wait_disabled(const TCB *tcb, UW tskwait, ATR objatr) {
  return (tcb->waitmask & tskwait) != 0 && (objatr & TA_NODISWAI) == 0;
}

// Called with interrupts disabled for the resumed task.
static inline ER tkmc_take_wakeup_cause(TCB *tcb) {
  ER cause = ((volatile TCB *)tcb)->wupcause;
  tcb->wupcause = E_OK;
  return cause;
}

// The ID of the first task on a wait queue that is linked through
// winfo.wait_queue, or 0 when no task waits: the wtsk and stsk of the
// tk_ref_xxx() packets.
static inline ID tkmc_first_waiter_id(const tkmc_list_head *queue) {
  return tkmc_list_empty(queue)
             ? 0
             : tkmc_list_first_entry(queue, TCB, winfo.wait_queue)->tskid;
}

// For a td_xxx_que() call: the IDs of the tasks on a wait queue, from the head
// and at most nent of them, and the number of tasks on it. Call it with
// interrupts disabled; list is valid for nent (tkmc_id_list_valid()).
static inline INT tkmc_waiter_ids(const tkmc_list_head *queue, ID list[],
                                  INT nent) {
  INT count = 0;
  const TCB *tcb;
  tkmc_list_for_each_entry(tcb, queue, winfo.wait_queue) {
    tkmc_id_list_add(list, nent, &count, tcb->tskid);
  }
  return count;
}

extern void tkmc_init_tcb(void);
extern void tkmc_detach_device_calls(ID tskid);
extern void tkmc_release_device_lock(ID tskid);
extern void tkmc_abort_device_requests(TCB *tcb, UINT restore_interrupts);

// Checks the task ID of a system call that accepts TSK_SELF: from a task, 0
// names the calling task (current). An ISR and the code before the first task
// have no task of their own, so there 0 is out of range: E_ID. Returns E_OK or
// E_ID; whether the task exists is for the caller to look at.
extern ER tkmc_check_tskid_or_self(ID tskid);

/// @brief Represents the full set of general-purpose registers to be saved
/// during a trap.
///
/// This structure corresponds to the 32 general-purpose registers in RISC-V,
/// including `mepc` (Machine Exception Program Counter), and is used to save
/// the context when entering a trap handler.
///
/// The padding ensures the structure is as large as 32 registers (128 bytes on
/// RV32, 256 on RV64), matching the register save area expectations in the trap
/// handling mechanism. The outermost external trap borrows the first padding
/// register (number 29) to keep the `mie` bits it masked, until it leaves. On
/// RV64 an external trap may write 0 to the last one (see start.S).
typedef union StashedRegisters {
  struct {
    tkm_ureg ra;                             ///< Return address (x1)
    tkm_ureg t0, t1, t2;                     ///< Temporary registers (x5-x7)
    tkm_ureg s0, s1;                         ///< Saved registers (x8-x9)
    tkm_ureg a0, a1, a2, a3, a4, a5, a6, a7; ///< Argument registers (x10-x17)
    tkm_ureg s2, s3, s4, s5, s6, s7, s8, s9, s10,
        s11;                 ///< Saved registers (x18-x27)
    tkm_ureg t3, t4, t5, t6; ///< Temporary registers (x28-x31)
    tkm_ureg mepc;           ///< Machine Exception Program Counter

    tkm_ureg padding[3];
  } __attribute__((
      packed)) registers; ///< Padding to ensure the structure is 32 registers
  tkm_ureg array[32];
} StashedRegisters;

// Ensure that the structure is as large as 32 registers, matching the size of a
// full register context save
_Static_assert(sizeof(StashedRegisters) == sizeof(tkm_ureg[32]),
               "StashedRegisters must be exactly 32 registers in size");

// Resumes the task whose saved frame *sp points to, with interrupts on, and
// saves nothing of the running context. Interrupts must be disabled.
extern __attribute__((__noreturn__)) void __launch_task(void **sp);
// Makes next the running task and switches to it without saving the running
// context, which is thrown away: the start of the first task, and a task that
// ends. The caller chooses next. Interrupts must be disabled.
extern __attribute__((__noreturn__)) void tkmc_force_dispatch(void);
// Asked of the task that is about to run, with interrupts disabled, by
// schedule() as a trap returns and by tkmc_force_dispatch(). sp is the saved
// frame the task resumes from. Returns sp, or the frame of code that has to run
// in the task first and then resumes from sp. The default in task.c returns sp;
// the task exception module replaces it when the application uses that module.
extern void *tkmc_resume_frame(TCB *tcb, void *sp);
extern TCB *tkmc_get_highest_priority_task(void);

// Runs the hooks of td_hok_dsp() for a switch from one task to another: stop()
// with the state of from, then exec() with to. The callers have made the
// switch, so that from has the state it stops in. The first task of the system
// is not hooked: no hook can be set before it starts.
extern void tkmc_run_dispatch_hooks(const TCB *from, const TCB *to);

/**
 * @brief Put a task on the wait queue of an object: at the end, or by priority
 * before the first task of a lower priority (a greater tskpri), so that tasks
 * of one priority stay in the order they began to wait.
 *
 * The caller decides the order from the attribute of the object (TA_TPRI).
 * Interrupts must be disabled.
 *
 * @param queue The wait queue, linked through winfo.wait_queue. The task keeps
 *        it in winfo.queue.
 * @param tcb The task, on no wait queue.
 * @param by_priority TRUE for the order of priority, FALSE for the order the
 *        tasks began to wait.
 */
extern void tkmc_insert_waiter(tkmc_list_head *queue, TCB *tcb,
                               BOOL by_priority);

/**
 * @brief Give a task a new current priority and put it in its new place: in the
 * ready queue of its priority if it is ready or running, and, if it waits on a
 * queue in the order of priority, behind the tasks of its priority on that
 * queue.
 *
 * In the ready queue the task goes to the end, so that it yields to the tasks
 * of its level (tk_chg_pri()), unless to_the_end is FALSE and the task runs: it
 * then goes first, so that a change that a mutex makes is no task switch for
 * nothing. The specification leaves that order to the implementation.
 *
 * A wait queue that has a new first task may serve it (a semaphore waiter under
 * TA_FIRST whose request now fits, a message buffer sender whose message now
 * fits, a variable-size memory pool waiter whose request now fits), which can
 * end the wait of tasks. The caller owns the rest: the base priority, and the
 * scheduling (tkmc_dispatch_if_needed()). Interrupts must be disabled.
 *
 * @param tcb A task that exists.
 * @param tskpri The new current priority, 1 to CFN_MAX_PRI.
 * @param to_the_end See above.
 */
extern void tkmc_change_priority(TCB *tcb, PRI tskpri, BOOL to_the_end);

// Ends the wait of a task and makes it ready, with the given wake-up cause. It
// takes the task off the timer queue and off the wait queue of the object it
// waited for, clears what it waited for and its time limit, and puts it on its
// ready queue once. A task that is also suspended (TTS_WAS) becomes suspended
// (TTS_SUS) instead, on no queue, and is not ready until it is resumed. The
// caller owns the rest: what the wait was for (units of a semaphore, a flag
// pattern, a message), and the scheduling. Four exceptions, for a task that
// leaves with E_TMOUT, E_RLWAI or E_DISWAI: a semaphore waiter took no units,
// so the waiters behind it are served here (tkmc_sem_serve_waiters()), a
// message buffer sender sent nothing, so the messages of the senders behind it
// are sent here (tkmc_mbf_send_waiting_messages()), the first waiter of a
// variable-size memory pool took no block, so the waiters behind it are served
// here (tkmc_mpl_serve_waiters()), and a mutex waiter no longer lifts the
// holder (tkmc_mtx_wait_left()). The first three may end the wait of more
// tasks. The count that a fast lock or multi-lock keeps of its waiters loses
// the task here too (see the wait information). Interrupts must be disabled.
extern void tkmc_complete_wait(TCB *tcb, ER cause);
// Called only by idle, with interrupts disabled until after the possible
// low_pow(). It is FALSE while tk_set_pow(TPW_DISLOWPOW) is in force.
extern BOOL tkmc_idle_can_halt(void);
extern void tkmc_yield(void);

extern TCB *current;
extern TCB *next;
extern tkmc_list_head tkmc_ready_queue[CFN_MAX_PRI];
extern TCB tkmc_tcbs[CFN_MAX_TSKID];
// The scheduler needs one runnable task even when every application task waits.
extern ID tkmc_idle_id;

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01948452_C50C_7B25_A131_C2733EF5E067 */
