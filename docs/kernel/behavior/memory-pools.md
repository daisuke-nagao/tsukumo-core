# Memory pools

This page tells you what the calls of fixed-size and variable-size memory pools
check, return and do, and in which order waiting tasks get memory.

## Creating, deleting and referring to fixed-size memory pools

### Creating a fixed-size pool

`tk_cre_mpf` makes a pool of `mpfcnt` blocks of `blfsz` bytes in the buffer at
`bufptr`, which you own. It checks, in this order:

1. The packet is NULL: `E_PAR`.
2. The attributes: `E_RSATR`.
3. `TA_USERBUF`: `E_NOSPT`.
4. The size and address of the pool: `E_PAR`.
5. The context is an ISR: `E_CTX`.
6. The number of pools: `E_LIMIT`.

The call needs `TA_USERBUF`, because the kernel cannot allocate a buffer. It
accepts `TA_TFIFO`, `TA_TPRI`, `TA_NODISWAI` (see
[disabling waits](tasks.md#disabling-waits-with-tk_dis_wai)) and `TA_RNG0` to
`TA_RNG3`, which it treats alike because the kernel has one protection level.
`TA_DSNAME` is `E_RSATR` without
[object names](debugger-support.md#td_ref_dsname-and-td_set_dsname).

The call returns `E_PAR` unless the pool meets all of these rules:

- `mpfcnt` and `blfsz` are at least 1.
- `bufptr` is not NULL.
- `bufptr` and `blfsz` are multiples of the size of a pointer (4 bytes on RV32, 8
  on RV64), because the pool keeps the link of its list of free blocks at the
  start of each free block.
- The pool is at most `INT_MAX` bytes long.
- Its end, `bufptr + mpfcnt * blfsz`, is not above the highest address
  (0xFFFFFFFF on RV32, 0xFFFFFFFFFFFFFFFF on RV64).

Creation does not touch the buffer.

### Referring to a fixed-size pool

`tk_ref_mpf` checks, in this order:

1. The ID: `E_ID`.
2. The packet is NULL: `E_PAR`.
3. The context is an ISR: `E_CTX`.
4. The pool does not exist: `E_NOEXS`.

A refusal writes nothing into the packet. The call writes a `T_RMPF`:

| Field    | Meaning                                                                     |
| -------- | --------------------------------------------------------------------------- |
| `exinf`  | As given to `tk_cre_mpf`.                                                   |
| `wtsk`   | The first task in the wait queue, which the next `tk_rel_mpf` serves, or 0. |
| `frbcnt` | The number of free blocks.                                                  |

At least one of `wtsk` and `frbcnt` is 0.

### Deleting a fixed-size pool

`tk_del_mpf` checks, in this order:

1. The ID: `E_ID`.
2. The context is an ISR: `E_CTX`.
3. The pool does not exist: `E_NOEXS`.

Every task that waits for a block ends its wait with `E_DLT`, and the call asks
for a task switch when a released task outranks the caller. The buffer is yours
again. The pool does not track the blocks that tasks hold, so you need not
return them first. The time with interrupts disabled grows with the number of
waiting tasks, at most `CFN_MAX_TSKID`.

The control block goes back to the free list, so a later `tk_cre_mpf` can return
the same ID. Until then, a call that names it returns `E_NOEXS`. The kernel does
not promise the order in which IDs come back.

### Contexts

`tk_cre_mpf`, `tk_ref_mpf` and `tk_del_mpf` do not wait. A task may call them
with interrupts disabled, and interrupts stay as they were. The start-up code
before the first task may call `tk_ref_mpf`.

The specification marks the task-independent portion × for all five pool calls.
This kernel returns `E_CTX` to an ISR after the argument checks, as it does for
message buffers and mutexes.

### Tests

| Tests                                     | What they cover                                                                                                                                                                                |
| ----------------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `test/host/test_fixed_memory_pool.c` (PC) | The order of the checks of each call in each context, the attributes, the sizes and addresses that the pool takes or refuses, the control blocks and their IDs, and what `tk_ref_mpf` reports. |
| `fixed-memory-pool` QEMU suite            | The sizes and addresses on the target, and the calls of a task with interrupts disabled.                                                                                                       |

## Getting and releasing fixed-size memory blocks

### Getting a fixed-size block

`tk_get_mpf` checks, in this order:

1. The ID: `E_ID`.
2. `p_blf` is NULL, or the time limit is below `TMO_FEVR`: `E_PAR`.
3. The context is an ISR, a task with interrupts or dispatch disabled, or
   start-up code before the first task: `E_CTX`.
4. The pool does not exist: `E_NOEXS`.
5. The task banned `TTW_MPF`: `E_DISWAI`, unless the pool was made with
   `TA_NODISWAI` (see
   [disabling waits](tasks.md#disabling-waits-with-tk_dis_wai)).

The specification lists `E_PAR` only for the time limit. The kernel refuses a
NULL `p_blf` too, which the call would write through. A refusal changes nothing
and writes nothing into `*p_blf`.

A pool with a free block gives one at once, also for `TMO_POL`: the call writes
the start address of the block into `*p_blf` and returns `E_OK`. The block is
not cleared. The kernel does not promise which free block comes first.

### Waiting for a fixed-size block

When no block is free, `TMO_POL` returns `E_TMOUT`. Any other limit makes the
task wait in the queue of the pool: by arrival for `TA_TFIFO`, and by priority
for `TA_TPRI`, behind the tasks of its own priority.

The wait ends in one of these ways:

| Cause                         | Result     |
| ----------------------------- | ---------- |
| Another task returns a block  | `E_OK`     |
| The limit passes              | `E_TMOUT`  |
| `tk_rel_wai`                  | `E_RLWAI`  |
| `tk_dis_wai`                  | `E_DISWAI` |
| `tk_del_mpf` deletes the pool | `E_DLT`    |

The call writes `*p_blf` only when it returns `E_OK`. While the task waits,
`tk_ref_tsk` reports `TTW_MPF` in `tskwait` and the ID of the pool in `wid`.

### Releasing a fixed-size block

`tk_rel_mpf` checks, in this order:

1. The ID: `E_ID`.
2. The block address is NULL: `E_PAR`.
3. The context is an ISR: `E_CTX`.
4. The pool does not exist: `E_NOEXS`.
5. `blf` is not the start of a block that the pool has handed out: `E_PAR`.

A refusal changes nothing. The specification leaves it to the implementation
whether to detect a block that does not belong to the pool.

The kernel does not detect a block that a task returns twice, and the pool would
hand it out twice. A task must not use a block after it returns it. The pool
keeps a link at the start of the block while it is free.

`tk_rel_mpf` does not wait, so a task may call it with interrupts disabled, and
interrupts stay as they were.

### Serving a waiting task from a fixed-size pool

While tasks wait for a block, the pool has none free. `tk_rel_mpf` therefore
gives the block to the first waiter: it writes the address into the `*p_blf` of
that task and ends its wait with `E_OK`. The block never counts as free.

The task becomes ready, and runs before the call returns if it outranks the
caller. A task that waits and is also suspended (`TTS_WAS`) becomes suspended
(`TTS_SUS`) and keeps the block.

With no waiter the block is free again, and `frbcnt` grows by 1.

### Tests

- `test/host/test_fixed_memory_pool.c` (PC):
  - the order of the checks
  - that every block comes out once and inside the buffer
  - the poll
  - the end of a wait by time-out, `tk_rel_wai` and `tk_del_mpf`
  - the queue order under each attribute
  - the hand-over of a returned block to the first waiter, also one that is
    suspended
  - a refused block
  - the queue checks of `host_check_kernel_queues`
- `test/host/test_object_id.c`: the range of the IDs.
- `test/host/test_wait_disable.c`: the ban of `TTW_MPF`.
- `test/host/test_task_terminate.c`: the end of a waiting task by `tk_ter_tsk`.
- `fixed-memory-pool` QEMU suite: the block, `E_TMOUT`, `E_RLWAI` and `E_DLT`
  that a woken task gets back, with `*p_blf` left alone when no block comes, and
  the refusal with interrupts disabled.
- `wait-disable` QEMU suite: the `E_DISWAI`.

## Creating, deleting and referring to variable-size memory pools

### Creating a variable-size pool

`tk_cre_mpl` makes a pool of `mplsz` bytes in the buffer at `bufptr`, which you
own. It checks, in this order:

1. The packet is NULL: `E_PAR`.
2. The attributes: `E_RSATR`.
3. `TA_USERBUF`: `E_NOSPT`.
4. The size and address of the pool: `E_PAR`.
5. The context is an ISR: `E_CTX`.
6. The number of pools: `E_LIMIT`.

The call needs `TA_USERBUF`, because the kernel cannot allocate a buffer. It
accepts `TA_TFIFO`, `TA_TPRI`, `TA_NODISWAI` (see
[disabling waits](tasks.md#disabling-waits-with-tk_dis_wai)) and `TA_RNG0` to
`TA_RNG3`, which it treats alike because the kernel has one protection level.
`TA_DSNAME` is `E_RSATR` without
[object names](debugger-support.md#td_ref_dsname-and-td_set_dsname).

The call returns `E_PAR` unless the pool meets all of these rules:

- `mplsz` is a multiple of 8 and not below the least size of the
  [method](#methods-of-finding-free-memory).
- `bufptr` is not NULL and is a multiple of 8.
- Its end, `bufptr + mplsz`, is not above the highest address (0xFFFFFFFF on
  RV32, 0xFFFFFFFFFFFFFFFF on RV64).

### Methods of finding free memory

`TKM_MPL_ALLOCATOR` in `tsukumo_config.h` selects how the pools find free memory
(see [library structure](../../developer/library-structure.md#how-a-variable-size-memory-pool-finds-free-memory)).
One method serves every variable-size pool of the system.
[Choosing how memory pools find free memory](../memory-allocators.md) helps you
to decide which one. The checks, the wait queue, the alignment of the blocks and
the merging of free areas are the same with each method. What differs is how the
pool keeps its free areas, and so how long a call takes:

| `TKM_MPL_ALLOCATOR`          | Free areas                                                                                | Time of a call                              |
| ---------------------------- | ----------------------------------------------------------------------------------------- | ------------------------------------------- |
| `TKM_MPL_BEST_FIT` (default) | No lists: a call walks all areas.                                                         | Grows with the number of areas in the pool. |
| `TKM_MPL_HALF_FIT`           | Lists by size, one for each power of 2.                                                   | Does not depend on the number of areas.     |
| `TKM_MPL_TLSF`               | Lists by size, 8 for each power of 2.                                                     | Does not depend on the number of areas.     |
| `TKM_MPL_O1HEAP`             | Lists as with `TKM_MPL_HALF_FIT`. Sizes are rounded up to a power of 2.                   | Does not depend on the number of areas.     |
| `TKM_MPL_SYS_HEAP`           | Lists as with `TKM_MPL_HALF_FIT`. A call tries a few areas that could be too small first. | Does not depend on the number of areas.     |

The sizes of a pool differ too:

| `TKM_MPL_ALLOCATOR`          | Least `mplsz` | Records for `mplsz` 1024 and 8192 | Largest block for `mplsz` 1024 and 8192 |
| ---------------------------- | ------------- | --------------------------------- | --------------------------------------- |
| `TKM_MPL_BEST_FIT` (default) | 16            | None                              | 1016 and 8184                           |
| `TKM_MPL_HALF_FIT`           | 48            | 56 and 64                         | 504 and 4088                            |
| `TKM_MPL_TLSF`               | 88            | 192 and 296                       | 824 and 7672                            |
| `TKM_MPL_O1HEAP`             | 48            | 56 and 64                         | 504 and 4088                            |
| `TKM_MPL_SYS_HEAP`           | 48            | 56 and 64                         | 960 and 8120                            |

The records are bytes of the buffer that no block can use. The largest block is
the most that one call can ask for. A pool always gives it while no other block
is out. With `TKM_MPL_BEST_FIT` and `TKM_MPL_SYS_HEAP`, it is `mplsz` less the
records and 8. With the other methods, it is 8 less than the greatest size that
fits behind the records and at which a list starts (see
[which memory the call takes](#which-memory-the-call-takes)).

### Layout of the buffer

The pool keeps its records in the buffer. The buffer is a run of areas. Each
area starts with a header of 8 bytes that holds the size of the area and whether
a block uses it. A block takes the header and its `blksz` rounded up to a
multiple of 8, and starts at a multiple of 8. With `TKM_MPL_O1HEAP`, the two
together are rounded up to a power of 2, so a block of 48 bytes takes 64. With
every method, if only 8 bytes of the free area would be left, the block gets them
too, because they are too few for an area.

With `TKM_MPL_BEST_FIT`, the areas fill the buffer. Creation writes the header
of the one free area that spans the buffer, in its first 8 bytes, and touches
nothing else.

With lists, the header also holds the size of the area before, and records of the
whole pool lie in front of the areas: 20 bytes, 4 bytes for each list and, with
`TKM_MPL_TLSF`, one bit more for each list, rounded up to a multiple of 8. A pool
has the lists for areas of up to `mplsz` bytes. Among them are the ones for 8
bytes and, with `TKM_MPL_TLSF`, for 0 bytes, which stay empty. Creation writes
the records, the header of the free area behind them and the 8 bytes after that
header.

### Referring to a variable-size pool

`tk_ref_mpl` checks, in this order:

1. The ID: `E_ID`.
2. The packet is NULL: `E_PAR`.
3. The context is an ISR: `E_CTX`.
4. The pool does not exist: `E_NOEXS`.

A refusal writes nothing into the packet. The call writes a `T_RMPL`:

| Field   | Meaning                                                                           |
| ------- | --------------------------------------------------------------------------------- |
| `exinf` | As given to `tk_cre_mpl`.                                                         |
| `wtsk`  | The first task in the wait queue, which the next `tk_rel_mpl` serves first, or 0. |
| `frsz`  | The sum of the free areas, each less its header.                                  |
| `maxsz` | The largest block that the pool can give now.                                     |

`frsz` and `maxsz` count the bytes that blocks can use. They do not count the
areas in use and their headers.

With `TKM_MPL_BEST_FIT`, `maxsz` is the largest free area less its header. With
lists it can be less than that, because the pool does not find every free area
that could hold a block (see
[which memory the call takes](#which-memory-the-call-takes)).

Unlike a fixed-size pool, a variable-size pool can have free memory and a
waiting task at once: the first waiter may ask for more than `maxsz`.

### Deleting a variable-size pool

`tk_del_mpl` checks, in this order:

1. The ID: `E_ID`.
2. The context is an ISR: `E_CTX`.
3. The pool does not exist: `E_NOEXS`.

Every task that waits for a block ends its wait with `E_DLT`, and the call asks
for a task switch when a released task outranks the caller. The buffer is yours
again. The pool does not track the blocks that tasks hold, so you need not
return them first. The time with interrupts disabled grows with the number of
waiting tasks, at most `CFN_MAX_TSKID`.

The control block goes back to the free list, so a later `tk_cre_mpl` can return
the same ID. Until then, a call that names it returns `E_NOEXS`. The kernel does
not promise the order in which IDs come back.

### Contexts

`tk_cre_mpl`, `tk_ref_mpl` and `tk_del_mpl` do not wait. A task may call them
with interrupts disabled, and interrupts stay as they were. The start-up code
before the first task may call `tk_ref_mpl`.

The specification marks the task-independent portion × for all five pool calls.
This kernel returns `E_CTX` to an ISR after the argument checks, as it does for
the fixed-size pool, message buffer and mutex calls.

### Tests

| Tests                                        | What they cover                                                                                                                                                                                |
| -------------------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `test/host/test_variable_memory_pool.c` (PC) | The order of the checks of each call in each context, the attributes, the sizes and addresses that the pool takes or refuses, the control blocks and their IDs, and what `tk_ref_mpl` reports. |
| `test/host/test_mpl_methods.c` (PC)          | With each method: the least size, the largest block, and a `maxsz` that the pool can give.                                                                                                     |
| `variable-memory-pool` QEMU suite            | The sizes and addresses on the target, and the calls of a task with interrupts disabled.                                                                                                       |

## Getting and releasing variable-size memory blocks

### Getting a variable-size block

`tk_get_mpl` checks, in this order:

1. The ID: `E_ID`.
2. `p_blk` is NULL, `blksz` is below 1, or the time limit is below `TMO_FEVR`:
   `E_PAR`.
3. The context is an ISR, a task with interrupts or dispatch disabled, or
   start-up code before the first task: `E_CTX`.
4. The pool does not exist: `E_NOEXS`.
5. `blksz` is above the [largest block](#methods-of-finding-free-memory) of the
   pool: `E_PAR`.
6. The task banned `TTW_MPL`: `E_DISWAI`, unless the pool was made with
   `TA_NODISWAI` (see
   [disabling waits](tasks.md#disabling-waits-with-tk_dis_wai)).

The specification lists `E_PAR` only for the time limit. The kernel also
refuses:

- a NULL `p_blk`, which the call would write through,
- a request that the pool can never meet, which would wait for ever or until the
  time limit.

A refusal changes nothing and writes nothing into `*p_blk`.

### Which memory the call takes

The request needs a header of 8 bytes and `blksz` rounded up to a multiple of 8,
and both together rounded up to a power of 2 with `TKM_MPL_O1HEAP`.
The [method](#methods-of-finding-free-memory) decides which free area the call
takes.

With `TKM_MPL_BEST_FIT`, it is the smallest one that holds the request, and the
one at the lowest address among equals.

With lists, each list holds the free areas from one size up to the next, header
included:

| `TKM_MPL_ALLOCATOR`                                         | Sizes at which a list starts, in bytes                                                                  |
| ----------------------------------------------------------- | ------------------------------------------------------------------------------------------------------- |
| `TKM_MPL_HALF_FIT`, `TKM_MPL_O1HEAP` and `TKM_MPL_SYS_HEAP` | 16, 32, 64, 128, 256, 512 and every further power of 2                                                  |
| `TKM_MPL_TLSF`                                              | Each multiple of 8 up to 128, then 144, 160, 176 and so on: 8 equal steps from a power of 2 to the next |

The call rounds the size it needs up to the next one at which a list starts, and
takes an area from the first list from there on that has one. The kernel does
not promise which area of a list comes first. With `TKM_MPL_SYS_HEAP`, the call
first looks at up to 3 areas of the list that the size belongs to, and takes the
first of them that holds the request.

With lists, the call can therefore fail although a free area could hold the
block. For example, a block of 144 bytes needs 152 with its header. With
`TKM_MPL_HALF_FIT` and `TKM_MPL_O1HEAP`, the call looks for an area of 256 bytes
or more, and with `TKM_MPL_TLSF` for one of 160 or more. None of them uses a free
area of 152. With `TKM_MPL_SYS_HEAP`, the call uses it if it is among the areas
that the call looks at first. A request for a power of 2 less 8 bytes, such as 56, 120
or 248, loses nothing this way.

On this page a request *fits* when the method finds a free area for it. Every
request up to the largest block fits at the latest when all blocks are back.

The block starts after the header, so its address is a multiple of 8. The rest
of the area stays free if it can hold a header and 8 bytes of block, and goes to
the block if it cannot.

The call writes the start address into `*p_blk` and returns `E_OK`. The block is
not cleared.

### Waiting for a variable-size block

When the request does not fit, `TMO_POL` returns `E_TMOUT`. Any other limit makes
the task wait in the queue of the pool: by arrival for `TA_TFIFO`, and by
priority for `TA_TPRI`, behind the tasks of its own priority.

The wait ends in one of these ways:

| Cause                         | Result     |
| ----------------------------- | ---------- |
| Memory is free for the task   | `E_OK`     |
| The limit passes              | `E_TMOUT`  |
| `tk_rel_wai`                  | `E_RLWAI`  |
| `tk_dis_wai`                  | `E_DISWAI` |
| `tk_del_mpl` deletes the pool | `E_DLT`    |

The call writes `*p_blk` only when it returns `E_OK`. While the task waits,
`tk_ref_tsk` reports `TTW_MPL` in `tskwait` and the ID of the pool in `wid`.

### The first waiter has the first claim

The first task of the queue has the first claim on memory, as the specification
says. A task that finds others waiting does not take a block ahead of them, even
if its request fits: it waits, and a poll returns `E_TMOUT`. It takes a block at
once only if it would be the first of the queue:

- nobody waits, or
- the pool is `TA_TPRI` and the task outranks the first waiter.

### Releasing a variable-size block

`tk_rel_mpl` checks, in this order:

1. The ID: `E_ID`.
2. The block address is NULL: `E_PAR`.
3. The context is an ISR: `E_CTX`.
4. The pool does not exist: `E_NOEXS`.
5. `blk` is not the start of a block that the pool has handed out and that is
   still out: `E_PAR`.

A refusal changes nothing. The specification leaves it to the implementation
whether to detect a block of another pool:

- With `TKM_MPL_BEST_FIT`, the pool refuses any address that starts no block of
  its own.
- With lists, the pool refuses an address outside its areas and one that is no
  multiple of 8. It refuses any other address unless the 8 bytes in front of it
  are the header of an area in use that agrees with the headers on both sides. It
  therefore takes an address that starts no block for a block of its own if the
  bytes around it look like three headers that agree. A task can write such bytes
  into its block. A pool that was created in a block of this pool has such
  headers, and a pool that was deleted while blocks were out leaves them in the
  buffer. So return a block only to the pool that it came from, and not to a pool
  around it or to a new pool in the same buffer.

A block that a task returns twice is refused too, until the pool hands out the
same address again: then the second call frees the block of its new holder. A
task must not use a block after it returns it, and must write only inside its
own block. The headers lie between the blocks and the pool does not check them
for damage. A header that a stray write has spoiled, or the release of an
address that only looks like a block, can therefore make a call:

- hand out memory that is in use,
- write outside the buffer,
- refuse a good block, or
- never end (with `TKM_MPL_BEST_FIT`).

`tk_rel_mpl` does not wait, so a task may call it with interrupts disabled, and
interrupts stay as they were.

### Serving waiting tasks from a variable-size pool

The returned area joins the free areas next to it, before and after, so the pool
offers their sizes together as one block.

The free memory then goes to the tasks that wait for a block, first waiter
first, for as long as the request of the first waiter fits. Each gets its block,
written into its `*p_blk`, and its wait ends with `E_OK`. A task behind a first
waiter whose request does not fit waits on, though its own request would fit.

The tasks become ready, and run before the call returns if one of them outranks
the caller. A task that waits and is also suspended (`TTS_WAS`) becomes
suspended (`TTS_SUS`) and keeps the block.

The same happens without a `tk_rel_mpl` when another task becomes the first of
the queue, as the specification says:

- the first waiter leaves by its time limit, by `tk_rel_wai`, `tk_dis_wai` or
  `tk_ter_tsk`, or
- `tk_chg_pri` moves a waiter of a `TA_TPRI` pool to the front.

The new first waiter takes the free memory at once if its request fits, and the
waiters behind it follow. `tk_del_mpl` does not serve waiters: it ends every
wait with `E_DLT`.

With `TKM_MPL_SYS_HEAP`, a `tk_get_mpl` of a task that outranks the first waiter
can also make the request of that waiter fit: the area that it takes can be one
of the 3 that a search looks at, so that another area takes its place. The call
then serves the waiters. It needs no task switch for them, as the caller
outranks them all.

### Interrupt-disabled time

`tk_ref_mpl`, `tk_get_mpl` and `tk_rel_mpl` work on the areas with interrupts
disabled. A call that serves waiters looks for memory once for each task that it
serves and once more for the first waiter that stays.

- With `TKM_MPL_BEST_FIT`, each call walks the areas of the pool, and so does
  each search for a waiter. The time grows with the number of areas, which
  `mplsz / 16` bounds.
- With lists, no call walks the areas. The time does not depend on their number
  or on `mplsz`, only on the number of tasks that a call serves.

When a first waiter leaves, the call that ended its wait serves the waiters
behind it. For a time limit, that happens in the timer interrupt. The kernel
sets no limit of its own on `mplsz`, and so none on the number of areas.
Therefore it promises no limit on the time with `TKM_MPL_BEST_FIT` (see the
[timer note](../../developer/notes/timer-delay-budget.md#variable-size-memory-pool-waiters)).

### Tests

- `test/host/test_variable_memory_pool.c` (PC):
  - the order of the checks
  - the placement of blocks against a model of the areas
  - the merging of areas that touch
  - a refused block
  - the poll
  - the end of a wait by time-out, `tk_rel_wai` and `tk_del_mpl`
  - the queue order under each attribute
  - the serving of waiters in queue order while the first one fits
  - the hand-over to a waiter that is suspended
  - a first waiter that leaves
  - a change of priority
  - the queue checks of `host_check_kernel_queues`
- `test/host/test_mpl_methods.c` (PC), with each method:
  - that blocks start at a multiple of 8, keep apart, keep their contents and
    stay inside the buffer, in a long random run
  - the merging of free memory
  - that a small request leaves a larger area to a larger request
  - a refused block
  - the serving of waiters, in a long random run in which no first waiter may
    wait while its request fits
  - the 3 areas that `TKM_MPL_SYS_HEAP` looks at
- `test/host/test_object_id.c`: the range of the IDs.
- `test/host/test_wait_disable.c`: the ban of `TTW_MPL`.
- `test/host/test_task_terminate.c`: the end of a waiting task by `tk_ter_tsk`.
- `variable-memory-pool` QEMU suite:
  - the blocks and their addresses
  - the merging of areas
  - the block that a woken task gets from the area that `tk_rel_mpl` frees
  - the block that the next waiter gets when the first one times out
  - `E_TMOUT`, `E_RLWAI` and `E_DLT`, with `*p_blk` left alone when no block
    comes
  - the refusal with interrupts disabled
- `wait-disable` QEMU suite: the `E_DISWAI`.
