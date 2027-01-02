# Building and running the tests

How do you build and run the kernel's tests, and how do you read their results?
Read this page before you submit a change, or when a test fails. The kernel
rules that the tests check are in [Kernel behavior](../kernel/behavior.md).

## Two kinds of tests

| Kind          | What it is                                                                                                                                                                                                                                                                                       | Preset                           | Run with                                                            |
| ------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ | -------------------------------- | ------------------------------------------------------------------- |
| QEMU tests    | One RISC-V program per test suite (`tsukumo-core-test-<suite>.elf`, in `<build dir>/test`). QEMU runs each one, and the suite ends the run by itself.                                                                                                                                            | `debug` or another RISC-V preset | `ctest --test-dir <build dir> --output-on-failure --no-tests=error` |
| PC unit tests | `host-tests`, which compiles the kernel's logic and runs it without QEMU, and the unit tests of the graphics demo (`taskballs-*-tests`) and of the example game (`hoshifuri-*-tests`). The preset also runs `sysconf-limits-test` and the three [public-declaration checks](#other-ctest-tests). | `host`                           | `ctest --preset host`                                               |

Each preset builds in its own directory, `build/<preset>`, inside the
repository. Git ignores `build/`.

## Run the QEMU tests

Before you start, check the following:

- CMake registers the QEMU tests only if it finds `qemu-system-riscv32`, or
  `qemu-system-riscv64` for the RV64 presets, when it configures the build. If it
  does not find QEMU, it prints a warning. In that case, configure again with
  `-DQEMU_EXECUTABLE=<path to that program>`.
- `ctest` does not rebuild anything, so build first.
- A build directory made before the linker script moved to `boards/qemu-virt`
  caches the old linker flags and the old toolchain path, and the build fails.
  Delete that directory, `build/<preset>`, and configure it again.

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

CMake registers each suite with CTest, CMake's test driver. Most suites are one
CTest test named `qemu-<suite>`. The
[list of QEMU suites](notes/run-qemu.md) says what each one checks.

### The test runner

Most suites use the shared test runner in `test/runner.c`. It is built on
Unity, the C unit-test framework that the build downloads at configure time.

- The runner runs each case in its own task.
- It prints a result line for each case and a summary.
- It ends QEMU with exit status 0 if no case failed and 1 if one did.
- A case that does not finish in time is reported as a timeout and aborts its
  suite.

### How CTest decides a result

Each QEMU test has a time limit of 30 seconds. Within it, the rule depends on
the suite:

| Suites                                                                  | The test passes when                                                                                                                                                           |
| ----------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| Most suites                                                             | QEMU exits with status 0 and the output has no `:FAIL:` line.                                                                                                                  |
| `panic-*`, `startup-*`, `task-context-*`, `bss-clear`, `timer-cost-max` | The output has the suite's marker line and no `:FAIL:` line. CTest ignores the exit status, because the status alone cannot show that the suite reached the behavior it tests. |
| `selftest-<name>` pairs                                                 | See [Self-test pairs](#self-test-pairs).                                                                                                                                       |

The marker lines are:

| Suites                         | Marker                                                                                  |
| ------------------------------ | --------------------------------------------------------------------------------------- |
| `panic-*`                      | `PANIC OK`: the kernel stopped at a deliberate fatal trap and reported the right cause. |
| `startup-success`              | `STARTUP SUCCESS OK`                                                                    |
| Other `startup-*`              | `STARTUP FAILURE OK stage=`                                                             |
| `task-context-isr`             | `1 Tests 0 Failures`                                                                    |
| `task-context-no-current-wait` | `NO CURRENT WAIT OK`                                                                    |
| Other `task-context-*`         | `CONTEXT STOP OK`                                                                       |
| `bss-clear`                    | `BOOT ARG OK`, then `BSS OK`                                                            |
| `timer-cost-max`               | `TIMER COST MAX OK`                                                                     |

#### Self-test pairs

The self-test suites check the test runner itself and are built to fail. Each
one is a pair of tests:

| Test                              | Passes when                                                                  |
| --------------------------------- | ---------------------------------------------------------------------------- |
| `qemu-selftest-<name>-expectfail` | QEMU exits with a failure status.                                            |
| `qemu-selftest-<name>-output`     | The output shows the expected failed cases and the expected number of cases. |

Run both tests of a pair, because `-expectfail` alone also passes when QEMU
fails to start or the ELF is missing. `selftest-pass` is the exception: it is
one plain test, `qemu-selftest-pass`, that must pass.

### Other CTest tests

Besides the suites, CMake registers [word-access-tbaa](#word-access-tbaa) and
these tests:

| Test                                                                                                                                                                                                              | What it checks                                                                                                                                                                                                                                                                      |
| ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `qemu-interrupt-completion-trace`, `qemu-asm-task-trace`, `qemu-ptimer-trace`, `qemu-serial-trace`, `qemu-interrupt-depth-<n>-trace`, `qemu-fpu-interrupt-trace`                                                  | Runs the suite's program on QEMU with a trace of memory writes. `test/check_interrupt_completion.py` checks the completions that each case writes to the PLIC (the [interrupt controller](../kernel/behavior.md#terms-used-on-these-pages)) against the set it keeps for the suite. |
| `interrupt-completion-trace-self-test`                                                                                                                                                                            | The self-test of that script. It runs no QEMU.                                                                                                                                                                                                                                      |
| `consumer-configure`, `consumer-build`, `qemu-consumer`, `consumer-symbols`                                                                                                                                       | An application outside the kernel builds against it and runs on QEMU. See [Consumer tests](#consumer-tests).                                                                                                                                                                        |
| `pico2w-kernel-configure`, `pico2w-kernel-build`, `no-plic-configure`, `no-plic-build`, `no-plic-unavailable`, `qemu-no-plic`, `xh3irq-model-configure`, `xh3irq-model-build`, `qemu-xh3irq`, `qemu-xh3irq-depth` | Applications build against the kernel for a board without a PLIC. See [Tests of boards without a PLIC](#tests-of-boards-without-a-plic).                                                                                                                                            |
| `qemu-pico2w-regression`, `pico2w-regression-image`, `pico2w-run_regression-self-test`                                                                                                                            | The kernel suites in one image for the Raspberry Pi Pico 2 W. See [Pico 2 W tests](#pico-2-w-tests).                                                                                                                                                                                |
| `qemu-pico2w-tasks`, `qemu-pico2w-tasks-disturbed`, `qemu-pico2w-tasks-register-error`, `qemu-pico2w-tasks-open-error`                                                                                            | The tasks and the log of the program for the Raspberry Pi Pico 2 W, on QEMU. See [Tests of boards without a PLIC](#tests-of-boards-without-a-plic).                                                                                                                                 |
| `pico2w-tasks-configure`, `pico2w-tasks-build`, `pico2w-tasks-image`, `pico2w-xh3irq-image`, `pico2w-xh3irq-depth-image`, `pico2w-ptimer-image`, `pico2w-uf2-self-test`, `pico2w-check_image-self-test`           | The programs for the Raspberry Pi Pico 2 W and the two Python tools that handle their images. See [Pico 2 W tests](#pico-2-w-tests).                                                                                                                                                |
| `minimal-app-symbols`, `minimal-app-symbols-control*`, `module-independence-*`, `cost-suite-links-cyclic-*`, `cost-suite-links-alarm-*`                                                                           | Which kernel modules an ELF links. See [Link-content tests](#link-content-tests).                                                                                                                                                                                                   |
| `host-xh3irq-tests`, `host-ptimer-settings-tests`, `host-pl011-tests`, `xh3irq-and-plic-compile-error`, `xh3irq-max-intno-compile-error`, `ptimer-*-compile-error`, `fpu-d-extension-compile-error`               | The interrupt management on Xh3irq, the physical timers and the UART of the Pico 2 W and the settings that must not compile, on the PC. See [What the PC tests compile](#what-the-pc-tests-compile).                                                                                |
| `host-clock-general-tests`                                                                                                                                                                                        | The clock conversions at a frequency that no board of the repository has, on the PC. See [What the PC tests compile](#what-the-pc-tests-compile).                                                                                                                                   |
| `host-dsname-tests`                                                                                                                                                                                               | The DS object names, on the PC. See [What the PC tests compile](#what-the-pc-tests-compile).                                                                                                                                                                                        |
| `host-mpl-*-tests`, `mpl-allocator-*-compile-error`                                                                                                                                                               | The promises of a variable-size memory pool with each method of `TKM_MPL_ALLOCATOR` on the PC, and values that do not compile. See [What the PC tests compile](#what-the-pc-tests-compile).                                                                                         |
| `host-reqdev-33-tests`                                                                                                                                                                                            | The device I/O with 33 device requests, on the PC. See [What the PC tests compile](#what-the-pc-tests-compile).                                                                                                                                                                     |
| `host-pri-33-tests`                                                                                                                                                                                               | The ready queues and `tk_chg_pri()` with 33 priorities, on the PC. See [What the PC tests compile](#what-the-pc-tests-compile).                                                                                                                                                     |
| `host-fpu-tests`, `host-fpu64-tests`                                                                                                                                                                              | The tasks that use the FPU, with registers of 32 and of 64 bits, on the PC. See [What the PC tests compile](#what-the-pc-tests-compile).                                                                                                                                            |
| `sysconf-limits-test`                                                                                                                                                                                             | The limits that `kernel/sysconf.c` reports. See [sysconf-limits-test](#sysconf-limits-test).                                                                                                                                                                                        |
| `taskballs-configure`, `taskballs-build`, `taskballs-play`, `hoshifuri-configure`, `hoshifuri-build`, `hoshifuri-quit-from-title`                                                                                 | The graphics demo and the example game build and run on QEMU. See [Example application tests](#example-application-tests).                                                                                                                                                          |
| `lwip-configure`, `lwip-build`, `qemu-lwip`                                                                                                                                                                       | The lwIP example builds and runs on QEMU. See [lwIP tests](#lwip-tests).                                                                                                                                                                                                            |
| `public-declarations-direct`, `public-declarations-umbrella-off`, `public-declarations-umbrella-on`                                                                                                               | Two translation units that include the public headers compile and link. See [Public-declaration checks](#public-declaration-checks).                                                                                                                                                |

The trace tests, the self-test, the consumer tests, the
[tests of boards without a PLIC](#tests-of-boards-without-a-plic), the
`taskballs-configure`, `taskballs-build`, `taskballs-play`,
`hoshifuri-configure`, `hoshifuri-build` and `hoshifuri-quit-from-title` tests,
the lwIP tests, the `minimal-app-symbols`, `module-independence-*` and
`cost-suite-links-*` tests and the `-link` checks are registered only when CMake
finds QEMU, like the suites.

#### word-access-tbaa

The `word-access-tbaa` test runs no QEMU. It compiles `kernel/memcpy.c` and
`kernel/memset.c` to LLVM IR and checks that their word loops access memory as a
type that may alias any object (`test/check_word_tbaa.cmake`). CMake registers
it only together with the QEMU tests, so a build without QEMU still has no tests
and `--no-tests=error` still fails.

#### Consumer tests

An application in `test/consumer`, a CMake project of its own, takes the kernel
in with `add_subdirectory()`, with a board and a `tsukumo_config.h` of its own,
and runs on QEMU. See
[Using tsukumo-core as a library](library-structure.md).

- It fails to compile without that board's `tsukumo_board.h`.
- It fails to link without its `linker.ld`.
- It fails at run time unless the kernel uses its configuration.

Its configuration turns on the [DS object
names](../kernel/behavior/debugger-support.md#td_ref_dsname-and-td_set_dsname),
which the kernel of the other QEMU tests does not have. The application reads
the name of a cyclic handler. `consumer-symbols` checks that `td_ref_dsname()`
does not link the kinds of objects that the application does not use.

The four tests depend on one another, so a failed configure shows as one failed
test.

#### Tests of boards without a PLIC

The applications are in `test/pico2w-kernel`, a CMake project of its own, and
are built with the options of the preset.

- `pico2w-kernel-build` links, for the Raspberry Pi Pico 2 W (`boards/pico2w`),
  an application that uses tasks and `td_hok_int`. It also links the two
  translation units of the
  [public-declaration checks](#public-declaration-checks) in their three include
  forms. The two forms with the umbrella header check what the service profile
  says about the interrupt controller: the five calls of `TK_SUPPORT_INTCTRL` and
  the two for its mask level are there. `no-plic-build` does the same for the
  board of `qemu-no-plic`, where all of them are missing.
  `pico2w-kernel-build` also links the suites for the board, and `no-plic-build`
  the regression image (see [Pico 2 W tests](#pico-2-w-tests)).
- An application that refers to every interrupt management call
  (`test/pico2w-kernel/unavailable.c`) has to link for the Pico 2 W:
  `pico2w-kernel-build` links it as `available.elf`. `no-plic-unavailable`
  checks that without an interrupt controller it fails to link for each of the
  calls (`test/check_undefined_symbols.cmake`).
- `qemu-no-plic` runs the first application on QEMU `virt` with the PLIC left
  out of `tsukumo_board.h`, so without an interrupt controller. It checks a task
  switch, a sleep that times out and that `td_hok_int` returns `E_NOSPT`. It
  also sets the external interrupt enable bit (`mie.MEIE`) and jumps to
  `_start`, and fails if the startup code leaves the bit set. QEMU resets the
  bit to 0, so a single boot could not show this.
- `qemu-pico2w-tasks` runs `main.c` of `examples/pico2w-tasks` on the same board,
  with the board functions and the serial port driver in `tasks_board.c`, and
  checks the log that a run on the hardware is judged by, and the repeated input.
- `qemu-pico2w-tasks-register-error` and `qemu-pico2w-tasks-open-error` run it
  with a serial port that cannot be registered or opened, and check the report.
- `qemu-pico2w-tasks-disturbed` runs it on a board that delays the first wake
  and a later one, makes a sleep return `E_OK`, stops the low priority task and
  executes an illegal instruction. The log must count or report each one.

- `qemu-xh3irq` runs the suite for external interrupts on the Pico 2 W
  (`test/pico2w-kernel/xh3irq.c`) on QEMU `virt` with a model of its interrupt
  controller, Xh3irq. `xh3irq-model-build` builds it. The kernel is unchanged:
  its Xh3irq instructions raise an illegal instruction exception on QEMU, and
  the test carries them out on the model (`xh3irq_qemu.c`). The model raises the
  real external interrupt of the hart, so the test covers the trap entry, the
  return from it and the task switch on the way out. The test takes the place of
  the vector table and of each `mret` that ends a trap, also in the two exits of
  a `TA_ASM` handler, so that the model raises the priority in `MEICONTEXT` at a
  trap and lowers it at the return, as the hart does. The model does not have
  the timing of the hardware or the fields `MTIESAVE`, `MSIESAVE` and `CLEARTS`.
- `qemu-xh3irq-depth` runs `test/pico2w-kernel/xh3irq_depth.c` on the same
  model. It nests 1 to 15 handlers and prints a `STACK` line with the use of the
  interrupt stack for each depth (`ctest --verbose` shows them). It fails if 15
  handlers use more than 80 % of the stack, if they start, end or raise the
  priority in the wrong order, or if something writes below the stack. Both
  suites run with the interrupt stack of the Pico 2 W
  (`test/pico2w-kernel/qemu-xh3irq/linker.ld`).
- The two have no `-hostclock` test, because the timers of QEMU can be
  milliseconds late on the host clock and `xh3irq` has limits of 1 ms and 2 ms.
  CMake registers them only if `QEMU_ICOUNT_SHIFT` is from 0 to 6: each access
  to the model costs guest time, and with a larger value it costs more than the
  limits allow in a debug build.

The `pico2w-kernel-*` tests run no program, so they cannot tell whether the
register addresses of the board are right. The model follows the datasheet, so
`qemu-xh3irq` cannot find a misread datasheet.

#### Pico 2 W tests

`pico2w-tasks-configure`, `pico2w-tasks-build` and `pico2w-tasks-image` build
the kernel with two tasks for the Raspberry Pi Pico 2 W
(`examples/pico2w-tasks`) with the options of the preset and the default
`PICO2W_BOOT=sram`. A separate configure, build and image check use
`PICO2W_BOOT=flash`. Flash boot has not been verified on hardware.
`tools/check_image.py` then checks its UF2 file against what the RP2350 boot ROM
needs and against the ELF. See
[Kernel on the Pico 2 W](notes/pico2w-bringup.md).

- The program cannot run on QEMU, so this is no run on the board.
- Each boot mode has its own fixtures to order the three tests.
- They need `uv`, not QEMU, and CMake registers them only where it finds `uv`.

Three suites run on the board and report over UART0:
`test/pico2w-kernel/xh3irq.c` for external interrupts,
`test/pico2w-kernel/xh3irq_depth.c` for the stack use of nested handlers and
`test/suites/ptimer.c` for the physical timers. `pico2w-xh3irq-image`,
`pico2w-xh3irq-depth-image` and `pico2w-ptimer-image` check their UF2 files in
the same way, where CMake finds both `uv` and QEMU. No automatic test runs the
suites on the hardware or uses TIMER0 or TIMER1. `qemu-xh3irq` and
`qemu-xh3irq-depth` [run the first two on a
model](#tests-of-boards-without-a-plic), and `qemu-ptimer` runs the third on the
RTC of QEMU. See
[External interrupt suite](notes/pico2w-bringup.md#external-interrupt-suite) and
[Physical timer suite](notes/pico2w-bringup.md#physical-timer-suite).

`test/pico2w-kernel/regression.c` runs `xh3irq`, `ptimer` and 22 of the QEMU
suites one after another in one image, with a new start of the kernel for each.
`pico2w-regression-image` checks that its UF2 has the form required by the boot
ROM and matches its ELF; it does not run the image or check its suites.
`qemu-pico2w-regression` runs the 22 suites on the board of `qemu-no-plic`, and
`run_regression.py` checks the suite and case order and compares the log's build
ID with the ELF. Expected case names come from the suite source. It has no
`-hostclock` test, because each of its suites except `idle-halt` has one of its
own. CMake registers it only with `uv` and if `QEMU_ICOUNT_SHIFT` is a number of
8 or less, which the suite `idle-halt` needs. A new suite for the image has to
go into three lists: that of `CMakeLists.txt`, which compiles it, that of
`regression.c`, which runs it, and the suite list of `run_regression.py`, which
rejects a log with other suites. See [Regression
image](notes/pico2w-bringup.md#regression-image).

`pico2w-uf2-self-test`, `pico2w-check_image-self-test` and
`pico2w-run_regression-self-test` are the self-tests of the three Python tools.
The `host` preset runs them, and only where CMake finds `uv`.

CI installs `uv`, and fails if any of the tests above that need it is not
registered.

#### Example application tests

The [graphics demo](../../examples/taskballs/README.md) and the
[example game](../../examples/hoshifuri/README.md) are each built like the
consumer, with the options of the preset (`TKERNEL_CHECK_CONST`,
`TKERNEL_CHECK_ISR_STACK`, LTO, warnings as errors). The demo is then played on
QEMU with the ramfb display, and the game with the key `q`. The three tests of
each depend on one another like the consumer tests.
[Example applications](notes/run-qemu.md#example-applications) says what the two
play tests check.

#### lwIP tests

The [lwIP example](../../examples/lwip) is built like the consumer, then runs on
QEMU with user-mode networking. It boots, pings the gateway, checks that a task
that waits for a lwIP mutex lifts the lower task that holds it, and echoes UDP
datagrams.

- The tests exist only when `LWIP_DIR` names a clone of lwIP and CMake finds
  QEMU.
- `qemu-lwip` runs in real time, so it carries the `host-clock` label and runs
  alone.

#### sysconf-limits-test

The program `sysconf-limits-test` compiles `kernel/sysconf.c` again, with a
different limit for every `CFN_MAX_*ID`. Its test code is
`test/host/test_sysconf_limits.c`. Some default limits are equal, so
`host-tests` cannot detect a name that reports the limit of another object. The
limits are compile definitions, so this test needs a separate program. The
`host` preset runs it.

#### Public-declaration checks

The two translation units include the public headers directly, through the
umbrella header, and through it with `TKERNEL_CHECK_CONST`. The `host` preset
runs each check as a program. The RISC-V presets register each check as
`<name>-link`, which only builds the program. These builds run one at a time.
The [tests of boards without a PLIC](#tests-of-boards-without-a-plic) build the
same files for those boards.

For RV32 and for RV64, the file also compares the size of the public structures and
the offsets of their members with fixed values. A change of the layout stops the
build.

The file also compares the constants of the headers in `include/device/` with
fixed values, and includes these headers first, before any other header.

### Link-content tests

These tests run `llvm-nm` on the ELF of a suite to check which kernel modules it
links.

| Tests                                                               | Fail when                                                                         |
| ------------------------------------------------------------------- | --------------------------------------------------------------------------------- |
| `minimal-app-symbols`                                               | The ELF of `minimal-app` defines a symbol of an optional kernel module.           |
| `minimal-app-symbols-control*`                                      | An ELF that links the modules does not define their API and tables.               |
| `module-independence-<suite>`                                       | A suite for one module defines a symbol of another one.                           |
| `cost-suite-links-cyclic-<suite>`, `cost-suite-links-alarm-<suite>` | A cost suite does not define the cyclic handler table or the alarm handler table. |

`minimal-app-symbols`:

- `llvm-nm` reads the ELF of the `minimal-app` suite, an application that calls
  task APIs only, and `test/check_linked_symbols.cmake` checks it.
- The optional kernel modules are event flags, mailboxes, semaphores, message
  buffers, mutexes, fixed-size and variable-size memory pools, task events, task
  exceptions, subsystems, cyclic handlers, alarm handlers, physical timers,
  interrupt management, `WaitUsec` and `WaitNsec`, cache control, `tk_set_pow`,
  system configuration, fast locks, `Kmalloc` and its related calls, device
  management, device I/O, register access and the debugger support calls outside
  `task.c` and `timer.c`. `unused_module_symbols` in `test/CMakeLists.txt` has the
  names.
- The `minimal-app` suite also fails if its task reads `mie` and finds the
  external interrupt enabled.

The controls show that the names in `unused_module_symbols` match how `llvm-nm`
writes them:

- `minimal-app-symbols-control` reads the `event-flag` suite (event flags, and
  mailboxes through the runner).
- One control each reads the `semaphore`, `message-buffer`, `mutex`,
  `fixed-memory-pool`, `variable-memory-pool`, `cyclic`, `alarm`, `ptimer`,
  `task-event`, `task-exception`, `subsystem`, `micro-wait`, `cache`, `power`,
  `sysconf`, `fastlock`, `kmalloc`, `device`, `deviceio`, `regops` and `interrupt`
  suites. With `TKERNEL_SUPPORT_FPU`, one reads the `fpu-switch` suite too.

`module-independence-<suite>`:

- It reads the `semaphore`, `message-buffer`, `mutex`, `fixed-memory-pool` and
  `variable-memory-pool` suites.
- It fails if one of them defines a symbol of another of the five modules or of
  the interrupt management module.

`cost-suite-links-cyclic-<suite>` and `cost-suite-links-alarm-<suite>`:

- They read the ELF of each cost suite that measures the timer handler
  (`mutex-cost`, `mbf-cost`, `timer-cost`, `timer-cost-max`).
- The tables must be linked because the budget has to hold with the scan of
  those tables (see `NEEDS` in `add_test_suite()`).

When a kernel module becomes optional, add its symbols to
`unused_module_symbols` in `test/CMakeLists.txt`.

### Building with TKERNEL_CHECK_CONST off

The CMake option `TKERNEL_CHECK_CONST` is on by default. It declares the packet
arguments of the system calls `const`. The QEMU tests also build and pass with
it off.

The `debug-const-off` preset builds `debug` that way and treats every compiler
warning as an error. This preset requires CMake 3.24 or newer, where
`CMAKE_COMPILE_WARNING_AS_ERROR` was added. Other presets keep the project's
CMake 3.22 minimum.

```shell
cmake --preset debug-const-off
cmake --build --preset debug-const-off
ctest --test-dir build/debug-const-off --output-on-failure --no-tests=error
```

With the option off, a `const` packet passed to a system call loses its
qualifier: the compiler warns, and in `debug-const-off` the build fails. So a
test declares such a packet, and any helper parameter that passes it on, with
the kernel's `CONST` macro instead of `const`.

`test/check_const_off_build.py <build dir>` reads the build's
`compile_commands.json`. It checks that every C source of the repository, except
the public-declaration checks, is compiled without `TKERNEL_CHECK_CONST` and
with `-Werror`. CI runs it on the `debug-const-off` build. The `host` preset
always builds with the option on.

### Building with TKERNEL_CHECK_ISR_STACK off

The CMake option `TKERNEL_CHECK_ISR_STACK` is on by default in every preset but
`debug-isr-stack-check-off`. With the option on, the kernel checks the guard
below the interrupt stack each time a trap exits to a task (see [Interrupt
stack](../kernel/interrupts.md#interrupt-stack)).

The `debug-isr-stack-check-off` preset builds `debug` with the option off:

```shell
cmake --preset debug-isr-stack-check-off
cmake --build --preset debug-isr-stack-check-off
ctest --test-dir build/debug-isr-stack-check-off --output-on-failure --no-tests=error
```

The `panic-isr-stack-timer`, `panic-isr-stack-software`, `panic-isr-stack-asm`
and `panic-isr-stack-nested` suites break the guard and pass only if the check
stops the system. CI checks that this preset omits those suites, their host-clock
variants and the ASM suite's PLIC trace, and that the other RV32 presets
register all of them.

To turn the option off in another configuration, add
`-DTKERNEL_CHECK_ISR_STACK=OFF` when you configure, in a build directory of
its own. The value stays in that directory's `CMakeCache.txt`, and
configuring with a preset again does not reset it.

### Building with TKERNEL_SUPPORT_FPU on

These presets build another preset with the CMake option `TKERNEL_SUPPORT_FPU`
on. Their toolchain file compiles the tests for a CPU with an FPU, and the kernel
without floating-point instructions as before:

| Preset                 | Builds             | Toolchain file                   | Tests        | Kernel     |
| ---------------------- | ------------------ | -------------------------------- | ------------ | ---------- |
| `debug-fpu`            | `debug`            | `cmake/toolchain-fpu.cmake`      | `rv32imafc`  | `rv32imac` |
| `release-lto-fpu`      | `release-lto`      | `cmake/toolchain-fpu.cmake`      | `rv32imafc`  | `rv32imac` |
| `debug-rv64-fpu`       | `debug-rv64`       | `cmake/toolchain-rv64-fpu.cmake` | `rv64imafdc` | `rv64imac` |
| `release-lto-rv64-fpu` | `release-lto-rv64` | `cmake/toolchain-rv64-fpu.cmake` | `rv64imafdc` | `rv64imac` |

[Floating point](../kernel/behavior/floating-point.md) tells how to build an
application with the option.

```shell
cmake --preset debug-fpu
cmake --build --preset debug-fpu
ctest --test-dir build/debug-fpu --output-on-failure --no-tests=error
```

They run the same suites as the other presets and the `fpu-*` suites. They
leave out the tests that configure a project of their own after the consumer
test, such as the Pico 2 W builds and the examples, because these do not use the
FPU.

`QEMU_CPU` is the `-cpu` argument of QEMU. The two RV32 presets set it to
`rv32,d=false`: the default CPU also has double precision (the D extension), and
without it an instruction that the kernel does not support traps. The two RV64
presets use the default CPU, which has the D extension.

### Building for RV64

The `debug-rv64` and `release-lto-rv64` presets build `debug` and `release-lto`
for RV64, with the toolchain file `cmake/toolchain-rv64.cmake`. The board is then
`boards/qemu-virt-rv64` unless `TSUKUMO_BOARD_DIR` names another.
`debug-rv64` also treats every compiler warning as an error. CMake looks for
`qemu-system-riscv64` in these builds.

```shell
cmake --preset debug-rv64
cmake --build --preset debug-rv64
ctest --test-dir build/debug-rv64 --output-on-failure --no-tests=error
```

They run the same suites as the RV32 presets, but leave out most of the tests
that configure a project of their own (see
[Suites on RV64](notes/run-qemu.md#suites-on-rv64)).

### Guest clock and host-clock runs

By default each test runs QEMU on an instruction-count clock:

```sh
qemu-system-riscv32 -machine virt -bios none -nographic -icount shift=5,sleep=off -kernel <suite ELF>
```

- With `-icount`, guest time follows the number of instructions the guest has
  run instead of the host clock. One instruction takes 2^shift ns, so 32 ns at
  shift 5, and a 10 ms kernel tick holds 312500 instructions.
- With `sleep=off`, guest time jumps to the next timer deadline while the idle
  task halts in `wfi` (the RISC-V wait-for-interrupt instruction), instead of
  waiting in real time.

The tests wait on timers, so on the host clock a stalled host stretches the
guest's waits and runs differ. On the instruction-count clock the UART log is
the same on every run, and a suite takes a fraction of a second.

A fixed schedule can hide a race that only the host clock shows. So every suite
that is meant to pass also runs once on the host clock, as
`qemu-<suite>-hostclock`, except:

- the suites that `test/CMakeLists.txt` marks `ICOUNT_ONLY`: the
  instruction-count suites listed below, and `ptimer` (see
  [The ptimer suite](notes/run-qemu.md#the-ptimer-suite));
- `xh3irq` and `xh3irq-depth` (see
  [Tests of boards without a PLIC](#tests-of-boards-without-a-plic)).

The command is:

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

| `QEMU_ICOUNT_SHIFT`            | Main tests run with                                         | Main tests one at a time | `-hostclock` tests | Instruction-count suites                  |
| ------------------------------ | ----------------------------------------------------------- | ------------------------ | ------------------ | ----------------------------------------- |
| A number (default `5`)         | `-icount shift=<number>,sleep=off`                          | No                       | Registered         | Registered only for a number of 8 or less |
| `auto`                         | `-icount shift=auto`, which lets QEMU follow the host clock | Yes                      | Registered         | Not registered                            |
| Empty (`-DQEMU_ICOUNT_SHIFT=`) | The host clock                                              | Yes                      | Not registered     | Not registered                            |

The instruction-count suites are `api-cost`, `idle-halt`, `mailbox-cost`,
`mbf-cost`, `mutex-cost`, `timer-cost`, `timer-cost-max` and, with
`TKERNEL_SUPPORT_FPU`, `fpu-cost`.

- They read `minstret`, the RISC-V counter of retired instructions. QEMU counts
  instructions in `minstret` only under `-icount`; on the host clock the counter
  returns host timer ticks, which are not comparable. These suites therefore
  have no `-hostclock` run.
- They also depend on how many instructions fit in a unit of guest time. With
  `auto` that ratio follows the host, and with a shift above 8 a spinning idle
  task would run too few instructions for `idle-halt` to tell it from a halted
  one.
- When CMake skips one of these suites, it warns at configure time:
  `<suite>: not run, it needs QEMU_ICOUNT_SHIFT to be a number of 8 or less`.

`ptimer` does not count instructions, but it needs the guest clock too. CMake
registers it only for a number from 0 to 6, and does not warn when it skips it.

## Run the tests at every optimization level

The suites should pass at every optimization level, with and without link-time
optimization (LTO), which lets the compiler optimize across source files. Four
presets set the level, and each has an LTO twin. Run the tests in all eight:

| Preset           | Optimization | LTO twin             |
| ---------------- | ------------ | -------------------- |
| `debug`          | `-O0`        | `debug-lto`          |
| `release`        | `-O3`        | `release-lto`        |
| `relwithdebinfo` | `-O2`        | `relwithdebinfo-lto` |
| `minsizerel`     | `-Os`        | `minsizerel-lto`     |

For example, for `relwithdebinfo-lto`:

```shell
cmake --preset relwithdebinfo-lto
cmake --build --preset relwithdebinfo-lto
ctest --test-dir build/relwithdebinfo-lto --output-on-failure --no-tests=error
```

At `-O0`, clang does not optimize functions across files, so `debug-lto` builds
with LTO but optimizes little.

Also run the tests in these two presets:

- `debug-const-off`, which builds `debug` with `TKERNEL_CHECK_CONST` off (see
  [Building with TKERNEL_CHECK_CONST off](#building-with-tkernel_check_const-off)).
- `debug-isr-stack-check-off`, which builds `debug` with
  `TKERNEL_CHECK_ISR_STACK` off (see
  [Building with TKERNEL_CHECK_ISR_STACK off](#building-with-tkernel_check_isr_stack-off)).

And in the two presets for RV64, `debug-rv64` and `release-lto-rv64` (see
[Building for RV64](#building-for-rv64)), and in the four with the FPU,
`debug-fpu`, `release-lto-fpu`, `debug-rv64-fpu` and `release-lto-rv64-fpu` (see
[Building with TKERNEL_SUPPORT_FPU on](#building-with-tkernel_support_fpu-on)).

Every new build directory downloads Unity when it is configured. To reuse a
copy without network access, see
[Configure without network access](#configure-without-network-access).

The [memory and mailbox validation record](notes/optimization-lto-validation.md)
explains why the optimizer is a risk for the kernel's memory copies and mailbox
links (aliasing between pointers of different types). It also records the six
presets it tested (all of the above except `release` and `release-lto`), the
steps to reproduce, the results and the limits.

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

The kernel sources are compiled unchanged, with these stand-ins:

- Two headers that touch the machine, `include/sys/interrupt.h` and
  `include/sys/ioport.h`, are replaced by stand-ins in `test/host/shadow/sys/`,
  which come first on the include path.
- The task switch `__launch_task()` is replaced by a stand-in that fails the
  test.

| Source                                                                                                                                                                                                                                                                                                                                                                                                                                                                | In the PC tests                                                                                                                       |
| --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------- |
| `kernel/context.c`, `task.c`, `task_event.c`, `task_exception.c`, `subsystem.c`, `micro_wait.c`, `cache.c`, `power.c`, `sysconf.c`, `fastlock.c`, `fastmlock.c`, `kmalloc.c`, `device.c`, `deviceio.c`, `regops.c`, `system.c`, `dsname.c`, `timer.c`, `semaphore.c`, `event_flag.c`, `mailbox.c`, `message_buffer.c`, `mutex.c`, `fixed_memory_pool.c`, `variable_memory_pool.c`, `mpl_best_fit.c`, `mpl_class_fit.c`, `cyclic.c`, `alarm.c`, `intctl.c`, `ptimer.c` | Compiled                                                                                                                              |
| `kernel/fpu.c`, `fpu_regops.c`                                                                                                                                                                                                                                                                                                                                                                                                                                        | Compiled for `host-fpu-tests` and `host-fpu64-tests` only                                                                             |
| `kernel/memset.c`                                                                                                                                                                                                                                                                                                                                                                                                                                                     | Compiled through `test/host/memset_under_test.c`, which disables its weak `memset` alias so that it does not clash with the C library |
| `kernel/memcpy.c`                                                                                                                                                                                                                                                                                                                                                                                                                                                     | Not compiled: its weak `memcpy` alias would clash with the C library. The `memcpy` QEMU suite tests it.                               |
| `kernel/start.c` (boot, linker symbols, the first task launch), `kernel/ini_tsk.c`, `kernel/panic.c` and the assembly files                                                                                                                                                                                                                                                                                                                                           | Not compiled. The QEMU tests cover them.                                                                                              |

`host-tests` has the board definition of QEMU `virt` and a model of the PLIC
(`test/host/fakes_plic.c`). `host-xh3irq-tests` compiles the same kernel sources
with the board definition of the Pico 2 W and has the model of Xh3irq that
`qemu-xh3irq` uses too (`test/xh3irq_model.c`). It runs only
`test/host/test_xh3irq.c`, `test/host/test_ptimer.c` and
`test/host/test_clock_frequency.c`, because the rest of the kernel does not
depend on the board. `test_clock_frequency.c` checks the conversions between
counts of the machine timer and time. It runs at 10 MHz in `host-tests`, at
1 MHz in `host-xh3irq-tests`, and in `host-clock-general-tests` at 3.2768 MHz, a
frequency at which a count is not a whole number of ns. `test_ptimer.c` runs in
both, on a model of the RTC (`test/host/fakes_goldfish_rtc.c`) and one of
`TIMER1` (`test/host/fakes_rp2350_timer.c`). `host-ptimer-settings-tests` runs
the kernel with two physical timers at the highest interrupt level.
`host-dsname-tests` runs `test/host/test_dsname.c` on the kernel with DS object
names (`TKM_USE_DSNAME` set to 1), which `host-tests` has without them.
Each `host-mpl-*-tests` runs `test/host/test_mpl_methods.c` on the kernel with
one method of `TKM_MPL_ALLOCATOR`. The file holds what a variable-size memory
pool promises with every method, so it says nothing about where a block lies in
the pool. `mpl-allocator-unknown-compile-error` checks that a value that names no
method does not compile, and `mpl-allocator-kmalloc-size-compile-error` the same
for a `TKM_KMALLOC_SIZE` that is too small for a method with lists.
`host-reqdev-33-tests` runs `test/host/test_deviceio.c` on a kernel with 33
device requests (`CFN_MAX_REQDEV`), and `host-pri-33-tests` runs
`test/host/test_ready_queue.c` and `test/host/test_task_priority.c` with 33
priorities (`CFN_MAX_PRI`), where `host-tests` has the defaults of 16.
`host-fpu-tests` runs `test/host/test_fpu.c` on the kernel with
`TKERNEL_SUPPORT_FPU`, and a variable stands for the registers of the FPU.
`host-fpu64-tests` does the same with registers of 64 bits. The two
`xh3irq-*-compile-error` tests check that a board with both controllers and a
`CFN_MAX_INTNO` above the number of IRQs do not compile, by the error message.
`host-pl011-tests` does not run the kernel. It compiles the part of the [example
serial port driver](../../examples/serial/README.md) for the UART of the Pico 2 W
and checks what it writes to the registers, which are variables.
`fpu-d-extension-compile-error` checks that an application with the D extension
does not compile against a kernel that saves 32 bits of each floating-point
register. The `ptimer-*-compile-error` tests
check the limits of the [physical timer
settings](../kernel/behavior/physical-timers.md#settings) in the same way.

### What the PC tests cannot check

The PC tests run the kernel on a fake machine: a model of the interrupt flag,
a few device registers and a log of every access to them.
[`test/host/fakes.h`](../../test/host/fakes.h) describes the fake machine in
full.

The fake machine cannot switch stacks. When a call would block, the test stops
the call at that point and checks the kernel's queues and task states. The tests
therefore check what happens when a task blocks and when it is woken. They
cannot check the values that a woken task returns, or run a task that ends
itself to its end. The QEMU tests check these two things.

The PC has 64-bit pointers, and the kernel keeps 32-bit addresses in plain
integers, for example in a new task's initial frame. The PC tests do not check
these addresses either. A 32-bit build (`-m32`) was not possible on the machine
where these tests were written, because its clang ships the sanitizer runtimes
for x86_64 only.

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
