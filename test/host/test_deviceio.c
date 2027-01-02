/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Device I/O: tk_opn_dev(), tk_cls_dev(), tk_rea_dev(), tk_wri_dev(),
// tk_srea_dev(), tk_swri_dev(), tk_wai_dev(), tk_sus_dev() and tk_evt_dev(),
// against a driver that records how it was called. A task that another task
// would have to wake (a request in a driver function when its descriptor is
// closed) cannot run here; the QEMU suite "deviceio" covers it.

#include <stddef.h>
#include <string.h>

#include <tk/tkernel.h>
#include <unity.h>

#include "device.h"
#include "fakes.h"

enum { UNTOUCHED = 0x5A5A, MAX_CALLS = 8 };

static int s_exinf;

// What the driver saw and what it is to answer.
static struct {
  BOOL reopen;
  ID nested_dd;
  INT opens;
  ID open_devid;
  UINT open_omode;
  void *open_exinf;
  BOOL open_interrupts_enabled;
  UINT open_qtskcnt;
  ER open_result;

  INT closes;
  ID close_devid;
  UINT close_option;
  ER close_result;

  INT execs;
  T_DEVREQ exec_req; // A copy of the packet at the call
  T_DEVREQ *exec_ptr;
  TMO exec_tmout;
  TMO_U exec_tmout_u;
  BOOL exec_interrupts_enabled;
  UINT exec_qtskcnt;
  ER exec_result;

  INT waits;
  INT wait_nreq;
  INT wait_walked; // The packets that the list links, whatever nreq says
  T_DEVREQ *wait_list[MAX_CALLS];
  W wait_start[MAX_CALLS]; // The start of each packet at the call
  TMO wait_tmout;
  TMO_U wait_tmout_u;
  BOOL wait_abort; // The abort flag of the first packet at the call
  UINT wait_qtskcnt;
  INT wait_result; // The index to return, or a negative error
  SZ wait_asize;   // What the wait function stores in the packet it completes
  ER wait_error;

  ID raiser;
  INT aborts;
  ID abort_tskid;
  INT abort_nreq;
  T_DEVREQ *abort_ptr;
  BOOL abort_flag;
  BOOL abort_interrupts_enabled;
  UINT abort_qtskcnt;
  INT events;
  INT event_evttyp;
  void *event_evtinf;
  void *event_exinf;
  INT event_result;
} m;

static ER open_function(ID devid, UINT omode, void *exinf) {
  m.opens += 1;
  m.open_devid = devid;
  m.open_omode = omode;
  m.open_exinf = exinf;
  m.open_interrupts_enabled = host_interrupts_enabled();
  m.open_qtskcnt = tkmc_tcbs[0].qtskcnt;
  if (m.reopen) {
    m.reopen = FALSE;
    m.nested_dd = tk_opn_dev((const UB *)"hda", TD_READ);
  }
  return m.open_result;
}

static ER close_function(ID devid, UINT option, void *exinf) {
  (void)exinf;
  m.closes += 1;
  m.close_devid = devid;
  m.close_option = option;
  if (m.reopen) {
    m.reopen = FALSE;
    m.nested_dd = tk_opn_dev((const UB *)"hda", TD_READ);
  }
  return m.close_result;
}

static ER exec_function(T_DEVREQ *devreq, TMO tmout, void *exinf) {
  TEST_ASSERT_EQUAL_PTR(&s_exinf, exinf);
  m.execs += 1;
  m.exec_ptr = devreq;
  m.exec_req = *devreq;
  m.exec_tmout = tmout;
  m.exec_interrupts_enabled = host_interrupts_enabled();
  m.exec_qtskcnt = tkmc_tcbs[0].qtskcnt;
  return m.exec_result;
}

static ER exec_function_u(T_DEVREQ *devreq, TMO_U tmout_u, void *exinf) {
  const ER ercd = exec_function(devreq, 0, exinf);
  m.exec_tmout_u = tmout_u;
  return ercd;
}

static INT wait_function(T_DEVREQ *devreq, INT nreq, TMO tmout, void *exinf) {
  TEST_ASSERT_EQUAL_PTR(&s_exinf, exinf);
  m.wait_nreq = nreq;
  m.wait_tmout = tmout;
  m.wait_qtskcnt = tkmc_tcbs[0].qtskcnt;
  m.wait_abort = devreq->abort;
  INT index = 0;
  for (T_DEVREQ *d = devreq; d != NULL && index < MAX_CALLS;
       d = d->next, ++index) {
    m.wait_list[index] = d;
    m.wait_start[index] = d->start;
  }
  m.wait_walked = index;
  if (m.raiser != 0) {
    const ID target = current->tskid;
    host_set_current(m.raiser);
    TEST_ASSERT_EQUAL_INT(E_OK, tk_ras_tex(target, 2));
    host_set_current(target);
  }
  if (m.wait_result >= 0 && m.wait_result < nreq) {
    INT i = 0;
    T_DEVREQ *done = devreq;
    for (; i < m.wait_result; ++i) {
      done = done->next;
    }
    done->asize = m.wait_asize;
    done->error = m.wait_error;
  }
  m.waits += 1;
  return m.wait_result;
}

static INT wait_function_u(T_DEVREQ *devreq, INT nreq, TMO_U tmout_u,
                           void *exinf) {
  const INT result = wait_function(devreq, nreq, 0, exinf);
  m.wait_tmout_u = tmout_u;
  return result;
}

static ER abort_function(ID tskid, T_DEVREQ *devreq, INT nreq, void *exinf) {
  (void)exinf;
  m.aborts += 1;
  m.abort_tskid = tskid;
  m.abort_nreq = nreq;
  m.abort_ptr = devreq;
  m.abort_flag = devreq->abort;
  m.abort_interrupts_enabled = host_interrupts_enabled();
  m.abort_qtskcnt = current->qtskcnt;
  return E_OK;
}

static INT event_function(INT evttyp, void *evtinf, void *exinf) {
  m.events += 1;
  m.event_evttyp = evttyp;
  m.event_evtinf = evtinf;
  m.event_exinf = exinf;
  return m.event_result;
}

static T_DDEV driver(INT nsub, UINT drvatr) {
  return (T_DDEV){.exinf = &s_exinf,
                  .drvatr = drvatr,
                  .devatr = TDK_DISK_HD,
                  .nsub = nsub,
                  .blksz = 512,
                  .openfn = (FP)open_function,
                  .closefn = (FP)close_function,
                  .execfn = (FP)exec_function,
                  .waitfn = (FP)wait_function,
                  .abortfn = (FP)abort_function,
                  .eventfn = (FP)event_function};
}

// A task that runs the calls, and a registered device "hda" with 3 subunits
// whose driver answers E_OK to everything.
static ID s_hda;

static void start(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
  memset(&m, 0, sizeof m);
  m.wait_result = 0;
  const T_DDEV ddev = driver(3, 0);
  s_hda = tk_def_dev((const UB *)"hda", &ddev, NULL);
  TEST_ASSERT_GREATER_THAN(0, s_hda);
}

static void redefine(UINT drvatr) {
  const T_DDEV ddev = driver(3, drvatr);
  TEST_ASSERT_EQUAL_INT(s_hda, tk_def_dev((const UB *)"hda", &ddev, NULL));
}

static ID open_ok(const char *name, UINT omode) {
  const ID dd = tk_opn_dev((const UB *)name, omode);
  TEST_ASSERT_GREATER_THAN_MESSAGE(0, dd, name);
  return dd;
}

static UINT open_count(void) {
  UINT n = 0;
  for (UINT i = 0; i < CFN_MAX_OPNDEV; ++i) {
    n += tkmc_opncbs[i].state != TKMC_OPN_FREE;
  }
  return n;
}

// How many semaphores the kernel can still create. It creates them all and
// deletes them again, which reorders the free list of the kernel but nothing
// else, so a leak of the descriptor's semaphore shows as a smaller number.
static UINT free_semaphores(void) {
  ID ids[CFN_MAX_SEMID];
  UINT n = 0;
  for (; n < CFN_MAX_SEMID; ++n) {
    ids[n] = tk_cre_sem(
        &(T_CSEM){.exinf = 0, .sematr = TA_TFIFO, .isemcnt = 0, .maxsem = 1});
    if (ids[n] < 0) {
      break;
    }
  }
  for (UINT i = 0; i < n; ++i) {
    TEST_ASSERT_EQUAL_INT(E_OK, tk_del_sem(ids[i]));
  }
  return n;
}

static UINT request_count(void) {
  UINT n = 0;
  for (UINT i = 0; i < CFN_MAX_REQDEV; ++i) {
    n += tkmc_reqcbs[i].opncb != NULL;
  }
  return n;
}

// ---- Opening a device
// ------------------------------------------------------------

static void
test_opening_calls_the_open_function_and_returns_a_descriptor(void) {
  start();
  const ID dd = tk_opn_dev((const UB *)"hda", TD_UPDATE);
  TEST_ASSERT_GREATER_THAN(0, dd);
  TEST_ASSERT_EQUAL_INT(1, m.opens);
  TEST_ASSERT_EQUAL_INT(s_hda, m.open_devid);
  TEST_ASSERT_EQUAL_UINT(TD_UPDATE, m.open_omode);
  TEST_ASSERT_EQUAL_PTR(&s_exinf, m.open_exinf);
  TEST_ASSERT_EQUAL_UINT(1, open_count());
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

// The driver may block in its functions, so they run with interrupts enabled,
// as a quasi-task part of the caller (tk_ref_sys() reports TSS_QTSK).
static void
test_a_driver_function_runs_with_interrupts_on_as_a_quasi_task(void) {
  start();
  const ID dd = open_ok("hda", TD_UPDATE);
  TEST_ASSERT_TRUE(m.open_interrupts_enabled);
  TEST_ASSERT_EQUAL_UINT(1, m.open_qtskcnt);
  TEST_ASSERT_EQUAL_UINT(0, tkmc_tcbs[0].qtskcnt);
  const ID req = tk_rea_dev(dd, 0, &s_exinf, 1, TMO_FEVR);
  TEST_ASSERT_GREATER_THAN(0, req);
  TEST_ASSERT_TRUE(m.exec_interrupts_enabled);
  TEST_ASSERT_EQUAL_UINT(1, m.exec_qtskcnt);
  SZ asize = 0;
  ER ioer = 0;
  TEST_ASSERT_EQUAL_INT(req, tk_wai_dev(dd, req, &asize, &ioer, TMO_FEVR));
  TEST_ASSERT_EQUAL_UINT(1, m.wait_qtskcnt);
  TEST_ASSERT_EQUAL_UINT(0, tkmc_tcbs[0].qtskcnt);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
  host_check_kernel_state();
}

static void no_task_exception_handler(INT texcd) { (void)texcd; }

static void
test_an_enabled_task_exception_aborts_the_target_driver_request(void) {
  start();
  host_use_ring(TA_RNG1);
  const ID target = host_make_task(HOST_LOW_PRIORITY);
  const T_DTEX dtex = {.texatr = TA_HLNG,
                       .texhdr = (FP)no_task_exception_handler};
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_tex(target, &dtex));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ena_tex(target, 1U << 2));

  const ID dd = open_ok("hda", TD_UPDATE);
  const ID reqid = tk_rea_dev(dd, 0, &s_exinf, 1, TMO_FEVR);
  TEST_ASSERT_GREATER_THAN(0, reqid);
  REQCB *const reqcb = &tkmc_reqcbs[reqid - 1];
  reqcb->tskid = target;
  host_tcb(target)->qtskcnt = 1;

  TEST_ASSERT_EQUAL_INT(E_OK, tk_ras_tex(target, 3));
  TEST_ASSERT_EQUAL_INT(0, m.aborts);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ras_tex(target, 2));
  TEST_ASSERT_EQUAL_INT(1, m.aborts);
  TEST_ASSERT_EQUAL_INT(target, m.abort_tskid);
  TEST_ASSERT_EQUAL_INT(1, m.abort_nreq);
  TEST_ASSERT_EQUAL_PTR(m.exec_ptr, m.abort_ptr);
  TEST_ASSERT_TRUE(m.abort_flag);
  TEST_ASSERT_TRUE(m.abort_interrupts_enabled);
  TEST_ASSERT_EQUAL_UINT(1, m.abort_qtskcnt);
  TEST_ASSERT_EQUAL_UINT(1U << 2, host_tcb(target)->pendtex);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ras_tex(target, 2));
  TEST_ASSERT_EQUAL_INT(1, m.aborts);

  reqcb->tskid = 0;
  host_tcb(target)->qtskcnt = 0;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
  host_check_kernel_state();
}

