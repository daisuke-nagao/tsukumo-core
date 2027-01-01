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
keeps a link in the first word of the block while it is free.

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

- `mplsz` is at least 16 and a multiple of 8.
- `bufptr` is not NULL and is a multiple of 8.
- Its end, `bufptr + mplsz`, is not above the highest address (0xFFFFFFFF on
  RV32, 0xFFFFFFFFFFFFFFFF on RV64).

### Layout of the buffer

The pool keeps its records in the buffer. The buffer is a run of areas. Each
area starts with a header of 8 bytes that holds the size of the area and whether
a block uses it. A block takes the header and its `blksz` rounded up to a
multiple of 8, and starts at a multiple of 8.

A pool of `mplsz` bytes therefore holds one block of at most `mplsz - 8` bytes,
or several blocks that take `mplsz` bytes together with their headers. Creation
writes the header of the one free area that spans the buffer, in its first 8
bytes, and touches nothing else.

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
| `maxsz` | The largest of the free areas, less its header.                                   |

`frsz` and `maxsz` count the bytes that blocks can use, so a block of `maxsz`
bytes fits in a free area. They do not count the areas in use and their headers.

Unlike a fixed-size pool, a variable-size pool can have free memory and a
waiting task at once: the first waiter may ask for more than the largest free
area holds.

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
5. `blksz` is above `mplsz - 8`: `E_PAR`.
6. The task banned `TTW_MPL`: `E_DISWAI`, unless the pool was made with
   `TA_NODISWAI` (see
   [disabling waits](tasks.md#disabling-waits-with-tk_dis_wai)).

The specification lists `E_PAR` only for the time limit. The kernel also
refuses:

- a NULL `p_blk`, which the call would write through,
- a request that no free area can ever hold, which would wait for ever or until
  the time limit.

A refusal changes nothing and writes nothing into `*p_blk`.

### Which memory the call takes

The call takes the smallest free area that holds the request, and the one at the
lowest address among equals. The request needs a header of 8 bytes and `blksz`
rounded up to a multiple of 8. The block starts after the header, so its address
is a multiple of 8. The rest of the area stays free if it can hold a header and
8 bytes of block, and goes to the block if it cannot.

The call writes the start address into `*p_blk` and returns `E_OK`. The block is
not cleared.

### Waiting for a variable-size block

When no free area holds the request, `TMO_POL` returns `E_TMOUT`. Any other
limit makes the task wait in the queue of the pool: by arrival for `TA_TFIFO`,
and by priority for `TA_TPRI`, behind the tasks of its own priority.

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
one that a free area could hold: it waits, and a poll returns `E_TMOUT`. It
takes a block at once only if it would be the first of the queue:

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
whether to detect a block of another pool; this pool refuses any address that
starts no block of its own.

A block that a task returns twice is refused too, until the pool hands out the
same address again: then the second call frees the block of its new holder. A
task must not use a block after it returns it, and must write only inside its
own block. The headers lie between the blocks and the pool does not check them.
A header that a stray write has spoiled can therefore make a call:

- hand out memory that is in use,
- refuse a good block, or
- never end.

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

### Interrupt-disabled time

`tk_ref_mpl`, `tk_get_mpl` and `tk_rel_mpl` walk the areas of the pool with
interrupts disabled. The time grows with the number of areas, which `mplsz / 16`
bounds. A call that serves waiters walks once for each task that it serves and
once more for the first waiter that stays.

When a first waiter leaves, the call that ended its wait serves the waiters
behind it. For a time limit, that happens in the timer interrupt. The kernel
sets no limit of its own on `mplsz`, and so none on the number of areas.
Therefore it promises no limit on the time (see the [timer
note](../../developer/notes/timer-delay-budget.md#variable-size-memory-pool-waiters)).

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
