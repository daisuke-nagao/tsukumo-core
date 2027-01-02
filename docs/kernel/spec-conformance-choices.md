# Implementation choices permitted by the specification

Where the μT-Kernel 3.0 specification leaves a choice to the implementation,
this page gives the kernel's choice and the text of the specification that
permits it. The [conformance review](spec-conformance-review.md#defined-choices)
found every choice on this page permitted. Its
[terms section](spec-conformance-review.md#terms-used-in-this-review) defines
the vocabulary, such as ISR and reference implementation.

The areas follow the order of the
[API inventory](spec-conformance-review.md#api-inventory). Rules that apply to
several areas are under [General rules](#general-rules).

## Tasks and task synchronization

### Protection levels in `tk_cre_tsk`

The kernel maps the protection-level attributes `TA_RNG0` to `TA_RNG3` to its
single privileged execution environment. All four passed a creation probe on the
PC.

The review assessed the other context restrictions on creation and definition
calls against the common context rules.

Basis:
[Task-management rules](https://tron-forum.github.io/mtk3_spec_jp/utk_os_functions.html),
[common call rules](https://tron-forum.github.io/mtk3_spec_jp/system_calls.html).

### `TA_FPU` in `tk_cre_tsk`

- `TA_FPU` has the value of `TA_COP0`: the FPU is the coprocessor 0. The
  specification leaves the number to the hardware, and its example and the
  reference implementation choose 0 as well.
- `TA_FPU` is defined in every build, so that the same source compiles for all of
  them. A kernel built without `TKERNEL_SUPPORT_FPU` returns `E_RSATR`, which the
  specification gives for a coprocessor that does not exist. `TA_COP1` to
  `TA_COP3` return `E_RSATR` in every build.
- The kernel never returns `E_NOCOP`. A kernel built with `TKERNEL_SUPPORT_FPU`
  runs only on a CPU with the F extension, and with the D extension too if it is
  built for that, and does not look for them.
- Each `TA_FPU` task has floating-point registers, a rounding mode and exception
  flags of its own, which the kernel saves and restores at every switch. The FPU
  is off in all other code: a floating-point instruction in a task without
  `TA_FPU`, or in any interrupt, cyclic or alarm handler, stops the system as an
  illegal instruction does.

Basis:
[Task-management chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_os_functions.html).

### `tk_ext_tsk` and `tk_exd_tsk` from an invalid context

A call from an invalid context does not return.

Basis:
[Task-management chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_os_functions.html).

### `tk_del_tsk` and `tk_ter_tsk` from an ISR

- A call from an ISR returns `E_CTX` after the ID check, before the kernel looks
  at the task, and changes nothing.
- An ID out of range and `TSK_SELF` are `E_ID`.

For `tk_ter_tsk`, the refusal also prevents a defect. The task that the handler
interrupted could be the target. If it were ended and restarted, the switch at
the end of the handler would save the context of the ended task over the
restart.

Basis:

- The specification marks the task-independent portion × for both calls
  ([Task-management chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_os_functions.html),
  [System
  Calls](https://tron-forum.github.io/mtk3_spec_jp/system_calls.html#system_call_possible_from_task_independent_portion)).
- The reference implementation's `task_manage.c` makes no check of the context
  in either call, so in that implementation a handler can delete or end a task.

See
[kernel behavior](behavior/tasks.md#deleting-a-task-and-ending-another-task).

### `tk_ter_tsk` and `tk_sus_tsk` on the idle task

The idle task is refused with `E_OBJ`, in the same check as a dormant task
(after the ID and existence checks), and nothing changes. The scheduler needs
one runnable task when every other task waits, so the idle task must stay ready.

Basis: the specification lists only a dormant task and the calling task as
`E_OBJ` here, and has no idle task
([Task-management chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_os_functions.html),
[task-dependent synchronization
chapter](https://tron-forum.github.io/mtk3_spec_jp/task_dependent_synchronization_functions.html)).

### `tk_can_wup`, `tk_rsm_tsk` and `tk_frsm_tsk` from an ISR

- A call from an ISR returns `E_CTX` after the ID check, before the kernel looks
  at the task, and changes nothing.
- An ID out of range and `TSK_SELF` are `E_ID`.

Basis:

- The specification marks the task-independent portion × for all three, which
  makes their availability there implementation-dependent ([Task-synchronization
  chapter](https://tron-forum.github.io/mtk3_spec_jp/task_dependent_synchronization_functions.html),
  [System
  Calls](https://tron-forum.github.io/mtk3_spec_jp/system_calls.html#system_call_possible_from_task_independent_portion)).
- The reference implementation's `task_sync.c` makes no check of the context in
  any of them, so in that implementation a handler can call them.

See
[kernel behavior](behavior/tasks.md#cancelling-wake-up-requests-and-suspending-tasks).

### `tk_dis_wai` and `tk_ena_wai`

- A call from an ISR returns `E_CTX` and changes nothing. The check comes after
  the ID check, and for `tk_dis_wai` also after the `waitmask` check.
- An ID out of range and `TSK_SELF` are `E_ID`.
- `waitmask` takes `TTX_SVC` and every wait factor of the header except the
  reserved `TTW_CAL`, `TTW_ACP` and `TTW_RDV`. Any other bit is `E_PAR`.
- `TTX_SVC` is stored and reported in `waitmask` and does nothing else, because
  the kernel has no extended SVC.

Basis:

- The [Task-synchronization
  chapter](https://tron-forum.github.io/mtk3_spec_jp/task_dependent_synchronization_functions.html)
  marks the task-independent portion × for both calls. It gives `E_PAR` for an
  invalid `waitmask` without saying which bits are invalid.
- The reference implementation has neither call.

See [kernel behavior](behavior/tasks.md#disabling-waits-with-tk_dis_wai).

### Wait calls with a banned factor

A task's wait factor is banned after `tk_dis_wai` has disabled it. `E_DISWAI`
has this place among the checks of a wait call:

1. The checks of the arguments (`cnt` above `maxsem`, `msgsz` above `maxmsz` and
   `blksz` above the largest block of the pool included), the context and the
   object (`E_NOEXS`).
2. `E_DISWAI`.
3. The checks of the state of the object: the `E_OBJ` of a second task at a
   `TA_WSGL` flag, and the `E_ILUSE` of a mutex that the caller holds.
4. The request itself.

So a poll, a queued wakeup request, an event that has occurred, a free block or
area, a zero delay and a request that could be met at once all get `E_DISWAI`.

A ban applies as follows:

- A `TA_NODISWAI` object is exempt. `tk_dis_wai` does not end a wait for such an
  object, though it still stores the factor in `waitmask`.
- A ban of `TTW_SLP` or `TTW_DLY` always applies.
- A `tk_wai_tev` has a factor for each event in its `waiptn`, and a ban of any
  of them applies.

Basis:

- The [Task-synchronization
  chapter](https://tron-forum.github.io/mtk3_spec_jp/task_dependent_synchronization_functions.html)
  says that a call that may enter a banned wait returns `E_DISWAI` even if it
  could be served without waiting, and that an object made with `TA_NODISWAI`
  refuses the ban.
- It does not say where `E_DISWAI` stands among the other errors, nor what a ban
  means for `tk_wai_tev`, which waits for several factors.
- The reference implementation has no wait disabling.

See [kernel behavior](behavior/tasks.md#disabling-waits-with-tk_dis_wai).

### `tk_sig_tev` and `tk_wai_tev`

- `tk_wai_tev` returns `E_PAR` for a `waiptn` that is 0 or has a bit above bit
  7, and for a `tmout` below `TMO_FEVR`.
- `tk_wai_tev` checks `E_PAR`, then `E_CTX`, then `E_DISWAI`, and looks at the
  events after them. So a context error or a ban wins over an event that has
  occurred.
- `tk_sig_tev` checks `E_ID`, `E_PAR`, `E_NOEXS` and `E_OBJ` in this order.
- `tk_sta_tsk` clears the events of the task.

Basis:

- The [Task-synchronization
  chapter](https://tron-forum.github.io/mtk3_spec_jp/task_dependent_synchronization_functions.html)
  gives `E_PAR` for an invalid `waiptn` or `tmout` without saying which are
  invalid, and does not order the errors.
- The
  [Task-management chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_os_functions.html)
  gives 0 as `tskevent` of a dormant task. The specification does not say
  whether `tk_sta_tsk` clears the events.
- The reference implementation has no task events.

See [kernel behavior](behavior/task-events.md).

### Task exception calls

Attributes, patterns and memory:

- `texatr` takes `TA_HLNG` and `TA_ASM`, which the kernel treats alike. Any
  other bit is `E_RSATR`.
- Every `texptn` is valid, so `E_PAR` is never returned for it.
- No call returns `E_NOMEM`, because the record of the task keeps the handler.

Errors:

- A call from an ISR returns `E_CTX` after the checks of the ID and the
  arguments and changes nothing. An ID out of range and `TSK_SELF` are `E_ID`.
- `tk_ras_tex` also returns `E_CTX` with interrupts disabled and before the
  first task, as the wait calls do.
- `tk_ras_tex` checks a dormant task (`E_OBJ`) before a task without a handler
  (`E_NOEXS`).
- `tk_end_tex` returns `E_CTX` before the first task, when no handler has
  started or the last one has ended, and in the handler of code 0.

The run of a handler:

- The entry routine of the handler is `tkmc_tex_run`, written in C.
- The handler of code 0 runs on the stack at its current depth.
- A handler also starts while dispatch is disabled, and then runs with dispatch
  disabled. `tk_end_tex(TRUE)` in that state starts the pending handler, as it
  does with dispatch enabled. The review lists the [places where a handler
  starts](spec-conformance-review.md#start-of-a-task-exception-handler).

Basis:

- The [Task exception handling
  chapter](https://tron-forum.github.io/mtk3_spec_jp/task_exception_handling_functions.html)
  marks the task-independent portion × for all six calls and makes the detection
  of `E_CTX` in `tk_end_tex` implementation-dependent.
- It gives `E_PAR` for an invalid `texptn` without saying which are invalid, and
  assigns no system attribute to `texatr`.
- It asks the kernel provider for the assembly entry routine of the handler.
- It resets the stack pointer for the handler of code 0 only where the user
  stack and the system stack are separate, which they are not here.
- It does not order the errors of `tk_ras_tex`, nor say whether a handler starts
  with dispatch disabled.
- The reference implementation has no task exceptions.

See [kernel behavior](behavior/task-exceptions.md).

## Task registers

### `tk_get_reg` and `tk_set_reg`

The packets hold these registers:

| Packet    | Contents                                                                              |
| --------- | ------------------------------------------------------------------------------------- |
| `T_REGS`  | ra, t0 to t2, s0, s1, a0 to a7, s2 to s11 and t3 to t6                                |
| `T_EIT`   | The pc                                                                                |
| `T_CREGS` | The sp the task resumes with, which is the end of its stack when the task has not run |

sp, gp and tp are not in `T_REGS`: gp and tp never change and sp is in
`T_CREGS`.

The calls refuse these cases:

- A dormant task has no saved registers, and `tk_sta_tsk` gives it new ones. It
  gets `E_OBJ`.
- `TSK_SELF` from a task is `E_OBJ`, as for `tk_sus_tsk`.
- `tk_set_reg` refuses with `E_PAR` a pc whose bit 0 is set. It also refuses a
  sp other than the task's own, because the saved frame of the task lies at its
  sp and cannot move. After either refusal, no register is changed.

Interrupts are disabled during the call, so the registers read are of one
moment.

Basis:

- The
  [Task-management chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_os_functions.html)
  says that the contents of the packets are defined per CPU and implementation,
  and that a NULL packet is left out. So the contents of `T_REGS`, `T_EIT` and
  `T_CREGS` are left to the implementation.
- It says that the calling task gives `E_OBJ` and a call from the
  task-independent portion `E_CTX`. It lists `E_OBJ` only for the calling task.
  The reference implementation gives a dormant task the bytes of its stack.
- It says that a value that cannot be set may give `E_PAR`
  (implementation-dependent).

See [kernel behavior](behavior/task-registers.md).

### `tk_get_cpr` and `tk_set_cpr`

These calls exist in a kernel built with `TKERNEL_SUPPORT_FPU`, where the FPU is
the coprocessor 0.

- `T_COP0REG` holds the bits of f0 to f31, as wide as the registers of the CPU,
  and `fcsr`. `T_COPREGS` has no member for the coprocessors 1 to 3, which do not
  exist.
- A task without `TA_FPU` has no such registers and gets `E_PAR`, the error of a
  coprocessor that does not exist. So does a NULL packet.
- `tk_set_cpr` refuses with `E_PAR` an `fcsr` whose rounding mode is above 4 or
  that has a bit above bit 7. After the refusal, no register is changed.
- A dormant task and the calling task get `E_OBJ`, as from `tk_get_reg`.

Basis: the
[Task-management chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_os_functions.html)
leaves the contents of `T_COPnREG` to the implementation, gives `E_PAR` for a
coprocessor that does not exist, and allows it for a value that cannot be set
(implementation-dependent).

See [kernel behavior](behavior/task-registers.md#floating-point-registers).

## Synchronization and communication

### `tk_wai_sem` with a count above the maximum

`tk_wai_sem` rejects a count above the semaphore's maximum with `E_PAR`.

Basis: the reference implementation contains the same check
([its semaphore source](https://github.com/tron-forum/mtkernel_3/blob/master/kernel/tkernel/semaphore.c)).
See the
[reference-code role](https://tron-forum.github.io/mtk3_spec_jp/reference_code_of_utk.html).

### `tk_cre_mbf`

`tk_cre_mbf` requires `TA_USERBUF` because automatic allocation is unavailable.
It returns `E_NOSPT` when the attribute is omitted.

Basis: [Message buffer
creation](https://tron-forum.github.io/mtk3_spec_jp/extended_synchronization_and_communication_functions.html#tk_cre_mbf),
[error-code adaptation rules](https://tron-forum.github.io/mtk3_spec_jp/list_of_error_codes.html).

See
[message buffer creation and deletion](behavior/message-buffers.md#message-buffer-creation-and-deletion).

### `tk_snd_mbf` and `tk_rcv_mbf`

- The ring stores each message as a 4-byte size and the body.
- The calls return `E_CTX` also for `TMO_POL` from an ISR or a task with
  interrupts or dispatch disabled.

Basis: [Message buffer
send](https://tron-forum.github.io/mtk3_spec_jp/extended_synchronization_and_communication_functions.html#tk_snd_mbf),
[error-code adaptation rules](https://tron-forum.github.io/mtk3_spec_jp/list_of_error_codes.html).

See
[message buffer send and receive](behavior/message-buffers.md#message-buffer-send-and-receive).

### `tk_del_flg`, `tk_ref_flg`, `tk_ref_sem` and `tk_ref_mbx`

- A call from an ISR, with interrupts disabled or before the first task is
  allowed and behaves as in a task. The kernel has no reason to refuse it (see
  [implementation-dependent calls from a handler](../developer/notes/isr-api-evaluation.md)).
- A refusal writes nothing into the packet.

Basis: the specification marks the task-independent portion × for all four,
which makes their availability there implementation-dependent ([Synchronization
and communication
chapter](https://tron-forum.github.io/mtk3_spec_jp/synchronzation_and_communication_functions.html),
[System
Calls](https://tron-forum.github.io/mtk3_spec_jp/system_calls.html#system_call_possible_from_task_independent_portion)).

See
[kernel behavior](behavior/synchronization.md#deleting-and-referring-to-event-flags-semaphores-and-mailboxes).

## Mutexes

### Contexts of the mutex calls

- A call from an ISR returns `E_CTX` after the argument checks and changes
  nothing.
- `tk_loc_mtx` also returns `E_CTX` with interrupts or dispatch disabled or
  before the first task, as the wait calls do.

Basis: the specification marks all five calls as not allowed in the
task-independent portion ([Mutex
section](https://tron-forum.github.io/mtk3_spec_jp/extended_synchronization_and_communication_functions.html),
[error-code adaptation rules](https://tron-forum.github.io/mtk3_spec_jp/list_of_error_codes.html)).

### Order of tasks after a mutex changes a priority

- A running task keeps the first place of its level, and other tasks go to the
  end.
- Two tasks that wait for each other's mutex deadlock, and the kernel does not
  detect it.

Basis: when a mutex changes the priority of a task, the specification leaves the
order among tasks of the new priority open ([Mutex
section](https://tron-forum.github.io/mtk3_spec_jp/extended_synchronization_and_communication_functions.html)).

See
[locking and unlocking mutexes](behavior/mutexes.md#locking-and-unlocking-mutexes).

## Memory pools

### Contexts of the memory pool calls

- A call from an ISR returns `E_CTX` after the argument checks and changes
  nothing.
- `tk_get_mpf` and `tk_get_mpl` also return `E_CTX` with interrupts or dispatch
  disabled or before the first task, as the wait calls do. This holds also for
  `TMO_POL` and when a block or area is free.
- The other eight calls are allowed with interrupts disabled.

Basis:

- The specification marks all ten calls as not allowed in the task-independent
  portion ([Memory pool management
  chapter](https://tron-forum.github.io/mtk3_spec_jp/memory_pool_management_functions.html),
  [error-code adaptation rules](https://tron-forum.github.io/mtk3_spec_jp/list_of_error_codes.html)).
- The reference implementation's `mempfix.c` and `mempool.c` refuse all ten
  calls with `E_CTX` also while interrupts or dispatch are disabled. This kernel
  refuses only `tk_get_mpf` and `tk_get_mpl` then.

See [creating, deleting and referring to fixed-size memory
pools](behavior/memory-pools.md#creating-deleting-and-referring-to-fixed-size-memory-pools)
and [creating, deleting and referring to variable-size memory
pools](behavior/memory-pools.md#creating-deleting-and-referring-to-variable-size-memory-pools).

### `tk_cre_mpf`

`tk_cre_mpf` requires `TA_USERBUF`, because automatic allocation is unavailable.
It returns `E_NOSPT` when the attribute is omitted, after the attribute check
and before the check of the size and the address.

It returns `E_PAR` for:

- an `mpfcnt` or `blfsz` below 1
- a `blfsz` or a `bufptr` that is no multiple of the size of a pointer (4 bytes
  on RV32, 8 on RV64)
- a NULL `bufptr`
- a pool of more than `INT_MAX` bytes
- a pool whose end is above the highest address

Creation does not touch the buffer.

Basis:

- [Fixed-size memory pool
  creation](https://tron-forum.github.io/mtk3_spec_jp/memory_pool_management_functions.html#tk_cre_mpf)
  gives `E_PAR` for an invalid `mpfcnt`, `blfsz` or `bufptr` without saying
  which are invalid.
- The
  [error-code adaptation rules](https://tron-forum.github.io/mtk3_spec_jp/list_of_error_codes.html)
  cover the unsupported `TA_USERBUF` omission.
- The reference implementation's `mempfix.c` returns `E_PAR` for the omission
  when it is built without an allocator. It also requires a `blfsz` that is a
  multiple of the size of its free-list link.

See [creating, deleting and referring to fixed-size memory
pools](behavior/memory-pools.md#creating-deleting-and-referring-to-fixed-size-memory-pools).

### `tk_get_mpf` and `tk_rel_mpf`

- `tk_get_mpf` returns `E_PAR` for a NULL `p_blf` after the ID check, because
  the call would write through it.
- Which free block `tk_get_mpf` takes is not promised.
- `tk_rel_mpf` returns `E_PAR` for an address that is not the start of a block
  that the pool has handed out.
- `tk_rel_mpf` does not detect a block that a task returns twice.

Basis:

- [Fixed-size memory block
  acquisition](https://tron-forum.github.io/mtk3_spec_jp/memory_pool_management_functions.html#tk_get_mpf)
  gives `E_PAR` for a time limit below `TMO_FEVR` only.
- [Fixed-size memory block
  return](https://tron-forum.github.io/mtk3_spec_jp/memory_pool_management_functions.html#tk_rel_mpf)
  gives `E_PAR` for an invalid `blf` and for a return to another pool. It leaves
  it to the implementation whether it detects the return to another pool, and
  does not say whether a block returned twice is an invalid `blf`.
- The reference implementation's `mempfix.c` does not check `p_blf`. It refuses
  an address outside its buffer or off a block boundary, so it too misses a
  block returned twice.

See [getting and releasing fixed-size memory
blocks](behavior/memory-pools.md#getting-and-releasing-fixed-size-memory-blocks).

### `tk_cre_mpl`

`tk_cre_mpl` requires `TA_USERBUF`, because automatic allocation is unavailable.
It returns `E_NOSPT` when the attribute is omitted, after the attribute check
and before the check of the size and the address.

It returns `E_PAR` for:

- an `mplsz` that is no multiple of 8 or too small for a block: below 16 with
  `TKM_MPL_BEST_FIT`, the default of `TKM_MPL_ALLOCATOR`, below 88 with
  `TKM_MPL_TLSF`, and below 48 with the other methods, which like TLSF keep the
  free areas in lists by size
- a NULL `bufptr` or one that is no multiple of 8
- a pool whose end is above the highest address

The pool keeps its records in the buffer: a header of 8 bytes in front of each
area, the first one included, and the lists. So the largest block of a pool
depends on the method (see [methods of finding free
memory](behavior/memory-pools.md#methods-of-finding-free-memory)). Creation
writes the records and leaves the rest of the buffer as it was.

Basis:

- [Variable-size memory pool
  creation](https://tron-forum.github.io/mtk3_spec_jp/memory_pool_management_functions.html#tk_cre_mpl)
  gives `E_PAR` for an invalid `mplsz` or `bufptr` without saying which are
  invalid.
- The
  [error-code adaptation rules](https://tron-forum.github.io/mtk3_spec_jp/list_of_error_codes.html)
  cover the unsupported `TA_USERBUF` omission.
- The reference implementation's `mempool.c` returns `E_PAR` for the omission
  when it is built without an allocator, and requires an `mplsz` that is a
  multiple of the unit of its areas. It keeps the header of the first area in
  its control block, so the whole buffer is free space there.

See [creating, deleting and referring to variable-size memory
pools](behavior/memory-pools.md#creating-deleting-and-referring-to-variable-size-memory-pools).

### `tk_get_mpl`, `tk_rel_mpl` and `tk_ref_mpl`

`tk_get_mpl` returns `E_PAR` in these cases:

- A NULL `p_blk`, after the ID check, because the call would write through it.
- A `blksz` below 1.
- A `blksz` above the largest block of the pool, once the pool is known to exist,
  because the pool could never meet the request.

Which free area `tk_get_mpl` takes depends on `TKM_MPL_ALLOCATOR`. With
`TKM_MPL_BEST_FIT` it is the smallest one that holds the request, the one at the
lowest address among equals. With lists, the call does not find every free area
that could hold the block. It can wait, or return `E_TMOUT`, although one could.
A request up to the largest block is met at the latest when all blocks are back.

`tk_rel_mpl` returns `E_PAR` for an address that is not the start of a block
that the pool has handed out and that is still out. So a block returned twice is
refused, unless the pool has handed the same address out again. With lists,
`tk_rel_mpl` checks only the headers at the address and on both sides of it. An
address that starts no block passes if the bytes there look like headers that
agree. A task can have written them into its block, a pool that was created in
such a block has them, and a pool that was deleted can have left them in the
buffer.

`frsz` of `tk_ref_mpl` counts each free area without its header of 8 bytes.
`maxsz` is the largest block that the pool can give at once. With lists, it can
be less than the largest free area.

Basis:

- [Variable-size memory block
  acquisition](https://tron-forum.github.io/mtk3_spec_jp/memory_pool_management_functions.html#tk_get_mpl)
  gives `E_PAR` for a time limit below `TMO_FEVR` only, and does not say which
  free area the call takes.
- [Variable-size memory block
  return](https://tron-forum.github.io/mtk3_spec_jp/memory_pool_management_functions.html#tk_rel_mpl)
  gives `E_PAR` for an invalid `blk` and for a return to another pool, and
  leaves the detection of the latter to the implementation.
- [Variable-size memory pool
  state](https://tron-forum.github.io/mtk3_spec_jp/memory_pool_management_functions.html#tk_ref_mpl)
  calls `frsz` the total size of the free areas and `maxsz` the size of the
  largest free area that a call can take at once.
- The reference implementation's `mempool.c` returns `E_PAR` for a `blksz` below
  1 and, once the pool exists, above the size of the pool. It does not check
  `p_blk`, and takes the free area closest in size.

See [getting and releasing variable-size memory
blocks](behavior/memory-pools.md#getting-and-releasing-variable-size-memory-blocks).

## Time management

### `tk_set_utc`, `tk_get_utc`, `tk_set_tim`, `tk_get_tim` and `tk_get_otm`

- A call from an ISR, or before the first task starts, returns `E_CTX` after the
  argument checks and changes nothing.
- `tk_set_utc` and `tk_set_tim` return `E_PAR` for a negative time.
- `tk_set_tim` also returns `E_PAR` for a time past 2^63 − 1 − 473385600000 ms.
- The clock stops at 2^63 − 1 ms.
- `tk_get_tim` is negative before 1985.

Basis:

- [What the specification leaves open about the system
  time](#what-the-specification-leaves-open-about-the-system-time) gives what
  the [Time-management
  chapter](https://tron-forum.github.io/mtk3_spec_jp/time_management_functions.html)
  says and leaves open.
- The reference implementation also refuses a negative time in `tk_set_tim`, but
  adds the origin without checking the end of the range.

See [kernel behavior](behavior/system-time.md#system-time-utc).

### What the specification leaves open about the system time

The
[time-management chapter](https://tron-forum.github.io/mtk3_spec_jp/time_management_functions.html)
marks `tk_set_utc`, `tk_get_utc`, `tk_set_tim`, `tk_get_tim` and `tk_get_otm` as
not available in the task-independent portion. The specification's notes on the
API description format make detecting `E_CTX` implementation-dependent.

`SYSTIM` is a signed 64-bit millisecond count. The specification leaves these
questions open:

- The `E_PAR` of `tk_set_utc` and `tk_set_tim` covers an invalid time without
  defining which times are invalid.
- The specification does not say what follows the largest value.
- It does not say either whether `tk_set_tim` takes a time before 1985.

### `tk_cre_cyc` and `tk_del_cyc`

The calls:

- A call from an ISR returns `E_CTX` after the argument and ID checks.
- A cycle of 1 to `UINT_MAX` ms and any phase are accepted.

The handler:

- The timer trap calls a due handler with interrupts disabled, after the waits
  that end at the same tick.
- It calls the handler once for each of its times that is due, also several
  times at one tick.
- `TA_ASM` handlers are called as functions that take `exinf`.
- A handler must not turn interrupts on.
- The call inside `tk_cre_cyc` runs on the creating task's stack.

Basis:

- [Time-management chapter](https://tron-forum.github.io/mtk3_spec_jp/time_management_functions.html).
  It states that the calls average the cycle, so this kernel calls a handler for
  each time that a late interrupt finds due.
- The reference implementation's `time_calls.c` makes the same choice for a
  phase of 0. It also adds one tick, as this kernel does by counting the phase
  from the next tick edge, and accepts a phase above the cycle.
- The reference implementation refuses a cycle of 2^31 ms or more. It calls a
  handler that a late interrupt finds due once, skipping the times it missed.

See [kernel behavior](behavior/timed-handlers.md#cyclic-handlers).

### `tk_ref_cyc`

`lfttim` is counted to the due time from the next tick edge, because the handler
is called at a tick. It is 0 once that edge is at or after the due time.

Basis:

- [Time-management chapter](https://tron-forum.github.io/mtk3_spec_jp/time_management_functions.html).
- The reference implementation's `time_calls.c` also leaves out the tick up to
  the next tick edge and returns 0 the same way. It also counts a stopped
  handler to its first time after the current time.

See [kernel behavior](behavior/timed-handlers.md#cyclic-handlers).

### `tk_cre_alm`, `tk_del_alm` and `tk_sta_alm`

The calls:

- A call to `tk_cre_alm` or `tk_del_alm` from an ISR returns `E_CTX` after the
  argument and ID checks.
- `tk_sta_alm` accepts every `almtim` up to `UINT_MAX` ms.
- `tk_sta_alm` with an `almtim` of 0 calls the handler before it returns, on the
  stack of its caller, and leaves the alarm stopped.

The handler:

- The timer trap calls a due handler once, with interrupts disabled. The call
  comes after the waits that end at the same tick and after the cyclic handlers
  due at it.
- `TA_ASM` handlers are called as functions that take `exinf`.
- A handler must not turn interrupts on.

Basis:

- [Time-management chapter](https://tron-forum.github.io/mtk3_spec_jp/time_management_functions.html).
- The reference implementation's `time_calls.c` makes the same choice for an
  `almtim` of 0. It also adds one tick, as this kernel does by counting `almtim`
  from the next tick edge, and clears the started state before it calls a
  handler.
- The reference implementation refuses an `almtim` of 2^31 ms or more. It
  enables the interrupts above the timer's level while a handler runs, which
  this kernel does not.

See [kernel behavior](behavior/timed-handlers.md#alarm-handlers).

### `tk_ref_alm`

- `lfttim` is counted to the due time from the next tick edge, because the
  handler is called at a tick. It is 0 once that edge is at or after the due
  time.
- A stopped handler reports 0, which the specification leaves undefined.
- A handler is stopped before its call, so one that refers to itself sees
  `TALM_STP`.

Basis:

- [Time-management chapter](https://tron-forum.github.io/mtk3_spec_jp/time_management_functions.html).
- The reference implementation's `time_calls.c` also leaves out the tick up to
  the next tick edge and returns 0 the same way, also for a stopped handler.

See [kernel behavior](behavior/timed-handlers.md#alarm-handlers).

### Microsecond calls

Because the tick is 10 ms, handlers and waits end at a tick edge, and the clock
calls return the clock as of the last tick with the nanoseconds since it in
`ofs`.

- `ofs` counts from the last tick edge, also right after a set in the middle of
  a tick.
- A wait rounds its limit up to 10 ms ticks and adds one tick for the partial
  tick at entry.
- `tk_ref_cyc` and `tk_ref_alm` round the time left up to a millisecond and cut
  it at `UINT_MAX`.

The part of a time below one millisecond that `tk_set_utc_u` or `tk_set_tim_u`
sets is read back by the microsecond calls only. A set in milliseconds clears
it.

The UTC clock and the operating time in microseconds stop at 2^63 − 1 µs, the
range of `SYSTIM_U`, and the TRON time stops with the UTC clock. The clock in
milliseconds goes on.

Errors:

- `tk_set_utc_u` and `tk_set_tim_u` return `E_PAR` for a negative time and one
  past the range of the clock.
- `tk_cre_cyc_u` returns `E_PAR` for a `cyctim_u` or `cycphs_u` above 2^63 − 1
  µs.
- `tk_cre_cyc_u` returns `E_PAR` for a `cyctim_u` below 1000 µs, the least cycle
  of `tk_cre_cyc`. A shorter cycle would make the timer trap call the handler up
  to 10000 times at one tick.
- A `tk_sta_alm_u` time that puts the due time past the range of the counter
  never comes due.
- A call from an ISR or before the first task returns `E_CTX` for the clock
  calls, as the millisecond ones do.

Basis:

- The
  [Time-management chapter](https://tron-forum.github.io/mtk3_spec_jp/time_management_functions.html)
  gives `tim_u` the resolution of the timer interrupt interval and says a
  handler starts at the timer interrupt after its time.
- Its `E_PAR` description (a parameter that is invalid or unavailable) allows
  the `E_PAR` cases above.

## System state management

### `tk_ref_sys`

- `TSS_DDSP` is reported only while `tk_dis_dsp` is in effect, so a task that
  only disabled interrupts gets `TSS_DINT` alone.
- In an ISR and before the first task starts, `sysstat` is `TSS_INDP` alone.
- `schedtskid` is the first task of the ready queue of the highest priority.

Basis:

- [System state management chapter](https://tron-forum.github.io/mtk3_spec_jp/system_management_functions.html):
  the syntax of `sysstat` makes `TSS_DDSP` and `TSS_DINT` optional and
  independent of each other.
- The reference implementation's `misc_calls.c` also reports `TSS_DDSP` while
  interrupts are disabled, which this kernel does not. It reports `TSS_INDP`
  before the first task starts, as this kernel does.

See [kernel behavior](behavior/system-state.md).

### `tk_ref_ver`

- A call from an ISR returns `E_CTX` after the `E_PAR` check and writes nothing.
- `maker` and `prid` are `TKM_VER_MAKER` and `TKM_VER_PRID`, which an
  application sets in its `tsukumo_config.h` and which default to 0.
- `prver` and `prno` are 0, because the kernel has no value of its own for them.

Basis:

- The
  [System state management chapter](https://tron-forum.github.io/mtk3_spec_jp/system_management_functions.html)
  marks the task-independent portion × for the call.
- It gives 0x0000 as `maker` and `prid` of the reference code, which the
  defaults of `TKM_VER_MAKER` and `TKM_VER_PRID` repeat. So a product sets its
  own maker code (assigned by TRON Forum) and product ID.
- It leaves `prver` and `prno` to the provider of the kernel.
- The reference implementation's `misc_calls.c` checks neither the pointer nor
  the context, and sets 0 in each field when there is no version information.

### `tk_rot_rdq` with `TPRI_RUN`

- `TPRI_RUN` rotates the queue of the current priority of the running task, not
  its base priority. In an ISR, that is the priority of the task it interrupted.
- Before the first task starts, `TPRI_RUN` changes nothing, and a priority
  number rotates its queue without asking for a switch.

Basis:

- [System state management chapter](https://tron-forum.github.io/mtk3_spec_jp/system_management_functions.html):
  `TPRI_RUN` stands for the priority of the task in the running state, also in
  the task-independent portion.
- The reference implementation's `task_manage.c` rotates the queue of the
  highest priority when an ISR passes `TPRI_RUN`. This differs only while a task
  of higher priority than the running one is ready and has not run yet.

See [kernel behavior](behavior/system-state.md).

### `tk_dis_dsp` and `tk_ena_dsp`

- A call before the first task starts returns `E_CTX`, as a call from an ISR
  does, because no task exists whose dispatch could be disabled.
- Both calls work with interrupts disabled and leave them disabled.
- While dispatch is disabled, a wait call returns `E_CTX` also with `TMO_POL`,
  as it does with interrupts disabled.
- A call made with interrupts disabled can ask for a switch that the CPU has not
  yet taken when `tk_dis_dsp` is called. The kernel holds back that switch too.

Basis:

- The
  [System state management chapter](https://tron-forum.github.io/mtk3_spec_jp/system_management_functions.html)
  lists `E_CTX` for the task-independent portion only, and for the wait calls
  that may block.
- The reference implementation's `cpuctl.c` refuses both calls also while
  interrupts are disabled, which this kernel does not, and before the first task
  starts, as this kernel does.

See [kernel behavior](behavior/system-state.md).

### `tk_set_pow`, `low_pow` and `off_pow`

- The kernel has no dispatcher that runs when no task is ready, so the idle task
  calls `low_pow` where the specification has the dispatcher call it.
- `tk_set_pow` returns `E_CTX` in the task-independent portion and before the
  first task starts, after the `E_PAR` check.
- The kernel counts up to 65535 pending `TPW_DISLOWPOW` requests and returns
  `E_QOVR` after that.
- `TPW_DOSUSPEND` does not stop the system time. The ticks that fall due while
  `off_pow` runs are counted when the timer interrupt is taken again, in a loop
  with interrupts disabled whose length grows with the time suspended.
- The default `low_pow` and `off_pow` execute `wfi`.

Basis
([Power management chapter](https://tron-forum.github.io/mtk3_spec_jp/power_management_functions.html),
[system management chapter](https://tron-forum.github.io/mtk3_spec_jp/system_management_functions.html)):

- The specification marks the task-independent portion as unavailable for
  `tk_set_pow` but lists no error code.
- It asks for at least 255 pending `TPW_DISLOWPOW` requests.

### `tk_get_cfn` and `tk_get_cfs`

- The kernel defines the names that apply to it.
- `TSysStkSz`, `TSVCLimit` and `TDEvtMbfSz` are not defined: a task brings its
  own stack (`TA_USERBUF` is required), there are no protection levels and the
  device management has no event message buffer.
- A call with the other kind of data returns `E_NOEXS`, as for a name that is
  not defined.
- A negative `max` or a NULL array stores nothing, as a `max` of 0 does, and the
  count or the length is still returned.
- The data is constant, so both calls work in the task-independent portion and
  in every other context.
- `TTimPeriod` has one value, the tick in milliseconds (10), with no microsecond
  part.

Basis ([System configuration information management
functions](https://tron-forum.github.io/mtk3_spec_jp/system_configuration_information_management_functions.html)):

- The specification leaves a call with the other kind of data undefined.
- It marks the task-independent portion as unavailable without an error code.

## Subsystem management

### Subsystem calls

Limits and attributes:

- `CFN_MAX_SSYID` and `CFN_MAX_SSYPRI` are both 16.
- The IDs 1 to 9, reserved for μT-Kernel, are accepted, because the kernel
  defines no subsystem of its own.
- `ssyatr` must be 0 (`E_RSATR`).
- `E_NOMEM` is never returned, because the table is static.

Contexts:

- A call from an ISR, and before the first task, returns `E_CTX` after the
  checks of the ID and the arguments.
- `tk_def_ssy` and `tk_ref_ssy` also work with interrupts disabled.
- `tk_evt_ssy` returns `E_CTX` while dispatch is disabled.

Event functions:

- The order of equal priorities for ssid 0 is by ID.
- The task exceptions raised for a task in an event function wait until the
  outermost `tk_evt_ssy` call returns, as the specification asks.

Basis:

- The
  [Subsystem management chapter](https://tron-forum.github.io/mtk3_spec_jp/subsystem_management_functions.html)
  allows a smaller maximum ID: an implementation-defined maximum below 255.
- It leaves the order of equal priorities open.
- It marks the task-independent portion × for all three calls, and names
  dispatch disabled as `E_CTX` for `tk_evt_ssy` only.
- It does not say which checks come first.

See [kernel behavior](behavior/subsystems.md).

## Fast locks

### `CreateLock`, `DeleteLock`, `Lock` and `Unlock`

Resources and checks:

- A lock takes a semaphore of the system, as the specification describes. So
  `CreateLock` returns `E_LIMIT` when the semaphore table is full
  (`CFN_MAX_SEMID`) and `E_NOMEM` never.
- `Lock`, `Unlock` and `DeleteLock` check nothing, as the specification says.
- A `Lock` that does not wait works in every context.

A wait that ends without the lock:

- A wait that ends without the lock (`tk_rel_wai`, `DeleteLock`, `tk_ter_tsk`)
  takes the task's count back.
- After `tk_rel_wai`, `Lock` adds the count again and retries, unless the lock
  was deleted meanwhile.
- `Lock` has no error return, so after `DeleteLock` it returns without the lock.
- A task that cannot wait because dispatch or interrupts are disabled also
  returns without the lock, and its count stays in the control block.
- `tk_ter_tsk` of a task that waits, or that a release made ready and that has
  not run, leaves no count behind.

The semaphore has `TA_NODISWAI`. With the ban of `tk_dis_wai` the wait would end
at once and `Lock` would return into the critical section of the holder.

Basis: the
[Utility function chapter](https://tron-forum.github.io/mtk3_spec_jp/utility_functions.html)
lists `E_OK`, `E_NOMEM` and `E_LIMIT` for `CreateLock` and gives the other three
no error code. It marks the task-independent portion × for all four without an
error code.

See [kernel behavior](behavior/fast-locks.md).

### Multi-lock calls

These choices cover `CreateMLock`, `DeleteMLock`, `MLock`, `MLockTmo`,
`MLockTmo_u` and `MUnlock`.

Resources and errors:

- A multi-lock takes an event flag of the system, so `CreateMLock` returns
  `E_LIMIT` when the event flag table is full (`CFN_MAX_FLGID`).
- The calls return `E_PAR` for a NULL lock, a lock that is not created or is
  deleted and a number outside 0 to 31.
- `MLockTmo` and `MLockTmo_u` return `E_PAR` for a time limit below `TMO_FEVR`.

`MUnlock` returns `E_PAR` too, though the specification lists only `E_OK` for
it. Without the check, a bad argument would do damage:

| Argument                                 | What `MUnlock` would do                                             |
| ---------------------------------------- | ------------------------------------------------------------------- |
| A NULL lock                              | Write through NULL.                                                 |
| A number outside the range               | Shift by an undefined amount.                                       |
| A lock that is not created or is deleted | Set an event flag that does not exist or belongs to another object. |

Waiting:

- The event flag has `TA_NODISWAI`, so `tk_dis_wai` neither refuses nor ends a
  wait.
- A task that a delete released leaves the control block alone, so the block can
  be created again.
- The count of waiting tasks drops as each wait ends, however it ends. So
  `tk_ter_tsk` of a task that waits, or whose wait ended and that has not run,
  leaves no count behind.
- A call that takes a number that `MUnlock` freed works in the task-independent
  portion too. A wait there, also for a number that `MUnlock` kept for a waiter,
  returns the `E_CTX` of the wait.

Basis: the
[Utility function chapter](https://tron-forum.github.io/mtk3_spec_jp/utility_functions.html)
lists `E_PAR` for `DeleteMLock` and the lock calls and only `E_OK` for
`MUnlock`. It says the head of the queue acquires the lock at `MUnlock`, and
marks the task-independent portion ×.

See [kernel behavior](behavior/fast-locks.md).

## System memory allocation

### `Kmalloc`, `Kcalloc`, `Krealloc` and `Kfree`

The system memory:

- The system memory is one area of `TKM_KMALLOC_SIZE` bytes in the data of the
  kernel, managed by a variable-size memory pool that the first call creates. So
  the library takes one of the `CFN_MAX_MPLID` pools and returns NULL when none
  is left.
- The area serves the application only. The specification says the kernel's own
  memory, such as task stacks, message buffers and memory pools, also comes from
  the system memory; here the application supplies those (`TK_SUPPORT_AUTOBUF`
  false).
- The specification allocates at the protection level `TSVCLimit`; the kernel
  has no memory protection.
- The pool has `TA_NODISWAI`, so `tk_dis_wai` does not make the calls fail.

Blocks:

- A block has a header of 8 bytes. The largest block is 8 bytes less than the
  largest block of the pool: `TKM_KMALLOC_SIZE - 16` with `TKM_MPL_BEST_FIT`.
- `Krealloc` to a size no bigger than the block has returns the block. A smaller
  size gives the end of the block back to the area in place.
- A pointer is not checked.

The specification leaves the task-independent portion and the states with
dispatch or interrupts disabled undefined. The kernel does this:

- The calls that take a block return NULL there. A `Krealloc` that needs a new
  block frees the old one.
- `Kfree` in the task-independent portion frees nothing.

Basis:

- The
  [μT-Kernel/SM functions chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_sm_functions.html)
  says that a size that cannot be allocated or is 0 returns NULL, and that
  `Krealloc` frees the old block on failure.
- It says that the size actually allocated may be bigger.
- It says that these calls are undefined in the task-independent portion and
  with dispatch or interrupts disabled.

See [kernel behavior](behavior/system-memory-allocation.md).

## Object names

### `SetOBJNAME`

- The macro copies the characters up to the first NUL and pads the rest of the
  four bytes with NUL. So a name of up to three characters is a NUL-ended string
  in the variable, and the macro reads no byte past the end of the string.
- A name of more than four characters gives its first four, as in the reference
  implementation.
- The macro does not depend on `TK_SUPPORT_DSNAME` or on `TA_DSNAME`. Those
  belong to the object names of μT-Kernel/DS, which the kernel keeps apart from
  `exinf` and only with `TKM_USE_DSNAME` set to 1.

Basis:

- The
  [μT-Kernel/SM utility functions chapter](https://tron-forum.github.io/mtk3_spec_jp/utility_functions.html)
  says that the macro stores an ASCII string of up to four characters as one
  32-bit value in the variable, which the caller writes directly, and that the
  macro has no errors.
- The reference implementation copies four bytes whatever the length and so
  reads past a shorter string.

See [kernel behavior](behavior/object-names.md).

## Devices

### `tk_def_dev` and `tk_ref_idv`

#### Names, IDs and the table

- The specification fixes the ID of a subunit at `devid + n + 1` and allows 255
  subunits, so the kernel spaces the IDs of devices 256 apart
  (`(index + 1) << 8`).
- A name is 1 to 8 ASCII letters and the logical name of the last subunit must
  fit 8 characters (`E_PAR`). The specification gives no error for a longer
  name.
- `drvatr` bits other than `TDA_OPENREQ`, `TDA_TMO_U` and `TDA_DEV_D` are
  `E_RSATR`. `TDA_DEV_D` would be `E_NOSPT` without `TK_SUPPORT_LARGEDEV`, which
  is true.
- The table holds `CFN_MAX_REGDEV` (8) devices. A full table is `E_LIMIT`.
- The kernel has no default event message buffer, so `evtmbfid` is 0.

#### A device that has an open descriptor

- A delete is `E_BUSY`, as in the reference implementation. The specification
  lists `E_LIMIT` and `E_NOEXS` only.
- An update is allowed, but it may not add or remove `TDA_DEV_D`. Such a call is
  `E_BUSY` and changes nothing, because the request packets of the descriptors
  have the layout of the driver. The specification lists no such error.

#### Contexts

- `tk_def_dev` returns `E_CTX` in a handler, with dispatch disabled and before
  the first task, as `tk_evt_ssy` does, which it calls.
- `tk_ref_idv` refuses the handler and the code before the first task only.
- A call with interrupts disabled is allowed, and the event functions then run
  with them disabled.

#### Order of the events

The events reach the subsystems in the order of the changes of the table, which
the specification does not ask for. A task holds a lock from the change to the
end of the event, and another task that calls `tk_def_dev` waits for it.

- A `tk_rel_wai` does not end the wait.
- The lock is recursive, so an event function can call `tk_def_dev`. The nested
  event then reaches every subsystem before the outer event reaches the later
  ones, so a later subsystem sees the inner device first.
- A caller with interrupts disabled cannot wait and does not take the lock. So
  it can overtake a task that is between its change and its event.
- An event function that waits for a task that calls `tk_def_dev` deadlocks.
- The result of the event calls is ignored, as the registration has happened.

The first task that has to wait takes a semaphore of the system for the lock,
and keeps it. If none is left, the call is `E_LIMIT` before anything changes.
The release wakes every waiter, and each looks at the lock again.

#### A task that ends or gets a task exception during the call

- A task that ends between its change and its event (in an event function, for
  example) never releases the lock. So the kernel releases it, with its depth,
  and wakes the waiters.
- A caller that can wait is in the quasi-task portion also while it waits. So a
  task exception handler, which may end the task or leave the call with
  `longjmp`, starts only after the call has counted its wait out and released
  the lock.
- A task that ends while it counts as a waiter (`tk_ter_tsk`, in the wait or
  just before or after it) is taken out of the count.

Basis:
[Device management functions](https://tron-forum.github.io/mtk3_spec_jp/device_management_functions.html).

See [device registration](behavior/devices.md#device-registration), which also
describes the count of waiters and the wake-ups of the semaphore.

### `tk_get_dev`, `tk_ref_dev`, `tk_oref_dev` and `tk_lst_dev`

Errors:

- The kernel returns `E_NOEXS` for every `devid` that is not a device, as
  `tk_evt_dev` does. The specification lists `E_NOEXS` for it, and the reference
  implementation returns `E_ID` for one outside the table.
- A NULL `devnm` is `E_PAR` (`tk_get_dev`, `tk_ref_dev`).
- In `tk_lst_dev`, a negative `start` or `ndev`, or a NULL `ldev` with an `ndev`
  above 0, is `E_PAR`.
- The specification gives no error for these `E_PAR` cases, and the reference
  implementation returns `E_PAR` for the negative numbers only.

The list of `tk_lst_dev` is in the order of the table entries, which the
specification leaves open. An empty table gives `E_NOEXS` for `start` 0.

Contexts:

- The calls work with interrupts or dispatch disabled and in the quasi-task
  part.
- They return `E_CTX` in the task-independent portion, which the table of
  contexts marks, and before the first task, as the other calls do.

Basis:
[Device management functions](https://tron-forum.github.io/mtk3_spec_jp/device_management_functions.html).

See [kernel behavior](behavior/devices.md#device-information).

### Opening, closing, reading and writing a device

These choices cover `tk_opn_dev`, `tk_cls_dev`, `tk_rea_dev`, `tk_wri_dev`,
`tk_wai_dev`, `tk_srea_dev`, `tk_swri_dev` and `tk_evt_dev`.

#### Tables and names

- The descriptor table has `CFN_MAX_OPNDEV` (16) entries and the request table
  `CFN_MAX_REQDEV` (16). A full table is `E_LIMIT`.
- `E_LIMIT` is also returned when the semaphore that a descriptor owns cannot be
  created. The reference implementation returns `E_SYS`.
- A logical name is the physical name and the number `n` of a subunit, with up
  to 3 digits and at most `L_DEVNM` (8) characters in all. An `n` above
  `nsub - 1` and any other form are `E_NOEXS`.

#### Order of the checks

1. ID and parameters (`E_ID`, `E_PAR`).
2. Context (`E_CTX`, also with interrupts disabled).
3. The state of the descriptor.

#### Driver functions

- A driver function runs with interrupts enabled as the quasi-task portion of the
  caller.
- A driver with no start, wait or event function gets `E_NOSPT` for the call
  that needs it. A missing open, close or abort function is skipped.
- With `TDA_TMO_U` the driver gets microseconds.
- The abort function is called outside the critical section, one task at a time.

#### An open or a call that overlaps another call

- An open of a unit is `E_BUSY` while another `tk_opn_dev()` sets up a
  descriptor of the same unit, and while a `tk_cls_dev()` of the unit is in its
  last step, where the close function runs. The caller can retry once that call
  has returned.
- A close waits until the task has left the driver function.
- The descriptor is `E_ID` for new calls while it closes.

#### A task that ends in `tk_opn_dev()` or `tk_cls_dev()`

Such a task leaves no descriptor: the kernel frees it. The specification says
nothing about a task that ends there.

The exception is a descriptor with a request whose packet the driver still
holds. It stays for good with that request, so that the packet is never handed
out again. `tk_opn_dev()` of its unit and a delete of its device return
`E_BUSY`.

#### A task that ends inside an abort function that it called

The kernel finishes the abort calls of the task, so those calls hold up neither
a close nor `tk_wai_dev()`. The requests that the task was aborting can be
aborted again by a close (also one that is already waiting) or by a task
exception.

#### A task that ends inside an abort function that its own close called

When a task ends inside an abort function that its own `tk_cls_dev()` called,
the close stays unfinished. The specification says nothing about a task that
ends there. The abort function runs in a task and the end-of-task code runs with
interrupts disabled, so no other task takes over.

- The call whose abort was cut short and the calls not yet aborted get no abort.
  No task exception aborts them either.
- The descriptor stays closing, `E_ID` for `tk_cls_dev()`, until the last of
  those calls leaves the driver or its task ends.

Basis:
[Device management functions](https://tron-forum.github.io/mtk3_spec_jp/device_management_functions.html).
It gives `E_BUSY` only for the exclusive open modes (Table 1) and says nothing
about an open that overlaps the open or close function.

See [kernel behavior](behavior/devices.md#device-io).

### 64-bit and microsecond device calls

These choices cover `tk_rea_dev_du`, `tk_wri_dev_du`, `tk_srea_dev_d`,
`tk_swri_dev_d` and `tk_wai_dev_u`.

- A `start_d` that a `W` (signed 32-bit) cannot hold is `E_PAR` for a driver
  without `TDA_DEV_D`. The check comes after the descriptor is known to be open
  and before the open mode (`E_OACV`), because it needs the driver.
- The open mode also applies to attribute data.
- A limit in µs for a driver without `TDA_TMO_U` is rounded up to whole ms, as
  the specification says. It is at most `INT_MAX` ms (about 24.8 days) because a
  `TMO` cannot hold more. The specification does not say what happens above
  that.
- The calls are `E_CTX` where `tk_rea_dev`, `tk_wri_dev`, `tk_srea_dev`,
  `tk_swri_dev` and `tk_wai_dev` are.

Basis:
[Device management functions](https://tron-forum.github.io/mtk3_spec_jp/device_management_functions.html).
The reference implementation has none of these calls, so the specification is
the only source.

See [kernel behavior](behavior/devices.md#device-io).

### `tk_sus_dev`

- The count that forbids suspending goes up to 65535 (`E_QOVR` beyond). The
  specification asks for 255 at least.
- Devices that are not disks are suspended first and resumed last, as the
  reference implementation orders them. The specification only says that every
  device is suspended.
- No lock stops other calls during the suspend.
- The result of the event functions is ignored.

Basis:
[Device management functions](https://tron-forum.github.io/mtk3_spec_jp/device_management_functions.html).

See [kernel behavior](behavior/devices.md#device-io).

## Interrupts and I/O

### `tk_def_int`, `EnableInt` and `DisableInt`

[Interrupts](interrupts.md) describes how these calls behave where the
specification leaves the behavior open, for example for a bad interrupt number
or level.

Basis:
[SM interrupt chapter](https://tron-forum.github.io/mtk3_spec_jp/interrupt_management_functions_sm.html).

### `SetCtrlIntLevel` and `GetCtrlIntLevel`

The range and the order of the levels:

- The level runs from `INTLEVEL_EI` (1) to `INTLEVEL_DI` (the highest priority of
  the interrupt controller plus 1: 8 on `qemu-virt`, 16 on `pico2w`).
- A higher level lets fewer sources through.
- A level outside that range is cut to the nearest one, because the controller
  takes no higher level.

The level in a handler:

- `GetCtrlIntLevel` in a handler is the priority of its source plus 1 (or the
  level in force at the trap if that is higher).
- The level from before the interrupt is back when the handler returns, so a
  level set in a handler ends then.
- A handler cannot lower the level below the priority of its own source plus 1.
  This keeps the nesting within the priorities of the controller, 7 on a PLIC and
  15 on Xh3irq.
- On a PLIC that floor follows the priority that the source has at the call. On
  Xh3irq it is the level with which the handler was entered, because the source
  still asks for an interrupt and would otherwise run its handler a second time
  inside the first.

Basis: the specification leaves the range of the level, the value of
`INTLEVEL_DI` and the order of the levels to the implementation ([Interrupt
management chapter
(SM)](https://tron-forum.github.io/mtk3_spec_jp/interrupt_management_functions_sm.html)).

### `SetCacheMode` and `ControlCache`

- `include/sys/cache.h` defines the values of `CM_OFF`, `CM_WB`, `CM_WT`,
  `CM_CONT`, `CC_FLUSH` and `CC_INVALIDATE`.
- The kernel returns `E_NOSPT` for a valid mode that the target cannot set and
  for a bit it does not know.
- It returns `E_PAR` for both cache modes at once and for a `ControlCache` mode
  of 0.
- The calls touch no state, so they work in the task-independent portion too.
- For Flash on the Pico 2 W they succeed without an effect on its
  [XIP cache](behavior/cache-and-power.md#the-xip-cache-of-the-pico-2-w).

Basis
([Memory cache chapter](https://tron-forum.github.io/mtk3_spec_jp/memory_cache_control_functions.html)):

- The specification gives no values for these six names.
- It leaves open whether an unavailable mode is `E_NOSPT` or `E_PAR`.
- It marks the task-independent portion as unavailable but lists no error code
  for it.

### `WaitUsec` and `WaitNsec`

- The kernel promises that a wait ends no sooner than the time asked and goes on
  for at most a few timer counts (100 ns each) more when nothing interrupts it.
- An interrupt that runs during the wait makes it longer.
- Under QEMU the cost of a read of the timer adds to this.

Basis: the specification gives only an approximate accuracy
([I/O access chapter](https://tron-forum.github.io/mtk3_spec_jp/io_port_management_functions.html)).

### Physical timers

- `StartPhysicalTimer` on a timer that runs starts it again from 0.
- `StopPhysicalTimer` on a stopped timer returns `E_OK`.
- When a call of a cyclic timer's handler is late by one period or more, the
  handler is called once and the missed periods are skipped.
- A handler can be defined, replaced and removed while the timer runs.
- `TA_ASM` handlers are called as a function that takes `exinf`, like `TA_HLNG`
  ones.
- The five calls return `E_CTX` in the task-independent portion.
  `StartPhysicalTimer` returns it with interrupts disabled too.

[Physical timers](behavior/physical-timers.md) gives the details.

Basis: the specification leaves the number of the timers, their clocks and their
highest counts to the implementation. It describes neither a start of a running
timer nor a late handler call, and marks the task-independent portion as
unavailable but lists no error code for it
([Physical timer chapter](https://tron-forum.github.io/mtk3_spec_jp/physical_timer_functions.html)).

### `in_d` and `out_d`

A 64-bit access is split into two 32-bit volatile accesses, lower half first.

Basis:
[I/O access chapter](https://tron-forum.github.io/mtk3_spec_jp/io_port_management_functions.html).

## Debugger support

### `TK_SUPPORT_DBGSPT`

The profile item is true, and all 48 calls exist. Without DS object names, which
is the default, two of them only report that there is nothing to use:
`td_ref_dsname` and `td_set_dsname` return `E_NOSPT`.

The specification supports each call only when the item is true, and a true item
says that the interface is there. So a debugger that tests the item can link,
and an error code tells it which function the kernel lacks.

Basis: the
[μT-Kernel/DS functions chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_ds_functions.html)
lists `TK_SUPPORT_DBGSPT` among the service profiles that all have to be enabled
for each call.

### `td_get_reg` and `td_set_reg`

- The calls refuse what `tk_get_reg` and `tk_set_reg` refuse, except that an ISR
  is not refused.
- For an ISR, `TSK_SELF` is an ID that no task has (`E_ID`), and the task it
  interrupted is the running task (`E_OBJ`), as the specification says for the
  task-independent portion.
- A debugger can call them with interrupts or dispatch disabled. They restore
  the interrupt state they found and never enable dispatch.
- As `tk_set_reg` does, `td_set_reg` returns `E_PAR` for a pc whose bit 0 is set
  and for a sp other than the task's. Both `td_` calls return `E_OBJ` for a
  dormant task, as the `tk_` calls do.

Basis: the
[μT-Kernel/DS functions chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_ds_functions.html)
says that:

- `td_get_reg` and `td_set_reg` are equivalent to `tk_get_reg` and `tk_set_reg`.
- `TSK_SELF` is not allowed.
- The running task gives `E_OBJ`.
- The calls are available in the task-independent portion.

See [kernel behavior](behavior/debugger-support.md#td_get_reg-and-td_set_reg).

### `td_lst_tsk` and the ten calls like it

- A NULL `list` with `nent` above 0 returns `E_PAR`.
- A `nent` of 0 or less writes nothing and returns the count, with any `list`.
- `td_lst_tsk` includes the idle task and the initial task, which the kernel
  creates at start.

Basis:

- The
  [μT-Kernel/DS functions chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_ds_functions.html)
  says that the call stores at most `nent` IDs, returns the number in use, and
  that a result above `nent` means that not all IDs were stored.
- It lists no error code and says that errors such as `E_PAR` that can always
  occur are left out of the list.
- The reference implementation writes through the NULL pointer.

See
[kernel behavior](behavior/debugger-support.md#td_lst_tsk-and-the-ten-calls-like-it).

### `td_rdy_que` and the eight queue calls

- A NULL `list` with `nent` above 0 returns `E_PAR`.
- A `nent` of 0 or less writes nothing and returns the count, with any `list`.
- The checks run in the order ID, list, object (`E_ID`, `E_PAR`, `E_NOEXS`).
- `td_rdy_que` returns `E_PAR` for a priority outside 1 to `CFN_MAX_PRI`,
  `TPRI_RUN` (0) included, as the specification gives `E_PAR` for an unusable
  `pri`.
- The calls work in the task-independent portion and with interrupts disabled.
  They walk the queue with interrupts disabled, so the list is that of one
  moment.

Basis:

- The
  [μT-Kernel/DS functions chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_ds_functions.html)
  says that the list holds at most `nent` IDs from the head of the queue in its
  order.
- It says that the result is the number of tasks, and that a result above `nent`
  means that not all IDs were stored.
- It says that `td_rdy_que` lists the tasks in the running and ready states of
  priority `pri`.
- It lists no error for a NULL `list`, and the reference implementation writes
  through the NULL pointer.

See
[kernel behavior](behavior/debugger-support.md#td_rdy_que-and-the-eight-queue-calls).

### `td_get_utc` and the five calls like it

- A NULL `tim` or `tim_u` returns `E_PAR`. A NULL `ofs` is allowed and left out.
- The calls do not return `E_CTX` to an ISR or before the first task, unlike the
  `tk_get_` calls.
- The time since the tick edge in `ofs` is below one tick because a pending tick
  is counted in the time. The specification allows a longer `ofs` after a late
  timer interrupt.
- The ms calls add to `ofs` the part of a millisecond below `tim` that
  `tk_set_utc_u` sets, so that `tim` plus `ofs` is the time.

Basis:

- The
  [μT-Kernel/DS functions chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_ds_functions.html)
  says that `tim` is the time of the `tk_get_` call and that `ofs` is the time
  from it in ns.
- It says that the call is available in the task, quasi-task and
  task-independent portions.
- It lists only `E_OK`. The reference implementation writes through a NULL `tim`
  or `tim_u`.

See
[kernel behavior](behavior/debugger-support.md#td_get_utc-and-the-five-calls-like-it).

### `td_ref_dsname` and `td_set_dsname`

The names are off by default, because they take 8 bytes of RAM for each object.
`TKM_USE_DSNAME` turns them on, and `TK_SUPPORT_DSNAME` follows it.

- Without names the calls return `E_NOSPT` for every argument, and the create
  calls refuse `TA_DSNAME`. `E_NOSPT` tells a debugger that no object has a name
  to ask for.
- With names, `td_ref_dsname` writes 9 bytes, and `td_set_dsname` reads up to 8
  characters or to a `'\0'`. The characters are not checked.
- An ID out of range is `E_ID`, and a NULL name is `E_PAR`. The checks are in
  the order type, ID, NULL name, existence and `TA_DSNAME`.
- `TN_POR`, which the specification reserves, is `E_PAR` like an unknown type.

Basis:

- The
  [μT-Kernel/DS functions chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_ds_functions.html)
  lists `TK_SUPPORT_DSNAME` as the service profile of both calls, and says that
  a name is valid for an object made with `TA_DSNAME`.
- It limits a name to 8 bytes without the `'\0'`, says that the kernel does not
  check the characters, and asks for an area of 9 bytes to read a name into.
- It lists `E_PAR`, `E_NOEXS` and `E_OBJ` (no `TA_DSNAME`) in no order, and does
  not say what a NULL name or an ID out of range gives.
- The reference implementation answers `E_NOSPT` without object names.

See
[kernel behavior](behavior/debugger-support.md#td_ref_dsname-and-td_set_dsname).

### `td_hok_dsp` and `td_hok_int`

- The calls return `E_OK` for any argument, as the specification says, and a
  NULL pointer clears the hook. On a
  [board without an interrupt controller](interrupts.md#boards-without-a-plic),
  where no interrupt handler can be defined, `td_hok_int` returns `E_NOSPT`.
- A NULL routine of a pair is not called.
- `td_hok_dsp` calls `stop()` and `exec()` for every switch, including the
  switch that follows `tk_ext_tsk` and `tk_exd_tsk`. There `stop()` gets the
  state the task is in (`TTS_DMT`, or 0 for a task that no longer exists).
- `td_hok_int` takes effect for the interrupts that start after the call, only
  for `TA_HLNG` handlers. A `TA_ASM` handler is not hooked.

Basis: the
[Trace functions chapter](https://tron-forum.github.io/mtk3_spec_jp/trace_functions.html)
says that `stop()` gets 0 for a task that does not exist and that the hooks of
the interrupt are for handlers defined by `tk_def_int`.

See
[kernel behavior](behavior/debugger-support.md#td_hok_svc-td_hok_dsp-and-td_hok_int).

### `td_ref_tsk` and the fourteen calls like it

Errors and contexts:

- The calls give the packet of the `tk_ref_` call of the object, so the errors
  and their order are those of that call: `E_ID`, `E_PAR`, then `E_NOEXS`.
- Six `tk_ref_` calls refuse an ISR with `E_CTX`: `tk_ref_tex`, `tk_ref_mtx`,
  `tk_ref_mbf`, `tk_ref_mpf`, `tk_ref_mpl` and `tk_ref_ssy`. `tk_ref_ssy` also
  refuses the code before the first task. Their `td_` calls refuse neither.
- `TSK_SELF` is accepted from a task. From an ISR it is `E_ID`, as no task is
  the caller.

The stack that `td_ref_tsk` reports:

- It is the buffer that `tk_cre_tsk` was given: `stksz` is its size and `istack`
  its end.
- `istack` is above the frame on which `tk_sta_tsk` starts the task, so it is
  not the stack pointer of the task (`td_get_reg` gives that).
- The kernel has no system stack, so `sstksz` and `isstack` do not exist
  (`TK_HAS_SYSSTACK` is false).

Basis:

- The
  [μT-Kernel/DS functions chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_ds_functions.html)
  says that each `td_ref_` call is equivalent to the `tk_ref_` call and is
  available in the task and the task-independent portions.
- It says that the stack area of `td_ref_tsk` is `istack - stksz` up to
  `istack`: the stack ends at `istack` and runs down by `stksz`.
- The reference implementation gives the same end for the system stack.

See
[kernel behavior](behavior/debugger-support.md#td_ref_tsk-and-the-fourteen-calls-like-it).

## General rules

### Parameter packets

Packets omit the fields that disabled service-profile features would use. The
build checks the layout of the fields kept, for RV32 and for RV64.

The fixed-size link header of a mailbox message follows the rule for
implementation-defined message headers.

Basis:
[Packet-format rules](https://tron-forum.github.io/mtk3_spec_jp/system_calls.html).

### Unsupported features

Error codes for unsupported subfunctions, and the optional parameter and
attribute checks, follow the adaptation rules. For `tk_cre_tsk`:

- `tk_cre_tsk` returns `E_NOSPT` when `TA_USERBUF` is omitted, because automatic
  buffer allocation is unsupported (`TK_SUPPORT_AUTOBUF` false). At the time of
  the review, it returned `E_RSATR`.
- `TA_USERSTACK` also returns `E_NOSPT`, even with `TA_RNG0` where the
  specification lists `E_PAR`.
- `TA_SSTKSZ` returns `E_RSATR`.

Basis:
[Error-code adaptation rules](https://tron-forum.github.io/mtk3_spec_jp/list_of_error_codes.html).

See [API support status](api-support-status.md).
