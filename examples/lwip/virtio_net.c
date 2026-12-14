/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// A virtio-net driver for QEMU's virt machine: the virtio-mmio transport of
// the modern interface (version 2), a receive queue and a transmit queue of
// eight buffers each, and no feature but VIRTIO_F_VERSION_1 and the MAC
// address. The device raises its interrupt when it has used a buffer. The
// handler acknowledges it and wakes the input task, which hands the received
// frames to lwIP and takes back the transmitted buffers.
//
// The addresses that the device gets are the addresses of the program: the
// board has no address translation.

#include <tk/tkernel.h>

#include "lwip/etharp.h"
#include "lwip/pbuf.h"
#include "lwip/sys.h"
#include "netif/ethernet.h"
#include "virtio_net.h"

enum {
  MMIO_BASE = 0x10001000, // The first of the eight virtio-mmio slots.
  MMIO_STRIDE = 0x1000,
  MMIO_SLOTS = 8, // Slot n raises the interrupt n + 1.

  REG_MAGIC = 0x000,
  REG_VERSION = 0x004,
  REG_DEVICE_ID = 0x008,
  REG_DEVICE_FEATURES = 0x010,
  REG_DEVICE_FEATURES_SEL = 0x014,
  REG_DRIVER_FEATURES = 0x020,
  REG_DRIVER_FEATURES_SEL = 0x024,
  REG_QUEUE_SEL = 0x030,
  REG_QUEUE_NUM_MAX = 0x034,
  REG_QUEUE_NUM = 0x038,
  REG_QUEUE_READY = 0x044,
  REG_QUEUE_NOTIFY = 0x050,
  REG_INTERRUPT_STATUS = 0x060,
  REG_INTERRUPT_ACK = 0x064,
  REG_STATUS = 0x070,
  REG_QUEUE_DESC_LOW = 0x080,
  REG_QUEUE_DESC_HIGH = 0x084,
  REG_QUEUE_DRIVER_LOW = 0x090, // The available ring.
  REG_QUEUE_DRIVER_HIGH = 0x094,
  REG_QUEUE_DEVICE_LOW = 0x0a0, // The used ring.
  REG_QUEUE_DEVICE_HIGH = 0x0a4,
  REG_CONFIG = 0x100, // The MAC address of the network device.

  MAGIC = 0x74726976, // "virt"
  DEVICE_ID_NET = 1,

  STATUS_ACKNOWLEDGE = 1,
  STATUS_DRIVER = 2,
  STATUS_DRIVER_OK = 4,
  STATUS_FEATURES_OK = 8,

  FEATURE_MAC = 1u << 5,  // Bit 5 of the first word of the features.
  FEATURE_VERSION_1 = 1u, // Bit 32: bit 0 of the second word.

  QUEUE_RX = 0,
  QUEUE_TX = 1,
  QSZ = 8,
  DESC_F_WRITE = 2, // The device writes the buffer.

  NET_HEADER = 12, // struct virtio_net_hdr with num_buffers.
  BUFFER_SIZE = 1536,
};

struct desc {
  uint32_t addr_low;
  uint32_t addr_high;
  uint32_t len;
  uint16_t flags;
  uint16_t next;
};

struct avail {
  uint16_t flags;
  uint16_t idx;
  uint16_t ring[QSZ];
  uint16_t used_event;
};

struct used_elem {
  uint32_t id;
  uint32_t len;
};

struct used {
  uint16_t flags;
  uint16_t idx;
  struct used_elem ring[QSZ];
  uint16_t avail_event;
};

// The three parts of a split virtqueue, each at the alignment that the
// specification asks for: 16 for the descriptors, 2 for the available ring and
// 4 for the used ring.
struct vq {
  struct desc desc[QSZ];
  struct avail avail;
  struct used used __attribute__((aligned(4)));
};

// The device reads and writes the queues and the buffers.
static volatile struct vq s_rx __attribute__((aligned(16)));
static volatile struct vq s_tx __attribute__((aligned(16)));
static uint8_t s_rx_buffer[QSZ][BUFFER_SIZE] __attribute__((aligned(16)));
static uint8_t s_tx_buffer[QSZ][BUFFER_SIZE] __attribute__((aligned(16)));

static uintptr_t s_base;
static struct netif *s_netif;
static int s_rx_sem;
static uint16_t s_rx_seen; // The used entries of the receive queue taken.
static uint16_t s_tx_seen; // The used entries of the transmit queue taken.
static uint32_t s_tx_free; // Bit n is set while transmit buffer n is free.

enum { INPUT_STACK_BYTES = 2048, INPUT_PRIORITY = 4 };
static UW s_input_stack[INPUT_STACK_BYTES / sizeof(UW)]
    __attribute__((aligned(16)));

static uint32_t reg_read(uint32_t offset) {
  return *(volatile uint32_t *)(s_base + offset);
}

static void reg_write(uint32_t offset, uint32_t value) {
  *(volatile uint32_t *)(s_base + offset) = value;
}

