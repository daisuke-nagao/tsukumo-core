/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "fakes.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <unity.h>

#include "asm/rv32/address.h"
#include "context.h"
#include "dispatch.h"
#include "event_flag.h"
#include "intctl.h"
#include "mailbox.h"
#include "power.h"
#include "semaphore.h"
#include "task.h"
#include "timer.h"

host_access_t host_log[HOST_LOG_MAX];
UINT host_log_count;
UD host_mtime;
UD host_mtime_advance_after_low_read;
UD host_mtime_step;
UINT host_off_pow_calls;
BOOL host_off_pow_saw_interrupts_enabled;
BOOL host_off_pow_saw_timer_interrupt_enabled;
BOOL host_timer_interrupt_enabled;

// Compatibility C entry used by host tests. The RV32 trap entry uses
// prepare/finish directly so TA_ASM handlers are entered without a live C
// dispatcher frame; encountering TA_ASM here is a fatal context error.
//
// The hart takes the trap only when the PLIC raises a source: one that is
// pending, enabled and above the threshold. A claim itself does not look at the
// threshold (see plic_claim_pending()), so without this a source below the
// threshold would be served.
static BOOL plic_raises_a_source(void);

void host_external_interrupt(void) {
  if (!plic_raises_a_source()) {
    return;
  }
  tkmc_interrupt_context ctx;
  tkmc_prepare_external_interrupt(&ctx, NULL);
  if (ctx.intno == 0) {
    return;
  }
  if ((ctx.kind & TKMC_INTERRUPT_KIND_MASK) == TKMC_INTERRUPT_KIND_ASM) {
    tkmc_invalid_ret_int();
  }
  if ((ctx.kind & TKMC_INTERRUPT_KIND_MASK) == TKMC_INTERRUPT_KIND_HLNG) {
    ((void (*)(UINT))ctx.handler)(ctx.intno);
  }
  tkmc_finish_external_interrupt(&ctx);
}

static jmp_buf s_wait_jmp;
static jmp_buf *s_active_capture;

static int s_interrupts_enabled;
static UINT s_stacks_used;
static ATR s_ring = TA_RNG0;
static UD s_msip;
static UD s_mtimecmp_low;
static UD s_mtimecmp_high;
static UW s_plic_enable[(PLIC_SOURCE_COUNT + 31) / 32];
static UW s_plic_pending[(PLIC_SOURCE_COUNT + 31) / 32];
static BOOL s_plic_claimed[PLIC_SOURCE_COUNT];
static UW s_plic_priority[PLIC_SOURCE_COUNT];
static UW s_plic_threshold;
static UW s_plic_threshold_highest;
static UINT s_plic_ignored_completions;

static BOOL plic_enabled(UINT src) {
  return (s_plic_enable[src / 32] & (1u << (src % 32))) != 0;
}

static UINT plic_claim_pending(void) {
  UINT claimed = 0;
  UW highest_priority = 0;
  for (UINT src = 1; src < PLIC_SOURCE_COUNT; ++src) {
    if ((s_plic_pending[src / 32] & (1u << (src % 32))) != 0 &&
        plic_enabled(src) && s_plic_priority[src] > highest_priority) {
      claimed = src;
      highest_priority = s_plic_priority[src];
    }
  }
  if (claimed != 0) {
    s_plic_pending[claimed / 32] &= ~(1u << (claimed % 32));
    s_plic_claimed[claimed] = TRUE;
  }
  return claimed;
}

static BOOL plic_raises_a_source(void) {
  for (UINT src = 1; src < PLIC_SOURCE_COUNT; ++src) {
    if ((s_plic_pending[src / 32] & (1u << (src % 32))) != 0 &&
        plic_enabled(src) && s_plic_priority[src] > s_plic_threshold) {
      return TRUE;
    }
  }
  return FALSE;
}

static void record(INT port, UINT width, UD value, BOOL is_write) {
  TEST_ASSERT_LESS_THAN_UINT_MESSAGE(HOST_LOG_MAX, host_log_count,
                                     "the access log is full");
  host_log[host_log_count++] =
      (host_access_t){port, width, value, is_write, s_interrupts_enabled};
}

void host_out(INT port, UINT width, UD data) {
  record(port, width, data, TRUE);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(4, width, "device registers are word wide");
  switch (port) {
  case HOST_MSIP:
    s_msip = data;
    break;
  case HOST_MTIMECMP_LOW:
    s_mtimecmp_low = data;
    break;
  case HOST_MTIMECMP_HIGH:
    s_mtimecmp_high = data;
    break;
  case HOST_PLIC_THRESHOLD:
    s_plic_threshold = (UW)data;
    if (s_plic_threshold > s_plic_threshold_highest) {
      s_plic_threshold_highest = s_plic_threshold;
    }
    break;
  case HOST_PLIC_CLAIM: // A completion for a disabled source is ignored, and
                        // the source stays claimed until a later enabled
                        // completion.
    if (data >= PLIC_SOURCE_COUNT || !plic_enabled((UINT)data)) {
      s_plic_ignored_completions += 1;
    } else {
      s_plic_claimed[(UINT)data] = FALSE;
    }
    break;
  default:
    if (port >= HOST_PLIC_PRIORITY_FIRST && port <= HOST_PLIC_PRIORITY_LAST) {
      s_plic_priority[(port - HOST_PLIC_PRIORITY_FIRST) / 4 + 1] = (UW)data;
      break;
    }
    if (port >= HOST_PLIC_ENABLE_FIRST && port <= HOST_PLIC_ENABLE_LAST) {
      s_plic_enable[(port - HOST_PLIC_ENABLE_FIRST) / 4] = (UW)data;
      break;
    }
    TEST_FAIL_MESSAGE("the kernel wrote to an address the fake machine does "
                      "not have");
  }
}

