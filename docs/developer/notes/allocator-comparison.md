# Comparison of the methods for variable-size memory pools

How do the five methods of `TKM_MPL_ALLOCATOR` compare in time, code size and
memory? Best fit has the least code, and needs the smallest pool or one within 1
percentage point of it. Its time grows with the number of areas in the pool.
From about 25 to 40 areas on, a get of a small block and its release together
take fewer instructions with the other methods, whose time does not grow. This
note has the figures. How each method works is in
[memory-pools.md](../../kernel/behavior/memory-pools.md#methods-of-finding-free-memory).

## Summary

- An *area* is a block that is out, or one piece of free memory. With best fit,
  one more area adds about 7 instructions to `tk_get_mpl()` of a small block, and
  up to 9 to `tk_rel_mpl()`, in `minsizerel`. With 129 areas, `tk_get_mpl()` takes
  1068 instructions, and 971 of them with interrupts disabled. The release of the
  last block in the pool takes 1276, and 1203 of them with interrupts disabled.
- With the methods that keep lists (all others), `tk_get_mpl()` takes the same
  number of instructions with 9 and with 129 areas: 374 to 516 in `minsizerel`.
- In `minsizerel`, the code for the lists is 4 to 5 times as large as that of best
  fit: 1594 to 2066 bytes, not 398.
- `TKM_MPL_SYS_HEAP` needs nearly as small a pool as best fit. `TKM_MPL_TLSF`
  needs up to 21 percentage points more than best fit, `TKM_MPL_HALF_FIT` up to
  54 and `TKM_MPL_O1HEAP` up to 108.
- With `TKM_MPL_HALF_FIT` and `TKM_MPL_O1HEAP`, the largest block is about half
  of the pool. With `TKM_MPL_TLSF` it is 80% of a pool of 1024 bytes and 94% of
  one of 8192.
- These are instruction counts on QEMU, not times. See [Limits](#limits).

In the tables, the column names leave out `TKM_MPL_`.

## Instructions of one call

The suite `api-cost` sets up the same pool with every method: 4 or 64 free areas
of 48 bytes or more, each followed by a block that is out, and one large free
area at the end. That makes 9 or 129 areas. Each count is one call that returns
at once, without a waiting task. The number in brackets is the longest section
with interrupts disabled.

`minsizerel`:

| Call                         | Areas | `BEST_FIT`  | `HALF_FIT` | `TLSF`    | `O1HEAP`  | `SYS_HEAP` |
| ---------------------------- | ----- | ----------- | ---------- | --------- | --------- | ---------- |
| `tk_get_mpl()` of 24 bytes   | 9     | 228 (131)   | 411 (314)  | 374 (277) | 416 (319) | 393 (294)  |
| `tk_get_mpl()` of 24 bytes   | 129   | 1068 (971)  | 411 (314)  | 374 (277) | 416 (319) | 393 (294)  |
| `tk_get_mpl()` of 1000 bytes | 9     | 216 (119)   | 414 (317)  | 516 (419) | 419 (322) | 416 (317)  |
| `tk_get_mpl()` of 1000 bytes | 129   | 876 (779)   | 414 (317)  | 516 (419) | 419 (322) | 416 (317)  |
| `tk_rel_mpl()`, middle block | 9     | 179 (105)   | 371 (297)  | 334 (260) | 371 (297) | 371 (297)  |
| `tk_rel_mpl()`, middle block | 129   | 719 (645)   | 301 (227)  | 330 (256) | 301 (227) | 301 (227)  |
| `tk_rel_mpl()`, last block   | 9     | 196 (123)   | 373 (300)  | 382 (309) | 373 (300) | 373 (300)  |
| `tk_rel_mpl()`, last block   | 129   | 1276 (1203) | 373 (300)  | 382 (309) | 373 (300) | 373 (300)  |
| `tk_ref_mpl()`               | 9     | 192 (123)   | 129 (60)   | 165 (96)  | 129 (60)  | 142 (73)   |
| `tk_ref_mpl()`               | 129   | 1452 (1383) | 129 (60)   | 165 (96)  | 129 (60)  | 142 (73)   |

`relwithdebinfo`, without the sections with interrupts disabled:

| Call                         | Areas | `BEST_FIT` | `HALF_FIT` | `TLSF` | `O1HEAP` | `SYS_HEAP` |
| ---------------------------- | ----- | ---------- | ---------- | ------ | -------- | ---------- |
| `tk_get_mpl()` of 24 bytes   | 9     | 235        | 395        | 355    | 400      | 370        |
| `tk_get_mpl()` of 24 bytes   | 129   | 1135       | 395        | 355    | 400      | 370        |
| `tk_get_mpl()` of 1000 bytes | 9     | 219        | 396        | 493    | 401      | 393        |
| `tk_get_mpl()` of 1000 bytes | 129   | 879        | 396        | 493    | 401      | 393        |
| `tk_rel_mpl()`, middle block | 9     | 165        | 315        | 276    | 315      | 315        |
| `tk_rel_mpl()`, middle block | 129   | 705        | 247        | 274    | 247      | 247        |
| `tk_rel_mpl()`, last block   | 9     | 182        | 316        | 323    | 316      | 316        |
| `tk_rel_mpl()`, last block   | 129   | 1262       | 316        | 323    | 316      | 316        |
| `tk_ref_mpl()`               | 9     | 183        | 117        | 153    | 117      | 130        |
| `tk_ref_mpl()`               | 129   | 1443       | 117        | 153    | 117      | 130        |

- With best fit, one more area adds 7 instructions to the get of 24 bytes, 5.5 to
  the get of 1000 bytes and 10.5 to `tk_ref_mpl()`. It adds 4.5 to `tk_rel_mpl()`
  of a block in the middle of the pool and 9 to that of the last block, because
  the walk ends at the block. These are the differences of the two counts divided
  by 120 areas, in `minsizerel`.
- With lists, the release of the middle block takes fewer instructions in the pool
  of 129 areas. This is not the number of areas: the two free areas that join the
  block are the first ones of their list in the pool of 9 areas, and the first
  area of a list takes more instructions to remove. The areas that join the last
  block come first in their lists in both pools, and the counts are the same.
- `TKM_MPL_TLSF` takes longer for the get of 1000 bytes than for that of 24. The
  list of a size of 64 bytes or more takes more instructions to work out, and the
  free area is in a list of another power of 2.
- `TKM_MPL_SYS_HEAP` can look at 3 areas that do not fit before it looks where
  `TKM_MPL_HALF_FIT` does. That does not happen in these pools, so the counts do
  not have its cost. With this method, `tk_get_mpl()` also looks at the wait
  queue once more.

### From how many areas on the lists are faster

This is the number of areas at which a get and the release of the middle block
together take as many instructions as with best fit, if the count of best fit
grows evenly between the two pools. Where there are two numbers, the first one is
for the release in the pool of 129 areas, and the second for the one in the pool
of 9.

| Method     | 24 bytes, `minsizerel` | 1000 bytes, `minsizerel` | 24 bytes, `relwithdebinfo` | 1000 bytes, `relwithdebinfo` |
| ---------- | ---------------------- | ------------------------ | -------------------------- | ---------------------------- |
| `HALF_FIT` | 36 to 42               | 41 to 48                 | 29 to 35                   | 35 to 42                     |
| `TLSF`     | 35                     | 54                       | 28                         | 47 to 48                     |
| `O1HEAP`   | 36 to 42               | 42 to 48                 | 30 to 35                   | 35 to 42                     |
| `SYS_HEAP` | 34 to 40               | 41 to 48                 | 27 to 33                   | 35 to 41                     |

With the release of the last block, the lists are faster from fewer areas on. For
24 bytes, that is from 30 to 32 in `minsizerel`, and from 25 to 27 in
`relwithdebinfo`.

## Code, records and sizes

The code is the `text` of `mpl_best_fit.c` or `mpl_class_fit.c`, whichever the
method uses. The rest of the pool code, `variable_memory_pool.c`, has 3786 bytes
in `minsizerel` and 4714 in `relwithdebinfo` with every method but
`TKM_MPL_SYS_HEAP`, which adds 16 and 12 bytes. The control block of a pool has
the same size with every method.

| Bytes                           | `BEST_FIT` | `HALF_FIT` | `TLSF` | `O1HEAP` | `SYS_HEAP` |
| ------------------------------- | ---------- | ---------- | ------ | -------- | ---------- |
| Code in `minsizerel`            | 398        | 1610       | 2066   | 1732     | 1594       |
| Code in `relwithdebinfo`        | 412        | 2284       | 2924   | 2416     | 2252       |
| Least `mplsz`                   | 16         | 48         | 88     | 48       | 48         |
| Records for `mplsz` 1024        | 0          | 56         | 192    | 56       | 56         |
| Records for `mplsz` 8192        | 0          | 64         | 296    | 64       | 64         |
| Records for `mplsz` 65536       | 0          | 80         | 392    | 80       | 80         |
| Largest block for `mplsz` 1024  | 1016       | 504        | 824    | 504      | 960        |
| Largest block for `mplsz` 8192  | 8184       | 4088       | 7672   | 4088     | 8120       |
| Largest block for `mplsz` 65536 | 65528      | 32760      | 61432  | 32760    | 65448      |

The records are bytes of the buffer that no block can use. Every block takes 8
bytes more for its header, with every method.

## Pool size that a series of calls needs

The program `mpl_usage.c` runs 20000 calls that get and release up to 48 blocks
at random, in ten runs for each pattern of sizes. It looks for the smallest pool
in which no call fails, to within 64 bytes. The table has the size of that pool
as a percentage of the bytes that the blocks held at the peak: the mean of the
ten runs, with the largest one in brackets. The peak is the mean of the ten runs
too.

| Sizes in bytes          | Peak in bytes | `BEST_FIT` | `HALF_FIT` | `TLSF`    | `O1HEAP`  | `SYS_HEAP` |
| ----------------------- | ------------- | ---------- | ---------- | --------- | --------- | ---------- |
| Any size from 8 to 128  | 2817          | 127 (134)  | 149 (156)  | 137 (139) | 166 (174) | 130 (134)  |
| Messages                | 11654         | 120 (130)  | 146 (166)  | 135 (150) | 157 (172) | 125 (144)  |
| Powers of 2             | 16589         | 111 (114)  | 162 (173)  | 132 (141) | 219 (230) | 113 (118)  |
| Powers of 2 less 8      | 16342         | 112 (119)  | 111 (119)  | 114 (120) | 111 (119) | 111 (119)  |
| Any size from 8 to 2048 | 42988         | 114 (120)  | 134 (144)  | 116 (125) | 143 (158) | 116 (125)  |
| Always 48               | 1747          | 119 (119)  | 173 (181)  | 130 (133) | 137 (137) | 122 (123)  |

- Messages: 80% of the blocks have 16 to 64 bytes, 15% have 256 to 600, and 5%
  have 1536.
- Powers of 2: 32, 64, 128, 256, 512 or 1024 bytes. With the header, such a block
  is just longer than a power of 2. So `TKM_MPL_O1HEAP` takes twice the size for
  it, and a search of `TKM_MPL_HALF_FIT` passes over the areas between that size
  and the next power of 2.
- Powers of 2 less 8: 24, 56, 120, 248, 504 or 1016 bytes. With the header, such a
  block is exactly a power of 2, and all methods need about the same pool.
- The records are part of the pool. For the pattern with the smallest peak, 1747
  bytes, those of `TKM_MPL_TLSF` are about a tenth of the pool.

## Limits

- Instructions are not time. QEMU does not count the time of a cache miss or of
  slow memory. A walk over many areas reads memory all over the pool, so on
  hardware it can take longer than its count suggests.
- The counts are for one layout of the pool each. They are no worst case. With
  lists, a call does a fixed number of steps at most, but not every call takes
  the longest way.
- The target is `rv32imac`, which has no instruction that counts zero bits. The
  methods with lists do that in software. They could take fewer instructions on a
  core with the Zbb extension. That was not measured.
- The needed pool depends on the sizes and the order of the calls. Six patterns
  with up to 48 blocks are a hint and no promise. Measure your own application
  with `frsz` and `maxsz` of `tk_ref_mpl()`.
- The search for the smallest pool halves the range. It takes for granted that a
  series that works in one pool works in every larger one. Fragmentation can
  break that rule, so a smaller pool than the one in the table can also work.

## How to repeat the measurements

The counts were measured with clang 20.1.7 and QEMU 11.1.0 (`virt`, RV32,
`-icount shift=5`). The same compiler and the same preset give the same counts.

Put a `tsukumo_config.h` with the method in a directory of its own, and name the
directory with its absolute path:

```sh
mkdir -p build/config-tlsf
echo '#define TKM_MPL_ALLOCATOR TKM_MPL_TLSF' > build/config-tlsf/tsukumo_config.h
cmake --preset minsizerel -B build/minsizerel-tlsf \
  -DTSUKUMO_CONFIG_DIR="$PWD/build/config-tlsf"
cmake --build build/minsizerel-tlsf --target tsukumo-core-test-api-cost.elf
ctest --test-dir build/minsizerel-tlsf -V -R '^qemu-api-cost$'
```

The rows are `pool-get-small`, `pool-get-large`, `pool-rel`, `pool-rel-last` and
`pool-ref`, each with the number of small free areas. For the sections with interrupts disabled,
see [the api-cost suite](run-qemu.md#the-api-cost-suite).

The needed pools come from a program for the PC, which prints all methods:

```sh
cmake --preset host
cmake --build build/host --target mpl-usage
```
