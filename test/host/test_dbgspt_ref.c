/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The debugger's state calls: td_ref_sem() and its thirteen siblings give what
// the tk_ref_ call of the object gives, from a task, from an interrupt handler
// and with interrupts disabled, and td_ref_tsk() adds the start address and
// the stack. The tests make objects with the calls an application uses and read
// them as a debugger does.

#include <limits.h>
#include <stdio.h>
#include <string.h>

#include <tk/dbgspt.h>
#include <tk/tkernel.h>
#include <unity.h>

#include "context.h"
#include "fakes.h"

enum { FILL = 0xA5 };

static _Alignas(16) UW s_stack[64];
static _Alignas(16) unsigned char s_mbf[64];
static _Alignas(16) unsigned char s_mpf[64];
static _Alignas(16) unsigned char s_mpl[256];

static void task_entry(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
}
static void handler(void *exinf) { (void)exinf; }
static void tex_handler(INT texcd) { (void)texcd; }

static void setup(void) {
  host_reset();
  host_set_current(host_make_task(HOST_HIGH_PRIORITY));
}

// One kind of object that a number names: how to make one whose packet holds
// values of its own, how to delete it, the two calls, and the size of the
// packet. The calls take the packet as void * so that one table serves all.
typedef struct {
  const char *name;
  ID (*create)(void);
  ER (*remove)(ID);
  ER (*td)(ID, void *);
  ER (*tk)(ID, void *);
  size_t size;
  ID limit;
} kind_t;

#define EXINF ((void *)0x1234)

static ID create_sem(void) {
  return tk_cre_sem(
      &(T_CSEM){.exinf = EXINF, .sematr = TA_TFIFO, .isemcnt = 2, .maxsem = 5});
}
static ID create_flg(void) {
  return tk_cre_flg(
      &(T_CFLG){.exinf = EXINF, .flgatr = TA_TFIFO, .iflgptn = 0x5});
}
static ID create_mbx(void) {
  return tk_cre_mbx(&(T_CMBX){.exinf = EXINF, .mbxatr = TA_TFIFO | TA_MFIFO});
}
static ID create_mtx(void) {
  return tk_cre_mtx(&(T_CMTX){.exinf = EXINF, .mtxatr = TA_TFIFO});
}
static ID create_mbf(void) {
  return tk_cre_mbf(&(T_CMBF){.exinf = EXINF,
                              .mbfatr = TA_USERBUF | TA_TFIFO,
                              .bufsz = sizeof s_mbf,
                              .maxmsz = 16,
                              .bufptr = s_mbf});
}
static ID create_mpf(void) {
  return tk_cre_mpf(&(T_CMPF){.exinf = EXINF,
                              .mpfatr = TA_USERBUF | TA_TFIFO,
                              .mpfcnt = 3,
                              .blfsz = 16,
                              .bufptr = s_mpf});
}
static ID create_mpl(void) {
  return tk_cre_mpl(&(T_CMPL){.exinf = EXINF,
                              .mplatr = TA_USERBUF | TA_TFIFO,
                              .mplsz = sizeof s_mpl,
                              .bufptr = s_mpl});
}
static ID started_cyc(void) {
  const ID cycid = tk_cre_cyc(&(T_CCYC){
      .exinf = EXINF, .cycatr = TA_HLNG, .cychdr = (FP)handler, .cyctim = 30});
  if (cycid > 0) {
    TEST_ASSERT_EQUAL_INT(E_OK, tk_sta_cyc(cycid));
  }
  return cycid;
}
static ID create_cyc_u(void) {
  const ID cycid = tk_cre_cyc_u(&(T_CCYC_U){.exinf = EXINF,
                                            .cycatr = TA_HLNG,
                                            .cychdr = (FP)handler,
                                            .cyctim_u = 30000});
  if (cycid > 0) {
    TEST_ASSERT_EQUAL_INT(E_OK, tk_sta_cyc(cycid));
  }
  return cycid;
}
static ID started_alm(void) {
  const ID almid = tk_cre_alm(
      &(T_CALM){.exinf = EXINF, .almatr = TA_HLNG, .almhdr = (FP)handler});
  if (almid > 0) {
    TEST_ASSERT_EQUAL_INT(E_OK, tk_sta_alm(almid, 50));
  }
  return almid;
}
static ID create_alm_u(void) {
  const ID almid = tk_cre_alm(
      &(T_CALM){.exinf = EXINF, .almatr = TA_HLNG, .almhdr = (FP)handler});
  if (almid > 0) {
    TEST_ASSERT_EQUAL_INT(E_OK, tk_sta_alm_u(almid, 50000));
  }
  return almid;
}
static ID create_ssy(void) {
  return tk_def_ssy(1, &(T_DSSY){.ssypri = 3}) == E_OK ? 1 : E_SYS;
}
static ER remove_ssy(ID ssid) { return tk_def_ssy(ssid, NULL); }

