/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The configuration of lwIP for the example: the threaded lwIP (NO_SYS 0) with
// IPv4, ARP, ICMP, UDP and the socket API, in the 520 KiB of RAM of the board.
// TCP, DHCP and DNS are off.

#ifndef UUID_01A2728D_DBC9_7D22_A4A7_4D381ED77552
#define UUID_01A2728D_DBC9_7D22_A4A7_4D381ED77552

#define NO_SYS 0
#define LWIP_IPV4 1
#define LWIP_IPV6 0
#define LWIP_ARP 1
#define LWIP_ETHERNET 1
#define LWIP_ICMP 1
#define LWIP_RAW 1
#define LWIP_UDP 1
#define LWIP_TCP 0
#define LWIP_DHCP 0
#define LWIP_DNS 0
#define LWIP_AUTOIP 0
#define LWIP_IGMP 0

#define LWIP_NETCONN 1
#define LWIP_SOCKET 1
#define LWIP_SOCKET_SELECT 0
#define LWIP_SOCKET_POLL 0
// The socket receive timeout is a number of milliseconds.
#define LWIP_SO_RCVTIMEO 1
#define LWIP_SO_SNDRCVTIMEO_NONSTANDARD 1

// The kernel has no mutex: lwIP uses semaphores for its mutexes. A semaphore
// does not lift the priority of its holder, so a task of low priority that
// holds the core lock of lwIP can delay one of higher priority. lwIP refuses
// this unless it is allowed.
#define LWIP_COMPAT_MUTEX 1
#define LWIP_COMPAT_MUTEX_ALLOWED 1
// There is one errno of the whole system (sys_arch.c).
#define LWIP_PROVIDE_ERRNO 1

#define LWIP_STATS 0

// The heap and the pbuf pool are static arrays: 16 KiB and 16 x 1.5 KiB, which
// leaves most of the RAM to the kernel and the stacks.
#define MEM_ALIGNMENT 4
#define MEM_SIZE (16 * 1024)
#define PBUF_POOL_SIZE 16
#define PBUF_POOL_BUFSIZE 1536

// The tasks of lwIP: the priority is the one of the kernel (smaller is
// higher), the stack is in bytes and comes from a pool of sys_arch.c.
#define TCPIP_THREAD_STACKSIZE 4096
#define TCPIP_THREAD_PRIO 6
#define TCPIP_MBOX_SIZE 8
#define DEFAULT_THREAD_STACKSIZE 4096
#define DEFAULT_THREAD_PRIO 8
#define DEFAULT_RAW_RECVMBOX_SIZE 4
#define DEFAULT_UDP_RECVMBOX_SIZE 8
#define DEFAULT_ACCEPTMBOX_SIZE 1

#endif /* UUID_01A2728D_DBC9_7D22_A4A7_4D381ED77552 */
