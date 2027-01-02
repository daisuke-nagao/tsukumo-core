/*
 * SPDX-FileCopyrightText: 2025 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01946FAC_8E45_7658_B009_C10ED747A05C
#define UUID_01946FAC_8E45_7658_B009_C10ED747A05C

#include <sys/config.h>

// clang-format off
#include <tk/typedef.h>
// clang-format on
#include <tk/errno.h>

#include <sys/profile.h>

#include <sys/cache.h>
#include <sys/interrupt.h>
#include <sys/ioport.h>
#include <sys/power.h>

#include <tsukumo_board.h>

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

#ifdef TKERNEL_CHECK_CONST
#define CONST const
#else
#define CONST
#endif /* TKERNEL_CHECK_CONST */

#define TA_ASM 0x00000000UL    /* Program by assembler */
#define TA_HLNG 0x00000001UL   /* Program by high level programming language */
#define TA_SSTKSZ 0x00000002UL /* Specify system stack size */
#define TA_USERSTACK 0x00000004UL /* Specify user stack pointer */
#define TA_USERBUF 0x00000020UL   /* Specify user buffer */
#define TA_DSNAME 0x00000040UL    /* Use object name */

#define TA_RNG0 0x00000000UL /* Execute by protection level 0 */
#define TA_RNG1 0x00000100UL /* Execute by protection level 1 */
#define TA_RNG2 0x00000200UL /* Execute by protection level 2 */
#define TA_RNG3 0x00000300UL /* Execute by protection level 3 */

#define TA_COP0 0x00001000U /* Use coprocessor (ID=0) */
#define TA_COP1 0x00002000U /* Use coprocessor (ID=1) */
#define TA_COP2 0x00004000U /* Use coprocessor (ID=2) */
#define TA_COP3 0x00008000U /* Use coprocessor (ID=3) */
#define TA_FPU TA_COP0      /* Use the FPU, which is coprocessor 0 */

#define TA_TFIFO 0x00000000    /* Manage waiting tasks in FIFO order */
#define TA_TPRI 0x00000001     /* Manage waiting tasks in order of priority */
#define TA_INHERIT 0x00000002  /* Mutex: priority inheritance protocol */
#define TA_CEILING 0x00000003  /* Mutex: priority ceiling protocol */
#define TA_WSGL 0x00000000     /* Do not allow waiting of multiple tasks */
#define TA_WMUL 0x00000008     /* Allow waiting of multiple tasks */
#define TA_NODISWAI 0x00000080 /* Prohibit wait disable */

#define TA_FIRST                                                               \
  0x00000000 /* Prioritise the task at the head of the wait queue */
#define TA_CNT                                                                 \
  0x00000002 /* Prioritise the task with the smallest request count */

#define TA_MFIFO 0x00000000 /* Manage messages in FIFO order */
#define TA_MPRI 0x00000002  /* Manage messages in order of priority */

/*
 * TSK_SELF is 0. Only tk_ref_tsk, tk_chg_pri and tk_can_wup accept it.
 * tk_sta_tsk, tk_wup_tsk, tk_rel_wai, tk_del_tsk, tk_ter_tsk, tk_sus_tsk,
 * tk_rsm_tsk, tk_frsm_tsk, tk_get_reg, tk_set_reg, tk_get_cpr and tk_set_cpr
 * refuse 0 from a task with E_OBJ, as a request on the calling task, and with
 * E_ID from an ISR or before the first task (the last four give E_CTX to an ISR
 * first); everywhere else 0 is an invalid ID (E_ID). See
 * docs/kernel/api-support-status.md.
 */
#define TSK_SELF 0 /* The calling task, for an API that accepts it */

#define TTS_NOEXS 0x0000
#define TTS_RUN 0x0001
#define TTS_RDY 0x0002
#define TTS_WAI 0x0004
#define TTS_SUS 0x0008
#define TTS_WAS 0x000c
#define TTS_DMT 0x0010
#define TTS_NODISWAI 0x0080

#define TTW_SLP 0x00000001  /**< Waiting due to `tk_slp_tsk` */
#define TTW_DLY 0x00000002  /**< Waiting due to `tk_dly_tsk` */
#define TTW_SEM 0x00000004  /**< Waiting due to `tk_wai_sem` */
#define TTW_FLG 0x00000008  /**< Waiting due to `tk_wai_flg` */
#define TTW_MBX 0x00000040  /**< Waiting due to `tk_rcv_mbx` */
#define TTW_MTX 0x00000080  /**< Waiting due to `tk_loc_mtx` */
#define TTW_SMBF 0x00000100 /**< Waiting due to `tk_snd_mbf` */
#define TTW_RMBF 0x00000200 /**< Waiting due to `tk_rcv_mbf` */
// #define TTW_CAL   0x00000400  Reserved
// #define TTW_ACP   0x00000800  Reserved
// #define TTW_RDV   0x00001000  Reserved
// #define TTW_CAL_RDV  TTW_CAL|TTW_RDV  Reserved
#define TTW_MPF 0x00002000 /**< Waiting due to `tk_get_mpf` */
#define TTW_MPL 0x00004000 /**< Waiting due to `tk_get_mpl` */
#define TTW_EV1 0x00010000 /**< Waiting for Task Event #1 */
#define TTW_EV2 0x00020000 /**< Waiting for Task Event #2 */
#define TTW_EV3 0x00040000 /**< Waiting for Task Event #3 */
#define TTW_EV4 0x00080000 /**< Waiting for Task Event #4 */
#define TTW_EV5 0x00100000 /**< Waiting for Task Event #5 */
#define TTW_EV6 0x00200000 /**< Waiting for Task Event #6 */
#define TTW_EV7 0x00400000 /**< Waiting for Task Event #7 */
#define TTW_EV8 0x00800000 /**< Waiting for Task Event #8 */
#define TTX_SVC 0x80000000 /**< Extended SVC calls; not a wait (tk_dis_wai) */

#define TWF_ANDW 0x00   /* AND wait */
#define TWF_ORW 0x01    /* OR wait */
#define TWF_CLR 0x10    /* Clear all */
#define TWF_BITCLR 0x20 /* Clear only condition bits */

