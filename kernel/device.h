/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A28A39_630F_774D_A0AA_C016179C5999
#define UUID_01A28A39_630F_774D_A0AA_C016179C5999

#include <tk/tkernel.h>

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

// The registration of a device driver. The table has one entry for each
// physical device, at index (devid >> 8) - 1, and needs no initialization: all
// zero is "not registered", because the name of a registered device is not
// empty.
typedef struct DEVCB {
  UB devnm[L_DEVNM +
           1]; // The physical device name, or "" while the entry is free
  T_DDEV ddev; // What tk_def_dev() was given
} DEVCB;

extern DEVCB tkmc_devcbs[CFN_MAX_REGDEV];

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A28A39_630F_774D_A0AA_C016179C5999 */
