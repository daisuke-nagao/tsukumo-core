/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The cost of the timer interrupt handler when it ends as many waits in one
// call as the kernel allows: every task but the idle task, CFN_MAX_TSKID - 1.
// The timer-cost suite stops at 29, because its runner and case task take two
// of the tasks; this suite has no runner and measures the worst cases of that
// suite again at the kernel's limit. See
// docs/developer/notes/timer-delay-budget.md.
//
// usermain makes CFN_MAX_TSKID - 2 children and waits itself, so that all 31
// tasks wait with limits one tick apart, the longest first (in two cases the
// shortest first, in one all the same), and all end in one call that comes
// late. The order matters: the handler scans the timer queue
// for the earliest deadline, and the scan costs most when the queue lists the
// waits latest first. The children sleep between the cases and usermain wakes
// them by number, so they begin their waits in that order every time; woken by
// a semaphore, they would queue in the order their last waits ended, the
// cheapest one. Nobody can make that call late while every task waits:
// the wrapper of the timer handler does, inside the trap, by spinning with
// interrupts off until the passed edges reach every limit, outside the window
// it counts.
//
// Four cases: tk_dly_tsk() waits; time-outs on a TA_CNT semaphore that
// nothing signals, which may cost a little more than the delays but no walk of
// the wait queue each (timer_cost.c); and time-outs of senders to a message
// buffer whose ring their messages never fit, twice. Longest first, the last
// time-out is of the first sender, and only it looks for messages behind it to
// send. Shortest first, every time-out is of the first sender and looks: the
// scan of the timer queue costs less in that order, the looks more
// (mbf_cost.c measures both orders with senders behind).
//
// Three more cases put the waits on a TA_FIRST semaphore (TA_TFIFO without
// TA_CNT), where every time-out calls the walk that serves the waiters behind
// it, which TA_CNT skips: the walk that stops at the head, because no request
// is covered; the walk that serves the next waiter, with limits shortest first;
// and the same with every limit equal, so that the order of the time-outs is
// the order of the queue alone. A waiter served by an earlier time-out leaves
// the timer queue in the middle of the call, which the scan must cope with.
//
// Without the runner there is no Unity: a failed TEST_ASSERT would only return.
// The suite checks by hand, prints `:FAIL:` and exits with 1 on a failure, and
// prints the marker the test registration waits for only when everything held.

#include <tk/tkernel.h>

#include "asm/rv32/address.h"
#include "cost.h"
#include "finish.h"
#include "putstring.h"
#include "runner.h"
#include "task.h"

extern tkmc_list_head tkmc_timer_queue;
extern void __real_tkmc_timer_handler(void);

enum {
  WAITS = CFN_MAX_TSKID - 1, // Every task but the idle task.
  CHILDREN = WAITS - 1,      // The waits besides usermain's.
  CHILD_PRIORITY = 2,        // Below usermain, so they wait after it.
  CHILD_STACK_WORDS = 128 * (sizeof(tkm_ureg) / sizeof(UW)),
  TICK_MS = 10,
  TICK_COUNTS = TICK_MS * TEST_MTIME_PER_MS,
  // The longest wait is WAITS * TICK_MS ms (usermain's, or shortest first the
  // last child's), and the others are one tick shorter each, or all as long:
  // the kernel counts a limit in ticks rounded up, plus one, so the longest
  // wait is LONGEST_TICKS ticks.
  LONGEST_TICKS = WAITS + 1,
  // The edges a call must find passed to end the longest wait: one more than
  // this many ticks late. The least lateness that ends all of them.
  LATE_TICKS = LONGEST_TICKS - 1,
  SEMAPHORE_EXTRA_INSTRUCTIONS = BUDGET_INSTRUCTIONS / 10,
  // A ring the message of a sender never fits: it needs 4 bytes more.
  SEND_RING_BYTES = 8,
  SEND_MESSAGE = SEND_RING_BYTES,
  // The semaphore of the serving cases begins with one unit for each odd
  // place, which asks 1; the even places ask WAITS, its maximum, which it
  // never holds because nothing signals it, so they time out.
  ODD_PLACES = WAITS / 2,
};
_Static_assert(CHILD_PRIORITY > 1, "usermain (priority 1) must wait first");

enum {
  CASE_DELAY,
  CASE_SEMAPHORE,
  CASE_SEND,
  CASE_SEND_SHORTEST_FIRST,
  CASE_FIRST_SEMAPHORE,
  CASE_FIRST_SEMAPHORE_SERVES,
  CASE_FIRST_SEMAPHORE_SERVES_ONE_LIMIT,
  CASES
};
static const char *const s_labels[CASES] = {
    "the most waits, one tick apart, as late as the longest",
    "semaphore waits one tick apart, as late as the longest",
    "message buffer send waits one tick apart, as late as the longest",
    "message buffer send waits one tick apart, shortest first, as late as the "
    "longest",
    "TA_FIRST semaphore waits one tick apart, as late as the longest",
    "TA_FIRST semaphore waits one tick apart, shortest first, the time-outs "
    "serving the waits behind them, as late as the longest",
    "TA_FIRST semaphore waits of one limit, the time-outs serving the waits "
    "behind them, as late as the longest"};