#define REF_PAIR(abbr)                                                         \
  static ER td_##abbr(ID id, void *p) { return td_ref_##abbr(id, p); }         \
  static ER tk_##abbr(ID id, void *p) { return tk_ref_##abbr(id, p); }
REF_PAIR(sem)
REF_PAIR(flg)
REF_PAIR(mbx)
REF_PAIR(mtx)
REF_PAIR(mbf)
REF_PAIR(mpf)
REF_PAIR(mpl)
REF_PAIR(cyc)
REF_PAIR(cyc_u)
REF_PAIR(alm)
REF_PAIR(alm_u)
REF_PAIR(ssy)

static const kind_t kinds[] = {
    {"sem", create_sem, tk_del_sem, td_sem, tk_sem, sizeof(TD_RSEM),
     CFN_MAX_SEMID},
    {"flg", create_flg, tk_del_flg, td_flg, tk_flg, sizeof(TD_RFLG),
     CFN_MAX_FLGID},
    {"mbx", create_mbx, tk_del_mbx, td_mbx, tk_mbx, sizeof(TD_RMBX),
     CFN_MAX_MBXID},
    {"mtx", create_mtx, tk_del_mtx, td_mtx, tk_mtx, sizeof(TD_RMTX),
     CFN_MAX_MTXID},
    {"mbf", create_mbf, tk_del_mbf, td_mbf, tk_mbf, sizeof(TD_RMBF),
     CFN_MAX_MBFID},
    {"mpf", create_mpf, tk_del_mpf, td_mpf, tk_mpf, sizeof(TD_RMPF),
     CFN_MAX_MPFID},
    {"mpl", create_mpl, tk_del_mpl, td_mpl, tk_mpl, sizeof(TD_RMPL),
     CFN_MAX_MPLID},
    {"cyc", started_cyc, tk_del_cyc, td_cyc, tk_cyc, sizeof(TD_RCYC),
     CFN_MAX_CYCID},
    {"cyc_u", create_cyc_u, tk_del_cyc, td_cyc_u, tk_cyc_u, sizeof(TD_RCYC_U),
     CFN_MAX_CYCID},
    {"alm", started_alm, tk_del_alm, td_alm, tk_alm, sizeof(TD_RALM),
     CFN_MAX_ALMID},
    {"alm_u", create_alm_u, tk_del_alm, td_alm_u, tk_alm_u, sizeof(TD_RALM_U),
     CFN_MAX_ALMID},
    {"ssy", create_ssy, remove_ssy, td_ssy, tk_ssy, sizeof(TD_RSSY),
     CFN_MAX_SSYID},
};

// Large enough for every packet the tests use.
typedef union {
  unsigned char bytes[64];
  void *align;
} packet_t;

static packet_t filled(void) {
  packet_t p;
  memset(&p, FILL, sizeof p);
  return p;
}

