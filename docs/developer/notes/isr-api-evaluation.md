# Implementation-dependent calls from an interrupt handler

Does any implementation-dependent call need a restriction in an interrupt
handler? The specification makes twelve of this kernel's calls
implementation-dependent there, and the kernel allows them ([Calls from a
handler](../../kernel/interrupts.md#calls-from-a-handler)): `tk_cre_tsk`,
`tk_cre_sem`, `tk_cre_flg`, `tk_cre_mbx`, `tk_del_sem`, `tk_del_flg`,
`tk_del_mbx`, `tk_clr_flg`, `tk_snd_mbx`, `tk_ref_sem`, `tk_ref_flg` and
`tk_ref_mbx`. None of them needs a restriction; this note gives the reasons call
by call.

A restriction would need a reason of its own: a defect that a handler call
causes, or a cost in a handler that cannot be accepted. That the specification
leaves the choice to the implementation is not such a reason, and refusing a
call that works today breaks the code that uses it.

## Decision

None of the twelve calls needs a restriction. The kernel keeps allowing them all
in a handler, as the table in
[Interrupts](../../kernel/interrupts.md#calls-from-a-handler) shows, and no
follow-up ticket is needed for a restriction.

* No call can corrupt kernel state in a handler. Every one runs its whole body
  between `DI()` and `EI()`, and in a handler `EI()` restores the interrupts-off
  state that `DI()` saved. A handler call therefore never runs inside another
  kernel call, and another handler can only run between calls.
* No call costs more in a handler than in a task. A task may make the same
  calls with interrupts disabled, so the longest interrupts-off stretch they
  add is the same in both contexts. Refusing them in a handler would not
  shorten it.
* The one long path, `tk_snd_mbx` inserting by priority into a long queue,
  has the same bound in a task. The budget for it is already stated for 256
  queued messages (see
  [Interrupt-disabled time of a mailbox send into a long queue](mailbox-di-budget.md)).

## The calls

"Interrupts off" is the code between `DI()` and `EI()`; all of it runs with
interrupts disabled. The limits are those of
[include/sys/config.h](../../../include/sys/config.h): 32 tasks, 16
priorities.

| Call                                     | What it changes                                                                                                                       | Wakes a task     | Longest work with interrupts off                                                               | Measured                                                                                              | Tested from a handler                                                                                               |
| ---------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------- | ---------------- | ---------------------------------------------------------------------------------------------- | ----------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------- |
| `tk_cre_tsk`                             | Takes a task control block (TCB) from the free list and fills it (state DORMANT)                                                      | No               | Constant: no loop; one `memset` of the TCB's wait information                                  | No                                                                                                    | Return value and the new task (timer trap); the TCB reused after `tk_exd_tsk` (external interrupt); state on the PC |
| `tk_cre_sem`                             | Takes a semaphore control block from the free list                                                                                    | No               | Constant                                                                                       | No                                                                                                    | Return value (timer trap); the semaphore on the PC                                                                  |
| `tk_cre_flg`                             | Takes an event flag control block from the free list                                                                                  | No               | Constant                                                                                       | No                                                                                                    | Return value (timer trap); the flag on the PC                                                                       |
| `tk_cre_mbx`                             | Takes a mailbox control block from the free list; empty queues                                                                        | No               | Constant                                                                                       | No                                                                                                    | Return value (timer trap); the mailbox on the PC                                                                    |
| `tk_del_sem`                             | Ends every wait with `E_DLT`; returns the block to the free list                                                                      | Yes, all waiters | One `tkmc_complete_wait` per waiter (up to 32), then a scan of 16 ready queues                 | No                                                                                                    | Deleting a semaphore with no waiter (timer trap, PC)                                                                |
| `tk_del_mbx`                             | Ends every wait with `E_DLT`; returns the block to the free list; does not walk the messages                                          | Yes, all waiters | As `tk_del_sem`; independent of the queued messages                                            | From a task, with no waiter: within 100 instructions of each other with 0 and 256 queued messages     | Deleting a mailbox with no waiter (timer trap, PC)                                                                  |
| `tk_del_flg`                             | Ends every wait with `E_DLT`; returns the block to the free list                                                                      | Yes, all waiters | As `tk_del_sem`                                                                                | No                                                                                                    | Deleting a flag with no waiter (timer trap, nest of two levels, PC)                                                 |
| `tk_clr_flg`                             | One word of the flag pattern                                                                                                          | No               | Constant                                                                                       | No                                                                                                    | The cleared pattern, read back by a poll (timer trap, PC)                                                           |
| `tk_snd_mbx`, FIFO mailbox               | Appends to the message queue                                                                                                          | No               | Constant                                                                                       | Not as a case of its own                                                                              | Queued message received afterwards (timer trap); order (PC)                                                         |
| `tk_snd_mbx`, priority mailbox           | Inserts by message priority                                                                                                           | No               | A scan of the messages ahead of the new one; the kernel does not limit the queue length        | From a task: 7167 instructions at `debug`, 1079 at `minsizerel`, for an insert before the last of 256 | Priority order (PC)                                                                                                 |
| `tk_snd_mbx`, a receiver waits           | Hands the message to the first receiver                                                                                               | Yes, one         | Constant, then a scan of 16 ready queues; the queue is empty when a receiver waits             | No                                                                                                    | Wake, message and deferred switch (PC); a receiver woken by an external interrupt handler (QEMU)                    |
| `tk_ref_sem`, `tk_ref_flg`, `tk_ref_mbx` | Nothing: copies `exinf`, the first waiter's ID and one value (count, pattern or the first message's address) into the caller's packet | No               | Constant: reads the head of the wait queue and, for the mailbox, of the message queue; no loop | No                                                                                                    | The reported fields (timer trap, nest of two levels); the refusals and a call with no current task (PC)             |

The tests named in the last column are `isr_probes_compatible_calls` in
[test/isr_probes.h](../../../test/isr_probes.h), which
[test/suites/task_context.c](../../../test/suites/task_context.c) runs from
the real timer trap, the external interrupt handlers of
[test/suites/interrupt.c](../../../test/suites/interrupt.c)
(`restarting_handler`, `mailbox_handler`) and
[test/host/test_isr_context.c](../../../test/host/test_isr_context.c) (PC
tests in interrupt context). The measured values come from
[mailbox-di-budget.md](mailbox-di-budget.md) and the `mailbox-cost` suite.

### Calls that wake tasks

`tk_del_sem`, `tk_del_flg`, `tk_del_mbx` and `tk_snd_mbx` to a waiting receiver
end waits through `tkmc_complete_wait()`. In a handler, the switch to a woken
task waits for the outermost trap exit. The call raises the software interrupt
(`dispatch()`), which is not taken while a trap runs: a nested external
interrupt masks it until the outermost exit. The outermost exit then switches.
This is the same deferred switch as for `tk_sig_sem` and `tk_set_flg`, which the
specification requires in a handler.

`tkmc_complete_wait()` runs in constant time for these calls. Only a
semaphore wait that ends with `E_TMOUT` or `E_RLWAI` walks the other waiters,
and deletion ends waits with `E_DLT`.

The cost of a deletion with waiters is not measured. Reading the code suggests
that a deletion does less work for each released wait than the timer handler,
which also scans the timer queue for each wait it ends. The timer handler's
worst case of 31 ended waits is measured, and is within the budget (see [Timer
handler instruction budget and worst case](timer-delay-budget.md)).

### A handler that runs while a task enters a wait

`tk_rcv_mbx` and `tk_wai_sem` put the calling task on the wait queue and raise
the software interrupt with interrupts disabled, then enable them before the
switch happens. An external interrupt taken in that gap may call `tk_snd_mbx`,
`tk_del_mbx` or `tk_del_sem` on the same object. The call finds the task on
the wait queue and makes it ready, and the task reads the result of its wait
when it runs again. The code handles this order; no test makes this exact
interleaving.

## Not covered here

* Calls from a nested handler. A handler with interrupts enabled can be
  interrupted only between kernel calls, as above, and the switch still waits
  for the outermost exit. Since this evaluation, the `interrupt-depth-<n>`
  suites run the twelve calls from the inner handler of a nest of two levels,
  as the timer trap runs them: `tk_snd_mbx` to a FIFO mailbox with no receiver,
  and the deletions with no waiter. See
  [Calls from a handler](../../kernel/interrupts.md#calls-from-a-handler).
  Deeper nests are not tested.
* Deletion with waiters from a handler is not tested. That is a gap in the
  tests, not a reason for a restriction.
* The cost on hardware. The numbers above are QEMU instruction counts measured
  from a task.

## Sources

The table is based on these places in the code:

* `DI()` and `EI()`: [include/sys/interrupt.h](../../../include/sys/interrupt.h).
* Bodies: `tk_cre_tsk` in [kernel/task.c](../../../kernel/task.c);
  `tk_cre_sem`, `tk_del_sem` and `tk_ref_sem` in
  [kernel/semaphore.c](../../../kernel/semaphore.c); `tk_cre_flg`,
  `tk_del_flg`, `tk_clr_flg` and `tk_ref_flg` in
  [kernel/event_flag.c](../../../kernel/event_flag.c);
  `tk_cre_mbx`, `tk_del_mbx`, `tk_snd_mbx`, `tk_ref_mbx`, `insert_msg_pri` and
  `pop_waiting_receiver` in [kernel/mailbox.c](../../../kernel/mailbox.c).
  The `wtsk` of the three `tk_ref_xxx` calls comes from
  `tkmc_first_waiter_id()` in [kernel/task.h](../../../kernel/task.h).
* `tkmc_complete_wait()` and `tkmc_get_highest_priority_task()`:
  [kernel/task.c](../../../kernel/task.c). `dispatch()`:
  [kernel/dispatch.h](../../../kernel/dispatch.h).
* The deferred switch at the outermost trap exit:
  [kernel/asm/rv32/start.S](../../../kernel/asm/rv32/start.S) and
  [Interrupts](../../kernel/interrupts.md).