typedef struct {
  UW worst;            // Instructions of the late call.
  UINT edges;          // Tick edges that call found passed.
  UINT ended;          // Waits that call ended.
  BOOL one_tick;       // The waits began in one tick, as planned.
  BOOL began_in_order; // The waits began in the order of the places.
  BOOL triggered;      // The wrapper saw every task waiting.
  BOOL in_order;       // The children's waits ended in the expected order.
} record_t;

static record_t s_records[CASES];
static volatile UINT s_case;
static volatile BOOL s_armed;
static volatile UINT s_child_errors;
static ID s_main;
static ID s_children[CHILDREN];
static ID s_done;
static ID s_timed;
static ID s_mbf;
static ID s_first; // The TA_FIRST semaphore of the case that has one.
// The place in which each child left its wait among the children: 0 for the
// first. usermain has none, because it outranks them and so always runs first.
static UINT s_rank[WAITS];
static UINT s_next_rank;
// The same for the place in which each task began its wait, usermain included.
static UINT s_begin[WAITS];
static UINT s_next_begin;
static UB s_send_ring[SEND_RING_BYTES];
static UB s_send_message[SEND_MESSAGE];
static _Alignas(16) UW s_stacks[CHILDREN][CHILD_STACK_WORDS];

static UINT wait_of_the_case(void) {
  static const UINT waits_of[CASES] = {TTW_DLY, TTW_SEM, TTW_SMBF, TTW_SMBF,
                                       TTW_SEM, TTW_SEM, TTW_SEM};
  return waits_of[s_case];
}

static BOOL waits(ID id) {
  const volatile TCB *tcb = &tkmc_tcbs[id - 1];
  return tcb->tskstat == TTS_WAI && tcb->tskwait == wait_of_the_case();
}

static UINT waiting_tasks(void) {
  UINT waiting = waits(s_main) ? 1 : 0;
  for (UINT i = 0; i < CHILDREN; ++i) {
    waiting += waits(s_children[i]) ? 1 : 0;
  }
  return waiting;
}

// The limit of the wait at place 0 (usermain's) to WAITS - 1 (child i at place
// i): one tick apart, the longest first or the shortest first, or all the
// same. The longest is WAITS * TICK_MS ms in every case.
static UINT limit_ms_at(UINT place) {
  switch (s_case) {
  case CASE_SEND_SHORTEST_FIRST:
  case CASE_FIRST_SEMAPHORE_SERVES:
    return (place + 1) * TICK_MS;
  case CASE_FIRST_SEMAPHORE_SERVES_ONE_LIMIT:
    return WAITS * TICK_MS;
  default:
    return (WAITS - place) * TICK_MS;
  }
}

static BOOL serving_case(void) {
  return s_case == CASE_FIRST_SEMAPHORE_SERVES ||
         s_case == CASE_FIRST_SEMAPHORE_SERVES_ONE_LIMIT;
}

// Each wait has the ticks of its limit left: the waits began in one tick, as
// one that began after a tick edge would have a tick more.
static BOOL began_in_one_tick(void) {
  for (UINT place = 0; place < WAITS; ++place) {
    const ID id = place == 0 ? s_main : s_children[place - 1];
    if (tkmc_tcbs[id - 1].delay_ticks != limit_ms_at(place) / TICK_MS + 1) {
      return FALSE;
    }
  }
  return TRUE;
}

// usermain began its wait first, then child i at place i.
static BOOL began_in_order(void) {
  for (UINT place = 0; place < WAITS; ++place) {
    if (s_begin[place] != place) {
      return FALSE;
    }
  }
  return TRUE;
}

void __wrap_tkmc_timer_handler(void) {
  if (!s_armed || test_timer_queue_length() != WAITS) {
    __real_tkmc_timer_handler();
    return;
  }
  s_armed = FALSE;
  record_t *r = &s_records[s_case];
  r->triggered = TRUE;
  r->one_tick = began_in_one_tick();
  r->began_in_order = began_in_order();
  // Late: the pending interrupt is for the edge at the compare value, and the
  // spin goes on to an eighth of a tick past LATE_TICKS edges after it. Under
  // -icount the guest clock follows the instructions, so it is repeatable.
  const UW compare_before = in_w(TKM_BOARD_MTIMECMP_ADDRESS);
  const UW until = compare_before + LATE_TICKS * TICK_COUNTS + TICK_COUNTS / 8;
  while ((W)(test_mtime() - until) < 0) {
  }
  const UINT waiting_before = waiting_tasks();
  const UW before = test_instret();
  __real_tkmc_timer_handler();
  r->worst = test_instret() - before;
  r->edges = (in_w(TKM_BOARD_MTIMECMP_ADDRESS) - compare_before) / TICK_COUNTS;
  r->ended = waiting_before - waiting_tasks();
}