// tk_cre_tsk returns E_PAR for a NULL packet. Otherwise, invalid attribute
// bits (including reserved TA_SSTKSZ) yield E_RSATR; TA_USERSTACK or omitted
// TA_USERBUF yields E_NOSPT. Attribute checks precede field validation.
// The caller supplies writable storage and keeps it valid until task deletion.
// stksz is in bytes and must exceed the initial frame, which has 128 bytes on
// RV32 and 256 on RV64, plus the 144 or 272 bytes of the floating-point
// registers with TA_FPU. The numerical end address (bufptr address plus stksz)
// must not wrap and must be 16-byte aligned; bufptr itself need not be 16-byte
// aligned. After checking attributes, tk_cre_tsk returns E_PAR for a NULL
// bufptr, a size of that sum or less, or a wrapping or misaligned end.
// See docs/kernel/behavior.md.
typedef struct T_CTSK {
  void *exinf; /* Extended Information */
  ATR tskatr;  /* Task Attribute  */
  FP task;     /* Task Start Address */
  PRI itskpri; /* Initial Task Priority */
  SZ stksz;    /* Stack Size */
#if TKM_USE_DSNAME
  UB dsname[8]; /* DS Object Name (TA_DSNAME) */
#endif
  void *bufptr; /* Buffer Pointer */
} T_CTSK;

// Termination requires a current task, interrupts and dispatch enabled, and
// execution outside an ISR. A valid call does not return: it switches to the
// next task without enabling interrupts first. Invalid calls stop the system
// before changing the TCB or queues.
extern void tk_ext_tsk(void);
extern void tk_exd_tsk(void);
extern ID tk_cre_tsk(CONST T_CTSK *pk_ctsk);
extern ER tk_sta_tsk(ID tskid, INT stacd);
extern ER tk_del_tsk(ID tskid);
extern ER tk_ter_tsk(ID tskid);
extern ER tk_dly_tsk(RELTIM dlytm);
extern ER tk_dly_tsk_u(RELTIM_U dlytm_u);
extern ER tk_slp_tsk(TMO tmout);
extern ER tk_slp_tsk_u(TMO_U tmout_u);
extern ER tk_rel_wai(ID tskid);
extern ER tk_wup_tsk(ID tskid);
extern INT tk_can_wup(ID tskid);
extern ER tk_sus_tsk(ID tskid);
extern ER tk_rsm_tsk(ID tskid);
extern ER tk_frsm_tsk(ID tskid);

// One general register or CSR of the CPU, which has 32 bits on RV32 and 64 on
// RV64. INT and UINT have 32 bits on both.
#if defined(__riscv) && __riscv_xlen == 64
typedef UD tkm_ureg;
#else
typedef UW tkm_ureg;
#endif

// The registers of a task that is not running (see
// docs/kernel/behavior.md#task-registers). T_REGS is the general registers the
// task saves when it stops, in the order of the saved frame; the zero register,
// sp, gp and tp are not in it. T_EIT is the pc the task resumes at, and T_CREGS
// the sp it resumes with.
typedef struct T_REGS {
  tkm_ureg ra;                                       /* x1 */
  tkm_ureg t0, t1, t2;                               /* x5 - x7 */
  tkm_ureg s0, s1;                                   /* x8, x9 */
  tkm_ureg a0, a1, a2, a3, a4, a5, a6, a7;           /* x10 - x17 */
  tkm_ureg s2, s3, s4, s5, s6, s7, s8, s9, s10, s11; /* x18 - x27 */
  tkm_ureg t3, t4, t5, t6;                           /* x28 - x31 */
} T_REGS;
typedef struct T_EIT {
  tkm_ureg pc; /* mepc */
} T_EIT;
typedef struct T_CREGS {
  tkm_ureg sp; /* x2 */
} T_CREGS;
extern ER tk_get_reg(ID tskid, T_REGS *pk_regs, T_EIT *pk_eit,
                     T_CREGS *pk_cregs);
extern ER tk_set_reg(ID tskid, CONST T_REGS *pk_regs, CONST T_EIT *pk_eit,
                     CONST T_CREGS *pk_cregs);

#if TK_SUPPORT_COP0
// One floating-point register of the CPU, as bits: 64 with the D extension, and
// 32 without it. With 64, a float is in the lower half, below 32 bits of 1.
#if TKERNEL_FPU_FLEN == 64
typedef UD tkm_freg;
#else
typedef UW tkm_freg;
#endif

// The floating-point registers of a TA_FPU task that is not running. The FPU is
// the coprocessor 0, and the kernel knows no other.
typedef struct T_COP0REG {
  tkm_freg f[32]; /* f0 - f31 */
  UW fcsr;        /* Rounding mode and exception flags */
} T_COP0REG;
typedef struct T_COPREGS {
  T_COP0REG cop0;
} T_COPREGS;
extern ER tk_get_cpr(ID tskid, INT copno, T_COPREGS *pk_copregs);
extern ER tk_set_cpr(ID tskid, INT copno, CONST T_COPREGS *pk_copregs);
#endif

// tk_dis_wai returns what the task waits for after the call, in the bits of
// tskwait of tk_ref_tsk (0 if it does not wait), or an error code.
extern INT tk_dis_wai(ID tskid, UW waitmask);
extern ER tk_ena_wai(ID tskid);

// Task events: each task keeps which of its events 1 to 8 occurred, and not how
// often. tk_sig_tev sets the event tskevt of a task; tk_ref_tsk reports the
// events that occurred in tskevent, bit n - 1 for event n. tk_wai_tev waits
// until one of the events in waiptn (the same bits) has occurred, clears them,
// and returns the events that had occurred before it cleared them, or an error
// code.
extern ER tk_sig_tev(ID tskid, INT tskevt);
extern INT tk_wai_tev(UINT waiptn, TMO tmout);
extern INT tk_wai_tev_u(UINT waiptn, TMO_U tmout_u);

// What tk_ref_tsk returns.
typedef struct T_RTSK {
  void *exinf;   /* Extended information */
  PRI tskpri;    /* Current priority */
  PRI tskbpri;   /* Base priority */
  UINT tskstat;  /* Task state (TTS_xxx) */
  UW tskwait;    /* Wait factor (TTW_xxx), 0 unless the task waits */
  ID wid;        /* ID of the object waited for, 0 unless the task waits */
  INT wupcnt;    /* Number of queued wake-up requests */
  INT suscnt;    /* Nesting of forced waits */
  UW waitmask;   /* Wait factors that are disabled */
  UINT texmask;  /* Enabled task exceptions */
  UINT tskevent; /* Task events that occurred */
} T_RTSK;

