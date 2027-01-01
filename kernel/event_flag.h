/*
 * SPDX-FileCopyrightText: 2025 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_0195C76B_33EA_715C_A3A4_72FC38355057
#define UUID_0195C76B_33EA_715C_A3A4_72FC38355057

#include <tk/tkernel.h>

#include "list.h"

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

typedef struct FLGCB {
  tkmc_list_head wait_queue;
  ID flgid;
  void *exinf;
  ATR flgatr;
  UINT flgptn;
#if TKM_USE_DSNAME
  UB dsname[8]; // The DS object name; valid only with TA_DSNAME in flgatr.
#endif
} FLGCB;

extern void tkmc_init_flgcb(void);

// Enter with interrupts disabled. Restores the state saved by the caller.
extern ER tkmc_wait_mlock(FastMLock *lock, UINT mask, D ticks, UINT intsts);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_0195C76B_33EA_715C_A3A4_72FC38355057 */
