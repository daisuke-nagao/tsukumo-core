# Tasks

These are the rules for how the kernel creates, ends, suspends and wakes tasks,
and for what `tk_ref_tsk` reports about them.
[Kernel behavior](../behavior.md) defines the terms, such as ISR, and the context
that the wait calls need.

## Task stacks

The application supplies the stack of every task. Pass its start in `bufptr`
and its size in `stksz` to `tk_cre_tsk`, with the attribute `TA_USERBUF`. This
example creates one task on its own static buffer; give each other task its own
buffer as well:

```c
#include <tk/tkernel.h>

static _Alignas(16) UB stack[2048];

static void worker(INT stacd, void *exinf) {
  (void)stacd;
  (void)exinf;
}

ID create_worker(void) {
  T_CTSK task = {
      .tskatr = TA_HLNG | TA_USERBUF,
      .task = (FP)worker,
      .itskpri = 1,
      .bufptr = stack,
      .stksz = sizeof stack,
  };
  return tk_cre_tsk(&task);
}
```

Keep the buffer allocated and writable until the task is deleted.

### Checks on the packet and the buffer

`tk_cre_tsk` checks, in this order:

1. The packet is NULL: `E_PAR`.
2. `tskatr` has an invalid bit: `E_RSATR`. `TA_SSTKSZ` is one, also together
   with `TA_USERSTACK`.
