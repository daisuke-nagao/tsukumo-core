/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A2D0E5_4FAE_7BA2_83D0_D201248DE188
#define UUID_01A2D0E5_4FAE_7BA2_83D0_D201248DE188

#include <tk/tkernel.h>

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

// What a create call accepts for the DS object name.
#if TKM_USE_DSNAME
#define TKMC_DSNAME_ATR TA_DSNAME

// Copies a name of up to 8 characters. A shorter one ends with '\0': nothing
// after that is read, and the rest of dst becomes 0.
static inline void tkmc_copy_dsname(UB dst[8], CONST UB *src) {
  UB character = 1; // Any but '\0'
  for (INT i = 0; i < 8; ++i) {
    if (character != '\0') {
      character = src[i];
    }
    dst[i] = character;
  }
}

// Gives the place of the name of an object, whose ID the caller has found in
// range. E_NOEXS if the object does not exist, and E_OBJ if it was created
// without TA_DSNAME. Call it with interrupts disabled: the place is good until
// they are enabled.
extern ER tkmc_tsk_dsname(ID tskid, UB **name);
#else
#define TKMC_DSNAME_ATR 0UL
#endif

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A2D0E5_4FAE_7BA2_83D0_D201248DE188 */
