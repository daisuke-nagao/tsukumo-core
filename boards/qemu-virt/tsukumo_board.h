/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A2722A_06A8_7042_B331_3B397597DFCA
#define UUID_01A2722A_06A8_7042_B331_3B397597DFCA

/*
 * The board of the kernel: the QEMU virt machine with one RV32 hart. The kernel
 * finds this file as <tsukumo_board.h> through TSUKUMO_BOARD_DIR, so an
 * application with another board gives the directory of its own tsukumo_board.h
 * and linker.ld.
 *
 * Every macro must expand to a plain integer literal: the assembly files
 * include this too, and the assembler takes no suffix such as UL or a cast.
 */

/* The machine timer registers of hart 0, in the CLINT. Each is 64 bits wide,
 * with the high word 4 bytes above the low one. */
#define TKM_BOARD_MTIME_ADDRESS 0x200BFF8
#define TKM_BOARD_MTIMECMP_ADDRESS 0x2004000

/* The register of the machine software interrupt of hart 0, and the values
 * that raise and clear the interrupt when written to it. Bit 0 reads as 1 while
 * the interrupt is raised. */
#define TKM_BOARD_MSIP_ADDRESS 0x2000000
#define TKM_BOARD_MSIP_SET 1
#define TKM_BOARD_MSIP_CLEAR 0

/* Base address of the PLIC. Context 0 is the machine mode external interrupt of
 * hart 0 (the device tree lists it first, then the supervisor mode one). */
#define TKM_BOARD_PLIC_BASE_ADDRESS 0xC000000

/* Number of PLIC sources. Source 0 does not exist, so the board has sources 1
 * to 95. */
#define TKM_BOARD_PLIC_SOURCE_COUNT 96

/* Highest PLIC priority. The priorities are 1 to this value. */
#define TKM_BOARD_PLIC_MAX_PRIORITY 7

/* The goldfish RTC, whose alarm is the physical timer, and its PLIC source. */
#define TKM_BOARD_GOLDFISH_RTC_BASE_ADDRESS 0x101000
#define TKM_BOARD_GOLDFISH_RTC_INTNO 11

/* The one block of RAM of the machine, as the machine has it (QEMU gives 128
 * MiB to virt by default), not as the linker script uses it. SetCacheMode()
 * with CM_CONT reads it as the extent of contiguous memory. The block must end
 * below 4 GiB. */
#define TKM_BOARD_RAM_BASE_ADDRESS 0x80000000
#define TKM_BOARD_RAM_SIZE 0x8000000

/* Frequency of mtime in Hz. A multiple of 100, because the kernel tick is
 * 10 ms. */
#define TKM_BOARD_MTIME_FREQUENCY 10000000

#endif /* UUID_01A2722A_06A8_7042_B331_3B397597DFCA */
