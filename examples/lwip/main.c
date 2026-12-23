/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The lwIP example: the network interface is the virtio-net device of QEMU's
// user-mode networking, the address is the static 10.0.2.15 behind the gateway
// 10.0.2.2. What the example does is reported on the serial port, where
// test/echo.py reads it.

#include <tk/tkernel.h>

#include "lwip/inet_chksum.h"
#include "lwip/ip4_addr.h"
#include "lwip/netif.h"
#include "lwip/prot/icmp.h"
#include "lwip/prot/ip.h"
#include "lwip/sockets.h"
#include "lwip/sys.h"
#include "lwip/tcpip.h"
#include "virtio_net.h"

static struct netif s_netif;
static BOOL s_netif_added;

// Runs in the tcpip thread before it handles any message: the place to add the
// network interface.
static void tcpip_ready(void *arg) {
  ip4_addr_t address;
  ip4_addr_t netmask;
  ip4_addr_t gateway;
  IP4_ADDR(&address, 10, 0, 2, 15);
  IP4_ADDR(&netmask, 255, 255, 255, 0);
  IP4_ADDR(&gateway, 10, 0, 2, 2);
  if (netif_add(&s_netif, &address, &netmask, &gateway, NULL, virtio_netif_init,
                tcpip_input) != NULL) {
    netif_set_default(&s_netif);
    netif_set_up(&s_netif);
    s_netif_added = TRUE;
  }
  sys_sem_signal((sys_sem_t *)arg);
}

enum { PING_ATTEMPTS = 5, PING_TIMEOUT_MS = 1000, PING_PAYLOAD_BYTES = 8 };

// Sends an ICMP echo request to the gateway and waits for its reply. The first
// attempt may be lost to ARP, which resolves the address of the gateway first.
static BOOL ping_gateway(void) {
  int sock = lwip_socket(AF_INET, SOCK_RAW, IP_PROTO_ICMP);
  if (sock < 0) {
    return FALSE;
  }
  int timeout_ms = PING_TIMEOUT_MS;
  lwip_setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout_ms,
                  sizeof(timeout_ms));

  struct sockaddr_in gateway = {.sin_len = sizeof(gateway),
                                .sin_family = AF_INET};
  gateway.sin_addr.s_addr = PP_HTONL(LWIP_MAKEU32(10, 0, 2, 2));

  // The echo header is 8 bytes of 16-bit fields, then the payload.
  u32_t request[(sizeof(struct icmp_echo_hdr) + PING_PAYLOAD_BYTES) / 4];
  struct icmp_echo_hdr *echo = (struct icmp_echo_hdr *)request;
  const u16_t id = 0x4c57;
  BOOL replied = FALSE;
  for (u16_t seq = 1; seq <= PING_ATTEMPTS && !replied; ++seq) {
    ICMPH_TYPE_SET(echo, ICMP_ECHO);
    ICMPH_CODE_SET(echo, 0);
    echo->chksum = 0;
    echo->id = lwip_htons(id);
    echo->seqno = lwip_htons(seq);
    for (int i = 0; i < PING_PAYLOAD_BYTES; ++i) {
      ((u8_t *)request)[sizeof(*echo) + i] = (u8_t)('a' + i);
    }
    echo->chksum = inet_chksum(request, sizeof(request));
    if (lwip_sendto(sock, request, sizeof(request), 0,
                    (struct sockaddr *)&gateway, sizeof(gateway)) < 0) {
      continue;
    }
    // A raw socket receives every ICMP packet, with its IP header.
    u32_t reply[16];
    int length;
    while (!replied &&
           (length = lwip_recv(sock, reply, sizeof(reply), 0)) > 0) {
      const u8_t *packet = (const u8_t *)reply;
      int header = (packet[0] & 0x0f) * 4;
      if (length >= header + (int)sizeof(struct icmp_echo_hdr)) {
        const struct icmp_echo_hdr *r =
            (const struct icmp_echo_hdr *)(packet + header);
        replied = ICMPH_TYPE(r) == ICMP_ER && r->id == lwip_htons(id);
      }
    }
  }
  lwip_close(sock);
  return replied;
}

enum {
  ECHO_PORT = 7,
  ECHO_STACK_BYTES = 4096,
  ECHO_PRIORITY = 8,
  // The largest UDP payload of one Ethernet frame: 1500 - 20 (IP) - 8 (UDP).
  // recvfrom cuts a datagram that does not fit, so a larger one (lwIP
  // reassembles fragments) comes back cut to this size.
  ECHO_DATAGRAM_BYTES = 1472
};
static UW s_echo_stack[ECHO_STACK_BYTES / sizeof(UW)]
    __attribute__((aligned(16)));
// Not on the task's stack: only the one echo task uses it.
static u8_t s_datagram[ECHO_DATAGRAM_BYTES];

