# Interrupt-disabled time of the mutex calls

Do the mutex calls keep interrupts disabled for at most 31250 instructions?
Every measured call that a task makes stays within that budget. The timer
handler exceeds it in the unoptimized presets when many mutex waits time out
while every other task but idle is on the timer queue. Read this note before you
change the priority walk in [mutex.c](../../../kernel/mutex.c) or the ready and
wait queue moves in [tkmc_change_priority()](../../../kernel/task.c).

## Summary

- Locking, unlocking and deleting a mutex all run with interrupts disabled, and
  so does a priority change that a mutex causes.
- The work grows in [three places](#where-the-work-grows): the chain walk, the
  move in a wait queue and the delete.
- `tk_unl_mtx()` costs the same with 1 and with 29 waiters, within 9
  instructions: it hands the mutex to the first waiter and walks only the
  mutexes the old holder keeps (at most `CFN_MAX_MTXID`). A mutex with neither
  `TA_INHERIT` nor `TA_CEILING` changes no priority, so its lock and unlock walk
  no mutexes.
- The budget is 31250 instructions for one call, as for the timer handler in
  [timer-delay-budget.md](timer-delay-budget.md), the mailbox send in
  [mailbox-di-budget.md](mailbox-di-budget.md) and the message buffer calls in
  [mbf-di-budget.md](mbf-di-budget.md).
- The worst call a task makes, `tk_del_mtx()` with 29 waiters in `debug`, took
  7457 instructions (24% of the budget).
- The timer handler runs the same walk for each mutex waiter whose time limit
  passes. The measured tick ends the limits of 14 waiters, each at a level of
  its own, for the mutex of the top hop of a 4-hop chain. It costs the handler
  27642 instructions in `debug` (88% of the budget), its own work included.
- When every task but idle waits with a time limit, the handler scans a longer
  timer queue for each wait it ends. The same 14 time-outs then cost the handler
  34662 instructions in `debug` (111%), over the budget by 3412 instructions,
  and 10086 (32%) in `minsizerel`. The suite holds this case to the budget in
  optimized builds only, so no test guards the budget for it in `debug`.
- These are QEMU instruction counts. Hardware latency requires
  target-specific measurement.

### Where the work grows

The chain walk:

- A `TA_INHERIT` holder that itself waits for a `TA_INHERIT` mutex passes its
  new priority on to the holder of that mutex, and so on.
- One hop costs about 374 instructions in `debug` and 74 to 82 in the
  optimized presets.
- Each hop needs a mutex of its own (the holder of one waits for another), so a
  chain has at most `CFN_MAX_MTXID` hops: 4 by default.
- Tasks that wait for each other (a deadlock) close the chain into a ring. The
  walk stops at the first holder whose priority does not change, at the latest
  when it is back at the task that started it, and the code ends it after
  `CFN_MAX_TSKID` steps in any case.

The move in a wait queue:

- A waiter whose priority changes goes behind the tasks of its new priority,
  which walks the queue.
- The longest queue has `CFN_MAX_TSKID - 3` waiters (the idle task, the runner
  and the case are not waiting).
- In `debug`, moving a waiter behind 28 others costs 448 instructions more than
  moving one when no other task waits.

The delete:

- `tk_del_mtx()` ends every wait: about 241 instructions for each of the 29
  waiters in `debug`.

## What is measured

`qemu-mutex-cost` (`test/suites/mutex_cost.c`) reads `minstret` before and after
one call made by a task, with no tick handler in between. Every task that the
call changes has a lower priority than the case, so no call makes a task switch
inside the measurement. The last three cases measure the timer handler instead
(see [time-outs in the timer handler](#time-outs-in-the-timer-handler)). Each
case measures a small and the largest configuration and checks that the call did
what the case means it to. All but the last hold the largest to the budget, and
the last does so in optimized builds only:

| Case                                                                | Call                                                                           | Small      | Largest                                                    |
| ------------------------------------------------------------------- | ------------------------------------------------------------------------------ | ---------- | ---------------------------------------------------------- |
| `tk_chg_pri_of_top_of_longest_chain_stays_within_budget`            | `tk_chg_pri()` on the top task of a chain, which lifts every holder            | 1 hop      | `CHAIN_DEPTH` hops                                         |
| `tk_rel_wai_of_top_of_longest_chain_stays_within_budget`            | `tk_rel_wai()` on the top task, which lowers them again                        | 1 hop      | `CHAIN_DEPTH` hops                                         |
| `tk_chg_pri_behind_many_waiters_stays_within_budget`                | `tk_chg_pri()` on the first waiter, which goes behind the others               | 1 waiter   | `WAITERS` waiters                                          |
| `tk_unl_mtx_costs_same_with_any_number_of_waiters`                  | `tk_unl_mtx()`                                                                 | 1 waiter   | `WAITERS` waiters                                          |
| `tk_del_mtx_with_many_waiters_stays_within_budget`                  | `tk_del_mtx()`                                                                 | 1 waiter   | `WAITERS` waiters                                          |
| `time_out_of_one_waiter_in_the_handler_stays_within_budget`         | the timer handler, for the time-out of one waiter for the top mutex of a chain | 1 waiter   | (the small configuration of the next two)                  |
| `time_outs_of_many_waiters_in_one_handler_call_stay_within_budget`  | the timer handler, for time-outs of the waiters for the top mutex of a chain   | 1 waiter   | `TIMEOUT_WAITERS` waiters (14), each at a level of its own |
| `time_outs_with_every_task_timed_stay_within_budget_when_optimized` | the same, with every task but idle on the timer queue                          | 14 waiters | 14 waiters, 10 sleepers, the chain and the case timed      |

A chain of `d` hops has `d + 1` tasks and `d` mutexes: task `i` holds mutex
`i` and waits for mutex `i - 1`, task 0 sleeps, and the top task holds nothing.
Before the call the case checks the priority of every holder, and after it that
each one went where the walk should take it. The unlock may cost 100
instructions more with 29 waiters than with one.

### Time-outs in the timer handler

A mutex waiter whose time limit passes leaves the queue in
`tkmc_timer_handler()`, and the holder follows by the same walk as for
`tk_rel_wai()`. A time-out that does not change the priority of the holder
(another waiter is as high) costs the first hop only. The walk goes on only
when the first waiter of the queue was the one to leave and the next one has
another priority. So the number of full walks in one call is at most the number
of levels the waiters can have below the highest one.

The handler also scans the timer queue once for each wait it ends, and twice
more at the end of the call: a last search for a due wait and the pass that ages
the waits that are left. So every task that sleeps with a time limit adds to
each time-out (see [timer-delay-budget.md](timer-delay-budget.md)).

Three cases measure the time-out of one waiter and then the worst combination
that the suite can build.

The chain has `CFN_MAX_MTXID` hops, and every task of it has the lowest level,
`CFN_MAX_PRI`. `TIMEOUT_WAITERS` tasks wait for the mutex of its top hop, each
at a level of its own, with the same time limit. `TIMEOUT_WAITERS` is the
smaller of two counts: the levels 2 to `CFN_MAX_PRI - 1`, and the tasks that are
left. It is 14 with the default configuration. Level 1 belongs to the runner (a
program without the runner has one more level, which adds one more walk, about
1910 instructions in `debug`).

The waiter of the highest priority is first in the timer queue and the first to
end, so each time-out passes the next level on to every holder.

The test-only link wrap of `tkmc_timer_handler()` reads `minstret` around the
call on the trap path. The cases check that one call ended every wait, with
`E_TMOUT`, and that the call took the holders from the highest level to the
level of the chain. The call must cost at least three quarters of a
`tk_rel_wai()` walk (lowering the chain) for each time-out but the first. This
check fails if the handler ends the waits in another order, because each walk
then stops at the first hop.

- `time_outs_of_many_waiters_in_one_handler_call_stay_within_budget`: only the
  runner's polling `tk_dly_tsk(1)` is on the timer queue besides the waiters.
- `time_outs_with_every_task_timed_stay_within_budget_when_optimized`: the
  other 10 tasks sleep, and the chain and the case wait, with a time limit that
  ends long after, so every task but idle is on the timer queue. In an
  unoptimized build the count is over the budget, so the case holds it to the
  budget only when the build is optimized (`__OPTIMIZE__`) and prints it
  either way.

The cases hand each other numbers in statics, so they run in this order: the
second takes the cost of one time-out and of lowering a chain from the first,
and the third takes the cost of the second. A later case fails if the one
before it did not run.

## Results

The counts were measured with clang 20.1.7 and QEMU 11.1.0 (`virt`,
`-icount shift=5`). They are the same in every run of a build. They change with
the compiler, the build options and the kernel source, so measure them again
after such a change.

| Preset               | Lift, 1 hop | Lift, 4 hops | Per hop | Lower, 1 hop | Lower, 4 hops |
| -------------------- | ----------- | ------------ | ------- | ------------ | ------------- |
| `debug`              | 936         | 2058         | 374     | 804          | 1926          |
| `debug-lto`          | 921         | 2031         | 370     | 787          | 1897          |
| `release`            | 244         | 466          | 74      | 231          | 453           |
| `release-lto`        | 243         | 465          | 74      | 232          | 454           |
| `relwithdebinfo`     | 246         | 468          | 74      | 231          | 453           |
| `relwithdebinfo-lto` | 245         | 467          | 74      | 232          | 454           |
| `minsizerel`         | 263         | 509          | 82      | 249          | 495           |
| `minsizerel-lto`     | 261         | 507          | 82      | 247          | 493           |

| Preset               | Behind, 1 waiter | Behind, 29 waiters | Unlock, 29 waiters over 1 | Delete, 1 waiter | Delete, 29 waiters |
| -------------------- | ---------------- | ------------------ | ------------------------- | ---------------- | ------------------ |
| `debug`              | 818              | 1266               | 9                         | 709              | 7457               |
| `debug-lto`          | 806              | 1254               | 9                         | 694              | 7246               |
| `release`            | 227              | 339                | 4                         | 219              | 2571               |
| `release-lto`        | 225              | 337                | 4                         | 216              | 2568               |
| `relwithdebinfo`     | 229              | 341                | 4                         | 219              | 2571               |
| `relwithdebinfo-lto` | 227              | 339                | 4                         | 216              | 2568               |
| `minsizerel`         | 242              | 354                | 4                         | 241              | 2621               |
| `minsizerel-lto`     | 240              | 352                | 4                         | 234              | 2614               |

| Preset               | Timer handler, 1 time-out | 14 time-outs | 14 time-outs, every task timed |
| -------------------- | ------------------------- | ------------ | ------------------------------ |
| `debug`              | 2799                      | 27642        | 34662                          |
| `debug-lto`          | 2745                      | 26925        | 33179                          |
| `release`            | 665                       | 6957         | 9921                           |
| `release-lto`        | 660                       | 6952         | 9915                           |
| `relwithdebinfo`     | 666                       | 6958         | 9922                           |
| `relwithdebinfo-lto` | 661                       | 6953         | 9916                           |
| `minsizerel`         | 759                       | 7363         | 10086                          |
| `minsizerel-lto`     | 753                       | 7357         | 10079                          |

## How to reproduce the counts

```shell
cmake --preset debug
cmake --build --preset debug
ctest --test-dir build/debug -V -R '^qemu-mutex-cost$'
```

Each `mutex-cost:` line of the output is one count.

## Limits of the measurement

A task that waits in a queue ahead of a moved holder (its priority is equal or
higher) adds one comparison to each move, about 16 instructions in `debug` (from
the move behind 28 waiters in the [results](#results)). The cases queue no task
like that; the cost is not measured.
