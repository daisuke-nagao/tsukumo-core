# Timer handler cost when many waits end in one tick

This note records how many instructions the timer interrupt handler takes when
1, 8 and 29 timed waits with the same limit end in the same tick. Read it with
[timer-delay-budget.md](timer-delay-budget.md), which sets the handler's
budget and measures the worst cases that this note leaves out.

## Summary

- With 29 waits, plus one wait of the test runner, ending in one call, the
  handler took 7428 instructions in the `debug` preset and 3005 in
  `minsizerel`. (`debug` and `minsizerel` are CMake presets in
  `CMakePresets.json` with the Debug and MinSizeRel build types.)
- That is 24% and 10% of the budget of 31250 instructions, which
  [timer-delay-budget.md](timer-delay-budget.md) sets: a tenth of a 10 ms tick
  when QEMU runs with `-icount shift=5`, under which each instruction counts as
  32 ns of guest time. The handler is inside the budget in every case here.
- Each further wait costs the same, 220 instructions in `debug` and 93 in
  `minsizerel`.
- The worst cases, at the kernel's limit of 31 waits and with a late
  interrupt, are in [timer-delay-budget.md](timer-delay-budget.md).

## Why the cost grows with the number of waits

`tkmc_timer_handler()` in [timer.c](../../../kernel/timer.c) runs in the timer
interrupt, with interrupts disabled. The timer queue is in the order of the
deadlines, so the handler ends the first wait for as long as it is due, and takes
the elapsed ticks off the waits that are left in one pass at the end (see [Aging
the queue](timer-delay-budget.md#aging-the-queue)). So the work grows in
proportion to the waits. The kernel has at most 32 tasks (`CFN_MAX_TSKID`).

## What is measured

The instructions are counted with `minstret`, the RISC-V counter of retired
instructions, under `-icount`, as
[How instructions are counted](timer-delay-budget.md#how-instructions-are-counted)
explains.

- The handler is wrapped at link time (`--wrap=tkmc_timer_handler`). The
  wrapper reads `minstret` before and after the real handler, on the real trap
  path. The count leaves out the trap entry, the saving of registers,
  `schedule()` and the task switches.
- Each case starts n tasks that wait on a semaphore. After a tick edge (the
  point where a tick ends and the timer interrupt falls due), the case signals
  the semaphore, and every task then calls `tk_dly_tsk(50)`. All n sleeps
  start in the same tick and have the same limit, so they end in the same
  handler call. The case itself waits on a semaphore without a time limit, so
  it adds no entry to the timer queue.
- The wrapper counts, in each call, how many of the n sleeps the call ended.
  The suite reports the call that ended the most. The test runner
  (`test/runner.c`, which runs each test case in its own task) polls with its
  own timed sleep, and that sleep ends in the same call in every run here.
  Each count below therefore covers the n waits plus one other. The report line
  says how many others there were.
- A case fails if the sleeps do not have the same number of ticks left, which
  means the burst of `tk_dly_tsk(50)` calls crossed a tick edge. It also fails
  if no handler call ended all n sleeps, or if a task did not wake.
- 29 is the most this suite can make: 32 tasks, less the idle task, the runner
  and the case. The kernel allows 31, every task but the idle task, and
  `qemu-timer-cost-max` measures the worst cases there (see
  [timer-delay-budget.md](timer-delay-budget.md)).

## Results

Instructions in the timer handler, under QEMU `-icount shift=5`, with clang
20.1.7 and QEMU 11.1.0:

| Waits ended in one call | `debug` | `minsizerel` |
| ----------------------- | ------- | ------------ |
| 1 (+1 other)            | 1268    | 401          |
| 8 (+1 other)            | 2808    | 1052         |
| 29 (+1 other)           | 7428    | 3005         |

Instructions per ended wait, counting the other one (2, 9 and 30 waits):

| Waits ended in one call | `debug` | `minsizerel` |
| ----------------------- | ------- | ------------ |
| 2                       | 634     | 201          |
| 9                       | 312     | 117          |
| 30                      | 248     | 100          |

The cost per wait falls, because every call has a fixed part whatever ends in it.
From 2 to 9 and from 9 to 30 waits, each further wait adds 220 instructions in
`debug` and 93 in `minsizerel`, so the cost is linear in the waits.

A tick is 10 ms and holds 312500 instructions at shift 5. The handler with 29
waits and the runner's one takes about 2.4% of a tick in `debug` and 1.0% in
`minsizerel`.

## How to reproduce the counts

1. From the root of the repository, build with the `debug` or the
   `minsizerel` preset:

   ```shell
   cmake --preset debug
   cmake --build --preset debug
   ```

2. Run the suite and read the lines that start with `timer-cost:`. CTest prints
   the log of a passing test only with `-V`. The pattern also runs
   `qemu-timer-cost-max`, whose lines start with `timer-cost-max:`:

   ```shell
   ctest --test-dir build/debug -R qemu-timer-cost -V
   ```

   For `minsizerel`, use that preset name and `build/minsizerel`.

The suite is registered only when CMake finds QEMU at configure time and
`QEMU_ICOUNT_SHIFT` is a number of 8 or less. The default is 5. Like
`qemu-mailbox-cost`, it has no host-clock run, because `minstret` counts
instructions only under `-icount`.

## Limits of the measurement

- It counts instructions, not time, and 312500 instructions per tick is a
  property of the `-icount` setting, so a board will differ (see
  [How instructions are counted](timer-delay-budget.md#how-instructions-are-counted)).
- Interrupts stay off for the whole trap. The time they stay off is longer
  than these counts, which leave out the trap entry, `schedule()` and the
  switches.
- The wrapper adds a few instructions of its own, the same for every case. The
  queue length and the state of the n tasks are read outside the instruction
  count.
- Only waits with the same limit, started in one tick, were measured here.
  Waits that end together because an interrupt came late have different
  deadlines; [timer-delay-budget.md](timer-delay-budget.md) measures them.
- The extra wait is the runner's. The schedule under `-icount` fixes the ticks
  in which it ends, so it was there in every run, but a change to the runner or
  to the suite can move it out of the call. The report line shows whether it was
  there.
- At `QEMU_ICOUNT_SHIFT=8` a tick holds about 39000 instructions. The burst of
  29 may not fit in one tick, and the case then fails with the message that
  the waits did not start in one tick.
- The check that the sleeps began in one tick compares the ticks they have
  left. It assumes the timer queue stores a count of ticks for each entry.