static void assert_untouched(const packet_t *p, size_t size, const char *what) {
  for (size_t i = 0; i < size; ++i) {
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(FILL, p->bytes[i], what);
  }
}

// A packet that a call wrote: not every byte of it is still the fill.
static void assert_written(const packet_t *p, size_t size, const char *what) {
  for (size_t i = 0; i < size; ++i) {
    if (p->bytes[i] != FILL) {
      return;
    }
  }
  TEST_FAIL_MESSAGE(what);
}

static const struct {
  const char *name;
  BOOL in_isr;
  BOOL interrupts_off;
} contexts[] = {
    {"a task", FALSE, FALSE},
    {"a task with interrupts off", FALSE, TRUE},
    {"an ISR", TRUE, FALSE},
    {"an ISR with interrupts off", TRUE, TRUE},
};

// Every field that T_RTSK has is the same in the TD_RTSK.
static void assert_same_task_state(const T_RTSK *expected, const TD_RTSK *got,
                                   const char *where) {
  TEST_ASSERT_EQUAL_PTR_MESSAGE(expected->exinf, got->exinf, where);
  TEST_ASSERT_EQUAL_INT_MESSAGE(expected->tskpri, got->tskpri, where);
  TEST_ASSERT_EQUAL_INT_MESSAGE(expected->tskbpri, got->tskbpri, where);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(expected->tskstat, got->tskstat, where);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(expected->tskwait, got->tskwait, where);
  TEST_ASSERT_EQUAL_INT_MESSAGE(expected->wid, got->wid, where);
  TEST_ASSERT_EQUAL_INT_MESSAGE(expected->wupcnt, got->wupcnt, where);
  TEST_ASSERT_EQUAL_INT_MESSAGE(expected->suscnt, got->suscnt, where);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(expected->waitmask, got->waitmask, where);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(expected->texmask, got->texmask, where);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(expected->tskevent, got->tskevent, where);
}

// The call gives the packet of the tk_ call made from a task, whatever the
// context, and changes nothing. The six tk_ calls that refuse an ISR (those of
// the mutex, the message buffer, both memory pools, the task exception and the
// subsystem) are the reason that a debugger needs calls of its own.
static void
test_a_td_ref_call_gives_what_the_tk_call_gives_in_any_context(void) {
  for (UINT k = 0; k < HOST_COUNT(kinds); ++k) {
    const kind_t *kind = &kinds[k];
    setup();
    const ID id = kind->create();
    TEST_ASSERT_GREATER_THAN_MESSAGE(0, id, kind->name);
    packet_t expected = filled();
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, kind->tk(id, &expected), kind->name);
    assert_written(&expected, kind->size, kind->name);

    for (UINT c = 0; c < HOST_COUNT(contexts); ++c) {
      char where[96];
      snprintf(where, sizeof where, "%s from %s", kind->name, contexts[c].name);
      host_snapshot_t before;
      host_take_snapshot(&before);
      packet_t got = filled();

      const host_context_t entered =
          host_enter(contexts[c].in_isr, contexts[c].interrupts_off);
      const ER ercd = kind->td(id, &got);
      const BOOL enabled = host_interrupts_enabled();
      const BOOL still_in_isr = tkmc_in_isr();
      host_leave(entered);

      TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, ercd, where);
      TEST_ASSERT_EQUAL_MESSAGE(!contexts[c].interrupts_off, enabled, where);
      TEST_ASSERT_EQUAL_MESSAGE(contexts[c].in_isr, still_in_isr, where);
      TEST_ASSERT_EQUAL_MEMORY_MESSAGE(&expected, &got, kind->size, where);
      assert_written(&got, kind->size, where);
      for (size_t i = kind->size; i < sizeof got; ++i) {
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(FILL, got.bytes[i], where);
      }
      host_assert_unchanged(&before, where);
    }
    host_check_kernel_state();
  }
}

