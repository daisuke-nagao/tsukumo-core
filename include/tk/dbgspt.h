/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The debugger support (uT-Kernel/DS) calls. A debugger may call them from an
// interrupt handler or a task exception handler, with interrupts or dispatching
// disabled, and they do not enable either.
// See docs/kernel/behavior.md#debugger-support.

#ifndef UUID_01A28A39_5378_7699_B227_DFA415DBD680
#define UUID_01A28A39_5378_7699_B227_DFA415DBD680

#include <tk/tkernel.h>

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

extern ER td_get_reg(ID tskid, T_REGS *pk_regs, T_EIT *pk_eit,
                     T_CREGS *pk_cregs);
extern ER td_set_reg(ID tskid, CONST T_REGS *pk_regs, CONST T_EIT *pk_eit,
                     CONST T_CREGS *pk_cregs);

// Lists the IDs of the objects that exist, in ascending order, in list[0] to
// list[nent - 1]. The result is the number of objects that exist: when it is
// more than nent, the list is incomplete. A NULL list is E_PAR unless nent is 0
// or less.
extern INT td_lst_tsk(ID list[], INT nent);
extern INT td_lst_sem(ID list[], INT nent);
extern INT td_lst_flg(ID list[], INT nent);
extern INT td_lst_mbx(ID list[], INT nent);
extern INT td_lst_mtx(ID list[], INT nent);
extern INT td_lst_mbf(ID list[], INT nent);
extern INT td_lst_mpf(ID list[], INT nent);
extern INT td_lst_mpl(ID list[], INT nent);
extern INT td_lst_cyc(ID list[], INT nent);
extern INT td_lst_alm(ID list[], INT nent);
extern INT td_lst_ssy(ID list[], INT nent);

// The state of an object, with the packet of the tk_ref_ call of the same
// object: td_ref_sem() and the others give what tk_ref_sem() and the others
// give, and unlike some of them (those of the mutex, the message buffer, the
// fixed-size and variable-size memory pools, the task exception and the
// subsystem) they do not refuse an ISR. TD_RTSK adds to T_RTSK the start
// address and the stack of the task.
typedef T_RTEX TD_RTEX;
typedef T_RSEM TD_RSEM;
typedef T_RFLG TD_RFLG;
typedef T_RMBX TD_RMBX;
typedef T_RMTX TD_RMTX;
typedef T_RMBF TD_RMBF;
typedef T_RMPF TD_RMPF;
typedef T_RMPL TD_RMPL;
typedef T_RCYC TD_RCYC;
typedef T_RCYC_U TD_RCYC_U;
typedef T_RALM TD_RALM;
typedef T_RALM_U TD_RALM_U;
typedef T_RSYS TD_RSYS;
typedef T_RSSY TD_RSSY;

// The stack of a task is the buffer that tk_cre_tsk() was given: istack is the
// end of the buffer, and the stack grows down from it by up to stksz bytes. The
// frame that tk_sta_tsk() starts the task on is the top of the stack, so istack
// is not the stack pointer of the task: td_get_reg() gives that.
typedef struct TD_RTSK {
  void *exinf;   /* Extended information */
  PRI tskpri;    /* Current priority */
  PRI tskbpri;   /* Base priority */
  UINT tskstat;  /* Task state */
  UW tskwait;    /* Wait factor */
  ID wid;        /* ID of the object waited for */
  INT wupcnt;    /* Queued wakeup requests */
  INT suscnt;    /* Nested suspend requests */
  UW waitmask;   /* Wait factors that are disabled */
  UINT texmask;  /* Task exceptions that are enabled */
  UINT tskevent; /* Task events that occurred */
  FP task;       /* Start address */
  SZ stksz;      /* Size of the stack in bytes */
  void *istack;  /* Initial stack pointer: the end of the stack */
} TD_RTSK;