UD host_in(INT port, UINT width) {
  UD value = 0;
  switch (port) {
  case HOST_MSIP:
    value = s_msip;
    break;
  case HOST_MTIMECMP_LOW:
    value = s_mtimecmp_low;
    break;
  case HOST_MTIMECMP_HIGH:
    value = s_mtimecmp_high;
    break;
  case HOST_MTIME_LOW:
    value = (UW)host_mtime;
    host_mtime += host_mtime_advance_after_low_read + host_mtime_step;
    host_mtime_advance_after_low_read = 0;
    break;
  case HOST_MTIME_HIGH:
    value = (UW)(host_mtime >> 32);
    break;
  case HOST_PLIC_THRESHOLD:
    value = s_plic_threshold;
    break;
  case HOST_PLIC_CLAIM: // Claim one enabled, nonzero-priority pending source.
                        // The threshold affects notifications, not the claim
                        // result.
    value = plic_claim_pending();
    s_plic_ignored_completions = 0;
    break;
  default:
    if (port >= HOST_PLIC_PRIORITY_FIRST && port <= HOST_PLIC_PRIORITY_LAST) {
      value = s_plic_priority[(port - HOST_PLIC_PRIORITY_FIRST) / 4 + 1];
      break;
    }
    if (port >= HOST_PLIC_ENABLE_FIRST && port <= HOST_PLIC_ENABLE_LAST) {
      value = s_plic_enable[(port - HOST_PLIC_ENABLE_FIRST) / 4];
      break;
    }
    if (port >= HOST_PLIC_PENDING_FIRST && port <= HOST_PLIC_PENDING_LAST) {
      value = s_plic_pending[(port - HOST_PLIC_PENDING_FIRST) / 4];
      break;
    }
    TEST_FAIL_MESSAGE("the kernel read from an address the fake machine does "
                      "not have");
  }
  // The reads of a timer that runs (host_mtime_step) are a busy loop, which
  // would fill the log.
  if (host_mtime_step == 0 ||
      (port != HOST_MTIME_LOW && port != HOST_MTIME_HIGH)) {
    record(port, width, value, FALSE);
  }
  return value;
}

static void (*s_before_next_di)(void);

void host_run_before_next_di(void (*fn)(void)) { s_before_next_di = fn; }

// Same contract as the DI()/EI() of the real header: DI returns a value that
// EI uses to put the previous state back, whatever the state is when EI runs,
// and EI(0) enables interrupts.
UINT host_di(void) {
  if (s_before_next_di != NULL) {
    void (*hook)(void) = s_before_next_di;
    s_before_next_di = NULL;
    hook();
  }
  UINT before = s_interrupts_enabled ? MSTATUS_MIE : 0;
  s_interrupts_enabled = 0;
  return before | ~MSTATUS_MIE;
}

void host_ei(UINT intsts) {
  s_interrupts_enabled = intsts == 0 || (intsts & MSTATUS_MIE) != 0;
  // On the target, the task that has just put itself to sleep is switched out
  // right here: it asked for a switch (the software interrupt is pending) and
  // interrupts come back on. Abandon the call instead, and take the interrupt
  // as the trap would.
  if (s_active_capture != NULL && s_interrupts_enabled && s_msip != 0 &&
      current != NULL && current->tskstat == TTS_WAI) {
    jmp_buf *capture = s_active_capture;
    s_active_capture = NULL;
    s_msip = 0;
    longjmp(*capture, 1);
  }
}

BOOL host_capture_ei(host_ei_fn restore, UINT intsts) {
  jmp_buf capture;
  volatile BOOL switched = FALSE;
  s_active_capture = &capture;
  if (setjmp(capture) == 0) {
    restore(intsts);
  } else {
    switched = TRUE;
  }
  s_active_capture = NULL;
  return switched;
}

BOOL host_interrupts_enabled(void) { return s_interrupts_enabled != 0; }

void off_pow(void) {
  host_off_pow_calls += 1;
  host_off_pow_saw_interrupts_enabled = host_interrupts_enabled();
  host_off_pow_saw_timer_interrupt_enabled = host_timer_interrupt_enabled;
}

BOOL tkmc_mask_timer_interrupt(void) {
  const BOOL was_enabled = host_timer_interrupt_enabled;
  host_timer_interrupt_enabled = FALSE;
  return was_enabled;
}

void tkmc_restore_timer_interrupt(BOOL was_enabled) {
  if (was_enabled) {
    host_timer_interrupt_enabled = TRUE;
  }
}

static UINT s_external_interrupt_enables;
UINT host_external_interrupt_enable_count(void) {
  return s_external_interrupt_enables;
}
void tkmc_enable_external_interrupt(void) { ++s_external_interrupt_enables; }

// The switch of a task that ends, which the PC cannot make (it would need the
// task's stack). No test here ends a task in a valid context, so a call is a
// test that went somewhere it did not mean to.
void __launch_task(void **sp) {
  (void)sp;
  TEST_FAIL_MESSAGE("a task was switched to by __launch_task(), which the "
                    "fake machine cannot do");
  abort();
}

void *schedule(void *sp) {
  return sp; // The host fake cannot switch the frame to another task.
}

__attribute__((__noreturn__)) void
tkmc_restore_external_interrupt_frame(void *frame, UW saved_mie_bits) {
  (void)frame;
  (void)saved_mie_bits;
  fprintf(stderr, "unexpected raw frame restore during host test %s\n",
          Unity.CurrentTestName != NULL ? Unity.CurrentTestName : "<unknown>");
  abort(); // A valid raw interrupt return cannot run on the PC fake machine.
}

void host_arm_wait(void) {
  s_msip = 0;
  s_active_capture = &s_wait_jmp;
}

void host_disarm_wait(void) { s_active_capture = NULL; }

jmp_buf *host_wait_jmp_buffer(void) { return &s_wait_jmp; }

// How many times the node is on the ring that starts at head.
static UINT count_in_ring(const tkmc_list_head *head,
                          const tkmc_list_head *node) {
  UINT count = 0;
  for (const tkmc_list_head *pos = head->next; pos != head; pos = pos->next) {
    if (pos == node) {
      ++count;
    }
  }
  return count;
}

// The ring is well formed when every link is matched by the link back, and the
// walk comes round to the head within the number of tasks there can be.
static void check_ring(const tkmc_list_head *head) {
  UINT length = 0;
  for (const tkmc_list_head *pos = head->next; pos != head; pos = pos->next) {
    TEST_ASSERT_EQUAL_PTR_MESSAGE(pos, pos->next->prev, "broken prev link");
    TEST_ASSERT_EQUAL_PTR_MESSAGE(pos, pos->prev->next, "broken next link");
    TEST_ASSERT_LESS_OR_EQUAL_UINT_MESSAGE(
        CFN_MAX_TSKID, ++length, "a queue never gets back to its head");
  }
}