extern ER tk_ref_tsk(ID tskid, T_RTSK *pk_rtsk);

#define TPRI_INI 0 /* tk_chg_pri: the priority the task was created with */

extern ER tk_chg_pri(ID tskid, PRI tskpri);

extern ID tk_get_tid(void);

// Task exceptions. The handler texhdr(texcd) that tk_def_tex defines for a task
// runs in that task when the code texcd is enabled (tk_ena_tex) and raised
// (tk_ras_tex). Code n, 0 to 31, is the bit 1 << n of texptn, pendtex and
// texmask; code 0 is the most urgent. tk_def_tex refuses a task made with
// TA_RNG0 (E_OBJ), as the specification says. The kernel runs TA_RNG1 to
// TA_RNG3 as it runs TA_RNG0, so a task that has a handler is made with one of
// them. A handler has not ended until tk_end_tex ends it. tk_end_tex returns
// the pending code with the highest priority, or 0 if none is pending; with
// enatex FALSE and a code pending it takes that code in instead of ending the
// handler. A task that has a handler needs more stack than one without; see
// docs/kernel/behavior.md.
typedef struct T_DTEX {
  ATR texatr; /* Task exception handler attribute */
  FP texhdr;  /* Task exception handler address */
} T_DTEX;

typedef struct T_RTEX {
  UINT pendtex; /* Task exceptions that are raised and not yet handled */
  UINT texmask; /* Task exceptions that are enabled */
} T_RTEX;

extern ER tk_def_tex(ID tskid, CONST T_DTEX *pk_dtex);
extern ER tk_ena_tex(ID tskid, UINT texptn);
extern ER tk_dis_tex(ID tskid, UINT texptn);
extern ER tk_ras_tex(ID tskid, INT texcd);
extern INT tk_end_tex(BOOL enatex);
extern ER tk_ref_tex(ID tskid, T_RTEX *pk_rtex);

// A subsystem is defined for the event function: tk_evt_ssy() calls it. The
// kernel has no extended SVC entry, so it only keeps svchdr and breakfn, and
// never calls them. ssyatr has no system attribute; any nonzero value is
// E_RSATR. ssypri is 1 (the highest) to CFN_MAX_SSYPRI. The subsystem IDs are 1
// to CFN_MAX_SSYID (IDs 1 to 9 are reserved for uT-Kernel by the
// specification, and the kernel accepts them).
typedef struct T_DSSY {
  ATR ssyatr; /* Subsystem attribute */
  PRI ssypri; /* Subsystem priority */
  FP svchdr;  /* Extended SVC handler address */
  FP breakfn; /* Break function address */
  FP eventfn; /* Event function address */
} T_DSSY;

typedef struct T_RSSY {
  PRI ssypri; /* Subsystem priority */
} T_RSSY;

extern ER tk_def_ssy(ID ssid, CONST T_DSSY *pk_dssy);
extern ER tk_evt_ssy(ID ssid, INT evttyp, INT info);
extern ER tk_ref_ssy(ID ssid, T_RSSY *pk_rssy);

// The events that tk_evt_ssy() sends for the device management. evttyp is odd
// for the ones that call the subsystems from the highest priority down, even
// for the other direction (see tk_evt_ssy()).
#define TSEVT_SUSPEND_BEGIN 1 /* Before the devices are suspended */
#define TSEVT_SUSPEND_DONE 2  /* After the devices were suspended */
#define TSEVT_RESUME_BEGIN 3  /* Before the devices are resumed */
#define TSEVT_RESUME_DONE 4   /* After the devices were resumed */
#define TSEVT_DEVICE_REGIST 5 /* A device was registered or updated */
#define TSEVT_DEVICE_DELETE 6 /* A device was deleted */

// Device management. A device is registered with tk_def_dev() for the physical
// device name: 1 to L_DEVNM ASCII letters. Its subunits (logical devices) have
// the IDs devid + 1 to devid + nsub.
#define L_DEVNM 8 /* The length of a device name */

#define TD_PROTECT 0x8000   /* Write protected */
#define TD_REMOVABLE 0x4000 /* Removable media */
#define TD_DEVKIND 0x00ff   /* Device or media kind */
#define TD_DEVTYPE 0x00f0   /* Device type */

#define TDK_UNDEF 0x0000 /* Undefined or unknown */
#define TDK_DISK 0x0010  /* Disk device */

#define TDK_DISK_UNDEF 0x0010 /* Other disk */
#define TDK_DISK_RAM 0x0011   /* RAM disk */
#define TDK_DISK_ROM 0x0012   /* ROM disk */
#define TDK_DISK_FLA 0x0013   /* Flash ROM and other silicon disks */
#define TDK_DISK_FD 0x0014    /* Floppy disk */
#define TDK_DISK_HD 0x0015    /* Hard disk */
#define TDK_DISK_CDROM 0x0016 /* CD-ROM */

// The attributes of a driver (T_DDEV drvatr). The kernel defines no
// implementation-specific attribute, so any other bit is E_RSATR. TDA_DEV_D
// is E_NOSPT without TK_SUPPORT_LARGEDEV, which this kernel has.
#define TDA_OPENREQ 0x0001 /* Call the open and close functions every time */
#define TDA_TMO_U 0x0002   /* The driver's time limits are in microseconds */
#define TDA_DEV_D 0x0004   /* 64-bit device */

// The commands of a request packet.
#define TDC_READ 1  /* Read request */
#define TDC_WRITE 2 /* Write request */

// The registration of a device driver. The driver functions (openfn, closefn,
// execfn, waitfn, abortfn, eventfn) are kept for the calls that open, read and
// write the device; tk_def_dev() does not call them.
typedef struct t_ddev {
  void *exinf; /* Extended information */
  ATR drvatr;  /* Driver attribute */
  ATR devatr;  /* Device attribute */
  INT nsub;    /* Number of subunits, 0 to 255 */
  SZ blksz;    /* Block size of the device-specific data, -1 if unknown */
  FP openfn;   /* Open function */
  FP closefn;  /* Close function */
  FP execfn;   /* Start function */
  FP waitfn;   /* Completion wait function */
  FP abortfn;  /* Abort function */
  FP eventfn;  /* Event function */
} T_DDEV;

