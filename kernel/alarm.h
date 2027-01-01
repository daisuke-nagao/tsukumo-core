/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A28A39_59D1_7954_B16C_9AC78741649A
#define UUID_01A28A39_59D1_7954_B16C_9AC78741649A

#include <tk/tkernel.h>

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

typedef struct ALMCB {
  ID almid;    // Alarm handler ID, with TKMC_NOEXS_MASK while not created
  void *exinf; // Extended information
  ATR almatr;  // Alarm handler attributes
  FP almhdr;   // Alarm handler address
  BOOL active; // TRUE while the handler is started (TALM_STA)
  UD due_us;   // Operating time (us) the handler is called at, while started
#if TKM_USE_DSNAME
  UB dsname[8]; // The DS object name; valid only with TA_DSNAME in almatr.
#endif
} ALMCB;

extern void tkmc_init_almcb(void);

/**
 * @brief Call each started alarm handler that is due at now_us, from the timer
 * interrupt, once, and stop it first.
 *
 * Interrupts must be disabled; the handlers run with them disabled and must
 * not turn them on, and a call they make that readies a task asks for the
 * switch itself.
 *
 * @param now_us The operating time of the tick being handled, in us.
 */
extern void tkmc_run_alarm_handlers(UD now_us);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A28A39_59D1_7954_B16C_9AC78741649A */
