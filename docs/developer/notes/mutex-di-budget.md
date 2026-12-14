# Interrupt-disabled time of the mutex calls

This note records which mutex calls keep interrupts disabled for a time that
grows, the instruction budget for them, and the counts in each build. Read it
before you change the priority walk in [mutex.c](../../../kernel/mutex.c) or
the ready and wait queue moves in
[tkmc_change_priority()](../../../kernel/task.c), or when you need to know how
long a mutex call keeps interrupts disabled.

## Summary

- A mutex lock, unlock, delete, and a priority change that a mutex causes, run
  with interrupts disabled. The work grows in three places:
  - **The chain walk.** A `TA_INHERIT` holder that itself waits for a
    `TA_INHERIT` mutex passes its new priority on to the holder of that mutex,
    and so on. One hop costs about 340 instructions in `debug` and about 70 to
    80 in the optimized presets. Each hop needs a mutex of its own (the holder
    of one waits for another), so a chain has at most `CFN_MAX_MTXID` hops: 4
    by default. Tasks that wait for each other (a deadlock) close the chain
    into a ring; the walk stops at the first holder whose priority does not
    change, at the latest when it is back at the task that started it, and the
    code ends it after `CFN_MAX_TSKID` steps in any case.
  - **The move in a wait queue.** A waiter whose priority changes goes behind
    the tasks of its new priority, which walks the queue. The longest queue
    has `CFN_MAX_TSKID - 3` waiters (the idle task, the runner and the case
    are not waiting). The move of a waiter behind 28 others costs 450
    instructions more than with no other waiter in `debug`.
  - **The delete.** `tk_del_mtx()` ends every wait: about 200 instructions
    for each of the 29 waiters in `debug`.
- `tk_unl_mtx()` costs the same with 1 and with 29 waiters, within 9
  instructions: it hands the mutex to the first waiter and walks only the
  mutexes the old holder keeps (at most `CFN_MAX_MTXID`).
- The timer handler runs the same walk for each mutex waiter whose time limit
  passes. A tick that ends the limits of 13 waiters for the mutex of the top
  hop of a 4-hop chain, each at a level of its own, costs the handler 24291
  instructions in `debug` (78% of the budget), its own work included.
- The budget is 31250 instructions for one call, as for the timer handler in
  [timer-delay-budget.md](timer-delay-budget.md), the mailbox send in
  [mailbox-di-budget.md](mailbox-di-budget.md) and the message buffer calls in
  [mbf-di-budget.md](mbf-di-budget.md). The worst measured call is that call
  of the timer handler in `debug`; the worst call a task makes, `tk_del_mtx()`
  with 29 waiters in `debug`, took 6102 instructions (20% of the budget).
- These are QEMU instruction counts. Hardware latency requires
  target-specific measurement.

## Time-outs in the timer handler

A mutex waiter whose time limit passes leaves the queue in
`tkmc_timer_handler()`, and the holder follows by the same walk as for
`tk_rel_wai()`. A time-out that does not change the priority of the holder
(another waiter is as high) costs the first hop only. The walk goes on only
when the first waiter of the queue was the one to leave and the next one has
another priority, which happens at most once for each level between the best
the tasks may have and the level of the chain. So one tick that ends every time
limit of a chain costs the handler the walks of at most `CFN_MAX_PRI - 3`
levels (the runner and the case have levels of their own), besides its own
work for each time-out (see [timer-delay-budget.md](timer-delay-budget.md)).

`time_outs_of_many_waiters_in_one_handler_call_stay_within_budget` measures
that worst case: a chain of `CFN_MAX_MTXID` hops whose tasks all have the
lowest level, and 13 waiters (`TIMEOUT_WAITERS`) for the mutex of its top hop,
each at a level of its own from 2 to 14, with the same limit. The best waiter
is first in the timer queue and the first to end, so each time-out passes the
next level on to every holder. The test-only link wrap of `tkmc_timer_handler()`
reads `minstret` around the call on the trap path. The case checks that one
call ended every wait, with `E_TMOUT`, and that the call took the holders from
the best level to the level of the chain. Queued tasks that rank equal to or
below the holders add one comparison each (about 16 instructions in `debug`,
from the move behind 28 waiters below) to each move of a holder in a queue; the
11 tasks that the case leaves unused would add 2300 instructions at most
(estimate, not measured), which keeps the call under the budget.

