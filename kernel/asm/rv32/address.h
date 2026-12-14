/*
 * SPDX-FileCopyrightText: 2025 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01955F69_C5A7_741B_B0BA_A9BC5CD7A819
#define UUID_01955F69_C5A7_741B_B0BA_A9BC5CD7A819

#include <tsukumo_board.h>

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

/* Where the CLINT and the PLIC are is the board's (tsukumo_board.h). The
 * register layout inside them is the same on every board. */
#define CLINT_BASE_ADDRESS TKM_BOARD_CLINT_BASE_ADDRESS

#define CLINT_MSIP_OFFSET 0x0
#define CLINT_MTIMECMP_OFFSET 0x4000
#define CLINT_MTIME_OFFSET 0xBFF8

#define CLINT_MSIP_ADDRESS (CLINT_BASE_ADDRESS + CLINT_MSIP_OFFSET)

#define PLIC_BASE_ADDRESS TKM_BOARD_PLIC_BASE_ADDRESS

#define PLIC_PRIORITY_OFFSET 0x0   /* A word for each source. */
#define PLIC_PENDING_OFFSET 0x1000 /* A bit for each source, 32 to a word. */
#define PLIC_ENABLE_OFFSET 0x2000  /* A bit for each source, 32 to a word. */
#define PLIC_THRESHOLD_OFFSET 0x200000
#define PLIC_CLAIM_OFFSET 0x200004 /* Read to claim, write to complete. */
#define PLIC_SOURCE_COUNT TKM_BOARD_PLIC_SOURCE_COUNT
#define PLIC_MAX_PRIORITY TKM_BOARD_PLIC_MAX_PRIORITY

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01955F69_C5A7_741B_B0BA_A9BC5CD7A819 */
