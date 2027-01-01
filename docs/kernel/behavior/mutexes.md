# Mutexes

This page tells you what the mutex calls check and return, and at which priority
a task that holds a mutex runs.

## Creating and deleting mutexes

### Checks of `tk_cre_mtx`

`tk_cre_mtx` checks, in this order:

1. The packet is NULL: `E_PAR`.
2. The attributes: `E_RSATR`.
3. The ceiling: `E_PAR`.
4. The context is an ISR: `E_CTX`.
5. The number of mutexes: `E_LIMIT`.

### Attributes

The two low bits of `mtxatr` are the protocol: `TA_TFIFO`, `TA_TPRI`,
`TA_INHERIT` or `TA_CEILING`. `TA_NODISWAI` is accepted (see
[disabling waits](tasks.md#disabling-waits-with-tk_dis_wai)). `TA_DSNAME` is
`E_RSATR` without
[object names](debugger-support.md#td_ref_dsname-and-td_set_dsname).

Under `TA_CEILING` the ceiling must be 1 to `CFN_MAX_PRI`. The other protocols
do not read it.

### Deleting a mutex

`tk_del_mtx` checks, in this order:

1. The ID: `E_ID`.
2. The context is an ISR: `E_CTX`.
3. The mutex does not exist: `E_NOEXS`.

When you delete a mutex, each task that waits for it gets `E_DLT`, and the task
that holds the mutex stops holding it.

### Contexts

A task with interrupts disabled may call `tk_cre_mtx` and `tk_del_mtx`. Both
calls change nothing when they refuse. As for message buffers, the specification
lists the task-independent portion as not allowed for either.

### Tests

`test/host/test_mutex.c` on the PC, and the `mutex` QEMU suite.

## Locking and unlocking mutexes

### Checks of `tk_loc_mtx`

`tk_loc_mtx` checks, in this order:

1. The ID: `E_ID`.
2. The time limit is below `TMO_FEVR`: `E_PAR`.
3. The context is an ISR, a task with interrupts or dispatch disabled, or
   start-up code before the first task: `E_CTX`.
4. The mutex does not exist: `E_NOEXS`.
5. The task banned `TTW_MTX`: `E_DISWAI`, unless the mutex was made with
   `TA_NODISWAI` (see
   [disabling waits](tasks.md#disabling-waits-with-tk_dis_wai)).
6. The task holds the mutex already: `E_ILUSE`, also with `TMO_POL` and
   `TMO_FEVR`. The task would wait for itself.

Under `TA_CEILING` a task whose base priority is above the ceiling gets
`E_ILUSE` as well, with any limit and also when the mutex is held.

### Waiting for a mutex

A free mutex is locked at once. Otherwise `TMO_POL` returns `E_TMOUT`, and with
another limit the task waits in the queue of the mutex:

- by arrival for `TA_TFIFO`,
- by priority for the other protocols.

The wait ends in one of these ways:

| Cause                          | Result     |
| ------------------------------ | ---------- |
| The task gets the mutex        | `E_OK`     |
| The limit passes               | `E_TMOUT`  |
| `tk_rel_wai`                   | `E_RLWAI`  |
| `tk_dis_wai`                   | `E_DISWAI` |
| `tk_del_mtx` deletes the mutex | `E_DLT`    |

### Unlocking

`tk_unl_mtx` is not a wait call, so a task with interrupts disabled may call it.
It checks, in this order:

1. The ID: `E_ID`.
2. The context is an ISR: `E_CTX`.
3. The mutex does not exist: `E_NOEXS`.
4. The caller does not hold the mutex: `E_ILUSE`.

A refused call changes nothing.

The unlock gives the mutex to the first task in the queue at the same time as it
ends the wait of that task. It switches to that task if the task now outranks
the caller. A mutex that nobody waits for becomes free.

A task that ends with `tk_ext_tsk`, `tk_exd_tsk` or `tk_ter_tsk` unlocks every
mutex it holds (`tkmc_mtx_unlock_all`). Each goes to its first waiter as for
`tk_unl_mtx`.

### Priority of the holder

The current priority of a task is always the highest of:

- its base priority,
- the ceilings of the `TA_CEILING` mutexes that it holds,
- the priorities of the first waiters of the `TA_INHERIT` mutexes that it holds.

So a task that holds a `TA_CEILING` mutex runs at the ceiling if that is above
its priority (the strict rule of the specification).

The kernel works out the current priority again at each of these events:

- each unlock,
- the delete of a held mutex,
- the hand-over to a waiter,
- a time-out or release of a waiter,
- `tk_chg_pri`.

The priority of a task that ends is not worked out, since it goes back to the
priority of `tk_cre_tsk`.

When a mutex moves a running task to another level, the task keeps the processor
against the tasks of that level. The specification leaves that order open, and
the other order would cause a task switch that gains nothing. A ready task goes
to the end of its new level.

### Priority inheritance

Under `TA_INHERIT` the holder also runs at the priority of the first waiter of
the mutex, as long as that is above the holder's own priority. The first waiter
has the highest priority of the waiters. The holder's priority follows the
waiters:

- A task that begins to wait lifts the holder.
- When a waiter leaves without the mutex (time limit, `tk_rel_wai`,
  `tk_dis_wai`), the kernel works out the holder's priority again.
- When the priority of a waiter changes (`tk_chg_pri`), the kernel works out the
  holder's priority again.
- When the mutex is deleted, its waiters no longer raise the holder's priority.

A waiter whose priority changes moves in the wait queue of the mutex, behind the
tasks of its new priority.

The effect is transitive: when the holder itself waits for an inheriting mutex,
its new priority is passed on to the holder of that mutex, and so on. The walk
stops where a priority does not change, and after at most `CFN_MAX_TSKID` tasks.

Tasks that wait for each other's mutexes are deadlocked, which the kernel does
not look for. The walk still ends, but each task keeps the highest priority of
the others until a time limit or `tk_rel_wai` frees one.

All this happens in the call, with interrupts disabled, so the time grows with
the length of the chain and with the mutexes that a task holds (see
[mutex-di-budget.md](../../developer/notes/mutex-di-budget.md)).

### Referring to a mutex

`tk_ref_mtx` checks, in this order:

1. The ID: `E_ID`.
2. The packet is NULL: `E_PAR`.
3. The context is an ISR: `E_CTX`.
4. The mutex does not exist: `E_NOEXS`.

A refusal writes nothing into the packet. The call reports:

| Field   | Meaning                                                               |
| ------- | --------------------------------------------------------------------- |
| `exinf` | As created.                                                           |
| `htsk`  | The task that holds the mutex, or 0.                                  |
| `wtsk`  | The first task in the wait queue, which the next unlock serves, or 0. |

`tk_ref_mtx` is not a wait call. A task with interrupts disabled may call it,
and interrupts stay disabled. Start-up code before the first task may call it
too.

### Tests

| Tests                         | What they cover                                                                                                                                      |
| ----------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------- |
| `test/host/test_mutex.c` (PC) | Every refusal, the hand-over order of each protocol, the end of a wait and of a task, and the queue and holder checks of `host_check_kernel_queues`. |
| `mutex` QEMU suite            | The mutex calls on the target.                                                                                                                       |
