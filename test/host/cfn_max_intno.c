/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// <tk/tkernel.h> alone gives an application the number of interrupt numbers of
// a board with Xh3irq. It includes nothing else, because another header could
// bring the board header in and hide that sys/config.h does not.

#include <tk/tkernel.h>

_Static_assert(CFN_MAX_INTNO == 52,
               "the RP2350 has the interrupt numbers 0 to 51");