extern ER td_ref_tsk(ID tskid, TD_RTSK *pk_rtsk);
extern ER td_ref_tex(ID tskid, TD_RTEX *pk_rtex);
extern ER td_ref_sem(ID semid, TD_RSEM *pk_rsem);
extern ER td_ref_flg(ID flgid, TD_RFLG *pk_rflg);
extern ER td_ref_mbx(ID mbxid, TD_RMBX *pk_rmbx);
extern ER td_ref_mtx(ID mtxid, TD_RMTX *pk_rmtx);
extern ER td_ref_mbf(ID mbfid, TD_RMBF *pk_rmbf);
extern ER td_ref_mpf(ID mpfid, TD_RMPF *pk_rmpf);
extern ER td_ref_mpl(ID mplid, TD_RMPL *pk_rmpl);
extern ER td_ref_cyc(ID cycid, TD_RCYC *pk_rcyc);
extern ER td_ref_cyc_u(ID cycid, TD_RCYC_U *pk_rcyc_u);
extern ER td_ref_alm(ID almid, TD_RALM *pk_ralm);
extern ER td_ref_alm_u(ID almid, TD_RALM_U *pk_ralm_u);
extern ER td_ref_sys(TD_RSYS *pk_rsys);
extern ER td_ref_ssy(ID ssid, TD_RSSY *pk_rssy);

// Lists the tasks that wait for an object, from the head of its wait queue, in
// list[0] to list[nent - 1]. The result is the number of tasks that wait: when
// it is more than nent, the list is incomplete. E_ID for an ID out of range,
// E_PAR for a NULL list with nent above 0, E_NOEXS for an object that does not
// exist, in that order. td_rdy_que() lists the tasks of priority pri that can
// run (the running task and the ready ones), and gives E_PAR for a pri outside
// 1 to CFN_MAX_PRI.
extern INT td_rdy_que(PRI pri, ID list[], INT nent);
extern INT td_sem_que(ID semid, ID list[], INT nent);
extern INT td_flg_que(ID flgid, ID list[], INT nent);
extern INT td_mbx_que(ID mbxid, ID list[], INT nent);
extern INT td_mtx_que(ID mtxid, ID list[], INT nent);
extern INT td_smbf_que(ID mbfid, ID list[], INT nent);
extern INT td_rmbf_que(ID mbfid, ID list[], INT nent);
extern INT td_mpf_que(ID mpfid, ID list[], INT nent);
extern INT td_mpl_que(ID mplid, ID list[], INT nent);

// Read the clocks of tk_get_utc(), tk_get_tim() and tk_get_otm(), and of their
// _u calls in microseconds, and give in *ofs the nanoseconds from the time
// they return to the time of the call: since the last tick edge, and for the
// ms calls also the part of a ms that tk_set_utc_u() sets. The tk_ ms calls
// have no ofs. Unlike the tk_ calls they work from an ISR and before the first
// task. E_PAR for a NULL time; a NULL ofs is left out.
extern ER td_get_utc(SYSTIM *tim, UW *ofs);
extern ER td_get_utc_u(SYSTIM_U *tim_u, UW *ofs);
extern ER td_get_tim(SYSTIM *tim, UW *ofs);
extern ER td_get_tim_u(SYSTIM_U *tim_u, UW *ofs);
extern ER td_get_otm(SYSTIM *tim, UW *ofs);
extern ER td_get_otm_u(SYSTIM_U *tim_u, UW *ofs);

// The object types of td_ref_dsname() and td_set_dsname().
#define TN_TSK 0x01 // Task
#define TN_SEM 0x02 // Semaphore
#define TN_FLG 0x03 // Event flag
#define TN_MBX 0x04 // Mailbox
#define TN_MBF 0x05 // Message buffer
#define TN_POR 0x06 // Reserved
#define TN_MTX 0x07 // Mutex
#define TN_MPL 0x08 // Variable-size memory pool
#define TN_MPF 0x09 // Fixed-size memory pool
#define TN_CYC 0x0a // Cyclic handler
#define TN_ALM 0x0b // Alarm handler

// Caller information passed to td_hok_svc()'s enter routine. sp is the stack
// pointer at the C entry of the API wrapper; pc is the address to which the
// caller returns after the API call.
typedef struct td_calinf {
  void *sp;
  void *pc;
} TD_CALINF;

