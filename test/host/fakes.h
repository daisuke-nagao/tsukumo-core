/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The fake machine the PC unit tests run the kernel on: the interrupt flag, a
// few device registers and a log of every access to them.
//
// What it cannot do: switch stacks. A task that blocks on the target is
// switched out inside EI(); here the call that blocked is abandoned with
// longjmp at that point (HOST_EXPECT_WAIT), and the test then looks at the
// kernel's queues. The code a blocking call runs after it wakes up (reading the
// wake-up cause, copying out the result) never runs on the PC, so the
// QEMU tests are what check the values a woken task sees. For the same reason
// a task cannot end here: its switch (__launch_task()) fails the test.
//
// The PC has 64 bit pointers, and the kernel keeps 32 bit addresses in plain
// integers (for example the entry point and the argument in a new task's
// initial frame). Those round trips are not checked here either.

#ifndef UUID_01A17C3E_ED12_7403_A0D3_A44F99A13F2E
#define UUID_01A17C3E_ED12_7403_A0D3_A44F99A13F2E

#include <setjmp.h>

#include <tk/tkernel.h>

#include "alarm.h"
#include "asm/rv32/address.h"
#include "cyclic.h"
#include "device.h"
#include "event_flag.h"
#include "fixed_memory_pool.h"
#include "list.h"
#include "mailbox.h"
#include "message_buffer.h"
#include "mutex.h"
#include "panic.h"
#include "semaphore.h"
#include "subsystem.h"
#include "task.h"
#include "variable_memory_pool.h"

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

typedef struct {
  INT port;
  UINT width;
  UD value;
  BOOL is_write;
  BOOL interrupts_enabled;
} host_access_t;

// One kernel tick (10 ms) in machine timer counts.
enum { HOST_TICK = TKM_BOARD_MTIME_FREQUENCY / 100 };

// A test that makes more accesses than this fails, rather than a log that
// silently stops growing and answers from a truncated history.
enum { HOST_LOG_MAX = 256 };

extern host_access_t host_log[HOST_LOG_MAX];
extern UINT host_log_count;

// The full machine timer; MMIO reads return the selected 32 bit word.
extern UD host_mtime;

// Advance time once, immediately after the next low-word read, to test a
// carry between the kernel's high/low/high reads. Reset to zero after use.
extern UD host_mtime_advance_after_low_read;

// Counts that host_mtime advances by after every low-word read, to stand in
// for a timer that runs while the kernel busy-waits on it. Zero (the default
// after host_reset()) keeps the timer still. While it is not zero, reads of the
// timer are left out of the access log, as a busy loop would fill it.
extern UD host_mtime_step;

// The power-saving fakes (kernel/low_pow.c is for the target only). off_pow()
// notes what it finds, and the timer interrupt mask is a flag.
extern UINT host_off_pow_calls;
extern BOOL host_off_pow_saw_interrupts_enabled;
extern BOOL host_off_pow_saw_timer_interrupt_enabled;
extern BOOL host_timer_interrupt_enabled;

// Whether interrupts are enabled. Every kernel call must leave them as it
// found them, on every path out.
extern BOOL host_interrupts_enabled(void);

// Compatibility C entry for host interrupt tests. The trap entry calls
// prepare/finish directly.
extern void host_external_interrupt(void);

// The kernel's timer queue and timer interrupt handler, which timer.h does not
// declare.
extern tkmc_list_head tkmc_timer_queue;
extern void tkmc_timer_handler(void);

// The kernel's object tables, which their headers do not declare.
extern SEMCB tkmc_semcbs[CFN_MAX_SEMID];
extern FLGCB tkmc_flgcbs[CFN_MAX_FLGID];
extern MBXCB tkmc_mbxcbs[CFN_MAX_MBXID];
extern CYCCB tkmc_cyccbs[CFN_MAX_CYCID];
extern ALMCB tkmc_almcbs[CFN_MAX_ALMID];

