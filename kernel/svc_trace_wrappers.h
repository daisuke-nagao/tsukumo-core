/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01B2E136_D2E0_7AE7_AFD0_5C1A1A9F09E2
#define UUID_01B2E136_D2E0_7AE7_AFD0_5C1A1A9F09E2

#include "svc_trace.h"

#ifdef TKMC_SVC_WRAP_TASK
#undef tk_can_wup
#undef tk_chg_pri
#undef tk_cre_tsk
#undef tk_del_tsk
#undef tk_dis_wai
#undef tk_ena_wai
#undef tk_exd_tsk
#undef tk_ext_tsk
#undef tk_frsm_tsk
#undef tk_ref_tsk
#undef tk_rel_wai
#undef tk_rsm_tsk
#undef tk_sta_tsk
#undef tk_sus_tsk
#undef tk_ter_tsk
#undef tk_wup_tsk
TKMC_SVC_WRAP_VOID0(tk_ext_tsk, TFN_EXT_TSK)
TKMC_SVC_WRAP_VOID0(tk_exd_tsk, TFN_EXD_TSK)
TKMC_SVC_WRAP(ID, tk_cre_tsk, TFN_CRE_TSK, (CONST T_CTSK * pk_ctsk), pk_ctsk)
TKMC_SVC_WRAP(ER, tk_sta_tsk, TFN_STA_TSK, (ID tskid, INT stacd), tskid, stacd)
TKMC_SVC_WRAP(ER, tk_del_tsk, TFN_DEL_TSK, (ID tskid), tskid)
TKMC_SVC_WRAP(ER, tk_ter_tsk, TFN_TER_TSK, (ID tskid), tskid)
TKMC_SVC_WRAP(ER, tk_rel_wai, TFN_REL_WAI, (ID tskid), tskid)
TKMC_SVC_WRAP(ER, tk_wup_tsk, TFN_WUP_TSK, (ID tskid), tskid)
TKMC_SVC_WRAP(INT, tk_can_wup, TFN_CAN_WUP, (ID tskid), tskid)
TKMC_SVC_WRAP(ER, tk_sus_tsk, TFN_SUS_TSK, (ID tskid), tskid)
TKMC_SVC_WRAP(ER, tk_rsm_tsk, TFN_RSM_TSK, (ID tskid), tskid)
TKMC_SVC_WRAP(ER, tk_frsm_tsk, TFN_FRSM_TSK, (ID tskid), tskid)
TKMC_SVC_WRAP(ER, tk_ref_tsk, TFN_REF_TSK, (ID tskid, T_RTSK *pk_rtsk), tskid,
              pk_rtsk)
TKMC_SVC_WRAP(ER, tk_chg_pri, TFN_CHG_PRI, (ID tskid, PRI tskpri), tskid,
              tskpri)
TKMC_SVC_WRAP(INT, tk_dis_wai, TFN_DIS_WAI, (ID tskid, UW waitmask), tskid,
              waitmask)
TKMC_SVC_WRAP(ER, tk_ena_wai, TFN_ENA_WAI, (ID tskid), tskid)
#endif

#ifdef TKMC_SVC_WRAP_TASK_EVENT
#undef tk_sig_tev
#undef tk_wai_tev
#undef tk_wai_tev_u
TKMC_SVC_WRAP(ER, tk_sig_tev, TFN_SIG_TEV, (ID tskid, INT tskevt), tskid,
              tskevt)
TKMC_SVC_WRAP(INT, tk_wai_tev, TFN_WAI_TEV, (UINT waiptn, TMO tmout), waiptn,
              tmout)
TKMC_SVC_WRAP(INT, tk_wai_tev_u, TFN_WAI_TEV_U, (UINT waiptn, TMO_U tmout_u),
              waiptn, tmout_u)
#endif

#ifdef TKMC_SVC_WRAP_TASK_EXCEPTION
#undef tk_def_tex
#undef tk_dis_tex
#undef tk_end_tex
#undef tk_ena_tex
#undef tk_ras_tex
#undef tk_ref_tex
TKMC_SVC_WRAP(ER, tk_def_tex, TFN_DEF_TEX, (ID tskid, CONST T_DTEX *pk_dtex),
              tskid, pk_dtex)
