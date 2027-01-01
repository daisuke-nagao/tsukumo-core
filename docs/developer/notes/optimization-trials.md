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

### No priority walk for a mutex without a protocol

Every lock and unlock of a mutex computed the priority of the holder again, from
all mutexes it holds. Only a mutex with `TA_INHERIT` or `TA_CEILING` can change
that priority. `lock()` and `unlock()` now skip the walk for other mutexes.
`tk_del_mtx()` still does it, because a deletion is rare and ends all waits
anyway.

A row `-3` has three other mutexes without a protocol in hand, and `-mixed` has
one with `TA_INHERIT`, one with `TA_CEILING` and one without. In a `handover` row
a child waits for the mutex and gets it.

| Row                    | Kind  | `relwithdebinfo` avg | `relwithdebinfo` di-max | `minsizerel` avg | `minsizerel` di-max |
| ---------------------- | ----- | -------------------- | ----------------------- | ---------------- | ------------------- |
| `mtx-lock-0`           | guard | 152 → 120            | 79 → 47                 | 160 → 123        | 83 → 46             |
| `mtx-unlock-0`         | guard | 164 → 135            | 101 → 72                | 166 → 136        | 104 → 74            |
| `mtx-lock-3`           | main  | 170 → 120            | 97 → 47                 | 178 → 123        | 101 → 46            |
| `mtx-unlock-3`         | main  | 182 → 135            | 119 → 72                | 187 → 136        | 125 → 74            |
| `mtx-lock-mixed`       | main  | 176 → 120            | 103 → 47                | 183 → 123        | 106 → 46            |
| `mtx-lock-inherit`     | guard | 172 → 178            | 99 → 105                | 180 → 185        | 103 → 108           |
| `mtx-unlock-inherit`   | guard | 182 → 185            | 119 → 122               | 187 → 190        | 125 → 128           |
| `mtx-lock-ceiling`     | guard | 211 → 217            | 138 → 144               | 219 → 224        | 142 → 147           |
| `mtx-unlock-ceiling`   | guard | 216 → 219            | 153 → 156               | 222 → 225        | 160 → 163           |
| `mtx-handover-3`       | main  | 288 → 226            | 225 → 163               | 318 → 228        | 256 → 166           |
| `mtx-handover-inherit` | guard | 290 → 296            | 227 → 233               | 320 → 326        | 258 → 264           |

| Size in bytes         | `relwithdebinfo` | `minsizerel`  |
| --------------------- | ---------------- | ------------- |
| ROM (`text` + `data`) | 89167 → 89211    | 62971 → 62989 |
| RAM (`data` + `bss`)  | 119076           | 119072        |

To lock and then unlock four mutexes without a protocol, the walk visited 16
mutexes before the change and visits none now.

Adopted: the main rows fell by 22 % to 33 %. The mutexes with a protocol pay at
most 6 instructions for the check of the attribute.

### Timer queue in deadline order

The timer queue listed the waits in the order in which they began, and the timer
handler searched the whole queue for the earliest deadline once for every wait
that it ended. A wait now takes its place in the order of the deadlines when it
begins, behind those with the same one, and the handler looks at the first wait
only.

The change slows down the calls that begin a wait, so it has conditions of its
own instead of the common ones:

1. In `debug`, the call of the handler in `mutex-cost` with every task timed
   stays within the budget of 31250 instructions.
2. The largest call of `timer-cost-max` falls in all eight presets.
3. The `di-max` of `timer-wait-shortest-of-29` is at most 3125, a tenth of the
   budget.
4. The `avg` of `timer-wait-empty` and `timer-wait-longest-of-29` grows by at
   most 10 instructions or 5 %, whichever is larger.
5. The ROM of `minsizerel` grows by at most 128 bytes, and the RAM does not grow.
6. All tests pass, with their limits unchanged.

The largest call of the timer handler, from `timer-cost-max` and, in the last
row, `mutex-cost`:

|                                    | `debug`       | `release`   | `relwithdebinfo` | `minsizerel` | `debug-lto`   | `release-lto` | `relwithdebinfo-lto` | `minsizerel-lto` |
| ---------------------------------- | ------------- | ----------- | ---------------- | ------------ | ------------- | ------------- | -------------------- | ---------------- |
| 31 delays                          | 23283 → 8547  | 8681 → 3255 | 8713 → 3287      | 8742 → 3347  | 21501 → 8288  | 8118 → 2692   | 8150 → 2724          | 8178 → 2783      |
| 31 `TA_CNT` semaphore waits        | 25360 → 10624 | 8960 → 3534 | 8992 → 3566      | 9021 → 3626  | 23578 → 10365 | 8397 → 2971   | 8429 → 3003          | 8457 → 3062      |
| 31 message buffer sends            | 25212 → 10476 | 8883 → 3457 | 8915 → 3489      | 8945 → 3550  | 23430 → 10217 | 8474 → 3048   | 8506 → 3080          | 8535 → 3140      |
| the same, shortest first           | 25392 → 12516 | 9513 → 4087 | 9545 → 4119      | 9140 → 4210  | 23580 → 12227 | 9074 → 3648   | 9106 → 3680          | 8700 → 3770      |
| 31 `TA_FIRST` semaphore waits      | 26616 → 11880 | 9789 → 4363 | 9821 → 4395      | 9756 → 4361  | 24835 → 11622 | 9184 → 3758   | 9216 → 3790          | 9121 → 3726      |
| the same, serving, shortest first  | 17846 → 11195 | 6675 → 3874 | 6707 → 3906      | 6461 → 3916  | 16740 → 10877 | 6071 → 3270   | 6103 → 3302          | 5843 → 3298      |
| the same, serving, one limit       | 17846 → 11195 | 6675 → 3874 | 6707 → 3906      | 6461 → 3916  | 16740 → 10877 | 6071 → 3270   | 6103 → 3302          | 5843 → 3298      |
| 14 mutex waiters, every task timed | 34660 → 24843 | 9921 → 5801 | 9922 → 5802      | 10084 → 6325 | 33177 → 24504 | 9915 → 5796   | 9916 → 5797          | 10077 → 6319     |

To begin or release a wait. The measured wait has 28 others beside it on the
queue, except in the row `-empty`:

| Row                               | `debug` avg | `relwithdebinfo` avg | `relwithdebinfo` max | `relwithdebinfo` di-max | `minsizerel` avg | `minsizerel` max | `minsizerel` di-max |
| --------------------------------- | ----------- | -------------------- | -------------------- | ----------------------- | ---------------- | ---------------- | ------------------- |
| `timer-wait-empty`                | 1567 → 1606 | 551 → 561            | 558 → 568            | 95 → 105                | 649 → 659        | 655 → 665        | 125 → 135           |
| `timer-wait-longest-of-29`        | 1567 → 1606 | 551 → 561            | 551 → 561            | 95 → 105                | 649 → 659        | 649 → 659        | 125 → 135           |
| `timer-wait-shortest-of-29`       | 1567 → 2418 | 551 → 757            | 551 → 757            | 95 → 301                | 649 → 855        | 649 → 855        | 125 → 331           |
| `timer-wait-release-middle-of-29` | 1425        | 582                  | 582                  | 122                     | 610              | 610              | 126                 |

| Size in bytes         | `relwithdebinfo` | `minsizerel`  |
| --------------------- | ---------------- | ------------- |
| ROM (`text` + `data`) | 90223 → 90253    | 63913 → 63935 |
| RAM (`data` + `bss`)  | 119212           | 119208        |

Adopted: all six conditions are met. The handler now takes 24843 instructions in
the first condition, so `mutex-cost` holds it to the budget in unoptimized builds
too. A wait that ends before all 28 others costs about 200 instructions more to
begin in the optimized presets.

A first version searched in `tkmc_schedule_timer()` itself. In `debug` its two
variables made the frame of that function larger during the deepest calls of a
wait, and the initial task overflowed its stack of 512 bytes in `timer-cost-max`.
The search is therefore in a function of its own.

### Bitmap of the device requests in use

`start_request()` looks through the request table for the first free entry. The
trial kept one bit for each entry in use, in an array of words outside `REQCB`,
and took the lowest clear bit with `__builtin_ctz()`. `free_request()` cleared
the bit.

The main row is `device-start-last-one`. The other `device-` rows are guard
rows. A row `-last-one` starts the 16th request, or ends the request that
started last of 16. A row with `-16` is the sum of 16 calls. For the RAM, the
condition was a `bss` of `deviceio.c.obj` that grows by at most 4 bytes in
`minsizerel`.

| Row                          | `debug` avg   | `relwithdebinfo` avg | `relwithdebinfo` di-max | `minsizerel` avg | `minsizerel` di-max |
| ---------------------------- | ------------- | -------------------- | ----------------------- | ---------------- | ------------------- |
| `device-one-read`            | 2411 → 2452   | 741 → 801            | 222 → 237               | 753 → 786        | 222 → 228           |
| `device-start-last-one`      | 1659 → 1279   | 466 → 400            | 312 → 238               | 475 → 392        | 311 → 229           |
| `device-end-last-one`        | 1406 → 1427   | 481 → 516            | 198 → 234               | 470 → 498        | 188 → 217           |
| `device-start-16`            | 23217 → 20302 | 6611 → 6260          | 312 → 238               | 6756 → 6132      | 311 → 229           |
| `device-end-16-newest-first` | 21255 → 21591 | 7213 → 7775          | 198 → 234               | 7020 → 7468      | 188 → 217           |
| `device-end-16-oldest-first` | 19827 → 20163 | 6671 → 7248          | 137 → 175               | 6494 → 6942      | 128 → 156           |

