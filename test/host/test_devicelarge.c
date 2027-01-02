/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Device I/O with a 64-bit start number and a time limit in microseconds:
// tk_rea_dev_du(), tk_wri_dev_du(), tk_srea_dev_d(), tk_swri_dev_d() and
// tk_wai_dev_u(), and the older calls on a driver with TDA_DEV_D. The driver
// functions record which kind of packet and which unit of time they got. The
// rules that all the I/O calls share (descriptors, contexts, tasks that wait)
// are tested with tk_rea_dev() and the others in test_deviceio.c.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <tk/tkernel.h>
#include <unity.h>

#include "device.h"
#include "fakes.h"

enum { MAX_CALLS = 4 };

static int s_exinf;

static struct {
  INT execs;
  BOOL exec_large; // The driver function took a T_DEVREQ_D
  BOOL exec_us;    // ... and a limit in us
  ID exec_devid;
  INT exec_cmd;
  D exec_start;
  SZ exec_size;
  void *exec_buf;
  TMO exec_ms;
  TMO_U exec_us_value;
  ER exec_result;

  INT waits;
  BOOL wait_large;
  BOOL wait_us;
  INT wait_nreq;
  INT wait_walked; // The packets that the list links
  D wait_start[MAX_CALLS];
  BOOL wait_abort;
  TMO wait_ms;
  TMO_U wait_us_value;
  INT wait_result; // The index to complete, or a negative error
  SZ wait_asize;   // What the driver stores in the packet that it completes
  ER wait_error;
} m;

static void note_exec(ID devid, INT cmd, D start, SZ size, void *buf,
                      BOOL large, BOOL us) {
  m.execs += 1;
  m.exec_large = large;
  m.exec_us = us;
  m.exec_devid = devid;
  m.exec_cmd = cmd;
  m.exec_start = start;
  m.exec_size = size;
  m.exec_buf = buf;
}

static ER exec_ms(T_DEVREQ *d, TMO tmout, void *exinf) {
  TEST_ASSERT_EQUAL_PTR(&s_exinf, exinf);
  note_exec(d->devid, d->cmd, d->start, d->size, d->buf, FALSE, FALSE);
  m.exec_ms = tmout;
  return m.exec_result;
}

static ER exec_us(T_DEVREQ *d, TMO_U tmout_u, void *exinf) {
  TEST_ASSERT_EQUAL_PTR(&s_exinf, exinf);
  note_exec(d->devid, d->cmd, d->start, d->size, d->buf, FALSE, TRUE);
  m.exec_us_value = tmout_u;
  return m.exec_result;
}

static ER exec_d_ms(T_DEVREQ_D *d, TMO tmout, void *exinf) {
  TEST_ASSERT_EQUAL_PTR(&s_exinf, exinf);
  note_exec(d->devid, d->cmd, d->start_d, d->size, d->buf, TRUE, FALSE);
  m.exec_ms = tmout;
  return m.exec_result;
}

static ER exec_d_us(T_DEVREQ_D *d, TMO_U tmout_u, void *exinf) {
  TEST_ASSERT_EQUAL_PTR(&s_exinf, exinf);
  note_exec(d->devid, d->cmd, d->start_d, d->size, d->buf, TRUE, TRUE);
  m.exec_us_value = tmout_u;
  return m.exec_result;
}

static INT wait_packets(T_DEVREQ *devreq, INT nreq, BOOL us) {
  m.waits += 1;
  m.wait_large = FALSE;
  m.wait_us = us;
  m.wait_nreq = nreq;
  m.wait_abort = devreq->abort;
  INT index = 0;
  for (T_DEVREQ *d = devreq; d != NULL && index < MAX_CALLS;
       d = d->next, ++index) {
    m.wait_start[index] = d->start;
  }
  m.wait_walked = index;
  if (m.wait_result >= 0 && m.wait_result < nreq) {
    T_DEVREQ *done = devreq;
    for (INT i = 0; i < m.wait_result; ++i) {
      done = done->next;
    }
    done->asize = m.wait_asize;
    done->error = m.wait_error;
  }
  return m.wait_result;
}

static INT wait_packets_d(T_DEVREQ_D *devreq, INT nreq, BOOL us) {
  m.waits += 1;
  m.wait_large = TRUE;
  m.wait_us = us;
  m.wait_nreq = nreq;
  m.wait_abort = devreq->abort;
  INT index = 0;
  for (T_DEVREQ_D *d = devreq; d != NULL && index < MAX_CALLS;
       d = d->next, ++index) {
    m.wait_start[index] = d->start_d;
  }
  m.wait_walked = index;
  if (m.wait_result >= 0 && m.wait_result < nreq) {
    T_DEVREQ_D *done = devreq;
    for (INT i = 0; i < m.wait_result; ++i) {
      done = done->next;
    }
    done->asize = m.wait_asize;
    done->error = m.wait_error;
  }
  return m.wait_result;
}

static INT wait_ms(T_DEVREQ *d, INT nreq, TMO tmout, void *exinf) {
  TEST_ASSERT_EQUAL_PTR(&s_exinf, exinf);
  m.wait_ms = tmout;
  return wait_packets(d, nreq, FALSE);
}