TKMC_SVC_WRAP(ER, tk_ena_tex, TFN_ENA_TEX, (ID tskid, UINT texptn), tskid,
              texptn)
TKMC_SVC_WRAP(ER, tk_dis_tex, TFN_DIS_TEX, (ID tskid, UINT texptn), tskid,
              texptn)
TKMC_SVC_WRAP(ER, tk_ref_tex, TFN_REF_TEX, (ID tskid, T_RTEX *pk_rtex), tskid,
              pk_rtex)
TKMC_SVC_WRAP(ER, tk_ras_tex, TFN_RAS_TEX, (ID tskid, INT texcd), tskid, texcd)
TKMC_SVC_WRAP(INT, tk_end_tex, TFN_END_TEX, (BOOL enatex), enatex)
#endif

#ifdef TKMC_SVC_WRAP_SYSTEM
#undef tk_dis_dsp
#undef tk_ena_dsp
#undef tk_get_tid
#undef tk_ref_sys
#undef tk_ref_ver
#undef tk_rot_rdq
TKMC_SVC_WRAP(ID, tk_get_tid, TFN_GET_TID, (void))
TKMC_SVC_WRAP(ER, tk_ref_ver, TFN_REF_VER, (T_RVER * pk_rver), pk_rver)
TKMC_SVC_WRAP(ER, tk_ref_sys, TFN_REF_SYS, (T_RSYS * pk_rsys), pk_rsys)
TKMC_SVC_WRAP(ER, tk_rot_rdq, TFN_ROT_RDQ, (PRI tskpri), tskpri)
TKMC_SVC_WRAP(ER, tk_dis_dsp, TFN_DIS_DSP, (void))
TKMC_SVC_WRAP(ER, tk_ena_dsp, TFN_ENA_DSP, (void))
#endif

#ifdef TKMC_SVC_WRAP_TIMER
#undef tk_dly_tsk
#undef tk_dly_tsk_u
#undef tk_get_otm
#undef tk_get_otm_u
#undef tk_get_tim
#undef tk_get_tim_u
#undef tk_get_utc
#undef tk_get_utc_u
#undef tk_set_tim
#undef tk_set_tim_u
#undef tk_set_utc
#undef tk_set_utc_u
#undef tk_slp_tsk
#undef tk_slp_tsk_u
TKMC_SVC_WRAP(ER, tk_dly_tsk, TFN_DLY_TSK, (RELTIM dlytm), dlytm)
TKMC_SVC_WRAP(ER, tk_slp_tsk, TFN_SLP_TSK, (TMO tmout), tmout)
TKMC_SVC_WRAP(ER, tk_dly_tsk_u, TFN_DLY_TSK_U, (RELTIM_U dlytm_u), dlytm_u)
TKMC_SVC_WRAP(ER, tk_slp_tsk_u, TFN_SLP_TSK_U, (TMO_U tmout_u), tmout_u)
TKMC_SVC_WRAP(ER, tk_get_utc, TFN_GET_UTC, (SYSTIM * pk_tim), pk_tim)
TKMC_SVC_WRAP(ER, tk_get_tim, TFN_GET_TIM, (SYSTIM * pk_tim), pk_tim)
TKMC_SVC_WRAP(ER, tk_get_otm, TFN_GET_OTM, (SYSTIM * pk_tim), pk_tim)
TKMC_SVC_WRAP(ER, tk_set_utc, TFN_SET_UTC, (CONST SYSTIM * pk_tim), pk_tim)
TKMC_SVC_WRAP(ER, tk_set_tim, TFN_SET_TIM, (CONST SYSTIM * pk_tim), pk_tim)
TKMC_SVC_WRAP(ER, tk_get_utc_u, TFN_GET_UTC_U, (SYSTIM_U * tim_u, UW *ofs),
              tim_u, ofs)
TKMC_SVC_WRAP(ER, tk_get_tim_u, TFN_GET_TIM_U, (SYSTIM_U * tim_u, UW *ofs),
              tim_u, ofs)
TKMC_SVC_WRAP(ER, tk_get_otm_u, TFN_GET_OTM_U, (SYSTIM_U * tim_u, UW *ofs),
              tim_u, ofs)