static void test_restarting_a_task_does_not_inherit_its_old_driver_wait(void) {
  start();
  host_use_ring(TA_RNG1);
  const ID target = host_make_task(HOST_LOW_PRIORITY);
  const ID dd = open_ok("hda", TD_UPDATE);
  const ID reqid = tk_rea_dev(dd, 0, &s_exinf, 1, 0);
  TEST_ASSERT_GREATER_THAN(0, reqid);
  REQCB *const r = &tkmc_reqcbs[reqid - 1];
  r->tskid = target;
  r->opncb->waireqlst = r;
  r->opncb->nwaireq = 1;
  host_tcb(target)->qtskcnt = 1;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(target));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_sta_tsk(target, 0));
  const T_DTEX dtex = {.texatr = TA_HLNG,
                       .texhdr = (FP)no_task_exception_handler};
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_tex(target, &dtex));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ena_tex(target, 1U << 2));
  host_tcb(target)->qtskcnt = 1;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ras_tex(target, 2));
  TEST_ASSERT_EQUAL_INT(0, m.aborts);
  host_tcb(target)->qtskcnt = 0;
  TEST_ASSERT_EQUAL_INT(reqid, tk_wai_dev(dd, reqid, &(SZ){0}, &(ER){0}, 0));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
  host_check_kernel_state();
}

static void test_a_repeated_wait_for_any_request_can_be_aborted_again(void) {
  start();
  const ID issuer = current->tskid;
  host_use_ring(TA_RNG1);
  host_set_current(host_make_task(HOST_LOW_PRIORITY));
  const T_DTEX dtex = {.texatr = TA_HLNG,
                       .texhdr = (FP)no_task_exception_handler};
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_tex(current->tskid, &dtex));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ena_tex(current->tskid, 1U << 2));
  const ID dd = open_ok("hda", TD_UPDATE);
  TEST_ASSERT_GREATER_THAN(0, tk_rea_dev(dd, 0, &s_exinf, 1, 0));
  TEST_ASSERT_GREATER_THAN(0, tk_rea_dev(dd, 1, &s_exinf, 1, 0));
  m.raiser = issuer;
  m.wait_result = E_ABORT;
  for (INT i = 1; i <= 2; ++i) {
    TEST_ASSERT_EQUAL_INT(E_ABORT,
                          tk_wai_dev(dd, 0, &(SZ){0}, &(ER){0}, TMO_FEVR));
    TEST_ASSERT_EQUAL_INT(i, m.aborts);
    TEST_ASSERT_EQUAL_INT(2, m.abort_nreq);
    TEST_ASSERT_EQUAL_PTR(m.wait_list[0], m.abort_ptr);
    TEST_ASSERT_FALSE(m.abort_flag);
    TEST_ASSERT_FALSE(m.wait_list[1]->abort);
  }
  m.raiser = 0;
  m.wait_result = 0;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
  host_check_kernel_state();
}

static void
test_a_logical_name_opens_a_subunit_with_the_device_id_plus_unit(void) {
  start();
  const ID sub0 = open_ok("hda0", TD_UPDATE);
  TEST_ASSERT_EQUAL_INT(s_hda + 1, m.open_devid);
  const ID sub2 = open_ok("hda2", TD_UPDATE);
  TEST_ASSERT_EQUAL_INT(s_hda + 3, m.open_devid);
  const ID last = open_ok("hda002", TD_READ);
  TEST_ASSERT_EQUAL_INT(s_hda + 3, m.open_devid);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(sub0, 0));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(sub2, 0));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(last, 0));
}

static void test_a_name_that_names_no_unit_is_e_noexs(void) {
  start();
  static const char *const names[] = {
      "hda3",    // one past the last subunit (nsub = 3 gives 0..2)
      "hdb",     // not registered
      "hd",      // a prefix of a registered name
      "hdaa",    // letters after the name
      "hda1x",   // letters after the digits
      "hda0001", // more than three digits
      "1hda",    // starts with a digit
      "",        // empty
      "hda-1",
      "abcdefghi0", // more than eight letters
  };
  host_snapshot_t before;
  host_take_snapshot(&before);
  for (UINT i = 0; i < sizeof names / sizeof names[0]; ++i) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        E_NOEXS, tk_opn_dev((const UB *)names[i], TD_UPDATE), names[i]);
  }
  host_assert_unchanged(&before, "a name that names no unit");
  TEST_ASSERT_EQUAL_INT(0, m.opens);
}

static void test_a_null_name_or_a_mode_without_read_and_write_is_e_par(void) {
  start();
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_opn_dev(NULL, TD_UPDATE));
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_opn_dev((const UB *)"hda", 0));
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_opn_dev((const UB *)"hda", TD_EXCL));
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_opn_dev((const UB *)"hda", TD_WEXCL));
  host_assert_unchanged(&before, "a call with a bad parameter");
  TEST_ASSERT_EQUAL_INT(0, m.opens);
}

// Table 1 of tk_opn_dev(): "o" where an open with the mode of the column is
// allowed next to an open with the mode of the row, "x" where it is E_BUSY. The
// modes are, in this order, R, U and W without an exclusive mode, then with
// TD_WEXCL, TD_REXCL and TD_EXCL.
static const UINT s_modes[12] = {
    TD_READ,
    TD_UPDATE,
    TD_WRITE,
    TD_READ | TD_WEXCL,
    TD_UPDATE | TD_WEXCL,
    TD_WRITE | TD_WEXCL,
    TD_READ | TD_REXCL,
    TD_UPDATE | TD_REXCL,
    TD_WRITE | TD_REXCL,
    TD_READ | TD_EXCL,
    TD_UPDATE | TD_EXCL,
    TD_WRITE | TD_EXCL,
};

static const char *const s_table[12] = {
    "oooooo"
    "xxxxxx", // R
    "ooo"
    "xxx"
    "xxx"
    "xxx", // U
    "ooo"
    "xxx"
    "ooo"
    "xxx", // W
    "oxx"
    "oxx"
    "xxx"
    "xxx", // R, TD_WEXCL
    "oxx"
    "xxx"
    "xxx"
    "xxx", // U, TD_WEXCL
    "oxx"
    "xxx"
    "oxx"
    "xxx", // W, TD_WEXCL
    "xxo"
    "xxo"
    "xxx"
    "xxx", // R, TD_REXCL
    "xxo"
    "xxx"
    "xxx"
    "xxx", // U, TD_REXCL
    "xxo"
    "xxx"
    "xxo"
    "xxx", // W, TD_REXCL
    "xxx"
    "xxx"
    "xxx"
    "xxx", // R, TD_EXCL
    "xxx"
    "xxx"
    "xxx"
    "xxx", // U, TD_EXCL
    "xxx"
    "xxx"
    "xxx"
    "xxx", // W, TD_EXCL
};

static void
test_the_open_modes_allow_what_the_specification_table_allows(void) {
  start();
  for (UINT row = 0; row < 12; ++row) {
    for (UINT column = 0; column < 12; ++column) {
      char label[64];
      snprintf(label, sizeof label, "open %#x next to %#x", s_modes[column],
               s_modes[row]);
      const ID first = open_ok("hda", s_modes[row]);
      host_snapshot_t before;
      host_take_snapshot(&before);
      const ID second = tk_opn_dev((const UB *)"hda", s_modes[column]);
      if (s_table[row][column] == 'o') {
        TEST_ASSERT_GREATER_THAN_MESSAGE(0, second, label);
        TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_cls_dev(second, 0), label);
      } else {
        TEST_ASSERT_EQUAL_INT_MESSAGE(E_BUSY, second, label);
        host_assert_unchanged(&before, label);
      }
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_cls_dev(first, 0), label);
      TEST_ASSERT_EQUAL_UINT_MESSAGE(0, open_count(), label);
    }
  }
}

// The physical device conflicts with every unit; two units do not conflict.
static void
test_a_physical_device_conflicts_with_its_units_and_units_with_each_other_do_not(
    void) {
  start();
  const ID unit0 = open_ok("hda0", TD_UPDATE | TD_EXCL);
  const ID unit1 = open_ok("hda1", TD_UPDATE | TD_EXCL);
  TEST_ASSERT_EQUAL_INT(E_BUSY, tk_opn_dev((const UB *)"hda", TD_READ));
  TEST_ASSERT_EQUAL_INT(E_BUSY, tk_opn_dev((const UB *)"hda0", TD_READ));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(unit0, 0));
  TEST_ASSERT_EQUAL_INT(E_BUSY, tk_opn_dev((const UB *)"hda", TD_READ));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(unit1, 0));
  const ID physical = open_ok("hda", TD_UPDATE | TD_EXCL);
  TEST_ASSERT_EQUAL_INT(E_BUSY, tk_opn_dev((const UB *)"hda2", TD_READ));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(physical, 0));
}

static void
test_a_unit_is_opened_by_the_driver_once_unless_it_asks_for_every_open(void) {
  start();
  const ID first = open_ok("hda1", TD_READ);
  const ID second = open_ok("hda1", TD_READ);
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, m.opens, "the second open called openfn");
  const ID other = open_ok("hda2", TD_READ);
  TEST_ASSERT_EQUAL_INT_MESSAGE(2, m.opens, "another unit was not opened");
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(first, TD_EJECT));
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, m.closes, "a descriptor was left open");
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(second, TD_EJECT));
  TEST_ASSERT_EQUAL_INT(1, m.closes);
  TEST_ASSERT_EQUAL_UINT(TD_EJECT, m.close_option);
  TEST_ASSERT_EQUAL_INT(s_hda + 2, m.close_devid);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(other, 0));
  TEST_ASSERT_EQUAL_INT(2, m.closes);

  redefine(TDA_OPENREQ);
  memset(&m, 0, sizeof m);
  const ID a = open_ok("hda1", TD_READ);
  const ID b = open_ok("hda1", TD_READ);
  TEST_ASSERT_EQUAL_INT(2, m.opens);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(a, 0));
  TEST_ASSERT_EQUAL_INT(1, m.closes);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(b, 0));
  TEST_ASSERT_EQUAL_INT(2, m.closes);
}

// TD_EJECT is for the last close of a unit only, also with TDA_OPENREQ.
static void test_eject_reaches_the_close_function_of_the_last_close_only(void) {
  start();
  redefine(TDA_OPENREQ);
  const ID a = open_ok("hda1", TD_READ);
  const ID b = open_ok("hda1", TD_READ);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(a, TD_EJECT));
  TEST_ASSERT_EQUAL_UINT(0, m.close_option);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(b, TD_EJECT));
  TEST_ASSERT_EQUAL_UINT(TD_EJECT, m.close_option);
}

static void
test_the_open_function_error_is_returned_and_nothing_stays_open(void) {
  start();
  const UINT semaphores = free_semaphores();
  m.open_result = E_IO;
  TEST_ASSERT_EQUAL_INT(E_IO, tk_opn_dev((const UB *)"hda", TD_UPDATE));
  TEST_ASSERT_EQUAL_INT(1, m.opens);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, open_count(), "a descriptor was kept");
  TEST_ASSERT_EQUAL_UINT_MESSAGE(semaphores, free_semaphores(),
                                 "the semaphore of the descriptor was kept");
  host_check_kernel_queues();
}

static void
test_no_descriptor_is_left_after_cfn_max_opndev_opens_and_e_limit(void) {
  start();
  ID dd[CFN_MAX_OPNDEV];
  for (UINT i = 0; i < CFN_MAX_OPNDEV; ++i) {
    dd[i] = open_ok("hda", TD_READ);
  }
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL_INT(E_LIMIT, tk_opn_dev((const UB *)"hda", TD_READ));
  host_assert_unchanged(&before, "an open with no descriptor left");
  for (UINT i = 0; i < CFN_MAX_OPNDEV; ++i) {
    TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd[i], 0));
  }
  TEST_ASSERT_EQUAL_UINT(0, open_count());
  host_check_kernel_queues();
}

// The semaphore that a close waits on comes from the kernel's own pool, and
// the pool is not the caller's to run out of: an open that finds no semaphore
// is E_LIMIT and leaves nothing.
static void
test_an_open_that_finds_no_semaphore_is_e_limit_and_leaves_nothing(void) {
  start();
  host_count_creatable_semaphores();
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL_INT(E_LIMIT, tk_opn_dev((const UB *)"hda", TD_READ));
  host_assert_unchanged(&before, "an open with no semaphore left");
  TEST_ASSERT_TRUE_MESSAGE(host_interrupts_enabled(),
                           "the refusal left interrupts disabled");
  TEST_ASSERT_EQUAL_INT(0, m.opens);
}

// ---- Closing a device
// ------------------------------------------------------------

static void test_closing_frees_the_descriptor_and_the_semaphore(void) {
  start();
  const UINT semaphores = free_semaphores();
  const ID dd = open_ok("hda", TD_UPDATE);
  TEST_ASSERT_EQUAL_UINT(semaphores - 1, free_semaphores());
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
  TEST_ASSERT_EQUAL_UINT(0, open_count());
  TEST_ASSERT_EQUAL_UINT_MESSAGE(semaphores, free_semaphores(),
                                 "the semaphore of the descriptor was kept");
  TEST_ASSERT_EQUAL_INT_MESSAGE(E_ID, tk_cls_dev(dd, 0), "closed twice");
  host_check_kernel_queues();
}

