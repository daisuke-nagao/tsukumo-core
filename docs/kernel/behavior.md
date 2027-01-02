# Kernel behavior

These pages are for application and board developers. They describe what each
kernel call does, in which context you may call it, and what the kernel does
when it cannot go on. Where the μT-Kernel 3.0 specification leaves a choice to
the implementation, they state the choice this kernel makes.

This page holds the terms and the rules that all calls share. Each topic below
has a page of its own.

The specification is the official Japanese [μT-Kernel 3.0 specification
Ver.3.00.01](https://tron-forum.github.io/mtk3_spec_jp/index.html). For a
call-by-call review against it, see the
[specification review](spec-conformance-review.md). For interrupt handlers, see
[Interrupts](interrupts.md).

## Topics

### Tasks

[Tasks](behavior/tasks.md) covers stack buffers, deleting and ending a task,
`tk_ref_tsk`, priorities, wake-up requests, suspension and `tk_dis_wai`.

### Task events

[Task events](behavior/task-events.md) covers `tk_sig_tev` and `tk_wai_tev`.

### Task exceptions

[Task exceptions](behavior/task-exceptions.md) covers the handler that a task
runs when one of its exceptions is raised.

### Task registers

[Task registers](behavior/task-registers.md) covers `tk_get_reg()` and
`tk_set_reg()`, and `tk_get_cpr()` and `tk_set_cpr()` for the FPU.

### Floating point

[Floating point](behavior/floating-point.md) covers tasks that use the FPU: how
to build for it, `TA_FPU`, and where the FPU is off.

### Event flags, semaphores and mailboxes

[Event flags, semaphores and mailboxes](behavior/synchronization.md) covers
their delete and reference calls, the clear modes of `tk_wai_flg`, and how long
mailbox calls keep interrupts disabled.

### Message buffers

[Message buffers](behavior/message-buffers.md) covers the ring, the order of
waiting senders and receivers, and what `tk_ref_mbf` reports.

### Mutexes

[Mutexes](behavior/mutexes.md) covers locking, unlocking and the priority of a
task that holds a mutex.

### Memory pools

[Memory pools](behavior/memory-pools.md) covers fixed-size and variable-size
memory pools.

### System memory allocation

[System memory allocation](behavior/system-memory-allocation.md) covers
`Kmalloc()`, `Kcalloc()`, `Krealloc()` and `Kfree()`.

### Fast locks

[Fast locks](behavior/fast-locks.md) covers `Lock()`, `MLock()` and the calls
that go with them.

### Time

[System time, microsecond calls and micro waits](behavior/system-time.md) covers
the clocks, the `_u` calls, `WaitUsec()` and `WaitNsec()`.
[Cyclic and alarm handlers](behavior/timed-handlers.md) covers when the kernel
calls a handler and what the handler may do.
[Physical timers](behavior/physical-timers.md) covers the five calls for the
spare hardware timers of the board.

### System state and dispatch

[System state and dispatch](behavior/system-state.md) covers `tk_ref_sys`,
`tk_ref_ver`, `tk_rot_rdq`, `tk_dis_dsp` and `tk_ena_dsp`.

### Subsystems

[Subsystems](behavior/subsystems.md) covers `tk_def_ssy`, `tk_ref_ssy` and
`tk_evt_ssy`.

### Memory cache and power saving

[Memory cache and power saving](behavior/cache-and-power.md) covers
`ControlCache`, `SetCacheMode`, `tk_set_pow` and the board functions
`low_pow()` and `off_pow()`.

### System configuration information

[System configuration information](behavior/system-configuration.md) lists the
names that `tk_get_cfn()` and `tk_get_cfs()` know.

### Object names

[Object names](behavior/object-names.md) covers the macro `SetOBJNAME`.

### Device management

[Device management](behavior/devices.md) covers device registration, device
information and device I/O.

### Debugger support

[Debugger support](behavior/debugger-support.md) covers the `td_` calls of
μT-Kernel/DS and their hooks.

## Terms used on these pages

| Term                     | Meaning                                                                                                                                                                                                                                                                                                                                                                    |
| ------------------------ | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Current task             | The task that is running. There is none before the first task starts.                                                                                                                                                                                                                                                                                                      |
| Interrupts enabled       | The `MIE` bit of the `mstatus` register is set. `MIE` is the global interrupt-enable bit of RISC-V machine mode. `DI()` clears it, and `EI()` puts back the state that `DI()` saved.                                                                                                                                                                                       |
| `mie`                    | A separate RISC-V register with one enable bit for each interrupt source (timer, software, external). It is not the `MIE` bit.                                                                                                                                                                                                                                             |
| ISR state                | The CPU is inside one of the kernel's trap entries: the timer interrupt, an external interrupt, or the software interrupt that switches tasks. ISR stands for interrupt service routine. The trap entries count themselves in `tkmc_isr_depth`, and `tkmc_in_isr()` is true while that count is not 0. Each entry takes its count off before the interrupted task resumes. |
| Dispatch disabled        | The state between `tk_dis_dsp` and `tk_ena_dsp`. The kernel makes no task switch in it. Interrupts stay enabled, so handlers still run. It does not depend on `MIE`.                                                                                                                                                                                                       |
| Task-independent portion | The specification's name for code that runs outside any task, such as an interrupt handler. In this kernel it is code that runs in the ISR state. See [System Calls](https://tron-forum.github.io/mtk3_spec_jp/system_calls.html#system_call_possible_from_task_independent_portion) in the specification.                                                                 |
| Service profile          | The macros in `include/sys/profile.h` that tell application code which optional features the kernel provides.                                                                                                                                                                                                                                                              |
| ×                        | The specification's mark for a context in which a call is not available.                                                                                                                                                                                                                                                                                                   |
| Weak hook                | A function that the kernel defines with the `weak` attribute. A board replaces it by defining a function of the same name; the linker then uses the board's version.                                                                                                                                                                                                       |
| `wfi`                    | The RISC-V "wait for interrupt" instruction. The default hooks stop the system in a loop of `wfi`.                                                                                                                                                                                                                                                                         |
| `tkmc_` prefix           | Marks a name that belongs to this kernel's own interface and is not part of the μT-Kernel API.                                                                                                                                                                                                                                                                             |
| PLIC                     | The platform-level interrupt controller of the QEMU `virt` machine, which delivers external interrupts. The level of `EnableInt` is a PLIC priority, 1 to 7. The Raspberry Pi Pico 2 W has [Xh3irq](interrupts.md#interrupts-on-xh3irq) instead.                                                                                                                           |
| TCB                      | Task control block, the kernel's record of one task. `tk_exd_tsk` and `tk_del_tsk` return the TCB to a free list, and `tk_cre_tsk` reuses it.                                                                                                                                                                                                                              |

The ISR state does not depend on `MIE`. A handler that turns interrupts on with
`EI()` is still in the ISR state, and a task that calls `DI()` is still a task.
The kernel supports a single hart (RISC-V hardware thread) only.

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
could succeed at once, or a zero delay (`tk_dly_tsk(0)`). It also holds in a
handler that has turned interrupts on, because the ISR state is independent of
`MIE`.

A task that banned the factor of a wait call with `tk_dis_wai` gets `E_DISWAI`
from it, after the checks of the arguments, the context and the object (see
[disabling waits](behavior/tasks.md#disabling-waits-with-tk_dis_wai)).

### Size limits that belong to the object

Three wait calls compare an argument with a limit of the object. The kernel
makes this check after the context check and after `E_NOEXS`, because it needs
the object. A call in a context that cannot wait therefore returns `E_CTX`, and
a deleted object returns `E_NOEXS`, even for a value above the old limit.

| Call         | Returns `E_PAR` at this point when                                                                        | `E_PAR` cases checked before the context   |
| ------------ | --------------------------------------------------------------------------------------------------------- | ------------------------------------------ |
| `tk_wai_sem` | `cnt > maxsem`                                                                                            | `cnt <= 0`, `tmout <= -2`                  |
| `tk_snd_mbf` | `msgsz > maxmsz`                                                                                          | `msgsz <= 0`, a NULL `msg`, `tmout <= -2`  |
| `tk_get_mpl` | `blksz` is above the [largest block](behavior/memory-pools.md#methods-of-finding-free-memory) of the pool | A NULL `p_blk`, `blksz < 1`, `tmout <= -2` |

For `tk_wai_sem`, `maxsem` is the maximum set when the semaphore was created,
not the count available at the moment. A request for `cnt=2` against `maxsem=1`
returns `E_PAR` immediately for `TMO_POL`, finite and `TMO_FEVR` waits, and
changes neither the count nor the wait queue. A request within `maxsem` that
cannot be met yet is a different case: a poll returns `E_TMOUT`, and a finite or
endless wait can block. This is a
[defined choice](spec-conformance-choices.md#tk_wai_sem-with-a-count-above-the-maximum).

### Tests of the context rules

| Test                                                                                                    | What it covers                                                                                                                                                                                                                                                                                    |
| ------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `wait-context` QEMU suite                                                                               | Each wait call with interrupts disabled.                                                                                                                                                                                                                                                          |
| `task-context-*` QEMU suites                                                                            | The wait calls from a real timer interrupt and before the first task starts. In the timer handler they also clear every enable bit in `mie`, turn `MIE` on, and check that each wait call still returns `E_CTX` and changes nothing. They do not call `tk_loc_mtx`, `tk_get_mpf` or `tk_get_mpl`. |
| `test/host/test_mutex.c`, `test/host/test_fixed_memory_pool.c`, `test/host/test_variable_memory_pool.c` | `tk_loc_mtx`, `tk_get_mpf` and `tk_get_mpl` on the PC, in the same contexts as the others and with dispatch disabled.                                                                                                                                                                             |
| `mutex`, `fixed-memory-pool` and `variable-memory-pool` QEMU suites                                     | The waits of those three calls.                                                                                                                                                                                                                                                                   |
| `system-state` QEMU suite                                                                               | `tk_dly_tsk` and `tk_slp_tsk` while dispatch is disabled.                                                                                                                                                                                                                                         |
| `test/host/test_wait_context.c`                                                                         | Every wait call except `tk_loc_mtx`, `tk_get_mpf` and `tk_get_mpl` while dispatch is disabled.                                                                                                                                                                                                    |

## Calls from interrupt handlers

[Calls from a handler](interrupts.md#calls-from-a-handler) lists which calls an
interrupt handler may make, which return `E_CTX` and which stop the system, with
the specification references and the limits of its verification.
[Interrupts](interrupts.md) also covers PLIC handler registration with
`tk_def_int`, source control with `EnableInt` and `DisableInt`, pending queries
with `CheckInt`, pending-request clearing with `ClearInt`, explicit completion
with `EndOfInt`, the interrupt stack, task-stack space for traps and the rules
for nested interrupts.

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

## When the kernel stops the system

In three cases the kernel stops the system. It leaves a record in
[`kernel/panic.h`](../../kernel/panic.h), which you can read with a debugger,
and calls a weak hook that a board can replace:

| Cause                                                                                                                                                                                                                   | Record                                                | Hook                                                                                                        | Default hook |
| ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ----------------------------------------------------- | ----------------------------------------------------------------------------------------------------------- | ------------ |
| Fatal CPU exception (illegal instruction, access fault and others), or an interrupt-stack overflow found at a trap exit (`mcause` `TKMC_TRAP_ISR_STACK_OVERFLOW`, see [Interrupt stack](interrupts.md#interrupt-stack)) | `tkmc_last_trap`: `mcause`, `mepc`, `mtval`           | `tkmc_panic(mcause, mepc, mtval)`. A replacement must not fault: a second trap overwrites `tkmc_last_trap`. | `wfi` loop   |
| [Startup failure](#startup-failure)                                                                                                                                                                                     | `tkmc_last_startup_failure`: `stage`, `error`         | `tkmc_startup_panic(stage, error)`                                                                          | `wfi` loop   |
| `tk_ext_tsk`, `tk_exd_tsk` or `tk_ret_int` [from an invalid context](#ending-a-task-from-an-invalid-context)                                                                                                            | `tkmc_last_context_failure`: `api`, `error` (`E_CTX`) | `tkmc_context_panic(api)`                                                                                   | `wfi` loop   |

None of the hooks may return. The kernel enters a replacement of
`tkmc_startup_panic` or `tkmc_context_panic` with interrupts disabled. The
replacement must keep them disabled and must not call task APIs.

### Startup failure

Startup stops if the kernel cannot create or start the initial task (the task
that calls `usermain()`) or the idle task. It stops with interrupts disabled,
before scheduling starts and before the timer starts. The kernel does not undo
the steps that succeeded and does not retry.

To find out which step failed, read `tkmc_last_startup_failure`. Its `error` is
the error code that the failing call returned, and its `stage` names the step:

| `stage` value                 | Failed step                      |
| ----------------------------- | -------------------------------- |
| `TKMC_STARTUP_NONE`           | No startup failure was recorded. |
| `TKMC_STARTUP_INITIAL_CREATE` | Creating the initial task        |
| `TKMC_STARTUP_INITIAL_START`  | Starting the initial task        |
| `TKMC_STARTUP_IDLE_CREATE`    | Creating the idle task           |
| `TKMC_STARTUP_IDLE_START`     | Starting the idle task           |

Tests: the six `startup-*` QEMU suites. Five of them make one startup call fail
through test-only link wrappers, which redirect a call to a test version in
that test program only (the linker's `--wrap` option). They check the record
and that no later startup step runs. `startup-idle-start-mie` injects the
failure with interrupts enabled, and `startup-success` checks normal startup
through the same wrappers. The [CTest result rules](../developer/testing.md#how-ctest-decides-a-result)
list the required startup markers.

### Ending a task from an invalid context

`tk_ext_tsk` and `tk_exd_tsk` need the same context as the
[wait calls](#context-rules-for-wait-calls). They have no error return, so a
call from any other context stops the whole system. It stops before it changes
the task's state. `tk_exd_tsk` also stops before it returns the task's control
block to the free list.

The kernel records the API that was called and `E_CTX` in
`tkmc_last_context_failure`. A value of zero means no failure.

`tk_ret_int` stops the system through the same record and hook when it is not
called from the active `TA_ASM` external-interrupt entry.
[Assembly entries](assembly-entry.md#returning-with-delayed-dispatch) gives
the conditions.

Tests: the `task-context-*` QEMU suites, one program per case:

| Suite                                                                          | What it checks                                                                                                                |
| ------------------------------------------------------------------------------ | ----------------------------------------------------------------------------------------------------------------------------- |
| `task-context-isr`                                                             | Wait calls and other calls from a real timer interrupt, and that a task the handler wakes runs only after the handler returns |
| `task-context-no-current-wait`                                                 | Wait calls before the first task starts                                                                                       |
| `task-context-di-ext`, `task-context-di-exd`                                   | `tk_ext_tsk` and `tk_exd_tsk` with interrupts disabled                                                                        |
| `task-context-isr-ext`, `task-context-isr-exd`                                 | `tk_ext_tsk` and `tk_exd_tsk` from a timer interrupt                                                                          |
| `task-context-no-current-ext`, `task-context-no-current-exd`                   | `tk_ext_tsk` and `tk_exd_tsk` before the first task starts                                                                    |
| `task-context-ret-task`, `task-context-ret-task-di`                            | `tk_ret_int` from a task, with interrupts enabled and disabled                                                                |
| `task-context-ret-hlng`, `task-context-ret-timer`, `task-context-ret-software` | `tk_ret_int` from a `TA_HLNG` handler, the timer interrupt and the dispatch trap                                              |
| `task-context-ret-no-current`                                                  | `tk_ret_int` before the first task starts                                                                                     |
| `task-context-ret-asm-task-di`                                                 | A `TA_ASM` task that returns from its entry with interrupts disabled, which ends in `tk_ext_tsk`                              |

Nested external interrupts are tested in the `interrupt` suite. The PC unit
tests in `test/host/test_task.c` also call `tk_ext_tsk` and `tk_exd_tsk` with
dispatch disabled.
