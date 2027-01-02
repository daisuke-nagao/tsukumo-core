/*
 * SPDX-FileCopyrightText: 2025 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// clang-format off
#include <tk/dbgspt.h>
#include <tk/tkernel.h>
// clang-format on
#include "timer.h"
#include "alarm.h"
#include "asm/rv32/address.h"
#include "context.h"
#include "cyclic.h"
#include "dispatch.h"
#include "list.h"
#include "task.h"

/* The tasks that wait with a time limit, the one with the fewest ticks left
 * (delay_ticks) first, and those with as many in the order in which their waits
 * began.
 */
tkmc_list_head tkmc_timer_queue;

/* One kernel tick (10 ms) in machine timer counts */
_Static_assert(TKM_BOARD_MTIME_FREQUENCY >= 100 &&
                   TKM_BOARD_MTIME_FREQUENCY % 100 == 0,
               "the mtime frequency must be a positive multiple of 100 Hz");
enum { TICK_COUNTS = TKM_BOARD_MTIME_FREQUENCY / 100 };

/* Static variable to store the next timer compare value */
static UD s_mtimecmp;

/*
 * The UTC clock (see tk_get_utc()). Touched only with interrupts disabled or
 * in the timer handler.
 * - s_tick: ticks the handler has counted since the timer started.
 * - s_utc_base: the last value set, in whole ms (0 to 2^63 - 1).
 * - s_utc_base_us: the part of a ms that a set in us had below the ms (0 to
 *   999). A tick adds whole ms, so it never carries into s_utc_base.
 * - s_utc_base_tick: the tick count, pending ticks included, at that set.
 */
static UD s_tick;
static UD s_utc_base;
static UW s_utc_base_us;
static UD s_utc_base_tick;

#define UTC_MAX ((UD)0x7fffffffffffffffu)

/* The TRON time of a moment is its UTC time minus this: the ms from
 * 1970-01-01 to 1985-01-01, which is 15 years with 4 leap days.
 */
#define TRON_EPOCH_MS ((UD)(15 * 365 + 4) * 24 * 60 * 60 * 1000)
#define TRON_EPOCH_US (TRON_EPOCH_MS * 1000)

/* The most whole ms that the us clock can hold: it reads as far as INT64_MAX
 * us.
 */
#define US_CLOCK_MAX_MS ((D)(__INT64_MAX__ / 1000))

UD tkmc_read_mtime(void) {
  UW high, low, next_high;
  do {
    high = in_w(TKM_BOARD_MTIME_ADDRESS + 4);
    low = in_w(TKM_BOARD_MTIME_ADDRESS);
    next_high = in_w(TKM_BOARD_MTIME_ADDRESS + 4);
  } while (high != next_high);
  return ((UD)high << 32) | low;
}

static void write_mtimecmp(UD value) {
  // Keep the intermediate RV32 comparand from falling below either endpoint.
  out_w(TKM_BOARD_MTIMECMP_ADDRESS, 0xffffffffu);
  out_w(TKM_BOARD_MTIMECMP_ADDRESS + 4, (UW)(value >> 32));
  out_w(TKM_BOARD_MTIMECMP_ADDRESS, (UW)value);
}

/* A compare value and the machine-time sample that it was moved past. One
 * struct, because a second pointer argument takes 16 bytes of stack in an
 * unoptimized build, at the deepest point of a timed wait, where the initial
 * task has few bytes left.
 */
typedef struct {
  UD mtimecmp;
  UD mtime;
} timer_sample_t;

/*
 * Count elapsed tick edges from one machine-time sample, move s->mtimecmp to
 * the first edge ahead of it, and give the sample in s->mtime, which is always
 * below s->mtimecmp. Time arriving after the sample is handled by the next
 * interrupt.
 */
static UINT pass_elapsed_periods(timer_sample_t *s) {
  UINT periods = 0;
  UD mtime = tkmc_read_mtime();
  UD next_mtimecmp = s->mtimecmp;
  if (mtime > ~(UD)0 - TICK_COUNTS) {
    while (mtime >= next_mtimecmp) {
      next_mtimecmp += TICK_COUNTS;
      periods += 1;
      mtime = tkmc_read_mtime();
    }
  } else {
    while (mtime >= next_mtimecmp) {
      next_mtimecmp += TICK_COUNTS;
      /* Keep the induction variable opaque to avoid 64-bit division; see
       * docs/developer/notes/rv32-64-bit-division-runtime.md.
       */
      asm volatile("" : "+r"(next_mtimecmp));
      periods += 1;
    }
  }
  s->mtimecmp = next_mtimecmp;
  s->mtime = mtime;
  return periods;
}