static INT wait_us(T_DEVREQ *d, INT nreq, TMO_U tmout_u, void *exinf) {
  TEST_ASSERT_EQUAL_PTR(&s_exinf, exinf);
  m.wait_us_value = tmout_u;
  return wait_packets(d, nreq, TRUE);
}

static INT wait_d_ms(T_DEVREQ_D *d, INT nreq, TMO tmout, void *exinf) {
  TEST_ASSERT_EQUAL_PTR(&s_exinf, exinf);
  m.wait_ms = tmout;
  return wait_packets_d(d, nreq, FALSE);
}

static INT wait_d_us(T_DEVREQ_D *d, INT nreq, TMO_U tmout_u, void *exinf) {
  TEST_ASSERT_EQUAL_PTR(&s_exinf, exinf);
  m.wait_us_value = tmout_u;
  return wait_packets_d(d, nreq, TRUE);
}

// A driver whose functions take the packet and the limit that drvatr names.
static T_DDEV driver(UINT drvatr) {
  const BOOL large = (drvatr & TDA_DEV_D) != 0;
  const BOOL us = (drvatr & TDA_TMO_U) != 0;
  FP execfn = large ? (us ? (FP)exec_d_us : (FP)exec_d_ms)
                    : (us ? (FP)exec_us : (FP)exec_ms);
  FP waitfn = large ? (us ? (FP)wait_d_us : (FP)wait_d_ms)
                    : (us ? (FP)wait_us : (FP)wait_ms);
  return (T_DDEV){.exinf = &s_exinf,
                  .drvatr = drvatr,
                  .devatr = TDK_DISK_HD,
                  .nsub = 0,
                  .blksz = 512,
                  .execfn = execfn,
                  .waitfn = waitfn};
}

static void start(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  memset(&m, 0, sizeof m);
}

static ID define(const char *name, UINT drvatr) {
  const T_DDEV ddev = driver(drvatr);
  const ID devid = tk_def_dev((const UB *)name, &ddev, NULL);
  TEST_ASSERT_GREATER_THAN_MESSAGE(0, devid, name);
  return devid;
}

static ID open_ok(const char *name, UINT omode) {
  const ID dd = tk_opn_dev((const UB *)name, omode);
  TEST_ASSERT_GREATER_THAN_MESSAGE(0, dd, name);
  return dd;
}

static UINT request_count(void) {
  UINT n = 0;
  for (UINT i = 0; i < CFN_MAX_REQDEV; ++i) {
    n += tkmc_reqcbs[i].opncb != NULL;
  }
  return n;
}

// ---- The start number
// -----------------------------------------------------------------