| Size in bytes         | `relwithdebinfo` | `minsizerel`    |
| --------------------- | ---------------- | --------------- |
| ROM (`text` + `data`) | 92141 → 92543    | 65231 → 65193   |
| RAM (`data` + `bss`)  | 119336 → 119352  | 119332 → 119348 |

The change was rejected, and `kernel/` is without it. The start of the last
request met condition 1. These conditions failed:

- 2: the end of a request took 28 to 37 more instructions, in the `device-` rows
  and in the `dev-wai-` rows, which the table leaves out. The `dev-rea-` rows
  grew by 22 or 23 in `relwithdebinfo` and by 4 or 5 in `minsizerel`. To clear
  the bit, the kernel needs the number of the request, and it gets it from a
  pointer with a division by the size of `REQCB`, which is no power of 2.
- 3: the longest section with interrupts disabled grew by 28 to 38 instructions
  when a request ends.
- 4: the ROM of `relwithdebinfo` grew by more than 128 bytes, and the `bss` of
  `deviceio.c.obj` in `minsizerel` by 12 bytes, from 1156 to 1168: 4 for the
  word, and the rest is alignment.

The PC tests passed with the change. The QEMU tests of all presets were not run,
because the change was already rejected.

With 16 requests, the bitmap saved 66 to 83 instructions at the last free entry.

### IDs of the previous device requests

`free_request()` walks the requests of the open device from the first one, to
find the one before the request that it takes off. The trial kept the ID of the
previous request in an array of one byte for each request, outside `REQCB`, and
`free_request()` had no loop.

The main row is `device-end-last-one`. The other `device-` rows are guard rows,
and the rows are those of the trial above. For the RAM, the condition was a
`bss` of `deviceio.c.obj` that grows by at most 16 bytes in `minsizerel`.

| Row                          | `debug` avg   | `relwithdebinfo` avg | `relwithdebinfo` di-max | `minsizerel` avg | `minsizerel` di-max |
| ---------------------------- | ------------- | -------------------- | ----------------------- | ---------------- | ------------------- |
| `device-one-read`            | 2411 → 2430   | 741 → 773            | 222 → 225               | 753 → 767        | 222 → 224           |
| `device-start-last-one`      | 1659 → 1692   | 466 → 500            | 312 → 337               | 475 → 500        | 311 → 336           |
| `device-end-last-one`        | 1406 → 1265   | 481 → 440            | 198 → 158               | 470 → 421        | 188 → 140           |
| `device-start-16`            | 23217 → 23712 | 6611 → 7042          | 312 → 337               | 6756 → 7042      | 311 → 336           |
| `device-end-16-newest-first` | 21255 → 20314 | 7213 → 7038          | 198 → 158               | 7020 → 6717      | 188 → 140           |
| `device-end-16-oldest-first` | 19827 → 20341 | 6671 → 7081          | 137 → 163               | 6494 → 6776      | 128 → 145           |

| Size in bytes         | `relwithdebinfo` | `minsizerel`    |
| --------------------- | ---------------- | --------------- |
| ROM (`text` + `data`) | 92141 → 92537    | 65231 → 65163   |
| RAM (`data` + `bss`)  | 119336 → 119352  | 119332 → 119348 |

The change was rejected, and `kernel/` is without it. These conditions failed:

- 1: the main row fell by 9 % in `relwithdebinfo`. It fell by 10 % in
  `minsizerel`.
- 2: the start of a request took 25 to 34 more instructions at the 16th request.
  A start and an end both turn pointers to requests into IDs, each with a
  division by the size of `REQCB`, which is no power of 2. In `relwithdebinfo`,
  16 starts took 431 more instructions, and 16 ends oldest first 410 more. Of
  the rows that the table leaves out, `dev-wai-` grew by 20 and 12, and
  `dev-rea-` by 12 and 2, which this condition allows.
- 3: the longest section with interrupts disabled grew by 25 instructions when a
  request starts, and by 12 to 26 when a wait takes the oldest request.
- 4: the ROM of `relwithdebinfo` grew by more than 128 bytes, and the `bss` of
  `deviceio.c.obj` in `minsizerel` by 20 bytes, from 1156 to 1176.

The PC tests passed with the change. The QEMU tests of all presets were not run,
because the change was already rejected.

An end of the oldest request became slower, because its walk had no step to
save. The two device trials were not measured with another
`CFN_MAX_REQDEV`, because neither was adopted.

### Bitmap of the priorities with a ready task

