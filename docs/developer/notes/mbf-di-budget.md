# Interrupt-disabled time of a message buffer send and receive

This note records the instruction budget for `tk_snd_mbf()` and `tk_rcv_mbf()`,
the message size the kernel promises it for, and the counts in each build. Read
it before you change the copy in
[message_buffer.c](../../../kernel/message_buffer.c), or when you need to know
how long a message buffer call keeps interrupts disabled.

## Summary

- `tk_snd_mbf()` and `tk_rcv_mbf()` copy the message one byte at a time with
  interrupts disabled, so the time grows with the message: about 23
  instructions per byte in `debug` and about 11 in the optimized presets.
- The budget is 31250 instructions for one call, the budget of the timer
  handler in [timer-delay-budget.md](timer-delay-budget.md) and of the mailbox
  send in [mailbox-di-budget.md](mailbox-di-budget.md).
- The kernel promises the budget for messages of up to 256 bytes
  (`PROMISED_MESSAGE` in `test/suites/mbf_cost.c`). A message of 256 bytes
  took at most 6262 instructions (20% of the budget) in `debug` and at most
  2931 (9.4%) in `minsizerel`.
- A send to a task that waits to receive copies the message straight into the
  task's buffer, which costs less than a copy into the ring: 4617
  instructions for 256 bytes in `debug`, 1396 in `minsizerel`. A ring of size
  0 costs the same.
- Where the message lies in the ring makes almost no difference: a split of
  the 4-byte size or of the body at the end of the ring adds at most 4
  instructions.
- The kernel does not limit the message size beyond `maxmsz`. A larger message
  is not refused; only the promise ends.
- These are QEMU instruction counts. Hardware latency requires
  target-specific measurement.

## What is measured

`qemu-mbf-cost` (`test/suites/mbf_cost.c`) reads `minstret` before and after
one call made by a task, with no tick handler in between. None of the measured
calls waits, and each keeps interrupts disabled from after its argument checks
to its return, so the count covers that section and the few instructions
around it. (A receive that waits enables interrupts while it waits.)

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

## Results

Measured on 2026-12-07 (JST) with QEMU 11.1.0, `-icount shift=5`, the default
of the presets. The counts are the same in every run of a build.

| Preset | Send, in one piece | Send, size split | Send, body split | Receive, in one piece | Receive, size split | Receive, body split | Per byte | Send to a waiting receiver |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| `debug` | 6258 | 6262 | 6262 | 6218 | 6222 | 6222 | 23 | 4617 |
| `debug-lto` | 6245 | 6248 | 6248 | 6206 | 6209 | 6209 | 23 | 4603 |
| `release` | 2913 | 2913 | 2913 | 2905 | 2905 | 2905 | 11 | 1389 |
| `release-lto` | 2913 | 2913 | 2913 | 2905 | 2905 | 2905 | 11 | 1389 |
| `relwithdebinfo` | 2913 | 2913 | 2913 | 2905 | 2905 | 2905 | 11 | 1389 |
| `relwithdebinfo-lto` | 2913 | 2913 | 2913 | 2905 | 2905 | 2905 | 11 | 1389 |
| `minsizerel` | 2931 | 2931 | 2931 | 2923 | 2923 | 2923 | 11 | 1396 |
| `minsizerel-lto` | 2931 | 2931 | 2931 | 2923 | 2923 | 2923 | 11 | 1394 |

The send to a waiting receiver took the same count in the ring of size 0 as in
the 1024-byte ring, in every preset.

At 23 instructions per byte, `debug` would reach the budget near 1350 bytes.
The promise stays at 256 bytes, which leaves room for the waits that later
changes add to the same calls.

## How to reproduce the counts

```shell
cmake --preset debug
cmake --build --preset debug
ctest --test-dir ../build/debug -V -R '^qemu-mbf-cost$'
```

Each `mbf-cost:` line of the output is one count.
