# Debugger support

This page describes the calls of μT-Kernel/DS, whose names start with `td_`: what
each one returns, in which context a debugger may call it, and what the trace
hooks report. [Kernel behavior](../behavior.md#terms-used-on-these-pages) defines
the shared terms, such as ISR and task-independent portion.

## Rules for all calls

The calls are declared in `<tk/dbgspt.h>`, which includes `<tk/tkernel.h>`.

A debugger may call them from the task-independent portion, from a task
exception handler and with interrupts or dispatch disabled. They restore the
interrupt state they found and never enable dispatch.

`TK_SUPPORT_DBGSPT` is true: the kernel provides all 48 calls of the
specification. Two of them, [`td_ref_dsname()` and
`td_set_dsname()`](#td_ref_dsname-and-td_set_dsname), return `E_NOSPT` with the
default configuration (see the
[conformance review](../spec-conformance-choices.md#td_ref_dsname-and-td_set_dsname)).

The specification ties `td_lst_ssy()` and `td_ref_ssy()` to `TK_SUPPORT_SUBSYSTEM`
as well, which is false. The kernel provides them all the same, as it does
`tk_def_ssy()` and `tk_ref_ssy()` (see [subsystems](subsystems.md)).

## td_get_reg and td_set_reg

`td_get_reg()` and `td_set_reg()` read and write the registers of a task as
[`tk_get_reg()` and `tk_set_reg()`](task-registers.md) do. They take the same
packets, refuse the same calls in the same order, and return `E_PAR` for the same
values.

### Contexts

They differ from the `tk_` calls in the context:

- An ISR is not refused with `E_CTX`.
- TSK_SELF (0) from a task is `E_OBJ`, as the task is the caller. From an ISR it
  is `E_ID`, as no task is the caller and 0 is no task ID.
- The task that an ISR interrupted is the running task, and is `E_OBJ`.

### Tests

`test/host/test_regops.c` checks:

- every refusal in order with nothing changed, from a task, from an ISR and
  before the first task,
- that the calls give and take what the `tk_` calls do, from a task and an ISR,
  with interrupts on and off,
- the `E_PAR` values from an ISR.

The `regops` QEMU suite calls them from an alarm handler on a task that waits.

## td_lst_tsk and the ten calls like it

These calls list the IDs of the objects of one kind that exist: `td_lst_tsk()`,
`td_lst_sem()`, `td_lst_flg()`, `td_lst_mbx()`, `td_lst_mtx()`, `td_lst_mbf()`,
`td_lst_mpf()`, `td_lst_mpl()`, `td_lst_cyc()`, `td_lst_alm()` and
`td_lst_ssy()`. Each takes `ID list[]` and `INT nent`.

### Result and list

The IDs go into `list[0]` and on, in ascending order, at most `nent` of them.
Nothing is written after `list[nent - 1]`.

The result is the number of objects that exist. A result above `nent` means that
the list is incomplete.

A `nent` of 0 or less writes nothing and gives the count, whatever `list` is.

### Objects that the application did not create

The lists include the objects that the kernel makes for itself, so a debugger may
see an ID that the application never created:

- the idle task, and the initial task while it exists,
- the semaphore that the device management makes when a task first waits,
- the semaphore of each open device,
- the semaphore of each fast lock,
- the event flag of each fast multi-lock,
- the pool of `Kmalloc()`, which the first call makes.

A subsystem exists while its priority is not 0.

### Errors

A NULL `list` with a `nent` above 0 is `E_PAR`, the only error.

### Contexts

The calls work from the task-independent portion and change nothing. A call
disables interrupts while it walks the table, so the list is that of one moment.

### Linked modules

Each call is in the file of the objects it lists. An application that calls
`td_lst_sem()` therefore links `semaphore.c` (see
[Kernel modules that are linked only when used](../../developer/library-structure.md#kernel-modules-that-are-linked-only-when-used)).

### Tests

`test/host/test_dbgspt_list.c` checks, for each of the eleven calls:

- the list after objects are made and one is deleted,
- a full table,
- a list that is too short, and a NULL list,
- a call from a task, from an ISR and with interrupts disabled.

## td_ref_tsk and the fourteen calls like it

These calls refer to the state of one object: `td_ref_tsk()`, `td_ref_tex()`,
`td_ref_sem()`, `td_ref_flg()`, `td_ref_mbx()`, `td_ref_mtx()`, `td_ref_mbf()`,
`td_ref_mpf()`, `td_ref_mpl()`, `td_ref_cyc()`, `td_ref_cyc_u()`, `td_ref_alm()`,
`td_ref_alm_u()`, `td_ref_sys()` and `td_ref_ssy()`.

Each gives the packet of the `tk_ref_` call of the same object (`TD_RSEM` is
`T_RSEM`, and so on).

### Fields that td_ref_tsk adds

`td_ref_tsk()` adds these fields to the packet of `tk_ref_tsk()`:

| Field    | Value                                  |
| -------- | -------------------------------------- |
| `task`   | The start address of the task          |
| `stksz`  | The size of its stack                  |
| `istack` | The end of its stack, `bufptr + stksz` |

The stack is the buffer that `tk_cre_tsk()` was given, and it grows down from
`istack`. The values stay while the task exists, whatever its state.

`istack` is not the stack pointer of the task: `td_get_reg()` gives that. The
frame on which `tk_sta_tsk()` starts the task is the top of that stack.

The kernel has no system stack, so `sstksz` and `isstack` do not exist.

The call reads the values of `tk_ref_tsk()` and of the added fields together,
with interrupts disabled, so they belong to the same task state.

### Errors

The calls return the same errors in the same order as the `tk_ref_` calls, and
write nothing when they refuse. The ID is checked before the packet.

TSK_SELF (0) from a task is that task. From an ISR it is `E_ID`, as no task is the
caller and 0 is no task ID.

### Contexts

The calls work from a task, from the task-independent portion and with interrupts
disabled. `td_ref_ssy()` also works before the first task starts.

`tk_ref_tex()`, `tk_ref_mtx()`, `tk_ref_mbf()`, `tk_ref_mpf()`, `tk_ref_mpl()` and
`tk_ref_ssy()` return `E_CTX` to an ISR; the `td_` calls do not.

### Tests

`test/host/test_dbgspt_ref.c` checks:

- for the twelve calls that take an object ID, the packet from a task, from an ISR
  and with interrupts off against the `tk_ref_` call, and the refusals in order
  with nothing written, also for a deleted object,
- `td_ref_ssy()` before the first task,
- `td_ref_sys()` and `td_ref_tex()` in each context,
- `td_ref_tsk()` for the added fields, for a task in every state, and for
  TSK_SELF,
- `td_ref_tsk()` for a task whose fields all differ: a priority that a mutex
  raised, a wait for a semaphore, a suspension, queued wakeups, an event, a
  disabled wait factor and an enabled exception.

The `regops` QEMU suite calls `td_ref_tsk()`, `td_ref_mtx()` and `td_ref_sys()`
from an alarm handler, where `tk_ref_mtx()` gives `E_CTX`.

## td_rdy_que and the eight queue calls

These calls list the tasks that wait for an object: `td_sem_que()`,
`td_flg_que()`, `td_mbx_que()`, `td_mtx_que()`, `td_smbf_que()`, `td_rmbf_que()`,
`td_mpf_que()` and `td_mpl_que()`. `td_rdy_que()` lists the tasks of one priority
that can run. Each takes `ID list[]` and `INT nent` after the object ID (or the
priority).

### Result and list

The IDs go into `list[0]` and on, from the head of the queue, at most `nent` of
them. Nothing is written after `list[nent - 1]`.

The result is the number of tasks in the queue. A result above `nent` means that
the list is incomplete.

A `nent` of 0 or less writes nothing and gives the count, whatever `list` is.

### Order of a wait queue

A wait queue is in the order of arrival, or in the order of priority for an object
made with `TA_TPRI`. Tasks of one priority are in the order of arrival. The
semaphore, event flag, mailbox, mutex and memory pool queues follow the attribute
of their object.

`td_smbf_que()` and `td_rmbf_que()` give the two queues of one message buffer. The
receive queue is always in the order of arrival, as `TA_TPRI` is for the send
queue only.

### Tasks that td_rdy_que lists

`td_rdy_que()` lists the running task and the ready tasks of the priority, in the
order of the ready queue. A task that waits, is suspended or is dormant is not in
it.

- The running task is first in the queue of its own priority, unless
  `tk_rot_rdq()` or `tk_chg_pri()` moved it to the end while dispatch was
  disabled.
- The idle task is in the queue of `CFN_MAX_PRI` unless `tk_chg_pri()` moved it.
  Its ID is one the application did not create.

### Errors

The checks run in this order:

1. The ID is out of range: `E_ID`. `td_rdy_que()` has no ID: a priority outside 1
   to `CFN_MAX_PRI` is `E_PAR`, and 0 (`TPRI_RUN`) too.
2. `list` is NULL with a `nent` above 0: `E_PAR`.
3. The object does not exist: `E_NOEXS`.

### Contexts

The calls work from the task-independent portion and change nothing. A call
disables interrupts while it walks the queue, so the list is that of one moment.

### Linked modules

Each call is in the file of its object (`td_rdy_que()` in `task.c`), so an
application that calls `td_sem_que()` links `semaphore.c`.

### Tests

`test/host/test_dbgspt_que.c` checks, for the eight wait queues:

- the order after tasks of different priorities wait, by arrival and by priority,
- the other queue of a message buffer,
- an empty queue, and a short list,
- a task that leaves the queue,
- the refusals in order with nothing changed, also after a delete,
- a call from a task, from an ISR and with interrupts disabled.

For `td_rdy_que()` it checks the states that are listed and not, the rotation of
the queue, a priority out of range, a short list and the contexts.

## td_get_utc and the five calls like it

These calls give a time and the nanoseconds from that time to the time of the
call:

| Calls                                          | Time                                                                             |
| ---------------------------------------------- | -------------------------------------------------------------------------------- |
| `td_get_utc()`, `td_get_tim()`, `td_get_otm()` | That of `tk_get_utc()`, `tk_get_tim()` and `tk_get_otm()`, in milliseconds       |
| The `_u` calls                                 | That of `tk_get_utc_u()`, `tk_get_tim_u()` and `tk_get_otm_u()`, in microseconds |

Setting the time with `tk_set_utc()` moves the UTC and the TRON time, not the
operating time.

### The offset in ofs

`*ofs` holds the nanoseconds from the time returned to the time of the call.

For the `_u` calls this is the time since the last tick edge, as in the
`tk_get_*_u` calls (see [Microsecond calls](system-time.md#microsecond-calls)).

The ms calls add the part of a millisecond below `tim` that `tk_set_utc_u()` or
`tk_set_tim_u()` set (0 to 999 µs), so that `tim` plus `ofs` is the time of the
`_u` call.

### A tick whose interrupt has not run

A tick whose timer interrupt has not run is counted, as in the `tk_get_` calls.
The time since the tick edge is therefore below one tick (10,000,000 ns), and the
time and the offset belong to one moment.

A read does not use up that tick: the timer interrupt counts it once.

### The end of a clock

A clock stops at 2^63 − 1 ms (the ms calls) or 2^63 − 1 µs (the `_u` calls),
measured on the UTC scale.

In the last 10 ms before that and after it, `*ofs` leaves out the time since the
last tick edge. `*ofs` then holds only the part of a millisecond that a set in
µs gave (0 for the `_u` calls). `tim` plus `*ofs` therefore never goes back when
the clock reaches its end.

`tk_get_utc()` and `td_get_utc()` give the same time; only `*ofs` differs.

### Errors

- A NULL `tim` or `tim_u` is `E_PAR` and nothing is written.
- A NULL `ofs` is not an error: the time is written and the offset is left out.

The specification lists only `E_OK`, and the reference implementation writes
through the pointers without a check.

### Contexts

Unlike the `tk_get_` calls, the `td_get_` calls work from the task-independent
portion and before the first task: they never return `E_CTX`. They also work
with interrupts disabled.

### Tests

`test/host/test_dbgspt_time.c` reads the six clocks:

- at boot, between edges and after an edge whose interrupt has not run,
- after a set of the time,
- from a task, from an ISR, with interrupts disabled and before the first task,
- with a NULL `tim` and a NULL `ofs`.

It also checks that a read leaves a pending tick to the timer interrupt, and that
the time plus `*ofs` does not go back at the end of a clock.

## td_ref_dsname and td_set_dsname

A DS object name has up to 8 characters and tells a debugger which object it
sees. `TKM_USE_DSNAME` in the
[configuration](../../developer/library-structure.md#ds-object-names) turns the
names on. It is 0 by default. `TK_SUPPORT_DSNAME` is true when it is 1.

### Without object names

With `TKM_USE_DSNAME` set to 0, both calls return `E_NOSPT` for every `type`,
`id` and `dsname`, as the reference implementation does without object names.
They check no argument, write nothing and change nothing. The create calls
refuse `TA_DSNAME` with `E_RSATR`. The calls exist so that a debugger links.

### With object names

With `TKM_USE_DSNAME` set to 1, these objects can have a name:

| Object                    | `type`   |
| ------------------------- | -------- |
| Task                      | `TN_TSK` |
| Semaphore                 | `TN_SEM` |
| Event flag                | `TN_FLG` |
| Mailbox                   | `TN_MBX` |
| Mutex                     | `TN_MTX` |
| Message buffer            | `TN_MBF` |
| Fixed-size memory pool    | `TN_MPF` |
| Variable-size memory pool | `TN_MPL` |
| Cyclic handler            | `TN_CYC` |
| Alarm handler             | `TN_ALM` |

An object has a name if it was created with `TA_DSNAME`. The create call copies
the name from `dsname` of the packet. The kernel accepts any character and any
name, an empty one and one that another object has too.

- `td_ref_dsname()` writes 9 bytes: the name, filled up to 8 characters with
  `'\0'`, and a `'\0'`. The area of the caller must have 9 bytes.
- `td_set_dsname()` and the create call read 8 characters. They stop at a
  `'\0'`, so a shorter string is enough.

Both calls check in this order, and a refused call writes nothing:

1. `type` is not in the specification, or is `TN_POR`: `E_PAR`.
2. `id` is out of range: `E_ID`. `TSK_SELF` names the calling task. In an ISR it
   is out of range.
3. `dsname` is NULL: `E_PAR`.
4. The object does not exist: `E_NOEXS`.
5. The object was created without `TA_DSNAME`: `E_OBJ`.

The two calls do not link the code of an object that the application does not
use. Every `id` in range of such a type is `E_NOEXS`.

### Contexts

Both calls work from a task, from an ISR and with interrupts disabled.

### Tests

`test/host/test_dsname.c` runs on a kernel with object names. It covers an
empty, a short and a full name, each context, and for every type in the table a
changed name, each error and the order of the checks, and an ID that is used
again. A cyclic handler that `tk_cre_cyc()` calls reads its own name.

`test/consumer` runs on QEMU with object names. It reads the name of a cyclic
handler, gets `E_OBJ` for the initial task, which has no name, and `E_NOEXS` for
a mutex. `consumer-symbols` checks that its ELF has no mutexes, message buffers
and variable-size memory pools.

`test/host/test_dbgspt_name.c` runs without object names and calls both in each
context:

- for every object type of the specification, the reserved type and numbers that
  are no type,
- for an object that exists, one that does not and IDs out of range,
- with a NULL name.

## td_hok_svc, td_hok_dsp and td_hok_int

These calls install the routines that trace system calls, task switches and
interrupt handlers. Each returns `E_OK`, except that `td_hok_int` returns
`E_NOSPT` and sets nothing on a
[board without an interrupt controller](../interrupts.md#boards-without-a-plic).

- The calls copy the routine pointers, so the packet need not outlive the call.
- A NULL packet clears the hook.
- A NULL routine is skipped.
- The calls work from a task, an ISR and with interrupts disabled.

### System calls: td_hok_svc

A public `tk_` call except `tk_ret_int` runs the two routines:

| Routine | When it runs          | Arguments                                                                                          |
| ------- | --------------------- | -------------------------------------------------------------------------------------------------- |
| `enter` | Before the call       | The negative `TFN_*` code of the call, caller information (`TD_CALINF`) and the original arguments |
| `leave` | When the call returns | The same code, the result and the pointer returned by `enter` (NULL if it did not run)             |

A task can block between these routines. A call that never returns has no
`leave`.

Debugger calls (`td_`), calls that the kernel makes internally and calls from
the routines themselves do not run the routines. This port has no extended SVC
entry.

#### Changing the hook during a call

`leave` is read again when the call returns:

- If the hook (or its `leave`) is cleared during the call, `leave` does not run.
- If a `leave` is installed during the call, it runs with a NULL pointer, because
  it never saw the `enter` of that call.
- Every `td_hok_svc` call during the call, from a task or an interrupt handler,
  makes the pointer NULL. This holds for a pair installed again with the same
  `enter` too.
- If no routine is installed on entry, the wrapper (the code around each call
  that runs the routines) tail-calls the implementation. A hook installed during
  that call therefore does not trace its return.

The kernel counts the calls of `td_hok_svc`. The wrapper reads `enter` together
with this count, and later `leave` together with the count again, each time with
interrupts disabled. An interrupt therefore cannot change the hook between the
read of a routine and the read of the count.

The wrapper reads from one word whether a routine is installed. It therefore
does not take a NULL `enter` of one installation and a NULL `leave` of the next
one for a hook without routines.

#### Stack and context of the system call routines

The routines run on the caller's stack. A task runs them in its [quasi-task
portion](../interrupts.md#quasi-task-portion). Allow room for the frames of the
wrapper and the routines when sizing stacks.

### Task switches: td_hok_dsp

Every task switch calls `stop(tskid, tskstat)` for the task that leaves and then
`exec(tskid)` for the one that starts. Both run with dispatch and interrupts
disabled.

`tskstat` is the state the task has stopped in: `TTS_RDY`, `TTS_WAI`, `TTS_SUS`,
`TTS_WAS` or `TTS_DMT`. It is 0 for a task that `tk_exd_tsk` removed.

- A switch to the task that already runs does not call the routines.
- The switch at the end of a task (`tk_ext_tsk`, `tk_exd_tsk`) is a switch like
  the others.
- The start of the first task of the system is not hooked, since no hook can be
  set before it.

#### Stack and allowed calls of the switch routines

The routines run on the stack that is in use:

- For a switch that `schedule()` makes at the end of an interrupt, the interrupt
  stack, with one more kernel frame per interrupt level.
- For the switch at the end of a task, the stack of the ending task.

As the specification says, the routines call `td_` calls only and no `tk_` call:

- At the end of a task, a call such as `tk_sta_tsk` or `tk_cre_tsk` would reuse
  the stack or the control block that the routine runs on.
- A call such as `tk_dis_dsp` would leave the next task with dispatch disabled.

### Interrupt handlers: td_hok_int

One pair of routines serves all interrupt numbers. The routines run around each
`TA_HLNG` handler that `tk_def_int` defined, with the number the handler gets:

| Routine        | When it runs       | Interrupt state            |
| -------------- | ------------------ | -------------------------- |
| `enter(intno)` | Before the handler | Interrupts disabled        |
| `leave(intno)` | After the handler  | The state the handler left |

- A handler that starts after the call is hooked. One that is already running is
  not.
- A handler that was hooked and clears the hook still gets its `leave()`.
- A `TA_ASM` handler and the timer interrupt, which is not an external one, are
  not hooked.

#### Stack and allowed calls of the interrupt routines

The routines run on the interrupt stack, with one more kernel frame per interrupt
level. They run as part of the interrupt handler and call what an interrupt
handler may call.

### Tests

`test/host/test_dbgspt_hook.c` checks:

- the interrupt hook around a handler, for every source, replacement and clearing,
  a NULL routine, the end of the interrupt, and a hook set or cleared by a
  handler,
- the call of the dispatch hook as `schedule()` makes it, with every state,
- each call in each context.

The PC unit tests also check the arguments and result of a traced call, the
caller's state and clearing the system call hook.

The `timer-switch` QEMU suite checks that a microsecond delay preserves the
pointer that `enter` returned across a task switch. These QEMU cases check the
other two hooks:

| Suite          | Case                                                   | What it checks                                                                      |
| -------------- | ------------------------------------------------------ | ----------------------------------------------------------------------------------- |
| `timer-switch` | `dispatch_hook_reports_each_switch`                    | Switches made by `schedule()` and by the end of a task                              |
| `interrupt`    | `hook_runs_around_hlng_handler_and_stops_when_cleared` | The order, the interrupt number, interrupts disabled in `enter()`, and the clearing |
| `interrupt`    | `hook_does_not_touch_ta_asm_handlers`                  | `TA_ASM` handlers are not hooked                                                    |

## Cost of the hook checks

Even with no routines installed, the dispatch and interrupt hooks add
instructions while interrupts are disabled. The system call hook checks run in
the caller's interrupt state.

The table shows RV32 `minstret` samples on QEMU virt 9.2.50 with Clang 21.1.8 and
`-icount shift=5,sleep=off`:

| Interval                    | Debug without checks | Debug with checks | Release without checks | Release with checks |
| --------------------------- | -------------------: | ----------------: | ---------------------: | ------------------: |
| Task switch in `schedule()` |                   26 |                58 |                     15 |                  32 |
| UART interrupt preparation  |                  160 |               178 |                     38 |                  44 |
| `tk_get_tid()` call         |                   23 |                44 |                      7 |                  28 |

The samples exclude trap entry, register restoration and the execution of the
routines. They measure instructions on these paths, not elapsed time or a
worst-case bound.

### How to repeat the measurement

Use `handler_runs_with_its_interrupt_number` in the `interrupt` suite. Compare
builds with and without the dispatch and interrupt hook checks.

1. For the interrupt sample, read `minstret` with a compiler memory barrier at
   entry to `tkmc_prepare_external_interrupt()` and just before its final `EI`.
2. For the switch sample, call `tk_dly_tsk(1)` after the second UART interrupt and
   cleanup. Read the last switch sample, taken from entry to `schedule()` until
   just before `tkmc_resume_frame()`.
3. For the system call sample, use three consecutive `minstret` reads with
   compiler memory barriers after the delay. Call `tkmc_impl_tk_get_tid()` between
   the first two and `tk_get_tid()` between the last two. The direct call measures
   the implementation without the public wrapper.
4. Store each difference in a volatile word and print it outside the measured
   interval.
