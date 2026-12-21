/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A28A39_79A9_76C3_9A1C_3B155A6C132F
#define UUID_01A28A39_79A9_76C3_9A1C_3B155A6C132F

#include <tk/tkernel.h>

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

// The definition of a subsystem. The table has one entry for each ID, 1 to
// CFN_MAX_SSYID, at index ID - 1, and needs no initialization: all zero is
// "not defined", because a defined subsystem has a priority of 1 or more.
typedef struct SSYCB {
  PRI ssypri; // Priority, or 0 while the subsystem is not defined
  FP svchdr;  // Extended SVC handler; kept, never called
  FP breakfn; // Break function; kept, never called
  FP eventfn; // Event function, or NULL
} SSYCB;

extern SSYCB tkmc_ssycbs[CFN_MAX_SSYID];

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A28A39_79A9_76C3_9A1C_3B155A6C132F */
