/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "context.h"

volatile UINT tkmc_isr_depth;
volatile BOOL tkmc_dispatch_disabled;