TKMC_SVC_WRAP(ER, tk_set_utc_u, TFN_SET_UTC_U, (SYSTIM_U tim_u), tim_u)
TKMC_SVC_WRAP(ER, tk_set_tim_u, TFN_SET_TIM_U, (SYSTIM_U tim_u), tim_u)
#endif

#ifdef TKMC_SVC_WRAP_SEMAPHORE
#undef tk_cre_sem
#undef tk_del_sem
#undef tk_ref_sem
#undef tk_sig_sem
#undef tk_wai_sem
#undef tk_wai_sem_u
TKMC_SVC_WRAP(ID, tk_cre_sem, TFN_CRE_SEM, (CONST T_CSEM * pk_csem), pk_csem)
TKMC_SVC_WRAP(ER, tk_wai_sem, TFN_WAI_SEM, (ID semid, INT cnt, TMO tmout),
              semid, cnt, tmout)
TKMC_SVC_WRAP(ER, tk_wai_sem_u, TFN_WAI_SEM_U,
              (ID semid, INT cnt, TMO_U tmout_u), semid, cnt, tmout_u)
TKMC_SVC_WRAP(ER, tk_sig_sem, TFN_SIG_SEM, (ID semid, INT cnt), semid, cnt)
TKMC_SVC_WRAP(ER, tk_del_sem, TFN_DEL_SEM, (ID semid), semid)
TKMC_SVC_WRAP(ER, tk_ref_sem, TFN_REF_SEM, (ID semid, T_RSEM *pk_rsem), semid,
              pk_rsem)
#endif

#ifdef TKMC_SVC_WRAP_EVENT_FLAG
#undef tk_clr_flg
#undef tk_cre_flg
#undef tk_del_flg
#undef tk_ref_flg
#undef tk_set_flg
#undef tk_wai_flg
#undef tk_wai_flg_u
TKMC_SVC_WRAP(ID, tk_cre_flg, TFN_CRE_FLG, (CONST T_CFLG * pk_cflg), pk_cflg)
TKMC_SVC_WRAP(ER, tk_del_flg, TFN_DEL_FLG, (ID flgid), flgid)
TKMC_SVC_WRAP(ER, tk_wai_flg, TFN_WAI_FLG,
              (ID flgid, UINT waiptn, UINT wfmode, UINT *p_flgptn, TMO tmout),
              flgid, waiptn, wfmode, p_flgptn, tmout)
TKMC_SVC_WRAP(ER, tk_set_flg, TFN_SET_FLG, (ID flgid, UINT setptn), flgid,
              setptn)
TKMC_SVC_WRAP(ER, tk_clr_flg, TFN_CLR_FLG, (ID flgid, UINT clrptn), flgid,
              clrptn)
TKMC_SVC_WRAP(ER, tk_ref_flg, TFN_REF_FLG, (ID flgid, T_RFLG *pk_rflg), flgid,
              pk_rflg)
TKMC_SVC_WRAP(ER, tk_wai_flg_u, TFN_WAI_FLG_U,
              (ID flgid, UINT waiptn, UINT wfmode, UINT *p_flgptn,
               TMO_U tmout_u),
              flgid, waiptn, wfmode, p_flgptn, tmout_u)
#endif

#ifdef TKMC_SVC_WRAP_MAILBOX
#undef tk_cre_mbx
#undef tk_del_mbx
#undef tk_rcv_mbx
#undef tk_rcv_mbx_u
#undef tk_ref_mbx
#undef tk_snd_mbx
TKMC_SVC_WRAP(ID, tk_cre_mbx, TFN_CRE_MBX, (CONST T_CMBX * pk_cmbx), pk_cmbx)
TKMC_SVC_WRAP(ER, tk_del_mbx, TFN_DEL_MBX, (ID mbxid), mbxid)
TKMC_SVC_WRAP(ER, tk_snd_mbx, TFN_SND_MBX, (ID mbxid, T_MSG *pk_msg), mbxid,
              pk_msg)
TKMC_SVC_WRAP(ER, tk_rcv_mbx, TFN_RCV_MBX,
              (ID mbxid, T_MSG **ppk_msg, TMO tmout), mbxid, ppk_msg, tmout)
