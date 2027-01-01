/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "fpu.h"

#include <tk/tkernel.h>

#include "memset.h"
#include "task.h"

// Dirty, and not Initial or Clean: every switch saves all registers, so nobody
// reads the field to see whether the task changed one.
#define MSTATUS_FS_DIRTY (3U << 13)

UW tkmc_fpu_fs;

static BOOL uses_fpu(const TCB *tcb) { return (tcb->tskatr & TA_FPU) != 0; }

// A register of 0 is +0.0, and an fcsr of 0 rounds to nearest with no flag set.
void tkmc_fpu_init_context(const TCB *tcb) {
  if (uses_fpu(tcb)) {
    tkmc_memset(tkmc_fpu_context(tcb), 0, sizeof(FpuContext));
  }
}

void tkmc_fpu_switch(const TCB *from, const TCB *to) {
  if (from != NULL && uses_fpu(from)) {
    tkmc_fpu_save(tkmc_fpu_context(from));
  }
  if (uses_fpu(to)) {
    tkmc_fpu_restore(tkmc_fpu_context(to));
  }
  tkmc_fpu_fs = uses_fpu(to) ? MSTATUS_FS_DIRTY : 0;
}

void *tkmc_fpu_push(const TCB *tcb, void *record) {
  if (!uses_fpu(tcb)) {
    return record;
  }
  FpuContext *context = (FpuContext *)record - 1;
  tkmc_fpu_save(context);
  return context;
}

void tkmc_fpu_pop(const TCB *tcb, const void *record) {
  if (uses_fpu(tcb)) {
    tkmc_fpu_restore((const FpuContext *)record - 1);
  }
}