// Same as the kernel's TKMC_NOEXS_MASK: the top bit of an object's ID says it
// does not exist, and then its wait_queue is a link of the free list, not a
// queue.
enum { OBJECT_NOEXS = 0x80000000u };

// The tasks on a wait queue of TA_TPRI are in priority order, highest first.
static void check_priority_order(const tkmc_list_head *queue) {
  PRI before = 0;
  for (const tkmc_list_head *pos = queue->next; pos != queue; pos = pos->next) {
    const TCB *tcb =
        tkmc_list_entry((tkmc_list_head *)pos, TCB, winfo.wait_queue);
    TEST_ASSERT_GREATER_OR_EQUAL_INT_MESSAGE(
        before, tcb->tskpri, "a TA_TPRI wait queue is out of priority order");
    before = tcb->tskpri;
  }
}

// Everyone on the wait queue of an object is waiting for that kind of object.
// by_priority says whether the object queues its waiters by priority
// (TA_TPRI). The kernel reorders a waiter whose priority changes through the
// queue and the flag it recorded, so they must match the object.
static void check_wait_queue(const tkmc_list_head *queue, UW kind,
                             BOOL by_priority) {
  check_ring(queue);
  if (by_priority) {
    check_priority_order(queue);
  }
  for (const tkmc_list_head *pos = queue->next; pos != queue; pos = pos->next) {
    const TCB *tcb =
        tkmc_list_entry((tkmc_list_head *)pos, TCB, winfo.wait_queue);
    TEST_ASSERT_TRUE_MESSAGE(tcb->tskstat == TTS_WAI || tcb->tskstat == TTS_WAS,
                             "a task on a wait queue is not waiting");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(
        kind, tcb->tskwait,
        "a task waits on a queue of another kind of object");
    TEST_ASSERT_EQUAL_PTR_MESSAGE(
        queue, tcb->winfo.queue,
        "a waiter records a queue other than the one it is on");
    TEST_ASSERT_EQUAL_MESSAGE(
        by_priority, tcb->winfo.by_priority,
        "a waiter records an order other than that of its queue");
    // The kernel finds the semaphore of a departing waiter through this
    // pointer; a wrong one would walk another queue, or the free list.
    if (kind == TTW_SEM) {
      const SEMCB *semcb =
          tkmc_list_entry((tkmc_list_head *)queue, SEMCB, wait_queue);
      TEST_ASSERT_EQUAL_PTR_MESSAGE(
          semcb, tcb->winfo.semaphore.semcb,
          "a semaphore waiter points at another semaphore");
      // Under TA_CNT a request the units cover is served at once, by the call
      // that asks or by the signal. A waiter that leaves therefore frees
      // nobody, and tkmc_complete_wait() does not look for waiters to serve
      // then.
      if ((semcb->sematr & TA_CNT) != 0) {
        TEST_ASSERT_GREATER_THAN_INT_MESSAGE(
            semcb->semcnt, tcb->winfo.semaphore.semcnt,
            "a TA_CNT waiter has a request that the units cover");
      }
    }
    if (kind == TTW_MTX) {
      const MTXCB *mtxcb =
          tkmc_list_entry((tkmc_list_head *)queue, MTXCB, wait_queue);
      TEST_ASSERT_EQUAL_PTR_MESSAGE(mtxcb, tcb->winfo.mutex.mtxcb,
                                    "a mutex waiter points at another mutex");
    }
    // The kernel finds the pool of a first waiter that leaves through this
    // pointer, to serve the waiters behind it.
    if (kind == TTW_MPL) {
      const MPLCB *mplcb =
          tkmc_list_entry((tkmc_list_head *)queue, MPLCB, wait_queue);
      TEST_ASSERT_EQUAL_PTR_MESSAGE(
          mplcb, tcb->winfo.variable_memory_pool.mplcb,
          "a waiter of a variable-size pool points at another pool");
    }
    // The kernel finds the buffer of a sender that leaves the head of the
    // queue through this pointer, to send the messages behind it.
    if (kind == TTW_SMBF) {
      const MBFCB *mbfcb =
          tkmc_list_entry((tkmc_list_head *)queue, MBFCB, send_queue);
      TEST_ASSERT_EQUAL_PTR_MESSAGE(
          mbfcb, tcb->winfo.message_buffer.mbfcb,
          "a sender points at another message buffer");
    }
  }
}

// A locked mutex is on the held list of its holder, which exists, and an
// unlocked one is on no held list and has no waiter: unlocking hands the mutex
// to the first waiter.
static void check_mutexes(void) {
  for (UINT i = 0; i < CFN_MAX_MTXID; ++i) {
    const MTXCB *mtxcb = &tkmc_mtxcbs[i];
    if ((mtxcb->mtxid & OBJECT_NOEXS) != 0) {
      continue;
    }
    check_wait_queue(&mtxcb->wait_queue, TTW_MTX,
                     (mtxcb->mtxatr & TA_CEILING) != TA_TFIFO);
    if (mtxcb->holder == NULL) {
      TEST_ASSERT_TRUE_MESSAGE(tkmc_list_empty(&mtxcb->wait_queue),
                               "tasks wait for a mutex that nobody holds");
      TEST_ASSERT_TRUE_MESSAGE(tkmc_list_empty(&mtxcb->held_link),
                               "an unlocked mutex is on a held list");
    } else {
      TEST_ASSERT_NOT_EQUAL_MESSAGE(TTS_NOEXS, mtxcb->holder->tskstat,
                                    "a mutex is held by a task that is gone");
      TEST_ASSERT_TRUE_MESSAGE(
          host_in_queue(&mtxcb->holder->held_mtx, &mtxcb->held_link),
          "a locked mutex is not on the held list of its holder");
    }
  }
  for (UINT i = 0; i < CFN_MAX_TSKID; ++i) {
    const TCB *tcb = &tkmc_tcbs[i];
    check_ring(&tcb->held_mtx);
    if (tcb->tskstat == TTS_RDY || tcb->tskstat == TTS_RUN ||
        tcb->tskstat == TTS_WAI || tcb->tskstat == TTS_SUS ||
        tcb->tskstat == TTS_WAS) {
      // The strict rule: the current priority follows the mutexes at once.
      TEST_ASSERT_EQUAL_INT_MESSAGE(
          tkmc_mtx_priority((TCB *)tcb), tcb->tskpri,
          "the current priority is not what the mutexes call for");
      TEST_ASSERT_TRUE_MESSAGE(
          tkmc_mtx_allows_base_priority((TCB *)tcb, tcb->bpri),
          "a base priority is above the ceiling of a mutex");
    }
    for (const tkmc_list_head *pos = tcb->held_mtx.next; pos != &tcb->held_mtx;
         pos = pos->next) {
      const MTXCB *mtxcb =
          tkmc_list_entry((tkmc_list_head *)pos, MTXCB, held_link);
      TEST_ASSERT_EQUAL_PTR_MESSAGE(
          tcb, mtxcb->holder, "a held list has a mutex of another holder");
    }
  }
}

