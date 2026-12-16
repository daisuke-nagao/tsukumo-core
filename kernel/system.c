/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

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
