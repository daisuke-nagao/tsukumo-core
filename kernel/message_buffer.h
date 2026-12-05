/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A2473C_8275_7089_92D9_36ECE242F9B0
#define UUID_01A2473C_8275_7089_92D9_36ECE242F9B0

#include <tk/tkernel.h>

#include "list.h"

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

typedef struct MBFCB {
  tkmc_list_head free_link;
  ID mbfid;
  void *exinf;
  ATR mbfatr;
  SZ bufsz;
  INT maxmsz;
  void *bufptr;
} MBFCB;

extern MBFCB tkmc_mbfcbs[CFN_MAX_MBFID];
extern tkmc_list_head tkmc_free_mbfcb;

extern void tkmc_init_mbfcb(void);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* UUID_01A2473C_8275_7089_92D9_36ECE242F9B0 */