// Everything the kernel keeps, as bytes: every task, ready queue, the timer
// queue, every semaphore, event flag, mailbox, message buffer, mutex,
// fixed-size and variable-size memory pool, cyclic handler, alarm handler and
// subsystem, the current and next task, whether dispatch is disabled, and the
// number of context switch requests (writes to the software interrupt register;
// its level is no use, setup may have left it set). The buffers of the pools
// are not part of it. host_check_kernel_queues() is not enough to show that a
// call changed nothing: it accepts a task that is waiting without being on any
// queue.
typedef struct {
  unsigned char tcbs[sizeof(tkmc_tcbs)];
  unsigned char ready[sizeof(tkmc_ready_queue)];
  unsigned char timer[sizeof(tkmc_timer_queue)];
  unsigned char sems[sizeof(tkmc_semcbs)];
  unsigned char flgs[sizeof(tkmc_flgcbs)];
  unsigned char mbxs[sizeof(tkmc_mbxcbs)];
  unsigned char mbfs[sizeof(tkmc_mbfcbs)];
  unsigned char free_mbf[sizeof(tkmc_free_mbfcb)];
  unsigned char mtxs[sizeof(tkmc_mtxcbs)];
  unsigned char free_mtx[sizeof(tkmc_free_mtxcb)];
  unsigned char mpfs[sizeof(tkmc_mpfcbs)];
  unsigned char free_mpf[sizeof(tkmc_free_mpfcb)];
  unsigned char mpls[sizeof(tkmc_mplcbs)];
  unsigned char free_mpl[sizeof(tkmc_free_mplcb)];
  unsigned char cycs[sizeof(tkmc_cyccbs)];
  unsigned char alms[sizeof(tkmc_almcbs)];
  unsigned char ssys[sizeof(tkmc_ssycbs)];
  unsigned char devs[sizeof(tkmc_devcbs)];
  unsigned char opns[sizeof(tkmc_opncbs)];
  unsigned char reqs[sizeof(tkmc_reqcbs)];
  unsigned dissus;
  TCB *current;
  TCB *next;
  BOOL dispatch_disabled;
  UINT switch_requests;
} host_snapshot_t;

extern void host_take_snapshot(host_snapshot_t *s);

// Fails the running test, with what in the message, unless the kernel is as
// the snapshot found it.
extern void host_assert_unchanged(const host_snapshot_t *s, const char *what);

// Fails the running test unless the kernel's queues are consistent: every queue
// (ready, timer, the wait queue of every existing semaphore, event flag and
// mailbox, and the receive queue of every existing message buffer) is a well
// formed ring, the timer queue lists the waits in the order of their deadlines,
// a task is on at most one of the ready and timer queues, a READY
// or RUNNING task is on the ready queue of its priority, waits for nothing,
// is on no wait queue and has no time limit, a waiting task is on no ready
// queue and is on the timer queue exactly when it has a time limit, every task
// on the wait queue of an object is waiting for that kind of object, a task has
// forced-wait requests exactly when it is suspended, a suspended task that does
// not wait is on no queue, waits for nothing and has no time limit, a message
// buffer with a waiting receiver holds no message, the free blocks of a
// fixed-size memory pool are the ones on its free list and those never handed
// out, with no task waiting while one is free, and the areas of a
// variable-size memory pool fill its buffer, with no two free areas side by
// side. Each open device links its own requests, and every request in use is in
// one of those lists.
extern void host_check_kernel_queues(void);

// host_check_kernel_queues(), and fails the running test if the call before
// left interrupts off.
extern void host_check_kernel_state(void);

// Resets the fake machine and the kernel to a fresh boot: interrupts enabled,
// registers and log cleared, no current task, and every kernel table
// initialised.
extern void host_reset(void);

// Creates a task at priority prio and starts it (READY), and returns its ID.
extern ID host_make_task(PRI prio);

// Gives the tasks that host_make_task(), host_create_dormant_task() and
// host_build_scene() create from now on the protection level ring, TA_RNG0 to
// TA_RNG3, until host_reset() sets TA_RNG0 back. The kernel runs all four
// alike, but tk_def_tex() refuses a task made with TA_RNG0.
extern void host_use_ring(ATR ring);