TKMC_SVC_WRAP(ER, tk_rcv_mbx_u, TFN_RCV_MBX_U,
              (ID mbxid, T_MSG **ppk_msg, TMO_U tmout_u), mbxid, ppk_msg,
              tmout_u)
TKMC_SVC_WRAP(ER, tk_ref_mbx, TFN_REF_MBX, (ID mbxid, T_RMBX *pk_rmbx), mbxid,
              pk_rmbx)
#endif

#ifdef TKMC_SVC_WRAP_MUTEX
#undef tk_cre_mtx
#undef tk_del_mtx
#undef tk_loc_mtx
#undef tk_loc_mtx_u
#undef tk_ref_mtx
#undef tk_unl_mtx
TKMC_SVC_WRAP(ID, tk_cre_mtx, TFN_CRE_MTX, (CONST T_CMTX * pk_cmtx), pk_cmtx)
TKMC_SVC_WRAP(ER, tk_del_mtx, TFN_DEL_MTX, (ID mtxid), mtxid)
TKMC_SVC_WRAP(ER, tk_loc_mtx, TFN_LOC_MTX, (ID mtxid, TMO tmout), mtxid, tmout)
TKMC_SVC_WRAP(ER, tk_loc_mtx_u, TFN_LOC_MTX_U, (ID mtxid, TMO_U tmout_u), mtxid,
              tmout_u)
TKMC_SVC_WRAP(ER, tk_unl_mtx, TFN_UNL_MTX, (ID mtxid), mtxid)
TKMC_SVC_WRAP(ER, tk_ref_mtx, TFN_REF_MTX, (ID mtxid, T_RMTX *pk_rmtx), mtxid,
              pk_rmtx)
#endif

#ifdef TKMC_SVC_WRAP_MESSAGE_BUFFER
#undef tk_cre_mbf
#undef tk_del_mbf
#undef tk_rcv_mbf
#undef tk_rcv_mbf_u
#undef tk_ref_mbf
#undef tk_snd_mbf
#undef tk_snd_mbf_u
TKMC_SVC_WRAP(ID, tk_cre_mbf, TFN_CRE_MBF, (CONST T_CMBF * pk_cmbf), pk_cmbf)
TKMC_SVC_WRAP(ER, tk_del_mbf, TFN_DEL_MBF, (ID mbfid), mbfid)
TKMC_SVC_WRAP(ER, tk_snd_mbf, TFN_SND_MBF,
              (ID mbfid, CONST void *msg, INT msgsz, TMO tmout), mbfid, msg,
              msgsz, tmout)
TKMC_SVC_WRAP(ER, tk_snd_mbf_u, TFN_SND_MBF_U,
              (ID mbfid, CONST void *msg, INT msgsz, TMO_U tmout_u), mbfid, msg,
              msgsz, tmout_u)
TKMC_SVC_WRAP(INT, tk_rcv_mbf, TFN_RCV_MBF, (ID mbfid, void *msg, TMO tmout),
              mbfid, msg, tmout)
TKMC_SVC_WRAP(INT, tk_rcv_mbf_u, TFN_RCV_MBF_U,
              (ID mbfid, void *msg, TMO_U tmout_u), mbfid, msg, tmout_u)
TKMC_SVC_WRAP(ER, tk_ref_mbf, TFN_REF_MBF, (ID mbfid, T_RMBF *pk_rmbf), mbfid,
              pk_rmbf)
#endif

#ifdef TKMC_SVC_WRAP_FIXED_MEMORY_POOL
#undef tk_cre_mpf
#undef tk_del_mpf
#undef tk_get_mpf
#undef tk_get_mpf_u
#undef tk_ref_mpf
#undef tk_rel_mpf
TKMC_SVC_WRAP(ID, tk_cre_mpf, TFN_CRE_MPF, (CONST T_CMPF * pk_cmpf), pk_cmpf)
TKMC_SVC_WRAP(ER, tk_ref_mpf, TFN_REF_MPF, (ID mpfid, T_RMPF *pk_rmpf), mpfid,
              pk_rmpf)