// Sends every UDP datagram that arrives at port 7 back to its sender.
static void echo_task(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  int sock = lwip_socket(AF_INET, SOCK_DGRAM, 0);
  struct sockaddr_in local = {.sin_len = sizeof(local),
                              .sin_family = AF_INET,
                              .sin_port = lwip_htons(ECHO_PORT)};
  if (sock < 0 ||
      lwip_bind(sock, (struct sockaddr *)&local, sizeof(local)) < 0) {
    lwip_port_puts(":FAIL:the echo socket did not bind\n");
    tk_exd_tsk();
  }
  for (;;) {
    struct sockaddr_in from;
    socklen_t from_length = sizeof(from);
    int length = lwip_recvfrom(sock, s_datagram, sizeof(s_datagram), 0,
                               (struct sockaddr *)&from, &from_length);
    if (length >= 0) {
      lwip_sendto(sock, s_datagram, (size_t)length, 0, (struct sockaddr *)&from,
                  from_length);
    }
  }
}

// Starts a task with a stack of the program's own.
static BOOL start_task(FP entry, PRI priority, UW *stack, SZ stack_bytes) {
  T_CTSK ctsk = {.exinf = NULL,
                 .tskatr = TA_HLNG | TA_USERBUF,
                 .task = entry,
                 .itskpri = priority,
                 .stksz = stack_bytes,
                 .bufptr = stack};
  ID task = tk_cre_tsk(&ctsk);
  return task > 0 && tk_sta_tsk(task, 0) == E_OK;
}

enum {
  CHECK_STACK_BYTES = 1024,
  LOW_PRIORITY = 12,
  MID_PRIORITY = 10,
  MID_SPIN_MS = 100
};
static UW s_low_stack[CHECK_STACK_BYTES / sizeof(UW)]
    __attribute__((aligned(16)));
static UW s_mid_stack[CHECK_STACK_BYTES / sizeof(UW)]
    __attribute__((aligned(16)));
static sys_mutex_t s_check_mutex;
static sys_sem_t s_check_held;
static volatile BOOL s_mid_done;

static void low_task(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  sys_mutex_lock(&s_check_mutex);
  sys_sem_signal(&s_check_held);
  sys_mutex_unlock(&s_check_mutex);
  tk_exd_tsk();
}

// Keeps the processor for MID_SPIN_MS, as a task of middle priority that has
// work to do.
static void mid_task(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  u32_t end = sys_now() + MID_SPIN_MS;
  while ((s32_t)(sys_now() - end) < 0) {
  }
  s_mid_done = TRUE;
  tk_exd_tsk();
}

// A task of low priority holds a mutex of lwIP, and a task of middle priority
// is ready. The calling task has the highest priority and waits for the mutex.
// It gets it before the middle task has finished only if the mutex lifts the
// holder to the priority of the waiter.
static BOOL mutex_lifts_its_holder(void) {
  s_mid_done = FALSE;
  BOOL started =
      sys_mutex_new(&s_check_mutex) == ERR_OK &&
      sys_sem_new(&s_check_held, 0) == ERR_OK &&
      start_task((FP)low_task, LOW_PRIORITY, s_low_stack, CHECK_STACK_BYTES);
  if (started) {
    sys_arch_sem_wait(&s_check_held, 0);
    started =
        start_task((FP)mid_task, MID_PRIORITY, s_mid_stack, CHECK_STACK_BYTES);
  }
  BOOL lifted = FALSE;
  if (started) {
    sys_mutex_lock(&s_check_mutex);
    lifted = !s_mid_done;
    sys_mutex_unlock(&s_check_mutex);
  }
  sys_sem_free(&s_check_held);
  sys_mutex_free(&s_check_mutex);
  return lifted;
}

static void app_task(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  sys_sem_t ready;
  sys_sem_new(&ready, 0);
  tcpip_init(tcpip_ready, &ready);
  sys_arch_sem_wait(&ready, 0);
  if (!s_netif_added) {
    lwip_port_puts(":FAIL:the network interface did not start\n");
    tk_exd_tsk();
  }
  if (!start_task((FP)echo_task, ECHO_PRIORITY, s_echo_stack,
                  ECHO_STACK_BYTES)) {
    lwip_port_puts(":FAIL:the kernel refused the echo task\n");
    tk_exd_tsk();
  }
  lwip_port_puts("LWIP READY\n");
  lwip_port_puts(ping_gateway() ? "PING OK\n" : ":FAIL:no reply to ping\n");
  lwip_port_puts(mutex_lifts_its_holder()
                     ? "MUTEX INHERIT OK\n"
                     : ":FAIL:a waiting task did not lift the holder of a "
                       "mutex\n");
  tk_exd_tsk();
}

enum { APP_STACK_BYTES = 4096, APP_PRIORITY = 8 };
static UW s_app_stack[APP_STACK_BYTES / sizeof(UW)]
    __attribute__((aligned(16)));

// usermain runs on a small stack (see kernel/start.c): it only starts the task
// that does the work.
void usermain(INT stacd) {
  (void)stacd;
  if (!start_task((FP)app_task, APP_PRIORITY, s_app_stack, APP_STACK_BYTES)) {
    lwip_port_puts(":FAIL:the kernel refused the application task\n");
  }
}