// Makes the task the running one, as the scheduler would have.
extern void host_set_current(ID tskid);

// The priorities most tests use: a task and one it outranks.
enum { HOST_HIGH_PRIORITY = 4, HOST_LOW_PRIORITY = 5 };

// A finite wait limit for tests that only need one that is neither TMO_POL
// nor TMO_FEVR.
enum { HOST_WAIT_MS = 100 };

// The interrupt sources the interrupt tests define and raise: one source, and
// an outer and an inner one for nesting.
enum { HOST_SOME_SOURCE = 10, HOST_OUTER_SOURCE = 10, HOST_INNER_SOURCE = 11 };

// The machine software interrupt register. Every write to it is a context
// switch request.
enum { HOST_MSIP = TKM_BOARD_MSIP_ADDRESS };

// The other addresses the kernel has a reason to touch. The fake fails the
// running test on any address outside these and HOST_MSIP.
enum {
  HOST_MTIMECMP_LOW = TKM_BOARD_MTIMECMP_ADDRESS,
  HOST_MTIMECMP_HIGH = HOST_MTIMECMP_LOW + 4,
  HOST_MTIME_LOW = TKM_BOARD_MTIME_ADDRESS,
  HOST_MTIME_HIGH = HOST_MTIME_LOW + 4,
#ifdef TKM_BOARD_PLIC_BASE_ADDRESS
  HOST_PLIC_PRIORITY_FIRST = PLIC_BASE_ADDRESS + PLIC_PRIORITY_OFFSET + 4,
  HOST_PLIC_PRIORITY_LAST = PLIC_BASE_ADDRESS + PLIC_PRIORITY_OFFSET +
      4 * (PLIC_SOURCE_COUNT - 1),
  HOST_PLIC_ENABLE_FIRST = PLIC_BASE_ADDRESS + PLIC_ENABLE_OFFSET,
  HOST_PLIC_ENABLE_LAST = HOST_PLIC_ENABLE_FIRST +
      4 * ((PLIC_SOURCE_COUNT - 1) / 32),
  HOST_PLIC_PENDING_FIRST = PLIC_BASE_ADDRESS + PLIC_PENDING_OFFSET,
  HOST_PLIC_PENDING_LAST = HOST_PLIC_PENDING_FIRST +
      4 * ((PLIC_SOURCE_COUNT - 1) / 32),
  HOST_PLIC_THRESHOLD = PLIC_BASE_ADDRESS + PLIC_THRESHOLD_OFFSET,
  HOST_PLIC_CLAIM = PLIC_BASE_ADDRESS + PLIC_CLAIM_OFFSET,
#endif
};

#define HOST_COUNT(array) (sizeof(array) / sizeof((array)[0]))

static inline TCB *host_tcb(ID tskid) { return &tkmc_tcbs[tskid - 1]; }

// Whether node is linked on the ring that head starts.
extern BOOL host_in_queue(const tkmc_list_head *head,
                          const tkmc_list_head *node);

// The task at the head and at the end of the ready queue of a priority. The
// queue must not be empty.
extern TCB *host_first_ready(PRI tskpri);
extern TCB *host_last_ready(PRI tskpri);

// Makes a task at HOST_HIGH_PRIORITY the running one and lets it sleep for
// ticks (2 or more), counted as tkmc_ms_to_ticks() does. Returns its ID.
extern ID host_sleep_for(UINT ticks);

// Makes a task at HOST_LOW_PRIORITY that never waits the running one, so the
// queues are complete.
extern void host_run_idle_task(void);

/// Creates a task that never runs, in the DORMANT state, and returns its ID.
/// All such tasks share one stack, so start at most one of them.
extern ID host_create_dormant_task(PRI itskpri, void *exinf);

// Who makes the call in a table of calls that act on another task. The caller
// of HOST_CALLER_ISR is the task that the ISR interrupted. HOST_CALLER_NONE has
// no task yet, so no task is running or waiting.
typedef enum {
  HOST_CALLER_TASK,
  HOST_CALLER_ISR,
  HOST_CALLER_NONE
} host_caller_t;

