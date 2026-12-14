/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A2730F_2333_71E2_A1A2_38E0641348BC
#define UUID_01A2730F_2333_71E2_A1A2_38E0641348BC

#include <tk/tkernel.h>

#include "list.h"

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

typedef struct MTXCB {
  tkmc_list_head free_link;
  ID mtxid;
  void *exinf;
  ATR mtxatr;
  PRI ceilpri; // Read only under TA_CEILING
} MTXCB;

extern MTXCB tkmc_mtxcbs[CFN_MAX_MTXID];
extern tkmc_list_head tkmc_free_mtxcb;

extern void tkmc_init_mtxcb(void);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A2730F_2333_71E2_A1A2_38E0641348BC */
