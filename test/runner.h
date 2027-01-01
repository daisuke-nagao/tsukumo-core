/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01A17BD3_A8B7_73E0_8A61_5AF2739D1329
#define UUID_01A17BD3_A8B7_73E0_8A61_5AF2739D1329

#include <tk/tkernel.h>

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

/// One test case. fn runs in its own task, so a failed assert ends only that
/// task and the runner moves on to the next case. tskatr is an attribute that
/// the task needs besides the usual ones.
typedef struct {
  const char *name;
  void (*fn)(void);
  ATR tskatr;
} test_case_t;

/// How many UW one CPU register takes: 1 on RV32, 2 on RV64. The suites count
/// a stack in UW, and a saved frame is as wide as the registers.
enum { TEST_STACK_SCALE = sizeof(tkm_ureg) / sizeof(UW) };

enum { TEST_STACK_WORDS = 512 * TEST_STACK_SCALE };

/// Starts the runner task. Called from usermain, which runs on a small
/// stack and must not assert. limit_ms is the time one case may take before it
/// is reported as a timeout and the suite is aborted.
extern void test_start_runner(const char *suite, const test_case_t *cases,
                              UINT count, UINT limit_ms);

/// Defines usermain for a suite. A suite without cases fails to compile, so it
/// can never report "0 Tests 0 Failures" as a success.
#define TEST_SUITE_MAIN(suite, cases, limit_ms)                                \
  _Static_assert(sizeof(cases) / sizeof((cases)[0]) > 0,                       \
                 "a test suite needs at least one case");                      \
  void usermain(int _a0) {                                                     \
    (void)_a0;                                                                 \
    test_start_runner((suite), (cases), sizeof(cases) / sizeof((cases)[0]),    \
                      (limit_ms));                                             \
  }

/// Starts a child task of the running case and returns its ID. Registered
/// children are waited for before the case is concluded, even if the case never
/// calls test_join(). prio is the kernel priority (lower is higher); a child
/// that has a higher priority than the case runs as soon as it starts. A failed
/// assert in fn ends only the child.
extern ID test_spawn(void (*fn)(void *), PRI prio, void *arg);

/// test_spawn() for a child that uses the FPU (TA_FPU).
extern ID test_spawn_fpu(void (*fn)(void *), PRI prio, void *arg);

/// Waits until every child spawned by the running case has exited.
extern void test_join(void);

/// Called by a child after the asserts that matter. A child that never ran, or
/// ran to the wrong place, would otherwise let the case pass without checking
/// anything.
extern void test_checkpoint(void);

/// test_join(), then asserts that exactly n checkpoints were reached.
extern void test_join_expect(UINT n);

/// Kernel priorities of the runner and of a running case (lower is higher). A
/// child that must start running at once, before test_spawn() returns, takes a
/// priority below TEST_CASE_PRIORITY in value; a child that must wait until the
/// case blocks takes one above it. Suites check their choices against this with
/// _Static_assert.
enum { TEST_RUNNER_PRIORITY = 1, TEST_CASE_PRIORITY = 4 };

/// The machine timer. It counts TEST_MTIME_PER_MS per millisecond, at the rate
/// of the board, and wraps after 2^32 counts (about 429 seconds at 10 MHz), so
/// compare differences only.
enum { TEST_MTIME_PER_MS = TKM_BOARD_MTIME_FREQUENCY / 1000 };
extern UW test_mtime(void);

/// Reads sp inside a non-inlined function. The sample includes any frame
/// the compiler allocates for this function.
extern UW test_read_sp(void);

/// A child callback and its argument, for a child that records an API result
/// before reaching the runner checkpoint.
typedef struct {
  ER (*fn)(void *);
  void *arg;
  volatile ER *result;
} test_callback_task_t;
extern void test_run_callback_task(void *arg);

/// Delays so a lower-priority child can enter its wait, then spins for the
/// given time while it remains starved by the case.
extern void test_delay_then_spin(RELTIM delay_ms, RELTIM spin_ms);