typedef struct t_idev {
  ID evtmbfid; /* Event notification message buffer ID, 0 if there is none */
} T_IDEV;

// The request packets that the driver functions get.
typedef struct t_devreq {
  struct t_devreq *next; /* In: the link of the packets (NULL: the end) */
  void *exinf;           /* Extended information, for the driver */
  ID devid;              /* In: the device ID */
  INT cmd : 4;           /* In: TDC_READ or TDC_WRITE */
  BOOL abort : 1;        /* In: TRUE when an abort was requested */
  W start;               /* In: the first data number */
  SZ size;               /* In: the size of the request */
  void *buf;             /* In: the buffer */
  SZ asize;              /* Out: the size of the result */
  ER error;              /* Out: the error of the result */
} T_DEVREQ;

typedef struct t_devreq_d {
  struct t_devreq_d *next; /* In: the link of the packets (NULL: the end) */
  void *exinf;             /* Extended information, for the driver */
  ID devid;                /* In: the device ID */
  INT cmd : 4;             /* In: TDC_READ or TDC_WRITE */
  BOOL abort : 1;          /* In: TRUE when an abort was requested */
  D start_d;               /* In: the first data number, 64 bits */
  SZ size;                 /* In: the size of the request */
  void *buf;               /* In: the buffer */
  SZ asize;                /* Out: the size of the result */
  ER error;                /* Out: the error of the result */
} T_DEVREQ_D;

// What tk_ref_dev() and tk_oref_dev() give for a device or one of its subunits.
typedef struct t_rdev {
  ATR devatr; /* Device attribute */
  SZ blksz;   /* Block size of the device-specific data, -1 if unknown */
  INT nsub;   /* Number of subunits of the physical device */
  INT subno;  /* 0: the physical device, 1 to nsub: the subunit number + 1 */
} T_RDEV;

// One physical device in the list that tk_lst_dev() gives. devnm has no NUL
// when the name is L_DEVNM letters long.
typedef struct t_ldev {
  ATR devatr;        /* Device attribute */
  SZ blksz;          /* Block size of the device-specific data, -1 if unknown */
  INT nsub;          /* Number of subunits */
  UB devnm[L_DEVNM]; /* Physical device name */
} T_LDEV;

extern ID tk_def_dev(CONST UB *devnm, CONST T_DDEV *ddev, T_IDEV *idev);
extern ER tk_ref_idv(T_IDEV *idev);
extern ID tk_get_dev(ID devid, UB *devnm);
extern ID tk_ref_dev(CONST UB *devnm, T_RDEV *rdev);
extern ID tk_oref_dev(ID dd, T_RDEV *rdev);
extern INT tk_lst_dev(T_LDEV *ldev, INT start, INT ndev);

// The open mode of tk_opn_dev(): one of TD_READ, TD_WRITE and TD_UPDATE, and at
// most one exclusion.
#define TD_READ 0x0001   /* Read only */
#define TD_WRITE 0x0002  /* Write only */
#define TD_UPDATE 0x0003 /* Read and write */
#define TD_EXCL 0x0100   /* No other open */
#define TD_WEXCL 0x0200  /* No other open for writing */
#define TD_REXCL 0x0400  /* No other open for reading */

#define TD_EJECT 0x0001 /* The option of tk_cls_dev(): eject the media */

// The mode of tk_sus_dev().
#define TD_SUSPEND 0x0001 /* Suspend */
#define TD_DISSUS 0x0002  /* Forbid suspending */
#define TD_ENASUS 0x0003  /* Allow suspending */
#define TD_CHECK 0x0004   /* Only get the count of requests that forbid it */
#define TD_FORCE                                                               \
  0x8000 /* With TD_SUSPEND: suspend although it is forbidden                  \
          */

// The driver request events: tk_sus_dev() sends the negative ones, and
// tk_evt_dev() takes the positive ones.
#define TDV_SUSPEND (-1) /* Suspend */
#define TDV_RESUME (-2)  /* Resume */
#define TDV_CARDEVT 1    /* Reserved */
#define TDV_USBEVT 2     /* USB event */

// The attribute data numbers that all devices share: a start of -1 to -99. They
// are for the interface between an application and a driver. The kernel passes
// them on and uses none of them. A driver returns E_PAR for a number that it
// does not support.
#define TDN_EVENT (-1)      /* RW ID: Event notification message buffer */
#define TDN_DISKINFO (-2)   /* R- DiskInfo: Disk information */
#define TDN_DISPSPEC (-3)   /* Reserved */
#define TDN_PCMCIAINFO (-4) /* Reserved */
#define TDN_DISKINFO_D (-5) /* R- DiskInfo_D: Disk information, 64 bits */

typedef enum {
  DiskFmt_STD = 0,  /* Standard, such as a hard disk */
  DiskFmt_CDROM = 4 /* CD-ROM, 640 MB */
} DiskFormat;

// The data of TDN_DISKINFO.
typedef struct {
  DiskFormat format; /* Format of the disk */
  UW protect : 1;    /* 1: write protected */
  UW removable : 1;  /* 1: removable */
  UW rsv : 30;       /* Reserved, always 0 */
  W blocksize;       /* Bytes of a block */
  W blockcont;       /* Number of blocks */
} DiskInfo;

// The data of TDN_DISKINFO_D.
typedef struct diskinfo_d {
  DiskFormat format;  /* Format of the disk */
  BOOL protect : 1;   /* 1: write protected */
  BOOL removable : 1; /* 1: removable */
  UW rsv : 30;        /* Reserved, always 0 */
  W blocksize;        /* Bytes of a block */
  D blockcont_d;      /* Number of blocks, 64 bits */
} DiskInfo_D;

