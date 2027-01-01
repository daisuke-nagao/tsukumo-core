# Cost of the floating-point registers in a task switch

What does a task pay for `TA_FPU`, and what does a kernel with the FPU cost the
tasks that do not use it? Read this note before you decide which tasks get
`TA_FPU`, or before you change `tkmc_fpu_switch()` in
[fpu.c](../../../kernel/fpu.c) or the save and restore in
[fpu.S](../../../kernel/asm/rv32/fpu.S). [Floating
point](../../kernel/behavior/floating-point.md) tells how to use the FPU.

## Summary

- A switch between two `TA_FPU` tasks takes 110 instructions more than one
  between two other tasks in `debug-fpu` (978 and 868), and 87 more in
  `release-lto-fpu` (360 and 273). When one of the two tasks has `TA_FPU`, it is
  about half of that.
- RV64 takes as many instructions, or one more, although each store and load moves
  64 bits there.
- Every measured switch stays far inside the budget of 31250 instructions, a
  tenth of a 10 ms kernel tick.
- A switch between two tasks without `TA_FPU` takes 63 instructions more in
  `debug-fpu` than in `debug`, and 19 more in `release-lto-fpu` than in
  `release-lto`. It is the same on RV64.
- Each `TA_FPU` task uses 144 bytes more of its stack, or 272 with the D
  extension, and as much again for each task exception handler that has started
  and not returned.
- A kernel without `TKERNEL_SUPPORT_FPU` pays nothing: every FPU function is
  then empty.
- These are QEMU instruction counts, not time on hardware.

## What is measured

`qemu-fpu-cost` reads `minstret`, the RISC-V counter of retired instructions,
just before a task calls `tk_wup_tsk()` for a task of a higher priority, and
again when that task has returned from `tk_slp_tsk()`. Between the two are

- `tk_wup_tsk()` in the task that wakes the other,
- the trap that switches the tasks, with the registers of both,
- the rest of `tk_slp_tsk()` in the woken task.

Both stretches that disable interrupts, the one in `tk_wup_tsk()` and the trap,
are inside this section. So when all of it is within the budget, they are too.

Each sample starts right after a tick, so that no timer interrupt falls into it.
The suite takes 10 samples of each pair of tasks and prints the largest. It fails
when one is over `BUDGET_INSTRUCTIONS` of `test/cost.h`, or when the switch
between two tasks without `TA_FPU` is not at least 33 instructions cheaper than
one that only saves (33 stores), and than one that only restores (33 loads).

## Instructions

The largest of 10 samples, the same in two runs:

| Task that wakes the other | Woken task | `debug-fpu` | `release-lto-fpu` | `debug-rv64-fpu` | `release-lto-rv64-fpu` |
| ------------------------- | ---------- | ----------: | ----------------: | ---------------: | ---------------------: |
| Without `TA_FPU`          | Without    |         868 |               273 |              868 |                    274 |
| Without `TA_FPU`          | `TA_FPU`   |         923 |               319 |              923 |                    320 |
| `TA_FPU`                  | Without    |         923 |               314 |              923 |                    315 |
| `TA_FPU`                  | `TA_FPU`   |         978 |               360 |              978 |                    361 |

The task that stops has its registers saved (33 stores), and the task that goes
on has its own restored (33 loads). The kernel does both at every switch. It does
not look whether the task changed a register.

The first row, in a kernel without the option, takes 805 instructions in `debug`
and `debug-rv64`, 254 in `release-lto` and 255 in `release-lto-rv64`. The rest of
the 868, 273 and 274 is the code that looks for `TA_FPU` in both tasks and turns
the FPU off and on.

## ROM and RAM

`llvm-size` of the same test program, `tsukumo-core-test-task-timer.elf`, with
and without the option, in bytes:

| Presets                                       | ROM (`text` + `data`) | More | RAM (`data` + `bss`) | More |
| --------------------------------------------- | --------------------: | ---: | -------------------: | ---: |
| `debug` and `debug-fpu`                       |       65567 and 66239 |  672 |    111668 and 111668 |    0 |
| `release-lto` and `release-lto-fpu`           |       35198 and 36062 |  864 |    111568 and 111568 |    0 |
| `debug-rv64` and `debug-rv64-fpu`             |       64123 and 64815 |  692 |    219624 and 219624 |    0 |
| `release-lto-rv64` and `release-lto-rv64-fpu` |       35374 and 36222 |  848 |    219552 and 219568 |   16 |

The kernel has one more variable, `tkmc_fpu_fs` of 4 bytes, which goes into
padding in the first three rows. The application in this program is also compiled
for another instruction set, so take the ROM as a guide only.

Without the option, the library of the `release` preset has the same size and the
same instructions as one built from the sources without the FPU support.

## Stack

The probe below fills the stack of a task with `0xa5`, lets interrupts preempt
the task, and looks for the lowest byte that changed. It does so once for a task
alone, and once with a task exception handler that interrupts preempt too. In
bytes:

| Preset                 | Task             | Alone | With a handler |
| ---------------------- | ---------------- | ----: | -------------: |
| `debug-fpu`            | Without `TA_FPU` |   144 |            400 |
| `debug-fpu`            | `TA_FPU`         |   288 |            688 |
| `release-lto-fpu`      | Without `TA_FPU` |   128 |            320 |
| `release-lto-fpu`      | `TA_FPU`         |   272 |            608 |
| `debug-rv64-fpu`       | Without `TA_FPU` |   288 |            768 |
| `debug-rv64-fpu`       | `TA_FPU`         |   560 |           1312 |
| `release-lto-rv64-fpu` | Without `TA_FPU` |   256 |            624 |
| `release-lto-rv64-fpu` | `TA_FPU`         |   528 |           1168 |

