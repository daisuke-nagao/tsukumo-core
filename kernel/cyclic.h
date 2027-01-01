/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A26477_F660_7D41_9115_86F80793B629
#define UUID_01A26477_F660_7D41_9115_86F80793B629

#include <tk/tkernel.h>

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

typedef struct CYCCB {
  ID cycid;     // Cyclic handler ID, with TKMC_NOEXS_MASK while not created
  void *exinf;  // Extended information
  ATR cycatr;   // Cyclic handler attributes
  FP cychdr;    // Cyclic handler address
  UD cyctim_us; // Cycle time (us)
  BOOL active;  // TRUE while the handler is started (TCYC_STA)
  UD next_us;   // Operating time (us) of the next activation
#if TKM_USE_DSNAME
  UB dsname[8]; // The DS object name; valid only with TA_DSNAME in cycatr.
#endif
} CYCCB;

extern void tkmc_init_cyccb(void);

/**
 * @brief Call each started cyclic handler once for each of its times that is
 * due at now_us, from the timer interrupt, and move each handler, started or
 * not, to its first time after now_us.
 *
 * Interrupts must be disabled; the handlers run with them disabled and must
 * not turn them on, and a call they make that readies a task asks for the
 * switch itself.
 *
 * @param now_us The operating time of the tick being handled, in us.
 */
extern void tkmc_run_cyclic_handlers(UD now_us);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A26477_F660_7D41_9115_86F80793B629 */
