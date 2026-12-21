/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Device registration: tk_def_dev() and tk_ref_idv(). Nothing opens or reads a
// device yet, so what a registration keeps is read from the table of the
// kernel; the calls that use it come with the I/O calls.

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include <tk/tkernel.h>
#include <unity.h>

#include "device.h"
#include "fakes.h"

// Addresses to tell the driver functions apart; they are never called.
static ER open_function(ID devid, UINT omode, void *exinf) {
  (void)devid;
  (void)omode;
  (void)exinf;
  return E_OK;
}
static ER close_function(ID devid, UINT option, void *exinf) {
  (void)devid;
  (void)option;
  (void)exinf;
  return E_OK;
}
static ER exec_function(T_DEVREQ *devreq, TMO tmout, void *exinf) {
  (void)devreq;
  (void)tmout;
  (void)exinf;
  return E_OK;
}
static INT wait_function(T_DEVREQ *devreq, INT nreq, TMO tmout, void *exinf) {
  (void)devreq;
  (void)nreq;
  (void)tmout;
  (void)exinf;
  return 0;
}
static ER abort_function(ID tskid, T_DEVREQ *devreq, INT nreq, void *exinf) {
  (void)tskid;
  (void)devreq;
  (void)nreq;
  (void)exinf;
  return E_OK;
}
static INT event_function(INT evttyp, void *evtinf, void *exinf) {
  (void)evttyp;
  (void)evtinf;
  (void)exinf;
  return 0;
}

static int s_exinf;

static T_DDEV driver(INT nsub) {
  return (T_DDEV){.exinf = &s_exinf,
                  .drvatr = TDA_OPENREQ,
                  .devatr = TD_REMOVABLE | TDK_DISK_FD,
                  .nsub = nsub,
                  .blksz = 512,
                  .openfn = (FP)open_function,
                  .closefn = (FP)close_function,
                  .execfn = (FP)exec_function,
                  .waitfn = (FP)wait_function,
                  .abortfn = (FP)abort_function,
                  .eventfn = (FP)event_function};
}

static void start(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
}

enum { UNTOUCHED = 0x5A5A };

static const DEVCB *entry_of(ID devid) {
  return &tkmc_devcbs[(devid >> 8) - 1];
}

// ---- Registering a device
// -----------------------------------------------------

static void test_a_device_gets_an_id_with_room_for_255_subunits(void) {
  start();
  const T_DDEV ddev = driver(3);
  const ID first = tk_def_dev((const UB *)"rsa", &ddev, NULL);
  const ID second = tk_def_dev((const UB *)"rsb", &ddev, NULL);
  TEST_ASSERT_GREATER_THAN(0, first);
  TEST_ASSERT_GREATER_THAN(0, second);
  TEST_ASSERT_NOT_EQUAL(first, second);
  // The ID of subunit n is devid + n + 1, n up to 254, and must not reach the
  // ID of another physical device.
  TEST_ASSERT_TRUE_MESSAGE(first - second >= 256 || second - first >= 256,
                           "the IDs of two devices are too close");
}

static void test_the_registration_keeps_the_name_and_every_field(void) {
  start();
  const T_DDEV ddev = driver(12);
  const ID devid = tk_def_dev((const UB *)"hda", &ddev, NULL);
  TEST_ASSERT_GREATER_THAN(0, devid);
  const DEVCB *devcb = entry_of(devid);
  TEST_ASSERT_EQUAL_STRING("hda", (const char *)devcb->devnm);
  TEST_ASSERT_EQUAL_MEMORY(&ddev, &devcb->ddev, sizeof ddev);
}

static void
test_registering_again_replaces_the_information_and_keeps_the_id(void) {
  start();
  T_DDEV ddev = driver(0);
  const ID devid = tk_def_dev((const UB *)"fla", &ddev, NULL);
  const ID other = tk_def_dev((const UB *)"flb", &ddev, NULL);
  ddev.nsub = 9;
  ddev.blksz = 4096;
  ddev.drvatr = 0;
  ddev.openfn = NULL;
  TEST_ASSERT_EQUAL_INT(devid, tk_def_dev((const UB *)"fla", &ddev, NULL));
  TEST_ASSERT_EQUAL_MEMORY(&ddev, &entry_of(devid)->ddev, sizeof ddev);
  // The neighbour is not touched, and no entry was taken.
  const T_DDEV before = driver(0);
  TEST_ASSERT_EQUAL_MEMORY(&before, &entry_of(other)->ddev, sizeof before);
  UINT used = 0;
  for (UINT i = 0; i < CFN_MAX_REGDEV; ++i) {
    used += tkmc_devcbs[i].devnm[0] != '\0';
  }
  TEST_ASSERT_EQUAL_UINT(2, used);
}

static void test_a_name_of_the_longest_length_is_registered(void) {
  start();
  const T_DDEV ddev = driver(0);
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((const UB *)"abcdefgh", &ddev, NULL));
  const T_DDEV subunits = driver(255);
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((const UB *)"abcde", &subunits, NULL));
}

static void
test_names_that_differ_only_in_case_or_length_are_two_devices(void) {
  start();
  const T_DDEV ddev = driver(0);
  const ID lower = tk_def_dev((const UB *)"rsa", &ddev, NULL);
  const ID upper = tk_def_dev((const UB *)"RSA", &ddev, NULL);
  const ID longer = tk_def_dev((const UB *)"rsab", &ddev, NULL);
  TEST_ASSERT_TRUE(lower > 0 && upper > 0 && longer > 0);
  TEST_ASSERT_TRUE(lower != upper && lower != longer && upper != longer);
}

