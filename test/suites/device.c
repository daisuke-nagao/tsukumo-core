/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// Device registration on the target: tasks that register at the same time, the
// event that the subsystems get, and a handler of the task-independent portion
// that is refused. The PC tests (test_device.c) check the names, the limits,
// every refusal and a long random run against a model.

#include <tk/tkernel.h>
#include <unity.h>

#include "runner.h"

enum {
  ROUNDS = 6,
  PAUSE_MS = 10,
  FIRST_PRIORITY = 2,
  SECOND_PRIORITY = 3,
  SSYID = 12
};
_Static_assert(SECOND_PRIORITY < TEST_CASE_PRIORITY,
               "a child must preempt the case, to start at once");

static T_DDEV driver(INT nsub) {
  return (T_DDEV){.drvatr = TDA_OPENREQ,
                  .devatr = TDK_DISK_RAM,
                  .nsub = nsub,
                  .blksz = 512};
}

// ---- Tasks that register together
// --------------------------------------------

typedef struct {
  const char *name;
  volatile ID devid;
} registrant_t;

static void registrant(void *arg) {
  registrant_t *r = arg;
  for (INT round = 0; round < ROUNDS; ++round) {
    T_DDEV ddev = driver(round);
    const ID devid = tk_def_dev((UB *)r->name, &ddev, NULL);
    TEST_ASSERT_GREATER_THAN(0, devid);
    if (r->devid != 0) {
      TEST_ASSERT_EQUAL_INT(r->devid, devid);
    }
    r->devid = devid;
    tk_dly_tsk(PAUSE_MS);
  }
  test_checkpoint();
}

static registrant_t s_registrants[] = {{"rsa", 0}, {"rsb", 0}, {"rsc", 0}};

static void tasks_that_register_different_devices_get_different_ids(void) {
  for (UINT i = 0; i < 3; ++i) {
    s_registrants[i].devid = 0;
  }
  test_spawn(registrant, FIRST_PRIORITY, &s_registrants[0]);
  test_spawn(registrant, SECOND_PRIORITY, &s_registrants[1]);
  test_spawn(registrant, SECOND_PRIORITY, &s_registrants[2]);
  test_join_expect(3);
  TEST_ASSERT_NOT_EQUAL(s_registrants[0].devid, s_registrants[1].devid);
  TEST_ASSERT_NOT_EQUAL(s_registrants[0].devid, s_registrants[2].devid);
  TEST_ASSERT_NOT_EQUAL(s_registrants[1].devid, s_registrants[2].devid);
  for (UINT i = 0; i < 3; ++i) {
    TEST_ASSERT_EQUAL_INT(s_registrants[i].devid,
                          tk_def_dev((UB *)s_registrants[i].name, NULL, NULL));
  }
}

static registrant_t s_shared = {"hda", 0};

static void tasks_that_register_one_name_share_one_entry(void) {
  s_shared.devid = 0;
  test_spawn(registrant, FIRST_PRIORITY, &s_shared);
  test_spawn(registrant, SECOND_PRIORITY, &s_shared);
  test_join_expect(2);
  TEST_ASSERT_EQUAL_INT(s_shared.devid,
                        tk_def_dev((UB *)s_shared.name, NULL, NULL));
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_def_dev((UB *)s_shared.name, NULL, NULL));
}

// ---- The event
// ---------------------------------------------------------------

static volatile INT s_events;
static volatile INT s_evttyp[4];
static volatile INT s_info[4];

static ER recording_event_function(INT evttyp, INT info) {
  if (s_events < 4) {
    s_evttyp[s_events] = evttyp;
    s_info[s_events] = info;
  }
  s_events = s_events + 1;
  return E_OK;
}

static void a_registration_and_a_delete_call_the_event_function(void) {
  s_events = 0;
  T_DSSY dssy = {
      .ssyatr = 0, .ssypri = 1, .eventfn = (FP)recording_event_function};
  TEST_ASSERT_EQUAL(E_OK, tk_def_ssy(SSYID, &dssy));
  T_DDEV ddev = driver(0);
  const ID devid = tk_def_dev((UB *)"fla", &ddev, NULL);
  TEST_ASSERT_GREATER_THAN(0, devid);
  TEST_ASSERT_EQUAL_INT(devid, tk_def_dev((UB *)"fla", NULL, NULL));
  TEST_ASSERT_EQUAL(E_OK, tk_def_ssy(SSYID, NULL));
  TEST_ASSERT_EQUAL_INT(2, s_events);
  TEST_ASSERT_EQUAL_INT(TSEVT_DEVICE_REGIST, s_evttyp[0]);
  TEST_ASSERT_EQUAL_INT(devid, s_info[0]);
  TEST_ASSERT_EQUAL_INT(TSEVT_DEVICE_DELETE, s_evttyp[1]);
  TEST_ASSERT_EQUAL_INT(devid, s_info[1]);
}

// ---- The initial information
// -------------------------------------------------

static void the_initial_information_is_the_same_from_both_calls(void) {
  T_DDEV ddev = driver(0);
  T_IDEV from_def = {.evtmbfid = -1};
  T_IDEV from_ref = {.evtmbfid = -2};
  const ID devid = tk_def_dev((UB *)"kba", &ddev, &from_def);
  TEST_ASSERT_GREATER_THAN(0, devid);
  TEST_ASSERT_EQUAL(E_OK, tk_ref_idv(&from_ref));
  TEST_ASSERT_EQUAL_INT(from_def.evtmbfid, from_ref.evtmbfid);
  TEST_ASSERT_EQUAL_INT(0, from_ref.evtmbfid);
  TEST_ASSERT_EQUAL_INT(devid, tk_def_dev((UB *)"kba", NULL, NULL));
}

// ---- A handler
// ---------------------------------------------------------------

static volatile INT s_result;
static volatile UINT s_calls;

static void registering_handler(void *exinf) {
  (void)exinf;
  T_DDEV ddev = driver(0);
  s_result = tk_def_dev((UB *)"rsa", &ddev, NULL);
  s_calls = s_calls + 1;
}

static void a_handler_of_the_task_independent_portion_is_refused(void) {
  s_calls = 0;
  s_result = E_SYS;
  const ID almid = tk_cre_alm(
      &(T_CALM){.almatr = TA_HLNG, .almhdr = (FP)registering_handler});
  TEST_ASSERT_GREATER_THAN(0, almid);
  TEST_ASSERT_EQUAL(E_OK, tk_sta_alm(almid, 10));
  TEST_ASSERT_TRUE(TEST_WAIT_UNTIL(s_calls >= 1, 1000));
  TEST_ASSERT_EQUAL(E_OK, tk_del_alm(almid));
  TEST_ASSERT_EQUAL_INT(E_CTX, s_result);
  // Nothing was registered.
  TEST_ASSERT_EQUAL_INT(E_NOEXS, tk_def_dev((UB *)"rsa", NULL, NULL));
}

static const test_case_t s_cases[] = {
    CASE(tasks_that_register_different_devices_get_different_ids),
    CASE(tasks_that_register_one_name_share_one_entry),
    CASE(a_registration_and_a_delete_call_the_event_function),
    CASE(the_initial_information_is_the_same_from_both_calls),
    CASE(a_handler_of_the_task_independent_portion_is_refused),
};

TEST_SUITE_MAIN("device", s_cases, 5000)