// The free blocks of a fixed-size memory pool are those never handed out and
// the released ones, which the free list holds once each; the count says how
// many there are. A task waits only while none is free.
static void check_memory_pool(const MPFCB *mpfcb) {
  if ((mpfcb->mpfid & OBJECT_NOEXS) != 0) {
    return;
  }
  check_wait_queue(&mpfcb->wait_queue, TTW_MPF, (mpfcb->mpfatr & TA_TPRI) != 0);
  TEST_ASSERT_TRUE_MESSAGE(mpfcb->carved >= 0 && mpfcb->carved <= mpfcb->mpfcnt,
                           "a pool has handed out blocks it does not have");

  SZ released = 0;
  for (const tkmc_free_block *block = mpfcb->freelist; block != NULL;
       block = block->next) {
    // A list longer than the blocks handed out has a cycle or a block twice.
    TEST_ASSERT_LESS_THAN_INT_MESSAGE(
        mpfcb->carved, released,
        "a pool's free list is longer than the blocks it handed out");
    ++released;
    const uintptr_t offset = (uintptr_t)block - (uintptr_t)mpfcb->bufptr;
    TEST_ASSERT_TRUE_MESSAGE(
        offset % (uintptr_t)mpfcb->blfsz == 0 &&
            offset / (uintptr_t)mpfcb->blfsz < (uintptr_t)mpfcb->carved,
        "a pool's free list holds something that is not one of its blocks");
  }
  TEST_ASSERT_EQUAL_INT_MESSAGE(mpfcb->mpfcnt - mpfcb->carved + released,
                                mpfcb->frbcnt,
                                "a pool's free count is not its free blocks");
  TEST_ASSERT_TRUE_MESSAGE(
      tkmc_list_empty(&mpfcb->wait_queue) || mpfcb->frbcnt == 0,
      "tasks wait for a block of a pool that has a free one");
}

// The areas of a variable-size memory pool follow one another from the start of
// its buffer to the end, each as long as its header says, and a free area is
// joined to the free areas beside it at once, so no two of them are neighbors.
// The first waiter has the first claim on free memory, so no free area holds
// its request: the call that made such an area would have served it.
static void check_variable_pool(const MPLCB *mplcb) {
  if ((mplcb->mplid & OBJECT_NOEXS) != 0) {
    return;
  }
  check_wait_queue(&mplcb->wait_queue, TTW_MPL, (mplcb->mplatr & TA_TPRI) != 0);

  const BOOL waiting = !tkmc_list_empty(&mplcb->wait_queue);
  UW needed = 0; // The size of the area that the first waiter's request needs
  if (waiting) {
    const TCB *const first =
        tkmc_list_first_entry(&mplcb->wait_queue, TCB, winfo.wait_queue);
    const UW blksz = (UW)first->winfo.variable_memory_pool.blksz;
    needed = TKMC_MPL_UNIT +
             (blksz + TKMC_MPL_UNIT - 1) / TKMC_MPL_UNIT * TKMC_MPL_UNIT;
  }

  const unsigned char *const end =
      (const unsigned char *)mplcb->bufptr + mplcb->mplsz;
  const tkmc_area *previous = NULL;
  for (const unsigned char *p = mplcb->bufptr; p < end;) {
    const tkmc_area *area = (const tkmc_area *)p;
    TEST_ASSERT_TRUE_MESSAGE(
        area->size % TKMC_MPL_UNIT == 0 && area->size >= 2 * TKMC_MPL_UNIT &&
            area->size <= (UW)(end - p),
        "an area of a pool has a size that does not fit in the pool");
    TEST_ASSERT_TRUE_MESSAGE(area->used <= 1,
                             "an area of a pool is neither free nor in use");
    TEST_ASSERT_TRUE_MESSAGE(previous == NULL || previous->used || area->used,
                             "two free areas of a pool are neighbors");
    TEST_ASSERT_TRUE_MESSAGE(
        !waiting || area->used || area->size < needed,
        "a free area of a pool holds the request of its first waiter");
    previous = area;
    p += area->size;
  }
}