// ---- Deleting a device
// --------------------------------------------------------

static void
test_deleting_returns_the_id_and_frees_the_name_and_the_entry(void) {
  start();
  const T_DDEV ddev = driver(0);
  const ID devid = tk_def_dev((const UB *)"rsa", &ddev, NULL);
  TEST_ASSERT_EQUAL_INT(devid, tk_def_dev((const UB *)"rsa", NULL, NULL));
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_def_dev((const UB *)"rsa", NULL, NULL));
  // A name that is registered again is a new registration, with the entry
  // that was left clean.
  const T_DDEV again = driver(7);
  const ID second = tk_def_dev((const UB *)"rsa", &again, NULL);
  TEST_ASSERT_GREATER_THAN(0, second);
  TEST_ASSERT_EQUAL_MEMORY(&again, &entry_of(second)->ddev, sizeof again);
}

static void test_deleting_a_device_that_is_not_registered_is_e_noexs(void) {
  start();
  const T_DDEV ddev = driver(0);
  tk_def_dev((const UB *)"rsa", &ddev, NULL);
  host_snapshot_t before;
  host_take_snapshot(&before);
  DEVCB table[CFN_MAX_REGDEV];
  memcpy(table, tkmc_devcbs, sizeof table);
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_def_dev((const UB *)"rsb", NULL, NULL));
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_def_dev((const UB *)"rs", NULL, NULL));
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_def_dev((const UB *)"rsab", NULL, NULL));
  host_assert_unchanged(&before, "a delete that found nothing");
  TEST_ASSERT_EQUAL_MEMORY(table, tkmc_devcbs, sizeof table);
}

// ---- The limit
// ----------------------------------------------------------------

static void make_name(char *name, UINT index) {
  snprintf(name, 8, "d%c", (char)('a' + index));
}

static void test_the_table_has_cfn_max_regdev_entries_and_then_e_limit(void) {
  start();
  const T_DDEV ddev = driver(0);
  char name[8];
  for (UINT i = 0; i < CFN_MAX_REGDEV; ++i) {
    make_name(name, i);
    TEST_ASSERT_GREATER_THAN_MESSAGE(
        0, tk_def_dev((const UB *)name, &ddev, NULL), name);
  }
  make_name(name, CFN_MAX_REGDEV);
  DEVCB table[CFN_MAX_REGDEV];
  memcpy(table, tkmc_devcbs, sizeof table);
  T_IDEV idev = {.evtmbfid = UNTOUCHED};
  TEST_ASSERT_EQUAL_INT(E_LIMIT, tk_def_dev((const UB *)name, &ddev, &idev));
  TEST_ASSERT_EQUAL_INT_MESSAGE(UNTOUCHED, idev.evtmbfid,
                                "a refused call wrote the packet");
  TEST_ASSERT_EQUAL_MEMORY(table, tkmc_devcbs, sizeof table);

  // A device that is registered can still be updated, and a delete makes room.
  make_name(name, 0);
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((const UB *)name, &ddev, NULL));
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((const UB *)name, NULL, NULL));
  make_name(name, CFN_MAX_REGDEV);
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((const UB *)name, &ddev, NULL));
}

// ---- Refusals
// -----------------------------------------------------------------

static void expect_refused(const char *name, const T_DDEV *ddev, ER expected,
                           const char *what) {
  host_snapshot_t before;
  host_take_snapshot(&before);
  DEVCB table[CFN_MAX_REGDEV];
  memcpy(table, tkmc_devcbs, sizeof table);
  T_IDEV idev = {.evtmbfid = UNTOUCHED};
  TEST_ASSERT_EQUAL_INT_MESSAGE(
      expected, tk_def_dev((const UB *)name, ddev, &idev), what);
  TEST_ASSERT_EQUAL_INT_MESSAGE(UNTOUCHED, idev.evtmbfid, what);
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(table, tkmc_devcbs, sizeof table, what);
  host_assert_unchanged(&before, what);
}

static void test_the_first_and_the_last_letter_of_each_case_are_allowed(void) {
  start();
  const T_DDEV ddev = driver(0);
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((const UB *)"aAzZ", &ddev, NULL));
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((const UB *)"Zz", &ddev, NULL));
}

static void test_a_name_that_cannot_be_a_physical_device_name_is_e_par(void) {
  start();
  const T_DDEV ddev = driver(0);
  expect_refused(NULL, &ddev, E_PAR, "NULL name");
  expect_refused("", &ddev, E_PAR, "empty name");
  expect_refused("abcdefghi", &ddev, E_PAR, "9 characters");
  // A digit would end the physical name: tk_opn_dev() takes it for the
  // subunit, so the device could never be opened.
  expect_refused("hd0", &ddev, E_PAR, "digit");
  expect_refused("a-b", &ddev, E_PAR, "punctuation");
  expect_refused("h d", &ddev, E_PAR, "space");
  expect_refused("h\xE9", &ddev, E_PAR, "non-ASCII");
  // The characters next to the letter ranges in ASCII.
  expect_refused("a@b", &ddev, E_PAR, "'@' is below 'A'");
  expect_refused("a[b", &ddev, E_PAR, "'[' is above 'Z'");
  expect_refused("a`b", &ddev, E_PAR, "'`' is below 'a'");
  expect_refused("a{b", &ddev, E_PAR, "'{' is above 'z'");
  // Registering is refused for a delete too: a bad name is never registered.
  expect_refused("hd0", NULL, E_PAR, "digit in a delete");
  expect_refused("abcdefghi", NULL, E_PAR, "9 characters in a delete");
}

