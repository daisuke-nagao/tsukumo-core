# Running the first program on the Raspberry Pi Pico 2 W

This page is for developers who want to run [examples/pico2w-hello](../../../examples/pico2w-hello)
on a Raspberry Pi Pico 2 W (or Pico 2 WH, which has the same circuit and a pin
header). The program runs on hart 0 of the RP2350, a RISC-V Hazard3 core, and
prints to UART0. It does not link the kernel: it checks that the board starts
from SRAM and talks over the serial line, before the kernel is ported.

No run on a board is recorded yet. What this page says about the boot and the
expected log comes from the program's source, the boot ROM source and the
pico-sdk register headers, not from a board. The RP2350 datasheet (RP-008373-DS-4)
agrees with the IMAGE_DEF words, the XOSC, clock, reset, pad and UART0 register
values, and the hart ID 0 that the program uses. It does not state the crystal
frequency of the Pico 2 W (see "Connect"), and the boot ROM source remains the
only source for the 500 ms restart delay.

## What you need

- A Pico 2 W or Pico 2 WH and a USB cable for it.
- A way to read UART0 at 3.3 V, such as the Raspberry Pi Debug Probe
  ([documentation](https://www.raspberrypi.com/documentation/microcontrollers/debug-probe.html)).
  The Debug Probe has a USB serial port, which Windows shows as a COM port.
- Clang, LLD, `llvm-objcopy`, CMake, Ninja and `uv`.

## Build

Configure with the repository's toolchain file, then build:

```sh
cmake -S examples/pico2w-hello -B build/pico2w-hello -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=<repository>/cmake/toolchain.cmake \
  -DCMAKE_BUILD_TYPE=MinSizeRel
cmake --build build/pico2w-hello
```

The build makes `pico2w-hello.elf`, `pico2w-hello.bin` and `pico2w-hello.uf2` in
the build directory. The UF2 file is made by
[tools/uf2.py](../../../examples/pico2w-hello/tools/uf2.py), which runs through
`uv` without the network.

Where CMake finds `uv`, the tests of the repository build the program with the
toolchain and the build type of each RISC-V preset (not with the other flags of
the preset, such as LTO) and check the UF2 file with
[tools/check_image.py](../../../examples/pico2w-hello/tools/check_image.py)
(`pico2w-hello-configure`, `pico2w-hello-build` and `pico2w-hello-image`). The
check covers what the boot ROM needs: the family ID, the SRAM addresses, the
IMAGE_DEF block at the start and the entry point, and it compares the file with
the loadable segments of the ELF. It cannot tell whether the board starts the
program. The CI image has no `uv`, so CI does not run these tests.

## Connect

The Debug Probe's UART cable has three wires. The documentation page of the
probe gives this wiring for a Pico; check it against the page when you connect:

| Pico pin | Signal | Debug Probe wire |
| --- | --- | --- |
| 1 (GP0) | UART0 TX | yellow (RX, input to the probe) |
| 2 (GP1) | UART0 RX | orange (TX, output from the probe) |
| 3 | GND | black |

The TX of one side goes to the RX of the other. Open the serial port at 115200
baud, 8 data bits, no parity, 1 stop bit.

The Pico 2 W datasheet (RP-008304-DS) lists GPIO23, GPIO24, GPIO25 and GPIO29 as
the pins that the wireless chip uses, so GP0 and GP1 are free. For a probe
connector that follows the Raspberry Pi 3-pin debug connector specification
(RP-003139-SP), the UART pins of the JST SH connector are 1 RX, 2 GND and 3 TX,
seen from the target. The datasheet text does not give the frequency of the
crystal (Abracon ABM8-272-T3), so the 12 MHz in this program is not confirmed
by it.

## Write the program to the board

1. Hold the BOOTSEL button of the board and connect it to the PC with USB. The
   board shows as a drive. The RP2350 boot ROM names it `RP2350` (`RPI-RP2` is
   the name on the RP2040).
2. Copy `pico2w-hello.uf2` to the drive.
3. The board restarts by itself, after the 500 ms delay that the boot ROM
   source sets, and runs the program. The drive disappears.

The program is in SRAM, so it is gone when the power goes off. Repeat from step 1
for each run.

## What you see

```text
tsukumo pico2w hello
hartid=0 cpuid=0
alive 1
alive 2
```

`alive` repeats about once a second. The period is a rough one: nothing
measures it.

- `hartid` is the `mhartid` register and `cpuid` is the CPUID register of the
  SIO block. Both are expected to be 0 on core 0. Whether `mhartid` can be read
  is one of the things the first run shows.
- The program sets the UART divisor for a 12 MHz crystal. If the text is
  garbled, the crystal is not 12 MHz or the clock setup is wrong.

A trap prints `trap mcause=0x........ mepc=0x........` and stops, once the UART
is set up.

## If it does not work

| What you see | Possible cause |
| --- | --- |
| The `RP2350` drive appears again after the copy | The boot ROM found no IMAGE_DEF block, or found one it does not accept. |
| Nothing is printed | The clocks, the pad isolation, the pin function or the wiring. Or a trap happened before the UART was ready: the trap report needs the UART too. |
| The text is garbled | The crystal is not 12 MHz, or the clock setup is wrong. |
| `trap mcause=...` | Read the cause and `mepc` from the trap line and look it up in the disassembly. |
| The board restarts every few seconds | A trap loop that the watchdog ends, or a fault while it runs. |

## When the board does not start and the table does not explain it

An SWD probe lets you stop the core and read its registers. The Debug Probe is
one: its SWD wires go to the SWCLK, GND and SWDIO pads of the board (orange to
SWCLK, black to GND, yellow to SWDIO, as the probe documentation states). The
steps:

1. Install OpenOCD with RP2350 RISC-V support. The repository does not provide
   it, and getting it needs the network, so ask the owner of the machine first.
2. Start OpenOCD with the probe's CMSIS-DAP interface and the RP2350 RISC-V
   target configuration of that OpenOCD, then connect with GDB or the telnet
   port.
3. Halt the core and read `pc`, `mcause` and `mepc`. A `pc` inside the boot ROM
   or the flash (below 0x20000000) means the image never started; one in the loop of
   `trap_entry` means a trap.

The program does not rely on this, and the repository has no tested OpenOCD
setup.

## Not done yet

The program does not use the kernel, the timer (`mtime`), interrupts, core 1,
the PLL, the wireless chip or the on-board LED, and it is not built or run in
CI. The board directory [boards/pico2w](../../../boards/pico2w) has a linker
script only: it has no `tsukumo_board.h`, so it cannot be given to the kernel as
`TSUKUMO_BOARD_DIR` yet.
