# Event flags, semaphores and mailboxes

This page tells you how `tk_wai_flg` clears a flag pattern, and what the delete
and reference calls of event flags, semaphores and mailboxes do. It also tells
you how long mailbox calls keep interrupts disabled.

## Waiting for event flags

`tk_wai_flg` accepts two clear modes, which apply after a successful wait:

| Mode         | What the wait clears   |
| ------------ | ---------------------- |
| `TWF_CLR`    | The full flag pattern. |
| `TWF_BITCLR` | The bits in `waiptn`.  |

You may use each mode alone. If you combine them, the call returns `E_PAR`. The
ID range check still takes precedence, so an out-of-range `flgid` returns `E_ID`
first.

## Deleting and referring to event flags, semaphores and mailboxes

`tk_del_flg`, `tk_ref_flg`, `tk_ref_sem` and `tk_ref_mbx` are not wait calls.

### Deleting

`tk_del_flg` deletes an event flag as `tk_del_sem` and `tk_del_mbx` delete
theirs. Every task that waits for the flag ends its wait with `E_DLT`. The call
asks for a task switch when a released task outranks the caller.

The control block goes back to the free list, so a later `tk_cre_flg` can return
the same ID. Until then, a call that names the ID returns `E_NOEXS`.

After `tk_del_mbx`, the messages that were still queued belong to the
application again. Their links are undefined, and sending a message again
overwrites them.

### Referring

`tk_ref_flg`, `tk_ref_sem` and `tk_ref_mbx` fill a packet with the state of one
object:

| Call         | Packet   | Fields                                                                        |
| ------------ | -------- | ----------------------------------------------------------------------------- |
| `tk_ref_flg` | `T_RFLG` | `exinf` as given to `tk_cre_flg`; `wtsk`; `flgptn`, the current bit pattern.  |
| `tk_ref_sem` | `T_RSEM` | `exinf` as given to `tk_cre_sem`; `wtsk`; `semcnt`, the number of free units. |
| `tk_ref_mbx` | `T_RMBX` | `exinf` as given to `tk_cre_mbx`; `wtsk`; `pk_msg`.                           |

`wtsk` is the first task on the wait queue, or 0 when no task waits. The first
task is:

- under `TA_TFIFO`, the task that began waiting first,
- under `TA_TPRI`, the task of the highest priority.

`pk_msg` is the message that `tk_rcv_mbx` takes next, or NULL when none is
queued. A mailbox holds no message while a task waits, so `pk_msg` is NULL
whenever `wtsk` is not 0.

### Errors of the reference calls

The calls check, in this order:

1. The ID: `E_ID`.
2. The packet is NULL: `E_PAR`.
3. The object does not exist: `E_NOEXS`.

A refusal writes nothing into the packet and changes nothing.

### Contexts

| Caller                              | Allowed | Notes                         |
| ----------------------------------- | ------- | ----------------------------- |
| Task with interrupts disabled       | Yes     | Interrupts stay as they were. |
| Start-up code before the first task | Yes     |                               |
| Interrupt handler                   | Yes     | See below.                    |

The specification leaves the availability of these four calls in an interrupt
handler to the implementation, and the kernel allows it (see
[calls from a handler](../interrupts.md#calls-from-a-handler)). From a handler,
`tk_del_flg` asks for the switch to a released task, which happens when the
outermost handler returns.

### Tests

| Tests                                                                                   | What they cover                                                                                                                        |
| --------------------------------------------------------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------- |
| `test/host/test_event_flag.c`, `test/host/test_semaphore.c`, `test/host/test_mailbox.c` | The calls on the PC.                                                                                                                   |
| `event-flag`, `semaphore` and `mailbox` QEMU suites                                     | The values a released task gets, and the switch that `tk_del_flg` asks for.                                                            |
| Handler probes of `test/isr_probes.h`                                                   | The four calls from a real timer trap (`task-context-isr`) and from the inner handler of a nest of two levels (`interrupt-depth-<n>`). |

## Interrupt-disabled time of mailbox calls

Most mailbox calls keep interrupts disabled for a time that does not depend on
how many messages are queued. The kernel does not limit that number.

A `TA_MPRI` mailbox queues messages by their priority `msgpri`, where a smaller
value is a higher priority. These cases take a time that does not depend on the
queue length:

- `tk_del_mbx` does not visit the queued messages.
- A `tk_snd_mbx` to a `TA_MPRI` mailbox appends the message without a scan when
  its priority is the same as or lower than that of the last queued one.
- A `TA_MPRI` message with a higher priority than every queued message goes to
  the head at the first step of the scan.

The exception is a `TA_MPRI` message that goes between two queued messages. The
kernel finds its place by a scan from the head, so the time grows with the
number of messages ahead of it. A constant time for this send would need one
queue per priority, and so a limit on `msgpri`, which the specification does
not give.

### Tests

The QEMU `mailbox-cost` suite checks the
[instruction budget](../../../test/cost.h) at the queue length `QUEUED` in
[mailbox_cost.c](../../../test/suites/mailbox_cost.c).
The [mailbox measurements](../../developer/notes/mailbox-di-budget.md) give
the measured counts and conditions. Hardware latency requires measurements
on the target.
