/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A2722A_06A8_7042_B331_3B397597DFCA
#define UUID_01A2722A_06A8_7042_B331_3B397597DFCA

/*
 * The board of the kernel: the QEMU virt machine with one RV32 hart. The kernel
 * finds this file as <board.h> through TSUKUMO_BOARD_DIR, so an application
 * with another board gives the directory of its own board.h and linker.ld.
 *
 * Only #define lines are allowed: the assembly files include this too.
 */

/* Base address of the CLINT, which holds msip, mtimecmp and mtime. */
#define TKMC_BOARD_CLINT_BASE_ADDRESS 0x2000000

/* Base address of the PLIC. Context 0 is the machine mode external interrupt of
 * hart 0 (the device tree lists it first, then the supervisor mode one). */
#define TKMC_BOARD_PLIC_BASE_ADDRESS 0xC000000

/* Number of PLIC sources. Source 0 does not exist, so the board has sources 1
 * to 95. */
#define TKMC_BOARD_PLIC_SOURCE_COUNT 96

/* Highest PLIC priority. The priorities are 1 to this value. */
#define TKMC_BOARD_PLIC_MAX_PRIORITY 7

/* Frequency of mtime in Hz. A multiple of 100, because the kernel tick is
 * 10 ms. */
#define TKMC_BOARD_MTIME_FREQUENCY 10000000

#endif /* UUID_01A2722A_06A8_7042_B331_3B397597DFCA */