void host_check_kernel_queues(void) {
  for (UINT prio = 0; prio < CFN_MAX_PRI; ++prio) {
    check_ring(&tkmc_ready_queue[prio]);
  }
  check_mutexes();
  check_ring(&tkmc_timer_queue);
  for (UINT i = 0; i < CFN_MAX_SEMID; ++i) {
    if ((tkmc_semcbs[i].semid & OBJECT_NOEXS) == 0) {
      check_wait_queue(&tkmc_semcbs[i].wait_queue, TTW_SEM,
                       (tkmc_semcbs[i].sematr & TA_TPRI) != 0);
    }
  }
  for (UINT i = 0; i < CFN_MAX_FLGID; ++i) {
    if ((tkmc_flgcbs[i].flgid & OBJECT_NOEXS) == 0) {
      check_wait_queue(&tkmc_flgcbs[i].wait_queue, TTW_FLG,
                       (tkmc_flgcbs[i].flgatr & TA_TPRI) != 0);
    }
  }
  for (UINT i = 0; i < CFN_MAX_MBXID; ++i) {
    if ((tkmc_mbxcbs[i].mbxid & OBJECT_NOEXS) == 0) {
      check_wait_queue(&tkmc_mbxcbs[i].wait_queue, TTW_MBX,
                       (tkmc_mbxcbs[i].mbxatr & TA_TPRI) != 0);
    }
  }
  for (UINT i = 0; i < CFN_MAX_MBFID; ++i) {
    const MBFCB *mbfcb = &tkmc_mbfcbs[i];
    if ((mbfcb->mbfid & OBJECT_NOEXS) == 0) {
      check_wait_queue(&mbfcb->recv_queue, TTW_RMBF, FALSE);
      check_wait_queue(&mbfcb->send_queue, TTW_SMBF,
                       (mbfcb->mbfatr & TA_TPRI) != 0);
      TEST_ASSERT_TRUE_MESSAGE(tkmc_list_empty(&mbfcb->recv_queue) ||
                                   mbfcb->frbufsz == mbfcb->bufsz,
                               "a task waits to receive from a message "
                               "buffer that holds a message");
      TEST_ASSERT_TRUE_MESSAGE(tkmc_list_empty(&mbfcb->recv_queue) ||
                                   tkmc_list_empty(&mbfcb->send_queue),
                               "tasks wait to send to and to receive from "
                               "the same message buffer");
      // A message that fits goes into the ring at once, or in the call that
      // makes room for it: a receive, or the first sender leaving. So the
      // first waiting sender's message, with its size, never fits.
      if (!tkmc_list_empty(&mbfcb->send_queue)) {
        enum { SIZE_BYTES = 4 };
        const TCB *first = tkmc_list_first_entry(
            (tkmc_list_head *)&mbfcb->send_queue, TCB, winfo.wait_queue);
        TEST_ASSERT_GREATER_THAN_INT_MESSAGE(
            mbfcb->frbufsz - SIZE_BYTES, first->winfo.message_buffer.msgsz,
            "the first waiting sender's message fits in the ring");
      }
    }
  }
  for (UINT i = 0; i < CFN_MAX_MPFID; ++i) {
    check_memory_pool(&tkmc_mpfcbs[i]);
  }
  for (UINT i = 0; i < CFN_MAX_MPLID; ++i) {
    check_variable_pool(&tkmc_mplcbs[i]);
  }
  for (UINT i = 0; i < CFN_MAX_SSYID; ++i) {
    // A subsystem that is not defined has nothing in its entry.
    const SSYCB *ssycb = &tkmc_ssycbs[i];
    if (ssycb->ssypri == 0) {
      TEST_ASSERT_TRUE_MESSAGE(
          ssycb->svchdr == NULL && ssycb->breakfn == NULL &&
              ssycb->eventfn == NULL,
          "a subsystem that is not defined keeps handlers");
    } else {
      TEST_ASSERT_TRUE_MESSAGE(ssycb->ssypri >= 1 &&
                                   ssycb->ssypri <= CFN_MAX_SSYPRI,
                               "a subsystem has a priority out of range");
    }
  }

  for (UINT i = 0; i < CFN_MAX_TSKID; ++i) {
    const TCB *tcb = &tkmc_tcbs[i];
    UINT on_ready = 0;
    for (UINT prio = 0; prio < CFN_MAX_PRI; ++prio) {
      UINT count = count_in_ring(&tkmc_ready_queue[prio], &tcb->head);
      on_ready += count;
      TEST_ASSERT_TRUE_MESSAGE(
          count == 0 || (UINT)tcb->tskpri == prio + 1,
          "a task is on the ready queue of another priority");
    }
    UINT on_timer = count_in_ring(&tkmc_timer_queue, &tcb->head);
    TEST_ASSERT_LESS_OR_EQUAL_UINT_MESSAGE(1, on_ready + on_timer,
                                           "a task is on more than one queue");

    if (tcb->tskstat == TTS_RDY || tcb->tskstat == TTS_RUN) {
      TEST_ASSERT_EQUAL_UINT_MESSAGE(1, on_ready,
                                     "a ready task is not on a ready queue");
      TEST_ASSERT_EQUAL_UINT_MESSAGE(
          0, tcb->delay_ticks + tcb->tskwait,
          "a ready task still has a time limit or something it waits for");
      // A send or a signal finds its waiter through this link: a ready task
      // still linked would be served again.
      TEST_ASSERT_TRUE_MESSAGE(tkmc_list_empty(&tcb->winfo.wait_queue),
                               "a ready task is still on a wait queue");
    } else if (tcb->tskstat == TTS_WAI || tcb->tskstat == TTS_WAS) {
      TEST_ASSERT_EQUAL_UINT_MESSAGE(0, on_ready,
                                     "a waiting task is on a ready queue");
      TEST_ASSERT_EQUAL_UINT_MESSAGE(
          tcb->delay_ticks > 0, on_timer,
          "a waiting task is on the timer queue only with a time limit");
    } else {
      TEST_ASSERT_EQUAL_UINT_MESSAGE(0, on_ready + on_timer,
                                     "a task that is neither ready nor "
                                     "waiting is on a queue");
    }

    // A forced wait is undone one request at a time, so the count says whether
    // the task is suspended. A suspended task that does not wait is on no
    // queue, and has a ring of its own for tk_ter_tsk() to leave.
    TEST_ASSERT_EQUAL_MESSAGE(
        tcb->tskstat == TTS_SUS || tcb->tskstat == TTS_WAS, tcb->suscnt != 0,
        "a task has forced-wait requests exactly when it is suspended");
    if (tcb->tskstat == TTS_SUS) {
      TEST_ASSERT_TRUE_MESSAGE(
          tkmc_list_empty(&tcb->head),
          "a suspended task that does not wait is linked to a queue");
      TEST_ASSERT_EQUAL_UINT_MESSAGE(
          0, tcb->delay_ticks + tcb->tskwait,
          "a suspended task that does not wait still has a time limit or "
          "something it waits for");
      TEST_ASSERT_TRUE_MESSAGE(
          tkmc_list_empty(&tcb->winfo.wait_queue),
          "a suspended task that does not wait is still on a wait queue");
    }
  }
}