// The wait of the place: the even places of the serving cases ask for more
// units than the semaphore ever holds, so that they time out, and the odd ones
// ask for the one unit each that the time-out before them serves.
static ER timed_wait(UINT place) {
  const TMO ms = (TMO)limit_ms_at(place);
  s_begin[place] = __atomic_fetch_add(&s_next_begin, 1, __ATOMIC_SEQ_CST);
  switch (s_case) {
  case CASE_SEMAPHORE:
    return tk_wai_sem(s_timed, 1, ms);
  case CASE_FIRST_SEMAPHORE:
    return tk_wai_sem(s_first, 1, ms);
  case CASE_FIRST_SEMAPHORE_SERVES:
  case CASE_FIRST_SEMAPHORE_SERVES_ONE_LIMIT:
    return tk_wai_sem(s_first, place % 2 == 0 ? WAITS : 1, ms);
  case CASE_SEND:
  case CASE_SEND_SHORTEST_FIRST:
    return tk_snd_mbf(s_mbf, s_send_message, SEND_MESSAGE, ms);
  default:
    return tk_dly_tsk((RELTIM)ms);
  }
}

static ER expected_timed_result(UINT place) {
  if (s_case == CASE_DELAY || (serving_case() && place % 2 == 1)) {
    return E_OK;
  }
  return E_TMOUT;
}

// The waits end in the order of their deadlines, equal ones in the order of the
// timer queue, and a time-out readies the wait it serves right after itself.
// For the children (place 1 to CHILDREN) that is the reverse order of the
// places longest first, and the order of the places otherwise.
static UINT expected_rank(UINT place) {
  return limit_ms_at(1) > limit_ms_at(CHILDREN) ? CHILDREN - place : place - 1;
}

// Child i (1 to CHILDREN) waits limit_ms_at(i) ms.
static void child(INT index, void *exinf) {
  (void)exinf;
  for (UINT c = 0; c < CASES; ++c) {
    if (tk_slp_tsk(TMO_FEVR) != E_OK) {
      s_child_errors += 1;
    }
    if (timed_wait((UINT)index) != expected_timed_result((UINT)index)) {
      s_child_errors += 1;
    }
    // Right after the wait: the children run in the order their waits ended.
    s_rank[index] = __atomic_fetch_add(&s_next_rank, 1, __ATOMIC_SEQ_CST);
    tk_sig_sem(s_done, 1);
  }
  tk_exd_tsk();
}

static __attribute__((__noreturn__)) void fail(const char *what) {
  test_fail(":FAIL: timer-cost-max: ", what);
}

static void putdec(UW value) {
  char digits[11];
  UINT n = 0;
  do {
    digits[n++] = (char)('0' + value % 10);
    value /= 10;
  } while (value != 0);
  while (n > 0) {
    tkmc_putchar(digits[--n]);
  }
}

static void report(UINT c) {
  const record_t *r = &s_records[c];
  putstring("timer-cost-max: ");
  putstring(s_labels[c]);
  putstring(": ");
  putdec(r->ended);
  putstring(" waits ended in one call, which found ");
  putdec(r->edges);
  putstring(" tick edges passed and took ");
  putdec(r->worst);
  putstring(" of ");
  putdec(BUDGET_INSTRUCTIONS);
  putstring(" budgeted instructions\n");
}

// A semaphore of its own for each of these cases, deleted after the case: the
// serving cases leave it at count 0, and a left-over waiter or count would
// change the next case.
static void create_first_semaphore(void) {
  const BOOL serving = serving_case();
  s_first = tk_cre_sem(&(T_CSEM){.exinf = 0,
                                 .sematr = TA_TFIFO | TA_FIRST,
                                 .isemcnt = serving ? ODD_PLACES : 0,
                                 .maxsem = serving ? WAITS : 1});
  if (s_first <= 0) {
    fail("a TA_FIRST semaphore could not be created");
  }
}

