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
tick generator (TICKS) and UART0 that the program uses. The 500 ms restart delay
comes from the boot ROM source only.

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
`qemu-pico2w-tasks-disturbed` run its tasks on QEMU with other board functions,
and check the log and the count of `bad` wakes.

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
logs with 999 consecutive reports and `bad=0` in each run.

Skipping the startup copy gave `bad=1` on the first report. Disabling UART0
in its control register left the log empty. Both runs returned exit code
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

If the system stops, the program prints one of these lines and nothing more.
Hazard3 hardwires `mtval` to 0, so for an exception of the CPU it says nothing:

| Line                                       | Cause                                                                                                      |
| ------------------------------------------ | ---------------------------------------------------------------------------------------------------------- |
| `trap mcause=0x... mepc=0x... mtval=0x...` | A [fatal trap](../../kernel/behavior.md#when-the-kernel-stops-the-system).                                 |
| `startup failed stage=... error=0x...`     | The kernel could not create or start its own tasks. `stage` is a `tkmc_startup_stage` in `kernel/panic.h`. |
| `call from an invalid context api=...`     | A call that ends a task or a handler came from the wrong context. `api` is a `tkmc_context_api` there.     |
| `task not started error=0x...`             | `usermain` could not create or start a task.                                                               |

## Hardware results

A run passes if, in each of three starts with the power off in between:

- the first line appears within five seconds of the copy;
- for at least 60 seconds each line follows the one before as the table above
  says, with `bad=0`;
- the difference between `t` and the clock of the PC over 60 seconds is within
  one second.

The program met these conditions on a Pico 2 WH with a Debug
Probe at 115200 baud, built as this page says (MinSizeRel, Clang 20.1.7), except
that `t` was not compared with the clock of the PC in run 1: its log has no
receive times. The first line appeared at once in all three runs.

| Run | Lines | `bad` | `work`               | `t` against the clock of the PC, over 60 seconds |
| --- | ----- | ----- | -------------------- | ------------------------------------------------ |
| 1   | 61    | 0     | 1,989,144..1,992,775 | not recorded                                     |
| 2   | 67    | 0     | 1,989,144..1,992,775 | within 18 ms                                     |
| 3   | 71    | 0     | 1,989,144..1,992,775 | within 15 ms                                     |

The times are those at which the terminal received the lines, so they include
the delays of the PC.

The program that ran did not yet check initialized data or the time of the first wake. The logs show
that time all the same: each has `t=1000` in its first line, and the 19 wakes
after the first came 50 ms apart, so the first came at 50 ms.

### Without the wait for mip

The kernel waits until `mip` shows a software interrupt that it has raised (see
[What the kernel port relies on](#what-the-kernel-port-relies-on)). A build
without the wait ran once, for 60 lines, also with `bad=0`. The hardware
therefore did not show the fault that the wait prevents, and the only ground for
the wait is the source of Hazard3. This program makes few kinds of call, so the
run does not show that the wait is not needed. With the wait, the low priority
task counted about 60 less in each second, or 0.003 %.

### Clock

The readable output at 115200 baud is consistent with the 12 MHz crystal
frequency used to calculate the UART divisor, and `t` agreed with the clock of
the PC in runs 2 and 3. The frequency was not measured directly. The RP2350
silicon revision was not recorded.

## External interrupt suite

`test/pico2w-kernel/xh3irq.c` checks external interrupts through Xh3irq, the
interrupt controller of Hazard3 (see
[Interrupts on Xh3irq](../../kernel/interrupts.md#interrupts-on-xh3irq)). It has
passed on the board (see [Result on the board](#result-on-the-board)). On QEMU
`virt` it runs with a model of Xh3irq as the test `qemu-xh3irq` (see
[Tests of boards without a PLIC](../testing.md#tests-of-boards-without-a-plic)).
That run shows how the kernel enters and leaves a handler, but not that the
hardware behaves like the model, and it does not use TIMER0.

The suite uses alarm 0 of TIMER0 (IRQ 0) and the spare IRQ 51, and needs no
wiring besides UART0. Each RISC-V preset builds it in the test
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
each of the 12 cases:

```text
RUN irq_0_runs_its_handler_once_with_number_0
xh3irq:<line>:irq_0_runs_its_handler_once_with_number_0:PASS
...
-----------------------
12 Tests 0 Failures 0 Ignored
OK
```

A run without the line `12 Tests 0 Failures 0 Ignored` has failed. An interrupt
that comes again and again stops every task, and the output then ends in the
middle. After a fatal error the last line contains `:FAIL:` and the cause.

Do not judge this suite by Bramble. In the version that was tried, its
Xh3irq differs from the datasheet: `MEINEXT` returns the IRQ number without the
shift, bits of `MEIEA` cannot be cleared, and the request of TIMER0 stays up
after its cause is cleared. The first case therefore never ends there. A Flash
build of the two-task program with the interrupt management linked in, which
sets `MEIE`, did run on Bramble: 999 reports with `bad=0`.

### Result on the board

The suite ran once on the board, built as this section says
(MinSizeRel, Clang 20.1.7). All 12 cases passed:
`12 Tests 0 Failures 0 Ignored`. Among other things the run showed that:

- in each of 1000 rounds IRQ 0 called its handler exactly once and woke the task
  that clears the cause;
- a source without a handler, or whose handler was removed, is switched off and
  does not stop the tasks or IRQ 51;
- a handler that calls `EI()` is not interrupted by a source of a higher level,
  which is served afterwards, and a source of the lowest level is still served
  after that.

Only this build ran. The other presets, the other peripheral IRQs and the time
from a request to its handler were not checked.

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

The two-task program does not use external interrupts, core 1, the PLL, the
wireless chip or the on-board LED. The processor runs at the 12 MHz of the
crystal. CI builds and checks the UF2 files but does not publish them.

## What the kernel port relies on

The addresses and values in `boards/pico2w/tsukumo_board.h`, the values for the
tick generator in `examples/pico2w-tasks/board.c` and the facts about
Hazard3 below come from the RP2350 datasheet and from the pico-sdk and Hazard3
sources. No automatic test checks them, because QEMU
has no RP2350: the runs under [Hardware results](#hardware-results) do, except
for the last fact below. That one is about Xh3irq and comes from the datasheet.
`qemu-xh3irq` cannot confirm it: its model assumes the same windows and leaves
out the change of the priority. The [run on the board](#result-on-the-board)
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
  another trap came in between.
