# HOSHIFURI

HOSHIFURI is a small terminal game that runs on tsukumo-core, on the QEMU `virt` machine. Stars (`*`) and rocks (`@`)
fall down a 20 by 16 field. You move along the bottom row, catch the stars for points and dodge the rocks. A rock that
passes you scores a point; a rock that hits you costs a life, and the round ends after three. The level, and with it the
speed, rises with the score.

The game also shows how the kernel's pieces fit together. The game rules (`game.c`), the key decoder (`keys.c`), the
renderer (`render.c`) and the time formatting (`timefmt.c`) know nothing of the kernel and have PC unit tests in
`test/`. `main.c` is the glue: three tasks, one interrupt handler and the kernel objects between them.

## μT-Kernel features used

| Feature                                                      | What it does in the game                                                                                                                                    |
| ------------------------------------------------------------ | ----------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `tk_def_int()`, `EnableInt()`                                | Install and enable the UART receive interrupt (PLIC source 10); the handler empties the receiver.                                                           |
| `tk_snd_mbx()` in the handler                                | Sends each received byte to the key task as a mailbox message taken from a static ring of 32 slots.                                                         |
| `tk_rcv_mbx()`                                               | The key task sleeps here until a byte arrives, decodes it, and sets an event flag bit.                                                                      |
| Event flag, `tk_set_flg()`, `tk_wai_flg()` with `TWF_BITCLR` | The game task polls with `TMO_POL` once per frame and takes the keys typed since the last one. Pause blocks in `tk_wai_flg()` with `TMO_FEVR` until P or Q. |
| Semaphore (count 1)                                          | The console lock: a frame and the clock line are never interleaved on the terminal.                                                                         |
| `tk_set_utc()`, `tk_get_utc()`                               | `usermain` sets the UTC from the goldfish RTC (the host's wall clock); the clock task shows it in JST on row 1.                                             |
| `tk_dly_tsk()`                                               | Paces the game at 100 ms per frame and the clock at 1 s.                                                                                                    |
| Task priorities                                              | Key task (3) above clock task (4) above game task (5), so a key press is never held up by drawing.                                                          |

## Build and run

The game is a CMake project of its own that takes the kernel in with `add_subdirectory()`, the way
[Using tsukumo-core as a library](../../docs/developer/library-structure.md) describes. It uses the default board (QEMU
`virt`) and the default kernel limits. From the repository root (Git ignores `build/`):

```sh
cmake -S examples/hoshifuri -B build/hoshifuri -G Ninja \
  --toolchain "$PWD/cmake/toolchain.cmake" -DCMAKE_BUILD_TYPE=Debug
cmake --build build/hoshifuri
```

Then start the game on QEMU:

```sh
qemu-system-riscv32 -machine virt -bios none -nographic -kernel build/hoshifuri/hoshifuri.elf
```

The terminal must understand ANSI escape sequences. Windows Terminal does.

## Keys

| Key                                                               | Action                                               |
| ----------------------------------------------------------------- | ---------------------------------------------------- |
| `a` or `A`, `d` or `D`, `h` and `l`, or the left and right arrows | Move                                                 |
| Space or Enter                                                    | Start a round, or start the next one after game over |
| P                                                                 | Pause and resume (only during a round)               |
| Q                                                                 | Quit: prints the score and stops QEMU                |

Keys typed within one frame count once: the game moves at most one column per frame.

Ctrl+A then X also stops QEMU.

## Test

The game rules, the key decoder, the renderer and the time formatting have PC unit tests in `test/`, built and run
by the `host` preset (`cmake --preset host`, `cmake --build --preset host`, `ctest --preset host`).

The RISC-V presets build and play the game with three ctests, which depend on one another: `hoshifuri-configure` and
`hoshifuri-build` configure and build this project in `<build dir>/test/hoshifuri` with the toolchain and the kernel
and compiler options of the preset,
and `hoshifuri-quit-from-title` boots the ELF on QEMU with the single byte `q` as keyboard input (no newline: a newline
would start a round). `test/play.cmake` writes the key file, then checks that QEMU exits with status 0, and that the
output has the title screen, a JST clock line from the RTC in the current year, and `BYE  score=0 best=0`. The play
runs on the host clock, so it carries the label `host-clock`. The three are registered only when CMake finds QEMU:

```sh
ctest --test-dir build/debug -R hoshifuri --output-on-failure
```
