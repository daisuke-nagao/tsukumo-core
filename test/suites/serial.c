/*
 * SPDX-FileCopyrightText: 2027 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The serial port driver of the examples (examples/serial) through the device
// calls. Most cases use a UART made of variables, so that the case decides when
// it is full and which errors a byte has. Its interrupt is real: the
// transmitter-empty interrupt of the 16550 starts the handler of the driver.
// The last cases use the 16550 itself.

#include <device/dev_ser.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "ns16550.h"
#include "qemu_virt.h"
#include "runner.h"

enum { FIRST = 3, LATER = TEST_CASE_PRIORITY + 1, SPEED = 115200 };
enum { MODE = DEV_SER_MODE_8BIT };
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
static volatile BOOL s_late_byte; // The next look is followed by a byte that
                                  // the interrupt handler sends.
static volatile BOOL s_late_byte_comes;
static volatile BOOL s_unmasked; // A call came with interrupts enabled.
static BOOL s_idle_at_configure;
static UW s_mode;
static UW s_speed;
static UINT s_out_at_configure;
static ER s_configured;
static UINT s_stops;
static INT s_break;

static void raise_interrupt(void) { out_b(UART_IER, IER_THRE); }

static void check_masked(void) {
  UINT intsts;
  DI(intsts);
  if (!isDI(intsts)) {
    s_unmasked = TRUE;
  }
  EI(intsts);
}

static ER fake_configure(UW mode, UW speed) {
  check_masked();
  if (s_configured >= E_OK) {
    s_mode = mode;
    s_speed = speed;
    s_out_at_configure = s_out_count;
    s_idle_at_configure = s_idle;
  }
  return s_configured;
}
static void fake_stop(void) {
  check_masked();
  s_stops++;
}
static INT fake_receive(UW *errors) {
  check_masked();
  out_b(UART_IER, 0);
  if (s_late_byte_comes) {
    s_late_byte_comes = FALSE;
    s_idle = FALSE;
  }
  if (s_in_next == s_in_count) {
    return -1;
  }
  *errors |= s_in_errors;
  return s_in[s_in_next++];
}
static BOOL fake_send(UB byte) {
  check_masked();
  if (s_room == 0) {
    return FALSE;
  }
  s_room--;
  s_out[s_out_count++ % sizeof s_out] = byte;
  return TRUE;
}
static void fake_transmit_interrupt(BOOL on) {
  check_masked();
  s_transmit_on = on;
}
static BOOL fake_idle(void) {
  check_masked();
  const BOOL idle = s_idle;
  if (s_late_byte) {
    s_late_byte = FALSE;
    s_late_byte_comes = TRUE;
    raise_interrupt();
  }
  return idle;
}
static void fake_break(BOOL on) {
  check_masked();
  s_break = on;
}

static const SerHw s_fake = {.intno = UART_IRQ,
                             .level = 1,
                             .configure = fake_configure,
                             .stop = fake_stop,
                             .receive = fake_receive,
                             .send = fake_send,
                             .transmit_interrupt = fake_transmit_interrupt,
                             .idle = fake_idle,
                             .set_break = fake_break};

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

// The driver keeps its settings from one case to the next.
static void open_as_it_is(void) {
  s_in_count = s_in_next = s_in_errors = 0;
  s_out_count = 0;
  s_room = sizeof s_out;
  s_idle = TRUE;
  s_late_byte = s_late_byte_comes = FALSE;
  s_unmasked = FALSE;
  s_configured = E_OK;
  s_stops = 0;
  TEST_ASSERT_EQUAL(E_OK, ser_register(&s_fake));
  open_port();
}

static void setup(void) {
  open_as_it_is();
  TMO forever = TMO_FEVR;
  UW mode = MODE;
  UW speed = SPEED;
  tk_swri_dev(s_dd, TDN_SER_SNDTMO, &forever, sizeof forever, &s_asize);
  tk_swri_dev(s_dd, TDN_SER_RCVTMO, &forever, sizeof forever, &s_asize);
  tk_swri_dev(s_dd, TDN_SER_MODE, &mode, sizeof mode, &s_asize);
  tk_swri_dev(s_dd, TDN_SER_SPEED, &speed, sizeof speed, &s_asize);
}

static void close_port(void) {
  TEST_ASSERT_EQUAL(E_OK, tk_cls_dev(s_dd, 0));
  TEST_ASSERT_FALSE(s_unmasked);
}

static ER set(W number, UW value) {
  return tk_swri_dev(s_dd, number, &value, sizeof value, &s_asize);
}
static UW get(W number) {
  UW value = 0xdeadbeef;
  TEST_ASSERT_EQUAL(E_OK,
                    tk_srea_dev(s_dd, number, &value, sizeof value, &s_asize));
  TEST_ASSERT_EQUAL(sizeof value, s_asize);
  return value;
}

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

static void a_read_ends_at_its_limit_with_the_bytes_it_has(void) {
  setup();
  TEST_ASSERT_EQUAL(E_OK, set(TDN_SER_RCVTMO, 30));
  arrive('a', 2);
  s_asize = -1;
  TEST_ASSERT_EQUAL(E_TMOUT, tk_srea_dev(s_dd, 0, s_got, 5, &s_asize));
  TEST_ASSERT_EQUAL(2, s_asize);
  TEST_ASSERT_EQUAL_MEMORY("ab", s_got, 2);
  close_port();
}

static void the_limit_starts_again_with_each_byte(void) {
  setup();
  TEST_ASSERT_EQUAL(E_OK, set(TDN_SER_RCVTMO, 500));
  test_spawn(reader, FIRST, (void *)4);
  for (UINT i = 0; i < 4; i++) {
    tk_dly_tsk(200);
    arrive((UB)('a' + i), 1);
  }
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_OK, s_result);
  TEST_ASSERT_EQUAL_MEMORY("abcd", s_got, 4);
  close_port();
}

static void a_write_ends_at_its_limit_with_a_full_ring(void) {
  setup();
  TEST_ASSERT_EQUAL(E_OK, set(TDN_SER_SNDTMO, 20));
  s_room = 0;
  TEST_ASSERT_EQUAL(E_TMOUT, tk_swri_dev(s_dd, 0, s_got, 300, &s_asize));
  TEST_ASSERT_EQUAL(SER_TX_BYTES, s_asize);
  s_room = 300;
  raise_interrupt();
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_out_count == SER_TX_BYTES, 100));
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

static void sending_does_not_extend_the_limit_of_a_read(void) {
  setup();
  TEST_ASSERT_EQUAL(E_OK, set(TDN_SER_RCVTMO, 60));
  s_room = 0;
  TEST_ASSERT_EQUAL(E_OK, tk_swri_dev(s_dd, 0, "abcdefgh", 8, &s_asize));
  test_spawn(reader, FIRST, (void *)1);
  for (UINT i = 0; i < 8; i++) {
    tk_dly_tsk(20);
    s_room = 1;
    raise_interrupt();
  }
  TEST_ASSERT_EQUAL(0, s_read);
  TEST_ASSERT_EQUAL(E_TMOUT, s_result);
  test_join_expect(1);
  close_port();
}

static void receiving_does_not_extend_the_limit_of_a_write(void) {
  setup();
  TEST_ASSERT_EQUAL(E_OK, set(TDN_SER_SNDTMO, 60));
  s_room = 0;
  test_spawn(writer, FIRST, NULL);
  for (UINT i = 0; i < 8; i++) {
    tk_dly_tsk(20);
    arrive('a', 1);
  }
  TEST_ASSERT_EQUAL(SER_TX_BYTES, s_written);
  TEST_ASSERT_EQUAL(E_TMOUT, s_result);
  test_join_expect(1);
  s_room = SER_TX_BYTES;
  raise_interrupt();
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_out_count == SER_TX_BYTES, 100));
  close_port();
}

// A byte comes just before the driver clears its event flag, or just before it
// waits. In the second case, a write of a task of higher priority follows.
static volatile BOOL s_byte_before_clear;
static volatile BOOL s_byte_before_wait;
static ID s_child;
extern ER __real_tk_clr_flg(ID flgid, UINT clrptn);
extern ER __real_tk_wai_flg(ID flgid, UINT waiptn, UINT wfmode, UINT *p_flgptn,
                            TMO tmout);

ER __wrap_tk_clr_flg(ID flgid, UINT clrptn) {
  if (s_byte_before_clear) {
    s_byte_before_clear = FALSE;
    arrive('a', 1);
  }
  return __real_tk_clr_flg(flgid, clrptn);
}

ER __wrap_tk_wai_flg(ID flgid, UINT waiptn, UINT wfmode, UINT *p_flgptn,
                     TMO tmout) {
  if (s_byte_before_wait) {
    s_byte_before_wait = FALSE;
    arrive('a', 1);
    tk_wup_tsk(s_child);
  }
  return __real_tk_wai_flg(flgid, waiptn, wfmode, p_flgptn, tmout);
}

static void a_byte_before_the_flag_is_cleared_is_read(void) {
  setup();
  TEST_ASSERT_EQUAL(E_OK, set(TDN_SER_RCVTMO, 100));
  s_byte_before_clear = TRUE;
  const ER result = tk_srea_dev(s_dd, 0, s_got, 1, &s_asize);
  s_byte_before_clear = FALSE;
  TEST_ASSERT_EQUAL(E_OK, result);
  TEST_ASSERT_EQUAL('a', s_got[0]);
  close_port();
}

static void write_a_byte_when_woken(void *arg) {
  (void)arg;
  SZ asize;
  tk_slp_tsk(TMO_FEVR);
  TEST_ASSERT_EQUAL(E_OK, tk_swri_dev(s_dd, 0, "b", 1, &asize));
  test_checkpoint();
}

static void a_byte_and_a_write_before_the_wait_end_the_read(void) {
  setup();
  TEST_ASSERT_EQUAL(E_OK, set(TDN_SER_RCVTMO, 100));
  s_child = test_spawn(write_a_byte_when_woken, FIRST, NULL);
  s_byte_before_wait = TRUE;
  const ER result = tk_srea_dev(s_dd, 0, s_got, 1, &s_asize);
  s_byte_before_wait = FALSE;
  TEST_ASSERT_EQUAL(E_OK, result);
  TEST_ASSERT_EQUAL('a', s_got[0]);
  test_join_expect(1);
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

static void a_negative_size_is_refused(void) {
  setup();
  set(TDN_SER_RCVTMO, 20);
  set(TDN_SER_SNDTMO, 20);
  TEST_ASSERT_EQUAL(E_PAR, tk_srea_dev(s_dd, 0, s_got, -1, &s_asize));
  TEST_ASSERT_EQUAL(E_PAR, tk_swri_dev(s_dd, 0, s_got, -1, &s_asize));
  close_port();
}

static void a_full_receive_ring_keeps_the_oldest_bytes(void) {
  setup();
  arrive(0, SER_RX_BYTES + 6);
  TEST_ASSERT_EQUAL_HEX32(DEV_SER_ERR_ROVR, get(TDN_SER_COMERR));
  TEST_ASSERT_EQUAL(E_OK, tk_srea_dev(s_dd, 0, s_got, 64, &s_asize));
  TEST_ASSERT_EQUAL(0, s_got[0]);
  TEST_ASSERT_EQUAL(63, s_got[63]);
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

// ---- Attributes

// The first case of the table: the others change the settings.
static void a_new_driver_has_the_initial_settings(void) {
  open_as_it_is();
  TEST_ASSERT_EQUAL(115200, s_speed);
  TEST_ASSERT_EQUAL_HEX32(DEV_SER_MODE_8BIT, s_mode);
  TEST_ASSERT_EQUAL(115200, get(TDN_SER_SPEED));
  TEST_ASSERT_EQUAL_HEX32(DEV_SER_MODE_8BIT, get(TDN_SER_MODE));
  TEST_ASSERT_EQUAL((UW)TMO_FEVR, get(TDN_SER_SNDTMO));
  TEST_ASSERT_EQUAL((UW)TMO_FEVR, get(TDN_SER_RCVTMO));
  close_port();
}

static void the_settings_outlast_a_close(void) {
  setup();
  TEST_ASSERT_EQUAL(E_OK, set(TDN_SER_SPEED, 9600));
  TEST_ASSERT_EQUAL(E_OK, set(TDN_SER_MODE, DEV_SER_MODE_7BIT));
  TEST_ASSERT_EQUAL(E_OK, set(TDN_SER_SNDTMO, 11));
  TEST_ASSERT_EQUAL(E_OK, set(TDN_SER_RCVTMO, 22));
  close_port();
  s_speed = s_mode = 0;
  open_as_it_is();
  TEST_ASSERT_EQUAL(9600, s_speed);
  TEST_ASSERT_EQUAL_HEX32(DEV_SER_MODE_7BIT, s_mode);
  TEST_ASSERT_EQUAL(9600, get(TDN_SER_SPEED));
  TEST_ASSERT_EQUAL_HEX32(DEV_SER_MODE_7BIT, get(TDN_SER_MODE));
  TEST_ASSERT_EQUAL(11, get(TDN_SER_SNDTMO));
  TEST_ASSERT_EQUAL(22, get(TDN_SER_RCVTMO));
  close_port();
}

static void the_errors_are_cleared_by_a_read(void) {
  setup();
  s_in_errors = DEV_SER_ERR_FE;
  arrive('a', 1);
  s_in_errors = DEV_SER_ERR_PE;
  arrive('a', 1);
  UW value;
  TEST_ASSERT_EQUAL(E_OK,
                    tk_srea_dev(s_dd, TDN_SER_COMERR, &value, 0, &s_asize));
  TEST_ASSERT_EQUAL(4, s_asize);
  TEST_ASSERT_EQUAL_HEX32(DEV_SER_ERR_FE | DEV_SER_ERR_PE, get(TDN_SER_COMERR));
  TEST_ASSERT_EQUAL_HEX32(0, get(TDN_SER_COMERR));
  close_port();
}

static void mode_and_speed_reach_the_uart(void) {
  setup();
  TEST_ASSERT_EQUAL(E_OK, set(TDN_SER_SPEED, 9600));
  TEST_ASSERT_EQUAL(E_OK, set(TDN_SER_MODE, DEV_SER_MODE_7BIT));
  TEST_ASSERT_EQUAL(9600, s_speed);
  TEST_ASSERT_EQUAL_HEX32(DEV_SER_MODE_7BIT, s_mode);
  s_configured = E_PAR;
  TEST_ASSERT_EQUAL(E_PAR, set(TDN_SER_SPEED, 1));
  TEST_ASSERT_EQUAL(E_PAR, set(TDN_SER_MODE, 1));
  TEST_ASSERT_EQUAL(9600, get(TDN_SER_SPEED));
  TEST_ASSERT_EQUAL_HEX32(DEV_SER_MODE_7BIT, get(TDN_SER_MODE));
  close_port();
}

static void attributes_refuse_what_they_cannot_do(void) {
  setup();
  UW value = 5;
  const W numbers[] = {TDN_SER_MODE, TDN_SER_SPEED, TDN_SER_SNDTMO,
                       TDN_SER_RCVTMO};
  for (UINT i = 0; i < 4; i++) {
    TEST_ASSERT_EQUAL(E_PAR,
                      tk_srea_dev(s_dd, numbers[i], &value, 3, &s_asize));
    TEST_ASSERT_EQUAL(E_PAR,
                      tk_swri_dev(s_dd, numbers[i], &value, 3, &s_asize));
    TEST_ASSERT_EQUAL(E_OK, tk_swri_dev(s_dd, numbers[i], &value, 0, &s_asize));
    TEST_ASSERT_EQUAL(4, s_asize);
  }
  TEST_ASSERT_EQUAL(SPEED, s_speed);
  TEST_ASSERT_EQUAL(E_PAR, set(TDN_SER_COMERR, 0));
  TEST_ASSERT_EQUAL(E_PAR,
                    tk_swri_dev(s_dd, TDN_SER_COMERR, &value, 0, &s_asize));
  TEST_ASSERT_EQUAL(E_PAR,
                    tk_srea_dev(s_dd, TDN_SER_BREAK, &value, 4, &s_asize));
  TEST_ASSERT_EQUAL(E_PAR, set(TDN_SER_RCVTMO, (UW)-2));
  TEST_ASSERT_EQUAL(E_PAR, set(-99, 0));
  TEST_ASSERT_EQUAL(E_PAR, set(-106, 0));
  TEST_ASSERT_EQUAL(E_OK, set(TDN_SER_BREAK, 2));
  TEST_ASSERT_EQUAL(1, s_break);
  TEST_ASSERT_EQUAL(E_OK, set(TDN_SER_BREAK, 0));
  TEST_ASSERT_EQUAL(0, s_break);
  close_port();
}

// ---- Close

static void a_close_ends_a_read(void) {
  setup();
  test_spawn(reader, FIRST, (void *)3);
  arrive('a', 1);
  close_port();
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_ABORT, s_result);
  TEST_ASSERT_EQUAL(1, s_stops);
}

static void a_close_ends_a_write(void) {
  setup();
  s_room = 0;
  test_spawn(writer, FIRST, NULL);
  TEST_ASSERT_EQUAL(E_BUSY, tk_swri_dev(s_dd, 0, "a", 1, &s_asize));
  TEST_ASSERT_EQUAL(E_TMOUT, tk_cls_dev(s_dd, 0));
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_ABORT, s_result);
  s_room = 1;
  open_port();
  TEST_ASSERT_EQUAL(E_OK, tk_swri_dev(s_dd, 0, "a", 1, &s_asize));
  close_port();
}

// The reader has not run since the end of its wait when the port is closed.
static void a_close_ends_a_read_that_was_just_released(void) {
  setup();
  const ID id = test_spawn(reader, LATER, (void *)1);
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL((test_task_state(id) & TTS_WAI) != 0, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_rel_wai(id));
  close_port();
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_ABORT, s_result);
}

static void free_the_uart(void *arg) {
  (void)arg;
  tk_dly_tsk(50);
  s_room = 10;
  raise_interrupt();
  tk_dly_tsk(50);
  TEST_ASSERT_EQUAL(0, s_stops);
  s_idle = TRUE;
  test_checkpoint();
}

static void a_close_waits_until_all_is_sent(void) {
  setup();
  s_room = 0;
  s_idle = FALSE;
  tk_swri_dev(s_dd, 0, "abc", 3, &s_asize);
  test_spawn(free_the_uart, FIRST, NULL);
  close_port();
  TEST_ASSERT_TRUE(s_idle);
  TEST_ASSERT_EQUAL(3, s_out_count);
  TEST_ASSERT_EQUAL(1, s_stops);
  test_join_expect(1);
}

static void set_speed(void *dd) {
  UW speed = 9600;
  SZ asize;
  s_result = tk_swri_dev((ID)(tkm_ureg)dd, TDN_SER_SPEED, &speed, sizeof speed,
                         &asize);
  test_checkpoint();
}

// Its task does not run from before the last byte leaves until after the limit.
static void a_new_speed_sees_late_that_all_is_sent(void) {
  setup();
  s_idle = FALSE;
  const ID id = test_spawn(set_speed, FIRST, (void *)(tkm_ureg)s_dd);
  TEST_ASSERT_EQUAL(E_OK, tk_sus_tsk(id));
  tk_dly_tsk(1100);
  s_idle = TRUE;
  TEST_ASSERT_EQUAL(E_OK, tk_rsm_tsk(id));
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_OK, s_result);
  close_port();
}

static void free_the_uart_slowly(void *arg) {
  (void)arg;
  for (UINT i = 0; i < 4; i++) {
    tk_dly_tsk(400);
    s_room = 1;
    raise_interrupt();
  }
  test_checkpoint();
}

static void a_close_waits_while_bytes_go_out(void) {
  setup();
  s_room = 0;
  tk_swri_dev(s_dd, 0, "abcd", 4, &s_asize);
  test_spawn(free_the_uart_slowly, FIRST, NULL);
  close_port();
  TEST_ASSERT_EQUAL(4, s_out_count);
  test_join_expect(1);
}

static void a_new_speed_waits_until_all_is_sent(void) {
  setup();
  s_room = 0;
  tk_swri_dev(s_dd, 0, "abc", 3, &s_asize);
  test_spawn(free_the_uart, FIRST, NULL);
  TEST_ASSERT_EQUAL(E_OK, set(TDN_SER_SPEED, 9600));
  TEST_ASSERT_EQUAL(3, s_out_at_configure);
  test_join_expect(1);
  close_port();
}

static void a_new_speed_gives_up_when_no_byte_leaves(void) {
  setup();
  s_room = 0;
  tk_swri_dev(s_dd, 0, "abc", 3, &s_asize);
  TEST_ASSERT_EQUAL(E_TMOUT, set(TDN_SER_SPEED, 9600));
  TEST_ASSERT_EQUAL(SPEED, s_speed);
  TEST_ASSERT_EQUAL(SPEED, get(TDN_SER_SPEED));
  s_room = 3;
  raise_interrupt();
  close_port();
}

// A whole ring leaves every 20 ms, which is how often the driver looks, and the
// writer fills it at once. So the ring is the same at every look, for longer
// than the limit of the wait for the last byte.
enum { RINGS = 60 };
static void write_rings(void *arg) {
  (void)arg;
  SZ asize;
  for (UINT i = 0; i < RINGS; i++) {
    TEST_ASSERT_EQUAL(E_OK, tk_swri_dev(s_dd, 0, s_got, SER_TX_BYTES, &asize));
  }
  test_checkpoint();
}

static void free_the_uart_for_rings(void *arg) {
  (void)arg;
  for (UINT i = 0; i < RINGS; i++) {
    tk_dly_tsk(10);
    s_room = SER_TX_BYTES;
    raise_interrupt();
  }
  test_checkpoint();
}

static void a_new_speed_waits_while_a_writer_fills_the_ring(void) {
  setup();
  s_room = 0;
  test_spawn(write_rings, FIRST, NULL);
  test_spawn(free_the_uart_for_rings, FIRST, NULL);
  TEST_ASSERT_EQUAL(E_OK, set(TDN_SER_SPEED, 9600));
  TEST_ASSERT_EQUAL(RINGS * SER_TX_BYTES, s_out_at_configure);
  test_join_expect(2);
  close_port();
}

static void set_7_bits(void *arg) {
  (void)arg;
  UW mode = DEV_SER_MODE_7BIT;
  SZ asize;
  TEST_ASSERT_EQUAL(
      E_OK, tk_swri_dev(s_dd, TDN_SER_MODE, &mode, sizeof mode, &asize));
  test_checkpoint();
}

static void a_mode_and_a_speed_of_two_tasks_are_both_set(void) {
  setup();
  s_idle = FALSE;
  test_spawn(set_7_bits, FIRST, NULL);
  test_spawn(free_the_uart, FIRST, NULL);
  TEST_ASSERT_EQUAL(E_OK, set(TDN_SER_SPEED, 9600));
  test_join_expect(2);
  TEST_ASSERT_EQUAL(9600, s_speed);
  TEST_ASSERT_EQUAL_HEX32(DEV_SER_MODE_7BIT, s_mode);
  TEST_ASSERT_EQUAL(9600, get(TDN_SER_SPEED));
  TEST_ASSERT_EQUAL_HEX32(DEV_SER_MODE_7BIT, get(TDN_SER_MODE));
  close_port();
}

static void a_close_ends_the_wait_of_a_new_speed(void) {
  setup();
  const ID dd = tk_opn_dev(SER_DEVICE_NAME, TD_UPDATE);
  TEST_ASSERT_GREATER_THAN(0, dd);
  s_idle = FALSE;
  test_spawn(set_speed, FIRST, (void *)(tkm_ureg)dd);
  TEST_ASSERT_EQUAL(E_OK, tk_cls_dev(dd, 0));
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_ABORT, s_result);
  s_idle = TRUE;
  TEST_ASSERT_EQUAL(SPEED, get(TDN_SER_SPEED));
  close_port();
}

static void aborted_read(void *dd) {
  UB byte;
  SZ asize;
  TEST_ASSERT_EQUAL(E_ABORT,
                    tk_srea_dev((ID)(tkm_ureg)dd, 0, &byte, 1, &asize));
  test_checkpoint();
}

static void aborted_write(void *dd) {
  SZ asize;
  TEST_ASSERT_EQUAL(E_ABORT,
                    tk_swri_dev((ID)(tkm_ureg)dd, 0, s_got, 300, &asize));
  test_checkpoint();
}

static void aborted_speed(void *dd) {
  UW speed = 9600;
  SZ asize;
  TEST_ASSERT_EQUAL(E_ABORT, tk_swri_dev((ID)(tkm_ureg)dd, TDN_SER_SPEED,
                                         &speed, sizeof speed, &asize));
  test_checkpoint();
}

// Closes the port under a request of another task, 8 times in 160 ms.
static void abort_8_times(void (*request)(void *dd)) {
  for (UINT i = 0; i < 8; i++) {
    tk_dly_tsk(20);
    const ID dd = tk_opn_dev(SER_DEVICE_NAME, TD_UPDATE);
    TEST_ASSERT_GREATER_THAN(0, dd);
    test_spawn(request, FIRST, (void *)(tkm_ureg)dd);
    TEST_ASSERT_EQUAL(E_OK, tk_cls_dev(dd, 0));
  }
}

static void expect_a_write_to_keep_its_limit(void (*request)(void *dd)) {
  setup();
  TEST_ASSERT_EQUAL(E_OK, set(TDN_SER_SNDTMO, 60));
  s_room = 0;
  test_spawn(writer, FIRST, NULL);
  abort_8_times(request);
  TEST_ASSERT_EQUAL(SER_TX_BYTES, s_written);
  TEST_ASSERT_EQUAL(E_TMOUT, s_result);
  test_join_expect(9);
  s_room = SER_TX_BYTES;
  raise_interrupt();
  close_port();
}

static void a_close_that_ends_a_read_keeps_the_limit_of_a_write(void) {
  expect_a_write_to_keep_its_limit(aborted_read);
}

static void a_close_that_ends_a_new_speed_keeps_the_limit_of_a_write(void) {
  expect_a_write_to_keep_its_limit(aborted_speed);
}

static void a_close_that_ends_a_write_keeps_the_limit_of_a_read(void) {
  setup();
  TEST_ASSERT_EQUAL(E_OK, set(TDN_SER_RCVTMO, 60));
  s_room = 0;
  test_spawn(reader, FIRST, (void *)1);
  abort_8_times(aborted_write);
  TEST_ASSERT_EQUAL(0, s_read);
  TEST_ASSERT_EQUAL(E_TMOUT, s_result);
  test_join_expect(9);
  s_room = SER_TX_BYTES;
  raise_interrupt();
  close_port();
}

// A UART with a FIFO can drop the interrupt of its bytes with a new setting.
static void a_byte_in_the_uart_at_a_new_speed_is_received(void) {
  setup();
  test_spawn(reader, FIRST, (void *)1);
  s_in[0] = 'a';
  s_in_next = 0;
  s_in_count = 1;
  TEST_ASSERT_EQUAL(E_OK, set(TDN_SER_SPEED, 9600));
  TEST_ASSERT_EQUAL(1, s_read);
  test_join_expect(1);
  TEST_ASSERT_EQUAL(E_OK, s_result);
  TEST_ASSERT_EQUAL('a', s_got[0]);
  close_port();
}

static void a_byte_sent_at_the_last_moment_delays_a_new_speed(void) {
  setup();
  s_late_byte = TRUE;
  test_spawn(free_the_uart, FIRST, NULL);
  TEST_ASSERT_EQUAL(E_OK, set(TDN_SER_SPEED, 9600));
  TEST_ASSERT_TRUE(s_idle_at_configure);
  test_join_expect(1);
  close_port();
}

static void a_close_gives_up_and_the_next_open_starts_empty(void) {
  setup();
  s_room = 0;
  s_in_errors = DEV_SER_ERR_FE;
  arrive('a', 1);
  tk_swri_dev(s_dd, 0, "abc", 3, &s_asize);
  TEST_ASSERT_EQUAL(E_TMOUT, tk_cls_dev(s_dd, 0));
  TEST_ASSERT_EQUAL(1, s_stops);
  s_room = 10;
  open_port();
  TEST_ASSERT_EQUAL(E_OK, tk_srea_dev(s_dd, 0, s_got, 0, &s_asize));
  TEST_ASSERT_EQUAL(0, s_asize);
  TEST_ASSERT_EQUAL(E_OK, tk_swri_dev(s_dd, 0, s_got, 0, &s_asize));
  TEST_ASSERT_EQUAL(SER_TX_BYTES, s_asize);
  TEST_ASSERT_EQUAL_HEX32(0, get(TDN_SER_COMERR));
  close_port();
}

// ---- The 16550

enum { UART_LCR = UART_BASE + 3, UART_MCR = UART_BASE + 4, MCR_LOOP = 0x10 };

static void the_16550_gets_its_line_settings(void) {
  static const struct {
    UW mode;
    UW speed;
    UB lcr;
    UH divisor;
  } good[] = {
      {DEV_SER_MODE_8BIT, 115200, 0x03, 2},
      {DEV_SER_MODE_7BIT | DEV_SER_MODE_PEVEN, 9600, 0x1a, 24},
      {DEV_SER_MODE_8BIT, 300, 0x03, 768},
      {DEV_SER_MODE_8BIT | DEV_SER_MODE_2STOP | DEV_SER_MODE_PODD, 38400, 0x0f,
       6},
  };
  static const struct {
    UW mode;
    UW speed;
  } bad[] = {{0, 115200},
             {DEV_SER_MODE_8BIT | DEV_SER_MODE_RTSEN, 115200},
             {DEV_SER_MODE_8BIT | DEV_SER_MODE_CTSEN, 115200},
             {DEV_SER_MODE_8BIT | 0x04, 115200},
             {DEV_SER_MODE_8BIT, 0},
             {DEV_SER_MODE_8BIT, 3},
             {DEV_SER_MODE_8BIT, 100000},
             {DEV_SER_MODE_8BIT, 1000000}};
  for (UINT i = 0; i < sizeof good / sizeof good[0]; i++) {
    TEST_ASSERT_EQUAL(E_OK, ns16550.configure(good[i].mode, good[i].speed));
    const UB lcr = in_b(UART_LCR);
    out_b(UART_LCR, lcr | 0x80);
    const UB low = in_b(UART_BASE);
    const UB high = in_b(UART_IER);
    out_b(UART_LCR, lcr);
    TEST_ASSERT_EQUAL_HEX8(good[i].lcr, lcr);
    TEST_ASSERT_EQUAL(good[i].divisor, high << 8 | low);
  }
  for (UINT i = 0; i < sizeof bad / sizeof bad[0]; i++) {
    TEST_ASSERT_EQUAL(E_PAR, ns16550.configure(bad[i].mode, bad[i].speed));
    TEST_ASSERT_EQUAL_HEX8(0x0f, in_b(UART_LCR));
  }
  TEST_ASSERT_EQUAL_HEX8(0x01, in_b(UART_IER));
  ns16550.transmit_interrupt(TRUE);
  TEST_ASSERT_EQUAL_HEX8(0x03, in_b(UART_IER));
  ns16550.transmit_interrupt(FALSE);
  TEST_ASSERT_EQUAL_HEX8(0x01, in_b(UART_IER));
  ns16550.set_break(TRUE);
  TEST_ASSERT_EQUAL_HEX8(0x4f, in_b(UART_LCR));
  ns16550.set_break(FALSE);
  TEST_ASSERT_EQUAL_HEX8(0x0f, in_b(UART_LCR));
  ns16550.stop();
}

// The UART sends to itself, with its interrupts off. The second byte overruns
// the first one. Reading the line status for another reason, and a new setting,
// must keep that error for the byte.
static void the_16550_reports_an_overrun_with_its_byte(void) {
  TEST_ASSERT_EQUAL(E_OK, ns16550.configure(MODE, SPEED));
  ns16550.stop();
  const UB mcr = in_b(UART_MCR);
  out_b(UART_MCR, mcr | MCR_LOOP);
  UW errors[2] = {0, 0};
  ns16550.send(1);
  ns16550.send(2);
  ns16550.idle();
  ns16550.configure(MODE, SPEED); // Ends the loop.
  ns16550.stop();
  const INT second = ns16550.receive(&errors[0]);
  out_b(UART_MCR, mcr | MCR_LOOP);
  ns16550.send(3);
  const INT third = ns16550.receive(&errors[1]);
  out_b(UART_MCR, mcr);
  TEST_ASSERT_EQUAL(2, second);
  TEST_ASSERT_EQUAL_HEX32(DEV_SER_ERR_OE, errors[0]);
  TEST_ASSERT_EQUAL(3, third);
  TEST_ASSERT_EQUAL_HEX32(0, errors[1]);
}

// Such as a key that was typed while the program started. The open ends the
// loop.
static void the_16550_keeps_a_byte_that_came_before_the_open(void) {
  TEST_ASSERT_EQUAL(E_OK, ser_register(&ns16550));
  out_b(UART_MCR, in_b(UART_MCR) | MCR_LOOP);
  out_b(UART_BASE, 'q');
  open_port();
  TEST_ASSERT_EQUAL(E_OK, set(TDN_SER_RCVTMO, 200));
  TEST_ASSERT_EQUAL(E_OK, tk_srea_dev(s_dd, 0, s_got, 1, &s_asize));
  TEST_ASSERT_EQUAL('q', s_got[0]);
  TEST_ASSERT_EQUAL(E_OK, tk_cls_dev(s_dd, 0));
}

// The UART sends to itself. A report would go to the driver, so the case
// asserts nothing until the loop is off.
static void the_16550_sends_and_receives(void) {
  static UB sent[200];
  setup();
  close_port();
  TEST_ASSERT_EQUAL(E_OK, ser_register(&ns16550));
  open_port();
  TEST_ASSERT_EQUAL(E_OK, set(TDN_SER_RCVTMO, 200));
  for (UINT i = 0; i < sizeof sent; i++) {
    sent[i] = (UB)(i * 3 + 1);
  }
  ER result = E_OK;
  const UB mcr = in_b(UART_MCR);
  out_b(UART_MCR, mcr | MCR_LOOP);
  for (UINT at = 0; at < sizeof sent && result == E_OK; at += 50) {
    result = tk_swri_dev(s_dd, 0, &sent[at], 50, &s_asize);
    if (result == E_OK) {
      result = tk_srea_dev(s_dd, 0, &s_got[at], 50, &s_asize);
    }
  }
  const ER closed = tk_cls_dev(s_dd, 0);
  out_b(UART_MCR, mcr);
  TEST_ASSERT_EQUAL(E_OK, result);
  TEST_ASSERT_EQUAL(E_OK, closed);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(sent, s_got, sizeof sent);
  TEST_ASSERT_EQUAL_HEX8(0, in_b(UART_IER));
}

static const test_case_t s_cases[] = {
    CASE(a_new_driver_has_the_initial_settings),
    CASE(a_write_goes_out_in_order),
    CASE(a_read_waits_for_its_last_byte),
    CASE(the_rings_wrap_around),
    CASE(a_read_ends_at_its_limit_with_the_bytes_it_has),
    CASE(the_limit_starts_again_with_each_byte),
    CASE(a_write_ends_at_its_limit_with_a_full_ring),
    CASE(a_write_goes_on_when_the_ring_has_room),
    CASE(a_released_wait_ends_the_read),
    CASE(sending_does_not_extend_the_limit_of_a_read),
    CASE(receiving_does_not_extend_the_limit_of_a_write),
    CASE(a_byte_before_the_flag_is_cleared_is_read),
    CASE(a_byte_and_a_write_before_the_wait_end_the_read),
    CASE(a_size_of_0_counts),
    CASE(a_negative_size_is_refused),
    CASE(a_full_receive_ring_keeps_the_oldest_bytes),
    CASE(a_second_request_of_a_direction_is_busy),
    CASE(the_errors_are_cleared_by_a_read),
    CASE(mode_and_speed_reach_the_uart),
    CASE(attributes_refuse_what_they_cannot_do),
    CASE(the_settings_outlast_a_close),
    CASE(a_close_ends_a_read),
    CASE(a_close_ends_a_write),
    CASE(a_close_ends_a_read_that_was_just_released),
    CASE(a_close_waits_until_all_is_sent),
    CASE(a_new_speed_sees_late_that_all_is_sent),
    CASE(a_close_waits_while_bytes_go_out),
    CASE(a_new_speed_waits_until_all_is_sent),
    CASE(a_new_speed_gives_up_when_no_byte_leaves),
    CASE(a_new_speed_waits_while_a_writer_fills_the_ring),
    CASE(a_mode_and_a_speed_of_two_tasks_are_both_set),
    CASE(a_close_ends_the_wait_of_a_new_speed),
    CASE(a_close_that_ends_a_read_keeps_the_limit_of_a_write),
    CASE(a_close_that_ends_a_new_speed_keeps_the_limit_of_a_write),
    CASE(a_close_that_ends_a_write_keeps_the_limit_of_a_read),
    CASE(a_byte_in_the_uart_at_a_new_speed_is_received),
    CASE(a_byte_sent_at_the_last_moment_delays_a_new_speed),
    CASE(a_close_gives_up_and_the_next_open_starts_empty),
    CASE(the_16550_gets_its_line_settings),
    CASE(the_16550_reports_an_overrun_with_its_byte),
    CASE(the_16550_keeps_a_byte_that_came_before_the_open),
    CASE(the_16550_sends_and_receives),
};
TEST_SUITE_MAIN("serial", s_cases, 3000)
