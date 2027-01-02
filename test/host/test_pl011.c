/*
 * SPDX-FileCopyrightText: 2027 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// What the serial port driver of the examples does to the registers of UART0 of
// the RP2350 (examples/serial/pl011.c), on a PC. No QEMU has this UART on
// RISC-V. The registers are variables here, and the receive FIFO is a list.

#include <device/dev_ser.h>
#include <sys/ioport.h>
#include <unity.h>

#include "pl011.h"

enum {
  BASE = 0x40070000,
  DR = 0x00,
  FR = 0x18,
  IBRD = 0x24,
  FBRD = 0x28,
  LCR_H = 0x2c,
  CR = 0x30,
  IMSC = 0x38,
  ICR = 0x44,
};

static UW s_reg[0x48];
static UINT s_cr_writes;
static UW s_cr_when_line_changed;

UD host_in(INT port, UINT width) {
  TEST_ASSERT_EQUAL(4, width);
  TEST_ASSERT_TRUE(port >= BASE && port <= BASE + ICR);
  return s_reg[port - BASE];
}

void host_out(INT port, UINT width, UD data) {
  TEST_ASSERT_EQUAL(4, width);
  TEST_ASSERT_TRUE(port >= BASE && port <= BASE + ICR);
  if (port == BASE + CR) {
    s_cr_writes++;
  }
  if (port == BASE + LCR_H) {
    // The divisor takes effect with this write.
    s_cr_when_line_changed = s_reg[CR];
    TEST_ASSERT_NOT_EQUAL(0, s_reg[IBRD]);
  }
  s_reg[port - BASE] = (UW)data;
}

void setUp(void) {
  for (UINT i = 0; i < sizeof s_reg / sizeof s_reg[0]; i++) {
    s_reg[i] = 0;
  }
  s_cr_writes = 0;
  s_reg[CR] = 0x301;
}
void tearDown(void) {}

static void the_line_settings_reach_the_registers(void) {
  static const struct {
    UW mode, speed, ibrd, fbrd, lcr;
  } cases[] = {
      // 12 MHz / 16 / 115200 = 6 + 33 / 64.
      {DEV_SER_MODE_8BIT, 115200, 6, 33, 0x70},
      {DEV_SER_MODE_7BIT | DEV_SER_MODE_PODD, 9600, 78, 8, 0x52},
      {DEV_SER_MODE_8BIT | DEV_SER_MODE_2STOP | DEV_SER_MODE_PEVEN, 750000, 1,
       0, 0x7e},
  };
  for (UINT i = 0; i < sizeof cases / sizeof cases[0]; i++) {
    setUp();
    TEST_ASSERT_EQUAL(E_OK, pl011.configure(cases[i].mode, cases[i].speed));
    TEST_ASSERT_EQUAL(cases[i].ibrd, s_reg[IBRD]);
    TEST_ASSERT_EQUAL(cases[i].fbrd, s_reg[FBRD]);
    TEST_ASSERT_EQUAL_HEX32(cases[i].lcr, s_reg[LCR_H]);
    TEST_ASSERT_EQUAL_HEX32(0, s_cr_when_line_changed);
    TEST_ASSERT_EQUAL_HEX32(0x301, s_reg[CR]);
    TEST_ASSERT_EQUAL_HEX32(0x50, s_reg[IMSC]);
    TEST_ASSERT_EQUAL_HEX32(0x7ff, s_reg[ICR]);
  }
}

static void a_refused_setting_changes_nothing(void) {
  static const struct {
    UW mode, speed;
  } cases[] = {{0, 115200},
               {DEV_SER_MODE_8BIT | DEV_SER_MODE_RTSEN, 115200},
               {DEV_SER_MODE_8BIT | DEV_SER_MODE_CTSEN, 115200},
               {DEV_SER_MODE_8BIT | 0x04, 115200},
               {0x20, 115200},
               {DEV_SER_MODE_8BIT, 0},
               {DEV_SER_MODE_8BIT, 11},
               {DEV_SER_MODE_8BIT, 750001}};
  for (UINT i = 0; i < sizeof cases / sizeof cases[0]; i++) {
    TEST_ASSERT_EQUAL(E_PAR, pl011.configure(cases[i].mode, cases[i].speed));
    TEST_ASSERT_EQUAL(0, s_cr_writes);
  }
}

static void a_byte_comes_with_its_errors(void) {
  UW errors = 0;
  s_reg[FR] = 0x10;
  TEST_ASSERT_EQUAL(-1, pl011.receive(&errors));
  s_reg[FR] = 0;
  s_reg[DR] = 0xfe;
  TEST_ASSERT_EQUAL(0xfe, pl011.receive(&errors));
  TEST_ASSERT_EQUAL_HEX32(0, errors);
  s_reg[DR] = 0x141;
  TEST_ASSERT_EQUAL(0x41, pl011.receive(&errors));
  TEST_ASSERT_EQUAL_HEX32(DEV_SER_ERR_FE, errors);
  errors = 0;
  s_reg[DR] = 0xa00;
  TEST_ASSERT_EQUAL(0, pl011.receive(&errors));
  TEST_ASSERT_EQUAL_HEX32(DEV_SER_ERR_PE | DEV_SER_ERR_OE, errors);
}

static void a_full_fifo_takes_no_byte(void) {
  s_reg[FR] = 0x20;
  TEST_ASSERT_FALSE(pl011.send('a'));
  TEST_ASSERT_EQUAL(0, s_reg[DR]);
  s_reg[FR] = 0;
  TEST_ASSERT_TRUE(pl011.send('a'));
  TEST_ASSERT_EQUAL('a', s_reg[DR]);
  s_reg[FR] = 0x08;
  TEST_ASSERT_FALSE(pl011.idle());
  s_reg[FR] = 0x90;
  TEST_ASSERT_TRUE(pl011.idle());
}

static void the_interrupts_and_the_break_change_one_bit(void) {
  pl011.transmit_interrupt(TRUE);
  TEST_ASSERT_EQUAL_HEX32(0x70, s_reg[IMSC]);
  pl011.transmit_interrupt(FALSE);
  TEST_ASSERT_EQUAL_HEX32(0x50, s_reg[IMSC]);
  pl011.stop();
  TEST_ASSERT_EQUAL_HEX32(0, s_reg[IMSC]);
  s_reg[IBRD] = 6;
  s_reg[LCR_H] = 0x70;
  pl011.set_break(TRUE);
  TEST_ASSERT_EQUAL_HEX32(0x71, s_reg[LCR_H]);
  pl011.set_break(FALSE);
  TEST_ASSERT_EQUAL_HEX32(0x70, s_reg[LCR_H]);
  TEST_ASSERT_EQUAL(33, pl011.intno);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(the_line_settings_reach_the_registers);
  RUN_TEST(a_refused_setting_changes_nothing);
  RUN_TEST(a_byte_comes_with_its_errors);
  RUN_TEST(a_full_fifo_takes_no_byte);
  RUN_TEST(the_interrupts_and_the_break_change_one_bit);
  return UNITY_END();
}
