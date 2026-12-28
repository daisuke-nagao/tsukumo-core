/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// An application whose interrupt number table does not reach the last physical
// timer still compiles. It has no physical timer unless it asks for one.

#define CFN_MAX_INTNO 7
#include "../../kernel/ptimer.c"

_Static_assert(TK_SUPPORT_PTIMER == FALSE, "no physical timer is left");
_Static_assert(TK_MAX_PTIMER == 0, "no physical timer number is left");