// Orders the writes to the queues before the write that tells the device.
static void fence(void) { __asm__ volatile("fence rw, rw" ::: "memory"); }

static void notify(uint32_t queue) {
  fence();
  reg_write(REG_QUEUE_NOTIFY, queue);
}

// Gives receive buffer id to the device.
static void rx_give(uint16_t id) {
  uint16_t idx = s_rx.avail.idx;
  s_rx.avail.ring[idx % QSZ] = id;
  fence();
  s_rx.avail.idx = (uint16_t)(idx + 1);
}

// Takes back the transmit buffers that the device has used.
static void tx_reclaim(void) {
  sys_prot_t protect = sys_arch_protect();
  while (s_tx_seen != s_tx.used.idx) {
    fence();
    uint32_t id = s_tx.used.ring[s_tx_seen % QSZ].id;
    if (id <
        QSZ) { // The device writes the ring, so its values are not trusted.
      s_tx_free |= 1u << id;
    }
    ++s_tx_seen;
  }
  sys_arch_unprotect(protect);
}

static err_t output(struct netif *netif, struct pbuf *p) {
  (void)netif;
  if (p->tot_len > BUFFER_SIZE - NET_HEADER) {
    return ERR_BUF;
  }
  tx_reclaim();
  sys_prot_t protect = sys_arch_protect();
  uint32_t free_buffers = s_tx_free;
  if (free_buffers == 0) {
    sys_arch_unprotect(protect);
    return ERR_MEM;
  }
  uint16_t id = (uint16_t)__builtin_ctz(free_buffers);
  s_tx_free &= ~(1u << id);
  sys_arch_unprotect(protect);

  for (int i = 0; i < NET_HEADER; ++i) {
    s_tx_buffer[id][i] = 0;
  }
  pbuf_copy_partial(p, s_tx_buffer[id] + NET_HEADER, p->tot_len, 0);
  s_tx.desc[id].len = NET_HEADER + p->tot_len;

  protect = sys_arch_protect();
  uint16_t idx = s_tx.avail.idx;
  s_tx.avail.ring[idx % QSZ] = id;
  fence();
  s_tx.avail.idx = (uint16_t)(idx + 1);
  sys_arch_unprotect(protect);
  notify(QUEUE_TX);
  return ERR_OK;
}

// The handler acknowledges the device and wakes the input task. The semaphore
// holds one count at most, so interrupts that come while the task works are
// one wake-up, and the task looks at both queues each time it runs.
static void interrupt_handler(UINT intno) {
  (void)intno;
  reg_write(REG_INTERRUPT_ACK, reg_read(REG_INTERRUPT_STATUS));
  tk_sig_sem(s_rx_sem, 1);
}

static void deliver(uint16_t id, uint32_t length) {
  if (length <= NET_HEADER || length > BUFFER_SIZE) {
    return;
  }
  uint16_t frame = (uint16_t)(length - NET_HEADER);
  struct pbuf *p = pbuf_alloc(PBUF_RAW, frame, PBUF_POOL);
  if (p == NULL) {
    return;
  }
  pbuf_take(p, s_rx_buffer[id] + NET_HEADER, frame);
  if (s_netif->input(p, s_netif) != ERR_OK) {
    pbuf_free(p);
  }
}

static void input_task(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
  for (;;) {
    tk_wai_sem(s_rx_sem, 1, TMO_FEVR);
    tx_reclaim();
    BOOL given = FALSE;
    while (s_rx_seen != s_rx.used.idx) {
      fence();
      uint32_t id = s_rx.used.ring[s_rx_seen % QSZ].id;
      uint32_t length = s_rx.used.ring[s_rx_seen % QSZ].len;
      ++s_rx_seen;
      if (id < QSZ) {
        deliver((uint16_t)id, length);
        rx_give((uint16_t)id);
        given = TRUE;
      }
    }
    if (given) {
      notify(QUEUE_RX);
    }
  }
}

static BOOL queue_setup(uint32_t queue, volatile struct vq *vq) {
  reg_write(REG_QUEUE_SEL, queue);
  if (reg_read(REG_QUEUE_READY) != 0 || reg_read(REG_QUEUE_NUM_MAX) < QSZ) {
    return FALSE;
  }
  reg_write(REG_QUEUE_NUM, QSZ);
  reg_write(REG_QUEUE_DESC_LOW, (uint32_t)(uintptr_t)&vq->desc);
  reg_write(REG_QUEUE_DESC_HIGH, 0);
  reg_write(REG_QUEUE_DRIVER_LOW, (uint32_t)(uintptr_t)&vq->avail);
  reg_write(REG_QUEUE_DRIVER_HIGH, 0);
  reg_write(REG_QUEUE_DEVICE_LOW, (uint32_t)(uintptr_t)&vq->used);
  reg_write(REG_QUEUE_DEVICE_HIGH, 0);
  reg_write(REG_QUEUE_READY, 1);
  return TRUE;
}

