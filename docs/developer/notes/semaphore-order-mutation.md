# Semaphore request order: what the tests catch

This record is for developers who change how `tk_wai_sem()` orders requests,
or the semaphore tests. It shows which deliberately wrong versions of the order
rule the host tests and the QEMU semaphore tests detect.

## Summary

Fifteen wrong versions of the rule that decides whether a request takes units at
once were each put into `tk_wai_sem()` and run against both test sets. Every
wrong version fails at least one host test, although several fail only one. Six
wrong versions pass every QEMU test, so for those six the host tests are the
only check.

## The rule under test

`tk_wai_sem()` decides at once whether a request takes units or waits behind
the tasks that already wait (the `may_take` block in `kernel/semaphore.c`).
The rule depends on the semaphore's attributes:

| Attribute             | Meaning                                                     |
| --------------------- | ----------------------------------------------------------- |
| `TA_TFIFO`, `TA_TPRI` | The wait queue is in order of arrival, or of task priority. |
| `TA_FIRST`            | The task at the head of the wait queue is served first.     |
| `TA_CNT`              | The task with the smallest request is served first.         |

The current rule is:

- A request takes units at once only if enough are left.
- If tasks wait and the semaphore is not `TA_CNT`, the request also has to
  outrank the head of the queue. That is possible only under `TA_TPRI`, and
  only with a strictly higher priority.

A passing run of the correct rule does not show whether the tests would catch a
count-only rule or a wrong ordering check. So each wrong version below was run
against two test sets:

- the host tests: the PC unit tests, which the `host` preset builds into one
  program, `host-tests`;
- the QEMU semaphore tests: the four CTest tests that `ctest -R qemu-semaphore`
  selects, which are `qemu-semaphore`, `qemu-semaphore-wait-release` and their
  `-hostclock` runs on the host clock.

## Results

Each wrong version has a label from M0 to M13, plus M9b; M stands for mutation,
a deliberate change to the code that a test should detect. The columns are:

- "Host": the host tests that failed. They are in
  `test/host/test_semaphore.c`.
- "QEMU": the cases of the `semaphore` suite that failed. They fail in both the
  instruction-count and the host-clock run. "none" means that all four QEMU
  tests passed.

| Change to the rule                                                            | Host                        | QEMU                                                                                                                                             |
| ----------------------------------------------------------------------------- | --------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------ |
| M0 count only (`may_take = semcnt >= cnt`)                                    | order table, head-not-later | `semaphore_fifo_first_keeps_head_ahead`, `semaphore_tpri_first_lets_only_higher_priority_pass`, `semaphore_refused_request_is_served_after_head` |
| M1 refuse whenever a task waits, also under `TA_TPRI` (`TA_CNT` stays exempt) | order table, head-not-later | `semaphore_tpri_first_lets_only_higher_priority_pass`                                                                                            |
| M2 apply the rule under `TA_CNT` too                                          | order table                 | `semaphore_cnt_lets_small_request_pass`                                                                                                          |
| M3 `TA_TPRI` takes at once, whatever the priority                             | order table, head-not-later | `semaphore_tpri_first_lets_only_higher_priority_pass`                                                                                            |
| M4 `<=` for `<`                                                               | order table, head-not-later | `semaphore_tpri_first_lets_only_higher_priority_pass`                                                                                            |
| M5 `>` for `<`                                                                | order table, head-not-later | `semaphore_tpri_first_lets_only_higher_priority_pass`                                                                                            |
| M6 weigh the request against the last waiter, not the head                    | head-not-later              | none                                                                                                                                             |
| M7 skip the rule for a poll                                                   | order table, head-not-later | `semaphore_fifo_first_keeps_head_ahead`, `semaphore_tpri_first_lets_only_higher_priority_pass`                                                   |
| M8 skip the rule for a request with a time limit                              | order table, head-not-later | `semaphore_refused_request_is_served_after_head`                                                                                                 |
| M9 skip the rule for a wait for ever                                          | order table                 | none                                                                                                                                             |
| M9b skip the rule for a wait for ever, under `TA_TPRI` only                   | order table                 | none                                                                                                                                             |
| M10 let a request that may go first take units without a count check          | order table                 | none                                                                                                                                             |
| M11 check one unit, not the request, when tasks wait                          | order table                 | none                                                                                                                                             |
| M12 a refused request returns `E_TMOUT` instead of waiting                    | most tests                  | all four QEMU tests                                                                                                                              |
| M13 with no task waiting, take whenever any unit is left (`semcnt > 0`)       | maximum-counts              | none                                                                                                                                             |