static void
test_the_close_function_error_is_returned_and_the_descriptor_is_freed(void) {
  start();
  const ID dd = open_ok("hda", TD_UPDATE);
  m.close_result = E_IO;
  TEST_ASSERT_EQUAL_INT(E_IO, tk_cls_dev(dd, 0));
  TEST_ASSERT_EQUAL_UINT(0, open_count());
}

static void test_a_descriptor_that_is_out_of_range_or_not_open_is_e_id(void) {
  start();
  const ID dd = open_ok("hda", TD_UPDATE);
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL_INT(E_ID, tk_cls_dev(0, 0));
  TEST_ASSERT_EQUAL_INT(E_ID, tk_cls_dev(-1, 0));
  TEST_ASSERT_EQUAL_INT(E_ID, tk_cls_dev(CFN_MAX_OPNDEV + 1, 0));
  TEST_ASSERT_EQUAL_INT(E_ID, tk_cls_dev(dd == 1 ? 2 : 1, 0));
  host_assert_unchanged(&before, "a close that found no descriptor");
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

// ---- Registering again while a device is open
// --------------------------------------------

static void
test_a_device_that_is_open_cannot_be_deleted_but_can_be_updated(void) {
  start();
  const ID dd = open_ok("hda", TD_UPDATE);
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL_INT(E_BUSY, tk_def_dev((const UB *)"hda", NULL, NULL));
  host_assert_unchanged(&before, "a delete of an open device");
  const T_DDEV update = driver(3, 0);
  TEST_ASSERT_EQUAL_INT(s_hda, tk_def_dev((const UB *)"hda", &update, NULL));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
  TEST_ASSERT_EQUAL_INT(s_hda, tk_def_dev((const UB *)"hda", NULL, NULL));
}

// ---- Ending a task inside a call
// ---------------------------------------------------

// A task that ends inside a driver function never returns to the call, and the
// application cannot repair the descriptor it left in OPENING, CLOSING or
// RETIRED (tk_cls_dev() is E_ID for it): the kernel frees it. The driver
// functions here block on s_block_sem, and HOST_EXPECT_WAIT abandons the call
// there as a switch would.
static ID s_block_sem;

static ER blocking_open_function(ID devid, UINT omode, void *exinf) {
  (void)devid;
  (void)omode;
  (void)exinf;
  tk_wai_sem(s_block_sem, 1, TMO_FEVR);
  return E_OK;
}

static ER blocking_close_function(ID devid, UINT option, void *exinf) {
  (void)devid;
  (void)option;
  (void)exinf;
  tk_wai_sem(s_block_sem, 1, TMO_FEVR);
  return E_OK;
}

static ER blocking_exec_function(T_DEVREQ *devreq, TMO tmout, void *exinf) {
  m.exec_ptr = devreq;
  (void)tmout;
  (void)exinf;
  tk_wai_sem(s_block_sem, 1, TMO_FEVR);
  return E_OK;
}

// Registers hda with the user's driver functions, and creates s_block_sem.
static void use_blocking_driver(FP openfn, FP closefn, FP execfn) {
  s_block_sem = tk_cre_sem(
      &(T_CSEM){.exinf = 0, .sematr = TA_TFIFO, .isemcnt = 0, .maxsem = 1});
  TEST_ASSERT_GREATER_THAN(0, s_block_sem);
  T_DDEV ddev = driver(3, 0);
  ddev.openfn = openfn;
  ddev.closefn = closefn;
  ddev.execfn = execfn;
  TEST_ASSERT_EQUAL_INT(s_hda, tk_def_dev((const UB *)"hda", &ddev, NULL));
}

// Nothing of the ended task is left: no descriptor, no request, no semaphore,
// and the device can be opened CFN_MAX_OPNDEV times and then deleted.
static void assert_nothing_is_left(UINT semaphores) {
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, open_count(), "a descriptor was kept");
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, request_count(), "a request was kept");
  TEST_ASSERT_EQUAL_UINT_MESSAGE(semaphores, free_semaphores(),
                                 "the semaphore of the descriptor was kept");
  TEST_ASSERT_EQUAL_INT(E_OK, tk_del_sem(s_block_sem));
  redefine(0);
  ID dd[CFN_MAX_OPNDEV];
  for (UINT i = 0; i < CFN_MAX_OPNDEV; ++i) {
    dd[i] = open_ok("hda", TD_READ);
  }
  for (UINT i = 0; i < CFN_MAX_OPNDEV; ++i) {
    TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd[i], 0));
  }
  TEST_ASSERT_EQUAL_INT(s_hda, tk_def_dev((const UB *)"hda", NULL, NULL));
  host_check_kernel_state();
}

// The opener can end between two driver calls too, where its quasi-task count
// is 0 (qtskcnt_cleared stands for that), so the cleanup cannot rely on it.
static void ends_in_the_open_function(BOOL qtskcnt_cleared) {
  start();
  const ID user = current->tskid;
  use_blocking_driver((FP)blocking_open_function, (FP)close_function,
                      (FP)exec_function);
  const UINT semaphores = free_semaphores();
  const ID opener = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(opener);
  HOST_EXPECT_WAIT(tk_opn_dev((const UB *)"hda", TD_UPDATE));
  host_set_current(user);
  TEST_ASSERT_EQUAL_UINT(1, open_count());
  if (qtskcnt_cleared) {
    host_tcb(opener)->qtskcnt = 0;
  }
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(opener));
  assert_nothing_is_left(semaphores);
}

static void
test_a_task_that_ends_in_the_open_function_leaves_no_descriptor(void) {
  ends_in_the_open_function(FALSE);
}

static void
test_an_opener_that_ends_outside_a_driver_function_leaves_no_descriptor(void) {
  ends_in_the_open_function(TRUE);
}

static void
test_a_task_that_ends_in_the_close_function_leaves_no_descriptor(void) {
  start();
  const ID user = current->tskid;
  use_blocking_driver((FP)open_function, (FP)blocking_close_function,
                      (FP)exec_function);
  const UINT semaphores = free_semaphores();
  const ID dd = open_ok("hda", TD_UPDATE);
  const ID closer = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(closer);
  HOST_EXPECT_WAIT(tk_cls_dev(dd, 0));
  host_set_current(user);
  TEST_ASSERT_EQUAL_UINT(1, open_count());
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(closer));
  assert_nothing_is_left(semaphores);
}

static INT blocking_wait_function(T_DEVREQ *devreq, INT nreq, TMO tmout,
                                  void *exinf) {
  (void)devreq;
  (void)nreq;
  (void)tmout;
  (void)exinf;
  tk_wai_sem(s_block_sem, 1, TMO_FEVR);
  return 0;
}

// The driver may still write the packet that it was handed and never finished
// with, so the descriptor of a close whose task ended keeps that request: no
// later request gets the packet. The semaphore goes, as nothing waits on it.
static void assert_the_held_packet_is_never_reused(const T_DEVREQ *held,
                                                   UINT semaphores) {
  TEST_ASSERT_EQUAL_UINT_MESSAGE(semaphores, free_semaphores(),
                                 "the semaphore of the descriptor was kept");
  TEST_ASSERT_EQUAL_INT(E_OK, tk_del_sem(s_block_sem));
  redefine(0);
  const ID other = open_ok("hda1", TD_UPDATE);
  for (UINT i = 0; i < CFN_MAX_REQDEV; ++i) {
    if (tk_rea_dev(other, 0, &s_exinf, 1, TMO_POL) < 0) {
      break;
    }
    TEST_ASSERT_NOT_EQUAL_MESSAGE(held, m.exec_ptr,
                                  "a new request got the held packet");
  }
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(other, 0));
  // The descriptor that keeps the request stays retired: its unit cannot be
  // opened and the device cannot be deleted.
  TEST_ASSERT_EQUAL_INT(E_BUSY, tk_opn_dev((const UB *)"hda", TD_READ));
  TEST_ASSERT_EQUAL_INT(E_BUSY, tk_def_dev((const UB *)"hda", NULL, NULL));
  host_check_kernel_state();
}

// A task in a driver function of the descriptor still uses it, so the
// descriptor goes when that call has returned (here: its task ends too). The
// start function never returned, so the driver may hold its packet.
static void
test_a_close_whose_task_ends_in_the_abort_wait_keeps_a_packet_the_driver_holds(
    void) {
  start();
  const ID user = current->tskid;
  use_blocking_driver((FP)open_function, (FP)close_function,
                      (FP)blocking_exec_function);
  const UINT semaphores = free_semaphores();
  const ID dd = open_ok("hda", TD_UPDATE);
  const ID starter = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(starter);
  HOST_EXPECT_WAIT(tk_rea_dev(dd, 0, &s_exinf, 1, TMO_FEVR));
  const T_DEVREQ *const held = m.exec_ptr;
  const ID closer = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(closer);
  HOST_EXPECT_WAIT(tk_cls_dev(dd, 0));
  host_set_current(user);
  TEST_ASSERT_EQUAL_INT(1, m.aborts);

  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(closer));
  TEST_ASSERT_EQUAL_UINT_MESSAGE(1, open_count(),
                                 "freed under a task in a driver function");
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(starter));
  assert_the_held_packet_is_never_reused(held, semaphores);
}

// The close waits in the wait function for a request that the driver accepted;
// its task ends there, and the driver may still complete the packet.
static void
test_a_close_whose_task_ends_in_the_wait_function_keeps_the_accepted_packet(
    void) {
  start();
  const ID user = current->tskid;
  use_blocking_driver((FP)open_function, (FP)close_function, (FP)exec_function);
  T_DDEV ddev = driver(3, 0);
  ddev.waitfn = (FP)blocking_wait_function;
  TEST_ASSERT_EQUAL_INT(s_hda, tk_def_dev((const UB *)"hda", &ddev, NULL));
  const UINT semaphores = free_semaphores();
  const ID dd = open_ok("hda", TD_UPDATE);
  TEST_ASSERT_GREATER_THAN(0, tk_rea_dev(dd, 0, &s_exinf, 1, TMO_FEVR));
  const T_DEVREQ *const held = m.exec_ptr;
  const ID closer = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(closer);
  HOST_EXPECT_WAIT(tk_cls_dev(dd, 0));
  host_set_current(user);

  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(closer));
  assert_the_held_packet_is_never_reused(held, semaphores);
}

// Whether the abort function below blocks, or returns at once.
static BOOL s_abort_blocks;

static ER blocking_abort_function(ID tskid, T_DEVREQ *devreq, INT nreq,
                                  void *exinf) {
  (void)devreq;
  (void)nreq;
  (void)exinf;
  m.aborts += 1;
  m.abort_tskid = tskid;
  if (s_abort_blocks) {
    tk_wai_sem(s_block_sem, 1, TMO_FEVR);
  }
  return E_OK;
}

enum { ABORTED_REQUESTS = 2 };

// The target is in a driver function for two requests, and the task that raises
// the task exception for it blocks in the abort function of the first call. The
// second call to the abort function never happens.
static ID s_aborted_dd;
static ID s_aborted_reqid[ABORTED_REQUESTS];
static ID s_target;
static ID s_raiser;

static void a_raiser_blocks_in_the_abort_function(void) {
  start();
  host_use_ring(TA_RNG1);
  const ID user = current->tskid;
  s_abort_blocks = TRUE;
  use_blocking_driver((FP)open_function, (FP)close_function, (FP)exec_function);
  T_DDEV ddev = driver(3, 0);
  ddev.abortfn = (FP)blocking_abort_function;
  TEST_ASSERT_EQUAL_INT(s_hda, tk_def_dev((const UB *)"hda", &ddev, NULL));
  const ID target = host_make_task(HOST_LOW_PRIORITY);
  s_target = target;
  const T_DTEX dtex = {.texatr = TA_HLNG,
                       .texhdr = (FP)no_task_exception_handler};
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_tex(target, &dtex));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ena_tex(target, 1U << 2));

  s_aborted_dd = open_ok("hda", TD_UPDATE);
  for (INT i = 0; i < ABORTED_REQUESTS; ++i) {
    s_aborted_reqid[i] = tk_rea_dev(s_aborted_dd, 0, &s_exinf, 1, TMO_FEVR);
    TEST_ASSERT_GREATER_THAN(0, s_aborted_reqid[i]);
    tkmc_reqcbs[s_aborted_reqid[i] - 1].tskid = target;
  }
  host_tcb(target)->qtskcnt = 1;

  s_raiser = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(s_raiser);
  HOST_EXPECT_WAIT(tk_ras_tex(target, 2));
  host_set_current(user);
  TEST_ASSERT_EQUAL_INT(1, m.aborts);
}

