# Interrupt-disabled time of a message buffer send and receive

How long do `tk_snd_mbf()` and `tk_rcv_mbf()` keep interrupts disabled? The
time grows with the message and with the waiting senders that a receive serves,
and the kernel promises 31250 instructions only under the conditions in the
[summary](#summary). Read this note before
you change the copy or the handling of waiting senders in
[message_buffer.c](../../../kernel/message_buffer.c), or when you need to know
how long a message buffer call keeps interrupts disabled.

## Summary

- `tk_snd_mbf()` and `tk_rcv_mbf()` copy the message one byte at a time with
  interrupts disabled, so the time grows with the message: about 23
  instructions per byte in `debug` and about 11 in the optimized presets.
- A receive that frees room in the ring also sends the messages of the waiting
  senders into it, as many as fit, so its time also grows with the number of
  senders it sends: about 566 instructions per sender of 5 bytes in `debug`,
  and 171 to 215 in the optimized presets.
- When the first waiting sender leaves without its message sent, the messages
  behind it go into the ring in the same way.
  - If it leaves by `tk_rel_wai()`, from a task or a handler, that call sends
    them with interrupts disabled: the same send as after a receive, without
    the receive's own copy, and not measured on its own.
  - If it leaves by its time limit, the timer handler sends them; see
    [timer-delay-budget.md](timer-delay-budget.md#message-buffer-senders).
- Three more calls send the messages in the same way, with interrupts disabled.
  None of them is measured on its own:
  - `tk_chg_pri()`, called from a task, when it makes a waiting sender the first
    one.
  - `tk_ter_tsk()`, when it ends the first waiting sender.
  - `tk_dis_wai()`, when it ends the wait of the first waiting sender.
- The budget is 31250 instructions for one call, the budget of the timer
  handler in [timer-delay-budget.md](timer-delay-budget.md) and of the mailbox
  send in [mailbox-di-budget.md](mailbox-di-budget.md).
- The kernel promises the budget for messages of up to 256 bytes
  (`PROMISED_MESSAGE` in `test/suites/mbf_cost.c`) for these calls:
  - A send.
  - A receive that sends no waiting message into the ring after it, as in a ring
    of size 0 or one too small for the next waiting message.
  - The receive that sends waiting messages in the case below.
- A send or receive of 256 bytes through the ring took at most 6426 instructions
  (21% of the budget) in `debug` and at most 3002 (9.6%) in `minsizerel`.
- For a receive that sends waiting messages, the kernel promises the budget in
  the case below: a receive of 256 bytes that then sends the messages of 29
  waiting senders, 5 bytes each. It took 22967 instructions (73%) in `debug`
  and 9269 (30%) in `minsizerel`.
- A send to a task that waits to receive, and a receive from a task that waits
  to send, copy the message straight between the tasks, which costs less than
  a copy through the ring: 4802 and 4837 instructions for 256 bytes in
  `debug`, 1513 and 1524 in `minsizerel`. A ring of size 0 costs the same.
- Where the message lies in the ring makes almost no difference: a split of
  the 4-byte size or of the body at the end of the ring adds at most 4
  instructions.
- The kernel does not limit the message size beyond `maxmsz`, nor the room a
  receive leaves for waiting senders beyond `bufsz`. A larger message or ring
  is not refused; only the promise ends.
- These are QEMU instruction counts. Hardware latency requires
  target-specific measurement.

## What is promised for waiting senders

A receive sends waiting messages into the room the ring has after it, so the
copy grows with that room and the number of senders that fit in it. The case
`mbf_receive_sending_most_waiting_senders_stays_within_budget` fixes both. Its
named constants are the conditions of the promise:

| Constant           | Value | Meaning                                                                                         |
| ------------------ | ----- | ----------------------------------------------------------------------------------------------- |
| `PROMISED_MESSAGE` | 256   | The message the receive takes from the ring.                                                    |
| `CHAIN_MAXMSZ`     | 256   | `maxmsz` of the buffer.                                                                         |
| `CHAIN_SENDERS`    | 29    | The senders that wait, all of which the receive sends.                                          |
| `CHAIN_MESSAGE`    | 5     | The message of each sender.                                                                     |
| `CHAIN_RING_BYTES` | 261   | `bufsz`: room for the 256-byte message, and for exactly 29 messages of 5 bytes once it is gone. |

At first the ring holds only the 256-byte message, and no sender fits beside
it. The receive empties the ring and fills it again with all 29 messages.
`CHAIN_MESSAGE` is the longest message for which all 29 fit after a receive of
256 bytes in any ring where none of them fits before it.

The kernel lets 30 tasks wait to send while a task receives (`CFN_MAX_TSKID`
less the idle task and the receiver). The suite measures 29, one fewer,
because its runner takes a task too. One more sender adds the per-sender count
of the table below.

## What is measured

`qemu-mbf-cost` (`test/suites/mbf_cost.c`) reads `minstret` before and after
one call made by a task, with no tick handler in between. None of the measured
calls waits, and each keeps interrupts disabled from after its argument checks
to its return, so the count covers that section and the few instructions
around it. (A call that waits enables interrupts while it waits.)

Each send and receive of a 256-byte message is measured in a 1024-byte ring
where the message lies in one piece, with its size split at the end of the
ring, and with its body split there. A message of 1 byte and one of 256 bytes
give the cost of one byte. Before each measured send the case checks where the
ring's next write is, and afterwards that the size went there; after the
receive it checks the bytes, so a measured call that took another path fails.

A send of 256 bytes to a waiting receiver is measured in the 1024-byte ring and
in a ring of size 0. The receiver has a lower priority than the measuring task,
so the send makes it ready without switching to it, and the count is the send
alone. A receiver of a higher priority adds the request for the switch, a few
instructions, before interrupts are enabled again. After the send the case
checks that the ring is untouched, and after the receiver ran, the size and
bytes it got.

A receive of 256 bytes from a waiting sender is measured in a 16-byte ring,
too small for the message, and in a ring of size 0, where the send came first.
The sender has a lower priority, as the receiver above. The case checks that
the ring is untouched and that the sender got `E_OK`.

The receive that sends waiting messages is measured with 1, 2 and 29 senders in
the ring of the promise. Before the receive, the case walks the send queue to
check that the senders wait in the order they began. After the receive, it
checks that every sender got `E_OK`, that the senders woke in that order, and
that the ring holds their messages in the same order. The senders after the
second may each cost, on average, at most 8 instructions more than the second. A
cost per sender that grows with the number of waiting senders therefore fails
the case even where the budget would still hold.

## Results

The counts were measured with clang 20.1.7 and QEMU 11.1.0 (`virt`,
`-icount shift=5`). They are the same in every run of a build. They change with
the compiler, the build options and the kernel source, so measure them again
after such a change.

Through the ring, 256 bytes:

| Preset               | Send, in one piece | Send, size split | Send, body split | Receive, in one piece | Receive, size split | Receive, body split | Per byte |
| -------------------- | ------------------ | ---------------- | ---------------- | --------------------- | ------------------- | ------------------- | -------- |
| `debug`              | 6422               | 6426             | 6426             | 6381                  | 6385                | 6385                | 23       |
| `debug-lto`          | 6403               | 6406             | 6406             | 6360                  | 6363                | 6363                | 23       |
| `release`            | 2980               | 2980             | 2980             | 2977                  | 2977                | 2977                | 11       |
| `release-lto`        | 2969               | 2969             | 2969             | 2973                  | 2973                | 2973                | 11       |
| `relwithdebinfo`     | 2980               | 2980             | 2980             | 2977                  | 2977                | 2977                | 11       |
| `relwithdebinfo-lto` | 2969               | 2969             | 2969             | 2973                  | 2973                | 2973                | 11       |
| `minsizerel`         | 3002               | 3002             | 3002             | 2996                  | 2996                | 2996                | 11       |
| `minsizerel-lto`     | 2994               | 2994             | 2994             | 2994                  | 2994                | 2994                | 11       |

Straight between tasks, and a receive that sends waiting messages:

| Preset               | Send to a waiting receiver | Receive from a waiting sender | Receive, 1 sender | Receive, 29 senders | Per sender |
| -------------------- | -------------------------- | ----------------------------- | ----------------- | ------------------- | ---------- |
| `debug`              | 4802                       | 4837                          | 7119              | 22967               | 566        |
| `debug-lto`          | 4778                       | 4811                          | 7090              | 22686               | 557        |
| `release`            | 1505                       | 1517                          | 3199              | 8491                | 189        |
| `release-lto`        | 1466                       | 1485                          | 3167              | 7955                | 171        |
| `relwithdebinfo`     | 1505                       | 1517                          | 3199              | 8491                | 189        |
| `relwithdebinfo-lto` | 1467                       | 1485                          | 3167              | 7955                | 171        |
| `minsizerel`         | 1513                       | 1524                          | 3249              | 9269                | 215        |
| `minsizerel-lto`     | 1478                       | 1495                          | 3220              | 8736                | 197        |

The copies straight between tasks took the same count in a ring of size 0 as
in the other ring, in every preset. In every preset the second sender cost the
same count as the later senders did on average.

## How to reproduce the counts

```shell
cmake --preset debug
cmake --build --preset debug
ctest --test-dir build/debug -V -R '^qemu-mbf-cost$'
```

Each `mbf-cost:` line of the output is one count.

## Limits of the measurement

At 23 instructions per byte, `debug` would reach the budget with a single
message near 1340 bytes; at about 566 instructions per sender it would reach it
near 43 senders in the case above, more than the kernel has tasks. A larger
`bufsz` lets a receive send more bytes of waiting messages into the ring, at
the cost per byte above, up to the room the receive leaves in it. A larger
`maxmsz` lets the message a receive takes itself, from the ring or straight
from a waiting sender, be longer.
