/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A2A5CD_4F8D_7AA3_85AB_D17D43681050
#define UUID_01A2A5CD_4F8D_7AA3_85AB_D17D43681050

/*
 * The Raspberry Pi Pico 2 W: Hazard3 core 0 of the RP2350. The macros mean what
 * they mean in boards/qemu-virt/tsukumo_board.h, and every one must expand to a
 * plain integer literal, as there.
 *
 * The board defines no TKM_BOARD_PLIC_* macro: the interrupt controller of
 * Hazard3 is Xh3irq, which the TKM_BOARD_XH3IRQ_* macros select.
 */

/* Number of IRQs, 0 to 51. The interrupt number of an IRQ is its number, so
 * number 0 exists. */
#define TKM_BOARD_XH3IRQ_SOURCE_COUNT 52

/* Highest priority of Xh3irq, which has 16. EnableInt() takes the levels 1 to
 * this value; priority 0 is what a source has until then. */
#define TKM_BOARD_XH3IRQ_MAX_PRIORITY 15

/* TIMER1, whose four alarms are the physical timers, and the IRQ of its first
 * alarm. The application must release TIMER1 from reset and give it a tick of
 * 1 MHz (TICKS) before it uses a physical timer. */
#define TKM_BOARD_RP2350_TIMER_BASE_ADDRESS 0x400b8000
#define TKM_BOARD_RP2350_TIMER_FIRST_INTNO 4

/* The RISC-V platform timer in the SIO block. It counts only after the
 * application has started the tick generator (TICKS) that drives it. */
#define TKM_BOARD_MTIME_ADDRESS 0xd00001b0
#define TKM_BOARD_MTIMECMP_ADDRESS 0xd00001b8

/* RISCV_SOFTIRQ in the SIO block. Bits 0 and 1 set the software interrupt of
 * core 0 and core 1, bits 8 and 9 clear it, and a 0 bit does nothing. Bits 0
 * and 1 read as the state of the two, so only bit 0 is about this core. */
#define TKM_BOARD_MSIP_ADDRESS 0xd00001a0
#define TKM_BOARD_MSIP_SET 1
#define TKM_BOARD_MSIP_CLEAR 0x100

/* The main SRAM banks and the two scratch banks, contiguous: 520 KiB. */
#define TKM_BOARD_RAM_BASE_ADDRESS 0x20000000
#define TKM_BOARD_RAM_SIZE 0x82000

/* The rate that the application must give the tick generator. */
#define TKM_BOARD_MTIME_FREQUENCY 1000000

#endif /* UUID_01A2A5CD_4F8D_7AA3_85AB_D17D43681050 */