3. `TA_USERSTACK` is set or `TA_USERBUF` is missing: `E_NOSPT`.
4. A field breaks one of these rules: `E_PAR`.
   - `task` and `bufptr` are not NULL.
   - `itskpri` is 1 to `CFN_MAX_PRI`.
   - `stksz`, the size in bytes, is greater than the size of the initial
     register frame, 128 on RV32 and 256 on RV64, plus the floating-point
     registers with `TA_FPU` (see [Stack size](#stack-size)).
   - The end of the buffer, `bufptr` plus `stksz`, does not wrap the address
     space and is 16-byte aligned. The start needs no alignment.
5. The kernel has no free task control block: `E_LIMIT`.

Step 4 has the only checks on the buffer. `tk_cre_tsk` does not check that it
stays clear of the kernel's data, the stacks of other tasks, the boot and
interrupt stacks or the code. Every task runs in machine mode whatever its
`TA_RNG0` to `TA_RNG3` attribute, in the single privileged execution
environment of the [implementation choices](../spec-conformance-choices.md#protection-levels-in-tk_cre_tsk),
so a task can write anywhere in RAM.

The end must be aligned because the
[RISC-V psABI integer calling convention](https://riscv-non-isa.github.io/riscv-elf-psabi-doc/#integer-cc)
requires a 16-byte aligned stack pointer at procedure entry. The kernel uses the
end of the buffer as the upper end of the stack and does not round it down.

Two of these results differ from the reference implementation:

- A missing `TA_USERBUF` is `E_NOSPT`, because the kernel cannot allocate a
  stack and the specification describes `E_NOSPT` for unsupported use of
  `TA_USERBUF`. The reference implementation returns `E_PAR`.
- `TA_USERSTACK` is `E_NOSPT`, as the specification's description of `E_NOSPT`
  lists, because the kernel has no separate user stack. The result is the same
  with `TA_RNG0`, where the specification asks for `E_PAR`, because the
  unsupported feature is reported first. The public header defines
  `TA_USERSTACK` and `TA_SSTKSZ` with the specification's values. The reference
  implementation defines neither macro and returns `E_RSATR` for both bits when
  reserved-attribute checking is enabled.

### Stack size

The size check leaves room for the initial frame and some stack space only, and
the 2048 bytes of the example are not a recommendation. Add up:

- The deepest use of the task, including call frames.
- 128 bytes on RV32, or 256 on RV64, below that point, for the frame saved when
  an interrupt preempts the task.

`tk_cre_tsk` also reserves the same number of bytes at the top of the buffer for
the task's initial register frame, which `tk_sta_tsk` writes there each time it
starts the task.

For a task created with `TA_FPU`, it reserves the top of the buffer for the
floating-point registers `f0` to `f31` and `fcsr`, and the frame lies below them.
They take 144 bytes on a CPU without the D extension, and 272 on one with it.
Each start sets these registers to 0. The size check counts both parts: a stack of
272 bytes or less is `E_PAR` for `rv32imafc`, and one of 528 bytes or less for
`rv64imafdc`.

A task that has a [task exception handler](task-exceptions.md) needs more, since
the handler can start wherever an interrupt can preempt the task. Below the
frame of that interrupt, which the sum above already has, add from top to
bottom:

| Item                                         | Bytes on RV32                                                                                                            | Bytes on RV64                                                                                   |
| -------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------ | ----------------------------------------------------------------------------------------------- |
| Record that the kernel keeps for the handler | 48                                                                                                                       | 80                                                                                              |
| Floating-point registers, in a `TA_FPU` task | 272 with the D extension, 144 without it                                                                                 | 272 with the D extension, 144 without it                                                        |
| Frame of the entry routine `tkmc_tex_run`    | 32 in `debug`, `debug-lto`, `debug-const-off`, `debug-isr-stack-check-off` and `debug-fpu`; 16 in the other RV32 presets | 64 in `debug-rv64` and `debug-rv64-fpu`; 32 in `release-lto-rv64-fpu`; 16 in `release-lto-rv64` |
| Deepest use of the handler                   | Depends on the handler                                                                                                   | Depends on the handler                                                                          |
| Frame of an interrupt inside the handler     | 128                                                                                                                      | 256                                                                                             |

A handler that has started and not returned stays on the stack, and the kernel
sets no limit on how many do. Each of these adds the frame of an interrupt and
the first four rows again:

- The handler of code 0 over another handler.
- The handler that `tk_end_tex(TRUE)` starts with codes pending.
- The handler that starts for a code raised after `tk_end_tex` has ended a
  handler that has not yet returned.

The specification names the last two in its notes on `tk_end_tex`.

## Deleting a task and ending another task

`tk_del_tsk` deletes a dormant task. `tk_ter_tsk` ends a task other than the
caller.

### Deleting a task with tk_del_tsk

The entry of the deleted task in the task table goes to the end of the free list.
So `tk_cre_tsk` hands out the entry, and its ID, again only after the entries in
front of it.

The stack buffer belongs to the caller throughout, and the kernel does not use it
once the task is deleted.

### Ending a task with tk_ter_tsk

The task becomes dormant at the priority that `tk_cre_tsk` gave it, whatever
`tk_chg_pri` set since. A later `tk_sta_tsk` starts it at its entry.

The target may be in any state except dormant:

- A ready task leaves the ready queue. A task that the scheduler had preempted
  does not run again.
- A waiting task leaves the wait queue of its object and the timer queue.
- A task that the scheduler had chosen for a switch that is still pending, for
  example one started with interrupts disabled, does not run: the call chooses
  the next task again.

The mutexes that the task holds go to the tasks that wait for them, as when a
task ends with `tk_ext_tsk`. A waiter that outranks the caller runs before the
call returns.

What the task took stays taken: the units of a semaphore and the blocks of a
memory pool that it had acquired are not given back.

### Tasks that the ended task held back

The wait of a waiting task ends as it does for `tk_rel_wai`, so that the tasks
this one held back go on:

- Under `TA_FIRST`, a semaphore waiter behind it whose request now fits takes its
  units.
- When it was the first sender of a message buffer, the messages behind it go
  into the ring.
- When it was the first waiter of a variable-size memory pool, the waiters behind
  it take the free memory as far as their requests fit.

This happens in the call, so the time with interrupts disabled grows with the
bytes sent (see [mbf-di-budget.md](../../developer/notes/mbf-di-budget.md)) and
with the number of areas of the pool if `TKM_MPL_ALLOCATOR` is
`TKM_MPL_BEST_FIT`.

### Contexts

Neither call waits, so a task with interrupts disabled may call them, and they
leave the interrupt state as it was. Before the first task starts they work as in
a task, except that `tk_ter_tsk` picks no next task and asks for no switch (see
[making a task ready before the first task](../behavior.md#making-a-task-ready-before-the-first-task)).

The specification marks the task-independent portion × for both calls, and this
kernel refuses them there, as it does `tk_chg_pri`: an ISR gets `E_CTX` after
the ID check, before the kernel looks at the task.

For `tk_ter_tsk` the refusal also keeps out a race. The task that a handler
interrupted could be the target, and the switch at the end of the handler would
save the context of the ended task over a restart that the handler had made.
`tk_ext_tsk` avoids the same race by switching at once.

### Errors

Both calls check in this order, and a refusal changes nothing:

1. The ID: `E_ID`.
2. The context: `E_CTX`.
3. Whether the task exists: `E_NOEXS`.
4. The state of the task: `E_OBJ`.

| Call         | `E_OBJ` for                                        |
| ------------ | -------------------------------------------------- |
| `tk_del_tsk` | A task that is not dormant                         |
| `tk_ter_tsk` | A dormant task, the calling task and the idle task |

The idle task must stay ready when all other tasks wait.

`TSK_SELF` is not accepted: from a task it is `E_OBJ`, and from an ISR or before
the first task it is `E_ID` (see
[TSK_SELF](../api-support-status.md#tsk_self)).

### Tests

| Test                                         | What it checks                                                                                                                                                                                                                                                                                                  |
| -------------------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `test/host/test_task_terminate.c`, on the PC | The order of the checks, every queue that an ended task leaves, what the end of each kind of wait does to the tasks behind it, and the hand-over of mutexes.                                                                                                                                                    |
| `task-terminate` QEMU suite                  | An ended task does not run again, whether it was preempted, waiting for a semaphore, waiting with a time limit or chosen for a pending switch; the hand-over of a mutex to a waiter that runs before the call returns; the reuse of the entry and the stack of a deleted task; and `E_CTX` in an alarm handler. |

## Referring to a task with tk_ref_tsk

`tk_ref_tsk` fills a `T_RTSK` packet with the state of a task. It is not a wait
call: a task may call it with interrupts disabled, an ISR may call it, and it
changes nothing.

### Fields of T_RTSK

| Field               | Value                                                                                                                                                                              |
| ------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `exinf`             | As given to `tk_cre_tsk`.                                                                                                                                                          |
| `tskpri`, `tskbpri` | The current and the base priority. They are equal until a mutex raises the current one.                                                                                            |
| `tskstat`           | `TTS_RUN`, `TTS_RDY`, `TTS_WAI`, `TTS_SUS`, `TTS_WAS` or `TTS_DMT`, see below.                                                                                                     |
| `tskwait`, `wid`    | The wait factor and the ID of the object waited for, 0 when the task does not wait.                                                                                                |
| `wupcnt`            | The queued wake-up requests, 0 for a dormant task.                                                                                                                                 |
| `suscnt`            | The forced-wait requests that `tk_rsm_tsk` has not undone, 0 unless the task is suspended (`TTS_SUS` or `TTS_WAS`).                                                                |
| `waitmask`          | The factors that `tk_dis_wai` has banned and `tk_ena_wai` has not lifted, also for a dormant task (see [disabling waits](#disabling-waits-with-tk_dis_wai)).                       |
| `texmask`           | The task exceptions that `tk_ena_tex` has enabled and `tk_dis_tex` has not disabled, bit n for code n, 0 for a task without a handler (see [task exceptions](task-exceptions.md)). |
| `tskevent`          | The task events that have occurred, bit n - 1 for event n, 0 for a dormant task (see [task events](task-events.md)).                                                               |

For `tskstat`:

- `TTS_NODISWAI` is added to `TTS_WAI` and `TTS_WAS` for a task that waits for an
  object made with `TA_NODISWAI`.
- An ISR that asks about the task it interrupted gets `TTS_RUN`, even when the
  task has begun a wait that the switch has not taken yet, unless that task is
  suspended.

For `tskwait` and `wid`:

- A task in `TTS_WAS` waits, so these are the fields of its wait.
- `tk_slp_tsk`, `tk_dly_tsk` and `tk_wai_tev` have no object, so `wid` is 0 for
  them.

### Errors

`tk_ref_tsk` checks in this order, and a refusal writes nothing into the packet:

1. `tskid`: `E_ID`.
2. The packet: `E_PAR`.
3. Whether the task exists: `E_NOEXS`.

`TSK_SELF` names the calling task; from an ISR or before the first task it
returns `E_ID`.

### Tests

| Test                                   | What it checks |
| -------------------------------------- | -------------- |
| `test/host/test_task_ref.c`, on the PC | `tk_ref_tsk`   |

## Changing the priority of a task with tk_chg_pri

`tk_chg_pri` sets the base priority of a task, and its current priority with
it (the two differ only once mutexes change the current one). `TPRI_INI` (0)
means the priority given to `tk_cre_tsk`.

### How long the priority lasts

The priority lasts until the task ends. A task that ends, by `tk_ext_tsk`, by
returning or by `tk_ter_tsk`, is back at the priority of `tk_cre_tsk`. A priority
set while the task is dormant is the one the next start uses.

### Ready and running tasks

A ready or running task goes to the end of the ready queue of the new priority.
So a task that passes its own priority gives up the processor to the tasks of its
level, and does nothing if it has no peer.

The move to the end happens only when the current priority is the new base
priority after the call, as the specification applies the change of order only
when the two priorities are equal.

A task that a mutex keeps above the new base priority runs at the priority the
mutexes give it. If that priority stays, the task does not move. If it changes,
the task goes where a mutex puts it (see
[locking and unlocking mutexes](mutexes.md#locking-and-unlocking-mutexes)).

### Waiting tasks

A task that waits on a queue in the order of priority goes behind the tasks of
its new priority on that queue. These queues are:

- `TA_TPRI` semaphores, event flags and mailboxes,
- the send queue of a `TA_TPRI` message buffer,
- `TA_TPRI` memory pools,
- mutexes other than `TA_TFIFO`.

A queue under `TA_TFIFO` keeps its order.

A new first task can go on where the old one held the others back:

- Under `TA_FIRST`, a semaphore waiter whose request now fits takes its units at
  once.
- A message buffer sender whose message now fits sends it.
- The first waiter of a variable-size memory pool takes the free memory if its
  request fits.

This happens in the call, so the time with interrupts disabled grows with the
bytes sent, as for a time-out (see
[mbf-di-budget.md](../../developer/notes/mbf-di-budget.md)), and with the number
of areas of a pool if `TKM_MPL_ALLOCATOR` is `TKM_MPL_BEST_FIT`.

### Contexts

A task may call `tk_chg_pri` with interrupts enabled or disabled.

An ISR may not call it: the specification's context table marks the
task-independent portion ×. From an ISR:

- An ID out of range and `TSK_SELF` are `E_ID`, as the specification's text says.
- A priority out of range is `E_PAR`.
- Any other call returns `E_CTX` and changes nothing.

### Errors

The checks run in this order, and a refusal changes nothing:

1. `tskid`: `E_ID`.
2. `tskpri`: `E_PAR`.
3. The context: `E_CTX`.
4. Whether the task exists: `E_NOEXS`.
5. The priority is above the ceiling of a `TA_CEILING` mutex that the task holds
   or waits for: `E_ILUSE` (see
   [locking and unlocking mutexes](mutexes.md#locking-and-unlocking-mutexes)).

### Tests

| Test                                        | What it checks                                                                                                                                                                                              |
| ------------------------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `test/host/test_task_priority.c`, on the PC | `tk_chg_pri`                                                                                                                                                                                                |
| `task-priority` QEMU suite                  | The priority of a task that has ended, the switch to a task that `tk_chg_pri` raises above the caller, the switch to a peer when a task passes its own priority, and a semaphore wait that the change ends. |

## Waking a task with tk_wup_tsk

`tk_wup_tsk` uses the ISR state, not `MIE`, to tell a call from a task apart
from a call from an ISR.

| Caller and target                                        | Result                                                                                                     |
| -------------------------------------------------------- | ---------------------------------------------------------------------------------------------------------- |
| A task wakes itself, with interrupts enabled or disabled | `E_OBJ`. Nothing changes.                                                                                  |
| An ISR wakes the task it interrupted                     | The call queues a wake-up request for that task. If 4095 requests are already queued, it returns `E_QOVR`. |
| Any context wakes another task                           | Allowed                                                                                                    |

### Tests

| Test                        | What it checks                                    |
| --------------------------- | ------------------------------------------------- |
| `wakeup-context` QEMU suite | Calls `tk_wup_tsk` from the real timer interrupt. |

[wakeup-context-mutation.md](../../developer/notes/wakeup-context-mutation.md)
records which faults in this check the tests detect.

## Cancelling wake-up requests and suspending tasks

### Cancelling wake-up requests with tk_can_wup

`tk_can_wup` returns how many wake-up requests `tk_wup_tsk` has queued for a
task, and clears them. It changes nothing else: the task keeps its state, and no
task switch follows.

### Suspending and resuming

`tk_sus_tsk` suspends a task other than the caller. The specification calls this
state forced waiting (SUSPENDED). The task does not run until `tk_rsm_tsk` or
`tk_frsm_tsk` resumes it.

Each `tk_sus_tsk` adds one request, up to `TK_SUSPEND_MAXCNT` (4095), and the
next one returns `E_QOVR`. `tk_rsm_tsk` undoes one request, `tk_frsm_tsk` undoes
all of them, and the task is resumed when the last request is undone.
`tk_ref_tsk` reports the requests in `suscnt`.

A suspended task keeps its priorities and its queued wake-up requests, and
`tk_chg_pri` works on it as on any other task. `tk_ter_tsk` ends it, and its
requests with it.

### Ready and running tasks under suspension

A ready or running task leaves its ready queue (`TTS_SUS`), and the switch goes
to the next ready task.

When it is resumed, it goes to the end of the ready queue of its priority, as the
specification says of a resumed task, and runs at once if it outranks the caller.

### Waiting tasks under suspension

A task that waits keeps its wait (`TTS_WAS`, the specification's
WAITING-SUSPENDED state). It stays on the wait queue of its object and on the
timer queue, and keeps its time limit.

The suspension changes nothing about the wait:

- A signal, a message, a flag set, `tk_wup_tsk` or a time limit ends it by the
  same rules.
- A waiter for a mutex still lends its priority to the holder.
- The queue keeps its order.

When the wait ends, whatever the cause, the task is suspended (`TTS_SUS`) and not
ready. It keeps the result of its wait call (`E_OK`, `E_TMOUT`, `E_RLWAI`,
`E_DISWAI` or `E_DLT`) for when it runs again.

A resume before the wait ends puts the task back to waiting (`TTS_WAI`), as it
was, and no switch follows.

### Handlers and disabled interrupts

Any context may call `tk_sus_tsk`. A handler may suspend the task it
interrupted, and the switch at the end of the handler goes to the next ready
task. That task may have called a wait call whose switch is not taken yet: it is
then waiting and suspended.

When a task with interrupts disabled calls `tk_sta_alm` with an `almtim` of 0,
the alarm handler runs at once and may suspend that task. The task then goes on
running, suspended, until it enables interrupts, where the switch is made. The
specification leaves calls made with interrupts disabled to the implementation.

`tk_can_wup`, `tk_rsm_tsk` and `tk_frsm_tsk` return `E_CTX` in a handler and
change nothing, as the specification marks the task-independent portion × for
them.

### Errors

The calls check in this order, and a refusal changes nothing:

1. The ID: `E_ID`.
2. The context, for `tk_can_wup`, `tk_rsm_tsk` and `tk_frsm_tsk`: `E_CTX`.
3. Whether the task exists: `E_NOEXS`.
4. The state of the task: `E_OBJ`.
5. `tk_sus_tsk` only, dispatch is disabled and a handler names the running task:
   `E_CTX`.
6. `tk_sus_tsk` only, the requests: `E_QOVR`.

Step 5 follows the specification: the switch away from the running task could not
be made.

| Call                        | `E_OBJ` for                                        |
| --------------------------- | -------------------------------------------------- |
| `tk_can_wup`                | A dormant task                                     |
| `tk_sus_tsk`                | A dormant task, the calling task and the idle task |
| `tk_rsm_tsk`, `tk_frsm_tsk` | The calling task, and a task that is not suspended |

For `tk_rsm_tsk` and `tk_frsm_tsk`:

- The calling task gets `E_OBJ` even when it is suspended while it runs with
  interrupts disabled (see
  [handlers and disabled interrupts](#handlers-and-disabled-interrupts)).
- A task that is not suspended is a dormant task, a ready task or a task that
  waits and is not suspended.

`tk_can_wup` accepts `TSK_SELF` from a task. The other three do not: `TSK_SELF`
is `E_OBJ` from a task, and `E_ID` from a handler or before the first task (see
[TSK_SELF](../api-support-status.md#tsk_self)).

### Tests

| Test                                       | What it checks                                                                                                                                                       |
| ------------------------------------------ | -------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `test/host/test_task_suspend.c`, on the PC | The order of the checks, the queues a task leaves or joins, the switches the calls ask for, and the end of each kind of wait for a task that waits and is suspended. |
| `test/host/test_task.c`                    | `tk_can_wup`                                                                                                                                                         |
| `test/host/test_mutex.c`                   | A mutex that is unlocked while its first waiter is suspended.                                                                                                        |
| `task-suspend` QEMU suite                  | A suspended task does not run, a sleeper that is suspended is not made ready when its sleep ends, and a handler suspends the task it interrupted.                    |
| `system-state` QEMU suite                  | The `E_CTX` of a handler that names the running task while dispatch is disabled.                                                                                     |

## Disabling waits with tk_dis_wai

`tk_dis_wai(tskid, waitmask)` stops a task from waiting for the factors in
`waitmask`, and `tk_ena_wai(tskid)` lifts the ban on every factor. Each
`tk_dis_wai` adds its factors to those that are banned already, and
`tk_ref_tsk` reports the sum in `waitmask`. `TK_SUPPORT_DISWAI` is true.

### Wait factors

`waitmask` is an OR of the factors `TTW_SLP`, `TTW_DLY`, `TTW_SEM`, `TTW_FLG`,
`TTW_MBX`, `TTW_MTX`, `TTW_SMBF`, `TTW_RMBF`, `TTW_MPF`, `TTW_MPL` and `TTW_EV1`
to `TTW_EV8`, and of `TTX_SVC`. Any other bit is `E_PAR`, including the reserved
`TTW_CAL`, `TTW_ACP` and `TTW_RDV`. The kernel has no extended SVC, so `TTX_SVC`
is stored and reported and does nothing else.

Each wait call has one factor, except `tk_wai_tev`, which has one for each
event it waits for:

| Wait call    | Factor                                                                            |
| ------------ | --------------------------------------------------------------------------------- |
| `tk_slp_tsk` | `TTW_SLP`                                                                         |
| `tk_dly_tsk` | `TTW_DLY`                                                                         |
| `tk_wai_sem` | `TTW_SEM`                                                                         |
| `tk_wai_flg` | `TTW_FLG`                                                                         |
| `tk_rcv_mbx` | `TTW_MBX`                                                                         |
| `tk_loc_mtx` | `TTW_MTX`                                                                         |
| `tk_snd_mbf` | `TTW_SMBF`                                                                        |
| `tk_rcv_mbf` | `TTW_RMBF`                                                                        |
| `tk_get_mpf` | `TTW_MPF`                                                                         |
| `tk_get_mpl` | `TTW_MPL`                                                                         |
| `tk_wai_tev` | `TTW_EV1` to `TTW_EV8`: event n has `TTW_EVn` (see [task events](task-events.md)) |

### Refusing a wait call

A wait call for a banned factor returns `E_DISWAI`. The call changes nothing and
writes no output parameter.

It returns `E_DISWAI` also with `TMO_POL` and when the request could be met at
once, as the specification says:

| Call                                                         | Effect                               |
| ------------------------------------------------------------ | ------------------------------------ |
| `tk_snd_mbf` into a buffer with room                         | Sends nothing                        |
| `tk_wai_sem` on a semaphore with enough units                | Takes none                           |
| `tk_get_mpf` on a pool with a free block                     | Takes none                           |
| `tk_get_mpl` on a pool with a free area that holds the block | Takes none                           |
| `tk_slp_tsk`                                                 | Leaves its queued wake-up request    |
| `tk_wai_tev`                                                 | Leaves the events that have occurred |

`tk_dly_tsk(0)` returns `E_DISWAI` too.

The kernel checks the ban in this place among the other errors:

1. The arguments: `E_ID` and `E_PAR`, which includes `cnt` above `maxsem`,
   `msgsz` above `maxmsz` and `blksz` above the largest block of the pool.
2. The context: `E_CTX`.
3. The object: `E_NOEXS`.
4. The ban: `E_DISWAI`.
5. The state of the object: the `E_OBJ` of a second task at a `TA_WSGL` flag and
   the `E_ILUSE` of a mutex that the caller holds already.

### Releasing a waiting task

A task that waits for a banned factor leaves the wait when `tk_dis_wai` runs, and
its wait call returns `E_DISWAI` without a write to an output parameter. A task
that waits for another factor goes on waiting.

The task becomes ready, and runs before the `tk_dis_wai` call returns if it
outranks the caller. A task that waits and is also suspended (`TTS_WAS`) becomes
suspended (`TTS_SUS`), and gets `E_DISWAI` when `tk_rsm_tsk` lets it run.

The wait ends as for `tk_rel_wai`: the task leaves the queue of its object and
the timer queue, and the tasks that it held back go on:

- Under `TA_FIRST`, a semaphore waiter behind it whose request now fits takes its
  units.
- When it was the first sender of a message buffer, the messages behind it go
  into the ring.
- When it was the first waiter of a variable-size memory pool, the waiters behind
  it take the free memory, as far as their requests fit.
- The holder of a `TA_INHERIT` mutex loses the priority that the task lent.

This happens in the call, so the time with interrupts disabled grows with the
bytes sent (see [mbf-di-budget.md](../../developer/notes/mbf-di-budget.md)) and
with the number of areas of the pool if `TKM_MPL_ALLOCATOR` is
`TKM_MPL_BEST_FIT`.

### Objects with TA_NODISWAI

`TA_NODISWAI` exempts an object. `tk_cre_sem`, `tk_cre_flg`, `tk_cre_mbx`,
`tk_cre_mtx`, `tk_cre_mbf`, `tk_cre_mpf` and `tk_cre_mpl` accept it, and a wait
for an object made with it is neither refused nor ended, whatever the ban says.
`tk_ref_tsk` adds `TTS_NODISWAI` to the `tskstat` of a task that waits for such
an object (in `TTS_WAI` or `TTS_WAS`).

`tk_slp_tsk` and `tk_dly_tsk` have no object, so a ban of `TTW_SLP` or `TTW_DLY`
always applies.

### Duration of a ban

The ban lasts until `tk_ena_wai` or until the task ends. A task that ends with
`tk_ext_tsk` or `tk_ter_tsk` is dormant with no ban, and `tk_cre_tsk` gives a
new task none. A ban that a call sets for a dormant task stays, and applies from
the start by `tk_sta_tsk`, as the specification says.

### Return value of tk_dis_wai

`tk_dis_wai` returns what the task waits for after the call, in the bits of
`tskwait` of `tk_ref_tsk`. That is 0 for a task that does not wait and for a task
that the call released.

### Contexts

Neither `tk_dis_wai` nor `tk_ena_wai` waits, so a task may call them with
interrupts disabled, and they leave the interrupt state as it was.

The specification marks the task-independent portion ×, and this kernel refuses a
handler with `E_CTX`, as it does `tk_chg_pri`.

`TSK_SELF` names the calling task, and is `E_ID` from a handler or before the
first task (see [TSK_SELF](../api-support-status.md#tsk_self)).

### Errors

`tk_dis_wai` and `tk_ena_wai` check in this order, and a refusal changes nothing:

1. The ID: `E_ID`.
2. For `tk_dis_wai`, the `waitmask`: `E_PAR`.
3. The context: `E_CTX`.
4. Whether the task exists: `E_NOEXS`.

### Tests

| Test                                       | What it checks                                                                                                                                                                                                                                                                                 |
| ------------------------------------------ | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `test/host/test_wait_disable.c`, on the PC | The factors accepted, the order of the checks in each context, `TSK_SELF`, the end of a ban with its task, the refusal by each of the eleven wait calls, the exemption of `TA_NODISWAI` objects, the value that `tk_dis_wai` returns for a task in each state, and the queues after a release. |
| `wait-disable` QEMU suite                  | How long a ban lasts, what a released task gets back from each wait call, and that a task that waits for another factor or for an exempt object goes on.                                                                                                                                       |