// The raiser ends, and the target's calls stay in the driver. The driver of the
// first request finished it while the abort function ran, if first_done.
static void the_raiser_ends(BOOL first_done) {
  tkmc_reqcbs[s_aborted_reqid[0] - 1].done = first_done;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(s_raiser));
}

// The raiser ends, and the target's calls return.
static void a_raiser_ends_in_the_abort_function(BOOL first_done) {
  a_raiser_blocks_in_the_abort_function();
  the_raiser_ends(first_done);
  for (INT i = 0; i < ABORTED_REQUESTS; ++i) {
    tkmc_reqcbs[s_aborted_reqid[i] - 1].tskid = 0;
  }
  host_tcb(s_target)->qtskcnt = 0;
}

// The raiser never returns to the code that frees the requests it marked, so
// the kernel does that when the raiser ends: tk_wai_dev() refuses a request
// that an abort function still uses.
static void
test_a_request_is_waited_for_after_the_task_that_aborted_it_ended_in_the_abort_function(
    void) {
  a_raiser_ends_in_the_abort_function(FALSE);
  for (INT i = 0; i < ABORTED_REQUESTS; ++i) {
    SZ asize = 0;
    ER ioer = 0;
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        s_aborted_reqid[i],
        tk_wai_dev(s_aborted_dd, s_aborted_reqid[i], &asize, &ioer, TMO_FEVR),
        "the request is still marked as in use by an abort function");
  }
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(s_aborted_dd, 0));
  host_check_kernel_state();
}

// tk_cls_dev() waits for every abort function that is running; the one whose
// task ended never returns.
static void
test_a_close_completes_after_the_task_that_aborted_a_request_ended_in_the_abort_function(
    void) {
  a_raiser_ends_in_the_abort_function(FALSE);
  const ID dd = s_aborted_dd;
  BOOL waited = FALSE;
  volatile ER ercd = E_SYS;
  HOST_TRY_WAIT(waited, ercd = tk_cls_dev(dd, 0));
  TEST_ASSERT_FALSE_MESSAGE(waited, "tk_cls_dev() waits for a task that ended");
  TEST_ASSERT_EQUAL_INT(E_OK, ercd);
  TEST_ASSERT_EQUAL_UINT(0, open_count());
  TEST_ASSERT_EQUAL_UINT(0, request_count());
  host_check_kernel_state();
}

// The driver finished the request while the abort function used its packet, so
// the request that nobody waits for any more goes with the abort.
static void
test_a_finished_request_is_freed_when_the_task_that_aborted_it_ends_in_the_abort_function(
    void) {
  a_raiser_ends_in_the_abort_function(TRUE);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(1, request_count(), "the request was kept");
  TEST_ASSERT_EQUAL_INT(E_ID, tk_wai_dev(s_aborted_dd, s_aborted_reqid[0],
                                         &(SZ){0}, &(ER){0}, 0));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(s_aborted_dd, 0));
  host_check_kernel_state();
}

// A close that already waits for the abort function of a task that then ends
// stops waiting when the target's calls have returned too: the ending of the
// raiser is one of the calls that the close counts.
static void
test_a_waiting_close_goes_on_when_the_task_that_aborted_a_request_ends_in_the_abort_function(
    void) {
  a_raiser_blocks_in_the_abort_function();
  const ID user = current->tskid;
  const ID closer = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(closer);
  HOST_EXPECT_WAIT(tk_cls_dev(s_aborted_dd, 0));
  host_set_current(user);

  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(s_target));
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(closer)->tskstat);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(s_raiser));
  TEST_ASSERT_EQUAL_UINT_MESSAGE(TTS_RDY, host_tcb(closer)->tskstat,
                                 "the close still waits for the ended raiser");
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(closer));
  host_check_kernel_state();
}

// A close that began while the raiser was in the abort function skipped the
// target's calls: the raiser had marked them as aborted. When the raiser ends,
// the calls count as not aborted again, so the close must wake up and deliver
// the abort itself. The target stays in the driver, and the wake of the close
// is all the PC can show; the QEMU suite checks what the close then does.
static void
test_a_waiting_close_is_woken_when_the_task_that_aborted_the_target_calls_ends_in_the_abort_function(
    void) {
  a_raiser_blocks_in_the_abort_function();
  const ID user = current->tskid;
  const ID closer = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(closer);
  HOST_EXPECT_WAIT(tk_cls_dev(s_aborted_dd, 0));
  host_set_current(user);
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, m.aborts,
                                "the close aborted what the raiser had");
  TEST_ASSERT_EQUAL_UINT(TTS_WAI, host_tcb(closer)->tskstat);

  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(s_raiser));
  TEST_ASSERT_EQUAL_UINT_MESSAGE(
      TTS_RDY, host_tcb(closer)->tskstat,
      "the close sleeps although the target's calls need an abort");
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(closer));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(s_target));
  host_check_kernel_state();
}

// The abort function of the raiser was cut short by its end, and the one it had
// still to call never ran: the target is still in the driver (the test does not
// undo that), so the abort of both calls must be possible again. A driver whose
// exec function returns only when its abort function has run would otherwise
// keep the close waiting. The abort function no longer blocks.
static void
test_a_close_calls_the_abort_function_for_every_call_that_the_ended_raiser_had_marked(
    void) {
  a_raiser_blocks_in_the_abort_function();
  const ID user = current->tskid;
  the_raiser_ends(FALSE);
  TEST_ASSERT_EQUAL_INT(1, m.aborts);
  s_abort_blocks = FALSE;

  const ID closer = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(closer);
  HOST_EXPECT_WAIT(tk_cls_dev(s_aborted_dd, 0)); // For the target's calls
  host_set_current(user);
  TEST_ASSERT_EQUAL_INT_MESSAGE(
      1 + ABORTED_REQUESTS, m.aborts,
      "the close did not call the abort function for each call of the target");
  TEST_ASSERT_EQUAL_INT(s_target, m.abort_tskid);

  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(closer));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(s_target));
  host_check_kernel_state();
}

// The same for a second task exception, which aborts what the first one left.
static void
test_a_task_exception_calls_the_abort_function_for_every_call_that_the_ended_raiser_had_marked(
    void) {
  a_raiser_blocks_in_the_abort_function();
  const ID user = current->tskid;
  the_raiser_ends(FALSE);
  TEST_ASSERT_EQUAL_INT(1, m.aborts);
  s_abort_blocks = FALSE;

  const ID second_raiser = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(second_raiser);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ras_tex(s_target, 2));
  host_set_current(user);
  TEST_ASSERT_EQUAL_INT_MESSAGE(
      1 + ABORTED_REQUESTS, m.aborts,
      "the task exception did not call the abort function for each call");

  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(second_raiser));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(s_target));
  host_check_kernel_state();
}

// ---- A device name is at most L_DEVNM characters
// ----------------------------------

static void
test_a_name_longer_than_l_devnm_is_e_noexs_though_its_parts_fit(void) {
  start();
  const T_DDEV ten_units = driver(10, 0);
  TEST_ASSERT_GREATER_THAN(
      0, tk_def_dev((const UB *)"abcdefg", &ten_units, NULL)); // 7 letters
  TEST_ASSERT_GREATER_THAN(
      0, tk_def_dev((const UB *)"abcde", &ten_units, NULL)); // 5 letters
  static const char *const too_long[] = {"abcdefg00", "abcdefg000",
                                         "abcdefg09"};
  host_snapshot_t before;
  host_take_snapshot(&before);
  for (UINT i = 0; i < sizeof too_long / sizeof too_long[0]; ++i) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        E_NOEXS, tk_opn_dev((const UB *)too_long[i], TD_UPDATE), too_long[i]);
  }
  host_assert_unchanged(&before, "a name longer than L_DEVNM");
  // Eight characters, and leading zeros that fit, name units.
  const ID last_fit = open_ok("abcdefg9", TD_UPDATE);
  const ID zeros = open_ok("abcde003", TD_UPDATE);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(last_fit, 0));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(zeros, 0));
}

// ---- Starting a request
// ----------------------------------------------------------

static void
test_a_read_hands_the_driver_a_packet_with_the_call_parameters(void) {
  start();
  const ID dd = open_ok("hda1", TD_UPDATE);
  static char buffer[16];
  const ID req = tk_rea_dev(dd, 7, buffer, 3, 25);
  TEST_ASSERT_GREATER_THAN(0, req);
  TEST_ASSERT_EQUAL_INT(1, m.execs);
  TEST_ASSERT_EQUAL_INT(s_hda + 2, m.exec_req.devid);
  TEST_ASSERT_EQUAL_INT(TDC_READ, m.exec_req.cmd);
  TEST_ASSERT_FALSE(m.exec_req.abort);
  TEST_ASSERT_EQUAL_INT(7, m.exec_req.start);
  TEST_ASSERT_EQUAL_INT(3, m.exec_req.size);
  TEST_ASSERT_EQUAL_PTR(buffer, m.exec_req.buf);
  TEST_ASSERT_EQUAL_INT(25, m.exec_tmout);
  TEST_ASSERT_EQUAL_UINT(1, request_count());
  const ID wreq = tk_wri_dev(dd, 9, buffer, 5, TMO_POL);
  TEST_ASSERT_GREATER_THAN(0, wreq);
  TEST_ASSERT_NOT_EQUAL(req, wreq);
  TEST_ASSERT_EQUAL_INT(TDC_WRITE, m.exec_req.cmd);
  TEST_ASSERT_EQUAL_INT(9, m.exec_req.start);
  TEST_ASSERT_EQUAL_INT(TMO_POL, m.exec_tmout);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
  TEST_ASSERT_EQUAL_UINT(0, request_count());
}

// A driver with TDA_TMO_U counts in microseconds; the call counts in
// milliseconds, and TMO_POL and TMO_FEVR keep their meaning.
static void
test_a_driver_that_counts_in_microseconds_gets_the_time_limit_in_microseconds(
    void) {
  start();
  T_DDEV ddev = driver(3, TDA_TMO_U);
  ddev.execfn = (FP)exec_function_u;
  ddev.waitfn = (FP)wait_function_u;
  TEST_ASSERT_EQUAL_INT(s_hda, tk_def_dev((const UB *)"hda", &ddev, NULL));
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  ID req = tk_rea_dev(dd, 0, buffer, 1, 25);
  TEST_ASSERT_EQUAL_INT64(25000, m.exec_tmout_u);
  tk_wai_dev(dd, req, &(SZ){0}, &(ER){0}, 40);
  TEST_ASSERT_EQUAL_INT64(40000, m.wait_tmout_u);
  req = tk_rea_dev(dd, 0, buffer, 1, TMO_POL);
  TEST_ASSERT_EQUAL_INT64(TMO_POL, m.exec_tmout_u);
  tk_wai_dev(dd, req, &(SZ){0}, &(ER){0}, TMO_POL);
  TEST_ASSERT_EQUAL_INT64(TMO_POL, m.wait_tmout_u);
  req = tk_rea_dev(dd, 0, buffer, 1, TMO_FEVR);
  TEST_ASSERT_EQUAL_INT64(TMO_FEVR, m.exec_tmout_u);
  tk_wai_dev(dd, req, &(SZ){0}, &(ER){0}, TMO_FEVR);
  TEST_ASSERT_EQUAL_INT64(TMO_FEVR, m.wait_tmout_u);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

static void test_a_mode_that_does_not_allow_the_direction_is_e_oacv(void) {
  start();
  const ID reader = open_ok("hda", TD_READ);
  const ID writer = open_ok("hda", TD_WRITE);
  char buffer[4];
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL_INT(E_OACV, tk_wri_dev(reader, 0, buffer, 1, TMO_FEVR));
  TEST_ASSERT_EQUAL_INT(E_OACV, tk_rea_dev(writer, 0, buffer, 1, TMO_FEVR));
  host_assert_unchanged(&before, "a request the open mode forbids");
  TEST_ASSERT_EQUAL_INT(0, m.execs);
  const ID r = tk_rea_dev(reader, 0, buffer, 1, TMO_FEVR);
  TEST_ASSERT_GREATER_THAN(0, r);
  const ID w = tk_wri_dev(writer, 0, buffer, 1, TMO_FEVR);
  TEST_ASSERT_GREATER_THAN(0, w);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(reader, 0));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(writer, 0));
}

static void test_an_open_cannot_race_driver_setup_or_teardown(void) {
  start();
  m.reopen = TRUE;
  m.open_result = E_IO;
  TEST_ASSERT_EQUAL_INT(E_IO, tk_opn_dev((const UB *)"hda", TD_READ));
  TEST_ASSERT_EQUAL_INT(E_BUSY, m.nested_dd);
  m.open_result = E_OK;
  const ID dd = open_ok("hda", TD_READ);
  m.reopen = TRUE;
  m.nested_dd = 0;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
  TEST_ASSERT_EQUAL_INT(E_BUSY, m.nested_dd);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(open_ok("hda", TD_READ), 0));
  TEST_ASSERT_EQUAL_INT(3, m.opens);
}