TKMC_SVC_WRAP(ER, tk_del_mpf, TFN_DEL_MPF, (ID mpfid), mpfid)
TKMC_SVC_WRAP(ER, tk_get_mpf, TFN_GET_MPF, (ID mpfid, void **p_blf, TMO tmout),
              mpfid, p_blf, tmout)
TKMC_SVC_WRAP(ER, tk_rel_mpf, TFN_REL_MPF, (ID mpfid, void *blf), mpfid, blf)
TKMC_SVC_WRAP(ER, tk_get_mpf_u, TFN_GET_MPF_U,
              (ID mpfid, void **p_blf, TMO_U tmout_u), mpfid, p_blf, tmout_u)
#endif

#ifdef TKMC_SVC_WRAP_VARIABLE_MEMORY_POOL
#undef tk_cre_mpl
#undef tk_del_mpl
#undef tk_get_mpl
#undef tk_get_mpl_u
#undef tk_ref_mpl
#undef tk_rel_mpl
TKMC_SVC_WRAP(ID, tk_cre_mpl, TFN_CRE_MPL, (CONST T_CMPL * pk_cmpl), pk_cmpl)
TKMC_SVC_WRAP(ER, tk_ref_mpl, TFN_REF_MPL, (ID mplid, T_RMPL *pk_rmpl), mplid,
              pk_rmpl)
TKMC_SVC_WRAP(ER, tk_del_mpl, TFN_DEL_MPL, (ID mplid), mplid)
TKMC_SVC_WRAP(ER, tk_get_mpl, TFN_GET_MPL,
              (ID mplid, SZ blksz, void **p_blk, TMO tmout), mplid, blksz,
              p_blk, tmout)
TKMC_SVC_WRAP(ER, tk_rel_mpl, TFN_REL_MPL, (ID mplid, void *blk), mplid, blk)
TKMC_SVC_WRAP(ER, tk_get_mpl_u, TFN_GET_MPL_U,
              (ID mplid, SZ blksz, void **p_blk, TMO_U tmout_u), mplid, blksz,
              p_blk, tmout_u)
#endif

#ifdef TKMC_SVC_WRAP_CYCLIC
#undef tk_cre_cyc
#undef tk_cre_cyc_u
#undef tk_del_cyc
#undef tk_ref_cyc
#undef tk_ref_cyc_u
#undef tk_sta_cyc
#undef tk_stp_cyc
TKMC_SVC_WRAP(ID, tk_cre_cyc, TFN_CRE_CYC, (CONST T_CCYC * pk_ccyc), pk_ccyc)
TKMC_SVC_WRAP(ID, tk_cre_cyc_u, TFN_CRE_CYC_U, (CONST T_CCYC_U * pk_ccyc_u),
              pk_ccyc_u)
TKMC_SVC_WRAP(ER, tk_del_cyc, TFN_DEL_CYC, (ID cycid), cycid)
TKMC_SVC_WRAP(ER, tk_sta_cyc, TFN_STA_CYC, (ID cycid), cycid)
TKMC_SVC_WRAP(ER, tk_stp_cyc, TFN_STP_CYC, (ID cycid), cycid)
TKMC_SVC_WRAP(ER, tk_ref_cyc, TFN_REF_CYC, (ID cycid, T_RCYC *pk_rcyc), cycid,
              pk_rcyc)
TKMC_SVC_WRAP(ER, tk_ref_cyc_u, TFN_REF_CYC_U, (ID cycid, T_RCYC_U *pk_rcyc_u),
              cycid, pk_rcyc_u)
#endif

#ifdef TKMC_SVC_WRAP_ALARM
#undef tk_cre_alm
#undef tk_del_alm
#undef tk_ref_alm
#undef tk_ref_alm_u
#undef tk_sta_alm
#undef tk_sta_alm_u
#undef tk_stp_alm
TKMC_SVC_WRAP(ID, tk_cre_alm, TFN_CRE_ALM, (CONST T_CALM * pk_calm), pk_calm)
TKMC_SVC_WRAP(ER, tk_del_alm, TFN_DEL_ALM, (ID almid), almid)
TKMC_SVC_WRAP(ER, tk_sta_alm, TFN_STA_ALM, (ID almid, RELTIM almtim), almid,
              almtim)