// A refusal gives the code that the tk_ call gives, in the order E_ID, E_PAR,
// E_NOEXS, from any context, and writes nothing.
static void test_a_td_ref_call_refuses_a_bad_call_and_writes_nothing(void) {
  for (UINT k = 0; k < HOST_COUNT(kinds); ++k) {
    const kind_t *kind = &kinds[k];
    setup();
    const ID bad_ids[] = {INT_MIN, -1, 0, kind->limit + 1, INT_MAX};
    for (UINT c = 0; c < HOST_COUNT(contexts); ++c) {
      char where[96];
      snprintf(where, sizeof where, "%s from %s", kind->name, contexts[c].name);
      host_snapshot_t before;
      host_take_snapshot(&before);
      const host_context_t entered =
          host_enter(contexts[c].in_isr, contexts[c].interrupts_off);
      for (UINT i = 0; i < HOST_COUNT(bad_ids); ++i) {
        packet_t p = filled();
        TEST_ASSERT_EQUAL_INT_MESSAGE(E_ID, kind->td(bad_ids[i], &p), where);
        assert_untouched(&p, kind->size, where);
        // The ID is checked first.
        TEST_ASSERT_EQUAL_INT_MESSAGE(E_ID, kind->td(bad_ids[i], NULL), where);
      }
      const ID absent[] = {1, kind->limit};
      for (UINT a = 0; a < HOST_COUNT(absent); ++a) {
        const ID id = absent[a];
        packet_t p = filled();
        TEST_ASSERT_EQUAL_INT_MESSAGE(E_NOEXS, kind->td(id, &p), where);
        assert_untouched(&p, kind->size, where);
        // Then the packet, before the existence of the object.
        TEST_ASSERT_EQUAL_INT_MESSAGE(E_PAR, kind->td(id, NULL), where);
      }
      host_leave(entered);
      host_assert_unchanged(&before, where);
    }

    // An object that is deleted is not there any more.
    const ID id = kind->create();
    TEST_ASSERT_GREATER_THAN_MESSAGE(0, id, kind->name);
    packet_t p = filled();
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, kind->td(id, &p), kind->name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, kind->remove(id), kind->name);
    p = filled();
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_NOEXS, kind->td(id, &p), kind->name);
    assert_untouched(&p, kind->size, kind->name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_PAR, kind->td(id, NULL), kind->name);
    host_check_kernel_state();
  }
}

// A debugger may stop the program before the first task starts, and then there
// is no task to run in: the subsystem's tk_ call refuses that, and the td_ call
// does not.
static void test_td_ref_ssy_works_before_the_first_task(void) {
  setup();
  TEST_ASSERT_EQUAL_INT(1, create_ssy());
  current = NULL;
  host_snapshot_t before;
  host_take_snapshot(&before);
  T_RSSY rssy = {0};
  TEST_ASSERT_EQUAL_INT(E_OK, td_ref_ssy(1, &rssy));
  TEST_ASSERT_EQUAL_INT(3, rssy.ssypri);
  rssy.ssypri = FILL;
  TEST_ASSERT_EQUAL_INT(E_NOEXS, td_ref_ssy(2, &rssy));
  TEST_ASSERT_EQUAL_INT(FILL, rssy.ssypri);
  host_assert_unchanged(&before, "before the first task");
}

