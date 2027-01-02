# Timer handler instruction budget and worst case

How long does the timer interrupt handler, `tkmc_timer_handler()` in
[timer.c](../../../kernel/timer.c), keep interrupts disabled, and is that within
its budget? The budget is 31250 instructions for one handler call. The timer
suites stay within it, but one mutex case does not in the unoptimized presets,
and the budget is not promised for two kinds of time-out (see the
[summary](#summary)).

Read this note before you change the handler or the timer queue. It also
explains how the QEMU cost suites count instructions, for this note and the
other measurement notes.

## Summary

- The [instruction budget](#the-budget) applies to each handler call.
- The largest call of the timer suites is 26611 (85%), the `TA_FIRST`
  semaphore case in `debug`, with 4639 instructions to spare (see
  [Results](#results)).
- Over the budget: `qemu-mutex-cost` ends 14 mutex time-outs with every task but
  idle on the timer queue, and the call is over in `debug` and `debug-lto`. The
  optimized presets hold the budget.
- Not promised: a time-out that sends longer messages behind a first
  [message buffer sender](#message-buffer-senders), and a time-out that serves
  waiters of a [variable-size memory pool](#variable-size-memory-pool-waiters)
  with many areas.
- The kernel does not bound how long interrupts stay disabled.
- The `qemu-timer-cost` and `qemu-timer-cost-max` suites (listed in
  [run-qemu.md](run-qemu.md)) fail when a case goes over the budget, including
  the cases with 31 timed waits, the most the kernel allows.

### Worst case by kind of time-out

| Time-outs that end in one call                    | Extra work in the handler                               | Largest call in `debug` |
| ------------------------------------------------- | ------------------------------------------------------- | ----------------------- |
| 31 semaphore waits, 31 ticks late                 | None under `TA_CNT`                                     | 25355 (81%)             |
| 31 message buffer send waits, 31 ticks late       | Sends the messages of the senders behind a first sender | 25387 (81%)             |
| 31 `TA_FIRST` semaphore waits, 31 ticks late      | Walks the wait queue                                    | 26611 (85%)             |
| 14 mutex waiters, nothing else on the timer queue | Walks the holders again                                 | 27635 (88%)             |
| 14 mutex waiters, every other task but idle timed | Same, plus a scan of the longer queue                   | 34655 (111%)            |

- The message buffer figure holds for short messages behind the first sender
  only (see [message buffer senders](#message-buffer-senders)).
- A `TA_FIRST` semaphore here means `TA_TFIFO` without `TA_CNT`. The walk may
  serve the waiters behind the one that timed out (see
  [semaphore waits under TA_FIRST](#semaphore-waits-under-ta_first)).
- The mutex cases walk the holders of the `TA_INHERIT` chain. They end the
  time-outs of 14 waiters for the top mutex of a 4-hop chain, each at its own
  level.
- With every task timed, the handler scans the longer queue for each wait it
  ends. The call is 3405 over the budget in `debug`, and the optimized presets
  take 10083 at most, in `minsizerel` (see
  [mutex-di-budget.md](mutex-di-budget.md)). `qemu-mutex-cost` holds that case
  to the budget in optimized builds only.
- A time-out of the first waiter of a variable-size memory pool makes the
  handler walk the areas of the pool for each waiter it serves. No suite builds
  that case.

## The budget

The handler runs in the timer interrupt, with interrupts disabled. The budget
is `BUDGET_INSTRUCTIONS` in [test/cost.h](../../../test/cost.h), a tenth of a
kernel tick at the default instruction-clock shift of 5.

The budget is that count at any `-icount` shift. The handler spends the same
instructions at any shift, and the shift only changes how many a tick holds.
[mailbox-di-budget.md](mailbox-di-budget.md) applies the same budget to
`tk_snd_mbx()`, so the kernel has one budget for the time that interrupts stay
disabled.

### What the count includes

The cost suites count only the instructions in the handler. Trap entry, register
saves, `schedule()` and task switches are outside the measurement.

The cyclic and alarm handlers that the handler calls are outside it too. The
cases create none, so only the scans of the empty cyclic and alarm handler
tables are counted.

The suites that measure the timer handler (`mutex-cost`, `mbf-cost`,
`timer-cost` and `timer-cost-max`) link the cyclic and alarm handler modules for
those scans. The kernel leaves these modules out of an application that calls
none of their APIs (`cost-suite-links-cyclic-*` and `cost-suite-links-alarm-*`
check it).

### When a case fails

- Every case of `qemu-timer-cost` fails when the most expensive handler call of
  the case is over the budget.
- Every case of `qemu-timer-cost-max` fails when its late call, the one it
  measures, is over it.

The budget has to hold in every preset, with one known exception. The
`qemu-mutex-cost` case that ends 14 mutex time-outs with every task but idle on
the timer queue is over the budget in `debug` and `debug-lto` and holds it in
the optimized presets.

## How instructions are counted

The cost suites (`qemu-timer-cost`, `qemu-timer-cost-max`,
`qemu-mailbox-cost`, `qemu-mbf-cost` and `qemu-mutex-cost`) count instructions,
not time. [run-qemu.md](run-qemu.md) describes how the QEMU suites run.

The suites subtract the two `minstret` readings around the measured code.
[Guest clock and host-clock runs](../testing.md#guest-clock-and-host-clock-runs)
explains the counter, the CTest registration rules and how clock shifts turn an
instruction count into guest time. A 10 ms tick holds about 39000 instructions
at shift 8.

The counts do not depend on host timing. QEMU models no cache or memory delay,
so measurement on a board is required for hardware latency.

## What is measured

The suites wrap the handler at link time: the linker option
`--wrap=tkmc_timer_handler` sends the trap's call to a test wrapper, which
reads `minstret` around the real handler on the real trap path. The wrapper
keeps the cost of the most expensive call of each case.

Each report line says how many of the case's waits ended in the call that ended
the most of them, and how many other waits ended in the same call. The only such
other wait is the polling sleep of the test runner (`test/runner.c`, which runs
each test case in its own task).

### Cases of qemu-timer-cost

Each case starts n tasks that wait for a signal and begin a timed wait right
after it, all in one tick. A check that they began in one tick fails the case
if a tick edge (the point where a tick ends and the timer interrupt falls due)
came between them.

| Case                                 | Waits       | What happens                                                                                                                                                                                                                                               |
| ------------------------------------ | ----------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Same limit                           | 1, 8 and 29 | All waits end in one call. These are the cases of [timer-handler-cost.md](timer-handler-cost.md).                                                                                                                                                          |
| Limits one tick apart, on time       | 29          | The limits are 2 to 30 ticks (the kernel counts a time limit in 10 ms ticks, rounded up, plus one). The task that begins first has the longest limit, so the timer queue does not list the waits in the order of their deadlines. Each call ends one wait. |
| Limits one tick apart, 1 tick late   | 29          | The case holds interrupts off until the machine time is 1 tick and an eighth of a tick past the pending compare value (the `mtimecmp` time at which the next timer interrupt is due). The handler finds 2 edges passed.                                    |
| Limits one tick apart, 29 ticks late | 29          | The same with 29 ticks. The handler finds 30 edges passed, which reach every limit, so one call ends all 29 waits.                                                                                                                                         |
| Semaphore waits, 29 ticks late       | 29          | As the previous case, but the 29 tasks wait with the same limits on one `TA_CNT` semaphore that nothing signals. Under `TA_CNT`, the semaphore serves any waiter whose request its count covers, wherever the waiter is in the queue.                      |
| No waits, 1 and 200 ticks late       | 0           | The handler only counts the edges. The difference of the two counts, divided by the 199 edges between them, is the cost of one edge.                                                                                                                       |

29 is the most waits this suite can make: 32 tasks, less the idle task, the
runner and the case. It is not the kernel's limit, which is every task but the
idle task: 31 waits.

### Cases of qemu-timer-cost-max

The `qemu-timer-cost-max` suite has no runner. It measures these cases:

- the two late cases with distinct limits, at the kernel's limit;
- two cases with time-outs of message buffer senders (see
  [message buffer senders](#message-buffer-senders));
- three cases with waits on a `TA_FIRST` semaphore (see
  [semaphore waits under TA_FIRST](#semaphore-waits-under-ta_first)).

`usermain` (the function the kernel's initial task calls) makes 30 tasks and
waits itself. All 31 waits begin in one tick, and one call 31 ticks late ends
them all. They begin in one of these orders:

- the longest first (32 ticks down to 2);
- in some cases, the shortest first (2 ticks up to 32);
- in some cases, all with one limit (32 ticks).

No task is left to hold interrupts off, so the suite's wrapper of the handler
makes the call late, inside the trap.

The suite checks the same budget and the same semaphore margin as
`qemu-timer-cost`. It also checks these:

- The call found 32 edges and ended 31 waits.
- Each wait ends with the result planned for it.
- The timer queue lists the waits with the ticks of their limits, `usermain`'s
  first. This check also shows that the waits began in one tick. When the limits
  are distinct, neighboring entries differ by one tick, so the check also shows
  the order of the queue. When all waits have one limit, it does not show the
  order.
- The children leave their waits in the order of the deadlines, equal ones in
  the order of the queue, with each wait that a time-out serves right after that
  time-out.

#### Why the order of the waits matters

The scan for the earliest deadline costs most when the queue lists the waits
latest first. It costs less when the tasks queue the other way round.

`usermain` wakes the tasks by number for each case, so that they queue in the
same order every time. Tasks woken by a semaphore would queue in the order their
last waits ended, and a case could then measure the cheaper order without
showing it.

### Other checks of the cases

Besides the budget, the cases of `qemu-timer-cost` check that they measure
what they claim:

- The wrapper counts the edges that each handler call found, from the distance
  the call moved the compare value. A case that holds interrupts off for L
  ticks fails unless one call found exactly L + 1 edges, so a late interrupt
  that did not come cannot pass as an on-time one.
- In the cases with limits one tick apart, the tasks must leave their waits in
  the order of their deadlines, the last to begin first. The tasks have one
  priority, so they run in the order in which the handler made them ready.
- The semaphore case must stay within 3125 instructions (a tenth of the
  budget) of the case with `tk_dly_tsk()` waits, whose worst call it follows.
  That margin guards the skipped wait-queue walk (see
  [Appendix: why semaphore time-outs skip the wait-queue walk](#appendix-why-semaphore-time-outs-skip-the-wait-queue-walk))
  in a preset where the budget alone would not show it.

The cases do not check that a late interrupt takes the passed ticks off every
wait, or that a wake-up request is kept when a wait ends. These PC unit tests
check them:

- `test_timer_interrupt_counts_every_period_that_has_passed`
- `test_timer_queue_late_interrupt_ends_only_waits_it_reached`
- `test_tk_rel_wai_keeps_queued_wakeup`

The PC unit tests run the kernel sources on the development PC, without QEMU
(see [testing.md](../testing.md)).

## Results

The counts were measured with clang 20.1.7 and QEMU 11.1.0 (`virt`,
`-icount shift=5`). Each value is the cost of the most expensive handler call.
The budget is 31250. The share of the budget is in brackets.

| Case                                                          | `debug`     | `minsizerel` |
| ------------------------------------------------------------- | ----------- | ------------ |
| 1 wait, same limit                                            | 1350 (4%)   | 429 (1%)     |
| 8 waits, same limit                                           | 3975 (13%)  | 1493 (5%)    |
| 29 waits, same limit                                          | 19494 (62%) | 7625 (24%)   |
| 29 waits, 1 tick apart, on time                               | 4286 (14%)  | 1580 (5%)    |
| 29 waits, 1 tick apart, 1 tick late                           | 4315 (14%)  | 1588 (5%)    |
| 29 waits, 1 tick apart, 29 ticks late                         | 21959 (70%) | 8263 (26%)   |
| 29 semaphore waits, 29 ticks late                             | 23902 (76%) | 8524 (27%)   |
| no waits, 1 tick late                                         | 1108 (4%)   | 325 (1%)     |
| no waits, 200 ticks late                                      | 6879 (22%)  | 1917 (6%)    |
| 31 waits, 1 tick apart, 31 ticks late (`qemu-timer-cost-max`) | 23278 (74%) | 8741 (28%)   |
| 31 semaphore waits, 31 ticks late (`qemu-timer-cost-max`)     | 25355 (81%) | 9020 (29%)   |

The cases with waits on a `TA_FIRST` semaphore and on a message buffer have
tables of their own (see [message buffer senders](#message-buffer-senders) and
[semaphore waits under TA_FIRST](#semaphore-waits-under-ta_first)).

The counts do not depend on host timing. They change with the compiler, the
build options and the kernel source, so measure them again after such a change
(see [How to reproduce the counts](#how-to-reproduce-the-counts)).

### The kernel's limit in eight presets

Each preset is named after its CMake build type, and the `-lto` presets add
link-time optimization (LTO). The last column counts from the larger of the two
values.

| Preset               | 31 waits, 1 tick apart, 31 ticks late | 31 semaphore waits, 31 ticks late | Instructions to spare |
| -------------------- | ------------------------------------: | --------------------------------: | --------------------: |
| `debug`              |                                 23278 |                             25355 |                  5895 |
| `debug-lto`          |                                 21496 |                             23573 |                  7677 |
| `release`            |                                  8681 |                              8960 |                 22290 |
| `release-lto`        |                                  8118 |                              8397 |                 22853 |
| `relwithdebinfo`     |                                  8713 |                              8992 |                 22258 |
| `relwithdebinfo-lto` |                                  8150 |                              8429 |                 22821 |
| `minsizerel`         |                                  8741 |                              9020 |                 22230 |
| `minsizerel-lto`     |                                  8177 |                              8456 |                 22794 |

### Aging the queue

The timer keeps the full 64-bit tick count for microsecond waits. It finds
the earliest deadline, breaking ties in queue order, and completes that wait
if it is due. Each completion may remove other entries, so the next search
starts at the head. The remaining deadlines still refer to the same tick.
One final pass subtracts the elapsed ticks from each surviving wait.

## One sample of the machine time

The handler reads one coherent sample of `mtime` (the machine timer counter),
counts all edges at or before it and writes the next edge to `mtimecmp`. If that
edge becomes due before the handler returns, the timer interrupt remains or
becomes pending and the next call counts it. The handler reads the high word of
`mtime`, the low word and the high word again, and retries if the high word
changed. A sample without a retry takes three MMIO (memory-mapped I/O) reads,
however many edges have passed. When `mtime` is within one tick of its 64-bit
maximum, the handler reads it again after each edge.

Wait registration and UTC get/set use the same elapsed-edge calculation
with a local copy of the compare value. They leave the hardware compare
and the shared tick count for the interrupt handler to update.

The host timer tests check the three MMIO accesses with 1 and 64 elapsed
periods. They also advance `mtime` across a tick edge just after sampling the
low word, then check the compare and wait after each handler call. Both checks
fail if the loop reads `mtime` after each elapsed edge.

## How late the timer interrupt can be

The handler counts the missed edges one by one, because a 64-bit division
needs a library that the kernel does not link.

From the two rows without waits, with `p` edges passed, the count is about
1050 + 29 p instructions in `debug` and 309 + 8 p in `minsizerel`. An interrupt
that is L ticks late finds p = L + 1 edges passed. By calculation, not by
measurement, the handler stays inside the budget for a lateness of up to:

| Condition                                                                                                           | `debug`                   | `minsizerel`            |
| ------------------------------------------------------------------------------------------------------------------- | ------------------------- | ----------------------- |
| no waits end                                                                                                        | about 1040 ticks (10.4 s) | about 3866 ticks (39 s) |
| 29 semaphore waits with distinct limits end (the row of the results, plus the extra edges)                          | about 282 ticks (2.8 s)   | about 2869 ticks (29 s) |
| 31 semaphore waits with distinct limits end (the kernel's limit, plus the extra edges)                              | about 234 ticks (2.3 s)   | about 2809 ticks (28 s) |
| 31 `TA_FIRST` semaphore waits with distinct limits end (the largest call of the timer suites, plus the extra edges) | about 190 ticks (1.9 s)   | about 2717 ticks (27 s) |

The longest lateness measured is 200 ticks (2 s), without waits. The kernel has
no bound on how long interrupts stay off.

## How to reproduce the counts

1. From the root of the repository, configure and build with the desired
   preset. Use QEMU for RV32 and leave `QEMU_ICOUNT_SHIFT` at 5:

   ```shell
   cmake --preset debug
   cmake --build --preset debug
   ```

2. Run the suites and read the lines that start with `timer-cost:` (29 waits
   at most) and `timer-cost-max:` (31 waits). CTest prints the log of a passing
   test only with `-V`. The pattern matches both suites:

   ```shell
   ctest --test-dir build/debug -R qemu-timer-cost -V
   ```

   For the other presets, replace `debug` with the preset name in all three
   commands.

## Limits of the measurement

What the counts leave out:

- They count instructions, not time (see
  [How instructions are counted](#how-instructions-are-counted)).
- Interrupts stay off for the whole trap. The time they stay off is longer
  than these counts, which leave out the trap entry, `schedule()` and the
  switches.
- The wrapper adds a few instructions of its own, the same for every case.

Which waits were measured:

- Only `tk_dly_tsk()` waits, semaphore waits (`TA_TFIFO | TA_CNT`, and
  `TA_TFIFO` under `TA_FIRST`) and message buffer send waits were measured.
- After a time-out, `tkmc_complete_wait()` walks a queue only for a semaphore
  wait without `TA_CNT`, the first sender of a message buffer or the first
  waiter of a variable-size memory pool. So the waits on flags and mailboxes
  should cost as `tk_dly_tsk()` does, but they were not run.
- The walk of a pool was not run either (see
  [variable-size memory pool waiters](#variable-size-memory-pool-waiters)).
- The `TA_FIRST` cases have one semaphore, and a walk that serves at most one
  waiter. A count that covers many requests behind a time-out would serve them
  all in that one walk, and was not run. `TA_TPRI` semaphores were not run.
- The semaphore case has one wait queue. Waiters of several semaphores that
  end in one call add no scan of their own, but were not run.

Lateness and clock shifts:

- The longest lateness measured is 200 ticks. The limits in the lateness table
  extend the cost per edge, and were not run.
- The budget is 31250 instructions, a tenth of a tick at shift 5. At a larger
  `QEMU_ICOUNT_SHIFT` a tick holds fewer instructions, so the same count is a
  larger share of it (31250 is 80% of a tick at shift 8). The 29 waits of
  [timer-handler-cost.md](timer-handler-cost.md), or the 31 of
  `qemu-timer-cost-max`, may not fit in one tick at shift 8 either.
- Only the shift 5 counts were measured. The suite is registered for shifts 0
  to 8, but was run only at 5. The 200-tick case spins for two seconds of
  guest time, which is about 2e9 instructions at shift 0, so it may not finish
  inside the 30 s that ctest allows there.

## Message buffer senders

A sender to a message buffer whose wait ends by its time limit sent nothing.
When it was the first sender, it held back the senders behind it, as no
message goes ahead of another. `tkmc_complete_wait()` sends their messages
into the ring then, while they fit, inside the timer handler (see
[message buffer send and receive](../../kernel/behavior/message-buffers.md#message-buffer-send-and-receive)).

A time-out of a sender behind the first sends nothing, and the handler does
not look for messages then. Looking would change nothing, and would add to the
cost of each of those time-outs.

### Cases with message buffer senders

One call of the handler can end m time-outs of the first senders and then send
the messages of the senders behind them. `qemu-mbf-cost` measures such a call
with 29 senders, the most that its test runner leaves room for:

- the first m wait with limits one tick apart and messages that never fit;
- the other 29 - m wait for ever with messages of 5 bytes that all fit in the
  empty ring;
- the case holds interrupts off until one call ends them all.

It sweeps m from 1 to 28, with the limits in two orders:

- longest first, the order that costs the scan of the timer queue most, where
  only the last time-out is of the first sender;
- shortest first, where every time-out is of the first sender, and each looks
  for messages to send.

In both orders and every preset the worst call is the one with the most
time-outs, 28, and one sender behind them. The cost falls a little over the
first few m, as fewer messages are sent, and then rises with the time-outs.
`qemu-timer-cost-max` adds the kernel's limit: 31 senders whose messages never
fit, in both orders.

### Counts with message buffer senders

| Preset               | m = 1, longest first | m = 28, longest first | m = 28, shortest first | 31 delays | 31 semaphore waits | 31 send waits, longest first | 31 send waits, shortest first |
| -------------------- | -------------------: | --------------------: | ---------------------: | --------: | -----------------: | ---------------------------: | ----------------------------: |
| `debug`              |                17330 |                 23131 |                  23455 |     23278 |              25355 |                        25207 |                         25387 |
| `debug-lto`          |                17038 |                 21544 |                  21841 |     21496 |              23573 |                        23425 |                         23575 |
| `release`            |                 5694 |                  8178 |                   8745 |      8681 |               8960 |                         8883 |                          9513 |
| `release-lto`        |                 5153 |                  7772 |                   8312 |      8118 |               8397 |                         8474 |                          9074 |
| `relwithdebinfo`     |                 5696 |                  8207 |                   8774 |      8713 |               8992 |                         8915 |                          9545 |
| `relwithdebinfo-lto` |                 5155 |                  7801 |                   8341 |      8150 |               8429 |                         8506 |                          9106 |
| `minsizerel`         |                 6480 |                  8235 |                   8451 |      8741 |               9020 |                         8944 |                          9139 |
| `minsizerel-lto`     |                 5938 |                  7828 |                   8017 |      8177 |               8456 |                         8534 |                          8699 |

The first three columns are of 29 senders, the last four of 31 waits, 31
ticks late.

The largest call is 25387 (81%), in `debug`, ending 31 send waits, shortest
first. There every time-out is of the first sender and looks for messages to
send. The first of the `TA_FIRST` semaphore cases below exceeds it.

### Longer messages

These counts hold for messages that never fit, and for the 5-byte messages
behind them. The handler copies the messages behind a first sender at about
23 instructions per byte in `debug` and 11 in the optimized presets, as a
receive does (see [mbf-di-budget.md](mbf-di-budget.md)). It copies as many bytes
as fit in the room of the ring, which only `bufsz` bounds.

So the budget is not promised for a time-out that lets longer messages go: in
`debug`, about 340 bytes more behind the 28 time-outs above would reach it. A
`tk_rel_wai()` of the first sender from a handler copies them in that handler in
the same way.

## Semaphore waits under TA_FIRST

On a `TA_CNT` semaphore the handler skips the walk of the wait queue after a
time-out (see
[Appendix: why semaphore time-outs skip the wait-queue walk](#appendix-why-semaphore-time-outs-skip-the-wait-queue-walk)).
Under `TA_FIRST` the first waiter holds back the ones behind it, so each
time-out calls `tkmc_sem_serve_waiters()`, which serves the waiters the count
covers, from the head of the queue, and stops at the first one it does not
cover. `qemu-timer-cost-max` measures that with a fresh `TA_TFIFO` semaphore
for each case, at the kernel's limit of 31 waits, 31 ticks late:

| Case                          | Limits         | Requests                                          | What each time-out does                                                                                                                                                   |
| ----------------------------- | -------------- | ------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `TA_FIRST` semaphore          | Longest first  | 1 unit each, count 0                              | All 31 time out, in the order of their deadlines. No walk serves anybody: each stops at the head, which the count does not cover, or finds the queue empty.               |
| `TA_FIRST` serving            | Shortest first | Even places 31 units, odd places 1 unit, count 15 | Every even place times out, and the walk of each but the last serves the odd place behind it, which leaves the timer queue too. The waits end in the order of the places. |
| `TA_FIRST` serving, one limit | All 32 ticks   | As the serving case                               | As the serving case, but every deadline is equal, so the order of the places is the order of the queue alone.                                                             |

A place is the position in the queue: place 0 is `usermain`, and the child
made i-th is at place i. In the first case every wait ends with `E_TMOUT`;
in the serving cases the even places end with `E_TMOUT` and the odd places with
`E_OK`. As in the other cases, the suite checks the order in which the
children leave their waits. `usermain` outranks the children, so it runs first
once the call has ended its wait, wherever that wait came in the call, and its
order is not checked.

| Preset               | 31 `TA_FIRST` waits, longest first | 31 serving, shortest first | 31 serving, one limit |
| -------------------- | ---------------------------------: | -------------------------: | --------------------: |
| `debug`              |                              26611 |                      17841 |                 17841 |
| `debug-lto`          |                              24830 |                      16735 |                 16735 |
| `release`            |                               9789 |                       6675 |                  6675 |
| `release-lto`        |                               9184 |                       6071 |                  6071 |
| `relwithdebinfo`     |                               9821 |                       6707 |                  6707 |
| `relwithdebinfo-lto` |                               9216 |                       6103 |                  6103 |
| `minsizerel`         |                               9755 |                       6460 |                  6460 |
| `minsizerel-lto`     |                               9120 |                       5842 |                  5842 |

Compared with the `TA_CNT` semaphore waits of the
[message buffer table](#counts-with-message-buffer-senders) (25355 in `debug`,
9020 in `minsizerel`), the walk that stops at the head adds 1256 instructions in
`debug` and 735 in `minsizerel`. That is about 41 and 24 for each of the 31
time-outs.
The serving cases are cheaper: the odd waits end inside the walk of the wait
before them, so the handler scans the timer queue for half as many waits.

The largest call of the timer suites is 26611 (85%), in `debug`, the `TA_FIRST`
case with every wait timing out, with 4639 instructions to spare.

## Variable-size memory pool waiters

A task that waits for a block of a variable-size memory pool and leaves by its
time limit took no block. When it was the first waiter, it held back the waiters
behind it, as the first waiter has the first claim on memory.
`tkmc_complete_wait()` calls `tkmc_mpl_serve_waiters()` for the pool then, inside
the timer handler (see
[getting and releasing variable-size memory blocks](../../kernel/behavior/memory-pools.md#getting-and-releasing-variable-size-memory-blocks)).

The call serves the waiters from the head of the queue for as long as their
requests fit, and stops at the first one that does not. A time-out of a waiter
behind the first does not call it: the first waiter stays, and its request still
does not fit, so the walk would change nothing and cost each of those time-outs
a walk of the areas.

The call walks the areas of the pool once for each waiter that it serves, and
once more for the first waiter that stays. A walk reads the headers of the areas,
up to the first free one of exactly the size needed or else of all. A pool of
`mplsz` bytes has at most `mplsz / 16` areas, so `mplsz` alone bounds the time of
one call of `tkmc_mpl_serve_waiters()`. One call of the timer handler can end
several time-outs that each make such a call.

The `api-cost` suite measures `tk_get_mpl()` and `tk_rel_mpl()` on a pool of 128
areas, called by a task. No cost suite makes the timer handler walk a pool with
many areas, so the counts in this note do not include such a walk. The budget is
not promised for a time-out that serves waiters of a pool with many areas, nor
for longer messages behind a first sender (see
[message buffer senders](#message-buffer-senders)).

A `tk_rel_wai()` of the first waiter from a handler serves the waiters behind it
in that handler in the same way.

## Appendix: why semaphore time-outs skip the wait-queue walk

Under `TA_CNT`, every request that the semaphore's units (its count) cover is
served when the units are signalled. A wait that leaves a `TA_CNT` queue frees
nobody, so a walk of the wait queue after a time-out would find nothing.
`tkmc_complete_wait()` in [task.c](../../../kernel/task.c) skips the walk for
`TA_CNT`. It keeps the walk for `TA_FIRST`, the attribute under which the
waiter at the head of the queue is served first, because a departing head may
have held back the waiters behind it.

With the skip removed from the kernel, the walk is a further scan for each wait
that ends:

| Case                              | `debug`     | `debug`, skip removed | `minsizerel` | `minsizerel`, skip removed |
| --------------------------------- | ----------- | --------------------- | ------------ | -------------------------- |
| 29 semaphore waits, 29 ticks late | 23902 (76%) | 34632 (111%)          | 8524 (27%)   | 12526 (40%)                |
| 31 semaphore waits, 31 ticks late | 25355 (81%) | 37600 (120%)          | 9020 (29%)   | 13577 (43%)                |

Two checks fail if the skip is removed:

- In `debug`, both cases go over the budget.
- In `minsizerel`, both cases are far inside the budget either way, so they also
  have to stay within a tenth of the budget of the delay case. With 29 waits,
  8524 is inside the limit of 11388 (8263 for the delays, plus 3125), and
  12526 is not.

In the PC unit tests, the checker of the kernel queues fails a `TA_CNT`
waiter whose request the units cover, which is the fact that makes the skip
correct. `test_tk_sig_sem_with_ta_cnt_serves_every_request_units_cover` fails when a
signal stops at the first request it serves.