static void
test_a_subunit_number_out_of_range_or_a_logical_name_too_long_is_e_par(void) {
  start();
  T_DDEV ddev = driver(-1);
  expect_refused("hda", &ddev, E_PAR, "nsub -1");
  ddev = driver(256);
  expect_refused("hda", &ddev, E_PAR, "nsub 256");
  // The logical name is the physical name and the number of the subunit, up to
  // 8 characters: 8 letters leave room for none, 7 for 1 digit, 6 for 2.
  ddev = driver(1);
  expect_refused("abcdefgh", &ddev, E_PAR, "8 letters and subunit 0");
  ddev = driver(11);
  expect_refused("abcdefg", &ddev, E_PAR, "7 letters and subunit 10");
  ddev = driver(101);
  expect_refused("abcdef", &ddev, E_PAR, "6 letters and subunit 100");
  ddev = driver(10);
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((const UB *)"abcdefg", &ddev, NULL));
  ddev = driver(100);
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((const UB *)"abcdef", &ddev, NULL));
  ddev = driver(255);
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((const UB *)"abcde", &ddev, NULL));
}

static void test_a_driver_attribute_that_is_not_defined_is_e_rsatr(void) {
  start();
  T_DDEV ddev = driver(0);
  ddev.drvatr = TDA_TMO_U | 0x0008;
  expect_refused("hda", &ddev, E_RSATR, "bit 3");
  ddev.drvatr = 0x00010000;
  expect_refused("hda", &ddev, E_RSATR, "bit 16");
  // An undefined bit wins over TDA_DEV_D, which is E_NOSPT on its own.
  ddev.drvatr = TDA_DEV_D | 0x0008;
  expect_refused("hda", &ddev, E_RSATR, "TDA_DEV_D and bit 3");
  ddev.drvatr = TDA_OPENREQ | TDA_TMO_U;
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((const UB *)"hda", &ddev, NULL));
}

#if !TK_SUPPORT_LARGEDEV
// The request packet of a 64-bit driver is T_DEVREQ_D, which the calls that
// make requests do not build.
static void
test_a_64_bit_device_driver_is_e_nospt_without_large_device_support(void) {
  start();
  T_DDEV ddev = driver(0);
  ddev.drvatr = TDA_DEV_D;
  expect_refused("hda", &ddev, E_NOSPT, "TDA_DEV_D");
}
#endif

// The order of the kernel's other calls: the parameters first, then the
// context, then the state of the table.
static void
test_the_parameters_are_checked_before_the_context_and_the_table(void) {
  start();
  const T_DDEV ddev = driver(0);
  const host_context_t entered = host_enter(TRUE, FALSE);
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_def_dev(NULL, &ddev, NULL));
  TEST_ASSERT_EQUAL_INT(E_CTX, tk_def_dev((const UB *)"rsa", &ddev, NULL));
  host_leave(entered);
  // A refusal for the name wins over a full table.
  char name[8];
  for (UINT i = 0; i < CFN_MAX_REGDEV; ++i) {
    make_name(name, i);
    tk_def_dev((const UB *)name, &ddev, NULL);
  }
  // A handler gets E_CTX before the table is looked at (E_LIMIT, E_NOEXS), and
  // E_PAR, E_RSATR and E_NOSPT before the context.
  T_DDEV bad = driver(256);
  const host_context_t handler = host_enter(TRUE, FALSE);
  TEST_ASSERT_EQUAL_INT(E_CTX, tk_def_dev((const UB *)"zz", &ddev, NULL));
  TEST_ASSERT_EQUAL_INT(E_CTX, tk_def_dev((const UB *)"zz", NULL, NULL));
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_def_dev((const UB *)"zz", &bad, NULL));
  bad = driver(0);
  bad.drvatr = 0x0008;
  TEST_ASSERT_EQUAL_INT(E_RSATR, tk_def_dev((const UB *)"zz", &bad, NULL));
  bad.drvatr = TDA_DEV_D;
  TEST_ASSERT_EQUAL_INT(TK_SUPPORT_LARGEDEV ? E_CTX : E_NOSPT,
                        tk_def_dev((const UB *)"zz", &bad, NULL));
  host_leave(handler);
  expect_refused("hd0", &ddev, E_PAR, "name before limit");
  expect_refused("zz", &ddev, E_LIMIT, "limit");
  expect_refused("zz", NULL, E_NOEXS, "delete of a name that is not there");
}

// ---- The packet of initial information
// -----------------------------------------

static void
test_the_initial_information_says_there_is_no_event_message_buffer(void) {
  start();
  const T_DDEV ddev = driver(0);
  T_IDEV from_def = {.evtmbfid = UNTOUCHED};
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((const UB *)"rsa", &ddev, &from_def));
  TEST_ASSERT_EQUAL_INT(0, from_def.evtmbfid);
  T_IDEV from_ref = {.evtmbfid = UNTOUCHED};
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ref_idv(&from_ref));
  TEST_ASSERT_EQUAL_INT(0, from_ref.evtmbfid);
  // An update writes it again.
  from_def.evtmbfid = UNTOUCHED;
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((const UB *)"rsa", &ddev, &from_def));
  TEST_ASSERT_EQUAL_INT(0, from_def.evtmbfid);
  // A delete writes none: the specification gives the packet to a registration.
  from_def.evtmbfid = UNTOUCHED;
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((const UB *)"rsa", NULL, &from_def));
  TEST_ASSERT_EQUAL_INT(UNTOUCHED, from_def.evtmbfid);
}