void tkmc_init_timer(void) { tkmc_init_list_head(&tkmc_timer_queue); }

/*
 * Start the system timer.
 * - Sets the tick count and the UTC clock to 0.
 * - Sets the compare value one tick ahead of the machine time.
 * The timer queue is set up earlier, by tkmc_init_timer().
 */
void tkmc_start_timer(void) {
  UD mtimecmp = tkmc_read_mtime();
  mtimecmp += TICK_COUNTS; // Set the initial timer compare value
  s_mtimecmp = mtimecmp;
  s_tick = 0;
  s_utc_base = 0;
  s_utc_base_us = 0;
  s_utc_base_tick = 0;
  tkmc_compiler_barrier();
  write_mtimecmp(mtimecmp);
}

/*
 * Defaults of the calls that the timer handler makes into the cyclic and alarm
 * handler modules. A module is linked only when the application calls one of
 * its APIs (see tkmc_init_flgcb() in start.c), and these weak definitions let
 * timer.c refer to them without linking the module: when the module is linked,
 * its strong definition replaces the default here. Without the module, no
 * handler of its kind exists, so the call has nothing to do.
 *
 * Do not make these definitions strong, or move them out of this file: a
 * default in another object file is itself taken out of the library, in an
 * order that decides which definition the linker keeps.
 */
__attribute__((weak)) void tkmc_run_cyclic_handlers(UD now_us) { (void)now_us; }
__attribute__((weak)) void tkmc_run_alarm_handlers(UD now_us) { (void)now_us; }

/*
 * Timer interrupt handler.
 * - Counts the tick edges that have passed since the last compare value, and
 *   sets the compare value to the next edge ahead. An interrupt that came late
 *   counts every edge it missed.
 * - Takes that count off the wait of every task on the timer queue, and ends
 *   the wait of each task whose wait it reaches (see tkmc_complete_wait()).
 * - Then calls the cyclic handlers that are due (see cyclic.h), and after them
 *   the alarm handlers that are due (see alarm.h). The time of the handlers,
 *   and of the calls that a late interrupt or a cycle shorter than a tick
 *   makes, is outside the instruction budget of this handler.
 * - Does nothing if no edge has passed, as for the extra interrupt that can
 *   come when MTIP is cleared late after a compare write.
 */
void tkmc_timer_handler(void) {
  timer_sample_t sample;
  sample.mtimecmp = s_mtimecmp;
  UINT periods = pass_elapsed_periods(&sample);
  if (periods == 0) {
    return;
  }
  s_tick += periods;
  s_mtimecmp = sample.mtimecmp;
  tkmc_compiler_barrier();
  write_mtimecmp(sample.mtimecmp);

  /* Complete waits in deadline order before aging the survivors: an earlier
   * timeout can hand semaphore units, the room of a message buffer or the free
   * memory of a variable-size pool to a waiter with a later deadline. That
   * takes the waiter off the timer queue, so look at the head again after each
   * completion instead of keeping the next entry. The qemu-timer-cost suites
   * hold the handler to its instruction budget, up to the 31 waits the kernel
   * allows, including time-outs on TA_FIRST semaphores that walk the wait
   * queue, and the qemu-mutex-cost suite with the walk of the holders that a
   * mutex time-out repeats (see docs/developer/notes/timer-delay-budget.md).
   * A time-out of the first sender of a message buffer also copies the
   * messages behind it into the ring, so the call grows with those bytes too,
   * which only the ring bounds. A time-out of the first waiter of a
   * variable-size memory pool looks for memory for each waiter it serves. With
   * TKM_MPL_BEST_FIT that is a walk of the areas of the pool, which only the
   * size of the pool bounds, and no suite measures it.
   */
  BOOL ended = FALSE;
  while (!tkmc_list_empty(&tkmc_timer_queue)) {
    TCB *first = tkmc_list_first_entry(&tkmc_timer_queue, TCB, head);
    if (first->delay_ticks > periods) {
      break;
    }
    tkmc_complete_wait(first, E_TMOUT);
    ended = TRUE;
  }
  TCB *tcb;
  tkmc_list_for_each_entry(tcb, &tkmc_timer_queue, head) {
    tcb->delay_ticks -= periods;
  }
  if (ended) {
    tkmc_dispatch_if_needed();
  }
  const UD now_us = s_tick * TKMC_TICK_US;
  tkmc_run_cyclic_handlers(now_us);
  tkmc_run_alarm_handlers(now_us);
}