TKMC_SVC_WRAP(ER, tk_sta_alm_u, TFN_STA_ALM_U, (ID almid, RELTIM_U almtim_u),
              almid, almtim_u)
TKMC_SVC_WRAP(ER, tk_stp_alm, TFN_STP_ALM, (ID almid), almid)
TKMC_SVC_WRAP(ER, tk_ref_alm, TFN_REF_ALM, (ID almid, T_RALM *pk_ralm), almid,
              pk_ralm)
TKMC_SVC_WRAP(ER, tk_ref_alm_u, TFN_REF_ALM_U, (ID almid, T_RALM_U *pk_ralm_u),
              almid, pk_ralm_u)
#endif

#ifdef TKMC_SVC_WRAP_SUBSYSTEM
#undef tk_def_ssy
#undef tk_evt_ssy
#undef tk_ref_ssy
TKMC_SVC_WRAP(ER, tk_def_ssy, TFN_DEF_SSY, (ID ssid, CONST T_DSSY *pk_dssy),
              ssid, pk_dssy)
TKMC_SVC_WRAP(ER, tk_evt_ssy, TFN_EVT_SSY, (ID ssid, INT evttyp, INT info),
              ssid, evttyp, info)
TKMC_SVC_WRAP(ER, tk_ref_ssy, TFN_REF_SSY, (ID ssid, T_RSSY *pk_rssy), ssid,
              pk_rssy)
#endif

#ifdef TKMC_SVC_WRAP_DEVICE
#undef tk_def_dev
#undef tk_get_dev
#undef tk_lst_dev
#undef tk_oref_dev
#undef tk_ref_dev
#undef tk_ref_idv
TKMC_SVC_WRAP(ID, tk_def_dev, TFN_DEF_DEV,
              (CONST UB * devnm, CONST T_DDEV *ddev, T_IDEV *idev), devnm, ddev,
              idev)
TKMC_SVC_WRAP(ER, tk_ref_idv, TFN_REF_IDV, (T_IDEV * idev), idev)
TKMC_SVC_WRAP(ID, tk_get_dev, TFN_GET_DEV, (ID devid, UB *devnm), devid, devnm)
TKMC_SVC_WRAP(ID, tk_ref_dev, TFN_REF_DEV, (CONST UB * devnm, T_RDEV *rdev),
              devnm, rdev)
TKMC_SVC_WRAP(ID, tk_oref_dev, TFN_OREF_DEV, (ID dd, T_RDEV *rdev), dd, rdev)
TKMC_SVC_WRAP(INT, tk_lst_dev, TFN_LST_DEV,
              (T_LDEV * ldev, INT start, INT ndev), ldev, start, ndev)
#endif

#ifdef TKMC_SVC_WRAP_DEVICEIO
#undef tk_cls_dev
#undef tk_evt_dev
#undef tk_opn_dev
#undef tk_rea_dev
#undef tk_rea_dev_du
#undef tk_srea_dev
#undef tk_srea_dev_d
#undef tk_sus_dev
#undef tk_wai_dev
#undef tk_wai_dev_u
#undef tk_wri_dev
#undef tk_wri_dev_du
#undef tk_swri_dev
#undef tk_swri_dev_d
TKMC_SVC_WRAP(ID, tk_opn_dev, TFN_OPN_DEV, (CONST UB * devnm, UINT omode),
              devnm, omode)
TKMC_SVC_WRAP(ER, tk_cls_dev, TFN_CLS_DEV, (ID dd, UINT option), dd, option)
TKMC_SVC_WRAP(ID, tk_rea_dev, TFN_REA_DEV,
              (ID dd, W start, void *buf, SZ size, TMO tmout), dd, start, buf,
              size, tmout)
TKMC_SVC_WRAP(ER, tk_srea_dev, TFN_SREA_DEV,
              (ID dd, W start, void *buf, SZ size, SZ *asize), dd, start, buf,
              size, asize)
TKMC_SVC_WRAP(ID, tk_wri_dev, TFN_WRI_DEV,
              (ID dd, W start, CONST void *buf, SZ size, TMO tmout), dd, start,
              buf, size, tmout)
TKMC_SVC_WRAP(ER, tk_swri_dev, TFN_SWRI_DEV,
              (ID dd, W start, CONST void *buf, SZ size, SZ *asize), dd, start,
              buf, size, asize)