static void test_tk_ref_idv_of_null_is_e_par_and_in_a_handler_e_ctx(void) {
  start();
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_ref_idv(NULL));
  T_IDEV idev = {.evtmbfid = UNTOUCHED};
  const host_context_t entered = host_enter(TRUE, FALSE);
  TEST_ASSERT_EQUAL_INT(E_CTX, tk_ref_idv(&idev));
  host_leave(entered);
  TEST_ASSERT_EQUAL_INT(UNTOUCHED, idev.evtmbfid);
}

// ---- Contexts
// -----------------------------------------------------------------

static void test_a_handler_and_a_task_with_dispatch_disabled_get_e_ctx(void) {
  start();
  const T_DDEV ddev = driver(0);
  host_snapshot_t before;
  host_take_snapshot(&before);
  host_context_t entered = host_enter(TRUE, FALSE);
  TEST_ASSERT_EQUAL_INT(E_CTX, tk_def_dev((const UB *)"rsa", &ddev, NULL));
  host_leave(entered);
  entered = host_enter(TRUE, TRUE);
  TEST_ASSERT_EQUAL_INT(E_CTX, tk_def_dev((const UB *)"rsa", &ddev, NULL));
  host_leave(entered);
  tk_dis_dsp();
  TEST_ASSERT_EQUAL_INT(E_CTX, tk_def_dev((const UB *)"rsa", &ddev, NULL));
  tk_ena_dsp();
  host_assert_unchanged(&before, "a refused context");
  for (UINT i = 0; i < CFN_MAX_REGDEV; ++i) {
    TEST_ASSERT_EQUAL_UINT8(0, tkmc_devcbs[i].devnm[0]);
  }
}

static void test_before_the_first_task_the_call_is_e_ctx(void) {
  const T_DDEV ddev = driver(0);
  TEST_ASSERT_EQUAL_INT(E_CTX, tk_def_dev((const UB *)"rsa", &ddev, NULL));
  T_IDEV idev;
  TEST_ASSERT_EQUAL_INT(E_CTX, tk_ref_idv(&idev));
}

// ---- Notifying the subsystems
// --------------------------------------------------

typedef struct {
  INT count;
  INT evttyp[8];
  INT info[8];
  BOOL interrupts_enabled[8];
  BOOL registered_when_called[8]; // Was the device in the table?
  ID probe;                       // The ID to look for in the table
} event_log_t;

static event_log_t s_log;
static ER s_event_result;

static ER recording_event_function(INT evttyp, INT info) {
  if (s_log.count < 8) {
    s_log.evttyp[s_log.count] = evttyp;
    s_log.info[s_log.count] = info;
    s_log.interrupts_enabled[s_log.count] = host_interrupts_enabled();
    s_log.registered_when_called[s_log.count] =
        entry_of(info)->devnm[0] != '\0';
    ++s_log.count;
  }
  return s_event_result;
}

static void listen(void) {
  memset(&s_log, 0, sizeof s_log);
  s_event_result = E_OK;
  const T_DSSY dssy = {.ssyatr = 0,
                       .ssypri = 1,
                       .svchdr = NULL,
                       .breakfn = NULL,
                       .eventfn = (FP)recording_event_function};
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_ssy(12, &dssy));
}

static void
test_a_registration_an_update_and_a_delete_tell_the_subsystems(void) {
  start();
  listen();
  const T_DDEV ddev = driver(0);
  const ID devid = tk_def_dev((const UB *)"rsa", &ddev, NULL);
  TEST_ASSERT_EQUAL_INT(1, s_log.count);
  TEST_ASSERT_EQUAL_INT(TSEVT_DEVICE_REGIST, s_log.evttyp[0]);
  TEST_ASSERT_EQUAL_INT(devid, s_log.info[0]);
  TEST_ASSERT_EQUAL_INT(devid, tk_def_dev((const UB *)"rsa", &ddev, NULL));
  TEST_ASSERT_EQUAL_INT(2, s_log.count);
  TEST_ASSERT_EQUAL_INT(TSEVT_DEVICE_REGIST, s_log.evttyp[1]);
  TEST_ASSERT_EQUAL_INT(devid, s_log.info[1]);
  TEST_ASSERT_EQUAL_INT(devid, tk_def_dev((const UB *)"rsa", NULL, NULL));
  TEST_ASSERT_EQUAL_INT(3, s_log.count);
  TEST_ASSERT_EQUAL_INT(TSEVT_DEVICE_DELETE, s_log.evttyp[2]);
  TEST_ASSERT_EQUAL_INT(devid, s_log.info[2]);
}