// The types of the events that a driver reports to the message buffer of
// TDN_EVENT. 0x01 to 0x2F are basic events, 0x30 to 0x7F system events, 0x80 to
// 0xFF events with T_DEVEVT_EX, and 0x100 to 0xFFFF are for the user.
typedef enum tdevttyp {
  TDE_unknown = 0,      /* Undefined */
  TDE_MOUNT = 0x01,     /* A medium was inserted */
  TDE_EJECT = 0x02,     /* A medium was ejected */
  TDE_POWEROFF = 0x31,  /* The power switch was turned off */
  TDE_POWERLOW = 0x32,  /* The remaining power is low */
  TDE_POWERFAIL = 0x33, /* The power failed */
  TDE_POWERSUS = 0x34   /* Automatic suspend */
} TDEvtTyp;

// The messages of the events. Each type of event may add data at the end.
typedef struct t_devevt {
  TDEvtTyp evttyp; /* Event type */
} T_DEVEVT;

typedef struct t_devevt_id {
  TDEvtTyp evttyp; /* Event type */
  ID devid;        /* Device ID */
} T_DEVEVT_ID;

typedef struct t_devevt_ex {
  TDEvtTyp evttyp; /* Event type */
  ID devid;        /* Device ID */
  UB exdat[16];    /* Extended information */
} T_DEVEVT_EX;

extern ID tk_opn_dev(CONST UB *devnm, UINT omode);
extern ER tk_cls_dev(ID dd, UINT option);
extern ID tk_rea_dev(ID dd, W start, void *buf, SZ size, TMO tmout);
extern ER tk_srea_dev(ID dd, W start, void *buf, SZ size, SZ *asize);
extern ID tk_wri_dev(ID dd, W start, CONST void *buf, SZ size, TMO tmout);
extern ER tk_swri_dev(ID dd, W start, CONST void *buf, SZ size, SZ *asize);
extern ID tk_wai_dev(ID dd, ID reqid, SZ *asize, ER *ioer, TMO tmout);
extern ID tk_rea_dev_du(ID dd, D start_d, void *buf, SZ size, TMO_U tmout_u);
extern ER tk_srea_dev_d(ID dd, D start_d, void *buf, SZ size, SZ *asize);
extern ID tk_wri_dev_du(ID dd, D start_d, CONST void *buf, SZ size,
                        TMO_U tmout_u);
extern ER tk_swri_dev_d(ID dd, D start_d, CONST void *buf, SZ size, SZ *asize);
extern ID tk_wai_dev_u(ID dd, ID reqid, SZ *asize, ER *ioer, TMO_U tmout_u);
extern INT tk_sus_dev(UINT mode);
extern INT tk_evt_dev(ID devid, INT evttyp, void *evtinf);

// What tk_ref_ver returns. maker and prid are TKM_VER_MAKER and TKM_VER_PRID
// (sys/config.h), 0 unless the application sets them; 0 and 0 identify the
// reference code of TRON Forum, so a product sets its own. The kernel has no
// product version or product number to report, so those fields are 0. spver
// holds TK_SPECVER_MAGIC in bits 15 to 12 and TK_SPECVER in bits 11 to 0.
typedef struct T_RVER {
  UH maker;   /* Maker code */
  UH prid;    /* Product ID */
  UH spver;   /* Specification version */
  UH prver;   /* Product version */
  UH prno[4]; /* Product number */
} T_RVER;

extern ER tk_ref_ver(T_RVER *pk_rver);

// The system configuration information: a name and a numeric array or a
// string. The kernel defines the standard names that apply to it (see
// docs/kernel/behavior.md#system-configuration-information).
extern INT tk_get_cfn(CONST UB *name, W *val, INT max);
extern INT tk_get_cfs(CONST UB *name, UB *buf, INT max);

// The fast lock and the fast multi-lock: exclusion for tasks that rarely wait
// (see docs/kernel/behavior.md#fast-locks). The caller owns the control blocks
// and must not touch their members.
typedef struct FastLock {
  INT cnt;
  ID id;
  CONST UB *name;
} FastLock;

typedef struct FastMLock {
  UINT flg;
  INT wai;
  ID id;
  CONST UB *name;
} FastMLock;

extern ER CreateLock(FastLock *lock, CONST UB *name);
extern void DeleteLock(FastLock *lock);
extern void Lock(FastLock *lock);
extern void Unlock(FastLock *lock);

extern ER CreateMLock(FastMLock *lock, CONST UB *name);
extern ER DeleteMLock(FastMLock *lock);
extern ER MLock(FastMLock *lock, INT no);
extern ER MLockTmo(FastMLock *lock, INT no, TMO tmout);
extern ER MLockTmo_u(FastMLock *lock, INT no, TMO_U tmout_u);
extern ER MUnlock(FastMLock *lock, INT no);

// The system memory allocation library (see
// docs/kernel/behavior.md#system-memory-allocation). The specification names
// size_t, which the kernel headers do not otherwise need.
typedef __SIZE_TYPE__ size_t;
extern void *Kmalloc(size_t size);
extern void *Kcalloc(size_t nmemb, size_t size);
extern void *Krealloc(void *ptr, size_t size);
extern void Kfree(void *ptr);

// SetOBJNAME (see docs/kernel/behavior.md#object-names). A macro because the
// specification takes the variable itself, not a pointer. The copy stops at
// the NUL of a name shorter than four characters and pads with zeros, so it
// never reads past the string; the reference implementation reads four bytes
// whatever the length. The cast of name lets a plain string literal through,
// as the specification's example passes one.
static inline void tkm_set_objname(void *exinf, CONST UB *name) {
  UB *dst = (UB *)exinf;
  INT i = 0;
  while (i < 4 && name[i] != '\0') {
    dst[i] = name[i];
    i++;
  }
  while (i < 4) {
    dst[i++] = '\0';
  }
}
#define SetOBJNAME(exinf, name)                                                \
  do {                                                                         \
    tkm_set_objname(&(exinf), (CONST UB *)(name));                             \
  } while (0)

// sysstat of tk_ref_sys. The kernel reports TSS_QTSK while the task runs a
// subsystem event function, a device driver function or an SVC hook.
#define TSS_TSK 0  /* A task part is running */
#define TSS_DDSP 1 /* Dispatch is disabled */
#define TSS_DINT 2 /* Interrupts are disabled */
#define TSS_INDP 4 /* The task-independent part is running */
#define TSS_QTSK 8 /* A quasi-task part is running */

