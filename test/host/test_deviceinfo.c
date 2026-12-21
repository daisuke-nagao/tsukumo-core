/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The device information calls: tk_get_dev(), tk_ref_dev(), tk_oref_dev() and
// tk_lst_dev(). They read the table of registered devices and the table of open
// devices, so the tests register and open devices with the calls that make
// them.

#include <stddef.h>
#include <string.h>

#include <tk/tkernel.h>
#include <unity.h>

#include "device.h"
#include "fakes.h"

enum { UNTOUCHED = 0x5A, NAME_SIZE = L_DEVNM + 1 };

static ID s_open_dd;      // The descriptor that the open function is given
static ER s_oref_in_open; // What tk_oref_dev() says inside the open function
static ER s_oref_in_close;

static ER open_function(ID devid, UINT omode, void *exinf) {
  (void)devid;
  (void)omode;
  (void)exinf;
  s_oref_in_open = tk_oref_dev(s_open_dd, NULL);
  return E_OK;
}

static ER close_function(ID devid, UINT option, void *exinf) {
  (void)devid;
  (void)option;
  (void)exinf;
  s_oref_in_close = tk_oref_dev(s_open_dd, NULL);
  return E_OK;
}

static T_DDEV driver(INT nsub, ATR devatr, SZ blksz) {
  return (T_DDEV){.drvatr = 0,
                  .devatr = devatr,
                  .nsub = nsub,
                  .blksz = blksz,
                  .openfn = (FP)open_function,
                  .closefn = (FP)close_function};
}

static ID define(const char *name, INT nsub, ATR devatr, SZ blksz) {
  const T_DDEV ddev = driver(nsub, devatr, blksz);
  const ID devid = tk_def_dev((const UB *)name, &ddev, NULL);
  TEST_ASSERT_GREATER_THAN_MESSAGE(0, devid, name);
  return devid;
}

static void start(void) {
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
}

static void poison(void *p, size_t size) { memset(p, UNTOUCHED, size); }

static void assert_poisoned(const void *p, size_t size, const char *what) {
  const unsigned char *bytes = p;
  for (size_t i = 0; i < size; ++i) {
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(UNTOUCHED, bytes[i], what);
  }
}

// ---- tk_get_dev()
// ---------------------------------------------------------------

static void
test_get_dev_gives_the_physical_name_and_the_id_of_the_device(void) {
  start();
  const ID hda = define("hda", 3, TDK_DISK_HD, 512);
  UB devnm[NAME_SIZE];
  poison(devnm, sizeof devnm);
  TEST_ASSERT_EQUAL_INT(hda, tk_get_dev(hda, devnm));
  TEST_ASSERT_EQUAL_STRING("hda", (const char *)devnm);
}

static void
test_get_dev_gives_the_name_of_a_subunit_and_the_id_of_its_device(void) {
  start();
  const ID hda = define("hda", 12, TDK_DISK_HD, 512);
  UB devnm[NAME_SIZE];
  TEST_ASSERT_EQUAL_INT(hda, tk_get_dev(hda + 1, devnm));
  TEST_ASSERT_EQUAL_STRING("hda0", (const char *)devnm);
  TEST_ASSERT_EQUAL_INT(hda, tk_get_dev(hda + 11, devnm));
  TEST_ASSERT_EQUAL_STRING("hda10", (const char *)devnm);
  TEST_ASSERT_EQUAL_INT(hda, tk_get_dev(hda + 12, devnm));
  TEST_ASSERT_EQUAL_STRING("hda11", (const char *)devnm);
}

static void test_get_dev_is_the_inverse_of_tk_ref_dev_for_every_unit(void) {
  start();
  const ID dev = define("abcde", 255, TDK_DISK_HD, 512);
  UB devnm[NAME_SIZE];
  for (INT unit = 0; unit <= 255; ++unit) {
    // The name of the unit n is the physical name and n - 1, as tk_opn_dev()
    // reads it; the ID of the unit n is the ID of the device plus n.
    TEST_ASSERT_EQUAL_INT(dev, tk_get_dev(dev + unit, devnm));
    TEST_ASSERT_EQUAL_INT(dev + unit, tk_ref_dev(devnm, NULL));
  }
}

