/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// An application can do without the physical timers of its board.

#define TKM_PTIMER_COUNT 0
#include "../../kernel/ptimer.c"

_Static_assert(TK_SUPPORT_PTIMER == FALSE, "no physical timer is left");
_Static_assert(TK_MAX_PTIMER == 0, "no physical timer number is left");
