# Optimization trials

This note records the optimizations of the kernel that were tried, the adopted
ones and the rejected ones, with the numbers behind each decision. A rejected
one is recorded so that it is not tried again without a new reason. The note
therefore also describes changes that are not in `kernel/`.

## How to measure

The `api-cost` suite counts the instructions of one API call (see
[run-qemu.md](run-qemu.md#the-api-cost-suite)). Run each command on the kernel
before the change and on the kernel with it, with the same preset and the same
compiler.

1. `avg` and `max`, from the normal build:

   ```sh
   cmake --preset minsizerel
   cmake --build --preset minsizerel
   ctest --test-dir build/minsizerel -V -R '^qemu-api-cost$'
   ```

2. `di-max`, the longest section with interrupts disabled, from a build that
   measures it:

   ```sh
   cmake --preset minsizerel -B build/minsizerel-di -DTSUKUMO_TEST_MEASURE_DI=ON
   cmake --build build/minsizerel-di --target tsukumo-core-test-api-cost.elf
   ctest --test-dir build/minsizerel-di -V -R '^qemu-api-cost$'
   ```

3. The size, with `llvm-size` on the same ELF of the normal build. `text` plus
   `data` is the ROM, and `data` plus `bss` is the RAM.

Use `relwithdebinfo` in the same way for the optimization for speed.

## What a trial records

- The change that was tried, also when it was rejected.
- The conditions: the preset, the versions of Clang and QEMU, and the input.
- The values before and after the change, in a table.
- Whether the change was adopted, and why.

It records no date, commit hash or pull request number.

## Trials

No trial has been recorded yet.
