# μT-Kernel 3.0 API support status

This list shows which μT-Kernel 3.0 APIs tsukumo-core provides. Use it to see
whether an API exists before you call it. A checked box (`[x]`) means the
kernel provides the API through its public header `<tk/tkernel.h>` (the
μT-Kernel/DS APIs through `<tk/dbgspt.h>`); an empty box (`[ ]`) means it does
not.

For the rules on task ID 0, see [TSK_SELF](#tsk_self). The
[specification conformance review](spec-conformance-review.md) checks all
220 provided APIs against the official
[μT-Kernel 3.0 specification Ver.3.00.01](https://tron-forum.github.io/mtk3_spec_jp/index.html)
and records the differences, the implementation choices and the gaps in the
evidence.

The APIs are grouped by the three parts of the specification: μT-Kernel/OS
(the kernel functions such as tasks, synchronization and time),
μT-Kernel/DS (debugger support) and μT-Kernel/SM (system-level services such
as interrupt control, I/O port access, memory allocation and device
management).

`tk_cre_tsk` requires `TA_USERBUF` because automatic stack allocation is not
supported. It returns `E_PAR` for a null creation packet. For a valid packet
pointer it checks attribute bits first, then reports `E_NOSPT` if
`TA_USERBUF` is omitted, before validating the remaining fields. This follows
the specification's `E_NOSPT` description for unsupported `TA_USERBUF` use;
the reference implementation returns `E_PAR` for the omission instead.

`TA_USERSTACK` is unsupported, because the kernel has no separate user
stack: `tk_cre_tsk` returns `E_NOSPT` for it, as the specification's `E_NOSPT`
description lists. It does so with `TA_RNG0` as well, where the specification
asks for `E_PAR`, because the unsupported feature is reported first.
`TA_SSTKSZ` remains a reserved attribute for this implementation and returns
`E_RSATR`, including when combined with `TA_USERSTACK`. The public header
defines both macros with the specification's values. The reference
implementation defines neither macro and returns `E_RSATR` for both bits
when reserved-attribute checking is enabled.

| Part | Provided | Listed |
| --- | --- | --- |
| μT-Kernel/OS | 111 | 113 |
| μT-Kernel/DS | 48 | 48 |
| μT-Kernel/SM | 61 | 75 |
| Total | 220 | 236 |

## μT-Kernel/OS API

* [x] `tk_can_wup` - Disable task wakeup request
* [x] `tk_chg_pri` - Change task priority
* [x] `tk_clr_flg` - Clear event flag
* [x] `tk_cre_alm` - Create alarm handler
* [x] `tk_cre_cyc` - Create cyclic handler
* [x] `tk_cre_cyc_u` - Create cyclic handler (microsecond unit)
* [x] `tk_cre_flg` - Create event flag
* [x] `tk_cre_mbf` - Create message buffer
* [x] `tk_cre_mbx` - Create mailbox
* [x] `tk_cre_mpf` - Create fixed-size memory pool
* [x] `tk_cre_mpl` - Create variable-size memory pool
* [x] `tk_cre_mtx` - Create mutex
* [x] `tk_cre_sem` - Create semaphore
* [x] `tk_cre_tsk` - Create task
* [x] `tk_def_int` - Define interrupt handler
* [x] `tk_def_ssy` - Define subsystem
* [x] `tk_def_tex` - Define task exception handler
* [x] `tk_del_alm` - Delete alarm handler
* [x] `tk_del_cyc` - Delete cyclic handler
* [x] `tk_del_flg` - Delete event flag
* [x] `tk_del_mbf` - Delete message buffer
* [x] `tk_del_mbx` - Delete mailbox
* [x] `tk_del_mpf` - Delete fixed-size memory pool
* [x] `tk_del_mpl` - Delete variable-size memory pool
* [x] `tk_del_mtx` - Delete mutex
* [x] `tk_del_sem` - Delete semaphore
* [x] `tk_del_tsk` - Delete task
* [x] `tk_dis_dsp` - Disable dispatch
* [x] `tk_dis_tex` - Disable task exception
* [x] `tk_dis_wai` - Disable task wait state
* [x] `tk_dly_tsk` - Delay task
* [x] `tk_dly_tsk_u` - Delay task (microsecond unit)
* [x] `tk_ena_dsp` - Enable dispatch
* [x] `tk_ena_tex` - Enable task exception
* [x] `tk_ena_wai` - Enable task wait state
* [x] `tk_end_tex` - End task exception handler
* [x] `tk_evt_ssy` - Call event processing function
* [x] `tk_exd_tsk` - Exit and delete self-task
* [x] `tk_ext_tsk` - Exit self-task
* [x] `tk_frsm_tsk` - Force resume task in forced wait state
* [ ] `tk_get_cpr` - Get coprocessor register
* [x] `tk_get_mpf` - Acquire fixed-size memory block
* [x] `tk_get_mpf_u` - Acquire fixed-size memory block (microsecond unit)
* [x] `tk_get_mpl` - Acquire variable-size memory block
* [x] `tk_get_mpl_u` - Acquire variable-size memory block (microsecond unit)
* [x] `tk_get_otm` - Refer system operating time
* [x] `tk_get_otm_u` - Refer system operating time (microsecond unit)
* [x] `tk_get_reg` - Get task register
* [x] `tk_get_tid` - Refer task ID of running task
* [x] `tk_get_tim` - Refer system time (TRON expression)
* [x] `tk_get_tim_u` - Refer system time (TRON expression, microsecond unit)
* [x] `tk_get_utc` - Refer system time
* [x] `tk_get_utc_u` - Refer system time (microsecond unit)
* [x] `tk_loc_mtx` - Lock mutex
* [x] `tk_loc_mtx_u` - Lock mutex (microsecond unit)
* [x] `tk_ras_tex` - Raise task exception
* [x] `tk_rcv_mbf` - Receive from message buffer
* [x] `tk_rcv_mbf_u` - Receive from message buffer (microsecond unit)
* [x] `tk_rcv_mbx` - Receive from mailbox
* [x] `tk_rcv_mbx_u` - Receive from mailbox (microsecond unit)
* [x] `tk_ref_alm` - Refer alarm handler state
* [x] `tk_ref_alm_u` - Refer alarm handler state (microsecond unit)
* [x] `tk_ref_cyc` - Refer cyclic handler state
* [x] `tk_ref_cyc_u` - Refer cyclic handler state (microsecond unit)
* [x] `tk_ref_flg` - Refer event flag state
* [x] `tk_ref_mbf` - Refer message buffer state
* [x] `tk_ref_mbx` - Refer mailbox state
* [x] `tk_ref_mpf` - Refer fixed-size memory pool state
* [x] `tk_ref_mpl` - Refer variable-size memory pool state
* [x] `tk_ref_mtx` - Refer mutex state
* [x] `tk_ref_sem` - Refer semaphore state
* [x] `tk_ref_ssy` - Refer subsystem definition information
* [x] `tk_ref_sys` - Refer system state
* [x] `tk_ref_tex` - Refer task exception state
* [x] `tk_ref_tsk` - Refer task state
* [x] `tk_ref_ver` - Refer version
* [x] `tk_rel_mpf` - Return fixed-size memory block
* [x] `tk_rel_mpl` - Return variable-size memory block
* [x] `tk_rel_wai` - Release other task from wait state
* [x] `tk_ret_int` - Return from interrupt handler
* [x] `tk_rot_rdq` - Rotate task priority
* [x] `tk_rsm_tsk` - Resume task in forced wait state
* [ ] `tk_set_cpr` - Set coprocessor register
* [x] `tk_set_flg` - Set event flag
* [x] `tk_set_pow` - Set power-saving mode
* [x] `tk_set_reg` - Set task register
* [x] `tk_set_tim` - Set system time (TRON expression)
* [x] `tk_set_tim_u` - Set system time (TRON expression, microsecond unit)
* [x] `tk_set_utc` - Set system time
* [x] `tk_set_utc_u` - Set system time (microsecond unit)
* [x] `tk_sig_sem` - Return semaphore resource
* [x] `tk_sig_tev` - Send task event
* [x] `tk_slp_tsk` - Transition self-task to wakeup wait state
* [x] `tk_slp_tsk_u` - Transition self-task to wakeup wait state (microsecond unit)
* [x] `tk_snd_mbf` - Send to message buffer
* [x] `tk_snd_mbf_u` - Send to message buffer (microsecond unit)
* [x] `tk_snd_mbx` - Send to mailbox
* [x] `tk_sta_alm` - Start alarm handler
* [x] `tk_sta_alm_u` - Start alarm handler (microsecond unit)
* [x] `tk_sta_cyc` - Start cyclic handler
* [x] `tk_sta_tsk` - Start task
* [x] `tk_stp_alm` - Stop alarm handler
* [x] `tk_stp_cyc` - Stop cyclic handler
* [x] `tk_sus_tsk` - Transition other task to forced wait state
* [x] `tk_ter_tsk` - Force terminate other task
* [x] `tk_unl_mtx` - Unlock mutex
* [x] `tk_wai_flg` - Wait for event flag
* [x] `tk_wai_flg_u` - Wait for event flag (microsecond unit)
* [x] `tk_wai_sem` - Acquire semaphore resource
* [x] `tk_wai_sem_u` - Acquire semaphore resource (microsecond unit)
* [x] `tk_wai_tev` - Wait for task event
* [x] `tk_wai_tev_u` - Wait for task event (microsecond unit)
* [x] `tk_wup_tsk` - Wake up other task

## μT-Kernel/DS API

The kernel declares these APIs in `<tk/dbgspt.h>`.
`TK_SUPPORT_DBGSPT` is true because the kernel provides all 48, as the specification
supports each call only when the profile item is true (see the
[conformance review](spec-conformance-review.md#debugger-support)).
`td_lst_ssy` and `td_ref_ssy` are provided although the specification also ties
them to `TK_SUPPORT_SUBSYSTEM`, which is false.

* [x] `td_flg_que` - Reference event flag wait queue
* [x] `td_get_otm` - Reference system operating time
* [x] `td_get_otm_u` - Reference system operating time (microsecond unit)
* [x] `td_get_reg` - Reference task register
* [x] `td_get_tim` - Reference system time (TRON expression)
* [x] `td_get_tim_u` - Reference system time (TRON expression, microsecond unit)
* [x] `td_get_utc` - Reference system time
* [x] `td_get_utc_u` - Reference system time (microsecond unit)
* [x] `td_hok_dsp` - Define task dispatch hook routine
* [x] `td_hok_int` - Define interrupt handler hook routine
* [x] `td_hok_svc` - Define system call/extended SVC hook routine
* [x] `td_lst_alm` - Reference alarm handler ID list
* [x] `td_lst_cyc` - Reference cyclic handler ID list
* [x] `td_lst_flg` - Reference event flag ID list
* [x] `td_lst_mbf` - Reference message buffer ID list
* [x] `td_lst_mbx` - Reference mailbox ID list
* [x] `td_lst_mpf` - Reference fixed-size memory pool ID list
* [x] `td_lst_mpl` - Reference variable-size memory pool ID list
* [x] `td_lst_mtx` - Reference mutex ID list
* [x] `td_lst_sem` - Reference semaphore ID list
* [x] `td_lst_ssy` - Reference subsystem ID list
* [x] `td_lst_tsk` - Reference task ID list
* [x] `td_mbx_que` - Reference mailbox wait queue
* [x] `td_mpf_que` - Reference fixed-size memory pool wait queue
* [x] `td_mpl_que` - Reference variable-size memory pool wait queue
* [x] `td_mtx_que` - Reference mutex wait queue
* [x] `td_rdy_que` - Reference task priority queue
* [x] `td_ref_alm` - Reference alarm handler state
* [x] `td_ref_alm_u` - Reference alarm handler state (microsecond unit)
* [x] `td_ref_cyc` - Reference cyclic handler state
* [x] `td_ref_cyc_u` - Reference cyclic handler state (microsecond unit)
* [x] `td_ref_dsname` - Reference DS object name
* [x] `td_ref_flg` - Reference event flag state
* [x] `td_ref_mbf` - Reference message buffer state
* [x] `td_ref_mbx` - Reference mailbox state
* [x] `td_ref_mpf` - Reference fixed-size memory pool state
* [x] `td_ref_mpl` - Reference variable-size memory pool state
* [x] `td_ref_mtx` - Reference mutex state
* [x] `td_ref_sem` - Reference semaphore state
* [x] `td_ref_ssy` - Reference subsystem definition information
* [x] `td_ref_sys` - Reference system state
* [x] `td_ref_tex` - Reference task exception state
* [x] `td_ref_tsk` - Reference task state
* [x] `td_rmbf_que` - Reference message buffer receive wait queue
* [x] `td_sem_que` - Reference semaphore wait queue
* [x] `td_set_dsname` - Set DS object name
* [x] `td_set_reg` - Set task register
* [x] `td_smbf_que` - Reference message buffer send wait queue

## μT-Kernel/SM API

* [ ] `abortfn` - Abort function
* [x] `CheckInt` - Check interrupt occurrence
* [x] `ClearInt` - Clear interrupt occurrence
* [ ] `closefn` - Close function
* [x] `ControlCache` - Control cache
* [x] `CreateLock` - Create fast lock
* [x] `CreateMLock` - Create fast multi-lock
* [ ] `DefinePhysicalTimerHandler` - Define physical timer handler
* [x] `DeleteLock` - Delete fast lock
* [x] `DeleteMLock` - Delete fast multi-lock
* [x] `DI` - Disable external interrupt
* [x] `DisableInt` - Disable interrupt
* [x] `EI` - Enable external interrupt
* [x] `EnableInt` - Enable interrupt
* [x] `EndOfInt` - Issue EOI to interrupt controller
* [ ] `eventfn` - Event function
* [ ] `execfn` - Start processing function
* [ ] `GetCpuIntLevel` - Get CPU internal interrupt mask level
* [x] `GetCtrlIntLevel` - Get interrupt controller internal interrupt mask level
* [ ] `GetPhysicalTimerConfig` - Get physical timer configuration information
* [ ] `GetPhysicalTimerCount` - Get physical timer count value
* [x] `in_b` - Read I/O port (byte)
* [x] `in_d` - Read I/O port (double word)
* [x] `in_h` - Read I/O port (half word)
* [x] `in_w` - Read I/O port (word)
* [x] `isDI` - Get external interrupt disable state
* [x] `Kcalloc` - Allocate and clear memory
* [x] `Kfree` - Free memory
* [x] `Kmalloc` - Allocate memory
* [x] `Krealloc` - Reallocate memory
* [x] `Lock` - Lock fast lock
* [x] `low_pow` - Transition system to low power mode
* [x] `MLock` - Lock fast multi-lock
* [x] `MLockTmo` - Lock fast multi-lock (with timeout)
* [x] `MLockTmo_u` - Lock fast multi-lock (with timeout, microsecond unit)
* [x] `MUnlock` - Unlock fast multi-lock
* [x] `off_pow` - Transition system to suspend state
* [ ] `openfn` - Open function
* [x] `out_b` - Write I/O port (byte)
* [x] `out_d` - Write I/O port (double word)
* [x] `out_h` - Write I/O port (half word)
* [x] `out_w` - Write I/O port (word)
* [x] `SetCacheMode` - Set cache mode
* [ ] `SetCpuIntLevel` - Set CPU internal interrupt mask level
* [x] `SetCtrlIntLevel` - Set interrupt controller internal interrupt mask level
* [ ] `SetIntMode` - Set interrupt mode
* [x] `SetOBJNAME` - Set object name
* [ ] `StartPhysicalTimer` - Start physical timer
* [ ] `StopPhysicalTimer` - Stop physical timer
* [x] `tk_cls_dev` - Close device
* [x] `tk_def_dev` - Register device
* [x] `tk_evt_dev` - Send driver request event to device
* [x] `tk_get_cfn` - Get numeric array from system configuration information
* [x] `tk_get_cfs` - Get string from system configuration information
* [x] `tk_get_dev` - Get device name
* [x] `tk_lst_dev` - Get list of registered devices
* [x] `tk_opn_dev` - Open device
* [x] `tk_oref_dev` - Get device information
* [x] `tk_rea_dev` - Start reading device
* [x] `tk_rea_dev_du` - Start reading device (64-bit microsecond unit)
* [x] `tk_ref_dev` - Get device information
* [x] `tk_ref_idv` - Get initial device information
* [x] `tk_srea_dev` - Synchronous read device
* [x] `tk_srea_dev_d` - Synchronous read device (64-bit)
* [x] `tk_sus_dev` - Suspend device
* [x] `tk_swri_dev` - Synchronous write device
* [x] `tk_swri_dev_d` - Synchronous write device (64-bit)
* [x] `tk_wai_dev` - Wait for device request completion
* [x] `tk_wai_dev_u` - Wait for device request completion (microsecond unit)
* [x] `tk_wri_dev` - Start writing device
* [x] `tk_wri_dev_du` - Start writing device (64-bit microsecond unit)
* [x] `Unlock` - Unlock fast lock
* [ ] `waitfn` - Wait for completion function
* [x] `WaitNsec` - Micro wait (nanoseconds)
* [x] `WaitUsec` - Micro wait (microseconds)

## Message buffer creation and deletion

`tk_cre_mbf` requires `TA_USERBUF` and accepts `TA_TFIFO` or `TA_TPRI`, and
`TA_NODISWAI` (see [disabling waits](#disabling-waits)).
Omitting `TA_USERBUF` returns `E_NOSPT`. The caller owns the storage and must
keep it valid until `tk_del_mbf` succeeds. For positive `bufsz`, `bufptr`
must point to storage of at least `bufsz` bytes. The address has no alignment
requirement. A zero `bufsz` is valid and ignores `bufptr`. `maxmsz` must be
positive and may exceed `bufsz`.

Creation and deletion are task-context operations and preserve the caller's
interrupt state. They leave the caller's storage untouched. Creation starts the
ring empty, so a buffer created again over the same storage holds none of the
messages of a deleted one.

## Message buffer send and receive

`tk_snd_mbf` copies a message into the ring buffer at `bufptr`, and
`tk_rcv_mbf` copies the oldest message out and returns its size. Messages are
received in the order they were sent. Each message takes 4 bytes for its size
and `msgsz` bytes for its body, with no padding, so a message fits when the
free space is at least `4 + msgsz` bytes. A ring of `bufsz` bytes therefore
holds no message of more than `bufsz - 4` bytes. Such a message, which
`tk_cre_mbf` accepts when `maxmsz` allows it, never fits. The kernel copies
bytes one at a time, so neither `bufptr` nor `msg` need be aligned. The ring
wraps at its end, and a message may be split across the end. `tk_rcv_mbf`
writes only the bytes of the message, so `msg` must hold `maxmsz` bytes.

Both are wait calls (see
[context rules for wait calls](behavior.md#context-rules-for-wait-calls)): from
an ISR, from a task with interrupts disabled, or with no current task they
return `E_CTX`, even for `TMO_POL`. A task that banned `TTW_SMBF` or `TTW_RMBF`
with `tk_dis_wai` gets `E_DISWAI` after the checks of the arguments, the context
and the buffer, even when the call could finish at once, unless the buffer was
made with `TA_NODISWAI` (see [disabling waits](#disabling-waits)).

A receive that finds no message, in the ring or from a waiting sender (see
below), returns `E_TMOUT` for `TMO_POL`; with any other `tmout` the task waits.
Receivers wait in the order they began, under `TA_TPRI` too, which orders
senders only. A send to a buffer with a waiting receiver copies the message
straight into the first receiver's `msg`, not through the ring, and succeeds
even for `TMO_POL`. That is how a ring of size 0 passes a message, and how a
message larger than the ring passes. A receive wait ends with `E_TMOUT` when
`tmout` runs out, `E_RLWAI` after `tk_rel_wai`, `E_DISWAI` after `tk_dis_wai`,
and `E_DLT` when the buffer is deleted; then nothing is written to `msg`.

With no receiver waiting, a send goes into the ring at once only when it fits
and no sender waits before it: none waits, or the buffer is `TA_TPRI` and the
send has a higher priority than the first sender. Otherwise it returns
`E_TMOUT` for `TMO_POL`, changing nothing, and with any other `tmout` the task
waits. Senders wait in the order they began under `TA_TFIFO`, and under
`TA_TPRI` by priority, then in the order they began. `msg` must stay valid
while the sender waits: the kernel copies it when the message goes on, not
when the send begins.

A receive sends the messages of the waiting senders into the ring, first sender
first, as long as they fit, and stops at the first that does not: a later,
shorter message does not go ahead of it. A receive that finds the ring empty
while a sender waits takes the message straight from the first sender, and
succeeds even for `TMO_POL`. That is how a ring of size 0 passes a message when
the send comes first, and how a message larger than the ring passes then. A
send wait ends with `E_TMOUT` when `tmout` runs out, `E_RLWAI` after
`tk_rel_wai`, `E_DISWAI` after `tk_dis_wai`, and `E_DLT` when the buffer is
deleted; then the message is not sent. A call that needs no wait succeeds
whatever its `tmout`, unless the caller banned the wait with `tk_dis_wai`.

When the first sender leaves its wait without its message sent (`E_TMOUT`,
`E_RLWAI` or `E_DISWAI`, or because `tk_ter_tsk` ends the task), the messages of
the senders behind it go into the ring at once, in the same way: first sender
first, while they fit. A time-out does this in the
timer interrupt, and `tk_rel_wai` from a handler in that handler, so their
time grows with the bytes sent (see
[mbf-di-budget.md](../developer/notes/mbf-di-budget.md) and
[timer-delay-budget.md](../developer/notes/timer-delay-budget.md)). A sender
that leaves from behind the first sends nothing, as the first one still does
not fit, and neither does a delete.

## Message buffer state

`tk_ref_mbf` returns the state of a message buffer in a `T_RMBF` packet:

* `exinf` and `maxmsz`, as given to `tk_cre_mbf`.
* `wtsk`, the first task waiting to receive, and `stsk`, the first task
  waiting to send, or 0 when none waits. Under `TA_TPRI` the first sender is
  the one of the highest priority, and the first receiver is still the one
  that began first.
* `msgsz`, the size of the message the next receive takes: the oldest message
  in the ring, or, when the ring is empty, the message of the first waiting
  sender, which the receive takes straight from that sender. That is how a
  ring of size 0 reports the message waiting to be passed, and so does a ring
  too small for the message. With neither, `msgsz` is 0. While a task waits to
  receive, the ring is empty and no task waits to send, so `msgsz` is 0
  whenever `wtsk` is not.
* `frbufsz`, the free bytes of the ring, in which each message takes 4 bytes
  for its size and its body. It is 0 for a ring of size 0.

When the ring is empty and a sender is waiting, this kernel reports the
directly receivable message size. The specification describes `msgsz` as 0
when the message queue is empty. See [tk_ref_mbf in the specification](https://tron-forum.github.io/mtk3_spec_jp/extended_synchronization_and_communication_functions.html#tk_ref_mbf).

`tk_ref_mbf` is not a wait call. A task may call it with interrupts disabled,
which stay disabled, and so may the start-up code before the first task; in an
ISR it returns `E_CTX`. It returns `E_PAR` for a NULL packet, and writes
nothing into the packet when it refuses.

With `tk_ref_mbf`, the kernel provides all five message buffer APIs:
`tk_cre_mbf`, `tk_del_mbf`, `tk_snd_mbf`, `tk_rcv_mbf` and `tk_ref_mbf`. The
microsecond forms `tk_snd_mbf_u` and `tk_rcv_mbf_u` are provided too (see
[microsecond calls](#microsecond-calls)).

## Mutexes

The kernel provides all five mutex APIs, `tk_cre_mtx`, `tk_del_mtx`,
`tk_loc_mtx`, `tk_unl_mtx` and `tk_ref_mtx`; the microsecond form
`tk_loc_mtx_u` is provided too (see [microsecond calls](#microsecond-calls)).
`tk_cre_mtx` accepts the four protocols of the
specification, `TA_TFIFO`, `TA_TPRI`, `TA_INHERIT` and `TA_CEILING`, accepts
`TA_NODISWAI` (see [disabling waits](#disabling-waits)) and returns `E_RSATR`
for `TA_DSNAME`. `TA_CEILING` and `TA_INHERIT` change the priority of the
holder by the strict rule of the specification (see
[locking and unlocking mutexes](behavior.md#locking-and-unlocking-mutexes)).
The kernel has `CFN_MAX_MTXID` (4) mutexes.

## Fixed-size memory pools

The kernel provides all five fixed-size memory pool APIs, `tk_cre_mpf`,
`tk_del_mpf`, `tk_get_mpf`, `tk_rel_mpf` and `tk_ref_mpf`; the microsecond form
`tk_get_mpf_u` is provided too (see [microsecond calls](#microsecond-calls)).
`tk_cre_mpf` requires `TA_USERBUF` and returns
`E_NOSPT` without it, because automatic buffer allocation is unavailable. It
accepts `TA_TFIFO`, `TA_TPRI`, `TA_NODISWAI` (see
[disabling waits](#disabling-waits)) and `TA_RNG0` to `TA_RNG3`, and returns
`E_RSATR` for `TA_DSNAME`. The caller owns the buffer and must keep it valid
until `tk_del_mpf` succeeds. `bufptr` and `blfsz` must be multiples of the size
of a pointer. `tk_get_mpf` is a wait call (see
[context rules for wait calls](behavior.md#context-rules-for-wait-calls)). The
rules are in
[creating, deleting and referring to pools](behavior.md#creating-deleting-and-referring-to-fixed-size-memory-pools)
and in
[getting and releasing blocks](behavior.md#getting-and-releasing-fixed-size-memory-blocks).
The kernel has `CFN_MAX_MPFID` (8) pools.

## Variable-size memory pools

The kernel provides all five variable-size memory pool APIs, `tk_cre_mpl`,
`tk_del_mpl`, `tk_get_mpl`, `tk_rel_mpl` and `tk_ref_mpl`; the microsecond form
`tk_get_mpl_u` is provided too (see [microsecond calls](#microsecond-calls)).
`tk_cre_mpl` requires `TA_USERBUF` and returns
`E_NOSPT` without it, because automatic buffer allocation is unavailable. It
accepts `TA_TFIFO`, `TA_TPRI`, `TA_NODISWAI` (see
[disabling waits](#disabling-waits)) and `TA_RNG0` to `TA_RNG3`, and returns
`E_RSATR` for `TA_DSNAME`. The caller owns the buffer and must keep it valid
until `tk_del_mpl` succeeds. `mplsz` and `bufptr` must be multiples of 8, and
the pool keeps a header of 8 bytes in the buffer in front of each block, so a
pool of `mplsz` bytes holds a block of `mplsz - 8` bytes at most. `tk_get_mpl`
is a wait call (see
[context rules for wait calls](behavior.md#context-rules-for-wait-calls)), and
the first waiter has the first claim on memory. The rules are in
[creating, deleting and referring to pools](behavior.md#creating-deleting-and-referring-to-variable-size-memory-pools)
and in
[getting and releasing blocks](behavior.md#getting-and-releasing-variable-size-memory-blocks).
The calls walk the areas of the pool with interrupts disabled. The kernel has
`CFN_MAX_MPLID` (4) pools.

## Disabling waits

The kernel provides both wait-disabling APIs, `tk_dis_wai` and `tk_ena_wai`,
and `TK_SUPPORT_DISWAI` is true. A task that banned a wait factor gets
`E_DISWAI` from the wait call of that factor, and a task that already waits for
it leaves the wait with `E_DISWAI`. `tk_cre_sem`, `tk_cre_flg`, `tk_cre_mbx`,
`tk_cre_mtx`, `tk_cre_mbf`, `tk_cre_mpf` and `tk_cre_mpl` accept `TA_NODISWAI`,
which exempts the object, and `tk_ref_tsk` reports `TTS_NODISWAI` for a task
that waits for such an object. The kernel has no extended SVC, so `TTX_SVC` is
kept in `waitmask` and does nothing else. The rules are in
[disabling waits](behavior.md#disabling-waits-with-tk_dis_wai).

## Task events

The kernel provides the task event APIs `tk_sig_tev` and `tk_wai_tev`, and
`TK_SUPPORT_TASKEVENT` is true. `tk_ref_tsk` reports the events that have
occurred in `tskevent`. The microsecond form `tk_wai_tev_u` is provided too (see
[microsecond calls](#microsecond-calls)). The rules are in
[task events](behavior.md#task-events).

## Task exceptions

The kernel provides the six task exception APIs `tk_def_tex`, `tk_ena_tex`,
`tk_dis_tex`, `tk_ras_tex`, `tk_end_tex` and `tk_ref_tex`, and
`TK_SUPPORT_TASKEXCEPTION` is true. `tk_ref_tsk` reports the enabled exceptions
in `texmask`. A task made with `TA_RNG0` cannot have a handler (`E_OBJ`), and a
task with a handler needs more stack than one without. The debugger support API
`td_ref_tex` is provided. The rules are in
[task exceptions](behavior.md#task-exceptions) and
[task stacks](behavior.md#task-stacks).

## Subsystems

The kernel provides the three subsystem APIs `tk_def_ssy`, `tk_ref_ssy` and
`tk_evt_ssy`, outside the service profile: `TK_SUPPORT_SUBSYSTEM` and
`TK_SUPPORT_SSYEVENT` are false, because the specification makes a subsystem's
extended SVC handler take the requests of applications, and the kernel has no
entry through which an application could call one.
A subsystem ID is 1 to `CFN_MAX_SSYID` (16) and a subsystem priority is 1 to
`CFN_MAX_SSYPRI` (16). The kernel keeps the `svchdr` and `breakfn` of a
definition and never calls them. The debugger
support APIs `td_lst_ssy` and `td_ref_ssy` are provided. The rules are in
[subsystems](behavior.md#subsystems).

## Microsecond calls

The kernel provides the 20 microsecond forms of the OS calls, and
`TK_SUPPORT_USEC` is true: `tk_slp_tsk_u`, `tk_dly_tsk_u`, `tk_wai_sem_u`,
`tk_wai_flg_u`, `tk_wai_tev_u`, `tk_rcv_mbx_u`, `tk_snd_mbf_u`, `tk_rcv_mbf_u`,
`tk_loc_mtx_u`, `tk_get_mpf_u`, `tk_get_mpl_u`, `tk_set_utc_u`, `tk_get_utc_u`,
`tk_set_tim_u`, `tk_get_tim_u`, `tk_get_otm_u`, `tk_cre_cyc_u`, `tk_ref_cyc_u`,
`tk_sta_alm_u` and `tk_ref_alm_u`. `TMO_U` and `SYSTIM_U` are signed 64-bit
counts and `RELTIM_U` is an unsigned one, all of microseconds. Except for the
points below, each call does what its millisecond form does, with the same
errors in the same order. The rules are in
[microsecond calls](behavior.md#microsecond-calls), and the differences from
the specification in the
[conformance review](spec-conformance-review.md#differences).

The kernel tick stays 10 ms, so no call has a finer resolution than a tick:

* Wait calls round positive limits up to ticks and add one tick, preserving
  the full microsecond range. A `tmout_u` below `TMO_FEVR` is `E_PAR`.
* `tk_get_utc_u`, `tk_get_tim_u` and `tk_get_otm_u` return the clock in
  microseconds as of the last tick, and write the nanoseconds since that tick
  to `ofs`, which may be NULL. `tk_set_utc_u` and `tk_set_tim_u` keep the part
  of the time below one millisecond, which only the microsecond calls read.
  The UTC clock and the operating time stop at 2^63 − 1 µs and the TRON time
  stops with the UTC clock; the millisecond clock goes on.
* `tk_cre_cyc_u` takes a `cyctim_u` of 1000 µs to 2^63 − 1 µs and a `cycphs_u`
  of 0 to 2^63 − 1 µs, and `tk_ref_cyc_u` and `tk_ref_alm_u` report the time
  left in microseconds. Handlers are still called at a tick.

## TSK_SELF

`<tk/tkernel.h>` defines `TSK_SELF` as 0. Only APIs that explicitly support
the alias can use it to identify the calling task. Only `tk_ref_tsk`,
`tk_chg_pri`, `tk_can_wup`, `tk_dis_wai`, `tk_ena_wai`, `tk_sig_tev`,
`td_ref_tsk`, `td_ref_tex` and the five task exception calls with a task ID
(`tk_def_tex`, `tk_ena_tex`, `tk_dis_tex`, `tk_ras_tex` and `tk_ref_tex`) among
the APIs provided by tsukumo-core accept the alias.
Semaphore, event flag, mailbox, message buffer, mutex and memory pool IDs of 0
return `E_ID`.

| API | Provided | `TSK_SELF` (0) |
| --- | --- | --- |
| `tk_ref_tsk`, `tk_chg_pri`, `tk_can_wup`, `tk_dis_wai`, `tk_ena_wai`, `tk_sig_tev` | yes | Accepted from a task, with interrupts enabled or disabled: 0 names the calling task. From an ISR, or before the first task, 0 returns `E_ID`. `tk_chg_pri` from an ISR returns `E_ID` for an ID out of range, `E_PAR` for a priority out of range, and `E_CTX` for any other call. `tk_can_wup`, `tk_dis_wai` and `tk_ena_wai` return `E_ID` and `E_CTX` the same way, and `tk_dis_wai` returns `E_PAR` for a `waitmask` with a bit that is no wait factor before it returns `E_CTX`. `tk_sig_tev` takes a real ID from an ISR as it does from a task, and returns `E_PAR` for an event number outside 1 to 8 after the ID check. |
| `tk_get_reg`, `tk_set_reg` | yes | The specification does not define `TSK_SELF` for them. From a task, 0 names the calling task and returns `E_OBJ`. From an ISR both calls return `E_CTX` first, whatever the ID; before the first task, 0 is an invalid ID and returns `E_ID`. Nothing changes in any case. |
| `td_ref_tsk`, `td_ref_tex` | yes | Accepted from a task, with interrupts enabled or disabled: 0 names the calling task. From an ISR, or before the first task, 0 returns `E_ID`, before the packet is checked. Unlike `tk_ref_tex`, `td_ref_tex` returns no `E_CTX` to an ISR. |
| `td_get_reg`, `td_set_reg` | yes | The specification does not allow `TSK_SELF`. From a task, 0 names the calling task and returns `E_OBJ`. From an ISR, or before the first task, 0 is an invalid ID and returns `E_ID`: these calls do not return `E_CTX` to an ISR. Nothing changes in any case. |
| `tk_def_tex`, `tk_ena_tex`, `tk_dis_tex`, `tk_ref_tex`, `tk_ras_tex` | yes | Accepted from a task: 0 names the calling task. From an ISR, or before the first task, 0 returns `E_ID`. From an ISR, a real ID returns `E_CTX` after the checks of `texatr`, the packet and the code that come first in each call. `tk_ras_tex` also returns `E_CTX` for a real ID before the first task, and for a task with interrupts or dispatch disabled. |
| `tk_sta_tsk`, `tk_wup_tsk`, `tk_rel_wai`, `tk_del_tsk`, `tk_ter_tsk`, `tk_sus_tsk`, `tk_rsm_tsk`, `tk_frsm_tsk` | yes | The specification does not define `TSK_SELF` for them. From a task, with interrupts enabled or disabled, 0 names the calling task, which none of them may act on, and returns `E_OBJ`, as the reference implementation does. From an ISR, or before the first task, 0 is an invalid ID and returns `E_ID`. Nothing changes in either case. |

When a running task calls `tk_wup_tsk`, `tk_rel_wai`, `tk_del_tsk`,
`tk_ter_tsk`, `tk_sus_tsk`, `tk_rsm_tsk` or `tk_frsm_tsk` with its own real ID,
the call returns `E_OBJ`. An ISR can use the interrupted task's real ID subject
to each API's usual target state and context requirements; `tk_del_tsk`,
`tk_ter_tsk`, `tk_rsm_tsk` and `tk_frsm_tsk` return `E_CTX` there.

The rules for adding an API that accepts `TSK_SELF` are in
[CONTRIBUTING.md](../../CONTRIBUTING.md#apis-that-accept-tsk_self).
