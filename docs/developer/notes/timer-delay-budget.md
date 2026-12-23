# Timer handler instruction budget and worst case

How long does the timer interrupt handler, `tkmc_timer_handler()` in
[timer.c](../../../kernel/timer.c), keep interrupts disabled, and is that within
its budget? The budget is 31250 instructions for one handler call. The timer
suites stay within it, but one mutex case does not in `debug`, and the budget is
not promised for two kinds of time-out (see the [summary](#summary)).

Read this note before you change the handler or the timer queue. It also
explains how the QEMU cost suites count instructions, for this note and the
other measurement notes.

## Summary

- The [instruction budget](#the-budget) applies to each handler call.
- The largest call of the timer suites is 30241 instructions (97%), the `TA_FIRST`
  semaphore case in `debug`, with 1009 to spare (see the
  [measurement record](#measurement-record)).
- Over the budget: `qemu-mutex-cost` ends 14 mutex time-outs with every task but
  idle on the timer queue, and the call is over in `debug`. The optimized
  presets hold the budget.
- Not promised: a time-out that sends longer messages behind a first
  [message buffer sender](#message-buffer-senders), and a time-out that serves
  waiters of a [variable-size memory pool](#variable-size-memory-pool-waiters)
  with many areas.
- The kernel does not bound how long interrupts stay disabled.
- The `qemu-timer-cost` and `qemu-timer-cost-max` suites (listed in
  [run-qemu.md](run-qemu.md)) fail when a case goes over the budget, including
  the cases with 31 timed waits, the most the kernel allows.

### Worst case by kind of time-out

The values were measured on different dates. Changes made after those dates
added instructions to the handler (see the costs below the table).

| Time-outs that end in one call                    | Extra work in the handler                               | Largest call in `debug` |
| ------------------------------------------------- | ------------------------------------------------------- | ----------------------- |
| 31 semaphore waits, 31 ticks late                 | None under `TA_CNT`                                     | 27270                   |
| 31 message buffer send waits, 31 ticks late       | Sends the messages of the senders behind a first sender | 27749 (89%)             |
| 31 `TA_FIRST` semaphore waits, 31 ticks late      | Walks the wait queue                                    | 28756 (92%)             |
| 14 mutex waiters, nothing else on the timer queue | Walks the holders again                                 | 26333 (84%)             |
| 14 mutex waiters, every other task but idle timed | Same, plus a scan of the longer queue                   | 34868 (112%)            |

- 27270 is the largest call measured after the
  [single-sample change](#single-sample-measurements), with `-icount shift=5`.
- The message buffer figure holds for short messages behind the first sender
  only (see [message buffer senders](#message-buffer-senders)).
- A `TA_FIRST` semaphore here means `TA_TFIFO` without `TA_CNT`. The walk may
  serve the waiters behind the one that timed out (see
  [semaphore waits under TA_FIRST](#semaphore-waits-under-ta_first)).
- The mutex cases walk the holders of the `TA_INHERIT` chain. They end the
  time-outs of 14 waiters for the top mutex of a 4-hop chain, each at its own
  level.
- With every task timed, the handler scans the longer queue for each wait it
  ends. The call is 3618 over the budget in `debug`, and the optimized presets
  take 9850 at most, in `minsizerel` (see
  [mutex-di-budget.md](mutex-di-budget.md)). `qemu-mutex-cost` holds that case
  to the budget in optimized builds only.

Later changes added these costs:

- The scan of the alarm handler table adds 267 instructions to every call in
  `debug` and 56 in `minsizerel`. The largest call measured with it was 29275
  instructions (94%), the `TA_FIRST` case in `debug`, with 1975 to spare.
- A time-out of the first waiter of a variable-size memory pool makes the
  handler walk the areas of the pool for each waiter it serves. No suite builds
  that case. The check that decides whether to walk adds 7 instructions to each
  wait that the handler ends in `debug`. The largest call measured since is
  30241.
- The wait for the software interrupt in `dispatch()` adds 8 instructions to a
  call in `debug`. The largest call measured with it is 26611 (85%), because
  earlier changes to the kernel had lowered the count
  (see [2026-12-24](#2026-12-24-jst)).

### Which measurements describe the current handler

- The handler normally reads one coherent sample of `mtime` (the machine timer
  counter), then counts all edges up to that sample. The
  [single-sample measurements](#single-sample-measurements) compare the cost
  before and after this change in all six presets.
- The detailed [original results](#results) and
  [lateness estimates](#how-late-the-timer-interrupt-can-be) describe the
  handler that read `mtime` after each elapsed edge. The longest measured
  lateness is 200 ticks (2 s).
- The per-edge cost in the original results has not been derived again since
  the single-sample change.
- For the 64-bit wait counters, see [aging the queue](#aging-the-queue). In the
  measurements made before them, the handler scanned the timer queue twice for
  each wait that it ended.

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

The budget has to hold in the `debug` and the `minsizerel` preset, with one
known exception. The `qemu-mutex-cost` case that ends 14 mutex time-outs with
every task but idle on the timer queue is over the budget in `debug` and holds
it in the optimized presets.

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
latest first. It costs about 1740 instructions less in `debug` when the tasks
queue the other way round.

`usermain` wakes the tasks by number for each case, so that they queue in the
same order every time. Woken by a semaphore, they queued in the order their last
waits had ended, and a first version of the suite measured its semaphore case in
that cheap order without noticing.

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
wait, or that a wake-up request is kept when a wait ends. Neither behavior
changed with the skipped wait-queue walk. These PC unit tests check them:

- `test_timer_interrupt_counts_every_period_that_has_passed`
- `test_timer_queue_late_interrupt_ends_only_waits_it_reached`
- `test_tk_rel_wai_keeps_queued_wakeup`

The PC unit tests run the kernel sources on the development PC, without QEMU
(see [testing.md](../testing.md)).

## Results

Original measurements, before UTC bookkeeping and the single-sample change.
Each value is the cost of the most expensive handler call under QEMU
`-icount shift=5`. The budget is 31250. The share of the budget is in brackets.

| Case                                                          | `debug`     | `minsizerel` |
| ------------------------------------------------------------- | ----------- | ------------ |
| 1 wait, same limit                                            | 873 (3%)    | 197 (1%)     |
| 8 waits, same limit                                           | 3589 (11%)  | 1002 (3%)    |
| 29 waits, same limit                                          | 21439 (69%) | 6651 (21%)   |
| 29 waits, 1 tick apart, on time                               | 3892 (12%)  | 1184 (4%)    |
| 29 waits, 1 tick apart, 1 tick late                           | 3983 (13%)  | 1197 (4%)    |
| 29 waits, 1 tick apart, 29 ticks late                         | 25731 (82%) | 7405 (24%)   |
| 29 semaphore waits, 29 ticks late                             | 27471 (88%) | 7666 (25%)   |
| no waits, 1 tick late                                         | 708 (2%)    | 139 (0.4%)   |
| no waits, 200 ticks late                                      | 18818 (60%) | 2725 (9%)    |
| 31 waits, 1 tick apart, 31 ticks late (`qemu-timer-cost-max`) | 27363 (88%) | 7880 (25%)   |
| 31 semaphore waits, 31 ticks late (`qemu-timer-cost-max`)     | 29223 (94%) | 8159 (26%)   |

The worst `debug` case is the semaphore one: 88% of the budget with 29 waits
and 94% with 31.

### The kernel's limit in six presets

The two `qemu-timer-cost-max` cases were measured in all six tested presets.
Each preset is named after its CMake build type, and the `-lto` presets add
link-time optimization (LTO).

| Preset               | 31 waits, 1 tick apart, 31 ticks late | 31 semaphore waits, 31 ticks late |
| -------------------- | ------------------------------------- | --------------------------------- |
| `debug`              | 27363                                 | 29223                             |
| `minsizerel`         | 7880                                  | 8159                              |
| `relwithdebinfo`     | 7910                                  | 8189                              |
| `debug-lto`          | 27105                                 | 28965                             |
| `relwithdebinfo-lto` | 7876                                  | 8155                              |
| `minsizerel-lto`     | 7847                                  | 8126                              |

The worst of all is `debug`, the semaphore case, 29223 (94%). The kernel's
limit is inside the budget in all six presets, with 2027 instructions to spare
in `debug`.

### Aging the queue

The timer keeps the full 64-bit tick count for microsecond waits. It finds
the earliest deadline, breaking ties in queue order, and completes that wait
if it is due. Each completion may remove other entries, so the next search
starts at the head. The remaining deadlines still refer to the same tick.
One final pass subtracts the elapsed ticks from each surviving wait.

Measured for the change that added the microsecond waits (PR #262), in RV32
`debug` with Clang 21.1.8 and QEMU virt at shift 5:

- The largest of the seven `qemu-timer-cost-max` cases took 26204 of 31250
  instructions (31 `TA_FIRST` time-outs one tick apart, longest first).
- The 31 delays took 23088.
- The separate `qemu-mutex-cost` case with every task timed took 34561, above
  the budget in this unoptimized build. That case enforces the budget only in
  optimized builds.

## How late the timer interrupt can be

The handler counts the missed edges one by one, because a 64-bit division
needs a library that the kernel does not link. The estimates below use the
original measurements from before the single-sample change.

From the two rows without waits, with `p` edges passed, the count is about
526 + 91 p instructions in `debug` and 113 + 13 p in `minsizerel`. An interrupt
that is L ticks late finds p = L + 1 edges passed. By calculation, not by
measurement, the handler stays inside the budget for a lateness of up to:

| Condition                                                                                                                 | `debug`                 | `minsizerel`            |
| ------------------------------------------------------------------------------------------------------------------------- | ----------------------- | ----------------------- |
| no waits end                                                                                                              | about 336 ticks (3.4 s) | about 2395 ticks (24 s) |
| 29 waits with distinct limits end (the semaphore row above, plus the extra edges; the most this suite can make)           | about 70 ticks (0.7 s)  | about 1843 ticks (18 s) |
| 31 waits with distinct limits end (the kernel's limit: the semaphore rows of `qemu-timer-cost-max`, plus the extra edges) | about 53 ticks (0.5 s)  | about 1807 ticks (18 s) |

The kernel has no bound on how long interrupts stay off. The table estimates
the maximum lateness the original handler could handle within its budget.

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

   For the other presets in the [single-sample measurements](#single-sample-measurements),
   replace `debug` with the preset name in all three commands.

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

## Measurement record

The first three rows of the [results](#results) are the counts of
[timer-handler-cost.md](timer-handler-cost.md), and they did not change.

### 2026-11-09 (JST)

The counts were rechecked with QEMU `-icount shift=5` in `debug` and
`minsizerel`, after `EI()` was changed to restore the interrupt state that
`DI()` saved (see [What EI
restores](../../kernel/interrupts.md#what-ei-restores)). The handler counts
matched those measured before that change, when two runs of each preset had
given the same counts. So the budget shares, the per-edge cost and the lateness
figures stayed the same.

### 2026-11-10

- The 29-wait rows were read again, with the kernel changes of that day, and
  did not change.
- The 31-wait rows were measured in all six presets.

### 2026-11-11

The timer handler gained one 64-bit addition when it accounts for elapsed ticks
for the UTC clock. In `debug` and `minsizerel`, each measured handler call took
10 and 7 more instructions, respectively, with the per-edge cost unchanged. All
three cost suites were rerun in all six presets and passed their existing
budgets. The 31-wait results are below.

| Preset               | 31 delays | 31 semaphore waits | Instructions below the 31250 budget |
| -------------------- | --------: | -----------------: | ----------------------------------: |
| `debug`              |     27373 |              29233 |                                2017 |
| `debug-lto`          |     27113 |              28973 |                                2277 |
| `relwithdebinfo`     |      7917 |               8196 |                               23054 |
| `relwithdebinfo-lto` |      7883 |               8162 |                               23088 |
| `minsizerel`         |      7887 |               8166 |                               23084 |
| `minsizerel-lto`     |      7854 |               8133 |                               23117 |

### 2026-12-08

The handler began to check, after it ends waits, that a task is running before
it picks the next task and asks for a switch (`tkmc_dispatch_if_needed()`).

Each measured call ends a wait (in the cases without waits, the runner's own
delay). Each took more instructions:

| Presets                                   | More instructions |
| ----------------------------------------- | ----------------- |
| `debug`, `debug-lto`, `debug-const-off`   | 13                |
| `release`, `relwithdebinfo`, `minsizerel` | 2 or 3            |
| The `-lto` twins of those three           | 1 or 2            |

The tables of this note keep the counts from before. `timer-cost`,
`timer-cost-max`, `mbf-cost` and `mailbox-cost`, whose counts did not change,
passed their budgets in all eight presets and in `debug-const-off`. The largest
call is now 28756 instructions (92%), the `TA_FIRST` case in `debug`, and the
largest with message buffer senders 27749 (89%).

### 2026-12-16 (JST)

The handler began to scan the alarm handler table after the cyclic handler table
(`tkmc_run_alarm_handlers()`). The cost suites create no alarm handler, so the
scan walks 8 empty slots.

The four suites that measure the handler were run in `debug` and `minsizerel`
with the call and with the call taken out of `kernel/timer.c` (the suites still
link the alarm module). With the scan, every measured call of the handler took
267 more instructions in `debug` and 56 more in `minsizerel`: the cases of
`timer-cost` and `timer-cost-max`, the time-out cases of `mbf-cost` and the
timer cases of `mutex-cost`. The counts of `tk_snd_mbf()`, `tk_rcv_mbf()` and
the mutex calls, which do not run the handler, did not change.

The suites passed their budgets, `qemu-mutex-cost` with the
[exception](#when-a-case-fails) (35139 in `debug` with every task timed). The
largest call is now 29275 instructions (94%), the `TA_FIRST` case in `debug`,
29008 without the alarm scan; in `minsizerel` it is 9587 (31%). The tables of
this note keep the counts from before.

### 2026-12-17 (JST)

`tkmc_complete_wait()` gained the check for the first waiter of a variable-size
memory pool that leaves. `qemu-timer-cost-max` was run in `debug` with the check
and with it taken out of `kernel/task.c`.

- The seven cases took 26908, 28768, 28837, 29017, 30024, 19334 and 19319
  instructions without it.
- They took 27125, 28985, 29054, 29234, 30241, 19551 and 19536 with it: 217
  more in each case, 7 for each of the 31 waits.

The largest call is now 30241 instructions (97%), the `TA_FIRST` case in
`debug`, with 1009 to spare; in `minsizerel` it is 10148 (32%). Without the
check it was 30024, 749 more than the 29275 of the entry above: the kernel
changed in other ways after that entry, and the handler was not measured again
until now.

`qemu-timer-cost`, `qemu-mbf-cost` and `qemu-mutex-cost` passed in `debug`, the
last with the [exception](#when-a-case-fails) (37163 in `debug` with every task
timed). The tables of this note keep the counts from before.

### 2026-12-24 (JST)

`dispatch()` began to read `mip` after its write until the software interrupt is
pending. `qemu-timer-cost-max` was run in `debug` before and after the change,
and each of the seven cases took 8 more instructions. Apart from the cyclic and
alarm handlers that it calls, the handler asks for at most one switch per call,
so the cost does not grow with the waits it ends.

The largest call was 26603 instructions before and is 26611 (85%) after, the
`TA_FIRST` case with the longest wait first; in `minsizerel` it is 9755 (31%)
after. The kernel changed in other ways since the entry above, whose 30241 is no
longer reached.

The five cost suites passed in all ten RV32 presets, `qemu-mutex-cost` with the
[exception](#when-a-case-fails).

## Single-sample measurements

The handler counts the edges at or before the sampled `mtime` and writes the
next edge to `mtimecmp`. If that edge becomes due before the handler returns,
the timer interrupt remains or becomes pending and the next call counts it. The
handler reads the high word of `mtime`, the low word and the high word again,
and retries if the high word changed. When `mtime` is within one tick of its
64-bit maximum, the handler still reads it again after each edge.

Wait registration and UTC get/set use the same elapsed-edge calculation
with a local copy of the compare value. They leave the hardware compare
and the shared tick count for the interrupt handler to update.

The following numbers are retired instructions before and after the
single-sample change. Both runs used Clang 21.1.8, RV32 QEMU 9.2.50
(`virt`, `-icount shift=5,sleep=off`) and the same budget of 31250.
The 200-tick case starts with 201 edges due. The one-tick case ends one
task wait and the test runner's wait in the same timer call.

| Preset               | One wait, one tick | No waits, 200 ticks late | 31 delays, 31 ticks late | 31 semaphore waits, 31 ticks late |
| -------------------- | -----------------: | -----------------------: | -----------------------: | --------------------------------: |
| `debug`              |         883 to 842 |            18828 to 6387 |           27373 to 25410 |                    29233 to 27270 |
| `debug-lto`          |         863 to 824 |            18012 to 5773 |           27113 to 25183 |                    28973 to 27043 |
| `relwithdebinfo`     |         207 to 211 |             2733 to 1937 |             7917 to 7797 |                      8196 to 8076 |
| `relwithdebinfo-lto` |         202 to 206 |             2729 to 1933 |             7883 to 7763 |                      8162 to 8042 |
| `minsizerel`         |         204 to 219 |             2732 to 1747 |             7887 to 7747 |                      8166 to 8026 |
| `minsizerel-lto`     |         200 to 215 |             2729 to 1744 |             7854 to 7714 |                      8133 to 7993 |

Both cost suites passed the budget in all six presets. The largest measured call
after the change took 27270 instructions. The one-tick measurement increased by
4 instructions in `relwithdebinfo` and 15 in `minsizerel`, and by the same in
their `-lto` twins. For a coherent sample without a high-word retry, the
one-tick case now makes three `mtime` MMIO (memory-mapped I/O) reads instead of
six. Physical interrupt latency requires measurements on a board.

The host timer tests check the three MMIO accesses with 1 and 64 elapsed
periods. They also advance `mtime` across a tick edge just after sampling the
low word, then check the compare and wait after each handler call. Both checks
fail with the old loop, which read `mtime` after each elapsed edge. The full
RV32 CTest suite passed in each preset, including the instruction-clock and
host-clock runs for task timers, low-word wrap, UTC and semaphore wait release.

## Message buffer senders

A sender to a message buffer whose wait ends by its time limit sent nothing.
When it was the first sender, it held back the senders behind it, as no
message goes ahead of another. `tkmc_complete_wait()` sends their messages
into the ring then, while they fit, inside the timer handler (see
[message buffer send and receive](../../kernel/behavior/message-buffers.md#message-buffer-send-and-receive)).

A time-out of a sender behind the first sends nothing, and the handler does
not look for messages then. Looking would change nothing, and cost each of
those time-outs about 50 instructions in `debug`: 31 send waits, longest
first, took 29069 instructions with every time-out looking.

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

Measured on 2026-12-07 (JST) with QEMU `-icount shift=5`:

| Preset               | m = 1, longest first | m = 28, longest first | m = 28, shortest first | 31 delays | 31 semaphore waits | 31 send waits, longest first | 31 send waits, shortest first |
| -------------------- | -------------------: | --------------------: | ---------------------: | --------: | -----------------: | ---------------------------: | ----------------------------: |
| `debug`              |                15464 |                 25046 |                  25370 |     25627 |              27487 |                        27556 |                         27736 |
| `debug-lto`          |                15328 |                 24803 |                  25100 |     25369 |              27229 |                        27298 |                         27448 |
| `release`            |                 4610 |                  7741 |                   8308 |      8137 |               8416 |                         8494 |                          9124 |
| `release-lto`        |                 3891 |                  7535 |                   7805 |      7948 |               8227 |                         8295 |                          8595 |
| `relwithdebinfo`     |                 4612 |                  7770 |                   8337 |      8169 |               8448 |                         8526 |                          9156 |
| `relwithdebinfo-lto` |                 3893 |                  7564 |                   7834 |      7980 |               8259 |                         8327 |                          8627 |
| `minsizerel`         |                 5318 |                  7720 |                   7909 |      8119 |               8398 |                         8476 |                          8641 |
| `minsizerel-lto`     |                 5314 |                  7689 |                   7878 |      8086 |               8365 |                         8443 |                          8608 |

The first three columns are of 29 senders, the last four of 31 waits, 31
ticks late.

The largest call was 27736 instructions (89% of the budget), in `debug`,
ending 31 send waits, shortest first; 27749 since the change of
[2026-12-08](#2026-12-08). The first of the `TA_FIRST` semaphore cases below
exceeds it.

### Cost of the check for a first sender

Before `tkmc_complete_wait()` checked for a first sender that leaves, the
delays and semaphore waits took 25410 and 27270 instructions in `debug`, as in
the [single-sample measurements](#single-sample-measurements). The check adds
about 7 instructions to every delay and semaphore wait the handler ends.

Without the check, the 31 send waits took 26898 instructions longest first and
25038 shortest first. The check costs them more than the other waits:

- Longest first, it also compares each sender with the first. The total is about
  21 instructions for each wait.
- Shortest first, every time-out is of the first sender and looks for messages.
  The total is about 87 instructions for each wait.

### Longer messages

These counts hold for messages that never fit, and for the 5-byte messages
behind them. The handler copies the messages behind a first sender at about
23 instructions per byte in `debug` and 11 in the optimized presets, as a
receive does (see [mbf-di-budget.md](mbf-di-budget.md)). It copies as many bytes
as fit in the room of the ring, which only `bufsz` bounds.

So the budget is not promised for a time-out that lets longer messages go: in
`debug`, about 255 bytes more behind the 28 time-outs above would reach it. A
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

Measured on 2026-12-08 (JST) with QEMU `-icount shift=5`:

| Preset               | 31 `TA_FIRST` waits, longest first | 31 serving, shortest first | 31 serving, one limit |
| -------------------- | ---------------------------------: | -------------------------: | --------------------: |
| `debug`              |                              28743 |                      17933 |                 17918 |
| `debug-lto`          |                              28486 |                      17691 |                 17676 |
| `release`            |                               9152 |                       5798 |                  5813 |
| `release-lto`        |                               8469 |                       5060 |                  5075 |
| `relwithdebinfo`     |                               9184 |                       5830 |                  5845 |
| `relwithdebinfo-lto` |                               8501 |                       5092 |                  5107 |
| `minsizerel`         |                               9133 |                       5553 |                  5568 |
| `minsizerel-lto`     |                               9029 |                       5481 |                  5496 |

Compared with the `TA_CNT` semaphore waits of the
[message buffer table](#counts-with-message-buffer-senders) (27487 in `debug`,
8398 in `minsizerel`), the walk that stops at the head adds 1256 instructions in
`debug` and 735 in `minsizerel`. That is about 41 and 24 for each of the 31
time-outs.
The serving cases are cheaper: the odd waits end inside the walk of the wait
before them, so the handler scans the timer queue for half as many waits.

The largest call of all was 28743 instructions (92% of the budget), in `debug`,
the `TA_FIRST` case with every wait timing out, with 2507 instructions to spare;
28756, with 2494 to spare, since the change of [2026-12-08](#2026-12-08).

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
once more for the first waiter that stays. A walk reads the header of every
area, and a pool of `mplsz` bytes has at most `mplsz / 16` areas, so `mplsz`
alone bounds the time of one call of `tkmc_mpl_serve_waiters()`. One call of the
timer handler can end several time-outs that each make such a call.

No cost suite builds a pool with many areas. The counts in this note therefore
do not include such a walk. The budget is not promised for a time-out that serves
waiters of a pool with many areas, nor for longer messages behind a first sender
(see [message buffer senders](#message-buffer-senders)).

The check that decides whether to walk costs 7 instructions in `debug` for each
wait that the handler ends (see the [measurement record](#measurement-record)).
A `tk_rel_wai()` of the first waiter from a handler serves the waiters behind it
in that handler in the same way.

## Appendix: why semaphore time-outs skip the wait-queue walk

Time-outs of `TA_CNT` semaphore waits used to cost a third scan for each wait
that ended. The semaphore case was then over the budget in `debug`: 38201
instructions (122%), and 11639 in `minsizerel`. The first run of the case,
with the tasks beginning their waits in the order of their deadlines, took
36519 and 11233.

Each time-out called `tkmc_sem_serve_waiters()`, which walked the whole wait
queue of the semaphore and found nothing. Under `TA_CNT`, every request that
the semaphore's units (its count) covered had been served when the units were
signalled. A wait that leaves a `TA_CNT` queue frees nobody, so
`tkmc_complete_wait()` in [task.c](../../../kernel/task.c) now skips the walk
for `TA_CNT`. It keeps the walk for `TA_FIRST`, the attribute under which the
waiter at the head of the queue is served first, because a departing head may
have held back the waiters behind it.

The case dropped to 27471 in `debug` and 7666 in `minsizerel`. The deadline
order, the count of the ticks that passed and the wake-up requests are not
touched by this semaphore change.

Two checks fail if the skip is removed:

- In `debug`, the case goes over the budget without the skip.
- In `minsizerel`, the case is far inside the budget either way (11639
  against 31250), so the case also has to stay within a tenth of the budget of
  the delay case: 7666 against 7405 with the change, 11639 without it.

In the PC unit tests, the checker of the kernel queues fails a `TA_CNT`
waiter whose request the units cover, which is the fact that makes the skip
correct. `test_tk_sig_sem_with_ta_cnt_serves_every_request_units_cover` fails when a
signal stops at the first request it serves.
