# Physical timers

This page tells you how the physical timer calls of tsukumo-core behave: which
timers each board has, how to set their number and interrupt level, what your
application must prepare, and when a handler is called.

A physical timer is a hardware timer that the kernel's tick does not use. Its
handler is called at the resolution of that hardware, not at the 10 ms tick of
[cyclic and alarm handlers](timed-handlers.md).

## The timers of each board

| Board                           | Timers | Hardware                    | Clock (`ptmrclk`) | Interrupt numbers |
| ------------------------------- | ------ | --------------------------- | ----------------- | ----------------- |
| `qemu-virt`                     | 1      | The goldfish RTC            | 1 GHz             | 11                |
| `pico2w`                        | 4      | The four alarms of `TIMER1` | 1 MHz             | 4 to 7            |
| Without an interrupt controller | 0      | None                        | -                 | -                 |

- Timer `ptmrno` runs from 1 to `TK_MAX_PTIMER`. The highest count (`maxcount`)
  is 0xffffffff on both boards, so one period is at most about 4.3 s on
  `qemu-virt` and about 71 minutes on `pico2w`.
- Every timer can have a handler (`defhdr` is TRUE).
- A board gets physical timers through the macros of its
  [tsukumo_board.h](../../developer/library-structure.md#tsukumo_boardh).

The calls have not run on the hardware of the Pico 2 W yet, only on a model of
`TIMER1` on the PC. See
[Physical timer suite](../../developer/notes/pico2w-bringup.md#physical-timer-suite)
for the run on the board.

## Settings

Set these in `tsukumo_config.h` (see
[the configuration](../../developer/library-structure.md#the-configuration)):

| Macro              | Default                 | Meaning                                                                                                     |
| ------------------ | ----------------------- | ----------------------------------------------------------------------------------------------------------- |
| `TKM_PTIMER_COUNT` | All timers of the board | The number of physical timers, from 0. The timers above it stay free for the application.                   |
| `TKM_PTIMER_LEVEL` | 1                       | The level of `EnableInt` for the interrupts of all physical timers: 1 to 7 on a PLIC and 1 to 15 on Xh3irq. |

- `TK_MAX_PTIMER` is `TKM_PTIMER_COUNT`, and `TK_SUPPORT_PTIMER` is TRUE when it
  is above 0.
- With 0 the five functions are declared but not defined, so an application that
  calls one does not link.
- The default is 0 instead if your `CFN_MAX_INTNO` does not cover the interrupt
  numbers of all timers of the board.
- A `TKM_PTIMER_COUNT` out of range is a compile error, and so is one of your own
  whose interrupt numbers `CFN_MAX_INTNO` does not cover.
- A `TKM_PTIMER_LEVEL` out of range is a compile error if `TKM_PTIMER_COUNT` is
  above 0. With 0 the level is not used and not checked.

An application that calls none of the five functions does not link the module,
and can use the hardware itself.

## What the application must do

- On `pico2w`, release `TIMER1` from reset and give it a tick of 1 MHz before the
  first call that uses a timer. The kernel does neither.
  `test/pico2w-kernel/ptimer_rp2350.c` shows how.
- Decide which task uses which timer. The kernel does not record who uses a timer,
  as the specification says, and refuses no call because another task uses it: any
  task can replace its handler, start it again or stop it. Give each timer number
  to one task, or protect the whole use with a mutex or a semaphore, from the
  definition of the handler to the stop.
- Leave the interrupts of the timers to the kernel. `StartPhysicalTimer` defines
  the interrupt handler with `tk_def_int` and enables the interrupt with
  `EnableInt`, and replaces a handler that the application defined for that
  interrupt number.
- Do not write the registers of the timers that the kernel uses. On `pico2w` the
  four alarms share the registers `INTE` and `INTF`. If you use an alarm above
  `TKM_PTIMER_COUNT` yourself, change these two with interrupts disabled, or the
  kernel can lose an interrupt.
- On `qemu-virt`, read the time of the RTC with interrupts disabled. A read of its
  low word latches the high word, and the kernel reads the time in its interrupt
  handler too.

On `qemu-virt` the RTC follows the clock of the PC, also when `mtime` follows the
guest clock (`-icount`). A count jumps when the clock of the PC is set, and after
a set back the next handler call waits until the clock has caught up. Run QEMU
with `-rtc clock=vm` to make the RTC follow the clock of `mtime`.

## Counting

- `StartPhysicalTimer(ptmrno, limit, mode)` starts the count at 0. The period
  ends `limit` + 1 counts later: the count reaches `limit` and then goes back
  to 0. `limit` is 1 to 0xffffffff.
- With `TA_ALM_PTMR` the timer stops at the end of the period, with count 0. With
  `TA_CYC_PTMR` it goes on with the next period.
- A start of a timer that runs starts it again from 0 with the new limit and
  mode.
- `StopPhysicalTimer` stops the count and keeps its value. A stop of a stopped
  timer returns `E_OK` and changes nothing.
- `GetPhysicalTimerCount` gives the count of a timer that runs, or the count
  that a stopped timer kept. Before the first start it is 0.

The hardware counts without end and raises an interrupt at a given time. The
kernel calculates the count from that time, so a period is not made longer by a
late interrupt.

## Handler calls

- The handler is called with `exinf` at the end of each period. It runs in the
  task-independent portion with interrupts disabled, and a task that it makes
  ready runs after it returns.
- The end of each period is calculated from the start of the timer, so the calls
  keep their phase when one of them was late.
- When the call is late by one period or more, because interrupts were disabled
  or a handler took long, the handler is called once and the periods that passed
  meanwhile are skipped. The next call is at the next end of a period in the
  original phase.
- After `StopPhysicalTimer` returns, the handler is not called, even if the
  period had ended while interrupts were disabled. The same holds for a period
  that ended before a new `StartPhysicalTimer`.
- A period that is shorter than the time the kernel needs to set the timer still
  ends with a call. A cyclic timer whose period is shorter than its interrupt
  handling leaves the tasks no time.
- `TA_ASM` handlers are called the same way as `TA_HLNG` ones, as a function
  that takes `exinf`.
- A handler may turn interrupts on with `EI()`, as an
  [interrupt handler](../interrupts.md#nested-interrupts) may. The kernel has
  finished its own work on the timer by then.

`DefinePhysicalTimerHandler` replaces the handler of a timer at any time, also
while the timer runs. With NULL for `pk_dptmr` it removes the handler, and the
timer goes on without calls.

## Errors

A call that is refused changes nothing and writes no result.

| Call                         | Error codes, in the order of the checks                                                                                            |
| ---------------------------- | ---------------------------------------------------------------------------------------------------------------------------------- |
| `StartPhysicalTimer`         | `E_PAR` for a bad `ptmrno`, a `limit` of 0 or another `mode`; `E_CTX` in the task-independent portion and with interrupts disabled |
| `StopPhysicalTimer`          | `E_PAR` for a bad `ptmrno`; `E_CTX` in the task-independent portion                                                                |
| `GetPhysicalTimerCount`      | `E_PAR` for a bad `ptmrno` or a NULL `p_count`; `E_CTX` in the task-independent portion                                            |
| `DefinePhysicalTimerHandler` | `E_PAR` for a bad `ptmrno`; `E_RSATR` for another attribute; `E_PAR` for a NULL `ptmrhdr`; `E_CTX` in the task-independent portion |
| `GetPhysicalTimerConfig`     | `E_PAR` for a bad `ptmrno` or a NULL `pk_rptmr`; `E_CTX` in the task-independent portion                                           |

All five therefore return `E_CTX` in a physical timer handler.
`StartPhysicalTimer` refuses disabled interrupts because `tk_def_int` does. The
other four work with interrupts disabled.

The trace hooks of `td_hok_svc` do not report these calls.

## Tests

| Test                                                | What it checks                                                                                                  |
| --------------------------------------------------- | --------------------------------------------------------------------------------------------------------------- |
| `test/host/test_ptimer.c`                           | The rules above on models of both kinds of hardware, on the PC.                                                 |
| `qemu-ptimer` (`test/suites/ptimer.c`)              | The handler calls and their times on real interrupts, beside the tick of the kernel.                            |
| `test/host/test_ptimer_settings.c`                  | Two timers at the highest level on a model of `TIMER1`, and the alarms left to the application.                 |
| `ptimer.uf2` (the same suite)                       | The same on the Raspberry Pi Pico 2 W. The tests build it and check the image. They do not run it on the board. |
| `ptimer-*-compile-error` and `test/host/ptimer_*.c` | The limits of the settings.                                                                                     |
