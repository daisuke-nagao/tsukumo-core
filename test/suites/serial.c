/*
 * SPDX-FileCopyrightText: 2027 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The serial port driver of the examples (examples/serial) through the device
// calls. Most cases use a UART made of variables, so that the case decides when
// it is full and which errors a byte has. Its interrupt is real: the
// transmitter-empty interrupt of the 16550 starts the handler of the driver.

#include <device/dev_ser.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "qemu_virt.h"
#include "runner.h"
#include "ser.h"

enum { FIRST = 3 };
_Static_assert(FIRST < TEST_CASE_PRIORITY, "a child must run at once");

// ---- The UART made of variables

static UB s_in[100];
static volatile UINT s_in_count;
static volatile UINT s_in_next;
static UW s_in_errors;
static UB s_out[400];
static volatile UINT s_out_count;
static volatile UINT s_room;
static volatile BOOL s_transmit_on;
static volatile BOOL s_idle;
static UW s_mode;
static UW s_speed;
static ER s_configured;
static UINT s_stops;
static INT s_break;

static ER fake_configure(UW mode, UW speed) {
  if (s_configured >= E_OK) {
    s_mode = mode;
    s_speed = speed;
  }
  return s_configured;
}
static void fake_stop(void) { s_stops++; }
static INT fake_receive(UW *errors) {
  out_b(UART_IER, 0);
  if (s_in_next == s_in_count) {
    return -1;
  }
  *errors |= s_in_errors;
  return s_in[s_in_next++];
}
static BOOL fake_send(UB byte) {
  if (s_room == 0) {
    return FALSE;
  }
  s_room--;
  s_out[s_out_count++] = byte;
  return TRUE;
}
static void fake_transmit_interrupt(BOOL on) { s_transmit_on = on; }
static BOOL fake_idle(void) { return s_idle; }
static void fake_break(BOOL on) { s_break = on; }

static const SerHw s_fake = {.intno = UART_IRQ,
                             .level = 1,
                             .configure = fake_configure,
                             .stop = fake_stop,
                             .receive = fake_receive,
                             .send = fake_send,
                             .transmit_interrupt = fake_transmit_interrupt,
                             .idle = fake_idle,
                             .set_break = fake_break};

static void raise_interrupt(void) { out_b(UART_IER, IER_THRE); }

// The bytes first, first + 1 and so on arrive.
static void arrive(UB first, UINT count) {
  for (UINT i = 0; i < count; i++) {
    s_in[i] = (UB)(first + i);
  }
  s_in_next = 0;
  s_in_count = count;
  raise_interrupt();
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_in_next == s_in_count, 100));
}

static ID s_dd;
static SZ s_asize;

static void open_port(void) {
  s_dd = tk_opn_dev(SER_DEVICE_NAME, TD_UPDATE);
  TEST_ASSERT_GREATER_THAN(0, s_dd);
}

static void setup(void) {
  s_in_count = s_in_next = s_in_errors = 0;
  s_out_count = 0;
  s_room = sizeof s_out;
  s_idle = TRUE;
  s_configured = E_OK;
  s_stops = 0;
  TEST_ASSERT_EQUAL(E_OK, ser_register(&s_fake));
  open_port();
}

static void close_port(void) { TEST_ASSERT_EQUAL(E_OK, tk_cls_dev(s_dd, 0)); }

// ---- Data

static void a_write_goes_out_in_order(void) {
  setup();
  s_room = 2;
  TEST_ASSERT_EQUAL(E_OK, tk_swri_dev(s_dd, 0, "abcde", 5, &s_asize));
  TEST_ASSERT_EQUAL(5, s_asize);
  TEST_ASSERT_EQUAL_MEMORY("ab", s_out, 2);
  TEST_ASSERT_EQUAL(2, s_out_count);
  TEST_ASSERT_TRUE(s_transmit_on);
  s_room = 100;
  raise_interrupt();
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_out_count == 5, 100));
  TEST_ASSERT_EQUAL_MEMORY("abcde", s_out, 5);
  TEST_ASSERT_FALSE(s_transmit_on);
  close_port();
}

static UB s_got[300];
static ER s_result;
static SZ s_read;
static void reader(void *size) {
  s_read = -1;
  s_result = tk_srea_dev(s_dd, 0, s_got, (SZ)(tkm_ureg)size, &s_read);
  test_checkpoint();
}

static void a_read_waits_for_its_last_byte(void) {
  setup();
  test_spawn(reader, FIRST, (void *)3);
  arrive('x', 2);
  tk_dly_tsk(20);
  TEST_ASSERT_EQUAL(-1, s_read);
  arrive('z', 1);
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_OK, s_result);
  TEST_ASSERT_EQUAL(3, s_read);
  TEST_ASSERT_EQUAL_MEMORY("xyz", s_got, 3);
  close_port();
}

static void the_rings_wrap_around(void) {
  setup();
  for (UINT round = 0; round < 12; round++) {
    UB bytes[50];
    for (UINT i = 0; i < 50; i++) {
      bytes[i] = (UB)(round * 7 + i);
    }
    s_out_count = 0;
    s_room = 0;
    TEST_ASSERT_EQUAL(E_OK, tk_swri_dev(s_dd, 0, bytes, 50, &s_asize));
    s_room = 50;
    arrive((UB)(round * 7), 50);
    TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_out_count == 50, 100));
    TEST_ASSERT_EQUAL_MEMORY(bytes, s_out, 50);
    TEST_ASSERT_EQUAL(E_OK, tk_srea_dev(s_dd, 0, s_got, 50, &s_asize));
    TEST_ASSERT_EQUAL_MEMORY(bytes, s_got, 50);
  }
  close_port();
}

static SZ s_written;
static void writer(void *arg) {
  (void)arg;
  s_written = -1;
  s_result = tk_swri_dev(s_dd, 0, s_got, 300, &s_written);
  test_checkpoint();
}

static void a_write_goes_on_when_the_ring_has_room(void) {
  setup();
  s_room = 0;
  test_spawn(writer, FIRST, NULL);
  TEST_ASSERT_EQUAL(0, s_out_count);
  s_room = 300;
  raise_interrupt();
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_OK, s_result);
  TEST_ASSERT_EQUAL(300, s_written);
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_out_count == 300, 100));
  close_port();
}

static void a_released_wait_ends_the_read(void) {
  setup();
  const ID id = test_spawn(reader, FIRST, (void *)3);
  arrive('a', 1);
  TEST_ASSERT_EQUAL(E_OK, tk_rel_wai(id));
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_RLWAI, s_result);
  TEST_ASSERT_EQUAL(1, s_read);
  close_port();
}

static void a_size_of_0_counts(void) {
  setup();
  s_room = 0;
  arrive('a', 3);
  TEST_ASSERT_EQUAL(E_OK, tk_srea_dev(s_dd, 0, s_got, 0, &s_asize));
  TEST_ASSERT_EQUAL(3, s_asize);
  tk_swri_dev(s_dd, 0, "abcd", 4, &s_asize);
  TEST_ASSERT_EQUAL(E_OK, tk_swri_dev(s_dd, 0, s_got, 0, &s_asize));
  TEST_ASSERT_EQUAL(SER_TX_BYTES - 4, s_asize);
  TEST_ASSERT_EQUAL(E_PAR, tk_srea_dev(s_dd, 1, s_got, 1, &s_asize));
  s_room = 4;
  raise_interrupt();
  close_port();
}

static void a_second_request_of_a_direction_is_busy(void) {
  setup();
  test_spawn(reader, FIRST, (void *)1);
  TEST_ASSERT_EQUAL(E_BUSY, tk_srea_dev(s_dd, 0, s_got, 1, &s_asize));
  TEST_ASSERT_EQUAL(E_OK, tk_swri_dev(s_dd, 0, "a", 1, &s_asize));
  arrive('a', 1);
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_OK, s_result);
  close_port();
}

static const test_case_t s_cases[] = {
    CASE(a_write_goes_out_in_order),
    CASE(a_read_waits_for_its_last_byte),
    CASE(the_rings_wrap_around),
    CASE(a_write_goes_on_when_the_ring_has_room),
    CASE(a_released_wait_ends_the_read),
    CASE(a_size_of_0_counts),
    CASE(a_second_request_of_a_direction_is_busy),
};
TEST_SUITE_MAIN("serial", s_cases, 3000)
