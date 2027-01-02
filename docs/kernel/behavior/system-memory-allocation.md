# System memory allocation

This page tells you what `Kmalloc()`, `Kcalloc()`, `Krealloc()` and `Kfree()`
do, when they return NULL, and in which contexts they work.

## The system memory area

The four calls allocate from one area of `TKM_KMALLOC_SIZE` bytes (8192 unless
the build sets it) in the data of the kernel. The kernel has no other memory
management, so the area is the system memory.

A variable-size memory pool manages the area, with the
[method that you choose](../memory-allocators.md) for all pools. The first call
that gets as far as taking a block creates the pool. From then on, the pool takes
one of the `CFN_MAX_MPLID` pools of the system. A program that calls none of the
four calls does not link the library and keeps all its pools.

`TK_SUPPORT_AUTOBUF` stays false: the kernel objects do not take their memory
from this area.

## Blocks

- The address of a block is a multiple of 8.
- Each block takes 8 bytes more than you ask for, for its header. The pool
  rounds the sum up as for any [block of a
  pool](memory-pools.md#layout-of-the-buffer).
- The largest block is 8 bytes less than the [largest block of a
  pool](memory-pools.md#methods-of-finding-free-memory) of `TKM_KMALLOC_SIZE`
  bytes. For an area of 8192 bytes, that is 8176 with `TKM_MPL_BEST_FIT`, the
  default of `TKM_MPL_ALLOCATOR`, 4080 with `TKM_MPL_HALF_FIT` and
  `TKM_MPL_O1HEAP`, 7664 with `TKM_MPL_TLSF` and 8112 with `TKM_MPL_SYS_HEAP`.
- `Kmalloc()` leaves the block as it was. `Kcalloc()` clears it.

## Allocating

The calls never wait. `Kmalloc()` and `Kcalloc()` return NULL:

| Case                            | Detail                                                           |
| ------------------------------- | ---------------------------------------------------------------- |
| Size of 0                       | Also a `nmemb` of 0.                                             |
| Size above the largest block    | Also a product of `nmemb` and `size` that does not fit `size_t`. |
| The pool finds no free memory   |                                                                  |
| No pool is left for the library |                                                                  |

## Resizing with `Krealloc()`

`Krealloc()` of NULL is `Kmalloc()`. For an existing block, the result depends
on the new size:

| New size                          | Result                                                        |
| --------------------------------- | ------------------------------------------------------------- |
| 0, or a block that cannot be made | Frees the old block and returns NULL.                         |
| No bigger than the block has      | Returns the block at the same address.                        |
| Bigger                            | Takes a new block, copies the contents and frees the old one. |

The first row follows the specification. In contrast, a `realloc()` of the C
library that cannot make the new block keeps the old one.

A smaller size also gives the end of the block back to the area at once, as the
specification says, so a shrink works when the area is full. The block keeps
only what it was shrunk to, and a later growth takes a new block. In the
task-independent portion the end is not given back, as for `Kfree()`, and the
block stays as it was.

A bigger size needs both the old and the new block to fit in the area at once.

## Contexts

The specification allows the calls in tasks and quasi-task portions only. It
leaves the task-independent portion and the states with dispatch or interrupts
disabled undefined. In those contexts, the kernel does this:

- `Kmalloc()`, `Kcalloc()` and a `Krealloc()` that needs a new block return
  NULL, because the pool call that takes a block returns `E_CTX`.
- When dispatch or interrupts are disabled, such a `Krealloc()` frees the old
  block, as it does for any failure.
- `Kfree()` in the task-independent portion frees nothing, as it has no error to
  report.

A call that is refused in one of these contexts can still have created the pool.

The pool has `TA_NODISWAI`: a task that banned memory pool waits with
`tk_dis_wai()` still gets its blocks, since the calls never wait.

## Undefined uses

The library does not check a pointer. These are undefined:

- a pointer that `Kmalloc()`, `Kcalloc()` or `Krealloc()` did not return,
- deleting a pool that the application did not create.

## Tests

| Tests                      | What they cover                                                                                                                                                                                                                                                                      |
| -------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| `test/host/test_kmalloc.c` | The sizes and addresses of the blocks, every NULL result, the contents that `Krealloc()` keeps, the memory that a shrink gives back, the pool that the library takes, the contexts, and a long random run that checks that no two blocks overlap and that all the memory comes back. |
| `kmalloc` QEMU suite       | With real tasks: tasks that hold blocks together, a block that `Krealloc()` moves among other tasks, a block that another task frees, and a task with dispatch disabled.                                                                                                             |
