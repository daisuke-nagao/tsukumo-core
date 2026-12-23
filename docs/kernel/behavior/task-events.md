# Task events

Each task has eight events, numbered 1 to 8. `tk_sig_tev(tskid, tskevt)` makes
event `tskevt` occur in a task, and `tk_wai_tev(waiptn, tmout)` waits until one
of the events in `waiptn` has occurred. `TK_SUPPORT_TASKEVENT` is true.

## Event bits and state

Event n is bit n - 1 of these values:

- `waiptn`,
- the value that `tk_wai_tev` returns,
- `tskevent` in `tk_ref_tsk`.

The kernel keeps whether an event has occurred, not how often. A second
`tk_sig_tev` for an event that has occurred changes nothing.

`tk_ref_tsk` reports 0 events for a dormant task. `tk_sta_tsk` clears the events,
so a task that ended with events set starts without them.

## Sending an event with tk_sig_tev

### Effect on the receiving task

If the task waits in `tk_wai_tev` for the event, `tk_sig_tev` ends its wait. The
kernel clears the events that the task waited for. The `tk_wai_tev` call returns
the events that had occurred at that moment, the new one included.

The task becomes ready, and runs before `tk_sig_tev` returns if it outranks the
caller. After a call from an ISR, the switch comes when the ISR ends. A task that
waits and is also suspended (`TTS_WAS`) becomes suspended (`TTS_SUS`).

An event that occurs after the wait has ended stays set, also while the task has
not run yet. If the task waits for other events, or for another
[factor](tasks.md#wait-factors), the event is set and the wait goes on.

### Contexts

`tk_sig_tev` does not wait, so a task, a task with interrupts disabled and an ISR
may call it. `TSK_SELF` names the calling task, and is `E_ID` from an ISR or
before the first task (see [TSK_SELF](../api-support-status.md#tsk_self)).

### Errors

`tk_sig_tev` checks in this order, and a refusal changes nothing:

1. The ID: `E_ID`.
2. `tskevt` is a number outside 1 to 8: `E_PAR`.
3. The task does not exist: `E_NOEXS`.
4. The task is dormant: `E_OBJ`.

## Waiting for an event with tk_wai_tev

### Order of checks

`tk_wai_tev` checks, in this order:

1. `E_PAR` for a `waiptn` that is 0 or has a bit above bit 7, and for a `tmout`
   below `TMO_FEVR`.
2. `E_CTX`, by the [rules of the wait calls](../behavior.md#context-rules-for-wait-calls).
3. `E_DISWAI`, when the task banned the factor of an event in `waiptn`.
4. An event in `waiptn` has occurred. The call does not wait: it clears the
   events in `waiptn` and returns the events that had occurred before it
   cleared them, those that are not in `waiptn` too.
5. `E_TMOUT` for `TMO_POL`.
6. Otherwise the task waits for at most `tmout`.

### While the task waits

In `tk_ref_tsk`, a task that waits has in `tskwait` the factors `TTW_EV1` to
`TTW_EV8` of the events in `waiptn`, and 0 in `wid`.

### Ending a wait

| The wait ends when                                | The call returns                                                                        | Events                            |
| ------------------------------------------------- | --------------------------------------------------------------------------------------- | --------------------------------- |
| `tk_sig_tev` sends one of the events              | The events that had occurred before the kernel cleared them, as in step 4 of the checks | The events waited for are cleared |
| `tmout` runs out                                  | `E_TMOUT`                                                                               | Unchanged                         |
| `tk_rel_wai` releases the task                    | `E_RLWAI`                                                                               | Unchanged                         |
| `tk_dis_wai` bans the factor of one of the events | `E_DISWAI`                                                                              | Unchanged                         |

The specification does not say what a ban means for a wait with several factors.
The kernel refuses or ends the wait when any of them is banned (see
[disabling waits](tasks.md#disabling-waits-with-tk_dis_wai)).

## Tests

| Test                                                             | What it checks                                                                                                                                                                                                                    |
| ---------------------------------------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `test/host/test_task_event.c`, on the PC                         | The bit of each event, the order of the checks in each context, `TSK_SELF`, the value and the events left after each end of a wait, the factors, the ban and the switches that `tk_sig_tev` asks for.                             |
| `test/host/test_wait_context.c`, `test/host/test_wait_disable.c` | The checks that every wait call shares.                                                                                                                                                                                           |
| `task-event` QEMU suite                                          | What a task gets back when `tk_sig_tev` releases it, from a task and from an alarm handler, when it times out and when `tk_rel_wai` releases it; a released task that was suspended stays suspended; a restart clears the events. |
| `wait-context` and `wait-disable` suites                         | They include `tk_wai_tev`.                                                                                                                                                                                                        |
