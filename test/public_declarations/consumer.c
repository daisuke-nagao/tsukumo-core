/* SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#include <device/dev_ser.h>
#include <stddef.h>
#include <tk/asm/rv32/interrupt.h>

_Static_assert(TDN_SER_MODE == -100 && TDN_SER_SPEED == -101 &&
                   TDN_SER_SNDTMO == -102 && TDN_SER_RCVTMO == -103 &&
                   TDN_SER_COMERR == -104 && TDN_SER_BREAK == -105,
               "serial attribute data numbers changed");
_Static_assert(DEV_SER_MODE_7BIT == 0x40 && DEV_SER_MODE_8BIT == 0x60 &&
                   DEV_SER_MODE_1STOP == 0 && DEV_SER_MODE_2STOP == 0x08 &&
                   DEV_SER_MODE_PNON == 0 && DEV_SER_MODE_PODD == 0x02 &&
                   DEV_SER_MODE_PEVEN == 0x06 && DEV_SER_MODE_RTSEN == 0x4000 &&
                   DEV_SER_MODE_CTSEN == 0x8000,
               "serial mode bits changed");
_Static_assert(DEV_SER_ERR_FE == 0x01 && DEV_SER_ERR_PE == 0x02 &&
                   DEV_SER_ERR_OE == 0x08 && DEV_SER_ERR_ROVR == 0x80,
               "serial error bits changed");

#if defined(PUBLIC_DECLARATIONS_UMBRELLA)
#include <tk/dbgspt.h>
#include <tk/tkernel.h>

_Static_assert(TK_SUPPORT_USEC == TRUE, "microsecond profile changed");
_Static_assert(TK_SUPPORT_ASM == TRUE, "assembly support profile changed");
_Static_assert(TK_SUPPORT_UTC == TRUE, "UNIX time profile changed");
_Static_assert(TK_SUPPORT_TRONTIME == TRUE, "TRON time profile changed");
_Static_assert(TK_SUPPORT_DISWAI == TRUE, "wait disabling profile changed");
_Static_assert(TK_SUPPORT_TASKEVENT == TRUE, "task event profile changed");
_Static_assert(TK_SUPPORT_TASKEXCEPTION == TRUE,
               "task exception profile changed");
_Static_assert(TK_SUPPORT_SUBSYSTEM == FALSE, "subsystem profile changed");
_Static_assert(TK_SUPPORT_SSYEVENT == FALSE, "subsystem event profile changed");
_Static_assert(TK_SUPPORT_MICROWAIT == TRUE, "micro wait profile changed");
_Static_assert(TK_SUPPORT_LOWPOWER == TRUE, "power profile changed");
_Static_assert(TPW_DOSUSPEND == 1 && TPW_DISLOWPOW == 2 && TPW_ENALOWPOW == 3,
               "powmode values changed");
_Static_assert(_Generic(&tk_set_pow, ER (*)(UINT): 1, default: 0),
               "tk_set_pow() signature changed");
_Static_assert(_Generic(&low_pow, void (*)(void): 1, default: 0),
               "low_pow() signature changed");
_Static_assert(_Generic(&off_pow, void (*)(void): 1, default: 0),
               "off_pow() signature changed");
_Static_assert(TK_SUPPORT_SYSCONF == TRUE,
               "system configuration profile changed");
_Static_assert(_Generic(&tk_get_cfn,
                   INT (*)(CONST UB *, W *, INT): 1,
                   default: 0),
               "tk_get_cfn() signature changed");
_Static_assert(_Generic(&tk_get_cfs,
                   INT (*)(CONST UB *, UB *, INT): 1,
                   default: 0),
               "tk_get_cfs() signature changed");
_Static_assert(_Generic(&CreateLock,
                   ER (*)(FastLock *, CONST UB *): 1,
                   default: 0),
               "CreateLock() signature changed");
_Static_assert(_Generic(&DeleteLock, void (*)(FastLock *): 1, default: 0),
               "DeleteLock() signature changed");
_Static_assert(_Generic(&Lock, void (*)(FastLock *): 1, default: 0),
               "Lock() signature changed");
_Static_assert(_Generic(&Unlock, void (*)(FastLock *): 1, default: 0),
               "Unlock() signature changed");
_Static_assert(_Generic(&CreateMLock,
                   ER (*)(FastMLock *, CONST UB *): 1,
                   default: 0),
               "CreateMLock() signature changed");
_Static_assert(_Generic(&DeleteMLock, ER (*)(FastMLock *): 1, default: 0),
               "DeleteMLock() signature changed");
_Static_assert(_Generic(&MLock, ER (*)(FastMLock *, INT): 1, default: 0),
               "MLock() signature changed");
_Static_assert(_Generic(&MLockTmo,
                   ER (*)(FastMLock *, INT, TMO): 1,
                   default: 0),
               "MLockTmo() signature changed");
_Static_assert(_Generic(&MLockTmo_u,
                   ER (*)(FastMLock *, INT, TMO_U): 1,
                   default: 0),
               "MLockTmo_u() signature changed");
_Static_assert(_Generic(&MUnlock, ER (*)(FastMLock *, INT): 1, default: 0),
               "MUnlock() signature changed");
_Static_assert(_Generic(&Kmalloc, void *(*)(size_t): 1, default: 0),
               "Kmalloc() signature changed");
_Static_assert(_Generic(&Kcalloc, void *(*)(size_t, size_t): 1, default: 0),
               "Kcalloc() signature changed");
_Static_assert(_Generic(&Krealloc, void *(*)(void *, size_t): 1, default: 0),
               "Krealloc() signature changed");
_Static_assert(_Generic(&Kfree, void (*)(void *): 1, default: 0),
               "Kfree() signature changed");

// SetOBJNAME is a macro: it must compile in a statement of an application,
// on the exinf of a packet, with a plain string literal as the name, as the
// specification's example has it.
LOCAL void set_a_task_name(T_CTSK *ctsk) { SetOBJNAME(ctsk->exinf, "TEST"); }
_Static_assert(TK_SUPPORT_MEMLIB == TRUE, "memory library profile changed");
_Static_assert(TK_SUPPORT_CACHECTRL == TRUE, "cache control profile changed");
_Static_assert(TK_SUPPORT_SETCACHEMODE == TRUE, "cache mode profile changed");
_Static_assert(TK_SUPPORT_WBCACHE == FALSE && TK_SUPPORT_WTCACHE == FALSE,
               "the target has no cache to write back or write through");
_Static_assert(_Generic(&SetCacheMode, SZ (*)(void *, SZ, UINT): 1, default: 0),
               "SetCacheMode() signature changed");
_Static_assert(_Generic(&ControlCache, SZ (*)(void *, SZ, UINT): 1, default: 0),
               "ControlCache() signature changed");
_Static_assert(_Generic(&WaitUsec, void (*)(UW): 1, default: 0),
               "WaitUsec() signature changed");
_Static_assert(_Generic(&WaitNsec, void (*)(UW): 1, default: 0),
               "WaitNsec() signature changed");
_Static_assert(TSK_SELF == 0,
               "TSK_SELF must be a constant expression with the value 0");
_Static_assert(TA_SSTKSZ == 0x00000002UL, "TA_SSTKSZ value changed");
_Static_assert(TA_USERSTACK == 0x00000004UL, "TA_USERSTACK value changed");
#if defined(TKERNEL_CHECK_CONST)
_Static_assert(_Generic(&tk_cre_tsk, ID (*)(const T_CTSK *): 1, default: 0),
               "CONST must make the public task definition parameter const");
_Static_assert(_Generic(&tk_set_utc, ER (*)(const SYSTIM *): 1, default: 0),
               "CONST must make the tk_set_utc() parameter const");
_Static_assert(_Generic(&tk_set_tim, ER (*)(const SYSTIM *): 1, default: 0),
               "CONST must make the tk_set_tim() parameter const");
_Static_assert(_Generic(&tk_cre_mbf, ID (*)(const T_CMBF *): 1, default: 0),
               "CONST must make the tk_cre_mbf() parameter const");
_Static_assert(_Generic(&tk_cre_mpf, ID (*)(const T_CMPF *): 1, default: 0),
               "CONST must make the tk_cre_mpf() parameter const");
_Static_assert(_Generic(&tk_cre_mpl, ID (*)(const T_CMPL *): 1, default: 0),
               "CONST must make the tk_cre_mpl() parameter const");
_Static_assert(_Generic(&tk_cre_mtx, ID (*)(const T_CMTX *): 1, default: 0),
               "CONST must make the tk_cre_mtx() parameter const");
_Static_assert(_Generic(&tk_snd_mbf,
                   ER (*)(ID, const void *, INT, TMO): 1,
                   default: 0),
               "CONST must make the tk_snd_mbf() message const");
_Static_assert(_Generic(&tk_snd_mbf_u,
                   ER (*)(ID, const void *, INT, TMO_U): 1,
                   default: 0),
               "CONST must make the tk_snd_mbf_u() message const");
_Static_assert(_Generic(&tk_cre_cyc, ID (*)(const T_CCYC *): 1, default: 0),
               "CONST must make the tk_cre_cyc() parameter const");
_Static_assert(_Generic(&tk_cre_cyc_u, ID (*)(const T_CCYC_U *): 1, default: 0),
               "CONST must make the tk_cre_cyc_u() parameter const");
_Static_assert(_Generic(&tk_cre_alm, ID (*)(const T_CALM *): 1, default: 0),
               "CONST must make the tk_cre_alm() parameter const");
_Static_assert(_Generic(&tk_def_tex, ER (*)(ID, const T_DTEX *): 1, default: 0),
               "CONST must make the tk_def_tex() parameter const");
_Static_assert(_Generic(&tk_set_reg,
                   ER (*)(ID, const T_REGS *, const T_EIT *,
                          const T_CREGS *): 1,
                   default: 0),
               "CONST must make the tk_set_reg() parameters const");
_Static_assert(_Generic(&td_set_reg,
                   ER (*)(ID, const T_REGS *, const T_EIT *,
                          const T_CREGS *): 1,
                   default: 0),
               "CONST must make the td_set_reg() parameters const");
_Static_assert(_Generic(&tk_def_ssy, ER (*)(ID, const T_DSSY *): 1, default: 0),
               "CONST must make the tk_def_ssy() parameter const");
_Static_assert(_Generic(&tk_def_dev,
                   ID (*)(const UB *, const T_DDEV *, T_IDEV *): 1,
                   default: 0),
               "CONST must make the tk_def_dev() parameters const");
_Static_assert(_Generic(&tk_opn_dev, ID (*)(const UB *, UINT): 1, default: 0),
               "CONST must make the tk_opn_dev() name const");
_Static_assert(_Generic(&tk_wri_dev,
                   ID (*)(ID, W, const void *, SZ, TMO): 1,
                   default: 0),
               "CONST must make the tk_wri_dev() buffer const");
_Static_assert(_Generic(&tk_swri_dev,
                   ER (*)(ID, W, const void *, SZ, SZ *): 1,
                   default: 0),
               "CONST must make the tk_swri_dev() buffer const");
#else
_Static_assert(_Generic(&tk_cre_tsk, ID (*)(T_CTSK *): 1, default: 0),
               "disabled CONST must leave the public parameter mutable");
_Static_assert(_Generic(&tk_set_utc, ER (*)(SYSTIM *): 1, default: 0),
               "disabled CONST must leave the tk_set_utc() parameter mutable");
_Static_assert(_Generic(&tk_set_tim, ER (*)(SYSTIM *): 1, default: 0),
               "disabled CONST must leave the tk_set_tim() parameter mutable");
_Static_assert(_Generic(&tk_cre_mbf, ID (*)(T_CMBF *): 1, default: 0),
               "disabled CONST must leave the tk_cre_mbf() parameter mutable");
_Static_assert(_Generic(&tk_cre_mpf, ID (*)(T_CMPF *): 1, default: 0),
               "disabled CONST must leave the tk_cre_mpf() parameter mutable");
_Static_assert(_Generic(&tk_cre_mpl, ID (*)(T_CMPL *): 1, default: 0),
               "disabled CONST must leave the tk_cre_mpl() parameter mutable");
_Static_assert(_Generic(&tk_cre_mtx, ID (*)(T_CMTX *): 1, default: 0),
               "disabled CONST must leave the tk_cre_mtx() parameter mutable");
_Static_assert(_Generic(&tk_snd_mbf,
                   ER (*)(ID, void *, INT, TMO): 1,
                   default: 0),
               "disabled CONST must leave the tk_snd_mbf() message mutable");
_Static_assert(_Generic(&tk_snd_mbf_u,
                   ER (*)(ID, void *, INT, TMO_U): 1,
                   default: 0),
               "disabled CONST must leave the tk_snd_mbf_u() message mutable");
_Static_assert(_Generic(&tk_cre_cyc, ID (*)(T_CCYC *): 1, default: 0),
               "disabled CONST must leave the tk_cre_cyc() parameter mutable");
_Static_assert(_Generic(&tk_cre_cyc_u, ID (*)(T_CCYC_U *): 1, default: 0),
               "disabled CONST must leave the tk_cre_cyc_u() parameter "
               "mutable");
_Static_assert(_Generic(&tk_cre_alm, ID (*)(T_CALM *): 1, default: 0),
               "disabled CONST must leave the tk_cre_alm() parameter mutable");
_Static_assert(_Generic(&tk_def_tex, ER (*)(ID, T_DTEX *): 1, default: 0),
               "disabled CONST must leave the tk_def_tex() parameter mutable");
_Static_assert(_Generic(&tk_set_reg,
                   ER (*)(ID, T_REGS *, T_EIT *, T_CREGS *): 1,
                   default: 0),
               "disabled CONST must leave the tk_set_reg() parameters mutable");
_Static_assert(_Generic(&td_set_reg,
                   ER (*)(ID, T_REGS *, T_EIT *, T_CREGS *): 1,
                   default: 0),
               "disabled CONST must leave the td_set_reg() parameters mutable");
_Static_assert(_Generic(&tk_def_ssy, ER (*)(ID, T_DSSY *): 1, default: 0),
               "disabled CONST must leave the tk_def_ssy() parameter mutable");
_Static_assert(_Generic(&tk_def_dev,
                   ID (*)(UB *, T_DDEV *, T_IDEV *): 1,
                   default: 0),
               "disabled CONST must leave the tk_def_dev() parameters "
               "mutable");
_Static_assert(_Generic(&tk_opn_dev, ID (*)(UB *, UINT): 1, default: 0),
               "disabled CONST must leave the tk_opn_dev() name mutable");
_Static_assert(_Generic(&tk_wri_dev,
                   ID (*)(ID, W, void *, SZ, TMO): 1,
                   default: 0),
               "disabled CONST must leave the tk_wri_dev() buffer mutable");
_Static_assert(_Generic(&tk_swri_dev,
                   ER (*)(ID, W, void *, SZ, SZ *): 1,
                   default: 0),
               "disabled CONST must leave the tk_swri_dev() buffer mutable");
#endif
_Static_assert(_Generic(&tk_del_cyc, ER (*)(ID): 1, default: 0),
               "tk_del_cyc() must return ER and take an ID");
_Static_assert(_Generic(&tk_sta_cyc, ER (*)(ID): 1, default: 0),
               "tk_sta_cyc() must return ER and take an ID");
_Static_assert(_Generic(&tk_stp_cyc, ER (*)(ID): 1, default: 0),
               "tk_stp_cyc() must return ER and take an ID");
_Static_assert(TA_STA == 0x00000002UL && TA_PHS == 0x00000004UL,
               "cyclic handler attribute values changed");
_Static_assert(_Generic(&tk_ref_cyc, ER (*)(ID, T_RCYC *): 1, default: 0),
               "tk_ref_cyc() must return ER and take a mutable packet");
_Static_assert(TCYC_STP == 0x00 && TCYC_STA == 0x01,
               "cyclic handler status values changed");
_Static_assert(_Generic(&tk_del_alm, ER (*)(ID): 1, default: 0),
               "tk_del_alm() must return ER and take an ID");
_Static_assert(_Generic(&tk_sta_alm, ER (*)(ID, RELTIM): 1, default: 0),
               "tk_sta_alm() must return ER and take an ID and a RELTIM");
_Static_assert(_Generic(&tk_stp_alm, ER (*)(ID): 1, default: 0),
               "tk_stp_alm() must return ER and take an ID");
_Static_assert(_Generic(&tk_ref_alm, ER (*)(ID, T_RALM *): 1, default: 0),
               "tk_ref_alm() must return ER and take a mutable packet");
_Static_assert(TALM_STP == 0x00 && TALM_STA == 0x01,
               "alarm handler status values changed");
_Static_assert(_Generic(&tk_del_flg, ER (*)(ID): 1, default: 0),
               "tk_del_flg() must return ER and take an ID");
_Static_assert(_Generic(&tk_ref_flg, ER (*)(ID, T_RFLG *): 1, default: 0),
               "tk_ref_flg() must return ER and take a mutable packet");
_Static_assert(_Generic(&tk_ref_sem, ER (*)(ID, T_RSEM *): 1, default: 0),
               "tk_ref_sem() must return ER and take a mutable packet");
_Static_assert(_Generic(&tk_ref_mbx, ER (*)(ID, T_RMBX *): 1, default: 0),
               "tk_ref_mbx() must return ER and take a mutable packet");
_Static_assert(_Generic(&tk_del_mbf, ER (*)(ID): 1, default: 0),
               "tk_del_mbf() must return ER and take an ID");
_Static_assert(_Generic(&tk_rcv_mbf, INT (*)(ID, void *, TMO): 1, default: 0),
               "tk_rcv_mbf() must return INT and take a mutable buffer");
_Static_assert(_Generic(&tk_ref_mbf, ER (*)(ID, T_RMBF *): 1, default: 0),
               "tk_ref_mbf() must return ER and take a mutable packet");
_Static_assert(_Generic(&tk_del_mpf, ER (*)(ID): 1, default: 0),
               "tk_del_mpf() must return ER and take an ID");
_Static_assert(_Generic(&tk_get_mpf, ER (*)(ID, void **, TMO): 1, default: 0),
               "tk_get_mpf() must return ER and take a block pointer to fill");
_Static_assert(_Generic(&tk_rel_mpf, ER (*)(ID, void *): 1, default: 0),
               "tk_rel_mpf() must return ER and take a mutable block");
_Static_assert(_Generic(&tk_ref_mpf, ER (*)(ID, T_RMPF *): 1, default: 0),
               "tk_ref_mpf() must return ER and take a mutable packet");
_Static_assert(_Generic(&tk_del_mpl, ER (*)(ID): 1, default: 0),
               "tk_del_mpl() must return ER and take an ID");
_Static_assert(_Generic(&tk_get_mpl,
                   ER (*)(ID, SZ, void **, TMO): 1,
                   default: 0),
               "tk_get_mpl() must return ER and take a block pointer to fill");
_Static_assert(_Generic(&tk_rel_mpl, ER (*)(ID, void *): 1, default: 0),
               "tk_rel_mpl() must return ER and take a mutable block");
_Static_assert(_Generic(&tk_ref_mpl, ER (*)(ID, T_RMPL *): 1, default: 0),
               "tk_ref_mpl() must return ER and take a mutable packet");
_Static_assert(_Generic(&tk_ref_tsk, ER (*)(ID, T_RTSK *): 1, default: 0),
               "tk_ref_tsk() must return ER and take a mutable packet");
_Static_assert(_Generic(&tk_chg_pri, ER (*)(ID, PRI): 1, default: 0),
               "tk_chg_pri() must return ER and take an ID and a priority");
_Static_assert(_Generic(&tk_del_tsk, ER (*)(ID): 1, default: 0),
               "tk_del_tsk() must return ER and take an ID");
_Static_assert(_Generic(&tk_ter_tsk, ER (*)(ID): 1, default: 0),
               "tk_ter_tsk() must return ER and take an ID");
_Static_assert(_Generic(&tk_can_wup, INT (*)(ID): 1, default: 0),
               "tk_can_wup() must return INT and take an ID");
_Static_assert(_Generic(&tk_sus_tsk, ER (*)(ID): 1, default: 0),
               "tk_sus_tsk() must return ER and take an ID");
_Static_assert(_Generic(&tk_rsm_tsk, ER (*)(ID): 1, default: 0),
               "tk_rsm_tsk() must return ER and take an ID");
_Static_assert(_Generic(&tk_frsm_tsk, ER (*)(ID): 1, default: 0),
               "tk_frsm_tsk() must return ER and take an ID");
_Static_assert(TK_SUPPORT_REGOPS == TRUE, "task register profile changed");
_Static_assert(_Generic(&tk_get_reg,
                   ER (*)(ID, T_REGS *, T_EIT *, T_CREGS *): 1,
                   default: 0),
               "tk_get_reg() signature changed");
#define TD_LST_SIGNATURE(name)                                                 \
  _Static_assert(_Generic(&name, INT (*)(ID *, INT): 1, default: 0),           \
                 #name "() signature changed")
TD_LST_SIGNATURE(td_lst_tsk);
TD_LST_SIGNATURE(td_lst_sem);
TD_LST_SIGNATURE(td_lst_flg);
TD_LST_SIGNATURE(td_lst_mbx);
TD_LST_SIGNATURE(td_lst_mtx);
TD_LST_SIGNATURE(td_lst_mbf);
TD_LST_SIGNATURE(td_lst_mpf);
TD_LST_SIGNATURE(td_lst_mpl);
TD_LST_SIGNATURE(td_lst_cyc);
TD_LST_SIGNATURE(td_lst_alm);
TD_LST_SIGNATURE(td_lst_ssy);
#undef TD_LST_SIGNATURE
#define TD_REF_SIGNATURE(name, packet)                                         \
  _Static_assert(_Generic(&name, ER (*)(ID, packet *): 1, default: 0),         \
                 #name "() signature changed")
TD_REF_SIGNATURE(td_ref_tsk, TD_RTSK);
TD_REF_SIGNATURE(td_ref_tex, TD_RTEX);
TD_REF_SIGNATURE(td_ref_sem, TD_RSEM);
TD_REF_SIGNATURE(td_ref_flg, TD_RFLG);
TD_REF_SIGNATURE(td_ref_mbx, TD_RMBX);
TD_REF_SIGNATURE(td_ref_mtx, TD_RMTX);
TD_REF_SIGNATURE(td_ref_mbf, TD_RMBF);
TD_REF_SIGNATURE(td_ref_mpf, TD_RMPF);
TD_REF_SIGNATURE(td_ref_mpl, TD_RMPL);
TD_REF_SIGNATURE(td_ref_cyc, TD_RCYC);
TD_REF_SIGNATURE(td_ref_cyc_u, TD_RCYC_U);
TD_REF_SIGNATURE(td_ref_alm, TD_RALM);
TD_REF_SIGNATURE(td_ref_alm_u, TD_RALM_U);
TD_REF_SIGNATURE(td_ref_ssy, TD_RSSY);
#undef TD_REF_SIGNATURE
#define TD_QUE_SIGNATURE(name)                                                 \
  _Static_assert(_Generic(&name, INT (*)(ID, ID *, INT): 1, default: 0),       \
                 #name "() signature changed")
TD_QUE_SIGNATURE(td_sem_que);
TD_QUE_SIGNATURE(td_flg_que);
TD_QUE_SIGNATURE(td_mbx_que);
TD_QUE_SIGNATURE(td_mtx_que);
TD_QUE_SIGNATURE(td_smbf_que);
TD_QUE_SIGNATURE(td_rmbf_que);
TD_QUE_SIGNATURE(td_mpf_que);
TD_QUE_SIGNATURE(td_mpl_que);
#undef TD_QUE_SIGNATURE
_Static_assert(_Generic(&td_rdy_que, INT (*)(PRI, ID *, INT): 1, default: 0),
               "td_rdy_que() signature changed");
_Static_assert(_Generic(&td_get_utc, ER (*)(SYSTIM *, UW *): 1, default: 0),
               "td_get_utc() signature changed");
_Static_assert(_Generic(&td_get_tim, ER (*)(SYSTIM *, UW *): 1, default: 0),
               "td_get_tim() signature changed");
_Static_assert(_Generic(&td_get_otm, ER (*)(SYSTIM *, UW *): 1, default: 0),
               "td_get_otm() signature changed");
_Static_assert(_Generic(&td_get_utc_u, ER (*)(SYSTIM_U *, UW *): 1, default: 0),
               "td_get_utc_u() signature changed");
_Static_assert(_Generic(&td_get_tim_u, ER (*)(SYSTIM_U *, UW *): 1, default: 0),
               "td_get_tim_u() signature changed");
_Static_assert(_Generic(&td_get_otm_u, ER (*)(SYSTIM_U *, UW *): 1, default: 0),
               "td_get_otm_u() signature changed");
_Static_assert(_Generic(&td_ref_dsname, ER (*)(UINT, ID, UB *): 1, default: 0),
               "td_ref_dsname() signature changed");
_Static_assert(_Generic(&td_set_dsname,
                   ER (*)(UINT, ID, CONST UB *): 1,
                   default: 0),
               "td_set_dsname() signature changed");
_Static_assert(TN_TSK == 0x01 && TN_ALM == 0x0b, "object types changed");
_Static_assert(_Generic(&td_hok_svc, ER (*)(CONST TD_HSVC *): 1, default: 0),
               "td_hok_svc() signature changed");
_Static_assert(_Generic(&td_hok_dsp, ER (*)(CONST TD_HDSP *): 1, default: 0),
               "td_hok_dsp() signature changed");
_Static_assert(_Generic(&td_hok_int, ER (*)(CONST TD_HINT *): 1, default: 0),
               "td_hok_int() signature changed");
// Each hook packet is a pair of routines, in the order of the specification.
_Static_assert(offsetof(TD_HSVC, leave) == sizeof(FP) &&
                   offsetof(TD_HDSP, stop) == sizeof(FP) &&
                   offsetof(TD_HINT, leave) == sizeof(FP),
               "hook packets changed");
_Static_assert(TK_SUPPORT_DBGSPT == TRUE, "debugger support profile changed");
_Static_assert(_Generic(&td_ref_sys, ER (*)(TD_RSYS *): 1, default: 0),
               "td_ref_sys() signature changed");
// The task's start address and stack, which td_ref_tsk() adds to T_RTSK.
_Static_assert(_Generic(((TD_RTSK *)0)->task, FP: 1, default: 0),
               "TD_RTSK.task must be a function pointer");
_Static_assert(_Generic(((TD_RTSK *)0)->stksz, SZ: 1, default: 0),
               "TD_RTSK.stksz must be a SZ");
_Static_assert(_Generic(((TD_RTSK *)0)->istack, void *: 1, default: 0),
               "TD_RTSK.istack must be a void *");
_Static_assert(_Generic(&td_get_reg,
                   ER (*)(ID, T_REGS *, T_EIT *, T_CREGS *): 1,
                   default: 0),
               "td_get_reg() signature changed");
_Static_assert(_Generic(&tk_dis_wai, INT (*)(ID, UW): 1, default: 0),
               "tk_dis_wai() must return INT and take an ID and a wait mask");
_Static_assert(_Generic(&tk_ena_wai, ER (*)(ID): 1, default: 0),
               "tk_ena_wai() must return ER and take an ID");
_Static_assert(
    _Generic(&tk_sig_tev, ER (*)(ID, INT): 1, default: 0),
    "tk_sig_tev() must return ER and take an ID and an event number");
_Static_assert(_Generic(&tk_wai_tev, INT (*)(UINT, TMO): 1, default: 0),
               "tk_wai_tev() must return INT and take an event pattern and a "
               "time limit");
_Static_assert(TTX_SVC == 0x80000000U, "TTX_SVC changed");
_Static_assert(_Generic(&tk_ena_tex, ER (*)(ID, UINT): 1, default: 0),
               "tk_ena_tex() must return ER and take an ID and a pattern");
_Static_assert(_Generic(&tk_dis_tex, ER (*)(ID, UINT): 1, default: 0),
               "tk_dis_tex() must return ER and take an ID and a pattern");
_Static_assert(_Generic(&tk_ras_tex, ER (*)(ID, INT): 1, default: 0),
               "tk_ras_tex() must return ER and take an ID and a code");
_Static_assert(_Generic(&tk_end_tex, INT (*)(BOOL): 1, default: 0),
               "tk_end_tex() must return INT and take a BOOL");
_Static_assert(_Generic(&tk_ref_tex, ER (*)(ID, T_RTEX *): 1, default: 0),
               "tk_ref_tex() must return ER and take a mutable packet");
_Static_assert(_Generic(&tk_evt_ssy, ER (*)(ID, INT, INT): 1, default: 0),
               "tk_evt_ssy() must return ER and take an ID and two INTs");
_Static_assert(_Generic(&tk_ref_ssy, ER (*)(ID, T_RSSY *): 1, default: 0),
               "tk_ref_ssy() must return ER and take a mutable packet");
_Static_assert(_Generic(&tk_ref_idv, ER (*)(T_IDEV *): 1, default: 0),
               "tk_ref_idv() must return ER and take a mutable packet");
_Static_assert(TD_PROTECT == 0x8000 && TD_REMOVABLE == 0x4000 &&
                   TD_DEVKIND == 0x00ff && TD_DEVTYPE == 0x00f0 &&
                   TDK_UNDEF == 0x0000 && TDK_DISK == 0x0010 &&
                   TDK_DISK_UNDEF == 0x0010 && TDK_DISK_RAM == 0x0011 &&
                   TDK_DISK_ROM == 0x0012 && TDK_DISK_FLA == 0x0013 &&
                   TDK_DISK_FD == 0x0014 && TDK_DISK_HD == 0x0015 &&
                   TDK_DISK_CDROM == 0x0016,
               "device attribute constants changed");
_Static_assert(TDN_EVENT == -1 && TDN_DISKINFO == -2 && TDN_DISPSPEC == -3 &&
                   TDN_PCMCIAINFO == -4 && TDN_DISKINFO_D == -5,
               "common attribute data numbers changed");
_Static_assert(DiskFmt_STD == 0 && DiskFmt_CDROM == 4,
               "disk format values changed");
_Static_assert(sizeof(DiskFormat) == 4 && sizeof(DiskInfo) == 16 &&
                   offsetof(DiskInfo, format) == 0 &&
                   offsetof(DiskInfo, blocksize) == 8 &&
                   offsetof(DiskInfo, blockcont) == 12 &&
                   _Generic(&((DiskInfo *)0)->blocksize, W *: 1, default: 0) &&
                   _Generic(&((DiskInfo *)0)->blockcont, W *: 1, default: 0),
               "DiskInfo layout changed");
// A signed bit field of 1 bit would read 1 back as -1.
_Static_assert(_Generic(((DiskInfo *)0)->protect, UW: 1, default: 0) &&
                   _Generic(((DiskInfo *)0)->removable, UW: 1, default: 0) &&
                   _Generic(((DiskInfo *)0)->rsv, UW: 1, default: 0) &&
                   _Generic(((DiskInfo_D *)0)->protect, BOOL: 1, default: 0) &&
                   _Generic(((DiskInfo_D *)0)->removable,
                       BOOL: 1,
                       default: 0) &&
                   _Generic(((DiskInfo_D *)0)->rsv, UW: 1, default: 0),
               "disk information bit fields changed");
_Static_assert(
    sizeof(DiskInfo_D) == 24 && offsetof(DiskInfo_D, format) == 0 &&
        offsetof(DiskInfo_D, blocksize) == 8 &&
        offsetof(DiskInfo_D, blockcont_d) == 16 &&
        _Generic(&((DiskInfo_D *)0)->blocksize, W *: 1, default: 0) &&
        _Generic(&((DiskInfo_D *)0)->blockcont_d, D *: 1, default: 0),
    "DiskInfo_D layout changed");
_Static_assert(TDE_unknown == 0 && TDE_MOUNT == 0x01 && TDE_EJECT == 0x02 &&
                   TDE_POWEROFF == 0x31 && TDE_POWERLOW == 0x32 &&
                   TDE_POWERFAIL == 0x33 && TDE_POWERSUS == 0x34,
               "device event types changed");
_Static_assert(sizeof(TDEvtTyp) == 4 && sizeof(T_DEVEVT) == 4 &&
                   offsetof(T_DEVEVT, evttyp) == 0 &&
                   _Generic(&((T_DEVEVT *)0)->evttyp,
                       TDEvtTyp *: 1,
                       default: 0),
               "T_DEVEVT layout changed");
_Static_assert(sizeof(T_DEVEVT_ID) == 8 && offsetof(T_DEVEVT_ID, evttyp) == 0 &&
                   offsetof(T_DEVEVT_ID, devid) == 4 &&
                   _Generic(&((T_DEVEVT_ID *)0)->evttyp,
                       TDEvtTyp *: 1,
                       default: 0) &&
                   _Generic(&((T_DEVEVT_ID *)0)->devid, ID *: 1, default: 0),
               "T_DEVEVT_ID layout changed");
_Static_assert(
    sizeof(T_DEVEVT_EX) == 24 && offsetof(T_DEVEVT_EX, evttyp) == 0 &&
        offsetof(T_DEVEVT_EX, devid) == 4 &&
        offsetof(T_DEVEVT_EX, exdat) == 8 &&
        _Generic(&((T_DEVEVT_EX *)0)->evttyp, TDEvtTyp *: 1, default: 0) &&
        _Generic(&((T_DEVEVT_EX *)0)->devid, ID *: 1, default: 0) &&
        _Generic(&((T_DEVEVT_EX *)0)->exdat, UB (*)[16]: 1, default: 0),
    "T_DEVEVT_EX layout changed");
_Static_assert(_Generic(&tk_cls_dev, ER (*)(ID, UINT): 1, default: 0),
               "tk_cls_dev() must return ER and take an ID and a UINT");
_Static_assert(_Generic(&tk_rea_dev,
                   ID (*)(ID, W, void *, SZ, TMO): 1,
                   default: 0),
               "tk_rea_dev() must return ID and take a mutable buffer");
_Static_assert(_Generic(&tk_srea_dev,
                   ER (*)(ID, W, void *, SZ, SZ *): 1,
                   default: 0),
               "tk_srea_dev() must return ER and take a mutable buffer");
_Static_assert(_Generic(&tk_wai_dev,
                   ID (*)(ID, ID, SZ *, ER *, TMO): 1,
                   default: 0),
               "tk_wai_dev() must return ID and take two mutable results");
_Static_assert(TK_SUPPORT_LARGEDEV == TRUE, "large device profile changed");
_Static_assert(_Generic(&tk_rea_dev_du,
                   ID (*)(ID, D, void *, SZ, TMO_U): 1,
                   default: 0),
               "tk_rea_dev_du() must return ID and take a mutable buffer");
_Static_assert(_Generic(&tk_wri_dev_du,
                   ID (*)(ID, D, CONST void *, SZ, TMO_U): 1,
                   default: 0),
               "tk_wri_dev_du() must return ID and take a const buffer");
_Static_assert(_Generic(&tk_srea_dev_d,
                   ER (*)(ID, D, void *, SZ, SZ *): 1,
                   default: 0),
               "tk_srea_dev_d() must return ER and take a mutable buffer");
_Static_assert(_Generic(&tk_swri_dev_d,
                   ER (*)(ID, D, CONST void *, SZ, SZ *): 1,
                   default: 0),
               "tk_swri_dev_d() must return ER and take a const buffer");
_Static_assert(_Generic(&tk_wai_dev_u,
                   ID (*)(ID, ID, SZ *, ER *, TMO_U): 1,
                   default: 0),
               "tk_wai_dev_u() must return ID and take two mutable results");
_Static_assert(_Generic(&tk_sus_dev, INT (*)(UINT): 1, default: 0),
               "tk_sus_dev() must return INT and take a UINT");
_Static_assert(_Generic(&tk_evt_dev, INT (*)(ID, INT, void *): 1, default: 0),
               "tk_evt_dev() must return INT and take an ID, an INT and a "
               "pointer");
_Static_assert(TD_READ == 0x1 && TD_WRITE == 0x2 && TD_UPDATE == 0x3 &&
                   TD_EXCL == 0x100 && TD_WEXCL == 0x200 && TD_REXCL == 0x400 &&
                   TD_EJECT == 0x1,
               "device open mode constants changed");
_Static_assert(TD_SUSPEND == 1 && TD_DISSUS == 2 && TD_ENASUS == 3 &&
                   TD_CHECK == 4 && TD_FORCE == 0x8000 && TDV_SUSPEND == -1 &&
                   TDV_RESUME == -2 && TDV_CARDEVT == 1 && TDV_USBEVT == 2,
               "device suspend and event constants changed");
_Static_assert(L_DEVNM == 8 && TDA_OPENREQ == 0x0001 && TDA_TMO_U == 0x0002 &&
                   TDA_DEV_D == 0x0004 && TDC_READ == 1 && TDC_WRITE == 2,
               "device management constants changed");
_Static_assert(TSEVT_SUSPEND_BEGIN == 1 && TSEVT_SUSPEND_DONE == 2 &&
                   TSEVT_RESUME_BEGIN == 3 && TSEVT_RESUME_DONE == 4 &&
                   TSEVT_DEVICE_REGIST == 5 && TSEVT_DEVICE_DELETE == 6,
               "device management event types changed");
_Static_assert(TPRI_INI == 0, "TPRI_INI changed");
_Static_assert(_Generic(&tk_get_tid, ID (*)(void): 1, default: 0),
               "tk_get_tid() must return ID and take no argument");
_Static_assert(_Generic(&tk_ref_ver, ER (*)(T_RVER *): 1, default: 0),
               "tk_ref_ver() must return ER and take a mutable packet");
_Static_assert(sizeof(T_RVER) == 16 && offsetof(T_RVER, maker) == 0 &&
                   offsetof(T_RVER, prid) == 2 &&
                   offsetof(T_RVER, spver) == 4 &&
                   offsetof(T_RVER, prver) == 6 && offsetof(T_RVER, prno) == 8,
               "T_RVER layout changed");
_Static_assert(_Generic(&tk_ref_sys, ER (*)(T_RSYS *): 1, default: 0),
               "tk_ref_sys() must return ER and take a mutable packet");
_Static_assert(TSS_TSK == 0 && TSS_DDSP == 1 && TSS_DINT == 2 &&
                   TSS_INDP == 4 && TSS_QTSK == 8,
               "TSS_xxx values changed");
_Static_assert(sizeof(T_RSYS) == 12 && offsetof(T_RSYS, sysstat) == 0 &&
                   offsetof(T_RSYS, runtskid) == 4 &&
                   offsetof(T_RSYS, schedtskid) == 8,
               "T_RSYS layout changed");
_Static_assert(TPRI_RUN == 0, "TPRI_RUN changed");
_Static_assert(_Generic(&tk_rot_rdq, ER (*)(PRI): 1, default: 0),
               "tk_rot_rdq() must return ER and take a priority");
_Static_assert(_Generic(&tk_dis_dsp, ER (*)(void): 1, default: 0),
               "tk_dis_dsp() must return ER and take no argument");
_Static_assert(_Generic(&tk_ena_dsp, ER (*)(void): 1, default: 0),
               "tk_ena_dsp() must return ER and take no argument");
_Static_assert(_Generic(&tk_del_mtx, ER (*)(ID): 1, default: 0),
               "tk_del_mtx() must return ER and take an ID");
_Static_assert(_Generic(&tk_loc_mtx, ER (*)(ID, TMO): 1, default: 0),
               "tk_loc_mtx() must return ER and take an ID and a time limit");
_Static_assert(_Generic(&tk_unl_mtx, ER (*)(ID): 1, default: 0),
               "tk_unl_mtx() must return ER and take an ID");
_Static_assert(_Generic(&tk_ref_mtx, ER (*)(ID, T_RMTX *): 1, default: 0),
               "tk_ref_mtx() must return ER and take a mutable packet");
_Static_assert(TA_TFIFO == 0x0 && TA_TPRI == 0x1 && TA_INHERIT == 0x2 &&
                   TA_CEILING == 0x3,
               "mutex protocol values changed");
#if defined(__riscv) && __riscv_xlen == 32
_Static_assert(sizeof(T_RMBF) == 24 && offsetof(T_RMBF, exinf) == 0 &&
                   offsetof(T_RMBF, wtsk) == 4 && offsetof(T_RMBF, stsk) == 8 &&
                   offsetof(T_RMBF, msgsz) == 12 &&
                   offsetof(T_RMBF, frbufsz) == 16 &&
                   offsetof(T_RMBF, maxmsz) == 20,
               "RV32 T_RMBF layout changed");
_Static_assert(sizeof(T_REGS) == 112 && offsetof(T_REGS, ra) == 0 &&
                   offsetof(T_REGS, a0) == 24 && offsetof(T_REGS, s2) == 56 &&
                   offsetof(T_REGS, t6) == 108 && sizeof(T_EIT) == 4 &&
                   offsetof(T_EIT, pc) == 0 && sizeof(T_CREGS) == 4 &&
                   offsetof(T_CREGS, sp) == 0,
               "RV32 task register packet layout changed");
_Static_assert(
    sizeof(T_RTSK) == 44 && offsetof(T_RTSK, exinf) == 0 &&
        offsetof(T_RTSK, tskpri) == 4 && offsetof(T_RTSK, tskbpri) == 8 &&
        offsetof(T_RTSK, tskstat) == 12 && offsetof(T_RTSK, tskwait) == 16 &&
        offsetof(T_RTSK, wid) == 20 && offsetof(T_RTSK, wupcnt) == 24 &&
        offsetof(T_RTSK, suscnt) == 28 && offsetof(T_RTSK, waitmask) == 32 &&
        offsetof(T_RTSK, texmask) == 36 && offsetof(T_RTSK, tskevent) == 40,
    "RV32 T_RTSK layout changed");
_Static_assert(sizeof(T_CMBF) == 20 && offsetof(T_CMBF, exinf) == 0 &&
                   offsetof(T_CMBF, mbfatr) == 4 &&
                   offsetof(T_CMBF, bufsz) == 8 &&
                   offsetof(T_CMBF, maxmsz) == 12 &&
                   offsetof(T_CMBF, bufptr) == 16,
               "RV32 T_CMBF layout changed");
_Static_assert(sizeof(T_CMPF) == 20 && offsetof(T_CMPF, exinf) == 0 &&
                   offsetof(T_CMPF, mpfatr) == 4 &&
                   offsetof(T_CMPF, mpfcnt) == 8 &&
                   offsetof(T_CMPF, blfsz) == 12 &&
                   offsetof(T_CMPF, bufptr) == 16,
               "RV32 T_CMPF layout changed");
_Static_assert(sizeof(T_RMPF) == 12 && offsetof(T_RMPF, exinf) == 0 &&
                   offsetof(T_RMPF, wtsk) == 4 && offsetof(T_RMPF, frbcnt) == 8,
               "RV32 T_RMPF layout changed");
_Static_assert(sizeof(T_CMPL) == 16 && offsetof(T_CMPL, exinf) == 0 &&
                   offsetof(T_CMPL, mplatr) == 4 &&
                   offsetof(T_CMPL, mplsz) == 8 &&
                   offsetof(T_CMPL, bufptr) == 12,
               "RV32 T_CMPL layout changed");
_Static_assert(sizeof(T_RMPL) == 16 && offsetof(T_RMPL, exinf) == 0 &&
                   offsetof(T_RMPL, wtsk) == 4 && offsetof(T_RMPL, frsz) == 8 &&
                   offsetof(T_RMPL, maxsz) == 12,
               "RV32 T_RMPL layout changed");
_Static_assert(sizeof(T_CMTX) == 12 && offsetof(T_CMTX, exinf) == 0 &&
                   offsetof(T_CMTX, mtxatr) == 4 &&
                   offsetof(T_CMTX, ceilpri) == 8,
               "RV32 T_CMTX layout changed");
_Static_assert(sizeof(T_RMTX) == 12 && offsetof(T_RMTX, exinf) == 0 &&
                   offsetof(T_RMTX, htsk) == 4 && offsetof(T_RMTX, wtsk) == 8,
               "RV32 T_RMTX layout changed");
_Static_assert(sizeof(T_RFLG) == 12 && offsetof(T_RFLG, exinf) == 0 &&
                   offsetof(T_RFLG, wtsk) == 4 && offsetof(T_RFLG, flgptn) == 8,
               "RV32 T_RFLG layout changed");
_Static_assert(sizeof(T_RSEM) == 12 && offsetof(T_RSEM, exinf) == 0 &&
                   offsetof(T_RSEM, wtsk) == 4 && offsetof(T_RSEM, semcnt) == 8,
               "RV32 T_RSEM layout changed");
_Static_assert(sizeof(T_RMBX) == 12 && offsetof(T_RMBX, exinf) == 0 &&
                   offsetof(T_RMBX, wtsk) == 4 && offsetof(T_RMBX, pk_msg) == 8,
               "RV32 T_RMBX layout changed");
_Static_assert(sizeof(T_CCYC) == 20 && offsetof(T_CCYC, exinf) == 0 &&
                   offsetof(T_CCYC, cycatr) == 4 &&
                   offsetof(T_CCYC, cychdr) == 8 &&
                   offsetof(T_CCYC, cyctim) == 12 &&
                   offsetof(T_CCYC, cycphs) == 16,
               "RV32 T_CCYC layout changed");
_Static_assert(sizeof(T_RCYC) == 12 && offsetof(T_RCYC, exinf) == 0 &&
                   offsetof(T_RCYC, lfttim) == 4 &&
                   offsetof(T_RCYC, cycstat) == 8,
               "RV32 T_RCYC layout changed");
_Static_assert(sizeof(T_CCYC_U) == 32 && offsetof(T_CCYC_U, exinf) == 0 &&
                   offsetof(T_CCYC_U, cycatr) == 4 &&
                   offsetof(T_CCYC_U, cychdr) == 8 &&
                   offsetof(T_CCYC_U, cyctim_u) == 16 &&
                   offsetof(T_CCYC_U, cycphs_u) == 24,
               "RV32 T_CCYC_U layout changed");
_Static_assert(sizeof(T_RCYC_U) == 24 && offsetof(T_RCYC_U, exinf) == 0 &&
                   offsetof(T_RCYC_U, lfttim_u) == 8 &&
                   offsetof(T_RCYC_U, cycstat) == 16,
               "RV32 T_RCYC_U layout changed");
_Static_assert(sizeof(T_RALM_U) == 24 && offsetof(T_RALM_U, exinf) == 0 &&
                   offsetof(T_RALM_U, lfttim_u) == 8 &&
                   offsetof(T_RALM_U, almstat) == 16,
               "RV32 T_RALM_U layout changed");
_Static_assert(sizeof(T_CALM) == 12 && offsetof(T_CALM, exinf) == 0 &&
                   offsetof(T_CALM, almatr) == 4 &&
                   offsetof(T_CALM, almhdr) == 8,
               "RV32 T_CALM layout changed");
_Static_assert(sizeof(T_RALM) == 12 && offsetof(T_RALM, exinf) == 0 &&
                   offsetof(T_RALM, lfttim) == 4 &&
                   offsetof(T_RALM, almstat) == 8,
               "RV32 T_RALM layout changed");
_Static_assert(sizeof(T_DTEX) == 8 && offsetof(T_DTEX, texatr) == 0 &&
                   offsetof(T_DTEX, texhdr) == 4,
               "RV32 T_DTEX layout changed");
_Static_assert(sizeof(T_RTEX) == 8 && offsetof(T_RTEX, pendtex) == 0 &&
                   offsetof(T_RTEX, texmask) == 4,
               "RV32 T_RTEX layout changed");
_Static_assert(sizeof(T_DSSY) == 20 && offsetof(T_DSSY, ssyatr) == 0 &&
                   offsetof(T_DSSY, ssypri) == 4 &&
                   offsetof(T_DSSY, svchdr) == 8 &&
                   offsetof(T_DSSY, breakfn) == 12 &&
                   offsetof(T_DSSY, eventfn) == 16,
               "RV32 T_DSSY layout changed");
_Static_assert(sizeof(T_RSSY) == 4 && offsetof(T_RSSY, ssypri) == 0,
               "RV32 T_RSSY layout changed");
_Static_assert(
    sizeof(T_DDEV) == 44 && offsetof(T_DDEV, exinf) == 0 &&
        offsetof(T_DDEV, drvatr) == 4 && offsetof(T_DDEV, devatr) == 8 &&
        offsetof(T_DDEV, nsub) == 12 && offsetof(T_DDEV, blksz) == 16 &&
        offsetof(T_DDEV, openfn) == 20 && offsetof(T_DDEV, closefn) == 24 &&
        offsetof(T_DDEV, execfn) == 28 && offsetof(T_DDEV, waitfn) == 32 &&
        offsetof(T_DDEV, abortfn) == 36 && offsetof(T_DDEV, eventfn) == 40,
    "RV32 T_DDEV layout changed");
_Static_assert(sizeof(T_DEVREQ) == 36 && offsetof(T_DEVREQ, next) == 0 &&
                   offsetof(T_DEVREQ, exinf) == 4 &&
                   offsetof(T_DEVREQ, devid) == 8 &&
                   offsetof(T_DEVREQ, start) == 16 &&
                   offsetof(T_DEVREQ, size) == 20 &&
                   offsetof(T_DEVREQ, buf) == 24 &&
                   offsetof(T_DEVREQ, asize) == 28 &&
                   offsetof(T_DEVREQ, error) == 32,
               "RV32 T_DEVREQ layout changed");
_Static_assert(sizeof(T_DEVREQ_D) == 40 && offsetof(T_DEVREQ_D, next) == 0 &&
                   offsetof(T_DEVREQ_D, exinf) == 4 &&
                   offsetof(T_DEVREQ_D, devid) == 8 &&
                   offsetof(T_DEVREQ_D, start_d) == 16 &&
                   offsetof(T_DEVREQ_D, size) == 24 &&
                   offsetof(T_DEVREQ_D, buf) == 28 &&
                   offsetof(T_DEVREQ_D, asize) == 32 &&
                   offsetof(T_DEVREQ_D, error) == 36,
               "RV32 T_DEVREQ_D layout changed");
_Static_assert(sizeof(T_IDEV) == 4 && offsetof(T_IDEV, evtmbfid) == 0,
               "RV32 T_IDEV layout changed");
#endif
#if defined(__riscv) && __riscv_xlen == 64
_Static_assert(sizeof(T_RMBF) == 32 && offsetof(T_RMBF, exinf) == 0 &&
                   offsetof(T_RMBF, wtsk) == 8 &&
                   offsetof(T_RMBF, stsk) == 12 &&
                   offsetof(T_RMBF, msgsz) == 16 &&
                   offsetof(T_RMBF, frbufsz) == 20 &&
                   offsetof(T_RMBF, maxmsz) == 24,
               "RV64 T_RMBF layout changed");
_Static_assert(sizeof(T_REGS) == 224 && offsetof(T_REGS, ra) == 0 &&
                   offsetof(T_REGS, a0) == 48 && offsetof(T_REGS, s2) == 112 &&
                   offsetof(T_REGS, t6) == 216 && sizeof(T_EIT) == 8 &&
                   offsetof(T_EIT, pc) == 0 && sizeof(T_CREGS) == 8 &&
                   offsetof(T_CREGS, sp) == 0,
               "RV64 task register packet layout changed");
// The offsets do not show a member that is narrower than a register and has
// padding behind it.
#define WIDE(a, b, c, d)                                                       \
  (sizeof(((T_REGS *)0)->a) == 8 && sizeof(((T_REGS *)0)->b) == 8 &&           \
   sizeof(((T_REGS *)0)->c) == 8 && sizeof(((T_REGS *)0)->d) == 8)
_Static_assert(WIDE(ra, t0, t1, t2) && WIDE(s0, s1, a0, a1) &&
                   WIDE(a2, a3, a4, a5) && WIDE(a6, a7, s2, s3) &&
                   WIDE(s4, s5, s6, s7) && WIDE(s8, s9, s10, s11) &&
                   WIDE(t3, t4, t5, t6),
               "a member of T_REGS is narrower than an RV64 register");
#undef WIDE
_Static_assert(
    sizeof(T_RTSK) == 48 && offsetof(T_RTSK, exinf) == 0 &&
        offsetof(T_RTSK, tskpri) == 8 && offsetof(T_RTSK, tskbpri) == 12 &&
        offsetof(T_RTSK, tskstat) == 16 && offsetof(T_RTSK, tskwait) == 20 &&
        offsetof(T_RTSK, wid) == 24 && offsetof(T_RTSK, wupcnt) == 28 &&
        offsetof(T_RTSK, suscnt) == 32 && offsetof(T_RTSK, waitmask) == 36 &&
        offsetof(T_RTSK, texmask) == 40 && offsetof(T_RTSK, tskevent) == 44,
    "RV64 T_RTSK layout changed");
_Static_assert(sizeof(T_CMBF) == 32 && offsetof(T_CMBF, exinf) == 0 &&
                   offsetof(T_CMBF, mbfatr) == 8 &&
                   offsetof(T_CMBF, bufsz) == 12 &&
                   offsetof(T_CMBF, maxmsz) == 16 &&
                   offsetof(T_CMBF, bufptr) == 24,
               "RV64 T_CMBF layout changed");
_Static_assert(sizeof(T_CMPF) == 32 && offsetof(T_CMPF, exinf) == 0 &&
                   offsetof(T_CMPF, mpfatr) == 8 &&
                   offsetof(T_CMPF, mpfcnt) == 12 &&
                   offsetof(T_CMPF, blfsz) == 16 &&
                   offsetof(T_CMPF, bufptr) == 24,
               "RV64 T_CMPF layout changed");
_Static_assert(sizeof(T_RMPF) == 16 && offsetof(T_RMPF, exinf) == 0 &&
                   offsetof(T_RMPF, wtsk) == 8 &&
                   offsetof(T_RMPF, frbcnt) == 12,
               "RV64 T_RMPF layout changed");
_Static_assert(sizeof(T_CMPL) == 24 && offsetof(T_CMPL, exinf) == 0 &&
                   offsetof(T_CMPL, mplatr) == 8 &&
                   offsetof(T_CMPL, mplsz) == 12 &&
                   offsetof(T_CMPL, bufptr) == 16,
               "RV64 T_CMPL layout changed");
_Static_assert(sizeof(T_RMPL) == 24 && offsetof(T_RMPL, exinf) == 0 &&
                   offsetof(T_RMPL, wtsk) == 8 &&
                   offsetof(T_RMPL, frsz) == 12 &&
                   offsetof(T_RMPL, maxsz) == 16,
               "RV64 T_RMPL layout changed");
_Static_assert(sizeof(T_CMTX) == 16 && offsetof(T_CMTX, exinf) == 0 &&
                   offsetof(T_CMTX, mtxatr) == 8 &&
                   offsetof(T_CMTX, ceilpri) == 12,
               "RV64 T_CMTX layout changed");
_Static_assert(sizeof(T_RMTX) == 16 && offsetof(T_RMTX, exinf) == 0 &&
                   offsetof(T_RMTX, htsk) == 8 && offsetof(T_RMTX, wtsk) == 12,
               "RV64 T_RMTX layout changed");
_Static_assert(sizeof(T_RFLG) == 16 && offsetof(T_RFLG, exinf) == 0 &&
                   offsetof(T_RFLG, wtsk) == 8 &&
                   offsetof(T_RFLG, flgptn) == 12,
               "RV64 T_RFLG layout changed");
_Static_assert(sizeof(T_RSEM) == 16 && offsetof(T_RSEM, exinf) == 0 &&
                   offsetof(T_RSEM, wtsk) == 8 &&
                   offsetof(T_RSEM, semcnt) == 12,
               "RV64 T_RSEM layout changed");
_Static_assert(sizeof(T_RMBX) == 24 && offsetof(T_RMBX, exinf) == 0 &&
                   offsetof(T_RMBX, wtsk) == 8 &&
                   offsetof(T_RMBX, pk_msg) == 16,
               "RV64 T_RMBX layout changed");
_Static_assert(sizeof(T_CCYC) == 32 && offsetof(T_CCYC, exinf) == 0 &&
                   offsetof(T_CCYC, cycatr) == 8 &&
                   offsetof(T_CCYC, cychdr) == 16 &&
                   offsetof(T_CCYC, cyctim) == 24 &&
                   offsetof(T_CCYC, cycphs) == 28,
               "RV64 T_CCYC layout changed");
_Static_assert(sizeof(T_RCYC) == 16 && offsetof(T_RCYC, exinf) == 0 &&
                   offsetof(T_RCYC, lfttim) == 8 &&
                   offsetof(T_RCYC, cycstat) == 12,
               "RV64 T_RCYC layout changed");
_Static_assert(sizeof(T_CCYC_U) == 40 && offsetof(T_CCYC_U, exinf) == 0 &&
                   offsetof(T_CCYC_U, cycatr) == 8 &&
                   offsetof(T_CCYC_U, cychdr) == 16 &&
                   offsetof(T_CCYC_U, cyctim_u) == 24 &&
                   offsetof(T_CCYC_U, cycphs_u) == 32,
               "RV64 T_CCYC_U layout changed");
_Static_assert(sizeof(T_RCYC_U) == 24 && offsetof(T_RCYC_U, exinf) == 0 &&
                   offsetof(T_RCYC_U, lfttim_u) == 8 &&
                   offsetof(T_RCYC_U, cycstat) == 16,
               "RV64 T_RCYC_U layout changed");
_Static_assert(sizeof(T_RALM_U) == 24 && offsetof(T_RALM_U, exinf) == 0 &&
                   offsetof(T_RALM_U, lfttim_u) == 8 &&
                   offsetof(T_RALM_U, almstat) == 16,
               "RV64 T_RALM_U layout changed");
_Static_assert(sizeof(T_CALM) == 24 && offsetof(T_CALM, exinf) == 0 &&
                   offsetof(T_CALM, almatr) == 8 &&
                   offsetof(T_CALM, almhdr) == 16,
               "RV64 T_CALM layout changed");
_Static_assert(sizeof(T_RALM) == 16 && offsetof(T_RALM, exinf) == 0 &&
                   offsetof(T_RALM, lfttim) == 8 &&
                   offsetof(T_RALM, almstat) == 12,
               "RV64 T_RALM layout changed");
_Static_assert(sizeof(T_DTEX) == 16 && offsetof(T_DTEX, texatr) == 0 &&
                   offsetof(T_DTEX, texhdr) == 8,
               "RV64 T_DTEX layout changed");
_Static_assert(sizeof(T_RTEX) == 8 && offsetof(T_RTEX, pendtex) == 0 &&
                   offsetof(T_RTEX, texmask) == 4,
               "RV64 T_RTEX layout changed");
_Static_assert(sizeof(T_DSSY) == 32 && offsetof(T_DSSY, ssyatr) == 0 &&
                   offsetof(T_DSSY, ssypri) == 4 &&
                   offsetof(T_DSSY, svchdr) == 8 &&
                   offsetof(T_DSSY, breakfn) == 16 &&
                   offsetof(T_DSSY, eventfn) == 24,
               "RV64 T_DSSY layout changed");
_Static_assert(sizeof(T_RSSY) == 4 && offsetof(T_RSSY, ssypri) == 0,
               "RV64 T_RSSY layout changed");
_Static_assert(
    sizeof(T_DDEV) == 72 && offsetof(T_DDEV, exinf) == 0 &&
        offsetof(T_DDEV, drvatr) == 8 && offsetof(T_DDEV, devatr) == 12 &&
        offsetof(T_DDEV, nsub) == 16 && offsetof(T_DDEV, blksz) == 20 &&
        offsetof(T_DDEV, openfn) == 24 && offsetof(T_DDEV, closefn) == 32 &&
        offsetof(T_DDEV, execfn) == 40 && offsetof(T_DDEV, waitfn) == 48 &&
        offsetof(T_DDEV, abortfn) == 56 && offsetof(T_DDEV, eventfn) == 64,
    "RV64 T_DDEV layout changed");
_Static_assert(sizeof(T_DEVREQ) == 48 && offsetof(T_DEVREQ, next) == 0 &&
                   offsetof(T_DEVREQ, exinf) == 8 &&
                   offsetof(T_DEVREQ, devid) == 16 &&
                   offsetof(T_DEVREQ, start) == 24 &&
                   offsetof(T_DEVREQ, size) == 28 &&
                   offsetof(T_DEVREQ, buf) == 32 &&
                   offsetof(T_DEVREQ, asize) == 40 &&
                   offsetof(T_DEVREQ, error) == 44,
               "RV64 T_DEVREQ layout changed");
_Static_assert(sizeof(T_DEVREQ_D) == 56 && offsetof(T_DEVREQ_D, next) == 0 &&
                   offsetof(T_DEVREQ_D, exinf) == 8 &&
                   offsetof(T_DEVREQ_D, devid) == 16 &&
                   offsetof(T_DEVREQ_D, start_d) == 24 &&
                   offsetof(T_DEVREQ_D, size) == 32 &&
                   offsetof(T_DEVREQ_D, buf) == 40 &&
                   offsetof(T_DEVREQ_D, asize) == 48 &&
                   offsetof(T_DEVREQ_D, error) == 52,
               "RV64 T_DEVREQ_D layout changed");
_Static_assert(sizeof(T_IDEV) == 4 && offsetof(T_IDEV, evtmbfid) == 0,
               "RV64 T_IDEV layout changed");
#endif
_Static_assert(_Generic(&tk_get_utc, ER (*)(SYSTIM *): 1, default: 0),
               "tk_get_utc() must take a mutable SYSTIM pointer");
_Static_assert(_Generic(&tk_get_tim, ER (*)(SYSTIM *): 1, default: 0),
               "tk_get_tim() must take a mutable SYSTIM pointer");
_Static_assert(_Generic(&tk_get_otm, ER (*)(SYSTIM *): 1, default: 0),
               "tk_get_otm() must take a mutable SYSTIM pointer");

_Static_assert(_Generic(&tk_slp_tsk_u, ER (*)(TMO_U): 1, default: 0),
               "tk_slp_tsk_u() must return ER and take a TMO_U");
_Static_assert(_Generic(&tk_dly_tsk_u, ER (*)(RELTIM_U): 1, default: 0),
               "tk_dly_tsk_u() must return ER and take a RELTIM_U");
_Static_assert(_Generic(&tk_wai_tev_u, INT (*)(UINT, TMO_U): 1, default: 0),
               "tk_wai_tev_u() must return INT and take a UINT and a TMO_U");
_Static_assert(_Generic(&tk_wai_sem_u, ER (*)(ID, INT, TMO_U): 1, default: 0),
               "tk_wai_sem_u() must return ER and take an ID, an INT and a "
               "TMO_U");
_Static_assert(_Generic(&tk_wai_flg_u,
                   ER (*)(ID, UINT, UINT, UINT *, TMO_U): 1,
                   default: 0),
               "tk_wai_flg_u() must be tk_wai_flg() with a TMO_U");
_Static_assert(_Generic(&tk_rcv_mbx_u,
                   ER (*)(ID, T_MSG **, TMO_U): 1,
                   default: 0),
               "tk_rcv_mbx_u() must be tk_rcv_mbx() with a TMO_U");
_Static_assert(_Generic(&tk_rcv_mbf_u,
                   INT (*)(ID, void *, TMO_U): 1,
                   default: 0),
               "tk_rcv_mbf_u() must be tk_rcv_mbf() with a TMO_U");
_Static_assert(_Generic(&tk_loc_mtx_u, ER (*)(ID, TMO_U): 1, default: 0),
               "tk_loc_mtx_u() must be tk_loc_mtx() with a TMO_U");
_Static_assert(_Generic(&tk_get_mpf_u,
                   ER (*)(ID, void **, TMO_U): 1,
                   default: 0),
               "tk_get_mpf_u() must be tk_get_mpf() with a TMO_U");
_Static_assert(_Generic(&tk_get_mpl_u,
                   ER (*)(ID, SZ, void **, TMO_U): 1,
                   default: 0),
               "tk_get_mpl_u() must be tk_get_mpl() with a TMO_U");
_Static_assert(_Generic(&tk_sta_alm_u, ER (*)(ID, RELTIM_U): 1, default: 0),
               "tk_sta_alm_u() must be tk_sta_alm() with a RELTIM_U");
_Static_assert(_Generic(&tk_ref_alm_u, ER (*)(ID, T_RALM_U *): 1, default: 0),
               "tk_ref_alm_u() must take a mutable T_RALM_U");
_Static_assert(_Generic(&tk_ref_cyc_u, ER (*)(ID, T_RCYC_U *): 1, default: 0),
               "tk_ref_cyc_u() must take a mutable T_RCYC_U");
_Static_assert(_Generic(&tk_set_utc_u, ER (*)(SYSTIM_U): 1, default: 0),
               "tk_set_utc_u() must take a SYSTIM_U by value");
_Static_assert(_Generic(&tk_set_tim_u, ER (*)(SYSTIM_U): 1, default: 0),
               "tk_set_tim_u() must take a SYSTIM_U by value");
_Static_assert(_Generic(&tk_get_utc_u, ER (*)(SYSTIM_U *, UW *): 1, default: 0),
               "tk_get_utc_u() must take mutable tim_u and ofs pointers");
_Static_assert(_Generic(&tk_get_tim_u, ER (*)(SYSTIM_U *, UW *): 1, default: 0),
               "tk_get_tim_u() must take mutable tim_u and ofs pointers");
_Static_assert(_Generic(&tk_get_otm_u, ER (*)(SYSTIM_U *, UW *): 1, default: 0),
               "tk_get_otm_u() must take mutable tim_u and ofs pointers");
_Static_assert(_Generic(&tk_ret_int, void (*)(void): 1, default: 0),
               "tk_ret_int must be a public nonreturning void API");
_Static_assert(_Generic(&CheckInt, BOOL (*)(UINT): 1, default: 0),
               "CheckInt must return BOOL and take a UINT");
_Static_assert(_Generic(&EndOfInt, void (*)(UINT): 1, default: 0),
               "EndOfInt must return void and take a UINT");
_Static_assert(_Generic(&ClearInt, void (*)(UINT): 1, default: 0),
               "ClearInt must return void and take a UINT");
_Static_assert(_Generic(&SetCtrlIntLevel, void (*)(INT): 1, default: 0),
               "SetCtrlIntLevel must return void and take an INT");
_Static_assert(_Generic(&GetCtrlIntLevel, INT (*)(void): 1, default: 0),
               "GetCtrlIntLevel must return an INT and take nothing");
_Static_assert(TA_ALM_PTMR == 0 && TA_CYC_PTMR == 1,
               "the modes of a physical timer changed");
_Static_assert(_Generic(&StartPhysicalTimer,
                   ER (*)(UINT, UW, UINT): 1,
                   default: 0),
               "StartPhysicalTimer() signature changed");
_Static_assert(_Generic(&StopPhysicalTimer, ER (*)(UINT): 1, default: 0),
               "StopPhysicalTimer() signature changed");
_Static_assert(_Generic(&GetPhysicalTimerCount,
                   ER (*)(UINT, UW *): 1,
                   default: 0),
               "GetPhysicalTimerCount() signature changed");
_Static_assert(_Generic(&DefinePhysicalTimerHandler,
                   ER (*)(UINT, CONST T_DPTMR *): 1,
                   default: 0),
               "DefinePhysicalTimerHandler() signature changed");
_Static_assert(_Generic(&GetPhysicalTimerConfig,
                   ER (*)(UINT, T_RPTMR *): 1,
                   default: 0),
               "GetPhysicalTimerConfig() signature changed");
_Static_assert(_Generic(((T_DPTMR *)0)->exinf, void *: 1, default: 0) &&
                   _Generic(((T_DPTMR *)0)->ptmratr, ATR: 1, default: 0) &&
                   _Generic(((T_DPTMR *)0)->ptmrhdr, FP: 1, default: 0),
               "T_DPTMR changed");
_Static_assert(_Generic(((T_RPTMR *)0)->ptmrclk, UW: 1, default: 0) &&
                   _Generic(((T_RPTMR *)0)->maxcount, UW: 1, default: 0) &&
                   _Generic(((T_RPTMR *)0)->defhdr, BOOL: 1, default: 0),
               "T_RPTMR changed");
#if defined(TKM_BOARD_PLIC_BASE_ADDRESS)
_Static_assert(TK_SUPPORT_PTIMER == TRUE && TK_MAX_PTIMER == 1,
               "the RTC of QEMU virt is a physical timer");
#elif defined(TKM_BOARD_RP2350_TIMER_BASE_ADDRESS)
_Static_assert(TK_SUPPORT_PTIMER == TRUE && TK_MAX_PTIMER == 4,
               "the alarms of TIMER1 are physical timers");
#else
_Static_assert(TK_SUPPORT_PTIMER == FALSE && TK_MAX_PTIMER == 0,
               "a physical timer needs an interrupt controller");
#endif
#if defined(TKM_BOARD_PLIC_BASE_ADDRESS)
_Static_assert(TK_SUPPORT_CTRLINTLEVEL == TRUE,
               "controller mask level profile changed");
_Static_assert(INTLEVEL_EI == 1 &&
                   INTLEVEL_DI == TKM_BOARD_PLIC_MAX_PRIORITY + 1,
               "the mask levels follow the PLIC priorities of the board");
_Static_assert(TK_SUPPORT_INTCTRL == TRUE,
               "the interrupt controller profile must remain enabled");
_Static_assert(TK_HAS_ENAINTLEVEL == TRUE,
               "EnableInt() takes the PLIC priority of the source");
#else
#ifdef TKM_BOARD_XH3IRQ_SOURCE_COUNT
_Static_assert(TK_SUPPORT_CTRLINTLEVEL == TRUE,
               "the mask level calls exist with Xh3irq");
_Static_assert(INTLEVEL_EI == 1 &&
                   INTLEVEL_DI == TKM_BOARD_XH3IRQ_MAX_PRIORITY + 1,
               "the mask levels follow the Xh3irq priorities of the board");
_Static_assert(TK_SUPPORT_INTCTRL == TRUE,
               "the five calls of the profile exist with Xh3irq");
_Static_assert(TK_HAS_ENAINTLEVEL == TRUE,
               "EnableInt() takes the Xh3irq priority of the source");
#else
_Static_assert(TK_SUPPORT_INTCTRL == FALSE,
               "the board has no interrupt controller");
_Static_assert(TK_HAS_ENAINTLEVEL == FALSE,
               "the level profile needs the controller profile");
_Static_assert(TK_SUPPORT_CTRLINTLEVEL == FALSE,
               "the board has no interrupt controller mask level");
#if defined(INTLEVEL_EI) || defined(INTLEVEL_DI)
#error "a board without an interrupt controller defines the mask levels"
#endif
#endif
#ifdef TKMC_PLIC_BASE_ADDRESS
#error "a board without a PLIC defines a PLIC address"
#endif
#endif
#else
#include <tk/typedef.h>
#endif

_Static_assert(sizeof(W) == 4 && (W)-1 < 0, "W must be signed 32-bit");
#if defined(__riscv) && __riscv_xlen == 64
_Static_assert(TKMC_IRQCTX_SIZE == 48,
               "the public RV64 interrupt context size changed");
#else
_Static_assert(TKMC_IRQCTX_SIZE == 32,
               "the public RV32 interrupt context size changed");
#endif
_Static_assert(sizeof(UW) == 4 && (UW)-1 > 0, "UW must be unsigned 32-bit");
_Static_assert(sizeof(struct systim) == 8, "systim must be eight bytes");
_Static_assert(offsetof(struct systim, hi) == 0, "systim.hi offset changed");
_Static_assert(offsetof(struct systim, lo) == 4, "systim.lo offset changed");
_Static_assert(_Generic(((struct systim *)0)->hi, W: 1, default: 0),
               "systim.hi must have type W");
_Static_assert(_Generic(((struct systim *)0)->lo, UW: 1, default: 0),
               "systim.lo must have type UW");
_Static_assert(_Generic((SYSTIM){0}, struct systim: 1, default: 0),
               "SYSTIM must alias struct systim");

_Static_assert(sizeof(TMO_U) == 8 && (TMO_U)-1 < 0,
               "TMO_U must be signed 64-bit");
_Static_assert(sizeof(RELTIM_U) == 8 && (RELTIM_U)-1 > 0,
               "RELTIM_U must be unsigned 64-bit");
_Static_assert(sizeof(SYSTIM_U) == 8 && (SYSTIM_U)-1 < 0,
               "SYSTIM_U must be signed 64-bit");

LOCAL int local_variable = 7;
LOCAL int local_function(void) { return local_variable; }

IMPORT int public_variable;
IMPORT int public_function(void);

#if defined(__riscv)
void _start(void) { (void)public_function(); }
#else
int main(void) {
  return public_variable == 21 && public_function() == 26 &&
                 local_function() == 7
             ? 0
             : 1;
}
#endif