/*
 * Put a task on the timer queue behind the waits that end no later. The search
 * goes from the end of the queue, so a wait that ends last costs the least, and
 * one that ends first passes every other wait (at most CFN_MAX_TSKID - 2).
 * Kept out of tkmc_schedule_timer(): in an unoptimized build its variables
 * would stay on the stack during the deepest calls of a wait, and the 512 bytes
 * of the initial task (see start.c) have no room for them.
 */
static void enqueue_by_deadline(TCB *tcb) {
  tkmc_list_head *at = tkmc_timer_queue.prev;
  while (at != &tkmc_timer_queue &&
         tkmc_list_entry(at, TCB, head)->delay_ticks > tcb->delay_ticks) {
    at = at->prev;
  }
  tkmc_list_add(&tcb->head, at);
}

/*
 * Move a task to the timer queue.
 * - Sets the task's state to TTS_WAI.
 * - Adds the task to the timer queue with the specified tick count.
 *
 * Parameters:
 * - tcb: Pointer to the Task Control Block (TCB) of the task.
 * - delay_ticks: Number of ticks until the wait of the task ends.
 * - tskwait, wid, objatr: As for tkmc_start_wait().
 *
 * Interrupts must be disabled. Edges that have passed while the timer interrupt
 * is pending are added to the count: the handler takes them off every waiting
 * task when it runs, and they came before this wait began.
 */
void tkmc_schedule_timer(TCB *tcb, UD delay_ticks, UINT tskwait, ID wid,
                         ATR objatr) {
  timer_sample_t sample;
  sample.mtimecmp = s_mtimecmp;
  tcb->tskstat = TTS_WAI;
  tcb->tskwait = tskwait;
  tcb->wid = wid;
  tcb->nodiswai = (objatr & TA_NODISWAI) != 0;
  tcb->delay_ticks = delay_ticks + pass_elapsed_periods(&sample);
  tkmc_list_del(&tcb->head);
  enqueue_by_deadline(tcb);

  /* Update the next task to be scheduled */
  next = tkmc_get_highest_priority_task();
  dispatch();
}

// See timer.h. Not inline: one copy of the code is smaller than a copy at each
// caller.
void tkmc_start_wait(D tmout, UINT tskwait, ID wid, ATR objatr) {
  TCB *tcb = current;
  if (tmout > 0) {
    tkmc_schedule_timer(tcb, (UD)tmout, tskwait, wid, objatr);
  } else {
    tcb->tskstat = TTS_WAI;
    tcb->tskwait = tskwait;
    tcb->wid = wid;
    tcb->nodiswai = (objatr & TA_NODISWAI) != 0;
    tcb->delay_ticks = 0;
    tkmc_list_del(&tcb->head);
    tkmc_init_list_head(&tcb->head);
    next = tkmc_get_highest_priority_task();
    dispatch();
  }
}

UD tkmc_divide(UD dividend, UW divisor, UW *remainder) {
  UW high_quotient = (UW)(dividend >> 32) / divisor;
  UD rest = (UW)(dividend >> 32) % divisor;
  UW low = (UW)dividend;
  UW low_quotient = 0;
  // Long division of the low word, a bit at a time: rest stays below divisor,
  // so it fits in 33 bits before the subtraction.
  for (int bit = 31; bit >= 0; --bit) {
    rest = (rest << 1) | ((low >> bit) & 1);
    low_quotient <<= 1;
    if (rest >= divisor) {
      rest -= divisor;
      low_quotient |= 1;
    }
  }
  if (remainder != NULL) {
    *remainder = (UW)rest;
  }
  return ((UD)high_quotient << 32) | low_quotient;
}

UD tkmc_us_to_ms(UD us, UD max_ms) {
  if (us > max_ms * 1000) {
    return max_ms;
  }
  UW rest;
  UD ms = tkmc_divide(us, 1000, &rest);
  return ms + (rest != 0);
}

// Divide before rounding so even the largest unsigned delay fits.
static UD delay_ticks_u(UD us) {
  if (us == 0) {
    return 0;
  }
  UW rest;
  const UD ticks = tkmc_divide(us, TKMC_TICK_US, &rest);
  return ticks + (rest != 0) + 1;
}

