# μT-Kernel 3.0 API support status

Use this page to see whether tsukumo-core provides a μT-Kernel 3.0 API before
you call it. A checked box (`[x]`) means that the kernel provides the API; an
empty box (`[ ]`) means that it does not. The public header is
`<tk/tkernel.h>`, and `<tk/dbgspt.h>` for μT-Kernel/DS.

The specification has three parts: μT-Kernel/OS (the kernel functions such as
tasks, synchronization and time), μT-Kernel/DS (debugger support) and
μT-Kernel/SM (system-level services such as interrupt control, I/O port access,
memory allocation and device management).

| Part                             | Provided | Listed | Not provided                                                                                                       |
| -------------------------------- | -------- | ------ | ------------------------------------------------------------------------------------------------------------------ |
| [μT-Kernel/OS](#μt-kernelos-api) | 113      | 113    | None                                                                                                               |
| [μT-Kernel/DS](#μt-kernelds-api) | 48       | 48     | None                                                                                                               |
| [μT-Kernel/SM](#μt-kernelsm-api) | 66       | 75     | `SetCpuIntLevel`, `GetCpuIntLevel`, `SetIntMode`; `openfn`, `closefn`, `execfn`, `waitfn`, `abortfn` and `eventfn` |
| Total                            | 227      | 236    | 9                                                                                                                  |

Before you use an API from the list, check its
[limits and conditions](#limits-and-conditions) and, if you pass task ID 0, the
rules on [TSK_SELF](#tsk_self). [Kernel behavior](behavior.md) describes what
each call does.

The [specification review](spec-conformance-review.md) checks all 227 provided
APIs against the official
[μT-Kernel 3.0 specification Ver.3.00.01](https://tron-forum.github.io/mtk3_spec_jp/index.html)
and records the differences, the implementation choices and the gaps in the
evidence.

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
* [x] `tk_get_cpr` - Get coprocessor register (only in a kernel built with
  `TKERNEL_SUPPORT_FPU`)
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
* [x] `tk_set_cpr` - Set coprocessor register (only in a kernel built with
  `TKERNEL_SUPPORT_FPU`)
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

The kernel declares these APIs in `<tk/dbgspt.h>`. The specification supports
each call only when the profile item `TK_SUPPORT_DBGSPT` is true. It is true,
because the kernel provides all 48 (see the
[specification review](spec-conformance-review.md#debugger-support)).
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
* [x] `DefinePhysicalTimerHandler` - Define physical timer handler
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
* [x] `GetPhysicalTimerConfig` - Get physical timer configuration information
* [x] `GetPhysicalTimerCount` - Get physical timer count value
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
* [x] `StartPhysicalTimer` - Start physical timer
* [x] `StopPhysicalTimer` - Stop physical timer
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

## Limits and conditions

`TK_SUPPORT_AUTOBUF` is false: the kernel does not allocate the stack of a task
or the buffer of an object. `tk_cre_tsk`, `tk_cre_mbf`, `tk_cre_mpf` and
`tk_cre_mpl` therefore need `TA_USERBUF` and return `E_NOSPT` without it. The
caller owns the storage and must keep it valid until the object is deleted.

`TA_NODISWAI`, which exempts an object from `tk_dis_wai`, is accepted by
`tk_cre_sem`, `tk_cre_flg`, `tk_cre_mbx`, `tk_cre_mtx`, `tk_cre_mbf`,
`tk_cre_mpf` and `tk_cre_mpl`. The create calls of tasks, of these objects and
of cyclic and alarm handlers accept `TA_DSNAME` when `TKM_USE_DSNAME` is 1. With
the default of 0 they refuse it with `E_RSATR`.

The list and the counts on this page are for a board with an interrupt
controller. The Raspberry Pi Pico 2 W (`boards/pico2w`) provides all nine
interrupt management calls: `tk_def_int`, `tk_ret_int`, `EnableInt`,
`DisableInt`, `CheckInt`, `ClearInt`, `EndOfInt`, `SetCtrlIntLevel` and
`GetCtrlIntLevel`. Its `ClearInt` does not clear the request of a device, and
its `EndOfInt` does nothing (see [Interrupts on
Xh3irq](interrupts.md#interrupts-on-xh3irq)). A board without an interrupt
controller has none of the nine. See [Boards without a
PLIC](interrupts.md#boards-without-a-plic).

| Feature                                                                                                              | Service profile and limits                                                                                                                                                              | Conditions                                                                                                                                                                                                                                                                                                        |
| -------------------------------------------------------------------------------------------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| [Tasks](behavior/tasks.md#task-stacks)                                                                               |                                                                                                                                                                                         | `TA_USERSTACK` returns `E_NOSPT` and `TA_SSTKSZ` returns `E_RSATR`.                                                                                                                                                                                                                                               |
| [Message buffers](behavior/message-buffers.md)                                                                       |                                                                                                                                                                                         | `bufsz` may be 0.                                                                                                                                                                                                                                                                                                 |
| [Mutexes](behavior/mutexes.md)                                                                                       | `CFN_MAX_MTXID` (4)                                                                                                                                                                     | `tk_cre_mtx` accepts the four protocols `TA_TFIFO`, `TA_TPRI`, `TA_INHERIT` and `TA_CEILING`. The last two change the priority of the holder by the strict rule of the specification.                                                                                                                             |
| [Fixed-size memory pools](behavior/memory-pools.md#creating-deleting-and-referring-to-fixed-size-memory-pools)       | `CFN_MAX_MPFID` (8)                                                                                                                                                                     | `bufptr` and `blfsz` must be multiples of the size of a pointer.                                                                                                                                                                                                                                                  |
| [Variable-size memory pools](behavior/memory-pools.md#creating-deleting-and-referring-to-variable-size-memory-pools) | `CFN_MAX_MPLID` (4)                                                                                                                                                                     | `mplsz` and `bufptr` must be multiples of 8. The first waiter has the first claim on memory. `TKM_MPL_ALLOCATOR` selects how the pools find free memory. With the default, a pool of `mplsz` bytes holds a block of `mplsz - 8` bytes at most, and the calls walk the areas of the pool with interrupts disabled. |
| [Disabling waits](behavior/tasks.md#disabling-waits-with-tk_dis_wai)                                                 | `TK_SUPPORT_DISWAI` is true                                                                                                                                                             | The kernel has no extended SVC, so `TTX_SVC` is kept in `waitmask` and does nothing else.                                                                                                                                                                                                                         |
| [Task events](behavior/task-events.md)                                                                               | `TK_SUPPORT_TASKEVENT` is true                                                                                                                                                          |                                                                                                                                                                                                                                                                                                                   |
| [Task exceptions](behavior/task-exceptions.md)                                                                       | `TK_SUPPORT_TASKEXCEPTION` is true                                                                                                                                                      | A task made with `TA_RNG0` cannot have a handler (`E_OBJ`). A task with a handler needs [more stack](behavior/tasks.md#task-stacks) than one without.                                                                                                                                                             |
| [Subsystems](behavior/subsystems.md)                                                                                 | `TK_SUPPORT_SUBSYSTEM` and `TK_SUPPORT_SSYEVENT` are false; `CFN_MAX_SSYID` (16), `CFN_MAX_SSYPRI` (16)                                                                                 | The kernel provides `tk_def_ssy`, `tk_ref_ssy` and `tk_evt_ssy` outside the service profile. It keeps the `svchdr` and `breakfn` of a definition and never calls them.                                                                                                                                            |
| [Physical timers](behavior/physical-timers.md)                                                                       | `TK_SUPPORT_PTIMER` is true and `TK_MAX_PTIMER` is 1 on `qemu-virt` and 4 on `pico2w`; without an interrupt controller they are false and 0; `TKM_PTIMER_COUNT`, `TKM_PTIMER_LEVEL` (1) | The application prepares the timer hardware of the Pico 2 W.                                                                                                                                                                                                                                                      |
| [DS object names](behavior/debugger-support.md#td_ref_dsname-and-td_set_dsname)                                      | `TK_SUPPORT_DSNAME` is the value of `TKM_USE_DSNAME` (0)                                                                                                                                | With `TKM_USE_DSNAME` set to 0, `td_ref_dsname` and `td_set_dsname` return `E_NOSPT`.                                                                                                                                                                                                                             |
| [Microsecond calls](#microsecond-calls)                                                                              | `TK_SUPPORT_USEC` is true                                                                                                                                                               | The tick stays 10 ms.                                                                                                                                                                                                                                                                                             |

## Microsecond calls

The kernel provides the 20 microsecond forms of the OS calls:

* Wait calls: `tk_slp_tsk_u`, `tk_dly_tsk_u`, `tk_wai_sem_u`, `tk_wai_flg_u`,
  `tk_wai_tev_u`, `tk_rcv_mbx_u`, `tk_snd_mbf_u`, `tk_rcv_mbf_u`,
  `tk_loc_mtx_u`, `tk_get_mpf_u` and `tk_get_mpl_u`.
* Clock calls: `tk_set_utc_u`, `tk_get_utc_u`, `tk_set_tim_u`, `tk_get_tim_u`
  and `tk_get_otm_u`.
* Handler calls: `tk_cre_cyc_u`, `tk_ref_cyc_u`, `tk_sta_alm_u` and
  `tk_ref_alm_u`.

`TMO_U` and `SYSTIM_U` are signed 64-bit counts and `RELTIM_U` is an unsigned
one, all of microseconds. The kernel tick stays 10 ms, so no call has a finer
resolution than a tick, and handlers are still called at a tick.

Each call otherwise does what its millisecond form does, with the same errors in
the same order.
[Microsecond calls](behavior/system-time.md#microsecond-calls) gives the rounding
of time limits, the range of each clock and of each handler time, and the
offset `ofs`. [Implementation choices](spec-conformance-choices.md#microsecond-calls)
gives the choices of the kernel with their basis in the specification.

## TSK_SELF

`<tk/tkernel.h>` defines `TSK_SELF` as 0. An API that accepts it takes 0 as the
ID of the calling task. No task is the caller in an ISR or before the first
task, so every API below that returns `E_ID` for 0 there treats it as an
invalid ID. Semaphore, event flag, mailbox, message buffer, mutex and memory
pool IDs of 0 return `E_ID`.

These APIs accept `TSK_SELF` from a task:

| API                                                                  | 0 from a task                                         | 0 from an ISR or before the first task | A real ID from an ISR                                                                                                                                                                                                    |
| -------------------------------------------------------------------- | ----------------------------------------------------- | -------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| `tk_ref_tsk`                                                         | The calling task, with interrupts enabled or disabled | `E_ID`                                 | Accepted                                                                                                                                                                                                                 |
| `tk_sig_tev`                                                         | The calling task, with interrupts enabled or disabled | `E_ID`                                 | Accepted. An event number outside 1 to 8 is `E_PAR`, checked after the ID.                                                                                                                                               |
| `tk_chg_pri`                                                         | The calling task, with interrupts enabled or disabled | `E_ID`                                 | `E_PAR` for a priority out of range, otherwise `E_CTX`                                                                                                                                                                   |
| `tk_dis_wai`                                                         | The calling task, with interrupts enabled or disabled | `E_ID`                                 | `E_PAR` for a `waitmask` with a bit that is no wait factor, otherwise `E_CTX`                                                                                                                                            |
| `tk_can_wup`, `tk_ena_wai`                                           | The calling task, with interrupts enabled or disabled | `E_ID`                                 | `E_CTX`                                                                                                                                                                                                                  |
| `td_ref_tsk`, `td_ref_tex`                                           | The calling task, with interrupts enabled or disabled | `E_ID`, before the packet is checked   | Accepted. Unlike `tk_ref_tex`, `td_ref_tex` returns no `E_CTX`.                                                                                                                                                          |
| `tk_def_tex`, `tk_ena_tex`, `tk_dis_tex`, `tk_ref_tex`, `tk_ras_tex` | The calling task                                      | `E_ID`                                 | `E_CTX`, after the checks of `texatr`, the packet and the code that come first in each call. `tk_ras_tex` also returns `E_CTX` for a real ID before the first task, and for a task with interrupts or dispatch disabled. |

These APIs do not accept it. A refusal changes nothing:

| API                                                                                                             | 0 from a task                                | 0 from an ISR                                       | 0 before the first task |
| --------------------------------------------------------------------------------------------------------------- | -------------------------------------------- | --------------------------------------------------- | ----------------------- |
| `tk_sta_tsk`, `tk_wup_tsk`, `tk_rel_wai`, `tk_del_tsk`, `tk_ter_tsk`, `tk_sus_tsk`, `tk_rsm_tsk`, `tk_frsm_tsk` | `E_OBJ`, with interrupts enabled or disabled | `E_ID`                                              | `E_ID`                  |
| `tk_get_reg`, `tk_set_reg`, `tk_get_cpr`, `tk_set_cpr`                                                          | `E_OBJ`                                      | `E_CTX`, whatever the ID                            | `E_ID`                  |
| `td_get_reg`, `td_set_reg`                                                                                      | `E_OBJ`                                      | `E_ID`; these calls do not return `E_CTX` to an ISR | `E_ID`                  |

The specification does not define `TSK_SELF` for the calls of the first two
rows, and does not allow it for `td_get_reg` and `td_set_reg`. From a task, 0
names the calling task, which none of these calls may act on. For the calls of
the first row the reference implementation returns `E_OBJ` too.

When a running task calls `tk_wup_tsk`, `tk_rel_wai`, `tk_del_tsk`,
`tk_ter_tsk`, `tk_sus_tsk`, `tk_rsm_tsk` or `tk_frsm_tsk` with its own real ID,
the call returns `E_OBJ`. An ISR can use the interrupted task's real ID subject
to each API's usual target state and context requirements; `tk_del_tsk`,
`tk_ter_tsk`, `tk_rsm_tsk` and `tk_frsm_tsk` return `E_CTX` there.

The rules for adding an API that accepts `TSK_SELF` are in
[CONTRIBUTING.md](../../CONTRIBUTING.md#apis-that-accept-tsk_self).