// tk_evt_ssy() calls the functions in the interrupt state of its caller, so a
// task that has interrupts disabled gets the event with them disabled.
static void test_a_task_with_interrupts_disabled_registers_a_device(void) {
  start();
  listen();
  const T_DDEV ddev = driver(0);
  const host_context_t entered = host_enter(FALSE, TRUE);
  const ID devid = tk_def_dev((const UB *)"rsa", &ddev, NULL);
  TEST_ASSERT_FALSE_MESSAGE(host_interrupts_enabled(),
                            "the call enabled interrupts");
  host_leave(entered);
  TEST_ASSERT_GREATER_THAN(0, devid);
  TEST_ASSERT_EQUAL_INT(1, s_log.count);
  TEST_ASSERT_EQUAL_INT(TSEVT_DEVICE_REGIST, s_log.evttyp[0]);
  TEST_ASSERT_EQUAL_INT(devid, s_log.info[0]);
  TEST_ASSERT_FALSE(s_log.interrupts_enabled[0]);
}

static void
test_the_event_function_runs_after_the_table_changed_and_outside_the_critical_section(
    void) {
  start();
  listen();
  const T_DDEV ddev = driver(0);
  tk_def_dev((const UB *)"rsa", &ddev, NULL);
  tk_def_dev((const UB *)"rsa", NULL, NULL);
  TEST_ASSERT_EQUAL_INT(2, s_log.count);
  TEST_ASSERT_TRUE_MESSAGE(s_log.registered_when_called[0],
                           "the device was not in the table for REGIST");
  TEST_ASSERT_FALSE_MESSAGE(s_log.registered_when_called[1],
                            "the device was in the table for DELETE");
  TEST_ASSERT_TRUE_MESSAGE(s_log.interrupts_enabled[0] &&
                               s_log.interrupts_enabled[1],
                           "the event function ran with interrupts disabled");
}

// ---- The lock that keeps the events in order
// ---------------------------------------------

typedef struct {
  INT count;
  ID owner[4];
  UINT depth[4];
  UINT qtskcnt[4];
} lock_log_t;

static lock_log_t s_lock_log;
static const UB *s_nested_name; // Registered by the event function, once
static ID s_nested_result;

static ER locking_event_function(INT evttyp, INT info) {
  (void)evttyp;
  (void)info;
  const INT i = s_lock_log.count++;
  s_lock_log.owner[i] = tkmc_devlock.owner;
  s_lock_log.depth[i] = tkmc_devlock.depth;
  s_lock_log.qtskcnt[i] = tkmc_tcbs[0].qtskcnt;
  if (s_nested_name != NULL) {
    const UB *const name = s_nested_name;
    s_nested_name = NULL;
    const T_DDEV nested = driver(0);
    s_nested_result = tk_def_dev(name, &nested, NULL);
  }
  return E_OK;
}

static void listen_for_the_lock(void) {
  memset(&s_lock_log, 0, sizeof s_lock_log);
  s_nested_name = NULL;
  s_nested_result = E_SYS;
  const T_DSSY dssy = {.ssyatr = 0,
                       .ssypri = 1,
                       .svchdr = NULL,
                       .breakfn = NULL,
                       .eventfn = (FP)locking_event_function};
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_ssy(12, &dssy));
}

static void assert_lock_is_free(const char *what) {
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, tkmc_devlock.owner, what);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, tkmc_devlock.depth, what);
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, tkmc_devlock.waiters, what);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, tkmc_tcbs[0].qtskcnt, what);
}

// The task holds the lock, as a quasi-task part, from the change of the table
// to the end of the event, so that another task that changes the table waits
// for the event, and so that a task exception cannot end the task in between.
static void test_the_task_holds_the_lock_while_the_subsystems_are_told(void) {
  start();
  listen_for_the_lock();
  const T_DDEV ddev = driver(0);
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((const UB *)"rsa", &ddev, NULL));
  TEST_ASSERT_EQUAL_INT(1, s_lock_log.count);
  TEST_ASSERT_EQUAL_INT(tkmc_tcbs[0].tskid, s_lock_log.owner[0]);
  TEST_ASSERT_EQUAL_UINT(1, s_lock_log.depth[0]);
  // The lock and tk_evt_ssy() each keep the task in the quasi-task part.
  TEST_ASSERT_EQUAL_UINT(2, s_lock_log.qtskcnt[0]);
  assert_lock_is_free("after a registration");
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((const UB *)"rsa", NULL, NULL));
  assert_lock_is_free("after a delete");
}

// A task that cannot wait, because it has interrupts disabled, does not take
// the lock either.
static void test_a_task_with_interrupts_disabled_does_not_take_the_lock(void) {
  start();
  listen_for_the_lock();
  const T_DDEV ddev = driver(0);
  const host_context_t entered = host_enter(FALSE, TRUE);
  const ID devid = tk_def_dev((const UB *)"rsa", &ddev, NULL);
  host_leave(entered);
  TEST_ASSERT_GREATER_THAN(0, devid);
  TEST_ASSERT_EQUAL_INT(1, s_lock_log.count);
  TEST_ASSERT_EQUAL_INT(0, s_lock_log.owner[0]);
  TEST_ASSERT_EQUAL_UINT(0, s_lock_log.depth[0]);
  TEST_ASSERT_EQUAL_UINT(1, s_lock_log.qtskcnt[0]); // tk_evt_ssy() only
  assert_lock_is_free("after the call");
}