D tkmc_timeout_ticks_u(TMO_U us) {
  return us > 0 ? (D)delay_ticks_u((UD)us) : us;
}

static ER delay_ticks(UD dlytm) {
  UINT intsts;
  DI(intsts);
  if (!tkmc_can_block(intsts)) {
    EI(intsts);
    return E_CTX;
  }
  if (tkmc_wait_disabled(current, TTW_DLY, 0)) {
    EI(intsts);
    return E_DISWAI;
  }
  if (dlytm == 0) {
    EI(intsts);
    return E_OK;
  }

  /* Move the task to the timer queue with the specified timeout */
  tkmc_schedule_timer(current, dlytm, TTW_DLY, 0, 0);
  EI(intsts);
  // wait to be awaken
  DI(intsts);
  ER ercd = tkmc_take_wakeup_cause(current);
  EI(intsts);
  if (ercd == E_TMOUT) {
    ercd = E_OK;
  }
  return ercd;
}

static ER slp_tsk_ticks(D tmout) {
  if (tmout < TMO_FEVR) {
    return E_PAR;
  }

  UINT intsts;
  ER ercd = E_OK;
  DI(intsts);
  if (!tkmc_can_block(intsts)) {
    EI(intsts);
    return E_CTX;
  }
  if (tkmc_wait_disabled(current, TTW_SLP, 0)) {
    EI(intsts);
    return E_DISWAI;
  }
  if (current->wupcnt > 0) {
    current->wupcnt -= 1;
    ercd = E_OK;
    EI(intsts);
    return ercd;
  } else {
    if (tmout == TMO_POL) {
      EI(intsts);
      return E_TMOUT;
    }
    tkmc_start_wait(tmout, TTW_SLP, 0, 0);
    EI(intsts);
    // wait to be awaken
    DI(intsts);
    ercd = tkmc_take_wakeup_cause(current);
    EI(intsts);
  }

  return ercd;
}

/*
 * Put the current task to sleep until it is woken up or tmout runs out.
 * A queued wakeup request, if any, is used up instead of sleeping, one per
 * call; nothing else in the kernel uses one up.
 *
 * Parameters:
 * - tmout: TMO_POL, TMO_FEVR, or a time limit of 1 to INT_MAX ms (about 24.9
 *   days). A time limit is counted in 10 ms ticks: rounded up, plus one tick,
 *   since the first tick comes at any time after the sleep begins. The other
 *   wait calls count theirs the same way.
 *
 * Returns:
 * - E_OK if the task was woken up or a wakeup request was queued.
 * - E_TMOUT if tmout ran out, or at once for TMO_POL without a queued wakeup.
 * - E_PAR if tmout is below TMO_FEVR.
 * - E_CTX if interrupts or dispatch are disabled, no current task exists, or
 *   execution is in an ISR, even when a wakeup is queued. Nothing is changed.
 *   ISR state is recorded by the trap entry independently of MIE, so it also
 *   holds in a handler that has turned interrupts on.
 * - E_DISWAI if the caller disabled TTW_SLP with tk_dis_wai(), even when a
 *   wakeup is queued, and even for TMO_POL. The check follows E_PAR and E_CTX,
 *   and nothing is changed: the queued wakeup stays. A sleep that tk_dis_wai()
 *   ends returns E_DISWAI too.
 */
ER tk_slp_tsk(TMO tmout) { return slp_tsk_ticks(tkmc_timeout_ticks(tmout)); }

/*
 * Delay the current task for a specified timeout.
 * - Moves the current task to the timer queue if the timeout is non-zero.
 * - Returns at once and changes nothing if it is zero, as the reference
 *   implementation does: it waits only for a positive delay.
 *
 * Not done: a yield to the tasks of the same priority for a zero delay. The
 * reference implementation does not make one, and the kernel follows it in
 * details the specification leaves open.
 *
 * Parameters:
 * - dlytm: 0, or a delay of 1 to UINT_MAX ms (about 49.7 days), counted as in
 *   tk_slp_tsk(). RELTIM is unsigned, so there is no invalid value.
 *
 * Returns:
 * - E_OK when the delay has passed.
 * - E_RLWAI if tk_rel_wai() ended the delay early.
 * - E_CTX if interrupts or dispatch are disabled, no current task exists, or
 *   execution is in an ISR, even for dlytm == 0. Nothing is changed. See
 *   tk_slp_tsk().
 * - E_DISWAI if the caller disabled TTW_DLY with tk_dis_wai(), even for
 *   dlytm == 0. The check follows E_CTX, and nothing is changed. A delay that
 *   tk_dis_wai() ends returns E_DISWAI too.
 */
