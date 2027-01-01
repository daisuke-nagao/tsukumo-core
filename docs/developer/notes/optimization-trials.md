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

## When a change is adopted

Each trial names its main rows, which the change is for, and its guard rows,
which must not get slower. A change is adopted when both `relwithdebinfo` and
`minsizerel` meet all of these conditions. A trial can replace a condition, and
then says so.

1. The `avg` of every main row falls by at least 10 % and 10 instructions.
2. The `avg` and `max` of no guard row grow by more than 10 instructions or 5 %,
   whichever is larger.
3. The `di-max` of no row grows by more than 10 instructions.
4. The ROM grows by at most 128 bytes, and the RAM does not grow.
5. All tests pass, with their limits unchanged.

Instructions are not time. QEMU counts no cache misses, no waits for the flash
and no slow register reads.

## Trials

All counts are instructions, on RV32, with Clang 20.1.7 and QEMU 11.1.0 under
`-icount shift=5`. `a → b` is the value before and after the change, and a single
value did not change. Where a table has no `max`, it was equal to `avg`. A row of
`api-cost` that a table leaves out did not change, unless the text says so.

### Clock offsets by multiplication

`counts_to_ns()` divided 64 bits by the timer frequency, one bit at a time. When
the frequency divides 10^9, as 10 MHz and 1 MHz do, it now multiplies the counts
by the whole number of nanoseconds of a count. The PC tests check the values at
three frequencies.

Condition 1 was 30 % here: a smaller gain would mean that the division was still
there.

| Row                | Kind  | `relwithdebinfo` avg | `relwithdebinfo` di-max | `minsizerel` avg | `minsizerel` di-max |
| ------------------ | ----- | -------------------- | ----------------------- | ---------------- | ------------------- |
| `tk-get-otm`       | guard | 142                  | 43                      | 164 → 165        | 52 → 53             |
| `tk-get-otm-u-ofs` | main  | 842 → 185            | 52                      | 843 → 219        | 83                  |
| `td-get-otm`       | guard | 115                  | 37                      | 137 → 138        | 46 → 47             |
| `td-get-otm-ofs`   | main  | 810 → 157            | 51 → 53                 | 824 → 203        | 81 → 82             |
| `td-get-otm-u-ofs` | main  | 810 → 153            | 46                      | 811 → 187        | 77                  |

| Size in bytes         | `relwithdebinfo` | `minsizerel`  |
| --------------------- | ---------------- | ------------- |
| ROM (`text` + `data`) | 49343 → 49135    | 31309 → 31293 |
| RAM (`data` + `bss`)  | 111008           | 111020        |

Adopted: the main rows fell by 74 % to 81 %.

### Micro waits without a division

`WaitUsec()` and `WaitNsec()` divided 64 bits to get the counts to wait. When a
count is a whole number of nanoseconds, and a microsecond a whole number of
counts, a multiplication and one 32-bit division do. A wait of 0 reads no timer,
so its rows are the conversion alone.

Condition 1 was 50 % here, for the same reason as above. The values before the
change include the change of the clock offsets.

| Row             | Kind  | `relwithdebinfo` avg | `relwithdebinfo` di-max | `minsizerel` avg | `minsizerel` di-max |
| --------------- | ----- | -------------------- | ----------------------- | ---------------- | ------------------- |
| `wait-usec-0`   | main  | 685 → 7              | 0                       | 657 → 26         | 0                   |
| `wait-nsec-0`   | main  | 685 → 26             | 0                       | 657 → 32         | 0                   |
| `wait-usec-1`   | guard | 738 → 74             | 0                       | 709 → 78         | 0                   |
| `wait-nsec-100` | guard | 710 → 50             | 0                       | 681 → 56         | 0                   |

| Size in bytes         | `relwithdebinfo` | `minsizerel`  |
| --------------------- | ---------------- | ------------- |
| ROM (`text` + `data`) | 49135 → 49069    | 31293 → 31229 |
| RAM (`data` + `bss`)  | 111008           | 111020        |

Adopted: the main rows fell by 95 % to 99 %. A short wait now ends closer to the
time that was asked for, because the conversion comes before the wait.