// Sets the device up as the specification orders (the initialization of a
// device, section 3.1) and reads its MAC address. Returns FALSE if the device
// is not one that this driver can use.
static BOOL device_start(uint8_t mac[6]) {
  reg_write(REG_STATUS, 0);
  reg_write(REG_STATUS, STATUS_ACKNOWLEDGE);
  reg_write(REG_STATUS, STATUS_ACKNOWLEDGE | STATUS_DRIVER);

  reg_write(REG_DEVICE_FEATURES_SEL, 1);
  if ((reg_read(REG_DEVICE_FEATURES) & FEATURE_VERSION_1) == 0) {
    return FALSE;
  }
  reg_write(REG_DEVICE_FEATURES_SEL, 0);
  uint32_t offered = reg_read(REG_DEVICE_FEATURES);
  if ((offered & FEATURE_MAC) == 0) {
    return FALSE;
  }
  reg_write(REG_DRIVER_FEATURES_SEL, 0);
  reg_write(REG_DRIVER_FEATURES, FEATURE_MAC);
  reg_write(REG_DRIVER_FEATURES_SEL, 1);
  reg_write(REG_DRIVER_FEATURES, FEATURE_VERSION_1);
  reg_write(REG_STATUS,
            STATUS_ACKNOWLEDGE | STATUS_DRIVER | STATUS_FEATURES_OK);
  if ((reg_read(REG_STATUS) & STATUS_FEATURES_OK) == 0) {
    return FALSE;
  }

  for (int i = 0; i < QSZ; ++i) {
    s_rx.desc[i].addr_low = (uint32_t)(uintptr_t)s_rx_buffer[i];
    s_rx.desc[i].addr_high = 0;
    s_rx.desc[i].len = BUFFER_SIZE;
    s_rx.desc[i].flags = DESC_F_WRITE;
    s_tx.desc[i].addr_low = (uint32_t)(uintptr_t)s_tx_buffer[i];
    s_tx.desc[i].addr_high = 0;
    s_tx.desc[i].flags = 0;
    rx_give((uint16_t)i);
  }
  s_tx_free = (1u << QSZ) - 1;
  if (!queue_setup(QUEUE_RX, &s_rx) || !queue_setup(QUEUE_TX, &s_tx)) {
    return FALSE;
  }
  for (int i = 0; i < 6; ++i) {
    mac[i] = *(volatile uint8_t *)(s_base + REG_CONFIG + (uint32_t)i);
  }
  reg_write(REG_STATUS, STATUS_ACKNOWLEDGE | STATUS_DRIVER |
                            STATUS_FEATURES_OK | STATUS_DRIVER_OK);
  notify(QUEUE_RX);
  return TRUE;
}

// Looks in the virtio-mmio slots for a network device of the modern interface.
// Returns the number of the slot, or -1.
static int find_device(void) {
  for (int slot = 0; slot < MMIO_SLOTS; ++slot) {
    s_base = MMIO_BASE + (uintptr_t)slot * MMIO_STRIDE;
    if (reg_read(REG_MAGIC) == MAGIC && reg_read(REG_VERSION) == 2 &&
        reg_read(REG_DEVICE_ID) == DEVICE_ID_NET) {
      return slot;
    }
  }
  return -1;
}

err_t virtio_netif_init(struct netif *netif) {
  int slot = find_device();
  if (slot < 0) {
    lwip_port_puts(":FAIL:no virtio-net device of the modern interface\n");
    return ERR_IF;
  }
  uint8_t mac[6];
  if (!device_start(mac)) {
    lwip_port_puts(":FAIL:the virtio-net device refused to start\n");
    return ERR_IF;
  }

  netif->name[0] = 'v';
  netif->name[1] = 'n';
  netif->output = etharp_output;
  netif->linkoutput = output;
  netif->mtu = 1500;
  netif->hwaddr_len = 6;
  for (int i = 0; i < 6; ++i) {
    netif->hwaddr[i] = mac[i];
  }
  netif->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_LINK_UP;
  s_netif = netif;

  T_CSEM csem = {.exinf = NULL, .sematr = TA_TFIFO, .isemcnt = 0, .maxsem = 1};
  s_rx_sem = tk_cre_sem(&csem);
  T_CTSK ctsk = {.exinf = NULL,
                 .tskatr = TA_HLNG | TA_USERBUF,
                 .task = (FP)input_task,
                 .itskpri = INPUT_PRIORITY,
                 .stksz = INPUT_STACK_BYTES,
                 .bufptr = s_input_stack};
  ID input = tk_cre_tsk(&ctsk);
  T_DINT dint = {.intatr = TA_HLNG, .inthdr = (FP)interrupt_handler};
  UINT intno = (UINT)slot + 1;
  if (s_rx_sem <= 0 || input <= 0 || tk_sta_tsk(input, 0) != E_OK ||
      tk_def_int(intno, &dint) != E_OK) {
    lwip_port_puts(":FAIL:the kernel refused the driver's task or interrupt\n");
    return ERR_IF;
  }
  EnableInt(intno, 1);
  return ERR_OK;
}