ER tk_dly_tsk(RELTIM dlytm) {
  return delay_ticks(dlytm == 0 ? 0 : tkmc_ms_to_ticks(dlytm));
}

ER tk_dly_tsk_u(RELTIM_U dlytm_u) {
  return delay_ticks(delay_ticks_u(dlytm_u));
}

/**
 * @brief tk_slp_tsk() with a time limit in microseconds; see
 * tkmc_timeout_ticks_u().
 */
ER tk_slp_tsk_u(TMO_U tmout_u) {
  return slp_tsk_ticks(tkmc_timeout_ticks_u(tmout_u));
}

/*
 * The ticks since the timer started, pending ones included. Interrupts must be
 * disabled.
 *
 * The pending ticks are counted from a local copy of the compare value: a set
 * of the UTC clock before a late interrupt must not have those ticks added
 * again, and consuming them here would make the handler miss them.
 */
static UD ticks_now(void) {
  timer_sample_t sample;
  sample.mtimecmp = s_mtimecmp;
  return s_tick + pass_elapsed_periods(&sample);
}

UD tkmc_now_us(void) { return ticks_now() * TKMC_TICK_US; }

/*
 * The clock in ms, less epoch_ms: base plus elapsed ticks of 10 ms, stopped at
 * UTC_MAX. A time before the epoch wraps to its two's complement.
 */
static UD clock_ms(UD elapsed, UD base, UD epoch_ms) {
  // No 64 bit division: the kernel does not link the library for it.
  UD value = UTC_MAX;
  if (elapsed <= UTC_MAX / 10 && elapsed * 10 <= UTC_MAX - base) {
    value = base + elapsed * 10;
  }
  return value - epoch_ms;
}

/*
 * Whether the clock in ms, base plus elapsed ticks of 10 ms, is in the last
 * tick before UTC_MAX or past it, where the time stops. Then the offset of a
 * td_get call does not hold the phase of the tick: the time plus the offset
 * would pass UTC_MAX, and go back when the clock reaches it.
 */
static BOOL ms_clock_in_last_tick(UD elapsed, UD base) {
  return base > UTC_MAX - 10 || elapsed > UTC_MAX / 10 ||
         elapsed * 10 > UTC_MAX - 10 - base;
}

static UD ticks_and_phase(UW *counts);

// The ns that counts of the machine timer last, rounded down, for the offset of
// the clock calls. counts is less than one tick, so the ns fit 32 bits. Only at
// a frequency that does not divide 10^9 is a count not a whole number of ns,
// and the division needed.
static UW counts_to_ns(UW counts) {
  if (1000000000u % TKM_BOARD_MTIME_FREQUENCY == 0) {
    return counts * (UW)(1000000000u / TKM_BOARD_MTIME_FREQUENCY);
  }
  return (UW)tkmc_divide((UD)counts * 1000000000u, TKM_BOARD_MTIME_FREQUENCY,
                         NULL);
}

/*
 * Read the UTC clock if utc is TRUE, or the operating time otherwise, less
 * epoch_ms, for tk_get_utc(), tk_get_tim() and tk_get_otm(), which share their
 * parameters and returns, and for td_get_utc(), td_get_tim() and td_get_otm(),
 * which also give the ns since the last tick edge in *ofs (if not NULL) and
 * work from an ISR and before the first task (isr_ok).
 */
static ER read_ms_clock(SYSTIM *pk_tim, UW *ofs, BOOL utc, UD epoch_ms,
                        BOOL isr_ok) {
  if (pk_tim == NULL) {
    return E_PAR;
  }

  UINT intsts;
  DI(intsts);
  if (!isr_ok && (current == NULL || tkmc_in_isr())) {
    EI(intsts);
    return E_CTX;
  }
  UW counts = 0;
  UD elapsed = ofs != NULL ? ticks_and_phase(&counts) : ticks_now();
  UD base = 0;
  UW base_us = 0;
  if (utc) {
    elapsed -= s_utc_base_tick;
    base = s_utc_base;
    base_us = s_utc_base_us;
  }
  EI(intsts);

  const UD value = clock_ms(elapsed, base, epoch_ms);
  pk_tim->hi = (W)(value >> 32);
  pk_tim->lo = (UW)value;
  // The part of a ms that tk_set_utc_u() sets is not in the ms time, so it is
  // in the offset: the time is tim plus ofs.
  if (ofs != NULL) {
    *ofs = (ms_clock_in_last_tick(elapsed, base) ? 0 : counts_to_ns(counts)) +
           base_us * 1000;
  }
  return E_OK;
}

