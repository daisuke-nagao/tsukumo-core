/*
 * SPDX-FileCopyrightText: 2025 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef UUID_01953352_90E9_7F9F_ABE3_31D32A8E0817
#define UUID_01953352_90E9_7F9F_ABE3_31D32A8E0817

#include <tk/typedef.h>

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

// A port is an address below 4 GiB. The cast to UINT keeps a port of 0x80000000
// or more from being sign-extended where a pointer has 64 bits.
#define TKM_PORT_ADDRESS(port) ((__UINTPTR_TYPE__)(UINT)(port))

static inline void out_b(INT port, UB data) {
  *(_UB *)TKM_PORT_ADDRESS(port) = data;
}
static inline void out_h(INT port, UH data) {
  *(_UH *)TKM_PORT_ADDRESS(port) = data;
}
static inline void out_w(INT port, UW data) {
  *(_UW *)TKM_PORT_ADDRESS(port) = data;
}
static inline void out_d(INT port, UD data) {
  // Write lower 32 bits first
  out_w(port, (UW)(data & 0xFFFFFFFFUL));
  // Then write upper 32 bits to next 4 bytes (offset +4)
  out_w(port + 4, (UW)(data >> 32));
}

static inline UB in_b(INT port) { return *(_UB *)TKM_PORT_ADDRESS(port); }
static inline UH in_h(INT port) { return *(_UH *)TKM_PORT_ADDRESS(port); }
static inline UW in_w(INT port) { return *(_UW *)TKM_PORT_ADDRESS(port); }
static inline UD in_d(INT port) {
  UD low = (UD)in_w(port);
  UD high = (UD)in_w(port + 4);
  return low | (high << 32);
}

// Busy waits that leave the caller running. They end no sooner than the time
// asked for, with the resolution of the machine timer, and are longer when an
// interrupt runs meanwhile.
extern void WaitUsec(UW usec);
extern void WaitNsec(UW nsec);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01953352_90E9_7F9F_ABE3_31D32A8E0817 */