static void measure(UINT c) {
  s_case = c;
  s_records[c] = (record_t){0};
  s_next_rank = 0;
  s_next_begin = 0;
  // Numbers no task takes, so that a task that never records one fails.
  for (UINT i = 0; i < WAITS; ++i) {
    s_rank[i] = WAITS;
    s_begin[i] = WAITS;
  }
  const BOOL first_semaphore = c >= CASE_FIRST_SEMAPHORE;
  if (first_semaphore) {
    create_first_semaphore();
  }
  // Start on a tick edge, so that the burst of waits fits in the tick that
  // follows. The children go to sleep meanwhile.
  if (tk_dly_tsk(1) != E_OK) {
    fail("the delay to the tick edge failed");
  }
  s_armed = TRUE;
  // By number: the children become ready, and begin their waits once usermain
  // blocks, in this order.
  for (UINT i = 0; i < CHILDREN; ++i) {
    if (tk_wup_tsk(s_children[i]) != E_OK) {
      fail("a child could not be woken");
    }
  }
  // usermain begins first; the children follow as soon as it blocks.
  if (timed_wait(0) != expected_timed_result(0)) {
    fail("usermain's own wait ended with the wrong result");
  }
  s_armed = FALSE;
  if (tk_wai_sem(s_done, CHILDREN, TMO_FEVR) != E_OK) {
    fail("the children did not all report back");
  }
  BOOL ordered = TRUE;
  for (UINT i = 1; i < WAITS; ++i) {
    ordered = ordered && s_rank[i] == expected_rank(i);
  }
  s_records[c].in_order = ordered;
  if (first_semaphore && tk_del_sem(s_first) != E_OK) {
    fail("a TA_FIRST semaphore could not be deleted");
  }
}

// Release the setup packets before the deepest timed wait on the initial stack.
static void prepare_waits(void) {
  s_main = current->tskid;
  s_done = tk_cre_sem(&(T_CSEM){
      .exinf = 0, .sematr = TA_TFIFO, .isemcnt = 0, .maxsem = CHILDREN});
  // Nothing signals it: its waits end by time-out.
  s_timed = tk_cre_sem(&(T_CSEM){
      .exinf = 0, .sematr = TA_TFIFO | TA_CNT, .isemcnt = 0, .maxsem = 1});
  if (s_done <= 0 || s_timed <= 0) {
    fail("a semaphore could not be created");
  }
  s_mbf = tk_cre_mbf(&(T_CMBF){.mbfatr = TA_TFIFO | TA_USERBUF,
                               .bufsz = SEND_RING_BYTES,
                               .maxmsz = SEND_MESSAGE,
                               .bufptr = s_send_ring});
  if (s_mbf <= 0) {
    fail("the message buffer could not be created");
  }
  T_CTSK packet = {.exinf = NULL,
                   .tskatr = TA_HLNG | TA_USERBUF,
                   .task = (FP)child,
                   .itskpri = CHILD_PRIORITY,
                   .stksz = sizeof(s_stacks[0])};
  for (UINT i = 0; i < CHILDREN; ++i) {
    packet.bufptr = s_stacks[i];
    s_children[i] = tk_cre_tsk(&packet);
    if (s_children[i] <= 0 || tk_sta_tsk(s_children[i], (INT)(i + 1)) != E_OK) {
      fail("a child could not be made");
    }
  }
  // The kernel is at its limit: no task is left to make. The packet is a valid
  // one (a refusal for the packet would not be E_LIMIT), and a refused call
  // does not touch the stack it names.
  packet.bufptr = s_stacks[0];
  if (tk_cre_tsk(&packet) != E_LIMIT) {
    fail("a task was left to make: the waits are not the kernel's most");
  }
}

void usermain(int a0) {
  (void)a0;
  prepare_waits();

  // Each report as soon as its case has run, and every report before any
  // judgement, so that a failure leaves the counts there are.
  for (UINT c = 0; c < CASES; ++c) {
    measure(c);
    report(c);
  }
  if (s_child_errors != 0) {
    fail("a child's wait ended with the wrong result");
  }
  for (UINT c = 0; c < CASES; ++c) {
    const record_t *r = &s_records[c];
    if (!r->triggered) {
      fail("no timer call found every task waiting");
    }
    if (!r->one_tick) {
      fail("the waits did not begin in one tick, as planned");
    }
    if (!r->began_in_order) {
      fail("the waits did not begin in the planned order");
    }
    if (r->worst == 0) {
      fail("minstret does not count");
    }
    if (r->edges != LATE_TICKS + 1) {
      fail("the call was not as late as planned");
    }
    if (r->ended != WAITS) {
      fail("the late call did not end every wait");
    }
    if (r->worst > BUDGET_INSTRUCTIONS) {
      fail("the timer handler took more instructions than its budget");
    }
    if (!r->in_order) {
      fail("the waits did not end in the expected order");
    }
  }
  if (s_records[CASE_SEMAPHORE].worst >
      s_records[CASE_DELAY].worst + SEMAPHORE_EXTRA_INSTRUCTIONS) {
    fail("time-outs on a TA_CNT semaphore cost more than the same delays");
  }
  putstring("TIMER COST MAX OK\n");
  test_exit(0);
}