`TA_FPU` adds 144 bytes alone and 288 with one handler, and 272 and 544 on RV64
with the D extension. The numbers are those of the sum in
[Stack size](../../kernel/behavior/tasks.md#stack-size). For `debug-fpu`, `TA_FPU`
and a handler:

| Item                                                  | Bytes |
| ----------------------------------------------------- | ----: |
| Floating-point registers of the task                  | 144   |
| The task function                                     | 16    |
| Frame of the interrupt before the handler             | 128   |
| Record that the kernel keeps for the handler          | 48    |
| Floating-point registers, saved for the handler       | 144   |
| Entry routine `tkmc_tex_run`                          | 32    |
| The handler (16) and the functions that it calls (32) | 48    |
| Frame of an interrupt inside the handler              | 128   |
| Sum                                                   | 688   |

## Limits

- QEMU counts retired instructions under `-icount`. It does not model caches,
  pipelines or memory wait states, so the numbers are not cycles. The FPU adds
  66 accesses to the RAM, 64 of them of 64 bits on RV64, so on hardware the added
  time depends on the memory that holds the stacks.
- The section has one switch between two tasks and no other wait that ends. The
  time of the timer handler is in [timer-handler-cost.md](timer-handler-cost.md).

## Environment

- QEMU 11.1.0, machine `virt`, `-icount shift=5,sleep=off`.
- clang 20.1.7.
- The kernel tick is 10 ms.

## Reproduce

For the instructions, build a preset with the FPU and run the suite. It prints a
line for each pair, such as `fpu-cost: FF max 978`. `I` is a task without
`TA_FPU` and `F` one with it, and the task that wakes the other comes first:

```shell
cmake --preset debug-fpu
cmake --build --preset debug-fpu
ctest --test-dir build/debug-fpu -R qemu-fpu-cost -V
```

For a kernel without the option, register `suites/fpu_cost.c` outside the
`TKERNEL_SUPPORT_FPU` condition of `test/CMakeLists.txt`, and remove the cases
and the lines that use `test_spawn_fpu`.

For the ROM and the RAM, run `llvm-size` on
`build/<preset>/test/tsukumo-core-test-task-timer.elf`.

For the stack, add the probe below as `test/suites/stack_probe.c` and this line
to `test/CMakeLists.txt`, next to the other suites. Then run
`qemu-stack-probe` as above. The probe is not in the repository.

```cmake
add_test_suite(stack-probe ICOUNT_ONLY SOURCES suites/stack_probe.c)
```

```c
// Bytes of its stack that a task uses, with and without a task exception
// handler, and with and without TA_FPU.

#include <tk/tkernel.h>
#include <unity.h>

#include "putstring.h"
#include "runner.h"

enum { FILL = 0xa5, CODE = 2 };

static _Alignas(16) UB s_stack[2048];
static volatile UW s_done;

// Runs over several ticks, so that an interrupt comes in the handler.
static void handler(INT texcd) {
  (void)texcd;
  const UW start = test_mtime();
  while (test_mtime() - start < 30 * TEST_MTIME_PER_MS) {
  }
  s_done = 1;
}

static void spinning_task(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  while (!s_done) {
  }
  (void)tk_slp_tsk(TMO_FEVR);
}

static UW used(ATR attribute, BOOL raise) {
  for (UINT i = 0; i < sizeof(s_stack); ++i) {
    s_stack[i] = FILL;
  }
  s_done = 0;
  const ID id =
      tk_cre_tsk(&(T_CTSK){.tskatr = TA_HLNG | TA_USERBUF | TA_RNG3 | attribute,
                           .task = (FP)spinning_task,
                           .itskpri = TEST_CASE_PRIORITY + 1,
                           .stksz = sizeof(s_stack),
                           .bufptr = s_stack});
  TEST_ASSERT_GREATER_THAN(0, id);
  TEST_ASSERT_EQUAL_INT(E_OK, tk_def_tex(id, &(T_DTEX){.texatr = TA_HLNG,
                                                       .texhdr = (FP)handler}));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ena_tex(id, 1U << CODE));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_sta_tsk(id, 0));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_dly_tsk(30));
  if (raise) {
    TEST_ASSERT_EQUAL_INT(E_OK, tk_ras_tex(id, CODE));
    TEST_ASSERT_EQUAL_INT(E_OK, tk_dly_tsk(60));
    TEST_ASSERT_EQUAL_UINT(1, s_done);
  }
  UINT untouched = 0;
  while (untouched < sizeof(s_stack) && s_stack[untouched] == FILL) {
    ++untouched;
  }
  TEST_ASSERT_EQUAL_INT(E_OK, tk_ter_tsk(id));
  TEST_ASSERT_EQUAL_INT(E_OK, tk_del_tsk(id));
  return sizeof(s_stack) - untouched;
}

static void report(const char *name, ATR attribute) {
  putstring(name);
  putstring(" alone ");
  UnityPrintNumberUnsigned(used(attribute, FALSE));
  putstring(" with handler ");
  UnityPrintNumberUnsigned(used(attribute, TRUE));
  putstring("\n");
}

static void stack_use(void) {
  report("integer", 0);
#if TK_SUPPORT_FPU
  report("TA_FPU", TA_FPU);
#endif
}

static const test_case_t s_cases[] = {
    CASE(stack_use),
};

TEST_SUITE_MAIN("stack-probe", s_cases, 5000)
```