// The 64 bits of start_d reach a driver with TDA_DEV_D in the packet of that
// driver, for a read and for a write, with a start number above 32 bits and a
// negative one.
static void test_a_64_bit_driver_gets_the_whole_start_number(void) {
  start();
  const ID devid = define("hda", TDA_DEV_D);
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  const D starts[] = {0x123456789abcLL, -(1LL << 40), INT64_MAX, INT64_MIN};
  m.wait_result = 0;
  for (UINT i = 0; i < sizeof starts / sizeof starts[0]; ++i) {
    m.exec_start = 0;
    const ID rreq = tk_rea_dev_du(dd, starts[i], buffer, 3, TMO_FEVR);
    TEST_ASSERT_GREATER_THAN_MESSAGE(0, rreq, "read");
    TEST_ASSERT_TRUE(m.exec_large);
    TEST_ASSERT_TRUE_MESSAGE(m.exec_start == starts[i], "read start");
    TEST_ASSERT_EQUAL_INT(TDC_READ, m.exec_cmd);
    TEST_ASSERT_EQUAL_INT(devid, m.exec_devid);
    TEST_ASSERT_EQUAL_INT(3, m.exec_size);
    TEST_ASSERT_EQUAL_PTR(buffer, m.exec_buf);
    m.exec_start = 0;
    const ID wreq = tk_wri_dev_du(dd, starts[i], buffer, 2, TMO_FEVR);
    TEST_ASSERT_GREATER_THAN_MESSAGE(0, wreq, "write");
    TEST_ASSERT_TRUE_MESSAGE(m.exec_start == starts[i], "write start");
    TEST_ASSERT_EQUAL_INT(TDC_WRITE, m.exec_cmd);
    TEST_ASSERT_EQUAL_INT(2, m.exec_size);
    SZ asize;
    ER ioer;
    TEST_ASSERT_EQUAL_INT(rreq, tk_wai_dev(dd, rreq, &asize, &ioer, TMO_FEVR));
    TEST_ASSERT_EQUAL_INT(wreq, tk_wai_dev(dd, wreq, &asize, &ioer, TMO_FEVR));
  }
  TEST_ASSERT_EQUAL_UINT(0, request_count());
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

// tk_rea_dev() and tk_wri_dev() work on a driver with TDA_DEV_D: the W start
// number reaches it sign-extended.
static void test_the_calls_with_a_w_start_number_work_on_a_64_bit_driver(void) {
  start();
  define("hda", TDA_DEV_D);
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  static const W starts[] = {0, 7, -1, -0x10000, INT32_MAX, INT32_MIN};
  for (UINT i = 0; i < sizeof starts / sizeof starts[0]; ++i) {
    m.execs = 0;
    m.exec_start = 0x5a5a5a5a;
    TEST_ASSERT_GREATER_THAN(0, tk_rea_dev(dd, starts[i], buffer, 1, 5));
    TEST_ASSERT_EQUAL_INT(1, m.execs);
    TEST_ASSERT_TRUE(m.exec_large);
    TEST_ASSERT_TRUE_MESSAGE(m.exec_start == (D)starts[i], "read");
    TEST_ASSERT_EQUAL_INT(5, m.exec_ms);
    m.exec_start = 0x5a5a5a5a;
    TEST_ASSERT_GREATER_THAN(0, tk_wri_dev(dd, starts[i], buffer, 1, 5));
    TEST_ASSERT_TRUE_MESSAGE(m.exec_start == (D)starts[i], "write");
  }
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

// A driver without TDA_DEV_D gets the start number as a W, when it fits.
static void test_a_32_bit_driver_gets_a_start_number_that_fits_a_w(void) {
  start();
  define("hda", 0);
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  static const D starts[] = {0,         1,         -1,         -0x10000,
                             INT32_MAX, INT32_MIN, -0x7fffffff};
  for (UINT i = 0; i < sizeof starts / sizeof starts[0]; ++i) {
    m.execs = 0;
    m.exec_start = 0x5a5a5a5a;
    TEST_ASSERT_GREATER_THAN_MESSAGE(
        0, tk_rea_dev_du(dd, starts[i], buffer, 1, TMO_FEVR), "read");
    TEST_ASSERT_EQUAL_INT(1, m.execs);
    TEST_ASSERT_FALSE(m.exec_large);
    TEST_ASSERT_TRUE_MESSAGE(m.exec_start == starts[i], "read start");
    m.exec_start = 0x5a5a5a5a;
    TEST_ASSERT_GREATER_THAN_MESSAGE(
        0, tk_wri_dev_du(dd, starts[i], buffer, 1, TMO_FEVR), "write");
    TEST_ASSERT_TRUE_MESSAGE(m.exec_start == starts[i], "write start");
  }
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

static ID call_rea(ID dd, D start) {
  char buffer[4];
  return tk_rea_dev_du(dd, start, buffer, 1, TMO_FEVR);
}
static ID call_wri(ID dd, D start) {
  char buffer[4];
  return tk_wri_dev_du(dd, start, buffer, 1, TMO_FEVR);
}
static ID call_srea(ID dd, D start) {
  char buffer[4];
  SZ asize = 0;
  return tk_srea_dev_d(dd, start, buffer, 1, &asize);
}
static ID call_swri(ID dd, D start) {
  char buffer[4];
  SZ asize = 0;
  return tk_swri_dev_d(dd, start, buffer, 1, &asize);
}

static const struct {
  const char *name;
  ID (*call)(ID dd, D start);
} s_start_calls[] = {{"tk_rea_dev_du", call_rea},
                     {"tk_wri_dev_du", call_wri},
                     {"tk_srea_dev_d", call_srea},
                     {"tk_swri_dev_d", call_swri}};

// A start number that a W cannot hold is E_PAR for a driver without TDA_DEV_D:
// the driver is not called, and no request is taken.
static void test_a_start_number_too_big_for_a_32_bit_driver_is_e_par(void) {
  start();
  define("hda", 0);
  const ID dd = open_ok("hda", TD_UPDATE);
  static const D starts[] = {(D)INT32_MAX + 1, (D)INT32_MIN - 1, 1LL << 32,
                             -(1LL << 40),     INT64_MAX,        INT64_MIN};
  for (UINT c = 0; c < sizeof s_start_calls / sizeof s_start_calls[0]; ++c) {
    for (UINT i = 0; i < sizeof starts / sizeof starts[0]; ++i) {
      host_snapshot_t before;
      host_take_snapshot(&before);
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_PAR, s_start_calls[c].call(dd, starts[i]),
                                    s_start_calls[c].name);
      host_assert_unchanged(&before, s_start_calls[c].name);
    }
  }
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, m.execs, "the driver was called");
  TEST_ASSERT_EQUAL_UINT(0, request_count());
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

// The same calls take any start number on a driver with TDA_DEV_D.
static void test_the_same_start_numbers_are_accepted_by_a_64_bit_driver(void) {
  start();
  define("hda", TDA_DEV_D);
  const ID dd = open_ok("hda", TD_UPDATE);
  m.wait_result = 0;
  for (UINT c = 0; c < sizeof s_start_calls / sizeof s_start_calls[0]; ++c) {
    TEST_ASSERT_GREATER_OR_EQUAL_MESSAGE(
        0, s_start_calls[c].call(dd, INT64_MAX), s_start_calls[c].name);
    TEST_ASSERT_GREATER_OR_EQUAL_MESSAGE(
        0, s_start_calls[c].call(dd, INT64_MIN), s_start_calls[c].name);
  }
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

// The check of the start number comes after the check of the descriptor and
// before the check of the open mode.
static void
test_the_start_number_is_checked_after_the_descriptor_and_before_the_open_mode(
    void) {
  start();
  define("hda", 0);
  TEST_ASSERT_EQUAL_INT(E_ID, call_rea(1, INT64_MAX));
  TEST_ASSERT_EQUAL_INT(E_ID, call_wri(0, INT64_MAX));
  const ID dd = open_ok("hda", TD_READ);
  TEST_ASSERT_EQUAL_INT(E_PAR, call_wri(dd, INT64_MAX));
  TEST_ASSERT_EQUAL_INT(E_OACV, call_wri(dd, 0));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

static void test_the_open_mode_applies_to_every_64_bit_start_number(void) {
  start();
  define("hda", TDA_DEV_D);
  const ID reader = open_ok("hda", TD_READ);
  static const D starts[] = {0,
                             -1,
                             -0xffff,
                             -0x10000,
                             -0x7fffffff,
                             -0x80000000LL,
                             -(1LL << 40),
                             1LL << 40,
                             -(1LL << 40) - 0x10000,
                             0xffff0000LL};
  char buffer[4];
  host_snapshot_t before;
  host_take_snapshot(&before);
  for (UINT i = 0; i < sizeof starts / sizeof starts[0]; ++i) {
    const ID ercd = tk_wri_dev_du(reader, starts[i], buffer, 1, TMO_FEVR);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OACV, ercd, "the open mode was skipped");
    host_assert_unchanged(&before, "refused write");
  }
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(reader, 0));
}

// ---- The packets
// ----------------------------------------------------------------------

// The wait calls read the size and the error of a request from the packet of
// the driver: a driver with TDA_DEV_D completes a T_DEVREQ_D.
static void test_the_wait_reads_the_result_from_the_64_bit_packet(void) {
  start();
  define("hda", TDA_DEV_D);
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  const ID req = tk_rea_dev_du(dd, 5, buffer, 4, TMO_FEVR);
  TEST_ASSERT_GREATER_THAN(0, req);
  m.wait_result = 0;
  m.wait_asize = 3;
  m.wait_error = E_IO;
  SZ asize = 0x5a5a;
  ER ioer = 0x5a5a;
  TEST_ASSERT_EQUAL_INT(req, tk_wai_dev(dd, req, &asize, &ioer, TMO_FEVR));
  TEST_ASSERT_TRUE(m.wait_large);
  TEST_ASSERT_EQUAL_INT(1, m.wait_nreq);
  TEST_ASSERT_EQUAL_INT(3, asize);
  TEST_ASSERT_EQUAL_INT(E_IO, ioer);
  TEST_ASSERT_EQUAL_UINT(0, request_count());
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

// A wait for any request gives the driver the list of the packets that are
// ready, linked by next, and the packet that it completed is the one of the
// index it returns.
static void test_a_wait_for_any_request_links_the_64_bit_packets(void) {
  start();
  define("hda", TDA_DEV_D);
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  const ID first = tk_rea_dev_du(dd, 0x100000000LL, buffer, 1, TMO_FEVR);
  const ID second = tk_wri_dev_du(dd, -0x200000000LL, buffer, 1, TMO_FEVR);
  const ID third = tk_rea_dev_du(dd, 3, buffer, 1, TMO_FEVR);
  TEST_ASSERT_GREATER_THAN(0, first);
  TEST_ASSERT_GREATER_THAN(0, second);
  TEST_ASSERT_GREATER_THAN(0, third);
  m.wait_result = 1;
  m.wait_asize = 9;
  m.wait_error = E_RONLY;
  SZ asize = 0;
  ER ioer = 0;
  TEST_ASSERT_EQUAL_INT(second, tk_wai_dev(dd, 0, &asize, &ioer, TMO_FEVR));
  TEST_ASSERT_EQUAL_INT(3, m.wait_nreq);
  TEST_ASSERT_EQUAL_INT(3, m.wait_walked);
  TEST_ASSERT_TRUE(m.wait_start[0] == 0x100000000LL);
  TEST_ASSERT_TRUE(m.wait_start[1] == -0x200000000LL);
  TEST_ASSERT_TRUE(m.wait_start[2] == 3);
  TEST_ASSERT_EQUAL_INT(9, asize);
  TEST_ASSERT_EQUAL_INT(E_RONLY, ioer);
  TEST_ASSERT_EQUAL_UINT(2, request_count());
  host_check_kernel_state();
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

// Two devices that are open at the same time, one with TDA_DEV_D, each get the
// packets of their own layout.
static void test_two_drivers_get_packets_of_their_own_layout(void) {
  start();
  define("hda", 0);
  define("hdb", TDA_DEV_D);
  const ID small = open_ok("hda", TD_UPDATE);
  const ID large = open_ok("hdb", TD_UPDATE);
  char buffer[4];
  const ID sreq = tk_rea_dev_du(small, 11, buffer, 1, TMO_FEVR);
  TEST_ASSERT_FALSE(m.exec_large);
  const ID lreq = tk_rea_dev_du(large, 0x300000000LL, buffer, 1, TMO_FEVR);
  TEST_ASSERT_TRUE(m.exec_large);
  m.wait_result = 0;
  m.wait_asize = 1;
  SZ asize = 0;
  ER ioer = 0;
  TEST_ASSERT_EQUAL_INT(lreq, tk_wai_dev(large, 0, &asize, &ioer, TMO_FEVR));
  TEST_ASSERT_TRUE(m.wait_large);
  TEST_ASSERT_TRUE(m.wait_start[0] == 0x300000000LL);
  TEST_ASSERT_EQUAL_INT(sreq, tk_wai_dev(small, 0, &asize, &ioer, TMO_FEVR));
  TEST_ASSERT_FALSE(m.wait_large);
  TEST_ASSERT_TRUE(m.wait_start[0] == 11);
  TEST_ASSERT_EQUAL_UINT(0, request_count());
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(small, 0));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(large, 0));
}

// A request that nobody waited for is ended by the close with the abort flag
// set, through the wait function of the driver and its 64-bit packet.
static void test_a_close_ends_a_64_bit_request_with_the_abort_flag(void) {
  start();
  define("hda", TDA_DEV_D);
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  TEST_ASSERT_GREATER_THAN(
      0, tk_rea_dev_du(dd, 0x400000000LL, buffer, 1, TMO_FEVR));
  m.wait_result = 0;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
  TEST_ASSERT_EQUAL_INT(1, m.waits);
  TEST_ASSERT_TRUE(m.wait_large);
  TEST_ASSERT_TRUE(m.wait_abort);
  TEST_ASSERT_TRUE(m.wait_start[0] == 0x400000000LL);
  TEST_ASSERT_EQUAL_UINT(0, request_count());
  host_check_kernel_queues();
}

// The synchronous calls start the request, wait for it, and return its error,
// with the size in asize.
static void test_the_synchronous_calls_return_the_error_and_the_size(void) {
  start();
  define("hda", TDA_DEV_D);
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  m.wait_result = 0;
  m.wait_asize = 6;
  m.wait_error = E_OK;
  SZ asize = 0x5a5a;
  TEST_ASSERT_EQUAL_INT(E_OK,
                        tk_srea_dev_d(dd, 0x500000000LL, buffer, 8, &asize));
  TEST_ASSERT_EQUAL_INT(6, asize);
  TEST_ASSERT_EQUAL_INT(TDC_READ, m.exec_cmd);
  TEST_ASSERT_TRUE(m.exec_start == 0x500000000LL);
  TEST_ASSERT_EQUAL_INT(TMO_FEVR, m.exec_ms);
  m.wait_asize = 2;
  m.wait_error = E_IO;
  asize = 0x5a5a;
  TEST_ASSERT_EQUAL_INT(E_IO,
                        tk_swri_dev_d(dd, -0x500000000LL, buffer, 8, &asize));
  TEST_ASSERT_EQUAL_INT(2, asize);
  TEST_ASSERT_EQUAL_INT(TDC_WRITE, m.exec_cmd);
  TEST_ASSERT_TRUE(m.exec_start == -0x500000000LL);
  TEST_ASSERT_EQUAL_UINT(0, request_count());
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

// A NULL asize is refused before anything starts.
static void
test_a_synchronous_call_with_a_null_asize_is_e_par_and_starts_nothing(void) {
  start();
  define("hda", TDA_DEV_D);
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_srea_dev_d(dd, 0, buffer, 1, NULL));
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_swri_dev_d(dd, 0, buffer, 1, NULL));
  host_assert_unchanged(&before, "NULL asize");
  TEST_ASSERT_EQUAL_INT(0, m.execs);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

// ---- The time limit
// -------------------------------------------------------------------

#define MS_MAX_US ((TMO_U)INT32_MAX * 1000)

// What the driver gets for a limit in us: the same number if it counts in us,
// otherwise whole ms rounded up, and at most what a TMO holds.
static const struct {
  TMO_U tmout_u;
  TMO ms;
} s_limits[] = {{TMO_POL, 0},
                {1, 1},
                {999, 1},
                {1000, 1},
                {1001, 2},
                {1500000, 1500},
                {MS_MAX_US - 1, INT32_MAX},
                {MS_MAX_US, INT32_MAX},
                {MS_MAX_US + 1, INT32_MAX},
                {INT64_MAX, INT32_MAX},
                {TMO_FEVR, TMO_FEVR}};

static void test_a_driver_in_us_gets_the_limit_as_it_is(void) {
  start();
  define("hda", TDA_TMO_U);
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  m.wait_result = 0;
  for (UINT i = 0; i < sizeof s_limits / sizeof s_limits[0]; ++i) {
    const TMO_U us = s_limits[i].tmout_u;
    m.exec_us_value = 0x5a5a;
    const ID req = tk_rea_dev_du(dd, 0, buffer, 1, us);
    TEST_ASSERT_GREATER_THAN_MESSAGE(0, req, "start");
    TEST_ASSERT_TRUE_MESSAGE(m.exec_us, "the function in us was not called");
    TEST_ASSERT_TRUE_MESSAGE(m.exec_us_value == us, "start limit");
    SZ asize;
    ER ioer;
    m.wait_us_value = 0x5a5a;
    TEST_ASSERT_EQUAL_INT(req, tk_wai_dev_u(dd, req, &asize, &ioer, us));
    TEST_ASSERT_TRUE_MESSAGE(m.wait_us, "the function in us was not called");
    TEST_ASSERT_TRUE_MESSAGE(m.wait_us_value == us, "wait limit");
  }
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

static void test_a_driver_in_ms_gets_the_limit_rounded_up_to_whole_ms(void) {
  start();
  define("hda", 0);
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  m.wait_result = 0;
  for (UINT i = 0; i < sizeof s_limits / sizeof s_limits[0]; ++i) {
    const TMO_U us = s_limits[i].tmout_u;
    m.exec_ms = 0x5a5a;
    const ID req = tk_wri_dev_du(dd, 0, buffer, 1, us);
    TEST_ASSERT_GREATER_THAN_MESSAGE(0, req, "start");
    TEST_ASSERT_FALSE_MESSAGE(m.exec_us, "the function in us was called");
    TEST_ASSERT_EQUAL_INT_MESSAGE(s_limits[i].ms, m.exec_ms, "start limit");
    SZ asize;
    ER ioer;
    m.wait_ms = 0x5a5a;
    TEST_ASSERT_EQUAL_INT(req, tk_wai_dev_u(dd, req, &asize, &ioer, us));
    TEST_ASSERT_EQUAL_INT_MESSAGE(s_limits[i].ms, m.wait_ms, "wait limit");
  }
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

// A 64-bit driver in ms gets the 64-bit packet and the same rounded limits as a
// 32-bit one, at the start and at the wait.
static void
test_a_64_bit_driver_in_ms_gets_the_limit_rounded_up_to_whole_ms(void) {
  start();
  define("hda", TDA_DEV_D);
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  m.wait_result = 0;
  for (UINT i = 0; i < sizeof s_limits / sizeof s_limits[0]; ++i) {
    const TMO_U us = s_limits[i].tmout_u;
    m.exec_ms = 0x5a5a;
    const ID req = tk_wri_dev_du(dd, 0x700000000LL, buffer, 1, us);
    TEST_ASSERT_GREATER_THAN_MESSAGE(0, req, "start");
    TEST_ASSERT_TRUE_MESSAGE(m.exec_large, "64-bit packet at start");
    TEST_ASSERT_FALSE_MESSAGE(m.exec_us, "the function in us was called");
    TEST_ASSERT_EQUAL_INT_MESSAGE(s_limits[i].ms, m.exec_ms, "start limit");
    SZ asize;
    ER ioer;
    m.wait_ms = 0x5a5a;
    TEST_ASSERT_EQUAL_INT(req, tk_wai_dev_u(dd, req, &asize, &ioer, us));
    TEST_ASSERT_TRUE_MESSAGE(m.wait_large, "64-bit packet at wait");
    TEST_ASSERT_FALSE_MESSAGE(m.wait_us, "the function in us was called");
    TEST_ASSERT_EQUAL_INT_MESSAGE(s_limits[i].ms, m.wait_ms, "wait limit");
  }
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

// The 64-bit device in us and the 64-bit device in ms: both attributes at once
// change both the packet and the limit.
static void
test_a_driver_with_both_attributes_gets_a_64_bit_packet_and_us(void) {
  start();
  define("hda", TDA_DEV_D | TDA_TMO_U);
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  // Limits above 32 bits, whose low 32 bits are negative as a TMO.
  const ID req = tk_rea_dev_du(dd, 0x600000000LL, buffer, 1, 7000000000LL);
  TEST_ASSERT_GREATER_THAN(0, req);
  TEST_ASSERT_TRUE(m.exec_large);
  TEST_ASSERT_TRUE(m.exec_us);
  TEST_ASSERT_TRUE(m.exec_start == 0x600000000LL);
  TEST_ASSERT_TRUE(m.exec_us_value == 7000000000LL);
  m.wait_result = 0;
  SZ asize;
  ER ioer;
  TEST_ASSERT_EQUAL_INT(req,
                        tk_wai_dev_u(dd, req, &asize, &ioer, 123456789012LL));
  TEST_ASSERT_TRUE(m.wait_large);
  TEST_ASSERT_TRUE(m.wait_us);
  TEST_ASSERT_TRUE(m.wait_us_value == 123456789012LL);
  // The older calls give such a driver their limit in ms, multiplied by 1000.
  const ID old = tk_rea_dev(dd, 0, buffer, 1, 25);
  TEST_ASSERT_GREATER_THAN(0, old);
  TEST_ASSERT_TRUE(m.exec_us_value == 25000);
  TEST_ASSERT_EQUAL_INT(old, tk_wai_dev(dd, old, &asize, &ioer, 40));
  TEST_ASSERT_TRUE(m.wait_us_value == 40000);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

static void test_a_limit_below_tmo_fevr_is_e_par(void) {
  start();
  define("hda", 0);
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  SZ asize;
  ER ioer;
  static const TMO_U bad[] = {TMO_FEVR - 1, INT32_MIN, INT64_MIN};
  for (UINT i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
    host_snapshot_t before;
    host_take_snapshot(&before);
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        E_PAR, tk_rea_dev_du(dd, 0, buffer, 1, bad[i]), "tk_rea_dev_du");
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        E_PAR, tk_wri_dev_du(dd, 0, buffer, 1, bad[i]), "tk_wri_dev_du");
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        E_PAR, tk_wai_dev_u(dd, 0, &asize, &ioer, bad[i]), "tk_wai_dev_u");
    host_assert_unchanged(&before, "limit below TMO_FEVR");
  }
  TEST_ASSERT_EQUAL_INT(0, m.execs);
  // The descriptor is checked first, the limit before the context and the
  // state.
  TEST_ASSERT_EQUAL_INT(E_ID, tk_rea_dev_du(0, 0, buffer, 1, TMO_FEVR - 1));
  TEST_ASSERT_EQUAL_INT(E_ID, tk_wai_dev_u(0, 0, &asize, &ioer, TMO_FEVR - 1));
  const host_context_t entered = host_enter(TRUE, FALSE);
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_rea_dev_du(dd, 0, buffer, 1, TMO_FEVR - 1));
  TEST_ASSERT_EQUAL_INT(E_PAR,
                        tk_wai_dev_u(dd, 0, &asize, &ioer, TMO_FEVR - 1));
  host_leave(entered);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

// A driver in ms keeps getting the limits of the older calls as they are.
static void test_the_older_calls_give_the_same_limit_in_either_unit(void) {
  start();
  define("hda", 0);
  define("hdb", TDA_TMO_U);
  const ID small = open_ok("hda", TD_UPDATE);
  const ID micro = open_ok("hdb", TD_UPDATE);
  char buffer[4];
  m.wait_result = 0;
  static const TMO limits[] = {TMO_POL, 1, 25, INT32_MAX, TMO_FEVR};
  for (UINT i = 0; i < sizeof limits / sizeof limits[0]; ++i) {
    SZ asize;
    ER ioer;
    const ID r1 = tk_rea_dev(small, 0, buffer, 1, limits[i]);
    TEST_ASSERT_EQUAL_INT(limits[i], m.exec_ms);
    TEST_ASSERT_EQUAL_INT(r1, tk_wai_dev(small, r1, &asize, &ioer, limits[i]));
    TEST_ASSERT_EQUAL_INT(limits[i], m.wait_ms);
    const ID r2 = tk_wri_dev(micro, 0, buffer, 1, limits[i]);
    const TMO_U expected =
        limits[i] == TMO_FEVR ? TMO_FEVR : (TMO_U)limits[i] * 1000;
    TEST_ASSERT_TRUE(m.exec_us_value == expected);
    TEST_ASSERT_EQUAL_INT(r2, tk_wai_dev(micro, r2, &asize, &ioer, limits[i]));
    TEST_ASSERT_TRUE(m.wait_us_value == expected);
  }
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(small, 0));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(micro, 0));
}

// ---- Where the calls can be made
// ------------------------------------------------------------

static ID s_dd;
static char s_buffer[4];
static SZ s_asize;
static ER s_ioer;

static ER ctx_rea(void) { return tk_rea_dev_du(s_dd, 0, s_buffer, 1, TMO_POL); }
static ER ctx_wri(void) { return tk_wri_dev_du(s_dd, 0, s_buffer, 1, TMO_POL); }
static ER ctx_srea(void) {
  return tk_srea_dev_d(s_dd, 0, s_buffer, 1, &s_asize);
}
static ER ctx_swri(void) {
  return tk_swri_dev_d(s_dd, 0, s_buffer, 1, &s_asize);
}
static ER ctx_wai(void) {
  return tk_wai_dev_u(s_dd, 1, &s_asize, &s_ioer, TMO_POL);
}

// As the calls with 32-bit numbers and limits, a call that calls a driver
// function needs a task that can wait.
static void test_every_call_is_e_ctx_where_a_task_cannot_wait(void) {
  start();
  define("hda", TDA_DEV_D | TDA_TMO_U);
  s_dd = open_ok("hda", TD_UPDATE);
  const ID req = tk_rea_dev_du(s_dd, 0, s_buffer, 1, TMO_FEVR);
  TEST_ASSERT_EQUAL_INT(1, req);
  static const struct {
    const char *name;
    ER (*call)(void);
  } calls[] = {{"tk_rea_dev_du", ctx_rea},
               {"tk_wri_dev_du", ctx_wri},
               {"tk_srea_dev_d", ctx_srea},
               {"tk_swri_dev_d", ctx_swri},
               {"tk_wai_dev_u", ctx_wai}};
  const INT execs = m.execs;
  const INT waits = m.waits;
  for (UINT i = 0; i < sizeof calls / sizeof calls[0]; ++i) {
    host_snapshot_t before;
    host_take_snapshot(&before);
    host_context_t entered = host_enter(TRUE, TRUE);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_CTX, calls[i].call(), calls[i].name);
    host_leave(entered);
    entered = host_enter(FALSE, TRUE);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_CTX, calls[i].call(), calls[i].name);
    host_leave(entered);
    tk_dis_dsp();
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_CTX, calls[i].call(), calls[i].name);
    tk_ena_dsp();
    host_assert_unchanged(&before, calls[i].name);
  }
  TEST_ASSERT_EQUAL_INT(execs, m.execs);
  TEST_ASSERT_EQUAL_INT(waits, m.waits);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(s_dd, 0));
}

