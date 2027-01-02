/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <sys/config.h>
#include <sys/interrupt.h>
#include <tk/tkernel.h>

#include "variable_memory_pool.h"

// The system memory allocation library: a variable-size memory pool over a
// static area of TKM_KMALLOC_SIZE bytes, created by the first call. The pool
// does the work of the allocator, so the code here only adds what the
// specification asks for and the pool lacks: a free that needs no pool ID, the
// size of a block for Krealloc(), and a call that never waits.
//
// Each block starts with a header of 8 bytes that keeps the size that was asked
// for. It also keeps the address that the caller gets a multiple of 8, as the
// pool's blocks are.

typedef struct block_header {
  UW size;
  UW unused;
} block_header;

_Static_assert(sizeof(block_header) == 8, "the header must keep 8-byte blocks");
_Static_assert(TKM_KMALLOC_SIZE % 8 == 0 && TKM_KMALLOC_SIZE >= 32,
               "TKM_KMALLOC_SIZE must be a multiple of 8 and at least 32");
// The records of the other methods can leave less than a block in a smaller
// area, and every Kmalloc() would return NULL.
_Static_assert(TKM_MPL_ALLOCATOR == TKM_MPL_BEST_FIT || TKM_KMALLOC_SIZE >= 128,
               "TKM_KMALLOC_SIZE must be at least 128 for this method");
_Static_assert(TKM_KMALLOC_SIZE <= 0x40000000,
               "TKM_KMALLOC_SIZE must fit the size of a pool");

// The pool takes at least 8 bytes of the area for itself, and each block takes
// the 8 bytes above. The pool refuses a size that is still too large for it.
enum { OVERHEAD = 16 };

static _Alignas(8) UB s_memory[TKM_KMALLOC_SIZE];

// The ID of the pool, or 0 before the first call. Not static, so that the PC
// tests, which reset the kernel between tests and so lose the pool, can clear
// it.
ID tkmc_kmalloc_pool;

// Creates the pool at the first call. It is created with interrupts disabled:
// two tasks that both created it would both write the records of the pool into
// the same area. TA_NODISWAI: tk_get_mpl() refuses even a poll to a task that
// banned memory pool waits with tk_dis_wai(), and these calls never wait, so a
// Kmalloc() or a growing Krealloc() would fail with memory free.
static ID pool(void) {
  UINT intsts;
  DI(intsts);
  if (tkmc_kmalloc_pool <= 0) {
    const ID id = tk_cre_mpl(&(T_CMPL){.mplatr = TA_USERBUF | TA_NODISWAI,
                                       .mplsz = TKM_KMALLOC_SIZE,
                                       .bufptr = s_memory});
    if (id > 0) {
      tkmc_kmalloc_pool = id;
    }
  }
  const ID id = tkmc_kmalloc_pool;
  EI(intsts);
  return id;
}

// Not tkmc_memcpy() and tkmc_memset(): the PC unit tests build the kernel
// without memcpy.c and memset.c, whose aliases would clash with the C
// library's. Not named copy_bytes: message_buffer.c has a static of that name,
// and the symbol lists of test/CMakeLists.txt treat a private name as unique to
// one module.
static void copy_block(UB *dst, CONST UB *src, size_t n) {
  for (size_t i = 0; i < n; ++i) {
    dst[i] = src[i];
  }
}

/**
 * @brief Allocate size bytes from the system memory. The block is not cleared,
 * and its address is a multiple of 8.
 *
 * The call does not wait. It returns NULL, and allocates nothing, for a size of
 * 0, when the pool finds no free area for it (see tk_get_mpl()), and when the
 * context cannot take the memory pool calls it uses (the task-independent
 * portion, interrupts or dispatch disabled, before the first task); the
 * specification leaves these calls undefined.
 */
void *Kmalloc(size_t size) {
  if (size == 0 || size > TKM_KMALLOC_SIZE - OVERHEAD) {
    return NULL;
  }
  const ID mplid = pool();
  if (mplid <= 0) {
    return NULL;
  }
  void *memory;
  if (tk_get_mpl(mplid, (SZ)(size + sizeof(block_header)), &memory, TMO_POL) <
      E_OK) {
    return NULL;
  }
  block_header *const block = memory;
  block->size = (UW)size;
  return block + 1;
}

/**
 * @brief Allocate nmemb * size bytes, cleared. NULL for 0 and for a product
 * that the area cannot hold, as for Kmalloc().
 */
void *Kcalloc(size_t nmemb, size_t size) {
  // Not nmemb * size > TKM_KMALLOC_SIZE: the product overflows size_t.
  if (nmemb == 0 || size == 0 || nmemb > TKM_KMALLOC_SIZE / size) {
    return NULL;
  }
  UB *const memory = Kmalloc(nmemb * size);
  if (memory != NULL) {
    for (size_t i = 0; i < nmemb * size; ++i) {
      memory[i] = 0;
    }
  }
  return memory;
}

/**
 * @brief Give a block of Kmalloc(), Kcalloc() or Krealloc() back. NULL is
 * ignored. In the task-independent portion the block is not freed, since the
 * call has no error to report it with.
 */
void Kfree(void *ptr) {
  if (ptr != NULL && tkmc_kmalloc_pool > 0) {
    tk_rel_mpl(tkmc_kmalloc_pool, (block_header *)ptr - 1);
  }
}

/**
 * @brief Resize a block, keeping its contents up to the smaller size.
 *
 * NULL as ptr allocates, like Kmalloc(). A size of 0, or a block that cannot be
 * made, frees ptr and returns NULL, as the specification says. A block is made
 * bigger by taking a new one, copying and freeing the old one, so it needs both
 * at once; one that fits the size that the block was allocated with is
 * returned as it is. A smaller size cuts the block down in place and gives the
 * rest back to the area, so it works when the area is full.
 */
void *Krealloc(void *ptr, size_t size) {
  if (ptr == NULL) {
    return Kmalloc(size);
  }
  if (size == 0) {
    Kfree(ptr);
    return NULL;
  }
  const size_t capacity = ((block_header *)ptr - 1)->size;
  if (size <= capacity) {
    block_header *const block = (block_header *)ptr - 1;
    // The header records what the block owns, so that a later growth does not
    // take the freed tail for its own. A refusal (a handler, where the free is
    // refused too) leaves the block as it was.
    if (size < capacity && tkmc_kmalloc_pool > 0 &&
        tkmc_mpl_shrink(tkmc_kmalloc_pool, block,
                        (SZ)(size + sizeof(block_header))) == E_OK) {
      block->size = (UW)size;
    }
    return ptr;
  }
  void *const memory = Kmalloc(size);
  if (memory == NULL) {
    Kfree(ptr);
    return NULL;
  }
  copy_block(memory, ptr, capacity);
  Kfree(ptr);
  return memory;
}