static void test_the_open_mode_applies_to_attribute_data(void) {
  start();
  const ID reader = open_ok("hda", TD_READ);
  const ID writer = open_ok("hda", TD_WRITE);
  char buffer[4];
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL_INT(E_OACV, tk_wri_dev(reader, -0x10000, buffer, 1, 0));
  TEST_ASSERT_EQUAL_INT(E_OACV, tk_rea_dev(writer, -0x7fffffff, buffer, 1, 0));
  TEST_ASSERT_EQUAL_INT(E_OACV, tk_wri_dev(reader, -0xffff, buffer, 1, 0));
  TEST_ASSERT_EQUAL_INT(E_OACV, tk_wri_dev(reader, 0x7fffffff, buffer, 1, 0));
  TEST_ASSERT_EQUAL_INT(E_OACV,
                        tk_rea_dev(writer, -0x80000000LL, buffer, 1, 0));
  host_assert_unchanged(&before, "a refused attribute request");
  TEST_ASSERT_EQUAL_INT(0, m.execs);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(reader, 0));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(writer, 0));
}

static void
test_the_start_function_error_is_returned_and_no_request_is_kept(void) {
  start();
  const ID dd = open_ok("hda", TD_UPDATE);
  m.exec_result = E_IO;
  char buffer[4];
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL_INT(E_IO, tk_rea_dev(dd, 0, buffer, 1, TMO_FEVR));
  TEST_ASSERT_EQUAL_INT(1, m.execs);
  host_assert_unchanged(&before, "a request that the driver refused");
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

static void test_a_driver_without_a_start_function_is_e_nospt(void) {
  start();
  T_DDEV ddev = driver(3, 0);
  ddev.execfn = NULL;
  TEST_ASSERT_EQUAL_INT(s_hda, tk_def_dev((const UB *)"hda", &ddev, NULL));
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL_INT(E_NOSPT, tk_rea_dev(dd, 0, buffer, 1, TMO_FEVR));
  host_assert_unchanged(&before,
                        "a request of a driver with no start function");
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

static void test_requests_are_limited_to_cfn_max_reqdev_and_then_e_limit(void) {
  start();
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  ID reqs[CFN_MAX_REQDEV];
  for (UINT i = 0; i < CFN_MAX_REQDEV; ++i) {
    reqs[i] = tk_rea_dev(dd, 0, buffer, 1, TMO_FEVR);
    TEST_ASSERT_GREATER_THAN(0, reqs[i]);
  }
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL_INT(E_LIMIT, tk_rea_dev(dd, 0, buffer, 1, TMO_FEVR));
  host_assert_unchanged(&before, "a request with none left");
  // Waiting for one request frees its entry.
  SZ asize;
  ER ioer;
  TEST_ASSERT_EQUAL_INT(reqs[3],
                        tk_wai_dev(dd, reqs[3], &asize, &ioer, TMO_FEVR));
  TEST_ASSERT_GREATER_THAN(0, tk_rea_dev(dd, 0, buffer, 1, TMO_FEVR));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
  TEST_ASSERT_EQUAL_UINT(0, request_count());
}

static void
test_a_bad_descriptor_or_time_limit_is_refused_and_a_bad_time_limit_is_e_par(
    void) {
  start();
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL_INT(E_ID, tk_rea_dev(0, 0, buffer, 1, TMO_FEVR));
  TEST_ASSERT_EQUAL_INT(E_ID, tk_wri_dev(CFN_MAX_OPNDEV + 1, 0, buffer, 1, 0));
  TEST_ASSERT_EQUAL_INT(E_ID, tk_rea_dev(dd == 1 ? 2 : 1, 0, buffer, 1, 0));
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_rea_dev(dd, 0, buffer, 1, TMO_FEVR - 1));
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_wri_dev(dd, 0, buffer, 1, -5));
  host_assert_unchanged(&before, "a refused request");
  TEST_ASSERT_EQUAL_INT(0, m.execs);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

// ---- Request numbers and the lists of the descriptors
// -------------------------------------------------------

// The requests of the descriptor are these n, oldest first.
static void check_request_order(ID dd, const ID *ids, UINT n) {
  const REQCB *r = tkmc_opncbs[dd - 1].first_req;
  for (UINT i = 0; i < n; ++i, r = r->link) {
    TEST_ASSERT_NOT_NULL_MESSAGE(r, "too few requests are left");
    TEST_ASSERT_EQUAL_INT(ids[i], r - tkmc_reqcbs + 1);
  }
  TEST_ASSERT_NULL_MESSAGE(r, "too many requests are left");
  host_check_kernel_state();
}

static char s_request_buffer[4];

static ID start_read(ID dd) {
  return tk_rea_dev(dd, 0, s_request_buffer, 1, TMO_FEVR);
}
static void start_expecting(ID dd, ID reqid) {
  TEST_ASSERT_EQUAL_INT(reqid, start_read(dd));
}
static void end_request(ID dd, ID reqid) {
  SZ asize;
  ER ioer;
  TEST_ASSERT_EQUAL_INT(reqid, tk_wai_dev(dd, reqid, &asize, &ioer, TMO_FEVR));
}

static void test_requests_can_end_in_any_order(void) {
  enum { STARTED = 5 };
  _Static_assert(STARTED <= CFN_MAX_REQDEV, "the rows start five requests");
  static const ID orders[][STARTED] = {
      {1, 2, 3, 4, 5}, {5, 4, 3, 2, 1}, {3, 1, 5, 2, 4}};
  for (UINT row = 0; row < HOST_COUNT(orders); ++row) {
    start();
    const ID dd = open_ok("hda", TD_UPDATE);
    ID left[STARTED];
    for (UINT i = 0; i < STARTED; ++i) {
      left[i] = (ID)(i + 1);
      start_expecting(dd, left[i]);
    }
    for (UINT ended = 0; ended < STARTED; ++ended) {
      end_request(dd, orders[row][ended]);
      UINT n = 0;
      for (UINT i = 0; i < STARTED - ended; ++i) {
        if (left[i] != orders[row][ended]) {
          left[n++] = left[i];
        }
      }
      check_request_order(dd, left, n);
    }
    TEST_ASSERT_EQUAL_UINT(0, request_count());
  }
}

static void test_a_new_request_takes_the_lowest_free_id(void) {
  _Static_assert(CFN_MAX_REQDEV >= 16, "the test ends the requests up to 14");
  start();
  const ID dd = open_ok("hda", TD_UPDATE);
  for (ID id = 1; id <= CFN_MAX_REQDEV; ++id) {
    start_expecting(dd, id);
  }
  end_request(dd, 9);
  end_request(dd, 2);
  end_request(dd, 14);
  static const ID freed[] = {2, 9, 14};
  ID order[CFN_MAX_REQDEV];
  UINT n = 0;
  for (ID id = 1; id <= CFN_MAX_REQDEV; ++id) {
    if (id != 2 && id != 9 && id != 14) {
      order[n++] = id;
    }
  }
  check_request_order(dd, order, n);
  for (UINT i = 0; i < HOST_COUNT(freed); ++i) {
    start_expecting(dd, freed[i]);
    order[n++] = freed[i];
  }
  check_request_order(dd, order, n);
}

static void test_requests_of_two_descriptors_keep_their_own_order(void) {
  start();
  const ID first = open_ok("hda0", TD_UPDATE);
  const ID second = open_ok("hda1", TD_UPDATE);
  start_expecting(first, 1);
  start_expecting(second, 2);
  start_expecting(first, 3);
  start_expecting(second, 4);

  end_request(first, 3);
  check_request_order(first, (ID[]){1}, 1);
  check_request_order(second, (ID[]){2, 4}, 2);
  start_expecting(first, 3);
  check_request_order(first, (ID[]){1, 3}, 2);
  check_request_order(second, (ID[]){2, 4}, 2);
}

static void test_a_refused_start_gives_its_id_back(void) {
  start();
  const ID dd = open_ok("hda", TD_UPDATE);
  start_expecting(dd, 1);
  start_expecting(dd, 2);
  m.exec_result = E_BUSY;
  TEST_ASSERT_EQUAL_INT(E_BUSY, start_read(dd));
  m.exec_result = E_OK;
  start_expecting(dd, 3);
  check_request_order(dd, (ID[]){1, 2, 3}, 3);
}

static void test_closing_with_every_request_used_gives_all_of_them_back(void) {
  start();
  const ID dd = open_ok("hda", TD_UPDATE);
  for (ID id = 1; id <= CFN_MAX_REQDEV; ++id) {
    start_expecting(dd, id);
  }
  end_request(dd, CFN_MAX_REQDEV / 2);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
  TEST_ASSERT_EQUAL_UINT(0, request_count());
  host_check_kernel_state();

  const ID again = open_ok("hda", TD_UPDATE);
  for (ID id = 1; id <= CFN_MAX_REQDEV; ++id) {
    start_expecting(again, id);
  }
  TEST_ASSERT_EQUAL_INT(E_LIMIT, start_read(again));
}

// ---- Waiting for a request
// -------------------------------------------------------

static void
test_the_wait_returns_the_request_and_the_size_and_error_of_the_packet(void) {
  start();
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  const ID req = tk_rea_dev(dd, 0, buffer, 4, TMO_FEVR);
  m.wait_result = 0;
  m.wait_asize = 3;
  m.wait_error = E_IO;
  SZ asize = UNTOUCHED;
  ER ioer = UNTOUCHED;
  TEST_ASSERT_EQUAL_INT(req, tk_wai_dev(dd, req, &asize, &ioer, 77));
  TEST_ASSERT_EQUAL_INT(3, asize);
  TEST_ASSERT_EQUAL_INT(E_IO, ioer);
  TEST_ASSERT_EQUAL_INT(1, m.wait_nreq);
  TEST_ASSERT_EQUAL_PTR(m.exec_ptr, m.wait_list[0]);
  TEST_ASSERT_EQUAL_INT(77, m.wait_tmout);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, request_count(), "the request was kept");
  TEST_ASSERT_EQUAL_INT_MESSAGE(E_ID, tk_wai_dev(dd, req, &asize, &ioer, 0),
                                "a request that ended can be waited for again");
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

static void
test_a_wait_error_keeps_the_request_and_does_not_write_the_results(void) {
  start();
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  const ID req = tk_rea_dev(dd, 0, buffer, 4, TMO_FEVR);
  SZ asize = UNTOUCHED;
  ER ioer = UNTOUCHED;
  m.wait_result = E_TMOUT;
  TEST_ASSERT_EQUAL_INT(E_TMOUT, tk_wai_dev(dd, req, &asize, &ioer, 5));
  TEST_ASSERT_EQUAL_INT(UNTOUCHED, asize);
  TEST_ASSERT_EQUAL_INT(UNTOUCHED, ioer);
  TEST_ASSERT_EQUAL_UINT(1, request_count());
  m.wait_result = 0;
  TEST_ASSERT_EQUAL_INT(req, tk_wai_dev(dd, req, &asize, &ioer, 5));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
  host_check_kernel_state();
}

static void
test_a_wait_function_that_names_a_request_out_of_the_list_is_e_sys(void) {
  start();
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  const ID req = tk_rea_dev(dd, 0, buffer, 4, TMO_FEVR);
  SZ asize = UNTOUCHED;
  ER ioer = UNTOUCHED;
  m.wait_result = 1; // The list has one request
  TEST_ASSERT_EQUAL_INT(E_SYS, tk_wai_dev(dd, req, &asize, &ioer, 5));
  TEST_ASSERT_EQUAL_INT(UNTOUCHED, asize);
  m.wait_result = 0;
  TEST_ASSERT_EQUAL_INT(req, tk_wai_dev(dd, req, &asize, &ioer, 5));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

// reqid 0 waits for any request that the driver has, in the order they
// started, and reports the one the wait function named.
static void
test_a_wait_for_any_request_gets_every_request_in_the_order_they_started(void) {
  start();
  const ID dd = open_ok("hda", TD_UPDATE);
  const ID other = open_ok("hda", TD_UPDATE);
  char buffer[4];
  const ID a = tk_rea_dev(dd, 1, buffer, 1, TMO_FEVR);
  const ID elsewhere = tk_rea_dev(other, 2, buffer, 1, TMO_FEVR);
  const ID b = tk_wri_dev(dd, 3, buffer, 1, TMO_FEVR);
  const ID c = tk_rea_dev(dd, 4, buffer, 1, TMO_FEVR);
  m.wait_result = 1;
  m.wait_asize = 11;
  m.wait_error = E_OK;
  SZ asize = 0;
  ER ioer = UNTOUCHED;
  TEST_ASSERT_EQUAL_INT(b, tk_wai_dev(dd, 0, &asize, &ioer, TMO_FEVR));
  TEST_ASSERT_EQUAL_INT(3, m.wait_nreq);
  TEST_ASSERT_EQUAL_INT(1, m.wait_start[0]);
  TEST_ASSERT_EQUAL_INT(3, m.wait_start[1]);
  TEST_ASSERT_EQUAL_INT(4, m.wait_start[2]);
  TEST_ASSERT_EQUAL_INT(11, asize);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(3, request_count(), "b was not freed alone");
  (void)a;
  (void)c;
  (void)elsewhere;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(other, 0));
  TEST_ASSERT_EQUAL_UINT(0, request_count());
}

static void test_a_wait_for_any_request_with_none_started_is_e_noexs(void) {
  start();
  const ID dd = open_ok("hda", TD_UPDATE);
  SZ asize = UNTOUCHED;
  ER ioer = UNTOUCHED;
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_wai_dev(dd, 0, &asize, &ioer, TMO_POL));
  host_assert_unchanged(&before, "a wait with no request");
  TEST_ASSERT_EQUAL_INT(0, m.waits);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

static void test_a_request_of_another_descriptor_or_not_started_is_e_id(void) {
  start();
  const ID dd = open_ok("hda", TD_UPDATE);
  const ID other = open_ok("hda", TD_UPDATE);
  char buffer[4];
  const ID req = tk_rea_dev(other, 0, buffer, 1, TMO_FEVR);
  SZ asize = UNTOUCHED;
  ER ioer = UNTOUCHED;
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL_INT(E_ID, tk_wai_dev(dd, req, &asize, &ioer, TMO_POL));
  TEST_ASSERT_EQUAL_INT(E_ID, tk_wai_dev(dd, req + 1, &asize, &ioer, TMO_POL));
  TEST_ASSERT_EQUAL_INT(E_ID,
                        tk_wai_dev(dd, CFN_MAX_REQDEV + 1, &asize, &ioer, 0));
  TEST_ASSERT_EQUAL_INT(E_ID, tk_wai_dev(dd, -1, &asize, &ioer, 0));
  TEST_ASSERT_EQUAL_INT(E_ID, tk_wai_dev(0, req, &asize, &ioer, 0));
  TEST_ASSERT_EQUAL_INT(E_ID,
                        tk_wai_dev(CFN_MAX_OPNDEV + 1, req, &asize, &ioer, 0));
  host_assert_unchanged(&before, "a wait for a request that is not here");
  TEST_ASSERT_EQUAL_INT(0, m.waits);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(other, 0));
}