// What tk_ref_sys returns. An ISR, and the start-up code before the first task,
// report TSS_INDP alone. runtskid and schedtskid are 0 when no task is running
// or none should run.
typedef struct T_RSYS {
  UINT sysstat;  /* System state (TSS_xxx) */
  ID runtskid;   /* ID of the running task */
  ID schedtskid; /* ID of the task that should run */
} T_RSYS;

extern ER tk_ref_sys(T_RSYS *pk_rsys);

#define TPRI_RUN 0 /* tk_rot_rdq: the priority of the running task */

extern ER tk_rot_rdq(PRI tskpri);

/* powmode of tk_set_pow */
#define TPW_DOSUSPEND 1 /* Move to the suspend state */
#define TPW_DISLOWPOW 2 /* Forbid the switch to the low power mode */
#define TPW_ENALOWPOW 3 /* Allow the switch to the low power mode (default) */

extern ER tk_set_pow(UINT powmode);

extern ER tk_dis_dsp(void);
extern ER tk_ena_dsp(void);

extern ER tk_set_utc(CONST SYSTIM *pk_tim);
extern ER tk_set_tim(CONST SYSTIM *pk_tim);
extern ER tk_get_utc(SYSTIM *pk_tim);
extern ER tk_get_tim(SYSTIM *pk_tim);
extern ER tk_get_otm(SYSTIM *pk_tim);

// The microsecond clock calls read and set the same clocks as the millisecond
// ones. The clocks advance in ticks of 10 ms; ofs, if not NULL, is the ns since
// the last tick edge.
extern ER tk_set_utc_u(SYSTIM_U tim_u);
extern ER tk_set_tim_u(SYSTIM_U tim_u);
extern ER tk_get_utc_u(SYSTIM_U *tim_u, UW *ofs);
extern ER tk_get_tim_u(SYSTIM_U *tim_u, UW *ofs);
extern ER tk_get_otm_u(SYSTIM_U *tim_u, UW *ofs);

#define TA_STA 0x00000002UL /* Start the cyclic handler when it is created */
#define TA_PHS 0x00000004UL /* Keep the cyclic handler's phase on a start */

typedef struct T_CCYC {
  void *exinf;   /* Extended information */
  ATR cycatr;    /* Cyclic handler attribute */
  FP cychdr;     /* Cyclic handler address */
  RELTIM cyctim; /* Cycle time (ms) */
  RELTIM cycphs; /* Cycle phase (ms) */
#if TKM_USE_DSNAME
  UB dsname[8]; /* DS object name (TA_DSNAME) */
#endif
} T_CCYC;

#define TCYC_STP 0x00 /* The cyclic handler is stopped */
#define TCYC_STA 0x01 /* The cyclic handler is started */

typedef struct T_RCYC {
  void *exinf;   /* Extended information */
  RELTIM lfttim; /* Time left until the next activation (ms) */
  UINT cycstat;  /* Cyclic handler status */
} T_RCYC;

typedef struct T_CCYC_U {
  void *exinf;       /* Extended information */
  ATR cycatr;        /* Cyclic handler attribute */
  FP cychdr;         /* Cyclic handler address */
  RELTIM_U cyctim_u; /* Cycle time (us) */
  RELTIM_U cycphs_u; /* Cycle phase (us) */
#if TKM_USE_DSNAME
  UB dsname[8]; /* DS object name (TA_DSNAME) */
#endif
} T_CCYC_U;

typedef struct T_RCYC_U {
  void *exinf;       /* Extended information */
  RELTIM_U lfttim_u; /* Time left until the next activation (us) */
  UINT cycstat;      /* Cyclic handler status */
} T_RCYC_U;

extern ID tk_cre_cyc(CONST T_CCYC *pk_ccyc);
extern ID tk_cre_cyc_u(CONST T_CCYC_U *pk_ccyc_u);
extern ER tk_del_cyc(ID cycid);
extern ER tk_sta_cyc(ID cycid);
extern ER tk_stp_cyc(ID cycid);
extern ER tk_ref_cyc(ID cycid, T_RCYC *pk_rcyc);
extern ER tk_ref_cyc_u(ID cycid, T_RCYC_U *pk_rcyc_u);

typedef struct T_CALM {
  void *exinf; /* Extended information */
  ATR almatr;  /* Alarm handler attribute */
  FP almhdr;   /* Alarm handler address */
#if TKM_USE_DSNAME
  UB dsname[8]; /* DS object name (TA_DSNAME) */
#endif
} T_CALM;

#define TALM_STP 0x00 /* The alarm handler is stopped */
#define TALM_STA 0x01 /* The alarm handler is started */

typedef struct T_RALM {
  void *exinf;   /* Extended information */
  RELTIM lfttim; /* Time left until the handler is called (ms) */
  UINT almstat;  /* Alarm handler status */
} T_RALM;

typedef struct T_RALM_U {
  void *exinf;       /* Extended information */
  RELTIM_U lfttim_u; /* Time left until the handler is called (us) */
  UINT almstat;      /* Alarm handler status */
} T_RALM_U;

extern ID tk_cre_alm(CONST T_CALM *pk_calm);
extern ER tk_del_alm(ID almid);
extern ER tk_sta_alm(ID almid, RELTIM almtim);
extern ER tk_sta_alm_u(ID almid, RELTIM_U almtim_u);
extern ER tk_stp_alm(ID almid);
extern ER tk_ref_alm(ID almid, T_RALM *pk_ralm);
extern ER tk_ref_alm_u(ID almid, T_RALM_U *pk_ralm_u);

#define TA_ALM_PTMR 0 /* The physical timer stops after one period */
#define TA_CYC_PTMR 1 /* The physical timer starts again after each period */

typedef struct T_DPTMR {
  void *exinf; /* Extended information */
  ATR ptmratr; /* Physical timer handler attribute */
  FP ptmrhdr;  /* Physical timer handler address */
} T_DPTMR;

typedef struct T_RPTMR {
  UW ptmrclk;  /* Clock frequency (Hz) */
  UW maxcount; /* Highest count, and so the highest limit */
  BOOL defhdr; /* TRUE if a handler can be defined */
} T_RPTMR;

