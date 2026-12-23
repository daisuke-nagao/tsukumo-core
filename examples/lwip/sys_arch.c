/*
 * SPDX-FileCopyrightText: 2026 Daisuke Nagao
 *
 * SPDX-License-Identifier: MIT
 */

// The port of lwIP to the kernel: semaphores, mutexes, mailboxes, threads, the
// time and the protection of shared data, from the semaphores, mutexes and
// tasks of the kernel and from DI()/EI(). The kernel has no mailbox of the kind
// that lwIP needs (a bounded queue of pointers), so a mailbox is a ring buffer
// with one semaphore that counts its messages and one that counts its free
// slots.

#include <tk/tkernel.h>

#include <sys/interrupt.h>

#include "lwip/err.h"
#include "lwip/mem.h"
#include "lwip/sys.h"

// The serial port of the QEMU virt machine: a byte written is a byte sent.
void lwip_port_puts(const char *s) {
  volatile unsigned char *const uart = (volatile unsigned char *)0x10000000;
  while (*s != '\0') {
    *uart = (unsigned char)*s++;
  }
}

void lwip_port_assert(const char *msg, const char *file, int line) {
  lwip_port_puts(":FAIL:lwIP assertion: ");
  lwip_port_puts(msg);
  lwip_port_puts(" in ");
  lwip_port_puts(file);
  lwip_port_puts(" line ");
  char digits[12];
  int n = 0;
  for (unsigned v = (unsigned)line; v != 0 || n == 0; v /= 10) {
    digits[n++] = (char)('0' + v % 10);
  }
  while (n > 0) {
    char c[2] = {digits[--n], '\0'};
    lwip_port_puts(c);
  }
  lwip_port_puts("\n");
  for (;;) {
    __asm__ volatile("wfi");
  }
}

// lwIP uses a few random numbers (the ports of UDP, the identification of IP
// packets). A xorshift generator seeded with the time of the first call is
// enough: nothing here has to be unpredictable.
unsigned lwip_port_rand(void) {
  static unsigned state;
  if (state == 0) {
    state = sys_now() | 1u;
  }
  state ^= state << 13;
  state ^= state >> 17;
  state ^= state << 5;
  return state;
}

// There is one errno for the whole system: lwIP's socket functions return -1
// and set it, and the application reads the return value.
int errno;

void sys_init(void) {}

u32_t sys_now(void) {
  SYSTIM now;
  tk_get_otm(&now);
  return now.lo;
}

// lwIP's critical sections are short and run in tasks only, so they disable
// interrupts, which the kernel offers as DI()/EI().
sys_prot_t sys_arch_protect(void) {
  UINT state;
  DI(state);
  return state;
}

void sys_arch_unprotect(sys_prot_t pval) {
  UINT state = pval;
  EI(state);
}

// The time that tk_wai_sem() waits is in milliseconds. lwIP's 0 is "forever".
static TMO to_kernel_timeout(u32_t timeout) {
  if (timeout == 0) {
    return TMO_FEVR;
  }
  return timeout > 0x7fffffffu ? 0x7fffffff : (TMO)timeout;
}

static u32_t wait_for(int semid, u32_t timeout) {
  u32_t start = sys_now();
  if (tk_wai_sem(semid, 1, to_kernel_timeout(timeout)) != E_OK) {
    return SYS_ARCH_TIMEOUT;
  }
  return sys_now() - start;
}

static int create_semaphore(int initial, int maximum) {
  T_CSEM csem = {
      .exinf = NULL, .sematr = TA_TFIFO, .isemcnt = initial, .maxsem = maximum};
  return tk_cre_sem(&csem);
}

err_t sys_sem_new(sys_sem_t *sem, u8_t count) {
  int id = create_semaphore(count, 1);
  if (id <= 0) {
    sem->id = 0;
    return ERR_MEM;
  }
  sem->id = id;
  return ERR_OK;
}

// A binary semaphore that is signaled again keeps its one count: the kernel
// refuses the second signal with E_QOVR, which is what lwIP expects.
void sys_sem_signal(sys_sem_t *sem) { tk_sig_sem(sem->id, 1); }

u32_t sys_arch_sem_wait(sys_sem_t *sem, u32_t timeout) {
  return wait_for(sem->id, timeout);
}

void sys_sem_free(sys_sem_t *sem) {
  tk_del_sem(sem->id);
  sem->id = 0;
}

int sys_sem_valid(sys_sem_t *sem) { return sem->id > 0; }

void sys_sem_set_invalid(sys_sem_t *sem) { sem->id = 0; }

// The mutexes of lwIP (the lock of the core, the heap) are kernel mutexes with
// priority inheritance: a task of low priority that holds one runs at the
// priority of the highest task that waits for it. lwIP never takes a mutex
// twice in one task, which the kernel refuses (E_ILUSE).
err_t sys_mutex_new(sys_mutex_t *mutex) {
  T_CMTX cmtx = {.exinf = NULL, .mtxatr = TA_INHERIT, .ceilpri = 0};
  ID id = tk_cre_mtx(&cmtx);
  if (id <= 0) {
    mutex->id = 0;
    return ERR_MEM;
  }
  mutex->id = id;
  return ERR_OK;
}

void sys_mutex_lock(sys_mutex_t *mutex) {
  ER error = tk_loc_mtx(mutex->id, TMO_FEVR);
  LWIP_ASSERT("sys_mutex_lock", error == E_OK);
  (void)error;
}

void sys_mutex_unlock(sys_mutex_t *mutex) {
  ER error = tk_unl_mtx(mutex->id);
  LWIP_ASSERT("sys_mutex_unlock", error == E_OK);
  (void)error;
}

