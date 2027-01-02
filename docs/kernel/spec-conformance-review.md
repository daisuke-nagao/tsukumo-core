# Specification conformance review of the implemented API

This review compares the 227 APIs that tsukumo-core implements with the official
Japanese
[μT-Kernel 3.0 specification Ver.3.00.01](https://tron-forum.github.io/mtk3_spec_jp/index.html).
It says what the kernel conforms to today, where it still differs and how to
repeat the checks.

Related pages:

- [API support status](api-support-status.md) lists which APIs exist at all.
- [Implementation choices](spec-conformance-choices.md) gives the kernel's
  choices where the specification allows one.

## Scope

The review covers this configuration:

- RV32 `rv32imac`/`ilp32` on a single hart (one RISC-V hardware thread).
- A board with a PLIC. For the others, see [the difference
  below](#tk_def_int-and-tk_ret_int-on-a-board-without-an-interrupt-controller)
  and the [interrupt controller profile](#interrupt-controller-profile).
- The service profile in `include/sys/profile.h`.
- The 227 entries checked in [API support status](api-support-status.md) (all
  provided APIs), cross-checked against their public declarations and their
  definitions. Findings about the shared declarations and the service profile
  apply to all of them.

The specification also defines APIs that the kernel does not implement, among
them calls that are available in every profile
([API and profile availability](https://tron-forum.github.io/mtk3_spec_jp/list_of_api_and_service_profiles.html)).
[API support status](api-support-status.md) shows them as missing. This review
covers only the implemented subset and the contracts it shares.

The findings rest on source inspection, compile probes and target observations
recorded here. The [evidence gaps](#evidence-gaps) list what still needs
evidence.

## Assessment labels

Each entry in the [API inventory](#api-inventory) carries one or more of these
labels:

| Label          | Meaning                                                                                                   |
| -------------- | --------------------------------------------------------------------------------------------------------- |
| Checked        | The listed contracts agree with the inspected source and with the checks available in this configuration. |
| Difference     | A specific discrepancy with the specification was reproduced.                                             |
| Defined choice | The specification permits the choice the implementation makes.                                            |
| Evidence gap   | The listed requirement needs further verification.                                                        |

## Current state

All 227 entries in scope were reviewed. For ISR, PLIC and other terms, see
[Terms used in this review](#terms-used-in-this-review).

### Remaining differences

| Calls                      | What differs                                                                                                                |
| -------------------------- | --------------------------------------------------------------------------------------------------------------------------- |
| `tk_ref_mbf`               | [An empty ring with a waiting sender](#tk_ref_mbf-with-an-empty-ring-and-a-waiting-sender)                                  |
| Task exception calls       | [Where a handler starts](#start-of-a-task-exception-handler)                                                                |
| Subsystem calls            | [The functions that the kernel never calls](#subsystem-functions-that-the-kernel-never-calls)                               |
| `tk_def_int`, `tk_ret_int` | [Missing on a board without an interrupt controller](#tk_def_int-and-tk_ret_int-on-a-board-without-an-interrupt-controller) |
| `ClearInt`, `EndOfInt`     | [Limited on the Pico 2 W by its interrupt controller](#interrupt-controller-profile)                                        |

### Interrupt support

The [interrupt profile](#interrupt-controller-profile) provides all five calls
associated with `TK_SUPPORT_INTCTRL`. Besides `EnableInt` and `DisableInt`,
these are:

- `CheckInt` for snapshots of the pending requests.
- `EndOfInt` for explicit completion coordinated with automatic exits.
- `ClearInt` to discard one selected pending request.

Assembly task and external-interrupt entries use the documented
[assembly contract](assembly-entry.md). The
[assembly-entry validation record](../developer/notes/assembly-entry-validation.md)
gives the isolated fault experiments.

## Terms used in this review

| Term                                          | Meaning                                                                                                                                                                                                                                                                                                             |
| --------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Specification                                 | The official μT-Kernel 3.0 specification Ver.3.00.01, in Japanese. The section links in this review point into it.                                                                                                                                                                                                  |
| Reference implementation                      | The TRON Forum's reference implementation of μT-Kernel 3.0: the [`mtkernel_3`](https://github.com/tron-forum/mtkernel_3) source released with the specification. The specification delegates detailed behavior to it ([reference-code role](https://tron-forum.github.io/mtk3_spec_jp/reference_code_of_utk.html)). |
| Task-independent portion, ISR, MIE, PLIC, TCB | As defined in [Kernel behavior](behavior.md#terms-used-on-these-pages). This review calls the task-independent portion an ISR.                                                                                                                                                                                      |
| `DI`, `EI`, `isDI`                            | Macros in `include/sys/interrupt.h`. `DI(intsts)` clears MIE and saves its previous state in the caller's variable `intsts`. `EI(intsts)` restores that state, and `EI(0)` sets MIE. `isDI(intsts)` tells whether the saved state was disabled.                                                                     |
| Service profile                               | The macros in `include/sys/profile.h` that tell application code which optional features the kernel provides.                                                                                                                                                                                                       |
| `TK_SUPPORT_*`                                | Service profile flags that announce a feature, for example `TK_SUPPORT_INTCTRL`, interrupt-controller management.                                                                                                                                                                                                   |
| `TK_HAS_*`                                    | Service profile flags that announce a variant, for example `TK_HAS_ENAINTLEVEL`, an `EnableInt` that takes a level.                                                                                                                                                                                                 |
| DORMANT                                       | The specification's task state between creation (or `tk_ext_tsk`) and `tk_sta_tsk` (`TTS_DMT` in the source).                                                                                                                                                                                                       |
| PC unit test                                  | A test case in `test/host/` that runs on the PC. See [How the tests run](#how-the-tests-run).                                                                                                                                                                                                                       |
| QEMU suite                                    | A test program from `test/suites/` that runs the kernel on QEMU's `virt` machine. See [How the tests run](#how-the-tests-run).                                                                                                                                                                                      |
| Instruction-count clock, host clock           | The two clocks QEMU runs the suites on, explained in [Guest clock and host-clock runs](../developer/testing.md#guest-clock-and-host-clock-runs). "Both clocks" means both runs.                                                                                                                                     |
| Preset                                        | A configuration in `CMakePresets.json`. Preset `<p>` builds in `build/<p>`. See [How the tests run](#how-the-tests-run).                                                                                                                                                                                            |
| Probe                                         | A short program written for the review, in addition to the committed tests, to observe one behavior.                                                                                                                                                                                                                |

### How the tests run

PC unit tests are written with the Unity C test framework. The `host` preset
builds them for the PC with AddressSanitizer and UBSan. They run the kernel
sources on a fake machine (`test/host/fakes.h`) that cannot switch stacks. So
they check kernel state and queues but not the values a woken task returns. The
[testing guide](../developer/testing.md) explains how to run them.

QEMU suite `task-create` comes from `test/suites/task_create.c` and runs as the
CTest `qemu-task-create`. The other names follow the same pattern.
`task-context` stands for the fifteen `task-context-<case>` suites built from
`test/suites/task_context.c`.

The presets `debug` (`-O0`), `relwithdebinfo` (`-O2`) and `minsizerel` (`-Os`)
build for RV32, and each has an `-lto` twin with link-time optimization. `host`
builds the PC unit tests.

## API inventory

Each row names the implementation file, the PC unit test files and the QEMU
suites that provide the evidence, and the requirements checked for the entry.
Where the list of requirements is long, it follows the table under the name of
the entry.

The PC unit tests show state and queues. The QEMU suites supply the rest: the
values a blocked call returns, register restoration, trap entry, and dispatch
that waits for the trap exit.

### Tasks and task synchronization

The requirements come from the
[task-management chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_os_functions.html),
the [task-synchronization
chapter](https://tron-forum.github.io/mtk3_spec_jp/task_dependent_synchronization_functions.html)
and the
[scheduling rules](https://tron-forum.github.io/mtk3_spec_jp/task_states_and_scheduling_rules.html).

| Entry         | Assessment                            | Source and tests                                                                                                                                                                                                                                                                                    | Checked evidence                                                                                                                                                                                                                                                                                                                    |
| ------------- | ------------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `tk_cre_tsk`  | Checked / Defined choice              | `kernel/task.c`, `test/host/test_task.c`, `task-create`                                                                                                                                                                                                                                             | Allocation, ID and priority ranges, stack bounds and alignment, attributes, exhaustion, and that a refused call leaves the kernel unchanged. See the protection-level [defined choice](spec-conformance-choices.md#protection-levels-in-tk_cre_tsk) and [assembly entry contract](assembly-entry.md).                               |
| `tk_sta_tsk`  | Checked                               | `kernel/task.c`, `task-restart`                                                                                                                                                                                                                                                                     | Starts only a DORMANT task, rebuilds the argument and the initial frame, clears queued wakeup requests, inserts at the tail of the ready queue, and refuses an active task.                                                                                                                                                         |
| `tk_ext_tsk`  | Checked / Defined choice              | `kernel/task.c`, `task-restart`, `task-context`, `interrupt`                                                                                                                                                                                                                                        | See [`tk_ext_tsk` and `tk_exd_tsk` checks](#tk_ext_tsk-and-tk_exd_tsk-checks).                                                                                                                                                                                                                                                      |
| `tk_exd_tsk`  | Checked / Defined choice              | `kernel/task.c`, `task-restart`, `task-context`, `interrupt`                                                                                                                                                                                                                                        | See [`tk_ext_tsk` and `tk_exd_tsk` checks](#tk_ext_tsk-and-tk_exd_tsk-checks).                                                                                                                                                                                                                                                      |
| `tk_del_tsk`  | Checked / Defined choice              | `kernel/task.c`, `test/host/test_task_terminate.c`, `task-terminate`                                                                                                                                                                                                                                | See [`tk_del_tsk` checks](#tk_del_tsk-checks).                                                                                                                                                                                                                                                                                      |
| `tk_ter_tsk`  | Checked / Defined choice              | `kernel/task.c`, `test/host/test_task_terminate.c`, `task-terminate`                                                                                                                                                                                                                                | See [`tk_ter_tsk` checks](#tk_ter_tsk-checks).                                                                                                                                                                                                                                                                                      |
| `tk_dly_tsk`  | Checked                               | `kernel/timer.c`, `test/host/test_timeout_ticks.c`, `test/host/test_wait_context.c`, `test/host/test_wait_disable.c`, `task-timer`, `wait-context`, `wait-disable`                                                                                                                                  | See [`tk_dly_tsk` checks](#tk_dly_tsk-checks).                                                                                                                                                                                                                                                                                      |
| `tk_slp_tsk`  | Checked                               | `kernel/timer.c`, `test/host/test_wait.c`, `test/host/test_wait_disable.c`, `task-timer`, `wait-context`, `wait-disable`                                                                                                                                                                            | See [`tk_slp_tsk` checks](#tk_slp_tsk-checks).                                                                                                                                                                                                                                                                                      |
| `tk_rel_wai`  | Checked                               | `kernel/task.c`, `test/host/test_wait.c`, `semaphore-wait-release`                                                                                                                                                                                                                                  | State errors, unlinking from the timer and the object queue, `E_RLWAI`, queued wakeup requests kept, and ready-queue scheduling. An ISR can release the task it interrupted once that task is waiting.                                                                                                                              |
| `tk_wup_tsk`  | Checked                               | `kernel/task.c`, `test/host/test_task.c`, `task-timer`, `wakeup-context`                                                                                                                                                                                                                            | Refuses the calling task itself, accepts a request from an ISR for the task it interrupted, releases only a `tk_slp_tsk` wait, and checks the queued-request limit (`TK_WAKEUP_MAXCNT`), overflow and scheduling.                                                                                                                   |
| `tk_can_wup`  | Checked / Defined choice              | `kernel/task.c`, `test/host/test_task.c`, `test/host/test_object_id.c`, `task-timer`                                                                                                                                                                                                                | See [`tk_can_wup` checks](#tk_can_wup-checks).                                                                                                                                                                                                                                                                                      |
| `tk_sus_tsk`  | Checked / Defined choice              | `kernel/task.c`, `test/host/test_task_suspend.c`, `test/host/test_object_id.c`, `test/host/test_task_terminate.c`, `test/host/test_task_priority.c`, `test/host/test_mutex.c`, `task-suspend`, `system-state`                                                                                       | See [`tk_sus_tsk` checks](#tk_sus_tsk-checks).                                                                                                                                                                                                                                                                                      |
| `tk_rsm_tsk`  | Checked / Defined choice              | `kernel/task.c`, `test/host/test_task_suspend.c`, `test/host/test_object_id.c`, `task-suspend`                                                                                                                                                                                                      | See [`tk_rsm_tsk` checks](#tk_rsm_tsk-checks).                                                                                                                                                                                                                                                                                      |
| `tk_frsm_tsk` | Checked / Defined choice              | As `tk_rsm_tsk`                                                                                                                                                                                                                                                                                     | As `tk_rsm_tsk`, with every request undone at once.                                                                                                                                                                                                                                                                                 |
| `tk_dis_wai`  | Checked / Defined choice              | `kernel/task.c`, `test/host/test_wait_disable.c`, `wait-disable`                                                                                                                                                                                                                                    | See [`tk_dis_wai` checks](#tk_dis_wai-checks).                                                                                                                                                                                                                                                                                      |
| `tk_ena_wai`  | Checked / Defined choice              | `kernel/task.c`, `test/host/test_wait_disable.c`                                                                                                                                                                                                                                                    | Order of checks: `E_ID`, `E_CTX`, `E_NOEXS`, in the contexts of `tk_dis_wai`, with nothing changed by a refusal. Every factor is lifted at once, and `tk_ref_tsk` then reports 0 in `waitmask`. A call from an ISR is a [defined choice](spec-conformance-choices.md#tk_dis_wai-and-tk_ena_wai).                                    |
| `tk_sig_tev`  | Checked / Defined choice              | `kernel/task_event.c`, `test/host/test_task_event.c`, `task-event`                                                                                                                                                                                                                                  | See [`tk_sig_tev` checks](#tk_sig_tev-checks).                                                                                                                                                                                                                                                                                      |
| `tk_wai_tev`  | Checked / Defined choice              | `kernel/task_event.c`, `test/host/test_task_event.c`, `test/host/test_wait_context.c`, `test/host/test_wait_disable.c`, `task-event`, `wait-context`, `wait-disable`                                                                                                                                | See [`tk_wai_tev` checks](#tk_wai_tev-checks).                                                                                                                                                                                                                                                                                      |
| `tk_def_tex`  | Checked / Defined choice              | `kernel/task_exception.c`, `test/host/test_task_exception.c`, `task-exception`                                                                                                                                                                                                                      | See [`tk_def_tex` checks](#tk_def_tex-checks).                                                                                                                                                                                                                                                                                      |
| `tk_ena_tex`  | Checked / Defined choice              | `kernel/task_exception.c`, `test/host/test_task_exception.c`, `task-exception`                                                                                                                                                                                                                      | See [`tk_ena_tex` and `tk_dis_tex` checks](#tk_ena_tex-and-tk_dis_tex-checks).                                                                                                                                                                                                                                                      |
| `tk_dis_tex`  | Checked / Defined choice              | As `tk_ena_tex`                                                                                                                                                                                                                                                                                     | See [`tk_ena_tex` and `tk_dis_tex` checks](#tk_ena_tex-and-tk_dis_tex-checks).                                                                                                                                                                                                                                                      |
| `tk_ras_tex`  | Checked / Difference / Defined choice | `kernel/task_exception.c`, `test/host/test_task_exception.c`, `task-exception`                                                                                                                                                                                                                      | See [`tk_ras_tex` checks](#tk_ras_tex-checks).                                                                                                                                                                                                                                                                                      |
| `tk_end_tex`  | Checked / Difference / Defined choice | `kernel/task_exception.c`, `test/host/test_task_exception.c`, `task-exception`                                                                                                                                                                                                                      | See [`tk_end_tex` checks](#tk_end_tex-checks).                                                                                                                                                                                                                                                                                      |
| `tk_ref_tex`  | Checked / Defined choice              | `kernel/task_exception.c`, `test/host/test_task_exception.c`, `task-exception`                                                                                                                                                                                                                      | Order of checks: `E_ID`, `E_PAR`, `E_CTX`, `E_NOEXS`, with nothing written into the packet by a refusal. `TSK_SELF` in each context; `pendtex` and `texmask` after each of the other calls; and 0 in both for a task without a handler. A call from an ISR is a [defined choice](spec-conformance-choices.md#task-exception-calls). |
| `tk_ref_tsk`  | Checked / Defined choice              | `kernel/task.c`, `test/host/test_task_ref.c`, `test/host/test_task_priority.c`, `test/host/test_task_event.c`, `test/host/test_task_exception.c`, `test/host/test_fixed_memory_pool.c`, `test/host/test_variable_memory_pool.c`, `test/host/test_wait_disable.c`, `task-priority`, `task-exception` | See [`tk_ref_tsk` checks](#tk_ref_tsk-checks).                                                                                                                                                                                                                                                                                      |
| `tk_chg_pri`  | Checked                               | `kernel/task.c`, `test/host/test_task_priority.c`, `test/host/test_mutex.c`, `test/host/test_variable_memory_pool.c`, `task-priority`                                                                                                                                                               | See [`tk_chg_pri` checks](#tk_chg_pri-checks).                                                                                                                                                                                                                                                                                      |

An additional PC queue check confirmed the order of equal-priority tasks after a
start or a wakeup. The QEMU suites cover the restart frames and the values a
task returns from a wait. Combinations with the SUSPENDED state are checked with
the suspension calls, `tk_sus_tsk`, `tk_rsm_tsk` and `tk_frsm_tsk`.

#### `tk_ext_tsk` and `tk_exd_tsk` checks

- `tk_ext_tsk` moves the task to DORMANT and removes it from its queue.
- `tk_exd_tsk` deletes the task and returns its TCB to the free list for reuse.
- Both unlock every mutex the task holds, switch away and discard the ending
  context.
- Neither returns from an invalid context.
- An interrupt handler that runs right after the end of the task may start the
  task again, or create a task in the TCB that `tk_exd_tsk` freed. The new run
  starts at its entry, and the ended run does not resume.

#### `tk_del_tsk` checks

- Order of checks: `E_ID`, `E_CTX`, `E_NOEXS`, `E_OBJ`. A refusal changes
  nothing.
- `TSK_SELF` in each context.
- Only a dormant task is deleted, also one that ended by `tk_ext_tsk` or
  `tk_ter_tsk`.
- `tk_cre_tsk` can use the table entry and stack of the deleted task again.

A call from an ISR is a
[defined choice](spec-conformance-choices.md#tk_del_tsk-and-tk_ter_tsk-from-an-isr).

#### `tk_ter_tsk` checks

- Order of checks: as `tk_del_tsk`. The calling task, the idle task and a
  dormant task are refused.
- A ready, preempted or waiting task becomes dormant at the priority of
  `tk_cre_tsk`, leaves every queue and the timer, and starts again at its entry.
  This is checked in each of the ten kinds of wait, with and without a time
  limit.
- The semaphore waiters, the message buffer senders and the waiters of a
  variable-size memory pool that the ended task held back go on.
- The mutexes that the ended task holds go to their waiters, which can run
  before the call returns.
- An ended task that was chosen for a switch still pending does not run.
- The semaphore units that the ended task took stay taken.

A call from an ISR is a
[defined choice](spec-conformance-choices.md#tk_del_tsk-and-tk_ter_tsk-from-an-isr),
and so is the refusal of the
[idle task](spec-conformance-choices.md#tk_ter_tsk-and-tk_sus_tsk-on-the-idle-task).

#### `tk_dly_tsk` checks

- The full unsigned `RELTIM` range, release causes and elapsed ticks.
- `E_CTX` where the call cannot wait.
- A zero delay returns `E_OK` and changes nothing. Its basis has an
  [evidence gap](#a-zero-delay-in-the-reference-implementation).
- `E_DISWAI` for a banned `TTW_DLY`, also for a zero delay, and for a delay that
  `tk_dis_wai` ends.

#### `tk_slp_tsk` checks

- A queued wakeup request is used up instead of sleeping.
- Polling, finite and endless waits, and timeout and release causes.
- Refusal where the call cannot wait.
- `E_DISWAI` for a banned `TTW_SLP`, also when a wakeup request is queued (the
  request stays queued), and for a sleep that `tk_dis_wai` ends.

#### `tk_can_wup` checks

- Order of checks: `E_ID`, `E_CTX`, `E_NOEXS`, `E_OBJ`. A refusal changes
  nothing.
- `TSK_SELF` in each context.
- The count that it returns and clears for a ready, running, waiting and
  suspended task.
- After the call, `tk_wup_tsk` can queue requests up to the limit again, and the
  next `tk_slp_tsk` waits.

A call from an ISR is a
[defined choice](spec-conformance-choices.md#tk_can_wup-tk_rsm_tsk-and-tk_frsm_tsk-from-an-isr).

#### `tk_sus_tsk` checks

- Order of checks: `E_ID`, `E_NOEXS`, `E_OBJ`, `E_CTX`, `E_QOVR`. A refusal
  changes nothing.
- `TSK_SELF` in each context.
- The calling task, the idle task and a dormant task are refused. The idle task
  is a
  [defined choice](spec-conformance-choices.md#tk_ter_tsk-and-tk_sus_tsk-on-the-idle-task).
- The limit of 4095 requests.
- A ready task, and the running task that an ISR interrupted, stop and leave
  their ready queue.
- A task that waits keeps its wait, its queues and its time limit
  (WAITING-SUSPENDED). When the wait ends, for any cause, it is suspended and
  not ready.
- A handler that names the running task while dispatch is disabled gets the
  `E_CTX` that the specification gives for it, because the switch away from that
  task could not be made.

#### `tk_rsm_tsk` checks

- Order of checks: `E_ID`, `E_CTX`, `E_NOEXS`, `E_OBJ`. A refusal changes
  nothing.
- `TSK_SELF` in each context.
- One request is undone at a time.
- The task goes to the end of the ready queue of its priority, and runs before
  the call returns when it outranks the caller.
- A task that waits and is suspended waits again.
- A task that is not suspended is refused. So is the calling task, also when an
  alarm handler has suspended it while its interrupts are off.

A call from an ISR is a
[defined choice](spec-conformance-choices.md#tk_can_wup-tk_rsm_tsk-and-tk_frsm_tsk-from-an-isr).

#### `tk_dis_wai` checks

The arguments and the result:

- Order of checks: `E_ID`, `E_PAR`, `E_CTX`, `E_NOEXS`. A refusal changes
  nothing.
- Each wait factor and `TTX_SVC` is accepted alone and together, and every other
  bit is refused.
- `TSK_SELF` in each context.
- The factors add up until `tk_ena_wai`.
- The value returned for a task that does not wait, that waits for a banned
  factor and that waits for another one, and 0 for a task that the call
  released.

The end of the wait, with `E_DISWAI`, of a task that waits in each of the eleven
wait calls:

- On QEMU, the value that each call returns, and that the call does not write
  the flag pattern or the message pointer.
- The call switches to a released task that outranks the caller.
- The semaphore waiters, the message buffer senders and the waiters of a
  variable-size memory pool that the released task held back are served. The
  holder of a `TA_INHERIT` mutex loses the priority that the task lent.
- A task that is also suspended becomes `TTS_SUS`.
- A wait for another factor or for an object made with `TA_NODISWAI` goes on.

The life of the factors:

- `tk_ext_tsk` and `tk_ter_tsk` take the factors away, and `tk_cre_tsk` gives
  none.
- The factors set for a dormant task are there when `tk_sta_tsk` starts it.

A call from an ISR, the accepted bits and the use of `TTX_SVC` are
[defined choices](spec-conformance-choices.md#tk_dis_wai-and-tk_ena_wai).

#### `tk_sig_tev` checks

- Order of checks: `E_ID`, `E_PAR`, `E_NOEXS`, `E_OBJ`. A refusal changes
  nothing. The order is a
  [defined choice](spec-conformance-choices.md#tk_sig_tev-and-tk_wai_tev).
- `TSK_SELF` in each context.
- The call from a task, with interrupts disabled and from an ISR (on QEMU, from
  an alarm handler).
- Each event is its own bit and stays set however often it is sent.
- A task that waits for the event ends its wait. A task that waits for other
  events or for another factor does not.
- The switch goes only to a task that outranks the running one. It is made after
  the handler when an ISR sends the event.
- A released task that was suspended stays suspended.
- `tk_sta_tsk` clears the events.

#### `tk_wai_tev` checks

Errors:

- `E_PAR` for a `waiptn` of 0, for a bit above bit 7 and for a `tmout` below
  `TMO_FEVR`.
- `E_CTX` for a call that cannot wait, also when an event has occurred. A
  refusal with `E_PAR` or `E_CTX` changes nothing.
- `E_TMOUT` for `TMO_POL`, and not before the time limit.
- `E_DISWAI` for a ban of any awaited event, also with `TMO_POL` and when an
  event has occurred.

Results:

- When an awaited event has occurred, the call returns without a wait. It gives
  the events as they were before the clear, those that are not awaited included,
  and clears the awaited ones.
- `tk_ref_tsk` shows the factors `TTW_EV1` to `TTW_EV8` of the awaited events
  and a `wid` of 0.
- What a task that `tk_sig_tev` releases gets back (on QEMU).
- `E_RLWAI` after `tk_rel_wai` and `E_DISWAI` after `tk_dis_wai`, each leaving
  the events as they were.

The `E_PAR` rules and the order of the checks are
[defined choices](spec-conformance-choices.md#tk_sig_tev-and-tk_wai_tev), and so
is the
[ban of any awaited event](spec-conformance-choices.md#wait-calls-with-a-banned-factor).

#### `tk_def_tex` checks

- Order of checks in each context: `E_ID`, `E_RSATR`, `E_PAR`, `E_CTX`,
  `E_NOEXS`, `E_OBJ`. A refusal changes nothing.
- `TSK_SELF` in each context.
- A new handler, a replacement and a removal each disable every code and drop
  the raised ones.
- A task made with `TA_RNG0` is refused, also for a removal. One made with
  `TA_RNG1` to `TA_RNG3` is accepted.
- A dormant task may be given a handler, and `tk_sta_tsk` keeps the handler.
- `tk_ext_tsk` and `tk_ter_tsk` take the handler and the enabled codes away, and
  a task created in the entry of a deleted one has none.

The accepted `texatr`, the call from an ISR and the entry routine of the handler
are [defined choices](spec-conformance-choices.md#task-exception-calls).

#### `tk_ena_tex` and `tk_dis_tex` checks

- Order of checks: `E_ID`, `E_CTX`, `E_NOEXS`. A refusal changes nothing.
- `E_NOEXS` for a task without a handler.
- `TSK_SELF` in each context.
- `tk_ena_tex` adds the codes to those that are enabled, and `tk_dis_tex` takes
  the codes away. A pattern of 0 changes nothing.
- The result shows in `tk_ref_tex` and in `texmask` of `tk_ref_tsk`.
- Both calls work on a dormant task.
- The raised codes that `tk_dis_tex` disables are dropped for good: enabling
  them again does not bring them back.

A call from an ISR and the patterns that are accepted are
[defined choices](spec-conformance-choices.md#task-exception-calls).

#### `tk_ras_tex` checks

Errors:

- Order of checks in each context: `E_ID`, `E_PAR`, `E_CTX`, `E_NOEXS` (no such
  task), `E_OBJ` (dormant task), `E_NOEXS` (no handler). A refusal changes
  nothing.
- `E_CTX` for an ISR, for interrupts or dispatch disabled and for a call before
  the first task.
- `TSK_SELF` in each context.

The raised code:

- An enabled code becomes pending.
- A code that is not enabled is ignored with `E_OK`.
- A second raise of a pending code changes nothing.
- A code outside 0 to 31 is refused.
- No raise ends the sleep of a task (on QEMU).
- Code 0 is ignored while the handler of code 0 has not ended.

The start of the handler:

- A raise on the calling task asks for the start of the handler, and the handler
  runs before the call returns (on QEMU).
- A raise on a task that waits runs the handler after the wait has ended and
  before its call returns (on QEMU).

That the handler starts before the call returns is a
[difference](#start-of-a-task-exception-handler). The `E_CTX` cases that the
specification does not list and the order of the checks are
[defined choices](spec-conformance-choices.md#task-exception-calls).

#### `tk_end_tex` checks

- `E_CTX`, in each context, for an ISR, for a call before the first task, for a
  task where no handler has started or the last one has ended, and for the
  handler of code 0. A refusal changes nothing.
- The value is the pending code of the highest priority or 0.
- `tk_end_tex(FALSE)` takes the code in and keeps the handler, and ends the
  handler when none is pending.
- `tk_end_tex(TRUE)` ends the handler and starts the next one, also with
  dispatch disabled (on QEMU).
- A handler that returns without the call has not ended and holds the other
  codes back (on QEMU).
- The loop that the specification shows (on QEMU).

That the next handler starts before the call returns is a
[difference](#start-of-a-task-exception-handler). The detection of `E_CTX` is a
[defined choice](spec-conformance-choices.md#task-exception-calls).

#### `tk_ref_tsk` checks

- Order of checks: `E_ID`, `E_PAR`, `E_NOEXS`. A refusal writes nothing.
- The state, and the wait factor and the object of every kind of wait.
- The current and the base priority.
- The queued wakeup requests, the requests of `tk_sus_tsk` in `suscnt` and the
  factors of `tk_dis_wai` in `waitmask`.
- `TTS_NODISWAI` for a task that waits for an object made with `TA_NODISWAI`.
- `texmask` holds the task exceptions that are enabled, with 0 for a task
  without a handler.
- `tskevent` holds the events that have occurred, with 0 for a dormant task.
- `TSK_SELF` in each context, and a call from a handler.

#### `tk_chg_pri` checks

- Order of checks: `E_ID`, `E_PAR`, `E_CTX`, `E_NOEXS`, `E_ILUSE`.
- `TSK_SELF` and `TPRI_INI`.
- A change of a dormant task that the next start uses and that the end of the
  task undoes.
- The move to the end of the ready queue (with a peer, without one, and for the
  calling task).
- The order in the wait queues of the priority-ordered semaphores, event flags,
  mailboxes, message buffer sends and variable-size memory pools, with the sends
  and the blocks that this lets through.
- The effect on a task that a mutex lifts.

### Task registers

The reference is the
[task-management chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_os_functions.html).
The service profile item is `TK_SUPPORT_REGOPS`.

| Entry                      | Assessment               | Source and tests                                                                    |
| -------------------------- | ------------------------ | ----------------------------------------------------------------------------------- |
| `tk_get_reg`, `tk_set_reg` | Checked / Defined choice | `kernel/regops.c`, `include/tk/tkernel.h`, `test/host/test_regops.c`, `regops`      |
| `tk_get_cpr`, `tk_set_cpr` | Checked / Defined choice | `kernel/fpu_regops.c`, `include/tk/tkernel.h`, `test/host/test_fpu.c`, `fpu-switch` |

Checked evidence for `tk_get_reg` and `tk_set_reg`:

- The registers of a ready, a waiting and a suspended task, and those of the
  start of a task that has not run.
- The packets that are NULL.
- Order of checks: `E_CTX`, `E_ID`, `E_OBJ`, `E_NOEXS`, `E_OBJ` for a dormant
  task, `E_PAR`. A refusal changes nothing.
- On the target, a task that starts at another pc with other arguments and one
  that wakes with the s2 it was given.

The contents of the packets and the refusals of `tk_set_reg` are
[defined choices](spec-conformance-choices.md#tk_get_reg-and-tk_set_reg).

The specification offers `tk_get_cpr` and `tk_set_cpr` only where a coprocessor
exists. The default targets (`rv32imac` and `rv64imac`) have none: `TK_SUPPORT_FPU` and
`TK_SUPPORT_COP0` to `TK_SUPPORT_COP3` are FALSE and the calls are not declared.
In a build with `TKERNEL_SUPPORT_FPU` the FPU is the coprocessor 0,
`TK_SUPPORT_FPU` and `TK_SUPPORT_COP0` are TRUE, and both calls are there.

Checked evidence for `tk_get_cpr` and `tk_set_cpr`:

- The 33 registers of a task that is not running, read and written, with the rest
  of its stack unchanged.
- Order of checks: `E_CTX`, `E_OBJ` for `TSK_SELF`, `E_ID`, `E_PAR` for the
  coprocessor and the packet, `E_NOEXS`, `E_OBJ`, `E_PAR` for a task without
  `TA_FPU`, `E_PAR` for `fcsr`. A refusal changes nothing.
- On the target, a task that wakes with the register and the rounding mode it was
  given.

The refusals are
[defined choices](spec-conformance-choices.md#tk_get_cpr-and-tk_set_cpr).

### Synchronization and communication

The normative contracts are in the [synchronization and communication
chapter](https://tron-forum.github.io/mtk3_spec_jp/synchronzation_and_communication_functions.html)
and the [extended synchronization and communication
chapter](https://tron-forum.github.io/mtk3_spec_jp/extended_synchronization_and_communication_functions.html).

| Entry        | Assessment               | Source and tests                                                                                                                                                                                                                                                          | Checked evidence                                                                                                                                                                                                                                                                                                                        |
| ------------ | ------------------------ | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `tk_cre_sem` | Checked                  | `kernel/semaphore.c`, `test/host/test_semaphore.c`, `test/host/test_wait_disable.c`, `semaphore`                                                                                                                                                                          | Attribute and count boundaries, `TA_NODISWAI` accepted, the profile maximum (`TK_SEMAPHORE_MAXCNT`), initialization and exhaustion.                                                                                                                                                                                                     |
| `tk_wai_sem` | Checked / Defined choice | `kernel/semaphore.c`, `test/host/test_semaphore.c`, `test/host/test_wait_disable.c`, `semaphore`, `wait-disable`                                                                                                                                                          | The four attribute combinations (`TA_TFIFO` or `TA_TPRI`, with `TA_FIRST` or `TA_CNT`), polling, finite and endless waits, priorities, whether the count suffices, and cleanup. `E_DISWAI` for a banned `TTW_SEM`, also when the count suffices, and for a wait that `tk_dis_wai` ends (see [`tk_dis_wai` checks](#tk_dis_wai-checks)). |
| `tk_sig_sem` | Checked                  | `kernel/semaphore.c`, `test/host/test_semaphore.c`, `semaphore`                                                                                                                                                                                                           | Overflow detected before any effect, allocation to waiters, count updates and dispatch.                                                                                                                                                                                                                                                 |
| `tk_del_sem` | Checked                  | `kernel/semaphore.c`, `test/host/test_wait.c`, `semaphore-wait-release`                                                                                                                                                                                                   | Waiters released with `E_DLT`, timer and queue cleanup, reuse and dispatch.                                                                                                                                                                                                                                                             |
| `tk_ref_sem` | Checked                  | `kernel/semaphore.c`, `test/host/test_semaphore.c`, `test/host/test_isr_context.c`, `semaphore`, `task-context-isr`                                                                                                                                                       | See [`tk_ref_sem`, `tk_ref_flg` and `tk_ref_mbx` checks](#tk_ref_sem-tk_ref_flg-and-tk_ref_mbx-checks).                                                                                                                                                                                                                                 |
| `tk_cre_flg` | Checked                  | `kernel/event_flag.c`, `test/host/test_event_flag.c`, `test/host/test_wait_disable.c`, `event-flag`                                                                                                                                                                       | Attributes (`TA_NODISWAI` accepted), initial pattern, allocation, and refusal of optional features.                                                                                                                                                                                                                                     |
| `tk_wai_flg` | Checked                  | `kernel/event_flag.c`, `test/host/test_event_flag.c`, `test/host/test_wait_disable.c`, `event-flag`, `wait-disable`                                                                                                                                                       | See [`tk_wai_flg` checks](#tk_wai_flg-checks).                                                                                                                                                                                                                                                                                          |
| `tk_set_flg` | Checked                  | `kernel/event_flag.c`, `test/host/test_event_flag.c`, `event-flag`                                                                                                                                                                                                        | Pattern update, release in order, and clearing between waiters.                                                                                                                                                                                                                                                                         |
| `tk_clr_flg` | Checked                  | `kernel/event_flag.c`, `test/host/test_event_flag.c`                                                                                                                                                                                                                      | Mask clearing, with waiters and scheduling left unchanged.                                                                                                                                                                                                                                                                              |
| `tk_del_flg` | Checked                  | `kernel/event_flag.c`, `test/host/test_event_flag.c`, `test/host/test_wait.c`, `test/host/test_isr_context.c`, `event-flag`, `task-context-isr`                                                                                                                           | Order of checks: `E_ID`, `E_NOEXS`. The end of every wait with `E_DLT` (timer and queue cleanup), the switch to a released task that outranks the caller, reuse of the control block and its ID, interrupts left as found, and a call from an ISR.                                                                                      |
| `tk_ref_flg` | Checked                  | `kernel/event_flag.c`, `test/host/test_event_flag.c`, `test/host/test_isr_context.c`, `event-flag`, `task-context-isr`                                                                                                                                                    | See [`tk_ref_sem`, `tk_ref_flg` and `tk_ref_mbx` checks](#tk_ref_sem-tk_ref_flg-and-tk_ref_mbx-checks).                                                                                                                                                                                                                                 |
| `tk_cre_mbx` | Checked                  | `kernel/mailbox.c`, `test/host/test_mailbox.c`, `test/host/test_wait_disable.c`, `mailbox`                                                                                                                                                                                | Attributes (`TA_NODISWAI` accepted), packet initialization, allocation, and refusal of optional features.                                                                                                                                                                                                                               |
| `tk_del_mbx` | Checked                  | `kernel/mailbox.c`, `test/host/test_mailbox.c`, `mailbox`                                                                                                                                                                                                                 | Release of waiting receivers, queued messages returned to the application, reuse and dispatch.                                                                                                                                                                                                                                          |
| `tk_snd_mbx` | Checked                  | `kernel/mailbox.c`, `test/host/test_mailbox.c`, `mailbox`                                                                                                                                                                                                                 | Direct delivery to a waiting receiver, FIFO and priority insertion, the positive priority range, and stable order for equal priorities.                                                                                                                                                                                                 |
| `tk_rcv_mbx` | Checked                  | `kernel/mailbox.c`, `test/host/test_mailbox.c`, `test/host/test_wait_disable.c`, `mailbox`, `wait-disable`                                                                                                                                                                | Removal of the first message, polling, finite and endless waits, and the return paths for timeout, deletion and success. `E_DISWAI` for a banned `TTW_MBX`, also when a message is queued, and for a wait that `tk_dis_wai` ends, with no write to the message pointer (see [`tk_dis_wai` checks](#tk_dis_wai-checks)).                 |
| `tk_ref_mbx` | Checked                  | `kernel/mailbox.c`, `test/host/test_mailbox.c`, `test/host/test_isr_context.c`, `mailbox`, `task-context-isr`                                                                                                                                                             | See [`tk_ref_sem`, `tk_ref_flg` and `tk_ref_mbx` checks](#tk_ref_sem-tk_ref_flg-and-tk_ref_mbx-checks).                                                                                                                                                                                                                                 |
| `tk_cre_mbf` | Checked / Defined choice | `kernel/message_buffer.c`, `test/host/test_message_buffer.c`, `test/host/test_wait_disable.c`, `message-buffer`, `task-context-isr`                                                                                                                                       | Caller-owned storage, attributes (`TA_NODISWAI` accepted), packet validation, zero capacity, simulated interrupt context, and exhaustion.                                                                                                                                                                                               |
| `tk_del_mbf` | Checked                  | `kernel/message_buffer.c`, `test/host/test_message_buffer.c`, `test/host/test_wait.c`, `message-buffer`, `task-context-isr`                                                                                                                                               | ID validation, simulated interrupt context, object deletion, ID reuse, and the release of waiting receivers and senders with `E_DLT`.                                                                                                                                                                                                   |
| `tk_snd_mbf` | Checked / Defined choice | `kernel/message_buffer.c`, `test/host/test_message_buffer.c`, `test/host/test_wait_context.c`, `test/host/test_wait.c`, `test/host/test_wait_disable.c`, `message-buffer`, `wait-context`, `wait-disable`, `task-context-isr`, `task-context-no-current-wait`, `mbf-cost` | See [`tk_snd_mbf` checks](#tk_snd_mbf-checks).                                                                                                                                                                                                                                                                                          |
| `tk_rcv_mbf` | Checked / Defined choice | `kernel/message_buffer.c`, `test/host/test_message_buffer.c`, `test/host/test_wait_context.c`, `test/host/test_wait.c`, `test/host/test_wait_disable.c`, `message-buffer`, `wait-context`, `wait-disable`, `task-context-isr`, `task-context-no-current-wait`, `mbf-cost` | See [`tk_rcv_mbf` checks](#tk_rcv_mbf-checks).                                                                                                                                                                                                                                                                                          |
| `tk_ref_mbf` | Difference               | `kernel/message_buffer.c`, `test/host/test_message_buffer.c`, `message-buffer`, `task-context-isr`                                                                                                                                                                        | See [`tk_ref_mbf` checks](#tk_ref_mbf-checks).                                                                                                                                                                                                                                                                                          |

Supplemental probes passed for a semaphore count of 32767, mailbox priority
`INT_MAX`, equal message priorities, event-flag bit 31 and the pattern returned
before clearing.

RV32 size and member-order assertions passed for the packets `T_CSEM`, `T_CFLG`,
`T_CMBX`, `T_MSG` and `T_MSG_PRI`. The public-declaration compile check also
checks these RV32 layouts and signatures:

- The `T_CMBF` and `T_RMBF` layouts and the five message buffer API signatures.
- The `T_RFLG`, `T_RSEM` and `T_RMBX` layouts and the signatures of
  `tk_del_flg`, `tk_ref_flg`, `tk_ref_sem` and `tk_ref_mbx`.

#### `tk_ref_sem`, `tk_ref_flg` and `tk_ref_mbx` checks

For all three calls:

- Order of checks: `E_ID`, `E_PAR`, `E_NOEXS`. A refusal writes nothing.
- `exinf`.
- A call before the first task and from an ISR.

For each call:

| Entry        | Checked fields                                                                                                                                                            |
| ------------ | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `tk_ref_sem` | The count as a wait and a signal change it. The first waiter under `TA_TFIFO` and `TA_TPRI`, and the new first waiter when that task leaves.                              |
| `tk_ref_flg` | The pattern as `tk_set_flg`, `tk_clr_flg` and a clearing wait change it. The first waiter under `TA_TFIFO` and `TA_TPRI`, and the new first waiter when that task leaves. |
| `tk_ref_mbx` | The message that `tk_rcv_mbx` takes next (the oldest under `TA_MFIFO`, the first by priority under `TA_MPRI`). `pk_msg` NULL while a task waits. The first waiter.        |

#### `tk_wai_flg` checks

- AND and OR waits, `TWF_CLR` and `TWF_BITCLR`, and the pattern returned before
  clearing.
- Single and multiple waiters, order, timeout, and the pattern a resumed task
  receives.
- `E_DISWAI` for a banned `TTW_FLG`, also when the pattern is set and before the
  `E_OBJ` of a `TA_WSGL` flag.
- `E_DISWAI` for a wait that `tk_dis_wai` ends, with no write to the pattern
  (see [`tk_dis_wai` checks](#tk_dis_wai-checks)).

#### `tk_snd_mbf` checks

Storing and delivering a message:

- Copy into the ring at every start position, and the fit rule.
- `msgsz > maxmsz` after `E_NOEXS`, and the context check.
- The copy straight to the first waiting receiver, also with a ring of size 0, a
  message larger than the ring, and `TMO_POL`.

The send wait:

- FIFO or priority order. A send goes at once only when it fits and would be
  first.
- The end of the wait by time-out, `tk_rel_wai` (also from an ISR) and deletion.
- The messages of the senders behind a first sender that leaves are sent while
  they fit, also from the timer interrupt and an ISR.
- `E_DISWAI` for a banned `TTW_SMBF`, also when the message fits or a receiver
  waits.
- `E_DISWAI` for a wait that `tk_dis_wai` ends, which sends the messages of the
  senders behind it (see [`tk_dis_wai` checks](#tk_dis_wai-checks)).

#### `tk_rcv_mbf` checks

Taking a message:

- FIFO order across the end of the ring, the returned size and the bytes
  written.
- The context check.
- The messages of waiting senders are sent into the ring in queue order up to
  the first that does not fit.
- The message is taken straight from the first sender when the ring is empty,
  also with a ring of size 0, a message larger than the ring, and `TMO_POL`.

The receive wait:

- FIFO order under either attribute.
- The end of the wait by time-out, `tk_rel_wai` (also from an ISR) and deletion.
- `E_DISWAI` for a banned `TTW_RMBF`, with nothing written to the buffer, also
  when a message is in the ring or a sender waits.
- `E_DISWAI` for a wait that `tk_dis_wai` ends (see
  [`tk_dis_wai` checks](#tk_dis_wai-checks)).

#### `tk_ref_mbf` checks

- Order of checks: `E_ID`, `E_PAR`, `E_CTX`, `E_NOEXS`. A refusal writes
  nothing.
- `exinf` and `maxmsz`.
- The first receiver and the first sender (also under `TA_TPRI`).
- The size of the oldest message in the ring at every start and with all 4 bytes
  of the size split across the end of the ring.
- The size of the first sender's message when the ring is empty (a ring of size
  0 and a message larger than the ring), followed by a `TMO_POL` receive of that
  size. This size is a
  [difference](#tk_ref_mbf-with-an-empty-ring-and-a-waiting-sender).
- The free bytes from empty to full.
- A call with interrupts disabled or before the first task.

### Mutexes

The requirements come from the [mutex
section](https://tron-forum.github.io/mtk3_spec_jp/extended_synchronization_and_communication_functions.html)
of the extended synchronization and communication chapter and from the
[scheduling rules](https://tron-forum.github.io/mtk3_spec_jp/task_states_and_scheduling_rules.html).
The microsecond form `tk_loc_mtx_u` is listed under
[time management](#time-management).

| Entry                      | Assessment               | Source and tests                                                                                                   | Checked evidence                                                                                                                                                                                  |
| -------------------------- | ------------------------ | ------------------------------------------------------------------------------------------------------------------ | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `tk_cre_mtx`               | Checked                  | `kernel/mutex.c`, `test/host/test_mutex.c`, `test/host/test_wait_disable.c`, `mutex`                               | The four protocols, `E_RSATR` for `TA_DSNAME` without object names, `TA_NODISWAI` accepted, the ceiling range (`E_PAR`), the order of the checks, allocation, exhaustion and ID reuse.            |
| `tk_del_mtx`               | Checked                  | `kernel/mutex.c`, `test/host/test_mutex.c`, `mutex`                                                                | Order of checks: `E_ID`, `E_CTX`, `E_NOEXS`. The release of the waiters with `E_DLT`, the holder's loss of the mutex and its new priority, and the switch to a task that now outranks the caller. |
| `tk_loc_mtx`               | Checked / Defined choice | `kernel/mutex.c`, `test/host/test_mutex.c`, `test/host/test_wait_disable.c`, `mutex`, `mutex-cost`, `wait-disable` | See [`tk_loc_mtx` checks](#tk_loc_mtx-checks).                                                                                                                                                    |
| `tk_unl_mtx`               | Checked                  | `kernel/mutex.c`, `test/host/test_mutex.c`, `mutex`, `mutex-cost`                                                  | See [`tk_unl_mtx` checks](#tk_unl_mtx-checks).                                                                                                                                                    |
| `tk_ref_mtx`               | Checked                  | `kernel/mutex.c`, `test/host/test_mutex.c`, `mutex`                                                                | Order of checks: `E_ID`, `E_PAR`, `E_CTX`, `E_NOEXS`, with nothing written on a refusal. `exinf`, the holder and the first waiter, and a call with interrupts disabled.                           |
| `TA_CEILING`, `TA_INHERIT` | Checked                  | `kernel/mutex.c`, `kernel/task.c`, `test/host/test_mutex.c`, `mutex`, `mutex-cost`                                 | See [`TA_CEILING` and `TA_INHERIT` checks](#ta_ceiling-and-ta_inherit-checks).                                                                                                                    |

#### `tk_loc_mtx` checks

- Order of checks: `E_ID`, `E_PAR`, `E_CTX`, `E_NOEXS`, `E_ILUSE`.
- `E_ILUSE` for a second lock and for a base priority above a ceiling (also for
  a poll and for a held mutex).
- The refusal with `E_CTX` when interrupts are disabled.
- The lock of a free mutex, `TMO_POL`, and the waiting order under `TA_TFIFO`
  and `TA_TPRI`.
- The end of the wait by time-out, `tk_rel_wai` and deletion.
- `E_DISWAI` for a banned `TTW_MTX`, also for a free mutex and before `E_ILUSE`.
- `E_DISWAI` for a wait that `tk_dis_wai` ends, which also takes back the
  priority that the waiter lent (see [`tk_dis_wai` checks](#tk_dis_wai-checks)).

#### `tk_unl_mtx` checks

- Order of checks: `E_ID`, `E_CTX`, `E_NOEXS`, `E_ILUSE`.
- A call with interrupts disabled.
- The hand-over to the first waiter (`E_OK` for that task), and the switch to a
  new holder that outranks the caller.
- The unlock of every mutex of a task that ends with `tk_ext_tsk` or
  `tk_exd_tsk`, with the waiter running before a ready task of the ending task's
  priority.

#### `TA_CEILING` and `TA_INHERIT` checks

- The strict rule: the current priority of a task is the highest of its base
  priority, the ceilings it holds and the priorities of the first waiters of the
  inheriting mutexes it holds.
- The priority is worked out again at every lock, unlock, time-out,
  `tk_rel_wai`, delete, task end and `tk_chg_pri`.
- The lift along a chain of holders, and a deadlock that does not loop.
- A priority inversion that `TA_INHERIT` ends and `TA_TPRI` does not.

### Memory pools

The requirements come from the [fixed-size memory pool
section](https://tron-forum.github.io/mtk3_spec_jp/memory_pool_management_functions.html)
and the variable-size memory pool section of the memory pool management chapter.
The microsecond forms `tk_get_mpf_u` and `tk_get_mpl_u` are listed under
[time management](#time-management).

| Entry        | Assessment               | Source and tests                                                                                                                                                                     | Checked evidence                                                                                                                                                                                                                                                                                                                        |
| ------------ | ------------------------ | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `tk_cre_mpf` | Checked / Defined choice | `kernel/fixed_memory_pool.c`, `test/host/test_fixed_memory_pool.c`, `test/host/test_wait_disable.c`, `fixed-memory-pool`                                                             | See [`tk_cre_mpf` checks](#tk_cre_mpf-checks).                                                                                                                                                                                                                                                                                          |
| `tk_del_mpf` | Checked                  | `kernel/fixed_memory_pool.c`, `test/host/test_fixed_memory_pool.c`, `test/host/test_object_id.c`, `fixed-memory-pool`                                                                | See [`tk_del_mpf` checks](#tk_del_mpf-checks).                                                                                                                                                                                                                                                                                          |
| `tk_get_mpf` | Checked / Defined choice | `kernel/fixed_memory_pool.c`, `test/host/test_fixed_memory_pool.c`, `test/host/test_wait_disable.c`, `test/host/test_task_terminate.c`, `fixed-memory-pool`, `wait-disable`          | See [`tk_get_mpf` checks](#tk_get_mpf-checks).                                                                                                                                                                                                                                                                                          |
| `tk_rel_mpf` | Checked / Defined choice | `kernel/fixed_memory_pool.c`, `test/host/test_fixed_memory_pool.c`, `test/host/test_object_id.c`, `fixed-memory-pool`                                                                | See [`tk_rel_mpf` checks](#tk_rel_mpf-checks).                                                                                                                                                                                                                                                                                          |
| `tk_ref_mpf` | Checked                  | `kernel/fixed_memory_pool.c`, `test/host/test_fixed_memory_pool.c`, `test/host/test_object_id.c`, `fixed-memory-pool`                                                                | Order of checks: `E_ID`, `E_PAR`, `E_CTX`, `E_NOEXS`, with nothing written on a refusal. `exinf`, the free blocks as gets and releases change them, the first waiter under `TA_TFIFO` and `TA_TPRI`, the new first waiter when that task leaves, and a call before the first task and with interrupts disabled, the latter on QEMU too. |
| `tk_cre_mpl` | Checked / Defined choice | `kernel/variable_memory_pool.c`, `test/host/test_variable_memory_pool.c`, `test/host/test_wait_disable.c`, `variable-memory-pool`                                                    | See [`tk_cre_mpl` checks](#tk_cre_mpl-checks).                                                                                                                                                                                                                                                                                          |
| `tk_del_mpl` | Checked                  | `kernel/variable_memory_pool.c`, `test/host/test_variable_memory_pool.c`, `test/host/test_object_id.c`, `variable-memory-pool`                                                       | See [`tk_del_mpl` checks](#tk_del_mpl-checks).                                                                                                                                                                                                                                                                                          |
| `tk_get_mpl` | Checked / Defined choice | `kernel/variable_memory_pool.c`, `test/host/test_variable_memory_pool.c`, `test/host/test_wait_disable.c`, `test/host/test_task_terminate.c`, `variable-memory-pool`, `wait-disable` | See [`tk_get_mpl` checks](#tk_get_mpl-checks).                                                                                                                                                                                                                                                                                          |
| `tk_rel_mpl` | Checked / Defined choice | `kernel/variable_memory_pool.c`, `test/host/test_variable_memory_pool.c`, `test/host/test_object_id.c`, `variable-memory-pool`                                                       | See [`tk_rel_mpl` checks](#tk_rel_mpl-checks).                                                                                                                                                                                                                                                                                          |
| `tk_ref_mpl` | Checked / Defined choice | `kernel/variable_memory_pool.c`, `test/host/test_variable_memory_pool.c`, `test/host/test_object_id.c`, `variable-memory-pool`                                                       | See [`tk_ref_mpl` checks](#tk_ref_mpl-checks).                                                                                                                                                                                                                                                                                          |

#### `tk_cre_mpf` checks

- Order of checks: `E_PAR` for a NULL packet, `E_RSATR`, `E_NOSPT`, `E_PAR` for
  the fields, `E_CTX`, `E_LIMIT`. Each is checked with the later failures
  present. A refusal changes nothing.
- `TA_TFIFO`, `TA_TPRI`, `TA_NODISWAI` and `TA_RNG0` to `TA_RNG3` are accepted,
  and `TA_DSNAME` is refused without object names.
- The sizes and addresses at their limits, on the PC and with the pointers of the
  target on QEMU.
- Creation leaves the buffer alone.
- The IDs in order and exhaustion.
- A call with interrupts disabled.

The requirement of `TA_USERBUF` and the size rules are
[defined choices](spec-conformance-choices.md#tk_cre_mpf).

#### `tk_del_mpf` checks

- Order of checks: `E_ID`, `E_CTX`, `E_NOEXS`. A refusal changes nothing.
- The end of every wait with `E_DLT` (the value on QEMU), whatever the time
  limit, with the buffer and the pointers of the waiters untouched.
- The switch to a released task that outranks the caller.
- The reuse of the control block with every block free again.
- A call with interrupts disabled.

#### `tk_get_mpf` checks

Errors:

- Order of checks: `E_ID`, `E_PAR`, `E_CTX`, `E_NOEXS`. A refusal changes
  nothing and leaves `*p_blf` unwritten.
- `E_CTX` in an ISR, with interrupts or dispatch disabled and before the first
  task, also for `TMO_POL` and when a block is free (on QEMU with interrupts
  disabled).
- `E_TMOUT` for a poll of an empty pool.
- `E_DISWAI` for a banned `TTW_MPF`, also when a block is free and for a poll,
  and for a wait that `tk_dis_wai` ends (see
  [`tk_dis_wai` checks](#tk_dis_wai-checks)).

Blocks and waits:

- Every block is handed out once and inside the buffer, with and without a time
  limit.
- The wait in `TA_TFIFO` or `TA_TPRI` order, with `TTW_MPF` and the pool ID in
  `tk_ref_tsk`.
- The end of the wait by a returned block, by the time limit (not before it has
  run out), by `tk_rel_wai`, by `tk_ter_tsk` and by `tk_del_mpf`.
- `*p_blf` is written only for a block (on QEMU, the value that the task gets
  back and the pointer left alone).

The `E_PAR` for a NULL `p_blf` is a
[defined choice](spec-conformance-choices.md#tk_get_mpf-and-tk_rel_mpf).

#### `tk_rel_mpf` checks

- Order of checks: `E_ID`, `E_PAR`, `E_CTX`, `E_NOEXS`, `E_PAR`. The last is for
  an address that is no start of a block that the pool has handed out. A refusal
  changes nothing, a waiter included.
- A run of 2000 gets and releases never hands out a block that is out and never
  writes into one.
- The hand-over to the first waiter under both queue orders, with the block in
  its pointer, `E_OK` as its result, no free block counted, and a switch only to
  a waiter that outranks the caller.
- A waiter that is also suspended gets the block and stays suspended (on QEMU,
  the block that a woken task gets back).
- A call with interrupts disabled.

A block returned twice is not detected. The specification does not say whether
it is an invalid `blf` (see the
[defined choice](spec-conformance-choices.md#tk_get_mpf-and-tk_rel_mpf)).

#### `tk_cre_mpl` checks

- Order of checks: `E_PAR` for a NULL packet, `E_RSATR`, `E_NOSPT`, `E_PAR` for
  the fields, `E_CTX`, `E_LIMIT`. Each is checked with the later failures
  present. A refusal changes nothing, the buffer included.
- `TA_TFIFO`, `TA_TPRI`, `TA_NODISWAI` and `TA_RNG0` to `TA_RNG3` are accepted,
  and `TA_DSNAME` is refused without object names.
- The sizes and addresses at their limits, on the PC and with the pointers of the
  target on QEMU.
- Creation writes only the first 8 bytes of the buffer, with `TKM_MPL_BEST_FIT`.
- The IDs in order and exhaustion.
- A call with interrupts disabled.

The requirement of `TA_USERBUF`, the size rules and the capacity of a pool are
[defined choices](spec-conformance-choices.md#tk_cre_mpl).

#### `tk_del_mpl` checks

- Order of checks: `E_ID`, `E_CTX`, `E_NOEXS`. A refusal changes nothing.
- The end of every wait with `E_DLT` (the value on QEMU), whatever the time
  limit and also for a task whose request a free area could hold. The buffer and
  the pointers of the waiters stay untouched.
- The switch to a released task that outranks the caller, and none otherwise.
- The reuse of the control block by a new pool.
- A call with interrupts disabled.

#### `tk_get_mpl` checks

Errors:

- Order of checks: `E_ID`, `E_PAR`, `E_CTX`, `E_NOEXS`, `E_PAR`. The last is for
  a `blksz` above the largest block of the pool. A refusal changes nothing and
  leaves `*p_blk` unwritten.
- `E_CTX` in an ISR, with interrupts or dispatch disabled and before the first
  task, also for `TMO_POL` and when a free area holds the block (on QEMU with
  interrupts disabled).
- `E_TMOUT` for a poll of a pool with no free area that holds the request.
- `E_DISWAI` for a banned `TTW_MPL`, also when a free area holds the block and
  for a poll, and for a wait that `tk_dis_wai` ends (see
  [`tk_dis_wai` checks](#tk_dis_wai-checks)).

Blocks:

- Blocks of every size are handed out inside the buffer, at a multiple of 8 and
  apart from each other.
- With the default method, a block comes from the smallest free area that holds
  the request. Placement and free sizes are checked against a model of the areas.
- With each method of `TKM_MPL_ALLOCATOR`, a random run checks that blocks keep
  apart, that a block of `maxsz` bytes can be had and that the free memory comes
  back whole.

Waits:

- The wait in `TA_TFIFO` or `TA_TPRI` order, with `TTW_MPL` and the pool ID in
  `tk_ref_tsk`.
- The first waiter has the first claim. So a call behind it waits and a poll
  returns `E_TMOUT` though a free area could hold the block.
- The end of the wait by a returned block, by the time limit (not before it has
  run out), by `tk_rel_wai`, by `tk_ter_tsk` and by `tk_del_mpl`.
- `*p_blk` is written only for a block (on QEMU, the value that the task gets
  back and the pointer left alone).
- When the first waiter leaves, or `tk_chg_pri` makes another task first, the
  waiters take the free memory that their requests fit, in queue order, as the
  specification asks. On QEMU, the next waiter gets its block and `E_OK` when
  the first one times out.

The `E_PAR` rules beyond the time limit and the choice of the free area are
[defined choices](spec-conformance-choices.md#tk_get_mpl-tk_rel_mpl-and-tk_ref_mpl).

#### `tk_rel_mpl` checks

Errors:

- Order of checks: `E_ID`, `E_PAR`, `E_CTX`, `E_NOEXS`, `E_PAR`. The last is for
  an address that is no start of a block that the pool has handed out and that
  is still out. A refusal changes nothing, a waiter included.
- A block that came back is refused. So is an address after bytes that look like
  a header, with `TKM_MPL_BEST_FIT`.
- A call with interrupts disabled.

The returned area:

- It joins with the free area before it, after it and on both sides. The blocks
  at both ends of the buffer are covered, with the free sizes of `tk_ref_mpl`
  after each step.
- A run of gets and releases follows a model of the areas.

The waiters:

- They are served in queue order for as long as the first one fits, under both
  queue orders, with the block in each pointer, `E_OK` as the result and a
  switch only to a waiter that outranks the caller.
- A waiter that is also suspended gets the block and stays suspended.
- With each method of `TKM_MPL_ALLOCATOR`, a random run of tasks of three
  priorities checks that no first waiter waits while its request fits.
- On QEMU, a woken task gets its block from an area of its size, from the front
  of a larger one or from two that join.

A block returned twice is refused unless the pool has handed out the same
address again. The specification leaves the detection of an invalid `blk` to the
implementation (see the
[defined choice](spec-conformance-choices.md#tk_get_mpl-tk_rel_mpl-and-tk_ref_mpl)).

#### `tk_ref_mpl` checks

- Order of checks: `E_ID`, `E_PAR`, `E_CTX`, `E_NOEXS`. A refusal writes
  nothing.
- `exinf`, and the free bytes (`frsz`) and the largest block to be had (`maxsz`)
  as gets and releases change them.
- The first waiter under `TA_TFIFO` and `TA_TPRI`, and the new first waiter when
  that task leaves.
- Free memory and a waiting task at the same time.
- A call before the first task and with interrupts disabled, the latter on QEMU
  too.

`frsz` and `maxsz` count bytes of blocks and no headers, a
[defined choice](spec-conformance-choices.md#tk_get_mpl-tk_rel_mpl-and-tk_ref_mpl).

### Time management

The references are the
[time-management chapter](https://tron-forum.github.io/mtk3_spec_jp/time_management_functions.html)
and the
[service-profile definitions](https://tron-forum.github.io/mtk3_spec_jp/service_profile_definitions.html).

| Entry                                                                                                                                                                          | Assessment               | Source and tests                                                                              | Checked evidence                                                                                                                                                                                                                                   |
| ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ | ------------------------ | --------------------------------------------------------------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `tk_set_utc`                                                                                                                                                                   | Checked / Defined choice | `kernel/timer.c`, `test/host/test_system_time.c`, `system-time`                               | See [system time checks](#system-time-checks).                                                                                                                                                                                                     |
| `tk_get_utc`                                                                                                                                                                   | Checked / Defined choice | `kernel/timer.c`, `test/host/test_system_time.c`, `system-time`                               | See [system time checks](#system-time-checks).                                                                                                                                                                                                     |
| `tk_set_tim`                                                                                                                                                                   | Checked / Defined choice | `kernel/timer.c`, `test/host/test_system_time.c`, `system-time`                               | See [system time checks](#system-time-checks).                                                                                                                                                                                                     |
| `tk_get_tim`                                                                                                                                                                   | Checked / Defined choice | `kernel/timer.c`, `test/host/test_system_time.c`, `system-time`                               | See [system time checks](#system-time-checks).                                                                                                                                                                                                     |
| `tk_get_otm`                                                                                                                                                                   | Checked / Defined choice | `kernel/timer.c`, `test/host/test_system_time.c`, `system-time`                               | See [system time checks](#system-time-checks).                                                                                                                                                                                                     |
| `tk_cre_cyc`                                                                                                                                                                   | Checked / Defined choice | `kernel/cyclic.c`, `test/host/test_cyclic.c`, `cyclic`                                        | See [`tk_cre_cyc` checks](#tk_cre_cyc-checks).                                                                                                                                                                                                     |
| `tk_del_cyc`                                                                                                                                                                   | Checked / Defined choice | `kernel/cyclic.c`, `test/host/test_cyclic.c`, `cyclic`                                        | Order of checks: `E_ID`, `E_CTX` in an ISR, `E_NOEXS`, with nothing changed. A deleted handler is not called again and its ID is reused with a fresh schedule.                                                                                     |
| `tk_sta_cyc`                                                                                                                                                                   | Checked                  | `kernel/cyclic.c`, `test/host/test_cyclic.c`, `cyclic`                                        | See [`tk_sta_cyc` checks](#tk_sta_cyc-checks).                                                                                                                                                                                                     |
| `tk_stp_cyc`                                                                                                                                                                   | Checked                  | `kernel/cyclic.c`, `test/host/test_cyclic.c`, `cyclic`                                        | Order of checks: `E_ID`, `E_NOEXS`, with nothing changed, also in an ISR. A stopped handler is not called, its cycle is still counted, and a second stop changes nothing. A handler stops itself from the timer trap.                              |
| `tk_ref_cyc`                                                                                                                                                                   | Checked / Defined choice | `kernel/cyclic.c`, `test/host/test_cyclic.c`, `cyclic`                                        | See [`tk_ref_cyc` checks](#tk_ref_cyc-checks).                                                                                                                                                                                                     |
| `tk_cre_alm`                                                                                                                                                                   | Checked / Defined choice | `kernel/alarm.c`, `test/host/test_alarm.c`, `alarm`                                           | See [`tk_cre_alm` checks](#tk_cre_alm-checks).                                                                                                                                                                                                     |
| `tk_del_alm`                                                                                                                                                                   | Checked / Defined choice | `kernel/alarm.c`, `test/host/test_alarm.c`, `alarm`                                           | Order of checks: `E_ID`, `E_CTX` in an ISR, `E_NOEXS`, with nothing changed. A deleted handler is not called again, also when it was started, and a new handler that gets its ID is stopped.                                                       |
| `tk_sta_alm`                                                                                                                                                                   | Checked / Defined choice | `kernel/alarm.c`, `test/host/test_alarm.c`, `alarm`                                           | See [`tk_sta_alm` checks](#tk_sta_alm-checks).                                                                                                                                                                                                     |
| `tk_stp_alm`                                                                                                                                                                   | Checked                  | `kernel/alarm.c`, `test/host/test_alarm.c`, `alarm`                                           | Order of checks: `E_ID`, `E_NOEXS`, with nothing changed, also in an ISR. A stopped handler is not called, and a second stop changes nothing. A handler stops another alarm from the timer trap, also one that is due at the same tick.            |
| `tk_ref_alm`                                                                                                                                                                   | Checked / Defined choice | `kernel/alarm.c`, `test/host/test_alarm.c`, `alarm`                                           | See [`tk_ref_alm` checks](#tk_ref_alm-checks).                                                                                                                                                                                                     |
| `tk_slp_tsk_u`, `tk_dly_tsk_u`, `tk_wai_sem_u`, `tk_wai_flg_u`, `tk_wai_tev_u`, `tk_rcv_mbx_u`, `tk_snd_mbf_u`, `tk_rcv_mbf_u`, `tk_loc_mtx_u`, `tk_get_mpf_u`, `tk_get_mpl_u` | Checked / Defined choice | `kernel/timer.c` and the files of the millisecond forms, `test/host/test_usec_wait.c`, `usec` | Positive limits rounded up to ticks plus one over the full 64-bit range, the same checks as the millisecond forms, `TMO_POL` and `TMO_FEVR` unchanged, `E_PAR` below `TMO_FEVR`.                                                                   |
| `tk_set_utc_u`, `tk_set_tim_u`                                                                                                                                                 | Checked / Defined choice | `kernel/timer.c`, `test/host/test_usec_clock.c`, `usec`                                       | See [microsecond clock checks](#microsecond-clock-checks).                                                                                                                                                                                         |
| `tk_get_utc_u`, `tk_get_tim_u`, `tk_get_otm_u`                                                                                                                                 | Checked / Defined choice | `kernel/timer.c`, `test/host/test_usec_clock.c`, `usec`                                       | See [microsecond clock checks](#microsecond-clock-checks).                                                                                                                                                                                         |
| `tk_cre_cyc_u`, `tk_ref_cyc_u`                                                                                                                                                 | Checked / Defined choice | `kernel/cyclic.c`, `test/host/test_usec_timers.c`, `usec`                                     | The checks of `tk_cre_cyc` in the same order, with `E_PAR` for a `cyctim_u` below 1000 or above 2^63 − 1 and for a `cycphs_u` above 2^63 − 1. Times are kept in microseconds. `lfttim_u` is the time left in microseconds, counted as `lfttim` is. |
| `tk_sta_alm_u`, `tk_ref_alm_u`                                                                                                                                                 | Checked / Defined choice | `kernel/alarm.c`, `test/host/test_usec_timers.c`, `usec`                                      | The checks of `tk_sta_alm` and `tk_ref_alm`. Any `almtim_u` is accepted, and a due time past the range of the counter never comes due. `lfttim_u` is the time left in microseconds.                                                                |

The refusal in an ISR, the refusal of negative times and of TRON times past the
end of the clock, the saturation at 2^63 − 1 ms and the scheduling choices for
cyclic and alarm handlers are
[defined choices](spec-conformance-choices.md#time-management).

#### System time checks

The calls that set the clock:

| Entry        | Range and effect                                                                                                                                                                          |
| ------------ | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `tk_set_utc` | Millisecond UTC values are kept with their remainder. Both words and the range 0 to 2^63 − 1 are checked.                                                                                 |
| `tk_set_tim` | Millisecond times counted from 1985-01-01 set the clock that `tk_set_utc` sets, which then reads 473385600000 ms more. Both words and the range 0 to 2^63 − 1 − 473385600000 are checked. |

- `E_PAR` before `E_CTX`. `tk_set_utc` gives it for a NULL pointer or a negative
  `hi`. `tk_set_tim` gives it for a NULL pointer, a negative `hi` (no time
  before 1985) or a time past the end of the range.
- Refusal in an ISR or without a current task, with nothing changed.
- Timed waits are unaffected by a set.

The calls that read a clock:

| Entry        | Clock                                                                                                                                                   |
| ------------ | ------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `tk_get_utc` | Starts at 0 with the timer and advances 10 ms per tick. Saturates at 2^63 − 1.                                                                          |
| `tk_get_tim` | The clock of `tk_get_utc` less 473385600000 ms, negative before 1985 and so right after the timer starts. Stops with the clock at the end of its range. |
| `tk_get_otm` | The operating time starts at 0 with the timer and advances 10 ms per tick as the system time does. `tk_set_utc` does not move it in either direction.   |

- Ticks whose interrupt is still pending are counted exactly once.
- `tk_get_tim` and `tk_get_otm` give `E_PAR` for a NULL pointer before `E_CTX`.
- The calls refuse an ISR or a missing current task without writing the output.

#### `tk_cre_cyc` checks

Order of checks, with nothing changed by a refusal:

1. `E_PAR` for a NULL packet.
2. `E_RSATR` for an attribute other than `TA_HLNG`, `TA_STA` and `TA_PHS`
   (`TA_DSNAME` included without object names).
3. `E_PAR` for a NULL handler or a cycle of 0.
4. `E_CTX` in an ISR.
5. `E_LIMIT`.

The calls of the handler:

- The first call is due `cycphs` ms after the next tick edge. Each later one is
  due a cycle after the time the one before was due, without drift.
- A handler without `TA_STA` is not called.
- With `TA_STA` and a phase of 0 the first call is made inside `tk_cre_cyc`, in
  the task-independent portion. A switch that the handler asks for is delayed
  until the handler returns.

#### `tk_sta_cyc` checks

- Order of checks: `E_ID`, `E_NOEXS`, with nothing changed, also in an ISR.
- Without `TA_PHS` the cycle starts again, whether the handler was started or
  not, and the next call is due `cyctim` ms after the next tick edge.
- With `TA_PHS` a stopped handler is called again on the cycle counted since its
  creation, from the first time after the start, pending ticks included. A
  started one is left as it is.
- A call from an ISR starts a handler.

#### `tk_ref_cyc` checks

- Order of checks: `E_ID`, `E_PAR` for a NULL packet, `E_NOEXS`, with nothing
  written, also in an ISR.
- `exinf` as created, and `cycstat` `TCYC_STA` or `TCYC_STP` after starts and
  stops.
- `lfttim` is counted from the next tick edge, a pending tick included, to the
  next due time. It is 0 once that edge is at or after the due time.
- For a stopped handler, the next due time is after the operating time.
- A handler that refers to itself sees its next cycle.

#### `tk_cre_alm` checks

Order of checks, with nothing changed by a refusal:

1. `E_PAR` for a NULL packet.
2. `E_RSATR` for an attribute other than `TA_HLNG` (`TA_DSNAME` included without
   object names).
3. `E_PAR` for a NULL handler.
4. `E_CTX` in an ISR.
5. `E_LIMIT`.

The call gives the lowest free ID. A handler is created stopped and not called
until it is started.

#### `tk_sta_alm` checks

- Order of checks: `E_ID`, `E_NOEXS`, with nothing changed, also in an ISR.
- The handler call is due `almtim` ms after the next tick edge, pending ticks
  included. It is made once, also when the timer interrupt is late.
- A start of a started handler replaces its time.
- With an `almtim` of 0, `tk_sta_alm` calls the handler before it returns, in
  the task-independent portion. A switch that the handler asks for is delayed
  until the handler returns.
- Every `almtim` up to `UINT_MAX` ms, also a time that is due after the low word
  of the operating time wraps.

#### `tk_ref_alm` checks

- Order of checks: `E_ID`, `E_PAR` for a NULL packet, `E_NOEXS`, with nothing
  written, also in an ISR.
- `exinf` as created, and `almstat` `TALM_STA` or `TALM_STP` after starts,
  restarts, stops and the call.
- `lfttim` is counted from the next tick edge, a pending tick included, to the
  due time. It is 0 once that edge is at or after the due time, and 0 for a
  stopped handler.
- A handler that refers to itself sees `TALM_STP`.

#### Microsecond clock checks

`tk_set_utc_u` and `tk_set_tim_u`:

- Times of 0 to 2^63 − 1 µs (less the 1985 offset for `tk_set_tim_u`).
- `E_PAR` for a negative time or one past the range.
- `E_CTX` in an ISR or without a current task, with nothing changed.
- The part below one millisecond is kept until a set in milliseconds or the
  start of the timer clears it.

`tk_get_utc_u`, `tk_get_tim_u` and `tk_get_otm_u`:

- They read the clocks of the millisecond calls in microseconds, with pending
  ticks counted once.
- The UTC clock and the operating time stop at 2^63 − 1 µs while the millisecond
  clock goes on. The TRON time stops with the UTC clock.
- `ofs` (or NULL) gives the nanoseconds since the last tick edge from the
  machine timer, below one tick.
- `ofs` is 0 in the last 10 ms before the clock stops and after it, so that the
  time plus `ofs` never goes back.
- `E_PAR` for a NULL `tim_u` before `E_CTX`, and no write when a call refuses.

### System state management

The reference is the [system state management
chapter](https://tron-forum.github.io/mtk3_spec_jp/system_management_functions.html),
which also defines `tk_set_pow`. The [power management
chapter](https://tron-forum.github.io/mtk3_spec_jp/power_management_functions.html)
defines `low_pow` and `off_pow`, which the table lists with `tk_set_pow`.

| Entry                      | Assessment               | Source and tests                                                                                                                                              | Checked evidence                                                                                                                                                                                                                                                    |
| -------------------------- | ------------------------ | ------------------------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `tk_get_tid`               | Checked                  | `kernel/system.c`, `test/host/test_system_state.c`, `system-state`                                                                                            | The ID of the running task in each context, and not that of the task chosen for the next switch; 0 before the first task starts; in a handler, the task it interrupted, which is also the `runtskid` of `tk_ref_sys`.                                               |
| `tk_ref_ver`               | Checked / Defined choice | `kernel/system.c`, `test/host/test_system_state.c`, `system-state`                                                                                            | See [`tk_ref_ver` checks](#tk_ref_ver-checks).                                                                                                                                                                                                                      |
| `tk_ref_sys`               | Checked / Defined choice | `kernel/system.c`, `test/host/test_system_state.c`, `system-state`                                                                                            | See [`tk_ref_sys` checks](#tk_ref_sys-checks).                                                                                                                                                                                                                      |
| `tk_rot_rdq`               | Checked / Defined choice | `kernel/system.c`, `test/host/test_system_state.c`, `system-state`                                                                                            | See [`tk_rot_rdq` checks](#tk_rot_rdq-checks).                                                                                                                                                                                                                      |
| `tk_dis_dsp`               | Checked / Defined choice | `kernel/system.c`, `test/host/test_system_state.c`, `test/host/test_wait_context.c`, `test/host/test_task.c`, `test/host/test_task_suspend.c`, `system-state` | See [`tk_dis_dsp` and `tk_ena_dsp` checks](#tk_dis_dsp-and-tk_ena_dsp-checks).                                                                                                                                                                                      |
| `tk_ena_dsp`               | Checked / Defined choice | As `tk_dis_dsp`                                                                                                                                               | See [`tk_dis_dsp` and `tk_ena_dsp` checks](#tk_dis_dsp-and-tk_ena_dsp-checks).                                                                                                                                                                                      |
| `tk_set_pow`               | Checked / Defined choice | `kernel/power.c`, `kernel/low_pow.c`, `include/sys/power.h`, `test/host/test_power.c`, `power`                                                                | See [`tk_set_pow` checks](#tk_set_pow-checks).                                                                                                                                                                                                                      |
| `low_pow`, `off_pow`       | Checked / Defined choice | `kernel/low_pow.c`, `kernel/asm/rv32/idl_tsk.S`, `include/sys/power.h`, `test/host/test_power.c`, `power`                                                     | The idle task calls `low_pow` with interrupts disabled to halt the CPU. `off_pow` is called by `tk_set_pow(TPW_DOSUSPEND)`. Both are weak and execute `wfi`, so a board defines its own. The `power` suite defines them to see the calls and the state they run in. |
| `tk_get_cfn`, `tk_get_cfs` | Checked / Defined choice | `kernel/sysconf.c`, `include/tk/tkernel.h`, `test/host/test_sysconf.c`, `test/host/test_sysconf_limits.c`, `sysconf`                                          | See [`tk_get_cfn` and `tk_get_cfs` checks](#tk_get_cfn-and-tk_get_cfs-checks).                                                                                                                                                                                      |

The `E_CTX` cases and the choices of these calls are listed under [defined
choices](spec-conformance-choices.md#system-state-management).

#### `tk_ref_ver` checks

- `spver` is 0x6300 (magic 6, version 3.00).
- `maker` and `prid` are `TKM_VER_MAKER` and `TKM_VER_PRID` (0 unless the
  application sets them), and the other fields are 0.
- A NULL pointer is `E_PAR` before the context is checked.
- A call from an ISR is `E_CTX`, where the specification marks the
  task-independent portion ×, and writes nothing.
- A call with interrupts disabled works.

#### `tk_ref_sys` checks

- A NULL pointer is `E_PAR` in each context, with nothing written.
- `sysstat` in a task: `TSS_TSK`, with `TSS_DINT` while interrupts are disabled
  and `TSS_DDSP` while dispatch is disabled.
- `sysstat` in an ISR: `TSS_INDP` alone.
- `runtskid` and `schedtskid` with no task, with only ready tasks, with the
  running task as the one that should run and with a task of higher priority
  ready.

The `sysstat` of the cases that the specification leaves open is a
[defined choice](spec-conformance-choices.md#tk_ref_sys).

#### `tk_rot_rdq` checks

- The first task of the queue goes to the end once per call. The call asks for a
  switch only when the task that should run is not the running one.
- A queue of none or one task is left as it is and is no error.
- `TPRI_RUN`, 1 and `CFN_MAX_PRI` are accepted. −1, `CFN_MAX_PRI + 1`, `INT_MIN`
  and `INT_MAX` are `E_PAR`.
- `TPRI_RUN` rotates the queue of the current priority of the running task, not
  its base priority.
- A handler may call it.

The meaning of `TPRI_RUN` in a handler and before the first task is a
[defined choice](spec-conformance-choices.md#tk_rot_rdq-with-tpri_run).

#### `tk_dis_dsp` and `tk_ena_dsp` checks

These tasks do not run until `tk_ena_dsp`:

- A task that outranks the caller, whether `tk_sta_tsk` or `tk_chg_pri` (PC), or
  the end of a delay or an alarm handler (QEMU) made it ready.
- The peer that `tk_rot_rdq` puts first.
- The task that a call made with interrupts disabled asked for just before
  `tk_dis_dsp` (QEMU).

While dispatch is disabled:

- Every wait call returns `E_CTX`.
- `tk_ext_tsk` and `tk_exd_tsk` stop the system.
- `tk_sus_tsk` of the running task from a handler returns `E_CTX`.

The end of the state:

- The calls do not nest. One `tk_ena_dsp` ends the state however many
  `tk_dis_dsp` came before, and asks for the switch to the task that should run.
- `tk_ena_dsp` with dispatch enabled changes nothing and asks for no switch.

An ISR gets `E_CTX` from both calls and nothing changes. Calls before the first
task and the wait calls with `TMO_POL` are
[defined choices](spec-conformance-choices.md#tk_dis_dsp-and-tk_ena_dsp).

#### `tk_set_pow` checks

- `TPW_DISLOWPOW` and `TPW_ENALOWPOW` count the requests, and the idle task
  stops the CPU only while none is pending.
- `TPW_DOSUSPEND` masks the timer interrupt and calls `off_pow` with interrupts
  disabled. It then restores the timer interrupt and the interrupt state.
- A `powmode` outside 1 to 3 is `E_PAR` in every context, before the context is
  checked.
- `TPW_ENALOWPOW` with none pending is `E_OBJ`, and the 65536th pending
  `TPW_DISLOWPOW` is `E_QOVR`.

#### `tk_get_cfn` and `tk_get_cfs` checks

- A constant table holds the names, each with an array of numbers or one string:
  `TSysName`, the `TMax*Id` names, `TMaxSsyPri`, `TMaxRegDev`, `TMaxOpnDev`,
  `TMaxReqDev` and `TTimPeriod`.
- The count or the length is returned even when it exceeds `max`, and up to
  `max` values or characters are stored.
- A string gets a `'\0'` only if it is shorter than `max`.
- A NULL name, a name that is not defined and a name that has the other kind of
  data are `E_NOEXS`.

### Subsystem management

The reference is the
[subsystem management chapter](https://tron-forum.github.io/mtk3_spec_jp/subsystem_management_functions.html).
The kernel has no extended SVC entry, so it keeps `svchdr` and `breakfn` and
never calls them. `TK_SUPPORT_SUBSYSTEM` and `TK_SUPPORT_SSYEVENT` are false
(see the [difference](#subsystem-functions-that-the-kernel-never-calls)).

| Entry        | Assessment                            | Source and tests                                                                                              | Checked evidence                                                                                                                      |
| ------------ | ------------------------------------- | ------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------- |
| `tk_def_ssy` | Checked / Difference / Defined choice | `kernel/subsystem.c`, `test/host/test_subsystem.c`, `subsystem`                                               | See [`tk_def_ssy` checks](#tk_def_ssy-checks).                                                                                        |
| `tk_ref_ssy` | Checked / Defined choice              | `kernel/subsystem.c`, `test/host/test_subsystem.c`                                                            | `ssypri` for a defined ID. Order of checks: `E_ID`, `E_PAR` for a NULL packet, `E_CTX`, `E_NOEXS`, with nothing written on a refusal. |
| `tk_evt_ssy` | Checked / Defined choice              | `kernel/subsystem.c`, `kernel/task_exception.c`, `kernel/system.c`, `test/host/test_subsystem.c`, `subsystem` | See [`tk_evt_ssy` checks](#tk_evt_ssy-checks).                                                                                        |

The `E_CTX` cases and the choices of these calls are listed under [defined
choices](spec-conformance-choices.md#subsystem-calls).

#### `tk_def_ssy` checks

- The table keeps the priority and the three addresses for the ID, and the
  entries of the other IDs do not change. NULL addresses are accepted.
- Order of checks: `E_ID`, `E_RSATR`, `E_PAR`, `E_CTX`, then `E_OBJ` or
  `E_NOEXS`. A refusal changes nothing.
- A NULL packet removes the definition and the ID can be defined again.
- A call with interrupts disabled is allowed.
- The IDs 1 to 9, which the specification reserves for μT-Kernel, are accepted.

#### `tk_evt_ssy` checks

A call for one ID:

- The function of the one ID is called in the calling task with `evttyp` and
  `info`, outside the critical section, with the interrupt state of the caller.
  Its result is returned.
- A subsystem without a function gives `E_OK`.
- Order of checks: `E_ID`, `E_CTX`, `E_NOEXS`. A refusal makes no call.

A call with ssid 0:

- It calls every defined subsystem by priority: highest first for an odd
  `evttyp`, lowest first for an even one, the smaller ID first among equals.
- It calls all of them after an error and returns the first error.
- It skips a subsystem that an earlier function removed.
- It gives `E_OK` for an empty table.

While the function runs:

- `tk_ref_sys` reports `TSS_QTSK`, nested calls included.
- A task exception raised in the function waits for it. Its handler starts
  before the call returns when the caller has interrupts enabled.

### Fast locks

The reference is the
[utility function chapter](https://tron-forum.github.io/mtk3_spec_jp/utility_functions.html).
The calls are library functions with no service profile entry.

| Entry                                                                      | Assessment               | Source and tests                                                                      |
| -------------------------------------------------------------------------- | ------------------------ | ------------------------------------------------------------------------------------- |
| `CreateLock`, `DeleteLock`, `Lock`, `Unlock`                               | Checked / Defined choice | `kernel/fastlock.c`, `include/tk/tkernel.h`, `test/host/test_fastlock.c`, `fastlock`  |
| `CreateMLock`, `DeleteMLock`, `MLock`, `MLockTmo`, `MLockTmo_u`, `MUnlock` | Checked / Defined choice | `kernel/fastmlock.c`, `include/tk/tkernel.h`, `test/host/test_fastlock.c`, `fastlock` |

The choices of these calls are listed under
[defined choices](spec-conformance-choices.md#fast-locks).

#### `Lock` and `Unlock` checks

- A lock is a count and a binary semaphore of the system. A lock takes one
  semaphore, so a full semaphore table is `E_LIMIT`.
- A `Lock` that finds the lock free enters no kernel call. One that finds it
  held waits on the semaphore in the order of task priority.
- `Unlock` hands the lock to the first waiter, also to one that has not run yet.
- The calls check nothing, as the specification says.
- `Lock` retries after a forced release. It returns without the lock if the lock
  is deleted or the task cannot wait.
- The semaphore has `TA_NODISWAI`, so `tk_dis_wai` neither refuses nor ends the
  wait.

#### `MLock` and `MUnlock` checks

- A multi-lock is a word of held bits, a count of waiting tasks and an event
  flag of the system. The event flag has `TA_NODISWAI`.
- The numbers are independent and each has its own queue by task priority.
- `MUnlock` gives the number to the head of that queue before the waiter runs.
  So no task that runs first can take it, and a waiter cannot starve.
- `E_TMOUT` comes no earlier than the time limit, in ms and in µs. `E_DLT` and
  `E_RLWAI` end a wait.
- `E_PAR` for a NULL lock, a lock that is not created or is deleted, a number
  outside 0 to 31 and a time limit below `TMO_FEVR`.

### System memory allocation

The reference is the
[μT-Kernel/SM functions chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_sm_functions.html).
The service profile item is `TK_SUPPORT_MEMLIB`.

| Entry                                     | Assessment               | Source and tests                                                                  | Checked evidence                                                                                                                                                                                                             |
| ----------------------------------------- | ------------------------ | --------------------------------------------------------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `Kmalloc`, `Kcalloc`, `Krealloc`, `Kfree` | Checked / Defined choice | `kernel/kmalloc.c`, `include/tk/tkernel.h`, `test/host/test_kmalloc.c`, `kmalloc` | One variable-size memory pool over a static area of `TKM_KMALLOC_SIZE` bytes. NULL for a size of 0 and for a block that cannot be made. `Krealloc` frees the old block when it cannot make the new one, and for a size of 0. |

The choices of these calls are listed under
[defined choices](spec-conformance-choices.md#system-memory-allocation).

### Object names

The reference is the
[μT-Kernel/SM utility functions chapter](https://tron-forum.github.io/mtk3_spec_jp/utility_functions.html).
The call has no service profile item.

| Entry        | Assessment               | Source and tests                                                                          | Checked evidence                               |
| ------------ | ------------------------ | ----------------------------------------------------------------------------------------- | ---------------------------------------------- |
| `SetOBJNAME` | Checked / Defined choice | `include/tk/tkernel.h`, `test/host/test_objname.c`, `test/public_declarations/consumer.c` | See [`SetOBJNAME` checks](#setobjname-checks). |

#### `SetOBJNAME` checks

- The four characters in order in the variable, the first four characters of a
  longer name, and a name of up to three characters padded with NUL. The padding
  is a [defined choice](spec-conformance-choices.md#setobjname).
- The guard bytes around the variable and the bytes of a larger variable.
- One evaluation of `name`, a plain string literal as `name`, and the macro used
  as a single statement in an `if` and `else`.

### Device registration

The reference is the [device management functions
chapter](https://tron-forum.github.io/mtk3_spec_jp/device_management_functions.html).
The service profile has no item for the registration.

| Entry                                                                   | Assessment               | Source and tests                                                                               | Checked evidence                                                                                                                                                                                                                                                                    |
| ----------------------------------------------------------------------- | ------------------------ | ---------------------------------------------------------------------------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `tk_def_dev`                                                            | Checked / Defined choice | `kernel/device.c`, `include/tk/tkernel.h`, `test/host/test_device.c`, `device`, `deviceio`     | See [`tk_def_dev` checks](#tk_def_dev-checks).                                                                                                                                                                                                                                      |
| `tk_ref_idv`                                                            | Checked / Defined choice | `kernel/device.c`, `test/host/test_device.c`, `device`                                         | `evtmbfid` is 0. `E_PAR` for a NULL packet and `E_CTX` in a handler or before the first task.                                                                                                                                                                                       |
| `tk_get_dev`, `tk_ref_dev`, `tk_oref_dev`                               | Checked / Defined choice | `kernel/device.c`, `include/tk/tkernel.h`, `test/host/test_deviceinfo.c`, `device`, `deviceio` | `tk_get_dev` writes the physical or the logical name and returns the ID of the physical device. `tk_ref_dev` and `tk_oref_dev` return the ID of the device or subunit and write `devatr`, `blksz`, `nsub` and `subno` (0, or the subunit number + 1). A NULL `rdev` writes nothing. |
| `tk_lst_dev`                                                            | Checked / Defined choice | `kernel/device.c`, `include/tk/tkernel.h`, `test/host/test_deviceinfo.c`, `device`             | Writes `ndev` entries from number `start` and returns N - `start`. An `ndev` of 0 only counts. A `start` of N or more is `E_NOEXS`.                                                                                                                                                 |
| `TDN_EVENT` to `TDN_DISKINFO_D`, `DiskFormat`, `DiskInfo`, `DiskInfo_D` | Checked                  | `include/tk/tkernel.h`, `test/public_declarations/consumer.c`                                  | The five data numbers, the two disk formats and the members of the types are those of the specification. The kernel passes the numbers to the driver and uses none of them.                                                                                                         |
| `TDEvtTyp`, `T_DEVEVT`, `T_DEVEVT_ID`, `T_DEVEVT_EX`                    | Checked                  | `include/tk/tkernel.h`, `test/public_declarations/consumer.c`                                  | The seven event types and the members of the messages are those of the specification. The kernel does not send or read the messages.                                                                                                                                                |

The choices of these calls are listed under
[defined choices](spec-conformance-choices.md#devices).

#### `tk_def_dev` checks

The table:

- A static table has `CFN_MAX_REGDEV` entries. The ID is `(index + 1) << 8`,
  also for a delete.
- A name that is registered again is an update that keeps the ID. A NULL packet
  deletes.
- A delete of a device with an open descriptor is `E_BUSY`. The specification
  does not list that error.

Order of checks, with nothing changed by a refused call:

1. The name and `nsub` (`E_PAR`).
2. `drvatr` (`E_RSATR`, `E_NOSPT` for `TDA_DEV_D` only without
   `TK_SUPPORT_LARGEDEV`).
3. The context (`E_CTX`).
4. The wait for the lock (`E_LIMIT` if a task that must wait finds no
   semaphore).
5. The table (`E_NOEXS`, `E_LIMIT`).

The events:

- After a change, `tk_def_dev` calls `tk_evt_ssy` with `TSEVT_DEVICE_REGIST` or
  `TSEVT_DEVICE_DELETE` and the ID, and ignores the result.
- `tk_def_dev` holds a recursive lock from the change to the end of the event,
  so the events arrive in the order of the changes (`device` QEMU suite,
  `test_device.c`).

### Device I/O

| Entry                                                                                                                                                      | Assessment               | Source and tests                                                                             | Checked evidence                                                                                                                                                                                                                                                    |
| ---------------------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------ | -------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `tk_opn_dev`, `tk_cls_dev`                                                                                                                                 | Checked / Defined choice | `kernel/deviceio.c`, `kernel/device.c`, `test/host/test_deviceio.c`, `deviceio`              | See [`tk_opn_dev` and `tk_cls_dev` checks](#tk_opn_dev-and-tk_cls_dev-checks).                                                                                                                                                                                      |
| `tk_rea_dev`, `tk_wri_dev`, `tk_wai_dev`, `tk_srea_dev`, `tk_swri_dev`, `tk_rea_dev_du`, `tk_wri_dev_du`, `tk_srea_dev_d`, `tk_swri_dev_d`, `tk_wai_dev_u` | Checked / Defined choice | `kernel/deviceio.c`, `test/host/test_deviceio.c`, `test/host/test_devicelarge.c`, `deviceio` | The packet, the open mode against the direction and the attribute data, the time limits (also `TDA_TMO_U`), the request table of `CFN_MAX_REQDEV` entries, waits for one request and for any request, the errors of the wait function, and the order of the checks. |
| `tk_sus_dev`                                                                                                                                               | Checked / Defined choice | `kernel/deviceio.c`, `test/host/test_deviceio.c`, `deviceio`                                 | The count of requests that forbid suspending, `TD_FORCE`, and the order of the subsystem events, the device events and `tk_set_pow(TPW_DOSUSPEND)`. The `deviceio` suite runs it with the board's `off_pow()`.                                                      |
| `tk_evt_dev`                                                                                                                                               | Checked / Defined choice | `kernel/deviceio.c`, `test/host/test_deviceio.c`                                             | The event reaches the driver with `evtinf` and the `exinf` of the registration, and the result is the function's.                                                                                                                                                   |

A task exception aborts the call that the task has in the driver and leaves its
other requests alone (see
[task exceptions and device requests](#task-exceptions-and-device-requests)). The
choices of these calls are listed under [defined choices](spec-conformance-choices.md#devices).

#### `tk_opn_dev` and `tk_cls_dev` checks

- The descriptor table of `CFN_MAX_OPNDEV` entries, and the name and the unit.
- Table 1 of the open modes (all 144 pairs).
- The calls of the open and close functions (`TDA_OPENREQ`, the last close,
  `TD_EJECT`).
- A close aborts the tasks in the driver, waits until they have left and ends
  the requests that nobody waited for.
- An open of a unit whose descriptor is still being set up, or whose close
  function is running, is `E_BUSY` (a [defined
  choice](spec-conformance-choices.md#an-open-or-a-call-that-overlaps-another-call)).
- A close whose task ends inside an abort function it called is a [defined
  choice](spec-conformance-choices.md#a-task-that-ends-inside-an-abort-function-that-its-own-close-called).

### Interrupts and I/O

The references are the
[OS interrupt chapter](https://tron-forum.github.io/mtk3_spec_jp/interrupt_management_functions_os.html),
the
[SM interrupt chapter](https://tron-forum.github.io/mtk3_spec_jp/interrupt_management_functions_sm.html),
the
[I/O access chapter](https://tron-forum.github.io/mtk3_spec_jp/io_port_management_functions.html)
and the
[memory cache chapter](https://tron-forum.github.io/mtk3_spec_jp/memory_cache_control_functions.html).
For the five physical timer calls it is the
[physical timer chapter](https://tron-forum.github.io/mtk3_spec_jp/physical_timer_functions.html).

| Entry                                | Assessment               | Source and tests                                                                                                                  | Checked evidence                                                                                                                                                                                                                          |
| ------------------------------------ | ------------------------ | --------------------------------------------------------------------------------------------------------------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `tk_def_int`                         | Checked / Defined choice | `kernel/intctl.c`, `kernel/asm/rv32/start.S`, `test/host/test_intctl.c`, `interrupt`                                              | See [`tk_def_int` checks](#tk_def_int-checks).                                                                                                                                                                                            |
| `tk_ret_int`                         | Checked / Defined choice | `kernel/intctl.c`, `kernel/asm/rv32/start.S`, `kernel/asm/rv32/ret_int.S`, `interrupt`                                            | Matching ASM entry/depth/stack and disabled MIE required, fatal invalid context, exactly-once completion and outermost delayed dispatch. The [assembly contract](assembly-entry.md) also defines the direct-return alternative.           |
| `EnableInt`                          | Checked / Defined choice | `kernel/intctl.c`, `test/host/test_intctl.c`, `interrupt`                                                                         | Setting the priority, enabling the source, and delivery of an interrupt that was already pending. A consumer written to the service profile compiles and sets the level.                                                                  |
| `DisableInt`                         | Checked / Defined choice | `kernel/intctl.c`, `test/host/test_intctl.c`, `interrupt`                                                                         | Masking a source, a handler disabling its own source, and completion of the source. `TK_SUPPORT_INTCTRL` announces it.                                                                                                                    |
| `CheckInt`                           | Checked / Defined choice | `kernel/intctl_plic.h`, `test/host/test_pending_int.c`, `interrupt`; [Pico 2 W](#interrupt-controller-profile)                    | Pending snapshots with disabled sources, repeated reads, and a claim observed from C and assembly handlers.                                                                                                                               |
| `ClearInt`                           | Checked / Defined choice | `kernel/intctl_plic.h`, `test/host/test_pending_int.c`, `interrupt`; [Pico 2 W](#interrupt-controller-profile)                    | One target-only claim and completion, full enable-word isolation, priority-zero handling, state restoration and active-claim preservation.                                                                                                |
| `EndOfInt`                           | Checked / Defined choice | `kernel/intctl_plic.h`, `test/host/test_asm_interrupt.c`, `interrupt`; [Pico 2 W](#interrupt-controller-profile)                  | Newest matching active context, synchronous EOI (end of interrupt, the PLIC completion write) once, repeated/inactive calls, source and CPU state preservation, and coordination with C and ASM exits.                                    |
| `SetCtrlIntLevel`, `GetCtrlIntLevel` | Checked / Defined choice | `kernel/intctl_plic.h`, `include/tk/tkernel.h`, `test/host/test_intctl.c`, `int-level`; [Pico 2 W](#interrupt-controller-profile) | The level is the lowest PLIC priority that gets through, and the PLIC threshold is one below it. The two calls work in every context, change no interrupt flag of the CPU and return no error.                                            |
| `DI`                                 | Checked                  | `include/sys/interrupt.h`, `wait-context`, `interrupt-state` (`di_fills_variable_named_status`), an RV32 probe                    | Saves and clears MIE in one instruction and assigns the caller's variable.                                                                                                                                                                |
| `EI`                                 | Checked                  | `include/sys/interrupt.h`, `interrupt-state` (`test/suites/interrupt_state.c`), `test/host/test_interrupt_state.c`                | Restores the saved MIE state whatever MIE is when `EI` runs.                                                                                                                                                                              |
| `isDI`                               | Checked                  | `include/sys/interrupt.h`, `wait-context`, an RV32 probe                                                                          | Tests the MIE bit of the saved value.                                                                                                                                                                                                     |
| `SetCacheMode`                       | Checked / Defined choice | `kernel/cache.c`, `include/sys/cache.h`, `test/host/test_cache.c`, `cache`                                                        | See [`SetCacheMode` checks](#setcachemode-checks).                                                                                                                                                                                        |
| `ControlCache`                       | Checked / Defined choice | `kernel/cache.c`, `include/sys/cache.h`, `test/host/test_cache.c`, `cache`                                                        | Does nothing and returns the size of the area, as the specification says for a system without a cache. The same area checks as `SetCacheMode`, `E_PAR` for a mode of 0 and `E_NOSPT` for a bit other than `CC_FLUSH` and `CC_INVALIDATE`. |
| `WaitUsec`, `WaitNsec`               | Checked / Defined choice | `kernel/micro_wait.c`, `test/host/test_micro_wait.c`, `micro-wait`                                                                | See [`WaitUsec` and `WaitNsec` checks](#waitusec-and-waitnsec-checks).                                                                                                                                                                    |
| `StartPhysicalTimer`                 | Checked / Defined choice | `kernel/ptimer.c`, `test/host/test_ptimer.c`, `ptimer`                                                                            | The time of each call, one-shot and cyclic periods, a phase that late calls do not move, one call after missed periods, very short periods, a new start of a running timer, and the refusals.                                             |
| `StopPhysicalTimer`                  | Checked / Defined choice | `kernel/ptimer.c`, `test/host/test_ptimer.c`, `ptimer`                                                                            | The kept count, no call for a period that ended before the stop, a stop of a stopped timer, and the refusals.                                                                                                                             |
| `GetPhysicalTimerCount`              | Checked / Defined choice | `kernel/ptimer.c`, `test/host/test_ptimer.c`, `ptimer`                                                                            | The count against `mtime` while the timer runs, stopped, after the period and before the first start, and the refusals.                                                                                                                   |
| `DefinePhysicalTimerHandler`         | Checked / Defined choice | `kernel/ptimer.c`, `test/host/test_ptimer.c`, `ptimer`                                                                            | `exinf`, the task-independent portion, a new handler and its removal while the timer runs, both attributes, and the refusals.                                                                                                             |
| `GetPhysicalTimerConfig`             | Checked / Defined choice | `kernel/ptimer.c`, `test/host/test_ptimer.c`, `ptimer`                                                                            | The values of each board, the clock against `mtime`, and the refusals.                                                                                                                                                                    |
| `in_b`                               | Checked                  | `include/sys/ioport.h`, generated RV32 assembly                                                                                   | Volatile byte load.                                                                                                                                                                                                                       |
| `in_h`                               | Checked                  | `include/sys/ioport.h`, generated RV32 assembly                                                                                   | Volatile halfword load.                                                                                                                                                                                                                   |
| `in_w`                               | Checked                  | `include/sys/ioport.h`, generated RV32 assembly                                                                                   | Volatile word load.                                                                                                                                                                                                                       |
| `in_d`                               | Checked / Defined choice | `include/sys/ioport.h`, generated RV32 assembly                                                                                   | Two 32-bit volatile reads, lower half first.                                                                                                                                                                                              |
| `out_b`                              | Checked                  | `include/sys/ioport.h`, generated RV32 assembly                                                                                   | Volatile byte store.                                                                                                                                                                                                                      |
| `out_h`                              | Checked                  | `include/sys/ioport.h`, generated RV32 assembly                                                                                   | Volatile halfword store.                                                                                                                                                                                                                  |
| `out_w`                              | Checked                  | `include/sys/ioport.h`, generated RV32 assembly                                                                                   | Volatile word store.                                                                                                                                                                                                                      |
| `out_d`                              | Checked / Defined choice | `include/sys/ioport.h`, generated RV32 assembly                                                                                   | Two 32-bit volatile writes, lower half first.                                                                                                                                                                                             |

RV32 compile probes passed for integer widths, the `T_DINT` member offsets 0 and
4 and its size 8, the C interrupt callback, and `TK_SPECVER == 0x0300`. The
generated I/O assembly uses volatile loads and stores of the right width, and
the split 64-bit accesses the specification permits.

The choices of these calls are listed under
[defined choices](spec-conformance-choices.md#interrupts-and-io).

#### `tk_def_int` checks

- The `T_DINT` packet layout.
- A `TA_HLNG` C callback or a `TA_ASM` raw entry.
- Replacement and removal, number ranges, and context handling.
- A `TA_HLNG` handler may return with interrupts on, as the specification
  allows. The kernel turns them off before it completes the interrupt, and the
  `interrupt` suite covers it.

#### `SetCacheMode` checks

- The RAM of the boards has no cache, so only `CM_OFF` can be set, and the call
  returns the size of the area. Neither this call nor `ControlCache` reaches the
  [XIP cache of the Pico 2 W](behavior/cache-and-power.md#the-xip-cache-of-the-pico-2-w).
- `CM_WB` and `CM_WT` return `E_NOSPT`, as the specification asks for a mode
  that cannot be set. `TK_SUPPORT_WBCACHE` and `TK_SUPPORT_WTCACHE` stay FALSE.
- A size below 1 and an area past the first 4 GiB of the address space are
  `E_PAR`.
- Without `CM_CONT` the call returns `len`.
- With `CM_CONT` it returns the part of the area inside the board RAM
  (`TKM_BOARD_RAM_BASE_ADDRESS`, `TKM_BOARD_RAM_SIZE`), stopping before the
  first byte with no memory. It returns 0 when `addr` is outside the board RAM
  (the specification allows a size or an error).

#### `WaitUsec` and `WaitNsec` checks

- They run a busy loop on the machine timer in the running state, with no state
  change. So they work in a task, a quasi-task portion and a task-independent
  portion, with interrupts on or off.
- The time is rounded up to whole timer counts (100 ns) and the loop waits one
  count more, so the wait ends no sooner than the time asked.
- A wait of 0 returns at once.
- `UINT_MAX` does not overflow the count.
- A wait that crosses the wrap of the low word of the timer works.

`TK_SUPPORT_MICROWAIT` announces them.

### Debugger support

The reference is the
[μT-Kernel/DS functions chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_ds_functions.html).
The service profile item is `TK_SUPPORT_DBGSPT`, which is true because all 48
calls exist (see the
[defined choice](spec-conformance-choices.md#tk_support_dbgspt)).

`td_lst_ssy` and `td_ref_ssy` also need `TK_SUPPORT_SUBSYSTEM` in the
specification. That item is false, and the kernel provides them anyway, as it
provides `tk_def_ssy` and `tk_ref_ssy`.

| Entry                                                                                                                                                                                                                | Assessment               | Checked evidence                                                                               |
| -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ------------------------ | ---------------------------------------------------------------------------------------------- |
| `td_get_reg`, `td_set_reg`                                                                                                                                                                                           | Checked / Defined choice | See [`td_get_reg` and `td_set_reg` checks](#td_get_reg-and-td_set_reg-checks).                 |
| `td_rdy_que`, `td_sem_que`, `td_flg_que`, `td_mbx_que`, `td_mtx_que`, `td_smbf_que`, `td_rmbf_que`, `td_mpf_que`, `td_mpl_que`                                                                                       | Checked / Defined choice | See [`td_rdy_que` and wait queue checks](#td_rdy_que-and-wait-queue-checks).                   |
| `td_get_utc`, `td_get_utc_u`, `td_get_tim`, `td_get_tim_u`, `td_get_otm`, `td_get_otm_u`                                                                                                                             | Checked / Defined choice | See [`td_get_utc` and the other clock checks](#td_get_utc-and-the-other-clock-checks).         |
| `td_ref_dsname`, `td_set_dsname`                                                                                                                                                                                     | Checked / Defined choice | See [`td_ref_dsname` and `td_set_dsname` checks](#td_ref_dsname-and-td_set_dsname-checks).     |
| `td_hok_svc`                                                                                                                                                                                                         | Checked / Defined choice | See [trace hook checks](#trace-hook-checks).                                                   |
| `td_hok_dsp`, `td_hok_int`                                                                                                                                                                                           | Checked / Defined choice | See [trace hook checks](#trace-hook-checks).                                                   |
| `td_ref_tsk`, `td_ref_tex`, `td_ref_sem`, `td_ref_flg`, `td_ref_mbx`, `td_ref_mtx`, `td_ref_mbf`, `td_ref_mpf`, `td_ref_mpl`, `td_ref_cyc`, `td_ref_cyc_u`, `td_ref_alm`, `td_ref_alm_u`, `td_ref_sys`, `td_ref_ssy` | Checked / Defined choice | See [`td_ref_tsk` and the other reference checks](#td_ref_tsk-and-the-other-reference-checks). |
| `td_lst_tsk`, `td_lst_sem`, `td_lst_flg`, `td_lst_mbx`, `td_lst_mtx`, `td_lst_mbf`, `td_lst_mpf`, `td_lst_mpl`, `td_lst_cyc`, `td_lst_alm`, `td_lst_ssy`                                                             | Checked / Defined choice | See [`td_lst_tsk` and the other list checks](#td_lst_tsk-and-the-other-list-checks).           |

The choices of these calls are listed under
[defined choices](spec-conformance-choices.md#debugger-support).

#### `td_get_reg` and `td_set_reg` checks

Source and tests: `kernel/regops.c`, `include/tk/dbgspt.h`,
`test/host/test_regops.c`, `regops`, `test/public_declarations/consumer.c`.

- They work as `tk_get_reg` and `tk_set_reg` do (see
  [task registers](#task-registers)).
- The same tests check the refusals in order with nothing changed, from a task
  and from an ISR, with interrupts on and off.
- On the target an alarm handler reads the s2 of a task that waits, sets
  another, and the task wakes with it.

#### `td_rdy_que` and wait queue checks

Source and tests: `kernel/task.c`, `semaphore.c`, `event_flag.c`, `mailbox.c`,
`mutex.c`, `message_buffer.c`, `fixed_memory_pool.c`, `variable_memory_pool.c`,
`kernel/task.h`, `include/tk/dbgspt.h`, `test/host/test_dbgspt_que.c`,
`test/public_declarations/consumer.c`.

For each of the eight wait queues:

- Tasks that wait are listed from the head, in the order of arrival and, for an
  object made with `TA_TPRI`, by priority. The receive queue of a message buffer
  is in the order of arrival.
- The other queue of a message buffer stays empty.
- A short list gets the first IDs and the call gives the count.
- A task that leaves the queue is not listed.
- Order of checks: `E_ID`, `E_PAR`, `E_NOEXS`, with nothing written, also for a
  deleted object.
- A call from a task, from an ISR and with interrupts off changes nothing.

For `td_rdy_que`:

- The running and the ready tasks of one priority are listed in the order of the
  queue. The tasks that wait, are suspended or dormant are not.
- The order after `tk_rot_rdq`.
- `E_PAR` for a priority out of range.

#### `td_get_utc` and the other clock checks

Source and tests: `kernel/timer.c`, `include/tk/dbgspt.h`,
`test/host/test_dbgspt_time.c`, `test/public_declarations/consumer.c`.

- Each call reads the clock of its `tk_get_` twin, in ms or in µs.
- `ofs` is in ns from the time returned, which is the last tick edge. It is
  below one tick with pending ticks counted. For the ms calls, `ofs` also
  includes the part below one millisecond that a set in µs left.
- In the last 10 ms before the end of the clock and after it the tick phase is
  left out, so that the time plus `ofs` never goes back.
- The calls work from a task, from an ISR, with interrupts off and before the
  first task.
- A read leaves a pending tick to the timer interrupt.

#### `td_ref_dsname` and `td_set_dsname` checks

Source and tests: `kernel/dsname.c`, `kernel/dsname.h`, the source file of each
kind of object, `include/tk/dbgspt.h`, `test/host/test_dsname.c`,
`test/host/test_dbgspt_name.c`, `test/consumer/main.c`,
`test/public_declarations/consumer.c`.

- With `TKM_USE_DSNAME` set to 1: a name that is empty, short or 8 characters
  long, from each create call and from `td_set_dsname`, the 9 bytes that
  `td_ref_dsname` writes, the errors and their order for every type, a deleted
  object and its ID used again, and each context. The `dsname` field is at the
  place of the specification in each create packet.
- Without it: both calls return `E_NOSPT` for every object type, ID and name,
  write nothing and change nothing, in each context.

See the
[defined choice](spec-conformance-choices.md#td_ref_dsname-and-td_set_dsname).

#### Trace hook checks

Source and tests of `td_hok_svc`: `include/tk/dbgspt.h`,
`test/host/test_dbgspt_hook.c`, `timer-switch`.

- Negative function codes identify public system calls.
- The routines receive the arguments and result across a task switch.
- A `leave` installed during the call, even with the same `enter`, gets a NULL
  pointer, since it never saw the `enter`.

See
[trace hooks](behavior/debugger-support.md#td_hok_svc-td_hok_dsp-and-td_hok_int)
and the
[trace functions chapter](https://tron-forum.github.io/mtk3_spec_jp/trace_functions.html).

Source and tests of `td_hok_dsp` and `td_hok_int`: `kernel/task.c`,
`kernel/start.c`, `kernel/intctl.c`, `include/tk/dbgspt.h`,
`test/host/test_dbgspt_hook.c`, `timer-switch`, `interrupt`,
`test/public_declarations/consumer.c`.

Both set and clear the routines and return `E_OK`. See the
[defined choice](spec-conformance-choices.md#td_hok_dsp-and-td_hok_int).

#### `td_ref_tsk` and the other reference checks

Source and tests: `kernel/task.c`, `task_exception.c`, `semaphore.c`,
`event_flag.c`, `mailbox.c`, `mutex.c`, `message_buffer.c`,
`fixed_memory_pool.c`, `variable_memory_pool.c`, `cyclic.c`, `alarm.c`,
`system.c`, `subsystem.c`, `include/tk/dbgspt.h`, `test/host/test_dbgspt_ref.c`,
`test/public_declarations/consumer.c`.

- The twelve calls that take an object ID give the packet that the `tk_ref_`
  call gives, from a task, from an ISR and with interrupts off, with nothing
  changed. Order of checks: `E_ID`, `E_PAR`, `E_NOEXS`, with nothing written,
  also for a deleted object.
- `td_ref_sys` and `td_ref_tex` are compared with the `tk_` call in each
  context.
- `td_ref_ssy` is called before the first task.
- For `td_ref_tsk`, the fields of `tk_ref_tsk` in a task that is dormant, ready,
  running and waiting. Also the start address, the stack size and the end of the
  stack of a task that was made with a buffer of known address.
- On the target an alarm handler calls `td_ref_tsk`, `td_ref_mtx` and
  `td_ref_sys`, where `tk_ref_mtx` gives `E_CTX`.

#### `td_lst_tsk` and the other list checks

Source and tests: `kernel/task.c`, `semaphore.c`, `event_flag.c`, `mailbox.c`,
`mutex.c`, `message_buffer.c`, `fixed_memory_pool.c`, `variable_memory_pool.c`,
`cyclic.c`, `alarm.c`, `subsystem.c`, `include/tk/dbgspt.h`,
`test/host/test_dbgspt_list.c`, `test/public_declarations/consumer.c`.

For each kind:

- The IDs of the objects that exist, in ascending order, after objects are made
  and one is deleted.
- A full table.
- A list that is too short: the first IDs, and the count of all.
- A NULL list.
- A call from a task, from an ISR and with interrupts disabled, which changes
  nothing.

## Interrupt controller profile

On a board with a PLIC:

| Profile item              | State | Calls or reason                                                                                        |
| ------------------------- | ----- | ------------------------------------------------------------------------------------------------------ |
| `TK_SUPPORT_INTCTRL`      | TRUE  | Has declarations and definitions for `EnableInt`, `DisableInt`, `CheckInt`, `ClearInt` and `EndOfInt`. |
| `TK_SUPPORT_CTRLINTLEVEL` | TRUE  | Has declarations and definitions for `SetCtrlIntLevel` and `GetCtrlIntLevel`.                          |
| `TK_SUPPORT_CPUINTLEVEL`  | FALSE | The CPU of the target has no interrupt mask level.                                                     |
| `TK_SUPPORT_INTMODE`      | FALSE | The PLIC has no interrupt mode to set.                                                                 |

Three of the calls work on one source or claim:

- `CheckInt`, the pending query, observes one bit.
- `ClearInt` isolates one source for a single claim and completes only its
  temporary claim. It preserves other pending requests and existing handler
  contexts.
- `EndOfInt` completes the newest matching active handler claim once.

The [interrupt guide](interrupts.md) defines these contracts and the
[ClearInt record](../developer/notes/clearint-validation.md) gives the checks.
The specification defines these APIs in its
[SM interrupt chapter](https://tron-forum.github.io/mtk3_spec_jp/interrupt_management_functions_sm.html).

On the Raspberry Pi Pico 2 W (interrupt controller Xh3irq) `TK_SUPPORT_INTCTRL`
and `TK_SUPPORT_CTRLINTLEVEL` are TRUE too. `SetCtrlIntLevel` and
`GetCtrlIntLevel` use the field `PREEMPT` of `MEICONTEXT`, and are checked on a
model of the controller but not on the board. Two of the other calls do less
there than the specification says, because the controller has no such operation:

- `ClearInt` "clears the interrupt if it is raised". On Xh3irq it clears only a
  request that software made. The request of a device is a level that the
  controller passes on, so it lasts until the device takes it back.
- `EndOfInt` "issues EOI". Xh3irq has no EOI, so the call does nothing. The kernel
  provides it because a handler has nothing left to do there: a driver that calls
  it at the end of its handler, as the specification describes, works unchanged.

`test/host/test_xh3irq.c` and `qemu-xh3irq` check `CheckInt`, `ClearInt` and
`EndOfInt` on a model of the controller. An earlier suite of `qemu-xh3irq`, from
before handlers could nest, has also passed on the board with these three calls.
See [Interrupts on Xh3irq](interrupts.md#interrupts-on-xh3irq).

## Physical timer profile

`TK_SUPPORT_PTIMER` is TRUE on a board that has a hardware timer to spare and an
interrupt controller that the kernel supports. `TK_MAX_PTIMER` is then the number
of timers: 1 on `qemu-virt` and 4 on `pico2w`, unless the
[settings](behavior/physical-timers.md#settings) of the application lower it. On
any other board, and with a number of 0, they are FALSE and 0, and the five
functions are declared but not defined.

The specification builds the functions on the hardware timers that the system
timer leaves unused, and says that their number depends on the implementation.
The reference implementation also enables them only for a CPU that has a timer to
spare.

The hardware of both boards counts without end and compares the time with an
alarm, so the kernel calculates the count that the specification describes, from
0 to the limit. [Physical timers](behavior/physical-timers.md) gives the rules.

### Why the kernel does not emulate a physical timer

A physical timer could be emulated on the one comparator of the machine timer,
by setting it to the earlier of the next tick and the next physical timer
deadline. The kernel does not do this for a board without a spare timer, for two
reasons:

- The handlers would run in the timer interrupt with the tick. The specification
  provides the functions for timer intervals finer than the tick without more
  kernel interrupts, and an emulation could not give that.
- The emulation would change the timer interrupt that every timed wait uses.

## Common public declarations

The generated `<tk/typedef.h>` publishes these types and macros. They are
available through it and through the public umbrella header `<tk/tkernel.h>`.
The declarations follow the
[common specification](https://tron-forum.github.io/mtk3_spec_jp/common_utk.html).

| Name                | Declaration                                                                                                                              |
| ------------------- | ---------------------------------------------------------------------------------------------------------------------------------------- |
| `SYSTIM`            | A millisecond system-time structure: signed 32-bit `W hi` at offset 0 and unsigned 32-bit `UW lo` at offset 4. Its RV32 size is 8 bytes. |
| `TMO_U`, `SYSTIM_U` | Signed 64-bit counts of microseconds.                                                                                                    |
| `RELTIM_U`          | An unsigned 64-bit count of microseconds.                                                                                                |
| `LOCAL`             | `static`, for internal definitions.                                                                                                      |
| `EXPORT`            | An empty replacement, for external definitions.                                                                                          |
| `IMPORT`            | `extern`, for external references.                                                                                                       |

The [time-management entries](#time-management) cover the interfaces that use
`SYSTIM`.

### Checks of the declarations

- The checks in `test/public_declarations/` compile the field layout and
  signedness and link two translation units to check local and external symbols.
- They cover direct and umbrella includes, with `CONST` enabled and disabled.
- The host executables run the value checks. RV32 CTests build the executables
  to verify target compilation and final linking.
- Clang C++17 consumers also compiled and linked with the C kernel in both
  `CONST` modes.

## Differences

### `tk_ref_mbf` with an empty ring and a waiting sender

When the ring (the message queue of the buffer) is empty and a sender is
waiting, `tk_ref_mbf` reports the size of the message that the next receive can
take directly. The specification describes `msgsz` as 0 when the message queue
is empty. The implementation's contract covers zero-capacity buffers and
messages too large to enter the ring.

See [message buffer state](behavior/message-buffers.md#message-buffer-state) and
[tk_ref_mbf in the
specification](https://tron-forum.github.io/mtk3_spec_jp/extended_synchronization_and_communication_functions.html#tk_ref_mbf).

### Start of a task exception handler

A task exception handler starts when the kernel dispatches the task, also inside
a system call that the task made. For example, it starts:

- in the tail of a wait call whose wait has ended
- in `tk_ras_tex` when a task raises a code on itself
- in `tk_end_tex(TRUE)` when codes are pending
- in any call during which another task preempted the caller and raised a code
  for it

The handler runs before the call returns. A wait call still returns why its wait
ended, though the handler made a wait of its own. A task that makes a call with
interrupts disabled gets the handler when it enables them, after the call has
returned.

The specification starts a handler only while the task runs in the task portion,
and after the return to it when the code arrived earlier. Its
[System states chapter](https://tron-forum.github.io/mtk3_spec_jp/system_states.html)
counts a system call in progress as a transient state outside the task portion.

See [kernel behavior](behavior/task-exceptions.md) and [the task exception
handling
chapter](https://tron-forum.github.io/mtk3_spec_jp/task_exception_handling_functions.html).

### Subsystem functions that the kernel never calls

The kernel never calls the extended SVC handler `svchdr` or the break function
`breakfn` of a subsystem. The specification makes the kernel call both
functions. Only the event function is called, by `tk_evt_ssy`.

`tk_def_ssy` keeps both addresses in the table. But the kernel has no extended
SVC entry through which a task could call a subsystem, and no call of the kernel
breaks a task that executes inside one.

The specification describes a subsystem as an extended SVC handler that takes
the requests of applications directly, together with a break function and an
event function. So without the handler the kernel does not claim the subsystem
management functions:

- `TK_SUPPORT_SUBSYSTEM` is false.
- `TK_SUPPORT_SSYEVENT`, which the service profile list combines with
  `TK_SUPPORT_SUBSYSTEM` for `tk_evt_ssy`, is false too, as in the
  specification's own profile example.
- `tk_def_ssy`, `tk_ref_ssy` and `tk_evt_ssy` stay declared and work, outside
  the service profile.

See [kernel behavior](behavior/subsystems.md) and [the subsystem management
chapter](https://tron-forum.github.io/mtk3_spec_jp/subsystem_management_functions.html).

### `tk_def_int` and `tk_ret_int` on a board without an interrupt controller

On a board without an interrupt controller the kernel does not provide
`tk_def_int` and `tk_ret_int`. The specification makes `tk_def_int` available on
every system. For `tk_ret_int` it is not consistent: its list of APIs says the
same, but the chapter on interrupt management supports the call only where
`TK_SUPPORT_ASM` is true.

`TK_SUPPORT_ASM` is true on such a board too, although `tk_ret_int` and `TA_ASM`
interrupt handlers are missing. The item also covers `TA_ASM` tasks, cyclic
handlers and alarm handlers, which work there. No service profile macro tells an
application whether the two calls are available. The
[table of calls per board](interrupts.md#boards-without-a-plic) does.

An application that uses a call that its board does not have does not link,
instead of defining a handler that never runs.

See [Boards without a PLIC](interrupts.md#boards-without-a-plic) and [the
interrupt management
chapter](https://tron-forum.github.io/mtk3_spec_jp/interrupt_management_functions_os.html).
The API list is in [the list of APIs and service
profiles](https://tron-forum.github.io/mtk3_spec_jp/list_of_api_and_service_profiles.html).

## Related rules that the kernel follows

These rules are close to the differences above, but the kernel implements them.

### Task exceptions and device requests

For a task in a device driver's `execfn` or `waitfn`, an enabled task exception
sets the abort flag of its active request and calls the driver's `abortfn` in
the issuing task's quasi-task portion. A wait for several requests passes the
whole list without setting its abort flags. The task exception handler starts
after the driver function returns.

This implements the device-management abort rule. The separate extended-SVC
`breakfn` rule for subsystems remains unimplemented (see
[the difference above](#subsystem-functions-that-the-kernel-never-calls)).

See [kernel behavior](behavior/devices.md#device-io) and
[the device management chapter](https://tron-forum.github.io/mtk3_spec_jp/device_management_functions.html).

### `TK_SUPPORT_LOWPOWER` and `tk_sus_dev`

`TK_SUPPORT_LOWPOWER` is TRUE. The specification also ties it to `tk_sus_dev`,
and the kernel provides that call.

See [kernel behavior](behavior/cache-and-power.md#power-saving) and
[the power management chapter](https://tron-forum.github.io/mtk3_spec_jp/power_management_functions.html).

## Defined choices

The specification leaves some behavior to the implementation, and the review
found the kernel's choices permitted.
[Implementation choices permitted by the specification](spec-conformance-choices.md)
gives each choice with its basis in the specification.

| Area                                                                                               | Calls and topics                                                                                   |
| -------------------------------------------------------------------------------------------------- | -------------------------------------------------------------------------------------------------- |
| [Tasks and task synchronization](spec-conformance-choices.md#tasks-and-task-synchronization)       | Protection levels, calls from an ISR, the idle task, banned waits, task events and task exceptions |
| [Task registers](spec-conformance-choices.md#task-registers)                                       | The contents of the packets and the refusals                                                       |
| [Synchronization and communication](spec-conformance-choices.md#synchronization-and-communication) | Semaphores, message buffers, and the calls that delete or refer to an object                       |
| [Mutexes](spec-conformance-choices.md#mutexes)                                                     | Contexts and the order of tasks after a change of priority                                         |
| [Memory pools](spec-conformance-choices.md#memory-pools)                                           | Contexts, sizes and addresses, and the choice of a block                                           |
| [Time management](spec-conformance-choices.md#time-management)                                     | System time, cyclic and alarm handlers, and the microsecond calls                                  |
| [System state management](spec-conformance-choices.md#system-state-management)                     | System state, version, dispatch, power and configuration information                               |
| [Subsystem management](spec-conformance-choices.md#subsystem-management)                           | Limits, contexts and event functions                                                               |
| [Fast locks](spec-conformance-choices.md#fast-locks)                                               | Locks and multi-locks                                                                              |
| [System memory allocation](spec-conformance-choices.md#system-memory-allocation)                   | `Kmalloc`, `Kcalloc`, `Krealloc` and `Kfree`                                                       |
| [Object names](spec-conformance-choices.md#object-names)                                           | `SetOBJNAME`                                                                                       |
| [Devices](spec-conformance-choices.md#devices)                                                     | Registration, information, and input and output                                                    |
| [Interrupts and I/O](spec-conformance-choices.md#interrupts-and-io)                                | Interrupt calls, levels, the memory cache, micro waits, physical timers and 64-bit accesses        |
| [Debugger support](spec-conformance-choices.md#debugger-support)                                   | The `td_` calls                                                                                    |
| [General rules](spec-conformance-choices.md#general-rules)                                         | Parameter packets and unsupported features                                                         |

## Evidence gaps

### Interrupt nesting beyond two levels

Target evidence covers external interrupts nested three to seven levels deep on
QEMU `virt`, with the two software-raised sources alternating (see the
[deep nesting record](../developer/notes/deep-interrupt-nesting-validation.md)).

These cases remain outside the evidence:

- Chains with more than two distinct active sources.
- The stack use of handlers other than the tested ones.

### Real devices and more than one hart

The evidence collected here does not cover bus behavior on a real device or
operation with more than one hart. For the physical timers on `TIMER1` of the
Raspberry Pi Pico 2 W there is one run of one build on the board, which
[did not check everything](../developer/notes/pico2w-bringup.md#result-of-the-physical-timers).

### A zero delay in the reference implementation

`tk_dly_tsk(0)` returns at once and does not give the processor to the ready
tasks of the same priority. The specification leaves this detail to the
reference implementation, the TRON Forum's `mtkernel_3` source. The kernel takes
it that the reference implementation waits only for a positive delay and returns
at once for zero. That was not checked against the reference implementation's
source.

## Reproducing the checks

Install the tools listed in the [README](../../README.md) and work in a clean,
disposable checkout. The [testing guide](../developer/testing.md) explains the
presets and test commands in more detail.

### Run the tests

1. Build and run the PC unit tests:

   ```shell
   cmake --preset host
   cmake --build --preset host
   ctest --preset host
   ```

2. Build the `debug` preset and run all of its CTests:

   ```shell
   cmake --preset debug
   cmake --build --preset debug
   ctest --test-dir build/debug --output-on-failure --no-tests=error
   ```

3. For focused target checks, run only the suites the inventory names. Pass
   `ctest -R` a regular expression that matches their CTest names
   (`qemu-<name>`).

The inventory names these suites:

- Tasks: `task-create`, `task-restart`, `task-timer`, `wakeup-context`,
  `task-context`, `wait-context`, `task-priority`, `task-terminate`,
  `task-suspend`, `wait-disable`, `task-event`, `task-exception`, `regops`
- Objects: `semaphore`, `semaphore-wait-release`, `event-flag`, `mailbox`,
  `message-buffer`, `mbf-cost`, `mutex`, `mutex-cost`, `fixed-memory-pool`,
  `variable-memory-pool`, `fastlock`, `kmalloc`
- Time: `system-time`, `cyclic`, `alarm`, `usec`, `timer-switch`, `micro-wait`,
  `ptimer`
- System: `interrupt`, `interrupt-state`, `int-level`, `system-state`,
  `subsystem`, `sysconf`, `power`, `cache`
- Devices: `device`, `deviceio`

With the default instruction-count clock, each suite also has a
`qemu-<name>-hostclock` test, which the same expression matches. The exceptions
are `mbf-cost` and `mutex-cost`, which count instructions, and `ptimer`, whose
hardware is exact only on the guest clock.

### Compile the consumer snippets

These snippets check that a consumer written to the service profile compiles. The
first is a driver that chooses the form of `EnableInt` by the profile. It asks for
`TK_SUPPORT_INTCTRL` first, because `TK_HAS_ENAINTLEVEL` tells the form only where
that macro is true:

```c
#include <tk/tkernel.h>
void driver_enable(void) {
#if !TK_SUPPORT_INTCTRL
#error "this driver needs the interrupt controller calls"
#elif TK_HAS_ENAINTLEVEL
  EnableInt(10, 1);
#else
  EnableInt(10);
#endif
}
```

On a board without an interrupt controller both macros are false, so the first
snippet stops with its own message there.

The other one checks that the profile enables a time representation, as the
[service-profile
definitions](https://tron-forum.github.io/mtk3_spec_jp/service_profile_definitions.html)
require:

```c
#include <tk/tkernel.h>
_Static_assert(TK_SUPPORT_UTC || TK_SUPPORT_TRONTIME,
               "one time representation must be enabled");
```

To compile one:

1. Configure the `debug` preset.
2. Save the snippet as `consumer.c`.
3. Run this command from the repository root:

   ```shell
   clang --target=riscv32-unknown-none-elf -march=rv32imac -mabi=ilp32 -ffreestanding -nostdinc -Iinclude -Iboards/qemu-virt -Ibuild/debug/include -fsyntax-only consumer.c
   ```

`-Iboards/qemu-virt` finds the header of the board, `tsukumo_board.h`, and
`-Ibuild/debug/include` finds the generated `tk/typedef.h`. Both snippets
compile.

### Recorded environment

The recorded runs used Windows x64, clang 21.1.8, CMake 4.3.1-msvc1, Unity 2.6.1
and a QEMU 9.2.50 development build.
