/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The network interface of lwIP on QEMU's virtio-net-device (virtio-mmio).

#ifndef UUID_01A2728D_DBD4_74B2_B6DE_730C27A6FB65
#define UUID_01A2728D_DBD4_74B2_B6DE_730C27A6FB65

#include "lwip/err.h"
#include "lwip/netif.h"

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

// The init function for netif_add(), to run in the tcpip thread. It finds the
// device, starts it, installs its interrupt handler and starts the task that
// passes the received frames to lwIP. It returns ERR_IF if there is no device
// that the driver can use: one of the eight virtio-mmio slots of the virt
// machine that holds a network device of the modern interface (QEMU needs
// -global virtio-mmio.force-legacy=false for it).
err_t virtio_netif_init(struct netif *netif);

#ifdef __cplusplus
} /* extern "C" */
#endif /* __cplusplus */

#endif /* UUID_01A2728D_DBD4_74B2_B6DE_730C27A6FB65 */