TKMC_SVC_WRAP(ID, tk_wai_dev, TFN_WAI_DEV,
              (ID dd, ID reqid, SZ *asize, ER *ioer, TMO tmout), dd, reqid,
              asize, ioer, tmout)
TKMC_SVC_WRAP(ID, tk_rea_dev_du, TFN_REA_DEV_DU,
              (ID dd, D start_d, void *buf, SZ size, TMO_U tmout_u), dd,
              start_d, buf, size, tmout_u)
TKMC_SVC_WRAP(ER, tk_srea_dev_d, TFN_SREA_DEV_D,
              (ID dd, D start_d, void *buf, SZ size, SZ *asize), dd, start_d,
              buf, size, asize)
TKMC_SVC_WRAP(ID, tk_wri_dev_du, TFN_WRI_DEV_DU,
              (ID dd, D start_d, CONST void *buf, SZ size, TMO_U tmout_u), dd,
              start_d, buf, size, tmout_u)
TKMC_SVC_WRAP(ER, tk_swri_dev_d, TFN_SWRI_DEV_D,
              (ID dd, D start_d, CONST void *buf, SZ size, SZ *asize), dd,
              start_d, buf, size, asize)
TKMC_SVC_WRAP(ID, tk_wai_dev_u, TFN_WAI_DEV_U,
              (ID dd, ID reqid, SZ *asize, ER *ioer, TMO_U tmout_u), dd, reqid,
              asize, ioer, tmout_u)
TKMC_SVC_WRAP(INT, tk_sus_dev, TFN_SUS_DEV, (UINT mode), mode)
TKMC_SVC_WRAP(INT, tk_evt_dev, TFN_EVT_DEV,
              (ID devid, INT evttyp, void *evtinf), devid, evttyp, evtinf)
#endif

#ifdef TKMC_SVC_WRAP_INTCTL
#undef tk_def_int
TKMC_SVC_WRAP(ER, tk_def_int, TFN_DEF_INT, (UINT intno, CONST T_DINT *pk_dint),
              intno, pk_dint)
#endif

#ifdef TKMC_SVC_WRAP_REGOPS
#undef tk_get_reg
#undef tk_set_reg
TKMC_SVC_WRAP(ER, tk_get_reg, TFN_GET_REG,
              (ID tskid, T_REGS *pk_regs, T_EIT *pk_eit, T_CREGS *pk_cregs),
              tskid, pk_regs, pk_eit, pk_cregs)
TKMC_SVC_WRAP(ER, tk_set_reg, TFN_SET_REG,
              (ID tskid, CONST T_REGS *pk_regs, CONST T_EIT *pk_eit,
               CONST T_CREGS *pk_cregs),
              tskid, pk_regs, pk_eit, pk_cregs)
#endif

#ifdef TKMC_SVC_WRAP_FPU_REGOPS
#undef tk_get_cpr
#undef tk_set_cpr
TKMC_SVC_WRAP(ER, tk_get_cpr, TFN_GET_CPR,
              (ID tskid, INT copno, T_COPREGS *pk_copregs), tskid, copno,
              pk_copregs)
TKMC_SVC_WRAP(ER, tk_set_cpr, TFN_SET_CPR,
              (ID tskid, INT copno, CONST T_COPREGS *pk_copregs), tskid, copno,
              pk_copregs)
#endif

#ifdef TKMC_SVC_WRAP_POWER
#undef tk_set_pow
TKMC_SVC_WRAP(ER, tk_set_pow, TFN_SET_POW, (UINT powmode), powmode)
#endif

#ifdef TKMC_SVC_WRAP_SYSCONF
#undef tk_get_cfn
#undef tk_get_cfs
TKMC_SVC_WRAP(INT, tk_get_cfn, TFN_GET_CFN, (CONST UB * name, W *val, INT max),
              name, val, max)
TKMC_SVC_WRAP(INT, tk_get_cfs, TFN_GET_CFS, (CONST UB * name, UB *buf, INT max),
              name, buf, max)
#endif

#endif /* UUID_01B2E136_D2E0_7AE7_AFD0_5C1A1A9F09E2 */