static void test_a_wait_with_a_null_result_or_a_bad_time_limit_is_e_par(void) {
  start();
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  const ID req = tk_rea_dev(dd, 0, buffer, 1, TMO_FEVR);
  SZ asize = UNTOUCHED;
  ER ioer = UNTOUCHED;
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_wai_dev(dd, req, NULL, &ioer, TMO_POL));
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_wai_dev(dd, req, &asize, NULL, TMO_POL));
  TEST_ASSERT_EQUAL_INT(E_PAR,
                        tk_wai_dev(dd, req, &asize, &ioer, TMO_FEVR - 1));
  host_assert_unchanged(&before, "a wait with a bad parameter");
  TEST_ASSERT_EQUAL_INT(0, m.waits);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

static void test_a_driver_without_a_wait_function_is_e_nospt(void) {
  start();
  T_DDEV ddev = driver(3, 0);
  ddev.waitfn = NULL;
  TEST_ASSERT_EQUAL_INT(s_hda, tk_def_dev((const UB *)"hda", &ddev, NULL));
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  const ID req = tk_rea_dev(dd, 0, buffer, 1, TMO_FEVR);
  SZ asize = UNTOUCHED;
  ER ioer = UNTOUCHED;
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL_INT(E_NOSPT, tk_wai_dev(dd, req, &asize, &ioer, TMO_POL));
  TEST_ASSERT_EQUAL_INT(E_NOSPT, tk_wai_dev(dd, 0, &asize, &ioer, TMO_POL));
  host_assert_unchanged(&before, "a wait of a driver with no wait function");
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

static void
test_the_synchronous_calls_start_wait_and_report_the_result_of_the_request(
    void) {
  start();
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  SZ asize = UNTOUCHED;
  m.wait_result = 0;
  m.wait_asize = 2;
  m.wait_error = E_OK;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_srea_dev(dd, 5, buffer, 4, &asize));
  TEST_ASSERT_EQUAL_INT(2, asize);
  TEST_ASSERT_EQUAL_INT(TDC_READ, m.exec_req.cmd);
  TEST_ASSERT_EQUAL_INT(TMO_FEVR, m.exec_tmout);
  TEST_ASSERT_EQUAL_INT(TMO_FEVR, m.wait_tmout);
  m.wait_error = E_IO;
  m.wait_asize = 1;
  TEST_ASSERT_EQUAL_INT(E_IO, tk_swri_dev(dd, 6, buffer, 4, &asize));
  TEST_ASSERT_EQUAL_INT(1, asize);
  TEST_ASSERT_EQUAL_INT(TDC_WRITE, m.exec_req.cmd);
  TEST_ASSERT_EQUAL_INT(TMO_FEVR, m.exec_tmout);
  TEST_ASSERT_EQUAL_INT(E_IO, tk_srea_dev(dd, 5, buffer, 4, &asize));
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, request_count(), "a request was kept");
  // An error of the start function ends the call before the wait.
  m.exec_result = E_BUSY;
  const INT waits = m.waits;
  TEST_ASSERT_EQUAL_INT(E_BUSY, tk_srea_dev(dd, 5, buffer, 4, &asize));
  TEST_ASSERT_EQUAL_INT(waits, m.waits);
  // A refusal of the descriptor.
  TEST_ASSERT_EQUAL_INT(E_ID, tk_swri_dev(0, 6, buffer, 4, &asize));
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_swri_dev(dd, 6, buffer, 4, NULL));
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_srea_dev(dd, 6, buffer, 4, NULL));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

// ---- What one descriptor leaves to the others
// ------------------------------------------------

static void
test_a_descriptor_of_another_device_changes_nothing_for_this_one(void) {
  start();
  const T_DDEV other = driver(0, 0);
  const ID hdb = tk_def_dev((const UB *)"hdb", &other, NULL);
  TEST_ASSERT_GREATER_THAN(0, hdb);
  const ID busy = open_ok("hdb", TD_UPDATE | TD_EXCL);
  // The open modes and the delete look at the descriptors of one device only.
  const ID dd = open_ok("hda", TD_UPDATE | TD_EXCL);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
  TEST_ASSERT_EQUAL_INT(s_hda, tk_def_dev((const UB *)"hda", NULL, NULL));
  TEST_ASSERT_EQUAL_INT(E_BUSY, tk_def_dev((const UB *)"hdb", NULL, NULL));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(busy, 0));
  TEST_ASSERT_EQUAL_INT(hdb, tk_def_dev((const UB *)"hdb", NULL, NULL));
}

