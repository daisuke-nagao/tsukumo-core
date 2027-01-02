# Choosing how memory pools find free memory

`TKM_MPL_ALLOCATOR` selects the method by which the variable-size memory pools
(`tk_cre_mpl()`) and `Kmalloc()` find free memory. This page helps you to choose
one of its five values. You need no knowledge of memory allocators.

**If you are not sure, keep the default, `TKM_MPL_BEST_FIT`.** Change it only if
a question below gives you a reason. One method serves all variable-size pools of
the system, so a yes must be true for every one of them.

## Choose a method

If all blocks of a pool have the same size, use a
[fixed-size memory pool](behavior/memory-pools.md#creating-deleting-and-referring-to-fixed-size-memory-pools)
(`tk_cre_mpf()`) for them, and not a variable-size one. The time of a get or a
release does not depend on the number of blocks, and the blocks have no headers:
the pool is as large as its blocks together.

For the variable-size pools, take the first row that you answer with yes. An
*area* is a part of the pool: each block that a task holds is one, and so is each
piece of free memory. While tasks hold n blocks of a pool, it has at most
2 × n + 1 areas, because free pieces next to each other are joined.

The sizes on this page are those that a task asks a pool for. `Kmalloc()`,
`Kcalloc()` and `Krealloc()` ask their pool for 8 bytes more than they are called
with, for a header of their own. For them, add 8 bytes to each size first.

| Question                                                                                                                                                    | If yes                                                                                                                                                                                                             |
| ----------------------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| Does every pool have at most about 30 areas at a time? That is always so with up to 15 blocks.                                                              | `TKM_MPL_BEST_FIT` (default). Up to about there, a get and its release together take the fewest instructions with it. It also has the least code.                                                                  |
| Is it acceptable that the time of a call, and the time it keeps interrupts disabled, grow with the number of areas?                                         | `TKM_MPL_BEST_FIT` (default). It needed the least memory in five of the six measured patterns, and 1% more than the least in the sixth.                                                                            |
| Does your program ask only for blocks of 24, 56, 120, 248 and so on, each a power of 2 less 8? Answer no if you would have to round your sizes up to these. | `TKM_MPL_HALF_FIT`. For these sizes, it needs as little memory as best fit.                                                                                                                                        |
| Is memory so short that you accept this: a request can fail or wait although one free piece is large enough for it, and you cannot tell in advance when?    | `TKM_MPL_SYS_HEAP`. Of the methods whose time does not grow, none needed less memory in any of the six measured patterns.                                                                                          |
| Do you want to work out by hand what each block takes, and can each pool be more than twice as large as its blocks together?                                | `TKM_MPL_O1HEAP`. A block and its header together take a power of 2.                                                                                                                                               |
| None of these                                                                                                                                               | `TKM_MPL_TLSF`. It is made for blocks of many sizes. It finds every free piece that is at least an eighth larger than the block and its header together, and can pass over a smaller one, even one that just fits. |

With the methods of the last four rows, the time of a call does not depend on the
number of areas. With every method, a call that gives memory to waiting tasks
takes longer for each of them.

## Compare the methods

The numbers come from the
[measurement record](../developer/notes/allocator-comparison.md), which also says
what they leave out. The column names leave out `TKM_MPL_`.

|                                                                                  | `BEST_FIT`           | `HALF_FIT`                                            | `TLSF`        | `O1HEAP`      | `SYS_HEAP`    |
| -------------------------------------------------------------------------------- | -------------------- | ----------------------------------------------------- | ------------- | ------------- | ------------- |
| Time of a get or a release                                                       | Grows with the areas | Does not grow                                         | Does not grow | Does not grow | Does not grow |
| Instructions, get of 24 bytes, 9 areas                                           | 228                  | 411                                                   | 374           | 416           | 393           |
| Instructions, get of 24 bytes, 129 areas                                         | 1068                 | 411                                                   | 374           | 416           | 393           |
| Instructions, get of 1000 bytes, 9 areas                                         | 216                  | 414                                                   | 516           | 419           | 416           |
| Instructions, get of 1000 bytes, 129 areas                                       | 876                  | 414                                                   | 516           | 419           | 416           |
| Instructions, release of a block in the middle, 9 areas                          | 179                  | 371                                                   | 334           | 371           | 371           |
| Instructions, release of a block in the middle, 129 areas                        | 719                  | 301                                                   | 330           | 301           | 301           |
| Instructions, release of the last block, 9 areas                                 | 196                  | 373                                                   | 382           | 373           | 373           |
| Instructions, release of the last block, 129 areas                               | 1276                 | 373                                                   | 382           | 373           | 373           |
| Instructions, longest section with interrupts disabled in these calls, 9 areas   | 131                  | 317                                                   | 419           | 322           | 317           |
| Instructions, longest section with interrupts disabled in these calls, 129 areas | 1203                 | 317                                                   | 419           | 322           | 317           |
| Code in bytes                                                                    | 398                  | 1610                                                  | 2066          | 1732          | 1594          |
| Bytes that the pool keeps for itself, of 1024, 8192 or 65536                     | 0, 0, 0              | 56, 64, 80                                            | 192, 296, 392 | 56, 64, 80    | 56, 64, 80    |
| Smallest pool in bytes                                                           | 16                   | 48                                                    | 88            | 48            | 48            |
| Largest block in a pool of 1024 bytes                                            | 1016                 | 504                                                   | 824           | 504           | 960           |
| Largest block in a pool of 8192 bytes                                            | 8184                 | 4088                                                  | 7672          | 4088          | 8120          |
| Largest block in a pool of 65536 bytes                                           | 65528                | 32760                                                 | 61432         | 32760         | 65448         |
| Pool size that was needed, in % of the bytes asked for: mean of each pattern     | 111 to 127           | 111 to 173                                            | 114 to 137    | 111 to 219    | 111 to 130    |
| The same, largest single run                                                     | 134                  | 181                                                   | 150           | 230           | 144           |
| Release of an address that starts no block                                       | Always refused       | Refused, unless the bytes around it look like headers | As `HALF_FIT` | As `HALF_FIT` | As `HALF_FIT` |

- The methods other than `TKM_MPL_BEST_FIT` keep lists of their free areas. This
  page calls them the methods with lists.
- With lists, the release of a block in the middle takes more instructions in the
  pool of 9 areas than in the one of 129. That does not come from the number of
  areas. The measurement record says why.
- The instructions and the code are for RV32 in the preset `minsizerel`. An
  instruction count is not a time: on hardware with slow memory, a walk over many
  areas can take longer than its count suggests.
- The methods with lists keep records at the start of the pool. Those bytes are
  not there for blocks. With every method, each block also takes 8 bytes for its
  header.
- The needed pool sizes come from six patterns of random gets and releases. They
  are a hint for a first size, and no promise.
- A pool that takes an address that starts no block is damaged from then on. See
  [releasing a block](behavior/memory-pools.md#releasing-a-variable-size-block).

## The methods one by one

### `TKM_MPL_BEST_FIT`

A call walks all areas of the pool and takes the smallest free one that holds
the block. The pool has no records.

- Strong: the least code, little memory, and blocks of up to the pool size less
  8. It finds a free piece whenever one is large enough.
- Weak: the time and the interrupt-disabled time grow with the number of areas.
  When a waiting task times out, the timer interrupt can do such a walk too.
- Good for: pools with few areas, and blocks that tasks get at the start and
  keep.
- Bad for: a pool with hundreds of small blocks in a system that must respond to
  interrupts quickly.

### `TKM_MPL_HALF_FIT`

The pool keeps its free areas in lists, one for each power of 2. A request goes
straight to the first list in which every area is large enough. It never looks
at the list before that one, which can also have areas that are large enough.

- Strong: the time does not depend on the number of areas. For blocks of a power
  of 2 less 8 bytes, no free piece that is large enough is passed over.
- Weak: it can pass over a free piece of nearly twice the size that the block and
  its header need. The largest block is 8 bytes less than the largest power of 2
  that fits behind the records. That is about half of a pool whose size is a power
  of 2.
- Good for: programs that ask only for such sizes. Do not round other sizes up to
  them: the blocks would then take as much memory as with `TKM_MPL_O1HEAP`.
- Bad for: blocks of any other sizes, above all large ones.

### `TKM_MPL_TLSF`

It works as `TKM_MPL_HALF_FIT`, but has 8 lists for each power of 2. So the sizes
in one list differ by an eighth at most. For a block of up to 120 bytes, it finds
every free piece that is large enough, but for a larger block it can pass over
one that just fits.

- Strong: the time does not depend on the number of areas, and one block can take
  80% of a pool of 1024 bytes and 94% of one of 8192.
- Weak: the most code, and the most records in each pool.
- Good for: blocks of many different sizes, and large blocks together with small
  ones.
- Bad for: pools of a few hundred bytes, of which the records take a large part.

### `TKM_MPL_O1HEAP`

It works as `TKM_MPL_HALF_FIT`, but a block and its header together take a power
of 2: a block of 48 bytes takes 64, and one of 64 bytes takes 128. If a free piece
is only 8 bytes larger than that, the block takes all of it. Every free piece that
is large enough for the power of 2 is found.

- Strong: the time does not depend on the number of areas, and there are only few
  sizes to plan with.
- Weak: it needs the most memory. Blocks of exactly a power of 2 take twice their
  size.
- Good for: a pool with memory to spare, whose use you work out by hand.
- Bad for: a device that is short of memory.

### `TKM_MPL_SYS_HEAP`

It works as `TKM_MPL_HALF_FIT`, but first looks at up to 3 areas of the list
before, whose areas can be too small. It takes the first of them that is large
enough.

- Strong: the time does not depend on the number of areas, the pool can be nearly
  as small as with best fit, and one block can take nearly the whole pool.
- Weak: if the area that fits is not among the 3, the call does not find it.
  Which ones it looks at depends on the order in which blocks came back. So the
  same request can work once and fail another time, with the same blocks out.
- Good for: a pool with little memory to spare, in a program that can handle a
  failed request.
- Bad for: a request that you must be sure of in advance.

## Change the method

1. Put the method into the `tsukumo_config.h` of your project:

   ```c
   #define TKM_MPL_ALLOCATOR TKM_MPL_TLSF
   ```

   [The configuration](../developer/library-structure.md#the-configuration) says
   where that file goes. The setting holds for all variable-size pools and for
   `Kmalloc()`.

2. Check your sizes. `TKM_MPL_BEST_FIT` accepts some that other methods refuse:

   | Size                                                               | What happens                                                  |
   | ------------------------------------------------------------------ | ------------------------------------------------------------- |
   | A pool of less than 48 bytes, or 88 with `TKM_MPL_TLSF`            | `tk_cre_mpl()` returns `E_PAR`.                               |
   | A block above the largest block of the pool                        | `tk_get_mpl()` returns `E_PAR`, and `Kmalloc()` returns NULL. |
   | `TKM_KMALLOC_SIZE`, the size of the pool of `Kmalloc()`, below 128 | The kernel does not compile.                                  |

3. Choose the first size of each pool. For the blocks that are out when your
   program needs the most memory, work out two sizes and take the larger one:

   - The sum of the sizes that your program asks for, times the largest single run
     of the table above. For 5000 bytes with `TKM_MPL_TLSF`, that is 150%, so
     5000 × 1.5 = 7500 bytes. If all sizes are a power of 2 less 8, take 1.2 with
     every method.
   - The memory that the blocks take. Add 8 bytes to each size, and round it up to
     a multiple of 8, or to a power of 2 with `TKM_MPL_O1HEAP`. To the sum, add
     the bytes that the pool keeps for itself. No smaller pool can hold the
     blocks. This can be the larger size if many blocks are small.

   Round the result up to a multiple of 8, here 7504. If tasks get all blocks at
   the start and keep them, the second size is all that `TKM_MPL_BEST_FIT` needs.

   The largest block of the pool must not be smaller than the largest block that
   your program asks for. `maxsz` of the next step shows it while the pool is new.
   If it is too small, make the pool larger.

4. Run your program, and call `tk_ref_mpl()` where the most blocks are out:

   ```c
   T_RMPL rmpl;
   if (tk_ref_mpl(mplid, &rmpl) == E_OK) {
     /* rmpl.frsz:  the free bytes of the pool, in all pieces together */
     /* rmpl.maxsz: the largest block that tk_get_mpl() gives now */
   }
   ```

   In a new pool of 8192 bytes with `TKM_MPL_TLSF`, `frsz` is 7888 and `maxsz` is
   7672. If `maxsz` is always much larger than the next block that a task asks
   for, try a smaller pool.

`maxsz` decides, and not `frsz`. The free bytes can lie in many small pieces, and
then a request waits although `frsz` is larger. With the methods other than
`TKM_MPL_BEST_FIT`, a request can also wait although one free piece is large
enough for it:

- `TKM_MPL_TLSF`: a piece that just fits, or is only a little larger.
- `TKM_MPL_HALF_FIT` and `TKM_MPL_O1HEAP`: a piece that just fits, or is up to
  nearly twice the size.
- `TKM_MPL_SYS_HEAP`: such a piece too, but only if the 3 pieces that the call
  looks at first are all too small.

With `TKM_MPL_TLSF` and `TKM_MPL_HALF_FIT`, such a piece can be a block of the same
size that came back. For example, a block of 2000 bytes comes back and lies alone
between blocks in use. The next request for 2000 bytes does not find it.

## What stays the same with every method

- The address of a block is a multiple of 8.
- Tasks wait in the same order, and the first one has the first claim on memory.
- Free pieces next to each other are joined at once. When all blocks are back, the
  pool is one free piece again and gives its largest block.
- `tk_get_mpl()` gives a block of `maxsz` bytes, as long as no task waits and no
  other call comes between.

## Where the names come from

The methods with lists are named after published work. Each one finds memory in a
similar way, but was written for this kernel and contains no code of another
project. So the licenses below do not apply to this kernel. Do not expect the
speed, the limits or the behavior of another implementation with the same name.
All numbers on this page are those of this kernel.

| Method             | Named after                                                                                                                                                                                | License of that code                                              |
| ------------------ | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ | ----------------------------------------------------------------- |
| `TKM_MPL_HALF_FIT` | Half-Fit: T. Ogasawara, ["An algorithm with constant execution time for dynamic storage allocation"](https://doi.org/10.1109/RTCSA.1995.528746), RTCSA 1995, pages 21 to 25                | Only a paper is named here                                        |
| `TKM_MPL_TLSF`     | TLSF: M. Masmano, I. Ripoll, A. Crespo and J. Real, ["TLSF: a new dynamic memory allocator for real-time systems"](https://doi.org/10.1109/EMRTS.2004.1311009), ECRTS 2004, pages 79 to 88 | GPL 2.0 or LGPL 2.1, for the version 2.4.6 that is compared below |
| `TKM_MPL_O1HEAP`   | [o1heap](https://github.com/pavel-kirienko/o1heap) by Pavel Kirienko, which its README calls a modified Half-Fit                                                                           | MIT                                                               |
| `TKM_MPL_SYS_HEAP` | [`sys_heap`](https://docs.zephyrproject.org/latest/kernel/memory_management/heap.html), the heap of the Zephyr RTOS                                                                        | Apache 2.0                                                        |

What is the same, and what differs:

- **Half-Fit**: `TKM_MPL_HALF_FIT` chooses the list as a
  [course project of the University of Waterloo](https://ece.uwaterloo.ca/~dwharder/icsrts/Projects/2/)
  describes it for Half-Fit. It has not been compared with the paper.
- **TLSF**, compared with the paper, and with version 2.4.6 of the code by Miguel
  Masmano Tello, of which [ros2/tlsf](https://github.com/ros2/tlsf) has a copy. All
  three take the first piece of the first list that has pieces which are all large
  enough. So all three can pass over a piece in the list before that is large
  enough too. The number of lists for each power of 2 differs: the paper lets the
  user choose it and calls 16 or 32 reasonable, that code has 32, and this kernel
  has 8. So that code finds every piece that is 1/32 larger than needed, and this
  kernel every one that is 1/8 larger. In return, this kernel keeps fewer records:
  296 bytes in a pool of 8192 bytes, where 32 lists would take more than 1024 by
  the formula of the paper. That code also gives a block of 128 bytes or more the
  rounded size with which it searches. This kernel rounds the size of a block only
  up to a multiple of 8.
- **o1heap**, compared with version 3. Both round a block and its header together
  up to a power of 2, and both then choose a piece as Half-Fit does. On a 64-bit
  CPU, the header has 16 bytes there, and 8 here. There, the behavior is undefined
  if a program releases an address that starts no block. This kernel refuses it
  unless the bytes around it look like headers.
- **`sys_heap`**, compared with Zephyr 4.4.0. Both look at up to 3 pieces that can
  be too small before they go to the next lists. Zephyr can change that number with
  `CONFIG_SYS_HEAP_ALLOC_LOOPS`. Its next call goes on behind the pieces that were
  too small, so the same request can work when it is repeated. In this kernel, each
  call looks at the same 3 until the list changes. The header always has 8 bytes
  here. In Zephyr, it has 4 on a 32-bit CPU if the heap is smaller than 256 KiB and
  the configuration does not ask for 8.

## Read more

- [Memory pools](behavior/memory-pools.md#methods-of-finding-free-memory): which
  memory a call takes, and how the pool uses its buffer.
- [System memory allocation](behavior/system-memory-allocation.md): `Kmalloc()`.
- [Measurement record](../developer/notes/allocator-comparison.md): how the
  numbers were measured, and how to repeat that.
