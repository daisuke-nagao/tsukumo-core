# Device management

This page describes how to register a device driver, read the information of a
device, open a device and transfer data. It also states what the kernel frees,
and what stays behind, when a task ends inside a device call.
[Kernel behavior](../behavior.md#terms-used-on-these-pages) defines the shared
terms, such as task-independent portion.
[Device driver interfaces](../../device-interfaces.md) describes the headers in
`include/device/`, which a driver and its application share.

## Device registration

`tk_def_dev()` registers, updates or deletes a device driver by the physical
device name. `tk_ref_idv()` gives the initial information of the device
management.

The calls of [Device I/O](#device-io) use the table of registered devices. The
driver functions of `T_DDEV` are called from those calls only.

### Names and subunits

- A name is 1 to 8 ASCII letters. A NULL name, an empty name, a longer one, or
  one with a digit or another character is `E_PAR`.
- `nsub` is 0 to 255. Any other value is `E_PAR`.
- The logical name of the last subunit is the name followed by the number
  `nsub - 1`. If it exceeds 8 characters, the call returns `E_PAR`.

### Driver attributes

`drvatr` takes `TDA_OPENREQ`, `TDA_TMO_U` and `TDA_DEV_D` (`TK_SUPPORT_LARGEDEV`
is true). Any undefined bit is `E_RSATR`.

### Device IDs

The call returns the device ID, also for a delete.

- The ID is `(index + 1) << 8`, where `index` is the position in the table of
  `CFN_MAX_REGDEV` entries (8 unless the build sets it).
- The IDs of two devices are 256 apart, because the specification gives subunit
  `n` the ID `devid + n + 1` and allows up to 255 subunits.

A new name with no free entry is `E_LIMIT`.

### Updating a device

A name that is registered again is an update and keeps its ID, also when the
table is full.

You may update a device that is open. The update takes effect for the next call
of a driver function. One update is refused: if it adds or removes `TDA_DEV_D`
while the device has an open descriptor, it is `E_BUSY` and changes nothing. The
request packets of the open descriptors have the layout that `TDA_DEV_D` chose.

### Deleting a device

A NULL `ddev` deletes the device. A delete of a name that is not registered is
`E_NOEXS`.

Deleting a device that has an open descriptor is `E_BUSY` and changes nothing,
as in the reference implementation. The specification lists only `E_LIMIT` and
`E_NOEXS` for this call and does not say what a delete of an open device does.

### Initial information

The kernel has no event message buffer of its own, so `evtmbfid` of the packet
is 0, both from `tk_def_dev()` and from `tk_ref_idv()`. `tk_def_dev()` writes the
packet only when it registers or updates.

`tk_ref_idv()` returns `E_PAR` for a NULL packet, and `E_CTX` in the
task-independent portion and before the first task.

### Contexts and order of checks

`tk_def_dev()` checks in this order, and a refused call changes nothing:

1. The parameters.
2. The context. The call returns `E_CTX` in the task-independent portion, with
   dispatch disabled and before the first task starts, as `tk_evt_ssy()` does
   (see [Subsystems](subsystems.md)). You may call it with interrupts disabled.
3. The table.

### Events to the subsystems

After the table is changed, `tk_def_dev()` calls `tk_evt_ssy()` for every
subsystem, with the device ID as `info` and one of these events:

| Event                 | Change             |
| --------------------- | ------------------ |
| `TSEVT_DEVICE_REGIST` | Register or update |
| `TSEVT_DEVICE_DELETE` | Delete             |

`tk_def_dev()` ignores the result, because the table has changed already.

The call to `tk_evt_ssy()` comes after the critical section of `tk_def_dev()`,
in the interrupt state of the caller. A task with interrupts disabled therefore
gets the event with them disabled.

### Order of the events

The events reach the subsystems in the order of the changes of the table. To
keep that order, a task holds a lock from the change to the end of the event.
Another task that calls `tk_def_dev()` waits until the lock is free.

A caller with interrupts disabled cannot wait and does not take the lock. Its
event can come before the event of a task that is between its change and its
event.

#### Calling tk_def_dev from an event function

The lock is recursive, so an event function can call `tk_def_dev()`. The nested
change and its event then happen inside the event function, before it returns.
The nested event reaches every subsystem before the outer event reaches the
subsystems after the calling one. A later subsystem therefore sees the inner
device first.

An event function must not wait for a task that may call `tk_def_dev()` in the
meantime. That task waits for the lock and cannot serve the task that waits for
it, so the two deadlock.

#### Waiting for the lock

Neither `tk_rel_wai()` nor `tk_dis_wai()` on the waiting task ends its wait.

A task that can wait is in the [quasi-task
portion](../interrupts.md#quasi-task-portion) for the whole call, also while it
waits for the lock. A task exception raised for it therefore starts after the
call has released the lock. A handler that ends the task or leaves with
`longjmp` cannot keep the lock or a count of waiters.

The first task that has to wait takes a semaphore of the system for the lock and
keeps it:

- One of the `CFN_MAX_SEMID` semaphores is gone from then on.
- An application must not delete that semaphore.
- If no semaphore is left, the call is `E_LIMIT` and changes nothing.

The release wakes every waiter, and each looks at the lock again. A waiter that
is refused or ended therefore does not leave the next one asleep.

A waiter counts until it runs, so a release in between signals for it again.
Each of these spare wake-ups costs a later waiter one more look at the lock.

#### When a task ends during the call

A task can end between its change and its event, for example in an event
function, through `tk_ter_tsk()`, `tk_ext_tsk()` or `tk_exd_tsk()`. It then never
releases the lock:

- The kernel releases the lock for the task, with every level of its depth, and
  wakes the waiters.
- The event function is not unwound.
- The subsystems after it do not get the event of that change.

A task can also end while it counts as a waiter: in the wait, or just before or
after it. Only `tk_ter_tsk()` from another task does this. The task cannot end
itself then, because it runs no code of its own until the call returns, and its
task exception handler is held back until then.

The kernel takes the ended waiter out of the count. A count that stayed too high
would make every later release signal the semaphore too often. In the end a
signal that would overflow the semaphore (`E_QOVR`) would change nothing, and the
real waiters would sleep for good.

What the ended waiter leaves in the semaphore depends on when it ended:

- After a release woke it: no token, because the release hands its tokens to the
  tasks that wait in the semaphore.
- After it counted itself and before it began to wait: one token for each
  release that came in between. Each token is a spare wake-up, with no cost
  beyond the one more look described under
  [Waiting for the lock](#waiting-for-the-lock).

### Tests

`test/host/test_device.c` checks:

- every rule of the name and `nsub`, the attributes, the contexts and the order
  of the checks,
- the IDs, update and delete, and a full table,
- the events and what they carry, and the packet,
- a long random run against a model of the table,
- that the lock is held, with the task in the quasi-task portion, while the
  subsystems are told,
- that a task that waits for the lock is in the quasi-task portion,
- that an event function can register a device,
- that a caller with interrupts disabled does not take the lock,
- that a refused call (an unknown name, a bad parameter, a full table) leaves the
  lock free,
- the `E_LIMIT` of a task that must wait and finds no semaphore,
- that a task which ends in an event function leaves the lock free.

`test/host/test_deviceio.c` checks the `E_BUSY` of a delete while the device is
open.

The `device` QEMU suite checks:

- tasks that register different devices and the same one,
- the event reaching a real subsystem,
- the order of the events when a second task changes the table while the first
  one is still telling the subsystems, also after a `tk_rel_wai()` on the second,
- the packets of both calls,
- a refusal in a handler of the task-independent portion,
- that a waiter that is refused does not leave the next waiter asleep,
- that `tk_dis_wai()` does not end the wait,
- that a task exception which an event function raises for its own task starts
  the handler when the call ends, so that a handler which ends the task does not
  keep the lock,
- that a task which ends in an event function leaves the lock free, and the
  waiting task goes on.

## Device information

These calls read the table of [registered devices](#device-registration) and the
table of open devices. None of them waits or calls a driver function.

| Call            | Gives                                                |
| --------------- | ---------------------------------------------------- |
| `tk_get_dev()`  | The name of a device from its ID                     |
| `tk_ref_dev()`  | The ID and the information of a device from its name |
| `tk_oref_dev()` | The same for an open descriptor                      |
| `tk_lst_dev()`  | A list of the registered devices                     |

### Names and IDs

A logical name is the physical name followed by the number `n` of a subunit (0 to
`nsub - 1`, up to 3 digits). The ID of that subunit is the ID of the physical
device plus `n + 1`. `tk_opn_dev()` reads names and IDs in the same way.

Leading zeros are read as digits (`hda01` is subunit 1). A subunit therefore has
several names for `tk_ref_dev()` and one name from `tk_get_dev()`.

### Results of tk_get_dev, tk_ref_dev and tk_oref_dev

`tk_get_dev()` writes the name, at most `L_DEVNM + 1` bytes with the NUL. It
returns the ID of the physical device, also for a subunit.

`tk_ref_dev()` returns the ID of the device it names, which is a subunit's ID for
a logical name. It writes these fields to `rdev`, and a NULL `rdev` writes
nothing:

| Field                     | Value                                          |
| ------------------------- | ---------------------------------------------- |
| `devatr`, `blksz`, `nsub` | As registered                                  |
| `subno`                   | 0 for a physical device, `n + 1` for a subunit |

`tk_oref_dev()` does the same for the device that `dd` names.

### Listing devices with tk_lst_dev

The registered devices are numbered 0 to N - 1 in the order of the table entries.
A device that is registered after a delete may take the place of the one deleted.

The call writes `ndev` entries from number `start`. An entry holds `devatr`,
`blksz`, `nsub` and the physical name. The name is padded with NUL up to
`L_DEVNM`, and has no NUL when it has 8 letters.

The result is the number of devices from `start` on, N - `start`. A result of
`ndev` or less means that all were written. `ndev` 0 writes nothing and accepts a
NULL `ldev`.

### Errors

A refused call writes nothing.

| Call                           | Error     | Cause                                                                                                           |
| ------------------------------ | --------- | --------------------------------------------------------------------------------------------------------------- |
| `tk_get_dev()`, `tk_ref_dev()` | `E_PAR`   | `devnm` is NULL, as for `tk_opn_dev()`.                                                                         |
| `tk_get_dev()`                 | `E_NOEXS` | `devid` is not a registered device or one of its subunits.                                                      |
| `tk_ref_dev()`                 | `E_NOEXS` | No registration has the name (also a name with too many letters or digits), or the subunit is above `nsub - 1`. |
| `tk_oref_dev()`                | `E_ID`    | `dd` is out of range, free, being opened or being closed.                                                       |
| `tk_lst_dev()`                 | `E_PAR`   | `start` or `ndev` is negative, or `ldev` is NULL with `ndev` above 0.                                           |
| `tk_lst_dev()`                 | `E_NOEXS` | `start` is N or more, also with an empty table.                                                                 |

The specification lists neither `E_PAR` case of `tk_lst_dev()`. The reference
implementation returns `E_PAR` for a negative number and does not check the
pointer.

A `tk_def_dev()` update may lower `nsub` while a subunit is open. The descriptor
still names that subunit, so `tk_oref_dev()` gives its `subno` although it is
above the new `nsub`. `tk_get_dev()` of its ID is `E_NOEXS`.

### Contexts and order of checks

The checks run in this order:

1. The parameters: `E_PAR`, and `E_ID` for an out-of-range `dd`.
2. The context: `E_CTX` in the task-independent portion and before the first task
   starts.
3. The state: `E_ID` for a `dd` that is not open.

The calls never wait, so they work in the quasi-task portion and with interrupts
or dispatch disabled. They read the table with interrupts disabled, so the
answer is one state of the table.

### Tests

`test/host/test_deviceinfo.c` checks:

- the names and IDs of every unit of a device (a round trip over 256 units),
- the information of a physical device and a subunit,
- every refusal and that it writes nothing,
- a descriptor that is being opened or closed,
- the list from every `start` with a short, a long and an empty `ndev`,
- a delete and a registration between two lists, also from a `start` behind a
  free entry,
- the order of the checks, and the contexts.

The `device` and `deviceio` QEMU suites read the information on the target.

## Device I/O

| Call                             | What it does                                                 |
| -------------------------------- | ------------------------------------------------------------ |
| `tk_opn_dev()`                   | Opens a registered device and gives a device descriptor `dd` |
| `tk_cls_dev()`                   | Closes the descriptor                                        |
| `tk_rea_dev()`, `tk_wri_dev()`   | Start a request and return its ID                            |
| `tk_wai_dev()`                   | Waits for the end of requests                                |
| `tk_srea_dev()`, `tk_swri_dev()` | Start a request and wait for its end in one call             |
| `tk_sus_dev()`                   | Suspends the devices                                         |
| `tk_evt_dev()`                   | Sends an event to a driver                                   |

`tk_rea_dev_du()`, `tk_wri_dev_du()`, `tk_srea_dev_d()`, `tk_swri_dev_d()` and
`tk_wai_dev_u()` are the same calls with a 64-bit start number or a time limit in
microseconds.
[64-bit start numbers and limits in microseconds](#64-bit-start-numbers-and-limits-in-microseconds)
says what differs.

### Device descriptors

The table has `CFN_MAX_OPNDEV` entries (16 unless the build sets it), and `dd` is
the index plus 1.

Each descriptor owns one semaphore of the system (one of the `CFN_MAX_SEMID`),
which `tk_cls_dev()` waits on. The semaphore has `TA_NODISWAI`, so `tk_dis_wai()`
cannot make the close fail. A `tk_rel_wai()` on the closing task makes it wait
again.

`tk_opn_dev()` returns `E_LIMIT` when no entry is free or no semaphore is left.

### Device names

The name is the physical name, or the physical name followed by the number `n` of
a subunit (up to 3 digits). The unit is `n + 1`. The device ID that the driver
gets is the physical ID plus the unit, as in `tk_def_dev()`.

These names are `E_NOEXS`:

- a name that is not registered,
- a subunit above `nsub - 1`,
- a name that has other characters than letters and digits in that order,
- a name of more than `L_DEVNM` (8) characters in all. Leading zeros of `n`
  count.

### Open modes

`omode` needs `TD_READ`, `TD_WRITE` or `TD_UPDATE`; otherwise the call returns
`E_PAR`. You can add `TD_EXCL`, `TD_WEXCL` and `TD_REXCL`. No other bit of
`omode` is checked.

An open that the descriptors of the same device forbid by Table 1 of the
specification is `E_BUSY`. The physical device counts together with all its
subunits, and two subunits do not count together.

An open of a unit also returns `E_BUSY` in these cases:

- Another `tk_opn_dev()` is setting up a descriptor of the same unit, which
  includes the time that its open function runs.
- A `tk_cls_dev()` of the same unit is in step 5 of
  [closing a device](#closing-a-device), also when it skips the close function.
  The earlier steps of a close do not cause this error.

The caller can retry after that call returns. If a task ended inside one of
these calls, the unit can stay `E_BUSY` for good (see [a task that ends in
tk_opn_dev or tk_cls_dev](#a-task-that-ends-in-tk_opn_dev-or-tk_cls_dev)).

### Driver functions

This page calls `execfn` the start function, `waitfn` the wait function and
`abortfn` the abort function of a driver.

#### When the open and close functions run

| Function       | Without `TDA_OPENREQ`        | With `TDA_OPENREQ` |
| -------------- | ---------------------------- | ------------------ |
| Open function  | For the first open of a unit | For every open     |
| Close function | For the last close of a unit | For every close    |

`TD_EJECT` reaches the close function of the last close only.

An error of the open function frees the descriptor and is the result of
`tk_opn_dev()`. An error of the close function is the result of `tk_cls_dev()`.
The descriptor is free in both cases.

#### Functions that are NULL

A driver function that is NULL is skipped, except in these cases:

| Missing function | Calls that return `E_NOSPT`    |
| ---------------- | ------------------------------ |
| Start function   | `tk_rea_dev()`, `tk_wri_dev()` |
| Wait function    | `tk_wai_dev()`                 |
| Event function   | `tk_evt_dev()`                 |

#### Context of a driver function

A driver function runs in the calling task with interrupts enabled and no kernel
lock held. It runs as the quasi-task portion of the task (`tk_ref_sys()` reports
`TSS_QTSK`), so it can wait.

With `TDA_TMO_U` the time limits that the driver functions get are in
microseconds. `TMO_POL` and `TMO_FEVR` are unchanged.

### Common attributes

A negative `start` of a transfer is an attribute data number. The numbers -1 to
-99 have the same meaning for all devices:

| Data number      | Access     | Data         | Content                                       |
| ---------------- | ---------- | ------------ | --------------------------------------------- |
| `TDN_EVENT`      | Read/write | `ID`         | The message buffer for the events of a device |
| `TDN_DISKINFO`   | Read       | `DiskInfo`   | The format and the size of a disk             |
| `TDN_DISPSPEC`   | -          | -            | Reserved                                      |
| `TDN_PCMCIAINFO` | -          | -            | Reserved                                      |
| `TDN_DISKINFO_D` | Read       | `DiskInfo_D` | `DiskInfo` with a 64-bit number of blocks     |

The kernel passes these numbers to the driver like any other `start`, and does
not convert between `DiskInfo` and `DiskInfo_D`. A driver returns `E_PAR` for a
number that it does not support.

The initial value of `TDN_EVENT` is the `evtmbfid` that `tk_def_dev()` gives the
driver. It is 0 (see [Initial information](#initial-information)), so a driver
sends no events until an application writes the ID of a message buffer.

#### Messages of TDN_EVENT

A driver reports an event, such as an inserted medium, as a message to the
message buffer of `TDN_EVENT`. The kernel does not send or read these messages.

| Type          | Members                    | Use                                                       |
| ------------- | -------------------------- | --------------------------------------------------------- |
| `T_DEVEVT`    | `evttyp`                   | The common start of all messages                          |
| `T_DEVEVT_ID` | `evttyp`, `devid`          | An event of one device                                    |
| `T_DEVEVT_EX` | `evttyp`, `devid`, `exdat` | An event with 16 bytes more, for event types 0x80 to 0xFF |

The value of `evttyp` shows the kind of the event:

| `evttyp`         | Event                                                 |
| ---------------- | ----------------------------------------------------- |
| 0x0001 to 0x002F | Basic events, such as `TDE_MOUNT`                     |
| 0x0030 to 0x007F | Events of the whole system, such as `TDE_POWERLOW`    |
| 0x0080 to 0x00FF | Events with more information, which use `T_DEVEVT_EX` |
| 0x0100 to 0xFFFF | Your own events, which need a cast: `(TDEvtTyp)0x100` |

Each event type may add data at the end, so a receiver uses the size of the
message that `tk_rcv_mbf()` returns.

A full message buffer must not stop the other work of the driver. The simplest
way is to send with `TMO_POL`. An event is then lost when the buffer is full,
and the receiver must be able to go on without it:

```c
// Reports that a medium was inserted in the device devid. mbfid is the value of
// TDN_EVENT, and 0 means that no one wants the events.
void report_mount(ID mbfid, ID devid) {
  if (mbfid > 0) {
    T_DEVEVT_ID event = {.evttyp = TDE_MOUNT, .devid = devid};
    (void)tk_snd_mbf(mbfid, &event, sizeof event, TMO_POL);
  }
}
```

Call such a function from a task only. In an interrupt handler or a time event
handler, `tk_snd_mbf()` returns `E_CTX` even with `TMO_POL`, and the event is
lost (see
[Contexts and disabled waits](message-buffers.md#contexts-and-disabled-waits)).

### Requests

At most `CFN_MAX_REQDEV` requests (16) can be started and not yet ended. The call
that finds none left is `E_LIMIT`.

The packet that the driver functions get is `T_DEVREQ`, or `T_DEVREQ_D` for a
driver with `TDA_DEV_D`. It has `devid`, `cmd`, `start`, `size` and `buf`. The
`exinf` of the packet is the driver's and starts at NULL. The packets of one
descriptor are in the order they were started.

The start numbers below 0 name attribute data. For every start number, the open
mode must allow the transfer; otherwise the call returns `E_OACV`:

- Reading needs `TD_READ` or `TD_UPDATE`.
- Writing needs `TD_WRITE` or `TD_UPDATE`.

An error of the start function frees the request and is the result of the call.

### Waiting for a request

`tk_wai_dev(dd, reqid, ...)` calls the wait function with that one request.

With `reqid` 0 it passes the requests of `dd` that the driver has accepted, linked
with `next`, in the order started. Requests that a task is still starting are not
in the list. The request that the wait function names ends.

What the wait function returns decides the result:

| Wait function returns                    | Result of `tk_wai_dev()` | `asize` and `ioer`                   | Request |
| ---------------------------------------- | ------------------------ | ------------------------------------ | ------- |
| An index in the list                     | The ID of the request    | The size and the error of its packet | Freed   |
| A negative result (`E_TMOUT`, `E_ABORT`) | That result              | Not written                          | Kept    |

An index outside the list is `E_SYS`.

The call refuses these waits:

| Error     | Cause                                                                                                              |
| --------- | ------------------------------------------------------------------------------------------------------------------ |
| `E_OBJ`   | A task is in the driver for the same request, or its abort is still running.                                       |
| `E_OBJ`   | One call waits for any request (`reqid` 0) while another waits on the same descriptor, for one request or for any. |
| `E_NOEXS` | `reqid` is 0 and there is no request to wait for.                                                                  |
| `E_ID`    | `reqid` is not a request of `dd`.                                                                                  |

### Closing a device

`tk_cls_dev()` closes a descriptor also while tasks are in driver functions of
it. It works in this order:

1. For a wait for any request, it calls the abort function once, with the whole
   list. It sets the abort flag only when the list has a single request.
2. For each task that is in the start function or in the wait function of one
   request, it sets the abort flag of the packet and calls the abort function
   once.
3. It waits until every call that is in a driver function of the descriptor has
   returned, and every abort that is still running has ended.
4. It waits for each request that nobody waited for, with the abort flag set, and
   frees it. It ignores the result of this wait.
5. It calls the close function.

Steps 1 and 2 skip a call that is already aborted, for example by a task
exception. Step 3 waits for it all the same.

The calls of step 3 are counted before the first abort function runs, so a task
that leaves meanwhile does not shorten the wait.

The closing task is in the quasi-task portion until the descriptor is free. A
call on the descriptor that comes while the close runs is `E_ID`.

### Task exceptions during a driver function

When an enabled task exception is raised for a task inside the start function or
the wait function, the kernel sets the active request's abort flag. It then calls
the abort function from the raising task as a quasi-task portion.

- A wait for several requests calls the abort function once with the whole list
  and leaves their abort flags clear.
- A request outside an active driver function is not affected.

The task exception handler waits until the active driver function returns. A code
raised for the task with `tk_ras_tex()` starts the handler when the call has
finished with its tables (the request, the wait lists and the descriptor), just
before the call returns.

The separate extended-SVC `breakfn` mechanism for subsystems is not implemented
(see [Subsystems](subsystems.md)).

### When a task ends inside a device call

Termination detaches a task from its active requests before its ID can be reused.
It cannot unwind driver code:

- The driver sees a function that never returns.
- The kernel never calls the open or close function for the ended task.
- An open or close function that never returned has left the driver in a state
  that the driver must repair itself.

A descriptor that is open stays open, and any task can close it. The kernel frees
what the application cannot repair, as the next sections describe.

#### A task that ends in tk_opn_dev or tk_cls_dev

This section covers a task that ends in `tk_opn_dev()`, also in the open function,
and a task that ends in `tk_cls_dev()`, in the abort wait or in the close
function. Such a task leaves no descriptor behind, except in the case of
[requests that the driver still holds](#requests-that-the-driver-still-holds).

The kernel frees the descriptor and its semaphore at once. For a close that has
tasks in driver functions of the descriptor, it frees them when the last of those
tasks has returned or ended. The requests of the descriptor go with it.

#### Requests that the driver still holds

The driver still holds the packet of a request when both of these are true:

- The driver accepted the request, or its start function never returned.
- No wait function has ended the request.

The driver may still write such a packet, so the request and its descriptor stay
for good. Only the semaphore is deleted. As a result:

- That request slot and that descriptor slot are never handed out again.
- The unit cannot be opened again (`E_BUSY`).
- The device cannot be deleted (`E_BUSY`).

#### A task that ends in an abort function called by tk_cls_dev

The task was terminated, or it called `tk_ext_tsk()` or `tk_exd_tsk()`, inside an
abort function that its `tk_cls_dev()` called. The rest of the close stays
undone, because the abort function runs in a task and the code that runs when a
task ends has interrupts disabled.

- The call whose abort function was cut short gets no abort. Neither do the calls
  whose abort function the close had not called yet.
- The descriptor stays closing with no owner. `tk_cls_dev()` therefore returns
  `E_ID` for it, and a task exception on a task in the driver does not abort that
  task's call.
- The kernel frees the descriptor when the last of those calls has returned from
  the driver or its task has ended.

#### A task that ends in an abort function called for a task exception

The task that raised the exception was terminated, or it called `tk_ext_tsk()`,
inside the abort function. It never returns to the code that finishes the abort,
so the kernel finishes the abort when the task ends. The kernel does this for
every request that the task marked, also those whose abort function it had not
called yet:

- A request that is done on an open descriptor is freed.
- The `tk_cls_dev()` that counted the call stops waiting for it.

The requests that stay count as not aborted. The abort call that was running was
cut short and its effect is unknown. For the requests whose abort function the
task had not called yet, the next call is the first.

For a task that is still in the driver, each of these calls the abort function:

- a task exception,
- a later `tk_cls_dev()`,
- a `tk_cls_dev()` that is already waiting. It is woken when the task ends and
  scans the calls again, so it returns once those calls have returned.

The abort flag of the packet stays as the ended task left it. It is set for a
single request. For a wait for several requests it was never set.

### 64-bit start numbers and limits in microseconds

Every call of [Device I/O](#device-io) goes through the same code, so the other
rules of this section hold for the five calls with a 64-bit start number or a
limit in microseconds.

#### Start numbers

- A driver with `TDA_DEV_D` gets a `T_DEVREQ_D` in all its functions. The packet
  has the same fields up to `abort`, then `start_d`. A call with a W start number
  gives this packet as well, with the number sign-extended.
- For a driver without `TDA_DEV_D`, a `start_d` that does not fit a W is `E_PAR`,
  and the driver is not called. This check comes after the descriptor is known to
  be open and before the open mode (`E_OACV`).
- The open mode applies to all 64-bit start numbers.

#### Time limits

- A limit below `TMO_FEVR` is `E_PAR` and is checked with the parameters.
- A driver with `TDA_TMO_U` gets the limit as it is. A limit in ms, from the calls
  that take ms, is multiplied by 1000.
- A driver without `TDA_TMO_U` gets a limit in µs rounded up to whole ms. For a
  longer limit than `INT_MAX` ms it gets `INT_MAX` ms, so a wait of more than 24
  days ends early.
- `tk_srea_dev_d()` and `tk_swri_dev_d()` wait without limit.

#### Function types

The attributes give the function type with which the driver's functions are
called: `T_DEVREQ` or `T_DEVREQ_D`, and ms or µs. A driver with both attributes
has the 64-bit packet and the limit in µs.

### Suspending devices with tk_sus_dev

The kernel counts the requests that forbid suspending. Only the low 4 bits of
`mode` choose the action. Any value there other than these four is `E_PAR`:

| `mode`       | Action                                                                                    |
| ------------ | ----------------------------------------------------------------------------------------- |
| `TD_DISSUS`  | Adds 1 to the count, up to 65535, then `E_QOVR`                                           |
| `TD_ENASUS`  | Subtracts 1; no change at 0                                                               |
| `TD_CHECK`   | Only reads the count                                                                      |
| `TD_SUSPEND` | Suspends the devices. It is `E_BUSY` while the count is not 0, unless `TD_FORCE` is added |

Each action returns the count.

`TD_SUSPEND` works in this order:

1. It calls `tk_evt_ssy()` for `TSEVT_SUSPEND_BEGIN`.
2. It sends `TDV_SUSPEND` to every registered physical device, the devices that
   are not disks first.
3. It sends `TSEVT_SUSPEND_DONE`.
4. It calls `tk_set_pow(TPW_DOSUSPEND)`, which runs the board's `off_pow()`.
5. When that call returns, it sends `TSEVT_RESUME_BEGIN`.
6. It sends `TDV_RESUME`, to the disks first.
7. It sends `TSEVT_RESUME_DONE`.

The result of every event function is ignored. No lock is held, so a task can
register a device between the events.

### Sending an event with tk_evt_dev

The call returns what the event function returns. The event function gets
`evtinf` and the `exinf` of the registration.

| Error     | Cause                                                                           |
| --------- | ------------------------------------------------------------------------------- |
| `E_PAR`   | `evttyp` is below 0. The negative types are the ones that `tk_sus_dev()` sends. |
| `E_NOEXS` | `devid` is not a registered device or one of its subunits.                      |
| `E_NOSPT` | The driver has no event function.                                               |

### Contexts and order of checks

The checks run in this order:

1. An ID or parameter error (`E_ID`, `E_PAR`).
2. The context. Every call of this section that opens, closes, starts, waits,
   suspends or sends is `E_CTX` in the task-independent portion, with dispatch or
   interrupts disabled and before the first task starts.
3. The state.

A refused call changes nothing and calls no driver function.

### Tests

`test/host/test_deviceio.c` checks:

- every table of the descriptors, and Table 1 of the open modes,
- the order of the checks, and the contexts,
- the packets, and the waits and their errors,
- the time limits of `TDA_TMO_U`,
- the close with requests left,
- a task that ends in the open function, in the close function, in the abort wait
  of a close or in the wait function of a close (the packet that the driver holds
  is never handed out again),
- a task that ends in the abort function that a task exception called: the request
  can be waited for, the close completes, the abort function is called again for a
  task still in the driver, and a close that was already waiting is woken,
- a name longer than `L_DEVNM`,
- the calls on a descriptor that is closing (`E_ID`),
- a driver with no open, close or abort function,
- `tk_sus_dev()` and `tk_evt_dev()`.

The `deviceio` QEMU suite checks, between real tasks:

- a wait that a completion ends,
- the abort of a task in the wait function, in a wait for any request and in the
  start function, and that `tk_cls_dev()` waits until the task has left,
- the same wait of `tk_cls_dev()` with two tasks of which one leaves during the
  abort, after a `tk_rel_wai()` on the closing task, and for a driver without an
  abort function,
- the same wait when the task that aborted the target's call ends in the abort
  function: the close calls the abort function itself,
- the requests that nobody waited for, or that the driver completes or accepts
  during the close,
- a code raised in a driver function or for the closing task,
- a handler that ends the task,
- a task that ends in the open function, in the close function or in the abort
  wait of a close whose last driver call then returns,
- the order of `tk_sus_dev()` with the board's `off_pow()`,
- an exclusive open between tasks, and the refusals in a handler,
- a driver with `TDA_DEV_D` and `TDA_TMO_U`: 64-bit values across the calling
  convention, and the abort of a task in its wait function.

`test/host/test_devicelarge.c` checks:

- the packet and the limit that each of the four kinds of driver gets,
- the 64-bit start numbers, and the `E_PAR` for one that a W cannot hold,
- the attribute range of the open mode,
- the wait for any request with 64-bit packets,
- the `E_BUSY` of an update that changes `TDA_DEV_D` of an open device.