// ---- The registration
// -----------------------------------------------------------------

static void test_a_driver_with_tda_dev_d_can_be_registered(void) {
  start();
  const T_DDEV large = driver(TDA_DEV_D);
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((const UB *)"hda", &large, NULL));
  const T_DDEV both = driver(TDA_DEV_D | TDA_TMO_U | TDA_OPENREQ);
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((const UB *)"hdb", &both, NULL));
  TEST_ASSERT_TRUE(TK_SUPPORT_LARGEDEV);
}

// The packets of the open descriptors have the layout of the driver, so an
// update that changes TDA_DEV_D of a device that is open would give the driver
// functions packets of the other layout. Every other change is allowed.
static void
test_an_update_cannot_change_tda_dev_d_while_the_device_is_open(void) {
  start();
  const ID devid = define("hda", 0);
  const ID dd = open_ok("hda", TD_UPDATE);
  T_DDEV update = driver(TDA_DEV_D);
  update.blksz = 1024;
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL_INT(E_BUSY, tk_def_dev((const UB *)"hda", &update, NULL));
  host_assert_unchanged(&before, "adding TDA_DEV_D");
  T_RDEV rdev = {.blksz = 0x5a5a};
  TEST_ASSERT_EQUAL_INT(devid, tk_ref_dev((const UB *)"hda", &rdev));
  TEST_ASSERT_EQUAL_INT(512, rdev.blksz);
  update = driver(TDA_TMO_U | TDA_OPENREQ);
  update.blksz = 2048;
  TEST_ASSERT_EQUAL_INT(devid, tk_def_dev((const UB *)"hda", &update, NULL));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
  TEST_ASSERT_EQUAL_INT(devid, tk_def_dev((const UB *)"hda", &update, NULL));
  update = driver(TDA_DEV_D);
  TEST_ASSERT_EQUAL_INT(devid, tk_def_dev((const UB *)"hda", &update, NULL));

  const ID dd_large = open_ok("hda", TD_UPDATE);
  update = driver(TDA_TMO_U);
  TEST_ASSERT_EQUAL_INT(E_BUSY, tk_def_dev((const UB *)"hda", &update, NULL));
  update = driver(TDA_DEV_D | TDA_TMO_U);
  TEST_ASSERT_EQUAL_INT(devid, tk_def_dev((const UB *)"hda", &update, NULL));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd_large, 0));
}

