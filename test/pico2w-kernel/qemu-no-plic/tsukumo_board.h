/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

/* QEMU virt as a board that has no PLIC, so that QEMU can run the kernel as a
 * board without one builds it. */
#include "../../../boards/qemu-virt/tsukumo_board.h"
#undef TKM_BOARD_PLIC_BASE_ADDRESS
#undef TKM_BOARD_PLIC_SOURCE_COUNT
#undef TKM_BOARD_PLIC_MAX_PRIORITY