static void test_get_dev_of_an_id_that_is_no_device_is_e_noexs(void) {
  start();
  const ID hda = define("hda", 2, TDK_DISK_HD, 512);
  const ID free_entry = hda + 256; // The next entry is free
  const ID ids[] = {0,
                    -1,
                    hda + 3, // Past the last subunit
                    hda + 255,
                    free_entry,
                    (CFN_MAX_REGDEV + 1) << 8, // Past the table
                    0x7fffff00,
                    (ID)0x80000000};
  host_snapshot_t before;
  host_take_snapshot(&before);
  for (UINT i = 0; i < sizeof ids / sizeof ids[0]; ++i) {
    UB devnm[NAME_SIZE];
    poison(devnm, sizeof devnm);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_NOEXS, tk_get_dev(ids[i], devnm), "id");
    assert_poisoned(devnm, sizeof devnm, "a refused call wrote the name");
  }
  host_assert_unchanged(&before, "tk_get_dev refused");
}

static void test_get_dev_of_a_deleted_device_is_e_noexs(void) {
  start();
  const ID hda = define("hda", 0, TDK_DISK_HD, 512);
  UB devnm[NAME_SIZE];
  TEST_ASSERT_EQUAL_INT(hda, tk_get_dev(hda, devnm));
  TEST_ASSERT_EQUAL_INT(hda, tk_def_dev((const UB *)"hda", NULL, NULL));
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_get_dev(hda, devnm));
}

static void test_get_dev_of_a_null_name_is_e_par_and_it_is_checked_first(void) {
  start();
  const ID hda = define("hda", 0, TDK_DISK_HD, 512);
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_get_dev(hda, NULL));
  const host_context_t entered = host_enter(TRUE, FALSE);
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_get_dev(hda, NULL));
  host_leave(entered);
}

// ---- tk_ref_dev()
// ---------------------------------------------------------------

static void test_ref_dev_gives_the_id_and_the_information_of_a_device(void) {
  start();
  define("fla", 0, TDK_DISK_RAM, 512);
  const ID hda = define("hda", 3, TD_REMOVABLE | TDK_DISK_FD, -1);
  T_RDEV rdev;
  poison(&rdev, sizeof rdev);
  TEST_ASSERT_EQUAL_INT(hda, tk_ref_dev((const UB *)"hda", &rdev));
  TEST_ASSERT_EQUAL_UINT(TD_REMOVABLE | TDK_DISK_FD, rdev.devatr);
  TEST_ASSERT_EQUAL_INT(-1, rdev.blksz);
  TEST_ASSERT_EQUAL_INT(3, rdev.nsub);
  TEST_ASSERT_EQUAL_INT(0, rdev.subno);
}

static void test_ref_dev_of_a_logical_name_gives_the_subunit(void) {
  start();
  const ID hda = define("hda", 3, TDK_DISK_HD, 512);
  T_RDEV rdev;
  TEST_ASSERT_EQUAL_INT(hda + 1, tk_ref_dev((const UB *)"hda0", &rdev));
  TEST_ASSERT_EQUAL_INT(1, rdev.subno);
  TEST_ASSERT_EQUAL_INT(3, rdev.nsub);
  TEST_ASSERT_EQUAL_UINT(TDK_DISK_HD, rdev.devatr);
  TEST_ASSERT_EQUAL_INT(512, rdev.blksz);
  TEST_ASSERT_EQUAL_INT(hda + 3, tk_ref_dev((const UB *)"hda2", &rdev));
  TEST_ASSERT_EQUAL_INT(3, rdev.subno);
}

static void test_ref_dev_with_a_null_packet_only_gives_the_id(void) {
  start();
  const ID hda = define("hda", 1, TDK_DISK_HD, 512);
  TEST_ASSERT_EQUAL_INT(hda, tk_ref_dev((const UB *)"hda", NULL));
  TEST_ASSERT_EQUAL_INT(hda + 1, tk_ref_dev((const UB *)"hda0", NULL));
}

