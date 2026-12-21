# Specification conformance review of the implemented API

This review compares the 174 APIs that tsukumo-core implements with the official
Japanese
[μT-Kernel 3.0 specification Ver.3.00.01](https://tron-forum.github.io/mtk3_spec_jp/index.html).
Read it to learn what the kernel conforms to today, where it still differs,
which choices it makes where the specification allows one, and how to repeat
the checks. [API support status](API_Support_Status.md) lists which APIs exist
at all, and the [review history](spec-conformance-history.md) tells how the
differences found so far were fixed.

## Scope

The review covers this configuration:

- RV32 `rv32imac`/`ilp32` on a single hart (one RISC-V hardware thread).
- The service profile in `include/sys/profile.h`.
- The 174 entries checked in [API support status](API_Support_Status.md)
  (all provided APIs), cross-checked against their public declarations and
  their definitions.
  Findings about the shared declarations and the service profile apply to all
  of them.

The specification also defines APIs, among them calls that are available in
every profile, that the kernel does not implement.
[API support status](API_Support_Status.md) shows them as missing; this
review covers only the implemented subset and the contracts it shares
([API and profile availability](https://tron-forum.github.io/mtk3_spec_jp/list_of_api_and_service_profiles.html)).

The initial review was made on 2026-11-08 (JST). Follow-ups on 2026-11-09
covered `EI`, and follow-ups on 2026-11-10 covered task exit, wait release,
the zero delay and the interrupt profile. Follow-ups on 2026-11-11 covered
the common public declarations and the time representation. A 2026-11-15
follow-up covers `CheckInt` and `EndOfInt`. A 2026-11-17 follow-up covers
`ClearInt`. The findings rest
on source inspection, compile probes and target observations recorded here; the
[evidence gaps](#evidence-gaps) list what still needs evidence.

## Assessment labels

Each entry in the [API inventory](#api-inventory) carries one or more of these
labels:

| Label | Meaning |
| --- | --- |
| Checked | The listed contracts agree with the inspected source and with the checks available in this configuration. |
| Difference | A specific discrepancy with the specification was reproduced. |
| Defined choice | The specification permits the choice the implementation makes. |
| Evidence gap | The listed requirement needs further verification. |

"Checked (Difference corrected *date*)" means that the review reproduced a
difference, the kernel was fixed on that date, and the entry now passes. The
[review history](spec-conformance-history.md) describes each fix.

## Current state

- All 160 entries in scope were reviewed. `tk_ref_mbf` has a documented
  difference for an empty message queue with a waiting sender, the task
  exception calls have one for where a handler starts, and the subsystem calls
  have one for the functions that the kernel never calls. The microsecond wait
  calls have one for the longest time limit, and the device I/O calls have one
  for the task exceptions.
- Eight differences that the review found are corrected. `EI` did not restore a
  saved disabled state (fixed 2026-11-09). On 2026-11-10 the kernel was fixed
  so that an ended task can no longer resume its old run, an ISR can release
  the task it interrupted, `tk_dly_tsk(0)` no longer yields, and the interrupt
  profile flags announce the implemented `EnableInt` and `DisableInt` forms.
  On 2026-11-11 the generated
  public header gained `SYSTIM`, `LOCAL`, `EXPORT` and `IMPORT`, and the kernel
  gained `tk_set_utc` and `tk_get_utc` with `TK_SUPPORT_UTC` true. On 2026-11-15
  the kernel added `CheckInt` for PLIC pending snapshots and `EndOfInt` for
  explicit completion coordinated with automatic exits. On 2026-11-17 the
  kernel added `ClearInt` to discard one selected pending request. On
  2026-11-20 the kernel started turning interrupts off when a `TA_HLNG`
  handler returns with them on, which the specification allows.
- The [interrupt profile](#interrupt-controller-profile) now provides all five
  calls associated with `TK_SUPPORT_INTCTRL`.
- Assembly task and external-interrupt entries use the documented
  [RV32 assembly contract](assembly-entry.md). The remaining evidence gaps
  concern three or more
  distinct active sources, handler stack use outside
  the measured fixture, real hardware and more than one hart. The
  [deep nesting record](../developer/notes/deep-interrupt-nesting-validation.md)
  covers three-to-seven-level alternating-source chains.
- The latest full run, on 2026-11-29, passed 168 PC unit tests, the three
  public-declaration checks of the `host` preset and all 126 RV32 CTests in
  each of the six presets. The
  [test history](spec-conformance-history.md#test-runs-by-date) records this
  and the earlier results, and the
  [assembly-entry validation record](../developer/notes/assembly-entry-validation.md)
  keeps the isolated fault experiments and restoration checks.

## Terms used in this review

| Term | Meaning |
| --- | --- |
| Specification | The official μT-Kernel 3.0 specification Ver.3.00.01, in Japanese. The section links in this review point into it. |
| Reference implementation | The TRON Forum's reference implementation of μT-Kernel 3.0: the [`mtkernel_3`](https://github.com/tron-forum/mtkernel_3) source released with the specification. The specification delegates detailed behavior to it ([reference-code role](https://tron-forum.github.io/mtk3_spec_jp/reference_code_of_utk.html)). |
| Task-independent portion, ISR, MIE, PLIC, TCB | As defined in [Kernel behavior](behavior.md#terms-used-on-this-page). This review calls the task-independent portion an ISR. |
| `DI`, `EI`, `isDI` | Macros in `include/sys/interrupt.h`. `DI(intsts)` clears MIE and saves its previous state in the caller's variable `intsts`. `EI(intsts)` restores that state, and `EI(0)` sets MIE. `isDI(intsts)` tells whether the saved state was disabled. |
| Service profile | The macros in `include/sys/profile.h` that tell application code which optional features the kernel provides. `TK_SUPPORT_*` flags announce a feature (for example `TK_SUPPORT_INTCTRL`, interrupt-controller management) and `TK_HAS_*` flags a variant (for example `TK_HAS_ENAINTLEVEL`, an `EnableInt` that takes a level). |
| DORMANT | The specification's task state between creation (or `tk_ext_tsk`) and `tk_sta_tsk` (`TTS_DMT` in the source). |
| PC unit test | A test case in `test/host/`, written with the Unity C test framework. The `host` preset builds it for the PC with AddressSanitizer and UBSan. It runs the kernel sources on a fake machine (`test/host/fakes.h`) that cannot switch stacks, so it checks kernel state and queues but not the values a woken task returns. The [testing guide](../developer/testing.md) explains how to run these tests. |
| QEMU suite | A test program from `test/suites/` that runs the kernel on QEMU's RV32 `virt` machine. Suite `task-create` comes from `test/suites/task_create.c` and runs as the CTest `qemu-task-create`; the other names follow the same pattern. `task-context` stands for the fifteen `task-context-<case>` suites built from `test/suites/task_context.c`. |
| Instruction-count clock, host clock | The two clocks QEMU runs the suites on, explained in [Guest clock and host-clock runs](../developer/testing.md#guest-clock-and-host-clock-runs). "Both clocks" means both runs. |
| Preset | A configuration in `CMakePresets.json`. `debug` (`-O0`), `relwithdebinfo` (`-O2`) and `minsizerel` (`-Os`) build for RV32, and each has an `-lto` twin with link-time optimization. `host` builds the PC unit tests. Preset `<p>` builds in `build/<p>`. |
| Probe | A short program written for the review, in addition to the committed tests, to observe one behavior. |

## API inventory

Each row names the implementation file, the PC unit test files, and the QEMU
suites that provide the evidence, then lists the requirements checked for the
entry. The PC unit tests show state and queues. The QEMU suites supply the rest:
the values a blocked call returns, register restoration, trap entry, and
dispatch that waits for the trap exit.

### Tasks and task synchronization

The requirements come from the
[task-management chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_os_functions.html),
the [task-synchronization chapter](https://tron-forum.github.io/mtk3_spec_jp/task_dependent_synchronization_functions.html)
and the [scheduling rules](https://tron-forum.github.io/mtk3_spec_jp/task_states_and_scheduling_rules.html).

| Entry | Assessment | Source and checked evidence |
| --- | --- | --- |
| `tk_cre_tsk` | Checked / Defined choice | `kernel/task.c`, `test/host/test_task.c`, `task-create`. Allocation, ID and priority ranges, stack bounds and alignment, attributes, exhaustion, and that a refused call leaves the kernel unchanged. See the protection-level [defined choice](#defined-choices) and [assembly entry contract](assembly-entry.md). |
| `tk_sta_tsk` | Checked | `kernel/task.c`, `task-restart`. Starts only a DORMANT task, rebuilds the argument and the initial frame, clears queued wakeup requests, inserts at the tail of the ready queue, and refuses an active task. |
| `tk_ext_tsk` | Checked (Difference corrected 2026-11-10) / Defined choice | `kernel/task.c`, `task-restart`, `task-context`, `interrupt`. Moves the task to DORMANT, removes it from its queue, unlocks every mutex it holds, switches away and discards the ending context, and does not return from an invalid context. The race in which an ended task could resume its old run is fixed ([history](spec-conformance-history.md#an-ended-task-could-resume-its-old-run)). |
| `tk_exd_tsk` | Checked (Difference corrected 2026-11-10) / Defined choice | `kernel/task.c`, `task-restart`, `task-context`, `interrupt`. Deletes the task, unlocks every mutex it holds, returns its TCB to the free list for reuse, switches away and discards the ending context, and does not return from an invalid context. The same race with a task created in the freed TCB is fixed ([history](spec-conformance-history.md#an-ended-task-could-resume-its-old-run)). |
| `tk_del_tsk` | Checked / Defined choice | `kernel/task.c`, `test/host/test_task_terminate.c`, `task-terminate`. The order of the `E_ID`, `E_CTX`, `E_NOEXS` and `E_OBJ` checks, with nothing changed by a refusal; `TSK_SELF` in each context; that only a dormant task is deleted, also one that ended by `tk_ext_tsk` or `tk_ter_tsk`; and that `tk_cre_tsk` uses its table entry and stack again. A call from an ISR is a [defined choice](#defined-choices). |
| `tk_ter_tsk` | Checked / Defined choice | `kernel/task.c`, `test/host/test_task_terminate.c`, `task-terminate`. The same order of checks, with the calling task and a dormant task refused; a ready, preempted or waiting task, in each of the ten kinds of wait with and without a time limit, becomes dormant at the priority of `tk_cre_tsk`, leaves every queue and the timer, and starts again at its entry; the semaphore waiters, the message buffer senders and the waiters of a variable-size memory pool that its wait held back go on; the mutexes it holds go to their waiters, which can run before the call returns; the task chosen for a switch that is still pending does not run; the units of a semaphore that it took stay taken. A call from an ISR is a [defined choice](#defined-choices). |
| `tk_dly_tsk` | Checked (Difference corrected 2026-11-10) | `kernel/timer.c`, `test/host/test_timeout_ticks.c`, `test/host/test_wait_context.c`, `test/host/test_wait_disable.c`, `task-timer`, `wait-context`, `wait-disable`. The full unsigned `RELTIM` range, release causes, elapsed ticks, and `E_CTX` where the call cannot wait. A zero delay returns `E_OK` and changes nothing ([history](spec-conformance-history.md#a-zero-delay-yielded-the-processor)). A task that banned `TTW_DLY` gets `E_DISWAI`, also for a zero delay, and a delay that `tk_dis_wai` ends returns it. |
| `tk_slp_tsk` | Checked | `kernel/timer.c`, `test/host/test_wait.c`, `test/host/test_wait_disable.c`, `task-timer`, `wait-context`, `wait-disable`. A queued wakeup request is used up instead of sleeping; polling, finite and endless waits; timeout and release causes; refusal where the call cannot wait. A task that banned `TTW_SLP` gets `E_DISWAI`, also when a wakeup request is queued, which then stays, and a sleep that `tk_dis_wai` ends returns it. |
| `tk_rel_wai` | Checked (Difference corrected 2026-11-10) | `kernel/task.c`, `test/host/test_wait.c`, `semaphore-wait-release`. State errors, unlinking from the timer and the object queue, `E_RLWAI`, queued wakeup requests kept, and ready-queue scheduling. An ISR can release the task it interrupted once that task is waiting ([history](spec-conformance-history.md#an-isr-could-not-release-the-task-it-interrupted)). |
| `tk_wup_tsk` | Checked | `kernel/task.c`, `test/host/test_task.c`, `task-timer`, `wakeup-context`. Refuses the calling task itself, accepts a request from an ISR for the task it interrupted, releases only a `tk_slp_tsk` wait, and checks the queued-request limit (`TK_WAKEUP_MAXCNT`), overflow and scheduling. |
| `tk_can_wup` | Checked / Defined choice | `kernel/task.c`, `test/host/test_task.c`, `test/host/test_object_id.c`, `task-timer`. The order of the `E_ID`, `E_CTX`, `E_NOEXS` and `E_OBJ` checks, with nothing changed by a refusal; `TSK_SELF` in each context; the count that it returns and clears for a ready, running, waiting and suspended task; the room that this gives `tk_wup_tsk` again, and that the next `tk_slp_tsk` waits. A call from an ISR is a [defined choice](#defined-choices). |
| `tk_sus_tsk` | Checked | `kernel/task.c`, `test/host/test_task_suspend.c`, `test/host/test_object_id.c`, `test/host/test_task_terminate.c`, `test/host/test_task_priority.c`, `test/host/test_mutex.c`, `task-suspend`, `system-state`. The order of the `E_ID`, `E_NOEXS`, `E_OBJ`, `E_CTX` and `E_QOVR` checks, with nothing changed by a refusal; `TSK_SELF` in each context; the calling task and a dormant task refused; the limit of 4095 requests; a ready task, and the running task that an ISR interrupted, stop and leave their ready queue; a task that waits keeps its wait, its queues and its time limit (WAITING-SUSPENDED), and when the wait ends, for any cause, it is suspended and not ready. A handler that names the running task while dispatch is disabled gets the `E_CTX` that the specification gives for it, because the switch away from that task could not be made. |
| `tk_rsm_tsk` | Checked / Defined choice | `kernel/task.c`, `test/host/test_task_suspend.c`, `test/host/test_object_id.c`, `task-suspend`. The order of the `E_ID`, `E_CTX`, `E_NOEXS` and `E_OBJ` checks, with nothing changed by a refusal; `TSK_SELF` in each context; one request undone at a time; the task goes to the end of the ready queue of its priority, and runs before the call returns when it outranks the caller; a task that waits and is suspended waits again, and a task that is not suspended is refused. A call from an ISR is a [defined choice](#defined-choices). |
| `tk_frsm_tsk` | Checked / Defined choice | As `tk_rsm_tsk`, with every request undone at once. |
| `tk_dis_wai` | Checked / Defined choice | `kernel/task.c`, `test/host/test_wait_disable.c`, `wait-disable`. The order of the `E_ID`, `E_PAR`, `E_CTX` and `E_NOEXS` checks, with nothing changed by a refusal; each wait factor and `TTX_SVC` accepted alone and together, and every other bit refused; `TSK_SELF` in each context; the factors that add up until `tk_ena_wai`; the value returned for a task that does not wait, that waits for a banned factor and that waits for another one, and 0 for a task that the call released; the end of the wait, with `E_DISWAI`, of a task that waits in each of the eleven wait calls (the value each call returns, and no write to the flag pattern or the message pointer, on QEMU), with the switch to a released task that outranks the caller, with the semaphore waiters, the message buffer senders, the waiters of a variable-size memory pool and the mutex holder that its wait held back served, and with a task that is also suspended becoming `TTS_SUS`; a wait for another factor or for an object made with `TA_NODISWAI` goes on; `tk_ext_tsk` and `tk_ter_tsk` take the factors away, `tk_cre_tsk` gives none, and the factors set for a dormant task are there when `tk_sta_tsk` starts it. A call from an ISR, the accepted bits and the use of `TTX_SVC` are [defined choices](#defined-choices). |
| `tk_ena_wai` | Checked / Defined choice | `kernel/task.c`, `test/host/test_wait_disable.c`. The order of the `E_ID`, `E_CTX` and `E_NOEXS` checks and the contexts of `tk_dis_wai`, with nothing changed by a refusal; every factor is lifted at once, and `tk_ref_tsk` then reports 0 in `waitmask`. A call from an ISR is a [defined choice](#defined-choices). |
| `tk_sig_tev` | Checked / Defined choice | `kernel/task_event.c`, `test/host/test_task_event.c`, `task-event`. The order of the `E_ID`, `E_PAR`, `E_NOEXS` and `E_OBJ` checks, with nothing changed by a refusal; `TSK_SELF` in each context; the call from a task, with interrupts disabled and from an ISR (on QEMU, from an alarm handler); that each event is its own bit and stays set however often it is sent; that a task that waits for the event ends its wait, and a task that waits for other events or for another factor does not; the switch only to a task that outranks the running one, made after the handler when an ISR sends the event; a released task that was suspended stays suspended; and that `tk_sta_tsk` clears the events. The order of the checks is a [defined choice](#defined-choices). |
| `tk_wai_tev` | Checked / Defined choice | `kernel/task_event.c`, `test/host/test_task_event.c`, `test/host/test_wait_context.c`, `test/host/test_wait_disable.c`, `task-event`, `wait-context`, `wait-disable`. The `E_PAR` of a `waiptn` of 0, of a bit above bit 7 and of a `tmout` below `TMO_FEVR`, and the `E_CTX` of a call that cannot wait, also when an event has occurred, with nothing changed by either refusal; the return without a wait when an awaited event has occurred, with the events as they were before the clear, those that are not awaited included, and the awaited ones cleared; `E_TMOUT` for `TMO_POL` and not before the time limit; the factors `TTW_EV1` to `TTW_EV8` of the awaited events and a `wid` of 0 in `tk_ref_tsk`; what a task that `tk_sig_tev` releases gets back (on QEMU), `E_RLWAI` after `tk_rel_wai` and `E_DISWAI` after `tk_dis_wai`, each leaving the events as they were; and `E_DISWAI` for a ban of any awaited event, also with `TMO_POL` and when an event has occurred. The `E_PAR` rules, the order of the checks and the ban of any awaited event are [defined choices](#defined-choices). |
| `tk_def_tex` | Checked / Defined choice | `kernel/task_exception.c`, `test/host/test_task_exception.c`, `task-exception`. The order of the `E_ID`, `E_RSATR`, `E_PAR`, `E_CTX`, `E_NOEXS` and `E_OBJ` checks in each context, with nothing changed by a refusal; `TSK_SELF` in each context; that a new handler, a replacement and a removal each disable every code and drop the raised ones; that a task made with `TA_RNG0` is refused, also for a removal, and one made with `TA_RNG1` to `TA_RNG3` is accepted; that a dormant task may be given a handler, which `tk_sta_tsk` leaves; and that `tk_ext_tsk` and `tk_ter_tsk` take the handler and the enabled codes away, and a task created in the entry of a deleted one has none. The accepted `texatr`, the call from an ISR and the entry routine of the handler are [defined choices](#defined-choices). |
| `tk_ena_tex` | Checked / Defined choice | `kernel/task_exception.c`, `test/host/test_task_exception.c`, `task-exception`. The order of the `E_ID`, `E_CTX` and `E_NOEXS` checks, with nothing changed by a refusal, and `E_NOEXS` for a task without a handler; `TSK_SELF` in each context; the codes added to those that are enabled, a pattern of 0 changing nothing, and the result in `tk_ref_tex` and in `texmask` of `tk_ref_tsk`; and a dormant task. A call from an ISR and the patterns that are accepted are [defined choices](#defined-choices). |
| `tk_dis_tex` | Checked / Defined choice | As `tk_ena_tex`, with the codes taken away. The raised codes that it disables are dropped for good: enabling them again does not bring them back. |
| `tk_ras_tex` | Checked / Difference / Defined choice | `kernel/task_exception.c`, `test/host/test_task_exception.c`, `task-exception`. The order of the `E_ID`, `E_PAR`, `E_CTX`, `E_NOEXS` (no such task), `E_OBJ` (dormant task) and `E_NOEXS` (no handler) checks in each context, with nothing changed by a refusal, and the `E_CTX` of an ISR, of interrupts or dispatch disabled and of a call before the first task; `TSK_SELF` in each context; that an enabled code becomes pending, a code that is not enabled is ignored with `E_OK`, a second raise of a pending code changes nothing and a code outside 0 to 31 is refused, none of which ends the sleep of a task (on QEMU); that code 0 is ignored while the handler of code 0 has not ended; and that a raise on the calling task asks for the handler to start, which runs before the call returns (on QEMU), and that a raise on a task that waits runs the handler after the wait has ended and before its call returns (on QEMU). That the handler starts before the call returns is a [difference](#differences). The `E_CTX` cases that the specification does not list and the order of the checks are [defined choices](#defined-choices). |
| `tk_end_tex` | Checked / Difference / Defined choice | `kernel/task_exception.c`, `test/host/test_task_exception.c`, `task-exception`. The `E_CTX` of an ISR, of a call before the first task, of a task where no handler has started or the last one has ended, and of the handler of code 0, in each context, with nothing changed by a refusal; the value, which is the pending code of the highest priority or 0; that `tk_end_tex(FALSE)` takes the code in and keeps the handler, and ends the handler when none is pending; that `tk_end_tex(TRUE)` ends the handler and starts the next one, also with dispatch disabled (on QEMU); that a handler that returns without the call has not ended and holds the other codes back (on QEMU); and the loop that the specification shows (on QEMU). That the next handler starts before the call returns is a [difference](#differences). The detection of `E_CTX` is a [defined choice](#defined-choices). |
| `tk_ref_tex` | Checked / Defined choice | `kernel/task_exception.c`, `test/host/test_task_exception.c`, `task-exception`. The order of the `E_ID`, `E_PAR`, `E_CTX` and `E_NOEXS` checks, with nothing written into the packet by a refusal; `TSK_SELF` in each context; `pendtex` and `texmask` after each of the other calls; and 0 in both for a task without a handler. A call from an ISR is a [defined choice](#defined-choices). |
| `tk_ref_tsk` | Checked / Defined choice | `kernel/task.c`, `test/host/test_task_ref.c`, `test/host/test_task_priority.c`, `test/host/test_task_event.c`, `test/host/test_task_exception.c`, `test/host/test_fixed_memory_pool.c`, `test/host/test_variable_memory_pool.c`, `test/host/test_wait_disable.c`, `task-priority`, `task-exception`. The order of the `E_ID`, `E_PAR` and `E_NOEXS` checks with nothing written on a refusal, the state, the wait factor and the object of every kind of wait, the current and the base priority, the queued wakeup requests, the requests of `tk_sus_tsk` in `suscnt`, the factors of `tk_dis_wai` in `waitmask`, `TTS_NODISWAI` for a task that waits for an object made with `TA_NODISWAI`, `TSK_SELF` in each context, and a call from a handler. `texmask` holds the task exceptions that are enabled, with 0 for a task without a handler, and `tskevent` holds the events that have occurred, with 0 for a dormant task. |
| `tk_chg_pri` | Checked | `kernel/task.c`, `test/host/test_task_priority.c`, `test/host/test_mutex.c`, `test/host/test_variable_memory_pool.c`, `task-priority`. The order of the `E_ID`, `E_PAR`, `E_CTX`, `E_NOEXS` and `E_ILUSE` checks, `TSK_SELF` and `TPRI_INI`, a change of a dormant task that the next start uses and that the end of the task undoes, the move to the end of the ready queue (with a peer, without one, and for the calling task), the order in the wait queues of the priority-ordered semaphores, event flags, mailboxes, message buffer sends and variable-size memory pools, with the sends and the blocks that this lets through, and the effect on a task that a mutex lifts. |

An additional PC queue check confirmed the order of equal-priority tasks
after a start or a wakeup. The QEMU suites cover the restart frames and the
values a task returns from a wait. Combinations with the SUSPENDED state are
checked with the suspension calls, `tk_sus_tsk`, `tk_rsm_tsk` and
`tk_frsm_tsk`, in the rows above.

### Task registers

The reference is the
[task-management chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_os_functions.html).
The service profile item is `TK_SUPPORT_REGOPS`.

| Entry | Assessment | Source and checked evidence |
| --- | --- | --- |
| `tk_get_reg`, `tk_set_reg` | Checked / Defined choice | `kernel/regops.c`, `include/tk/tkernel.h`, `test/host/test_regops.c`, `regops`. The registers of a ready, a waiting and a suspended task, those of the start of a task that has not run, the packets that are NULL, the order of the refusals (`E_CTX`, `E_ID`, `E_OBJ`, `E_NOEXS`, `E_OBJ` for a dormant task, `E_PAR`) with nothing changed, and on the target a task that starts at another pc with other arguments and one that wakes with the s2 it was given. The contents of the packets and the refusals of `tk_set_reg` are [defined choices](#defined-choices). |

`tk_get_cpr` and `tk_set_cpr` are not provided: the specification offers them
only where a coprocessor exists (`TK_SUPPORT_COP0` to `TK_SUPPORT_COP3`), and
the target (`rv32imac`) has none and no FPU, so `TK_SUPPORT_FPU` and
`TK_SUPPORT_COP0` to `TK_SUPPORT_COP3` stay FALSE and no floating-point
registers are in `T_REGS`. The reference implementation does not build them
either when its number of coprocessors is 0.

### Synchronization and communication

The normative contracts are in the
[synchronization and communication chapter](https://tron-forum.github.io/mtk3_spec_jp/synchronzation_and_communication_functions.html)
and the [extended synchronization and communication chapter](https://tron-forum.github.io/mtk3_spec_jp/extended_synchronization_and_communication_functions.html).

| Entry | Assessment | Source and checked evidence |
| --- | --- | --- |
| `tk_cre_sem` | Checked | `kernel/semaphore.c`, `test/host/test_semaphore.c`, `test/host/test_wait_disable.c`, `semaphore`. Attribute and count boundaries, `TA_NODISWAI` accepted, the profile maximum (`TK_SEMAPHORE_MAXCNT`), initialization and exhaustion. |
| `tk_wai_sem` | Checked / Defined choice | `kernel/semaphore.c`, `test/host/test_semaphore.c`, `test/host/test_wait_disable.c`, `semaphore`, `wait-disable`. The four attribute combinations (`TA_TFIFO` or `TA_TPRI`, with `TA_FIRST` or `TA_CNT`), polling, finite and endless waits, priorities, whether the count suffices, and cleanup. `E_DISWAI` for a banned `TTW_SEM`, also when the count suffices, and for a wait that `tk_dis_wai` ends (see `tk_dis_wai`). |
| `tk_sig_sem` | Checked | `kernel/semaphore.c`, `test/host/test_semaphore.c`, `semaphore`. Overflow detected before any effect, allocation to waiters, count updates and dispatch. |
| `tk_del_sem` | Checked | `kernel/semaphore.c`, `test/host/test_wait.c`, `semaphore-wait-release`. Waiters released with `E_DLT`, timer and queue cleanup, reuse and dispatch. |
| `tk_ref_sem` | Checked | `kernel/semaphore.c`, `test/host/test_semaphore.c`, `test/host/test_isr_context.c`, `semaphore`, `task-context-isr`. The order of the `E_ID`, `E_PAR` and `E_NOEXS` checks with nothing written on a refusal, `exinf`, the count as a wait and a signal change it, the first waiter under `TA_TFIFO` and `TA_TPRI` and its move when that task leaves, and a call before the first task and from an ISR. |
| `tk_cre_flg` | Checked | `kernel/event_flag.c`, `test/host/test_event_flag.c`, `test/host/test_wait_disable.c`, `event-flag`. Attributes (`TA_NODISWAI` accepted), initial pattern, allocation, and refusal of optional features. |
| `tk_wai_flg` | Checked | `kernel/event_flag.c`, `test/host/test_event_flag.c`, `test/host/test_wait_disable.c`, `event-flag`, `wait-disable`. AND and OR waits, the pattern returned before clearing, `TWF_CLR` and `TWF_BITCLR`, single and multiple waiters, order, timeout, and the pattern a resumed task receives. `E_DISWAI` for a banned `TTW_FLG`, also when the pattern is set and before the `E_OBJ` of a `TA_WSGL` flag, and for a wait that `tk_dis_wai` ends, with no write to the pattern (see `tk_dis_wai`). |
| `tk_set_flg` | Checked | `kernel/event_flag.c`, `test/host/test_event_flag.c`, `event-flag`. Pattern update, release in order, and clearing between waiters. |
| `tk_clr_flg` | Checked | `kernel/event_flag.c`, `test/host/test_event_flag.c`. Mask clearing, with waiters and scheduling left unchanged. |
| `tk_del_flg` | Checked | `kernel/event_flag.c`, `test/host/test_event_flag.c`, `test/host/test_wait.c`, `test/host/test_isr_context.c`, `event-flag`, `task-context-isr`. The order of the `E_ID` and `E_NOEXS` checks, the end of every wait with `E_DLT` (timer and queue cleanup), the switch to a released task that outranks the caller, reuse of the control block and its ID, interrupts left as found, and a call from an ISR. |
| `tk_ref_flg` | Checked | `kernel/event_flag.c`, `test/host/test_event_flag.c`, `test/host/test_isr_context.c`, `event-flag`, `task-context-isr`. The order of the `E_ID`, `E_PAR` and `E_NOEXS` checks with nothing written on a refusal, `exinf`, the pattern as `tk_set_flg`, `tk_clr_flg` and a clearing wait change it, the first waiter under `TA_TFIFO` and `TA_TPRI` and its move when that task leaves, and a call before the first task and from an ISR. |
| `tk_cre_mbx` | Checked | `kernel/mailbox.c`, `test/host/test_mailbox.c`, `test/host/test_wait_disable.c`, `mailbox`. Attributes (`TA_NODISWAI` accepted), packet initialization, allocation, and refusal of optional features. |
| `tk_del_mbx` | Checked | `kernel/mailbox.c`, `test/host/test_mailbox.c`, `mailbox`. Release of waiting receivers, queued messages returned to the application, reuse and dispatch. |
| `tk_snd_mbx` | Checked | `kernel/mailbox.c`, `test/host/test_mailbox.c`, `mailbox`. Direct delivery to a waiting receiver, FIFO and priority insertion, the positive priority range, and stable order for equal priorities. |
| `tk_rcv_mbx` | Checked | `kernel/mailbox.c`, `test/host/test_mailbox.c`, `test/host/test_wait_disable.c`, `mailbox`, `wait-disable`. Removal of the first message, polling, finite and endless waits, and the return paths for timeout, deletion and success. `E_DISWAI` for a banned `TTW_MBX`, also when a message is queued, and for a wait that `tk_dis_wai` ends, with no write to the message pointer (see `tk_dis_wai`). |
| `tk_ref_mbx` | Checked | `kernel/mailbox.c`, `test/host/test_mailbox.c`, `test/host/test_isr_context.c`, `mailbox`, `task-context-isr`. The order of the `E_ID`, `E_PAR` and `E_NOEXS` checks with nothing written on a refusal, `exinf`, the message that `tk_rcv_mbx` takes next (the oldest under `TA_MFIFO`, the first by priority under `TA_MPRI`), `pk_msg` NULL while a task waits, the first waiter, and a call before the first task and from an ISR. |
| `tk_cre_mbf` | Checked / Defined choice | `kernel/message_buffer.c`, `test/host/test_message_buffer.c`, `test/host/test_wait_disable.c`, `message-buffer`, `task-context-isr`. Caller-owned storage, attributes (`TA_NODISWAI` accepted), packet validation, zero capacity, simulated interrupt context, and exhaustion. |
| `tk_del_mbf` | Checked | `kernel/message_buffer.c`, `test/host/test_message_buffer.c`, `test/host/test_wait.c`, `message-buffer`, `task-context-isr`. ID validation, simulated interrupt context, object deletion, ID reuse, and the release of waiting receivers and senders with `E_DLT`. |
| `tk_snd_mbf` | Checked / Defined choice | `kernel/message_buffer.c`, `test/host/test_message_buffer.c`, `test/host/test_wait_context.c`, `test/host/test_wait.c`, `test/host/test_wait_disable.c`, `message-buffer`, `wait-context`, `wait-disable`, `task-context-isr`, `task-context-no-current-wait`, `mbf-cost`. Copy into the ring at every start position, the fit rule, `msgsz > maxmsz` after `E_NOEXS`, the context check, the copy straight to the first waiting receiver (also with a ring of size 0, a message larger than the ring, and `TMO_POL`), the send wait in FIFO or priority order, a send that goes at once only when it fits and would be first, the end of the wait by time-out, `tk_rel_wai` (also from an ISR) and deletion, and the messages of the senders behind a first sender that leaves sent while they fit (also from the timer interrupt and an ISR). `E_DISWAI` for a banned `TTW_SMBF`, also when the message fits or a receiver waits, and for a wait that `tk_dis_wai` ends, which sends the messages of the senders behind it (see `tk_dis_wai`). |
| `tk_rcv_mbf` | Checked / Defined choice | `kernel/message_buffer.c`, `test/host/test_message_buffer.c`, `test/host/test_wait_context.c`, `test/host/test_wait.c`, `test/host/test_wait_disable.c`, `message-buffer`, `wait-context`, `wait-disable`, `task-context-isr`, `task-context-no-current-wait`, `mbf-cost`. FIFO order across the end of the ring, the returned size, the bytes written, the context check, the FIFO receive wait under either attribute, and its end by time-out, `tk_rel_wai` (also from an ISR) and deletion, the messages of waiting senders sent into the ring in queue order up to the first that does not fit, and the message taken straight from the first sender when the ring is empty (also with a ring of size 0, a message larger than the ring, and `TMO_POL`). `E_DISWAI` for a banned `TTW_RMBF`, with nothing written to the buffer, also when a message is in the ring or a sender waits, and for a wait that `tk_dis_wai` ends (see `tk_dis_wai`). |
| `tk_ref_mbf` | Difference | `kernel/message_buffer.c`, `test/host/test_message_buffer.c`, `message-buffer`, `task-context-isr`. The order of the `E_ID`, `E_PAR`, `E_CTX` and `E_NOEXS` checks with nothing written on a refusal, `exinf` and `maxmsz`, the first receiver and the first sender (also under `TA_TPRI`), the size of the oldest message in the ring at every start and with all 4 bytes of the size split across the end of the ring, the size of the first sender's message when the ring is empty (a ring of size 0 and a message larger than the ring) followed by a `TMO_POL` receive of that size, the free bytes from empty to full, and a call with interrupts disabled or before the first task. |

Supplemental probes passed for a semaphore count of 32767, mailbox priority
`INT_MAX`, equal message priorities, event-flag bit 31 and the pattern
returned before clearing. RV32 size and member-order assertions passed for the
packets `T_CSEM`, `T_CFLG`, `T_CMBX`, `T_MSG` and `T_MSG_PRI`.
The public-declaration compile check also checks the RV32 `T_CMBF` and
`T_RMBF` layouts and the five message buffer API signatures. It checks the RV32
`T_RFLG`, `T_RSEM` and `T_RMBX` layouts and the signatures of `tk_del_flg`,
`tk_ref_flg`, `tk_ref_sem` and `tk_ref_mbx` the same way.

### Mutexes

The requirements come from the
[mutex section](https://tron-forum.github.io/mtk3_spec_jp/extended_synchronization_and_communication_functions.html) of the
extended synchronization and communication chapter and from the
[scheduling rules](https://tron-forum.github.io/mtk3_spec_jp/task_states_and_scheduling_rules.html).
The microsecond form `tk_loc_mtx_u` is listed under
[time management](#time-management).

| Entry | Assessment | Source and checked evidence |
| --- | --- | --- |
| `tk_cre_mtx` | Checked | `kernel/mutex.c`, `test/host/test_mutex.c`, `test/host/test_wait_disable.c`, `mutex`. The four protocols, `E_RSATR` for `TA_DSNAME`, `TA_NODISWAI` accepted, the ceiling range (`E_PAR`), the order of the checks, allocation, exhaustion and ID reuse. |
| `tk_del_mtx` | Checked | `kernel/mutex.c`, `test/host/test_mutex.c`, `mutex`. The order of the `E_ID`, `E_CTX` and `E_NOEXS` checks, the release of the waiters with `E_DLT`, the end of the hold of the holder and the new priority it gets, and the switch to a task that now outranks the caller. |
| `tk_loc_mtx` | Checked / Defined choice | `kernel/mutex.c`, `test/host/test_mutex.c`, `test/host/test_wait_disable.c`, `mutex`, `mutex-cost`, `wait-disable`. The order of the `E_ID`, `E_PAR`, `E_CTX`, `E_NOEXS` and `E_ILUSE` checks, `E_ILUSE` for a second lock and for a base priority above a ceiling (also for a poll and for a held mutex), the refusal with `E_CTX` when interrupts are disabled, the lock of a free mutex, `TMO_POL`, the waiting order under `TA_TFIFO` and `TA_TPRI`, and the end of the wait by time-out, `tk_rel_wai` and deletion. `E_DISWAI` for a banned `TTW_MTX`, also for a free mutex and before `E_ILUSE`, and for a wait that `tk_dis_wai` ends, which also takes back the priority that the waiter lent (see `tk_dis_wai`). |
| `tk_unl_mtx` | Checked | `kernel/mutex.c`, `test/host/test_mutex.c`, `mutex`, `mutex-cost`. The order of the `E_ID`, `E_CTX`, `E_NOEXS` and `E_ILUSE` checks, a call with interrupts disabled, the hand-over to the first waiter (`E_OK` for that task), the switch to a new holder that outranks the caller, and the unlock of every mutex of a task that ends with `tk_ext_tsk` or `tk_exd_tsk`, with the waiter running before a ready task of the ending task's priority. |
| `tk_ref_mtx` | Checked | `kernel/mutex.c`, `test/host/test_mutex.c`, `mutex`. The order of the `E_ID`, `E_PAR`, `E_CTX` and `E_NOEXS` checks with nothing written on a refusal, `exinf`, the holder and the first waiter, and a call with interrupts disabled. |
| `TA_CEILING`, `TA_INHERIT` | Checked | `kernel/mutex.c`, `kernel/task.c`, `test/host/test_mutex.c`, `mutex`, `mutex-cost`. The strict rule: the current priority of a task is the highest of its base priority, the ceilings it holds and the best waiter of the inheriting mutexes it holds, worked out again at every lock, unlock, time-out, `tk_rel_wai`, delete, task end and `tk_chg_pri`. The lift along a chain of holders, a deadlock that does not loop, and a priority inversion that `TA_INHERIT` ends and `TA_TPRI` does not. |

### Memory pools

The requirements come from the
[fixed-size memory pool section](https://tron-forum.github.io/mtk3_spec_jp/memory_pool_management_functions.html)
and the variable-size memory pool section of the memory pool management
chapter. The microsecond forms `tk_get_mpf_u` and `tk_get_mpl_u` are listed
under [time management](#time-management).

| Entry | Assessment | Source and checked evidence |
| --- | --- | --- |
| `tk_cre_mpf` | Checked / Defined choice | `kernel/fixed_memory_pool.c`, `test/host/test_fixed_memory_pool.c`, `test/host/test_wait_disable.c`, `fixed-memory-pool`. The order of the checks (`E_PAR` for a NULL packet, `E_RSATR`, `E_NOSPT`, `E_PAR` for the fields, `E_CTX`, `E_LIMIT`), each with the later failures present and nothing changed by a refusal; the attributes (`TA_TFIFO`, `TA_TPRI`, `TA_NODISWAI` and `TA_RNG0` to `TA_RNG3` accepted, `TA_DSNAME` refused); the sizes and addresses at their limits on the PC and with 32-bit pointers on QEMU; a buffer that creation leaves alone; the IDs in order and exhaustion; and a call with interrupts disabled. The requirement of `TA_USERBUF` and the size rules are [defined choices](#defined-choices). |
| `tk_del_mpf` | Checked | `kernel/fixed_memory_pool.c`, `test/host/test_fixed_memory_pool.c`, `test/host/test_object_id.c`, `fixed-memory-pool`. The order of the `E_ID`, `E_CTX` and `E_NOEXS` checks with nothing changed by a refusal; the end of every wait with `E_DLT` (the value on QEMU), whatever the time limit, with the buffer and the pointers of the waiters untouched; the switch to a released task that outranks the caller; the reuse of the control block with every block free again; and a call with interrupts disabled. |
| `tk_get_mpf` | Checked / Defined choice | `kernel/fixed_memory_pool.c`, `test/host/test_fixed_memory_pool.c`, `test/host/test_wait_disable.c`, `test/host/test_task_terminate.c`, `fixed-memory-pool`, `wait-disable`. The order of the `E_ID`, `E_PAR`, `E_CTX` and `E_NOEXS` checks with nothing changed and `*p_blf` unwritten by a refusal; `E_CTX` in an ISR, with interrupts or dispatch disabled and before the first task, also for `TMO_POL` and when a block is free (on QEMU with interrupts disabled); every block handed out once and inside the buffer, with and without a time limit; `E_TMOUT` for a poll of an empty pool; the wait in `TA_TFIFO` or `TA_TPRI` order, with `TTW_MPF` and the pool ID in `tk_ref_tsk`; and the end of the wait by a returned block, by the time limit (not before it has run out), by `tk_rel_wai`, by `tk_ter_tsk` and by `tk_del_mpf`, with `*p_blf` written only for a block (on QEMU, the value that the task gets back and the pointer left alone). `E_DISWAI` for a banned `TTW_MPF`, also when a block is free and for a poll, and for a wait that `tk_dis_wai` ends (see `tk_dis_wai`). The `E_PAR` for a NULL `p_blf` is a [defined choice](#defined-choices). |
| `tk_rel_mpf` | Checked / Defined choice | `kernel/fixed_memory_pool.c`, `test/host/test_fixed_memory_pool.c`, `test/host/test_object_id.c`, `fixed-memory-pool`. The order of the `E_ID`, `E_PAR`, `E_CTX`, `E_NOEXS` and `E_PAR` checks, the last for an address that is no start of a block that the pool has handed out, with nothing changed by a refusal, a waiter included; a run of 2000 gets and releases that never hands out a block that is out and never writes into one; the hand-over to the first waiter under both queue orders, with the block in its pointer, `E_OK` as its result, no free block counted, and a switch only to a waiter that outranks the caller; a waiter that is also suspended gets the block and stays suspended (on QEMU, the block that a woken task gets back); and a call with interrupts disabled. A block returned twice is not detected; the specification does not say whether it is an invalid `blf`. |
| `tk_ref_mpf` | Checked | `kernel/fixed_memory_pool.c`, `test/host/test_fixed_memory_pool.c`, `test/host/test_object_id.c`, `fixed-memory-pool`. The order of the `E_ID`, `E_PAR`, `E_CTX` and `E_NOEXS` checks with nothing written on a refusal, `exinf`, the free blocks as gets and releases change them, the first waiter under `TA_TFIFO` and `TA_TPRI` and its move when that task leaves, and a call before the first task and with interrupts disabled, the latter on QEMU too. |
| `tk_cre_mpl` | Checked / Defined choice | `kernel/variable_memory_pool.c`, `test/host/test_variable_memory_pool.c`, `test/host/test_wait_disable.c`, `variable-memory-pool`. The order of the checks (`E_PAR` for a NULL packet, `E_RSATR`, `E_NOSPT`, `E_PAR` for the fields, `E_CTX`, `E_LIMIT`), each with the later failures present and nothing changed by a refusal, the buffer included; the attributes (`TA_TFIFO`, `TA_TPRI`, `TA_NODISWAI` and `TA_RNG0` to `TA_RNG3` accepted, `TA_DSNAME` refused); the sizes and addresses at their limits on the PC and with 32-bit pointers on QEMU; a buffer of which creation writes only the first 8 bytes; the IDs in order and exhaustion; and a call with interrupts disabled. The requirement of `TA_USERBUF`, the size rules and the capacity of a pool are [defined choices](#defined-choices). |
| `tk_del_mpl` | Checked | `kernel/variable_memory_pool.c`, `test/host/test_variable_memory_pool.c`, `test/host/test_object_id.c`, `variable-memory-pool`. The order of the `E_ID`, `E_CTX` and `E_NOEXS` checks with nothing changed by a refusal; the end of every wait with `E_DLT` (the value on QEMU), whatever the time limit and also for a task whose request a free area could hold, with the buffer and the pointers of the waiters untouched; the switch to a released task that outranks the caller, and none otherwise; the reuse of the control block by a new pool; and a call with interrupts disabled. |
| `tk_get_mpl` | Checked / Defined choice | `kernel/variable_memory_pool.c`, `test/host/test_variable_memory_pool.c`, `test/host/test_wait_disable.c`, `test/host/test_task_terminate.c`, `variable-memory-pool`, `wait-disable`. The order of the `E_ID`, `E_PAR`, `E_CTX`, `E_NOEXS` and `E_PAR` checks (the last for a `blksz` above `mplsz - 8`) with nothing changed and `*p_blk` unwritten by a refusal; `E_CTX` in an ISR, with interrupts or dispatch disabled and before the first task, also for `TMO_POL` and when a free area holds the block (on QEMU with interrupts disabled); blocks of every size handed out inside the buffer, at a multiple of 8 and apart from each other, from the smallest free area that holds the request (placement and free sizes checked against a model of the areas); `E_TMOUT` for a poll of a pool with no free area that holds the request; the wait in `TA_TFIFO` or `TA_TPRI` order, with `TTW_MPL` and the pool ID in `tk_ref_tsk`; the first claim of the first waiter, so that a call behind it waits and a poll returns `E_TMOUT` though a free area could hold the block; and the end of the wait by a returned block, by the time limit (not before it has run out), by `tk_rel_wai`, by `tk_ter_tsk` and by `tk_del_mpl`, with `*p_blk` written only for a block (on QEMU, the value that the task gets back and the pointer left alone). When the first waiter leaves, or `tk_chg_pri` makes another task first, the waiters take the free memory that their requests fit, in queue order, as the specification asks (on QEMU, the next waiter gets its block and `E_OK` when the first one times out). `E_DISWAI` for a banned `TTW_MPL`, also when a free area holds the block and for a poll, and for a wait that `tk_dis_wai` ends (see `tk_dis_wai`). The `E_PAR` rules beyond the time limit and the choice of the free area are [defined choices](#defined-choices). |
| `tk_rel_mpl` | Checked / Defined choice | `kernel/variable_memory_pool.c`, `test/host/test_variable_memory_pool.c`, `test/host/test_object_id.c`, `variable-memory-pool`. The order of the `E_ID`, `E_PAR`, `E_CTX`, `E_NOEXS` and `E_PAR` checks, the last for an address that is no start of a block that the pool has handed out and that is still out, with nothing changed by a refusal, a waiter included; a block that came back, and an address after bytes that look like a header, refused; the joining of the returned area with the free area before it, after it and on both sides, and the blocks at both ends of the buffer, with the free sizes of `tk_ref_mpl` after each step; a run of gets and releases that follows a model of the areas; the serving of the waiters in queue order for as long as the first one fits, under both queue orders, with the block in each pointer, `E_OK` as the result and a switch only to a waiter that outranks the caller; a waiter that is also suspended gets the block and stays suspended (on QEMU, the block that a woken task gets back, from an area of its size, from the front of a larger one or from two that join); and a call with interrupts disabled. A block returned twice is refused unless the pool has handed out the same address again; the specification leaves the detection of an invalid `blk` to the implementation. |
| `tk_ref_mpl` | Checked / Defined choice | `kernel/variable_memory_pool.c`, `test/host/test_variable_memory_pool.c`, `test/host/test_object_id.c`, `variable-memory-pool`. The order of the `E_ID`, `E_PAR`, `E_CTX` and `E_NOEXS` checks with nothing written on a refusal, `exinf`, the free bytes (`frsz`) and the largest free area (`maxsz`) as gets and releases change them, the first waiter under `TA_TFIFO` and `TA_TPRI` and its move when that task leaves, free memory and a waiting task at the same time, and a call before the first task and with interrupts disabled, the latter on QEMU too. `frsz` and `maxsz` count the free areas without their headers, a [defined choice](#defined-choices). |

### Time management

The references are the
[time-management chapter](https://tron-forum.github.io/mtk3_spec_jp/time_management_functions.html)
and the
[service-profile definitions](https://tron-forum.github.io/mtk3_spec_jp/service_profile_definitions.html).

| Entry | Assessment | Source and checked evidence |
| --- | --- | --- |
| `tk_set_utc` | Checked (Difference corrected 2026-11-11) / Defined choice | `kernel/timer.c`, `test/host/test_system_time.c`, `system-time`. Millisecond UTC values kept with their remainder, both words and the range 0 to 2^63 − 1, `E_PAR` for a NULL pointer or a negative `hi` before `E_CTX`, refusal in an ISR or without a current task with nothing changed, and timed waits unaffected by a set ([history](spec-conformance-history.md#no-time-representation-was-enabled)). |
| `tk_get_utc` | Checked (Difference corrected 2026-11-11) / Defined choice | `kernel/timer.c`, `test/host/test_system_time.c`, `system-time`. The clock starts at 0 with the timer and advances 10 ms per tick, counts ticks whose interrupt is still pending exactly once, saturates at 2^63 − 1, and refuses an ISR or a missing current task without writing the output ([history](spec-conformance-history.md#no-time-representation-was-enabled)). |
| `tk_set_tim` | Checked / Defined choice | `kernel/timer.c`, `test/host/test_system_time.c`, `system-time`. Millisecond times counted from 1985-01-01 set the clock that `tk_set_utc` sets, which then reads 473385600000 ms more, with both words and the range 0 to 2^63 − 1 − 473385600000; `E_PAR` for a NULL pointer, a negative `hi` (no time before 1985) or a time past the end of the range, all before `E_CTX`; refusal in an ISR or without a current task with nothing changed; and timed waits unaffected by a set. |
| `tk_get_tim` | Checked / Defined choice | `kernel/timer.c`, `test/host/test_system_time.c`, `system-time`. The clock of `tk_get_utc` less 473385600000 ms, negative before 1985 and so right after the timer starts, with the ticks counted as `tk_get_utc` counts them (pending ones once), stopping with the clock at the end of its range, `E_PAR` for a NULL pointer before `E_CTX`, and refusing an ISR or a missing current task without writing the output. |
| `tk_get_otm` | Checked / Defined choice | `kernel/timer.c`, `test/host/test_system_time.c`, `system-time`. The operating time starts at 0 with the timer, advances 10 ms per tick as the system time does, counts ticks whose interrupt is still pending exactly once, is not moved by `tk_set_utc` in either direction, `E_PAR` for a NULL pointer before `E_CTX`, and refuses an ISR or a missing current task without writing the output. |
| `tk_cre_cyc` | Checked / Defined choice | `kernel/cyclic.c`, `test/host/test_cyclic.c`, `cyclic`. `E_PAR` for a NULL packet, then `E_RSATR` for an attribute other than `TA_HLNG`, `TA_STA` and `TA_PHS` (`TA_DSNAME` included), then `E_PAR` for a NULL handler or a cycle of 0, then `E_CTX` in an ISR, then `E_LIMIT`, with nothing changed; the first call due `cycphs` ms after the next tick edge and each later one a cycle after the time the one before was due, without drift; a handler without `TA_STA` not called; with `TA_STA` and a phase of 0 the first call made inside the call, as task-independent, with the switch it asks for delayed until it returns. |
| `tk_del_cyc` | Checked / Defined choice | `kernel/cyclic.c`, `test/host/test_cyclic.c`, `cyclic`. `E_ID`, then `E_CTX` in an ISR, then `E_NOEXS`, with nothing changed; a deleted handler is not called again and its ID is reused with a fresh schedule. |
| `tk_sta_cyc` | Checked | `kernel/cyclic.c`, `test/host/test_cyclic.c`, `cyclic`. `E_ID`, then `E_NOEXS`, with nothing changed, also in an ISR; without `TA_PHS` the cycle starts again, the next call `cyctim` ms after the next tick edge, started or not; with `TA_PHS` a stopped handler is called again on the cycle counted since its creation, from the first time after the start, pending ticks included, and a started one is left as it is; a call from an ISR starts a handler. |
| `tk_stp_cyc` | Checked | `kernel/cyclic.c`, `test/host/test_cyclic.c`, `cyclic`. `E_ID`, then `E_NOEXS`, with nothing changed, also in an ISR; a stopped handler is not called, its cycle is still counted, and a second stop changes nothing; a handler stops itself from the timer trap. |
| `tk_ref_cyc` | Checked / Defined choice | `kernel/cyclic.c`, `test/host/test_cyclic.c`, `cyclic`. `E_ID`, then `E_PAR` for a NULL packet, then `E_NOEXS`, with nothing written, also in an ISR; `exinf` as created, `cycstat` `TCYC_STA` or `TCYC_STP` after starts and stops; `lfttim` counted from the next tick edge, a pending tick included, to the next due time, which for a stopped handler is after the operating time, and 0 once that edge is at or after the due time; a handler that refers to itself sees its next cycle. |
| `tk_cre_alm` | Checked / Defined choice | `kernel/alarm.c`, `test/host/test_alarm.c`, `alarm`. `E_PAR` for a NULL packet, then `E_RSATR` for an attribute other than `TA_HLNG` (`TA_DSNAME` included), then `E_PAR` for a NULL handler, then `E_CTX` in an ISR, then `E_LIMIT`, with nothing changed; the lowest free ID, a handler that is created stopped and not called until it is started. |
| `tk_del_alm` | Checked / Defined choice | `kernel/alarm.c`, `test/host/test_alarm.c`, `alarm`. `E_ID`, then `E_CTX` in an ISR, then `E_NOEXS`, with nothing changed; a deleted handler is not called again, also when it was started, and its ID is reused stopped. |
| `tk_sta_alm` | Checked / Defined choice | `kernel/alarm.c`, `test/host/test_alarm.c`, `alarm`. `E_ID`, then `E_NOEXS`, with nothing changed, also in an ISR; the call due `almtim` ms after the next tick edge, pending ticks included, once, also when the timer interrupt is late; a start of a started handler replaces its time; an `almtim` of 0 calls the handler before the return, as task-independent, with the switch it asks for delayed until it returns; every `almtim` up to `UINT_MAX` ms, also a time that is due after the low word of the operating time wraps. |
| `tk_stp_alm` | Checked | `kernel/alarm.c`, `test/host/test_alarm.c`, `alarm`. `E_ID`, then `E_NOEXS`, with nothing changed, also in an ISR; a stopped handler is not called, a second stop changes nothing, and a handler stops another alarm from the timer trap, also one that is due at the same tick. |
| `tk_ref_alm` | Checked / Defined choice | `kernel/alarm.c`, `test/host/test_alarm.c`, `alarm`. `E_ID`, then `E_PAR` for a NULL packet, then `E_NOEXS`, with nothing written, also in an ISR; `exinf` as created, `almstat` `TALM_STA` or `TALM_STP` after starts, restarts, stops and the call; `lfttim` counted from the next tick edge, a pending tick included, to the due time, and 0 once that edge is at or after it; 0 for a stopped handler; a handler that refers to itself sees `TALM_STP`. |
| `tk_slp_tsk_u`, `tk_dly_tsk_u`, `tk_wai_sem_u`, `tk_wai_flg_u`, `tk_wai_tev_u`, `tk_rcv_mbx_u`, `tk_snd_mbf_u`, `tk_rcv_mbf_u`, `tk_loc_mtx_u`, `tk_get_mpf_u`, `tk_get_mpl_u` | Checked / Defined choice | `kernel/timer.c` and the files of the millisecond forms, `test/host/test_usec_wait.c`, `usec`. Positive limits rounded up to ticks plus one over the full 64-bit range, the same checks as the millisecond forms, `TMO_POL` and `TMO_FEVR` unchanged, `E_PAR` below `TMO_FEVR`. |
| `tk_set_utc_u`, `tk_set_tim_u` | Checked / Defined choice | `kernel/timer.c`, `test/host/test_usec_clock.c`, `usec`. Times of 0 to 2^63 − 1 µs (less the 1985 offset for `tk_set_tim_u`), `E_PAR` for a negative time or one past the range, `E_CTX` in an ISR or without a current task with nothing changed; the part below one millisecond kept until a set in milliseconds or the start of the timer clears it. |
| `tk_get_utc_u`, `tk_get_tim_u`, `tk_get_otm_u` | Checked / Defined choice | `kernel/timer.c`, `test/host/test_usec_clock.c`, `usec`. The clocks of the millisecond calls in microseconds, pending ticks counted once, the UTC clock and the operating time stopping at 2^63 − 1 µs while the millisecond clock goes on, and the TRON time with the UTC clock, `ofs` (or NULL) the nanoseconds since the last tick edge from the machine timer and below one tick, except 0 in the last 10 ms before that stop and after it so that the time plus `ofs` never goes back, `E_PAR` for a NULL `tim_u` before `E_CTX`, and no write when a call refuses. |
| `tk_cre_cyc_u`, `tk_ref_cyc_u` | Checked / Defined choice | `kernel/cyclic.c`, `test/host/test_usec_timers.c`, `usec`. The checks of `tk_cre_cyc` in the same order, with `E_PAR` for a `cyctim_u` below 1000 or above 2^63 − 1 and for a `cycphs_u` above 2^63 − 1; times kept in microseconds; `lfttim_u` the time left in microseconds, counted as `lfttim` is. |
| `tk_sta_alm_u`, `tk_ref_alm_u` | Checked / Defined choice | `kernel/alarm.c`, `test/host/test_usec_timers.c`, `usec`. The checks of `tk_sta_alm` and `tk_ref_alm`; any `almtim_u`, with a due time past the counter never coming due; `lfttim_u` the time left in microseconds. |

The refusal in an ISR, the refusal of negative times and of TRON times past the
end of the clock, the saturation at 2^63 − 1 ms and the scheduling choices for
cyclic and alarm handlers are listed under [defined choices](#defined-choices).

### System state management

The reference is the
[system state management chapter](https://tron-forum.github.io/mtk3_spec_jp/system_management_functions.html),
which also defines `tk_set_pow`. The
[power management chapter](https://tron-forum.github.io/mtk3_spec_jp/power_management_functions.html)
defines `low_pow` and `off_pow`, which the table lists with it.

| Entry | Assessment | Source and checked evidence |
| --- | --- | --- |
| `tk_get_tid` | Checked | `kernel/system.c`, `test/host/test_system_state.c`, `system-state`. The ID of the running task in each context, and not that of the task chosen for the next switch; 0 before the first task starts; in a handler, the task it interrupted, which is also the `runtskid` of `tk_ref_sys`. |
| `tk_ref_ver` | Checked / Defined choice | `kernel/system.c`, `test/host/test_system_state.c`, `system-state`. `spver` is 0x6300 (magic 6, version 3.00), `maker` and `prid` are `TKM_VER_MAKER` and `TKM_VER_PRID` (0 unless the application sets them) and the other fields are 0; a NULL pointer is `E_PAR` before the context is checked; a call from an ISR is `E_CTX`, where the specification marks the task-independent portion ×, and writes nothing. A call with interrupts disabled works. |
| `tk_ref_sys` | Checked / Defined choice | `kernel/system.c`, `test/host/test_system_state.c`, `system-state`. A NULL pointer is `E_PAR` in each context, with nothing written; `sysstat` in a task (`TSS_TSK`, with `TSS_DINT` while interrupts are disabled and `TSS_DDSP` while dispatch is disabled) and in an ISR (`TSS_INDP` alone); `runtskid` and `schedtskid` with no task, with only ready tasks, with the running task as the best one and with a better task ready. The `sysstat` of the cases that the specification leaves open is a [defined choice](#defined-choices). |
| `tk_rot_rdq` | Checked / Defined choice | `kernel/system.c`, `test/host/test_system_state.c`, `system-state`. The first task of the queue goes to the end once per call, and the call asks for a switch only when the best task is not the running one; a queue of none or one task is left as it is and is no error; `TPRI_RUN`, 1 and `CFN_MAX_PRI` are accepted, and −1, `CFN_MAX_PRI + 1`, `INT_MIN` and `INT_MAX` are `E_PAR`; `TPRI_RUN` rotates the queue of the current priority of the running task, not its base priority; a handler may call it. The meaning of `TPRI_RUN` in a handler and before the first task is a [defined choice](#defined-choices). |
| `tk_dis_dsp` | Checked / Defined choice | `kernel/system.c`, `test/host/test_system_state.c`, `test/host/test_wait_context.c`, `test/host/test_task.c`, `test/host/test_task_suspend.c`, `system-state`. A task that outranks the caller does not run until `tk_ena_dsp`, whether `tk_sta_tsk` or `tk_chg_pri` (PC), or the end of a delay or an alarm handler (QEMU) made it ready; nor does the peer that `tk_rot_rdq` puts first, nor the task that a call made with interrupts disabled asked for just before `tk_dis_dsp` (QEMU); every wait call returns `E_CTX`; `tk_ext_tsk` and `tk_exd_tsk` stop the system; `tk_sus_tsk` of the running task from a handler returns `E_CTX`; the calls do not nest; an ISR gets `E_CTX` and nothing changes. Calls before the first task and the wait calls with `TMO_POL` are [defined choices](#defined-choices). |
| `tk_ena_dsp` | Checked / Defined choice | As `tk_dis_dsp`. One call ends the state however many `tk_dis_dsp` came before, and asks for the switch to the task that should run; a call with dispatch enabled changes nothing and asks for no switch; an ISR gets `E_CTX` and nothing changes. |
| `tk_set_pow` | Checked / Defined choice | `kernel/power.c`, `kernel/low_pow.c`, `include/sys/power.h`, `test/host/test_power.c`, `power`. `TPW_DISLOWPOW` and `TPW_ENALOWPOW` count the requests and the idle task stops the CPU only while none is pending; `TPW_DOSUSPEND` masks the timer interrupt, calls `off_pow` with interrupts disabled and gives both back. A `powmode` outside 1 to 3 is `E_PAR` in every context, before the context is checked; `TPW_ENALOWPOW` with none pending is `E_OBJ`, and the 65536th pending `TPW_DISLOWPOW` is `E_QOVR`. |
| `low_pow`, `off_pow` | Checked / Defined choice | `kernel/low_pow.c`, `kernel/asm/rv32/idl_tsk.S`, `include/sys/power.h`, `test/host/test_power.c`, `power`. The idle task calls `low_pow` with interrupts disabled where it halted before; `off_pow` is called by `tk_set_pow(TPW_DOSUSPEND)`. Both are weak and execute `wfi`, so a board defines its own. The `power` suite defines them to see the calls and the state they run in. |
| `tk_get_cfn`, `tk_get_cfs` | Checked / Defined choice | `kernel/sysconf.c`, `include/tk/tkernel.h`, `test/host/test_sysconf.c`, `test/host/test_sysconf_limits.c`, `sysconf`. A constant table of names, each with an array of numbers or one string: `TSysName`, the `TMax*Id` names, `TMaxSsyPri`, `TMaxRegDev`, `TMaxOpnDev`, `TMaxReqDev` and `TTimPeriod`. The count or the length is returned even when it exceeds `max`, up to `max` values or characters are stored, and a string gets a `'\0'` only if it is shorter than `max`. A NULL name, a name that is not defined and a name that has the other kind of data are `E_NOEXS`. |

The `E_CTX` and the choices of these calls are listed under
[defined choices](#defined-choices).

### Subsystem management

The reference is the
[subsystem management chapter](https://tron-forum.github.io/mtk3_spec_jp/subsystem_management_functions.html).
The kernel has no extended SVC entry, so it keeps `svchdr` and `breakfn` and
never calls them, and `TK_SUPPORT_SUBSYSTEM` and `TK_SUPPORT_SSYEVENT` are false (see
[differences](#differences)).

| Entry | Assessment | Source and checked evidence |
| --- | --- | --- |
| `tk_def_ssy` | Checked / Difference / Defined choice | `kernel/subsystem.c`, `test/host/test_subsystem.c`, `subsystem`. The table keeps the priority and the three addresses of the ID and nothing of the others; NULL addresses are accepted; the checks run in the order `E_ID`, `E_RSATR`, `E_PAR`, `E_CTX`, then `E_OBJ` or `E_NOEXS`, and a refusal changes nothing; a NULL packet removes the definition and the ID can be defined again; interrupts disabled are allowed; the IDs 1 to 9, which the specification reserves for μT-Kernel, are accepted. |
| `tk_ref_ssy` | Checked / Defined choice | `kernel/subsystem.c`, `test/host/test_subsystem.c`. `ssypri` for a defined ID; the order `E_ID`, `E_PAR` for a NULL packet, `E_CTX`, `E_NOEXS`, with nothing written on a refusal. |
| `tk_evt_ssy` | Checked / Defined choice | `kernel/subsystem.c`, `kernel/task_exception.c`, `kernel/system.c`, `test/host/test_subsystem.c`, `subsystem`. The function of the one ID is called in the calling task with `evttyp` and `info`, outside the critical section, with the interrupt state of the caller, and its result is returned; a subsystem without a function gives `E_OK`; the order `E_ID`, `E_CTX`, `E_NOEXS` and no call on a refusal; ssid 0 calls every defined subsystem by priority (highest first for an odd `evttyp`, lowest first for an even one, the smaller ID first among equals), calls all of them after an error, returns the first error, skips a subsystem that an earlier function removed, and gives `E_OK` for an empty table; `tk_ref_sys` reports `TSS_QTSK` while the function runs, nested calls included; a task exception raised in the function waits for it, and its handler starts before the call returns when the caller has interrupts enabled. |

The `E_CTX` and the choices of these calls are listed under
[defined choices](#defined-choices).

### Fast locks

The reference is the
[utility function chapter](https://tron-forum.github.io/mtk3_spec_jp/utility_functions.html).
The calls are library functions with no service profile entry.

| Entry | Assessment | Source and checked evidence |
| --- | --- | --- |
| `CreateLock`, `DeleteLock`, `Lock`, `Unlock` | Checked / Defined choice | `kernel/fastlock.c`, `include/tk/tkernel.h`, `test/host/test_fastlock.c`, `fastlock`. A count and a binary semaphore of the system: a `Lock` that finds the lock free enters no kernel call, and one that finds it held waits on the semaphore in the order of task priority. `Unlock` hands the lock to the first waiter, also to one that has not run yet. A lock takes one semaphore, so a full semaphore table is `E_LIMIT`. The calls check nothing, as the specification says. `Lock` retries after a forced release. It returns without the lock if the lock is deleted or the task cannot wait. The semaphore has `TA_NODISWAI`, so `tk_dis_wai` neither refuses nor ends the wait. |
| `CreateMLock`, `DeleteMLock`, `MLock`, `MLockTmo`, `MLockTmo_u`, `MUnlock` | Checked / Defined choice | `kernel/fastmlock.c`, `include/tk/tkernel.h`, `test/host/test_fastlock.c`, `fastlock`. A word of held bits, a count of waiting tasks and an event flag of the system. The numbers are independent and each has its own queue by task priority. `MUnlock` gives the number to the head of that queue before the waiter runs, so no task that runs first can take it, and a waiter cannot starve. The event flag has `TA_NODISWAI`. `E_TMOUT` comes no earlier than the time limit, in ms and in µs; `E_DLT` and `E_RLWAI` end a wait. `E_PAR` for a NULL lock, a lock that is not created or is deleted, a number outside 0 to 31 and a time limit below `TMO_FEVR`. |

The choices of these calls are listed under
[defined choices](#defined-choices).

### System memory allocation

The reference is the
[μT-Kernel/SM functions chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_sm_functions.html).
The service profile item is `TK_SUPPORT_MEMLIB`.

| Entry | Assessment | Source and checked evidence |
| --- | --- | --- |
| `Kmalloc`, `Kcalloc`, `Krealloc`, `Kfree` | Checked / Defined choice | `kernel/kmalloc.c`, `include/tk/tkernel.h`, `test/host/test_kmalloc.c`, `kmalloc`. One variable-size memory pool over a static area of `TKM_KMALLOC_SIZE` bytes. NULL for a size of 0 and for a block that cannot be made; `Krealloc` frees the old block when it cannot make the new one, and for a size of 0. |

The choices of these calls are listed under
[defined choices](#defined-choices).

### Object names

The reference is the
[μT-Kernel/SM utility functions chapter](https://tron-forum.github.io/mtk3_spec_jp/utility_functions.html).
The call has no service profile item.

| Entry | Assessment | Source and checked evidence |
| --- | --- | --- |
| `SetOBJNAME` | Checked / Defined choice | `include/tk/tkernel.h`, `test/host/test_objname.c`, `test/public_declarations/consumer.c`. The four characters in order in the variable, a name of up to three characters padded with NUL, the first four characters of a longer name, the guard bytes around the variable, the bytes of a larger variable, one evaluation of `name`, a plain string literal as `name`, and one statement of an `if` and `else`. The padding is a [defined choice](#defined-choices). |

### Device registration

The reference is the
[device management functions chapter](https://tron-forum.github.io/mtk3_spec_jp/device_management_functions.html).
The service profile has no item for the registration.

| Entry | Assessment | Source and checked evidence |
| --- | --- | --- |
| `tk_def_dev` | Checked / Defined choice | `kernel/device.c`, `include/tk/tkernel.h`, `test/host/test_device.c`, `device`, `deviceio`. A static table of `CFN_MAX_REGDEV` entries; the ID is `(index + 1) << 8`, also for a delete; a name that is registered again is an update that keeps the ID; a NULL packet deletes. The checks run in the order name and `nsub` (`E_PAR`), `drvatr` (`E_RSATR`, `E_NOSPT` for `TDA_DEV_D` only without `TK_SUPPORT_LARGEDEV`), context (`E_CTX`), the wait for the lock (`E_LIMIT` if a task that must wait finds no semaphore), table (`E_NOEXS`, `E_LIMIT`), and a refused call changes nothing. After a change it calls `tk_evt_ssy` with `TSEVT_DEVICE_REGIST` or `TSEVT_DEVICE_DELETE` and the ID and ignores the result, and it holds a recursive lock from the change to the end of the event, so the events arrive in the order of the changes (`device` QEMU suite, `test_device.c`). A delete of a device with an open descriptor is `E_BUSY`; the specification does not list that error. |
| `tk_ref_idv` | Checked / Defined choice | `kernel/device.c`, `test/host/test_device.c`, `device`. `evtmbfid` is 0; `E_PAR` for a NULL packet and `E_CTX` in a handler or before the first task. |
| `tk_get_dev`, `tk_ref_dev`, `tk_oref_dev` | Checked / Defined choice | `kernel/device.c`, `include/tk/tkernel.h`, `test/host/test_deviceinfo.c`, `device`, `deviceio`. `tk_get_dev` writes the physical or the logical name and returns the ID of the physical device; `tk_ref_dev` and `tk_oref_dev` return the ID of the device or subunit and write `devatr`, `blksz`, `nsub` and `subno` (0, or the subunit number + 1); a NULL `rdev` writes nothing. |
| `tk_lst_dev` | Checked / Defined choice | `kernel/device.c`, `include/tk/tkernel.h`, `test/host/test_deviceinfo.c`, `device`. Writes `ndev` entries from number `start` and returns N - `start`; an `ndev` of 0 only counts; `start` of N or more is `E_NOEXS`. |

The choices of these calls are listed under
[defined choices](#defined-choices).

### Device I/O

| Entry | Assessment | Source and checked evidence |
| --- | --- | --- |
| `tk_opn_dev`, `tk_cls_dev` | Checked / Defined choice | `kernel/deviceio.c`, `kernel/device.c`, `test/host/test_deviceio.c`, `deviceio`. The descriptor table of `CFN_MAX_OPNDEV` entries, the name and the unit, Table 1 of the open modes (all 144 pairs), the calls of the open and close functions (`TDA_OPENREQ`, the last close, `TD_EJECT`), and a close that aborts the tasks in the driver, waits until they have left and ends the requests that nobody waited for. |
| `tk_rea_dev`, `tk_wri_dev`, `tk_wai_dev`, `tk_srea_dev`, `tk_swri_dev`, `tk_rea_dev_du`, `tk_wri_dev_du`, `tk_srea_dev_d`, `tk_swri_dev_d`, `tk_wai_dev_u` | Checked / Defined choice | `kernel/deviceio.c`, `test/host/test_deviceio.c`, `test/host/test_devicelarge.c`, `deviceio`. The packet, the open mode against the direction and the attribute data, the time limits (also `TDA_TMO_U`), the request table of `CFN_MAX_REQDEV` entries, waits for one request and for any request, the errors of the wait function, and the order of the checks. |
| `tk_sus_dev` | Checked / Defined choice | `kernel/deviceio.c`, `test/host/test_deviceio.c`, `deviceio`. The count of requests that forbid suspending, `TD_FORCE`, and the order of the subsystem events, the device events and `tk_set_pow(TPW_DOSUSPEND)`; the `deviceio` suite runs it with the board's `off_pow()`. |
| `tk_evt_dev` | Checked / Defined choice | `kernel/deviceio.c`, `test/host/test_deviceio.c`. The event reaches the driver with `evtinf` and the `exinf` of the registration, and the result is the function's. |

A task exception does not end the requests of the task (see
[differences](#differences)). The choices of these calls are listed under
[defined choices](#defined-choices).

### Interrupts and I/O

The references are the
[OS interrupt chapter](https://tron-forum.github.io/mtk3_spec_jp/interrupt_management_functions_os.html),
the [SM interrupt chapter](https://tron-forum.github.io/mtk3_spec_jp/interrupt_management_functions_sm.html)
the [I/O access chapter](https://tron-forum.github.io/mtk3_spec_jp/io_port_management_functions.html)
and the [memory cache chapter](https://tron-forum.github.io/mtk3_spec_jp/memory_cache_control_functions.html).

| Entry | Assessment | Source and checked evidence |
| --- | --- | --- |
| `tk_def_int` | Checked (Difference corrected 2026-11-20) / Defined choice | `kernel/intctl.c`, `kernel/asm/rv32/start.S`, `test/host/test_intctl.c`, `interrupt`. The `T_DINT` packet layout, a `TA_HLNG` C callback or a `TA_ASM` raw entry, replacement and removal, number ranges, and context handling. A `TA_HLNG` handler may return with interrupts on, as the specification allows; the kernel turns them off before it completes the interrupt, and the `interrupt` suite covers it ([history](spec-conformance-history.md#a-ta_hlng-handler-that-returned-with-interrupts-on-let-them-in-during-completion)). |
| `tk_ret_int` | Checked / Defined choice | `kernel/intctl.c`, `kernel/asm/rv32/start.S`, `kernel/asm/rv32/ret_int.S`, `interrupt`. Matching ASM entry/depth/stack and disabled MIE required, fatal invalid context, exactly-once completion and outermost delayed dispatch. The [assembly contract](assembly-entry.md) also defines the direct-return alternative. |
| `EnableInt` | Checked (Difference corrected 2026-11-10) / Defined choice | `kernel/intctl.c`, `test/host/test_intctl.c`, `interrupt`. Setting the priority, enabling the source, and delivery of an interrupt that was already pending. A consumer written to the service profile compiles and sets the level ([history](spec-conformance-history.md#the-interrupt-profile-flags-disagreed-with-the-exported-calls)). |
| `DisableInt` | Checked / Defined choice | `kernel/intctl.c`, `test/host/test_intctl.c`, `interrupt`. Masking a source, a handler disabling its own source, and completion of the source. `TK_SUPPORT_INTCTRL` now announces it. |
| `CheckInt` | Checked / Defined choice | `kernel/intctl.c`, `test/host/test_pending_int.c`, `interrupt`. Pending snapshots with disabled sources, repeated reads, and a claim observed from C and assembly handlers. |
| `ClearInt` | Checked / Defined choice | `kernel/intctl.c`, `test/host/test_pending_int.c`, `interrupt`. One target-only claim and completion, full enable-word isolation, priority-zero handling, state restoration and active-claim preservation. |
| `EndOfInt` | Checked / Defined choice | `kernel/intctl.c`, `test/host/test_asm_interrupt.c`, `interrupt`. Newest matching active context, synchronous EOI once, repeated/inactive calls, source and CPU state preservation, and coordination with C and ASM exits. |
| `SetCtrlIntLevel`, `GetCtrlIntLevel` | Checked / Defined choice | `kernel/intctl.c`, `include/tk/tkernel.h`, `test/host/test_intctl.c`, `int-level`. The level is the lowest PLIC priority that gets through, and the PLIC threshold is one below it. The two calls work in every context, change no interrupt flag of the CPU and return no error. |
| `DI` | Checked | `include/sys/interrupt.h`, `wait-context`, `interrupt-state` (`di_fills_variable_named_status`), an RV32 probe. Saves and clears MIE in one instruction and assigns the caller's variable. |
| `EI` | Checked (Difference corrected 2026-11-09) | `include/sys/interrupt.h`, `interrupt-state` (`test/suites/interrupt_state.c`), `test/host/test_interrupt_state.c`. Restores the saved MIE state whatever MIE is when `EI` runs ([history](spec-conformance-history.md#ei-did-not-restore-a-saved-disabled-state)). |
| `isDI` | Checked | `include/sys/interrupt.h`, `wait-context`, an RV32 probe. Tests the MIE bit of the saved value. |
| `SetCacheMode` | Checked / Defined choice | `kernel/cache.c`, `include/sys/cache.h`, `test/host/test_cache.c`, `cache`. The target has no cache, so only `CM_OFF` can be set, and the call returns the size of the area. `CM_WB` and `CM_WT` return `E_NOSPT`, as the specification asks for a mode that cannot be set, and `TK_SUPPORT_WBCACHE` and `TK_SUPPORT_WTCACHE` stay FALSE. A size below 1 and an area past the end of the 32-bit address space are `E_PAR`. With `CM_CONT` the call returns the part of the area inside the board RAM (`TKM_BOARD_RAM_BASE_ADDRESS`, `TKM_BOARD_RAM_SIZE`), stopping before the first byte with no memory, and 0 when `addr` is outside it (the specification allows a size or an error); without `CM_CONT` it returns `len`. |
| `ControlCache` | Checked / Defined choice | `kernel/cache.c`, `include/sys/cache.h`, `test/host/test_cache.c`, `cache`. Does nothing and returns the size of the area, as the specification says for a system without a cache. The same area checks as `SetCacheMode`, `E_PAR` for a mode of 0 and `E_NOSPT` for a bit other than `CC_FLUSH` and `CC_INVALIDATE`. |
| `WaitUsec`, `WaitNsec` | Checked / Defined choice | `kernel/micro_wait.c`, `test/host/test_micro_wait.c`, `micro-wait`. A busy loop on the machine timer in the running state, with no state change, so it works in a task, a quasi-task part and a task-independent portion, with interrupts on or off. The time is rounded up to whole timer counts (100 ns) and the loop waits one count more, so the wait ends no sooner than the time asked; a wait of 0 returns at once; `UINT_MAX` does not overflow the count; and a wait that crosses the wrap of the low word of the timer works. `TK_SUPPORT_MICROWAIT` announces them. |
| `in_b` | Checked | `include/sys/ioport.h`, generated RV32 assembly. Volatile byte load. |
| `in_h` | Checked | `include/sys/ioport.h`, generated RV32 assembly. Volatile halfword load. |
| `in_w` | Checked | `include/sys/ioport.h`, generated RV32 assembly. Volatile word load. |
| `in_d` | Checked / Defined choice | `include/sys/ioport.h`, generated RV32 assembly. Two 32-bit volatile reads, lower half first. |
| `out_b` | Checked | `include/sys/ioport.h`, generated RV32 assembly. Volatile byte store. |
| `out_h` | Checked | `include/sys/ioport.h`, generated RV32 assembly. Volatile halfword store. |
| `out_w` | Checked | `include/sys/ioport.h`, generated RV32 assembly. Volatile word store. |
| `out_d` | Checked / Defined choice | `include/sys/ioport.h`, generated RV32 assembly. Two 32-bit volatile writes, lower half first. |

RV32 compile probes passed for integer widths, the `T_DINT` member offsets 0
and 4 and its size 8, the C interrupt callback, and `TK_SPECVER == 0x0300`.
The generated I/O assembly uses volatile loads and stores of the right width,
and the split 64-bit accesses the specification permits.

### Debugger support

The reference is the
[μT-Kernel/DS functions chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_ds_functions.html).
The service profile item is `TK_SUPPORT_DBGSPT`, which stays false until all 48
calls exist (see [defined choices](#defined-choices)). Further calls of the
chapter are added to this table as they are provided.

| Entry | Assessment | Source and checked evidence |
| --- | --- | --- |
| `td_get_reg`, `td_set_reg` | Checked / Defined choice | `kernel/regops.c`, `include/tk/dbgspt.h`, `test/host/test_regops.c`, `regops`, `test/public_declarations/consumer.c`. They work as `tk_get_reg` and `tk_set_reg` do (see [task registers](#task-registers)), and the same tests check the refusals in order with nothing changed, from a task and from an ISR, with interrupts on and off. On the target an alarm handler reads the s2 of a task that waits, sets another, and the task wakes with it. |

## Interrupt controller profile

`TK_SUPPORT_INTCTRL` now has declarations and definitions for `EnableInt`,
`DisableInt`, `CheckInt`, `ClearInt` and `EndOfInt`, and `TK_SUPPORT_CTRLINTLEVEL`
for `SetCtrlIntLevel` and `GetCtrlIntLevel`. The CPU of the target has no
interrupt mask level and the PLIC has no interrupt mode to set, so
`TK_SUPPORT_CPUINTLEVEL` and `TK_SUPPORT_INTMODE` stay FALSE. The pending query observes
one bit. ClearInt isolates one source for a single claim and completes only
its temporary claim, preserving other pending requests and existing handler
contexts. EndOfInt completes the newest matching active handler claim once.
The [interrupt guide](interrupts.md) defines these contracts and the
[ClearInt record](../developer/notes/clearint-validation.md) gives the checks.

The earlier profile-availability difference is recorded in the
[history](spec-conformance-history.md#the-interrupt-profile-flags-disagreed-with-the-exported-calls).
The specification defines these APIs in its
[SM interrupt chapter](https://tron-forum.github.io/mtk3_spec_jp/interrupt_management_functions_sm.html).

## Physical timer profile

The physical timer functions (`StartPhysicalTimer`, `StopPhysicalTimer`,
`GetPhysicalTimerCount`, `DefinePhysicalTimerHandler` and
`GetPhysicalTimerConfig`) are not provided, `TK_SUPPORT_PTIMER` is FALSE and
`TK_MAX_PTIMER` is 0. The specification builds them on the hardware timers that
the system timer leaves unused, and says that their number depends on the
implementation. The target has none: the QEMU virt machine has the machine
timer of the CLINT, which the system tick uses, and a real-time clock that does
not count from 0 to a limit and raise an interrupt. The reference
implementation also enables the functions only for a CPU that has a timer to
spare, and leaves the profile FALSE with no timer for the others.

A physical timer could be emulated on the one comparator of the machine timer,
by setting it to the earlier of the next tick and the next physical timer
deadline. That would run the handlers in the timer interrupt with the tick, so
the functions would not do what the specification gives them for: a timer
interval finer than the tick without more interrupts of the kernel. It would
also change the timer interrupt that every timed wait uses. The kernel does not
do this. A board that has a spare hardware timer can provide the functions.

## Common public declarations

The generated `<tk/typedef.h>` publishes `SYSTIM` as a millisecond system-time
structure with signed 32-bit `W hi` at offset 0 and unsigned 32-bit `UW lo` at
offset 4. Its RV32 size is 8 bytes. It is available through `<tk/typedef.h>`
and the public umbrella header `<tk/tkernel.h>`. The same header publishes the
microsecond types `TMO_U` and `SYSTIM_U` as signed 64-bit counts and
`RELTIM_U` as an unsigned 64-bit count.

The same header defines `LOCAL` as `static`, `EXPORT` as an empty replacement,
and `IMPORT` as `extern`. C consumers use these macros for internal definitions,
external definitions and external references. The declarations follow the
[common specification](https://tron-forum.github.io/mtk3_spec_jp/common_utk.html).

The checks in `test/public_declarations/` compile the field layout and
signedness and link two translation units to check local and external symbols.
They cover direct and umbrella includes, with `CONST` enabled and disabled.
The host executables run the value checks. RV32 CTests build the executables
to verify target compilation and final linking. Clang C++17 consumers also
compiled and linked with the C kernel in both `CONST` modes. The
[history](spec-conformance-history.md#common-public-declarations-were-unavailable)
records the original failures, the correction and its verification.

The [time-management entries](#time-management) cover the interfaces that use
`SYSTIM`.

## Differences

When the ring is empty and a sender is waiting, `tk_ref_mbf` reports the size
of the message that the next receive can take directly. The specification
describes `msgsz` as 0 when the message queue is empty. The implementation's
contract covers zero-capacity buffers and messages too large to enter the
ring. See [message buffer state](API_Support_Status.md#message-buffer-state)
and [tk_ref_mbf in the specification](https://tron-forum.github.io/mtk3_spec_jp/extended_synchronization_and_communication_functions.html#tk_ref_mbf).

A task exception handler starts when the kernel dispatches the task, also
inside a system call that the task made. It starts, for example, in the tail of
a wait call whose wait has ended, in `tk_ras_tex` when a task raises a code on
itself, in `tk_end_tex(TRUE)` when codes are pending, and in any call during
which another task preempted the caller and raised a code for it. The handler
runs before the call returns, and a wait call still returns why its wait ended,
though the handler made a wait of its own. A task that makes a call with
interrupts disabled gets the handler when it enables them, after the call has
returned. The specification starts a handler only while the task runs in the
task portion, and after the return to it when the code arrived earlier. Its
[System states chapter](https://tron-forum.github.io/mtk3_spec_jp/system_states.html)
counts a system call in progress as a transient state outside the task portion.
See [kernel behavior](behavior.md#task-exceptions) and
[the task exception handling chapter](https://tron-forum.github.io/mtk3_spec_jp/task_exception_handling_functions.html).

The kernel never calls the extended SVC handler `svchdr` or the break function
`breakfn` of a subsystem. `tk_def_ssy` keeps both addresses in the table, but
the kernel has no extended SVC entry through which a task could call a
subsystem, and no call of the kernel breaks a task that executes inside one.
The specification makes the kernel call both functions. Only the event
function is called, by `tk_evt_ssy`. The specification describes a subsystem as
an extended SVC handler that takes the requests of applications directly,
together with a break function and an event function, so without the handler
the kernel does not claim the subsystem management functions:
`TK_SUPPORT_SUBSYSTEM` is false, and `TK_SUPPORT_SSYEVENT`, which the service
profile list combines with it for `tk_evt_ssy`, is false too, as in the
specification's own profile example. `tk_def_ssy`, `tk_ref_ssy` and `tk_evt_ssy`
stay declared and work, outside the service profile. See
[kernel behavior](behavior.md#subsystems) and
[the subsystem management chapter](https://tron-forum.github.io/mtk3_spec_jp/subsystem_management_functions.html).

`TK_SUPPORT_LOWPOWER` is TRUE, which the specification also ties to
`tk_sus_dev`, and the kernel provides it. See
[kernel behavior](behavior.md#power-saving) and
[the power management chapter](https://tron-forum.github.io/mtk3_spec_jp/power_management_functions.html).

For a task in a device driver's `execfn` or `waitfn`, an enabled task exception
sets the abort flag of its active request and calls the driver's `abortfn` in
the issuing task's quasi-task part; a wait for several requests passes the
whole list without setting its abort flags. The task exception handler starts
after the driver function returns. This implements the device-management
abort rule. The separate extended-SVC `breakfn` rule for subsystems remains
unimplemented (see the difference above). See
[kernel behavior](behavior.md#device-io) and
[the device management chapter](https://tron-forum.github.io/mtk3_spec_jp/device_management_functions.html).

## Defined choices

In these cases the specification leaves a choice to the implementation, and
the review found the kernel's choice permitted.

| Entry or area | Choice | Basis in the specification |
| --- | --- | --- |
| Parameter packets | Packets omit the fields that disabled service-profile features would use. RV32 layout checks passed for the fields kept. The fixed-size link header of a mailbox message follows the rule for implementation-defined message headers. | [Packet-format rules](https://tron-forum.github.io/mtk3_spec_jp/system_calls.html) |
| `tk_wai_sem` | Rejects a count above the semaphore's maximum with `E_PAR`. The reference implementation contains the same check ([its semaphore source](https://github.com/tron-forum/mtkernel_3/blob/master/kernel/tkernel/semaphore.c)). | [Reference-code role](https://tron-forum.github.io/mtk3_spec_jp/reference_code_of_utk.html) |
| `tk_cre_mbf` | Requires `TA_USERBUF` because automatic allocation is unavailable and returns `E_NOSPT` when the attribute is omitted. See [message buffer creation and deletion](API_Support_Status.md#message-buffer-creation-and-deletion). | [Message buffer creation](https://tron-forum.github.io/mtk3_spec_jp/extended_synchronization_and_communication_functions.html#tk_cre_mbf), [error-code adaptation rules](https://tron-forum.github.io/mtk3_spec_jp/list_of_error_codes.html) |
| `tk_snd_mbf`, `tk_rcv_mbf` | The ring stores each message as a 4-byte size and the body. `E_CTX` also for `TMO_POL` from an ISR or a task with interrupts disabled. See [message buffer send and receive](API_Support_Status.md#message-buffer-send-and-receive). | [Message buffer send](https://tron-forum.github.io/mtk3_spec_jp/extended_synchronization_and_communication_functions.html#tk_snd_mbf), [error-code adaptation rules](https://tron-forum.github.io/mtk3_spec_jp/list_of_error_codes.html) |
| Unsupported features | Error codes for unsupported subfunctions, and the optional parameter and attribute checks, follow the adaptation rules. At the time of this review, `tk_cre_tsk` returned `E_RSATR` when `TA_USERBUF` was omitted. It now returns `E_NOSPT` because automatic buffer allocation is unsupported (`TK_SUPPORT_AUTOBUF` false). `TA_USERSTACK` also returns `E_NOSPT`, even with `TA_RNG0` where the specification lists `E_PAR`; `TA_SSTKSZ` returns `E_RSATR` (see [API support status](API_Support_Status.md)). | [Error-code adaptation rules](https://tron-forum.github.io/mtk3_spec_jp/list_of_error_codes.html) |
| Protection levels (`tk_cre_tsk`) | The kernel maps the protection-level attributes `TA_RNG0` to `TA_RNG3` to its single privileged execution environment. All four passed the creation probe on the PC. The other context restrictions on creation and definition calls were assessed against the common context rules. | [Task-management rules](https://tron-forum.github.io/mtk3_spec_jp/utk_os_functions.html), [common call rules](https://tron-forum.github.io/mtk3_spec_jp/system_calls.html) |
| `tk_ext_tsk`, `tk_exd_tsk` | A call from an invalid context does not return. | [Task-management chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_os_functions.html) |
| `tk_def_int`, `EnableInt`, `DisableInt` | [Interrupts](interrupts.md) describes how these calls behave where the specification leaves the behavior open, for example for a bad interrupt number or level. | [SM interrupt chapter](https://tron-forum.github.io/mtk3_spec_jp/interrupt_management_functions_sm.html) |
| `SetCacheMode`, `ControlCache` | The specification gives no values for `CM_OFF`, `CM_WB`, `CM_WT`, `CM_CONT`, `CC_FLUSH` and `CC_INVALIDATE`; `include/sys/cache.h` defines them. It leaves open whether an unavailable mode is `E_NOSPT` or `E_PAR`: the kernel returns `E_NOSPT` for a valid mode that the target cannot set and for a bit it does not know, and `E_PAR` for both cache modes at once and for a `ControlCache` mode of 0. The specification marks the task-independent portion as unavailable but lists no error code for it, and the calls touch no state, so they work there too. | [Memory cache chapter](https://tron-forum.github.io/mtk3_spec_jp/memory_cache_control_functions.html) |
| `SetCtrlIntLevel`, `GetCtrlIntLevel` | The specification leaves the range of the level, the value of `INTLEVEL_DI` and the order of the levels to the implementation. Here the level runs from `INTLEVEL_EI` (1) to `INTLEVEL_DI` (the highest PLIC priority of the board plus 1), a higher level lets fewer sources through, and a level outside that range is cut to the nearest one, because the PLIC takes no threshold above its highest priority. A handler runs with the threshold at the priority of its source, so `GetCtrlIntLevel` in a handler is that priority plus 1 (or the level in force at the trap if that is higher), and the kernel puts back the threshold it found when the handler returns, so a level set in a handler ends then. A handler cannot lower the level below the priority of its own source, which keeps the nesting within the 7 priorities that the interrupt stack is sized for. | [Interrupt management chapter (SM)](https://tron-forum.github.io/mtk3_spec_jp/interrupt_management_functions_sm.html) |
| `tk_set_pow`, `low_pow`, `off_pow` | The kernel has no dispatcher that runs when no task is ready, so the idle task calls `low_pow` where the specification has the dispatcher call it. The specification marks the task-independent portion as unavailable for `tk_set_pow` but lists no error code, so the kernel returns `E_CTX` there and before the first task starts, after the `E_PAR` check. The specification asks for at least 255 pending `TPW_DISLOWPOW` requests; the kernel counts up to 65535 and returns `E_QOVR` after that. `TPW_DOSUSPEND` does not stop the system time: the ticks that fall due while `off_pow` runs are counted when the timer interrupt is taken again, in a loop with interrupts disabled whose length grows with the time suspended. The default `low_pow` and `off_pow` execute `wfi`. | [Power management chapter](https://tron-forum.github.io/mtk3_spec_jp/power_management_functions.html), [system management chapter](https://tron-forum.github.io/mtk3_spec_jp/system_management_functions.html) |
| `tk_opn_dev`, `tk_cls_dev`, `tk_rea_dev`, `tk_wri_dev`, `tk_wai_dev`, `tk_srea_dev`, `tk_swri_dev`, `tk_evt_dev` | The descriptor table has `CFN_MAX_OPNDEV` (16) entries and the request table `CFN_MAX_REQDEV` (16); a full table is `E_LIMIT`, also when the semaphore that a descriptor owns cannot be created (the reference implementation returns `E_SYS`). A logical name is the physical name and the number `n` of a subunit, with up to 3 digits and at most `L_DEVNM` (8) characters in all; `n` above `nsub - 1` and any other form are `E_NOEXS`. A task that ends in `tk_opn_dev()` or `tk_cls_dev()` leaves no descriptor: the kernel frees it (the specification says nothing about a task that ends there), except a descriptor with a request whose packet the driver still holds, which stays for good with that request so that the packet is never handed out again; its unit is `E_BUSY` for `tk_opn_dev()` and its device for a delete. The checks run in the order ID and parameters (`E_ID`, `E_PAR`), context (`E_CTX`, also with interrupts disabled), then the state of the descriptor. A driver with no start, wait or event function gets `E_NOSPT` for the call that needs it, and a missing open, close or abort function is skipped. With `TDA_TMO_U` the driver gets microseconds. The abort function is called outside the critical section, one task at a time, and a close waits until the task has left the driver function; a task that ends inside an abort function that it called has its abort calls finished by the kernel, so neither a close nor `tk_wai_dev()` stalls on it, and the requests it had marked can be aborted again by a close, also one that is already waiting, or a task exception; the descriptor is `E_ID` for new calls while it closes. A driver function runs with interrupts enabled as the quasi-task part of the caller. | [Device management functions](https://tron-forum.github.io/mtk3_spec_jp/device_management_functions.html) |
| `tk_sus_dev` | The count that forbids suspending goes up to 65535 (`E_QOVR` beyond); the specification asks for 255 at least. Devices that are not disks are suspended first and resumed last, as the reference implementation orders them (the specification only says that every device is suspended). No lock stops other calls during the suspend. The result of the event functions is ignored. | [Device management functions](https://tron-forum.github.io/mtk3_spec_jp/device_management_functions.html) |
| `tk_get_cfn`, `tk_get_cfs` | The kernel defines the names that apply to it. `TSysStkSz`, `TSVCLimit` and `TDEvtMbfSz` are not defined: a task brings its own stack (`TA_USERBUF` is required), there are no protection levels and the device management has no event message buffer. The specification leaves a call with the other kind of data undefined; the kernel returns `E_NOEXS`, as for a name that is not defined. A negative `max` or a NULL array stores nothing, as a `max` of 0 does, and the count or the length is still returned. The specification marks the task-independent portion as unavailable without an error code; the data is constant, so both calls work there and in every other context. `TTimPeriod` has one value, the tick in milliseconds (10), with no microsecond part. | [System configuration information management functions](https://tron-forum.github.io/mtk3_spec_jp/system_configuration_information_management_functions.html) |
| `TK_SUPPORT_DBGSPT` | The profile item is false, although `td_get_reg` and `td_set_reg` are provided. The specification supports a μT-Kernel/DS call only when the item is true, and the item means that the whole μT-Kernel/DS interface is there. The kernel provides the calls one by one, so the item turns true when the last of the 48 is provided. Until then an application that tests the item does not use calls that exist. | [μT-Kernel/DS functions chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_ds_functions.html) lists `TK_SUPPORT_DBGSPT` among the service profiles that all have to be enabled for each call. |
| `td_get_reg`, `td_set_reg` | The calls refuse what `tk_get_reg` and `tk_set_reg` refuse, except that an ISR is not refused. For an ISR, TSK_SELF is an ID that no task has (`E_ID`), and the task it interrupted is the running task (`E_OBJ`), as the specification says for the task-independent portion. A debugger can call them with interrupts or dispatching disabled: they restore the interrupt state they found and never enable dispatching. `E_PAR` for a pc whose bit 0 is set and for a sp other than the task's, and `E_OBJ` for a dormant task, are those of `tk_set_reg` and `tk_get_reg` (the specification calls the td calls equivalent to the tk calls). | [μT-Kernel/DS functions chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_ds_functions.html) says that `td_get_reg` and `td_set_reg` are equivalent to `tk_get_reg` and `tk_set_reg`, that TSK_SELF is not allowed, that the running task gives `E_OBJ`, and that they are available in the task-independent portion. |
| `tk_get_reg`, `tk_set_reg` | The specification leaves the contents of `T_REGS`, `T_EIT` and `T_CREGS` to the implementation. Here `T_REGS` holds ra, t0 to t2, s0, s1, a0 to a7, s2 to s11 and t3 to t6 (sp, gp and tp are not in it: gp and tp never change and sp is in `T_CREGS`), `T_EIT` the pc and `T_CREGS` the sp the task resumes with, which is the end of its stack when the task has not run. A task that has no saved registers is refused: a dormant task, which `tk_sta_tsk` gives new ones, gets `E_OBJ`, which the specification lists only for the calling task; the reference implementation gives it the bytes of its stack. `tk_set_reg` refuses with `E_PAR` a pc whose bit 0 is set and a sp other than the task's own, whose frame lies at that sp and cannot move, and writes no packet then. TSK_SELF from a task is `E_OBJ`, as for `tk_sus_tsk`. Interrupts are disabled during the call, so the registers read are of one moment. See [kernel behavior](behavior.md#task-registers). | [Task-management chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_os_functions.html) says that the contents of the packets are defined per CPU and implementation, that a NULL packet is left out, that the calling task gives `E_OBJ` and a call from the task-independent portion `E_CTX`, and that a value that cannot be set may give `E_PAR` (implementation-dependent). |
| `CreateLock`, `DeleteLock`, `Lock`, `Unlock` | A lock takes a semaphore of the system, as the specification describes, so `CreateLock` returns `E_LIMIT` when the semaphore table is full (`CFN_MAX_SEMID`) and `E_NOMEM` never. `Lock`, `Unlock` and `DeleteLock` check nothing, as the specification says. A wait that ends without the lock (`tk_rel_wai`, `DeleteLock`, `tk_ter_tsk`) takes the task's count back. After `tk_rel_wai`, `Lock` adds the count again and retries, unless the lock was deleted meanwhile. It has no error return, so after `DeleteLock` it returns without the lock. A task that cannot wait because dispatch or interrupts are disabled also returns without the lock, and its count stays in the control block. The semaphore has `TA_NODISWAI`: with the ban of `tk_dis_wai` the wait would end at once and `Lock` would return into the critical section of the holder. `tk_ter_tsk` of a task that waits, or that a release made ready and that has not run, leaves no count behind. A `Lock` that does not wait works in every context. See [kernel behavior](behavior.md#fast-locks). | [Utility function chapter](https://tron-forum.github.io/mtk3_spec_jp/utility_functions.html) lists `E_OK`, `E_NOMEM` and `E_LIMIT` for `CreateLock`, gives the other three no error code, and marks the task-independent portion × for all four without an error code. |
| `Kmalloc`, `Kcalloc`, `Krealloc`, `Kfree` | The system memory is one area of `TKM_KMALLOC_SIZE` bytes in the data of the kernel, managed by a variable-size memory pool that the first call creates, so the library takes one of the `CFN_MAX_MPLID` pools and returns NULL when none is left. The specification says the kernel's own memory, such as task stacks, message buffers and memory pools, also comes from the system memory; here the application supplies those (`TK_SUPPORT_AUTOBUF` false), so the area serves the application only. The specification allocates at the protection level `TSVCLimit`; the kernel has no memory protection. A block has a header of 8 bytes and the largest block is `TKM_KMALLOC_SIZE - 16`; `Krealloc` to a size no bigger than the block has returns the block, and a smaller size gives the end of the block back to the area in place. The specification leaves the task-independent portion and the states with dispatch or interrupts disabled undefined: the calls that take a block return NULL there (a `Krealloc` that needs a new block frees the old one), and `Kfree` in the task-independent portion frees nothing. The pool has `TA_NODISWAI`, so `tk_dis_wai` does not make the calls fail. A pointer is not checked. See [kernel behavior](behavior.md#system-memory-allocation). | [μT-Kernel/SM functions chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_sm_functions.html) says that a size that cannot be allocated or is 0 returns NULL, that `Krealloc` frees the old block on failure, that the size actually allocated may be bigger, and that these calls are undefined in the task-independent portion and with dispatch or interrupts disabled. |
| `SetOBJNAME` | The macro copies the characters up to the first NUL and pads the rest of the four bytes with NUL, so a name of up to three characters is a NUL-ended string in the variable and the macro reads no byte past the end of the string. The reference implementation copies four bytes whatever the length and so reads past a shorter string. A name of more than four characters gives its first four, as in the reference. The macro does not depend on `TK_SUPPORT_DSNAME` (false) or on `TA_DSNAME` (refused with `E_RSATR`): those belong to the object names of μT-Kernel/DS, which the kernel does not keep. See [kernel behavior](behavior.md#object-names). | [μT-Kernel/SM utility functions chapter](https://tron-forum.github.io/mtk3_spec_jp/utility_functions.html) says that the macro stores an ASCII string of up to four characters as one 32-bit value in the variable, which the caller writes directly, and that the macro has no errors. |
| `CreateMLock`, `DeleteMLock`, `MLock`, `MLockTmo`, `MLockTmo_u`, `MUnlock` | A multi-lock takes an event flag of the system, so `CreateMLock` returns `E_LIMIT` when the event flag table is full (`CFN_MAX_FLGID`). The calls return `E_PAR` for a NULL lock, a lock that is not created or is deleted and a number outside 0 to 31; `MUnlock` too, though the specification lists only `E_OK` for it, because with a NULL lock it would write through NULL, with a number outside the range it would shift by an undefined amount, and with a lock that is not created or is deleted it would set an event flag that does not exist or belongs to another object. `MLockTmo` and `MLockTmo_u` return `E_PAR` for a time limit below `TMO_FEVR`. The event flag has `TA_NODISWAI`, so `tk_dis_wai` neither refuses nor ends a wait. A task that a delete released leaves the control block alone, so the block can be created again. The count of waiting tasks drops as each wait ends, however it ends, so `tk_ter_tsk` of a task that waits, or whose wait ended and that has not run, leaves no count behind. A call that takes a number that `MUnlock` freed works in the task-independent portion too; a wait there, also for a number that `MUnlock` kept for a waiter, returns the `E_CTX` of the wait. See [kernel behavior](behavior.md#fast-locks). | [Utility function chapter](https://tron-forum.github.io/mtk3_spec_jp/utility_functions.html) lists `E_PAR` for `DeleteMLock` and the lock calls and only `E_OK` for `MUnlock`, says the head of the queue acquires the lock at `MUnlock`, and marks the task-independent portion ×. |
| `WaitUsec`, `WaitNsec` | The specification gives only an approximate accuracy, so the kernel promises that a wait ends no sooner than the time asked and goes on for at most a few timer counts (100 ns each) more when nothing interrupts it. An interrupt that runs during the wait makes it longer. Under QEMU the cost of a read of the timer adds to this. | [I/O access chapter](https://tron-forum.github.io/mtk3_spec_jp/io_port_management_functions.html) |
| `in_d`, `out_d` | A 64-bit access is split into two 32-bit volatile accesses, lower half first. | [I/O access chapter](https://tron-forum.github.io/mtk3_spec_jp/io_port_management_functions.html) |
| `tk_set_utc`, `tk_get_utc`, `tk_set_tim`, `tk_get_tim`, `tk_get_otm` | A call from an ISR, or before the first task starts, returns `E_CTX` after the argument checks and changes nothing. `tk_set_utc` and `tk_set_tim` return `E_PAR` for a negative time, `tk_set_tim` also for a time past 2^63 − 1 − 473385600000 ms, and the clock stops at 2^63 − 1 ms; `tk_get_tim` is negative before 1985. The reference implementation also refuses a negative time in `tk_set_tim`, but adds the origin without checking the end of the range (see [kernel behavior](behavior.md#system-time-utc)). | [Time-management chapter](https://tron-forum.github.io/mtk3_spec_jp/time_management_functions.html); see [The system time calls](#the-system-time-calls) below. |
| `tk_ref_cyc` | `lfttim` is counted to the due time from the next tick edge, because the handler is called at a tick, and is 0 once that edge is at or after it. See [kernel behavior](behavior.md#cyclic-handlers). | [Time-management chapter](https://tron-forum.github.io/mtk3_spec_jp/time_management_functions.html); the reference implementation's `time_calls.c` subtracts the same tick and returns 0 the same way, and also counts a stopped handler to its first time after the current time. |
| `tk_cre_cyc`, `tk_del_cyc` | A call from an ISR returns `E_CTX` after the argument and ID checks. The timer trap calls a due handler with interrupts disabled, after the waits that end at the same tick, and once for each of its times that is due, also several times at one tick. A cycle of 1 to `UINT_MAX` ms and any phase are accepted. `TA_ASM` handlers are called as functions that take `exinf`. A handler must not turn interrupts on, and the call inside `tk_cre_cyc` runs on the creating task's stack. See [kernel behavior](behavior.md#cyclic-handlers). | [Time-management chapter](https://tron-forum.github.io/mtk3_spec_jp/time_management_functions.html); the reference implementation's `time_calls.c` makes the same choices for a phase of 0 and the extra tick, and also accepts a phase above the cycle. It refuses a cycle of 2^31 ms or more, and calls a handler that a late interrupt finds due once, skipping the times it missed; this kernel calls it for each of them, because the specification states that the calls average the cycle. |
| `tk_cre_alm`, `tk_del_alm`, `tk_sta_alm` | A call to `tk_cre_alm` or `tk_del_alm` from an ISR returns `E_CTX` after the argument and ID checks. The timer trap calls a due handler once, with interrupts disabled, after the waits that end at the same tick and after the cyclic handlers due at it. `tk_sta_alm` with an `almtim` of 0 calls the handler before it returns, on the stack of its caller, and leaves the alarm stopped. Every `almtim` up to `UINT_MAX` ms is accepted. `TA_ASM` handlers are called as functions that take `exinf`. A handler must not turn interrupts on. See [kernel behavior](behavior.md#alarm-handlers). | [Time-management chapter](https://tron-forum.github.io/mtk3_spec_jp/time_management_functions.html); the reference implementation's `time_calls.c` makes the same choices for an `almtim` of 0 and the extra tick, and clears the started state before it calls a handler. It refuses an `almtim` of 2^31 ms or more, and enables the interrupts above the timer's level while a handler runs, which this kernel does not. |
| `tk_ref_alm` | `lfttim` is counted to the due time from the next tick edge, because the handler is called at a tick, and is 0 once that edge is at or after it. A stopped handler reports 0, which the specification leaves undefined. A handler is stopped before its call, so one that refers to itself sees `TALM_STP`. See [kernel behavior](behavior.md#alarm-handlers). | [Time-management chapter](https://tron-forum.github.io/mtk3_spec_jp/time_management_functions.html); the reference implementation's `time_calls.c` subtracts the same tick and returns 0 the same way, also for a stopped handler. |
| Microsecond calls | Handlers and waits end at a tick edge, and the clock calls return the clock as of the last tick with the nanoseconds since it in `ofs`, because the tick is 10 ms; the specification gives `tim_u` the resolution of the timer interrupt interval and says a handler starts at the timer interrupt after its time. A wait rounds its limit up to a millisecond. The part of a time below one millisecond that `tk_set_utc_u` or `tk_set_tim_u` sets is read back by the microsecond calls only, and a set in milliseconds clears it. `ofs` counts from the last tick edge, also right after a set in the middle of a tick. `tk_set_utc_u` and `tk_set_tim_u` return `E_PAR` for a negative time and one past the range of the clock, and `tk_cre_cyc_u` for a `cyctim_u` or `cycphs_u` above 2^63 − 1 µs, which the `E_PAR` description allows (a parameter that is invalid or unavailable); a `tk_sta_alm_u` time that puts the due time past the range of the counter never comes due. A call from an ISR or before the first task returns `E_CTX` for the clock calls, as the millisecond ones do. `tk_ref_cyc` and `tk_ref_alm` round the time left up to a millisecond and cut it at `UINT_MAX`. `tk_cre_cyc_u` returns `E_PAR` for a `cyctim_u` below 1000 µs, the least cycle of `tk_cre_cyc`, which the `E_PAR` description of the specification (a parameter that is invalid or unavailable) allows; a shorter cycle would make the timer trap call the handler up to 10000 times at one tick. The UTC clock and the operating time in microseconds stop at 2^63 − 1 µs, the range of `SYSTIM_U`, and the TRON time with the UTC clock, while the clock in milliseconds goes on. | [Time-management chapter](https://tron-forum.github.io/mtk3_spec_jp/time_management_functions.html) |
| `tk_del_tsk`, `tk_ter_tsk` | A call from an ISR returns `E_CTX` after the ID check, before the kernel looks at the task, and changes nothing; an ID out of range and `TSK_SELF` are `E_ID`. The specification marks the task-independent portion × for both calls. For `tk_ter_tsk` there is also a defect to avoid: the task that the handler interrupted could be the target, and the switch at the end of the handler would save the context of the ended task over a restart. See [kernel behavior](behavior.md#deleting-a-task-and-ending-another-task). | [Task-management chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_os_functions.html), [System Calls](https://tron-forum.github.io/mtk3_spec_jp/system_calls.html#system_call_possible_from_task_independent_portion); the reference implementation's `task_manage.c` makes no check of the context in either call, so a handler can delete a task and end one there. |
| `tk_can_wup`, `tk_rsm_tsk`, `tk_frsm_tsk` | A call from an ISR returns `E_CTX` after the ID check, before the kernel looks at the task, and changes nothing; an ID out of range and `TSK_SELF` are `E_ID`. The specification marks the task-independent portion × for all three, which makes their availability there implementation-dependent. See [kernel behavior](behavior.md#cancelling-wake-up-requests-and-suspending-tasks). | [Task-synchronization chapter](https://tron-forum.github.io/mtk3_spec_jp/task_dependent_synchronization_functions.html), [System Calls](https://tron-forum.github.io/mtk3_spec_jp/system_calls.html#system_call_possible_from_task_independent_portion); the reference implementation's `task_sync.c` makes no check of the context in any of them, so a handler can call them there. |
| `tk_del_flg`, `tk_ref_flg`, `tk_ref_sem`, `tk_ref_mbx` | A call from an ISR, with interrupts disabled or before the first task is allowed and behaves as in a task. The specification marks the task-independent portion × for all four, which makes their availability there implementation-dependent, and the kernel has no reason to refuse them (see [implementation-dependent calls from a handler](../developer/notes/isr-api-evaluation.md)). A refusal writes nothing into the packet. See [kernel behavior](behavior.md#deleting-and-referring-to-event-flags-semaphores-and-mailboxes). | [Synchronization and communication chapter](https://tron-forum.github.io/mtk3_spec_jp/synchronzation_and_communication_functions.html), [System Calls](https://tron-forum.github.io/mtk3_spec_jp/system_calls.html#system_call_possible_from_task_independent_portion) |
| Mutex calls | A call from an ISR returns `E_CTX` after the argument checks and changes nothing; `tk_loc_mtx` also returns it with interrupts disabled or before the first task, as the wait calls do. The specification marks all five calls as not allowed in the task-independent portion. | [Mutex section](https://tron-forum.github.io/mtk3_spec_jp/extended_synchronization_and_communication_functions.html), [error-code adaptation rules](https://tron-forum.github.io/mtk3_spec_jp/list_of_error_codes.html) |
| Mutex priority order | When a mutex changes the priority of a task, the specification leaves the order among tasks of the new priority open. A running task keeps the first place of its level, and other tasks go to the end. Two tasks that wait for each other's mutex deadlock, and the kernel does not detect it. See [locking and unlocking mutexes](behavior.md#locking-and-unlocking-mutexes). | [Mutex section](https://tron-forum.github.io/mtk3_spec_jp/extended_synchronization_and_communication_functions.html) |
| `tk_cre_mpf` | Requires `TA_USERBUF`, because automatic allocation is unavailable, and returns `E_NOSPT` when the attribute is omitted, after the attribute check and before the check of the size and the address. Returns `E_PAR` for an `mpfcnt` or `blfsz` below 1, for a `blfsz` or a `bufptr` that is no multiple of the size of a pointer (4 bytes), for a NULL `bufptr`, for a pool of more than `INT_MAX` bytes, and for a pool whose end is above the highest address. Creation does not touch the buffer. See [creating, deleting and referring to fixed-size memory pools](behavior.md#creating-deleting-and-referring-to-fixed-size-memory-pools). | [Fixed-size memory pool creation](https://tron-forum.github.io/mtk3_spec_jp/memory_pool_management_functions.html#tk_cre_mpf) gives `E_PAR` for an invalid `mpfcnt`, `blfsz` or `bufptr` without saying which are invalid, and the [error-code adaptation rules](https://tron-forum.github.io/mtk3_spec_jp/list_of_error_codes.html) cover the unsupported `TA_USERBUF` omission. The reference implementation's `mempfix.c` returns `E_PAR` for the omission when it is built without an allocator, and also requires a `blfsz` that is a multiple of the size of its free-list link. |
| `tk_cre_mpl` | Requires `TA_USERBUF`, because automatic allocation is unavailable, and returns `E_NOSPT` when the attribute is omitted, after the attribute check and before the check of the size and the address. Returns `E_PAR` for an `mplsz` below 16 or that is no multiple of 8, for a NULL `bufptr` or one that is no multiple of 8, and for a pool whose end is above the highest address. The pool keeps a header of 8 bytes in the buffer in front of each area, the first one included, so a pool of `mplsz` bytes holds a block of `mplsz - 8` bytes at most. Creation writes the first header and nothing else. See [creating, deleting and referring to variable-size memory pools](behavior.md#creating-deleting-and-referring-to-variable-size-memory-pools). | [Variable-size memory pool creation](https://tron-forum.github.io/mtk3_spec_jp/memory_pool_management_functions.html#tk_cre_mpl) gives `E_PAR` for an invalid `mplsz` or `bufptr` without saying which are invalid, and the [error-code adaptation rules](https://tron-forum.github.io/mtk3_spec_jp/list_of_error_codes.html) cover the unsupported `TA_USERBUF` omission. The reference implementation's `mempool.c` returns `E_PAR` for the omission when it is built without an allocator, requires an `mplsz` that is a multiple of the unit of its areas, and keeps the header of the first area in its control block, so the whole buffer is free space there. |
| `tk_get_mpf`, `tk_rel_mpf` | `tk_get_mpf` returns `E_PAR` for a NULL `p_blf` after the ID check, because the call would write through it. Which free block it takes is not promised. `tk_rel_mpf` returns `E_PAR` for an address that is not the start of a block that the pool has handed out, and does not detect a block that a task returns twice. See [getting and releasing fixed-size memory blocks](behavior.md#getting-and-releasing-fixed-size-memory-blocks). | [Fixed-size memory block acquisition](https://tron-forum.github.io/mtk3_spec_jp/memory_pool_management_functions.html#tk_get_mpf) gives `E_PAR` for a time limit below `TMO_FEVR` only. [Fixed-size memory block return](https://tron-forum.github.io/mtk3_spec_jp/memory_pool_management_functions.html#tk_rel_mpf) gives `E_PAR` for an invalid `blf` and for a return to another pool, leaves it to the implementation whether it detects the return to another pool, and does not say whether a block returned twice is an invalid `blf`. The reference implementation's `mempfix.c` does not check `p_blf`, and refuses an address outside its buffer or off a block boundary, so it too misses a block returned twice. |
| `tk_get_mpl`, `tk_rel_mpl`, `tk_ref_mpl` | `tk_get_mpl` returns `E_PAR` for a NULL `p_blk` after the ID check, because the call would write through it, for a `blksz` below 1, and for a `blksz` above `mplsz - 8` once the pool is known to exist, because no free area could ever hold it. It takes the smallest free area that holds the request, the one at the lowest address among equals. `tk_rel_mpl` returns `E_PAR` for an address that is not the start of a block that the pool has handed out and that is still out, so a block returned twice is refused, unless the pool has handed the same address out again. `frsz` and `maxsz` of `tk_ref_mpl` count each free area without its header of 8 bytes, so a block of `maxsz` bytes fits in a free area. See [getting and releasing variable-size memory blocks](behavior.md#getting-and-releasing-variable-size-memory-blocks). | [Variable-size memory block acquisition](https://tron-forum.github.io/mtk3_spec_jp/memory_pool_management_functions.html#tk_get_mpl) gives `E_PAR` for a time limit below `TMO_FEVR` only, and does not say which free area the call takes. [Variable-size memory block return](https://tron-forum.github.io/mtk3_spec_jp/memory_pool_management_functions.html#tk_rel_mpl) gives `E_PAR` for an invalid `blk` and for a return to another pool, and leaves the detection of the latter to the implementation. [Variable-size memory pool state](https://tron-forum.github.io/mtk3_spec_jp/memory_pool_management_functions.html#tk_ref_mpl) calls `frsz` the total size of the free areas and `maxsz` the size of the largest free area that a call can take at once. The reference implementation's `mempool.c` returns `E_PAR` for a `blksz` below 1 and, once the pool exists, above the size of the pool, does not check `p_blk`, and takes the free area closest in size. |
| Memory pool calls | A call from an ISR returns `E_CTX` after the argument checks and changes nothing; `tk_get_mpf` and `tk_get_mpl` also return it with interrupts or dispatch disabled or before the first task, also for `TMO_POL` and when a block or area is free, as the wait calls do. The other eight calls are allowed with interrupts disabled. The specification marks all ten calls as not allowed in the task-independent portion. See [creating, deleting and referring to fixed-size memory pools](behavior.md#creating-deleting-and-referring-to-fixed-size-memory-pools) and [creating, deleting and referring to variable-size memory pools](behavior.md#creating-deleting-and-referring-to-variable-size-memory-pools). | [Memory pool management chapter](https://tron-forum.github.io/mtk3_spec_jp/memory_pool_management_functions.html), [error-code adaptation rules](https://tron-forum.github.io/mtk3_spec_jp/list_of_error_codes.html). The reference implementation's `mempfix.c` and `mempool.c` refuse all ten calls with `E_CTX` also while interrupts or dispatch are disabled, which this kernel does not for the other eight. |
| `tk_ref_sys` | `TSS_DDSP` is reported only while `tk_dis_dsp` is in effect, so a task that only disabled interrupts gets `TSS_DINT` alone. In an ISR and before the first task starts, `sysstat` is `TSS_INDP` alone. `schedtskid` is the first task of the ready queue of the best priority. See [kernel behavior](behavior.md#system-state-and-dispatch). | [System state management chapter](https://tron-forum.github.io/mtk3_spec_jp/system_management_functions.html): the syntax of `sysstat` makes `TSS_DDSP` and `TSS_DINT` optional and independent of each other. The reference implementation's `misc_calls.c` also reports `TSS_DDSP` while interrupts are disabled, which this kernel does not, and reports `TSS_INDP` before the first task starts, as this kernel does. |
| `tk_ref_ver` | A call from an ISR returns `E_CTX` after the `E_PAR` check and writes nothing. `maker` and `prid` are `TKM_VER_MAKER` and `TKM_VER_PRID`, which an application sets in its `tsukumo_config.h` and which default to 0; `prver` and `prno` are 0, because the kernel has no value of its own for them. | [System state management chapter](https://tron-forum.github.io/mtk3_spec_jp/system_management_functions.html) marks the task-independent portion × for the call. It gives 0x0000 as `maker` and `prid` of the reference code, which the defaults of `TKM_VER_MAKER` and `TKM_VER_PRID` repeat, so a product sets its own maker code (assigned by TRON Forum) and product ID; the specification leaves `prver` and `prno` to the provider of the kernel. The reference implementation's `misc_calls.c` checks neither the pointer nor the context, and sets 0 in each field when there is no version information. |
| `tk_rot_rdq` | `TPRI_RUN` rotates the queue of the current priority of the running task, not its base priority; in an ISR, that of the task it interrupted. Before the first task starts, `TPRI_RUN` changes nothing, and a priority number rotates its queue without asking for a switch. See [kernel behavior](behavior.md#system-state-and-dispatch). | [System state management chapter](https://tron-forum.github.io/mtk3_spec_jp/system_management_functions.html): `TPRI_RUN` stands for the priority of the task in the running state, also in the task-independent portion. The reference implementation's `task_manage.c` rotates the queue of the best priority when an ISR passes `TPRI_RUN`, which differs only while a better task is ready and has not run yet. |
| `tk_dis_dsp`, `tk_ena_dsp` | A call before the first task starts returns `E_CTX`, as a call from an ISR does, because no task exists whose dispatch could be disabled. Both calls work with interrupts disabled and leave them disabled. While dispatch is disabled, a wait call returns `E_CTX` also with `TMO_POL`, as it does with interrupts disabled. The kernel also holds back a switch that a call made with interrupts disabled asked for before `tk_dis_dsp` and that the CPU would take after it. See [kernel behavior](behavior.md#system-state-and-dispatch). | [System state management chapter](https://tron-forum.github.io/mtk3_spec_jp/system_management_functions.html) lists `E_CTX` for the task-independent portion only, and for the wait calls that may block. The reference implementation's `cpuctl.c` refuses both calls also while interrupts are disabled, which this kernel does not, and before the first task starts, as this kernel does. |
| `tk_dis_wai`, `tk_ena_wai` | A call from an ISR returns `E_CTX` after the ID check, and for `tk_dis_wai` after the `waitmask` check, and changes nothing; an ID out of range and `TSK_SELF` are `E_ID`. `waitmask` takes `TTX_SVC` and every wait factor of the header except the reserved `TTW_CAL`, `TTW_ACP` and `TTW_RDV`; any other bit is `E_PAR`. `TTX_SVC` is stored and reported in `waitmask` and does nothing else, because the kernel has no extended SVC. See [kernel behavior](behavior.md#disabling-waits-with-tk_dis_wai). | [Task-synchronization chapter](https://tron-forum.github.io/mtk3_spec_jp/task_dependent_synchronization_functions.html) marks the task-independent portion × for both calls, and gives `E_PAR` for an invalid `waitmask` without saying which bits are invalid. The reference implementation has neither call. |
| Wait calls with a banned factor | `E_DISWAI` comes after the checks of the arguments (`cnt` above `maxsem`, `msgsz` above `maxmsz` and `blksz` above `mplsz - 8` included), the context and the object (`E_NOEXS`), and before the checks of the state of the object (the `E_OBJ` of a second task at a `TA_WSGL` flag, the `E_ILUSE` of a mutex that the caller holds) and before the request itself is looked at. So a poll, a queued wakeup request, an event that has occurred, a free block or area, a zero delay and a request that could be met at once all get it. A `TA_NODISWAI` object is exempt, and a ban of `TTW_SLP` or `TTW_DLY` always applies. `tk_dis_wai` does not end a wait for a `TA_NODISWAI` object, though it still stores the factor in `waitmask`. A `tk_wai_tev` has a factor for each event in its `waiptn`, and a ban of any of them applies. See [kernel behavior](behavior.md#disabling-waits-with-tk_dis_wai). | [Task-synchronization chapter](https://tron-forum.github.io/mtk3_spec_jp/task_dependent_synchronization_functions.html) says that a call that may enter a banned wait returns `E_DISWAI` even if it could be served without waiting, and that an object made with `TA_NODISWAI` refuses the ban. It does not say where `E_DISWAI` stands among the other errors, nor what a ban means for `tk_wai_tev`, which waits for several factors. The reference implementation has no wait disabling. |
| `tk_sig_tev`, `tk_wai_tev` | `tk_wai_tev` returns `E_PAR` for a `waiptn` that is 0 or has a bit above bit 7, and for a `tmout` below `TMO_FEVR`. It checks `E_PAR`, then `E_CTX`, then `E_DISWAI`, and looks at the events after them, so a context error or a ban wins over an event that has occurred. `tk_sig_tev` checks `E_ID`, `E_PAR`, `E_NOEXS` and `E_OBJ` in this order. `tk_sta_tsk` clears the events of the task. See [kernel behavior](behavior.md#task-events). | [Task-synchronization chapter](https://tron-forum.github.io/mtk3_spec_jp/task_dependent_synchronization_functions.html) gives `E_PAR` for an invalid `waiptn` or `tmout` without saying which are invalid, and does not order the errors. [Task-management chapter](https://tron-forum.github.io/mtk3_spec_jp/utk_os_functions.html) gives 0 as `tskevent` of a dormant task, and the specification does not say whether `tk_sta_tsk` clears the events. The reference implementation has no task events. |
| Task exception calls | `texatr` takes `TA_HLNG` and `TA_ASM`, which the kernel treats alike; any other bit is `E_RSATR`. A call from an ISR returns `E_CTX` after the checks of the ID and the arguments and changes nothing, an ID out of range and `TSK_SELF` being `E_ID`; `tk_ras_tex` also returns `E_CTX` with interrupts disabled and before the first task, as the wait calls do; `tk_end_tex` returns it before the first task, where no handler has started or the last one has ended, and in the handler of code 0. Every `texptn` is valid, so `E_PAR` is never returned for it, and no call returns `E_NOMEM`, because the record of the task keeps the handler. `tk_ras_tex` checks a dormant task (`E_OBJ`) before a task without a handler (`E_NOEXS`). The entry routine of the handler is `tkmc_tex_run`, written in C, and the handler of code 0 runs on the stack at its current depth. A handler starts also with dispatch disabled, and runs with dispatch disabled: `tk_end_tex(TRUE)` there starts the pending handler, as it does with dispatch enabled (the [difference](#differences) tells where). See [kernel behavior](behavior.md#task-exceptions). | [Task exception handling chapter](https://tron-forum.github.io/mtk3_spec_jp/task_exception_handling_functions.html) marks the task-independent portion × for all six calls, makes the detection of `E_CTX` in `tk_end_tex` implementation-dependent, gives `E_PAR` for an invalid `texptn` without saying which are invalid, assigns no system attribute to `texatr`, asks the kernel provider for the assembly entry routine of the handler, and resets the stack pointer for the handler of code 0 only where the user stack and the system stack are separate, which they are not here. It does not order the errors of `tk_ras_tex`, nor say whether a handler starts with dispatch disabled. The reference implementation has no task exceptions. |
| `tk_def_dev`, `tk_ref_idv` | A delete of a device that has an open descriptor is `E_BUSY`, as in the reference implementation; the specification lists `E_LIMIT` and `E_NOEXS` only, and the update of an open device is allowed. The specification fixes the ID of a subunit at `devid + n + 1` and allows 255 subunits, so the kernel spaces the IDs of devices 256 apart (`(index + 1) << 8`). A name is 1 to 8 ASCII letters and the logical name of the last subunit must fit 8 characters (`E_PAR`); the specification gives no error for a longer name. `drvatr` bits other than `TDA_OPENREQ`, `TDA_TMO_U` and `TDA_DEV_D` are `E_RSATR` (`TDA_DEV_D` would be `E_NOSPT` without `TK_SUPPORT_LARGEDEV`, which is true). An update of a device that has an open descriptor may not add or remove `TDA_DEV_D`: the call is `E_BUSY` and changes nothing, because the request packets of the descriptors have the layout of the driver (the specification lists no such error). `tk_def_dev` returns `E_CTX` in a handler, with dispatch disabled and before the first task, as `tk_evt_ssy` does, which it calls; `tk_ref_idv` refuses the handler and the code before the first task only. Interrupts disabled are allowed, and the event functions then run with them disabled. The events reach the subsystems in the order of the changes of the table, which the specification does not ask for: a task holds a lock from the change to the end of the event, another task that calls `tk_def_dev` waits for it (a `tk_rel_wai` does not end the wait), and an event function can call `tk_def_dev`, because the lock is recursive; the nested event then reaches every subsystem before the outer event reaches the later ones, so a later subsystem sees the inner device first. A caller with interrupts disabled cannot wait and does not take the lock, so it can overtake a task that is between its change and its event. The first task that has to wait takes a semaphore of the system for the lock (`E_LIMIT` before anything changes if none is left), and keeps it. The release wakes every waiter, and each looks at the lock again. A task that ends between its change and its event (in an event function, for example) never releases the lock, so the kernel releases it, with its depth, and wakes the waiters; a task that ends while it counts as a waiter (`tk_ter_tsk`, `tk_ext_tsk` or `tk_exd_tsk`, in the wait or just before or after it) is taken out of the count, because a count that stayed too high would make every later release signal the semaphore too often until a signal that would overflow it (`E_QOVR`) changes nothing and the real waiters sleep for good. A task that ends after a release woke it leaves no token, because the release hands its tokens to the tasks that wait in the semaphore; a task that counted itself and ends before it begins to wait leaves one spare token for each release that came in between, and each costs a later waiter one more look at the lock and no more. An event function that waits for a task that calls `tk_def_dev` deadlocks. The kernel has no default event message buffer, so `evtmbfid` is 0. The result of the event calls is ignored, as the registration has happened. The table holds `CFN_MAX_REGDEV` (8) devices; a full table is `E_LIMIT`. | [Device management functions](https://tron-forum.github.io/mtk3_spec_jp/device_management_functions.html) |
| `tk_rea_dev_du`, `tk_wri_dev_du`, `tk_srea_dev_d`, `tk_swri_dev_d`, `tk_wai_dev_u` | The reference implementation has none of these calls, so the specification is the only source. A `start_d` that a W cannot hold is `E_PAR` for a driver without `TDA_DEV_D`; the check comes after the descriptor is known to be open and before the open mode (`E_OACV`), because it needs the driver. The open mode also applies to attribute data. A limit in us for a driver without `TDA_TMO_U` is rounded up to whole ms, as the specification says, and is at most `INT_MAX` ms (about 24.8 days) because a `TMO` cannot hold more; the specification does not say what happens above that. The calls are `E_CTX` where the older ones are. | [Device management functions](https://tron-forum.github.io/mtk3_spec_jp/device_management_functions.html) |
| `tk_get_dev`, `tk_ref_dev`, `tk_oref_dev`, `tk_lst_dev` | The specification lists `E_NOEXS` for a `devid` that is not a device, and the reference implementation returns `E_ID` for one outside the table; the kernel returns `E_NOEXS` for every such ID, as `tk_evt_dev` does. A NULL `devnm` is `E_PAR` (`tk_get_dev`, `tk_ref_dev`), and a negative `start` or `ndev`, or a NULL `ldev` with an `ndev` above 0, is `E_PAR` in `tk_lst_dev`; the specification gives no error for them and the reference implementation returns `E_PAR` for the negative numbers only. The list is in the order of the table entries, which the specification leaves open, and an empty table gives `E_NOEXS` for `start` 0. The calls work with interrupts or dispatch disabled and in the quasi-task part, and return `E_CTX` in the task-independent portion, which the table of contexts marks, and before the first task, as the other calls do. See [kernel behavior](behavior.md#device-information). | [Device management functions](https://tron-forum.github.io/mtk3_spec_jp/device_management_functions.html) |
| Subsystem calls | `CFN_MAX_SSYID` and `CFN_MAX_SSYPRI` are both 16, which the specification allows as an implementation-defined maximum below 255. The IDs 1 to 9, reserved for μT-Kernel, are accepted, because the kernel defines no subsystem of its own. `ssyatr` must be 0 (`E_RSATR`), and `E_NOMEM` is never returned, because the table is static. A call from an ISR, and before the first task, returns `E_CTX` after the checks of the ID and the arguments; `tk_def_ssy` and `tk_ref_ssy` also work with interrupts disabled, and `tk_evt_ssy` returns `E_CTX` while dispatch is disabled. The order of equal priorities for ssid 0 is by ID. The task exceptions raised for a task in an event function wait until the outermost `tk_evt_ssy` call returns, as the specification asks. See [kernel behavior](behavior.md#subsystems). | [Subsystem management chapter](https://tron-forum.github.io/mtk3_spec_jp/subsystem_management_functions.html) allows a smaller maximum ID, leaves the order of equal priorities open, marks the task-independent portion × for all three calls, names dispatch disabled as `E_CTX` for `tk_evt_ssy` only, and does not say which checks come first. |

### The system time calls

The [time-management chapter](https://tron-forum.github.io/mtk3_spec_jp/time_management_functions.html)
marks `tk_set_utc`, `tk_get_utc`, `tk_set_tim`, `tk_get_tim` and `tk_get_otm`
as not available in the task-independent portion, and the specification's notes
on the API description format make detecting `E_CTX` implementation-dependent.
`SYSTIM` is a signed 64-bit millisecond count. The `E_PAR` of `tk_set_utc` and
`tk_set_tim` covers an invalid time without defining which times are invalid,
and the specification does not say what follows the largest value. It does not
say either whether `tk_set_tim` takes a time before 1985.

## Evidence gaps

### Interrupt nesting beyond two levels

Target evidence now covers external interrupts nested three to seven levels
deep on QEMU `virt`, with the two software-raised sources alternating (see the
[deep nesting record](../developer/notes/deep-interrupt-nesting-validation.md)).
Chains with more than two distinct active sources, and the stack use of
handlers other than the tested ones, remain outside the evidence.

### Outside the collected evidence

Bus behavior on a real device and operation with more than one hart are outside
the evidence collected here.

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

3. For focused target checks, run only the suites the inventory names:
   `task-create`, `task-restart`, `task-timer`, `wakeup-context`, `semaphore`,
   `event-flag`, `mailbox`, `message-buffer`, `interrupt`, `task-context`,
   `wait-context`, `system-time`, `task-priority`, `task-terminate`,
   `task-suspend`, `system-state`, `wait-disable`, `task-event`,
   `task-exception`, `subsystem`, `mbf-cost`, `mutex`, `mutex-cost`,
   `fixed-memory-pool` and `variable-memory-pool`.
   Pass `ctest -R` a regular expression that matches their CTest names
   (`qemu-<name>`). With the default instruction-count clock, each suite but
   `mbf-cost` and `mutex-cost`, which count instructions, also has a
   `qemu-<name>-hostclock` test, which the same expression matches.

### Compile the consumer snippets

To repeat a compile probe from the [review history](spec-conformance-history.md),
configure the `debug` preset, save the snippet as `consumer.c`, and run from
the repository root.

```shell
clang --target=riscv32-unknown-none-elf -march=rv32imac -mabi=ilp32 -ffreestanding -nostdinc -Iinclude -Ibuild/debug/include -fsyntax-only consumer.c
```

`-Ibuild/debug/include` finds the generated `tk/typedef.h`. Each snippet
reports the diagnostic its section describes. The interrupt-profile consumer
in the [history](spec-conformance-history.md#the-interrupt-profile-flags-disagreed-with-the-exported-calls)
now compiles. The history also has the standalone probe that reproduced the
original `EI` difference on QEMU.

### Recorded environment

The recorded runs used Windows x64, clang 21.1.8, CMake 4.3.1-msvc1, Unity
2.6.1 and a QEMU 9.2.50 development build.