void host_take_snapshot(host_snapshot_t *s) {
  memcpy(s->tcbs, tkmc_tcbs, sizeof(s->tcbs));
  memcpy(s->ready, tkmc_ready_queue, sizeof(s->ready));
  memcpy(s->timer, &tkmc_timer_queue, sizeof(s->timer));
  memcpy(s->sems, tkmc_semcbs, sizeof(s->sems));
  memcpy(s->flgs, tkmc_flgcbs, sizeof(s->flgs));
  memcpy(s->mbxs, tkmc_mbxcbs, sizeof(s->mbxs));
  memcpy(s->mbfs, tkmc_mbfcbs, sizeof(s->mbfs));
  memcpy(s->free_mbf, &tkmc_free_mbfcb, sizeof(s->free_mbf));
  memcpy(s->mtxs, tkmc_mtxcbs, sizeof(s->mtxs));
  memcpy(s->free_mtx, &tkmc_free_mtxcb, sizeof(s->free_mtx));
  memcpy(s->mpfs, tkmc_mpfcbs, sizeof(s->mpfs));
  memcpy(s->free_mpf, &tkmc_free_mpfcb, sizeof(s->free_mpf));
  memcpy(s->mpls, tkmc_mplcbs, sizeof(s->mpls));
  memcpy(s->free_mpl, &tkmc_free_mplcb, sizeof(s->free_mpl));
  memcpy(s->cycs, tkmc_cyccbs, sizeof(s->cycs));
  memcpy(s->alms, tkmc_almcbs, sizeof(s->alms));
  memcpy(s->ssys, tkmc_ssycbs, sizeof(s->ssys));
  memcpy(s->devs, tkmc_devcbs, sizeof(s->devs));
  memcpy(s->opns, tkmc_opncbs, sizeof(s->opns));
  memcpy(s->reqs, tkmc_reqcbs, sizeof(s->reqs));
  s->dissus = tkmc_dissus_count;
  s->current = current;
  s->next = next;
  s->dispatch_disabled = tkmc_dispatch_disabled;
  s->switch_requests = host_write_count(HOST_MSIP);
}

void host_assert_unchanged(const host_snapshot_t *s, const char *what) {
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(s->tcbs, tkmc_tcbs, sizeof(s->tcbs), what);
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(s->ready, tkmc_ready_queue, sizeof(s->ready),
                                   what);
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(s->timer, &tkmc_timer_queue,
                                   sizeof(s->timer), what);
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(s->sems, tkmc_semcbs, sizeof(s->sems), what);
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(s->flgs, tkmc_flgcbs, sizeof(s->flgs), what);
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(s->mbxs, tkmc_mbxcbs, sizeof(s->mbxs), what);
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(s->mbfs, tkmc_mbfcbs, sizeof(s->mbfs), what);
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(s->free_mbf, &tkmc_free_mbfcb,
                                   sizeof(s->free_mbf), what);
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(s->mtxs, tkmc_mtxcbs, sizeof(s->mtxs), what);
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(s->free_mtx, &tkmc_free_mtxcb,
                                   sizeof(s->free_mtx), what);
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(s->mpfs, tkmc_mpfcbs, sizeof(s->mpfs), what);
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(s->free_mpf, &tkmc_free_mpfcb,
                                   sizeof(s->free_mpf), what);
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(s->mpls, tkmc_mplcbs, sizeof(s->mpls), what);
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(s->free_mpl, &tkmc_free_mplcb,
                                   sizeof(s->free_mpl), what);
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(s->cycs, tkmc_cyccbs, sizeof(s->cycs), what);
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(s->alms, tkmc_almcbs, sizeof(s->alms), what);
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(s->ssys, tkmc_ssycbs, sizeof(s->ssys), what);
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(s->devs, tkmc_devcbs, sizeof(s->devs), what);
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(s->opns, tkmc_opncbs, sizeof(s->opns), what);
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(s->reqs, tkmc_reqcbs, sizeof(s->reqs), what);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(s->dissus, tkmc_dissus_count, what);
  TEST_ASSERT_EQUAL_PTR_MESSAGE(s->current, current, what);
  TEST_ASSERT_EQUAL_PTR_MESSAGE(s->next, next, what);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(s->dispatch_disabled, tkmc_dispatch_disabled,
                                 what);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(s->switch_requests,
                                 host_write_count(HOST_MSIP), what);
}

void host_reset(void) {
  host_fatal_armed = FALSE;
  s_before_next_di = NULL;
  tkmc_isr_depth = 0;
  tkmc_dispatch_disabled = FALSE;
  host_log_count = 0;
  s_interrupts_enabled = 1;
  s_external_interrupt_enables = 0;
  s_msip = s_mtimecmp_low = s_mtimecmp_high = 0;
  memset(s_plic_enable, 0, sizeof(s_plic_enable));
  memset(s_plic_pending, 0, sizeof(s_plic_pending));
  memset(s_plic_claimed, 0, sizeof(s_plic_claimed));
  s_plic_threshold = 0;
  s_plic_threshold_highest = 0;
  s_plic_ignored_completions = 0;
  for (UINT src = 0; src < PLIC_SOURCE_COUNT; ++src) {
    s_plic_priority[src] = 0;
  }
  host_mtime = 0;
  host_mtime_advance_after_low_read = 0;
  host_mtime_step = 0;
  host_off_pow_calls = 0;
  host_off_pow_saw_interrupts_enabled = FALSE;
  host_off_pow_saw_timer_interrupt_enabled = FALSE;
  host_timer_interrupt_enabled = TRUE;
  s_active_capture = NULL;
  host_handler_calls = 0;
  host_handler_intno = 0;
  s_stacks_used =
      0; // The kernel tables are reset below, so every task is gone.
  s_ring = TA_RNG0;

  tkmc_init_tcb();
  tkmc_init_flgcb();
  tkmc_init_semcb();
  tkmc_init_mbxcb();
  tkmc_init_mbfcb();
  tkmc_init_mtxcb();
  tkmc_init_mpfcb();
  tkmc_init_mplcb();
  tkmc_init_cyccb();
  tkmc_init_almcb();
  // The subsystem table has no initializer: all zero is "none defined".
  memset(tkmc_ssycbs, 0, sizeof(tkmc_ssycbs));
  // Likewise the device table: all zero is "no device registered".
  memset(tkmc_devcbs, 0, sizeof(tkmc_devcbs));
  memset(&tkmc_devlock, 0, sizeof(tkmc_devlock));
  // And the open devices, the requests and the suspend counter.
  memset(tkmc_opncbs, 0, sizeof(tkmc_opncbs));
  memset(tkmc_reqcbs, 0, sizeof(tkmc_reqcbs));
  tkmc_dissus_count = 0;
  tkmc_lowpow_disables = 0;
  tkmc_init_intctl();
  tkmc_init_timer();
  tkmc_start_timer(); // Sets the first timer compare value, as the kernel does
                      // at boot.
  current = NULL;
  next = NULL;

  // The log starts empty after the kernel has been set up.
  host_log_count = 0;
}

