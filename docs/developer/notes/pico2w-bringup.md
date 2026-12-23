# Running the first program on the Raspberry Pi Pico 2 W

Follow this page to run [examples/pico2w-hello](../../../examples/pico2w-hello)
on a Raspberry Pi Pico 2 W and read its output on a serial terminal. A Pico 2 WH
works the same way: it has the same circuit and a pin header.

The program checks that the board can start from SRAM and print over UART0
before the kernel is ported. It runs on hart 0 (a RISC-V hardware thread) of the
RP2350, a Hazard3 core, and does not link the kernel.

The RP2350 datasheet (RP-008373-DS-4) agrees with the
IMAGE_DEF words, the register values for the crystal oscillator (XOSC), clocks,
resets, pads and UART0, and the hart ID 0 that the program uses. The 500 ms
restart delay comes from the boot ROM source only.

## What you need

- A Pico 2 W or Pico 2 WH and a USB cable for it.
- A way to read UART0 at 3.3 V, such as the Raspberry Pi Debug Probe
  ([documentation](https://www.raspberrypi.com/documentation/microcontrollers/debug-probe.html)).
  Windows shows the probe's USB serial port as a COM port.
- Clang, LLD, `llvm-objcopy`, CMake, Ninja and `uv`.

## Build

Configure with the repository's toolchain file, then build:

```sh
cmake -S examples/pico2w-hello -B build/pico2w-hello -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=<repository>/cmake/toolchain.cmake \
  -DCMAKE_BUILD_TYPE=MinSizeRel
cmake --build build/pico2w-hello
```

The build directory then holds `pico2w-hello.elf`, `pico2w-hello.bin` and
`pico2w-hello.uf2`. The build runs
[tools/uf2.py](../../../examples/pico2w-hello/tools/uf2.py) through `uv`, without
the network, to make the UF2 file.

### Tests

If CMake finds `uv`, the repository's tests `pico2w-hello-configure`,
`pico2w-hello-build` and `pico2w-hello-image` build the program for each RISC-V
preset. They use the preset's toolchain and build type, but not its other flags,
such as LTO.

[tools/check_image.py](../../../examples/pico2w-hello/tools/check_image.py)
checks what the boot ROM needs in the UF2 file: the family ID, the SRAM
addresses, the IMAGE_DEF block at the start and the entry point. It also compares
the file with the loadable segments of the ELF. It cannot tell whether the board
starts the program. CI does not run these tests because its image has no `uv`.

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

1. Open the serial port in your terminal. The program prints its first two lines
   only once, so a terminal that you open later misses them.
2. Hold the BOOTSEL button of the board and connect the board to the PC with USB.
   The board appears as a drive named `RP2350` (on the RP2040 the name is
   `RPI-RP2`).
3. Copy `pico2w-hello.uf2` to the drive.

The drive disappears as the boot ROM restarts the board and runs the program.
The program is in SRAM, so it is lost when the power goes off. Repeat from
step 2 for each run.

## Expected output

```text
tsukumo pico2w hello
hartid=0 cpuid=0
alive 1
alive 2
```

`alive` repeats about once a second. The program does not measure the period, so
treat it as approximate.

`hartid` is the value of the `mhartid` register, and `cpuid` is the value of
the SIO CPUID register. Both should be 0 on core 0.

If the core traps after the UART is set up, the program prints
`trap mcause=0x........ mepc=0x........` and stops.

## Hardware results

The board was power-cycled between three runs. In all three runs, the banner
appeared within five seconds of completing the UF2 transfer, UART0 printed
`hartid=0 cpuid=0`, and the heartbeat continued for at least 60 seconds.
The first log excerpt showed consecutive messages from `alive 1` through
`alive 21`.

The readable output at 115200 baud is consistent with the 12 MHz crystal
frequency used to calculate the UART divisor. The frequency was not measured
directly. The RP2350 silicon revision was not recorded.

## Troubleshooting

| What you see                                    | Possible cause                                                                                                                              |
| ----------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------- |
| The `RP2350` drive appears again after the copy | The boot ROM found no IMAGE_DEF block that it accepts.                                                                                      |
| Nothing is printed                              | A problem with the clocks, pad isolation, pin function or wiring, or a trap before the UART was ready. The trap report also needs the UART. |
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
3. Halt the core and read `pc`, `mcause` and `mepc`. A `pc` below 0x20000000
   (boot ROM or flash) means the image never started. A `pc` in the loop of
   `trap_entry` means a trap.

The program does not need SWD, and the repository has no tested OpenOCD setup.

## Not done yet

The program does not use the kernel, the timer (`mtime`), interrupts, core 1,
the PLL, the wireless chip or the on-board LED. CI does not build or run it.

The kernel builds and links for the board directory
[boards/pico2w](../../../boards/pico2w), which the tests `pico2w-kernel-*` check,
but it has not run on the board. Before it can, an application has to set up the
clocks and start the tick generator (TICKS) that drives `mtime` at 1 MHz.

## What the kernel port relies on

The addresses and values in `boards/pico2w/tsukumo_board.h` and the facts about
Hazard3 below come from pico-sdk (commit 079c6f3), the Hazard3 source (commit
8af9929) and the RP2350 datasheet. No test checks them, because QEMU has no
RP2350. The tests do check that the vector table is on a 64-byte boundary.

- Hazard3 makes the address of a trap entry by ORing the vector offset into the
  base in `mtvec`. The kernel therefore puts its vector table on a 64-byte
  boundary.
- Hazard3 passes the software interrupt through a register before `mip` shows
  it, so the interrupt can come later than the write that raises it. The kernel
  reads `mip` until the interrupt is there each time it asks for a task switch.
- The interrupt controller of Hazard3 (Xh3irq) is not a PLIC, so the kernel has
  no external interrupts on this board (see
  [Boards without a PLIC](../../kernel/interrupts.md#boards-without-a-plic)).
