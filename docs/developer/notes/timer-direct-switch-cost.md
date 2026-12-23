# Timer wake-up before and after the direct switch

PR #157 (283d1a0) made the timer trap switch to the task it wakes. Before it,
the timer handler raised a software interrupt (MSIP) and returned, and a second
trap made the switch. This note measures what that change saved: the
instructions and traps from the moment the timer interrupt can be taken to the
first instruction of the woken task.

Read the numbers as QEMU instruction counts, not time on hardware. Cycles and
interrupt latency on a board belong to the ticket for hardware measurements;
no RV32 board is available.

## Summary

* The switch inside the timer trap removed one trap per wake-up: two traps
  (timer, then software interrupt) before, one (timer) after.
* It saved 56 to 58 instructions per wake-up, comparing the minimum of each
  run, in every configuration and in both cases below. The saving does not
  depend on the optimization level, which fits the removal of a trap entry and
  exit written in assembly.
* At `debug` that is 6% of the path (905 to 848 instructions for a normal
  tick); at `minsizerel` 18% (311 to 254).
* Current main (6f8e666) differs from 283d1a0 by other changes as well: at
  `minsizerel` the path grew by 34 instructions, at `debug` it shrank by 8.
  This note does not split those changes apart.

## What is measured

One probe, byte for byte the same file, was built into each of three commits:

| Name | Commit             | What it is                                                                     |
| ---- | ------------------ | ------------------------------------------------------------------------------ |
| A    | 217a188 (283d1a0^) | Before: the timer trap requests a second trap to switch tasks.                 |
| B    | 283d1a0            | After: PR #157. It also adds nested external interrupts and reworks `start.S`. |
| C    | 6f8e666            | Current main.                                                                  |

The probe runs two tasks and nothing else that can wake:

* H, the high-priority task, calls `tk_dly_tsk(1)` 100 times. The first thing it
  does after each return is read `minstret`, the RISC-V counter of retired
  instructions.
* L, the low-priority task, runs whenever H sleeps.
  * **Normal tick:** L stores `minstret` in a loop, so its last store comes
    just before the timer trap.
  * **Late tick:** L clears `MIE` (interrupts off), waits 2.5 ticks on
    `mtime`, stores `minstret` and sets `MIE` again. The timer handler then
    finds more than one tick elapsed.
* A sample is H's reading minus L's last store. It covers the trap entry, the
  timer handler, the task switch and the return from `tk_dly_tsk`. In the
  normal case it also includes up to one iteration of L's loop: the spread of
  about 10 instructions at `debug` and 1 to 3 at `minsizerel`.
* The first 3 samples are dropped as warm-up, which leaves 97 per run.
* Traps per wake-up: each case was also run with 100 and with 200 wake-ups
  under QEMU `-d int`. The difference in logged traps, divided by 100, is the
  number of traps per wake-up. Every trap in the difference was an interrupt
  (cause 7 timer or cause 3 software); no exception appeared.

The probe does not use the test runner. The runner keeps a timed sleep of its
own, which could end inside the measured window, and commit A has no
`test_instret()`.

## Results

Instructions per wake-up, minimum / median / maximum of 97 samples:

| Configuration    | Case   |                 A |                 B |                C |
| ---------------- | ------ | ----------------: | ----------------: | ---------------: |
| `debug`          | normal |   898 / 905 / 913 |   840 / 848 / 855 |  832 / 840 / 847 |
| `debug`          | late   | 991 / 1083 / 1083 | 933 / 1025 / 1311 | 863 / 893 / 1210 |
| `debug-lto`      | normal |   885 / 893 / 900 |   827 / 835 / 842 |  818 / 825 / 833 |
| `debug-lto`      | late   | 974 / 1062 / 1329 |  916 / 917 / 1004 |  846 / 847 / 873 |
| `minsizerel`     | normal |   310 / 311 / 312 |   254 / 254 / 254 |  287 / 288 / 289 |
| `minsizerel`     | late   |   324 / 336 / 336 |   266 / 278 / 278 |  296 / 303 / 303 |
| `minsizerel-lto` | normal |   307 / 308 / 309 |   249 / 250 / 251 |  284 / 285 / 286 |
| `minsizerel-lto` | late   |   321 / 333 / 333 |   263 / 275 / 275 |  293 / 300 / 300 |

Traps per wake-up, the same in all four configurations:

| Case   | A                      | B                      | C                      |
| ------ | ---------------------- | ---------------------- | ---------------------- |
| normal | 4: 2 timer, 2 software | 3: 2 timer, 1 software | 3: 2 timer, 1 software |
| late   | 3: 1 timer, 2 software | 2: 1 timer, 1 software | 2: 1 timer, 1 software |