static void
test_a_wait_for_one_request_does_not_stop_a_later_wait_for_any(void) {
  start();
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  const ID first = tk_rea_dev(dd, 0, buffer, 1, TMO_FEVR);
  const ID second = tk_rea_dev(dd, 0, buffer, 1, TMO_FEVR);
  SZ asize;
  ER ioer;
  TEST_ASSERT_EQUAL_INT(first, tk_wai_dev(dd, first, &asize, &ioer, TMO_POL));
  TEST_ASSERT_EQUAL_INT(second, tk_wai_dev(dd, 0, &asize, &ioer, TMO_POL));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

// The list that a wait for any request hands over ends at its last request,
// whatever an earlier list linked after that request.
static void
test_the_list_of_a_wait_for_any_request_ends_at_its_last_request(void) {
  start();
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  tk_rea_dev(dd, 1, buffer, 1, TMO_FEVR);
  tk_rea_dev(dd, 2, buffer, 1, TMO_FEVR);
  SZ asize;
  ER ioer;
  m.wait_result = 1; // The second request ends, and the first one is left
  TEST_ASSERT_GREATER_THAN(0, tk_wai_dev(dd, 0, &asize, &ioer, TMO_POL));
  TEST_ASSERT_EQUAL_INT(2, m.wait_nreq);
  m.wait_result = 0;
  TEST_ASSERT_GREATER_THAN(0, tk_wai_dev(dd, 0, &asize, &ioer, TMO_POL));
  TEST_ASSERT_EQUAL_INT(1, m.wait_nreq);
  TEST_ASSERT_EQUAL_INT(1, m.wait_walked);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

// ---- Two waits for one request
// -----------------------------------------------------------

// A wait that is in progress cannot be joined by another wait for the same
// request, and a wait for any request excludes every other wait. The PC cannot
// run two tasks, so the second call comes from inside the driver function of
// the first, in the same task: the kernel keeps the state of a call that is in
// a driver function apart from the task that made it.
static ID s_nested_dd;
static ID s_nested_other_reqid;
static BOOL s_nested_armed;
static ER s_nested_same;
static ER s_nested_any;
static ER s_nested_other;

static ER s_nested_new;

static void nested_calls(void) {
  SZ asize = 0;
  ER ioer = 0;
  s_nested_armed = FALSE;
  // A request that starts while this wait runs is not in its list.
  const ID started = tk_rea_dev(s_nested_dd, 0, &asize, 1, TMO_FEVR);
  s_nested_new = tk_wai_dev(s_nested_dd, started, &asize, &ioer, TMO_POL);
  s_nested_same = tk_wai_dev(s_nested_dd, 1, &asize, &ioer, TMO_POL);
  s_nested_any = tk_wai_dev(s_nested_dd, 0, &asize, &ioer, TMO_POL);
  s_nested_other =
      tk_wai_dev(s_nested_dd, s_nested_other_reqid, &asize, &ioer, TMO_POL);
}

static INT nesting_wait_function(T_DEVREQ *devreq, INT nreq, TMO tmout,
                                 void *exinf) {
  if (s_nested_armed) {
    nested_calls();
  }
  return wait_function(devreq, nreq, tmout, exinf);
}

static void use_nesting_wait_function(void) {
  T_DDEV ddev = driver(3, 0);
  ddev.waitfn = (FP)nesting_wait_function;
  TEST_ASSERT_EQUAL_INT(s_hda, tk_def_dev((const UB *)"hda", &ddev, NULL));
}

static void test_a_wait_for_a_request_that_another_wait_has_is_e_obj(void) {
  start();
  use_nesting_wait_function();
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  const ID first = tk_rea_dev(dd, 0, buffer, 1, TMO_FEVR);
  const ID second = tk_rea_dev(dd, 0, buffer, 1, TMO_FEVR);
  TEST_ASSERT_EQUAL_INT(1, first);
  s_nested_dd = dd;
  s_nested_other_reqid = second;
  s_nested_armed = TRUE;
  SZ asize;
  ER ioer;
  TEST_ASSERT_EQUAL_INT(first, tk_wai_dev(dd, first, &asize, &ioer, TMO_POL));
  TEST_ASSERT_EQUAL_INT_MESSAGE(E_OBJ, s_nested_same, "the same request");
  TEST_ASSERT_EQUAL_INT_MESSAGE(E_OBJ, s_nested_any,
                                "any request next to a wait for one");
  // The other request is free to wait for; its own wait function call is
  // nested one more level and the flag is off, so it completes.
  TEST_ASSERT_EQUAL_INT(second, s_nested_other);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

static void test_a_wait_for_any_request_excludes_every_other_wait(void) {
  start();
  use_nesting_wait_function();
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  const ID first = tk_rea_dev(dd, 0, buffer, 1, TMO_FEVR);
  const ID second = tk_rea_dev(dd, 0, buffer, 1, TMO_FEVR);
  s_nested_dd = dd;
  s_nested_other_reqid = second;
  s_nested_armed = TRUE;
  SZ asize;
  ER ioer;
  TEST_ASSERT_EQUAL_INT(first, tk_wai_dev(dd, 0, &asize, &ioer, TMO_POL));
  TEST_ASSERT_EQUAL_INT_MESSAGE(E_OBJ, s_nested_same, "a request of the list");
  TEST_ASSERT_EQUAL_INT_MESSAGE(E_OBJ, s_nested_any, "another wait for any");
  TEST_ASSERT_EQUAL_INT_MESSAGE(E_OBJ, s_nested_other,
                                "the other request of the list");
  TEST_ASSERT_EQUAL_INT_MESSAGE(E_OBJ, s_nested_new,
                                "a request that started during the wait");
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

static ID s_exec_dd;
static ER s_exec_nested_one;
static ER s_exec_nested_any;

static ER nesting_exec_function(T_DEVREQ *devreq, TMO tmout, void *exinf) {
  SZ asize;
  ER ioer;
  s_exec_nested_one = E_SYS;
  for (UINT i = 0; i < CFN_MAX_REQDEV; ++i) {
    if (&tkmc_reqcbs[i].req == devreq) {
      s_exec_nested_one = tk_wai_dev(s_exec_dd, (ID)(i + 1), &asize, &ioer, 0);
    }
  }
  s_exec_nested_any = tk_wai_dev(s_exec_dd, 0, &asize, &ioer, 0);
  return exec_function(devreq, tmout, exinf);
}

// A request that a task is still starting is not ready to wait for: waiting for
// it is E_OBJ, and the list of a wait for any request does not have it.
static void test_a_request_that_is_being_started_cannot_be_waited_for(void) {
  start();
  T_DDEV ddev = driver(3, 0);
  ddev.execfn = (FP)nesting_exec_function;
  TEST_ASSERT_EQUAL_INT(s_hda, tk_def_dev((const UB *)"hda", &ddev, NULL));
  const ID dd = open_ok("hda", TD_UPDATE);
  s_exec_dd = dd;
  char buffer[4];
  TEST_ASSERT_GREATER_THAN(0, tk_rea_dev(dd, 0, buffer, 1, TMO_FEVR));
  TEST_ASSERT_EQUAL_INT(E_OBJ, s_exec_nested_one);
  TEST_ASSERT_EQUAL_INT(E_NOEXS, s_exec_nested_any);
  TEST_ASSERT_EQUAL_INT(0, m.waits);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

// ---- Closing with requests that nobody waited for
// ----------------------------------------

static void
test_a_close_ends_the_requests_that_were_not_waited_for_with_the_abort_flag(
    void) {
  start();
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  tk_rea_dev(dd, 1, buffer, 1, TMO_FEVR);
  tk_wri_dev(dd, 2, buffer, 1, TMO_FEVR);
  m.wait_result = 0;
  m.wait_asize = 0;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
  TEST_ASSERT_EQUAL_INT_MESSAGE(2, m.waits, "each request was waited for");
  TEST_ASSERT_EQUAL_INT(1, m.wait_nreq);
  TEST_ASSERT_TRUE_MESSAGE(m.wait_abort,
                           "the abort flag was not set for the wait");
  TEST_ASSERT_EQUAL_INT(TMO_FEVR, m.wait_tmout);
  TEST_ASSERT_EQUAL_UINT(0, request_count());
  TEST_ASSERT_EQUAL_UINT(0, open_count());
  TEST_ASSERT_EQUAL_INT(1, m.closes);
  host_check_kernel_queues();
}

// ---- Calls on a descriptor that is being closed
// ------------------------------------------

enum { PROBES = 5 };
static ER s_probe[PROBES];
static ID s_probe_dd;

static INT probing_wait_function(T_DEVREQ *devreq, INT nreq, TMO tmout,
                                 void *exinf) {
  if (devreq->abort && s_probe_dd > 0) {
    char buffer[4];
    SZ asize;
    ER ioer;
    const ID dd = s_probe_dd;
    s_probe_dd = 0;
    s_probe[0] = tk_cls_dev(dd, 0);
    s_probe[1] = tk_rea_dev(dd, 0, buffer, 1, TMO_POL);
    s_probe[2] = tk_wri_dev(dd, 0, buffer, 1, TMO_POL);
    s_probe[3] = tk_wai_dev(dd, 0, &asize, &ioer, TMO_POL);
    s_probe[4] = tk_srea_dev(dd, 0, buffer, 1, &asize);
  }
  return wait_function(devreq, nreq, tmout, exinf);
}

// The descriptor is not valid from the moment the close starts: another call
// that got in would add a request nobody ends, or close the device twice.
static void
test_a_descriptor_that_is_being_closed_is_e_id_for_every_call(void) {
  start();
  T_DDEV ddev = driver(3, 0);
  ddev.waitfn = (FP)probing_wait_function;
  TEST_ASSERT_EQUAL_INT(s_hda, tk_def_dev((const UB *)"hda", &ddev, NULL));
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  TEST_ASSERT_GREATER_THAN(0, tk_rea_dev(dd, 0, buffer, 1, TMO_FEVR));
  for (UINT i = 0; i < PROBES; ++i) {
    s_probe[i] = UNTOUCHED;
  }
  s_probe_dd = dd;
  m.wait_result = 0;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, m.closes, "the device was closed once");
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, m.waits, "no request joined the close");
  for (UINT i = 0; i < PROBES; ++i) {
    TEST_ASSERT_EQUAL_INT(E_ID, s_probe[i]);
  }
  TEST_ASSERT_EQUAL_UINT(0, request_count());
  TEST_ASSERT_EQUAL_UINT(0, open_count());
  host_check_kernel_queues();
}

// A driver that has no open, close or abort function is not called there.
static void
test_a_driver_without_open_close_and_abort_functions_is_not_called(void) {
  start();
  T_DDEV ddev = driver(3, 0);
  ddev.openfn = NULL;
  ddev.closefn = NULL;
  ddev.abortfn = NULL;
  TEST_ASSERT_EQUAL_INT(s_hda, tk_def_dev((const UB *)"hda", &ddev, NULL));
  const ID dd = open_ok("hda", TD_UPDATE);
  char buffer[4];
  const ID req = tk_rea_dev(dd, 0, buffer, 1, TMO_FEVR);
  TEST_ASSERT_GREATER_THAN(0, req);
  SZ asize;
  ER ioer;
  TEST_ASSERT_EQUAL_INT(req, tk_wai_dev(dd, req, &asize, &ioer, TMO_FEVR));
  TEST_ASSERT_GREATER_THAN(0, tk_wri_dev(dd, 0, buffer, 1, TMO_FEVR));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
  TEST_ASSERT_EQUAL_INT(0, m.opens);
  TEST_ASSERT_EQUAL_INT(0, m.closes);
  TEST_ASSERT_EQUAL_INT(0, m.aborts);
  TEST_ASSERT_EQUAL_UINT(0, open_count());
  TEST_ASSERT_EQUAL_UINT(0, request_count());
}

// ---- The context
// ---------------------------------------------------------------

typedef ER (*call_t)(void);

static ID s_dd;
static ID s_req;
static char s_buffer[4];
static SZ s_asize;
static ER s_ioer;

static ER call_open(void) { return tk_opn_dev((const UB *)"hda", TD_UPDATE); }
static ER call_close(void) { return tk_cls_dev(s_dd, 0); }
static ER call_read(void) { return tk_rea_dev(s_dd, 0, s_buffer, 1, TMO_POL); }
static ER call_write(void) { return tk_wri_dev(s_dd, 0, s_buffer, 1, TMO_POL); }
static ER call_sread(void) {
  return tk_srea_dev(s_dd, 0, s_buffer, 1, &s_asize);
}
static ER call_swrite(void) {
  return tk_swri_dev(s_dd, 0, s_buffer, 1, &s_asize);
}
static ER call_wait(void) {
  return tk_wai_dev(s_dd, s_req, &s_asize, &s_ioer, TMO_POL);
}
static ER call_suspend(void) { return tk_sus_dev(TD_CHECK); }
static ER call_event(void) { return tk_evt_dev(s_hda, 0, NULL); }

// A call that waits or calls a driver function needs a task that can wait: not
// a handler, not with dispatch or interrupts disabled, not before the first
// task. A refused call changes nothing and calls nothing.
static void test_every_call_is_e_ctx_where_a_task_cannot_wait(void) {
  start();
  s_dd = open_ok("hda", TD_UPDATE);
  s_req = tk_rea_dev(s_dd, 0, s_buffer, 1, TMO_FEVR);
  static const struct {
    const char *name;
    call_t call;
  } calls[] = {{"tk_opn_dev", call_open},   {"tk_cls_dev", call_close},
               {"tk_rea_dev", call_read},   {"tk_wri_dev", call_write},
               {"tk_srea_dev", call_sread}, {"tk_swri_dev", call_swrite},
               {"tk_wai_dev", call_wait},   {"tk_sus_dev", call_suspend},
               {"tk_evt_dev", call_event}};
  const INT execs = m.execs;
  const INT waits = m.waits;
  const INT opens = m.opens;
  const INT events = m.events;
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
  TEST_ASSERT_EQUAL_INT(opens, m.opens);
  TEST_ASSERT_EQUAL_INT(events, m.events);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(s_dd, 0));
}

static void test_before_the_first_task_every_call_is_e_ctx(void) {
  memset(&m, 0, sizeof m);
  s_dd = 1;
  s_req = 1;
  TEST_ASSERT_EQUAL_INT(E_CTX, call_open());
  TEST_ASSERT_EQUAL_INT(E_CTX, call_close());
  TEST_ASSERT_EQUAL_INT(E_CTX, call_read());
  TEST_ASSERT_EQUAL_INT(E_CTX, call_write());
  TEST_ASSERT_EQUAL_INT(E_CTX, call_wait());
  TEST_ASSERT_EQUAL_INT(E_CTX, call_suspend());
  TEST_ASSERT_EQUAL_INT(E_CTX, call_event());
}

// The parameters are checked before the context, and the context before the
// state of the descriptor.
static void
test_the_parameters_come_before_the_context_and_the_context_before_the_state(
    void) {
  start();
  const host_context_t entered = host_enter(TRUE, FALSE);
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_opn_dev(NULL, TD_UPDATE));
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_opn_dev((const UB *)"hda", 0));
  TEST_ASSERT_EQUAL_INT(E_ID, tk_cls_dev(0, 0));
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_rea_dev(1, 0, s_buffer, 1, TMO_FEVR - 1));
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_wai_dev(1, 0, NULL, &s_ioer, 0));
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_evt_dev(s_hda, -1, NULL));
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_sus_dev(0));
  // The descriptor 1 is not open, and the handler gets E_CTX, not E_ID.
  TEST_ASSERT_EQUAL_INT(E_CTX, tk_cls_dev(1, 0));
  TEST_ASSERT_EQUAL_INT(E_CTX, tk_rea_dev(1, 0, s_buffer, 1, TMO_FEVR));
  TEST_ASSERT_EQUAL_INT(E_CTX, tk_wai_dev(1, 0, &s_asize, &s_ioer, 0));
  host_leave(entered);
}

// ---- tk_evt_dev()
// -------------------------------------------------------------

static void
test_an_event_reaches_the_driver_of_the_device_and_its_answer_comes_back(void) {
  start();
  m.event_result = 1234;
  int info;
  TEST_ASSERT_EQUAL_INT(1234, tk_evt_dev(s_hda, 5, &info));
  TEST_ASSERT_EQUAL_INT(1, m.events);
  TEST_ASSERT_EQUAL_INT(5, m.event_evttyp);
  TEST_ASSERT_EQUAL_PTR(&info, m.event_evtinf);
  TEST_ASSERT_EQUAL_PTR(&s_exinf, m.event_exinf);
  // A subunit goes to the driver of its physical device.
  m.event_result = -7;
  TEST_ASSERT_EQUAL_INT(-7, tk_evt_dev(s_hda + 3, 0, NULL));
  TEST_ASSERT_EQUAL_INT(2, m.events);
  TEST_ASSERT_EQUAL_INT(0, tkmc_tcbs[0].qtskcnt);
}

static void
test_an_event_for_a_device_that_is_not_there_or_a_driver_without_the_function_is_refused(
    void) {
  start();
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_evt_dev(s_hda, -1, NULL));
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_evt_dev(0, 0, NULL));
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_evt_dev(-5, 0, NULL));
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_evt_dev(s_hda + 256, 0, NULL));
  TEST_ASSERT_EQUAL_INT_MESSAGE(E_NOEXS, tk_evt_dev(s_hda + 4, 0, NULL),
                                "a subunit past the last one");
  TEST_ASSERT_EQUAL_INT(E_NOEXS,
                        tk_evt_dev((CFN_MAX_REGDEV + 1) << 8, 0, NULL));
  host_assert_unchanged(&before, "an event that was refused");
  TEST_ASSERT_EQUAL_INT(0, m.events);

  T_DDEV ddev = driver(3, 0);
  ddev.eventfn = NULL;
  TEST_ASSERT_EQUAL_INT(s_hda, tk_def_dev((const UB *)"hda", &ddev, NULL));
  TEST_ASSERT_EQUAL_INT(E_NOSPT, tk_evt_dev(s_hda, 0, NULL));
}

// ---- tk_sus_dev()
// -------------------------------------------------------------

static INT s_sequence[16];
static INT s_sequence_count;

static INT ordered_event_function(INT evttyp, void *evtinf, void *exinf) {
  (void)evtinf;
  const T_DDEV *ddev = exinf;
  if (s_sequence_count < 16) {
    s_sequence[s_sequence_count++] = (INT)(ddev->devatr & 0xff) * 100 + evttyp;
  }
  return 0;
}

