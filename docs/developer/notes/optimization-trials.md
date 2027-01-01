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
microsecond is a whole number of counts, `WaitUsec()` now multiplies. When a
count is a whole number of nanoseconds, `WaitNsec()` divides 32 bits. A wait of 0
reads no timer, so its rows are the conversion alone.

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

### One read of the machine timer in a clock call

The clock calls that return an offset, and all microsecond clock calls, read the
machine timer once to count the tick edges and once more for the offset. They now
take both from one read, and a call without an offset does not compute one. Each
read is at least three register reads, because the timer has 64 bits:

| Call                                          | Register reads | When the high word changes |
| --------------------------------------------- | -------------- | -------------------------- |
| Millisecond calls without an offset           | 3              | 6                          |
| Millisecond calls with an offset              | 6 → 3          | 9 → 6                      |
| Microsecond calls, with and without an offset | 6 → 3          | 9 → 6                      |

The aim was fewer register reads, which a count of instructions shows only in
part. So this replaced condition 1: every call reads the timer once, which PC
tests check, and neither `avg` nor `di-max` of a main row grows.

| Row                | Kind  | `relwithdebinfo` avg | `relwithdebinfo` di-max | `minsizerel` avg | `minsizerel` di-max |
| ------------------ | ----- | -------------------- | ----------------------- | ---------------- | ------------------- |
| `tk-get-otm`       | guard | 142 → 134            | 43                      | 165 → 167        | 53 → 55             |
| `tk-get-otm-u`     | main  | 176 → 161            | 52 → 43                 | 213 → 193        | 83 → 55             |
| `tk-get-otm-u-ofs` | main  | 185 → 168            | 52 → 49                 | 219 → 201        | 83 → 62             |
| `td-get-otm`       | guard | 115 → 107            | 37                      | 138 → 140        | 47 → 49             |
| `td-get-otm-ofs`   | main  | 157 → 139            | 53 → 43                 | 203 → 174        | 82 → 56             |
| `td-get-otm-u`     | main  | 144 → 129            | 46 → 37                 | 181 → 161        | 77 → 49             |
| `td-get-otm-u-ofs` | main  | 153 → 136            | 46 → 43                 | 187 → 169        | 77 → 56             |

| Size in bytes         | `relwithdebinfo` | `minsizerel`  |
| --------------------- | ---------------- | ------------- |
| ROM (`text` + `data`) | 49069 → 49101    | 31229 → 31263 |
| RAM (`data` + `bss`)  | 111008           | 111020        |

The timer handler shares the code. In `timer-cost`, its counts did not change in
`relwithdebinfo` and grew by 1 instruction in `minsizerel`.

Adopted: all calls read the timer once, and every main row fell. When a tick edge
passes after the read, the call now returns the time of the read, before the
edge. It used to return a time after the edge. The next call shows the edge.

### End of the best-fit search at an exact fit

`find_free_area()` looked at every area of a variable-size memory pool, also after
it had found a free area of exactly the size that it needed. It now stops there,
because no smaller area fits. It still returns the area at the lowest address
among equals.

The rows use a pool of 128 areas in which free areas and areas in use alternate.
The column `Areas` is the number of areas that the search looks at.

| Row                | Kind  | Areas     | `relwithdebinfo` avg | `relwithdebinfo` di-max | `minsizerel` avg | `minsizerel` di-max |
| ------------------ | ----- | --------- | -------------------- | ----------------------- | ---------------- | ------------------- |
| `mpl-exact-first`  | main  | 128 → 1   | 1122 → 172           | 1024 → 74               | 1052 → 165       | 952 → 65            |
| `mpl-exact-middle` | main  | 128 → 65  | 1122 → 653           | 1024 → 555              | 1053 → 615       | 953 → 515           |
| `mpl-exact-last`   | guard | 128 → 127 | 1122 → 1118          | 1024 → 1020             | 1053 → 1049      | 953 → 949           |
| `mpl-no-exact`     | guard | 128       | 1126 → 1127          | 1028 → 1029             | 1056 → 1057      | 956 → 957           |
| `mpl-full`         | guard | 128       | 862                  | 764                     | 855              | 755                 |
| `mpl-serve-first`  | main  | 128 → 1   | 879 → 251            | 800 → 182               | 900 → 265        | 831 → 196           |

| Size in bytes         | `relwithdebinfo` | `minsizerel`  |
| --------------------- | ---------------- | ------------- |
| ROM (`text` + `data`) | 54797 → 54653    | 36269 → 36287 |
| RAM (`data` + `bss`)  | 115560           | 115556        |

Adopted: a request pays only for the areas up to the exact fit, and the worst case
is as long as before. The same loop with `next_area()` in place of the end of the
pool was rejected. The compiler then computes the end of the pool for every area,
and `mpl-full` grew from 862 to 1117 in `relwithdebinfo` and from 855 to 1237 in
`minsizerel`.

### No unused conversion of the limit for a driver in microseconds

`call_exec()` and `call_wait()` of `kernel/deviceio.c` converted the time limit to
milliseconds, with a 64-bit division, before they looked at the unit of the
driver. A driver with `TDA_TMO_U` gets microseconds, so the result was thrown
away. They now look at the unit first.

`-us` rows use a driver with `TDA_TMO_U`, `-ms` rows one without, and `-d` rows a
driver with `TDA_DEV_D`. The limit is 1.5 s, or no limit in the `-fevr` rows,
which never needed the division.

This trial added condition 6: after the change, `dev-rea-us` and `dev-wai-us`
differ from their `-fevr` rows by at most 10 instructions. They differ by 0 or 1,
so the division is gone.

| Row               | Kind  | `relwithdebinfo` avg | `relwithdebinfo` di-max | `minsizerel` avg | `minsizerel` di-max |
| ----------------- | ----- | -------------------- | ----------------------- | ---------------- | ------------------- |
| `dev-rea-us`      | main  | 1108 → 386           | 222                     | 1055 → 397       | 222                 |
| `dev-rea-us-d`    | main  | 1109 → 387           | 221                     | 1053 → 395       | 220                 |
| `dev-rea-us-fevr` | guard | 405 → 386            | 222                     | 405 → 396        | 222                 |
| `dev-rea-ms`      | guard | 1108 → 1103          | 222                     | 1055 → 1048      | 222                 |
| `dev-rea-ms-d`    | guard | 1109 → 1104          | 221                     | 1053 → 1046      | 220                 |
| `dev-wai-us`      | main  | 1140 → 426           | 137                     | 1071 → 415       | 128                 |
| `dev-wai-us-d`    | main  | 1140 → 426           | 137                     | 1071 → 415       | 128                 |
| `dev-wai-us-fevr` | guard | 437 → 426            | 137                     | 422 → 415        | 128                 |
| `dev-wai-ms`      | guard | 1140 → 1135          | 137                     | 1071 → 1066      | 128                 |
| `dev-wai-ms-d`    | guard | 1140 → 1135          | 137                     | 1071 → 1066      | 128                 |

| Size in bytes         | `relwithdebinfo` | `minsizerel`  |
| --------------------- | ---------------- | ------------- |
| ROM (`text` + `data`) | 79243 → 79209    | 55705 → 55723 |
| RAM (`data` + `bss`)  | 118876           | 118872        |

Adopted: the main rows fell by 61 % to 65 %. The PC tests whose names contain
`gets_the_limit` check that every kind of driver still gets the right limit.