// td_ref_sys() gives the state that tk_ref_sys() gives in the same context: a
// handler gets TSS_INDP alone, and a task gets TSS_TSK, with TSS_DINT added
// while its interrupts are off.
static void test_td_ref_sys_gives_what_tk_ref_sys_gives_in_each_context(void) {
  setup();
  host_make_task(HOST_LOW_PRIORITY);
  for (UINT c = 0; c < HOST_COUNT(contexts); ++c) {
    host_snapshot_t before;
    host_take_snapshot(&before);
    T_RSYS expected = {0}, got = {0};
    BOOL enabled;
    const host_context_t entered =
        host_enter(contexts[c].in_isr, contexts[c].interrupts_off);
    const ER tk_ercd = tk_ref_sys(&expected);
    const ER td_ercd = td_ref_sys(&got);
    enabled = host_interrupts_enabled();
    host_leave(entered);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_ercd, contexts[c].name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, td_ercd, contexts[c].name);
    TEST_ASSERT_EQUAL_MESSAGE(!contexts[c].interrupts_off, enabled,
                              contexts[c].name);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(expected.sysstat, got.sysstat,
                                   contexts[c].name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(expected.runtskid, got.runtskid,
                                  contexts[c].name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(expected.schedtskid, got.schedtskid,
                                  contexts[c].name);
    host_assert_unchanged(&before, contexts[c].name);
  }
  TEST_ASSERT_EQUAL_INT(E_PAR, td_ref_sys(NULL));
  host_check_kernel_state();
}

// The task exception state in every context: tk_ref_tex() refuses an ISR, and
// td_ref_tex() does not.
static void test_td_ref_tex_gives_what_tk_ref_tex_gives_in_any_context(void) {
  setup();
  host_use_ring(TA_RNG1);
  const ID tskid = host_make_task(HOST_LOW_PRIORITY);
  TEST_ASSERT_EQUAL_INT(
      E_OK, tk_def_tex(tskid, &(T_DTEX){.texatr = TA_HLNG,
                                        .texhdr = (FP)tex_handler}));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ena_tex(tskid, 0x5));
  T_RTEX expected = {0};
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ref_tex(tskid, &expected));
  TEST_ASSERT_EQUAL_HEX(0x5, expected.texmask);

  for (UINT c = 0; c < HOST_COUNT(contexts); ++c) {
    host_snapshot_t before;
    host_take_snapshot(&before);
    TD_RTEX got = {0xdead, 0xbeef};
    TD_RTEX none = {0xdead, 0xbeef};
    TD_RTEX self_packet = {0, 0};
    const host_context_t entered =
        host_enter(contexts[c].in_isr, contexts[c].interrupts_off);
    const ER ercd = td_ref_tex(tskid, &got);
    const ER bad_id = td_ref_tex(CFN_MAX_TSKID + 1, &none);
    const ER null_packet = td_ref_tex(tskid, NULL);
    const ER no_task = td_ref_tex(CFN_MAX_TSKID, &none);
    // A handler has no task of its own: TSK_SELF is an error in it.
    const ER self = td_ref_tex(TSK_SELF, &self_packet);
    host_leave(entered);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, ercd, contexts[c].name);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(expected.texmask, got.texmask,
                                  contexts[c].name);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(expected.pendtex, got.pendtex,
                                  contexts[c].name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_ID, bad_id, contexts[c].name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_PAR, null_packet, contexts[c].name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_NOEXS, no_task, contexts[c].name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(contexts[c].in_isr ? E_ID : E_OK, self,
                                  contexts[c].name);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(0xdead, none.pendtex, contexts[c].name);
    TEST_ASSERT_EQUAL_HEX_MESSAGE(0xbeef, none.texmask, contexts[c].name);
    host_assert_unchanged(&before, contexts[c].name);
  }
  host_check_kernel_state();
}