/*
 * The UTC clock in ms, as set by tk_set_utc() plus the time since then. The
 * kernel counts it in ticks, so it starts at 0 when the timer starts and
 * advances in steps of 10 ms, including before the first set. Ticks whose
 * timer interrupt is still pending are counted. A wait is not affected by the
 * clock.
 *
 * Parameters:
 * - pk_tim: where to write the clock, as {hi, lo}: the high 32 bits and low
 *   32 bits of the ms count. The clock stops at 2^63 - 1 ms (saturates), which
 *   a time that large does not reach in practice.
 *
 * Returns:
 * - E_OK on success. Interrupts are as the caller had them, so a caller with
 *   interrupts disabled may call it.
 * - E_PAR if pk_tim is NULL.
 * - E_CTX if no current task exists or execution is in an ISR. Nothing is
 *   changed and *pk_tim is not written.
 */
ER tk_get_utc(SYSTIM *pk_tim) {
  return read_ms_clock(pk_tim, NULL, TRUE, 0, FALSE);
}

/*
 * The UTC clock (see tk_get_utc()) in ms since 1985-01-01 00:00:00, the origin
 * of the TRON representation: 473385600000 ms less than tk_get_utc(). It is
 * negative, as the two's complement across hi and lo, while the clock reads a
 * time before 1985, which includes the time before the first tk_set_utc().
 *
 * Parameters:
 * - pk_tim: where to write the time, as {hi, lo}: the high 32 bits (signed) and
 *   low 32 bits of the ms count.
 *
 * Returns:
 * - E_OK on success. Interrupts are as the caller had them, so a caller with
 *   interrupts disabled may call it.
 * - E_PAR if pk_tim is NULL.
 * - E_CTX if no current task exists or execution is in an ISR. Nothing is
 *   changed and *pk_tim is not written.
 */
ER tk_get_tim(SYSTIM *pk_tim) {
  return read_ms_clock(pk_tim, NULL, TRUE, TRON_EPOCH_MS, FALSE);
}

/*
 * The operating time in ms: 0 when the timer starts, then 10 ms more at each
 * tick, ticks whose timer interrupt is still pending included, as for
 * tk_get_utc(). tk_set_utc() never moves it.
 *
 * Parameters:
 * - pk_tim: where to write the operating time, as {hi, lo}: the high 32 bits
 *   and low 32 bits of the ms count.
 *
 * Returns:
 * - E_OK on success. Interrupts are as the caller had them, so a caller with
 *   interrupts disabled may call it.
 * - E_PAR if pk_tim is NULL.
 * - E_CTX if no current task exists or execution is in an ISR. Nothing is
 *   changed and *pk_tim is not written.
 */
ER tk_get_otm(SYSTIM *pk_tim) {
  return read_ms_clock(pk_tim, NULL, FALSE, 0, FALSE);
}

/*
 * Set the UTC clock to pk_tim plus epoch_ms, for tk_set_utc() and tk_set_tim(),
 * which share their parameters and returns.
 */
static ER set_utc_clock(CONST SYSTIM *pk_tim, UD epoch_ms) {
  if (pk_tim == NULL) {
    return E_PAR;
  }
  const SYSTIM time = *pk_tim;
  if (time.hi < 0) {
    return E_PAR;
  }
  const UD value = ((UD)(UW)time.hi << 32) | time.lo;
  if (value > UTC_MAX - epoch_ms) {
    return E_PAR;
  }

  UINT intsts;
  DI(intsts);
  if (current == NULL || tkmc_in_isr()) {
    EI(intsts);
    return E_CTX;
  }
  s_utc_base_tick = ticks_now();
  s_utc_base = value + epoch_ms;
  s_utc_base_us = 0;
  EI(intsts);
  return E_OK;
}

/*
 * Set the UTC clock to pk_tim, in ms. The clock counts on from the moment of
 * the call in steps of 10 ms; see tk_get_utc(). A wait is not affected.
 *
 * Parameters:
 * - pk_tim: the new time, {hi, lo}: the high 32 bits (0 or more) and low 32
 *   bits of the ms count, 0 to 2^63 - 1. It is read once.
 *
 * Returns:
 * - E_OK on success. Interrupts are as the caller had them.
 * - E_PAR if pk_tim is NULL or its hi is negative.
 * - E_CTX if no current task exists or execution is in an ISR. Nothing is
 *   changed.
 */