enum { STACK_WORDS = 256 };

static UW s_stacks[CFN_MAX_TSKID][STACK_WORDS] __attribute__((aligned(16)));

static void never_run(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
}

void host_use_ring(ATR ring) { s_ring = ring; }

ID host_make_task(PRI prio) {
  TEST_ASSERT_LESS_THAN_UINT(CFN_MAX_TSKID, s_stacks_used);
  ID tskid = tk_cre_tsk(&(T_CTSK){.exinf = 0,
                                  .tskatr = TA_HLNG | TA_USERBUF | s_ring,
                                  .task = (FP)never_run,
                                  .itskpri = prio,
                                  .stksz = sizeof(s_stacks[0]),
                                  .bufptr = s_stacks[s_stacks_used++]});
  TEST_ASSERT_GREATER_THAN(0, tskid);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_tsk(tskid, 0));
  return tskid;
}

jmp_buf host_fatal_jmp;
volatile BOOL host_fatal_armed;
volatile host_fatal_t host_fatal;

__attribute__((__noreturn__)) void tkmc_fatal_context(tkmc_context_api api) {
  if (!host_fatal_armed) {
    fprintf(stderr, "unexpected fatal context api=%d during host test %s\n",
            (int)api,
            Unity.CurrentTestName != NULL ? Unity.CurrentTestName
                                          : "<unknown>");
    abort();
  }
  host_fatal = (host_fatal_t){TRUE, api, !host_interrupts_enabled()};
  longjmp(host_fatal_jmp, 1);
}

void host_check_kernel_state(void) {
  TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(),
                           "a kernel call returned with interrupts off");
  host_check_kernel_queues();
}

BOOL host_in_queue(const tkmc_list_head *head, const tkmc_list_head *node) {
  for (const tkmc_list_head *pos = head->next; pos != head; pos = pos->next) {
    if (pos == node) {
      return TRUE;
    }
  }
  return FALSE;
}

TCB *host_first_ready(PRI tskpri) {
  return tkmc_list_first_entry(&tkmc_ready_queue[tskpri - 1], TCB, head);
}

TCB *host_last_ready(PRI tskpri) {
  return tkmc_list_entry(tkmc_ready_queue[tskpri - 1].prev, TCB, head);
}

ID host_sleep_for(UINT ticks) {
  ID id = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(id);
  HOST_EXPECT_WAIT(tk_slp_tsk((TMO)((ticks - 1) * 10)));
  return id;
}

static _Alignas(16) UINT s_dormant_stack[256];

static void dormant_entry(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
}

ID host_create_dormant_task(PRI itskpri, void *exinf) {
  ID id = tk_cre_tsk(&(T_CTSK){.exinf = exinf,
                               .tskatr = TA_HLNG | TA_USERBUF | s_ring,
                               .task = (FP)dormant_entry,
                               .itskpri = itskpri,
                               .stksz = sizeof(s_dormant_stack),
                               .bufptr = s_dormant_stack});
  TEST_ASSERT_GREATER_THAN(0, id);
  return id;
}

// The ready and the dormant task of a scene are the lowest, the running task is
// above them, and the sleeper, which host_sleep_for() makes, is above all.
enum { SCENE_RUNNING_PRIORITY = 6, SCENE_OTHER_PRIORITY = 9 };

host_scene_t host_build_scene(host_caller_t caller) {
  host_scene_t scene = {0};
  scene.dormant = host_create_dormant_task(SCENE_OTHER_PRIORITY, NULL);
  scene.ready = host_make_task(SCENE_OTHER_PRIORITY);
  scene.missing = CFN_MAX_TSKID;
  if (caller != HOST_CALLER_NONE) {
    scene.waiting = host_sleep_for(5);
    scene.running = host_make_task(SCENE_RUNNING_PRIORITY);
    host_set_current(scene.running);
  }
  return scene;
}

ID host_target_id(const host_scene_t *scene, host_target_t target, ID literal) {
  switch (target) {
  case HOST_TARGET_RUNNING:
    return scene->running;
  case HOST_TARGET_READY:
    return scene->ready;
  case HOST_TARGET_WAITING:
    return scene->waiting;
  case HOST_TARGET_DORMANT:
    return scene->dormant;
  case HOST_TARGET_MISSING:
    return scene->missing;
  case HOST_TARGET_LITERAL:
    break;
  }
  return literal;
}

void host_run_idle_task(void) {
  host_set_current(host_make_task(HOST_LOW_PRIORITY));
}

UINT host_next_random(UINT *state) {
  *state = *state * 1664525u + 1013904223u;
  return *state >> 8;
}

host_objects_t host_make_objects(void) {
  host_objects_t objects = {
      .semid = tk_cre_sem(
          &(T_CSEM){.exinf = 0, .sematr = TA_TFIFO, .isemcnt = 0, .maxsem = 1}),
      .flgid = tk_cre_flg(&(T_CFLG){.exinf = 0, .flgatr = TA_TFIFO}),
      .mbxid = tk_cre_mbx(&(T_CMBX){.exinf = 0, .mbxatr = TA_TFIFO}),
  };
  TEST_ASSERT_GREATER_THAN(0, objects.semid);
  TEST_ASSERT_GREATER_THAN(0, objects.flgid);
  TEST_ASSERT_GREATER_THAN(0, objects.mbxid);
  return objects;
}

