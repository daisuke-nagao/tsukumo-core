# Building and running the tests

This page explains how to build and run the kernel's tests and how to read
their results. Read it before you submit a change, or when a test fails. The
kernel rules that the tests check are in
[Kernel behavior](../kernel/behavior.md).

## Two kinds of tests

| Kind | What it is | Preset | Run with |
| --- | --- | --- | --- |
| QEMU tests | One RISC-V program per test suite (`tsukumo-core-test-<suite>.elf`, in `<build dir>/test`). QEMU runs each one, and the suite ends the run by itself. | `debug` or another RISC-V preset | `ctest --test-dir <build dir> --output-on-failure --no-tests=error` |
| PC unit tests | `host-tests`, which compiles the kernel's logic and runs it without QEMU, and the unit tests of the graphics demo (`taskballs-*-tests`) and of the example game (`hoshifuri-*-tests`). The preset also runs `sysconf-limits-test` and the three [public-declaration checks](#other-ctest-tests). | `host` | `ctest --preset host` |

Each preset builds in its own directory, `build/<preset>`, inside the
repository. Git ignores `build/`.

## Run the QEMU tests

Before you start, check the following:

- CMake registers the QEMU tests only if it finds `qemu-system-riscv32` when it
  configures the build. If it does not find QEMU, it prints a warning. In that
  case, configure again with
  `-DQEMU_EXECUTABLE=<path to qemu-system-riscv32>`.
- `ctest` does not rebuild anything, so build first.
- A build directory made before the linker script moved to `boards/qemu-virt`
  caches the old linker flags and the old toolchain path, and the build fails.
  Configure it again from scratch with `cmake --fresh --preset <preset>`.

From the root of the repository:

1. Configure the build:

   ```shell
   cmake --preset debug
   ```

2. Build the kernel and every test suite:

   ```shell
   cmake --build --preset debug
   ```

3. Run the tests:

   ```shell
   ctest --test-dir build/debug --output-on-failure --no-tests=error
   ```

   `--no-tests=error` makes `ctest` fail when no test was registered, for
   example because CMake did not find QEMU, instead of reporting success.

Most suites are one CTest test named `qemu-<suite>`. The
[list of QEMU suites](notes/run_qemu.md) says what each one checks.

### How CTest decides a result

Each QEMU test has a time limit of 30 seconds. Within it, the rule depends on
the suite:

| Suites | The test passes when |
| --- | --- |
| Most suites | QEMU exits with status 0 and the output has no `:FAIL:` line. The test runner (`test/runner.c`) exits with 0 if every case passed and 1 if one failed. |
| `panic-*`, `startup-*`, `task-context-*`, `bss-clear`, `timer-cost-max` | The output has the suite's marker line and no `:FAIL:` line. CTest ignores the exit status, which alone cannot show that the suite did what it is about. |
| `selftest-<name>` pairs | `qemu-selftest-<name>-expectfail` passes when QEMU exits with a failure status, and `qemu-selftest-<name>-output` passes when the output shows the expected failed cases and the expected number of cases. Run both: `-expectfail` alone also passes when QEMU fails to start. |

The marker lines are:

| Suites | Marker |
| --- | --- |
| `panic-*` | `PANIC OK`: the kernel stopped at a deliberate fatal trap and reported the right cause. |
| `startup-success` | `STARTUP SUCCESS OK` |
| Other `startup-*` | `STARTUP FAILURE OK stage=` |
| `task-context-isr` | `1 Tests 0 Failures` |
| `task-context-no-current-wait` | `NO CURRENT WAIT OK` |
| Other `task-context-*` | `CONTEXT STOP OK` |
| `bss-clear` | `BOOT ARG OK`, then `BSS OK` |
| `timer-cost-max` | `TIMER COST MAX OK` |

The self-test suites check the test runner itself and are built to fail.
`selftest-pass` is the exception: it is one plain test, `qemu-selftest-pass`,
that must pass.

The build directory also holds `word-access-tbaa`. It runs no QEMU: it compiles
`kernel/memcpy.c` and `kernel/memset.c` to LLVM IR and checks that their word
loops access memory as a type that may alias any object. CMake registers it
only together with the QEMU tests, so
`--no-tests=error` still fails when QEMU is missing.

### Other CTest tests

