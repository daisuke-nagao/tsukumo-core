/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <tk/tkernel.h>

#include "context.h"

// Without a physical timer nothing is defined here, and an application that
// calls one of the functions does not link.
#if TKM_PTIMER_COUNT > 0

// The timers of the board. None of them counts from 0 to a limit: they count
// without end and request an interrupt at a time. So a count is the time since
// the start of the period. sys/config.h uses the same condition.
#if defined(TKM_BOARD_RP2350_TIMER_BASE_ADDRESS) &&                            \
    defined(TKM_BOARD_XH3IRQ_SOURCE_COUNT)
#include "ptimer_rp2350.h"
#else
#include "ptimer_goldfish_rtc.h"
#endif

#ifdef TKM_BOARD_PLIC_BASE_ADDRESS
#define MAX_LEVEL TKM_BOARD_PLIC_MAX_PRIORITY
#else
#define MAX_LEVEL TKM_BOARD_XH3IRQ_MAX_PRIORITY
#endif
_Static_assert((TKM_PTIMER_LEVEL) >= 1 && (TKM_PTIMER_LEVEL) <= MAX_LEVEL,
               "TKM_PTIMER_LEVEL must be a level of EnableInt()");
_Static_assert(FIRST_INTNO + TKM_PTIMER_COUNT <= CFN_MAX_INTNO,
               "CFN_MAX_INTNO must cover the interrupts of the physical "
               "timers, or TKM_PTIMER_COUNT must be lower");

#define MAX_COUNT 0xffffffffu

typedef struct {
  BOOL running;
  UINT mode;
  UW kept_count; // The count while the timer is stopped.
  UD start;      // The time of count 0 of a period, while running.
  UD period;     // The limit plus 1.
  void *exinf;
  FP handler; // NULL without a definition.
} physical_timer;

static physical_timer s_timers[TKM_PTIMER_COUNT];

static BOOL is_ptmrno(UINT ptmrno) {
  return ptmrno >= 1 && ptmrno <= TKM_PTIMER_COUNT;
}

// value % divisor, by shift and subtraction. The operator needs a function of
// the compiler's runtime library, which the kernel is linked without.
static UD remainder_of(UD value, UD divisor) {
  UD part = divisor;
  while (part <= value >> 1) {
    part <<= 1;
  }
  for (; part >= divisor; part >>= 1) {
    if (value >= part) {
      value -= part;
    }
  }
  return value;
}

// The count of a running timer at a time, also when the interrupt that ends the
// period waits.
static UW count_at(const physical_timer *timer, UD now) {
  const UD elapsed = now - timer->start;
  if (elapsed < timer->period) {
    return (UW)elapsed;
  }
  return timer->mode == TA_CYC_PTMR ? (UW)remainder_of(elapsed, timer->period)
                                    : 0;
}

// The interrupt handler of every physical timer. Interrupts are off.
static void end_period(UINT intno) {
  const UINT index = intno - FIRST_INTNO;
  physical_timer *const timer = &s_timers[index];
  quiet(index);
  if (!timer->running) {
    return; // The request was up when the timer was stopped.
  }
  const UD now = read_time();
  const UD due = timer->start + timer->period;
  if (now < due) {
    // The request was up when the timer was started again, or the alarm did not
    // compare the high word of the time.
    request_at(index, due);
    return;
  }
  // Periods that have passed without an interrupt are skipped, so the handler
  // is called once for all of them.
  const UW count = count_at(timer, now);
  if (timer->mode == TA_CYC_PTMR) {
    timer->start = now - count;
    request_at(index, timer->start + timer->period);
  } else {
    timer->running = FALSE;
    timer->kept_count = count;
  }
  // Last, because the handler may turn interrupts on. TA_ASM handlers are
  // called the same way: as a function that takes exinf.
  if (timer->handler != NULL) {
    ((void (*)(void *))timer->handler)(timer->exinf);
  }
}

/**
 * @brief Start a physical timer from count 0. A timer that runs is started
 * again, and a period that ended without its handler call is forgotten.
 *
 * The handler is called limit + 1 counts later, and with TA_CYC_PTMR again
 * after each further limit + 1 counts. The call defines the interrupt handler
 * of the timer (tk_def_int()) and enables its interrupt.
 *
 * @param limit The highest count, not 0.
 * @param mode TA_ALM_PTMR (stop after one period) or TA_CYC_PTMR.
 * @return E_OK; E_PAR for a number that no timer has, a limit of 0 or another
 *         mode; then E_CTX in the task-independent portion and with interrupts
 *         disabled. A refusal changes nothing.
 */