One software interrupt per wake-up in every commit is H's own `tk_dly_tsk`,
which switches to L through a software interrupt. It falls outside the measured
window. The normal case shows two timer traps because `tk_dly_tsk(1)` waits into
the second tick; the window covers only the second of these traps. So inside the
window, A takes a timer trap and a software interrupt, and B and C take the
timer trap only.

In the late case the samples take a few distinct values (991 and 1083 in A at
`debug`, alternating). The 2.5-tick wait starts at a different point of a tick
each time, so the handler probably finds two elapsed ticks in one wake-up and
three in the next; the probe does not record the number of ticks. The median
of such a run depends on which value is more frequent, so compare the late
case by its minimum: the median of `debug-lto` falls by 145 from A to B only
because the more frequent value changed.

## Conclusion

The direct switch is worth one trap, 56 to 58 instructions, per wake-up from
the timer. That is the whole of the difference between A and B in this
measurement: the gap between the minimums is the same for a normal tick and a
late one and at every optimization level. Other changes in PR #157 may also
move the count, but they would have to add up to the same 56 to 58
instructions everywhere, so the probe shows no sign of them.

Commit C changed the timer and trap code further, for example UTC accounting
(PR #167), interrupt completion (PR #170) and mtime sampling (PR #182).

## Limits

* QEMU counts retired instructions under `-icount`. It does not model caches,
  pipelines or memory wait states, so the numbers are not cycles.
* The window starts at L's last store of `minstret`, not at the instruction
  the interrupt arrives on. In the normal case that adds up to one loop
  iteration; in the late case the window starts one instruction before `MIE`
  is set.
* The probe measures one woken task and no other timed wait. Many waits
  ending in one tick are in [timer-handler-cost.md](timer-handler-cost.md)
  and [timer-delay-budget.md](timer-delay-budget.md).

## Environment

* QEMU 11.1.0 (`v11.1.0-12130-ge470268ff4`), Windows build, one fixed command
  line for every run:

  ```sh
  qemu-system-riscv32 -machine virt -bios none -nographic -monitor none \
    -serial stdio -icount shift=5,sleep=off -kernel <elf>
  ```

  The trap counts add `-d int -D <log>` and count the lines that start with
  `riscv_cpu_do_interrupt`.
* clang 20.1.7, the presets `debug`, `debug-lto`, `minsizerel` and
  `minsizerel-lto` of each commit, configured with `cmake --preset <name> -S
  <worktree> -B <build dir>`. The kernel tick is 100000 `mtime` counts (10 ms)
  in all three commits (`TICK_COUNTS` in `kernel/timer.c`).
* Each commit was checked out in its own `git worktree`. The probe was added
  there and is not in the repository.

## Reproduce

Add `test/suites/direct_switch_probe.c` below to a worktree of the commit and
append this to its `CMakeLists.txt`. It builds one ELF per case and sample
count:

```cmake
foreach(probe_case normal late)
  foreach(probe_n 100 200)
    set(probe_name direct-switch-probe-${probe_case}-${probe_n})
    add_test_suite(${probe_name} SOURCES test/suites/direct_switch_probe.c)
    if(probe_case STREQUAL late)
      set(probe_late 1)
    else()
      set(probe_late 0)
    endif()
    target_compile_definitions(${PROJECT_NAME}-test-${probe_name}.elf
                               PRIVATE PROBE_N=${probe_n} PROBE_LATE=${probe_late})
  endforeach()
endforeach()
```

Build the target `tsukumo-core-test-direct-switch-probe-<case>-<n>.elf` and
run it with the QEMU command above. The probe prints a `SUMMARY` line, the
dropped `WARMUP` samples and all `SAMPLES`, and ends through the test finisher
with status 0 when every sample is above 0 and below 1000000.

`test/suites/direct_switch_probe.c`
(sha256 `52d18afafeb32ea7c0b4b2035a8c985e5c15f7ed3dc1c8ddabd892f5088434c2`):

```c
// Instructions from "the timer interrupt becomes takeable while a low-priority
// task runs" to "the woken high-priority task resumes".
//
// Built without the test runner (own usermain, own output, own finisher
// write): the runner polls with a timed sleep of its own, which could wake in
// the measured window, and the older commits have no test_instret().
//
// PROBE_LATE=0: L runs with interrupts on and stores minstret in a loop.
// PROBE_LATE=1: L disables interrupts, waits 2.5 ticks, stores minstret and
// re-enables interrupts at once, so the handler finds more than one tick
// elapsed. PROBE_N is the number of samples, set per ELF by CMakeLists.txt.

#include <tk/tkernel.h>

#include "finish.h"
#include "putstring.h"

#ifndef PROBE_N
#error "PROBE_N is not defined"
#endif
#ifndef PROBE_LATE
#error "PROBE_LATE is not defined"
#endif

enum {
  WARMUP = 3,
  LIMIT = 1000000,
  STACK_WORDS = 512,
  H_PRI = 3,
  L_PRI = 6,
  TICK_COUNTS = 100000, // mtime counts per kernel tick, as kernel/timer.c
};

static const char *const CASE_NAME = PROBE_LATE ? "late" : "normal";

static volatile UW s_last;
static volatile UW s_samples[PROBE_N];
static UW s_stack_h[STACK_WORDS] __attribute__((aligned(16)));
static UW s_stack_l[STACK_WORDS] __attribute__((aligned(16)));

static inline UW read_minstret(void) {
  UW count;
  __asm__ volatile("csrr %0, minstret" : "=r"(count)::"memory");
  return count;
}

static void putdec(UW value) {
  char digits[10];
  int n = 0;
  do {
    digits[n++] = (char)('0' + value % 10);
    value /= 10;
  } while (value != 0);
  while (n > 0) {
    tkmc_putchar(digits[--n]);
  }
}

#if PROBE_LATE
static UD read_mtime(void) {
  UW hi, lo, hi2;
  do {
    hi = in_w(0x0200BFF8 + 4);
    lo = in_w(0x0200BFF8);
    hi2 = in_w(0x0200BFF8 + 4);
  } while (hi != hi2);
  return ((UD)hi << 32) | lo;
}
#endif

static void low_task(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
#if PROBE_LATE
  for (;;) {
    __asm__ volatile("csrc mstatus, %0" ::"r"(8) : "memory");
    UD start = read_mtime();
    while (read_mtime() - start < (UD)(TICK_COUNTS * 5 / 2)) {
    }
    s_last = read_minstret();
    __asm__ volatile("csrs mstatus, %0" ::"r"(8) : "memory");
  }
#else
  for (;;) {
    s_last = read_minstret();
  }
#endif
}

static void finish(void) {
  UW sorted[PROBE_N - WARMUP];
  UW count = PROBE_N - WARMUP;
  for (UW i = 0; i < count; ++i) {
    UW v = s_samples[WARMUP + i];
    UW j = i;
    while (j > 0 && sorted[j - 1] > v) {
      sorted[j] = sorted[j - 1];
      --j;
    }
    sorted[j] = v;
  }
  putstring("SUMMARY ");
  putstring(CASE_NAME);
  putstring(" count=");
  putdec(count);
  putstring(" min=");
  putdec(sorted[0]);
  putstring(" median=");
  putdec(sorted[count / 2]);
  putstring(" max=");
  putdec(sorted[count - 1]);
  putstring("\nWARMUP ");
  putstring(CASE_NAME);
  for (UW i = 0; i < WARMUP; ++i) {
    tkmc_putchar(' ');
    putdec(s_samples[i]);
  }
  putstring("\nSAMPLES ");
  putstring(CASE_NAME);
  for (UW i = 0; i < count; ++i) {
    tkmc_putchar(' ');
    putdec(s_samples[WARMUP + i]);
  }
  putstring("\n");
  UW bad = sorted[0] == 0 || sorted[count - 1] >= LIMIT;
  if (bad) {
    putstring("PROBE_FAIL sample out of range\n");
  }
  test_exit(bad);
}

static void high_task(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  for (UW i = 0; i < PROBE_N; ++i) {
    tk_dly_tsk(1);
    UW t = read_minstret();
    s_samples[i] = t - s_last;
  }
  finish();
}

static void create_and_start(FP entry, PRI pri, UW *stack) {
  ID id = tk_cre_tsk(&(T_CTSK){.exinf = 0,
                               .tskatr = TA_HLNG | TA_USERBUF,
                               .task = entry,
                               .itskpri = pri,
                               .stksz = STACK_WORDS * sizeof(UW),
                               .bufptr = stack});
  if (id <= 0 || tk_sta_tsk(id, 0) != E_OK) {
    putstring("PROBE_FAIL task setup\n");
    test_exit(1);
  }
}

void usermain(int _a0) {
  (void)_a0;
  create_and_start((FP)high_task, H_PRI, s_stack_h);
  create_and_start((FP)low_task, L_PRI, s_stack_l);
}
```