ER tk_set_utc(CONST SYSTIM *pk_tim) { return set_utc_clock(pk_tim, 0); }

/*
 * Set the UTC clock to a time in ms since 1985-01-01 00:00:00, the origin of
 * the TRON representation, so that tk_get_utc() reads 473385600000 ms more than
 * pk_tim. Otherwise as tk_set_utc().
 *
 * Parameters:
 * - pk_tim: the new time, {hi, lo}: the high 32 bits (0 or more) and low 32
 *   bits of the ms count, 0 to 2^63 - 1 - 473385600000, the last time that the
 *   clock can hold. It is read once. A time before 1985 is negative, so only
 *   tk_set_utc() sets the years from 1970 to 1985.
 *
 * Returns:
 * - E_OK on success. Interrupts are as the caller had them.
 * - E_PAR if pk_tim is NULL, its hi is negative, or the time is past the end of
 *   the range above.
 * - E_CTX if no current task exists or execution is in an ISR. Nothing is
 *   changed.
 */
ER tk_set_tim(CONST SYSTIM *pk_tim) {
  return set_utc_clock(pk_tim, TRON_EPOCH_MS);
}

/*
 * The tick count as ticks_now() counts it, and the machine time since the last
 * tick edge, in timer counts, in *counts (less than one tick). Both are of one
 * sample of the machine time. Interrupts must be disabled.
 */
static UD ticks_and_phase(UW *counts) {
  timer_sample_t sample;
  sample.mtimecmp = s_mtimecmp;
  const UD ticks = s_tick + pass_elapsed_periods(&sample);
  *counts = (UW)(sample.mtime - (sample.mtimecmp - TICK_COUNTS));
  return ticks;
}

/*
 * Read the UTC clock if utc is TRUE, or the operating time otherwise, less
 * epoch_ms, in us, for tk_get_utc_u(), tk_get_tim_u() and tk_get_otm_u(), and
 * for the td_get calls, which set isr_ok. The UTC clock and the operating time
 * stop at INT64_MAX us, where the ms clock goes on, and the TRON time stops
 * with the UTC clock.
 */
static ER read_us_clock(SYSTIM_U *tim_u, UW *ofs, BOOL utc, UD epoch_ms,
                        BOOL isr_ok) {
  if (tim_u == NULL) {
    return E_PAR;
  }

  UINT intsts;
  DI(intsts);
  if (!isr_ok && (current == NULL || tkmc_in_isr())) {
    EI(intsts);
    return E_CTX;
  }
  UW counts = 0;
  UD elapsed = ofs != NULL ? ticks_and_phase(&counts) : ticks_now();
  UD base = 0;
  UW base_us = 0;
  if (utc) {
    elapsed -= s_utc_base_tick;
    base = s_utc_base;
    base_us = s_utc_base_us;
  }
  EI(intsts);

  // The clock stops on the UTC scale, before the epoch is taken off, as the ms
  // clock does, so that the TRON time stops together with the UTC time.
  const D ms = (D)clock_ms(elapsed, base, 0);
  SYSTIM_U us = __INT64_MAX__;
  // In the last tick before the limit, and past it, the offset stays 0: the
  // time stops at the limit, so a live offset on it would go back to 0 when the
  // clock reaches the limit.
  BOOL last_tick = TRUE;
  if (ms <= US_CLOCK_MAX_MS) {
    const UD unclamped = (UD)ms * 1000 + base_us;
    if (unclamped <= (UD)__INT64_MAX__) {
      us = (SYSTIM_U)unclamped;
    }
    last_tick = unclamped > (UD)__INT64_MAX__ - TKMC_TICK_US;
  }
  *tim_u = us - (SYSTIM_U)(epoch_ms * 1000);
  if (ofs != NULL) {
    *ofs = last_tick ? 0 : counts_to_ns(counts);
  }
  return E_OK;
}

/*
 * Set the UTC clock to tim_u plus epoch_us, for tk_set_utc_u() and
 * tk_set_tim_u().
 */