static T_DDEV s_disk;
static T_DDEV s_serial;

static ER sequence_ssy_event(INT evttyp, INT info) {
  (void)info;
  if (s_sequence_count < 16) {
    // The count of off_pow() calls so far tells on which side of it the event
    // is.
    s_sequence[s_sequence_count++] =
        90000 + evttyp + 10 * (INT)host_off_pow_calls;
  }
  return E_OK;
}

static void
test_a_suspend_tells_the_subsystems_and_the_devices_in_the_specified_order(
    void) {
  start();
  s_sequence_count = 0;
  s_disk = driver(0, 0);
  s_disk.exinf = &s_disk;
  s_disk.eventfn = (FP)ordered_event_function;
  s_serial = driver(0, 0);
  s_serial.exinf = &s_serial;
  s_serial.devatr = TDK_UNDEF;
  s_serial.eventfn = (FP)ordered_event_function;
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((const UB *)"hdb", &s_disk, NULL));
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((const UB *)"rsa", &s_serial, NULL));
  const T_DSSY dssy = {.ssyatr = 0,
                       .ssypri = 1,
                       .svchdr = NULL,
                       .breakfn = NULL,
                       .eventfn = (FP)sequence_ssy_event};
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_ssy(12, &dssy));
  s_sequence_count = 0;
  const UINT off = host_off_pow_calls;
  TEST_ASSERT_EQUAL_INT(0, tk_sus_dev(TD_SUSPEND));
  TEST_ASSERT_EQUAL_UINT(off + 1, host_off_pow_calls);
  const INT disk = (TDK_DISK_HD & 0xff) * 100;
  const INT serial = (TDK_UNDEF & 0xff) * 100;
  const INT expected[] = {90000 + TSEVT_SUSPEND_BEGIN,
                          serial + TDV_SUSPEND,
                          disk + TDV_SUSPEND,
                          90000 + TSEVT_SUSPEND_DONE,
                          90000 + 10 + TSEVT_RESUME_BEGIN,
                          disk + TDV_RESUME,
                          serial + TDV_RESUME,
                          90000 + 10 + TSEVT_RESUME_DONE};
  TEST_ASSERT_EQUAL_INT(8, s_sequence_count);
  TEST_ASSERT_EQUAL_INT_ARRAY(expected, s_sequence, 8);
}

static void
test_the_driver_of_hda_gets_the_suspend_and_resume_events_once_each(void) {
  start();
  const UINT off = host_off_pow_calls;
  m.event_result = 99; // Ignored by tk_sus_dev()
  TEST_ASSERT_EQUAL_INT(0, tk_sus_dev(TD_SUSPEND));
  TEST_ASSERT_EQUAL_INT(2, m.events);
  TEST_ASSERT_EQUAL_INT(TDV_RESUME, m.event_evttyp);
  TEST_ASSERT_NULL(m.event_evtinf);
  TEST_ASSERT_EQUAL_UINT(off + 1, host_off_pow_calls);
  TEST_ASSERT_EQUAL_UINT(0, tkmc_tcbs[0].qtskcnt);
  host_check_kernel_state();
}

static void test_a_suspend_is_busy_while_it_is_forbidden_unless_forced(void) {
  start();
  TEST_ASSERT_EQUAL_INT(1, tk_sus_dev(TD_DISSUS));
  TEST_ASSERT_EQUAL_INT(2, tk_sus_dev(TD_DISSUS));
  TEST_ASSERT_EQUAL_INT(2, tk_sus_dev(TD_CHECK));
  host_snapshot_t before;
  host_take_snapshot(&before);
  const UINT off = host_off_pow_calls;
  TEST_ASSERT_EQUAL_INT(E_BUSY, tk_sus_dev(TD_SUSPEND));
  host_assert_unchanged(&before, "a refused suspend");
  TEST_ASSERT_EQUAL_UINT(off, host_off_pow_calls);
  TEST_ASSERT_EQUAL_INT(0, m.events);
  TEST_ASSERT_EQUAL_INT(2, tk_sus_dev(TD_SUSPEND | TD_FORCE));
  TEST_ASSERT_EQUAL_UINT(off + 1, host_off_pow_calls);
  TEST_ASSERT_EQUAL_INT(1, tk_sus_dev(TD_ENASUS));
  TEST_ASSERT_EQUAL_INT(0, tk_sus_dev(TD_ENASUS));
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, tk_sus_dev(TD_ENASUS),
                                "an enable with none to undo");
  TEST_ASSERT_EQUAL_INT(0, tk_sus_dev(TD_CHECK));
  TEST_ASSERT_EQUAL_INT(0, tk_sus_dev(TD_SUSPEND));
}

static void
test_a_mode_that_is_not_defined_is_e_par_and_the_count_is_limited(void) {
  start();
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_sus_dev(0));
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_sus_dev(5));
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_sus_dev(0xf));
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_sus_dev(TD_FORCE));
  host_assert_unchanged(&before, "a mode that is not defined");
  INT last = 0;
  for (INT i = 0; i < 0xffff; ++i) {
    last = tk_sus_dev(TD_DISSUS);
    if (last < 0) {
      break;
    }
  }
  TEST_ASSERT_EQUAL_INT(0xffff, last);
  TEST_ASSERT_EQUAL_INT(E_QOVR, tk_sus_dev(TD_DISSUS));
  TEST_ASSERT_EQUAL_INT(0xffff, tk_sus_dev(TD_CHECK));
}

void run_deviceio_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_opening_calls_the_open_function_and_returns_a_descriptor);
  RUN_TEST(test_a_driver_function_runs_with_interrupts_on_as_a_quasi_task);
  RUN_TEST(test_an_enabled_task_exception_aborts_the_target_driver_request);
  RUN_TEST(test_restarting_a_task_does_not_inherit_its_old_driver_wait);
  RUN_TEST(test_a_repeated_wait_for_any_request_can_be_aborted_again);
  RUN_TEST(test_a_logical_name_opens_a_subunit_with_the_device_id_plus_unit);
  RUN_TEST(test_a_name_that_names_no_unit_is_e_noexs);
  RUN_TEST(test_a_null_name_or_a_mode_without_read_and_write_is_e_par);
  RUN_TEST(test_the_open_modes_allow_what_the_specification_table_allows);
  RUN_TEST(
      test_a_physical_device_conflicts_with_its_units_and_units_with_each_other_do_not);
  RUN_TEST(
      test_a_unit_is_opened_by_the_driver_once_unless_it_asks_for_every_open);
  RUN_TEST(test_eject_reaches_the_close_function_of_the_last_close_only);
  RUN_TEST(test_the_open_function_error_is_returned_and_nothing_stays_open);
  RUN_TEST(test_no_descriptor_is_left_after_cfn_max_opndev_opens_and_e_limit);
  RUN_TEST(test_an_open_that_finds_no_semaphore_is_e_limit_and_leaves_nothing);
  RUN_TEST(test_closing_frees_the_descriptor_and_the_semaphore);
  RUN_TEST(
      test_the_close_function_error_is_returned_and_the_descriptor_is_freed);
  RUN_TEST(test_a_descriptor_that_is_out_of_range_or_not_open_is_e_id);
  RUN_TEST(test_a_device_that_is_open_cannot_be_deleted_but_can_be_updated);
  RUN_TEST(test_a_task_that_ends_in_the_open_function_leaves_no_descriptor);
  RUN_TEST(
      test_an_opener_that_ends_outside_a_driver_function_leaves_no_descriptor);
  RUN_TEST(test_a_task_that_ends_in_the_close_function_leaves_no_descriptor);
  RUN_TEST(
      test_a_close_whose_task_ends_in_the_abort_wait_keeps_a_packet_the_driver_holds);
  RUN_TEST(
      test_a_close_whose_task_ends_in_the_wait_function_keeps_the_accepted_packet);
  RUN_TEST(
      test_a_request_is_waited_for_after_the_task_that_aborted_it_ended_in_the_abort_function);
  RUN_TEST(
      test_a_close_completes_after_the_task_that_aborted_a_request_ended_in_the_abort_function);
  RUN_TEST(
      test_a_finished_request_is_freed_when_the_task_that_aborted_it_ends_in_the_abort_function);
  RUN_TEST(
      test_a_waiting_close_goes_on_when_the_task_that_aborted_a_request_ends_in_the_abort_function);
  RUN_TEST(
      test_a_waiting_close_is_woken_when_the_task_that_aborted_the_target_calls_ends_in_the_abort_function);
  RUN_TEST(
      test_a_close_calls_the_abort_function_for_every_call_that_the_ended_raiser_had_marked);
  RUN_TEST(
      test_a_task_exception_calls_the_abort_function_for_every_call_that_the_ended_raiser_had_marked);
  RUN_TEST(test_a_name_longer_than_l_devnm_is_e_noexs_though_its_parts_fit);
  RUN_TEST(test_a_read_hands_the_driver_a_packet_with_the_call_parameters);
  RUN_TEST(
      test_a_driver_that_counts_in_microseconds_gets_the_time_limit_in_microseconds);
  RUN_TEST(test_a_mode_that_does_not_allow_the_direction_is_e_oacv);
  RUN_TEST(test_an_open_cannot_race_driver_setup_or_teardown);
  RUN_TEST(test_the_open_mode_applies_to_attribute_data);
  RUN_TEST(test_the_start_function_error_is_returned_and_no_request_is_kept);
  RUN_TEST(test_a_driver_without_a_start_function_is_e_nospt);
  RUN_TEST(test_requests_are_limited_to_cfn_max_reqdev_and_then_e_limit);
  RUN_TEST(test_requests_can_end_in_any_order);
  RUN_TEST(test_a_new_request_takes_the_lowest_free_id);
  RUN_TEST(test_requests_of_two_descriptors_keep_their_own_order);
  RUN_TEST(test_a_refused_start_gives_its_id_back);
  RUN_TEST(test_closing_with_every_request_used_gives_all_of_them_back);
  RUN_TEST(
      test_a_bad_descriptor_or_time_limit_is_refused_and_a_bad_time_limit_is_e_par);
  RUN_TEST(
      test_the_wait_returns_the_request_and_the_size_and_error_of_the_packet);
  RUN_TEST(test_a_wait_error_keeps_the_request_and_does_not_write_the_results);
  RUN_TEST(test_a_wait_function_that_names_a_request_out_of_the_list_is_e_sys);
  RUN_TEST(
      test_a_wait_for_any_request_gets_every_request_in_the_order_they_started);
  RUN_TEST(test_a_wait_for_any_request_with_none_started_is_e_noexs);
  RUN_TEST(test_a_request_of_another_descriptor_or_not_started_is_e_id);
  RUN_TEST(test_a_wait_with_a_null_result_or_a_bad_time_limit_is_e_par);
  RUN_TEST(test_a_driver_without_a_wait_function_is_e_nospt);
  RUN_TEST(
      test_the_synchronous_calls_start_wait_and_report_the_result_of_the_request);
  RUN_TEST(test_a_descriptor_of_another_device_changes_nothing_for_this_one);
  RUN_TEST(test_a_wait_for_one_request_does_not_stop_a_later_wait_for_any);
  RUN_TEST(test_the_list_of_a_wait_for_any_request_ends_at_its_last_request);
  RUN_TEST(test_a_wait_for_a_request_that_another_wait_has_is_e_obj);
  RUN_TEST(test_a_wait_for_any_request_excludes_every_other_wait);
  RUN_TEST(test_a_request_that_is_being_started_cannot_be_waited_for);
  RUN_TEST(
      test_a_close_ends_the_requests_that_were_not_waited_for_with_the_abort_flag);
  RUN_TEST(test_a_descriptor_that_is_being_closed_is_e_id_for_every_call);
  RUN_TEST(test_a_driver_without_open_close_and_abort_functions_is_not_called);
  RUN_TEST(test_every_call_is_e_ctx_where_a_task_cannot_wait);
  RUN_TEST(test_before_the_first_task_every_call_is_e_ctx);
  RUN_TEST(
      test_the_parameters_come_before_the_context_and_the_context_before_the_state);
  RUN_TEST(
      test_an_event_reaches_the_driver_of_the_device_and_its_answer_comes_back);
  RUN_TEST(
      test_an_event_for_a_device_that_is_not_there_or_a_driver_without_the_function_is_refused);
  RUN_TEST(
      test_a_suspend_tells_the_subsystems_and_the_devices_in_the_specified_order);
  RUN_TEST(test_the_driver_of_hda_gets_the_suspend_and_resume_events_once_each);
  RUN_TEST(test_a_suspend_is_busy_while_it_is_forbidden_unless_forced);
  RUN_TEST(test_a_mode_that_is_not_defined_is_e_par_and_the_count_is_limited);
}