// Function codes for the implemented μT-Kernel/OS APIs passed to
// td_hok_svc()'s enter and leave routines. These values are implementation
// assigned; every OS function code is negative.
enum {
  TFN_CAN_WUP = -1,
  TFN_CHG_PRI = -2,
  TFN_CLR_FLG = -3,
  TFN_CLS_DEV = -4,
  TFN_CRE_ALM = -5,
  TFN_CRE_CYC = -6,
  TFN_CRE_CYC_U = -7,
  TFN_CRE_FLG = -8,
  TFN_CRE_MBF = -9,
  TFN_CRE_MBX = -10,
  TFN_CRE_MPF = -11,
  TFN_CRE_MPL = -12,
  TFN_CRE_MTX = -13,
  TFN_CRE_SEM = -14,
  TFN_CRE_TSK = -15,
  TFN_DEF_DEV = -16,
  TFN_DEF_INT = -17,
  TFN_DEF_SSY = -18,
  TFN_DEF_TEX = -19,
  TFN_DEL_ALM = -20,
  TFN_DEL_CYC = -21,
  TFN_DEL_FLG = -22,
  TFN_DEL_MBF = -23,
  TFN_DEL_MBX = -24,
  TFN_DEL_MPF = -25,
  TFN_DEL_MPL = -26,
  TFN_DEL_MTX = -27,
  TFN_DEL_SEM = -28,
  TFN_DEL_TSK = -29,
  TFN_DIS_DSP = -30,
  TFN_DIS_TEX = -31,
  TFN_DIS_WAI = -32,
  TFN_DLY_TSK = -33,
  TFN_DLY_TSK_U = -34,
  TFN_ENA_DSP = -35,
  TFN_ENA_TEX = -36,
  TFN_ENA_WAI = -37,
  TFN_END_TEX = -38,
  TFN_EVT_DEV = -39,
  TFN_EVT_SSY = -40,
  TFN_EXD_TSK = -41,
  TFN_EXT_TSK = -42,
  TFN_FRSM_TSK = -43,
  TFN_GET_CFN = -44,
  TFN_GET_CFS = -45,
  TFN_GET_DEV = -46,
  TFN_GET_MPF = -47,
  TFN_GET_MPF_U = -48,
  TFN_GET_MPL = -49,
  TFN_GET_MPL_U = -50,
  TFN_GET_OTM = -51,
  TFN_GET_OTM_U = -52,
  TFN_GET_REG = -53,
  TFN_GET_TID = -54,
  TFN_GET_TIM = -55,
  TFN_GET_TIM_U = -56,
  TFN_GET_UTC = -57,
  TFN_GET_UTC_U = -58,
  TFN_LOC_MTX = -59,
  TFN_LOC_MTX_U = -60,
  TFN_LST_DEV = -61,
  TFN_OPN_DEV = -62,
  TFN_OREF_DEV = -63,
  TFN_RAS_TEX = -64,
  TFN_RCV_MBF = -65,
  TFN_RCV_MBF_U = -66,
  TFN_RCV_MBX = -67,
  TFN_RCV_MBX_U = -68,
  TFN_REA_DEV = -69,
  TFN_REA_DEV_DU = -70,
  TFN_REF_ALM = -71,
  TFN_REF_ALM_U = -72,
  TFN_REF_CYC = -73,
  TFN_REF_CYC_U = -74,
  TFN_REF_DEV = -75,
  TFN_REF_FLG = -76,
  TFN_REF_IDV = -77,
  TFN_REF_MBF = -78,
  TFN_REF_MBX = -79,
  TFN_REF_MPF = -80,
  TFN_REF_MPL = -81,
  TFN_REF_MTX = -82,
  TFN_REF_SEM = -83,
  TFN_REF_SSY = -84,
  TFN_REF_SYS = -85,
  TFN_REF_TEX = -86,
  TFN_REF_TSK = -87,
  TFN_REF_VER = -88,
  TFN_REL_MPF = -89,
  TFN_REL_MPL = -90,
  TFN_REL_WAI = -91,
  TFN_ROT_RDQ = -92,
  TFN_RSM_TSK = -93,
  TFN_SET_FLG = -94,
  TFN_SET_POW = -95,
  TFN_SET_REG = -96,
  TFN_SET_TIM = -97,
  TFN_SET_TIM_U = -98,
  TFN_SET_UTC = -99,
  TFN_SET_UTC_U = -100,
  TFN_SIG_SEM = -101,
  TFN_SIG_TEV = -102,
  TFN_SLP_TSK = -103,
  TFN_SLP_TSK_U = -104,
  TFN_SND_MBF = -105,
  TFN_SND_MBF_U = -106,
  TFN_SND_MBX = -107,
  TFN_SREA_DEV = -108,
  TFN_SREA_DEV_D = -109,
  TFN_STA_ALM = -110,
  TFN_STA_ALM_U = -111,
  TFN_STA_CYC = -112,
  TFN_STA_TSK = -113,
  TFN_STP_ALM = -114,
  TFN_STP_CYC = -115,
  TFN_SUS_DEV = -116,
  TFN_SUS_TSK = -117,
  TFN_SWRI_DEV = -118,
  TFN_SWRI_DEV_D = -119,
  TFN_TER_TSK = -120,
  TFN_UNL_MTX = -121,
  TFN_WAI_DEV = -122,
  TFN_WAI_DEV_U = -123,
  TFN_WAI_FLG = -124,
  TFN_WAI_FLG_U = -125,
  TFN_WAI_SEM = -126,
  TFN_WAI_SEM_U = -127,
  TFN_WAI_TEV = -128,
  TFN_WAI_TEV_U = -129,
  TFN_WRI_DEV = -130,
  TFN_WRI_DEV_DU = -131,
  TFN_WUP_TSK = -132
};

