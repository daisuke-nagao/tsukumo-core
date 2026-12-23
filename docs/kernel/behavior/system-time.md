# System time, microsecond calls and micro waits

This page tells you how to set and read the system time and the operating time,
what the `_u` microsecond calls do, and how long `WaitUsec()` and `WaitNsec()`
wait.

## System time (UTC)

`tk_set_utc` sets and `tk_get_utc` reads the system time as a `SYSTIM`: the
number of milliseconds since 1970-01-01 00:00:00 UTC, with the upper 32 bits in
`hi` and the lower 32 bits in `lo`. `tk_set_tim` and `tk_get_tim` set and read
the same clock counted from 1985-01-01 00:00:00, the [TRON time](#tron-time).

The service profile declares `TK_SUPPORT_UTC`, `TK_SUPPORT_TRONTIME` and
`TK_SUPPORT_USEC` true. See [microsecond calls](#microsecond-calls) for the
`_u` forms.

### Clock behavior

- The clock reads 0 when the kernel starts its timer, whatever the machine
  timer reads at that point. The application sets the real date and time.
- The clock advances 10 ms at each kernel tick.
- A set value keeps its millisecond remainder: after setting 10005, the clock
  reads 10015 and then 10025 at the next two ticks.
- A read counts the ticks that have passed even if their timer interrupt has not
  run yet (pending ticks).
- A set counts from the moment of the call, so those earlier ticks are not
  added again when the interrupt runs.
- A set does not change when the next tick comes.
- A set changes no wait. A timed wait counts ticks from its start and ends at
  the same tick, with the same result, whether the clock is set forward or back
  while it waits.
- The range is 0 to 2^63 − 1 ms. When the clock reaches 2^63 − 1 it stays
  there (saturates). This boundary behavior is this kernel's choice. A later
  valid set starts the clock again.

### Operating time

`tk_get_otm` reads the operating time in the same `SYSTIM` form: the
milliseconds since the kernel started its timer. It counts the same ticks as
the system time, pending ticks included, with the same 10 ms resolution.
`tk_set_utc` never moves it.

### TRON time

The TRON time is the system time counted from 1985-01-01 00:00:00, which is
473385600000 ms (15 years with 4 leap days) after the UTC origin. `tk_set_tim`
and `tk_get_tim` set and read the clock of `tk_set_utc` and `tk_get_utc`, so the
rules of [clock behavior](#clock-behavior) for ticks, pending ticks and waits
apply to them too.

- While the clock reads a time before 1985, `tk_get_tim` is negative, as the
  two's complement across `hi` and `lo`, so `hi` is negative.
- This includes the time after the timer starts and before the first set: the
  clock reads 1970, and `tk_get_tim` reads −473385600000 ms.
- `tk_set_tim` takes 0 to 2^63 − 1 − 473385600000 ms, the times that the clock
  can hold.
- A time before 1985 (`hi` negative) is `E_PAR`, as in the reference
  implementation. Only `tk_set_utc` sets the years from 1970 to 1985.
- A time past that range would put the clock past 2^63 − 1 ms. `tk_set_tim`
  returns `E_PAR` and changes nothing, instead of wrapping around or stopping
  the clock at its end. The reference implementation adds without a check. This
  boundary behavior is this kernel's choice.

### Errors and contexts

The calls check their arguments in this order and change nothing when they
refuse:

1. `pk_tim` is NULL: `E_PAR`.
2. For `tk_set_utc` and `tk_set_tim`, `pk_tim->hi` is negative: `E_PAR`.
3. For `tk_set_tim`, the time is past the end of the [range](#tron-time):
   `E_PAR`.
4. The call comes from an ISR or there is no current task: `E_CTX`.

A task with interrupts disabled may call any of the five calls. They return
with the interrupt state as the caller had it.

### Tests

| Test                           | What it covers                                                                                                                                                                                                                                                                                                                                                                                   |
| ------------------------------ | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| `test/host/test_system_time.c` | The values, the ticks that are still pending, the range boundaries, every context with interrupts enabled and disabled, the five timed waits with the clock set forward and back, and the operating time while the clock is set. For the TRON time it checks a table of moments whose TRON times come from the calendar, the negative times, the sign change at 1985 and both ends of the range. |
| `system-time` QEMU suite       | The values, the waits, the operating time after a delay and a call from a real timer interrupt.                                                                                                                                                                                                                                                                                                  |

## Microsecond calls

The 20 `_u` calls take and return times in microseconds. The tick stays 10 ms,
so the kernel keeps the resolution of the millisecond calls. It counts a time
in ticks, and only the offset that `tk_get_utc_u`, `tk_get_tim_u` and
`tk_get_otm_u` write is finer.

### Wait calls

These calls use the same argument, context and object checks as their
millisecond forms: `tk_slp_tsk_u`, `tk_dly_tsk_u`, `tk_wai_sem_u`,
`tk_wai_flg_u`, `tk_wai_tev_u`, `tk_rcv_mbx_u`, `tk_snd_mbf_u`,
`tk_rcv_mbf_u`, `tk_loc_mtx_u`, `tk_get_mpf_u` and `tk_get_mpl_u`.

- `TMO_POL` (0) and `TMO_FEVR` (−1) pass through unchanged.
- A `tmout_u` below `TMO_FEVR` is `E_PAR`.
- A positive limit is rounded up to 10 ms ticks, plus one tick for the
  partial tick at entry.
- The timer queue retains the full range of `TMO_U` and the unsigned `RELTIM_U`
  of `tk_dly_tsk_u`.

### Clock calls

`tk_get_utc_u` and `tk_get_tim_u` read the clock of `tk_set_utc` and
`tk_set_tim`, and `tk_get_otm_u` reads the operating time. All three return
microseconds and count the ticks as the millisecond calls count them (a pending
tick once).

#### The offset `ofs`

- If `ofs` is not NULL, it gets the nanoseconds from the last tick edge,
  pending ticks included, to the call.
- The machine timer counts this time. It is less than one tick
  (10,000,000 ns).
- A set does not restart it: right after a set in the middle of a tick, `ofs`
  is the time since that tick edge, not since the set.

#### The sub-millisecond part

- The clock reads whole milliseconds that grow 10 ms per tick, plus a part
  below one millisecond (0 to 999 µs).
- Only `tk_set_utc_u` and `tk_set_tim_u` set that part.
- A set by `tk_set_utc` or `tk_set_tim` clears it, and so does the start of the
  timer.
- A tick adds whole milliseconds, so the part never carries into the
  milliseconds.

#### Ranges

- `tk_set_utc_u` takes 0 to 2^63 − 1 µs.
- `tk_set_tim_u` takes that range less the 1985 offset in microseconds.
- A negative time and one past the range are `E_PAR`.
- The UTC clock and the operating time in microseconds stop at 2^63 − 1 µs
  (about 292,471 years). The millisecond clock goes on to 2^63 − 1 ms.
- The TRON time stops with the UTC clock, at 2^63 − 1 µs less the 1985 offset.
- In the last 10 ms before the stop and after it, `ofs` is 0, so that the time
  plus `ofs` never goes back when the clock reaches 2^63 − 1 µs.

#### Errors

The checks and their order are those of the millisecond calls:

1. The get calls return `E_PAR` for a NULL pointer, and the set calls for a
   time out of range.
2. Then all return `E_CTX` from an ISR or with no current task.

### Handlers

The kernel keeps the times of cyclic and alarm handlers in microseconds, and
the millisecond calls multiply their times by 1000.

- `tk_cre_cyc_u` takes `cyctim_u` of 1000 to 2^63 − 1 µs and `cycphs_u` of 0 to
  2^63 − 1 µs, and returns `E_PAR` for others.
- The least cycle is the 1 ms of `tk_cre_cyc`. A shorter cycle would make the
  timer trap call the handler up to 10000 times at one tick to catch up.
- `tk_sta_alm_u` takes any `almtim_u`. A time that puts the due time past the
  range of the counter never comes due.
- `tk_ref_cyc_u` and `tk_ref_alm_u` report the time left in microseconds.
- `tk_ref_cyc` and `tk_ref_alm` round the same time up to a whole millisecond,
  cut at `UINT_MAX`.
- Handlers are still called at a tick edge, so a time that is not a multiple of
  10 ms is met at the next tick edge after it.

### Tests

| Test                                                                                        | What it covers                                                                                           |
| ------------------------------------------------------------------------------------------- | -------------------------------------------------------------------------------------------------------- |
| `test/host/test_usec_wait.c`, `test/host/test_usec_clock.c`, `test/host/test_usec_timers.c` | The conversion and its limits, the sub-ms part, the offset, the ranges and the schedule of the handlers. |
| `usec` QEMU suite                                                                           | The calls against the real timer.                                                                        |

## Micro wait

`WaitUsec(usec)` and `WaitNsec(nsec)` spin on the 64-bit machine timer and
return when the given time has passed. The timer runs at 10 MHz, and one count
is 100 ns on the default board.

The caller stays in the running state: the calls take no lock, change no state
and never dispatch. A task, a handler of the task-independent portion and a
[quasi-task portion](../interrupts.md#quasi-task-portion) may therefore call
them, with interrupts on or off. An interrupt that runs during the wait makes it
longer by the time of the handler.

- The time is rounded up to whole counts, and the loop waits for one count
  more, because the first read of the timer lies somewhere inside a count. A
  wait therefore never ends before the time asked.
- Under QEMU a read of the timer takes longer than a count, so the wait can be
  longer still.
- A time of 0 returns at once and does not read the timer.
- The count is computed in 64 bits, so `UINT_MAX` does not overflow it.
- The timer is compared by a 64-bit difference, so a wait that starts just
  below a wrap of the low word works.
- The specification calls the accuracy approximate and defines no error code.

### Tests

| Test                          | What it covers                                                                                                                                 |
| ----------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------- |
| `test/host/test_micro_wait.c` | Drives a fake timer that moves a fixed step per read and checks the least and the greatest time, the largest times, the wrap and the contexts. |
| `micro-wait` QEMU suite       | The calls against the real timer and in an alarm handler.                                                                                      |