static void test_ref_dev_of_a_name_that_names_no_unit_is_e_noexs(void) {
  start();
  define("hda", 3, TDK_DISK_HD, 512);
  const char *names[] = {"",     "hdb",    "HDA",       "hd",        "hdaa",
                         "hda3", "hda255", "hda1000",   "hda0x",     "hda 0",
                         "0",    "012",    "abcdefghi", "abcdefghi0"};
  host_snapshot_t before;
  host_take_snapshot(&before);
  for (UINT i = 0; i < sizeof names / sizeof names[0]; ++i) {
    T_RDEV rdev;
    poison(&rdev, sizeof rdev);
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        E_NOEXS, tk_ref_dev((const UB *)names[i], &rdev), names[i]);
    assert_poisoned(&rdev, sizeof rdev, names[i]);
  }
  host_assert_unchanged(&before, "tk_ref_dev refused");
}

static void test_ref_dev_of_a_null_name_is_e_par(void) {
  start();
  T_RDEV rdev;
  poison(&rdev, sizeof rdev);
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_ref_dev(NULL, &rdev));
  assert_poisoned(&rdev, sizeof rdev, "tk_ref_dev wrote a refused packet");
}

// ---- tk_oref_dev()
// -------------------------------------------------------------

static void test_oref_dev_gives_the_information_of_the_open_device(void) {
  start();
  const ID hda = define("hda", 3, TD_REMOVABLE | TDK_DISK_FD, 1024);
  const ID dd = tk_opn_dev((const UB *)"hda", TD_UPDATE);
  TEST_ASSERT_GREATER_THAN(0, dd);
  T_RDEV rdev;
  poison(&rdev, sizeof rdev);
  TEST_ASSERT_EQUAL_INT(hda, tk_oref_dev(dd, &rdev));
  TEST_ASSERT_EQUAL_UINT(TD_REMOVABLE | TDK_DISK_FD, rdev.devatr);
  TEST_ASSERT_EQUAL_INT(1024, rdev.blksz);
  TEST_ASSERT_EQUAL_INT(3, rdev.nsub);
  TEST_ASSERT_EQUAL_INT(0, rdev.subno);
  TEST_ASSERT_EQUAL_INT(hda, tk_oref_dev(dd, NULL));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

static void
test_oref_dev_of_a_subunit_gives_the_id_and_the_number_of_the_subunit(void) {
  start();
  const ID hda = define("hda", 3, TDK_DISK_HD, 512);
  const ID dd = tk_opn_dev((const UB *)"hda1", TD_READ);
  TEST_ASSERT_GREATER_THAN(0, dd);
  T_RDEV rdev;
  TEST_ASSERT_EQUAL_INT(hda + 2, tk_oref_dev(dd, &rdev));
  TEST_ASSERT_EQUAL_INT(2, rdev.subno);
  TEST_ASSERT_EQUAL_INT(3, rdev.nsub);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

static void test_oref_dev_of_a_descriptor_that_is_not_open_is_e_id(void) {
  start();
  define("hda", 0, TDK_DISK_HD, 512);
  const ID dd = tk_opn_dev((const UB *)"hda", TD_READ);
  TEST_ASSERT_GREATER_THAN(0, dd);
  host_snapshot_t before;
  host_take_snapshot(&before);
  const ID bad[] = {0, -1, dd + 1, CFN_MAX_OPNDEV, CFN_MAX_OPNDEV + 1};
  for (UINT i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
    T_RDEV rdev;
    poison(&rdev, sizeof rdev);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_ID, tk_oref_dev(bad[i], &rdev), "dd");
    assert_poisoned(&rdev, sizeof rdev, "a refused call wrote the packet");
  }
  host_assert_unchanged(&before, "tk_oref_dev refused");
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
  TEST_ASSERT_EQUAL_INT(E_ID, tk_oref_dev(dd, NULL));
}

// The descriptor is not valid while the open function runs, nor once the close
// function runs.
static void test_oref_dev_is_e_id_while_the_driver_opens_and_closes(void) {
  start();
  define("hda", 0, TDK_DISK_HD, 512);
  s_oref_in_open = E_OK;
  s_oref_in_close = E_OK;
  s_open_dd = 1; // The first descriptor
  const ID dd = tk_opn_dev((const UB *)"hda", TD_READ);
  TEST_ASSERT_EQUAL_INT(1, dd);
  TEST_ASSERT_EQUAL_INT(E_ID, s_oref_in_open);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
  TEST_ASSERT_EQUAL_INT(E_ID, s_oref_in_close);
}

// ---- tk_lst_dev()
// ---------------------------------------------------------------

static void expect_entry(const T_LDEV *entry, const char *name, INT nsub,
                         ATR devatr, SZ blksz) {
  TEST_ASSERT_EQUAL_UINT_MESSAGE(devatr, entry->devatr, name);
  TEST_ASSERT_EQUAL_INT_MESSAGE(blksz, entry->blksz, name);
  TEST_ASSERT_EQUAL_INT_MESSAGE(nsub, entry->nsub, name);
  char expected[L_DEVNM] = {0};
  for (UINT i = 0; i < L_DEVNM && name[i] != '\0'; ++i) {
    expected[i] = name[i];
  }
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(expected, entry->devnm, L_DEVNM, name);
}

static void test_lst_dev_gives_every_registered_device_and_the_count(void) {
  start();
  define("fla", 0, TDK_DISK_RAM, 512);
  define("hda", 3, TDK_DISK_HD, 1024);
  define("abcdefgh", 0, TDK_DISK_ROM, -1);
  T_LDEV list[CFN_MAX_REGDEV];
  poison(list, sizeof list);
  TEST_ASSERT_EQUAL_INT(3, tk_lst_dev(list, 0, CFN_MAX_REGDEV));
  expect_entry(&list[0], "fla", 0, TDK_DISK_RAM, 512);
  expect_entry(&list[1], "hda", 3, TDK_DISK_HD, 1024);
  // A name of L_DEVNM letters fills devnm without a NUL.
  expect_entry(&list[2], "abcdefgh", 0, TDK_DISK_ROM, -1);
  assert_poisoned(&list[3], sizeof list[3], "an entry past the last device");
}

static void
test_lst_dev_returns_the_devices_from_start_and_how_many_remain(void) {
  start();
  define("aaa", 0, TDK_DISK_RAM, 1);
  define("bbb", 1, TDK_DISK_RAM, 2);
  define("ccc", 2, TDK_DISK_RAM, 3);
  define("ddd", 3, TDK_DISK_RAM, 4);
  T_LDEV list[4];
  poison(list, sizeof list);
  // Two of the four from number 1: 3 remain, 2 are written.
  TEST_ASSERT_EQUAL_INT(3, tk_lst_dev(list, 1, 2));
  expect_entry(&list[0], "bbb", 1, TDK_DISK_RAM, 2);
  expect_entry(&list[1], "ccc", 2, TDK_DISK_RAM, 3);
  assert_poisoned(&list[2], sizeof list[2], "a third entry was written");
  // The last device alone.
  poison(list, sizeof list);
  TEST_ASSERT_EQUAL_INT(1, tk_lst_dev(list, 3, 4));
  expect_entry(&list[0], "ddd", 3, TDK_DISK_RAM, 4);
  assert_poisoned(&list[1], sizeof list[1], "an entry past the last device");
}

static void
test_lst_dev_with_ndev_0_only_counts_and_may_take_a_null_array(void) {
  start();
  define("aaa", 0, TDK_DISK_RAM, 1);
  define("bbb", 0, TDK_DISK_RAM, 1);
  TEST_ASSERT_EQUAL_INT(2, tk_lst_dev(NULL, 0, 0));
  TEST_ASSERT_EQUAL_INT(1, tk_lst_dev(NULL, 1, 0));
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_lst_dev(NULL, 2, 0));
}