static ER set_utc_clock_us(SYSTIM_U tim_u, UD epoch_us) {
  // A negative tim_u is a large UD, which this refuses too.
  if ((UD)tim_u > (UD)__INT64_MAX__ - epoch_us) {
    return E_PAR;
  }
  UW us;
  const UD ms = tkmc_divide((UD)tim_u + epoch_us, 1000, &us);

  UINT intsts;
  DI(intsts);
  if (current == NULL || tkmc_in_isr()) {
    EI(intsts);
    return E_CTX;
  }
  s_utc_base_tick = ticks_now();
  s_utc_base = ms;
  s_utc_base_us = us;
  EI(intsts);
  return E_OK;
}

/**
 * @brief The UTC clock in us, with the time since the last tick edge.
 *
 * The clock is the one of tk_get_utc(), which counts in 10 ms ticks: *tim_u
 * reads that clock in us, and *ofs the ns since the last tick edge, counted
 * from the machine timer. The us clock stops at INT64_MAX us, which the ms
 * clock goes past. In the last 10 ms before that, and after it, *ofs is 0, so
 * that tim_u and *ofs together do not go back.
 *
 * @param tim_u Where to write the time.
 * @param ofs Where to write the offset, or NULL.
 * @return E_OK, with the same contexts as tk_get_utc(); E_PAR if tim_u is NULL;
 *         E_CTX if no current task exists or execution is in an ISR. A refusal
 *         writes nothing.
 */
ER tk_get_utc_u(SYSTIM_U *tim_u, UW *ofs) {
  return read_us_clock(tim_u, ofs, TRUE, 0, FALSE);
}

/**
 * @brief tk_get_utc_u() for the clock counted from 1985-01-01 00:00:00, which
 * is negative before then; see tk_get_tim().
 */
ER tk_get_tim_u(SYSTIM_U *tim_u, UW *ofs) {
  return read_us_clock(tim_u, ofs, TRUE, TRON_EPOCH_MS, FALSE);
}

/** @brief tk_get_utc_u() for the operating time; see tk_get_otm(). */
ER tk_get_otm_u(SYSTIM_U *tim_u, UW *ofs) {
  return read_us_clock(tim_u, ofs, FALSE, 0, FALSE);
}

// The td_get calls read the clocks of the tk_get calls, and give the ns since
// the last tick edge in *ofs, which the ms calls do not. They work in every
// context, as a debugger calls them: from an ISR, with interrupts disabled and
// before the first task. See docs/kernel/behavior.md#debugger-support.
ER td_get_utc(SYSTIM *tim, UW *ofs) {
  return read_ms_clock(tim, ofs, TRUE, 0, TRUE);
}
ER td_get_tim(SYSTIM *tim, UW *ofs) {
  return read_ms_clock(tim, ofs, TRUE, TRON_EPOCH_MS, TRUE);
}
ER td_get_otm(SYSTIM *tim, UW *ofs) {
  return read_ms_clock(tim, ofs, FALSE, 0, TRUE);
}
ER td_get_utc_u(SYSTIM_U *tim_u, UW *ofs) {
  return read_us_clock(tim_u, ofs, TRUE, 0, TRUE);
}
ER td_get_tim_u(SYSTIM_U *tim_u, UW *ofs) {
  return read_us_clock(tim_u, ofs, TRUE, TRON_EPOCH_MS, TRUE);
}
ER td_get_otm_u(SYSTIM_U *tim_u, UW *ofs) {
  return read_us_clock(tim_u, ofs, FALSE, 0, TRUE);
}

/**
 * @brief Set the UTC clock to tim_u us; the clock counts on in ticks of 10 ms
 * from the moment of the call, as tk_set_utc() sets it.
 *
 * @param tim_u 0 to INT64_MAX. A set in us keeps the part of a ms below it,
 *        which the ms calls do not read; a set in ms drops it.
 * @return E_OK; E_PAR if tim_u is negative; E_CTX if no current task exists or
 *         execution is in an ISR. A refusal changes nothing.
 */
ER tk_set_utc_u(SYSTIM_U tim_u) { return set_utc_clock_us(tim_u, 0); }

/**
 * @brief tk_set_utc_u() for a time counted from 1985-01-01 00:00:00; see
 * tk_set_tim().
 *
 * @param tim_u 0 to INT64_MAX less the us from 1970 to 1985.
 */
ER tk_set_tim_u(SYSTIM_U tim_u) {
  return set_utc_clock_us(tim_u, TRON_EPOCH_US);
}

#define TKMC_SVC_WRAP_TIMER
#include "svc_trace_wrappers.h"