// td_ref_tsk() gives what tk_ref_tsk() gives, in every state of a task and in
// every context, and the start address, the size of the stack and its initial
// pointer besides. The stack runs from istack down by stksz, so the task keeps
// to the buffer that tk_cre_tsk() was given.
static void test_td_ref_tsk_adds_the_start_address_and_the_stack(void) {
  for (UINT c = 0; c < HOST_COUNT(contexts); ++c) {
    setup();
    const ID tskid = tk_cre_tsk(&(T_CTSK){.exinf = EXINF,
                                          .tskatr = TA_HLNG | TA_USERBUF,
                                          .task = (FP)task_entry,
                                          .itskpri = HOST_LOW_PRIORITY,
                                          .stksz = sizeof s_stack,
                                          .bufptr = s_stack});
    TEST_ASSERT_GREATER_THAN(0, tskid);

    for (UINT started = 0; started < 2; ++started) {
      if (started) {
        TEST_ASSERT_EQUAL_INT(E_OK, tk_sta_tsk(tskid, 0));
      }
      T_RTSK expected;
      TEST_ASSERT_EQUAL_INT(E_OK, tk_ref_tsk(tskid, &expected));
      host_snapshot_t before;
      host_take_snapshot(&before);
      TD_RTSK got;
      memset(&got, FILL, sizeof got);

      const host_context_t entered =
          host_enter(contexts[c].in_isr, contexts[c].interrupts_off);
      const ER ercd = td_ref_tsk(tskid, &got);
      host_leave(entered);

      TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, ercd, contexts[c].name);
      assert_same_task_state(&expected, &got, contexts[c].name);
      TEST_ASSERT_TRUE_MESSAGE(got.task == (FP)task_entry, contexts[c].name);
      TEST_ASSERT_EQUAL_INT_MESSAGE((INT)sizeof s_stack, got.stksz,
                                    contexts[c].name);
      TEST_ASSERT_EQUAL_PTR_MESSAGE((unsigned char *)s_stack + sizeof s_stack,
                                    got.istack, contexts[c].name);
      host_assert_unchanged(&before, contexts[c].name);
    }
    host_check_kernel_state();
  }
}

// A task that waits for a semaphore, is suspended, has a wakeup queued, has an
// event, a disabled wait factor, an enabled task exception and a priority that
// a mutex raised has a value in every field of the packet that differs from the
// others (the test checks that), so a field that the call leaves out or takes
// from another shows.
enum { BASE_PRIORITY = 9, CEILING_PRIORITY = 7, SEMAPHORES_BEFORE = 4 };
static void test_td_ref_tsk_copies_every_field_of_a_busy_task(void) {
  host_reset();
  host_use_ring(TA_RNG1);
  // The semaphore comes after some others, so that its ID is not one of the
  // other values of the packet.
  for (UINT i = 0; i < SEMAPHORES_BEFORE; ++i) {
    TEST_ASSERT_GREATER_THAN(0, create_sem());
  }
  const ID semid = create_sem();
  const ID mtxid =
      tk_cre_mtx(&(T_CMTX){.mtxatr = TA_CEILING, .ceilpri = CEILING_PRIORITY});
  TEST_ASSERT_GREATER_THAN(0, mtxid);
  const ID waiter = host_make_task(BASE_PRIORITY);
  const ID other = host_make_task(HOST_LOW_PRIORITY);
  host_set_current(waiter);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_loc_mtx(mtxid, TMO_FEVR));
  HOST_EXPECT_WAIT(tk_wai_sem(semid, 3, TMO_FEVR));
  host_set_current(other);
  TEST_ASSERT_EQUAL_INT(
      E_OK, tk_def_tex(waiter, &(T_DTEX){.texatr = TA_HLNG,
                                         .texhdr = (FP)tex_handler}));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ena_tex(waiter, 0x6));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_sus_tsk(waiter));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_wup_tsk(waiter));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_wup_tsk(waiter));
  TEST_ASSERT_GREATER_OR_EQUAL(0, tk_sig_tev(waiter, 5));
  TEST_ASSERT_GREATER_OR_EQUAL(0, tk_dis_wai(waiter, TTW_FLG));

  T_RTSK expected;
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ref_tsk(waiter, &expected));
  TEST_ASSERT_EQUAL_INT(semid, expected.wid);
  TEST_ASSERT_EQUAL_INT(CEILING_PRIORITY, expected.tskpri);
  TEST_ASSERT_EQUAL_INT(BASE_PRIORITY, expected.tskbpri);
  TEST_ASSERT_EQUAL_UINT(TTW_SEM, expected.tskwait);
  TEST_ASSERT_EQUAL_INT(1, expected.suscnt);
  TEST_ASSERT_EQUAL_INT(2, expected.wupcnt);
  TEST_ASSERT_EQUAL_HEX(TTW_FLG, expected.waitmask);
  TEST_ASSERT_EQUAL_HEX(0x6, expected.texmask);
  TEST_ASSERT_EQUAL_HEX(1U << 4, expected.tskevent);
  TEST_ASSERT_NOT_EQUAL(0, expected.tskstat & TTS_SUS);
  const UW values[] = {(UW)expected.tskpri, (UW)expected.tskbpri,
                       expected.tskstat,    expected.tskwait,
                       (UW)expected.wid,    (UW)expected.wupcnt,
                       (UW)expected.suscnt, expected.waitmask,
                       expected.texmask,    expected.tskevent};
  for (UINT i = 0; i < HOST_COUNT(values); ++i) {
    for (UINT j = i + 1; j < HOST_COUNT(values); ++j) {
      TEST_ASSERT_NOT_EQUAL_MESSAGE(values[i], values[j],
                                    "two fields of the packet have one value");
    }
  }

  for (UINT c = 0; c < HOST_COUNT(contexts); ++c) {
    TD_RTSK got;
    memset(&got, FILL, sizeof got);
    const host_context_t entered =
        host_enter(contexts[c].in_isr, contexts[c].interrupts_off);
    const ER ercd = td_ref_tsk(waiter, &got);
    host_leave(entered);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, ercd, contexts[c].name);
    assert_same_task_state(&expected, &got, contexts[c].name);
  }
  host_check_kernel_state();
}