## What is measured

`qemu-mutex-cost` (`test/suites/mutex_cost.c`) reads `minstret` before and
after one call made by a task, with no tick handler in between. Every task it
changes is below the case, so no call makes a task switch inside the
measurement. Each case measures a small and the largest configuration, checks
that the call did what the case means it to, and holds the largest to the
budget:

| Case | Call | Small | Largest |
| --- | --- | --- | --- |
| `tk_chg_pri_of_top_of_longest_chain_stays_within_budget` | `tk_chg_pri()` on the top task of a chain, which lifts every holder | 1 hop | `CHAIN_DEPTH` hops |
| `tk_rel_wai_of_top_of_longest_chain_stays_within_budget` | `tk_rel_wai()` on the top task, which lowers them again | 1 hop | `CHAIN_DEPTH` hops |
| `tk_chg_pri_behind_many_waiters_stays_within_budget` | `tk_chg_pri()` on the first waiter, which goes behind the others | 1 waiter | `WAITERS` waiters |
| `tk_unl_mtx_costs_same_with_any_number_of_waiters` | `tk_unl_mtx()` | 1 waiter | `WAITERS` waiters |
| `tk_del_mtx_with_many_waiters_stays_within_budget` | `tk_del_mtx()` | 1 waiter | `WAITERS` waiters |
| `time_outs_of_many_waiters_in_one_handler_call_stay_within_budget` | the timer handler, for time-outs of the waiters for the top mutex of a chain | 1 waiter | `TIMEOUT_WAITERS` waiters (13), each at a level of its own |

A chain of `d` hops has `d + 1` tasks and `d` mutexes: task `i` holds mutex
`i` and waits for mutex `i - 1`, task 0 sleeps, and the top task holds nothing.
Before the call the case checks the priority of every holder, and after it that
each one went where the walk should take it. The unlock may cost 100
instructions more with 29 waiters than with one.

## Results

Measured on 2026-12-14 (JST) with QEMU 11.1.0, `-icount shift=5`, the default
of the presets. The counts are the same in every run of a build.

| Preset | Lift, 1 hop | Lift, 4 hops | Per hop | Lower, 1 hop | Lower, 4 hops |
| --- | --- | --- | --- | --- | --- |
| `debug` | 829 | 1864 | 345 | 708 | 1743 |
| `debug-lto` | 812 | 1835 | 341 | 693 | 1716 |
| `release` | 214 | 427 | 71 | 180 | 393 |
| `minsizerel` | 233 | 470 | 79 | 202 | 439 |

| Preset | Behind, 1 waiter | Behind, 29 waiters | Unlock, 29 waiters over 1 | Delete, 1 waiter | Delete, 29 waiters |
| --- | --- | --- | --- | --- | --- |
| `debug` | 735 | 1183 | 9 | 642 | 6102 |
| `debug-lto` | 721 | 1169 | 9 | 630 | 6034 |
| `release` | 198 | 310 | 4 | 169 | 1765 |
| `minsizerel` | 213 | 325 | 4 | 188 | 1784 |

| Preset | Timer handler, 1 time-out | Timer handler, 13 time-outs |
| --- | --- | --- |
| `debug` | 2361 | 24291 |
| `debug-lto` | 2322 | 23976 |
| `release` | 578 | 6110 |
| `minsizerel` | 642 | 6456 |

## How to reproduce the counts

```shell
cmake --preset debug
cmake --build --preset debug
ctest --test-dir ../build/debug -V -R '^qemu-mutex-cost$'
```

Each `mutex-cost:` line of the output is one count.