/* The physical timers 1 to TK_MAX_PTIMER. Without one (TK_SUPPORT_PTIMER is
 * FALSE) the functions are declared but not defined, so an application that
 * uses one does not link. */
extern ER StartPhysicalTimer(UINT ptmrno, UW limit, UINT mode);
extern ER StopPhysicalTimer(UINT ptmrno);
extern ER GetPhysicalTimerCount(UINT ptmrno, UW *p_count);
extern ER DefinePhysicalTimerHandler(UINT ptmrno, CONST T_DPTMR *pk_dptmr);
extern ER GetPhysicalTimerConfig(UINT ptmrno, T_RPTMR *pk_rptmr);

typedef struct T_DINT {
  ATR intatr; /* Interrupt handler attribute */
  FP inthdr;  /* Interrupt handler address */
} T_DINT;

/* The interrupt management calls need an interrupt controller, which the
 * macros of tsukumo_board.h select: a PLIC or Xh3irq. Without one all of them
 * are missing. A missing one is declared but not defined, so an application
 * that uses it does not link.
 */
extern ER tk_def_int(UINT intno, CONST T_DINT *pk_dint);
extern __attribute__((__noreturn__)) void tk_ret_int(void);
extern void EnableInt(UINT intno, INT level);
extern void DisableInt(UINT intno);
extern BOOL CheckInt(UINT intno);
extern void EndOfInt(UINT intno);
extern void ClearInt(UINT intno);

/* The interrupt mask level of the interrupt controller. A source is let
 * through when its priority is at least the level, so INTLEVEL_EI lets
 * every source through and INTLEVEL_DI lets none through. A level of a higher
 * number lets fewer sources through. */
#ifdef TKM_BOARD_PLIC_BASE_ADDRESS
#define INTLEVEL_EI 1
#define INTLEVEL_DI (TKM_BOARD_PLIC_MAX_PRIORITY + 1)
#elif defined(TKM_BOARD_XH3IRQ_SOURCE_COUNT)
#define INTLEVEL_EI 1
#define INTLEVEL_DI (TKM_BOARD_XH3IRQ_MAX_PRIORITY + 1)
#endif
extern void SetCtrlIntLevel(INT level);
extern INT GetCtrlIntLevel(void);

typedef struct T_CFLG {
  void *exinf;  /* Extended Information */
  ATR flgatr;   /* EventFlag Attribute*/
  UINT iflgptn; /* Initial EventFlag Pattern */
#if TKM_USE_DSNAME
  UB dsname[8]; /* DS Object Name (TA_DSNAME) */
#endif
} T_CFLG;

typedef struct T_RFLG {
  void *exinf; // Extended information
  ID wtsk;     // First task waiting for the flag, or 0
  UINT flgptn; // Current bit pattern
} T_RFLG;

extern ID tk_cre_flg(CONST T_CFLG *pk_cflg);
extern ER tk_del_flg(ID flgid);
extern ER tk_set_flg(ID flgid, UINT setptn);
extern ER tk_clr_flg(ID flgid, UINT clrptn);
extern ER tk_wai_flg(ID flgid, UINT waiptn, UINT wfmode, UINT *p_flgptn,
                     TMO tmout);
extern ER tk_wai_flg_u(ID flgid, UINT waiptn, UINT wfmode, UINT *p_flgptn,
                       TMO_U tmout_u);
extern ER tk_ref_flg(ID flgid, T_RFLG *pk_rflg);

typedef struct T_CSEM {
  void *exinf; // Extended information
  ATR sematr;  // Semaphore attributes
  INT isemcnt; // Initial semaphore count
  INT maxsem;  // Maximum semaphore count
#if TKM_USE_DSNAME
  UB dsname[8]; // DS object name (TA_DSNAME)
#endif
} T_CSEM;

typedef struct T_RSEM {
  void *exinf; // Extended information
  ID wtsk;     // First task waiting for the semaphore, or 0
  INT semcnt;  // Current count
} T_RSEM;

extern ID tk_cre_sem(CONST T_CSEM *pk_csem);
extern ER tk_wai_sem(ID semid, INT cnt, TMO tmout);
extern ER tk_wai_sem_u(ID semid, INT cnt, TMO_U tmout_u);
extern ER tk_sig_sem(ID semid, INT cnt);
extern ER tk_del_sem(ID semid);
extern ER tk_ref_sem(ID semid, T_RSEM *pk_rsem);

typedef struct T_CMBX {
  void *exinf; // Extended information
  ATR mbxatr;  // Mailbox attributes
#if TKM_USE_DSNAME
  UB dsname[8]; // DS object name (TA_DSNAME)
#endif
} T_CMBX;

// The kernel's list link (see kernel/list.h). It is declared here because the
// kernel queues messages through T_MSG's link: a member of any other type,
// even one of the same layout, would be accessed through a type it does not
// have.
typedef struct tkmc_list_head {
  struct tkmc_list_head *next;
  struct tkmc_list_head *prev;
} tkmc_list_head;

typedef struct T_MSG {
  tkmc_list_head list; // Used by the kernel while the message is queued
} T_MSG;

typedef struct T_MSG_PRI {
  T_MSG msgque; // Message queue
  PRI msgpri;   // Message priority
} T_MSG_PRI;

typedef struct T_RMBX {
  void *exinf;   // Extended information
  ID wtsk;       // First task waiting for a message, or 0
  T_MSG *pk_msg; // The message tk_rcv_mbx() takes next, or NULL
} T_RMBX;

extern ID tk_cre_mbx(CONST T_CMBX *pk_cmbx);
extern ER tk_del_mbx(ID mbxid);
extern ER tk_snd_mbx(ID mbxid, T_MSG *pk_msg);
extern ER tk_rcv_mbx(ID mbxid, T_MSG **ppk_msg, TMO tmout);
extern ER tk_rcv_mbx_u(ID mbxid, T_MSG **ppk_msg, TMO_U tmout_u);
extern ER tk_ref_mbx(ID mbxid, T_RMBX *pk_rmbx);

