# Fast locks

A fast lock gives mutual exclusion between tasks that rarely have to wait for
it. This page tells you how the fast lock and fast multi-lock calls wait, hand
over a lock and report errors.

## Creating and deleting locks

`CreateLock()` and `CreateMLock()` take a semaphore or an event flag of the
system, so the limits `CFN_MAX_SEMID` and `CFN_MAX_FLGID` bound the locks. A
full table is `E_LIMIT`. You own the control block (`FastLock` or `FastMLock`)
and must not touch its members. A lock is free after it is created. The kernel
links the calls only when a program uses them.

Both kinds of lock have `TA_NODISWAI`: a task that banned waits with
`tk_dis_wai()` still waits for a lock.

Deleting and creating a lock again starts a new lifetime, even if the semaphore
or event flag ID is reused. A released waiter from the old lifetime cannot join
the new queue or change its waiter count.

## `Lock()` and `Unlock()`

`Lock()` adds 1 to a count and enters the kernel only if the lock was held. It
then waits on the semaphore, with no time limit and in the order of task
priority. `Unlock()` signals the semaphore if a task waits, so the task that was
woken has the lock. Any task may call `Unlock()`.

A `Lock()` that finds the lock free calls no wait and works in every context.

### When `Lock()` does not get the lock

`Lock()` has no error return. A wait can end without the lock (`tk_rel_wai()`,
`DeleteLock()`, `tk_ter_tsk()`). The task's 1 then comes off the count as the
wait ends.

| Case                                                              | What `Lock()` does                                                                                                    |
| ----------------------------------------------------------------- | --------------------------------------------------------------------------------------------------------------------- |
| `tk_rel_wai()` released the task                                  | Adds its 1 again when the task runs, and waits again, or takes the lock at once if the holder gave it back meanwhile. |
| The lock was deleted after `tk_rel_wai()` released the task       | Returns without the lock and leaves the control block alone.                                                          |
| `DeleteLock()` released the task                                  | Returns without the lock.                                                                                             |
| The task cannot wait, because dispatch or interrupts are disabled | Returns without the lock. The 1 that the task added stays in the control block.                                       |
| The lock is deleted already                                       | Returns without the lock. The 1 that the task added stays in the control block.                                       |

## Multi-locks

A multi-lock has one lock for each bit of `UINT`, the numbers 0 to 31. The
numbers are independent, and the tasks that wait for one number queue in the
order of task priority.

### Waiting for a number

`MLock()` returns `E_OK` when it holds the number. `MLockTmo()` and
`MLockTmo_u()` return `E_TMOUT` no earlier than the time limit. The limit is in
ms or in µs, and `TMO_POL` does not wait.

### Handing over a number

`MUnlock()` gives the number to the task at the head of the queue for it. That
task holds the number from then on, before it runs, so a task that locks the
number next waits for it, as it does for a fast lock. A timed wait that has the
number handed over returns `E_OK`, and the time limit never restarts.

`MUnlock()` frees the number only if no task waits in a multi-lock call of that
lock. The count of those tasks goes up as a wait begins and down as it ends,
however it ends. Otherwise `MUnlock()` keeps the number held:

- for a task that waits for it, or
- if none does (the tasks wait for other numbers), for the next task that finds
  it held.

### Ending a wait

| Cause           | Result                            |
| --------------- | --------------------------------- |
| `DeleteMLock()` | The waiting tasks get `E_DLT`.    |
| `tk_rel_wai()`  | The released task gets `E_RLWAI`. |

A wait that fails leaves the number with its holder. A task that
`DeleteMLock()` released leaves the control block alone, so you can create the
block again at once. A task whose wait ended before the delete also leaves the
control block alone.

### Contexts

A wait in the task-independent portion, or in a task that cannot wait (dispatch
or interrupts disabled), gets the `E_CTX` of the event flag wait, even for a
number that `MUnlock()` kept for a waiter. A call in these contexts succeeds
when it needs no wait: no task holds the number, and `MUnlock()` is not keeping
it for a waiter.

### Errors

The multi-lock calls return `E_PAR` for:

- a NULL lock,
- a lock that is not created or is deleted,
- a number outside 0 to 31,
- a time limit below `TMO_FEVR`.

`MUnlock()` returns `E_PAR` for the first three, though the specification lists
only `E_OK` for it. `Lock()`, `Unlock()` and `DeleteLock()` check nothing.

## Ending a waiting task with `tk_ter_tsk()`

When `tk_ter_tsk()` ends a task that is in `Lock()` or a multi-lock call and
does not hold the lock, it leaves no count behind. This is true whether the
task:

- waits,
- is suspended as well, or
- is ready after `tk_rel_wai()` or a time limit ended its wait, and has not run
  yet. The kernel took the count back as the wait ended.

A count left behind would make the kernel treat the lock as one that a task
waits for. A `Lock()` that cannot wait (dispatch disabled) would then return
without the lock even when no task holds it, and `MUnlock()` would keep a number
held for a waiter that does not exist. The count is bookkeeping of the kernel,
not a resource that the task took.

A task that `Unlock()` or `MUnlock()` served holds the lock or the number,
though it has not run, and keeps it like any resource of a terminated task.

## Tests

| Tests                       | What they cover                                                                                                                                                                                                                                             |
| --------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `test/host/test_fastlock.c` | The calls that do not wait, every refusal, the state and the end cause of a waiting task, the order of the waiters, the context rules, the ban of waits, the use of the semaphores and event flags of the system and the counts that `tk_ter_tsk()` leaves. |
| `fastlock` QEMU suite       | With real tasks: contention, hand-over of a lock and of a number, the time limit, the end of a wait and a lock that is created again.                                                                                                                       |
