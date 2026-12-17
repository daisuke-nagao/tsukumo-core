/*
 * SPDX-FileCopyrightText: 2025 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01955F79_CF88_76A9_B43B_7899A0391E87
#define UUID_01955F79_CF88_76A9_B43B_7899A0391E87

#include <tk/tkernel.h>

#include "task.h"

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

/* One kernel tick in us. */
enum { TKMC_TICK_US = 10000 };

extern void tkmc_start_timer(void);

/**
 * @brief The operating time: the us the timer has counted since it started,
 * ticks whose interrupt is still pending included, in steps of TKMC_TICK_US.
 *
 * Interrupts must be disabled.
 */
extern UD tkmc_now_us(void);
extern void tkmc_init_timer(void);
extern void tkmc_schedule_timer(TCB *tcb, UINT delay_ticks, UINT tskwait,
                                ID wid, ATR objatr);

/**
 * @brief Take the running task off the ready queue to wait as tskwait, on the
 * timer queue if the wait has a time limit, and ask for the switch, which
 * happens when interrupts are enabled again.
 *
 * The caller has already put the task on the wait queue of the object, if the
 * wait has one, and has handled TMO_POL: this only begins the wait.
 * Interrupts must be disabled.
 *
 * @param tmout A time limit of 1 to INT_MAX ms, after which the timer handler
 *        ends the wait with E_TMOUT, or TMO_FEVR to wait until something ends
 *        it.
 * @param tskwait The wait factor (TTW_xxx) the task waits with.
 * @param wid The ID of the object the task waits for, 0 for a wait for none
 *        (tk_slp_tsk(), tk_dly_tsk()).
 * @param objatr The attributes of that object, 0 for a wait for none. The
 *        task keeps whether it has TA_NODISWAI while it waits.
 */
extern void tkmc_start_wait(TMO tmout, UINT tskwait, ID wid, ATR objatr);

/**
 * @brief Divide a 64-bit number by a 32-bit one. The kernel does not link the
 * library that a 64-bit division needs.
 *
 * @param divisor Not 0.
 * @param remainder Where to write the remainder, or NULL.
 * @return The quotient.
 */
extern UD tkmc_divide(UD dividend, UW divisor, UW *remainder);

/**
 * @brief The 64-bit machine timer, read so that a carry from the low word is
 * not missed.
 */
extern UD tkmc_read_mtime(void);

/**
 * @brief A time in us in ms, rounded up, or max_ms if that is more.
 *
 * @param max_ms At most UD_MAX / 1000, so that max_ms * 1000 does not wrap.
 */
extern UD tkmc_us_to_ms(UD us, UD max_ms);

/**
 * @brief The time limit in ms that a wait call takes for a limit in
 * microseconds: 0 and TMO_FEVR as they are, a value below TMO_FEVR as one that
 * the call refuses with E_PAR, and a positive one in ms rounded up, or
 * INT_MAX if it is more than INT_MAX ms.
 */
extern TMO tkmc_tmo_u_to_ms(TMO_U tmout_u);

/**
 * @brief Convert a time limit or a delay in milliseconds to the ticks a wait
 * lasts.
 *
 * @param ms Time limit (TMO) or delay (RELTIM), greater than 0.
 * @return ms in 10 ms ticks, rounded up, plus one tick: the first tick comes at
 *         any time after the wait begins.
 */
static inline UINT tkmc_ms_to_ticks(UINT ms) {
  // Not (ms + 9) / 10: the + 9 overflows for ms above UINT_MAX - 9.
  return ms / 10 + (ms % 10 != 0) + 1;
}

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01955F79_CF88_76A9_B43B_7899A0391E87 */
