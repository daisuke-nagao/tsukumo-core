# Running the kernel on the Raspberry Pi Pico 2 W

Follow this page to run [examples/pico2w-tasks](../../../examples/pico2w-tasks)
on a Raspberry Pi Pico 2 W and read its output on a serial terminal. A Pico 2 WH
works the same way: it has the same circuit and a pin header.

The program runs the kernel with two tasks on hart 0 (a RISC-V hardware thread)
of the RP2350, a Hazard3 core. By default it starts from SRAM and prints one line a second
over UART0. The lines show whether the 10 ms tick, the task switch and the
return to an interrupted task work on the board.

The RP2350 datasheet (RP-008373-DS-4) agrees with the IMAGE_DEF words and the
register values for the crystal oscillator (XOSC), clocks, resets, pads, the
tick generator (TICKS) and UART0 that the program uses, also in the
[serial port driver](../../../examples/serial/README.md), and with the interrupt
number of UART0. The 500 ms restart delay comes from the boot ROM source only.

## What you need

- A Pico 2 W or Pico 2 WH and a USB cable for it.
- A way to read UART0 at 3.3 V, such as the Raspberry Pi Debug Probe
  ([documentation](https://www.raspberrypi.com/documentation/microcontrollers/debug-probe.html)).
  Windows shows the probe's USB serial port as a COM port.
- Clang, LLD, `llvm-objcopy`, CMake, Ninja and `uv`.

## Build

Run these commands at the root of the repository. They are the same in a POSIX
shell and in PowerShell:

```sh
cmake -S examples/pico2w-tasks -B build/pico2w-tasks -G Ninja "-DCMAKE_TOOLCHAIN_FILE=$PWD/cmake/toolchain.cmake" -DCMAKE_BUILD_TYPE=MinSizeRel
cmake --build build/pico2w-tasks
```

The path of the toolchain file must be absolute. CMake reads it only when it
first configures a build directory. If the first run did not find it, CMake keeps
the compiler that it chose then, such as MSVC, and later runs fail. To start
again, delete the directory `build/pico2w-tasks` and run both commands. With CMake
3.24 or later, you can add `--fresh` to the first command instead of deleting the
directory.

The build directory then holds `pico2w-tasks.elf`, `pico2w-tasks.bin` and
`pico2w-tasks.uf2`. The build runs
[tools/uf2.py](../../../examples/pico2w-tasks/tools/uf2.py) through `uv`, without
the network, to make the UF2 file.

### Flash build

The commands above use `PICO2W_BOOT=sram`. To build an experimental image
that runs from Flash (XIP), use a separate directory. Both builds use the
same file names.

```sh
cmake -S examples/pico2w-tasks -B build/pico2w-flash -G Ninja "-DCMAKE_TOOLCHAIN_FILE=$PWD/cmake/toolchain.cmake" -DCMAKE_BUILD_TYPE=MinSizeRel -DPICO2W_BOOT=flash
cmake --build build/pico2w-flash
```

The Flash image starts at `0x10000000`. Its entry point, `_flash_start`,
copies initialized data to SRAM before jumping to `_start`. The tasks check
the initial values and can report a failure through `bad`.

**Flash boot has not been verified on hardware.** The BOOTSEL steps and
hardware results below apply to the SRAM build. Use the SRAM UF2 for those
steps. Copying the Flash UF2 to the board can overwrite existing firmware.

### Tests

If CMake finds `uv`, the repository's tests `pico2w-tasks-configure`,
`pico2w-tasks-build` and `pico2w-tasks-image` build the program for each RISC-V
preset with the options of the preset. A second set builds and checks the
Flash image. The tests `qemu-pico2w-tasks` and
`qemu-pico2w-tasks-disturbed` run its tasks on QEMU with other board functions
and another serial port driver, and check the log, the repeated input and the
count of `bad` wakes. `qemu-pico2w-tasks-register-error` and
`qemu-pico2w-tasks-open-error` check the reports of a serial port that cannot be
used.

[tools/check_image.py](../../../examples/pico2w-tasks/tools/check_image.py)
checks the family ID, the target range for the selected boot mode, the initial
stack pointer in SRAM, the IMAGE_DEF block at the start and the entry point. It also compares
the file with the loadable segments of the ELF. It cannot tell whether the board
starts the program. CI installs `uv` and runs all these tests for each RISC-V
preset.

### What the emulator checks

In a local trial, [Bramble](https://github.com/Night-Traders-Dev/Bramble)
read the Flash UF2, selected the RP2350 RISC-V core and parsed the entry
point from IMAGE_DEF. Three runs and a final repeat produced identical UART0
logs with 999 consecutive reports and `bad=0` in each run. In these runs the
program wrote each byte to UART0 by itself. With the serial port driver, one run
printed 69 consecutive reports with `bad=0`. Bramble sends each byte at once, so
the FIFO never fills and the transmit interrupt does not come. Input did not
reach the program.

The [regression image](#run-it-on-an-emulator) also passes on Bramble.

The trials below also used the program without the driver. Skipping the startup
copy gave `bad=1` on the first report. Disabling UART0 in its control register
left the log empty. The driver sets that register again when the port is opened,
so this does not hold for the program of today. Both runs returned exit code
zero, so check the [UART output](#expected-output) even on a clean exit.

The same log checks passed with GP0 isolated, with the RISC-V tick generator
left off and with UART0 put back in reset, each tested separately. Use
hardware to verify these settings and the boot ROM's handling of the image.

## Connect

The Debug Probe's UART cable has three wires. The probe's documentation page
gives this wiring for a Pico. Check it against that page when you connect.

| Pico pin | Signal   | Debug Probe wire                   |
| -------- | -------- | ---------------------------------- |
| 1 (GP0)  | UART0 TX | yellow (RX, input to the probe)    |
| 2 (GP1)  | UART0 RX | orange (TX, output from the probe) |
| 3        | GND      | black                              |

Each side's TX goes to the other side's RX. Set the serial port to 115200 baud,
8 data bits, no parity, 1 stop bit.

GP0 and GP1 are free on the Pico 2 W: its wireless chip uses GPIO23, GPIO24,
GPIO25 and GPIO29 (datasheet RP-008304-DS).

If your probe connector follows the Raspberry Pi 3-pin debug connector
specification (RP-003139-SP), the UART pins of the JST SH connector are 1 RX,
2 GND and 3 TX, seen from the target.

## Write the program to the board

1. Open the serial port in your terminal. The program prints its first line
   only once, so a terminal that you open later misses it.
2. Hold the BOOTSEL button of the board and connect the board to the PC with USB.
   The board appears as a drive named `RP2350` (on the RP2040 the name is
   `RPI-RP2`).
3. Copy `pico2w-tasks.uf2` to the drive.

The drive disappears as the boot ROM restarts the board and runs the program.
The program is in SRAM, so it is lost when the power goes off. Repeat from
step 2 for each run.

## Expected output

```text
tsukumo pico2w tasks
task=hi seq=1 t=1000 wakes=20 work=+81234 bad=0
task=hi seq=2 t=2000 wakes=40 work=+81240 bad=0
```

The numbers after `work=` are examples.

| Field   | Meaning                                                                                                            |
| ------- | ------------------------------------------------------------------------------------------------------------------ |
| `seq`   | Number of the line. It goes up by 1.                                                                               |
| `t`     | Operating time in ms (`tk_get_otm`) at the last wake. It goes up by 1000, in step with a clock.                    |
| `wakes` | How often the high priority task has woken. It sleeps for 50 ms each time, so the number goes up by 20.            |
| `work`  | What the low priority task has counted since the line before. It is above 0: that task goes on after an interrupt. |
| `bad`   | Cumulative failures of the startup data check and wake checks. It stays 0.                                         |

The reporting task first checks that initialized variables in `.data` and
`.sdata` have their expected values and are writable. A failure adds one to
`bad` before the first sleep.

A wake is `bad` if `tk_slp_tsk` did not return `E_TMOUT`, if the wake did not
come 50 ms after the one before, or if the low priority task has not counted
since the wake before. The first wake must come 50 ms after the task starts. The
count is never reset, because a fault can show only once, at the first sleep.

The lines go out through the serial port driver of
[examples/serial](../../../examples/serial/README.md). What you type comes back
after the next line, as `rx=` and the text, at most 32 bytes at a time. Neither
sending through the driver nor receiving has been verified on hardware.

If the system stops, the program prints one of these lines and nothing more.
What the driver has not sent by then is lost, so the line before can be cut off.
Hazard3 hardwires `mtval` to 0, so for an exception of the CPU it says nothing:

| Line                                       | Cause                                                                                                      |
| ------------------------------------------ | ---------------------------------------------------------------------------------------------------------- |
| `trap mcause=0x... mepc=0x... mtval=0x...` | A [fatal trap](../../kernel/behavior.md#when-the-kernel-stops-the-system).                                 |
| `startup failed stage=... error=0x...`     | The kernel could not create or start its own tasks. `stage` is a `tkmc_startup_stage` in `kernel/panic.h`. |
| `call from an invalid context api=...`     | A call that ends a task or a handler came from the wrong context. `api` is a `tkmc_context_api` there.     |
| `task not started error=0x...`             | `usermain` could not create or start a task.                                                               |
| `serial port not registered error=0x...`   | The [serial port driver](../../../examples/serial/README.md) could not be registered.                      |
| `serial port not opened error=0x...`       | `tk_opn_dev` could not open it.                                                                            |

## Hardware results

A run passes if:

- the first line appears within five seconds of the copy;
- for at least 60 seconds each line follows the one before as the table above
  says, with `bad=0`;
- the difference between `t` and the clock of the PC over 60 seconds is within
  one second.

One run is enough after a change. To save its log with the time of each line for
70 seconds, start this command before you copy the file:

```sh
uv run --no-project --with pyserial==3.5 test/pico2w-kernel/run_regression.py COM5 --record 70
```

`uv` downloads `pyserial` at the first use. The command ends with status 1 if the
first line does not come within 120 seconds. It does not judge the log.

The program met these conditions in four runs at 115200 baud, built as this page
says (MinSizeRel, Clang 20.1.7), with two exceptions. In run 1 `t` was not
compared with the clock of the PC, because its log has no receive times. In run 4
the time from the copy to the first line was not noted. Runs 1 to 3 were on a
Pico 2 WH with a Debug Probe, with the power off in between, and their first line
appeared at once.

| Run | Lines | `bad` | `work`               | `t` against the clock of the PC, over 60 seconds |
| --- | ----- | ----- | -------------------- | ------------------------------------------------ |
| 1   | 61    | 0     | 1,989,144..1,992,775 | not recorded                                     |
| 2   | 67    | 0     | 1,989,144..1,992,775 | within 18 ms                                     |
| 3   | 71    | 0     | 1,989,144..1,992,775 | within 15 ms                                     |
| 4   | 107   | 0     | 1,491,624..1,494,584 | within 3 ms                                      |

The times are those at which the terminal received the lines, so they include
the delays of the PC.

In run 4 the loop of the work task took about 8 cycles instead of 6. Its
instructions are the same as in the other runs, but the code and its counter are
at other addresses. Whether that is the cause was not examined.

The program of runs 1 to 3 did not yet check initialized data or the time of the
first wake. Their logs show that time all the same: each has `t=1000` in its first
line, and the 19 wakes after the first came 50 ms apart, so the first came at 50
ms. The program of run 4 checks both.

In all four runs the program wrote each byte to UART0 by itself, without the
serial port driver and its interrupt. The program with the driver has not run on
the board.

### Without the wait for mip

The kernel waits until `mip` shows a software interrupt that it has raised (see
[What the kernel port relies on](#what-the-kernel-port-relies-on)). A build
without the wait ran once, for 60 lines, also with `bad=0`. The hardware
therefore did not show the fault that the wait prevents, and the only ground for
the wait is the source of Hazard3. That program had no serial port
driver and made few kinds of call, so the run does not show that the wait is not
needed. With the wait, the low priority task counted about 60 less in each
second, or 0.003 %.

### Clock

The readable output at 115200 baud is consistent with the 12 MHz crystal
frequency used to calculate the UART divisor, and `t` agreed with the clock of
the PC in runs 2 and 3. The frequency was not measured directly. The RP2350
silicon revision was not recorded.

## External interrupt suite

`test/pico2w-kernel/xh3irq.c` checks external interrupts through Xh3irq, the
interrupt controller of Hazard3 (see
[Interrupts on Xh3irq](../../kernel/interrupts.md#interrupts-on-xh3irq)). An
earlier image of it, from before handlers could nest, has passed on the board
(see [Result on the board](#result-on-the-board)). On QEMU
`virt` it runs with a model of Xh3irq as the test `qemu-xh3irq` (see
[Tests of boards without a PLIC](../testing.md#tests-of-boards-without-a-plic)).
That run shows how the kernel enters and leaves a handler, but not that the
hardware behaves like the model, and it does not use TIMER0.

The suite uses alarm 0 of TIMER0 (IRQ 0) and the spare IRQs 49 to 51, and needs
no wiring besides UART0. Each RISC-V preset builds it in the test
`pico2w-kernel-build`. To build it from the preset `minsizerel`, run the tests
whose names start with `pico2w-`:

```sh
cmake --preset minsizerel
cmake --build --preset minsizerel
ctest --test-dir build/minsizerel -R "^pico2w-" --output-on-failure
```

These tests need QEMU, and `uv` for the UF2 file. The file is
`build/minsizerel/test/pico2w-kernel/xh3irq.uf2`. Write it to the board
[as above](#write-the-program-to-the-board).

A run that passes prints these lines, with a `RUN` line and a `PASS` line for
each of the 29 cases:

```text
RUN irq_0_runs_its_handler_once_with_number_0
xh3irq:<line>:irq_0_runs_its_handler_once_with_number_0:PASS
...
-----------------------
29 Tests 0 Failures 0 Ignored
OK
```

A run without the line `29 Tests 0 Failures 0 Ignored` has failed. An interrupt
that comes again and again stops every task, and the output then ends in the
middle. After a fatal error the last line contains `:FAIL:` and the cause.

Do not judge this suite by Bramble. In the version that was tried, its
Xh3irq differs from the datasheet: `MEINEXT` returns the IRQ number without the
shift, bits of `MEIEA` cannot be cleared, and the request of TIMER0 stays up
after its cause is cleared. The first case therefore never ends there. A Flash
build of the two-task program with the interrupt management linked in, which
sets `MEIE`, did run on Bramble: 999 reports with `bad=0`. So did one that also
calls `EnableInt`, `CheckInt`, `ClearInt`, `EndOfInt` and `DisableInt` after each
wake, without an external interrupt: 83 reports with `bad=0`. Neither had the
serial port driver.

### Result on the board

An image from before handlers could nest ran once on the board, built as this
section says (MinSizeRel, Clang 20.1.7). The cases that check nesting, the order
of the levels, the priority of the hart in a handler, the mask level and
`TA_ASM` handlers have not run there. All 16 cases that the suite had then
passed: `16 Tests 0 Failures 0 Ignored`. Among other things the run showed that:

- in each of 1000 rounds IRQ 0 called its handler exactly once and woke the task
  that clears the cause;
- a source without a handler, or whose handler was removed, is switched off and
  does not stop the tasks or IRQ 51;
- a source of the lowest level is still served after a handler that called `EI()`
  (the kernel of that image kept sources of a higher level out of a handler);
- `CheckInt` shows the request of TIMER0 in its handler until the cause is
  cleared, and a request of `MEIFA` only until the handler starts, and takes
  neither away;
- `ClearInt` takes back a request of `MEIFA` and leaves that of TIMER0 and those
  of other sources, both in a task and in a handler;
- `EndOfInt` in the handler of IRQ 0 changes nothing, also when it is called
  twice, with the number of IRQ 51 or with a bad number: no request is served
  twice and none is lost.

Only this build ran. The other presets, the other peripheral IRQs and the time
from a request to its handler were not checked. The run showed that `EnableInt`
sets the priority of a source, but not that a source of a higher level is served
before one of a lower level when both wait.

### Stack use of nested handlers

`test/pico2w-kernel/xh3irq_depth.c` nests 1 to 15 handlers and prints how many
bytes of the interrupt stack they use. It is built like the suite above, and the
file is `build/minsizerel/test/pico2w-kernel/xh3irq-depth.uf2`. It has not run
on the board. On QEMU it runs with the model as the test `qemu-xh3irq-depth`.

A run that passes prints, for each of 5 cases, a `RUN` line, 15 lines like the
one below and a `PASS` line, and ends with `5 Tests 0 Failures 0 Ignored`:

```text
STACK kind=c depth=15 used=2508 size=5120
```

A run without that last line has failed. The `used` values are to be compared
with the `minsizerel` rows of [Stack use on the Pico 2
W](../../kernel/interrupts.md#stack-use-on-the-pico-2-w). A count on the board
can be a little larger, where an interrupt starts a few instructions later than
on QEMU, in a function that the handler calls.

## Physical timer suite

`test/suites/ptimer.c` checks the
[physical timers](../../kernel/behavior/physical-timers.md) on the four alarms of
TIMER1 (IRQs 4 to 7). It has passed on the board (see
[Result of the physical timers](#result-of-the-physical-timers)). On QEMU the
same source runs on the RTC as `qemu-ptimer`, which shows nothing about TIMER1.
The PC unit tests run the kernel on a model of TIMER1 that follows the datasheet.

The suite needs no wiring besides UART0. It is built like the suite above, and
the file is `build/minsizerel/test/pico2w-kernel/ptimer.uf2`. A run that passes
prints a `RUN` line and a `PASS` line for each of the 13 cases and ends with
`13 Tests 0 Failures 0 Ignored`. A run without that line has failed.

`test/pico2w-kernel/ptimer_rp2350.c` releases TIMER1 from reset and starts its
tick of 1 MHz. An application that uses physical timers must do the same.

### Result of the physical timers

The suite ran once on the board, built as this section says (MinSizeRel,
Clang 20.1.7). All 13 cases passed: `13 Tests 0 Failures 0 Ignored`. Among other
things the run showed that:

- each of the four timers calls its handler once in one-shot mode, and keeps its
  phase over 25 periods of 2 ms in cyclic mode;
- in 1000 periods of 2 ms timer 1 lost no call and added none, and no call was
  more than 0.5 ms late against `mtime`, so no lateness added up;
- the four timers keep their phases when they run together with different periods;
- after a stop the handler is not called, also when the period ended while
  interrupts were disabled;
- a handler that was held back for more than one period is called once, and then
  in the original phase;
- with a timer of 1 ms running, the clock of the kernel goes on by the same time
  during a wait of 100 ms, and the wait takes the same time within 0.5 ms.

Only this build ran. These points were not checked:

- the other presets and the Flash build;
- the frequency of TIMER1: it and `mtime` are made from the same crystal, so
  comparing them cannot show an error of the crystal;
- the longest period, about 71 minutes;
- the time from the end of a period to the handler, beyond the limit of 0.5 ms.

## Regression image

`regression.uf2` runs 24 kernel suites one after another
(`test/pico2w-kernel/regression.c`). Use it to find what a change of the kernel
has broken on the board: the QEMU tests run on another CPU and another clock.
After each suite the image jumps to `_start`, so that the next one gets a new
kernel. The script `run_regression.py` checks the suites and their cases, and
compares the image build ID with the supplied ELF.

The earlier 231-case SRAM image passed on the board (see [Results](#results)).
On QEMU and on Bramble the image has passed without the two suites that need the
RP2350.

### Build the image

Build it like the [external interrupt suite](#external-interrupt-suite). The file
is `build/minsizerel/test/pico2w-kernel/regression.uf2`.

### Run it on the board

1. Start the script with the serial port of the probe. It needs the package
   `pyserial`, which `uv` downloads at the first use:

   ```sh
   uv run --no-project --with pyserial==3.5 test/pico2w-kernel/run_regression.py --elf build/minsizerel/test/pico2w-kernel/regression.elf COM5
   ```

2. Within 120 seconds, write `regression.uf2` to the board
   [as above](#write-the-program-to-the-board).
3. Wait for the last line of the script. The suites take about 28 seconds.

The script saves the log with the time of each line in
`regression-<date>-<time>.log` in the current directory, or in the file that
`--log` names. It ends with status 0 if the run has passed.

The log of a run that passes has this form:

```text
BEGIN suites=24 build=0123456789ABCDEF0123456789ABCDEF01234567
SUITE system-time ms=4
RUN system_time_calls_read_small_values_before_any_set
system-time:<line>:system_time_calls_read_small_values_before_any_set:PASS
...
-----------------------
9 Tests 0 Failures 0 Ignored
OK
SUITE task-timer ms=1789
...
END suites=24 failures=0 ms=<time>
```

`ms` is the value of `mtime`, which goes on from suite to suite. The script then
prints `REGRESSION PASSED` with the number of suites and cases.

### If the run fails

The script prints an `error:` line for each reason, and `REGRESSION FAILED`:

| Reason                            | What to look at                                                                                                                                           |
| --------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `...:FAIL: ...`                   | The case and its message. The other suites have run all the same.                                                                                         |
| `no END line; the last case was`  | The system stopped in this case or right after it, or no `BEGIN` came within 120 seconds. If the case is `None`, see [Troubleshooting](#troubleshooting). |
| `is unknown: ':FAIL: ...'`        | A trap or another fatal error ended the suite. Read the cause as in [Expected output](#expected-output).                                                  |
| `is unknown` with other text      | A character was lost or changed on the serial line, or something printed that should not.                                                                 |
| `BEGIN after ...`                 | The board started again during the run.                                                                                                                   |
| `the suites are not the expected` | The suite list in the image differs from the list in the script.                                                                                          |
| `cases differ`                    | The named suite has missing or extra cases. Compare its `RUN` lines with the case table in the suite source.                                              |
| `cases are out of order`          | The error gives the first actual and expected case names for the suite.                                                                                   |
| `build ID mismatch`               | The log came from a different image than the ELF named with `--elf`.                                                                                      |
| `no build ID`                     | The image predates build ID output. Write the image that matches the ELF named with `--elf`.                                                              |
| `the run took ... on the board`   | `mtime` and the clock of the PC differ by more than 1 % between the first `SUITE` line and `END`.                                                         |

To look into `xh3irq` or `ptimer` alone, use its own UF2 file.

### Suites in the image

The image holds the suites that a difference in the CPU or in the clock can
break:

- time: `system-time`, `task-timer`, `timer-switch`, `cyclic`, `alarm`, `usec`,
  `micro-wait`, `idle-halt`;
- waits and task switches: `semaphore`, `semaphore-wait-release`, `mutex`,
  `event-flag`, `fastlock`, `task-priority`, `task-event`, `task-suspend`,
  `task-exception`, `wait-context`;
- instructions and memory access: `regops`, `interrupt-state`, `memcpy`, `cache`;
- devices of the RP2350, only in the image for the board: `xh3irq`, `ptimer`.
  They come last, because the state that they leave in TIMER0 and TIMER1 must not
  meet another suite.

These suites are left out:

- those that use the PLIC, the UART or another device of QEMU `virt`;
- those that count instructions against a budget measured on QEMU;
- those whose result does not depend on the CPU or the clock;
- those with a `usermain()` of their own, and those that wrap a kernel function
  that another suite wraps too, except `xh3irq` and `ptimer`, whose `usermain()`
  only prepares the board.

### Run it on an emulator

`run_regression.py --elf <regression.elf> --run <command>` judges the output of
a command by the same rules, with 22 suites. It does not compare the clocks, and
it stops the command after 25 seconds (`--limit <seconds>` changes this). The test
`qemu-pico2w-regression` runs the image on QEMU this way (see
[Pico 2 W tests](../testing.md#pico-2-w-tests)).

Bramble loads only the Flash image, whose `regression.uf2` leaves out `xh3irq`
and `ptimer`. Build it in a directory of its own:

```sh
cmake -S test/pico2w-kernel -B build/pico2w-regression-flash -G Ninja "-DCMAKE_TOOLCHAIN_FILE=$PWD/cmake/toolchain.cmake" -DCMAKE_BUILD_TYPE=MinSizeRel -DPICO2W_BOOT=flash
cmake --build build/pico2w-regression-flash
```

CMake downloads Unity for this build, unless
`-DFETCHCONTENT_SOURCE_DIR_UNITY=<directory>` names a copy, such as
`build/minsizerel/_deps/unity-src`. Then run it where Bramble is installed:

```sh
uv run --no-project test/pico2w-kernel/run_regression.py --elf build/pico2w-regression-flash/regression.elf --run bramble build/pico2w-regression-flash/regression.uf2 -clock 12
```

`-clock 12` gives the CPU the 12 MHz that the board has. Without it the CPU has 1
MHz, and the image passes too. Do not add `-stdin`: Bramble
0.49.10 then prints nothing from UART0. Bramble ends by itself, with status 0,
when it has run 10^9 instructions. The image has printed `END` before that.

### Size and memory

For the SRAM image, MinSizeRel, Clang 20.1.7, from the link map
`build/minsizerel/test/pico2w-kernel/regression.map`:

| Part                                                  | Address range           | Bytes   |
| ----------------------------------------------------- | ----------------------- | ------- |
| Code, constants and initialized data                  | 0x20000000 - 0x20026c30 | 158,768 |
| Zero-initialized data, mostly the stacks of the tests | 0x20026c30 - 0x20049e00 | 143,824 |
| Boot stack                                            | 0x20049e00 - 0x2004a200 | 1,024   |
| Interrupt stack and its guard                         | 0x2004a200 - 0x2004b610 | 5,136   |

All of it is in the 520 KiB of SRAM, which end at 0x20082000. The image uses
308,752 bytes, 58 % of them. The UF2 file has 317,952 bytes.

### Results

CI, for each RISC-V preset:

| Test                      | What it shows                                                          |
| ------------------------- | ---------------------------------------------------------------------- |
| `qemu-pico2w-regression`  | The 22 suites pass on QEMU `virt` without its PLIC.                    |
| `pico2w-regression-image` | Checks the UF2 boot ROM format and ELF match; no run or suite check.   |

Emulators, on one PC, with MinSizeRel and Clang 20.1.7:

| Emulator                                      | Suites | Cases | Failures | Time of `mtime` |
| --------------------------------------------- | ------ | ----- | -------- | --------------- |
| QEMU 11.1.0, `-icount shift=5`                | 22     | 206   | 0        | 23 s            |
| Bramble 0.49.10, `-clock 12`, Flash image     | 22     | 206   | 0        | 23 s            |
| Bramble 0.49.10 without `-clock`, Flash image | 22     | 206   | 0        | 30 s            |

On Bramble the count of `board_init()` calls was 1 for all the suites. Three
wrong images failed there: one without the suite `mutex`, one with a case that
always fails, and one whose `micro-wait` suite assumed the 10 MHz of the timer of
QEMU. The last one passes on QEMU.

Bramble does not show whether the instruction counter needs to be started: the
suite `idle-halt` also passes there without the write to `mcountinhibit`.

Hardware: an SRAM image built with MinSizeRel and Clang 20.1.7 ran once on the
board. All 24 suites with 231 cases passed. The run took 27.6 seconds by `mtime`,
0.01 % less than by the clock of the PC. It was the first time that `xh3irq` and
`ptimer` ran after other suites. This record predates the four `xh3irq` cases for
`CheckInt`, `ClearInt` and `EndOfInt`; they passed on the board only in the image
of that suite alone. The current 248-case image and the build ID check have not
been verified on the board.

The tools that made and ran the image had these versions: Clang and LLD 20.1.7,
CMake 3.31.6, Ninja 1.12.1, uv 0.12.5, `pyserial` 3.5.

## Troubleshooting

| What you see                                    | Possible cause                                                                                                                              |
| ----------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------- |
| The `RP2350` drive appears again after the copy | The boot ROM found no IMAGE_DEF block that it accepts.                                                                                      |
| Nothing is printed                              | A problem with the clocks, pad isolation, pin function or wiring. The reports of a fatal error need the same clocks and UART.               |
| Only the first line is printed                  | `mtime` does not count, or the timer interrupt or the software interrupt does not arrive or is not cleared.                                 |
| The text is garbled                             | The crystal is not 12 MHz, or the clock setup is wrong.                                                                                     |
| `trap mcause=...`                               | Read `mcause` and `mepc` from the line, then look up `mepc` in the disassembly.                                                             |

## Read the core state over SWD

If the table does not explain the problem, use an SWD probe to stop the core and
read its registers. The Debug Probe works as one. Its SWD wires go to the
board's three-pin debug header: orange to SWCLK, black to GND and yellow to
SWDIO, as the probe's documentation states.

1. Install OpenOCD with RP2350 RISC-V support. The repository does not provide
   it, and downloading it needs network access, so ask the owner of the machine
   first.
2. Start OpenOCD with the probe's CMSIS-DAP interface and OpenOCD's RP2350 RISC-V
   target configuration. Then connect with GDB or the telnet port.
3. Halt the core and read `pc`, `mcause` and `mepc`.
4. List the symbols of the ELF that belongs to the UF2 file on the board, in the
   order of their addresses. `pc` is in the last function that starts at or below
   it:

   ```sh
   llvm-nm -n build/pico2w-tasks/pico2w-tasks.elf
   ```

   For the [Flash build](#flash-build), use the ELF in `build/pico2w-flash`.

What `pc` means depends on the build:

| `pc`                                | SRAM build                                                 | Flash build                         |
| ----------------------------------- | ---------------------------------------------------------- | ----------------------------------- |
| Below 0x10000000 (boot ROM)         | The image is not running.                                  | The image is not running.           |
| From 0x10000000 (Flash)             | The image is not running, but other code in the Flash is.  | Normal, if it matches the ELF.      |
| From 0x20000000 (SRAM)              | Normal, if it matches the ELF.                             | The image is not running correctly. |
| In `stop`                           | A fatal error was reported.                                | A fatal error was reported.         |

The program does not need SWD, and the repository has no tested OpenOCD setup.

## Not done yet

The two-task program uses one external interrupt, that of UART0. It does not use
core 1, the PLL, the wireless chip or the on-board LED. The processor runs at
the 12 MHz of the crystal. CI builds and checks the UF2 files but does not
publish them.

## What the kernel port relies on

The addresses and values in `boards/pico2w/tsukumo_board.h`, the values for the
tick generator in `examples/pico2w-tasks/board.c` and the facts about
Hazard3 below come from the RP2350 datasheet and from the pico-sdk and Hazard3
sources. No automatic test checks them, because QEMU
has no RP2350: the runs under [Hardware results](#hardware-results) do, except
for the last fact below. That one is about Xh3irq and comes from the datasheet.
`qemu-xh3irq` cannot confirm it: its model assumes the same windows and the
same change of the priority. The [run on the board](#result-on-the-board)
agrees with the windows for IRQs 0, 50 and 51, and with a priority that is back
after `mret`. It does not show that the hart raises the priority. The tests do
check that the vector table is on a 64-byte boundary.

- Hazard3 makes the address of a trap entry by ORing the vector offset into the
  base in `mtvec`. The kernel therefore puts its vector table on a 64-byte
  boundary.
- Hazard3 passes the software interrupt through a register before `mip` shows
  it, so the interrupt can come later than the write that raises it. The kernel
  reads `mip` until the interrupt is there each time it asks for a task switch.
- An array CSR of Xh3irq takes the number of a window of 16 bits in the low bits
  of the operand and the bits for it in the high 16 bits. The hart raises its
  priority when it takes an external interrupt and puts it back at `mret`, unless
  another trap came in between. A read of `MEINEXT` with `UPDATE` sets the
  priority for the source that it returns, and a write of `MEICONTEXT` puts back
  what a nested trap has pushed out.