// One task in each state: ready and dormant, and for a caller that is not
// HOST_CALLER_NONE a task that waits to sleep (host_sleep_for()) and the
// running one, which host_set_current() made the current task. missing is an ID
// in range that no task has.
typedef struct {
  ID running, ready, waiting, dormant, missing;
} host_scene_t;
extern host_scene_t host_build_scene(host_caller_t caller);

// The task of a scene that a row of a table names; HOST_TARGET_LITERAL names
// none, and then literal is the ID.
typedef enum {
  HOST_TARGET_LITERAL,
  HOST_TARGET_RUNNING,
  HOST_TARGET_READY,
  HOST_TARGET_WAITING,
  HOST_TARGET_DORMANT,
  HOST_TARGET_MISSING
} host_target_t;
extern ID host_target_id(const host_scene_t *scene, host_target_t target,
                         ID literal);

/// Runs `fn` once, at the next DI() and before it disables interrupts: what an
/// interrupt that arrives just before the DI() would do. The hook is dropped
/// by host_reset().
extern void host_run_before_next_di(void (*fn)(void));

// A small linear congruential generator, so that a seed gives the same
// sequence on every run.
extern UINT host_next_random(UINT *state);

// One semaphore (no units, at most one), one event flag (no bits set) and one
// mailbox, each TA_TFIFO. The test fails if one cannot be made.
typedef struct {
  ID semid;
  ID flgid;
  ID mbxid;
} host_objects_t;
extern host_objects_t host_make_objects(void);

// Two tasks at HOST_HIGH_PRIORITY, the first one running, and
// host_make_objects(). The priorities are equal so that a call that wrongly
// yields, unlinks a task or touches an object changes a snapshot.
extern void host_two_tasks_and_objects(void);

// Creates a semaphore with no units, a maximum of 1 and a FIFO wait queue.
extern ID host_create_semaphore(void);

// Creates objects until the kernel refuses with E_LIMIT, and returns how many
// it made. max bounds the loop if a broken create function never refuses.
typedef ID (*host_create_object_fn)(void);
extern UINT host_count_creatable_objects(host_create_object_fn create,
                                         UINT max);

// Existing semaphore-specific entry point, retained for its callers.
extern UINT host_count_creatable_semaphores(void);

// The same for TA_TFIFO event flags.
extern UINT host_count_creatable_flags(void);

// The execution context of a call: in_isr is the state the trap entries
// set (tkmc_isr_depth), whatever the interrupt flag says; interrupts_off is a
// task's own DI() or the MIE a handler left off. host_leave() goes back to a
// task with interrupts on.
typedef struct {
  BOOL interrupts_off;
  UINT intsts;
} host_context_t;
extern host_context_t host_enter(BOOL in_isr, BOOL interrupts_off);
extern void host_leave(host_context_t context);

// Calls call(target) in the given context and returns its result. Fails the
// running test if the call changes the interrupt flag or the ISR state.
extern ER host_call_in_context(ER (*call)(ID), ID target, BOOL interrupts_off,
                               BOOL in_isr);

// What tk_ref_tsk() writes for a task that exists; fails the running test if it
// refuses.
extern T_RTSK host_refer(ID tskid);

// Advances the machine timer by n kernel ticks (HOST_TICK counts each), running
// the timer interrupt handler after each.
extern void host_tick(UINT ticks);

// The number of writes to port in the access log, and the last value written.
extern UINT host_write_count(INT port);
extern UD host_last_write(INT port);

// The number of accesses to port in the access log, of writes or of reads.
extern UINT host_access_count(INT port, BOOL is_write);

// The hardware of the physical timers. Each test program has the model of one:
// the goldfish RTC (fakes_goldfish_rtc.c) or TIMER1 of the RP2350
// (fakes_rp2350_timer.c). The model holds the interrupt line of a timer up
// while its request is, and the controller sees that line.

