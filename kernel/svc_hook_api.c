/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "context.h"
#include "svc_trace.h"
#include <tk/dbgspt.h>

// Installs or clears the system call trace routines. The packet is copied, and
// DI/EI keeps the pair consistent across an interrupt that changes the hooks.
// Every call advances the generation, which the wrappers compare.
ER td_hok_svc(CONST TD_HSVC *hsvc) {
  UINT intsts = 0;
  DI(intsts);
  tkmc_svc_hook_enter = hsvc != NULL ? hsvc->enter : NULL;
  tkmc_svc_hook_leave = hsvc != NULL ? hsvc->leave : NULL;
  tkmc_svc_hooked = tkmc_svc_hook_enter != NULL || tkmc_svc_hook_leave != NULL;
  ++tkmc_svc_hook_gen;
  EI(intsts);
  return E_OK;
}