/// Returns test_mtime() taken in the middle of a kernel tick (10 ms). A timed
/// wait of n ticks lasts between n-1 and n ticks from an arbitrary start, so a
/// lower-bound check can only tell "n ticks" from "n-1 ticks" when the start is
/// not right after a tick edge, where a wait that is one tick short still lasts
/// as long as the bound. From mid-tick the two differ by half a tick.
extern UW test_mtime_mid_tick(void);

/// The number of instructions the hart has retired, from the minstret counter.
/// Under QEMU's -icount it counts guest instructions; without it QEMU counts
/// host time instead, so a test that relies on it is registered with
/// ICOUNT_ONLY (see add_test_suite() in CMakeLists.txt). It wraps after 2^32
/// instructions, so compare differences only.
static inline UW test_instret(void) {
  UW count;
  __asm__ volatile("csrr %0, minstret" : "=r"(count)::"memory");
  return count;
}

/// Whether the hart takes machine interrupts (mstatus.MIE). The "memory"
/// clobber keeps the compiler from moving the read across the kernel calls a
/// test reads it around.
static inline BOOL test_irq_enabled(void) {
  UINT status;
  __asm__ volatile("csrr %0, mstatus" : "=r"(status)::"memory");
  return (status & MSTATUS_MIE) != 0;
}

/// The mstatus and mie CSRs as they are now.
static inline UW test_read_mstatus(void) {
  UW value;
  __asm__ volatile("csrr %0, mstatus" : "=r"(value));
  return value;
}

static inline UW test_read_mie(void) {
  UW value;
  __asm__ volatile("csrr %0, mie" : "=r"(value));
  return value;
}

/// Polls cond, sleeping one tick between polls (tk_dly_tsk(1) sleeps two
/// ticks), until it holds or limit_ms has passed. The value is whether it
/// held. A GNU statement expression, so cond is evaluated in the caller.
#define TEST_WAIT_UNTIL(cond, limit_ms)                                        \
  ({                                                                           \
    UW start_ = test_mtime();                                                  \
    BOOL ok_ = TRUE;                                                           \
    while (!(cond)) {                                                          \
      if ((UW)(test_mtime() - start_) > (limit_ms) * TEST_MTIME_PER_MS) {      \
        ok_ = FALSE;                                                           \
        break;                                                                 \
      }                                                                        \
      tk_dly_tsk(1);                                                           \
    }                                                                          \
    ok_;                                                                       \
  })

/// One entry of a case table, named after the case function.
#define CASE(fn) {#fn, fn, 0}

/// The same for a case that uses float or double. In a build with the F
/// extension the compiler makes floating-point instructions of it, which only a
/// TA_FPU task may run. Without the extension it makes none, and the kernel
/// refuses the attribute.
#ifdef TKERNEL_SUPPORT_FPU
#define CASE_FPU(fn) {#fn, fn, TA_FPU}
#else
#define CASE_FPU(fn) CASE(fn)
#endif

/// The state of a task (TTS_*), read from the kernel's task table with
/// interrupts off.
extern UINT test_task_state(ID id);

/// Creates a mailbox with the given attributes, and fails the case if the
/// kernel refuses.
extern ID test_create_mailbox(ATR attributes);

/// Byte copy and compare for snapshots of kernel state, which a suite may take
/// inside a handler.
static inline void test_copy_bytes(void *to, const void *from, UINT size) {
  unsigned char *dst = to;
  const unsigned char *src = from;
  for (UINT i = 0; i < size; ++i) {
    dst[i] = src[i];
  }
}

static inline BOOL test_equal_bytes(const void *a, const void *b, UINT size) {
  const unsigned char *left = a, *right = b;
  for (UINT i = 0; i < size; ++i) {
    if (left[i] != right[i]) {
      return FALSE;
    }
  }
  return TRUE;
}

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A17BD3_A8B7_73E0_8A61_5AF2739D1329 */