static void test_lst_dev_with_start_past_the_last_device_is_e_noexs(void) {
  start();
  T_LDEV list[2];
  poison(list, sizeof list);
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_lst_dev(list, 0, 2)); // Nothing registered
  define("aaa", 0, TDK_DISK_RAM, 1);
  host_snapshot_t before;
  host_take_snapshot(&before);
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_lst_dev(list, 1, 2));
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_lst_dev(list, 1000, 2));
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_lst_dev(list, 0x7fffffff, 0x7fffffff));
  assert_poisoned(list, sizeof list, "a refused call wrote the list");
  host_assert_unchanged(&before, "tk_lst_dev refused");
}

static void test_lst_dev_with_a_negative_number_or_a_null_array_is_e_par(void) {
  start();
  define("aaa", 0, TDK_DISK_RAM, 1);
  T_LDEV list[1];
  poison(list, sizeof list);
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_lst_dev(list, -1, 1));
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_lst_dev(list, 0, -1));
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_lst_dev(NULL, 0, 1));
  assert_poisoned(list, sizeof list, "a refused call wrote the list");
}

static void test_lst_dev_follows_a_delete_and_a_registration(void) {
  start();
  define("aaa", 0, TDK_DISK_RAM, 1);
  define("bbb", 0, TDK_DISK_RAM, 1);
  define("ccc", 0, TDK_DISK_RAM, 1);
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((const UB *)"bbb", NULL, NULL));
  T_LDEV list[3];
  TEST_ASSERT_EQUAL_INT(2, tk_lst_dev(list, 0, 3));
  expect_entry(&list[0], "aaa", 0, TDK_DISK_RAM, 1);
  expect_entry(&list[1], "ccc", 0, TDK_DISK_RAM, 1);
  define("ddd", 0, TDK_DISK_RAM, 1);
  TEST_ASSERT_EQUAL_INT(3, tk_lst_dev(list, 0, 3));
  // The new device takes the entry that the delete freed.
  expect_entry(&list[1], "ddd", 0, TDK_DISK_RAM, 1);
  expect_entry(&list[2], "ccc", 0, TDK_DISK_RAM, 1);
}