// TSK_SELF from a task is the calling task, not the first task: the packet is
// that of the ID of the caller.
static void test_td_ref_tsk_of_TSK_SELF_is_the_calling_task(void) {
  host_reset();
  host_make_task(HOST_LOW_PRIORITY);
  const ID caller = host_make_task(HOST_HIGH_PRIORITY);
  host_set_current(caller);
  TD_RTSK by_id, by_self;
  memset(&by_self, FILL, sizeof by_self);
  TEST_ASSERT_EQUAL_INT(E_OK, td_ref_tsk(caller, &by_id));
  TEST_ASSERT_EQUAL_INT(E_OK, td_ref_tsk(TSK_SELF, &by_self));
  TEST_ASSERT_EQUAL_INT(HOST_HIGH_PRIORITY, by_self.tskpri);
  TEST_ASSERT_EQUAL_UINT(TTS_RUN, by_self.tskstat);
  TEST_ASSERT_EQUAL_PTR(by_id.istack, by_self.istack);
  TEST_ASSERT_EQUAL_INT(by_id.stksz, by_self.stksz);
  TEST_ASSERT_TRUE(by_id.task == by_self.task);
}

// The same fields in every state of a task that the scene holds, which the
// tk_ call reads in its own way for the running task of an ISR.
static void test_td_ref_tsk_gives_the_tk_state_of_a_task_in_every_state(void) {
  for (UINT c = 0; c < HOST_COUNT(contexts); ++c) {
    host_reset();
    const host_scene_t scene = host_build_scene(
        contexts[c].in_isr ? HOST_CALLER_ISR : HOST_CALLER_TASK);
    const ID ids[] = {scene.running, scene.ready, scene.waiting, scene.dormant};
    for (UINT i = 0; i < HOST_COUNT(ids); ++i) {
      T_RTSK expected;
      TD_RTSK got;
      memset(&got, FILL, sizeof got);
      const host_context_t entered =
          host_enter(contexts[c].in_isr, contexts[c].interrupts_off);
      const ER tk_ercd = tk_ref_tsk(ids[i], &expected);
      const ER td_ercd = td_ref_tsk(ids[i], &got);
      host_leave(entered);
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_OK, tk_ercd, contexts[c].name);
      assert_same_task_state(&expected, &got, contexts[c].name);
      TEST_ASSERT_GREATER_THAN_MESSAGE((INT)sizeof(StashedRegisters), got.stksz,
                                       contexts[c].name);
      TEST_ASSERT_NOT_NULL_MESSAGE(got.istack, contexts[c].name);
    }
    host_check_kernel_state();
  }
}

