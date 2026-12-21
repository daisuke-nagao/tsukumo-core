# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added

- Add the device registration calls `tk_def_dev` and `tk_ref_idv`, the device types and constants, and the table of
  `CFN_MAX_REGDEV` (8) registered devices, and give `TMaxRegDev` a value in `tk_get_cfn`. A registration, an update or a
  delete sends `TSEVT_DEVICE_REGIST` or `TSEVT_DEVICE_DELETE` to the subsystems, in the order of the changes of the
  table: a recursive lock keeps a second task waiting until the first one has told the subsystems, and the kernel
  releases the lock for a task that ends in an event function. See
  [device registration](docs/kernel/behavior.md#device-registration)
- Add the device information calls `tk_get_dev`, `tk_ref_dev`, `tk_oref_dev` and `tk_lst_dev`, and the packets `T_RDEV`
  and `T_LDEV`. A logical name is the physical name and the number of a subunit, and the ID of the subunit is the ID of
  the device plus the unit. The calls never wait, so they also work with interrupts or dispatch disabled. See
  [device information](docs/kernel/behavior.md#device-information)
- Add the device I/O calls `tk_opn_dev`, `tk_cls_dev`, `tk_rea_dev`, `tk_wri_dev`, `tk_srea_dev`, `tk_swri_dev`,
  `tk_wai_dev`, `tk_sus_dev` and `tk_evt_dev`, with `CFN_MAX_OPNDEV` (16) open devices and `CFN_MAX_REQDEV` (16)
  requests, and give `TMaxOpnDev` and `TMaxReqDev` a value in `tk_get_cfn`. A driver function runs in the calling task
  as its quasi-task part, `tk_cls_dev` aborts the tasks that are in the driver and waits until they have left, and a
  delete of a device that has an open descriptor is `E_BUSY`. A task exception does not end the requests of a task.
  A task that ends in `tk_opn_dev` or `tk_cls_dev` leaves no descriptor behind: the kernel frees it, unless the driver
  still holds the packet of one of its requests, which then stays with the descriptor and is never handed out again.
  `tk_sus_dev` makes `TK_SUPPORT_LOWPOWER` true, which the specification ties to it. See
  [device I/O](docs/kernel/behavior.md#device-io)
- Add the device I/O calls with a 64-bit start number or a time limit in microseconds: `tk_rea_dev_du`, `tk_wri_dev_du`,
  `tk_srea_dev_d`, `tk_swri_dev_d` and `tk_wai_dev_u`, and declare `TK_SUPPORT_LARGEDEV` true, so `tk_def_dev` accepts
  `TDA_DEV_D` and the driver functions of such a device get `T_DEVREQ_D`. A driver without `TDA_DEV_D` gets a start
  number that fits a W (`E_PAR` otherwise), and one without `TDA_TMO_U` gets the limit in whole ms, rounded up. An
  update that adds or removes `TDA_DEV_D` while the device is open is `E_BUSY`. See
  [device I/O](docs/kernel/behavior.md#device-io)
- Add the task register calls `tk_get_reg` and `tk_set_reg`, the packets `T_REGS`, `T_EIT` and `T_CREGS`, and declare
  `TK_SUPPORT_REGOPS` true. They read and write the registers that a task that is not running has saved: the general
  registers, the pc and the sp. A dormant task, a pc with bit 0 set and a sp other than the task's are refused.
  `tk_get_cpr` and `tk_set_cpr` are not provided: the target has no coprocessor. See
  [task registers](docs/kernel/behavior.md#task-registers)
- Add the debugger calls `td_get_reg` and `td_set_reg`, declared in the new header `<tk/dbgspt.h>`. They work as
  `tk_get_reg` and `tk_set_reg` do and are also callable from an ISR, where TSK_SELF is `E_ID` and the interrupted
  task is `E_OBJ`. See
  [debugger support](docs/kernel/behavior.md#debugger-support)
- Add the debugger calls `td_lst_tsk`, `td_lst_sem`, `td_lst_flg`, `td_lst_mbx`, `td_lst_mtx`, `td_lst_mbf`,
  `td_lst_mpf`, `td_lst_mpl`, `td_lst_cyc`, `td_lst_alm` and `td_lst_ssy`, which list the IDs of the objects that
  exist in ascending order. A NULL list with room for entries is `E_PAR`. See
  [debugger support](docs/kernel/behavior.md#debugger-support)
- Add the debugger calls `td_ref_tsk`, `td_ref_tex`, `td_ref_sem`, `td_ref_flg`, `td_ref_mbx`, `td_ref_mtx`,
  `td_ref_mbf`, `td_ref_mpf`, `td_ref_mpl`, `td_ref_cyc`, `td_ref_cyc_u`, `td_ref_alm`, `td_ref_alm_u`, `td_ref_sys` and
  `td_ref_ssy`, and the packet `TD_RTSK`. They give what the `tk_ref_` calls give and can also be called from an ISR,
  which `tk_ref_tex`, `tk_ref_mtx`, `tk_ref_mbf`, `tk_ref_mpf`, `tk_ref_mpl` and `tk_ref_ssy` refuse. `td_ref_tsk` adds
  the start address, the stack size and the end of the stack. See
  [debugger support](docs/kernel/behavior.md#debugger-support)
- Add the debugger calls `td_rdy_que`, `td_sem_que`, `td_flg_que`, `td_mbx_que`, `td_mtx_que`, `td_smbf_que`,
  `td_rmbf_que`, `td_mpf_que` and `td_mpl_que`, which list the tasks that wait for an object, from the head of its wait
  queue, and the tasks of one priority that can run. A NULL list with room for entries is `E_PAR`. See
  [debugger support](docs/kernel/behavior.md#debugger-support)
- Add the debugger calls `td_get_utc`, `td_get_utc_u`, `td_get_tim`, `td_get_tim_u`, `td_get_otm` and `td_get_otm_u`,
  which read the clocks of the `tk_get_` calls with the nanoseconds since the last tick edge, from an ISR and before
  the first task too. See [debugger support](docs/kernel/behavior.md#debugger-support)
- Add the debugger calls `td_ref_dsname` and `td_set_dsname`, which return `E_NOSPT` for every object because the
  kernel has no DS object names (`TK_SUPPORT_DSNAME` is false). See
  [DS object names](docs/kernel/behavior.md#td_ref_dsname-and-td_set_dsname)
- Add the debugger calls `td_hok_dsp` and `td_hok_int`, which set the routines that run when a task stops and
  another starts and before and after each `TA_HLNG` interrupt handler, and `td_hok_svc`, which sets the routines
  that run before and after each public `tk_` call except `tk_ret_int`. The kernel has no extended SVC entry. With
  these, all 48 μT-Kernel/DS calls exist and `TK_SUPPORT_DBGSPT` is true. A `leave` gets the pointer of `enter` only
  if no `td_hok_svc` call ran during the system call; otherwise it gets NULL, even when the pair is the same. The
  wrapper reads each pointer together with the generation under DI, so an interrupt cannot split them, and reads
  whether any routine is installed from one word. See
  [trace hooks](docs/kernel/behavior.md#td_hok_svc-td_hok_dsp-and-td_hok_int)
- Add the macro `SetOBJNAME`, which stores an object name of up to four characters in the `exinf` variable. A name of
  fewer than four characters ends with NUL and is not read past its end. It does not depend on `TK_SUPPORT_DSNAME`.
  See [object names](docs/kernel/behavior.md#object-names)
- Add the system memory allocation calls `Kmalloc`, `Kcalloc`, `Krealloc` and `Kfree`, and declare `TK_SUPPORT_MEMLIB`
  true. The memory is one area of `TKM_KMALLOC_SIZE` bytes (8192 by default) that a variable-size memory pool manages,
  so the first call takes one of the `CFN_MAX_MPLID` pools. The calls never wait, `Krealloc` frees the old block when
  it cannot make the new one, a smaller size gives the rest of the block back in place, and the kernel links the
  library only when the application calls it. See
  [system memory allocation](docs/kernel/behavior.md#system-memory-allocation)
- Add the fast lock and fast multi-lock calls `CreateLock`, `DeleteLock`, `Lock`, `Unlock`, `CreateMLock`,
  `DeleteMLock`, `MLock`, `MLockTmo`, `MLockTmo_u` and `MUnlock`. A lock that is free costs no kernel call. Each lock
  takes a semaphore or an event flag of the system, so a full table is `E_LIMIT`, and the kernel links the calls only
  when the application calls them. A task that `tk_ter_tsk` ends in a lock call that does not hold the lock, waiting or
  released and not yet run, leaves no count behind, so the lock stays usable. See
  [fast locks](docs/kernel/behavior.md#fast-locks)
- Add `tk_get_cfn` and `tk_get_cfs`, and declare `TK_SUPPORT_SYSCONF` true. They read a constant table: the product
  name `TSysName`, the number of each kind of object (`TMax*Id`), `TMaxSsyPri`, `TMaxRegDev` and the tick
  `TTimPeriod`. `TSysStkSz`, `TSVCLimit` and `TDEvtMbfSz` are not defined and return
  `E_NOEXS`. The calls work in every context, and the kernel links them only when the application calls them. See
  [system configuration information](docs/kernel/behavior.md#system-configuration-information)
- Add `SetCtrlIntLevel` and `GetCtrlIntLevel`, and declare `TK_SUPPORT_CTRLINTLEVEL` true. The level is the lowest PLIC
  priority that gets through, from `INTLEVEL_EI` to `INTLEVEL_DI`, and is kept in the PLIC threshold. A handler runs
  with the threshold at its source's priority, so a level that a handler sets ends when it returns, and it cannot go
  below that priority. The CPU has no
  mask level and the PLIC no interrupt mode, so `SetCpuIntLevel`, `GetCpuIntLevel` and `SetIntMode` stay unavailable.
  See [the mask level](docs/kernel/interrupts.md#the-mask-level)
- Add `tk_set_pow`, `low_pow` and `off_pow`. The idle task calls `low_pow` instead of a bare `wfi` while no
  `TPW_DISLOWPOW` is pending, and `TPW_DOSUSPEND` calls `off_pow` with the timer interrupt masked. Both functions are
  weak and execute `wfi`, so a board defines its own. `TK_SUPPORT_LOWPOWER` stays false until `tk_sus_dev`, which the
  specification ties to it, exists. The kernel links `tk_set_pow` only when the application calls it. See
  [power saving](docs/kernel/behavior.md#power-saving)
- Add `SetCacheMode` and `ControlCache`, and declare `TK_SUPPORT_CACHECTRL` and `TK_SUPPORT_SETCACHEMODE` true.
  The target has no cache: `ControlCache` does nothing and returns the size of the area, and `SetCacheMode` sets
  `CM_OFF` only (`CM_WB` and `CM_WT` return `E_NOSPT`, and `TK_SUPPORT_WBCACHE` and `TK_SUPPORT_WTCACHE` stay false).
  The specification gives no values for `CM_*` and `CC_*`, so `include/sys/cache.h` defines them. The kernel links
  the module only when the application calls one of them. See [memory cache](docs/kernel/behavior.md#memory-cache)
- Add `WaitUsec` and `WaitNsec` and declare `TK_SUPPORT_MICROWAIT` true. They spin on the machine timer in the running state
  and work in a task, a quasi-task part and a task-independent portion. The time is rounded up to whole timer counts
  (100 ns) and one count more is waited, so a wait never ends before the time asked; the accuracy is otherwise not
  promised. The kernel links the module only when the application calls one of them. See
  [micro wait](docs/kernel/behavior.md#micro-wait)
- Add the 20 microsecond forms of the OS calls and declare `TK_SUPPORT_USEC` true: `tk_slp_tsk_u`, `tk_dly_tsk_u`,
  `tk_wai_sem_u`, `tk_wai_flg_u`, `tk_wai_tev_u`, `tk_rcv_mbx_u`, `tk_snd_mbf_u`, `tk_rcv_mbf_u`, `tk_loc_mtx_u`,
  `tk_get_mpf_u`, `tk_get_mpl_u`, `tk_set_utc_u`, `tk_get_utc_u`, `tk_set_tim_u`, `tk_get_tim_u`, `tk_get_otm_u`,
  `tk_cre_cyc_u`, `tk_ref_cyc_u`, `tk_sta_alm_u` and `tk_ref_alm_u`, with `T_CCYC_U`, `T_RCYC_U` and `T_RALM_U`. The tick
  stays 10 ms, so a wait limit is rounded up to whole milliseconds and cut at `INT_MAX` ms (`UINT_MAX` ms for
  `tk_dly_tsk_u`), the clock calls return the time as of the last tick and the nanoseconds since it in `ofs`, and
  handlers are still called at a tick edge. `tk_cre_cyc_u` takes a cycle of at least 1000 µs. The UTC clock and the operating
  time in microseconds stop at 2^63 − 1 µs, and the TRON time stops with the UTC clock. See [microsecond calls](docs/kernel/behavior.md#microsecond-calls)
- Add `tk_def_ssy`, `tk_ref_ssy`, `tk_evt_ssy`, `T_DSSY` and `T_RSSY`, outside the service profile:
  `TK_SUPPORT_SUBSYSTEM` and `TK_SUPPORT_SSYEVENT` stay false, because the specification makes a subsystem's extended
  SVC handler take the requests of applications, and the kernel has no entry that calls it.
  `tk_def_ssy` defines a subsystem with an ID from 1 to `CFN_MAX_SSYID` (16) and a priority
  from 1 to `CFN_MAX_SSYPRI` (16), and removes it when the packet is NULL. `tk_evt_ssy` calls the event function of a
  subsystem in the calling task, and with ssid 0 calls every subsystem by priority, the highest first for an odd event
  type and the lowest first for an even one. While a task is in an event function, `tk_ref_sys` reports `TSS_QTSK`, and
  task exceptions raised for the task wait until the outermost `tk_evt_ssy` call returns. The kernel has no extended
  SVC entry, so it keeps `svchdr` and `breakfn` and never calls them (see [subsystems](docs/kernel/behavior.md#subsystems))
- Add `tk_def_tex`, `tk_ena_tex`, `tk_dis_tex`, `tk_ras_tex`, `tk_end_tex`, `tk_ref_tex`, `T_DTEX` and `T_RTEX`, and
  declare `TK_SUPPORT_TASKEXCEPTION` true. A task can have a handler `texhdr(texcd)` for task exceptions with the codes
  0 to 31, where 0 is the most urgent. The handler runs in the task when a code is enabled and raised: before
  `tk_ras_tex` returns when a task raises a code on itself, and when the task runs again otherwise. A handler has not
  ended until `tk_end_tex` ends it, and the handler of code 0 starts over another handler and ends only with
  `tk_ext_tsk` or `tk_exd_tsk`. `tk_def_tex` returns `E_OBJ` for a task made with `TA_RNG0`, `tk_ras_tex` returns
  `E_CTX` with interrupts or dispatch disabled, and an interrupt handler gets `E_CTX` from all six calls once the ID
  and the arguments pass their checks. `tk_ref_tsk` now reports the enabled exceptions in `texmask`. A task with a
  handler needs more stack, and the kernel links the module only when the application calls one of the six calls (see
  [task exceptions](docs/kernel/behavior.md#task-exceptions) and
  [task stacks](docs/kernel/behavior.md#task-stacks))
- Add `tk_get_mpl` and `tk_rel_mpl`: a task takes a block from a variable-size memory pool (with polling, a time limit
  or without one) and returns it. The block comes from the smallest free area that holds the request, and the first
  waiting task has the first claim on memory: a task that finds others waiting waits too, even if a free area could
  hold its block. `tk_get_mpl` returns `E_CTX` where a task cannot wait, also with `TMO_POL`, `E_DISWAI` when the task
  banned `TTW_MPL` with `tk_dis_wai`, and `E_PAR` for a `blksz` above `mplsz - 8`. `tk_rel_mpl` returns `E_PAR` for an
  address that is not the start of a block that the pool handed out and that is still out, joins the returned area
  with the free areas next to it, and gives the free memory to the waiting tasks in queue order for as long as the
  first one fits (see
  [getting and releasing variable-size memory blocks](docs/kernel/behavior.md#getting-and-releasing-variable-size-memory-blocks))
- Add `tk_cre_mpl`, `tk_del_mpl`, `tk_ref_mpl`, `T_CMPL`, `T_RMPL` and `CFN_MAX_MPLID` (default 4, the most pools at
  once) for variable-size memory pools. The pool lies in a buffer of the caller, so `tk_cre_mpl` requires `TA_USERBUF`
  and returns `E_NOSPT` without it, and it accepts `TA_NODISWAI`, which exempts the pool from `tk_dis_wai`. `mplsz` and
  `bufptr` must be multiples of 8, and each area of the pool keeps a header of 8 bytes, so a block holds `mplsz - 8`
  bytes at most. `tk_del_mpl` ends the wait of every task that waits for the pool with `E_DLT`, and `tk_ref_mpl`
  reports the free bytes, the largest free area and the first waiting task. A task with interrupts disabled may call
  these three calls, and an interrupt handler gets `E_CTX`. The kernel links the module only when the application calls
  one of the pool APIs (see
  [creating, deleting and referring to variable-size memory pools](docs/kernel/behavior.md#creating-deleting-and-referring-to-variable-size-memory-pools))
- Add `tk_get_mpf` and `tk_rel_mpf`: a task takes a block from a fixed-size memory pool (with polling, a time limit or
  without one) and returns it, and a block that a task returns goes to the first waiting task at once. `tk_get_mpf`
  returns `E_CTX` where a task cannot wait, also with `TMO_POL`, and `E_DISWAI` when the task banned `TTW_MPF` with
  `tk_dis_wai`. `tk_rel_mpf` returns `E_PAR` for an address that is not the start of a block that the pool handed out,
  and does not detect a block that a task returns twice (see
  [getting and releasing fixed-size memory blocks](docs/kernel/behavior.md#getting-and-releasing-fixed-size-memory-blocks))
- Add `tk_cre_mpf`, `tk_del_mpf`, `tk_ref_mpf`, `T_CMPF`, `T_RMPF` and `CFN_MAX_MPFID` (default 8, the most pools at
  once) for fixed-size memory pools. The pool lies in a buffer of the caller, so `tk_cre_mpf` requires `TA_USERBUF` and
  returns `E_NOSPT` without it, and it accepts `TA_NODISWAI`, which exempts the pool from `tk_dis_wai`. `tk_del_mpf`
  ends the wait of every task that waits for the pool with `E_DLT`, and `tk_ref_mpf` reports the number of free blocks
  and the first waiting task. A task with interrupts disabled may call these three calls, and an interrupt handler gets
  `E_CTX`. The kernel links the module only when the application calls one of the pool APIs (see
  [creating, deleting and referring to fixed-size memory pools](docs/kernel/behavior.md#creating-deleting-and-referring-to-fixed-size-memory-pools))
- Add `tk_sig_tev` and `tk_wai_tev`, and declare `TK_SUPPORT_TASKEVENT` true. Each task has eight events, numbered 1
  to 8, and the kernel keeps whether each has occurred, not how often. `tk_sig_tev` sets an event of a task, also from
  an interrupt handler, and ends the wait of a task that waits for it. `tk_wai_tev` waits until one of the events in a
  pattern has occurred, clears the events it waited for and returns the events as they were before the clear. It
  returns `E_DISWAI` when the task banned the factor of an awaited event with `tk_dis_wai`, and an interrupt handler
  gets `E_CTX` from it. `tk_ref_tsk` now reports the events in `tskevent` (see
  [task events](docs/kernel/behavior.md#task-events))
- Add `tk_dis_wai`, `tk_ena_wai`, `E_DISWAI` and `TA_NODISWAI`, and declare `TK_SUPPORT_DISWAI` true. `tk_dis_wai`
  stops a task from waiting for the wait factors it names: the wait call of a banned factor returns `E_DISWAI`, also
  with `TMO_POL` and when the call could finish at once, and a task that already waits for the factor leaves the wait
  with `E_DISWAI`, as after `tk_rel_wai`. `tk_ena_wai` lifts every ban. A semaphore, event flag, mailbox, mutex or
  message buffer made with `TA_NODISWAI` is exempt, `tk_ref_tsk` now reports `waitmask` and `TTS_NODISWAI`, and an
  interrupt handler gets `E_CTX` from both calls (see
  [disabling waits](docs/kernel/behavior.md#disabling-waits-with-tk_dis_wai))
- Add `tk_dis_dsp` and `tk_ena_dsp`, which begin and end the dispatch-disabled state. While it lasts, a task that
  outranks the running one does not run until `tk_ena_dsp`, even if a call made with interrupts disabled just before
  `tk_dis_dsp` asked for the switch; interrupt handlers still run; the wait calls return `E_CTX`; and `tk_ext_tsk` and
  `tk_exd_tsk` stop the system. The calls do not nest, and an interrupt handler gets `E_CTX`. A handler that suspends
  the running task with `tk_sus_tsk` gets `E_CTX` too (see
  [system state and dispatch](docs/kernel/behavior.md#system-state-and-dispatch))
- Add `tk_rot_rdq` and `TPRI_RUN`, which move the first task of the ready queue of a priority to the end of it.
  `TPRI_RUN` stands for the priority of the running task. An interrupt handler may call it, and the switch is made when
  the handler ends
- Add `tk_ref_sys`, `T_RSYS` and the `TSS_` state flags, which report whether the caller is a task or an interrupt
  handler, whether dispatch and interrupts are disabled, the running task and the task that should run. An interrupt
  handler may call it
- Add `tk_get_tid` and `tk_ref_ver`. `tk_get_tid` returns the ID of the running task, and an interrupt handler may call
  it. `tk_ref_ver` reports specification version 3.00 in `T_RVER`, the maker code and product ID that the application sets
  with `TKM_VER_MAKER` and `TKM_VER_PRID` in its `tsukumo_config.h` (both default to 0, the identity of the TRON Forum
  reference code, so a product sets its own) and 0 in the other fields, and an interrupt handler gets `E_CTX`
- Add `tk_can_wup`, `tk_sus_tsk`, `tk_rsm_tsk` and `tk_frsm_tsk`. `tk_can_wup` returns and clears the queued wake-up
  requests of a task. `tk_sus_tsk` suspends another task, with up to `TK_SUSPEND_MAXCNT` (4095) nested requests, and
  `tk_rsm_tsk` and `tk_frsm_tsk` undo one request or all of them. A task that waits keeps its wait when it is suspended,
  and is suspended, not ready, when the wait ends. An interrupt handler may call `tk_sus_tsk`; the other three return
  `E_CTX` there. `tk_ref_tsk` now reports `suscnt` and the states `TTS_SUS` and `TTS_WAS` (see
  [cancelling wake-up requests and suspending tasks](docs/kernel/behavior.md#cancelling-wake-up-requests-and-suspending-tasks))
- Add `tk_del_tsk`, which deletes a dormant task and gives its entry in the task table back to `tk_cre_tsk`, and
  `tk_ter_tsk`, which ends another task: a waiting task leaves its wait, the mutexes it holds go to the tasks that wait
  for them, and the task is dormant again at the priority of `tk_cre_tsk`. A task may call both with interrupts
  disabled; an interrupt handler gets `E_CTX` (see
  [deleting a task and ending another task](docs/kernel/behavior.md#deleting-a-task-and-ending-another-task))
- Add `tk_cre_alm`, `tk_del_alm`, `T_CALM` and `CFN_MAX_ALMID` (default 8, the most alarm handlers at once) for alarm
  handlers, which the timer interrupt calls once, at the time that `tk_sta_alm` sets. The kernel links the module only
  when the application calls one of the alarm APIs (see [alarm handlers](docs/kernel/behavior.md#alarm-handlers))
- Add `tk_sta_alm` and `tk_stp_alm`, which start and stop an alarm handler, also from an interrupt handler. A start of a
  started handler replaces its time, and an `almtim` of 0 calls the handler before `tk_sta_alm` returns
- Add `tk_ref_alm`, `T_RALM`, `TALM_STA` and `TALM_STP`, which report an alarm handler's state and the time left until
  its call, also from an interrupt handler
- Add `tk_get_tim` and `tk_set_tim`, which read and set the system time in the TRON representation, in milliseconds
  since 1985-01-01 00:00:00, on the same clock as `tk_get_utc` and `tk_set_utc`, and declare `TK_SUPPORT_TRONTIME` true.
  `tk_get_tim` is negative before 1985, and `tk_set_tim` refuses a negative time and a time past the end of the clock
  with `E_PAR` (see [system time](docs/kernel/behavior.md#system-time-utc))
- Add `tk_del_flg`, which deletes an event flag: every task that waits for it ends its wait with `E_DLT`. A task with
  interrupts disabled and an interrupt handler may call it (see
  [deleting and referring to event flags, semaphores and mailboxes](docs/kernel/behavior.md#deleting-and-referring-to-event-flags-semaphores-and-mailboxes))
- Add `tk_ref_flg`, `tk_ref_sem`, `tk_ref_mbx`, `T_RFLG`, `T_RSEM` and `T_RMBX`, which report the exinf of an event
  flag, a semaphore or a mailbox, the first task that waits for it, and the flag pattern, the semaphore count or the
  message that `tk_rcv_mbx` takes next; a task with interrupts disabled and an interrupt handler may call them
- Add `tk_cre_mtx`, `tk_del_mtx`, `T_CMTX`, `TA_INHERIT`, `TA_CEILING` and `CFN_MAX_MTXID` (default 4), which create
  and delete mutexes with the four protocols (see
  [creating and deleting mutexes](docs/kernel/behavior.md#creating-and-deleting-mutexes))
- Add `tk_loc_mtx` and `tk_unl_mtx`: a task locks a mutex (with polling, a time limit or without one), and an unlock
  hands it to the first waiting task. A task that ends frees every mutex it holds (see
  [locking and unlocking mutexes](docs/kernel/behavior.md#locking-and-unlocking-mutexes))
- Support `TA_INHERIT` mutexes: a task that waits for one lifts the holder to its priority, through a chain of holders
  that wait for mutexes too, and the holder goes down again when the waiter leaves, changes its priority, or the mutex
  is unlocked or deleted (see
  [locking and unlocking mutexes](docs/kernel/behavior.md#locking-and-unlocking-mutexes))
- Support `TA_CEILING` mutexes: the holder runs at the ceiling priority until it unlocks, a task whose base priority is
  above the ceiling gets `E_ILUSE` from `tk_loc_mtx`, and `tk_chg_pri` refuses (`E_ILUSE`) a base priority above the
  ceiling of a mutex the task holds or waits for (see
  [locking and unlocking mutexes](docs/kernel/behavior.md#locking-and-unlocking-mutexes))
- Add `tk_ref_mtx` and `T_RMTX`, which report the exinf of a mutex, the task that holds it and the first task that
  waits for it; a task with interrupts disabled may call it, an interrupt handler may not
- Add `tk_chg_pri` and `TPRI_INI`, which change the priority of a task until it ends: a ready task goes to the end of
  its new level, a task on a wait queue in the order of priority goes behind the tasks of its new priority, and a
  waiter that now comes first takes its semaphore units or sends its message. An interrupt handler may not call it
  (see [changing the priority of a task](docs/kernel/behavior.md#changing-the-priority-of-a-task-with-tk_chg_pri))
- Add `tk_ref_tsk` and `T_RTSK`, which report a task's current and base priority, state, wait factor, the ID of the
  object it waits for and its queued wake-up requests, also from an interrupt handler (see
  [referring to a task](docs/kernel/behavior.md#referring-to-a-task-with-tk_ref_tsk)). It is the first API to accept
  `TSK_SELF`
- Add the `mutex-cost` QEMU suite, which counts the instructions that the mutex calls with the longest work spend with
  interrupts disabled (a lift along a chain of holders, a waiter moved in a queue, an unlock and a delete with many
  waiters, and the timer handler ending the time-outs of many waiters in one tick), and the
  [interrupt-disabled budget note](docs/developer/notes/mutex-di-budget.md) that records the numbers. With every task
  but idle waiting with a time limit, that handler call is over the budget in the unoptimized presets (34868
  instructions in `debug`), and the suite holds it to the budget in optimized builds only
- Add `tsukumo_config.h`: an application sets the `CFN_*` values that differ from the defaults in `include/sys/config.h`
  by defining them in a file of that name in the directory `TSUKUMO_CONFIG_DIR`, which the kernel library puts on its
  include path and announces with `TKM_HAS_CONFIG`; a value it does not define keeps its default
- Add `tk_cre_cyc`, `tk_del_cyc`, `T_CCYC`, `TA_STA` and `TA_PHS` for up to four cyclic handlers that the timer
  interrupt calls at their phase and cycle (see [cyclic handlers](docs/kernel/behavior.md#cyclic-handlers))
- Add `tk_sta_cyc` and `tk_stp_cyc`, which start and stop a cyclic handler, also from an interrupt handler; with
  `TA_PHS` a start keeps the cycle counted since the creation
- Add `tk_ref_cyc`, `T_RCYC`, `TCYC_STA` and `TCYC_STP`, which report a cyclic handler's state and the time left
  until its next call, also from an interrupt handler
- Add `tk_get_otm`, which reads the operating time in milliseconds since the kernel timer started, at the 10 ms tick
  resolution of the system time and unaffected by `tk_set_utc`
- Add the `CI image` workflow, which builds the Kernel CI tool image from `.github/docker/ci/Dockerfile`, builds and
  tests the host and `debug` presets inside it, and on `main` pushes it to GHCR
- Add the `debug-isr-stack-check-off` preset and CI job, which build and run the QEMU tests with
  `TKERNEL_CHECK_ISR_STACK` off; CI also checks that the interrupt-stack guard suites are registered only where the
  check is on
- Add `TKERNEL_CHECK_ISR_STACK` (CMake, on by default): the start code fills a 16-byte guard below the interrupt
  stack, and each outermost trap exit, including `TKMC_RET_INT_ASM`, checks it and stops the system through
  `tkmc_fatal_trap()` with the cause `TKMC_TRAP_ISR_STACK_OVERFLOW` if an overflow wrote over it. The
  `panic-isr-stack-timer` and `panic-isr-stack-software` QEMU suites check the timer and software trap exits (see
  [Interrupt stack](docs/kernel/interrupts.md#interrupt-stack))
- Add three cases to the `timer-cost-max` suite: 31 waits on a `TA_FIRST`
  semaphore that all time out, and 31 where 16 time out and each of the first
  15 time-outs serves the wait behind it, with limits shortest first and with
  one limit. The suite checks the results of the waits in every case and the
  order in which the children leave them, and holds the timer handler to the
  instruction budget (see
  [timer-delay-budget.md](docs/developer/notes/timer-delay-budget.md)).
- Add `tk_cre_mbf`, `tk_del_mbf` and `T_CMBF` for caller-owned message buffers.
- Add QEMU tests of `tk_cre_mbf` and `tk_del_mbf` from a task, and of their `E_CTX` refusal in the real timer trap.
- Add `tk_snd_mbf` and `tk_rcv_mbf` for calls that need no wait
  (see [message buffer send and receive](docs/kernel/API_Support_Status.md#message-buffer-send-and-receive)).
- Add QEMU tests of `tk_snd_mbf` and `tk_rcv_mbf` between tasks and in the real
  timer trap, and the `mbf-cost` suite, which holds a send and a receive of up
  to 256 bytes to the instruction budget
  (see [mbf-di-budget.md](docs/developer/notes/mbf-di-budget.md)).
- Add receive waits to `tk_rcv_mbf`: a receive from an empty message buffer
  waits in FIFO order unless it polls (`E_TMOUT`), a send copies straight into
  the first waiting receiver (also with a ring of size 0, and for `TMO_POL`),
  and a wait ends with `E_TMOUT`, `E_RLWAI`, or `E_DLT` from `tk_del_mbf`.
  QEMU tests cover the receiver's results, and `mbf-cost` holds a send of 256
  bytes to a waiting receiver to the instruction budget.
- Add send waits to `tk_snd_mbf`: a send that does not fit, or that finds
  senders waiting before it, waits unless it polls (`E_TMOUT`), in FIFO order
  or by priority under `TA_TPRI`. A receive sends the waiting messages into the
  ring in queue order while they fit, without letting a later one go first,
  and takes a message straight from the first sender when the ring is empty
  (also with a ring of size 0, and for `TMO_POL`). A send wait ends with
  `E_TMOUT`, `E_RLWAI`, or `E_DLT` from `tk_del_mbf`. When the first sender
  leaves by its time limit or `tk_rel_wai`, the messages of the senders
  behind it go into the ring at once while they fit, also from the timer
  interrupt and an ISR.
  QEMU tests cover the sender's results, and `mbf-cost` holds a receive of 256
  bytes from a waiting sender, one that sends the messages of 29 waiting
  senders, and the timer interrupt that ends the waits of the first senders
  and sends the others, to the instruction budget.
- Add `tk_ref_mbf` and `T_RMBF`: the first waiting receiver and sender, the
  size of the message the next receive takes (from the ring, or from the first
  sender when the ring is empty), and the free bytes of the ring
  (see [message buffer state](docs/kernel/API_Support_Status.md#message-buffer-state)).
  All five message buffer APIs are now provided.

- Add the public `TA_SSTKSZ` and `TA_USERSTACK` task attribute macros with the specification's values
- Add the public `TSK_SELF` constant (value 0); an API accepts it only where
  documented (see [TSK_SELF](docs/kernel/API_Support_Status.md#tsk_self))

- Add QEMU tests that nest external interrupts three to seven levels deep with
  high-level and assembly handlers, check the PLIC completion order and measure
  the interrupt stack against the boot stack below it
  (see [deep nesting validation](docs/developer/notes/deep-interrupt-nesting-validation.md))

- Add QEMU tests that run the calls of a handler (`tk_sta_tsk`, `tk_wup_tsk`,
  `tk_rel_wai`, the refused waits and the message buffer refusals) from the
  inner handler of a nest of two levels, with the same results as from the timer
  trap, and the dispatch of the tasks they make ready deferred to the outermost exit
  (see [Calls from a handler](docs/kernel/interrupts.md#calls-from-a-handler))

- Add `ClearInt` to discard one selected PLIC pending request while preserving
  other sources, controller settings and active interrupt contexts
  (see [pending clear](docs/kernel/interrupts.md#clearing-a-pending-request))

- Add `EndOfInt` for explicit PLIC completion, coordinated with high-level and
  assembly interrupt exits
  (see [interrupt completion](docs/kernel/interrupts.md#explicit-completion))

- Add `CheckInt` to query a PLIC source's pending bit without claiming it
  (see [interrupt behavior](docs/kernel/interrupts.md))

- Support RV32 `TA_ASM` task and PLIC external-interrupt entries, including
  `tk_ret_int` and an inline direct-return macro
  (see [assembly entry conventions](docs/kernel/assembly-entry.md))

- Add the millisecond `SYSTIM` type and `LOCAL`, `EXPORT` and `IMPORT` linkage macros to the public headers
- Add `tk_set_utc` and `tk_get_utc` for millisecond UTC system time and declare `TK_SUPPORT_UTC` true
  (see [docs/kernel/behavior.md](docs/kernel/behavior.md#system-time-utc))

- Add a QEMU test of the `in_b`, `in_h`, `in_d`, `out_b`, `out_h` and `out_d` port access functions
- Add PC tests of `TWF_ANDW`, `TWF_BITCLR`, a refused message priority of 0 and `TA_TFIFO` receiver order
- Add the `debug-const-off` preset and CI job, which build and run the QEMU tests with `TKERNEL_CHECK_CONST` off
  and warnings as errors (see [docs/developer/testing.md](docs/developer/testing.md#building-with-tkernel_check_const-off))
- Add the Kernel CI job `spdx`, which writes an SPDX 2.3 document of the repository files and the Unity test dependency,
  validates it with `pyspdxtools` and a content check, and keeps it as the `spdx-document` artifact

### Changed

- The kernel links the event flag, mailbox, semaphore, message buffer, mutex, cyclic handler and interrupt management
  modules (`event_flag.c`, `mailbox.c`, `semaphore.c`, `message_buffer.c`, `mutex.c`, `cyclic.c` and `intctl.c`) only
  when the application calls one of their APIs. `tkmc_start()` initializes a module only if it is linked, and the task
  code, the timer handler and the external-interrupt entry do not call into the semaphore, message buffer, mutex, cyclic
  handler and interrupt management modules unless they are linked, so an application that uses none of them carries none
  of their code and control blocks. The boot code no longer enables the external interrupt (`mie.MEIE`): the interrupt
  management module does, so a system without it accepts no external interrupt (see
  [Kernel modules that are linked only when used](docs/developer/library-structure.md#kernel-modules-that-are-linked-only-when-used))
- The CMake presets build in `build/<preset>` inside the repository, which Git ignores, instead of `../build/<preset>`
  beside it, so clones and worktrees that share a parent directory no longer share build directories
- Take the board out of the kernel: the CLINT and PLIC base addresses, the number of PLIC sources, the highest PLIC
  priority and the frequency of `mtime` (the kernel tick is derived from it) are `TKM_BOARD_*` macros in the
  `tsukumo_board.h` of the board directory `TSUKUMO_BOARD_DIR` (an absolute path), by default `boards/qemu-virt`,
  which the kernel library puts on its include path. `linker.ld` moved there, `toolchain.cmake` moved to `cmake/`
  and no longer passes `-T`: an executable that links the kernel library chooses its linker script. A build
  directory made before this change needs `cmake --fresh`. The `consumer-*` and `qemu-consumer` tests build and
  run an application outside the repository's own build with a board of its own
- Run the Kernel CI host and RV32 jobs in the Kernel CI tool image, pinned by digest, instead of installing the tools with
  `apt-get` in each job; CMake and Ninja now come from Ubuntu 26.04 instead of the runner image
- Run the RV32 test suite in Release builds with and without link-time optimization
- Return `E_NOSPT` when `tk_cre_tsk` omits `TA_USERBUF`, while retaining `E_RSATR` for undefined attribute bits
- Return `E_NOSPT` instead of `E_RSATR` when `tk_cre_tsk` is given `TA_USERSTACK`, including with `TA_RNG0`.
  `TA_SSTKSZ` still returns `E_RSATR` (see [API support status](docs/kernel/API_Support_Status.md))
- Rename the PC tests and QEMU cases, all but the runner's self-test fixtures, to name what they test
  (see [naming rule](docs/developer/testing.md#name-a-test))
- Restructure the tests around shared helpers and tables, split the largest files and register CTest cases by name
- Declare the kernel's `schedule()` once, returning the `void *` frame, so that a wrapper of another type fails to build
- Drop include lines from the PC tests that `test/host/fakes.h` already provides or that nothing uses
- Define the timer and PLIC register addresses of the PC tests once, in `test/host/fakes.h`
- Define the kernel's MSIP register address once, as `CLINT_MSIP_ADDRESS` in `kernel/asm/rv32/address.h`
- Define the kernel's non-existent-object ID bit once, as `TKMC_NOEXS_MASK`, and check at build time that
  `CFN_MAX_SEMID` and `CFN_MAX_MBXID`, like `CFN_MAX_FLGID`, stay below it
- Define the `may_alias` word type of the kernel's `memcpy` and `memset` once, as `tkmc_uw_any` in `kernel/uw_any.h`
- Call `tkmc_memset()` by name in the kernel and declare only it in `kernel/memset.h`; `memset` stays a weak alias
- Share the PC tests' interrupt source numbers, a finite wait limit and the task priorities through `test/host/fakes.h`
- Drop the arguments that every caller of the `test_wait.c` object helpers passed with the same value
- Count creatable event flags and mailboxes with bounded fixture helpers, as semaphores already were
- Add `HOST_TRY_WAIT` for PC tests that need to know whether a call blocked without failing on it
- Size the PC test fixture's task stacks from `CFN_MAX_TSKID` instead of a copy of its value
- Give each row of the PC ISR-context call table its own effect check, so reordering the rows keeps the test right
- Merge the three PC tests that refuse waits inside `DI()`, in an ISR and without a task into one table
- Merge the PC tests of a semaphore head waiter leaving by time-out and by `tk_rel_wai` into one table
- Name the departure, row and interrupt state in every failure of the PC semaphore departure checks
- Share the loop over `ClearInt` configurations between the two PC tests that walk it
- Keep every PC test of the timer queue in `test_timer.c`
- Check each broken `tk_cre_tsk` packet with tasks running and ready, including which task slot is allocated next
- Put `test/` on the include path of Unity, the test runner and the QEMU suites only, not of the kernel and every
  other target
- Include the shared test headers by bare name in every QEMU suite
- Read the machine interrupt-enable bit in the QEMU suites through one `test_irq_enabled()` in `test/runner.h`
- Create the mailboxes of the mailbox QEMU suites with one `test_create_mailbox()` in the test runner
- Run both wake-up cases of the `task-timer` QEMU suite with one child task entry
- Drop the byte pattern seed that every caller in the `memcpy` QEMU suite passed with the same value
- Define the exception causes and addresses of the panic QEMU suites once, in `test/panic_expect.h`
- Reset the assembly-outer flag of the mixed nested interrupt cases before their checks, so a failed check no longer
  leaves it set for the next case
- Make `test/check_interrupt_completion.py` refuse a command line without `--expect=` instead of checking the
  `interrupt` suite's set by default
- Name the two-second spin limit of the `system-time` and `task-context` QEMU suites `SPIN_MS`, as other suites do
- Use the public `MSTATUS_MIE` and the shared `UART_BASE` in the QEMU tests instead of local copies, and say why the
  wake-up limit tests keep their own copy of `TK_WAKEUP_MAXCNT`
- Arm the UART level of the `interrupt-depth` QEMU suites with the shared `test_spin_with_registers`, dropping an
  identical copy of it
- Share the interrupt-stack, RTC, CSR and PLIC helpers of the `interrupt` and `interrupt-depth` QEMU suites through
  `test/isr_stack.h`, `test/qemu_virt.h` and `test/runner.h`
- Name the literal priorities and PLIC levels of the QEMU suites, and check each child priority against the runner and
  the case
- Take the include directories and definitions of the `word-access-tbaa` check from the kernel library, so that a
  setting added to the library reaches the check
- Begin the wait of `tk_slp_tsk`, `tk_wai_sem`, `tk_wai_flg`, `tk_rcv_mbx`, `tk_snd_mbf` and `tk_rcv_mbf` through one
  kernel function, `tkmc_start_wait()`, in place of a copy in each call
- Queue the waiters of semaphores, event flags, mailboxes and message buffer senders, in order or by priority, through
  one kernel function, `tkmc_insert_waiter()`, in place of a copy in each object
- Before the first task, `tk_sig_sem`, `tk_del_sem`, `tk_set_flg`, `tk_wup_tsk`, `tk_rel_wai` and a time-out no longer
  pick the next task or ask for a task switch, as `tk_sta_tsk`, `tk_snd_mbx`, `tk_del_mbx` and `tk_del_mbf` already
  did: the start-up code picks the first task. Every call that may have
  readied a task now decides the switch through `tkmc_dispatch_if_needed()`
- Return `E_OBJ` instead of `E_ID` when a task, with interrupts enabled or disabled, passes `TSK_SELF` (0) to
  `tk_sta_tsk`, `tk_wup_tsk` or `tk_rel_wai`, as the reference implementation does. From an ISR or before the first
  task, 0 still returns `E_ID` (see [TSK_SELF](docs/kernel/API_Support_Status.md#tsk_self))

### Removed

- Remove the empty kernel image `tsukumo-core.elf`, its `.bin`, the `size` target and the `run_qemu` launch scripts, and
  with them the weak `usermain` of `kernel/usermain.c`: an application that links the kernel library must define
  `usermain`, and a missing definition is now a link error. The tests moved to `test/CMakeLists.txt`, which the top-level
  `CMakeLists.txt` adds when `TSUKUMO_CORE_BUILD_TESTS` is on (the default for the top-level project)
- Remove `kernel/asm/rv32/launch_task.S`, an old copy of `__launch_task` that no build compiled
- Remove six `PROVIDE` symbols from `linker.ld` that nothing referenced, so the linker never defined them
- Remove the C++ compiler and flags from `toolchain.cmake`; the project builds only C and assembly
- Remove two pieces of mailbox code that the end of every wait makes redundant: the state check when a message or a
  deletion picks a receiver (a task on the wait queue is always waiting for the mailbox), and the unlinking and
  clearing in `tk_rcv_mbx` after the task wakes. A PC test now checks that a mailbox wait ended by `tk_snd_mbx`,
  `tk_del_mbx` or `tk_rel_wai` before its time limit leaves no time limit behind

### Fixed

- Keep a task that ends while it waits for the `tk_def_dev` lock from being counted as a waiter for good. The count made
  every later release signal the semaphore too often, until a signal that would overflow it changed nothing and the
  tasks that really waited slept for ever. The kernel now takes the task out of the count when it ends, and keeps the
  waiting task in the quasi-task part, so a task exception handler that ends the task or leaves the call with `longjmp`
  starts only after the call and leaves no count either. See
  [device registration](docs/kernel/behavior.md#device-registration)
- Keep a task that ends while the first `tk_def_dev` wait makes the semaphore of the lock from losing it. The kernel now
  makes the semaphore and publishes its ID in one critical section, so no task can end between the two and leave a
  semaphore of the system that nothing frees. See [device registration](docs/kernel/behavior.md#device-registration)
- Make `SetCacheMode` with `CM_CONT` return only the part of the area inside the RAM of the board, and 0 for an address
  outside it (it returned `len` for an area that ran into unmapped space). The board header gains
  `TKM_BOARD_RAM_BASE_ADDRESS` and `TKM_BOARD_RAM_SIZE`; a board with its own `tsukumo_board.h` must define them (see
  [the board](docs/developer/library-structure.md#tsukumo_boardh))
- Keep the time that `td_get_utc` and `td_get_tim` return, plus `ofs`, from going back at the end of the ms clock: in
  the last 10 ms before 2^63 − 1 ms and after it, `ofs` no longer holds the tick phase, as for the `_u` calls
- Keep the time that `tk_get_utc_u`, `tk_get_tim_u` and `tk_get_otm_u` return from going back near the end of the clock:
  the microsecond time stops at 2^63 − 1 µs, so `ofs` is now 0 in the last 10 ms before that stop and after it (it was
  the live time since the tick edge, which made the time plus `ofs` fall back at the next tick)
- Return `E_OBJ` from `tk_rsm_tsk` and `tk_frsm_tsk` when a task names itself by its ID while an alarm handler has suspended
  it and its interrupts are disabled; the calls no longer undo that suspension
- Return `E_PAR` when `tk_wai_flg` combines `TWF_CLR` and `TWF_BITCLR`
- Stop a `TA_HLNG` interrupt handler that returns with interrupts enabled from letting interrupts in while the
  kernel completes the interrupt and restores the interrupted context; such a handler no longer needs `DI()` before
  it returns (see [nested interrupts](docs/kernel/interrupts.md#nested-interrupts))
- Strengthen UTC reset and refusal regressions with elapsed and pending ticks
- Keep the never-return attribute of the panic APIs when `<stdnoreturn.h>` is included before the kernel headers
- Run the RV32 public-declaration link checks one at a time so that `ctest -j` no longer fails them at random
- Compile the RV32 kernel library with `TKERNEL_CHECK_CONST`, as the programs that link it already were, and make
  the CMake option of that name switch it for that library and the programs that link it; the option had no effect
  before
- Make three PC tests of a wake-up fail when the kernel does not record the cause of the wake-up
- Make eight PC tests check the kernel queues, reset handler counters per PC test and delete two leaked QEMU objects
- Stop the QEMU tests from warning that they discard `const` when `TKERNEL_CHECK_CONST` is off
- Keep a request, and the `tk_cls_dev` that waits for it, from stalling for good when the task that raised a task
  exception ends inside the driver's abort function (`tk_ter_tsk`, `tk_ext_tsk` or `tk_exd_tsk`): the kernel now
  finishes the abort calls that task had started, so `tk_wai_dev` takes the request and `tk_cls_dev` returns. The
  requests that task had marked count as not aborted, so a `tk_cls_dev` (a later one, or one that is already
  waiting) or a `tk_ras_tex` calls the abort function again for a task that is still in the driver. A `tk_cls_dev` whose
  own task ends inside an abort function it called is not taken over: the calls not yet aborted get no abort, and the
  descriptor is freed when the last call has left the driver or its task has ended. See
  [device I/O](docs/kernel/behavior.md#device-io)

## [0.0.1] - 2026-11-11

### Added

- Add tasks under a preemptive priority scheduler with create, start, exit, sleep, wake up, release and delay
  (see [docs/kernel/API_Support_Status.md](docs/kernel/API_Support_Status.md))
- Add semaphores with FIFO or priority wait queues and the `TA_FIRST` and `TA_CNT` request orders
- Add event flags, and mailboxes whose messages can be ordered by priority (`TA_MPRI`)
- Add time limits on waits, counted in 10 ms ticks of the 64-bit machine timer
- Add PLIC external interrupt handling and support priority nesting up to seven
  levels. Tests cover two-level nesting.
  (see [docs/kernel/interrupts.md](docs/kernel/interrupts.md))
- Add a shared 2048-byte interrupt stack for trap-handler C code, with the initial trap frame on each task stack
- Add I/O port access through `in_b`, `in_h`, `in_w`, `in_d`, `out_b`, `out_h`, `out_w` and `out_d`
- Add debugger-visible records and replaceable hooks for a failed startup and a fatal CPU trap
  (see [docs/kernel/behavior.md](docs/kernel/behavior.md))
- Add the RV32 port (`rv32imac`, `ilp32`) for the QEMU `virt` machine, with an idle task that halts with `wfi`
- Add CMake presets for three optimization levels, with and without link-time optimization, and for the PC tests
- Add QEMU test suites for instruction-count and host-clock runs
  (see [docs/developer/testing.md](docs/developer/testing.md))
- Add PC unit tests of the kernel logic on a fake machine, built with AddressSanitizer and UBSan
- Add instruction budgets for the interrupt-disabled time of the timer handler and of a mailbox send
  (see [docs/developer/notes/timer-delay-budget.md](docs/developer/notes/timer-delay-budget.md))
- Add documentation of the kernel's behavior, its interrupts and its conformance to the μT-Kernel 3.0 specification
  (see [docs/README.md](docs/README.md))
- Add a license check (`reuse lint`) and a Markdown check (`markdownlint-cli2`) to the pre-commit hooks

[Unreleased]: https://github.com/daisuke-nagao/tsukumo-core/compare/v0.0.1...HEAD
[0.0.1]: https://github.com/daisuke-nagao/tsukumo-core/releases/tag/v0.0.1