// An event function that registers another device runs under the lock of its
// own task: the task takes the lock again and does not wait for itself.
static void test_an_event_function_can_register_a_device(void) {
  start();
  listen_for_the_lock();
  s_nested_name = (const UB *)"rsb";
  const T_DDEV ddev = driver(0);
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((const UB *)"rsa", &ddev, NULL));
  TEST_ASSERT_GREATER_THAN(0, s_nested_result);
  TEST_ASSERT_EQUAL_INT_MESSAGE(2, s_lock_log.count,
                                "the nested registration sent no event");
  TEST_ASSERT_EQUAL_UINT(1, s_lock_log.depth[0]);
  TEST_ASSERT_EQUAL_UINT(2, s_lock_log.depth[1]);
  TEST_ASSERT_EQUAL_UINT(4, s_lock_log.qtskcnt[1]);
  TEST_ASSERT_EQUAL_INT(tkmc_tcbs[0].tskid, s_lock_log.owner[1]);
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((const UB *)"rsb", NULL, NULL));
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((const UB *)"rsa", NULL, NULL));
  assert_lock_is_free("after the nested registration");
}

// A call that is refused, after the lock could have been taken, leaves it free.
static void test_a_refused_call_does_not_keep_the_lock(void) {
  start();
  const T_DDEV ddev = driver(0);
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_def_dev((const UB *)"rsa", NULL, NULL));
  assert_lock_is_free("after E_NOEXS");
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_def_dev((const UB *)"1", &ddev, NULL));
  assert_lock_is_free("after E_PAR");
  for (UINT i = 0; i < CFN_MAX_REGDEV; ++i) {
    UB name[3] = {(UB)('a' + i), (UB)'a', 0};
    TEST_ASSERT_GREATER_THAN(0, tk_def_dev(name, &ddev, NULL));
  }
  TEST_ASSERT_EQUAL_INT(E_LIMIT, tk_def_dev((const UB *)"zz", &ddev, NULL));
  assert_lock_is_free("after E_LIMIT");
}

// The first task that has to wait for the lock makes the semaphore it waits on.
// If the system has none left it is refused before anything changes.
static void test_a_task_that_must_wait_and_finds_no_semaphore_is_e_limit(void) {
  start();
  const T_DDEV ddev = driver(0);
  tkmc_devlock.owner = tkmc_tcbs[0].tskid + 1; // Another task holds the lock
  tkmc_devlock.depth = 1;
  (void)host_count_creatable_semaphores(); // Leaves the table full
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL_INT(E_LIMIT, tk_def_dev((const UB *)"rsa", &ddev, NULL));
  host_assert_unchanged(&before, "a call that found no semaphore for the wait");
  TEST_ASSERT_EQUAL_INT(0, tkmc_devlock.waiters);
  TEST_ASSERT_EQUAL_INT(0, tkmc_devlock.semid);
  TEST_ASSERT_EQUAL_INT(0, tkmc_devcbs[0].devnm[0]);
}

// A task that ends in an event function never reaches the release at the end of
// tk_def_dev(). The kernel releases the lock for it: the tasks that wait for it
// go on, and a call after that does not wait. A task that starts again with the
// same ID does not inherit the depth.
static ID s_block_sem;
static BOOL s_block_in_event;

static ER blocking_event_function(INT evttyp, INT info) {
  (void)evttyp;
  (void)info;
  if (s_block_in_event) {
    tk_wai_sem(s_block_sem, 1, TMO_FEVR);
  }
  return E_OK;
}

static void test_a_task_that_ends_in_an_event_function_releases_the_lock(void) {
  start();
  const ID user = current->tskid;
  s_block_sem = tk_cre_sem(
      &(T_CSEM){.exinf = 0, .sematr = TA_TFIFO, .isemcnt = 0, .maxsem = 1});
  TEST_ASSERT_GREATER_THAN(0, s_block_sem);
  const T_DSSY dssy = {.ssyatr = 0,
                       .ssypri = 1,
                       .svchdr = NULL,
                       .breakfn = NULL,
                       .eventfn = (FP)blocking_event_function};
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_ssy(12, &dssy));
  const ID owner = host_make_task(HOST_LOW_PRIORITY);
  const ID waiter = host_make_task(HOST_LOW_PRIORITY);
  const T_DDEV ddev = driver(0);

  s_block_in_event = TRUE;
  host_set_current(owner);
  HOST_EXPECT_WAIT(tk_def_dev((const UB *)"rsa", &ddev, NULL));
  TEST_ASSERT_EQUAL_INT(owner, tkmc_devlock.owner);
  host_set_current(waiter);
  HOST_EXPECT_WAIT(tk_def_dev((const UB *)"rsb", &ddev, NULL));
  TEST_ASSERT_EQUAL_INT(1, tkmc_devlock.waiters);
  TEST_ASSERT_EQUAL_INT(TTS_WAI, host_tcb(waiter)->tskstat);

  host_set_current(user);
  s_block_in_event = FALSE;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(owner));
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, tkmc_devlock.owner,
                                "the lock stayed with the ended task");
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, tkmc_devlock.depth,
                                 "the depth stayed with the ended task");
  TEST_ASSERT_EQUAL_INT_MESSAGE(TTS_RDY, host_tcb(waiter)->tskstat,
                                "the waiter was not woken");
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(waiter));
  TEST_ASSERT_EQUAL_INT_MESSAGE(
      0, tkmc_devlock.waiters,
      "a waiter that ended after it was woken still counts");

  BOOL waited = FALSE;
  ID devid = 0;
  HOST_TRY_WAIT(waited, devid = tk_def_dev((const UB *)"rsc", &ddev, NULL));
  TEST_ASSERT_FALSE_MESSAGE(waited, "a later call waited for the ended task");
  TEST_ASSERT_GREATER_THAN(0, devid);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_del_sem(s_block_sem));
}

