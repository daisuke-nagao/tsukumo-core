/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <tk/tkernel.h>

#include "context.h"
#include "power.h"
#include "task.h"

/**
 * @brief Set the power-saving mode.
 *
 * TPW_DISLOWPOW and TPW_ENALOWPOW count the requests: the idle task stops the
 * CPU with low_pow() only while every TPW_DISLOWPOW has a TPW_ENALOWPOW.
 * TPW_DOSUSPEND runs off_pow() with interrupts and the timer interrupt off, so
 * that only another interrupt can end it (a pending dispatch request is one),
 * and returns after it.
 *
 * @param powmode TPW_DOSUSPEND, TPW_DISLOWPOW or TPW_ENALOWPOW.
 * @return E_OK; E_PAR for another powmode; E_CTX from an ISR and before the
 *   first task starts; E_QOVR when TKMC_LOWPOW_DISABLES_MAX requests are
 *   pending; E_OBJ for TPW_ENALOWPOW with none pending.
 */
ER tk_set_pow(UINT powmode) {
  if (powmode < TPW_DOSUSPEND || powmode > TPW_ENALOWPOW) {
    return E_PAR;
  }
  if (tkmc_in_isr() || current == NULL) {
    return E_CTX;
  }
  UINT intsts = 0;
  DI(intsts);
  ER ercd = E_OK;
  if (powmode == TPW_DISLOWPOW) {
    if (tkmc_lowpow_disables >= TKMC_LOWPOW_DISABLES_MAX) {
      ercd = E_QOVR;
    } else {
      tkmc_lowpow_disables += 1;
    }
  } else if (powmode == TPW_ENALOWPOW) {
    if (tkmc_lowpow_disables == 0) {
      ercd = E_OBJ;
    } else {
      tkmc_lowpow_disables -= 1;
    }
  } else {
    const BOOL timer_was_enabled = tkmc_mask_timer_interrupt();
    off_pow();
    tkmc_restore_timer_interrupt(timer_was_enabled);
  }
  EI(intsts);
  return ercd;
}

#define TKMC_SVC_WRAP_POWER
#include "svc_trace_wrappers.h"
