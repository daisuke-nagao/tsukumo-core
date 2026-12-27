/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

/* QEMU virt as a board whose interrupt controller is the Xh3irq of the
 * Raspberry Pi Pico 2 W, which test/pico2w-kernel/xh3irq_qemu.c models. The
 * numbers are those of boards/pico2w/tsukumo_board.h. */
#include "../qemu-no-plic/tsukumo_board.h"
#define TKM_BOARD_XH3IRQ_SOURCE_COUNT 52
#define TKM_BOARD_XH3IRQ_MAX_PRIORITY 15