The table shortens the test names:

| Short name     | Test                                                                 |
| -------------- | -------------------------------------------------------------------- |
| order table    | `test_tk_wai_sem_new_request_takes_units_only_in_semaphore_order`    |
| head-not-later | `test_tk_wai_sem_weighs_request_against_queue_head_not_later_waiter` |
| maximum-counts | `test_tk_sig_sem_counts_maximum_before_serving_waiters`              |

M12 breaks every wait, so most host tests fail. The row is here only to show
that the tests notice a request that should wait and does not.

## What the results show

Several wrong versions fail only one host test. The parts of the tests that
catch them are therefore needed:

- M9 and M9b skip the rule for a wait for ever. The order table runs each row
  also as a wait for ever, which queues the request with no timer, under both
  `TA_TFIFO` and `TA_TPRI`.
- M10 leaves out the count check on the path that lets a request go first. The
  order table has rows in which the request asks for more units than are left.
- M11 checks one unit, not the units the request asks for. The order table has
  rows with a head that waits for three units, two units left, and requests for
  two and for three units.
- M2 applies the rule under `TA_CNT` too. The order table has rows for `TA_CNT`.
- M6 compares with the last waiter. Only head-not-later can tell the head of the
  queue from its tail. It weighs requests of five priorities against a queue of
  two waiters, each as a poll and as a wait with a time limit.
- M13 takes any unit when no task waits. Only maximum-counts asks for more units
  than are left when no task waits.

M6, M9, M9b, M10, M11 and M13 pass the QEMU tests, and the host tests are what
catch these. In the QEMU cases in which the order
decides a request, the head of the queue waits for ever and the request polls
(`TMO_POL`). The exception is `semaphore_refused_request_is_served_after_head`, whose
request waits with a time limit, behind the head, under `TA_TFIFO`. No QEMU
case has the order refuse a request that then waits for ever, or weighs a
request against a queue of two under `TA_TPRI`.

## How to repeat it

Use a clean, disposable checkout with the build tools that
[Testing](../testing.md) describes. Run every command from the repository root.

1. Configure the correct implementation with `cmake --preset host` and
   `cmake --preset debug`. Then run the commands of step 3 to build it and to
   check that both test sets pass.
2. Edit the `may_take` block of `tk_wai_sem()` in `kernel/semaphore.c`: the
   lines from `BOOL may_take = ...` to the end of the `if` that follows. Apply
   one change from the results table, and keep the rest of the function
   unchanged.
3. Rebuild and run both test sets:

   ```shell
   cmake --build --preset host
   ctest --preset host
   cmake --build --preset debug
   ctest --test-dir build/debug -R "^qemu-semaphore" --output-on-failure --no-tests=error
   ```

4. Record the failing test names. Then undo the edit before you try another
   change; `git diff -- kernel/semaphore.c` must be empty after the
   restoration.
5. Rebuild and rerun the correct implementation to confirm that it passes.

The changes were made one at a time, and each one changed only the lines it
names.

## Notes on the method

- M0 replaces the whole ordering decision with the count-only predicate
  `BOOL may_take = semcb->semcnt >= cnt;` and leaves the following
  `if (may_take)` acquisition and the wait handling unchanged.
- No change is equivalent to the correct code: every one failed at least one
  test.