// ceilpri is read only under TA_CEILING. The two low bits of mtxatr are the
// protocol (TA_TFIFO, TA_TPRI, TA_INHERIT, TA_CEILING); without object names
// (TKM_USE_DSNAME), TA_DSNAME is refused with E_RSATR. An ISR gets E_CTX.
typedef struct T_CMTX {
  void *exinf; // Extended information
  ATR mtxatr;  // Mutex attributes
  PRI ceilpri; // Ceiling priority of the mutex
#if TKM_USE_DSNAME
  UB dsname[8]; // DS object name (TA_DSNAME)
#endif
} T_CMTX;

extern ID tk_cre_mtx(CONST T_CMTX *pk_cmtx);
extern ER tk_del_mtx(ID mtxid);
extern ER tk_loc_mtx(ID mtxid, TMO tmout);
extern ER tk_loc_mtx_u(ID mtxid, TMO_U tmout_u);
extern ER tk_unl_mtx(ID mtxid);

typedef struct T_RMTX {
  void *exinf; // Extended information
  ID htsk;     // Task that holds the mutex, or 0
  ID wtsk;     // First task waiting for the mutex, or 0
} T_RMTX;

extern ER tk_ref_mtx(ID mtxid, T_RMTX *pk_rmtx);

typedef struct T_CMBF {
  void *exinf; // Extended information
  ATR mbfatr;  // Message buffer attributes
  SZ bufsz;    // Buffer size in bytes
  INT maxmsz;  // Maximum message size in bytes
#if TKM_USE_DSNAME
  UB dsname[8]; // DS object name (TA_DSNAME)
#endif
  void *bufptr; // User buffer pointer
} T_CMBF;

typedef struct T_RMBF {
  void *exinf; // Extended information
  ID wtsk;     // First task waiting to receive, or 0
  ID stsk;     // First task waiting to send, or 0
  INT msgsz;   // Size of the message received next, or 0
  SZ frbufsz;  // Free bytes of the ring
  INT maxmsz;  // Maximum message size in bytes
} T_RMBF;

extern ID tk_cre_mbf(CONST T_CMBF *pk_cmbf);
extern ER tk_del_mbf(ID mbfid);
extern ER tk_snd_mbf(ID mbfid, CONST void *msg, INT msgsz, TMO tmout);
extern ER tk_snd_mbf_u(ID mbfid, CONST void *msg, INT msgsz, TMO_U tmout_u);
extern INT tk_rcv_mbf(ID mbfid, void *msg, TMO tmout);
extern INT tk_rcv_mbf_u(ID mbfid, void *msg, TMO_U tmout_u);
extern ER tk_ref_mbf(ID mbfid, T_RMBF *pk_rmbf);

// The pool is the caller's buffer, which TA_USERBUF in mpfatr says (without it
// E_NOSPT; without TKM_USE_DSNAME, TA_DSNAME is refused with E_RSATR; TA_RNG0
// to TA_RNG3 are accepted): mpfcnt blocks of blfsz bytes at bufptr. The caller
// leaves it to the pool until tk_del_mpf(), apart from the blocks it holds, as
// the kernel writes the link of a free block at its start. For that, blfsz
// and bufptr must be multiples of the size of a pointer. E_PAR also for an
// mpfcnt or blfsz below 1, a pool of more than INT_MAX bytes, a NULL bufptr,
// and a pool that runs past the end of the address space; an ISR gets E_CTX.
typedef struct T_CMPF {
  void *exinf; // Extended information
  ATR mpfatr;  // Memory pool attributes
  SZ mpfcnt;   // Number of blocks in the pool
  SZ blfsz;    // Size of a block in bytes
#if TKM_USE_DSNAME
  UB dsname[8]; // DS object name (TA_DSNAME)
#endif
  void *bufptr; // User buffer pointer: the pool
} T_CMPF;

typedef struct T_RMPF {
  void *exinf; // Extended information
  ID wtsk;     // First task waiting for a block, or 0
  SZ frbcnt;   // Number of free blocks
} T_RMPF;

extern ID tk_cre_mpf(CONST T_CMPF *pk_cmpf);
extern ER tk_del_mpf(ID mpfid);
extern ER tk_get_mpf(ID mpfid, void **p_blf, TMO tmout);
extern ER tk_get_mpf_u(ID mpfid, void **p_blf, TMO_U tmout_u);
extern ER tk_rel_mpf(ID mpfid, void *blf);
extern ER tk_ref_mpf(ID mpfid, T_RMPF *pk_rmpf);

// The pool is the caller's buffer, which TA_USERBUF in mplatr says (without it
// E_NOSPT; without TKM_USE_DSNAME, TA_DSNAME is refused with E_RSATR; TA_RNG0
// to TA_RNG3 are accepted): mplsz bytes at bufptr. The caller leaves it to the
// pool until tk_del_mpl(), apart from the blocks it holds, as the kernel keeps
// its records there: a header of 8 bytes in front of every block and every free
// area, and more with a TKM_MPL_ALLOCATOR other than TKM_MPL_BEST_FIT. For
// that, mplsz and bufptr must be multiples of 8, and mplsz must have room for
// the records and a block of 8 bytes: at least 16 with TKM_MPL_BEST_FIT. E_PAR
// also for a NULL bufptr and a pool that runs past the end of the address
// space; an ISR gets E_CTX.
typedef struct T_CMPL {
  void *exinf; // Extended information
  ATR mplatr;  // Memory pool attributes
  SZ mplsz;    // Size of the pool in bytes
#if TKM_USE_DSNAME
  UB dsname[8]; // DS object name (TA_DSNAME)
#endif
  void *bufptr; // User buffer pointer: the pool
} T_CMPL;

typedef struct T_RMPL {
  void *exinf; // Extended information
  ID wtsk;     // First task waiting for a block, or 0
  SZ frsz;     // Total size of the free areas in bytes
  SZ maxsz;    // Size of the largest block to be had now in bytes
} T_RMPL;

extern ID tk_cre_mpl(CONST T_CMPL *pk_cmpl);
extern ER tk_del_mpl(ID mplid);
extern ER tk_get_mpl(ID mplid, SZ blksz, void **p_blk, TMO tmout);
extern ER tk_get_mpl_u(ID mplid, SZ blksz, void **p_blk, TMO_U tmout_u);
extern ER tk_rel_mpl(ID mplid, void *blk);
extern ER tk_ref_mpl(ID mplid, T_RMPL *pk_rmpl);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01946FAC_8E45_7658_B009_C10ED747A05C */