ER StartPhysicalTimer(UINT ptmrno, UW limit, UINT mode) {
  if (!is_ptmrno(ptmrno) || limit == 0 ||
      (mode != TA_ALM_PTMR && mode != TA_CYC_PTMR)) {
    return E_PAR;
  }
  const UINT index = ptmrno - 1;
  const UINT intno = FIRST_INTNO + index;
  // Refuses the contexts that this call must refuse.
  const ER ercd =
      tk_def_int(intno, &(T_DINT){.intatr = TA_HLNG, .inthdr = (FP)end_period});
  if (ercd < E_OK) {
    return ercd;
  }

  physical_timer *const timer = &s_timers[index];
  UINT intsts;
  DI(intsts);
  quiet(index);
  timer->running = TRUE;
  timer->mode = mode;
  timer->period = (UD)limit + 1;
  timer->start = read_time();
  request_at(index, timer->start + timer->period);
  EnableInt(intno, TKM_PTIMER_LEVEL);
  EI(intsts);
  return E_OK;
}

/**
 * @brief Stop a physical timer. It keeps its count, and its handler is not
 * called for a period that ended before the call.
 *
 * @return E_OK, also for a timer that is stopped, which keeps its state; E_PAR
 *         for a number that no timer has; then E_CTX in the task-independent
 *         portion.
 */
ER StopPhysicalTimer(UINT ptmrno) {
  if (!is_ptmrno(ptmrno)) {
    return E_PAR;
  }
  if (tkmc_in_isr()) {
    return E_CTX;
  }
  const UINT index = ptmrno - 1;
  physical_timer *const timer = &s_timers[index];
  UINT intsts;
  DI(intsts);
  if (timer->running) {
    timer->kept_count = count_at(timer, read_time());
    timer->running = FALSE;
    quiet(index);
  }
  EI(intsts);
  return E_OK;
}

/**
 * @brief Get the count of a physical timer. It is 0 before the first start and
 * after the period of TA_ALM_PTMR.
 *
 * @return E_OK; E_PAR for a number that no timer has or a NULL p_count; then
 *         E_CTX in the task-independent portion. A refusal writes nothing.
 */
ER GetPhysicalTimerCount(UINT ptmrno, UW *p_count) {
  if (!is_ptmrno(ptmrno) || p_count == NULL) {
    return E_PAR;
  }
  if (tkmc_in_isr()) {
    return E_CTX;
  }
  UINT intsts;
  DI(intsts);
  const physical_timer *const timer = &s_timers[ptmrno - 1];
  const UW count =
      timer->running ? count_at(timer, read_time()) : timer->kept_count;
  EI(intsts);
  *p_count = count;
  return E_OK;
}

/**
 * @brief Define the handler of a physical timer, or take it away with NULL. A
 * timer that runs goes on, and the next end of a period calls the new handler.
 *
 * The handler gets exinf and runs in the task-independent portion.
 *
 * @param pk_dptmr exinf, ptmratr (TA_HLNG or TA_ASM) and ptmrhdr (not NULL).
 * @return E_OK; E_PAR for a number that no timer has; then E_RSATR for another
 *         attribute, then E_PAR for a NULL handler, then E_CTX in the
 *         task-independent portion. A refusal changes nothing.
 */
ER DefinePhysicalTimerHandler(UINT ptmrno, CONST T_DPTMR *pk_dptmr) {
  if (!is_ptmrno(ptmrno)) {
    return E_PAR;
  }
  void *exinf = NULL;
  FP handler = NULL;
  if (pk_dptmr != NULL) {
    if ((pk_dptmr->ptmratr & ~(ATR)TA_HLNG) != 0) {
      return E_RSATR;
    }
    exinf = pk_dptmr->exinf;
    handler = pk_dptmr->ptmrhdr;
    if (handler == NULL) {
      return E_PAR;
    }
  }
  if (tkmc_in_isr()) {
    return E_CTX;
  }
  UINT intsts;
  DI(intsts);
  s_timers[ptmrno - 1].exinf = exinf;
  s_timers[ptmrno - 1].handler = handler;
  EI(intsts);
  return E_OK;
}

/**
 * @brief Get the clock frequency and the highest count of a physical timer, and
 * whether it can have a handler. The values never change.
 *
 * @return E_OK; E_PAR for a number that no timer has or a NULL pk_rptmr; then
 *         E_CTX in the task-independent portion. A refusal writes nothing.
 */
ER GetPhysicalTimerConfig(UINT ptmrno, T_RPTMR *pk_rptmr) {
  if (!is_ptmrno(ptmrno) || pk_rptmr == NULL) {
    return E_PAR;
  }
  if (tkmc_in_isr()) {
    return E_CTX;
  }
  *pk_rptmr =
      (T_RPTMR){.ptmrclk = CLOCK_HZ, .maxcount = MAX_COUNT, .defhdr = TRUE};
  return E_OK;
}

#endif /* TKM_PTIMER_COUNT > 0 */
