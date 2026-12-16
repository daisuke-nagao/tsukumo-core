/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "context.h"
#include "task.h"

/**
 * @brief Refer to the ID of the running task.
 *
 * Any context may call it, with interrupts disabled too. An ISR gets the task
 * that it interrupted, which is still the running task until the switch at the
 * end of the handler.
 *
 * @return The ID of the running task, or 0 before the first task starts.
 */
ID tk_get_tid(void) {
  // No DI(): current changes only when the CPU leaves the running task for
  // another one, and a task that was switched out finds itself current again
  // when it resumes.
  return current != NULL ? current->tskid : 0;
}

/**
 * @brief Refer to the kernel version.
 *
 * Writes into pk_rver the packet T_RVER describes: spver is the version of the
 * specification that the kernel follows, and maker, prid, prver and prno are 0
 * because the kernel has no such information of its own.
 *
 * Not a wait call: a task may call it, with interrupts disabled too; it
 * changes nothing.
 *
 * @param pk_rver Where to write the version.
 * @return E_OK; E_PAR for a NULL pk_rver; E_CTX from an ISR. A refusal writes
 *         nothing into pk_rver.
 */
ER tk_ref_ver(T_RVER *pk_rver) {
  if (pk_rver == NULL) {
    return E_PAR;
  }
  if (tkmc_in_isr()) {
    return E_CTX;
  }
  pk_rver->maker = 0;
  pk_rver->prid = 0;
  pk_rver->spver = (UH)((TK_SPECVER_MAGIC << 12) | TK_SPECVER);
  pk_rver->prver = 0;
  for (UINT i = 0; i < sizeof pk_rver->prno / sizeof pk_rver->prno[0]; ++i) {
    pk_rver->prno[i] = 0;
  }
  return E_OK;
}
