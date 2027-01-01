/*
 * SPDX-FileCopyrightText: 2025 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01946E67_323D_7643_BC6D_0CBFBCC20897
#define UUID_01946E67_323D_7643_BC6D_0CBFBCC20897

#include <sys/config.h>
#include <tsukumo_board.h>

/* Device Driver Functions */
#define TK_SUPPORT_TASKEVENT TRUE /* Support of task event */
#define TK_SUPPORT_DISWAI TRUE    /* Support of disabling wait */
#define TK_SUPPORT_IOPORT TRUE    /* Support of I/O port access */
#define TK_SUPPORT_MICROWAIT TRUE /* Support of micro wait */

/* Power Management Functions */
#define TK_SUPPORT_LOWPOWER TRUE /* Support of power management functions */

/* Static/dynamic Memory Management Functions */
#define TK_SUPPORT_USERBUF                                                     \
  TRUE /* Support of user-specified buffer (TA_USERBUF) */
#define TK_SUPPORT_AUTOBUF                                                     \
  FALSE /* Support of automatic buffer allocation (No TA_USERBUF               \
           specification) */
#define TK_SUPPORT_MEMLIB TRUE /* Support of memory allocation library */

/* Task Exception Handling Functions */
#define TK_SUPPORT_TASKEXCEPTION                                               \
  TRUE /* Support of task exception handling functions */

/* Subsystem Management Functions. Both FALSE: the specification makes a
 * subsystem's extended SVC handler serve the requests of applications, and the
 * kernel has no entry that calls it. tk_def_ssy, tk_ref_ssy and tk_evt_ssy are
 * still provided, outside the profile. */
#define TK_SUPPORT_SUBSYSTEM                                                   \
  FALSE /* Support of subsystem management functions */
#define TK_SUPPORT_SSYEVENT FALSE /* Support of subsystem event processing */

/*System Configuration Information Acquisition Functions */
#define TK_SUPPORT_SYSCONF                                                     \
  TRUE /* Support of system configuration information management functions */

/* Supporting 64-bit and 16-bit CPUs */
#define TK_HAS_DOUBLEWORD TRUE /* Support of 64-bit data types (D, UD, VD) */
#define TK_SUPPORT_USEC TRUE   /* Support of microsecond */
#define TK_SUPPORT_LARGEDEV                                                    \
  TRUE /* Support of large mass-storage device (64-bit) */
#define TK_SUPPORT_SERCD TRUE /* Support of sub error code */

/* Interrupt Management Functions */
/* EnableInt() (whose level is the priority in the interrupt controller),
 * DisableInt(), CheckInt(), ClearInt(), EndOfInt(), SetCtrlIntLevel() and
 * GetCtrlIntLevel() are provided with a PLIC and with Xh3irq, and none of them
 * without an interrupt controller (docs/kernel/interrupts.md). The CPU has no
 * interrupt mask level, so SetCpuIntLevel() and GetCpuIntLevel() are not
 * provided.
 */
#if defined(TKM_BOARD_PLIC_BASE_ADDRESS) ||                                    \
    defined(TKM_BOARD_XH3IRQ_SOURCE_COUNT)
#define TK_SUPPORT_INTCTRL TRUE /* Interrupt controller management */
#define TK_HAS_ENAINTLEVEL TRUE /* Can specify interrupt priority level */
#define TK_SUPPORT_CTRLINTLEVEL                                                \
  TRUE /* Support of interrupt controller mask level */
#else
#define TK_SUPPORT_INTCTRL FALSE
#define TK_HAS_ENAINTLEVEL FALSE
#define TK_SUPPORT_CTRLINTLEVEL FALSE
#endif
#define TK_SUPPORT_CPUINTLEVEL FALSE /* Support of CPU interrupt mask level */
#define TK_SUPPORT_INTMODE FALSE     /* Support of setting interrupt mode */

/* Memory Cache Control Functions */
#define TK_SUPPORT_CACHECTRL                                                   \
  TRUE /* Support of memory cache control functions */
#define TK_SUPPORT_SETCACHEMODE TRUE /* Support of set cache mode function */
#define TK_SUPPORT_WBCACHE FALSE     /* Support of write-back cache */
#define TK_SUPPORT_WTCACHE FALSE     /* Support of write-through cache */

/* FPU(COP) Support Functions */
#ifdef TKERNEL_SUPPORT_FPU
#if TKERNEL_FPU_FLEN != 32 && TKERNEL_FPU_FLEN != 64
#error "TKERNEL_FPU_FLEN must be 32 or 64"
#endif
#if defined(__riscv_flen) && __riscv_flen != TKERNEL_FPU_FLEN
#error "TKERNEL_FPU_FLEN must be the width of the f registers of the CPU"
#endif
#define TK_SUPPORT_FPU TRUE  /* Support of FPU */
#define TK_SUPPORT_COP0 TRUE /* Support of co-processor number 0 */
#else
#define TK_SUPPORT_FPU FALSE  /* Support of FPU */
#define TK_SUPPORT_COP0 FALSE /* Support of co-processor number 0 */
#endif
#define TK_SUPPORT_COP1 FALSE /* Support of co-processor number 1 */
#define TK_SUPPORT_COP2 FALSE /* Support of co-processor number 2 */
#define TK_SUPPORT_COP3 FALSE /* Support of co-processor number 3 */

/* Miscellaneous Functions */
#define TK_SUPPORT_ASM                                                         \
  TRUE /* Support of assembly language task/interrupt handlers */
#define TK_SUPPORT_REGOPS                                                      \
  TRUE /* Support for task-register manipulation functions */
#define TK_ALLOW_MISALIGN FALSE /* Memory misalign access is permitted */
#define TK_BIGENDIAN FALSE      /* Is big endian (Must be defined) */
#define TK_TRAP_SVC FALSE /* Use CPU Trap instruction for system call entry */
#define TK_HAS_SYSSTACK FALSE /* Task has a separate system stack */
/* The physical timers are the hardware timers of the board that the system tick
 * leaves free. sys/config.h sets their number. */
#if TKM_PTIMER_COUNT > 0
#define TK_SUPPORT_PTIMER TRUE /* Support of physical timer function */
#else
#define TK_SUPPORT_PTIMER FALSE
#endif
#define TK_SUPPORT_UTC TRUE      /* Support of UNIX time */
#define TK_SUPPORT_TRONTIME TRUE /* Support of TRON time */

/* Debugger Support Functions */
#if TKM_USE_DSNAME
#define TK_SUPPORT_DSNAME TRUE /* Support of DS object name */
#else
#define TK_SUPPORT_DSNAME FALSE
#endif
#define TK_SUPPORT_DBGSPT TRUE /* Support of uT-Kernel/DS */

/* Service Profile Items that Represent Values */
#define TK_SPECVER_MAGIC 6
#define TK_SPECVER_MAJOR 3
#define TK_SPECVER_MINOR 0
#define TK_SPECVER ((TK_SPECVER_MAJOR * 256) | TK_SPECVER_MINOR)
#define TK_MAX_TSKPRI CFN_MAX_PRI
#define TK_WAKEUP_MAXCNT 4095
#define TK_SEMAPHORE_MAXCNT 32767
#define TK_SUSPEND_MAXCNT 4095
#define TK_MEM_RNG0 0
#define TK_MEM_RNG1 0
#define TK_MEM_RNG2 0
#define TK_MEM_RNG3 0
#define TK_MAX_PTIMER TKM_PTIMER_COUNT

#endif /* UUID_01946E67_323D_7643_BC6D_0CBFBCC20897 */
