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
} ALMCB;

extern void tkmc_init_almcb(void);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A28A39_59D1_7954_B16C_9AC78741649A */
