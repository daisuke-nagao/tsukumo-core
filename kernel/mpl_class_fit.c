/*
 * SPDX-FileCopyrightText: 2027 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include "mpl_allocator.h"
#include "uw_any.h"

#if TKM_MPL_ALLOCATOR != TKM_MPL_BEST_FIT

// The methods that keep the free areas in lists by class of size, with a bitmap
// of the classes that are not empty. A search takes an area from a list instead
// of walking the pool, so its time does not grow with the number of areas.
//
// TKM_MPL_HALF_FIT: one class for each power of 2. A search skips the class of
// the size itself unless every area of that class fits, so a free area that
// fits can be left unused.
//
// TKM_MPL_TLSF: each power of 2 is divided into 8 classes, so a search leaves
// less unused. A second level of bitmap tells which of the 8 have an area.
//
// TKM_MPL_O1HEAP: the classes of TKM_MPL_HALF_FIT, and the size that a request
// needs is rounded up to a power of 2. So blocks take more, but a search finds
// every free area of the size that it needs.
//
// TKM_MPL_SYS_HEAP: the classes of TKM_MPL_HALF_FIT, but a search first tries a
// few areas of the class of the size itself. So it can fail although a later
// area of that class fits, and succeed once an area before that one is gone.
//
// The buffer holds the control data, then the areas up to its end. An area also
// has the size of the one before it, so a release finds both neighbors without
// a walk. The header is `size` and `prev`. The block of a task takes the rest,
// with the links, which only a free area has. The types may alias any object
// for the reason that variable_memory_pool.h gives.
typedef struct {
  UW size; // Bytes, header included: a multiple of 8. Bit 0: in use
  UW prev; // Bytes of the area before it, or 0 for the first area
  UW next; // The list: an offset from the start of the buffer, or 0 for none
  UW back;
} __attribute__((may_alias)) area_t;

typedef struct {
  UW end;     // Offset of the end of the last area
  UW first;   // Offset of the first area
  UW frsz;    // Bytes of the free areas, each less its header
  UW classes; // Number of lists
  UW map;     // Which classes have an area: see set_class()
  UW heads[]; // First area of each list. TKM_MPL_TLSF: see steps_of()
} __attribute__((may_alias)) control_t;

typedef __UINTPTR_TYPE__ tkmc_uintptr_t;

enum { UNIT = TKMC_MPL_UNIT, MIN_AREA = 16, USED = 1 };
_Static_assert(sizeof(area_t) == MIN_AREA,
               "the smallest area must hold the links of a free one");

static UW log2_floor(UW value) { return 31U - (UW)__builtin_clz(value); }

static area_t *area_at(control_t *pool, UW offset) {
  return (area_t *)((UB *)pool + offset);
}

static UW offset_of(const control_t *pool, const void *area) {
  return (UW)((const UB *)area - (const UB *)pool);
}

static UW size_of(const area_t *area) { return area->size & ~(UW)(UNIT - 1); }

#if TKM_MPL_ALLOCATOR == TKM_MPL_TLSF

// A group has 8 classes, the steps of one power of 2. Group 0 is the sizes of
// less than 8 units, each with a class of its own.
enum { STEP_BITS = 3, STEPS = 1 << STEP_BITS };

static UW class_of(UW units) {
  if (units < STEPS) {
    return units;
  }
  const UW power = log2_floor(units);
  return (power - STEP_BITS) * STEPS + (units >> (power - STEP_BITS));
}

static UW lower_bound(UW class) {
  return class < STEPS ? class : (STEPS + class % STEPS) << (class / STEPS - 1);
}

// The second level, behind the heads: a byte for each group, with bit n for its
// class n. Bit g of `map` says that the byte of group g is not 0.
static UB *steps_of(control_t *pool) {
  return (UB *)&pool->heads[pool->classes];
}

static UW control_bytes(UW classes) {
  const UW bytes = (UW)sizeof(control_t) + classes * (UW)sizeof(UW) +
                   (classes + STEPS - 1) / STEPS;
  return (bytes + UNIT - 1) & ~(UW)(UNIT - 1);
}

static void set_class(control_t *pool, UW class) {
  steps_of(pool)[class / STEPS] |= (UB)(1U << class % STEPS);
  pool->map |= 1U << class / STEPS;
}

static void clear_class(control_t *pool, UW class) {
  UB *const steps = &steps_of(pool)[class / STEPS];
  *steps &= (UB) ~(1U << class % STEPS);
  if (*steps == 0) {
    pool->map &= ~(1U << class / STEPS);
  }
}

// The first class from `class` on that has an area, or pool->classes. `class`
// is below pool->classes: no block needs more than the size at which the class
// of an unused pool's one area starts.
static UW next_class(control_t *pool, UW class) {
  UW group = class / STEPS;
  UW steps = steps_of(pool)[group] & (0xffU << class % STEPS);
  if (steps == 0) {
    // The shift is below 32: a size of less than 2^31 bytes is in one of the
    // groups 0 to 25.
    const UW map = pool->map & (~(UW)0 << (group + 1));
    if (map == 0) {
      return pool->classes;
    }
    group = (UW)__builtin_ctz(map);
    steps = steps_of(pool)[group];
  }
  return group * STEPS + (UW)__builtin_ctz(steps);
}

// The last class with an area. There is one.
static UW last_class(control_t *pool) {
  const UW group = log2_floor(pool->map);
  return group * STEPS + log2_floor(steps_of(pool)[group]);
}

#else

// One class for each power of 2.
static UW class_of(UW units) { return log2_floor(units); }

static UW lower_bound(UW class) { return 1U << class; }

static UW control_bytes(UW classes) {
  const UW bytes = (UW)sizeof(control_t) + classes * (UW)sizeof(UW);
  return (bytes + UNIT - 1) & ~(UW)(UNIT - 1);
}

static void set_class(control_t *pool, UW class) { pool->map |= 1U << class; }

static void clear_class(control_t *pool, UW class) {
  pool->map &= ~(1U << class);
}

// The first class from `class` on that has an area, or pool->classes. `class`
// is at most pool->classes, which is below 32.
static UW next_class(control_t *pool, UW class) {
  const UW map = pool->map & (~(UW)0 << class);
  return map == 0 ? pool->classes : (UW)__builtin_ctz(map);
}

// The last class with an area. There is one.
static UW last_class(control_t *pool) { return log2_floor(pool->map); }

#endif

// The bytes of the area that holds a block of blksz bytes.
static UW area_bytes(SZ blksz) {
  UW size = UNIT + (((UW)blksz + UNIT - 1) & ~(UW)(UNIT - 1));
  if (size < MIN_AREA) {
    size = MIN_AREA;
  }
#if TKM_MPL_ALLOCATOR == TKM_MPL_O1HEAP
  size = 1U << (log2_floor(size - 1) + 1);
#endif
  return size;
}

#if TKM_MPL_ALLOCATOR == TKM_MPL_SYS_HEAP
// How many areas of one class a search tries. tkmc_mpl_count() looks at the
// same ones.
enum { TRIES = 3 };
#endif

// A free area of at least `size` bytes, or NULL. Every area of a class is at
// least as long as its lower bound, so the first area of a class whose lower
// bound is not below `size` fits.
static area_t *find_area(control_t *pool, UW size) {
  const UW own = class_of(size / UNIT);
#if TKM_MPL_ALLOCATOR == TKM_MPL_SYS_HEAP
  UW offset = pool->heads[own];
  for (UINT i = 0; i < TRIES && offset != 0; ++i) {
    area_t *const area = area_at(pool, offset);
    if (area->size >= size) {
      return area;
    }
    offset = area->next;
  }
#endif
  const UW from = lower_bound(own) * UNIT < size ? own + 1 : own;
  const UW class = next_class(pool, from);
  return class < pool->classes ? area_at(pool, pool->heads[class]) : NULL;
}

// The largest block that find_area() is sure to find in an area of `size`
// bytes, whatever other areas there are.
static UW sure_block(UW size) {
#if TKM_MPL_ALLOCATOR == TKM_MPL_SYS_HEAP
  return size - UNIT;
#else
  return lower_bound(class_of(size / UNIT)) * UNIT - UNIT;
#endif
}

static void add_free(control_t *pool, area_t *area) {
  const UW class = class_of(area->size / UNIT);
  const UW next = pool->heads[class];
  area->next = next;
  area->back = 0;
  if (next != 0) {
    area_at(pool, next)->back = offset_of(pool, area);
  } else {
    set_class(pool, class);
  }
  pool->heads[class] = offset_of(pool, area);
  pool->frsz += area->size - UNIT;
}

static void remove_free(control_t *pool, area_t *area) {
  const UW class = class_of(area->size / UNIT);
  if (area->back != 0) {
    area_at(pool, area->back)->next = area->next;
  } else {
    pool->heads[class] = area->next;
    if (area->next == 0) {
      clear_class(pool, class);
    }
  }
  if (area->next != 0) {
    area_at(pool, area->next)->back = area->back;
  }
  pool->frsz -= area->size - UNIT;
}

// Writes the size of `area` into the area behind it.
static void tell_next(control_t *pool, area_t *area) {
  const UW next = offset_of(pool, area) + size_of(area);
  if (next < pool->end) {
    area_at(pool, next)->prev = size_of(area);
  }
}

// Makes an area free and joins it to the free areas beside it.
static void free_area(control_t *pool, area_t *area) {
  area->size = size_of(area);
  const UW next = offset_of(pool, area) + area->size;
  if (next < pool->end && (area_at(pool, next)->size & USED) == 0) {
    remove_free(pool, area_at(pool, next));
    area->size += area_at(pool, next)->size;
  }
  if (area->prev != 0) {
    area_t *const before = area_at(pool, offset_of(pool, area) - area->prev);
    if ((before->size & USED) == 0) {
      remove_free(pool, before);
      before->size += area->size;
      area = before;
    }
  }
  tell_next(pool, area);
  add_free(pool, area);
}

// Leaves `size` bytes in the area, and gives the rest to a new area, which it
// returns. NULL if the rest is too small for one: the area keeps it.
static area_t *cut(control_t *pool, area_t *area, UW size) {
  const UW rest = size_of(area) - size;
  if (rest < MIN_AREA) {
    return NULL;
  }
  area_t *const tail = area_at(pool, offset_of(pool, area) + size);
  area->size = size | (area->size & USED);
  tail->size = rest;
  tail->prev = size;
  return tail;
}

// The area of a block that is out, or NULL. The check takes the same time for
// every address. It compares the header with those of the two areas beside it,
// so an address that starts no block passes only if the bytes there look like
// headers that agree: bytes that a task wrote into its block, the headers of
// another pool that was made in that block, or bytes that were in the buffer
// before the pool, such as the headers of a pool that was deleted.
static area_t *area_of(control_t *pool, const void *blk) {
  const tkmc_uintptr_t offset =
      (tkmc_uintptr_t)blk - (tkmc_uintptr_t)pool - UNIT;
  if (offset < pool->first || offset >= pool->end || offset % UNIT != 0) {
    return NULL;
  }
  const UW here = (UW)offset;
  area_t *const area = area_at(pool, here);
  const UW size = size_of(area);
  const UW prev = area->prev;
  if (area->size != (size | USED) || size < MIN_AREA ||
      size > pool->end - here) {
    return NULL;
  }
  if (here + size < pool->end && area_at(pool, here + size)->prev != size) {
    return NULL;
  }
  if (here != pool->first && (prev % UNIT != 0 || prev > here - pool->first ||
                              size_of(area_at(pool, here - prev)) != prev)) {
    return NULL;
  }
  return area;
}

SZ tkmc_mpl_max_block(SZ mplsz) {
  if (mplsz < MIN_AREA) {
    return 0;
  }
  const UW first = control_bytes(class_of((UW)mplsz / UNIT) + 1);
  return (UW)mplsz < first + MIN_AREA ? 0 : (SZ)sure_block((UW)mplsz - first);
}

void tkmc_mpl_make(MPLCB *mplcb) {
  control_t *const pool = mplcb->bufptr;
  const UW bytes = (UW)mplcb->mplsz;
  const UW classes = class_of(bytes / UNIT) + 1;
  const UW first = control_bytes(classes);
  for (UW i = 0; i < first / sizeof(UW); ++i) {
    ((tkmc_uw_any *)pool)[i] = 0;
  }
  pool->end = bytes;
  pool->first = first;
  pool->classes = classes;
  area_t *const area = area_at(pool, first);
  area->size = bytes - first;
  area->prev = 0;
  add_free(pool, area);
}

void *tkmc_mpl_take(MPLCB *mplcb, SZ blksz) {
  control_t *const pool = mplcb->bufptr;
  const UW size = area_bytes(blksz);
  area_t *const area = find_area(pool, size);
  if (area == NULL) {
    return NULL;
  }
  remove_free(pool, area);
  area_t *const tail = cut(pool, area, size);
  if (tail != NULL) {
    tell_next(pool, tail);
    add_free(pool, tail);
  }
  area->size |= USED;
  return (UB *)area + UNIT;
}

BOOL tkmc_mpl_give(MPLCB *mplcb, void *blk) {
  control_t *const pool = mplcb->bufptr;
  area_t *const area = area_of(pool, blk);
  if (area == NULL) {
    return FALSE;
  }
  free_area(pool, area);
  return TRUE;
}

BOOL tkmc_mpl_trim(MPLCB *mplcb, void *blk, SZ blksz) {
  control_t *const pool = mplcb->bufptr;
  area_t *const area = area_of(pool, blk);
  if (area == NULL) {
    return FALSE;
  }
  const UW size = area_bytes(blksz);
  area_t *const tail = size_of(area) > size ? cut(pool, area, size) : NULL;
  if (tail != NULL) {
    free_area(pool, tail);
  }
  return TRUE;
}

void tkmc_mpl_count(const MPLCB *mplcb, SZ *frsz, SZ *maxsz) {
  control_t *const pool = mplcb->bufptr;
  *frsz = (SZ)pool->frsz;
  *maxsz = 0;
  if (pool->map == 0) {
    return;
  }
  const UW class = last_class(pool);
#if TKM_MPL_ALLOCATOR == TKM_MPL_SYS_HEAP
  UW offset = pool->heads[class];
  for (UINT i = 0; i < TRIES && offset != 0; ++i) {
    const area_t *const area = area_at(pool, offset);
    if ((SZ)(area->size - UNIT) > *maxsz) {
      *maxsz = (SZ)(area->size - UNIT);
    }
    offset = area->next;
  }
#else
  *maxsz = (SZ)(lower_bound(class) * UNIT - UNIT);
#endif
}

#endif
