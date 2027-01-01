/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A2D1B2_83F6_7502_842D_9333C8F90B91
#define UUID_01A2D1B2_83F6_7502_842D_9333C8F90B91

/*
 * The board of the kernel: the QEMU virt machine with one RV64 hart. Its
 * devices are at the same addresses as on the RV32 one. The linker script is
 * not the same, because the stacks of an RV64 kernel are larger.
 */
#include "../qemu-virt/tsukumo_board.h"

#endif /* UUID_01A2D1B2_83F6_7502_842D_9333C8F90B91 */
