/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01B2E136_D2E0_7AE7_AFD0_5C1A1A9F09E1
#define UUID_01B2E136_D2E0_7AE7_AFD0_5C1A1A9F09E1

#include <sys/interrupt.h>
#include <tk/dbgspt.h>

extern volatile FP tkmc_svc_hook_enter;
extern volatile FP tkmc_svc_hook_leave;
// Counts the calls of td_hok_svc, so that a wrapper can tell whether a pair
// was installed while it ran.
extern volatile UINT tkmc_svc_hook_gen;
// Whether enter or leave is installed: one word, so that the fast path sees
// one installation and not a pointer of each of two.
extern volatile BOOL tkmc_svc_hooked;

extern void tkmc_svc_hook_init(void);
extern BOOL tkmc_svc_hook_suppressed(void);
extern void tkmc_svc_hook_callback_begin(void);
extern void tkmc_svc_hook_callback_end(void);
extern void tkmc_svc_public_tk_ext_tsk(void) __asm__("tk_ext_tsk");

#define TKMC_SVC_WRAP(ret, name, fncd, formal, ...)                            \
  ret name formal {                                                            \
    if (!tkmc_svc_hooked) {                                                    \
      __attribute__((musttail)) return tkmc_impl_##name(__VA_ARGS__);          \
    }                                                                          \
    if (tkmc_svc_hook_suppressed()) {                                          \
      __attribute__((musttail)) return tkmc_impl_##name(__VA_ARGS__);          \
    }                                                                          \
    /* The cookie goes only to the leave of the installation whose enter */    \
    /* made it. enter and gen are read together under DI, and leave and */     \
    /* gen again, so td_hok_svc cannot fall between a pointer and its */       \
    /* generation; any td_hok_svc in between, even of the same pair, */        \
    /* gives leave NULL. */                                                    \
    UINT tkmc_intsts = 0;                                                      \
    DI(tkmc_intsts);                                                           \
    const UINT tkmc_gen = tkmc_svc_hook_gen;                                   \
    const FP tkmc_enter = tkmc_svc_hook_enter;                                 \
    EI(tkmc_intsts);                                                           \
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
    DI(tkmc_intsts);                                                           \
    const FP tkmc_leave = tkmc_svc_hook_leave;                                 \
    void *const tkmc_cookie =                                                  \
        tkmc_gen == tkmc_svc_hook_gen ? tkmc_exinf : NULL;                     \
    EI(tkmc_intsts);                                                           \
    if (tkmc_leave != NULL) {                                                  \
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
