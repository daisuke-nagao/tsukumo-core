/*
 * SPDX-FileCopyrightText: 2025 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_0194865E_691A_7E72_BAEC_34AA8041878E
#define UUID_0194865E_691A_7E72_BAEC_34AA8041878E

/*
 * The configuration of the kernel. An application changes a value by defining
 * it in a tsukumo_config.h of its own, in the directory given as
 * TSUKUMO_CONFIG_DIR (CMake), which makes the kernel library define
 * TKM_HAS_CONFIG for everyone who links it. The file is read first, and a
 * value that it does not define keeps the default below.
 */
#ifdef TKM_HAS_CONFIG
#include <tsukumo_config.h>
#endif

/* The defaults of CFN_MAX_INTNO and TKM_PTIMER_COUNT are the board's. */
#include <tsukumo_board.h>

#if defined(TKM_BOARD_PLIC_BASE_ADDRESS) &&                                    \
    defined(TKM_BOARD_XH3IRQ_SOURCE_COUNT)
#error "a board has a PLIC or Xh3irq, not both"
#endif

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

/* Maximum task priority (also reflected in service profile item
 * TK_MAX_TSKPRI)*/
#ifndef CFN_MAX_PRI
#define CFN_MAX_PRI 16
#endif
_Static_assert(CFN_MAX_PRI >= 16, "CFN_MAX_PRI must be greater than or equal "
                                  "to 16, as required by TK_MAX_TSKPRI.");

/* Maximum number of tasks */
#ifndef CFN_MAX_TSKID
#define CFN_MAX_TSKID 32
#endif

/* Maximum number of semaphores */
#ifndef CFN_MAX_SEMID
#define CFN_MAX_SEMID 16
#endif

/* Maximum number of event flags */
#ifndef CFN_MAX_FLGID
#define CFN_MAX_FLGID 16
#endif

/* Maximum number of mailboxes */
#ifndef CFN_MAX_MBXID
#define CFN_MAX_MBXID 8
#endif

/* Number of interrupt numbers, so the highest one is CFN_MAX_INTNO - 1. With a
 * PLIC they are its source IDs, and number 0 does not exist. With Xh3irq they
 * are the IRQ numbers from 0, and the default covers every IRQ of the board. A
 * board with neither has the value too, although no interrupt number can be
 * used there. The value must not exceed the sources of the board. */
#ifndef CFN_MAX_INTNO
#ifdef TKM_BOARD_XH3IRQ_SOURCE_COUNT
#define CFN_MAX_INTNO TKM_BOARD_XH3IRQ_SOURCE_COUNT
#else
#define CFN_MAX_INTNO 32
#endif
#endif

/* Maximum number of mutexes */
#ifndef CFN_MAX_MTXID
#define CFN_MAX_MTXID 4
#endif
/* Maximum number of message buffers */
#ifndef CFN_MAX_MBFID
#define CFN_MAX_MBFID 8
#endif
/* Maximum number of fixed-size memory pools */
#ifndef CFN_MAX_MPFID
#define CFN_MAX_MPFID 8
#endif
/* Maximum number of variable-size memory pools */
#ifndef CFN_MAX_MPLID
#define CFN_MAX_MPLID 4
#endif
/* Maximum number of cyclic handlers */
#ifndef CFN_MAX_CYCID
#define CFN_MAX_CYCID 4
#endif
/* Maximum number of alarm handlers */
#ifndef CFN_MAX_ALMID
#define CFN_MAX_ALMID 8
#endif

/* Maximum subsystem ID (the IDs are 1 to this number) */
#ifndef CFN_MAX_SSYID
#define CFN_MAX_SSYID 16
#endif
/* Maximum subsystem priority (the priorities are 1 to this number) */
#ifndef CFN_MAX_SSYPRI
#define CFN_MAX_SSYPRI 16
#endif
_Static_assert(CFN_MAX_SSYPRI >= 16, "CFN_MAX_SSYPRI must be greater than or "
                                     "equal to 16, as the specification "
                                     "requires.");

/* Maximum number of registered devices (physical devices; the subunits of a
 * device do not count) */
#ifndef CFN_MAX_REGDEV
#define CFN_MAX_REGDEV 8
#endif

/* Size in bytes of the area that Kmalloc, Kcalloc and Krealloc allocate from.
 * A multiple of 8, at least 32 with TKM_MPL_BEST_FIT and at least 128 with any
 * other TKM_MPL_ALLOCATOR. The area is in the kernel's data and is managed by
 * one variable-size memory pool, which takes one of the CFN_MAX_MPLID pools at
 * the first call. It is not a CFN_ setting because the specification's
 * CFN_SYSTEMAREA_TOP and CFN_SYSTEMAREA_END are addresses of an area that this
 * kernel does not manage. */
#ifndef TKM_KMALLOC_SIZE
#define TKM_KMALLOC_SIZE 8192
#endif

/* How a variable-size memory pool, and so Kmalloc, looks for free memory. One
 * method serves every pool. docs/kernel/memory-allocators.md helps to choose
 * one. */
