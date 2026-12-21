/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01B2E136_D2E0_7AE7_AFD0_5C1A1A9F09E1
#define UUID_01B2E136_D2E0_7AE7_AFD0_5C1A1A9F09E1

#include <tk/dbgspt.h>

extern volatile FP tkmc_svc_hook_enter;
extern volatile FP tkmc_svc_hook_leave;

extern void tkmc_svc_hook_init(void);
extern BOOL tkmc_svc_hook_suppressed(void);
extern void tkmc_svc_hook_callback_begin(void);
extern void tkmc_svc_hook_callback_end(void);
extern void tkmc_svc_public_tk_ext_tsk(void) __asm__("tk_ext_tsk");

#define TKMC_SVC_WRAP(ret, name, fncd, formal, ...)                            \
  ret name formal {                                                            \
    const FP tkmc_enter = tkmc_svc_hook_enter;                                 \
    if (tkmc_enter == NULL && tkmc_svc_hook_leave == NULL) {                   \
      __attribute__((musttail)) return tkmc_impl_##name(__VA_ARGS__);          \
    }                                                                          \
    if (tkmc_svc_hook_suppressed()) {                                          \
      __attribute__((musttail)) return tkmc_impl_##name(__VA_ARGS__);          \
    }                                                                          \
    TD_CALINF tkmc_calinf;                                                     \
    void *tkmc_exinf = NULL;                                                   \
    if (tkmc_enter != NULL) {                                                  \
      tkmc_calinf.sp = __builtin_frame_address(0);                             \
      tkmc_calinf.pc = __builtin_return_address(0);                            \
      tkmc_svc_hook_callback_begin();                                          \
      tkmc_exinf = ((void *(*)(FN, TD_CALINF *, ...))tkmc_enter)(              \
          fncd, &tkmc_calinf __VA_OPT__(, ) __VA_ARGS__);                      \
      tkmc_svc_hook_callback_end();                                            \
    }                                                                          \
    ret tkmc_result = tkmc_impl_##name(__VA_ARGS__);                           \
    const FP tkmc_leave = tkmc_svc_hook_leave;                                 \
    if (tkmc_leave != NULL) {                                                  \
      /* The cookie belongs to the enter that made it. A leave of another */   \
      /* pair never saw that enter and gets NULL. A pair installed again */    \
      /* with the same enter keeps it. leave is read first, so a pair */       \
      /* that an interrupt installs in between is never given the cookie. */   \
      void *const tkmc_cookie =                                                \
          tkmc_enter == tkmc_svc_hook_enter ? tkmc_exinf : NULL;               \
      tkmc_svc_hook_callback_begin();                                          \
      ((void (*)(FN, INT, void *))tkmc_leave)(fncd, (INT)tkmc_result,          \
                                              tkmc_cookie);                    \
      tkmc_svc_hook_callback_end();                                            \
    }                                                                          \
    return tkmc_result;                                                        \
  }

#define TKMC_SVC_WRAP_VOID0(name, fncd)                                        \
  void name(void) {                                                            \
    const FP tkmc_enter = tkmc_svc_hook_enter;                                 \
    if (tkmc_enter == NULL || tkmc_svc_hook_suppressed()) {                    \
      __attribute__((musttail)) return tkmc_impl_##name();                     \
    }                                                                          \
    {                                                                          \
      TD_CALINF tkmc_calinf = {                                                \
          .sp = __builtin_frame_address(0),                                    \
          .pc = __builtin_return_address(0),                                   \
      };                                                                       \
      tkmc_svc_hook_callback_begin();                                          \
      ((void *(*)(FN, TD_CALINF *, ...))tkmc_enter)(fncd, &tkmc_calinf);       \
      tkmc_svc_hook_callback_end();                                            \
    }                                                                          \
    tkmc_impl_##name();                                                        \
  }

#endif /* UUID_01B2E136_D2E0_7AE7_AFD0_5C1A1A9F09E1 */
