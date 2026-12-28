# Interrupt-disabled time of a mailbox send into a long queue

How long does a mailbox send keep interrupts disabled when the queue is long?
The worst send with 256 queued messages took 7185 instructions in `debug`,
inside the budget of 31250. Read this note before you change
`tk_snd_mbx()` or `insert_msg_pri()` in [mailbox.c](../../../kernel/mailbox.c),
or when you need to know how long a mailbox call keeps interrupts disabled.

## Summary

- The budget is 31250 instructions for one send, the same budget as the timer
  handler's in [timer-delay-budget.md](timer-delay-budget.md): a tenth of a
  10 ms kernel tick when QEMU runs with `-icount shift=5`, under which each
  instruction counts as 32 ns of guest time.
- The worst send is a message to a `TA_MPRI` mailbox (one that queues messages
  in priority order) that goes just before the last of 256 queued messages. It
  took 7185 instructions (23% of the budget) in the `debug` preset and 1106
  (3.5%) in `minsizerel`. (`debug` and `minsizerel` are CMake presets in
  `CMakePresets.json` with the Debug and MinSizeRel build types.)
- The test checks the budget with 256 queued messages, and the kernel promises
  the budget up to that length only.
- The kernel does not limit the number of queued messages. Past 256, only the
  time promise ends.
- The other calls that the suite measures (the send behind the last message,
  the send ahead of every message, and `tk_del_mbx()`) take a time that does
  not grow with the queue. The suite allows each of them at most 100
  instructions more with 256 queued messages than with none, and they took at
  most 41 more.
- These are QEMU instruction counts. Hardware latency requires
  target-specific measurement.

## The send that scans the queue

`tk_snd_mbx()` runs with interrupts disabled from after the check of its
arguments to its return. For a `TA_MPRI` mailbox it queues the message behind
the messages of the same or a higher priority and ahead of the messages of a
lower one (a lower `msgpri` value is a higher priority). Most sends take a
constant number of steps. One does not: a message that goes between two queued
messages makes `insert_msg_pri()` visit the messages ahead of it one by one, so
the time that interrupts stay off grows with the length of the queue.

