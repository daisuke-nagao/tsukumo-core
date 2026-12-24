# Message buffers

This page tells you how a message buffer stores messages, in which order senders
and receivers wait, and what `tk_ref_mbf` reports.

## Message buffer creation and deletion

### Attributes and storage

`tk_cre_mbf` requires `TA_USERBUF`. Without it, the call returns `E_NOSPT`. The
call also accepts `TA_TFIFO` or `TA_TPRI`, and `TA_NODISWAI` (see
[disabling waits](tasks.md#disabling-waits-with-tk_dis_wai)).

You own the storage and must keep it valid until `tk_del_mbf` succeeds.

| Parameter | Rule                                                                                                      |
| --------- | --------------------------------------------------------------------------------------------------------- |
| `bufsz`   | Zero is valid.                                                                                            |
| `bufptr`  | For a positive `bufsz`, points to at least `bufsz` bytes. Needs no alignment. Ignored for a zero `bufsz`. |
| `maxmsz`  | Must be positive. May exceed `bufsz`.                                                                     |

### Contexts and effects

Creation and deletion are task-context operations and preserve the caller's
interrupt state. They leave your storage untouched. Creation starts the ring
empty, so a buffer that you create again over the same storage holds none of
the messages of a deleted one.

## Message buffer send and receive

`tk_snd_mbf` copies a message into the ring buffer at `bufptr`. `tk_rcv_mbf`
copies the oldest message out and returns its size. Tasks receive messages in
the order they were sent.

The microsecond forms `tk_snd_mbf_u` and `tk_rcv_mbf_u` are provided too (see
[microsecond calls](system-time.md#microsecond-calls)).

### Space in the ring

Each message takes 4 bytes for its size and `msgsz` bytes for its body, with no
padding. A message therefore fits when the free space is at least `4 + msgsz`
bytes.

A ring of `bufsz` bytes holds no message of more than `bufsz - 4` bytes. Such a
message never fits, although `tk_cre_mbf` accepts it when `maxmsz` allows it.

The kernel copies bytes one at a time, so neither `bufptr` nor `msg` need be
aligned. The ring wraps at its end, and a message may be split across the end.
`tk_rcv_mbf` writes only the bytes of the message, so `msg` must hold `maxmsz`
bytes.

### Contexts and disabled waits

Both calls are wait calls (see
[context rules for wait calls](../behavior.md#context-rules-for-wait-calls)).
They return `E_CTX`, even for `TMO_POL`:

- from an ISR,
- from a task with interrupts or dispatch disabled,
- with no current task.

A task that banned `TTW_SMBF` or `TTW_RMBF` with `tk_dis_wai` gets `E_DISWAI`
after the checks of the arguments, the context and the buffer, even when the
call could finish at once. A buffer made with `TA_NODISWAI` does not refuse the
call (see [disabling waits](tasks.md#disabling-waits-with-tk_dis_wai)).

A call that needs no wait succeeds whatever its `tmout`, unless the caller
banned the wait with `tk_dis_wai`.

### Receiving

A receive can find no message, in the ring or from a
[waiting sender](#waiting-senders-and-the-ring). It then returns `E_TMOUT` for
`TMO_POL`, and with any other `tmout` the task waits. Receivers wait in the
order they began, also under `TA_TPRI`, which orders senders only.

A send to a buffer with a waiting receiver copies the message straight into the
first receiver's `msg`, not through the ring, and succeeds even for `TMO_POL`.
That is how a ring of size 0 passes a message, and how a message larger than
the ring passes.

### Sending

With no receiver waiting, a send goes into the ring at once only when the
message fits and no sender waits before it. No sender waits before it when:

- no sender waits, or
- the buffer is `TA_TPRI` and the send has a higher priority than the first
  sender.

Otherwise the call returns `E_TMOUT` for `TMO_POL` and changes nothing. With any
other `tmout` the task waits.

Senders wait in the order they began under `TA_TFIFO`. Under `TA_TPRI` they wait
by priority, then in the order they began. `msg` must stay valid while the
sender waits: the kernel copies it when the message goes into the ring or to a
receiver, not when the send begins.

### Waiting senders and the ring

A receive sends the messages of the waiting senders into the ring, first sender
first, as long as they fit. It stops at the first message that does not fit: a
later, shorter message does not go ahead of it.

A receive that finds the ring empty while a sender waits takes the message
straight from the first sender, and succeeds even for `TMO_POL`. That is how a
ring of size 0 passes a message when the send comes first, and how a message
larger than the ring passes then.

### Ending a wait

| Cause                 | Result     |
| --------------------- | ---------- |
| `tmout` runs out      | `E_TMOUT`  |
| `tk_rel_wai`          | `E_RLWAI`  |
| `tk_dis_wai`          | `E_DISWAI` |
| The buffer is deleted | `E_DLT`    |

These apply to receive waits and send waits. When a receive wait ends this way,
nothing is written to `msg`. When a send wait ends this way, the message is not
sent.

### When the first sender leaves

The first sender can leave its wait without its message sent: with `E_TMOUT`,
`E_RLWAI` or `E_DISWAI`, or because `tk_ter_tsk` ends the task. The messages of
the senders behind it then go into the ring at once, in the same way: first
sender first, while they fit.

A time-out does this in the timer interrupt, and `tk_rel_wai` from a handler
does it in that handler. Their time therefore grows with the bytes sent (see
[mbf-di-budget.md](../../developer/notes/mbf-di-budget.md) and
[timer-delay-budget.md](../../developer/notes/timer-delay-budget.md)).

When a sender behind the first one leaves, no message goes into the ring, as the
first one still does not fit. A delete puts no message into the ring either.

## Message buffer state

`tk_ref_mbf` returns the state of a message buffer in a `T_RMBF` packet:

| Field             | Meaning                                                                |
| ----------------- | ---------------------------------------------------------------------- |
| `exinf`, `maxmsz` | As given to `tk_cre_mbf`.                                              |
| `wtsk`            | The first task waiting to receive, or 0 when none waits.               |
| `stsk`            | The first task waiting to send, or 0 when none waits.                  |
| `msgsz`           | The size of the message the next receive takes. See [`msgsz`](#msgsz). |
| `frbufsz`         | The free bytes of the ring. It is 0 for a ring of size 0.              |

Under `TA_TPRI` the first sender is the one of the highest priority, and the
first receiver is still the one that began first.

### `msgsz`

The next receive takes one of these messages:

- the oldest message in the ring, or
- when the ring is empty, the message of the first waiting sender, which the
  receive takes straight from that sender.

In the second case, a ring of size 0, or one too small for the message, reports
the message waiting to be passed. With neither message, `msgsz` is 0. While a
task waits to receive, the ring is empty and no task waits to send, so `msgsz`
is 0 whenever `wtsk` is not 0.

The second case differs from the specification, which describes `msgsz` as 0
when the message queue is empty. See [tk_ref_mbf in the
specification](https://tron-forum.github.io/mtk3_spec_jp/extended_synchronization_and_communication_functions.html#tk_ref_mbf).

### Errors and contexts

`tk_ref_mbf` is not a wait call.

| Caller                              | Result                             |
| ----------------------------------- | ---------------------------------- |
| Task with interrupts disabled       | Allowed. Interrupts stay disabled. |
| Start-up code before the first task | Allowed.                           |
| ISR                                 | `E_CTX`                            |

It returns `E_PAR` for a NULL packet. When it refuses, it writes nothing into
the packet.
