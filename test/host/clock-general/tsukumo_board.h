/*
 * SPDX-FileCopyrightText: 2027 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The QEMU virt board with a machine timer whose count is not a whole number of
// nanoseconds. The kernel takes only a multiple of 100 Hz.

#include "../../../boards/qemu-virt/tsukumo_board.h"

#undef TKM_BOARD_MTIME_FREQUENCY
#define TKM_BOARD_MTIME_FREQUENCY 3276800
