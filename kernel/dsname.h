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

// Copies the name of the packet of a create call to the control block, if the
// attribute asks for one.
#define TKMC_KEEP_DSNAME(cb, atr, packet)                                      \
  do {                                                                         \
    if (((atr) & TA_DSNAME) != 0) {                                            \
      tkmc_copy_dsname((cb)->dsname, (packet)->dsname);                        \
    }                                                                          \
  } while (0)

// The name in the packet of a create call, for a function that does not get the
// packet.
#define TKMC_PACKET_DSNAME(packet) ((packet)->dsname)

// The result of a tkmc_xxx_dsname() call for an object with these fields in its
// control block. A deleted object may keep its attribute, so whether it exists
// is checked first.
static inline ER tkmc_find_dsname(BOOL exists, ATR atr, UB *dsname, UB **name) {
  if (!exists) {
    return E_NOEXS;
  }
  if ((atr & TA_DSNAME) == 0) {
    return E_OBJ;
  }
  *name = dsname;
  return E_OK;
}

// Give the place of the name of an object, whose ID the caller has found in
// range. E_NOEXS if the object does not exist, and E_OBJ if it was created
// without TA_DSNAME. Call them with interrupts disabled: the place is good
// until they are enabled.
extern ER tkmc_tsk_dsname(ID tskid, UB **name);
extern ER tkmc_sem_dsname(ID semid, UB **name);
extern ER tkmc_flg_dsname(ID flgid, UB **name);
extern ER tkmc_mbx_dsname(ID mbxid, UB **name);
extern ER tkmc_mtx_dsname(ID mtxid, UB **name);
extern ER tkmc_mbf_dsname(ID mbfid, UB **name);
extern ER tkmc_mpf_dsname(ID mpfid, UB **name);
extern ER tkmc_mpl_dsname(ID mplid, UB **name);
extern ER tkmc_cyc_dsname(ID cycid, UB **name);
extern ER tkmc_alm_dsname(ID almid, UB **name);
#else
#define TKMC_DSNAME_ATR 0UL
#define TKMC_KEEP_DSNAME(cb, atr, packet) ((void)0)
#define TKMC_PACKET_DSNAME(packet) NULL
#endif

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A2D0E5_4FAE_7BA2_83D0_D201248DE188 */