// The devices are numbered over the registered ones, so a free entry of the
// table does not count.
static void
test_lst_dev_counts_the_registered_devices_not_the_table_entries(void) {
  start();
  define("aaa", 0, TDK_DISK_RAM, 1);
  define("bbb", 0, TDK_DISK_RAM, 1);
  define("ccc", 0, TDK_DISK_RAM, 1);
  define("ddd", 0, TDK_DISK_RAM, 1);
  TEST_ASSERT_GREATER_THAN(0, tk_def_dev((const UB *)"bbb", NULL, NULL));
  T_LDEV list[4];
  poison(list, sizeof list);
  TEST_ASSERT_EQUAL_INT(1, tk_lst_dev(list, 2, 4));
  expect_entry(&list[0], "ddd", 0, TDK_DISK_RAM, 1);
  assert_poisoned(&list[1], sizeof list[1], "an entry past the last device");
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_lst_dev(list, 3, 4));
}

// ---- Contexts
// -----------------------------------------------------------------

// A call with a wrong argument in a handler says what is wrong with the
// argument, as the order of the checks promises.
static void test_the_arguments_are_checked_before_the_context(void) {
  start();
  T_LDEV list[1];
  const host_context_t entered = host_enter(TRUE, FALSE);
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_ref_dev(NULL, NULL));
  TEST_ASSERT_EQUAL_INT(E_ID, tk_oref_dev(0, NULL));
  TEST_ASSERT_EQUAL_INT(E_PAR, tk_lst_dev(list, -1, 1));
  host_leave(entered);
}

typedef struct {
  ER get_dev;
  ER ref_dev;
  ER oref_dev;
  ER lst_dev;
} results_t;

static results_t call_all(ID devid, ID dd) {
  UB devnm[NAME_SIZE];
  T_RDEV rdev;
  T_LDEV list[1];
  return (results_t){.get_dev = tk_get_dev(devid, devnm),
                     .ref_dev = tk_ref_dev((const UB *)"hda", &rdev),
                     .oref_dev = tk_oref_dev(dd, &rdev),
                     .lst_dev = tk_lst_dev(list, 0, 1)};
}