The send behind the last message, the send ahead of every message, and
`tk_del_mbx()` take a time that does not grow with the queue.
`qemu-mailbox-cost` checks this (see [What is measured](#what-is-measured)).

## The budget

The send, by itself, may take at most a tenth of a kernel tick: 31250
instructions. It is the budget of the timer handler, so the kernel has one
budget for the time that interrupts stay off. As for the timer handler, the
budget is 31250 instructions at any `-icount` shift. [How instructions are
counted](timer-delay-budget.md#how-instructions-are-counted) explains the tick,
the shift and the `minstret` counter.

The measured task-context interval is the `minstret` difference around the
call. It includes call-boundary and counter-measurement overhead, not just the
DI-to-EI section (from disabling interrupts with `DI()` to restoring them with
`EI()`). There is no trap entry in the interval.

The kernel accepts queues longer than 256 messages, and the budget is promised
for 256 only. The μT-Kernel 3.0 Specification (December 2019, section 4.4.3,
"Additional Notes", in the [synchronization and communication
chapter](https://tron-forum.github.io/mtk3_spec_jp/synchronzation_and_communication_functions.html))
says that the number of messages that can be queued has no limit, because the
application allocates the message headers. `tk_snd_mbx()` has no error for a
full queue. So the kernel refuses nothing, and a program that queues more still
works.

## What is measured

Each case starts on a tick edge, so that no tick handler runs inside the
measurement. It queues messages into a `TA_TFIFO | TA_MPRI` mailbox (waiting
tasks in FIFO order, messages in priority order) and reads `minstret` around one
`tk_snd_mbx()`. The queued messages are of priority 5, then of priority 7. The
priority of the message sent puts it at the position that the case measures.

| Where the message goes              | Queue                                     | Priority of the message | Messages the scan visits |
| ----------------------------------- | ----------------------------------------- | ----------------------- | ------------------------ |
| ahead of every message              | 256 of priority 5                         | 4                       | 1                        |
| into the middle                     | 128 of priority 5, then 128 of priority 7 | 6                       | 129                      |
| before the last message (the worst) | 255 of priority 5, then 1 of priority 7   | 6                       | 256                      |
| behind the last message             | 256 of priority 5                         | 5 or 6                  | 0                        |

The last column counts the message the scan stops at. A send behind the last
message returns before the scan starts.

The sends ahead of every message and behind the last one are measured with 1
and with 256 queued messages. The worst case is also measured with 1 queued
message, so that the two counts give the cost of one more message. A send into
the middle needs a message on each side of it, so with 1 queued message it is
one of the other positions; it is measured with 256 only.

- The sends ahead of every message and behind the last one take a constant
  number of steps: a comparison with the last message, and for the send ahead,
  one visit. They must stay within 100 instructions of the same send into an
  empty queue.
- The sends into the middle and before the last message must take at most
  31250 instructions.

After a send, the case receives every message of the mailbox and checks that
the message that was sent came out at the place the table gives. Without that
check, a case that measured another path than the one it names could pass.

## Results

The counts were measured with clang 20.1.7 and QEMU 11.1.0 (`virt`,
`-icount shift=5`). They are the same in every run of a build. They change with
the compiler, the build options and the kernel source, so measure them again
after such a change.

| Preset               | Into the middle of 256 | Before the last of 1 | Before the last of 256 | Per message visited |
| -------------------- | ---------------------: | -------------------: | ---------------------: | ------------------: |
| `debug`              |                   3756 |                  300 |                   7185 |                  27 |
| `debug-lto`          |                   3750 |                  294 |                   7179 |                  27 |
| `release`            |                    598 |                   86 |                   1106 |                   4 |
| `release-lto`        |                    592 |                   80 |                   1100 |                   4 |
| `relwithdebinfo`     |                    598 |                   86 |                   1106 |                   4 |
| `relwithdebinfo-lto` |                    592 |                   80 |                   1100 |                   4 |
| `minsizerel`         |                    598 |                   86 |                   1106 |                   4 |
| `minsizerel-lto`     |                    591 |                   79 |                   1099 |                   4 |

The last column is the difference of the two sends before the last message,
divided by the 255 messages between them. From it, by calculation and not by
measurement, the send before the last message would reach the budget with about
1147 queued messages in `debug` and 7792 in `minsizerel`. These lengths do not
extend the promise of 256.

### Interpretation

The largest measured send took 7185 of the 31250-instruction budget. These
results give no evidence that the queue needs a redesign to keep the 256-message
promise. A per-priority list would need a bound on `msgpri` that the
specification does not supply, while enabling interrupts during the scan could
invalidate its cursor. For longer workloads, establish the queue depth and
measure latency on the target.

## How to reproduce the counts

```shell
cmake --preset debug
cmake --build --preset debug
ctest --test-dir build/debug -V -R '^qemu-mailbox-cost$'
```

Each `mailbox-cost:` line of the output gives the count of one case. For the
other presets, replace `debug` with the preset name in all three commands.

The suite is registered only when CMake finds QEMU at configure time and
`QEMU_ICOUNT_SHIFT` is a number of 8 or less. [run-qemu.md](run-qemu.md)
describes the QEMU suites.

## Limits of the measurement

- It counts instructions, not time, and 312500 instructions per tick is a
  property of the `-icount` setting, so a board will differ (see
  [How instructions are counted](timer-delay-budget.md#how-instructions-are-counted)).
- Only the shift 5 counts were measured. The count of a send should not depend
  on the shift, for the same reason as the timer handler's, but no other shift
  was run. The suite is registered for shifts 0 to 8.
- The queues hold two priorities. The scan compares one field per message and
  stops at the first message with a lower priority, so a queue of many
  priorities should cost the same per visited message. It was not run.
- A send that makes a waiting task ready does not queue the message, and its
  cost does not depend on the queue. The queue of a mailbox with waiting tasks
  has no messages. The wait queue of a `TA_TPRI` mailbox (waiting tasks in
  priority order) is scanned when a task waits (`tk_rcv_mbx()`), and holds at
  most the tasks the kernel allows (`CFN_MAX_TSKID`), so that scan is bounded.
  It was not measured.
- The full interval measures a send from a task and leaves out interrupt
  entry; it is not the exact DI-to-EI section. The measurement of the stack
  that handlers use is in
  [interrupts.md](../../kernel/interrupts.md#measured-stack-use).
- The suite runs with one mailbox at a time. The scan touches only the queue
  of the mailbox that is sent to, so other mailboxes do not add to it.
