# TASKBALLS

TASKBALLS shows the scheduler on screen. Six balls bounce on a 640x480 framebuffer that QEMU shows through its `ramfb`
device. Each ball is a task with its own priority and period. A low-priority task dims the whole screen every 100 ms,
so each ball leaves a fading trail: a ball that updates often draws a smooth line, a slow one draws a dotted line.

Press H to switch on a "hog" task of middle priority (6). It keeps the CPU busy for 160 ms, sleeps for 40 ms, and
repeats, so it takes about 80% of the CPU. Balls of higher priority keep moving. Balls of lower priority nearly stop.
That contrast is the point of the demo. Each ball below the hog runs about once per hog sleep, which is why the hog's
cycle is long (200 ms): a short cycle would leave the slow balls almost unaffected.

## The balls

All balls move the same distance per millisecond. They differ in how often they update.

| Ball | Color  | Priority | Period (`tk_dly_tsk` argument) | Against the hog (priority 6) |
| ---- | ------ | -------- | ------------------------------ | ---------------------------- |
| 1    | red    | 2        | 20 ms (10)                     | above                        |
| 2    | orange | 4        | 40 ms (30)                     | above                        |
| 3    | yellow | 5        | 80 ms (70)                     | above                        |
| 4    | green  | 7        | 20 ms (10)                     | below                        |
| 5    | cyan   | 9        | 40 ms (30)                     | below                        |
| 6    | violet | 11       | 80 ms (70)                     | below                        |

`tk_dly_tsk(ms)` waits `ceil(ms / 10) + 1` ticks of 10 ms, hence the periods.

## Kernel features used

All of it is in `main.c`, except the display setup and the serial port driver.

- Tasks with priorities and `tk_dly_tsk` periods: one entry function for the six balls (told its ball by `stacd`), a
  fade task (priority 14), a hog task (6), a stats task (3) and a key task (1).
- An event flag as an on/off switch: the hog waits with `tk_wai_flg` and no `TWF_CLR` or `TWF_BITCLR`, so it passes
  while the bit stays set. The key task sets and clears the bit with `tk_set_flg` and `tk_clr_flg`.
- The serial port driver of [examples/serial](../serial/README.md): the key task sleeps in `tk_srea_dev` until a key
  is typed, and every text goes out with `tk_swri_dev`.
- A semaphore with count 1 as the lock of the serial console.
- The `.framebuffer` section of `framebuffer.ld`: the 1.2 MB buffer lives in its own RAM region and is not cleared at
  boot. The demo links with the board's `linker.ld` and then with `framebuffer.ld`, which adds that region and section
  to it.
- `ramfb.c`: QEMU's `ramfb` device is set up over fw_cfg (the file `etc/ramfb`, written by DMA). The code is QEMU
  virt machine specific.
- `ball.c` and `draw.c` know nothing of the kernel. They have PC unit tests in `test/`.

## Build and run

The demo is a CMake project of its own that takes the kernel in with `add_subdirectory()`, the way
[Using tsukumo-core as a library](../../docs/developer/library-structure.md) describes. It uses the default board (QEMU
`virt`) and the default kernel limits. From the repository root (Git ignores `build/`):

```sh
cmake -S examples/taskballs -B build/taskballs -G Ninja \
  --toolchain "$PWD/cmake/toolchain.cmake" -DCMAKE_BUILD_TYPE=Debug
cmake --build build/taskballs
```

Then start the demo on QEMU:

```sh
qemu-system-riscv32 -machine virt -bios none -device ramfb -display sdl -serial stdio \
    -kernel build/taskballs/taskballs.elf
```

`-display gtk` works too. Without `-device ramfb` the program prints `RAMFB ERROR` and stops.

## Keys

Type the keys in the terminal, not in the window.

- `H`: switch the hog on or off. The terminal prints `HOG ON` or `HOG OFF`.
- `Q`: print `BYE` and quit (QEMU exits with status 0).

Once a second the terminal shows how many times each ball moved in that second:

```text
RATE 40 20 12 10 5 5 HOG 1
```

The six numbers are balls 1 to 6. With the hog on, balls 4 to 6 fall to a fifth to two fifths of their normal rate.

## Test

The ball motion and the drawing have PC unit tests in `test/`, run by the `host` preset (`ctest --preset host`).

The RISC-V presets build and play the demo with three ctests, which depend on one another: `taskballs-configure` and
`taskballs-build` configure and build this project in `<build dir>/test/taskballs` with the toolchain and the kernel
and compiler options of the preset,
and `taskballs-play` runs `test/play.py`, which boots the ELF on QEMU with the serial port on a localhost TCP port and
QMP on QEMU's stdin and stdout. It checks that all six ball colors are on the screen and that their trails fade,
presses H and checks that balls 1 to 3 keep at least 60% of their rate and balls 4 to 6 fall to 10% to 50%, presses H
again and checks that every ball gets back to at least 80%, then quits with Q. Last, it boots once without
`-device ramfb` and expects `RAMFB ERROR -42`. The script uses the Python standard library only and runs with the
Python that CMake finds. The play runs on the host clock (label `host-clock`). The three are registered only when CMake
finds QEMU. The last screendump is left in `<build dir>/test/taskballs` as `screen.ppm`.

```sh
ctest --test-dir build/debug -R taskballs --output-on-failure
```
