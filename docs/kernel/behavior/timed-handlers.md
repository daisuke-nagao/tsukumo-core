# Cyclic and alarm handlers

This page tells you when the kernel calls a cyclic handler or an alarm handler,
in which context the handler runs and what it may do, and how the calls that
manage handlers check their arguments.

## Rules for both kinds of handler

The kernel counts handler times in microseconds of operating time (see
`tk_get_otm_u`) and calls handlers from the timer interrupt, at the 10 ms tick
resolution. Two calls can also call a handler directly, before they return:

- `tk_cre_cyc`, with `TA_STA` and a `cycphs` of 0.
- `tk_sta_alm`, with an `almtim` of 0.

### Context of a handler

- A handler runs in the task-independent portion with interrupts disabled, both
  from the timer trap and from a direct call.
- A task that a call in the handler makes ready runs after the handler returns.
- `TA_ASM` handlers are called the same way as `TA_HLNG` ones, as a function
  that takes `exinf`.

### What a handler must allow for

Unlike an interrupt handler, a cyclic or alarm handler must not turn interrupts
on. The timer trap that calls it is never nested (see
[nested interrupts](../interrupts.md#nested-interrupts)), and the call from
`tk_cre_cyc` runs in a task with the ISR state set.

A direct call runs on the stack of its caller, so that stack must have room for
the handler. The caller of `tk_cre_cyc` is a task. The caller of `tk_sta_alm`
is a task or an ISR.

The time the handlers take is outside the instruction budget of the timer
handler.

## Cyclic handlers

`tk_cre_cyc` creates one of `CFN_MAX_CYCID` (4) cyclic handlers and
`tk_del_cyc` deletes one.

### Call schedule

- A creation can come at any time before the next tick edge, so the first call
  is due `cycphs` ms after that edge: at the first tick at least
  `cycphs` + 10 ms after the tick count read at the creation. The reference
  implementation adds the same tick.
- Each later call is due `cyctim` ms after the time the one before was due,
  not after it was made, so the calls keep their phase: a cycle of 15 ms
  alternates one and two ticks.
- A started handler is called once for each of its times that is due.
- When the timer interrupt came late, or the cycle is shorter than a tick,
  several calls are made at one tick, so that over a long time the calls
  average the cycle, as the specification states. The reference implementation
  instead calls the handler once and skips the times it missed.
- The timer trap calls cyclic handlers after the waits that end at the same
  tick.

### Starting and stopping

A stopped handler, created without `TA_STA` or stopped by `tk_stp_cyc`, is not
called; its cycle is still counted.

`tk_sta_cyc` starts a handler:

- With `TA_PHS`, the cycle keeps the times counted since the creation. The next
  call is at the first of these times that is after the operating time, ticks
  still pending included. The kernel therefore makes no call for the times that
  passed while the handler was stopped. A started handler is left as it is.
- Without `TA_PHS`, the cycle starts again, whether the handler is started or
  not: the next call is due `cyctim` ms after the next tick edge.

With `TA_STA` and a `cycphs` of 0, `tk_cre_cyc` calls the handler before it
returns, and the next call is due `cyctim` ms after the next tick edge.

### Errors

`tk_cre_cyc` checks, in this order, and changes nothing when it refuses:

1. `pk_ccyc` is NULL: `E_PAR`.
2. `cycatr` has a bit other than `TA_HLNG`, `TA_STA` and `TA_PHS`, `TA_DSNAME`
   included without [object
   names](debugger-support.md#td_ref_dsname-and-td_set_dsname): `E_RSATR`.
3. `cychdr` is NULL or `cyctim` is 0: `E_PAR`. A phase above the cycle is
   accepted.
4. The call comes from an ISR: `E_CTX`.
5. All handlers exist: `E_LIMIT`.

The other calls check in this order:

| Call                       | Checks, in order                                              | From an ISR                        |
| -------------------------- | ------------------------------------------------------------- | ---------------------------------- |
| `tk_del_cyc`               | `E_ID` for an ID out of range, `E_CTX` from an ISR, `E_NOEXS` | `E_CTX`                            |
| `tk_sta_cyc`, `tk_stp_cyc` | `E_ID`, `E_NOEXS`                                             | Allowed, a cyclic handler included |
| `tk_ref_cyc`               | `E_ID`, `E_PAR` for a NULL `pk_rcyc`, `E_NOEXS`               | Allowed                            |

A refused `tk_ref_cyc` writes nothing.

### What `tk_ref_cyc` reports

- `lfttim` is the time from the next tick edge, a pending tick included, to the
  next due time, and 0 once that edge is at or after the due time.
- The next due time of a stopped handler is after the operating time, because
  the kernel does not call the handler for the times that pending ticks have
  passed. It does call a started handler for them.
- Right after `tk_cre_cyc`, `lfttim` is `cycphs`.
- A handler that refers to itself sees its next cycle.

### Tests

| Test                      | What it covers                                                                                                                                                                                                                 |
| ------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| `test/host/test_cyclic.c` | The refusals, ID reuse, the call schedule of several handlers, pending ticks, the order after the waits of the same tick, starts and stops with and without `TA_PHS`, and the state that `tk_ref_cyc` reports.                 |
| `cyclic` QEMU suite       | Calls from the real timer trap and from `tk_cre_cyc`, the delayed task switch, the refusals in a handler, a handler that stops itself or starts another, `TA_PHS` on a start, and `tk_ref_cyc` from a task and from a handler. |

## Alarm handlers

`tk_cre_alm` creates one of `CFN_MAX_ALMID` (8) alarm handlers, stopped, and
`tk_del_alm` deletes one. `tk_sta_alm` starts a handler, and the kernel calls
it once.

### Call schedule

- A start can come at any time before the next tick edge, so the call is due
  `almtim` ms after that edge: at the first tick at least `almtim` + 10 ms
  after the tick count read at the start, ticks still pending included. The
  reference implementation adds the same tick.
- The due time is kept in 64 bits, so any `almtim` up to `UINT_MAX` ms is
  accepted. The reference implementation refuses 2^31 ms or more.
- A handler is called once for a start, also when the timer interrupt comes
  late.
- The timer trap calls the due handlers after the waits that end at the same
  tick and after the cyclic handlers due at it. It calls the alarm handlers in
  the order of their IDs.

### Starting and stopping

- A start of a handler that is started already replaces its time.
- `tk_stp_alm` cancels the time. For a handler that is stopped already it
  returns `E_OK` and changes nothing.
- A deleted handler is not called, and a handler created in its slot is
  stopped.
- With an `almtim` of 0, `tk_sta_alm` calls the handler before it returns,
  and the handler is stopped: a time set before is cancelled.
- A handler is stopped when its call begins, so it can start itself again with
  `tk_sta_alm`.

### Nested calls with an `almtim` of 0

A handler that starts an alarm with an `almtim` of 0 runs that alarm's handler
nested in itself, on its stack. For its own alarm it needs a condition that ends
the calls, or it calls itself until the stack is used up.

### Errors

`tk_cre_alm` checks, in this order, and changes nothing when it refuses:

1. `pk_calm` is NULL: `E_PAR`.
2. `almatr` has a bit other than `TA_HLNG` (`TA_ASM` is 0), `TA_DSNAME` included
   without [object names](debugger-support.md#td_ref_dsname-and-td_set_dsname):
   `E_RSATR`.
3. `almhdr` is NULL: `E_PAR`.
4. The call comes from an ISR: `E_CTX`.
5. All handlers exist: `E_LIMIT`.

The other calls check in this order:

| Call                       | Checks, in order                                              | From an ISR                        |
| -------------------------- | ------------------------------------------------------------- | ---------------------------------- |
| `tk_del_alm`               | `E_ID` for an ID out of range, `E_CTX` from an ISR, `E_NOEXS` | `E_CTX`                            |
| `tk_sta_alm`, `tk_stp_alm` | `E_ID`, `E_NOEXS`                                             | Allowed, an alarm handler included |
| `tk_ref_alm`               | `E_ID`, `E_PAR` for a NULL `pk_ralm`, `E_NOEXS`               | Allowed                            |

A refused call changes nothing, and a refused `tk_ref_alm` writes nothing.

### What `tk_ref_alm` reports

- `almstat` is `TALM_STA` for a started handler and `TALM_STP` for a stopped
  one.
- `lfttim` of a started handler is the time from the next tick edge, a pending
  tick included, to its due time. It is 0 once that edge is at or after the due
  time, as the next timer interrupt calls the handler.
- Right after `tk_sta_alm`, `lfttim` is `almtim`.
- The specification leaves `lfttim` of a stopped handler undefined. This kernel
  reports 0, as the reference implementation does.
- `tk_ref_alm` called in the handler for its own alarm reports `TALM_STP`.

### Tests

| Test                     | What it covers                                                                                                                                                                                                                                                                                                                       |
| ------------------------ | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| `test/host/test_alarm.c` | The refusals, slot reuse, the call schedule of several handlers, a late interrupt, pending ticks, times past 32 bits, the order after the waits and the cyclic handlers of the same tick, starts and stops from a task, an ISR and a handler, and the state that `tk_ref_alm` reports.                                               |
| `alarm` QEMU suite       | Calls from the real timer trap and from `tk_sta_alm` with an `almtim` of 0, the delayed task switch, the refusals in a handler, a handler that starts itself again or stops another alarm, a start that replaces the time of a started alarm, a start made while ticks are pending, and `tk_ref_alm` from a task and from a handler. |