#define TKM_MPL_BEST_FIT 0 /* The smallest free area that fits */
#define TKM_MPL_HALF_FIT 1 /* Lists by power of 2, in constant time */
#define TKM_MPL_TLSF 2     /* Lists by eighths of a power of 2, likewise */
#define TKM_MPL_O1HEAP 3   /* Half-Fit, sizes rounded up to a power of 2 */
#define TKM_MPL_SYS_HEAP 4 /* Half-Fit, after 3 areas that may not fit */
#ifndef TKM_MPL_ALLOCATOR
#define TKM_MPL_ALLOCATOR TKM_MPL_BEST_FIT
#endif
_Static_assert(TKM_MPL_ALLOCATOR == TKM_MPL_BEST_FIT ||
                   TKM_MPL_ALLOCATOR == TKM_MPL_HALF_FIT ||
                   TKM_MPL_ALLOCATOR == TKM_MPL_TLSF ||
                   TKM_MPL_ALLOCATOR == TKM_MPL_O1HEAP ||
                   TKM_MPL_ALLOCATOR == TKM_MPL_SYS_HEAP,
               "TKM_MPL_ALLOCATOR must be one of the methods above.");

/* 1 gives the kernel objects a DS object name (TA_DSNAME, td_ref_dsname(),
 * td_set_dsname()), 8 bytes for each object. 0 leaves them out. */
#ifndef TKM_USE_DSNAME
#define TKM_USE_DSNAME 0
#endif
_Static_assert(TKM_USE_DSNAME == 0 || TKM_USE_DSNAME == 1,
               "TKM_USE_DSNAME must be 0 or 1.");

/* The number of physical timers (TK_MAX_PTIMER), from 0 to what the board has:
 * 4 on a board with a TIMER block of the RP2350, 1 on a board with the RTC of
 * QEMU virt, and 0 on any other and without an interrupt controller. The
 * default is the highest number, or 0 if a CFN_MAX_INTNO of the application
 * does not cover their interrupts: an application that uses no physical timer
 * may have a small one. */
#if defined(TKM_BOARD_RP2350_TIMER_BASE_ADDRESS) &&                            \
    defined(TKM_BOARD_XH3IRQ_SOURCE_COUNT)
#define TKM_PTIMER_COUNT_MAX 4
#define TKM_PTIMER_FIRST_INTNO TKM_BOARD_RP2350_TIMER_FIRST_INTNO
#elif defined(TKM_BOARD_GOLDFISH_RTC_BASE_ADDRESS) &&                          \
    defined(TKM_BOARD_PLIC_BASE_ADDRESS)
#define TKM_PTIMER_COUNT_MAX 1
#define TKM_PTIMER_FIRST_INTNO TKM_BOARD_GOLDFISH_RTC_INTNO
#else
#define TKM_PTIMER_COUNT_MAX 0
#define TKM_PTIMER_FIRST_INTNO 0
#endif
#ifndef TKM_PTIMER_COUNT
#if TKM_PTIMER_FIRST_INTNO + TKM_PTIMER_COUNT_MAX <= CFN_MAX_INTNO
#define TKM_PTIMER_COUNT TKM_PTIMER_COUNT_MAX
#else
#define TKM_PTIMER_COUNT 0
#endif
#endif
#if TKM_PTIMER_COUNT < 0 || TKM_PTIMER_COUNT > TKM_PTIMER_COUNT_MAX
#error "TKM_PTIMER_COUNT must be from 0 to the physical timers of the board"
#endif

/* The level of EnableInt() for the interrupts of all physical timers. */
#ifndef TKM_PTIMER_LEVEL
#define TKM_PTIMER_LEVEL 1
#endif

/* The maker code and the product ID that tk_ref_ver() reports in T_RVER, 16
 * bits each. The defaults, 0 and 0, are the identity of the reference code that
 * TRON Forum provides (see the specification of tk_ref_ver): a product built on
 * this kernel sets the maker code that TRON Forum assigned to its provider, and
 * a product ID of its own. */
#ifndef TKM_VER_MAKER
#define TKM_VER_MAKER 0
#endif
#ifndef TKM_VER_PRID
#define TKM_VER_PRID 0
#endif
_Static_assert(TKM_VER_MAKER >= 0 && TKM_VER_MAKER <= 0xFFFF,
               "TKM_VER_MAKER must fit the 16 bits of T_RVER.maker.");
_Static_assert(TKM_VER_PRID >= 0 && TKM_VER_PRID <= 0xFFFF,
               "TKM_VER_PRID must fit the 16 bits of T_RVER.prid.");

/* Settings defined by the specification but not yet implemented by this
 * kernel. Defining these has no effect. */
/* Lowest address of the area dynamically managed by uT-Kernel memory management
 * function */
// #define CFN_SYSTEMAREA_TOP 0
/* Highest address of the area dynamically managed by uT-Kernel memory
 * management function */
// #define CFN_SYSTEMAREA_END 0
/* System timer interrupt period (milliseconds). Ticks are fixed at 10 ms in
 * TICK_COUNTS in timer.c, tkmc_ms_to_ticks in timer.h and TTimPeriod in
 * sysconf.c. */
// #define CFN_TIMER_PERIOD 10
/* Maximum number of open devices (open device descriptors) */
#ifndef CFN_MAX_OPNDEV
#define CFN_MAX_OPNDEV 16
#endif

/* Maximum number of device requests that have been started and not yet waited
 * for to the end */
#ifndef CFN_MAX_REQDEV
#define CFN_MAX_REQDEV 16
#endif

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_0194865E_691A_7E72_BAEC_34AA8041878E */