`tkmc_get_highest_priority_task()` looks through the ready queues from priority
1 down for the first one that is not empty. The trial kept one bit for each
priority whose queue is not empty, and took the lowest set one with
`__builtin_ctz()`. Every place that puts a task in a ready queue set the bit,
and every place that takes one off cleared it when the queue was empty.

The measured task has priority 3 in the `-high` rows, 9 in `-middle` and 14 in
`-low`, of 16. A `choose` row is `tk_rot_rdq()` on a queue below it. A `wake`
row wakes a task one priority higher, which sleeps again, and ends when the
measured task runs again. `ready-suspend-resume` suspends and resumes the only
ready task of priority 14.

The main row is `ready-wake-low`. The other `ready-` rows are guard rows. Two
conditions were set for this trial: the `bss` of `task.c.obj` grows by at most 4
bytes in `minsizerel`, in place of the condition for the RAM, and the largest
count of the `timer-cost-max` and `mutex-cost` suites grows by at most 2 % in
`debug` and `minsizerel`.

| Row                               | `debug` avg | `relwithdebinfo` avg | `relwithdebinfo` di-max | `minsizerel` avg | `minsizerel` di-max |
| --------------------------------- | ----------- | -------------------- | ----------------------- | ---------------- | ------------------- |
| `ready-choose-high`               | 306 → 268   | 98 → 104             | 48 → 54                 | 102 → 104        | 52 → 54             |
| `ready-choose-low`                | 625 → 268   | 131 → 104            | 81 → 54                 | 157 → 104        | 107 → 54            |
| `ready-wake-high`                 | 1364 → 1392 | 501 → 546            | 57 → 84                 | 588 → 629        | 114 → 131           |
| `ready-wake-middle`               | 1712 → 1392 | 537 → 546            | 75 → 84                 | 648 → 629        | 144 → 131           |
| `ready-wake-low`                  | 2002 → 1392 | 567 → 546            | 90 → 84                 | 698 → 629        | 169 → 131           |
| `ready-suspend-resume`            | 716 → 715   | 218 → 255            | 53 → 75                 | 228 → 255        | 58 → 75             |
| `mtx-lock-ceiling`                | 806 → 882   | 217 → 243            | 144 → 170               | 224 → 250        | 147 → 173           |
| `mtx-unlock-ceiling`              | 798 → 807   | 219 → 248            | 156 → 185               | 225 → 248        | 163 → 186           |
| `timer-wait-longest-of-29`        | 1606 → 1576 | 561 → 598            | 105 → 127               | 659 → 687        | 135 → 151           |
| `timer-wait-release-middle-of-29` | 1425 → 1395 | 582 → 624            | 122 → 140               | 610 → 641        | 126 → 138           |

| Size in bytes         | `relwithdebinfo` | `minsizerel`  |
| --------------------- | ---------------- | ------------- |
| ROM (`text` + `data`) | 93389 → 92779    | 66299 → 67049 |
| RAM (`data` + `bss`)  | 119352           | 119348        |

| Largest count    | `debug`       | `minsizerel` |
| ---------------- | ------------- | ------------ |
| `timer-cost-max` | 12516 → 13342 | 4361 → 4714  |
| `mutex-cost`     | 24843 → 25421 | 6325 → 6558  |

Most of the other rows that wait, wake a task or change a priority grew too.

The change was rejected, and `kernel/` is without it. These conditions failed:

- 1: the main row fell by 4 % in `relwithdebinfo` and by 9.9 % in `minsizerel`.
- 2: `ready-wake-high` grew by 45 and 41 instructions, and
  `ready-suspend-resume` by 37 and 27. The choice at a high priority looked at
  few queues before, and the bits cost the same at every priority.
- 3: the longest section with interrupts disabled grew by up to 29 instructions
  in the calls that wait, wake a task or change a priority.
- 4: the ROM of `minsizerel` grew by more than 128 bytes.
- The largest counts of both suites grew by more than 2 %. Each wait that ends
  in the handler sets a bit.

The `bss` of `task.c.obj` met its condition: it grew by 4 bytes, from 5536 to
5540. The PC tests passed with the change. The QEMU tests of all presets were
not run, because the change was already rejected.

More priorities make the bitmap better. With `CFN_MAX_PRI` set to 33 and 64, in
`minsizerel`:

| `CFN_MAX_PRI` | `ready-choose-low` | `ready-wake-middle` | `ready-wake-low` |
| ------------- | ------------------ | ------------------- | ---------------- |
| 16            | 157 → 104          | 648 → 629           | 698 → 629        |
| 33            | 242 → 110          | 728 → 639           | 868 → 639        |
| 64            | 397 → 118          | 888 → 647           | 1178 → 655       |

The decision is for the default of 16. `ready-wake-high` and
`ready-suspend-resume` stay slower with any number of priorities.