// The trace hooks: the routines that run before and after OS system calls
// (tk_*) and when a task stops and another starts (td_hok_dsp(), in
// dispatch-disabled state, stop() with the state the task is in and 0 for a
// task that no longer exists). NULL clears the hook, and a NULL routine of a
// pair is not called. td_hok_svc() passes the API's negative function code,
// caller information and arguments to enter(), then passes the return value
// and enter()'s return value to leave(). μT-Kernel/DS calls are not traced. A
// routine runs on the stack in use, which at the end of a task is the stack of
// the ending task: a dispatch hook routine calls td_ calls only and no tk_
// call. An interrupt hook routine runs as part of the handler and calls what a
// handler may call.
typedef struct td_hsvc {
  FP enter; // Before a system call or extended SVC
  FP leave; // After it
} TD_HSVC;
typedef struct td_hdsp {
  FP exec; // void exec(ID tskid): a task starts or resumes
  FP stop; // void stop(ID tskid, UINT tskstat): a task stops
} TD_HDSP;
typedef struct td_hint {
  FP enter; // void enter(UINT intno): before the handler
  FP leave; // void leave(UINT intno): after it
} TD_HINT;
extern ER td_hok_svc(CONST TD_HSVC *hsvc);
extern ER td_hok_dsp(CONST TD_HDSP *hdsp);
extern ER td_hok_int(CONST TD_HINT *hint);

// With TKM_USE_DSNAME set to 1, these calls read and change the DS object name
// of an object that was created with TA_DSNAME: up to 8 characters. The area of
// td_ref_dsname() must have 9 bytes, because a '\0' follows the name. TN_MBF,
// TN_MPL, TN_MPF, TN_CYC and TN_ALM return E_NOSPT. With TKM_USE_DSNAME set to
// 0, the default, both calls return E_NOSPT whatever the arguments are, and
// write nothing.
extern ER td_ref_dsname(UINT type, ID id, UB *dsname);
extern ER td_set_dsname(UINT type, ID id, CONST UB *dsname);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A28A39_5378_7699_B227_DFA415DBD680 */
