/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A28A39_725E_7190_A65B_740BA7A03F57
#define UUID_01A28A39_725E_7190_A65B_740BA7A03F57

#include <tk/tkernel.h>

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

/// The number of times tk_set_pow(TPW_DISLOWPOW) has been asked and not
/// undone. The idle task does not call low_pow() while it is not 0.
extern UINT tkmc_lowpow_disables;

/// The most tk_set_pow(TPW_DISLOWPOW) requests that can be pending. The
/// specification asks for at least 255.
enum { TKMC_LOWPOW_DISABLES_MAX = 0xffff };

/// Masks the machine timer interrupt and returns whether it was enabled, so
/// that the suspend state is not left by a tick. Interrupts must be disabled.
extern BOOL tkmc_mask_timer_interrupt(void);

/// Enables the machine timer interrupt again if was_enabled, as the value that
/// tkmc_mask_timer_interrupt() returned. The ticks that came due meanwhile are
/// counted when the interrupt is taken.
extern void tkmc_restore_timer_interrupt(BOOL was_enabled);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A28A39_725E_7190_A65B_740BA7A03F57 */