// The counter of the timers. Tests set it only while no timer runs.
extern UD host_ptimer_time;
// Counts that go by after every access to a register of the timers, to stand in
// for the time that the kernel takes. Zero after host_reset().
extern UD host_ptimer_step;
// After how many accesses they go by. One after host_reset().
extern UINT host_ptimer_accesses_per_step;
// What a model calls at the end of each access.
extern void host_ptimer_accessed(void);
// Lets time pass. The interrupts it raises are left to
// host_external_interrupt().
extern void host_ptimer_advance(UD counts);
extern BOOL host_ptimer_out(INT port, UW data);
extern BOOL host_ptimer_in(INT port, UW *value);
extern void host_ptimer_reset(void);
#ifdef TKM_BOARD_PLIC_BASE_ADDRESS
// Whether the RTC asks for an interrupt.
extern BOOL host_rtc_line(void);
#else
// Whether an alarm fires when it is set to the count of that moment. The
// datasheet does not say. FALSE after host_reset().
extern BOOL host_timer1_fires_on_equal_write;
#endif

// The interrupt controller of the board. Each test program has the model of
// one: fakes_plic.c or fakes_xh3irq.c, which defines the functions from here to
// host_controller_reset() for fakes.c.

// Whether the controller asks the hart to take the external interrupt.
extern BOOL host_controller_raises(void);
// An access to a register of the controller. FALSE if it has none at port.
extern BOOL host_controller_out(INT port, UW data);
extern BOOL host_controller_in(INT port, UW *value);
// What the controller does when the hart takes the external interrupt and at
// the mret that returns from it.
extern void host_controller_enter(void);
extern void host_controller_leave(void);
extern void host_controller_reset(void);

#ifdef TKM_BOARD_PLIC_BASE_ADDRESS

// The interrupt number that says that a trap found no source, as start.S takes
// it.
#define HOST_NO_INTERRUPT 0

// How many times the kernel has enabled the external interrupt in mie since
// host_reset() (tkmc_enable_external_interrupt(), which start.S defines).
extern UINT host_external_interrupt_enable_count(void);

// The PLIC: pending sources are claimed only when enabled with nonzero
// priority; highest priority wins, then lowest source ID. Threshold does not
// change a claim result.
extern void host_plic_set_enabled(UINT src, BOOL on);
extern BOOL host_plic_is_enabled(UINT src);
extern void host_plic_raise(UINT src);
// Whether src is pending, read through the pending register as the kernel
// reads it (the read is logged).
extern BOOL host_plic_pending(UINT src);
extern UW host_plic_threshold(void);
extern void host_plic_set_threshold(UW value);
extern UW host_plic_threshold_highest(void);
extern void host_plic_set_priority(UINT src, UW priority);
// How many ignored completions have occurred since the last claim read.
extern UINT host_plic_ignored_completions(void);
// The port of the claim and completion register, for host_last_write().
extern INT host_plic_claim_port(void);
// The port of the priority register of src.
extern INT host_plic_priority_port(UINT src);

#else

#define HOST_NO_INTERRUPT 0xffffffffu

// Xh3irq. A source is pending while its line is up or its force bit is set.
// MEINEXT shows the enabled pending source of the highest priority that is at
// least PPREEMPT, the lowest number first, and reading it clears the force bit
// of the source that it shows. The hart takes the trap for a source of at least
// PREEMPT, and only while MEIE is set. host_external_interrupt() raises the
// priorities in MEICONTEXT at the trap and puts them back at the return.

// A source has a line that a device holds up until its cause is gone, like the
// alarm of TIMER0.
extern void host_xh3irq_set_line(UINT irq, BOOL up);
// The arrays, each with the state that a test puts in it.
extern BOOL host_xh3irq_is_forced(UINT irq);
extern void host_xh3irq_set_forced(UINT irq, BOOL on);
extern BOOL host_xh3irq_is_enabled(UINT irq);
extern void host_xh3irq_set_enabled(UINT irq, BOOL on);
extern UINT host_xh3irq_priority(UINT irq);
extern void host_xh3irq_set_priority(UINT irq, UINT priority);
extern UW host_xh3irq_context(void);
extern void host_xh3irq_set_context(UW context);
// MEIE of mie, which every external interrupt needs.
extern BOOL host_xh3irq_meie(void);
extern void host_xh3irq_set_meie(BOOL on);
// The CSR accesses of the kernel since the last host_reset() or call of
// host_xh3irq_forget_accesses(), and those of them that came after MEIE was
// last set.
extern UINT host_xh3irq_accesses(void);
extern UINT host_xh3irq_accesses_since_meie(void);
extern void host_xh3irq_forget_accesses(void);