void host_two_tasks_and_objects(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  host_make_task(HOST_HIGH_PRIORITY);
  host_make_objects();
}

ID host_create_semaphore(void) {
  ID semid = tk_cre_sem(
      &(T_CSEM){.exinf = 0, .sematr = TA_TFIFO, .isemcnt = 0, .maxsem = 1});
  TEST_ASSERT_GREATER_THAN(0, semid);
  return semid;
}

UINT host_count_creatable_objects(host_create_object_fn create, UINT max) {
  UINT created = 0;
  for (;;) {
    TEST_ASSERT_LESS_OR_EQUAL_UINT(max, created);
    ID id = create();
    if (id < 0) {
      TEST_ASSERT_EQUAL(E_LIMIT, id);
      return created;
    }
    ++created;
  }
}

static ID create_semaphore_for_count(void) {
  return tk_cre_sem(
      &(T_CSEM){.exinf = 0, .sematr = TA_TFIFO, .isemcnt = 0, .maxsem = 1});
}

UINT host_count_creatable_semaphores(void) {
  return host_count_creatable_objects(create_semaphore_for_count,
                                      CFN_MAX_SEMID);
}

static ID create_flag_for_count(void) {
  return tk_cre_flg(&(T_CFLG){.exinf = 0, .flgatr = TA_TFIFO});
}

UINT host_count_creatable_flags(void) {
  return host_count_creatable_objects(create_flag_for_count, CFN_MAX_FLGID);
}

host_context_t host_enter(BOOL in_isr, BOOL interrupts_off) {
  host_context_t context = {.interrupts_off = interrupts_off, .intsts = 0};
  if (interrupts_off) {
    DI(context.intsts);
  }
  tkmc_isr_depth = in_isr;
  return context;
}

void host_leave(host_context_t context) {
  tkmc_isr_depth = 0;
  if (context.interrupts_off) {
    EI(context.intsts);
  }
}

ER host_call_in_context(ER (*call)(ID), ID target, BOOL interrupts_off,
                        BOOL in_isr) {
  const host_context_t entered = host_enter(in_isr, interrupts_off);
  ER ercd = call(target);
  BOOL enabled = host_interrupts_enabled();
  BOOL still_in_isr = tkmc_in_isr();
  host_leave(entered);
  TEST_ASSERT_EQUAL(!interrupts_off, enabled);
  TEST_ASSERT_TRUE(host_interrupts_enabled());
  TEST_ASSERT_EQUAL(in_isr, still_in_isr);
  return ercd;
}

T_RTSK host_refer(ID tskid) {
  T_RTSK state;
  TEST_ASSERT_EQUAL(E_OK, tk_ref_tsk(tskid, &state));
  return state;
}

void host_tick(UINT ticks) {
  for (UINT i = 0; i < ticks; ++i) {
    host_mtime += HOST_TICK;
    tkmc_timer_handler();
  }
}

void host_set_current(ID tskid) {
  current = &tkmc_tcbs[tskid - 1];
  current->tskstat = TTS_RUN;
  next = current;
}

UINT host_write_count(INT port) {
  UINT count = 0;
  for (UINT i = 0; i < host_log_count; ++i) {
    if (host_log[i].is_write && host_log[i].port == port) {
      ++count;
    }
  }
  return count;
}

UINT host_access_count(INT port, BOOL is_write) {
  UINT count = 0;
  for (UINT i = 0; i < host_log_count; ++i) {
    count += host_log[i].port == port && host_log[i].is_write == is_write;
  }
  return count;
}

INT host_plic_priority_port(UINT src) {
  return PLIC_BASE_ADDRESS + PLIC_PRIORITY_OFFSET + 4 * src;
}

UINT host_handler_calls;
UINT host_handler_intno;

void host_counting_handler(UINT intno) {
  host_handler_intno = intno;
  host_handler_calls += 1;
}

const T_DINT host_counting_hlng = {.intatr = TA_HLNG,
                                   .inthdr = (FP)host_counting_handler};

UD host_last_write(INT port) {
  for (UINT i = host_log_count; i > 0; --i) {
    if (host_log[i - 1].is_write && host_log[i - 1].port == port) {
      return host_log[i - 1].value;
    }
  }
  TEST_FAIL_MESSAGE("no write to the port in the log");
  return 0;
}

void host_plic_set_enabled(UINT src, BOOL on) {
  if (src >= PLIC_SOURCE_COUNT) {
    return;
  }
  UW bit = 1u << (src % 32);
  s_plic_enable[src / 32] =
      on ? s_plic_enable[src / 32] | bit : s_plic_enable[src / 32] & ~bit;
}

BOOL host_plic_is_enabled(UINT src) {
  return src < PLIC_SOURCE_COUNT && plic_enabled(src);
}

BOOL host_plic_pending(UINT src) {
  if (src >= PLIC_SOURCE_COUNT) {
    return FALSE;
  }
  INT port = HOST_PLIC_PENDING_FIRST + 4 * (src / 32);
  return (in_w(port) & (1u << (src % 32))) != 0;
}

UINT host_plic_ignored_completions(void) { return s_plic_ignored_completions; }

void host_plic_raise(UINT src) {
  if (src == 0 || src >= PLIC_SOURCE_COUNT || s_plic_claimed[src]) {
    return;
  }
  s_plic_pending[src / 32] |= 1u << (src % 32);
}

UW host_plic_threshold(void) { return s_plic_threshold; }

void host_plic_set_threshold(UW value) { s_plic_threshold = value; }

// The highest value the threshold register held since host_reset(), and so
// whether the kernel ever raised it.
UW host_plic_threshold_highest(void) { return s_plic_threshold_highest; }

void host_plic_set_priority(UINT src, UW priority) {
  if (src < PLIC_SOURCE_COUNT) {
    s_plic_priority[src] = priority;
  }
}

INT host_plic_claim_port(void) { return HOST_PLIC_CLAIM; }