// A task that ends while it waits for the lock no longer counts as a waiter.
// The count is what the release signals the semaphore with, so a count that
// stays too high adds tokens at every later release, until the semaphore is
// full and a signal that would overflow it changes nothing: the real waiters
// sleep for good.
static void test_a_waiter_that_ends_is_not_counted_and_adds_no_token(void) {
  start();
  const ID user = current->tskid;
  s_block_sem = tk_cre_sem(
      &(T_CSEM){.exinf = 0, .sematr = TA_TFIFO, .isemcnt = 0, .maxsem = 1});
  TEST_ASSERT_GREATER_THAN(0, s_block_sem);
  const T_DSSY dssy = {.ssyatr = 0,
                       .ssypri = 1,
                       .svchdr = NULL,
                       .breakfn = NULL,
                       .eventfn = (FP)blocking_event_function};
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_ssy(12, &dssy));
  const ID owner = host_make_task(HOST_LOW_PRIORITY);
  const ID waiter = host_make_task(HOST_LOW_PRIORITY);
  const T_DDEV ddev = driver(0);

  s_block_in_event = TRUE;
  host_set_current(owner);
  HOST_EXPECT_WAIT(tk_def_dev((const UB *)"rsa", &ddev, NULL));
  host_set_current(waiter);
  HOST_EXPECT_WAIT(tk_def_dev((const UB *)"rsb", &ddev, NULL));
  TEST_ASSERT_EQUAL_INT(1, tkmc_devlock.waiters);

  host_set_current(user);
  s_block_in_event = FALSE;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(waiter));
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, tkmc_devlock.waiters,
                                "the ended task still counts as a waiter");
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(owner));
  T_RSEM rsem;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ref_sem(tkmc_devlock.semid, &rsem));
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, rsem.semcnt,
                                "the release signaled for a waiter that ended");
  TEST_ASSERT_EQUAL_INT(E_OK, tk_del_sem(s_block_sem));
}

// A task exception handler starts whenever the task is dispatched, also between
// the count and the end of a wait for the lock (the wait is not a quasi-task
// part), and it may call tk_def_dev() and wait again. Each wait counts, so a
// task that ends then must take out every count it holds.
static void test_a_task_that_ends_in_nested_waits_leaves_no_count(void) {
  start();
  const ID user = current->tskid;
  s_block_sem = tk_cre_sem(
      &(T_CSEM){.exinf = 0, .sematr = TA_TFIFO, .isemcnt = 0, .maxsem = 1});
  TEST_ASSERT_GREATER_THAN(0, s_block_sem);
  const T_DSSY dssy = {.ssyatr = 0,
                       .ssypri = 1,
                       .svchdr = NULL,
                       .breakfn = NULL,
                       .eventfn = (FP)blocking_event_function};
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_ssy(12, &dssy));
  const ID owner = host_make_task(HOST_LOW_PRIORITY);
  const ID waiter = host_make_task(HOST_LOW_PRIORITY);
  const T_DDEV ddev = driver(0);

  s_block_in_event = TRUE;
  host_set_current(owner);
  HOST_EXPECT_WAIT(tk_def_dev((const UB *)"rsa", &ddev, NULL));
  host_set_current(waiter);
  HOST_EXPECT_WAIT(tk_def_dev((const UB *)"rsb", &ddev, NULL));
  TEST_ASSERT_EQUAL_INT(1, tkmc_devlock.waiters);

  // The wait ends and the task is dispatched before its call counts the wait
  // out: the handler runs on the same task and waits for the lock again.
  host_set_current(user);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_rel_wai(waiter));
  host_set_current(waiter);
  HOST_EXPECT_WAIT(tk_def_dev((const UB *)"rsc", &ddev, NULL));
  TEST_ASSERT_EQUAL_INT(2, tkmc_devlock.waiters);

  host_set_current(user);
  s_block_in_event = FALSE;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(waiter));
  TEST_ASSERT_EQUAL_INT_MESSAGE(
      0, tkmc_devlock.waiters,
      "the ended task still counts for one of its nested waits");
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(owner));
  T_RSEM rsem;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ref_sem(tkmc_devlock.semid, &rsem));
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, rsem.semcnt,
                                "the release signaled for a count that stayed");
  TEST_ASSERT_EQUAL_INT(E_OK, tk_del_sem(s_block_sem));
}

static void test_no_event_is_sent_for_a_refused_call(void) {
  start();
  listen();
  const T_DDEV ddev = driver(0);
  tk_def_dev((const UB *)"hd0", &ddev, NULL);
  tk_def_dev((const UB *)"rsa", NULL, NULL);
  TEST_ASSERT_EQUAL_INT(0, s_log.count);
}

static void
test_an_event_function_that_fails_does_not_undo_the_registration(void) {
  start();
  listen();
  s_event_result = E_SYS;
  const T_DDEV ddev = driver(0);
  const ID devid = tk_def_dev((const UB *)"rsa", &ddev, NULL);
  TEST_ASSERT_GREATER_THAN(0, devid);
  TEST_ASSERT_EQUAL_STRING("rsa", (const char *)entry_of(devid)->devnm);
  TEST_ASSERT_EQUAL_INT(devid, tk_def_dev((const UB *)"rsa", NULL, NULL));
}

// ---- A model of the table
// -------------------------------------------------------

enum { NAMES = 12, STEPS = 3000 };

static UINT s_seed;

