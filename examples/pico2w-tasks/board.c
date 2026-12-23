/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

/*
 * The clocks, the tick generator and UART0 of the RP2350. The clocks run from
 * the 12 MHz crystal without a PLL. UART0 (GP0 transmits, GP1 receives) runs at
 * 115200 baud. The register offsets and values are those of the RP2350 header
 * files of the pico-sdk, and the base addresses come from its addressmap.h.
 */

#include "board.h"

#include <tk/tkernel.h>

#define REG(address) (*(volatile UW *)(address))

#define XOSC_BASE 0x40048000u
#define XOSC_CTRL REG(XOSC_BASE + 0x00)
#define XOSC_STATUS REG(XOSC_BASE + 0x04)
#define XOSC_STARTUP REG(XOSC_BASE + 0x0c)
#define XOSC_CTRL_FREQ_RANGE_1_15MHZ 0xaa0u
#define XOSC_CTRL_ENABLE (0xfabu << 12)
#define XOSC_STATUS_STABLE (1u << 31)
/* ((12000 + 128) / 256) * 6 as the pico-sdk computes it for a 12 MHz crystal:
 * about 6 ms in units of 256 crystal cycles. */
#define XOSC_STARTUP_DELAY 282u

#define CLOCKS_BASE 0x40010000u
#define CLK_REF_CTRL REG(CLOCKS_BASE + 0x30)
#define CLK_REF_DIV REG(CLOCKS_BASE + 0x34)
#define CLK_REF_SELECTED REG(CLOCKS_BASE + 0x38)
#define CLK_SYS_CTRL REG(CLOCKS_BASE + 0x3c)
#define CLK_SYS_DIV REG(CLOCKS_BASE + 0x40)
#define CLK_SYS_SELECTED REG(CLOCKS_BASE + 0x44)
#define CLK_PERI_CTRL REG(CLOCKS_BASE + 0x48)
#define CLK_DIV_1 0x10000u
#define CLK_REF_SRC_MASK 0x3u
#define CLK_REF_SRC_XOSC 0x2u
#define CLK_SYS_SRC_MASK 0x1u
#define CLK_SYS_SRC_CLK_REF 0x0u
#define CLK_PERI_ENABLE (1u << 11)

#define TICKS_BASE 0x40108000u
#define TICKS_RISCV_CTRL REG(TICKS_BASE + 0x3c)
#define TICKS_RISCV_CYCLES REG(TICKS_BASE + 0x40)
#define TICKS_CTRL_ENABLE 1u
/* Cycles of clk_ref in one count of mtime. */
#define TICKS_CYCLES (12000000u / TKM_BOARD_MTIME_FREQUENCY)

#define RESETS_BASE 0x40020000u
#define RESETS_RESET REG(RESETS_BASE + 0x00)
#define RESETS_RESET_DONE REG(RESETS_BASE + 0x08)
#define RESETS_IO_BANK0 (1u << 6)
#define RESETS_PADS_BANK0 (1u << 9)
#define RESETS_UART0 (1u << 26)

#define PADS_BANK0_GPIO0 REG(0x40038004u)
#define PADS_BANK0_GPIO1 REG(0x40038008u)
/* Input enable on, output disable off, isolation off. The reset value has the
 * ISO bit (bit 8) set, and the boot ROM sets it again before it starts the
 * image: while it is set, the pad does not drive. */
#define PADS_UART 0x56u

#define IO_BANK0_GPIO0_CTRL REG(0x40028004u)
#define IO_BANK0_GPIO1_CTRL REG(0x4002800cu)
#define IO_FUNCSEL_UART 2u

#define UART0_BASE 0x40070000u
#define UART0_DR REG(UART0_BASE + 0x00)
#define UART0_FR REG(UART0_BASE + 0x18)
#define UART0_IBRD REG(UART0_BASE + 0x24)
#define UART0_FBRD REG(UART0_BASE + 0x28)
#define UART0_LCR_H REG(UART0_BASE + 0x2c)
#define UART0_CR REG(UART0_BASE + 0x30)
#define UART_FR_TXFF (1u << 5)
/* 8 data bits, FIFO enabled. */
#define UART_LCR_H_8N1_FIFO 0x70u
#define UART_CR_ENABLE_TX_RX 0x301u
/* 12 MHz / (16 * 115200) = 6.5104: IBRD = 6, FBRD = round(0.5104 * 64) = 33. */
#define UART_IBRD_115200 6u
#define UART_FBRD_115200 33u

static void clocks_init(void) {
  XOSC_CTRL = XOSC_CTRL_FREQ_RANGE_1_15MHZ;
  XOSC_STARTUP = XOSC_STARTUP_DELAY;
  XOSC_CTRL = XOSC_CTRL_ENABLE | XOSC_CTRL_FREQ_RANGE_1_15MHZ;
  while (!(XOSC_STATUS & XOSC_STATUS_STABLE)) {
  }

  /* The ROM runs clk_ref from the ring oscillator and clk_sys from it: move
   * clk_ref first, so clk_sys is never left on a clock that has stopped.
   *
   * Only the SRC field is written. The register also holds AUXSRC, and the
   * glitchless mux still takes its clock from the aux side while it switches:
   * a write of the whole register would change AUXSRC to a stopped PLL then.
   * The divider changes after the source: the ROM divides clk_ref by 4, and a
   * divider of 1 before the switch would run clk_ref at four times its speed.
   */
  CLK_REF_CTRL = (CLK_REF_CTRL & ~CLK_REF_SRC_MASK) | CLK_REF_SRC_XOSC;
  while (!(CLK_REF_SELECTED & (1u << CLK_REF_SRC_XOSC))) {
  }
  CLK_REF_DIV = CLK_DIV_1;
  CLK_SYS_CTRL &= ~CLK_SYS_SRC_MASK;
  while (!(CLK_SYS_SELECTED & (1u << CLK_SYS_SRC_CLK_REF))) {
  }
  CLK_SYS_DIV = CLK_DIV_1;
  CLK_PERI_CTRL = CLK_PERI_ENABLE;
}

/* mtime starts to count here. The kernel has set the first tick before it
 * started the first task, from an mtime that stood still, so the first tick
 * comes one period after this and none is lost. The generator must be stopped
 * while CYCLES changes. */
static void ticks_init(void) {
  TICKS_RISCV_CTRL = 0;
  TICKS_RISCV_CYCLES = TICKS_CYCLES;
  TICKS_RISCV_CTRL = TICKS_CTRL_ENABLE;
}

static void uart_init(void) {
  const UW blocks = RESETS_IO_BANK0 | RESETS_PADS_BANK0 | RESETS_UART0;
  RESETS_RESET |= blocks;
  RESETS_RESET &= ~blocks;
  while ((RESETS_RESET_DONE & blocks) != blocks) {
  }
  PADS_BANK0_GPIO0 = PADS_UART;
  PADS_BANK0_GPIO1 = PADS_UART;
  IO_BANK0_GPIO0_CTRL = IO_FUNCSEL_UART;
  IO_BANK0_GPIO1_CTRL = IO_FUNCSEL_UART;
  UART0_IBRD = UART_IBRD_115200;
  UART0_FBRD = UART_FBRD_115200;
  UART0_LCR_H = UART_LCR_H_8N1_FIFO;
  UART0_CR = UART_CR_ENABLE_TX_RX;
}

void board_init(void) {
  clocks_init();
  ticks_init();
  uart_init();
}

void board_putc(char c) {
  while (UART0_FR & UART_FR_TXFF) {
  }
  UART0_DR = (UW)c;
}