#endif

// A TA_HLNG handler that counts its calls in host_handler_calls and keeps the
// interrupt number of the last one in host_handler_intno, and a definition of
// it for tk_def_int(). host_reset() sets both to 0.
extern UINT host_handler_calls;
extern UINT host_handler_intno;
extern void host_counting_handler(UINT intno);
extern const T_DINT host_counting_hlng;

// Arms HOST_EXPECT_WAIT, and clears a software interrupt request an earlier
// call may have left: on the target the switch would have taken it already,
// and a request the statement itself does not make must not count.
extern void host_arm_wait(void);
extern void host_disarm_wait(void);
extern jmp_buf *host_wait_jmp_buffer(void);

// Runs an EI-like callback inside a frame that can safely catch the fake
// machine's switch longjmp, returning whether the callback switched out.
typedef void (*host_ei_fn)(UINT intsts);
extern BOOL host_capture_ei(host_ei_fn restore, UINT intsts);

// Runs statement, and stops it where the current task would be switched out:
// the task is waiting, a context switch has been requested by the statement
// (the machine software interrupt is pending) and interrupts are back on.
// Stores in waited (a BOOL lvalue) whether that happened, and asserts nothing.
// setjmp() stays in the caller's frame; its jump buffer and arm state are
// private to fakes.c.
#define HOST_TRY_WAIT(waited, statement)                                       \
  do {                                                                         \
    volatile BOOL host_did_wait = FALSE;                                       \
    if (setjmp(*host_wait_jmp_buffer()) == 0) {                                \
      host_arm_wait();                                                         \
      statement;                                                               \
    } else {                                                                   \
      host_did_wait = TRUE;                                                    \
    }                                                                          \
    host_disarm_wait();                                                        \
    (waited) = host_did_wait;                                                  \
  } while (0)

// HOST_TRY_WAIT, failing the test if the statement returns instead, or if it
// leaves interrupts off.
#define HOST_EXPECT_WAIT(statement)                                            \
  do {                                                                         \
    BOOL host_switched_out;                                                    \
    HOST_TRY_WAIT(host_switched_out, statement);                               \
    TEST_ASSERT_TRUE_MESSAGE(host_switched_out,                                \
                             #statement " returned without "                   \
                                        "switching the task out");             \
    TEST_ASSERT_TRUE(host_interrupts_enabled());                               \
  } while (0)

// The PC does not compile kernel/panic.c, so fakes.c stands in for
// tkmc_fatal_context(); the QEMU tests check the real one. The stand-in aborts
// the test run unless HOST_CATCH_FATAL_CONTEXT is around the call.
typedef struct {
  BOOL stopped;         // The call ended in tkmc_fatal_context().
  tkmc_context_api api; // The API it named.
  BOOL interrupts_off;  // Interrupts were off when it was called.
} host_fatal_t;

extern jmp_buf host_fatal_jmp;
extern volatile BOOL host_fatal_armed;
extern volatile host_fatal_t host_fatal;

// Runs statement, and stops it where it calls tkmc_fatal_context(). result
// (a host_fatal_t) says whether, and how, it got there.
#define HOST_CATCH_FATAL_CONTEXT(result, statement)                            \
  do {                                                                         \
    host_fatal = (host_fatal_t){FALSE, TKMC_CONTEXT_NONE, FALSE};              \
    host_fatal_armed = TRUE;                                                   \
    if (setjmp(host_fatal_jmp) == 0) {                                         \
      statement;                                                               \
    }                                                                          \
    host_fatal_armed = FALSE;                                                  \
    (result) = host_fatal;                                                     \
  } while (0)

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A17C3E_ED12_7403_A0D3_A44F99A13F2E */