static UINT next_random(void) {
  s_seed = s_seed * 1103515245u + 12345u;
  return (s_seed >> 8) & 0xFFFFFF;
}

// After any run of calls: a name that is registered has the same ID from its
// registration to its delete, two names never share an ID, a new name gets
// E_LIMIT exactly when the table is full, and a delete of a name that is not
// there is E_NOEXS.
static void test_a_long_random_run_agrees_with_a_model_of_the_table(void) {
  start();
  s_seed = 4242;
  ID ids[NAMES] = {0}; // 0: not registered
  static const char *const names[NAMES] = {"a",   "b",   "c",    "d",
                                           "ab",  "cd",  "rsa",  "rsb",
                                           "hda", "hdb", "kbpd", "net"};
  UINT live = 0;
  for (INT step = 0; step < STEPS; ++step) {
    const UINT n = next_random() % NAMES;
    const UB *name = (const UB *)names[n];
    if (next_random() % 3 == 0) {
      const ER ercd = tk_def_dev(name, NULL, NULL);
      if (ids[n] == 0) {
        TEST_ASSERT_EQUAL_INT(E_NOEXS, ercd);
      } else {
        TEST_ASSERT_EQUAL_INT(ids[n], ercd);
        ids[n] = 0;
        --live;
      }
    } else {
      const T_DDEV ddev = driver((INT)(next_random() % 5));
      const ER ercd = tk_def_dev(name, &ddev, NULL);
      if (ids[n] != 0) {
        TEST_ASSERT_EQUAL_INT(ids[n], ercd);
        TEST_ASSERT_EQUAL_MEMORY(&ddev, &entry_of(ids[n])->ddev, sizeof ddev);
      } else if (live == CFN_MAX_REGDEV) {
        TEST_ASSERT_EQUAL_INT(E_LIMIT, ercd);
      } else {
        TEST_ASSERT_GREATER_THAN(0, ercd);
        ids[n] = ercd;
        ++live;
      }
    }
    for (UINT i = 0; i < NAMES; ++i) {
      for (UINT j = i + 1; j < NAMES; ++j) {
        TEST_ASSERT_FALSE_MESSAGE(ids[i] != 0 && ids[i] == ids[j],
                                  "two names have one ID");
      }
      if (ids[i] != 0) {
        TEST_ASSERT_EQUAL_STRING(names[i],
                                 (const char *)entry_of(ids[i])->devnm);
      }
    }
  }
}

void run_device_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_a_device_gets_an_id_with_room_for_255_subunits);
  RUN_TEST(test_the_registration_keeps_the_name_and_every_field);
  RUN_TEST(test_registering_again_replaces_the_information_and_keeps_the_id);
  RUN_TEST(test_a_name_of_the_longest_length_is_registered);
  RUN_TEST(test_names_that_differ_only_in_case_or_length_are_two_devices);
  RUN_TEST(test_deleting_returns_the_id_and_frees_the_name_and_the_entry);
  RUN_TEST(test_deleting_a_device_that_is_not_registered_is_e_noexs);
  RUN_TEST(test_the_table_has_cfn_max_regdev_entries_and_then_e_limit);
  RUN_TEST(test_the_first_and_the_last_letter_of_each_case_are_allowed);
  RUN_TEST(test_a_name_that_cannot_be_a_physical_device_name_is_e_par);
  RUN_TEST(
      test_a_subunit_number_out_of_range_or_a_logical_name_too_long_is_e_par);
  RUN_TEST(test_a_driver_attribute_that_is_not_defined_is_e_rsatr);
#if !TK_SUPPORT_LARGEDEV
  RUN_TEST(test_a_64_bit_device_driver_is_e_nospt_without_large_device_support);
#endif
  RUN_TEST(test_the_parameters_are_checked_before_the_context_and_the_table);
  RUN_TEST(test_the_initial_information_says_there_is_no_event_message_buffer);
  RUN_TEST(test_tk_ref_idv_of_null_is_e_par_and_in_a_handler_e_ctx);
  RUN_TEST(test_a_handler_and_a_task_with_dispatch_disabled_get_e_ctx);
  RUN_TEST(test_a_task_with_interrupts_disabled_registers_a_device);
  RUN_TEST(test_before_the_first_task_the_call_is_e_ctx);
  RUN_TEST(test_a_registration_an_update_and_a_delete_tell_the_subsystems);
  RUN_TEST(
      test_the_event_function_runs_after_the_table_changed_and_outside_the_critical_section);
  RUN_TEST(test_the_task_holds_the_lock_while_the_subsystems_are_told);
  RUN_TEST(test_a_task_with_interrupts_disabled_does_not_take_the_lock);
  RUN_TEST(test_an_event_function_can_register_a_device);
  RUN_TEST(test_a_refused_call_does_not_keep_the_lock);
  RUN_TEST(test_a_task_that_must_wait_and_finds_no_semaphore_is_e_limit);
  RUN_TEST(test_a_task_that_ends_in_an_event_function_releases_the_lock);
  RUN_TEST(test_a_waiter_that_ends_is_not_counted_and_adds_no_token);
  RUN_TEST(test_a_task_that_ends_in_nested_waits_leaves_no_count);
  RUN_TEST(test_no_event_is_sent_for_a_refused_call);
  RUN_TEST(test_an_event_function_that_fails_does_not_undo_the_registration);
  RUN_TEST(test_a_long_random_run_agrees_with_a_model_of_the_table);
}
