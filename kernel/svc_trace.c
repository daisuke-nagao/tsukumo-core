/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "svc_trace.h"
#include "context.h"
#include "dispatch.h"
#include "task.h"

volatile FP tkmc_svc_hook_enter;
volatile FP tkmc_svc_hook_leave;
volatile UINT tkmc_svc_hook_gen;
volatile BOOL tkmc_svc_hooked;

static UINT s_hook_depth_isr[CFN_MAX_INTNO + 1];
static UINT s_hook_depth_before_task;

void tkmc_svc_hook_init(void) {
  tkmc_svc_hook_enter = NULL;
  tkmc_svc_hook_leave = NULL;
  tkmc_svc_hook_gen = 0;
  tkmc_svc_hooked = FALSE;
  s_hook_depth_before_task = 0;
  for (UINT i = 0; i <= CFN_MAX_INTNO; ++i) {
    s_hook_depth_isr[i] = 0;
  }
}

static UINT *current_hook_depth(void) {
  if (tkmc_in_isr()) {
    UINT depth = tkmc_isr_depth;
    if (depth > CFN_MAX_INTNO) {
      depth = CFN_MAX_INTNO;
    }
    return &s_hook_depth_isr[depth];
  }
  return current != NULL ? &current->svc_hook_depth : &s_hook_depth_before_task;
}

BOOL tkmc_svc_hook_suppressed(void) { return *current_hook_depth() != 0; }

void tkmc_svc_hook_callback_begin(void) {
  UINT intsts = 0;
  DI(intsts);
  ++*current_hook_depth();
  if (!tkmc_in_isr() && current != NULL) {
    ++current->qtskcnt;
  }
  EI(intsts);
}

void tkmc_svc_hook_callback_end(void) {
  UINT intsts = 0;
  DI(intsts);
  UINT *const depth = current_hook_depth();
  if (*depth != 0) {
    --*depth;
  }
  if (!tkmc_in_isr() && current != NULL && current->qtskcnt != 0 &&
      --current->qtskcnt == 0 && current->pendtex != 0) {
    dispatch();
  }
  EI(intsts);
}