// TSK_SELF is the calling task; a handler has none, and neither has the code
// before the first task. An ID that is out of range, a NULL packet and a task
// that does not exist are refused in that order, and nothing is written.
static void test_td_ref_tsk_refuses_a_bad_call_and_writes_nothing(void) {
  setup();
  const ID bad_ids[] = {INT_MIN, -1, CFN_MAX_TSKID + 1, INT_MAX};
  for (UINT c = 0; c < HOST_COUNT(contexts); ++c) {
    host_snapshot_t before;
    host_take_snapshot(&before);
    const host_context_t entered =
        host_enter(contexts[c].in_isr, contexts[c].interrupts_off);
    for (UINT i = 0; i < HOST_COUNT(bad_ids); ++i) {
      TD_RTSK p;
      memset(&p, FILL, sizeof p);
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_ID, td_ref_tsk(bad_ids[i], &p),
                                    contexts[c].name);
      TEST_ASSERT_EQUAL_INT_MESSAGE(E_ID, td_ref_tsk(bad_ids[i], NULL),
                                    contexts[c].name);
      for (size_t b = 0; b < sizeof p; ++b) {
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(FILL, ((unsigned char *)&p)[b],
                                       contexts[c].name);
      }
    }
    TD_RTSK p;
    memset(&p, FILL, sizeof p);
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_NOEXS, td_ref_tsk(CFN_MAX_TSKID, &p),
                                  contexts[c].name);
    for (size_t b = 0; b < sizeof p; ++b) {
      TEST_ASSERT_EQUAL_HEX8_MESSAGE(FILL, ((unsigned char *)&p)[b],
                                     contexts[c].name);
    }
    TEST_ASSERT_EQUAL_INT_MESSAGE(E_PAR, td_ref_tsk(CFN_MAX_TSKID, NULL),
                                  contexts[c].name);
    // TSK_SELF is checked before the packet: a handler has no task of its own.
    TEST_ASSERT_EQUAL_INT_MESSAGE(contexts[c].in_isr ? E_ID : E_PAR,
                                  td_ref_tsk(TSK_SELF, NULL), contexts[c].name);
    const ER self = td_ref_tsk(TSK_SELF, &p);
    host_leave(entered);
    TEST_ASSERT_EQUAL_INT_MESSAGE(contexts[c].in_isr ? E_ID : E_OK, self,
                                  contexts[c].name);
    host_assert_unchanged(&before, contexts[c].name);
  }

  current = NULL;
  TD_RTSK p;
  TEST_ASSERT_EQUAL_INT(E_ID, td_ref_tsk(TSK_SELF, &p));
}

void run_dbgspt_ref_tests(void) {
  UnitySetTestFile(__FILE__);
  RUN_TEST(test_a_td_ref_call_gives_what_the_tk_call_gives_in_any_context);
  RUN_TEST(test_a_td_ref_call_refuses_a_bad_call_and_writes_nothing);
  RUN_TEST(test_td_ref_ssy_works_before_the_first_task);
  RUN_TEST(test_td_ref_sys_gives_what_tk_ref_sys_gives_in_each_context);
  RUN_TEST(test_td_ref_tex_gives_what_tk_ref_tex_gives_in_any_context);
  RUN_TEST(test_td_ref_tsk_adds_the_start_address_and_the_stack);
  RUN_TEST(test_td_ref_tsk_gives_the_tk_state_of_a_task_in_every_state);
  RUN_TEST(test_td_ref_tsk_copies_every_field_of_a_busy_task);
  RUN_TEST(test_td_ref_tsk_of_TSK_SELF_is_the_calling_task);
  RUN_TEST(test_td_ref_tsk_refuses_a_bad_call_and_writes_nothing);
}
