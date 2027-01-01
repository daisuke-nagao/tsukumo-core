# Floating point

A task can use the FPU of a CPU with the F extension (single precision), and with
the D extension too (double precision). Each such task has floating-point
registers of its own, and the kernel saves and restores them when it switches
tasks.

The kernel does not support the FPU by default. In such a build the compiler turns
the arithmetic of `float` into calls of a runtime library, such as `__addsf3`,
and neither the kernel nor its toolchain files provide one.

## Before you use the FPU

Check three things:

- The CPU has the F extension, and the D extension too if the kernel is built for
  it. The kernel does not look for them: on a CPU without them, the first switch
  to a task with `TA_FPU` stops the system.
- The kernel is built with the CMake option `TKERNEL_SUPPORT_FPU`, for an
  instruction set that has the F extension.
- Every task that runs floating-point instructions is created with `TA_FPU`.

## Building

There is a toolchain file for each of these CPUs:

| CPU                         | Toolchain file                   | Application  | Kernel     | ABI     |
| --------------------------- | -------------------------------- | ------------ | ---------- | ------- |
| RV32 with single precision  | `cmake/toolchain-fpu.cmake`      | `rv32imafc`  | `rv32imac` | `ilp32` |
| RV64 with single and double | `cmake/toolchain-rv64-fpu.cmake` | `rv64imafdc` | `rv64imac` | `lp64`  |

The kernel has an instruction set without F and D, so that the compiler makes no
floating-point instruction in it. Pass both the toolchain file and the option when
you configure your project:

```shell
cmake -S . -B build -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=<tsukumo-core>/cmake/toolchain-fpu.cmake \
  -DTKERNEL_SUPPORT_FPU=ON
```

With a toolchain file of your own, `RISCV_MARCH` decides how much of each register
the kernel saves: 64 bits with the D extension (also as `rv64gc`), and 32 bits
without it. CMake passes that width on as `TKERNEL_FPU_FLEN`, and refuses the
option when `RISCV_MARCH` has no F extension. The headers of the kernel refuse an
application whose compiler has registers of another width. That happens when
`RISCV_MARCH` names D only through an extension that includes it, such as V or
Zcd: name `d` too.

The presets of the kernel test the two CPUs of the table. CMake also accepts RV32
with the D extension and RV64 without it, which no preset tests.

To try it with the tests of the kernel on QEMU, use the preset `debug-fpu` or
`debug-rv64-fpu` (see
[Building with TKERNEL_SUPPORT_FPU on](../../developer/testing.md#building-with-tkernel_support_fpu-on)).

## Creating a task that uses the FPU

```c
static _Alignas(16) UB s_stack[2048];

static void filter_task(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  float level = 0.0f;
  for (;;) {
    level += 0.25f * (read_sensor() - level);
    use_level(level);
    tk_dly_tsk(10);
  }
}

ID id = tk_cre_tsk(&(T_CTSK){.tskatr = TA_HLNG | TA_USERBUF | TA_FPU,
                             .task = (FP)filter_task,
                             .itskpri = 5,
                             .stksz = sizeof(s_stack),
                             .bufptr = s_stack});
```

`read_sensor()` and `use_level()` stand for functions of the application.

`TK_SUPPORT_FPU` is `TRUE` in a kernel with the FPU. In any other kernel,
`tk_cre_tsk` refuses `TA_FPU` with `E_RSATR`.

## What the kernel keeps

The registers f0 to f31 and `fcsr`, which holds the rounding mode and the
exception flags, belong to the task:

- They start at 0 each time the task is started: +0.0, round to nearest, no flag.
- They survive every switch to another task, whether an interrupt forces it or
  the task waits, and every interrupt.
- They survive a task exception handler that returns (see
  [Floating-point registers in a handler](task-exceptions.md#floating-point-registers-in-a-handler)).
- Another task can read and change them while the task does not run, with
  [`tk_get_cpr()` and `tk_set_cpr()`](task-registers.md#floating-point-registers).

## Where the FPU is off

Only a `TA_FPU` task may run floating-point instructions. The FPU is off in all of
these:

- a task without `TA_FPU`, and so the initial task, which calls `usermain()`,
- interrupt, cyclic and alarm handlers, also when they interrupt a `TA_FPU` task,
  and when `tk_sta_alm()` or `tk_cre_cyc()` of such a task calls them at once.

A floating-point instruction there is an illegal instruction. It
[stops the system](../behavior.md#when-the-kernel-stops-the-system): in
`tkmc_last_trap`, `mcause` is 2, `mepc` is the address of the instruction and
`mtval` is the instruction itself.

With the F extension the compiler can also use these instructions where the
source has no arithmetic, such as for a copy of a `float`. So keep code that
handles `float` or `double` out of handlers and of tasks without `TA_FPU`. A
handler can pass integers to a `TA_FPU` task instead.

Keep them out of the routines of
[`td_hok_dsp()` and `td_hok_int()`](debugger-support.md) too. The FPU is off in
them, except in a dispatch routine that runs because a `TA_FPU` task ends. So a
mistake in a dispatch routine stops the system at some switches only.

## Stack

A `TA_FPU` task needs more stack for its registers, at the top of its stack: 272
bytes with the D extension, and 144 without it. Each task exception handler that
has started and not returned takes as much again.
[Stack size](tasks.md#stack-size) has the whole sum.

[The cost of a switch](../../developer/notes/fpu-switch-cost.md) tells how many
instructions the registers add to a task switch.

## Limits

- Without the D extension the FPU has single precision only. The arithmetic of
  `double` calls functions such as `__adddf3`, so a program that uses it does not
  link, unless your project links a runtime library that has them. Write `1.0f`,
  as `1.0` is a `double`.
- `float` and `double` arguments and results go through integer registers, because
  the ABI is `ilp32` or `lp64`. Link only code built for the same ABI.