Besides the suites and `word-access-tbaa`, the build directory registers these
tests:

| Test | What it checks |
| --- | --- |
| `qemu-interrupt-completion-trace`, `qemu-asm-task-trace`, `qemu-interrupt-depth-<n>-trace` | Runs the suite's program on QEMU with a trace of memory writes. `test/check_interrupt_completion.py` checks the PLIC completions of each case against the set it keeps for the suite. |
| `interrupt-completion-trace-self-test` | The self-test of that script. It runs no QEMU. |
| `consumer-configure`, `consumer-build`, `qemu-consumer` | An application in `test/consumer`, a CMake project of its own, takes the kernel in with `add_subdirectory()`, with a board and a `tsukumo_config.h` of its own, and runs on QEMU. It fails to compile without that board's `tsukumo_board.h`, to link without its `linker.ld`, and fails at run time unless the kernel uses its configuration. The three depend on one another, so a failed configure shows as one failed test. See [Using tsukumo-core as a library](library-structure.md). |
| `pico2w-hello-configure`, `pico2w-hello-build`, `pico2w-hello-image` | The first program for the Raspberry Pi Pico 2 W (`examples/pico2w-hello`, no kernel) is built with the toolchain and build type of the preset, and `tools/check_image.py` checks its UF2 file against what the RP2350 boot ROM needs and against the ELF. The program cannot run on QEMU, so this is no run on the board. The three depend on one another through a fixture. They need `uv`, not QEMU, and CMake registers them only where it finds `uv`. See [First program on the Pico 2 W](notes/pico2w-bringup.md). |
| `pico2w-uf2-self-test`, `pico2w-check_image-self-test` | The self-tests of the two Python tools of that program. Run by the `host` preset, and only where CMake finds `uv`. |
| `minimal-app-symbols`, `minimal-app-symbols-control*`, `module-independence-*`, `cost-suite-links-cyclic-*`, `cost-suite-links-alarm-*` | `llvm-nm` reads the ELF of the `minimal-app` suite, an application that calls task APIs only, and `test/check_linked_symbols.cmake` fails if the ELF defines a symbol of an optional kernel module (event flags, mailboxes, semaphores, message buffers, mutexes, fixed-size and variable-size memory pools, task events, task exceptions, subsystems, cyclic handlers, alarm handlers, interrupt management). The `minimal-app` suite also fails if its task reads `mie` and finds the external interrupt enabled. The controls read an ELF that links the modules and fail unless it defines their API and tables: `minimal-app-symbols-control` reads the `event-flag` suite (event flags, and mailboxes through the runner), and one control each reads the `semaphore`, `message-buffer`, `mutex`, `fixed-memory-pool`, `variable-memory-pool`, `cyclic`, `alarm`, `task-event`, `task-exception`, `subsystem` and `interrupt` suites, so that the names in `unused_module_symbols` are known to match how `llvm-nm` writes them. `module-independence-<suite>` reads the `semaphore`, `message-buffer`, `mutex`, `fixed-memory-pool` and `variable-memory-pool` suites and fails if one of them defines a symbol of another of the five modules or of the interrupt management module. `cost-suite-links-cyclic-<suite>` and `cost-suite-links-alarm-<suite>` read the ELF of each cost suite that measures the timer handler (`mutex-cost`, `mbf-cost`, `timer-cost`, `timer-cost-max`) and fail unless it defines the cyclic handler table or the alarm handler table, because the budget has to hold with the scan of those tables (see `NEEDS` in `add_test_suite()`). When a kernel module becomes optional, add its symbols to `unused_module_symbols` in `test/CMakeLists.txt`. |
| `sysconf-limits-test` | `kernel/sysconf.c` built again, with a different limit for every `CFN_MAX_*ID`, into a program of its own, `test/host/test_sysconf_limits.c`. The default limits repeat, so `host-tests` cannot tell a name that reports the limit of another object. It is a separate program because the limits are compile definitions. Run by the `host` preset. |
| `taskballs-configure`, `taskballs-build`, `taskballs-play` | The [graphics demo](../../examples/taskballs/README.md) is built like the consumer, then played on QEMU with the ramfb display (see [Example applications](notes/run_qemu.md#example-applications)). The three depend on one another like the consumer tests, and the demo is built with the options of the preset (`TKERNEL_CHECK_CONST`, `TKERNEL_CHECK_ISR_STACK`, LTO, warnings as errors). |
| `hoshifuri-configure`, `hoshifuri-build`, `hoshifuri-quit-from-title` | The [example game](../../examples/hoshifuri/README.md) is built like the consumer, then played on QEMU with the key `q` (see [Example applications](notes/run_qemu.md#example-applications)). The three depend on one another like the consumer tests, and the game is built with the options of the preset (`TKERNEL_CHECK_CONST`, `TKERNEL_CHECK_ISR_STACK`, LTO, warnings as errors). |
| `lwip-configure`, `lwip-build`, `qemu-lwip` | The [lwIP example](../../examples/lwip) is built like the consumer, then runs on QEMU with user-mode networking: it boots, pings the gateway, checks that a task that waits for a lwIP mutex lifts the lower task that holds it, and echoes UDP datagrams. They exist only when `LWIP_DIR` names a clone of lwIP and CMake finds QEMU. `qemu-lwip` runs in real time, so it carries the `host-clock` label and runs alone. |
| `public-declarations-direct`, `public-declarations-umbrella-off`, `public-declarations-umbrella-on` | Two translation units that include the public headers directly, through the umbrella header, and through it with `TKERNEL_CHECK_CONST`, compile and link. The `host` preset runs each as a program. The RISC-V presets register each as `<name>-link`, which builds it, one at a time. |

The trace tests, the self-test, the consumer tests, the `taskballs-configure`,
`taskballs-build`, `taskballs-play`, `hoshifuri-configure`, `hoshifuri-build`
and `hoshifuri-quit-from-title` tests, the lwIP tests, the `minimal-app-symbols`,
`module-independence-*` and `cost-suite-links-*` tests and the `-link`
checks are registered only when CMake finds QEMU, like the suites.

### Building with TKERNEL_CHECK_CONST off

The CMake option `TKERNEL_CHECK_CONST` is on by default. It declares the packet
arguments of the system calls `const`. The QEMU tests also build and pass with
it off. The `debug-const-off` preset builds `debug` that way and treats every
compiler warning as an error:

This preset requires CMake 3.24 or newer, where
`CMAKE_COMPILE_WARNING_AS_ERROR` was added. Other presets keep the project's
CMake 3.22 minimum.

```shell
cmake --preset debug-const-off
cmake --build --preset debug-const-off
ctest --test-dir build/debug-const-off --output-on-failure --no-tests=error
```

With the option off, a `const` packet passed to a system call loses its
qualifier: the compiler warns, and in `debug-const-off` the build fails. So a
test declares such a
packet, and any helper parameter that passes it on, with the kernel's `CONST`
macro instead of `const`.

`test/check_const_off_build.py <build dir>` reads the build's
`compile_commands.json`. It checks that every C source of the repository, except
the public-declaration checks, is compiled without `TKERNEL_CHECK_CONST` and
with `-Werror`. CI runs it on the `debug-const-off` build. The `host` preset
always builds with the option on.

### Building with TKERNEL_CHECK_ISR_STACK off

The CMake option `TKERNEL_CHECK_ISR_STACK` is on by default in every preset
but `debug-isr-stack-check-off`. It makes each trap exit through the kernel
that goes back to a task check the guard below the interrupt stack (see
[Interrupt stack](../kernel/interrupts.md#interrupt-stack)). The
`debug-isr-stack-check-off` preset builds `debug` with the option off:

```shell
cmake --preset debug-isr-stack-check-off
cmake --build --preset debug-isr-stack-check-off
ctest --test-dir build/debug-isr-stack-check-off --output-on-failure --no-tests=error
```

The `panic-isr-stack-timer`, `panic-isr-stack-software` and
`panic-isr-stack-asm` suites break the guard and pass only if the check stops
the system. CI checks that this preset omits those suites, their host-clock
variants and the ASM suite's PLIC trace, and that the other RV32 presets
register all of them.

To turn the option off in another configuration, add
`-DTKERNEL_CHECK_ISR_STACK=OFF` when you configure, in a build directory of
its own: the value stays in that directory's `CMakeCache.txt`, and
configuring with a preset again does not reset it.

### Guest clock and host-clock runs

By default each test runs QEMU on an instruction-count clock:

```sh
qemu-system-riscv32 -machine virt -bios none -nographic -icount shift=5,sleep=off -kernel <suite ELF>
```

With `-icount`, guest time follows the number of instructions the guest has
run instead of the host clock: one instruction takes 2^shift ns, so 32 ns at
shift 5, and a 10 ms kernel tick holds 312500 instructions. With `sleep=off`,
guest time jumps to the next timer deadline while the idle task halts in `wfi`
(the RISC-V wait-for-interrupt instruction), instead of waiting in real time.
The tests wait on timers, so on the host clock a stalled host stretches the
guest's waits and runs differ. On the instruction-count clock the UART log is
the same on every run, and a suite takes a fraction of a second.

A fixed schedule can hide a race that only the host clock shows. So every suite
that is meant to pass also runs once on the host clock, as
`qemu-<suite>-hostclock`, with this command:

```sh
qemu-system-riscv32 -machine virt -bios none -nographic -kernel <suite ELF>
```

These tests carry the label `host-clock`, and so do the graphics demo's
`taskballs-play` and the example game's `hoshifuri-quit-from-title`, which run
only on the host clock.
`ctest -L host-clock` runs only these tests, and `ctest -LE host-clock` skips
them. They run one at a time (CTest `RUN_SERIAL`), because a stalled host
would stretch the guest's waits.

The cache variable `QEMU_ICOUNT_SHIFT` selects the clock:

| `QEMU_ICOUNT_SHIFT` | Main tests run with | Main tests one at a time | `-hostclock` tests | Instruction-count suites |
| --- | --- | --- | --- | --- |
| A number (default `5`) | `-icount shift=<number>,sleep=off` | No | Registered | Registered only for a number of 8 or less |
| `auto` | `-icount shift=auto`, which lets QEMU follow the host clock | Yes | Registered | Not registered |
| Empty (`-DQEMU_ICOUNT_SHIFT=`) | The host clock | Yes | Not registered | Not registered |

The instruction-count suites are `idle-halt`, `mailbox-cost`, `mbf-cost`,
`mutex-cost`, `timer-cost` and `timer-cost-max`. They read `minstret`, the RISC-V counter of
retired instructions. QEMU counts instructions in `minstret` only under `-icount`; on
the host clock the counter returns host timer ticks, which are not comparable.
These suites therefore have no `-hostclock` run. They also depend on how many
instructions fit in a unit of guest time: with `auto` that ratio follows the
host, and with a shift above 8 a spinning idle task would run too few
instructions for `idle-halt` to tell it from a halted one. When CMake skips one
of these suites, it warns at configure time: `<suite>: not run, it needs
QEMU_ICOUNT_SHIFT to be a number of 8 or less`.

## Run the tests at every optimization level

The suites should pass at every optimization level, with and without link-time
optimization (LTO), which lets the compiler optimize across source files. Four
presets set the level, and each has an LTO twin. Run the tests in all eight:

| Preset | Optimization | LTO twin |
| --- | --- | --- |
| `debug` | `-O0` | `debug-lto` |
| `release` | `-O3` | `release-lto` |
| `relwithdebinfo` | `-O2` | `relwithdebinfo-lto` |
| `minsizerel` | `-Os` | `minsizerel-lto` |

For example, for `relwithdebinfo-lto`:

```shell
cmake --preset relwithdebinfo-lto
cmake --build --preset relwithdebinfo-lto
ctest --test-dir build/relwithdebinfo-lto --output-on-failure --no-tests=error
```

At `-O0`, clang does not optimize functions across files, so `debug-lto` builds
with LTO but optimizes little.

Also run the tests in `debug-const-off`, which builds `debug` with
`TKERNEL_CHECK_CONST` off (see
[Building with TKERNEL_CHECK_CONST off](#building-with-tkernel_check_const-off))
and in `debug-isr-stack-check-off`, which builds `debug` with
`TKERNEL_CHECK_ISR_STACK` off (see
[Building with TKERNEL_CHECK_ISR_STACK off](#building-with-tkernel_check_isr_stack-off)).

Every new build directory downloads Unity when it is configured. To reuse a
copy without network access, see
[Configure without network access](#configure-without-network-access).

The [memory and mailbox validation record](notes/optimization-lto-validation.md)
explains why the optimizer is a risk for the kernel's memory copies and mailbox
links (aliasing between pointers of different types), and records the six
configurations, the steps to reproduce, the results and the limits.

## Run the PC unit tests

The PC unit tests cover the kernel's logic: lists, wait queues, the timer
handler, the PLIC driver and `tkmc_memset`. They need no QEMU and no RISC-V
toolchain: the `host` preset builds them with the PC's own clang, with
AddressSanitizer and UndefinedBehaviorSanitizer (UBSan) switched on.

```shell
cmake --preset host
cmake --build --preset host
ctest --preset host
```

### What the PC tests compile

The kernel sources are compiled unchanged. Two headers that touch the machine,
`include/sys/interrupt.h` and `include/sys/ioport.h`, are replaced by stand-ins
in `test/host/shadow/sys/`, which come first on the include path. The task
switch `__launch_task()` is replaced by a stand-in that fails the test.

| Source | In the PC tests |
| --- | --- |
| `kernel/context.c`, `task.c`, `task_event.c`, `task_exception.c`, `subsystem.c`, `micro_wait.c`, `cache.c`, `power.c`, `sysconf.c`, `fastlock.c`, `fastmlock.c`, `kmalloc.c`, `device.c`, `deviceio.c`, `regops.c`, `system.c`, `timer.c`, `semaphore.c`, `event_flag.c`, `mailbox.c`, `message_buffer.c`, `mutex.c`, `fixed_memory_pool.c`, `variable_memory_pool.c`, `cyclic.c`, `alarm.c`, `intctl.c` | Compiled |
| `kernel/memset.c` | Compiled through `test/host/memset_under_test.c`, which disables its weak `memset` alias so that it does not clash with the C library |
| `kernel/memcpy.c` | Not compiled: its weak `memcpy` alias would clash with the C library. The `memcpy` QEMU suite tests it. |
| `kernel/start.c` (boot, linker symbols, the first task launch), `kernel/ini_tsk.c`, `kernel/panic.c` and the assembly files | Not compiled. The QEMU tests cover them. |

### What the PC tests cannot check

The PC tests run the kernel on a fake machine: a model of the interrupt flag,
a few device registers and a log of every access to them. It cannot switch
stacks. When a call would block, the test stops the call at that point and
checks the kernel's queues and task states. The tests therefore check what
happens when a task blocks and when it is woken, but not the values a woken
task returns, and no task ends there. The QEMU tests check those.

The PC has 64-bit pointers, and the kernel keeps 32-bit addresses in plain
integers, for example in a new task's initial frame. The PC tests do not check
those either. A 32-bit build (`-m32`) was not possible on the machine where
these tests were written, because its clang ships the sanitizer runtimes for
x86_64 only. [`test/host/fakes.h`](../../test/host/fakes.h) describes the fake
machine in full.

## Name a test

A test's name says what it tests and what it promises, so that a failure
report reads as the rule that broke. The rule is the same for the PC tests and
the QEMU cases:

1. Start with the subject. That is the API the test calls, in lower case with
   underscores (`tk_sig_sem`, `enable_int`, `end_of_int`). A test of several
   APIs or of a mechanism names the feature instead (`semaphore`,
   `timer_queue`, `interrupt_stack`).
2. Then state the promise in the present tense: what the subject does or
   keeps.
3. Leave out the articles a, an and the.
4. Start a PC test with `test_`. A QEMU case has no prefix.

For example, `test_tk_cre_sem_refuses_null_packet_and_keeps_free_slots` is a PC
test, and `semaphore_fifo_first_keeps_head_ahead` is a QEMU case.

The cases of the runner's self-test suites (`selftest-*`) are the exception.
They are fixtures named for the part they play, such as `pass_case` and
`hang_case`, and the CTest regular expressions in `test/CMakeLists.txt` refer to
those names.

## Configure without network access

The tests use [Unity](https://github.com/ThrowTheSwitch/Unity) v2.6.1, a unit
test framework for C. The first configure of each build directory downloads it
with CMake's FetchContent module, so it needs network access. Without network
access, point `FETCHCONTENT_SOURCE_DIR_UNITY` at an existing copy of the Unity
source tree when you configure:

```shell
cmake --preset debug -DFETCHCONTENT_SOURCE_DIR_UNITY=<path to a Unity source tree>
```