static void test_a_handler_gets_e_ctx_from_all_four_calls(void) {
  start();
  const ID hda = define("hda", 0, TDK_DISK_HD, 512);
  const ID dd = tk_opn_dev((const UB *)"hda", TD_READ);
  TEST_ASSERT_GREATER_THAN(0, dd);
  host_snapshot_t before;
  host_take_snapshot(&before);
  const host_context_t entered = host_enter(TRUE, FALSE);
  const results_t r = call_all(hda, dd);
  host_leave(entered);
  TEST_ASSERT_EQUAL_INT(E_CTX, r.get_dev);
  TEST_ASSERT_EQUAL_INT(E_CTX, r.ref_dev);
  TEST_ASSERT_EQUAL_INT(E_CTX, r.oref_dev);
  TEST_ASSERT_EQUAL_INT(E_CTX, r.lst_dev);
  host_assert_unchanged(&before, "a refused context");
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

static void test_before_the_first_task_all_four_calls_are_e_ctx(void) {
  const results_t r = call_all(0x100, 1);
  TEST_ASSERT_EQUAL_INT(E_CTX, r.get_dev);
  TEST_ASSERT_EQUAL_INT(E_CTX, r.ref_dev);
  TEST_ASSERT_EQUAL_INT(E_CTX, r.oref_dev);
  TEST_ASSERT_EQUAL_INT(E_CTX, r.lst_dev);
}

// The calls never wait, so a task with interrupts or dispatch disabled gets the
// answer.
static void
test_a_task_with_interrupts_or_dispatch_disabled_gets_the_answer(void) {
  start();
  const ID hda = define("hda", 0, TDK_DISK_HD, 512);
  const ID dd = tk_opn_dev((const UB *)"hda", TD_READ);
  TEST_ASSERT_GREATER_THAN(0, dd);
  host_context_t entered = host_enter(FALSE, TRUE);
  results_t r = call_all(hda, dd);
  host_leave(entered);
  TEST_ASSERT_EQUAL_INT(hda, r.get_dev);
  TEST_ASSERT_EQUAL_INT(hda, r.ref_dev);
  TEST_ASSERT_EQUAL_INT(hda, r.oref_dev);
  TEST_ASSERT_EQUAL_INT(1, r.lst_dev);
  tk_dis_dsp();
  r = call_all(hda, dd);
  tk_ena_dsp();
  TEST_ASSERT_EQUAL_INT(hda, r.get_dev);
  TEST_ASSERT_EQUAL_INT(hda, r.ref_dev);
  TEST_ASSERT_EQUAL_INT(hda, r.oref_dev);
  TEST_ASSERT_EQUAL_INT(1, r.lst_dev);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_cls_dev(dd, 0));
}

void run_deviceinfo_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_get_dev_gives_the_physical_name_and_the_id_of_the_device);
  RUN_TEST(test_get_dev_gives_the_name_of_a_subunit_and_the_id_of_its_device);
  RUN_TEST(test_get_dev_is_the_inverse_of_tk_ref_dev_for_every_unit);
  RUN_TEST(test_get_dev_of_an_id_that_is_no_device_is_e_noexs);
  RUN_TEST(test_get_dev_of_a_deleted_device_is_e_noexs);
  RUN_TEST(test_get_dev_of_a_null_name_is_e_par_and_it_is_checked_first);
  RUN_TEST(test_ref_dev_gives_the_id_and_the_information_of_a_device);
  RUN_TEST(test_ref_dev_of_a_logical_name_gives_the_subunit);
  RUN_TEST(test_ref_dev_with_a_null_packet_only_gives_the_id);
  RUN_TEST(test_ref_dev_of_a_name_that_names_no_unit_is_e_noexs);
  RUN_TEST(test_ref_dev_of_a_null_name_is_e_par);
  RUN_TEST(test_oref_dev_gives_the_information_of_the_open_device);
  RUN_TEST(
      test_oref_dev_of_a_subunit_gives_the_id_and_the_number_of_the_subunit);
  RUN_TEST(test_oref_dev_of_a_descriptor_that_is_not_open_is_e_id);
  RUN_TEST(test_oref_dev_is_e_id_while_the_driver_opens_and_closes);
  RUN_TEST(test_lst_dev_gives_every_registered_device_and_the_count);
  RUN_TEST(test_lst_dev_returns_the_devices_from_start_and_how_many_remain);
  RUN_TEST(test_lst_dev_with_ndev_0_only_counts_and_may_take_a_null_array);
  RUN_TEST(test_lst_dev_with_start_past_the_last_device_is_e_noexs);
  RUN_TEST(test_lst_dev_with_a_negative_number_or_a_null_array_is_e_par);
  RUN_TEST(test_lst_dev_follows_a_delete_and_a_registration);
  RUN_TEST(test_lst_dev_counts_the_registered_devices_not_the_table_entries);
  RUN_TEST(test_the_arguments_are_checked_before_the_context);
  RUN_TEST(test_a_handler_gets_e_ctx_from_all_four_calls);
  RUN_TEST(test_before_the_first_task_all_four_calls_are_e_ctx);
  RUN_TEST(test_a_task_with_interrupts_or_dispatch_disabled_gets_the_answer);
}