void sys_mutex_free(sys_mutex_t *mutex) {
  tk_del_mtx(mutex->id);
  mutex->id = 0;
}

int sys_mutex_valid(sys_mutex_t *mutex) { return mutex->id > 0; }

void sys_mutex_set_invalid(sys_mutex_t *mutex) { mutex->id = 0; }

struct sys_mbox {
  void **ring;
  int size;
  int head;  // The next slot to read.
  int tail;  // The next slot to write.
  int items; // The semaphore that counts the messages.
  int space; // The semaphore that counts the free slots.
};

err_t sys_mbox_new(sys_mbox_t *mbox, int size) {
  struct sys_mbox *m = mem_malloc(sizeof(*m));
  if (m == NULL) {
    return ERR_MEM;
  }
  m->ring = mem_malloc(sizeof(void *) * (size_t)size);
  m->size = size;
  m->head = 0;
  m->tail = 0;
  m->items = create_semaphore(0, size);
  m->space = create_semaphore(size, size);
  if (m->ring == NULL || m->items <= 0 || m->space <= 0) {
    if (m->items > 0) {
      tk_del_sem(m->items);
    }
    if (m->space > 0) {
      tk_del_sem(m->space);
    }
    if (m->ring != NULL) {
      mem_free(m->ring);
    }
    mem_free(m);
    return ERR_MEM;
  }
  *mbox = m;
  return ERR_OK;
}

void sys_mbox_free(sys_mbox_t *mbox) {
  struct sys_mbox *m = *mbox;
  tk_del_sem(m->items);
  tk_del_sem(m->space);
  mem_free(m->ring);
  mem_free(m);
  *mbox = NULL;
}

static void put(struct sys_mbox *m, void *msg) {
  sys_prot_t protect = sys_arch_protect();
  m->ring[m->tail] = msg;
  m->tail = (m->tail + 1) % m->size;
  sys_arch_unprotect(protect);
  tk_sig_sem(m->items, 1);
}

static void *take(struct sys_mbox *m) {
  sys_prot_t protect = sys_arch_protect();
  void *msg = m->ring[m->head];
  m->head = (m->head + 1) % m->size;
  sys_arch_unprotect(protect);
  tk_sig_sem(m->space, 1);
  return msg;
}

void sys_mbox_post(sys_mbox_t *mbox, void *msg) {
  struct sys_mbox *m = *mbox;
  if (tk_wai_sem(m->space, 1, TMO_FEVR) == E_OK) {
    put(m, msg);
  }
}

err_t sys_mbox_trypost(sys_mbox_t *mbox, void *msg) {
  struct sys_mbox *m = *mbox;
  if (tk_wai_sem(m->space, 1, TMO_POL) != E_OK) {
    return ERR_MEM;
  }
  put(m, msg);
  return ERR_OK;
}

// A handler cannot poll a semaphore, and nothing in this example posts from
// one, so this always reports a full mailbox.
err_t sys_mbox_trypost_fromisr(sys_mbox_t *mbox, void *msg) {
  (void)mbox;
  (void)msg;
  return ERR_MEM;
}

u32_t sys_arch_mbox_fetch(sys_mbox_t *mbox, void **msg, u32_t timeout) {
  struct sys_mbox *m = *mbox;
  u32_t waited = wait_for(m->items, timeout);
  if (waited == SYS_ARCH_TIMEOUT) {
    return SYS_ARCH_TIMEOUT;
  }
  void *taken = take(m);
  if (msg != NULL) {
    *msg = taken;
  }
  return waited;
}

u32_t sys_arch_mbox_tryfetch(sys_mbox_t *mbox, void **msg) {
  struct sys_mbox *m = *mbox;
  if (tk_wai_sem(m->items, 1, TMO_POL) != E_OK) {
    return SYS_MBOX_EMPTY;
  }
  void *taken = take(m);
  if (msg != NULL) {
    *msg = taken;
  }
  return 0;
}

int sys_mbox_valid(sys_mbox_t *mbox) { return *mbox != NULL; }

void sys_mbox_set_invalid(sys_mbox_t *mbox) { *mbox = NULL; }

// The stacks of the threads that lwIP starts (the tcpip thread). tk_cre_tsk()
// takes the stack from the caller, with an end that is 16-byte aligned.
enum { THREAD_SLOTS = 2, THREAD_STACK_BYTES = 4096 };

static struct {
  lwip_thread_fn function;
  void *argument;
} s_threads[THREAD_SLOTS];

static UW s_stacks[THREAD_SLOTS][THREAD_STACK_BYTES / sizeof(UW)]
    __attribute__((aligned(16)));

static void thread_entry(INT stacd, void *exinf) {
  (void)stacd;
  UINT slot = (UINT)(uintptr_t)exinf;
  s_threads[slot].function(s_threads[slot].argument);
  tk_exd_tsk();
}

sys_thread_t sys_thread_new(const char *name, lwip_thread_fn thread, void *arg,
                            int stacksize, int prio) {
  (void)name;
  static UINT used;
  if (used >= THREAD_SLOTS || stacksize > THREAD_STACK_BYTES) {
    return 0;
  }
  UINT slot = used++;
  s_threads[slot].function = thread;
  s_threads[slot].argument = arg;
  T_CTSK ctsk = {.exinf = (void *)(uintptr_t)slot,
                 .tskatr = TA_HLNG | TA_USERBUF,
                 .task = (FP)thread_entry,
                 .itskpri = prio,
                 .stksz = THREAD_STACK_BYTES,
                 .bufptr = s_stacks[slot]};
  ID tskid = tk_cre_tsk(&ctsk);
  if (tskid <= 0 || tk_sta_tsk(tskid, 0) != E_OK) {
    return 0;
  }
  return tskid;
}
