# Kernel behavior

This page is for application and board developers. It describes what this
kernel does when startup fails, which calls work in which context, and how long
mailbox calls keep interrupts disabled. Where the specification leaves a choice
to the implementation, the page states the choice this kernel makes. The
specification is the official Japanese [μT-Kernel 3.0 specification
Ver.3.00.01](https://tron-forum.github.io/mtk3_spec_jp/index.html). For a
call-by-call review against it, see the
[specification review](spec-conformance-review.md). For interrupt handlers, see
[interrupts.md](interrupts.md).

## Terms used on this page

| Term | Meaning |
| --- | --- |
| Current task | The task that is running. There is none before the first task starts. |
| Interrupts enabled | The `MIE` bit of the `mstatus` register is set. `MIE` is the global interrupt-enable bit of RISC-V machine mode. `DI()` clears it, and `EI()` puts back the state that `DI()` saved. |
| `mie` | A separate RISC-V register with one enable bit for each interrupt source (timer, software, external). It is not the `MIE` bit. |
| ISR state | The CPU is inside one of the kernel's trap entries: the timer interrupt, an external interrupt, or the software interrupt that switches tasks. ISR stands for interrupt service routine. The trap entries count themselves in `tkmc_isr_depth`, and `tkmc_in_isr()` is true while that count is not 0. Each entry takes its count off before the interrupted task resumes. |
| Dispatch disabled | The state between `tk_dis_dsp` and `tk_ena_dsp`. The kernel makes no task switch in it. Interrupts stay enabled, so handlers still run. It does not depend on `MIE`. |
| Task-independent portion | The specification's name for code that runs outside any task, such as an interrupt handler. In this kernel it is code that runs in the ISR state. See [System Calls](https://tron-forum.github.io/mtk3_spec_jp/system_calls.html#system_call_possible_from_task_independent_portion) in the specification. |
| Weak hook | A function that the kernel defines with the `weak` attribute. A board replaces it by defining a function of the same name; the linker then uses the board's version. |
| `wfi` | The RISC-V "wait for interrupt" instruction. The default hooks stop the system in a loop of `wfi`. |
| `tkmc_` prefix | Marks a name that belongs to this kernel's own interface and is not part of the μT-Kernel API. |
| PLIC | The platform-level interrupt controller of the QEMU `virt` machine, which delivers external interrupts. The level of `EnableInt` is a PLIC priority, 1 to 7. |
| TCB | Task control block, the kernel's record of one task. `tk_exd_tsk` and `tk_del_tsk` return the TCB to a free list, and `tk_cre_tsk` reuses it. |

The ISR state does not depend on `MIE`. A handler that turns interrupts on with
`EI()` is still in the ISR state, and a task that calls `DI()` is still a task.
The kernel supports a single hart (RISC-V hardware thread) only.

## Startup failure

Startup stops if the kernel cannot create or start the initial task (the task
that calls `usermain()`) or the idle task. It stops with interrupts disabled,
before scheduling starts and before the timer starts. The kernel does not undo
the steps that succeeded and does not retry.

To find out which step failed, read `tkmc_last_startup_failure` in
[`kernel/panic.h`](../../kernel/panic.h) with a debugger. It holds the stage
that failed and the error code that the failing call returned:

| `stage` value | Failed step |
| --- | --- |
| `TKMC_STARTUP_NONE` | No startup failure was recorded. |
| `TKMC_STARTUP_INITIAL_CREATE` | Creating the initial task |
| `TKMC_STARTUP_INITIAL_START` | Starting the initial task |
| `TKMC_STARTUP_IDLE_CREATE` | Creating the idle task |
| `TKMC_STARTUP_IDLE_START` | Starting the idle task |

This record is separate from `tkmc_last_trap`, which records a fatal CPU
exception or an interrupt-stack overflow.

After recording the failure, the kernel calls the weak hook
`tkmc_startup_panic(stage, error)`. The default waits forever in a `wfi` loop.
A board can replace it to report the failure. The replacement is entered with
interrupts disabled and must keep them disabled, must not call task APIs, and
must not return.

Tests: the six `startup-*` QEMU suites. Five of them make one startup call fail
through test-only link wrappers, which redirect a call to a test version in
that test program only (the linker's `--wrap` option). They check the record
and that no later startup step runs. `startup-idle-start-mie` injects the
failure with interrupts enabled, and `startup-success` checks normal startup
through the same wrappers. The [CTest result rules](../developer/testing.md#how-ctest-decides-a-result)
list the required startup markers.

## Task stacks

`tk_cre_tsk` returns `E_PAR` for a null creation packet. It then rejects
invalid attribute bits, including `TA_SSTKSZ`, with `E_RSATR`. If those
checks pass, it returns `E_NOSPT` for `TA_USERSTACK` or a missing
`TA_USERBUF`. Its `bufptr` must point to writable storage supplied by the
caller. `stksz` is the buffer size in
bytes and must be greater than the RV32 128-byte initial register frame. The
numeric address sum of the buffer start and `stksz` must not wrap the address
space and must be 16-byte aligned. Only the end has this alignment requirement.
After validating the attributes, `tk_cre_tsk` returns `E_PAR` for a NULL buffer,
a size of 128 bytes or less, a wrapping sum, or a misaligned end.

These are the only checks on the buffer. `tk_cre_tsk` does not check that it
stays clear of the kernel's data, the stacks of other tasks, the boot and
interrupt stacks or the code. It reserves the top 128 bytes of the buffer for
the task's initial register frame, which `tk_sta_tsk` writes there each time it
starts the task. Every task runs in machine mode whatever its
`TA_RNG0` to `TA_RNG3` attribute, in the single privileged execution
environment of the [specification review](spec-conformance-review.md#defined-choices),
so a task can write anywhere in RAM.

The [RISC-V ILP32 psABI integer calling convention](https://riscv-non-isa.github.io/riscv-elf-psabi-doc/#integer-cc)
requires the stack pointer to be 16-byte aligned at procedure entry. The kernel
uses the validated end of the supplied buffer as the stack's upper end; it does
not round the end down. Keep the buffer allocated and writable until the task
is deleted. Size it for the task's deepest use, including call frames, and
leave another 128 bytes below that point for a frame saved when an interrupt
preempts the task. The size check leaves room for the initial frame and some
stack space. Choose the runtime capacity for your task rather than relying on
the 2048-byte example below.

A task that has a [task exception handler](#task-exceptions) needs more. The
handler can start wherever an interrupt can preempt the task. Below the
128-byte frame of that interrupt, the kernel puts a record of 48 bytes and a
frame of 128 bytes that enters the handler, and the entry routine `tkmc_tex_run`
has a frame of its own (32 bytes in `debug`, `debug-lto`, `debug-const-off` and
`debug-isr-stack-check-off`, and 16 bytes in the other RV32 presets). So the
deepest use of the task grows by the frame of the interrupt, those 176 bytes,
the frame of `tkmc_tex_run` and the deepest use of the handler, and the 128
bytes for an interrupt inside the handler go below that. A handler that has
started and not returned stays on the stack, and the kernel sets no limit on how
many do. Each of these adds the same again: the handler of code 0 over another
handler, the handler that `tk_end_tex(TRUE)` starts with codes pending, and the
handler that starts for a code raised after `tk_end_tex` has ended a handler
that has not yet returned. The specification names the last two in its notes on
`tk_end_tex`.

This example creates one task on its dedicated static buffer; give each other
task its own buffer as well:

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

## Context rules for wait calls

The wait calls are `tk_slp_tsk`, `tk_dly_tsk`, `tk_wai_sem`, `tk_wai_flg`,
`tk_rcv_mbx`, `tk_snd_mbf`, `tk_rcv_mbf`, `tk_loc_mtx`, `tk_wai_tev`,
`tk_get_mpf` and `tk_get_mpl`. Each needs all of the following when it is
called:

- a current task,
- interrupts enabled,
- dispatch enabled,
- the CPU outside the ISR state.

If any of these is missing, the call returns `E_CTX` after its argument checks.
It changes no task or object state and writes no output parameter. This holds
even when the call would not have waited: a poll (`TMO_POL`), a request that
could succeed at once, or a zero delay (`tk_dly_tsk(0)`).

Because the ISR state is independent of `MIE`, a wait call from a handler that
has turned interrupts on also returns `E_CTX`.

A task that banned the factor of a wait call with `tk_dis_wai` gets `E_DISWAI`
from it, after the checks of the arguments, the context and the object (see
[disabling waits](#disabling-waits-with-tk_dis_wai)).

For `tk_wai_sem`, `maxsem` is the per-semaphore maximum set at creation,
separate from the current available count. With valid arguments and wait
context, a request for an existing semaphore with `cnt > maxsem` returns
`E_PAR` immediately for `TMO_POL`, finite, or `TMO_FEVR` waits, without
changing the count or wait queue. For example, `cnt=2` against `maxsem=1` is
rejected. This differs from temporary unavailability: a within-limit poll can
return `E_TMOUT`, while a finite or endless wait can block. This is a defined
choice; see the [spec-conformance review](spec-conformance-review.md#defined-choices).

`tk_snd_mbf` checks `msgsz > maxmsz` at the same point: `maxmsz` belongs to the
message buffer, so the `E_PAR` comes after the context check and `E_NOEXS`. A
deleted buffer returns `E_NOEXS` even for a size above its old maximum, and a
call in a context that cannot wait returns `E_CTX`. The other `E_PAR` cases
(`msgsz <= 0`, a NULL `msg`, `tmout <= -2`) need no buffer and come before the
context check.

`tk_get_mpl` checks `blksz` against the pool at that point too: a `blksz` above
`mplsz - 8`, the most a pool of `mplsz` bytes can hold, is `E_PAR` after the
context check and `E_NOEXS`. The other `E_PAR` cases (a NULL `p_blk`,
`blksz < 1`, `tmout <= -2`) need no pool and come before the context check.

Tests: the `wait-context` QEMU suite calls each wait call with interrupts
disabled. The `task-context-*` QEMU suites call them from a real timer
interrupt and before the first task starts, when there is no current task. In
the timer handler they also clear every enable bit in `mie`, turn `MIE` on, and
check that each wait call still returns `E_CTX` and changes nothing. These
suites do not call `tk_loc_mtx`, `tk_get_mpf` or `tk_get_mpl`.
`test/host/test_mutex.c`, `test/host/test_fixed_memory_pool.c` and
`test/host/test_variable_memory_pool.c` call them on the PC in the same contexts
as the others, and with dispatch disabled, and the `mutex`, `fixed-memory-pool`
and `variable-memory-pool` QEMU suites cover the waits. The `system-state` QEMU
suite calls `tk_dly_tsk` and `tk_slp_tsk` while dispatch is disabled, and
`test/host/test_wait_context.c` calls every wait call except `tk_loc_mtx`,
`tk_get_mpf` and `tk_get_mpl` then.

## Waiting for event flags

`tk_wai_flg` accepts `TWF_CLR` to clear the full flag pattern after a successful
wait, or `TWF_BITCLR` to clear the bits in `waiptn`. Each may be used alone,
but combining them returns `E_PAR`. The ID range check still takes precedence,
so an out-of-range `flgid` returns `E_ID` first.

## Deleting and referring to event flags, semaphores and mailboxes

`tk_del_flg` deletes an event flag as `tk_del_sem` and `tk_del_mbx` delete
theirs. Every task that waits for the flag ends its wait with `E_DLT`, and the
call asks for a task switch when a released task outranks the caller. The
control block goes back to the free list, so a later `tk_cre_flg` can return the
same ID; until then a call that names it returns `E_NOEXS`.

`tk_ref_flg`, `tk_ref_sem` and `tk_ref_mbx` fill a packet with the state of one
object:

| Call | Packet | Fields |
| --- | --- | --- |
| `tk_ref_flg` | `T_RFLG` | `exinf` as given to `tk_cre_flg`; `wtsk`; `flgptn`, the current bit pattern. |
| `tk_ref_sem` | `T_RSEM` | `exinf` as given to `tk_cre_sem`; `wtsk`; `semcnt`, the number of free units. |
| `tk_ref_mbx` | `T_RMBX` | `exinf` as given to `tk_cre_mbx`; `wtsk`; `pk_msg`, the message that `tk_rcv_mbx` takes next, or NULL when none is queued. |

`wtsk` is the first task on the wait queue, or 0 when no task waits. That is the
task that began waiting first under `TA_TFIFO` and the one of the highest
priority under `TA_TPRI`. A mailbox holds no message while a task waits, so
`pk_msg` is NULL whenever `wtsk` is not 0.

The ID is checked first (`E_ID`), then the packet (`E_PAR` for NULL), then
whether the object exists (`E_NOEXS`). A refusal writes nothing into the packet
and changes nothing.

None of the four is a wait call. A task may call them with interrupts disabled,
which stay as they were, and so may the start-up code before the first task. An
interrupt handler may call them too: the specification leaves their
availability there to the implementation, and the kernel allows it (see
[calls from a handler](interrupts.md#calls-from-a-handler)). From a handler,
`tk_del_flg` asks for the switch to a released task, which happens when the
outermost handler returns.

Tests: `test/host/test_event_flag.c`, `test/host/test_semaphore.c` and
`test/host/test_mailbox.c` on the PC, and the `event-flag`, `semaphore` and
`mailbox` QEMU suites for the values a released task gets and for the switch
that `tk_del_flg` asks for. The handler probes of `test/isr_probes.h` call the
four from a real timer trap (`task-context-isr`) and from the inner handler of a
nest of two levels (`interrupt-depth-<n>`).

## Ending a task from an invalid context

`tk_ext_tsk` and `tk_exd_tsk` need the same context as the wait calls: a
current task, interrupts enabled, dispatch enabled, and the CPU outside the ISR
state. They have
no error return, so a call from any other context stops the whole system. It
stops before it changes the task's state. `tk_exd_tsk` also stops before it
returns the task's control block to the free list.

The kernel records the call in `tkmc_last_context_failure` in
[`kernel/panic.h`](../../kernel/panic.h): the API that was called and
`E_CTX`. A value of zero means no failure. This record is separate from the
CPU exception record and the startup record.

The kernel then calls the weak hook `tkmc_context_panic(api)`. The default
loops on `wfi`. A board may replace it for reporting. The replacement is
entered with interrupts disabled and must keep them disabled, must not call
task APIs, and must not return.

`tk_ret_int` stops the system through the same record and hook when it is not
called from the active `TA_ASM` external-interrupt entry.
[Assembly entries](assembly-entry.md#returning-with-delayed-dispatch) gives
the conditions.

Tests: the `task-context-*` QEMU suites, one program per case:

| Suite | What it checks |
| --- | --- |
| `task-context-isr` | Wait calls and other calls from a real timer interrupt, and that a task the handler wakes runs only after the handler returns |
| `task-context-no-current-wait` | Wait calls before the first task starts |
| `task-context-di-ext`, `task-context-di-exd` | `tk_ext_tsk` and `tk_exd_tsk` with interrupts disabled |
| `task-context-isr-ext`, `task-context-isr-exd` | `tk_ext_tsk` and `tk_exd_tsk` from a timer interrupt |
| `task-context-no-current-ext`, `task-context-no-current-exd` | `tk_ext_tsk` and `tk_exd_tsk` before the first task starts |
| `task-context-ret-task`, `task-context-ret-task-di` | `tk_ret_int` from a task, with interrupts enabled and disabled |
| `task-context-ret-hlng`, `task-context-ret-timer`, `task-context-ret-software` | `tk_ret_int` from a `TA_HLNG` handler, the timer interrupt and the dispatch trap |
| `task-context-ret-no-current` | `tk_ret_int` before the first task starts |
| `task-context-ret-asm-task-di` | A `TA_ASM` task that returns from its entry with interrupts disabled, which ends in `tk_ext_tsk` |

Nested external interrupts are tested in the `interrupt` suite. The PC unit
tests in `test/host/test_task.c` also call both with dispatch disabled.

## Waking a task with tk_wup_tsk

`tk_wup_tsk` uses the ISR state, not `MIE`, to tell a call from a task apart
from a call from an ISR.

| Caller and target | Result |
| --- | --- |
| A task wakes itself, with interrupts enabled or disabled | `E_OBJ`. Nothing changes. |
| An ISR wakes the task it interrupted | The call queues a wake-up request for that task. If 4095 requests are already queued, it returns `E_QOVR`. |
| Any context wakes another task | Allowed |

Tests: the `wakeup-context` QEMU suite calls `tk_wup_tsk` from the real timer
interrupt. [wakeup-context-mutation.md](../developer/notes/wakeup-context-mutation.md)
records which faults in this check the tests detect.

## Cancelling wake-up requests and suspending tasks

`tk_can_wup` returns how many wake-up requests `tk_wup_tsk` has queued for a
task, and clears them. It changes nothing else: the task keeps its state, and
no task switch follows.

`tk_sus_tsk` suspends a task other than the caller. The specification calls
this state forced waiting (SUSPENDED). The task does not run until `tk_rsm_tsk`
or `tk_frsm_tsk` resumes it. Each `tk_sus_tsk` adds one request, up to
`TK_SUSPEND_MAXCNT` (4095), and the next one returns `E_QOVR`. `tk_rsm_tsk`
undoes one request, `tk_frsm_tsk` undoes all of them, and the task is resumed
when the last request is undone. `tk_ref_tsk` reports the requests in `suscnt`.

- A ready or running task leaves its ready queue (`TTS_SUS`), and the switch
  goes to the next ready task. When it is resumed, it goes to the end of the
  ready queue of its priority, as the specification says of a resumed task, and
  runs at once if it outranks the caller.
- A task that waits keeps its wait (`TTS_WAS`, the specification's
  WAITING-SUSPENDED state). It stays on the wait queue of its object and on the
  timer queue, and keeps its time limit. The suspension changes nothing about
  the wait: a signal, a message, a flag set, `tk_wup_tsk` or a time limit ends
  it by the same rules, a waiter for a mutex still lends its priority to the
  holder, and the queue keeps its order. When the wait ends, whatever the cause,
  the task is suspended (`TTS_SUS`) and not ready. It keeps the result of its
  wait call (`E_OK`, `E_TMOUT`, `E_RLWAI`, `E_DISWAI` or `E_DLT`) for when it
  runs again. A resume before the wait ends puts the task back to waiting
  (`TTS_WAI`), as it was, and no switch follows.
- A suspended task keeps its priorities and its queued wake-up requests, and
  `tk_chg_pri` works on it as on any other task. `tk_ter_tsk` ends it, and its
  requests with it.

Any context may call `tk_sus_tsk`. A handler may suspend the task it
interrupted, and the switch at the end of the handler goes to the next ready
task. That task may have called a wait call whose switch is not taken yet: it is
then waiting and suspended. When a task with interrupts disabled calls
`tk_sta_alm` with an `almtim` of 0, the alarm handler runs at once and may
suspend that task, which then goes on running, suspended, until it enables
interrupts, where the switch is made; the specification leaves calls made with
interrupts disabled to the implementation. `tk_can_wup`, `tk_rsm_tsk` and
`tk_frsm_tsk` return `E_CTX` in a handler and change nothing, as the
specification marks the task-independent portion × for them.

The calls check, in this order, the ID (`E_ID`), the context (`E_CTX`, for
`tk_can_wup`, `tk_rsm_tsk` and `tk_frsm_tsk`), whether the task exists
(`E_NOEXS`) and its state (`E_OBJ`), and `tk_sus_tsk` then the requests
(`E_QOVR`). A refusal changes nothing. `E_OBJ` is for:

- `tk_can_wup`: a dormant task.
- `tk_sus_tsk`: a dormant task, the calling task and the idle task.
- `tk_rsm_tsk` and `tk_frsm_tsk`: the calling task, even when it is suspended
  while it runs with interrupts disabled (see above), and a task that is not
  suspended: a dormant task, a ready task and a task that waits and is not
  suspended.

`tk_can_wup` accepts `TSK_SELF` from a task. The other three do not: it is
`E_OBJ` from a task, and `E_ID` from a handler or before the first task (see
[TSK_SELF](API_Support_Status.md#tsk_self)).

The specification also returns `E_CTX` from `tk_sus_tsk` when a handler names
the running task while dispatch is disabled, because the switch away from that
task could not be made. The kernel does the same. The check comes after the
state check (`E_OBJ`) and before the check of the requests (`E_QOVR`), and the
refusal changes nothing.

Tests: `test/host/test_task_suspend.c` on the PC (the order of the checks, the
queues a task leaves or joins, the switches the calls ask for, and the end of
each kind of wait for a task that waits and is suspended),
`test/host/test_task.c` for `tk_can_wup`, `test/host/test_mutex.c` for a mutex
that is unlocked while its first waiter is suspended, and the `task-suspend`
QEMU suite (a suspended task does not run, a sleeper that is suspended is not
made ready when its sleep ends, and a handler suspends the task it
interrupted). The `system-state` QEMU suite checks the `E_CTX` of a handler that
names the running task while dispatch is disabled.

## Disabling waits with tk_dis_wai

`tk_dis_wai(tskid, waitmask)` stops a task from waiting for the factors in
`waitmask`, and `tk_ena_wai(tskid)` lifts the ban on every factor. Each
`tk_dis_wai` adds its factors to those that are banned already, and
`tk_ref_tsk` reports the sum in `waitmask`. `waitmask` is an OR of the factors
`TTW_SLP`, `TTW_DLY`, `TTW_SEM`, `TTW_FLG`, `TTW_MBX`, `TTW_MTX`, `TTW_SMBF`,
`TTW_RMBF`, `TTW_MPF`, `TTW_MPL` and `TTW_EV1` to `TTW_EV8`, and of `TTX_SVC`.
Any other bit is `E_PAR`, including the reserved `TTW_CAL`, `TTW_ACP` and
`TTW_RDV`. The kernel has no extended SVC, so `TTX_SVC` is stored and reported
and does nothing else. `TK_SUPPORT_DISWAI` is true.

Each wait call has one factor, except `tk_wai_tev`, which has one for each
event it waits for:

| Wait call | Factor |
| --- | --- |
| `tk_slp_tsk` | `TTW_SLP` |
| `tk_dly_tsk` | `TTW_DLY` |
| `tk_wai_sem` | `TTW_SEM` |
| `tk_wai_flg` | `TTW_FLG` |
| `tk_rcv_mbx` | `TTW_MBX` |
| `tk_loc_mtx` | `TTW_MTX` |
| `tk_snd_mbf` | `TTW_SMBF` |
| `tk_rcv_mbf` | `TTW_RMBF` |
| `tk_get_mpf` | `TTW_MPF` |
| `tk_get_mpl` | `TTW_MPL` |
| `tk_wai_tev` | `TTW_EV1` to `TTW_EV8`: event n has `TTW_EVn` (see [task events](#task-events)) |

A ban has two effects:

- A wait call for a banned factor returns `E_DISWAI`. It does so also with
  `TMO_POL` and when the request could be met at once, as the specification
  says: a `tk_snd_mbf` into a buffer with room sends nothing, a `tk_wai_sem` on
  a semaphore with enough units takes none, a `tk_get_mpf` on a pool with a
  free block takes none, a `tk_get_mpl` on a pool with a free area that holds
  the block takes none, a `tk_slp_tsk` leaves its queued wake-up request, a
  `tk_wai_tev` leaves the events that have occurred, and `tk_dly_tsk(0)`
  returns `E_DISWAI` too. The call changes nothing and writes no output
  parameter. The kernel checks the ban after the arguments (`E_ID` and `E_PAR`,
  which includes `cnt` above `maxsem`, `msgsz` above `maxmsz` and `blksz` above
  `mplsz - 8`), the context (`E_CTX`) and the object (`E_NOEXS`), and before the
  state of the object: the `E_OBJ` of a second task at a `TA_WSGL` flag and the
  `E_ILUSE` of a mutex that the caller holds already come after it.
- A task that waits for a banned factor leaves the wait when `tk_dis_wai` runs,
  and its wait call returns `E_DISWAI` without a write to an output parameter.
  The end is that of `tk_rel_wai`: the task leaves the queue of its object and
  the timer queue, and the tasks that it held back go on. Under `TA_FIRST`, a
  semaphore waiter behind it whose request now fits takes its units; when it
  was the first sender of a message buffer, the messages behind it go into the
  ring; when it was the first waiter of a variable-size memory pool, the
  waiters behind it take the free memory, as far as their requests fit; and the
  holder of a `TA_INHERIT` mutex loses the priority that the task lent. This
  happens in the call, so the time with interrupts disabled grows with the bytes
  sent (see [mbf-di-budget.md](../developer/notes/mbf-di-budget.md)) and with
  the number of areas of the pool. The task becomes ready, and runs before the
  call returns if it outranks the caller. A task that waits and is also
  suspended (`TTS_WAS`) becomes suspended (`TTS_SUS`), and gets `E_DISWAI` when
  `tk_rsm_tsk` lets it run. A task that waits for another factor goes on
  waiting.

`TA_NODISWAI` exempts an object. `tk_cre_sem`, `tk_cre_flg`, `tk_cre_mbx`,
`tk_cre_mtx`, `tk_cre_mbf`, `tk_cre_mpf` and `tk_cre_mpl` accept it, and a wait
for an object made with it is neither refused nor ended, whatever the ban says.
`tk_ref_tsk` adds `TTS_NODISWAI` to the `tskstat` of a task that waits for such
an object (in `TTS_WAI` or `TTS_WAS`). `tk_slp_tsk` and `tk_dly_tsk` have no
object, so a ban of `TTW_SLP` or `TTW_DLY` always applies.

`tk_dis_wai` returns what the task waits for after the call, in the bits of
`tskwait` of `tk_ref_tsk`. That is 0 for a task that does not wait and for a
task that the call released. Both calls check, in this order, the ID (`E_ID`),
for `tk_dis_wai` the `waitmask` (`E_PAR`), the context (`E_CTX`) and whether the
task exists (`E_NOEXS`). A refusal changes nothing. The specification marks
the task-independent portion ×, and this kernel refuses a handler with `E_CTX`,
as it does `tk_chg_pri`. Neither call waits, so a task may call them with
interrupts disabled, and they leave the interrupt state as it was. `TSK_SELF`
names the calling task, and is `E_ID` from a handler or before the first task
(see [TSK_SELF](API_Support_Status.md#tsk_self)).

The ban lasts until `tk_ena_wai` or until the task ends. A task that ends with
`tk_ext_tsk` or `tk_ter_tsk` is dormant with no ban, and `tk_cre_tsk` gives a
new task none. A ban that a call sets for a dormant task stays, and applies from
the start by `tk_sta_tsk`, as the specification says.

Tests: `test/host/test_wait_disable.c` on the PC (the factors accepted, the
order of the checks in each context, `TSK_SELF`, the end of a ban with its task,
the refusal by each of the eleven wait calls, the exemption of `TA_NODISWAI`
objects, the value that `tk_dis_wai` returns for a task in each state, and the
queues after a release), and the `wait-disable` QEMU suite (how long a ban
lasts, what a released task gets back from each wait call, and that a task that
waits for another factor or for an exempt object goes on).

## Task events

Each task has eight events, numbered 1 to 8. `tk_sig_tev(tskid, tskevt)` makes
event `tskevt` occur in a task, and `tk_wai_tev(waiptn, tmout)` waits until one
of the events in `waiptn` has occurred. Event n is bit n - 1 of `waiptn`, of the
value that `tk_wai_tev` returns and of `tskevent` in `tk_ref_tsk`. The kernel
keeps whether an event has occurred, not how often: a second `tk_sig_tev` for
an event that has occurred changes nothing. `TK_SUPPORT_TASKEVENT` is true.

`tk_sig_tev` checks, in this order, the ID (`E_ID`), `tskevt` (`E_PAR`, for a
number outside 1 to 8), whether the task exists (`E_NOEXS`) and whether it is
dormant (`E_OBJ`). A refusal changes nothing. It does not wait, so a task, a
task with interrupts disabled and an ISR may call it. `TSK_SELF` names the
calling task, and is `E_ID` from an ISR or before the first task (see
[TSK_SELF](API_Support_Status.md#tsk_self)).

When the task waits in `tk_wai_tev` for the event, `tk_sig_tev` ends its wait.
The events that the task waited for are cleared, and its call returns the
events that had occurred at that moment, the new one included. The task becomes
ready, and runs before `tk_sig_tev` returns if it outranks the caller; after a
call from an ISR, the switch comes when the ISR ends. A task that waits and is
also suspended (`TTS_WAS`) becomes suspended (`TTS_SUS`). An event that occurs
after the wait has ended stays set, also while the task has not run yet. A task
that waits for other events, or for another factor, only gets the event.

`tk_wai_tev` checks, in this order:

1. `E_PAR` for a `waiptn` that is 0 or has a bit above bit 7, and for a `tmout`
   below `TMO_FEVR`.
2. `E_CTX`, by the [rules of the wait calls](#context-rules-for-wait-calls).
3. `E_DISWAI`, when the task banned the factor of an event in `waiptn`.
4. An event in `waiptn` has occurred. The call does not wait: it clears the
   events in `waiptn` and returns the events that had occurred before it
   cleared them, those that are not in `waiptn` too.
5. `E_TMOUT` for `TMO_POL`.
6. Otherwise the task waits for at most `tmout`.

A task that waits has the factors `TTW_EV1` to `TTW_EV8` of the events in
`waiptn` in `tskwait` of `tk_ref_tsk`, and 0 in `wid`. The wait ends when
`tk_sig_tev` sends one of the events (the call returns the value of step 4),
when `tmout` runs out (`E_TMOUT`), after `tk_rel_wai` (`E_RLWAI`) and when
`tk_dis_wai` bans the factor of one of the events (`E_DISWAI`). The last three
leave the events as they were. The specification does not say what a ban means
for a wait with several factors. The kernel refuses or ends the wait when any
of them is banned (see [disabling waits](#disabling-waits-with-tk_dis_wai)).

`tk_ref_tsk` reports 0 events for a dormant task, and `tk_sta_tsk` clears the
events, so a task that ended with events set starts without them.

Tests: `test/host/test_task_event.c` on the PC (the bit of each event, the order
of the checks in each context, `TSK_SELF`, the value and the events left after
each end of a wait, the factors, the ban and the switches that `tk_sig_tev`
asks for), `test/host/test_wait_context.c` and `test/host/test_wait_disable.c`
for the checks that every wait call shares, and the `task-event` QEMU suite
(what a task gets back when `tk_sig_tev` releases it, from a task and from an
alarm handler, when it times out and when `tk_rel_wai` releases it; a released
task that was suspended stays suspended; a restart clears the events). The
`wait-context` and `wait-disable` suites include `tk_wai_tev`.

## Task exceptions

A task can have a task exception handler, a function `void texhdr(INT texcd)`
that runs in the task when one of its task exceptions is raised. An exception
has a code from 0 to 31, and code 0 is the most urgent. Code n is bit n of
`texptn` of `tk_ena_tex` and `tk_dis_tex`, of `texmask` and `pendtex` of
`tk_ref_tex` and of `texmask` of `tk_ref_tsk`; `tk_ras_tex` takes the number n.
The handler of a code starts when the task has a handler (`tk_def_tex`), has
enabled the code (`tk_ena_tex`) and the code is raised (`tk_ras_tex`).
`TK_SUPPORT_TASKEXCEPTION` is true.

`tk_def_tex` defines the handler of a task, replaces it, or removes it when the
packet is NULL. A new task has no handler and no enabled code. Each of the three
changes disables every code and drops the codes that were raised and not yet
handled. A task that ends, by `tk_ext_tsk`, `tk_exd_tsk` or `tk_ter_tsk`, loses
its handler, its enabled codes and its raised codes. A dormant task may be given
a handler and may have codes enabled, and `tk_sta_tsk` leaves them. `texatr` is
`TA_HLNG` or `TA_ASM`, and the kernel calls the handler as a C function for
both; any other bit is `E_RSATR`.

The specification does not let a task made with `TA_RNG0` have a handler
(`E_OBJ`, also when the call removes one). The kernel runs the four protection
levels alike, so the rule only tells which tasks may have a handler: those made
with `TA_RNG1` to `TA_RNG3`. `TA_RNG0` is 0, so a task created without a
protection level is a `TA_RNG0` task.

Each call checks its errors in this order, and a refusal changes nothing:

| Call | Errors |
| --- | --- |
| `tk_def_tex` | `E_ID`; `E_RSATR` for `texatr`; `E_PAR` for a NULL `texhdr`; `E_CTX` in an ISR; `E_NOEXS`; `E_OBJ` for a `TA_RNG0` task |
| `tk_ena_tex`, `tk_dis_tex` | `E_ID`; `E_CTX` in an ISR; `E_NOEXS` for a task that does not exist and for one without a handler |
| `tk_ref_tex` | `E_ID`; `E_PAR` for a NULL packet; `E_CTX` in an ISR; `E_NOEXS`. A task without a handler gets `E_OK` and 0 in both fields. |
| `tk_ras_tex` | `E_ID`; `E_PAR` for a code outside 0 to 31; `E_CTX`; `E_NOEXS`; `E_OBJ` for a dormant task; `E_NOEXS` for a task without a handler |
| `tk_end_tex` | `E_CTX` |

`tk_ena_tex` and `tk_dis_tex` never return `E_PAR`, which the specification
lists for an invalid `texptn`: every `texptn` is a set of codes, and a pattern
of 0 changes nothing.

`TSK_SELF` names the calling task in the five calls that take a task ID, and is
`E_ID` from an ISR or before the first task (see
[TSK_SELF](API_Support_Status.md#tsk_self)). The specification marks the
task-independent portion × for all six calls, so an ISR gets `E_CTX`. A task may
call `tk_def_tex`, `tk_ena_tex`, `tk_dis_tex`, `tk_ref_tex` and `tk_end_tex`
with interrupts or dispatch disabled. The specification also refuses
`tk_ras_tex` with dispatch disabled, and this kernel adds the cases of the
[wait calls](#context-rules-for-wait-calls): `tk_ras_tex` returns `E_CTX` with
interrupts disabled and before the first task as well.

`tk_ras_tex` raises a code. A code that the task has enabled becomes pending,
and `pendtex` of `tk_ref_tex` shows it until the handler starts; a second raise
of a pending code is the same request. A code that the task has not enabled is
ignored: nothing is kept, and the call returns `E_OK`. The raise does not end
the wait of a task that waits. `tk_dis_tex` drops the pending codes it
disables, and enabling a code again does not bring them back.

The handler starts when the task is about to run, and runs in the task, on its
stack. A task that raises a code on itself runs the handler before `tk_ras_tex`
returns. A task that waits runs it when its wait has ended, before the wait call
returns, and the call still returns what its wait produced (the error code, and
the flag pattern, message or block): the kernel keeps that result while the
handler runs, so a wait inside the handler does not change it. When the handler
returns, the task goes on at the point where it was interrupted, with the
registers it had.

The specification starts a handler only while the task runs in the task
portion, and counts a system call in progress as a transient state outside it,
so a handler would wait until the call has returned. The kernel does not wait:
it starts the handler whenever it dispatches the task, also inside a system
call, as in the tail of a wait call above or after an interrupt that preempted
the task in a call. Only a quasi-task part, such as `tk_def_dev`, an event
function or a driver function, holds the handler back until it ends. The frames
of the handler go below those of the call.

A handler has not ended until `tk_end_tex` ends it. Returning from the handler,
or leaving it with `longjmp`, takes the task back without ending it. While a
handler has not ended, the other raised codes stay pending, except code 0: its
handler starts over the handler of another code. The handler of code 0 does not
end, and must call `tk_ext_tsk` or `tk_exd_tsk`. While it has not ended, a raise
of code 0 is ignored and returns `E_OK`. A handler that has not ended ends with
its task.

`tk_end_tex(enatex)` returns the pending code of the highest priority, which is
the lowest number, or 0 when none is pending. With `enatex` FALSE and a code
pending, the handler does not end: the code leaves `pendtex`, and the caller
goes on as the handler of that code, as in the loop that the specification
shows. In every other case the handler has ended. With `enatex` TRUE the pending
codes stay, and the handler of the lowest one starts before the call returns, or
when the caller enables interrupts if it has disabled them. That handler starts
on the stack that the ended one still uses, so a handler that has several codes
to take in should call `tk_end_tex(FALSE)` in a loop. The call works with
interrupts and dispatch disabled and leaves them as they were. With dispatch
disabled, the handler that it starts runs with dispatch disabled too. It
returns `E_CTX` in an ISR, before the first task, when no handler has started or
the last one has ended, and in the handler of code 0. The specification leaves
the detection of the last two to the implementation.

A task that has a handler needs more stack (see [task stacks](#task-stacks)).

Tests: `test/host/test_task_exception.c` on the PC (the order of the checks of
each call in each context, `TSK_SELF`, what each call does to `texmask` and
`pendtex`, the loss of the handler when a task ends, the codes that may start
over a handler that has not ended, the record and the frame that start a
handler, and what `tk_end_tex` returns and leaves), and the `task-exception`
QEMU suite (a handler that starts before `tk_ras_tex` returns, after a wait that
a call or the timer ends and after a preemption, with 23 registers of the task
kept; a wait that a handler interrupts and a wait inside the handler;
`tk_end_tex(FALSE)` in a loop, taking the codes in lowest first; code 0 over
another handler; `tk_end_tex(TRUE)` with dispatch disabled; a handler that
returns without `tk_end_tex`; the loss of the handler with `tk_ext_tsk`;
`TA_RNG0` refused and `TA_RNG3` accepted; and the calls from an alarm handler).
The `minimal-app-symbols` tests check that an application that does not call
these functions does not link the module.

## Subsystems

A subsystem is a set of functions that middleware registers under a subsystem
ID. `tk_def_ssy` defines one, `tk_ref_ssy` reads its priority and `tk_evt_ssy`
calls its event function. `TK_SUPPORT_SUBSYSTEM` and `TK_SUPPORT_SSYEVENT` are
both false. The specification describes a subsystem as an extended SVC handler,
which takes the requests of applications directly, together with a break
function and an event function; the kernel has no entry through which an
application could call an extended SVC handler, so it does not claim the
subsystem management functions. The specification ties `tk_evt_ssy` to both
items, and its own profile example sets them false together. The three APIs
are still declared and work as described here, outside the service profile. The kernel keeps the definitions in a
static table of `CFN_MAX_SSYID` (16) entries, so it needs no initialization and
`tk_def_ssy` never returns `E_NOMEM`. A subsystem ID is 1 to `CFN_MAX_SSYID`; the specification reserves
1 to 9 for μT-Kernel, which uses none, so they can be defined. A priority is 1
to `CFN_MAX_SSYPRI` (16), and a smaller number is a higher priority.

`tk_def_ssy` keeps the priority and the addresses `svchdr`, `breakfn` and
`eventfn`, and checks none of the addresses, so a subsystem may have none.
The kernel has no extended SVC entry, so it never calls `svchdr` or
`breakfn`. A NULL packet removes the definition, and the ID can be defined
again. The checks run in this order: the ID (`E_ID`); for a packet, `ssyatr`
(`E_RSATR`, as 0 is the only value) and `ssypri` (`E_PAR`); the context (`E_CTX`
for an interrupt handler and before the first task; interrupts disabled are
allowed); and the state (`E_OBJ` for a defined ID, `E_NOEXS` when a NULL packet
names an undefined one). `tk_ref_ssy` checks the ID, a NULL packet (`E_PAR`),
the context and the state in that order, and writes nothing when it refuses.

`tk_evt_ssy` calls the event function `ER eventfn(INT evttyp, INT info)` in the
calling task, and returns what it returns. A subsystem without an event
function is not an error. The function runs outside the kernel's critical
section with interrupts as the caller had them, and may call the kernel,
`tk_def_ssy` on its own subsystem included. `tk_evt_ssy` checks the ID
(`E_ID`; 0 names every subsystem), then the context (`E_CTX` for an interrupt
handler, before the first task and while dispatch is disabled; interrupts
disabled are allowed), then that the subsystem is defined (`E_NOEXS`, for a
nonzero ID). A refusal calls nothing.

With ssid 0 the kernel calls the event function of every defined subsystem:
from the highest priority down for an odd `evttyp`, from the lowest up for an
even one. The specification leaves the order of equal priorities open; the
kernel calls the smaller ID first. The kernel reads the table again before each
call, so a subsystem that an earlier function removed is not called, and one that
a function removes and defines again with a lower place in the order is called a
second time. An error
from a function does not stop the calls, and `tk_evt_ssy` returns the first
error in the order of the calls. With no subsystem defined it returns `E_OK`.

While a task is in an event function it is in the quasi-task part: `tk_ref_sys`
adds `TSS_QTSK` to `sysstat`, and the TCB field `qtskcnt` counts the calls of
the task that have not returned, so a call from inside a function nests. A task
exception raised for the task in that time, code 0 included, waits in
`pendtex`. When the outermost call returns and a code is pending, the kernel
asks for the dispatch trap. With interrupts enabled the handler starts before
`tk_evt_ssy` returns to its caller; with interrupts disabled, which includes a
function that returns with them disabled, it starts when the caller enables them,
as for `tk_end_tex`. A handler that has started and not ended still holds back
every code but 0. `tk_end_tex(FALSE)` called in the function takes a waiting
code in as it does anywhere, because the caller asks for it. A task that becomes
dormant while in a function loses the count.

The `subsystem` QEMU suite checks the caller and `TSS_QTSK`, the order for ssid
0 and the handler of a code that the task raises on itself or that another task
raises while it sleeps in the function; the PC tests check the order of the
checks, the table and the dispatch request. The `minimal-app-symbols` tests
check that an application that does not call these functions does not link the
module.

## Referring to a task with tk_ref_tsk

`tk_ref_tsk` fills a `T_RTSK` packet with the state of a task. It is not a wait
call: a task may call it with interrupts disabled, an ISR may call it, and it
changes nothing.

| Field | Value |
| --- | --- |
| `exinf` | As given to `tk_cre_tsk`. |
| `tskpri`, `tskbpri` | The current and the base priority. They are equal until a mutex raises the current one. |
| `tskstat` | `TTS_RUN`, `TTS_RDY`, `TTS_WAI`, `TTS_SUS`, `TTS_WAS` or `TTS_DMT`. `TTS_NODISWAI` is added to `TTS_WAI` and `TTS_WAS` for a task that waits for an object made with `TA_NODISWAI`. An ISR that asks about the task it interrupted gets `TTS_RUN`, even when the task has begun a wait that the switch has not taken yet, unless that task is suspended. |
| `tskwait`, `wid` | The wait factor and the ID of the object waited for, 0 when the task does not wait. A task in `TTS_WAS` waits, so these are the fields of its wait. `tk_slp_tsk`, `tk_dly_tsk` and `tk_wai_tev` have no object, so `wid` is 0 for them. |
| `wupcnt` | The queued wake-up requests, 0 for a dormant task. |
| `suscnt` | The forced-wait requests that `tk_rsm_tsk` has not undone, 0 unless the task is suspended (`TTS_SUS` or `TTS_WAS`). |
| `waitmask` | The factors that `tk_dis_wai` has banned and `tk_ena_wai` has not lifted, also for a dormant task (see [disabling waits](#disabling-waits-with-tk_dis_wai)). |
| `texmask` | The task exceptions that `tk_ena_tex` has enabled and `tk_dis_tex` has not disabled, bit n for code n, 0 for a task without a handler (see [task exceptions](#task-exceptions)). |
| `tskevent` | The task events that have occurred, bit n - 1 for event n, 0 for a dormant task (see [task events](#task-events)). |

`tskid` is checked first (`E_ID`), then the packet (`E_PAR`), then whether the
task exists (`E_NOEXS`). A refusal writes nothing into the packet. `TSK_SELF`
names the calling task; from an ISR or before the first task it returns `E_ID`.

Tests: `test/host/test_task_ref.c`, on the PC.

## Changing the priority of a task with tk_chg_pri

`tk_chg_pri` sets the base priority of a task, and its current priority with
it (the two differ only once mutexes change the current one). `TPRI_INI` (0)
means the priority given to `tk_cre_tsk`.

- The priority lasts until the task ends. A task that ends, by `tk_ext_tsk`, by
  returning or by `tk_ter_tsk`, is back at the priority of `tk_cre_tsk`. A
  priority set while the task is dormant is the one the next start uses.
- A ready or running task goes to the end of the ready queue of the new
  priority. A task that passes its own priority therefore gives up the
  processor to the tasks of its level, and does nothing if it has no peer. The
  move to the end happens only when the current priority is the new base
  priority after the call, as the specification applies the change of order
  only when the two priorities are equal. A task that a mutex keeps above the
  new base priority runs at the priority the mutexes give it: it does not move
  if that priority stays, and, if it changes, the task goes where a mutex puts
  it (see "Locking and unlocking mutexes").
- A task that waits on a queue in the order of priority (`TA_TPRI` semaphores,
  event flags and mailboxes, the send queue of a `TA_TPRI` message buffer,
  `TA_TPRI` memory pools, and mutexes other than `TA_TFIFO`)
  goes behind the tasks of its new priority on that queue. A queue under
  `TA_TFIFO` keeps its order.
- A new first task can go on where the old one held the others back: under
  `TA_FIRST`, a semaphore waiter whose request now fits takes its units at
  once, a message buffer sender whose message now fits sends it, and the first
  waiter of a variable-size memory pool takes the free memory if its request
  fits. This happens in the call, so the time with interrupts disabled grows
  with the bytes sent, as for a time-out (see
  [mbf-di-budget.md](../developer/notes/mbf-di-budget.md)), and with the number
  of areas of a pool.
- An ISR may not call it: the specification's context table marks the
  task-independent portion ×. From there an ID out of range and `TSK_SELF` are
  `E_ID`, as the specification's text says, a priority out of range is `E_PAR`,
  and any other call returns `E_CTX` and changes nothing. A task may call it with interrupts enabled or disabled.

`tskid` is checked first (`E_ID`), then `tskpri` (`E_PAR`), then the context
(`E_CTX`), then whether the task exists (`E_NOEXS`). A refusal changes
nothing. `E_ILUSE` follows `E_NOEXS`: the priority is above the ceiling of a
`TA_CEILING` mutex that the task holds or waits for (see
[locking and unlocking mutexes](#locking-and-unlocking-mutexes)).

Tests: `test/host/test_task_priority.c` on the PC, and the `task-priority`
QEMU suite for the priority of a task that has ended, the switch to a task
that `tk_chg_pri` raises above the caller, the switch to a peer when a task
passes its own priority, and a semaphore wait that the change ends.

## Deleting a task and ending another task

`tk_del_tsk` deletes a dormant task. Its entry in the task table goes to the
end of the free list, so `tk_cre_tsk` hands out the entry, and its ID, again
only after the entries in front of it. The stack buffer belongs to the caller
throughout, and the kernel does not use it once the task is deleted.

`tk_ter_tsk` ends a task other than the caller. The task becomes dormant at the
priority that `tk_cre_tsk` gave it, whatever `tk_chg_pri` set since, and a later
`tk_sta_tsk` starts it at its entry. The target may be in any state except
dormant:

- A ready task leaves the ready queue. A task that the scheduler had preempted
  does not run again.
- A waiting task leaves the wait queue of its object and the timer queue. The
  wait ends as it does for `tk_rel_wai`, so that the tasks this one held back go
  on: under `TA_FIRST`, a semaphore waiter behind it whose request now fits
  takes its units, when it was the first sender of a message buffer, the
  messages behind it go into the ring, and when it was the first waiter of a
  variable-size memory pool, the waiters behind it take the free memory as far
  as their requests fit. This happens in the call, so the time with interrupts
  disabled grows with the bytes sent (see
  [mbf-di-budget.md](../developer/notes/mbf-di-budget.md)) and with the number
  of areas of the pool.
- The mutexes it holds go to the tasks that wait for them, as when a task ends
  with `tk_ext_tsk`. A waiter that outranks the caller runs before the call
  returns.
- What the task took stays taken: the units of a semaphore and the blocks of a
  memory pool that it had acquired are not given back.
- A task that the scheduler had chosen for a switch that is still pending, for
  example one started with interrupts disabled, does not run: the call chooses
  the next task again.

Both calls check, in this order, the ID (`E_ID`), the context (`E_CTX`),
whether the task exists (`E_NOEXS`) and its state (`E_OBJ`): `tk_del_tsk`
refuses a task that is not dormant. `tk_ter_tsk` refuses a dormant task, the
calling task and the idle task, which must stay ready when all other tasks wait.
`TSK_SELF` is not accepted: from a task it is `E_OBJ`, and from an
ISR or before the first task it is `E_ID` (see
[TSK_SELF](API_Support_Status.md#tsk_self)). A refusal changes nothing. Neither
call waits, so a task with interrupts disabled may call them, and they leave the
interrupt state as it was. Before the first task starts they work as in a task,
except that `tk_ter_tsk` picks no next task and asks for no switch (see
[making a task ready before the first task](#making-a-task-ready-before-the-first-task)).

The specification marks the task-independent portion × for both calls, and this
kernel refuses them there, as it does `tk_chg_pri`: an ISR gets `E_CTX` after
the ID check, before the kernel looks at the task. For `tk_ter_tsk` this also
keeps out a race. The task that a handler interrupted could be the target, and
the switch at the end of the handler would save the context of the ended task
over a restart that the handler had made. `tk_ext_tsk` avoids the same race by
switching at once.

Tests: `test/host/test_task_terminate.c` on the PC (the order of the checks,
every queue that an ended task leaves, what the end of each kind of wait does to
the tasks behind it, and the hand-over of mutexes), and the `task-terminate`
QEMU suite (an ended task does not run again, whether it was preempted, waiting
for a semaphore, waiting with a time limit or chosen for a pending switch; the
hand-over of a mutex to a waiter that runs before the call returns; the reuse of
the entry and the stack of a deleted task; and `E_CTX` in an alarm handler).

## Creating and deleting mutexes

`tk_cre_mtx` checks, in this order: the packet (`E_PAR` for NULL), the
attributes (`E_RSATR`), the ceiling (`E_PAR`), the context (`E_CTX` in an ISR)
and the number of mutexes (`E_LIMIT`). The two low bits of `mtxatr` are the
protocol: `TA_TFIFO`, `TA_TPRI`, `TA_INHERIT` or `TA_CEILING`. `TA_NODISWAI` is
accepted (see [disabling waits](#disabling-waits-with-tk_dis_wai)). `TA_DSNAME`
is `E_RSATR`, since the service profile does not support it. The ceiling must
be 1 to `CFN_MAX_PRI` under `TA_CEILING` and is not read under the other
protocols.

`tk_del_mtx` checks the ID (`E_ID`), then the context (`E_CTX` in an ISR), then
whether the mutex exists (`E_NOEXS`). Both calls are allowed in a task with
interrupts disabled, and change nothing when they refuse. As for message
buffers, the specification lists the task-independent portion as not allowed
for either.

A mutex that tasks wait for is deleted with `E_DLT` for each of them, and its
holder stops holding it.

Tests: `test/host/test_mutex.c` on the PC, and the `mutex` QEMU suite.

## Locking and unlocking mutexes

`tk_loc_mtx` checks, in this order: the ID (`E_ID`), the time limit (`E_PAR` for
a value below `TMO_FEVR`), the context (`E_CTX` in an ISR, with interrupts
disabled, or before the first task), and whether the mutex exists (`E_NOEXS`).
Then a ban of `TTW_MTX` is `E_DISWAI`, unless the mutex was made with
`TA_NODISWAI` (see [disabling waits](#disabling-waits-with-tk_dis_wai)). A task
that holds the mutex already gets `E_ILUSE`, also with `TMO_POL` and
`TMO_FEVR`; it would wait for itself. A free mutex is locked at once. Otherwise
`TMO_POL` returns `E_TMOUT`, and the task waits in the queue of the mutex
(by arrival for `TA_TFIFO`, by priority for the other protocols) until it gets
the mutex (`E_OK`), the limit passes (`E_TMOUT`), `tk_rel_wai` ends the wait
(`E_RLWAI`), `tk_dis_wai` ends it (`E_DISWAI`) or `tk_del_mtx` deletes the
mutex (`E_DLT`).

Under `TA_CEILING` a task whose base priority is above the ceiling gets
`E_ILUSE` as well, with any limit and also when the mutex is held. A task that
holds a `TA_CEILING` mutex runs at the ceiling if that is above its priority
(the strict rule of the specification). The current priority of a task is
always the highest of its base priority, the ceilings of the `TA_CEILING`
mutexes that it holds and the first waiters of the `TA_INHERIT` mutexes that it
holds (below), so each unlock, the delete of a held mutex, the hand-over to a
waiter, a time-out or release of a waiter and `tk_chg_pri` work it out again; a
task that ends is not worked out, since it goes back to the priority of
`tk_cre_tsk`. A task that runs keeps the processor against the tasks of the
level that a mutex moves it to (the specification leaves that order open, and
the other order is a task switch for nothing). A ready task goes to the end of
its new level.

`tk_unl_mtx` is not a wait call, so a task with interrupts disabled may call
it. It checks the ID (`E_ID`), the context (`E_CTX` in an ISR), whether the
mutex exists (`E_NOEXS`), and that the caller holds it (`E_ILUSE`). The unlock
gives the mutex to the first task in the queue at the same time as it ends the
wait of that task, and switches to it if it now outranks the caller. A mutex
that nobody waits for becomes free. A refused call changes nothing.

A task that ends with `tk_ext_tsk`, `tk_exd_tsk` or `tk_ter_tsk` unlocks every
mutex it holds (`tkmc_mtx_unlock_all`). Each goes to its first waiter as for
`tk_unl_mtx`.

Under `TA_INHERIT` the holder also runs at the priority of the first waiter
of the mutex, which is the best one, as long as that is above its own. A task
that begins to wait lifts the holder; a waiter that leaves without the mutex
(time limit, `tk_rel_wai`, `tk_dis_wai`) or changes its priority (`tk_chg_pri`)
moves the holder again, and the delete of the mutex lets it go. The effect is
transitive: when the holder itself waits for an inheriting mutex, its new
priority is passed on to the holder of that mutex, and so on. The walk stops
where a priority does not change, and after at most `CFN_MAX_TSKID` tasks. Tasks
that wait for each other's mutexes are deadlocked, which the kernel does not
look for; the walk still ends, but each task keeps the best priority of the
others until a time limit or `tk_rel_wai` frees one. A waiter whose priority
changes moves in the wait queue of the mutex (behind the tasks of its new
priority). All this happens in the call, with interrupts disabled, so the time
grows with the length of the chain and with the mutexes that a task holds (see
[mutex-di-budget.md](../developer/notes/mutex-di-budget.md)).

`tk_ref_mtx` checks the ID (`E_ID`), the packet (`E_PAR` for NULL), the context
(`E_CTX` in an ISR) and whether the mutex exists (`E_NOEXS`), and a refusal
writes nothing into the packet. It reports `exinf` as created, `htsk` (the task
that holds the mutex, or 0) and `wtsk` (the first task in the wait queue, which
the next unlock serves, or 0). It is not a wait call: a task with interrupts
disabled, which stay disabled, and start-up code before the first task may call
it.

Tests: `test/host/test_mutex.c` on the PC (every refusal, the hand-over order of
each protocol, the end of a wait and of a task, and the queue and holder checks
of `host_check_kernel_queues`), and the `mutex` QEMU suite.

## Creating, deleting and referring to fixed-size memory pools

`tk_cre_mpf` makes a pool of `mpfcnt` blocks of `blfsz` bytes in the buffer at
`bufptr`, which the caller owns. It checks, in this order: the packet (`E_PAR`
for NULL), the attributes (`E_RSATR`), `TA_USERBUF` (`E_NOSPT`), the size and
address of the pool (`E_PAR`), the context (`E_CTX` in an ISR) and the number
of pools (`E_LIMIT`). The kernel cannot allocate a buffer, so the call needs
`TA_USERBUF`. It accepts `TA_TFIFO`, `TA_TPRI`, `TA_NODISWAI` (see
[disabling waits](#disabling-waits-with-tk_dis_wai)) and `TA_RNG0` to
`TA_RNG3`, which it treats alike because the kernel has one protection level.
`TA_DSNAME` is `E_RSATR`, since the service profile does not support it.

The call returns `E_PAR` unless the pool meets all of these rules:

- `mpfcnt` and `blfsz` are at least 1.
- `bufptr` is not NULL. `bufptr` and `blfsz` are multiples of the size of a
  pointer (4 bytes on the target), because the pool keeps the link of its list
  of free blocks in the first word of each free block.
- The pool is at most `INT_MAX` bytes long.
- Its end, `bufptr + mpfcnt * blfsz`, is not above the highest address
  (0xFFFFFFFF on the target).

Creation does not touch the buffer.

`tk_ref_mpf` writes `exinf` as given to `tk_cre_mpf`, `wtsk` (the first task in
the wait queue, which the next `tk_rel_mpf` serves, or 0) and `frbcnt` (the
number of free blocks) into a `T_RMPF`. At least one of `wtsk` and `frbcnt` is
0. It checks the ID (`E_ID`), the packet (`E_PAR` for NULL), the context
(`E_CTX` in an ISR) and whether the pool exists (`E_NOEXS`), and a refusal
writes nothing into the packet.

`tk_del_mpf` checks the ID (`E_ID`), then the context (`E_CTX` in an ISR), then
whether the pool exists (`E_NOEXS`). Every task that waits for a block ends its
wait with `E_DLT`, and the call asks for a task switch when a released task
outranks the caller. The buffer is the application's again. The pool does not
track the blocks that tasks hold, so they need not be returned first. The time
with interrupts disabled grows with the number of waiting tasks, at most
`CFN_MAX_TSKID`. The control block goes back to the free list, so a later
`tk_cre_mpf` can return the same ID; until then a call that names it returns
`E_NOEXS`. The kernel does not promise the order in which IDs come back.

None of these three calls waits. A task may call them with interrupts
disabled, which stay as they were, and the start-up code before the first task
may call `tk_ref_mpf`. The specification marks the task-independent portion ×
for all five pool calls, and this kernel returns `E_CTX` to an ISR after the
argument checks, as it does for message buffers and mutexes.

Tests: `test/host/test_fixed_memory_pool.c` on the PC (the order of the checks
of each call in each context, the attributes, the sizes and addresses that the
pool takes or refuses, the control blocks and their IDs, and what `tk_ref_mpf`
reports), and the `fixed-memory-pool` QEMU suite (the sizes and addresses in 32
bits, and the calls of a task with interrupts disabled).

## Getting and releasing fixed-size memory blocks

`tk_get_mpf` checks, in this order: the ID (`E_ID`), the arguments (`E_PAR` for
a NULL `p_blf` and for a time limit below `TMO_FEVR`), the context (`E_CTX` in
an ISR, with interrupts or dispatch disabled, or before the first task), and
whether the pool exists (`E_NOEXS`). Then a ban of `TTW_MPF` is `E_DISWAI`,
unless the pool was made with `TA_NODISWAI` (see
[disabling waits](#disabling-waits-with-tk_dis_wai)). The specification lists
`E_PAR` only for the time limit; the kernel refuses a NULL `p_blf` too, which
the call would write through. A refusal changes nothing and writes nothing into
`*p_blf`.

A pool with a free block gives one at once, also for `TMO_POL`: the call writes
the start address of the block into `*p_blf` and returns `E_OK`. The block is
not cleared. The kernel does not promise which free block comes first. When no
block is free, `TMO_POL` returns `E_TMOUT`. Any other limit makes the task wait
in the queue of the pool (by arrival for `TA_TFIFO`, by priority for `TA_TPRI`,
behind the tasks of its own priority) until another task returns a block
(`E_OK`), the limit passes (`E_TMOUT`), `tk_rel_wai` ends the wait (`E_RLWAI`),
`tk_dis_wai` ends it (`E_DISWAI`) or `tk_del_mpf` deletes the pool (`E_DLT`).
The call writes `*p_blf` only when it returns `E_OK`. While the task waits,
`tk_ref_tsk` reports `TTW_MPF` in `tskwait` and the ID of the pool in `wid`.

`tk_rel_mpf` checks, in this order: the ID (`E_ID`), the block address (`E_PAR`
for NULL), the context (`E_CTX` in an ISR), whether the pool exists (`E_NOEXS`)
and whether `blf` is the start of a block that the pool has handed out
(`E_PAR`). A refusal changes nothing. The specification leaves it to the
implementation whether to detect a block that does not belong to the pool. A
block that a task returns twice is not detected, and the pool would hand it out
twice. A task must not use a block after it returns it, and the pool keeps a
link in its first word while it is free.

While tasks wait for a block, the pool has none free, so `tk_rel_mpf` gives the
block to the first waiter: it writes the address into the `*p_blf` of that task
and ends its wait with `E_OK`, and the block never counts as free. The task
becomes ready, and runs before the call returns if it outranks the caller. A
task that waits and is also suspended (`TTS_WAS`) becomes suspended (`TTS_SUS`)
and keeps the block. With no waiter the block is free again, and `frbcnt` grows
by 1. `tk_rel_mpf` does not wait, so a task may call it with interrupts
disabled, which stay as they were.

Tests: `test/host/test_fixed_memory_pool.c` on the PC (the order of the checks,
that every block comes out once and inside the buffer, the poll, the end of a
wait by time-out, `tk_rel_wai` and `tk_del_mpf`, the queue order under each
attribute, the hand-over of a returned block to the first waiter, also one that
is suspended, a refused block, and the queue checks of
`host_check_kernel_queues`), `test/host/test_object_id.c` (the range of the
IDs), `test/host/test_wait_disable.c` (the ban of `TTW_MPF`) and
`test/host/test_task_terminate.c` (the end of a waiting task by `tk_ter_tsk`),
and the `fixed-memory-pool` QEMU suite (the block, `E_TMOUT`, `E_RLWAI` and
`E_DLT` that a woken task gets back, with `*p_blf` left alone when no block
comes, and the refusal with interrupts disabled). The `wait-disable` QEMU suite
checks the `E_DISWAI`.

## Creating, deleting and referring to variable-size memory pools

`tk_cre_mpl` makes a pool of `mplsz` bytes in the buffer at `bufptr`, which the
caller owns. It checks, in this order: the packet (`E_PAR` for NULL), the
attributes (`E_RSATR`), `TA_USERBUF` (`E_NOSPT`), the size and address of the
pool (`E_PAR`), the context (`E_CTX` in an ISR) and the number of pools
(`E_LIMIT`). The kernel cannot allocate a buffer, so the call needs
`TA_USERBUF`. It accepts `TA_TFIFO`, `TA_TPRI`, `TA_NODISWAI` (see
[disabling waits](#disabling-waits-with-tk_dis_wai)) and `TA_RNG0` to
`TA_RNG3`, which it treats alike because the kernel has one protection level.
`TA_DSNAME` is `E_RSATR`, since the service profile does not support it.

The call returns `E_PAR` unless the pool meets all of these rules:

- `mplsz` is at least 16 and a multiple of 8.
- `bufptr` is not NULL and is a multiple of 8.
- Its end, `bufptr + mplsz`, is not above the highest address (0xFFFFFFFF on
  the target).

The pool keeps its books in the buffer. The buffer is a run of areas, and each
area starts with a header of 8 bytes that holds the size of the area and whether
a block uses it. A block takes the header and its `blksz` rounded up to a
multiple of 8, and starts at a multiple of 8. A pool of `mplsz` bytes therefore
holds one block of at most `mplsz - 8` bytes, or several blocks that take
`mplsz` bytes together with their headers. Creation writes the header of the one
free area that spans the buffer, in its first 8 bytes, and touches nothing else.

`tk_ref_mpl` writes `exinf` as given to `tk_cre_mpl`, `wtsk` (the first task in
the wait queue, which the next `tk_rel_mpl` serves first, or 0), `frsz` and
`maxsz` into a `T_RMPL`. `frsz` is the sum of the free areas and `maxsz` the
largest of them, each less its header: the bytes that blocks can use, so a block
of `maxsz` bytes fits in a free area. The areas in use and their headers are not
counted. Unlike a fixed-size pool, a pool can have free memory and a waiting
task at once: the first waiter may ask for more than the largest free area
holds. `tk_ref_mpl` checks the ID (`E_ID`), the packet (`E_PAR` for NULL), the
context (`E_CTX` in an ISR) and whether the pool exists (`E_NOEXS`), and a
refusal writes nothing into the packet.

`tk_del_mpl` checks the ID (`E_ID`), then the context (`E_CTX` in an ISR), then
whether the pool exists (`E_NOEXS`). Every task that waits for a block ends its
wait with `E_DLT`, and the call asks for a task switch when a released task
outranks the caller. The buffer is the application's again. The pool does not
track the blocks that tasks hold, so they need not be returned first. The time
with interrupts disabled grows with the number of waiting tasks, at most
`CFN_MAX_TSKID`. The control block goes back to the free list, so a later
`tk_cre_mpl` can return the same ID; until then a call that names it returns
`E_NOEXS`. The kernel does not promise the order in which IDs come back.

None of these three calls waits. A task may call them with interrupts
disabled, which stay as they were, and the start-up code before the first task
may call `tk_ref_mpl`. The specification marks the task-independent portion ×
for all five pool calls, and this kernel returns `E_CTX` to an ISR after the
argument checks, as it does for the fixed-size pool, message buffer and mutex
calls.

Tests: `test/host/test_variable_memory_pool.c` on the PC (the order of the checks
of each call in each context, the attributes, the sizes and addresses that the
pool takes or refuses, the control blocks and their IDs, and what `tk_ref_mpl`
reports), and the `variable-memory-pool` QEMU suite (the sizes and addresses in
32 bits, and the calls of a task with interrupts disabled).

## Getting and releasing variable-size memory blocks

`tk_get_mpl` checks, in this order: the ID (`E_ID`), the arguments (`E_PAR` for
a NULL `p_blk`, a `blksz` below 1 and a time limit below `TMO_FEVR`), the
context (`E_CTX` in an ISR, with interrupts or dispatch disabled, or before the
first task), and whether the pool exists (`E_NOEXS`). Then `E_PAR` for a
`blksz` above `mplsz - 8`, and `E_DISWAI` for a ban of `TTW_MPL`, unless the
pool was made with `TA_NODISWAI` (see
[disabling waits](#disabling-waits-with-tk_dis_wai)). The specification lists
`E_PAR` only for the time limit. The kernel refuses a NULL `p_blk` too, which
the call would write through, and a request that no free area can ever hold,
which would wait for ever or until the time limit. A refusal changes nothing and
writes nothing into `*p_blk`.

The call takes the smallest free area that holds the request, and the one at the
lowest address among equals. The request needs a header of 8 bytes and `blksz`
rounded up to a multiple of 8. The block starts after the header, so its address
is a multiple of 8. The rest of the area stays free if it can hold a header and
8 bytes of block, and goes to the block if it cannot. The call writes the start
address into `*p_blk` and returns `E_OK`. The block is not cleared.

When no free area holds the request, `TMO_POL` returns `E_TMOUT`. Any other
limit makes the task wait in the queue of the pool (by arrival for `TA_TFIFO`,
by priority for `TA_TPRI`, behind the tasks of its own priority) until memory is
free for it (`E_OK`), the limit passes (`E_TMOUT`), `tk_rel_wai` ends the wait
(`E_RLWAI`), `tk_dis_wai` ends it (`E_DISWAI`) or `tk_del_mpl` deletes the pool
(`E_DLT`). The call writes `*p_blk` only when it returns `E_OK`. While the task
waits, `tk_ref_tsk` reports `TTW_MPL` in `tskwait` and the ID of the pool in
`wid`.

The first task of the queue has the first claim on memory, as the specification
says. A task that finds others waiting does not take a block ahead of them, even
one that a free area could hold: it waits, and a poll returns `E_TMOUT`. It
takes a block at once only if it would be the first of the queue: nobody waits,
or the pool is `TA_TPRI` and the task outranks the first waiter.

`tk_rel_mpl` checks, in this order: the ID (`E_ID`), the block address (`E_PAR`
for NULL), the context (`E_CTX` in an ISR), whether the pool exists (`E_NOEXS`)
and whether `blk` is the start of a block that the pool has handed out and that
is still out (`E_PAR`). A refusal changes nothing. The specification leaves it
to the implementation whether to detect a block of another pool; this pool
refuses any address that starts no block of its own. A block that a task returns
twice is refused too, until the pool hands out the same address again: then the
second call frees the block of its new holder. A task must not use a block after
it returns it, and must write only inside its own block. The headers lie between
the blocks and the pool does not check them, so a header that a stray write has
spoiled can make a call hand out memory that is in use, refuse a good block, or
never end.

The returned area joins the free areas next to it, before and after, so the pool
offers their sizes together as one block. The free memory then goes to the tasks
that wait for a block, first waiter first, for as long as the request of the
first waiter fits: each gets its block, written into its `*p_blk`, and its wait
ends with `E_OK`. A task behind a first waiter whose request does not fit waits
on, though its own request would fit. The tasks become ready, and run before the
call returns if one of them outranks the caller. A task that waits and is also
suspended (`TTS_WAS`) becomes suspended (`TTS_SUS`) and keeps the block.

The same happens without a `tk_rel_mpl` when another task becomes the first of
the queue, as the specification says: the first waiter leaves by its time limit,
by `tk_rel_wai`, `tk_dis_wai` or `tk_ter_tsk`, or `tk_chg_pri` moves a waiter of
a `TA_TPRI` pool to the front. The new first waiter takes the free memory at
once if its request fits, and the waiters behind it follow. `tk_del_mpl` does
not: it ends every wait with `E_DLT`.

`tk_ref_mpl`, `tk_get_mpl` and `tk_rel_mpl` walk the areas of the pool with
interrupts disabled. The time grows with the number of areas, which `mplsz / 16`
bounds, and a call that serves waiters walks once for each task that it serves
and once more for the first waiter that stays. When a first waiter leaves, the
waiters behind it are served in the call that ended its wait: in the timer
interrupt for a time limit. The kernel does not bound the number of areas, so it
promises no limit on the time (see the
[timer note](../developer/notes/timer-delay-budget.md#variable-size-memory-pool-waiters)).
`tk_rel_mpl` does not wait, so a task may call it with interrupts disabled,
which stay as they were.

Tests: `test/host/test_variable_memory_pool.c` on the PC (the order of the
checks, the placement of blocks against a model of the areas, the merging of
areas that touch, a refused block, the poll, the end of a wait by time-out,
`tk_rel_wai` and `tk_del_mpl`, the queue order under each attribute, the serving
of waiters in queue order while the first one fits, the hand-over to a waiter
that is suspended, a first waiter that leaves, a change of priority, and the
queue checks of `host_check_kernel_queues`), `test/host/test_object_id.c` (the
range of the IDs), `test/host/test_wait_disable.c` (the ban of `TTW_MPL`) and
`test/host/test_task_terminate.c` (the end of a waiting task by `tk_ter_tsk`),
and the `variable-memory-pool` QEMU suite (the blocks and their addresses, the
merging of areas, the block that a woken task gets from the area that
`tk_rel_mpl` frees, the block that the next waiter gets when the first one
times out, `E_TMOUT`, `E_RLWAI` and `E_DLT`, with `*p_blk` left alone
when no block comes, and the refusal with interrupts disabled). The
`wait-disable` QEMU suite checks the `E_DISWAI`.

## System state and dispatch

`tk_get_tid`, `tk_ref_ver`, `tk_ref_sys`, `tk_rot_rdq`, `tk_dis_dsp` and
`tk_ena_dsp` are not wait calls: a task may call them with interrupts disabled,
which stay as they were. A refused call writes nothing and changes nothing.

`tk_get_tid` returns the ID of the running task, or 0 before the first task
starts. A handler gets the task it interrupted, which stays the running task
until the switch at the end of the handler.

`tk_ref_ver` fills a `T_RVER` packet. `spver` is `0x6300`: the specification's
magic number 6 in bits 15 to 12 and the version 3.00 below it. `maker` and
`prid` are `TKM_VER_MAKER` and `TKM_VER_PRID` of `include/sys/config.h`. Both
default to 0, which the specification gives as the maker code and product ID of
the reference code that TRON Forum provides, so a product built on this kernel
sets its own maker code (assigned by TRON Forum) and product ID in its
`tsukumo_config.h`. `prver` and the four `prno` values are 0, because the kernel
has no information of its own to report. A NULL packet is `E_PAR`, which is checked first. A
handler gets `E_CTX`, as the specification marks the task-independent portion ×
for this call.

`tk_ref_sys` fills a `T_RSYS` packet. Any context may call it, and a NULL packet
is `E_PAR`.

| Field | Value |
| --- | --- |
| `sysstat` | In a task, `TSS_TSK`, with `TSS_DDSP` added while dispatch is disabled and `TSS_DINT` added while interrupts are disabled. In a handler, and before the first task starts, `TSS_INDP` alone. |
| `runtskid` | The running task; in a handler, the task it interrupted. 0 when there is none. |
| `schedtskid` | The task that should run: the first task of the ready queue of the best priority. 0 when no task is ready. |

`schedtskid` differs from `runtskid` while a better task is ready and the switch
to it has not been made, for example while dispatch is disabled. `TSS_DDSP`
means that `tk_dis_dsp` is in effect: a task that has disabled only interrupts
gets `TSS_DINT` alone, as the specification's syntax of `sysstat` allows.

`tk_rot_rdq` moves the first task of the ready queue of priority `tskpri` to the
end of that queue, and asks for a switch when the first task of the best queue
is not the running task. With dispatch enabled, a task that rotates its own
priority gives the CPU to the next task of that priority and runs again after
the others. With dispatch disabled the caller keeps the CPU, and the task that
moves to the end is the first of the queue, which may be another task: the
specification does not promise that the caller ends up last there. A queue of
fewer than two tasks stays as it is, and the call returns `E_OK`. A priority
below `TPRI_RUN` or above `CFN_MAX_PRI` is `E_PAR`. Any context may call it:

- `TPRI_RUN` (0) stands for the priority of the running task. In a handler that
  is the priority of the task it interrupted, and the switch is made when the
  handler ends.
- A rotation of a priority that the running task outranks reorders that queue
  and asks for no switch.
- Before the first task starts, `TPRI_RUN` changes nothing, and a priority
  number rotates its queue without asking for a switch.

`tk_dis_dsp` begins the dispatch-disabled state and `tk_ena_dsp` ends it. In
that state the running task keeps the CPU: a task that outranks it does not
preempt it, whether a handler or the running task made that task ready, a delay
ended, or `tk_rot_rdq` put it first in its queue. The kernel also holds back a
switch that a call made with interrupts disabled asked for just before
`tk_dis_dsp`, which the CPU takes once interrupts are enabled. Interrupts stay
enabled, so handlers still run. `tk_ena_dsp` asks for the switch to the task
that should run. The switch is made before the call returns, or when the caller
enables interrupts if it has disabled them.

- The calls do not nest. A second `tk_dis_dsp` changes nothing, one `tk_ena_dsp`
  ends the state however many `tk_dis_dsp` came before, and `tk_ena_dsp` with
  dispatch enabled returns `E_OK` and changes nothing.
- A handler gets `E_CTX` from both, as the specification marks the
  task-independent portion × for them. So does code before the first task
  starts, where no task exists whose dispatch could be disabled.
- The running task cannot give up the CPU while dispatch is disabled. Its wait
  calls return `E_CTX` (see [Context rules for wait calls](#context-rules-for-wait-calls)),
  `tk_ext_tsk` and `tk_exd_tsk` stop the system (see
  [Ending a task from an invalid context](#ending-a-task-from-an-invalid-context)),
  and a handler that suspends the running task with `tk_sus_tsk` gets `E_CTX`
  (see [Cancelling wake-up requests and suspending tasks](#cancelling-wake-up-requests-and-suspending-tasks)).
- Every other call works, and the switches it asks for wait for `tk_ena_dsp`.

Tests: `test/host/test_system_state.c` on the PC (every context the calls may be
called from, the queues a rotation changes, the switches that `tk_sta_tsk`,
`tk_chg_pri` and `tk_rot_rdq` ask for while dispatch is disabled, and that a
refused call changes nothing) and the `system-state` QEMU suite (the calls from
a task and from an alarm handler, a rotation that runs the next task before it
returns, and the switches that `tk_dis_dsp` holds back until `tk_ena_dsp`: a
task that outranks the caller, a delay that ends, an alarm handler that wakes a
task, a switch asked for before `tk_dis_dsp`, and a rotation).

## Making a task ready before the first task

Before the first task starts there is no current task, and the start-up code
picks the first task once it has made the tasks it starts ready. A call that
makes a task ready then (`tk_sta_tsk`, or a call that ends a wait: a signal, a
set, a mailbox send, a wake-up, a release, a delete or a time-out) changes the
task and the queues as at any other time, but picks no next task and asks for
no task switch. On the target only the start-up code runs then, so only
`tk_sta_tsk` reaches this case there.

Tests: the PC unit tests make a task ready with each of those calls and no
current task, and check that the next task and the switch request are left
alone.

## Calls from interrupt handlers

Which calls an interrupt handler may make, which return `E_CTX` and which stop
the system is in the table of
[Calls from a handler](interrupts.md#calls-from-a-handler), with the
specification references and the limits of its verification.
[interrupts.md](interrupts.md) also covers PLIC handler registration with
`tk_def_int`, source control with `EnableInt` and `DisableInt`, pending queries
with `CheckInt`, pending-request clearing with `ClearInt`, explicit completion
with `EndOfInt`, the interrupt stack,
task-stack space for traps and the rules for nested interrupts.

## System time (UTC)

`tk_set_utc` sets and `tk_get_utc` reads the system time as a `SYSTIM`: the
number of milliseconds since 1970-01-01 00:00:00 UTC, with the upper 32 bits in
`hi` and the lower 32 bits in `lo`. `tk_set_tim` and `tk_get_tim` set and read
the same clock counted from 1985-01-01 00:00:00, the TRON time. The service
profile declares `TK_SUPPORT_UTC` and `TK_SUPPORT_TRONTIME` true, and
`TK_SUPPORT_USEC` true. The microsecond calls are described under
[microsecond calls](#microsecond-calls).

- The clock reads 0 when the kernel starts its timer, whatever the machine
  timer reads at that point. The application sets the real date and time.
- The clock advances 10 ms at each kernel tick. A set value keeps its
  millisecond remainder: after setting 10005, the clock reads 10015 and then
  10025 at the next two ticks.
- A read counts the ticks that have passed even if their timer interrupt has
  not run yet. A set counts from the moment of the call, so those earlier
  ticks are not added again when the interrupt runs.
- A set changes neither when the next tick comes nor any wait. A timed wait
  counts ticks from its start and ends at the same tick, with the same result,
  whether the clock is set forward or back while it waits.
- The range is 0 to 2^63 − 1 ms. When the clock reaches 2^63 − 1 it stays
  there (saturates). This boundary behavior is this kernel's choice. A later
  valid set starts the clock again.

`tk_get_otm` reads the operating time in the same `SYSTIM` form: the
milliseconds since the kernel started its timer. It counts the same ticks as
the system time, pending ticks included, with the same 10 ms resolution, and
`tk_set_utc` never moves it.

The TRON time is the system time counted from 1985-01-01 00:00:00, which is
473385600000 ms (15 years with 4 leap days) after the UTC origin. `tk_set_tim`
and `tk_get_tim` set and read the clock of `tk_set_utc` and `tk_get_utc`, so
they share its ticks, its pending ticks and its waits.

- `tk_get_tim` is negative while the clock reads a time before 1985, as the
  two's complement across `hi` and `lo`, so `hi` is negative. That includes the
  time after the timer starts and before the first set: the clock reads 1970,
  and `tk_get_tim` reads −473385600000 ms.
- `tk_set_tim` takes 0 to 2^63 − 1 − 473385600000 ms, the times that the clock
  can hold. A time before 1985 (`hi` negative) is `E_PAR`, as in the reference
  implementation; only `tk_set_utc` sets the years from 1970 to 1985.
- A time past that range would put the clock past 2^63 − 1 ms. `tk_set_tim`
  returns `E_PAR` and changes nothing, instead of wrapping around or stopping
  the clock at its end. The reference implementation adds without a check. This
  boundary behavior is this kernel's choice.

The calls check their arguments in this order and change nothing when they
refuse:

1. `pk_tim` is NULL: `E_PAR`.
2. For `tk_set_utc` and `tk_set_tim`, `pk_tim->hi` is negative: `E_PAR`.
3. For `tk_set_tim`, the time is past the end of the range above: `E_PAR`.
4. The call comes from an ISR or there is no current task: `E_CTX`.

`tk_get_tim` and `tk_get_otm` check their pointer and their context in the
same order. A task with interrupts disabled may call any of the five. They
return with the interrupt state as the caller had it.

Tests: `test/host/test_system_time.c` covers the values, the ticks that are
still pending, the range boundaries, every context with interrupts enabled and
disabled, the five timed waits with the clock set forward and back, and the
operating time while the clock is set. For the TRON time it checks a table of
moments whose TRON times come from the calendar, the negative times, the sign
change at 1985 and both ends of the range. The `system-time` QEMU suite checks
the values, the waits, the operating time after a delay and a call from a real
timer interrupt.

## Microsecond calls

The 20 `_u` calls take and return times in microseconds. The tick stays 10 ms,
so the kernel keeps the resolution of the millisecond calls: a time is counted
in ticks, and only the offset that `tk_get_utc_u`, `tk_get_tim_u` and
`tk_get_otm_u` write is finer.

**Wait calls.** `tk_slp_tsk_u`, `tk_dly_tsk_u`, `tk_wai_sem_u`,
`tk_wai_flg_u`, `tk_wai_tev_u`, `tk_rcv_mbx_u`, `tk_snd_mbf_u`,
`tk_rcv_mbf_u`, `tk_loc_mtx_u`, `tk_get_mpf_u` and `tk_get_mpl_u` use the
same argument, context and object checks as their millisecond forms.

- `TMO_POL` (0) and `TMO_FEVR` (−1) pass through unchanged.
- A `tmout_u` below `TMO_FEVR` is `E_PAR`.
- A positive limit is rounded up to 10 ms ticks, plus one tick for the
  partial tick at entry. The timer queue retains the full range of `TMO_U`
  and the unsigned `RELTIM_U` of `tk_dly_tsk_u`.

**Clock calls.** `tk_get_utc_u` and `tk_get_tim_u` read the clock of
`tk_set_utc` and `tk_set_tim`, and `tk_get_otm_u` the operating time, in
microseconds, with the ticks counted as the millisecond calls count them (a
pending tick once). `ofs`, if not NULL, gets the nanoseconds from the last tick
edge, pending ticks included, to the call, counted by the machine timer; it is
less than one tick (10,000,000 ns). A set does not restart it: right after a
set in the middle of a tick, `ofs` is the time since that tick edge, not since
the set.

- The clock reads whole milliseconds that grow 10 ms per tick, plus a part
  below one millisecond (0 to 999 µs). Only `tk_set_utc_u` and `tk_set_tim_u`
  set that part. A set by `tk_set_utc` or `tk_set_tim` clears it, and so does
  the start of the timer. A tick adds whole milliseconds, so the part never
  carries into the milliseconds.
- `tk_set_utc_u` takes 0 to 2^63 − 1 µs, and `tk_set_tim_u` takes that range
  less the 1985 offset in microseconds. A negative time and one past the range
  are `E_PAR`.
- The UTC clock and the operating time in microseconds stop at 2^63 − 1 µs
  (about 292,471 years); the millisecond clock goes on to 2^63 − 1 ms. The TRON
  time stops with the UTC clock, at 2^63 − 1 µs less the 1985 offset. In the
  last 10 ms before the stop and after it, `ofs` is 0, so that the time plus
  `ofs` never goes back when the clock reaches 2^63 − 1 µs.
- The checks and their order are those of the millisecond calls: the get calls
  return `E_PAR` for a NULL pointer and the set calls for a time out of range,
  then all return `E_CTX` from an ISR or with no current task.

**Handlers.** The kernel keeps the times of cyclic and alarm handlers in
microseconds, and the millisecond calls multiply their times by 1000.

- `tk_cre_cyc_u` takes `cyctim_u` of 1000 to 2^63 − 1 µs and `cycphs_u` of 0 to
  2^63 − 1 µs, and returns `E_PAR` for others. The least cycle is the 1 ms of
  `tk_cre_cyc`; a shorter cycle would make the timer trap call the handler up
  to 10000 times at one tick to catch up.
- `tk_sta_alm_u` takes any `almtim_u`. A time that puts the due time past the
  range of the counter never comes due.
- `tk_ref_cyc_u` and `tk_ref_alm_u` report the time left in microseconds, and
  `tk_ref_cyc` and `tk_ref_alm` round the same time up to a whole millisecond,
  cut at `UINT_MAX`.
- Handlers are still called at a tick edge, so a time that is not a multiple of
  10 ms is met at the next tick edge after it.

Tests: `test/host/test_usec_wait.c`, `test/host/test_usec_clock.c` and
`test/host/test_usec_timers.c` cover the conversion and its limits, the sub-ms
part, the offset, the ranges and the schedule of the handlers; the `usec` QEMU
suite checks the calls against the real timer.

## Micro wait

`WaitUsec(usec)` and `WaitNsec(nsec)` spin on the 64-bit machine timer (10 MHz,
one count is 100 ns on the default board) and return when it has passed the time. The caller stays
in the running state: the calls take no lock, change no state and never
dispatch, so a task, a handler of the task-independent portion and a quasi-task
part may call them, with interrupts on or off. An interrupt that runs during
the wait makes it longer by the time of the handler.

- The time is rounded up to whole counts, and the loop waits for one count
  more, because the first read of the timer lies somewhere inside a count. A
  wait therefore never ends before the time asked. Under QEMU a read of the
  timer takes longer than a count, so the wait can be longer still.
- A time of 0 returns at once and does not read the timer.
- The count is computed in 64 bits, so `UINT_MAX` does not overflow it, and the
  timer is compared by a 64-bit difference, so a wait that starts just below a
  wrap of the low word works.
- The specification calls the accuracy approximate and defines no error code.

Tests: `test/host/test_micro_wait.c` drives a fake timer that moves a fixed
step per read and checks the least and the greatest time, the largest times,
the wrap and the contexts; the `micro-wait` QEMU suite checks the calls against
the real timer and in an alarm handler.

## Memory cache

The target has no cache, and the specification says a system without one does
nothing for `ControlCache`. `SetCacheMode` can only set `CM_OFF`, as the cache is
off already, so the profile has `TK_SUPPORT_CACHECTRL` and
`TK_SUPPORT_SETCACHEMODE` TRUE and `TK_SUPPORT_WBCACHE` and
`TK_SUPPORT_WTCACHE` FALSE. The calls take no lock and change no state, and they
work in every context, including the task-independent portion, which the
specification marks as unavailable without giving an error code.

- Both calls return the size of the area, which is `len`, when they succeed. The
  one exception is `SetCacheMode` with `CM_CONT`, below.
- The area is checked first: a `len` below 1, or an area that ends past the last
  byte of the 32-bit address space, is `E_PAR`. The address is not checked
  against a memory map, except for `CM_CONT`.
- `SetCacheMode` with `CM_CONT` sets only the contiguous area from `addr`, and
  stops just before memory that does not exist. The kernel has no memory map, so
  it takes the RAM of the board (`TKM_BOARD_RAM_BASE_ADDRESS` and
  `TKM_BOARD_RAM_SIZE`) as the only memory: it returns `len`, or the number of
  bytes from `addr` to the end of the RAM if that is less. For an `addr`
  outside the RAM it returns 0, a size, as the specification allows, not an
  error. Without `CM_CONT` the call returns `len` wherever the area lies.
  `ControlCache` has no such rule in the specification and always returns `len`.
- `SetCacheMode`: `CM_OFF`, with `CM_CONT` if wanted, succeeds. `CM_WB` and
  `CM_WT` are `E_NOSPT`, and so is a bit of an implementation-specific mode. The
  value that has both `CM_WB` and `CM_WT` names no mode and is `E_PAR`, unless
  it also has an unknown bit, which is checked first.
- `ControlCache`: `CC_FLUSH`, `CC_INVALIDATE` or both succeed and change
  nothing. A mode of 0 is `E_PAR`, and any other bit is `E_NOSPT`.
- The specification gives no values for the mode names. `include/sys/cache.h`
  defines them, so a program must use the names.

Tests: `test/host/test_cache.c` checks the sizes, the end of the address space,
every mode row and the contexts; the `cache` QEMU suite checks the calls on a RAM
area and in an alarm handler.

## Power saving

The kernel has no dispatcher that runs when no task is ready, because the idle
task takes its place. The idle task calls `low_pow()` where it halted with a
bare `wfi` before, still with interrupts disabled, and does so only while no
`tk_set_pow(TPW_DISLOWPOW)` is pending. Otherwise it spins and yields as it did
before. `low_pow()` and `off_pow()` are weak functions that execute `wfi`, so a
board with a real low-power or suspend mode defines its own.

- `tk_set_pow(TPW_DISLOWPOW)` and `tk_set_pow(TPW_ENALOWPOW)` count the
  requests. The idle task halts only at a count of 0. `TPW_ENALOWPOW` with none
  pending is `E_OBJ`, and a `TPW_DISLOWPOW` at 65535 pending requests is
  `E_QOVR`. The specification asks for at least 255.
- `tk_set_pow(TPW_DOSUSPEND)` masks the machine timer interrupt, calls
  `off_pow()` with interrupts disabled and gives the timer interrupt and the
  interrupt state back, so only another interrupt ends the suspend. A dispatch
  request that is pending ends it at once, which happens when a caller with
  interrupts disabled has just made a task ready. It leaves the count as it
  was. The system time does not stop: the ticks that fell due are counted when
  the timer interrupt is taken again, in a loop with interrupts disabled whose
  length grows with the time suspended.
- The default `off_pow()` waits for any interrupt that is enabled. A program
  without such a source, for example one that links no interrupt management and
  enables no PLIC source, does not return from `tk_set_pow(TPW_DOSUSPEND)`.
- A board's `low_pow()` and `off_pow()` must be in an object file that is linked
  directly, or in a library linked with `--whole-archive`. The linker keeps the
  weak definitions of the kernel library when the board's strong definitions
  are only in a later library. `low_pow()` runs on the 512 byte stack of the
  idle task.
- A `powmode` outside 1 to 3 is `E_PAR` in every context. A call from an ISR or
  before the first task starts is `E_CTX`, because the specification marks the
  task-independent portion as unavailable without an error code.
- `TK_SUPPORT_LOWPOWER` is TRUE, and `tk_sus_dev`, which the specification
  ties to it, is provided; see [Device I/O](#device-io).
- The kernel links `tk_set_pow` only when a program calls it.

Tests: `test/host/test_power.c` checks the errors, the count and the suspend
sequence; the `power` QEMU suite checks the idle task and the suspend on the
target.

## System configuration information

`tk_get_cfn()` and `tk_get_cfs()` read a constant table of names. A name has an
array of numbers or one string, and the kernel defines these:

| Name | Kind | Value |
| --- | --- | --- |
| `TSysName` | string | `tsukumo-core` |
| `TMaxTskId`, `TMaxSemId`, `TMaxFlgId`, `TMaxMbxId`, `TMaxMtxId`, `TMaxMbfId`, `TMaxMpfId`, `TMaxMplId`, `TMaxCycId`, `TMaxAlmId`, `TMaxSsyId` | numbers | the `CFN_MAX_*ID` limit of the build |
| `TMaxSsyPri` | numbers | `CFN_MAX_SSYPRI` |
| `TMaxRegDev` | numbers | `CFN_MAX_REGDEV` |
| `TMaxOpnDev` | numbers | `CFN_MAX_OPNDEV` |
| `TMaxReqDev` | numbers | `CFN_MAX_REQDEV` |
| `TTimPeriod` | numbers | 10, the tick in milliseconds |

- The specification names `TSysStkSz`, `TSVCLimit` and `TDEvtMbfSz` too. They
  are not defined: a task brings its own stack, the kernel has no protection
  levels, and it has no event message buffer for the device management.
- The return value is the number of values, or the length of the string, even
  if it exceeds `max`. A `max` of 0 only counts. Up to `max` values or
  characters are stored, and `tk_get_cfs()` appends a `'\0'` only if the string
  is shorter than `max`.
- A name that is not defined, a NULL name, or a name that has the other kind of
  data is `E_NOEXS`, and nothing is stored. A negative `max` or a NULL array
  stores nothing, as a `max` of 0 does.
- The calls read constant data, so they work in every context, including the
  task-independent portion, which the specification marks as unavailable
  without giving an error code.
- The kernel links the calls only when a program uses them.

Tests: `test/host/test_sysconf.c` checks every name, the rules for `max` and the
NUL, the errors and the contexts. The default limits repeat (16 four times, 8
four times, 4 three times), so `test/host/test_sysconf_limits.c` builds
`kernel/sysconf.c` again with a different limit for every object. The `sysconf`
QEMU suite checks the values on the target, the tick and a call in an alarm
handler.

## Fast locks

A fast lock excludes tasks that rarely wait. `CreateLock()` and `CreateMLock()`
take a semaphore or an event flag of the system, so the limits `CFN_MAX_SEMID`
and `CFN_MAX_FLGID` bound the locks, and a full table is `E_LIMIT`. The caller
owns the control block (`FastLock` or `FastMLock`) and must not touch its
members. A lock is free after it is created. The kernel links the calls only
when a program uses them. Both kinds of lock have `TA_NODISWAI`: a task that
banned waits with `tk_dis_wai()` still waits for a lock. Deleting and creating
a lock again starts a new lifetime even if the semaphore or event flag ID is
reused. A released waiter from the old lifetime cannot join the new queue or
change its waiter count.

- `Lock()` adds 1 to a count and enters the kernel only if the lock was held.
  It then waits on the semaphore, with no time limit and in the order of task
  priority. `Unlock()` signals the semaphore if a task waits, so the task that
  was woken has the lock. Any task may call `Unlock()`.
- `Lock()` has no error return. A wait that ends without the lock
  (`tk_rel_wai()`, `DeleteLock()`, `tk_ter_tsk()`) takes the task's 1 off the
  count as the wait ends. A task that `tk_rel_wai()` released adds it again
  and waits again when it runs, or takes the lock at once if the holder gave
  it back meanwhile; if the lock was deleted meanwhile, it returns without the
  lock and leaves the control block alone. A task that `DeleteLock()` released
  returns without the lock. If the task cannot wait because dispatch or
  interrupts are disabled, or the lock is deleted already, `Lock()` returns
  without the lock, and its count stays in the control block. A `Lock()` that
  finds the lock free calls no wait and works in every context.
- A multi-lock has one lock for each bit of `UINT`, the numbers 0 to 31. The
  numbers are independent, and the tasks that wait for one number queue in the
  order of task priority. `MLock()` returns `E_OK` when it holds the number.
  `MLockTmo()` and `MLockTmo_u()` return `E_TMOUT` no earlier than the time
  limit; the limit is in ms or in µs, and `TMO_POL` does not wait.
- `MUnlock()` gives the number to the task at the head of the queue for it:
  that task holds the number from then on, before it runs, so a task that locks
  the number next waits for it, as it does for a fast lock. A timed wait that
  has the number handed over returns `E_OK`, and the time limit never restarts.
  `MUnlock()` frees the number only if no task waits in a multi-lock call of
  that lock; the count of those tasks goes up as a wait begins and down as it
  ends, however it ends. Otherwise `MUnlock()` keeps the number held for a task
  that waits for it or, if none does (the tasks wait for other numbers), for
  the next task that finds it held.
- `DeleteMLock()` releases the waiting tasks with `E_DLT`, and `tk_rel_wai()`
  releases one with `E_RLWAI`; a wait that fails leaves the number with its
  holder. A task that `DeleteMLock()` released leaves the control block alone,
  so the block can be created again at once, and so does a task whose wait
  ended before the delete. A wait in the task-independent portion, or in a task
  that cannot wait (dispatch or interrupts disabled), gets the `E_CTX` of the
  event flag wait, even for a number that `MUnlock()` kept for a waiter. Such a
  call takes a number that nobody holds and that `MUnlock()` freed.
- `tk_ter_tsk()` on a task in `Lock()` or a multi-lock call that does not hold
  the lock leaves no count behind, whether the task waits, is suspended as
  well, or is ready after `tk_rel_wai()` or a time limit ended its wait and has
  not run yet: the kernel took the count back as the wait ended. A count left
  behind would keep the lock on the slow path, where a `Lock()` that cannot
  wait (dispatch disabled) returns without the lock and a multi-lock number
  stays held for a token that nobody takes. The count is bookkeeping of the
  kernel, not a resource that the task took. A task that `Unlock()` or
  `MUnlock()` served holds the lock or the number, though it has not run, and
  keeps it like any resource of a terminated task.
- The multi-lock calls return `E_PAR` for a NULL lock, a lock that is not
  created or is deleted, a number outside 0 to 31 and a time limit below
  `TMO_FEVR`. `MUnlock()` returns it for the first three, though the
  specification lists only `E_OK` for it. `Lock()`, `Unlock()` and
  `DeleteLock()` check nothing.

Tests: `test/host/test_fastlock.c` checks the calls that do not wait, every
refusal, the state and the end cause of a waiting task, the order of the
waiters, the context rules, the ban of waits, the use of the semaphores and
event flags of the system and the counts that `tk_ter_tsk()` leaves. The
`fastlock` QEMU suite checks contest, hand-over
of a lock and of a number, the time limit, the end of a wait and a lock that is
created again, with real tasks.

## System memory allocation

`Kmalloc()`, `Kcalloc()`, `Krealloc()` and `Kfree()` allocate from one area of
`TKM_KMALLOC_SIZE` bytes (8192 unless the build sets it) in the data of the
kernel. The kernel has no other memory management, so the area is the system
memory. A variable-size memory pool manages it. The first call that gets as far
as taking a block creates the pool, so the pool takes one of the
`CFN_MAX_MPLID` pools of the system from then on, and with none left the
allocation calls return NULL. A program that calls none of the four does not
link the library and keeps all its pools. `TK_SUPPORT_AUTOBUF` stays false: the
kernel objects do not take their memory from this area.

- The address of a block is a multiple of 8. Each block takes 8 bytes more than
  asked for, for its header, and the pool rounds the sum up to a multiple of 8
  and takes 8 bytes of the area for itself. The largest block is therefore
  `TKM_KMALLOC_SIZE - 16` bytes. `Kmalloc()` leaves the block as it was;
  `Kcalloc()` clears it.
- The calls never wait. `Kmalloc()` and `Kcalloc()` return NULL for a size of 0
  (also a `nmemb` of 0), for a size that the area cannot hold (a product of
  `nmemb` and `size` that does not fit `size_t` too), when no free area is big
  enough, and when no pool is left for the library.
- `Krealloc()` of NULL is `Kmalloc()`. A size of 0, or a block that cannot be
  made, frees the old block and returns NULL, as the specification says; this
  differs from `realloc()` of the C library, which keeps the old block.
  A size no bigger than the block has returns the block at the same address. A
  smaller size also gives the end of the block back to the area at once, as the
  specification says, so it works when the area is full; the block keeps only
  what it was shrunk to, and a later growth takes a new block. In the
  task-independent portion the end is not given back, as for `Kfree()`, and the
  block stays as it was. A bigger size takes a new block, copies the contents
  and frees the old one, so both blocks must fit in the area at once.
- The specification allows the calls in tasks and quasi-tasks only and leaves
  the task-independent portion and the states with dispatch or interrupts
  disabled undefined. `Kmalloc()`, `Kcalloc()` and a `Krealloc()` that needs a
  new block return NULL there, because the pool call that takes a block returns
  `E_CTX`; such a `Krealloc()` frees the old block when dispatch or interrupts
  are disabled, as it does for any failure. A call that is refused there can
  still have created the pool. `Kfree()` in the task-independent portion frees
  nothing, as it has no error to report. The pool has `TA_NODISWAI`: a task that
  banned memory pool waits with `tk_dis_wai()` still gets its blocks, since the
  calls never wait. The library does not check a pointer: a pointer that
  `Kmalloc()`, `Kcalloc()` or `Krealloc()` did not return is undefined, and so
  is a pool that the application did not create and deletes.

Tests: `test/host/test_kmalloc.c` checks the sizes and addresses of the blocks,
every NULL result, the contents that `Krealloc()` keeps, the memory that a
shrink gives back, the pool that the library takes, the contexts, and a long
random run that checks that no two blocks overlap and that all the memory comes
back. The `kmalloc` QEMU suite
checks tasks that hold blocks together, a block that `Krealloc()` moves among
other tasks, a block that another task frees, and a task with dispatch
disabled, with real tasks.

## Object names

`SetOBJNAME(exinf, name)` is a macro of `<tk/tkernel.h>`. It stores up to four
ASCII characters of `name` in the variable `exinf`, so that a debugger that
shows the `exinf` of an object as characters shows the name. The caller writes
the variable itself, as in `SetOBJNAME(ctsk.exinf, "TEST")`, not a pointer to
it. The macro takes no memory and no lock, calls no kernel function and has no
error, so it works in every context.

- The first four characters go to the first four bytes of the variable in
  order, so the bytes of `"TEST"` are `T`, `E`, `S`, `T` whatever the
  endianness.
- The copy ends at the first NUL, and the bytes of the variable that follow
  become NUL. A name of up to three characters is therefore a NUL-ended string
  in the variable, and the macro reads no byte past the end of the string. The
  reference implementation copies four bytes always, so it reads past a shorter
  string. A name of more than four characters gives its first four, with no
  NUL after them: a function of the C library needs the NUL added, as the
  specification says.
- The variable is a 32-bit one. A larger variable (a `void *` on a host with
  64-bit pointers, which the PC unit tests use) keeps its other bytes; a smaller
  one is overrun, and the macro does not check the size. The macro casts `name`
  to `CONST UB *`, so a plain string literal does not draw a warning about the
  signedness of the pointer. It evaluates `name` once and is one statement, so
  it is safe in an `if` and `else`.
- The name goes in the `exinf` of the object and nowhere else. It does not
  depend on `TK_SUPPORT_DSNAME` (false) or on `TA_DSNAME`, which the create
  calls refuse with `E_RSATR`: those are the object names of μT-Kernel/DS
  (`td_ref_dsname`), which the kernel keeps apart from `exinf` and does not
  have (see [td_ref_dsname and td_set_dsname](#td_ref_dsname-and-td_set_dsname)).

Tests: `test/host/test_objname.c` checks the bytes that the macro leaves, on a
variable between guard bytes and on the `exinf` of a `T_CTSK`, for names of
four, fewer and more characters, the bytes of a larger variable, the evaluation
of `name`, and the use as one statement. `test/public_declarations/consumer.c` compiles the macro for RV32.

## Task registers

`tk_get_reg()` reads and `tk_set_reg()` writes the registers that a task has
saved when it stopped running. The task is not the caller, and the calls work in
every state of a task but dormant: ready, waiting, suspended and
waiting-suspended. The registers go in three packets, and a NULL pointer leaves
a packet out:

- `T_REGS` holds ra, t0 to t2, s0, s1, a0 to a7, s2 to s11 and t3 to t6, in the
  order of the saved frame. The zero register is not in it, and neither are gp
  and tp, which the kernel never changes.
- `T_EIT` holds `pc`, the address the task resumes at (mepc).
- `T_CREGS` holds `sp`, the stack pointer the task resumes with. It is the end of
  the stack for a task that was started and has not run, and a task that has
  run gives the stack pointer it had when it stopped.

A task that was started and has not run has the registers of its start: a0 holds
the start code, a1 the extended information, `pc` the function, ra
`tk_ext_tsk()` (so the task ends when its function returns), and the other
registers have no defined value. `tk_set_reg()` before the task runs changes
where and with what it starts; after the task has stopped in a call, it changes
the registers that the task finds when the call returns.

- The checks run in this order: the context (`E_CTX` for a task-independent
  portion, also for a bad ID), the ID (`E_ID`; 0 from a task is `E_OBJ`, as the
  task is the caller), the task (`E_NOEXS`, `E_OBJ` for the calling task and for
  a dormant task), and for `tk_set_reg()` the values (`E_PAR`). A call that
  fails changes nothing: `tk_get_reg()` writes none of the packets and
  `tk_set_reg()` none of the registers.
- A dormant task has no registers: `tk_sta_tsk()` makes them. The specification
  gives `E_OBJ` only for the calling task; this is a defined choice.
- `tk_set_reg()` refuses with `E_PAR` a `pc` with bit 0 set (a program counter
  has none) and a `sp` other than the one `tk_get_reg()` returns. The frame of the
  registers lies at that stack pointer and cannot move, so a stack pointer can
  be written back but not changed.
- The calls disable interrupts while they copy, so the registers are those of
  one moment. The calls do not look at what a change does to the task: a
  register that holds a value the task does not expect, such as a changed s0 or
  ra, is the caller's concern. That includes a task in a task exception handler,
  whose registers hold the address of the record that the handler's return
  reads, and the idle task, which the kernel needs to stay ready.
- The stack pointer that `tk_get_reg()` returns is that of the moment the task
  stopped. A task that runs again before it is read again, and stops with
  another call depth or after a task exception handler, has another one, so a
  `tk_set_reg()` that passes back an old stack pointer gets `E_PAR`.
- `TK_SUPPORT_REGOPS` is true. `tk_get_cpr()` and `tk_set_cpr()` are not provided,
  as the target has no coprocessor (see the
  [conformance review](spec-conformance-review.md#task-registers)).

Tests: `test/host/test_regops.c` checks the registers of the start of a task,
that what is set is what is read in each state, the NULL packets, every refusal
in order with nothing changed, and the values of `E_PAR`. The `regops` QEMU suite
starts a task at another pc with other arguments, wakes a task with a register
that `tk_set_reg()` changed, and checks the refusal in an alarm handler.

## Debugger support

The calls of μT-Kernel/DS are declared in `<tk/dbgspt.h>`, which includes
`<tk/tkernel.h>`. A debugger may call them from the task-independent portion,
from a task exception handler and with interrupts or dispatching disabled. They
restore the interrupt state they found and never enable dispatching.

`TK_SUPPORT_DBGSPT` is true: the kernel provides all 48 calls of the
specification, two of them as calls that return `E_NOSPT` (see the
[conformance review](spec-conformance-review.md#defined-choices)). The
specification ties `td_lst_ssy()` and `td_ref_ssy()` to `TK_SUPPORT_SUBSYSTEM`
as well, which is false; they are provided all the same, as `tk_def_ssy()` and
`tk_ref_ssy()` are (see [subsystems](#subsystems)).

### td_get_reg and td_set_reg

`td_get_reg()` and `td_set_reg()` read and write the registers of a task as
[`tk_get_reg()` and `tk_set_reg()`](#task-registers) do, with the same packets,
the same refusals in the same order, and the same values for `E_PAR`. They differ
in the context:

- An ISR is not refused with `E_CTX`.
- TSK_SELF (0) from a task is `E_OBJ`, as the task is the caller. From an ISR it
  is `E_ID`, as no task is the caller and 0 is no task ID.
- The task that an ISR interrupted is the running task, and is `E_OBJ`.

Tests: `test/host/test_regops.c` checks every refusal in order with nothing
changed, from a task, from an ISR and before the first task; that the calls give
and take what the `tk_` calls do from a task and an ISR with interrupts on and
off; and the `E_PAR` values from an ISR. The `regops` QEMU suite calls them from
an alarm handler on a task that waits.

### td_lst_tsk and the ten calls like it

`td_lst_tsk()`, `td_lst_sem()`, `td_lst_flg()`, `td_lst_mbx()`, `td_lst_mtx()`,
`td_lst_mbf()`, `td_lst_mpf()`, `td_lst_mpl()`, `td_lst_cyc()`, `td_lst_alm()`
and `td_lst_ssy()` list the IDs of the objects of one kind that exist. Each takes
`ID list[]` and `INT nent`:

- The IDs go into `list[0]` and on, in ascending order, at most `nent` of them.
  The result is the number of objects that exist, so a result above `nent`
  means that the list is incomplete. Nothing is written after `list[nent - 1]`.
- A `nent` of 0 or less writes nothing and gives the count, whatever `list` is.
  A NULL `list` with a `nent` above 0 is `E_PAR`, the only error.
- The lists include the objects that the kernel makes for itself, so a debugger
  may see an ID that the application never created: the idle task and the
  initial task (while it exists), the semaphore that the device management makes
  when a task first waits, the semaphore of each open device, the semaphore of
  each fast lock, the event flag of each fast multi-lock, and the pool of
  `Kmalloc()`, which the first call makes. A subsystem exists while its
  priority is not 0.
- The call disables interrupts while it walks the table, so the list is that of
  one moment, and works from the task-independent portion. It changes nothing.
- Each call is in the file of the objects it lists, so an application that
  calls `td_lst_sem()` links `semaphore.c` (see
  [Kernel modules that are linked only when used](../developer/library-structure.md#kernel-modules-that-are-linked-only-when-used)).

Tests: `test/host/test_dbgspt_list.c` checks, for each of the eleven calls, the
list after objects are made and one is deleted, a full table, a list that is too
short, a NULL list, and a call from a task, from an ISR and with interrupts
disabled.

### td_ref_tsk and the fourteen calls like it

`td_ref_tsk()`, `td_ref_tex()`, `td_ref_sem()`, `td_ref_flg()`, `td_ref_mbx()`,
`td_ref_mtx()`, `td_ref_mbf()`, `td_ref_mpf()`, `td_ref_mpl()`, `td_ref_cyc()`,
`td_ref_cyc_u()`, `td_ref_alm()`, `td_ref_alm_u()`, `td_ref_sys()` and
`td_ref_ssy()` refer to the state of one object. Each gives the packet of the
`tk_ref_` call of the same object (`TD_RSEM` is `T_RSEM`, and so on), with the
same errors in the same order, and writes nothing when it refuses.

- They work from a task, from the task-independent portion and with interrupts
  disabled. `tk_ref_tex()`, `tk_ref_mtx()`, `tk_ref_mbf()`, `tk_ref_mpf()`,
  `tk_ref_mpl()` and `tk_ref_ssy()` return `E_CTX` to an ISR; the `td_` calls
  do not. `td_ref_ssy()` also works before the first task starts.
- TSK_SELF (0) from a task is that task. From an ISR it is `E_ID`, as no task is
  the caller and 0 is no task ID. The ID is checked before the packet.
- `td_ref_tsk()` adds to the packet of `tk_ref_tsk()` the start address of the
  task (`task`), the size of its stack (`stksz`) and the end of it (`istack`).
  The stack is the buffer that `tk_cre_tsk()` was given, so `istack` is
  `bufptr + stksz` and the stack grows down from it. The frame on which
  `tk_sta_tsk()` starts the task is the top of that stack, so `istack` is not
  the stack pointer of the task: `td_get_reg()` gives that. The values stay while
  the task exists, whatever its state. The kernel has no system stack, so
  `sstksz` and `isstack` do not exist.
- The packet and the layout come from one read with interrupts disabled, so
  they belong to the same task state.

Tests: `test/host/test_dbgspt_ref.c` checks, for the twelve calls that take an
object ID, the packet from a task, from an ISR and with interrupts off against
the `tk_ref_` call, and the refusals in order with nothing written (also for a
deleted object); `td_ref_ssy()` before the first task; `td_ref_sys()` and
`td_ref_tex()` in each context; and `td_ref_tsk()` for the added fields, for a
task in every state, for a task whose fields all differ (a priority that a mutex
raised, a wait for a semaphore, a suspension, queued wakeups, an event, a
disabled wait factor, an enabled exception), and for TSK_SELF. The `regops` QEMU
suite calls `td_ref_tsk()`, `td_ref_mtx()` and `td_ref_sys()` from an alarm
handler, where `tk_ref_mtx()` gives `E_CTX`.

### td_rdy_que and the eight queue calls

`td_sem_que()`, `td_flg_que()`, `td_mbx_que()`, `td_mtx_que()`, `td_smbf_que()`,
`td_rmbf_que()`, `td_mpf_que()` and `td_mpl_que()` list the tasks that wait for
an object, and `td_rdy_que()` the tasks of one priority that can run. Each takes
`ID list[]` and `INT nent` after the object ID (or the priority):

- The IDs go into `list[0]` and on, from the head of the queue, at most `nent` of
  them. The result is the number of tasks in the queue, so a result above `nent`
  means that the list is incomplete. Nothing is written after `list[nent - 1]`,
  and a `nent` of 0 or less writes nothing and gives the count, whatever `list`
  is. A NULL `list` with a `nent` above 0 is `E_PAR`.
- The checks run in the order ID (`E_ID`), list (`E_PAR`), object that exists
  (`E_NOEXS`). `td_rdy_que()` has no ID: a priority outside 1 to `CFN_MAX_PRI`
  is `E_PAR`, and 0 (`TPRI_RUN`) too.
- A wait queue is in the order of arrival, or in the order of priority for an
  object made with `TA_TPRI`; tasks of one priority are in the order of arrival.
  The receive queue of a message buffer is always in the order of arrival, as
  `TA_TPRI` is for the send queue only (the semaphore, event flag, mailbox,
  mutex and memory pool queues follow their attribute). `td_smbf_que()` and
  `td_rmbf_que()` give the two queues of one buffer.
- `td_rdy_que()` lists the running task and the ready tasks of the priority, in
  the order of the ready queue. The running task is first in the queue of its
  own priority, unless `tk_rot_rdq()` or `tk_chg_pri()` moved it to the end
  while the dispatch was disabled. A task that waits, is suspended or is dormant
  is not in it. The idle task is in the queue of `CFN_MAX_PRI` unless
  `tk_chg_pri()` moved it; its ID is one the application did not create.
- The call disables interrupts while it walks the queue, so the list is that of
  one moment, and works from the task-independent portion. It changes nothing.
- Each call is in the file of its object (`td_rdy_que()` in `task.c`), so an
  application that calls `td_sem_que()` links `semaphore.c`.

Tests: `test/host/test_dbgspt_que.c` checks, for the eight wait queues, the
order after tasks of different priorities wait (by arrival and by priority), the
other queue of a message buffer, an empty queue, a short list, a task that
leaves the queue, the refusals in order with nothing changed, also after a
delete, and a call from a task, from an ISR and with interrupts disabled. For
`td_rdy_que()` it checks the states that are listed and not, the rotation of the
queue, a priority out of range, a short list and the contexts.

### td_get_utc and the five calls like it

`td_get_utc()`, `td_get_tim()` and `td_get_otm()` give the time of `tk_get_utc()`,
`tk_get_tim()` and `tk_get_otm()` in milliseconds, and the `_u` calls give the
time of `tk_get_utc_u()`, `tk_get_tim_u()` and `tk_get_otm_u()` in microseconds.
Each also gives `*ofs`, the nanoseconds from the time returned to the time of
the call. For the `_u` calls this is the time since the last tick edge, as in the
`tk_get_*_u` calls (see "Clock calls" under
[Microsecond calls](#microsecond-calls)). The ms calls add the part of a
millisecond below `tim` that `tk_set_utc_u()` or `tk_set_tim_u()` set (0 to 999
µs), so that `tim` plus `ofs` is the time of the `_u` call.

- Unlike the `tk_get_` calls, they work from the task-independent portion and
  before the first task: they never return `E_CTX`. They also work with
  interrupts disabled, and restore the interrupt state they found.
- A NULL `tim` or `tim_u` is `E_PAR` and nothing is written. A NULL `ofs` is not
  an error: the time is written and the offset is left out. The specification
  lists only `E_OK`, and the reference implementation writes through the pointers
  without a check.
- A tick whose timer interrupt has not run is counted, as in the `tk_get_` calls,
  so the time since the tick edge is below one tick (10,000,000 ns) and the time
  and the offset belong to one moment. A read does not use up that tick: the timer interrupt counts it
  once.
- Setting the time with `tk_set_utc()` moves the UTC and the TRON time, not the
  operating time.
- A clock stops at 2^63 − 1 ms (the ms calls) or 2^63 − 1 µs (the `_u` calls),
  measured on the UTC scale. In the last 10 ms before that and after it, the
  tick phase is not in `*ofs`: it holds only the part of a millisecond that a
  set in µs gave (0 for the `_u` calls), so that `tim` plus `*ofs` never goes
  back when the clock reaches its end. `tk_get_utc()` and `td_get_utc()` give
  the same time; only `*ofs` differs.

Tests: `test/host/test_dbgspt_time.c` reads the six clocks at boot, between
edges and after an edge whose interrupt has not run, after a set of the time,
from a task, from an ISR, with interrupts disabled and before the first task,
with a NULL `tim` and a NULL `ofs`, and checks that a read leaves a pending tick
to the timer interrupt and that the time plus `*ofs` does not go back at the end
of a clock.

### td_ref_dsname and td_set_dsname

The specification supports these calls only with `TK_SUPPORT_DSNAME`, which is
false: the kernel has no DS object names, and the create calls refuse
`TA_DSNAME` with `E_RSATR`. The calls exist so that a debugger links, and both
return `E_NOSPT` for every `type`, `id` and `dsname`, as the reference
implementation does without object names. They check no argument, write nothing
and change nothing, and work from a task, an ISR and with interrupts disabled.

Tests: `test/host/test_dbgspt_name.c` calls both for every object type of the
specification, the reserved type and numbers that are no type, for an object
that exists, one that does not and IDs out of range, with a NULL name, in each
context.

### td_hok_svc, td_hok_dsp and td_hok_int

All three calls copy the routine pointers, so the packet need not outlive
the call. A NULL packet clears the hook and a NULL routine is skipped. All
three calls work from a task, an ISR and with interrupts disabled.

- `td_hok_svc` returns `E_OK`. A public `tk_` call except `tk_ret_int` passes
  its negative `TFN_*` code, caller information (`TD_CALINF`) and original
  arguments to `enter`. When the call returns, `leave` gets the same code,
  the result and the pointer returned by `enter` (NULL if it did not run).
  A task can block between these callbacks. A call that never returns has
  no `leave`. `leave` is read again when the call returns: clearing the hook (or
  its `leave`) during the call suppresses the exit callback, and a `leave`
  installed during the call is called, with a NULL pointer, because it never saw
  the `enter` of that call. This holds for a pair installed again with the same
  `enter` too: every `td_hok_svc` call during the call, from a task or an
  interrupt handler, makes the pointer NULL. The wrapper reads `enter` with
  the generation, and `leave` with the generation again, each under DI, so an
  interrupt cannot split a pointer from its generation. If no callback is
  installed on entry, the wrapper tail-calls the implementation, so a hook
  installed during that call does not trace its return. It reads that from
  one word, so an `enter` of one installation and a `leave` of the next one
  that are both NULL do not look like no callback.
  Callbacks run on the caller's stack. A task runs them in its quasi-task
  portion. Allow room for the wrapper and callback frames when sizing stacks.
  Debugger calls (`td_`), internal delegation and calls from the
  callbacks themselves do not generate additional pairs. This port has
  no extended SVC entry.
- `td_hok_dsp` returns `E_OK`. Every task switch calls `stop(tskid, tskstat)`
  for the task that leaves and then `exec(tskid)` for the one that starts,
  with dispatching disabled and interrupts off, and no switch to the task that
  already runs. `tskstat` is the state the task has stopped in: `TTS_RDY`,
  `TTS_WAI`, `TTS_SUS`, `TTS_WAS` or `TTS_DMT`, and 0 for a task that `tk_exd_tsk`
  removed. The switch at the end of a task (`tk_ext_tsk`, `tk_exd_tsk`) is a
  switch like the others. The start of the first task of the system is not
  hooked, since no hook can be set before it.
- `td_hok_int` returns `E_OK`. One pair of routines serves all interrupt
  numbers: `enter(intno)` runs before and `leave(intno)` after each `TA_HLNG`
  handler that `tk_def_int` defined, with the number the handler gets, and
  `enter()` runs with interrupts disabled. `leave()` runs with the interrupt
  state the handler left. A handler that starts after the call is hooked; one
  that is already running is not, and one that was hooked and clears the hook
  still gets its `leave()`. A `TA_ASM` handler and the
  timer interrupt, which is not an external one, are not hooked.

The routines run on the stack that is in use: the interrupt stack for a switch
that `schedule()` makes at the end of an interrupt and for interrupt hooks,
with one more kernel frame per interrupt level, and the stack of the
ending task for the switch at the end of a task. As the specification says, the
routines of `td_hok_dsp` call `td_` calls only and no `tk_` call: at the end of a
task, a call such as `tk_sta_tsk` or `tk_cre_tsk` would reuse the stack or the
control block that the routine runs on, and one such as `tk_dis_dsp` would leave
the next task with dispatching disabled. The routines of `td_hok_int` run as
part of the interrupt handler and call what an interrupt handler may call.

Even with no callbacks registered, the dispatch and interrupt hooks add
instructions while interrupts are disabled. The system call hook checks
run in the caller's interrupt state. The table shows RV32 `minstret` samples on
QEMU virt 9.2.50 with Clang 21.1.8 and `-icount shift=5,sleep=off`.

| Interval | Debug without checks | Debug with checks | Release without checks | Release with checks |
| --- | ---: | ---: | ---: | ---: |
| Task switch in `schedule()` | 26 | 58 | 15 | 32 |
| UART interrupt preparation | 160 | 178 | 38 | 44 |
| `tk_get_tid()` call | 23 | 44 | 7 | 28 |

To repeat, use `handler_runs_with_its_interrupt_number` in the `interrupt`
suite. Compare builds with and without the dispatch and interrupt hook checks.
Read `minstret` with a compiler memory barrier at entry to
`tkmc_prepare_external_interrupt()` and just before its final `EI`. After the
second UART interrupt and cleanup, call `tk_dly_tsk(1)` and read the last
switch sample, taken from entry to `schedule()` until just before
`tkmc_resume_frame()`. Store each difference in a volatile word and print it
outside the measured interval. For the system call sample, use three consecutive
`minstret` reads with compiler memory barriers after the delay. Call
`tkmc_impl_tk_get_tid()` between the first two and `tk_get_tid()` between
the last two. The direct call measures the implementation without the public
wrapper. These samples exclude trap entry, register
restoration and callback execution. They measure instructions on these paths,
not elapsed time or a worst-case bound.

The host tests check the arguments and result of a traced call, the caller's
state and clearing the service hook. The `timer-switch` suite checks that a
microsecond delay preserves the callback pointer across a task switch.

Tests: `test/host/test_dbgspt_hook.c` (the interrupt hook around a handler,
for every source, replacement and clearing, a NULL routine, the end of the
interrupt, a hook set or cleared by a handler; the call of the dispatch hook as
`schedule()` makes it, with every state; each call in each context), the QEMU case
`dispatch_hook_reports_each_switch` in the suite `timer-switch` (switches made
by `schedule()` and by the end of a task) and
`hook_runs_around_hlng_handler_and_stops_when_cleared` in the suite `interrupt`
(the order, the interrupt number, interrupts disabled in `enter()`, and the
clearing), and `hook_does_not_touch_ta_asm_handlers` in the same suite.

## Device registration

`tk_def_dev()` registers, updates or deletes a device driver by the physical
device name, and `tk_ref_idv()` gives the initial information of the device
management. The table of registered devices is what the calls of
[Device I/O](#device-io) use; the driver functions of `T_DDEV` are called from
those calls only.

- A name is 1 to 8 ASCII letters. A NULL name, an empty name, a longer one, or
  one with a digit or another character is `E_PAR`. `nsub` is 0 to 255 and the
  logical name of the last subunit (the name followed by the number `nsub - 1`)
  must not exceed 8 characters; otherwise `E_PAR`. A NULL `ddev` deletes the
  device.
- `drvatr` takes `TDA_OPENREQ`, `TDA_TMO_U` and `TDA_DEV_D` (`TK_SUPPORT_LARGEDEV`
  is true); any undefined bit is `E_RSATR`. An update that adds or removes
  `TDA_DEV_D` while the device has an open descriptor is `E_BUSY` and changes
  nothing: the request packets of the open descriptors have the layout that
  `TDA_DEV_D` chose.
- The call returns the device ID, also for a delete. The ID is
  `(index + 1) << 8`, where `index` is the position in the table of
  `CFN_MAX_REGDEV` entries (8 unless the build sets it). The specification gives
  subunit `n` the ID `devid + n + 1` and allows up to 255 subunits, so the IDs
  of two devices are 256 apart. A name that is registered again is an update
  and keeps its ID, also when the table is full. A new name with no free entry
  is `E_LIMIT`, and a delete of a name that is not registered is `E_NOEXS`.
- The checks run in the order parameters, context, table, and a refused call
  changes nothing. The context is `E_CTX` in the task-independent portion, with
  dispatch disabled and before the first task starts, as for `tk_evt_ssy()`
  below; interrupts disabled are allowed.
- After the table is changed, `tk_def_dev()` calls `tk_evt_ssy()` for every
  subsystem with `TSEVT_DEVICE_REGIST` (register and update) or
  `TSEVT_DEVICE_DELETE` and the device ID as `info`. It ignores the result,
  because the table has changed already. The call comes after the critical
  section of `tk_def_dev()`, in the interrupt state of the caller, so a task
  with interrupts disabled gets the event with them disabled.
  The events reach the subsystems in the order of the changes of the table: a
  task holds a lock from the change to the end of the event, and another task
  that calls `tk_def_dev()` waits until the lock is free. The lock is recursive,
  so an event function can call `tk_def_dev()`; the nested change and its event
  then happen inside the event function, before it returns. The nested event
  reaches every subsystem before the outer event reaches the subsystems after
  the calling one, so a later subsystem sees the inner device first. A task that
  can wait is in the quasi-task part for the whole call, also while it waits for
  the lock, so a task exception raised for it starts after the call has released
  the lock, and a handler that ends the task or leaves with `longjmp` cannot keep
  the lock or a count of waiters. A `tk_rel_wai()`
  on the waiting task does not end its wait. A caller with interrupts disabled
  cannot wait and does not take the lock: its event can come before the event
  of a task that is between its change and its event. The first task that has to
  wait takes a semaphore of the system for the lock and keeps it, so one of the
  `CFN_MAX_SEMID` semaphores is gone from then on and an application must not
  delete it; if none is left the call is `E_LIMIT` and changes nothing. The
  release wakes every waiter, and each looks at the lock again, so a waiter that
  is refused or ended does not leave the next one asleep. A waiter counts until
  it runs, so a release in between signals for it again; the spare wake-ups cost
  a later waiter one more look at the lock each. A `tk_dis_wai()` does
  not end the wait. A task that waits for the lock cannot serve a task that
  waits for it: an event function that waits for a task which calls
  `tk_def_dev()` in the meantime deadlocks. A task that ends
  (`tk_ter_tsk()`, `tk_ext_tsk()` or `tk_exd_tsk()`) between its change and its
  event, for example in an event function, never releases the lock, so the
  kernel releases it for the task with every level of its depth and wakes the
  waiters. The event function is not unwound, and the subsystems after it do not
  get the event of that change. A task that ends while it counts as a waiter
  (`tk_ter_tsk()`, `tk_ext_tsk()` or `tk_exd_tsk()`, in the wait or just before
  or after it) is taken out of the count, once for each wait that has not ended:
  a task exception handler starts whenever the task is dispatched, also between
  the count and the end of a wait, and its `tk_def_dev()` can wait again, so the
  task can count more than once. A count that stayed too high would
  make every later release signal the semaphore too often until a signal that
  would overflow it (`E_QOVR`) changes nothing, and the real waiters would sleep
  for good. A task that ends after a release woke it leaves no token, because the
  release hands its tokens to the tasks that wait in the semaphore. A task that
  counted itself and ends before it begins to wait leaves one token for each
  release that came in between; each is a spare wake-up that costs a later
  waiter one more look at the lock, and no more.
- The kernel has no event message buffer of its own, so `evtmbfid` of the
  packet is 0, both from `tk_def_dev()` (written only when the call registers
  or updates) and from `tk_ref_idv()`. `tk_ref_idv()` returns `E_PAR` for a
  NULL packet and `E_CTX` in the task-independent portion and before the first
  task.
- Deleting a device that has an open descriptor is `E_BUSY` and changes
  nothing, as in the reference implementation. The specification lists only
  `E_LIMIT` and `E_NOEXS` for this call and does not say what a delete of an
  open device does. An update of a device that is open is allowed and takes
  effect for the next call of a driver function.

Tests: `test/host/test_device.c` checks every rule of the name and `nsub`, the
attributes, the contexts, the order of the checks, the IDs, update and delete,
a full table, the events and what they carry, the packet, and a long random run
against a model of the table; `test/host/test_deviceio.c` checks the `E_BUSY`
of a delete while the device is open. The `device` QEMU suite checks tasks that register
different devices and the same one, the event reaching a real subsystem, the
order of the events when a second task changes the table while the first one
is still telling the subsystems (also after a `tk_rel_wai()` on the second), the
packets of both calls and a refusal in a handler of the task-independent
portion. It also checks that a waiter that is refused does not leave the next
waiter asleep, that `tk_dis_wai()` does not end the wait, and that a task
exception which an event function raises for its own task starts the handler
when the call ends, so that a handler which ends the task does not keep the
lock. `test_device.c` also checks that the lock is held, with the task in the
quasi-task part, while the subsystems are told, that an event function can
register a device, that a caller with interrupts disabled does not take it, that
a refused call (an unknown name, a bad parameter, a full table) leaves it free,
and the `E_LIMIT` of a task that must wait and finds no semaphore, that a
task which ends while a nested wait of its task exception handler is counted
leaves no count, and that a task which ends in an event function leaves the lock free (both in `test_device.c`
and in the `device` suite, where the waiting task goes on).

## Device information

`tk_get_dev()` gives the name of a device from its ID, `tk_ref_dev()` the ID and
the information of a device from its name, `tk_oref_dev()` the same for an open
descriptor, and `tk_lst_dev()` lists the registered devices. They read the
table of [registered devices](#device-registration) and the table of open
devices; none of them waits or calls a driver function.

- **Names and IDs.** A logical name is the physical name followed by the number
  `n` of a subunit (0 to `nsub - 1`, up to 3 digits), and the ID of that subunit
  is the ID of the physical device plus `n + 1`, as `tk_opn_dev()` reads them.
  Leading zeros are read as digits (`hda01` is subunit 1), so a subunit has
  several names for `tk_ref_dev()` and one name from `tk_get_dev()`.
  `tk_get_dev()` writes the name (at most `L_DEVNM + 1` bytes with the NUL) and
  returns the ID of the physical device, also for a subunit. `tk_ref_dev()`
  returns the ID of the device it names, a subunit's ID for a logical name, and
  writes `devatr`, `blksz` and `nsub` of the registration and `subno`, which is
  0 for a physical device and `n + 1` for a subunit. A NULL `rdev` writes
  nothing. `tk_oref_dev()` does the same for the device that `dd` names.
- **Errors.** `devnm` NULL is `E_PAR` for `tk_get_dev()` and `tk_ref_dev()`, as
  for `tk_opn_dev()`. A `devid` that is not a registered device or one of its
  subunits, a name that no registration has (also a name with too many letters
  or digits) and a subunit above `nsub - 1` are `E_NOEXS`. `tk_oref_dev()` gives
  `E_ID` for a `dd` that is out of range, free, being opened or being closed;
  only the out-of-range check comes before the context check.
  A `tk_def_dev()` update may lower `nsub` while a subunit is open: the
  descriptor still names that subunit, so `tk_oref_dev()` gives its `subno`
  although it is above the new `nsub`, while `tk_get_dev()` of its ID is
  `E_NOEXS`.
  The checks run in the order parameters (`E_PAR`, `E_ID` for an out-of-range
  `dd`), context, state (`E_ID` for a `dd` that is not open).
  A refused call writes nothing.
- **`tk_lst_dev()`.** The registered devices are numbered 0 to N - 1 in the order
  of the table entries, so a device that is registered after a delete may take
  the place of the one deleted. The call writes `ndev` entries from number
  `start` (`devatr`, `blksz`, `nsub` and the physical name, padded with NUL up to
  `L_DEVNM` and with no NUL when the name has 8 letters) and returns the number
  of devices from `start` on, N - `start`. A result of `ndev` or less means that
  all were written. `ndev` 0 writes nothing and accepts a NULL `ldev`. A
  `start` of N or more, also with an empty table, is `E_NOEXS`. A negative
  `start` or `ndev`, and a NULL `ldev` with `ndev` above 0, are `E_PAR`; the
  specification lists neither (the reference implementation returns `E_PAR` for
  a negative number and does not check the pointer).
- **Contexts.** The calls return `E_CTX` in the task-independent portion and
  before the first task starts. They work in the quasi-task part and with
  interrupts or dispatch disabled, because they never wait. The table is read
  with interrupts disabled, so the answer is one state of the table.

Tests: `test/host/test_deviceinfo.c` checks the names and IDs of every unit of a
device (a round trip over 256 units), the information of a physical device and
a subunit, every refusal and that it writes nothing, a descriptor that is being
opened or closed, the list from every `start` with a short, a long and an empty
`ndev`, a delete and a registration between two lists (also from a `start`
behind a free entry), the order of the checks, and the contexts. The
`device` and `deviceio` QEMU suites read the information on the target.

## Device I/O

`tk_opn_dev()` opens a registered device and gives a device descriptor `dd`,
`tk_cls_dev()` closes it, `tk_rea_dev()` and `tk_wri_dev()` start a request and
return its ID, `tk_wai_dev()` waits for the end of requests, `tk_srea_dev()` and
`tk_swri_dev()` do both in one call, `tk_sus_dev()` suspends the devices, and
`tk_evt_dev()` sends an event to a driver. `tk_rea_dev_du()`, `tk_wri_dev_du()`,
`tk_srea_dev_d()`, `tk_swri_dev_d()` and `tk_wai_dev_u()` are the same calls with
a 64-bit start number or a time limit in microseconds; the rule "64-bit start
numbers and limits in microseconds" below says what differs.

- **Descriptors.** The table has `CFN_MAX_OPNDEV` entries (16 unless the build
  sets it) and `dd` is the index plus 1. `E_LIMIT` means no entry is free, or no
  semaphore is left: each descriptor owns one semaphore of the system (one of
  the `CFN_MAX_SEMID`), which `tk_cls_dev()` waits on (it has `TA_NODISWAI`, so
  `tk_dis_wai()` cannot make the close fail, and a `tk_rel_wai()` on the closing
  task makes it wait again). At most `CFN_MAX_REQDEV` requests (16) can be started and not
  yet ended; the call that finds none left is `E_LIMIT`.
- **Names.** The name is the physical name, or the physical name followed by
  the number `n` of a subunit (up to 3 digits). The unit is `n + 1`, and the
  device ID that the driver gets is the physical ID plus the unit, as in
  `tk_def_dev()`. A name that is not registered, a subunit above `nsub - 1`, a
  name that has other characters than letters and digits in that order, and a
  name of more than `L_DEVNM` (8) characters in all (leading zeros of `n`
  count) are `E_NOEXS`.
- **Open modes.** `omode` needs `TD_READ`, `TD_WRITE` or `TD_UPDATE` (`E_PAR`
  otherwise); `TD_EXCL`, `TD_WEXCL` and `TD_REXCL` can be added, and no other
  bit of `omode` is checked. An open
  that the descriptors of the same device forbid by Table 1 of the
  specification is `E_BUSY`. The physical device counts together with all its
  subunits, and two subunits do not count together.
- **Driver functions.** The open function runs for the first open of a unit,
  or for every open when the driver has `TDA_OPENREQ`; the close function runs
  for the last close of a unit, or for every close with `TDA_OPENREQ`.
  `TD_EJECT` reaches the close function of the last close only. A driver
  function that is NULL is skipped, except that a driver with no start function
  makes `tk_rea_dev()` and `tk_wri_dev()` `E_NOSPT`, one with no wait function
  makes `tk_wai_dev()` `E_NOSPT`, and one with no event function makes
  `tk_evt_dev()` `E_NOSPT`. An open of the same unit during descriptor setup
  or retirement returns `E_BUSY`. The caller can retry after the driver returns.
  An error of the open function frees the descriptor and is the result of
  `tk_opn_dev()`; an error of the close function is the result of
  `tk_cls_dev()`, and the descriptor is free in both cases. With `TDA_TMO_U` the
  time limits that the driver functions get are in microseconds (`TMO_POL` and
  `TMO_FEVR` unchanged).
- **Context of a driver function.** A driver function runs in the calling task
  with interrupts enabled and no kernel lock held, as the quasi-task part of the
  task (`tk_ref_sys()` reports `TSS_QTSK`), so it can wait. A code raised for
  the task with `tk_ras_tex()` starts when the call has finished with its tables
  (the request, the wait lists and the descriptor), just before the call
  returns, not inside the driver function.
- **Requests.** The packet that the driver functions get is
  `T_DEVREQ` (`T_DEVREQ_D` for a driver with `TDA_DEV_D`) with `devid`, `cmd`,
  `start`, `size` and `buf`; `exinf` of the
  packet is the driver's and starts at NULL. The packets of one descriptor are
  in the order they were started. The start numbers below 0 name
  attribute data. For every start number, reading needs `TD_READ` or
  `TD_UPDATE` and writing needs `TD_WRITE` or `TD_UPDATE` (`E_OACV`).
  An error of the start function frees the
  request and is the result of the call.
- **Waiting.** `tk_wai_dev(dd, reqid, ...)` calls the wait function with that
  one request. With `reqid` 0 it passes the requests of `dd` that the driver
  has accepted (those that a task is still starting are not in the list), linked
  with `next`, in the order started, and the request that the wait function
  names ends. When the wait function names a request, the size and the error of
  its packet go to `asize` and `ioer`, the request is freed, and the result is
  its ID. A negative result of the wait function (`E_TMOUT`, `E_ABORT`) is the
  result of the call, writes `asize` and `ioer` not, and keeps the request. An
  index outside the list is `E_SYS`. Two tasks cannot wait for one request, nor
  a task for any request while another waits for one (`E_OBJ`); `reqid` 0 with no
  request to wait for is `E_NOEXS`, and a `reqid` that is not a request of `dd`
  is `E_ID`.
- **Closing with tasks in the driver.** `tk_cls_dev()` sets the abort flag of
  the packets, calls the abort function once for each task that is in the start
  function or in the wait function of one request, and once for a wait for any
  request (with the whole list), waits until every one of those calls has
  returned (the calls are counted before the first abort function runs, so a
  task that leaves meanwhile does not shorten the wait; the closing task is in
  the quasi-task part until the descriptor is free), then waits for each request that nobody waited for with the abort
  flag set (the result is ignored) and frees it, and only then calls the close
  function. A call on the descriptor that comes while the close runs is `E_ID`.
  A task that ends inside an abort function that `tk_cls_dev()` called (it was
  terminated, or it called `tk_ext_tsk()` or `tk_exd_tsk()`) leaves the rest of
  the close undone, because the abort function runs in a task and the code that
  runs when a task ends has interrupts disabled. The call whose abort function
  was cut short, and the calls whose abort function the close had not called
  yet, get no abort. The descriptor stays closing with no owner, so
  `tk_cls_dev()` returns `E_ID` for it, and a task exception on a task in the
  driver does not abort that task's call. The kernel frees the descriptor when
  the last of those calls has returned from the driver or its task has ended.
- **Context and order of checks.** An ID or parameter error (`E_ID`, `E_PAR`)
  comes first, then the context, then the state. Every call here that opens,
  closes, starts, waits, suspends or sends is `E_CTX` in the task-independent
  portion, with dispatch or interrupts disabled and before the first task
  starts. A refused call changes nothing and calls no driver function.
- **64-bit start numbers and limits in microseconds.** Every call of the
  section goes through the same code, so the rules above hold for the five new
  calls. A driver with `TDA_DEV_D` gets a `T_DEVREQ_D` (the same fields up to
  `abort`, then `start_d`) in all its functions, from the calls with a W start
  number as well (sign-extended). For a driver without `TDA_DEV_D` a `start_d`
  that does not fit a W is `E_PAR`, checked after the descriptor is known to be
  open and before the open mode (`E_OACV`); the driver is not called. The open
  mode applies to all 64-bit start numbers. A limit below `TMO_FEVR` is
  `E_PAR` with the parameters. A driver with `TDA_TMO_U` gets the limit as it
  is (a limit in ms of the older calls is multiplied by 1000); a driver without
  it gets a limit in us rounded up to whole ms, and `INT_MAX` ms for a longer
  one, so a wait of more than 24 days ends early. `tk_srea_dev_d()` and
  `tk_swri_dev_d()` wait without limit. The drivers' functions are called with
  the function type that the attributes give (`T_DEVREQ` or `T_DEVREQ_D`, ms or
  us), so a driver with both attributes has the 64-bit packet and the limit in
  us.
- **`tk_sus_dev()`.** `TD_DISSUS` adds 1 to the count of requests that forbid
  suspending (up to 65535, then `E_QOVR`), `TD_ENASUS` subtracts 1 (no change at
  0) and `TD_CHECK` only reads it; each returns the count. `TD_SUSPEND` is
  `E_BUSY` while the count is not 0 unless `TD_FORCE` is added; otherwise it
  calls `tk_evt_ssy()` for `TSEVT_SUSPEND_BEGIN`, sends `TDV_SUSPEND` to every
  registered physical device (the devices that are not disks first), sends
  `TSEVT_SUSPEND_DONE`, calls `tk_set_pow(TPW_DOSUSPEND)` (which runs the
  board's `off_pow()`), and on its return sends `TSEVT_RESUME_BEGIN`,
  `TDV_RESUME` (the disks first), and `TSEVT_RESUME_DONE`. It returns the count.
  The result of every event function is ignored. Only the low 4 bits
  of `mode` choose the action, and a value there other than those four is
  `E_PAR`. No lock is held, so a task can register a device between the
  events.
- **`tk_evt_dev()`.** `evttyp` below 0 is `E_PAR`, the negative types being the
  ones that `tk_sus_dev()` sends; a `devid` that is not a registered device or
  one of its subunits is `E_NOEXS`. The call returns what the event function
  returns, with `evtinf` and the `exinf` of the registration.
- **Task exceptions.** When an enabled task exception is raised for a task
  inside a device driver's `execfn` or `waitfn`, the kernel sets the
  active request's abort flag and calls the driver's `abortfn` from the raising
  task as a quasi-task part. A wait for several requests calls `abortfn` once
  with the whole list and leaves their abort flags clear. The task exception
  handler waits until the active driver function returns. A request outside an
  active driver function is not affected. The separate extended-SVC
  `breakfn` mechanism for subsystems is not implemented (see
  [Subsystems](#subsystems)).
  A task that ends inside the abort function it called (it was terminated, or
  it called `tk_ext_tsk()`) never returns to the code that finishes the abort.
  The kernel finishes it when the task ends, for every request that the task
  marked, also those whose abort function it had not called yet: a request
  that is done on an open descriptor is freed, and the `tk_cls_dev()` that
  counted the call stops waiting for it. The requests that stay count as not
  aborted: the call that was running was cut short and its effect is unknown,
  and for the requests whose abort function the task had not called yet, the
  next call is the first. A task exception, a later `tk_cls_dev()` and a
  `tk_cls_dev()` that is already waiting call the abort function for a task
  that is still in the driver; the waiting one is woken when the task ends and
  scans the calls again, so it returns once those calls have returned. The
  abort flag of the packet stays as the ended task left it (set for a single
  request; for a wait for several requests it was never set).
  Termination detaches a task from its active requests before its ID can be
  reused. It cannot unwind driver code: the driver sees a function that never
  returns, and the kernel never calls the open or close function for the ended
  task. What the application cannot repair, the kernel frees. A task that ends
  in `tk_opn_dev()` (also in the open function) or in `tk_cls_dev()` (in the
  abort wait or in the close function) leaves no descriptor behind: the
  descriptor and its semaphore are freed at once, or, for a close that has
  tasks in driver functions of the descriptor, when the last of them has
  returned or ended. Its requests go with it, except those whose packets the
  driver still holds: a request that the driver accepted (or whose start
  function never returned) and that no wait function has ended. The driver may
  still write such a packet, so the request and its descriptor stay for good,
  and only the semaphore is deleted. That request slot and that descriptor slot
  are never handed out again, the unit cannot be opened again (`E_BUSY`), and
  the device cannot be deleted (`E_BUSY`). A descriptor that is open stays
  open, and any task can close it. The open or close function that never
  returned has left the driver in a state that the driver must repair itself.

Tests: `test/host/test_deviceio.c` checks every table of the descriptors,
Table 1 of the open modes, the order of the checks, the contexts, the packets,
the waits and their errors, the time limits of `TDA_TMO_U`, the close with
requests left, a task that ends in the open function, in the close function,
in the abort wait of a close or in the wait function of a close (the packet
that the driver holds is never handed out again), a task that ends in the
abort function that a task exception called (the request can be waited for, the
close completes, and the abort function is called again for a task still in the
driver; a close that was already waiting is woken), a name longer than
`L_DEVNM`, the calls on a
descriptor that is closing (`E_ID`), a driver with no
open, close or abort function, `tk_sus_dev()` and `tk_evt_dev()`. The `deviceio` QEMU suite
checks, between real tasks, a wait that a completion ends, the abort of a task
in the wait function, in a wait for any request and in the start function and
that `tk_cls_dev()` waits until it has left (also with two tasks of which one
leaves during the abort, after a `tk_rel_wai()` on the closing task, and for a
driver without an abort function, or when the task that aborted the target's call
ends in the abort function: the close calls the abort function itself), the
requests that nobody waited for or that
the driver completes or accepts during the close, a code raised in a driver
function or for the closing task, a handler that ends the task, a task that
ends in the open function, in the close function or in the abort wait of a
close whose last driver call then returns, the order of `tk_sus_dev()` with the
board's `off_pow()`, an exclusive open between tasks and the refusals in a
handler, and a driver with `TDA_DEV_D` and `TDA_TMO_U` (64-bit values across the
calling convention, the abort of a task in its wait function). `test/host/test_devicelarge.c`
checks the packet and the limit that each of the four kinds of driver gets, the
64-bit start numbers and the `E_PAR` for one that a W cannot hold, the attribute
range of the open mode, the wait for any request with 64-bit packets, and the
`E_BUSY` of an update that changes `TDA_DEV_D` of an open device.

## Cyclic handlers

`tk_cre_cyc` creates one of `CFN_MAX_CYCID` (4) cyclic handlers and
`tk_del_cyc` deletes one. The kernel counts their times in microseconds of
operating time (see `tk_get_otm_u`) and calls them from the timer interrupt, at
the 10 ms tick resolution:

- A creation can come at any time before the next tick edge, so the first call
  is due `cycphs` ms after that edge: at the first tick at least
  `cycphs` + 10 ms after the tick count read at the creation. The reference
  implementation adds the same tick.
- Each later call is due `cyctim` ms after the time the one before was due,
  not after it was made, so the calls keep their phase: a cycle of 15 ms
  alternates one and two ticks.
- A started handler is called once for each of its times that is due. When
  the timer interrupt came late, or the cycle is shorter than a tick, several
  calls are made at one tick, so that over a long time the calls average the
  cycle, as the specification states. The reference implementation instead
  calls the handler once and skips the times it missed.
- A stopped handler, created without `TA_STA` or stopped by `tk_stp_cyc`, is
  not called; its cycle is still counted.
- `tk_sta_cyc` starts a handler. With `TA_PHS` the next call is at the first
  time of the cycle counted since the creation that is after the operating
  time, ticks still pending included, so the times that passed while the
  handler was stopped are not called; a started handler is left as it is.
  Without `TA_PHS` the cycle starts again, started or not: the next call is
  due `cyctim` ms after the next tick edge.
- With `TA_STA` and a `cycphs` of 0, `tk_cre_cyc` calls the handler before it
  returns, and the next call is due `cyctim` ms after the next tick edge.

A handler runs in the task-independent portion with interrupts disabled, both
from the timer trap, after the waits that end at the same tick, and from
`tk_cre_cyc`. A task that a call in the handler makes ready runs after the
handler returns. `TA_ASM` handlers are called the same way as `TA_HLNG` ones,
as a function that takes `exinf`.

Unlike an interrupt handler, a cyclic handler must not turn interrupts on:
the timer trap that calls it is never nested (see
[nested interrupts](interrupts.md#nested-interrupts)), and the call from
`tk_cre_cyc` runs in a task with the ISR state set. The call that
`tk_cre_cyc` makes runs on the stack of the calling task, so that stack must
have room for the handler. The time the handlers take is outside the
instruction budget of the timer handler.

`tk_cre_cyc` checks, in this order, and changes nothing when it refuses:

1. `pk_ccyc` is NULL: `E_PAR`.
2. `cycatr` has a bit other than `TA_HLNG`, `TA_STA` and `TA_PHS`, `TA_DSNAME`
   included: `E_RSATR`.
3. `cychdr` is NULL or `cyctim` is 0: `E_PAR`. A phase above the cycle is
   accepted.
4. The call comes from an ISR: `E_CTX`.
5. All handlers exist: `E_LIMIT`.

`tk_del_cyc` returns `E_ID` for an ID out of range, then `E_CTX` from an ISR,
then `E_NOEXS`. `tk_sta_cyc` and `tk_stp_cyc` return `E_ID`, then `E_NOEXS`;
an ISR, a cyclic handler included, may call them.

`tk_ref_cyc` returns `E_ID`, then `E_PAR` for a NULL `pk_rcyc`, then
`E_NOEXS`, and writes nothing when it refuses; an ISR may call it. Its
`lfttim` is the time from the next tick edge, a pending tick included, to
the next due time, and 0 once that edge is at or after the due time. The
next due time of a stopped handler is after the operating time, because the
times that pending ticks pass are not called for it; a started handler is
called for them. Right after `tk_cre_cyc` it is `cycphs`.
A handler that refers to itself sees its next cycle.

Tests: `test/host/test_cyclic.c` covers the refusals, ID reuse, the call
schedule of several handlers, pending ticks, the order after the waits of the
same tick, starts and stops with and without `TA_PHS`, and the state that
`tk_ref_cyc` reports; the `cyclic` QEMU suite checks calls from the real timer
trap and from `tk_cre_cyc`, the delayed task switch, the refusals in a
handler, a handler that stops itself or starts another, `TA_PHS` on a start,
and `tk_ref_cyc` from a task and from a handler.

## Alarm handlers

`tk_cre_alm` creates one of `CFN_MAX_ALMID` (8) alarm handlers, stopped, and
`tk_del_alm` deletes one. `tk_sta_alm` starts a handler, and the kernel calls it
once from the timer interrupt. As for the cyclic handlers, the kernel counts
the time in microseconds of operating time (see `tk_get_otm_u`), at the 10 ms
tick resolution:

- A start can come at any time before the next tick edge, so the call is due
  `almtim` ms after that edge: at the first tick at least `almtim` + 10 ms
  after the tick count read at the start, ticks still pending included. The
  reference implementation adds the same tick.
- The due time is kept in 64 bits, so any `almtim` up to `UINT_MAX` ms is
  accepted. The reference implementation refuses 2^31 ms or more.
- A start of a handler that is started already replaces its time.
- A handler is called once for a start, also when the timer interrupt comes
  late.
- `tk_stp_alm` cancels the time; for a handler that is stopped already it
  returns `E_OK` and changes nothing. A deleted handler is not called, and a
  handler created in its slot is stopped.
- With an `almtim` of 0, `tk_sta_alm` calls the handler before it returns,
  and the handler is stopped: a time set before is cancelled.

The timer trap calls the due handlers after the waits that end at the same tick
and after the cyclic handlers due at it, the alarm handlers in the order of
their IDs. A handler is stopped when its call begins, so it can start itself
again with `tk_sta_alm`, and `tk_ref_alm` called in the handler for its own
alarm reports `TALM_STP`.

A handler runs in the task-independent portion with interrupts disabled, both
from the timer trap and from `tk_sta_alm` with an `almtim` of 0. A task that a
call in the handler makes ready runs after the handler returns. `TA_ASM`
handlers are called the same way as `TA_HLNG` ones, as a function that takes
`exinf`.

Like a cyclic handler, an alarm handler must not turn interrupts on (see
[nested interrupts](interrupts.md#nested-interrupts)). The call that
`tk_sta_alm` makes runs on the stack of its caller, a task or an ISR, so that
stack must have room for the handler. A handler that starts an alarm with an
`almtim` of 0 runs that alarm's handler nested in itself, on its stack; for its
own alarm it needs a condition that ends the calls, or it calls itself until the
stack is used up. The time the handlers take is outside the instruction budget
of the timer handler.

`tk_cre_alm` checks, in this order, and changes nothing when it refuses:

1. `pk_calm` is NULL: `E_PAR`.
2. `almatr` has a bit other than `TA_HLNG` (`TA_ASM` is 0), `TA_DSNAME`
   included: `E_RSATR`.
3. `almhdr` is NULL: `E_PAR`.
4. The call comes from an ISR: `E_CTX`.
5. All handlers exist: `E_LIMIT`.

`tk_del_alm` returns `E_ID` for an ID out of range, then `E_CTX` from an ISR,
then `E_NOEXS`. `tk_sta_alm` and `tk_stp_alm` return `E_ID`, then `E_NOEXS`;
an ISR, an alarm handler included, may call them. A refusal changes nothing.

`tk_ref_alm` returns `E_ID`, then `E_PAR` for a NULL `pk_ralm`, then
`E_NOEXS`, and writes nothing when it refuses; an ISR may call it. `almstat` is
`TALM_STA` for a started handler and `TALM_STP` for a stopped one. `lfttim` of
a started handler is the time from the next tick edge, a pending tick included,
to its due time, and 0 once that edge is at or after the due time, as the next
timer interrupt calls it. Right after `tk_sta_alm` it is `almtim`. The
specification leaves `lfttim` of a stopped handler undefined; this kernel
reports 0, as the reference implementation does.

Tests: `test/host/test_alarm.c` covers the refusals, slot reuse, the call
schedule of several handlers, a late interrupt, pending ticks, times past 32
bits, the order after the waits and the cyclic handlers of the same tick, starts
and stops from a task, an ISR and a handler, and the state that `tk_ref_alm`
reports; the `alarm` QEMU suite checks calls from the real timer trap and from
`tk_sta_alm` with an `almtim` of 0, the delayed task switch, the refusals in a
handler, a handler that starts itself again or stops another alarm, a start that
replaces the time of a started alarm, a start made while ticks are pending, and
`tk_ref_alm` from a task and from a handler.

## Interrupt-disabled time of mailbox calls

Most mailbox calls keep interrupts disabled for a time that does not depend on
how many messages are queued. The kernel does not limit that number.

- `tk_del_mbx` does not visit the queued messages.
- In a `TA_MPRI` mailbox, which queues messages by their priority `msgpri` (a
  smaller value is a higher priority), a `tk_snd_mbx` whose message has the
  same or a lower priority than the last queued one appends it without a scan.
- A `TA_MPRI` message with a higher priority than every queued message goes to
  the head at the first step of the scan.

The exception is a `TA_MPRI` message that goes between two queued messages. The
kernel finds its place by a scan from the head, so the time grows with the
number of messages ahead of it. A constant time for this send would need one
queue per priority, and so a limit on `msgpri`, which the specification does
not give.

The QEMU `mailbox-cost` suite checks the
[instruction budget](../../test/cost.h) at the queue length `QUEUED` in
[mailbox_cost.c](../../test/suites/mailbox_cost.c).
The [mailbox measurements](../developer/notes/mailbox-di-budget.md) give
the measured counts and conditions. Hardware latency requires measurements
on the target.

After `tk_del_mbx`, the messages that were still queued belong to the
application again. Their links are undefined, and sending a message again
overwrites them.

## Stop records and hooks

When the kernel stops the system, it leaves one of three records in
[`kernel/panic.h`](../../kernel/panic.h) and calls a weak hook that a board can
replace:

| Cause | Record | Hook | Default hook |
| --- | --- | --- | --- |
| Fatal CPU exception (illegal instruction, access fault and others), or an interrupt-stack overflow found at a trap exit (`mcause` `TKMC_TRAP_ISR_STACK_OVERFLOW`, see [Interrupt stack](interrupts.md#interrupt-stack)) | `tkmc_last_trap`: `mcause`, `mepc`, `mtval` | `tkmc_panic(mcause, mepc, mtval)`. A replacement must not fault: a second trap overwrites `tkmc_last_trap`. | `wfi` loop |
| Startup failure | `tkmc_last_startup_failure`: `stage`, `error` | `tkmc_startup_panic(stage, error)` | `wfi` loop |
| `tk_ext_tsk`, `tk_exd_tsk` or `tk_ret_int` from an invalid context | `tkmc_last_context_failure`: `api`, `error` (`E_CTX`) | `tkmc_context_panic(api)` | `wfi` loop |

None of the hooks may return.