static void test_a_64_bit_driver_in_us_gets_the_limit_as_it_is(void) {
  start();
  define("hda", TDA_DEV_D | TDA_TMO_U);
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  m.wait_result = 0;
  for (UINT i = 0; i < sizeof s_limits / sizeof s_limits[0]; ++i) {
    const TMO_U us = s_limits[i].tmout_u;
    m.exec_us_value = 0x5a5a;
    const ID req = tk_rea_dev_du(dd, 0, buffer, 1, us);
    TEST_ASSERT_GREATER_THAN_MESSAGE(0, req, "start");
    TEST_ASSERT_TRUE_MESSAGE(m.exec_us, "the function in us was not called");
    TEST_ASSERT_TRUE_MESSAGE(m.exec_large, "64-bit packet at start");
    TEST_ASSERT_TRUE_MESSAGE(m.exec_us_value == us, "start limit");
    SZ asize;
    ER ioer;
    m.wait_us_value = 0x5a5a;
    TEST_ASSERT_EQUAL_INT(req, tk_wai_dev_u(dd, req, &asize, &ioer, us));
    TEST_ASSERT_TRUE_MESSAGE(m.wait_us, "the function in us was not called");
    TEST_ASSERT_TRUE_MESSAGE(m.wait_large, "64-bit packet at wait");
    TEST_ASSERT_TRUE_MESSAGE(m.wait_us_value == us, "wait limit");
  }
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

void run_devicelarge_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_a_64_bit_driver_gets_the_whole_start_number);
  RUN_TEST(test_the_calls_with_a_w_start_number_work_on_a_64_bit_driver);
  RUN_TEST(test_a_32_bit_driver_gets_a_start_number_that_fits_a_w);
  RUN_TEST(test_a_start_number_too_big_for_a_32_bit_driver_is_e_par);
  RUN_TEST(test_the_same_start_numbers_are_accepted_by_a_64_bit_driver);
  RUN_TEST(
      test_the_start_number_is_checked_after_the_descriptor_and_before_the_open_mode);
  RUN_TEST(test_the_open_mode_applies_to_every_64_bit_start_number);
  RUN_TEST(test_the_wait_reads_the_result_from_the_64_bit_packet);
  RUN_TEST(test_a_wait_for_any_request_links_the_64_bit_packets);
  RUN_TEST(test_two_drivers_get_packets_of_their_own_layout);
  RUN_TEST(test_a_close_ends_a_64_bit_request_with_the_abort_flag);
  RUN_TEST(test_the_synchronous_calls_return_the_error_and_the_size);
  RUN_TEST(
      test_a_synchronous_call_with_a_null_asize_is_e_par_and_starts_nothing);
  RUN_TEST(test_a_driver_in_us_gets_the_limit_as_it_is);
  RUN_TEST(test_a_driver_in_ms_gets_the_limit_rounded_up_to_whole_ms);
  RUN_TEST(test_a_64_bit_driver_in_ms_gets_the_limit_rounded_up_to_whole_ms);
  RUN_TEST(test_a_driver_with_both_attributes_gets_a_64_bit_packet_and_us);
  RUN_TEST(test_a_limit_below_tmo_fevr_is_e_par);
  RUN_TEST(test_the_older_calls_give_the_same_limit_in_either_unit);
  RUN_TEST(test_every_call_is_e_ctx_where_a_task_cannot_wait);
  RUN_TEST(test_a_driver_with_tda_dev_d_can_be_registered);
  RUN_TEST(test_an_update_cannot_change_tda_dev_d_while_the_device_is_open);
  RUN_TEST(test_a_64_bit_driver_in_us_gets_the_limit_as_it_is);
}
