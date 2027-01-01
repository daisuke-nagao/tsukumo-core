/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "fpu.h"

#include <tk/tkernel.h>

#include "memset.h"
#include "task.h"

// A register of 0 is +0.0, and an fcsr of 0 rounds to nearest with no flag set.
void tkmc_fpu_init_context(const TCB *tcb) {
  if ((tcb->tskatr & TA_FPU) != 0) {
    tkmc_memset(tkmc_fpu_context(tcb), 0, sizeof(FpuContext));
  }
}
