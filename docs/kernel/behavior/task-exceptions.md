# Task exceptions

A task can have a task exception handler, a function `void texhdr(INT texcd)`
that runs in the task when one of its task exceptions is raised. Six calls
define, raise and end these handlers and their exceptions.
`TK_SUPPORT_TASKEXCEPTION` is true.

## Exception codes

An exception has a code from 0 to 31, and code 0 is the most urgent. Code n is
bit n of these values:

- `texptn` of `tk_ena_tex` and `tk_dis_tex`,
- `texmask` and `pendtex` of `tk_ref_tex`,
- `texmask` of `tk_ref_tsk`.

`tk_ras_tex` takes the number n.

The handler of a code starts when all of these hold:

- the task has a handler (`tk_def_tex`),
- the task has enabled the code (`tk_ena_tex`),
- the code is raised (`tk_ras_tex`).

## Defining a handler with tk_def_tex

`tk_def_tex` defines the handler of a task, replaces it, or removes it when the
packet is NULL. Each of the three changes disables every code and drops the codes
that were raised and not yet handled. A new task has no handler and no enabled
code.

`texatr` is `TA_HLNG` or `TA_ASM`, and the kernel calls the handler as a C
function for both. Any other bit is `E_RSATR`.

A task that ends, by `tk_ext_tsk`, `tk_exd_tsk` or `tk_ter_tsk`, loses its
handler, its enabled codes and its raised codes. A dormant task may be given a
handler and may have codes enabled, and `tk_sta_tsk` leaves them.

A task that has a handler needs more stack (see [task stacks](tasks.md#task-stacks)).

### Protection levels

The specification does not let a task made with `TA_RNG0` have a handler
(`E_OBJ`, also when the call removes one). The kernel runs the four protection
levels alike, so the rule only tells which tasks may have a handler: those made
with `TA_RNG1` to `TA_RNG3`. `TA_RNG0` is 0, so a task created without a
protection level is a `TA_RNG0` task.

## Raising a code with tk_ras_tex

A code that the task has enabled becomes pending, and `pendtex` of `tk_ref_tex`
shows it until the handler starts. A second raise of a pending code is the same
request. A code that the task has not enabled is ignored: nothing is kept, and
the call returns `E_OK`.

The raise does not end the wait of a task that waits.

`tk_dis_tex` drops the pending codes it disables, and enabling a code again does
not bring them back.

## Running a handler

The handler starts when the task is about to run, and runs in the task, on its
stack. When the handler returns, the task goes on at the point where it was
interrupted, with the registers it had.

- A task that raises a code on itself runs the handler before `tk_ras_tex`
  returns.
- A task that waits runs it when its wait has ended, before the wait call
  returns.

After the handler, the wait call still returns what its wait produced (the error
code, and the flag pattern, message or block). The kernel keeps that result while
the handler runs, so a wait inside the handler does not change it.

### Floating-point registers in a handler

The handler of a `TA_FPU` task may use the FPU. It starts with the registers,
the rounding mode and the exception flags that the task had at that moment, and
none of them is set to 0. When the handler returns, the task has its own values
back: a flag that the handler raised or a rounding mode that it set does not
reach the task. A handler that leaves with `longjmp` gives back nothing, so the
task goes on with the values of the handler.

### Handlers inside a system call

The specification starts a handler only while the task runs in the task portion,
and counts a system call in progress as a transient state outside it, so a
handler would wait until the call has returned. The kernel does not wait: it
starts the handler whenever it dispatches the task, also inside a system call.
Examples are a wait call whose wait has ended but that has not returned, and a
call in which an interrupt preempted the task. The frames of the handler go
below those of the call.

Only a [quasi-task portion](../interrupts.md#quasi-task-portion), such as
`tk_def_dev`, an event function or a driver function, holds the handler back
until that portion ends.

## Ending a handler with tk_end_tex

A handler has not ended until `tk_end_tex` ends it. Returning from the handler,
or leaving it with `longjmp`, resumes the task's own code but does not end the
handler. A handler that has not ended ends with its task.

While a handler has not ended, the other raised codes stay pending, except code
0: its handler starts on top of the handler of another code.

The handler of code 0 does not end, and must call `tk_ext_tsk` or `tk_exd_tsk`.
While it has not ended, a raise of code 0 is ignored and returns `E_OK`.

### What tk_end_tex does

`tk_end_tex(enatex)` returns the pending code of the highest priority, which is
the lowest number, or 0 when none is pending.

| Case                              | Result                                                                                                                                                |
| --------------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------- |
| `enatex` FALSE and a code pending | The handler does not end. The code leaves `pendtex`, and the caller goes on as the handler of that code, as in the loop that the specification shows. |
| Every other case                  | The handler has ended.                                                                                                                                |

With `enatex` TRUE the pending codes stay, and the handler of the lowest one
starts before the call returns, or when the caller enables interrupts if it has
disabled them. That handler starts on the stack that the ended one still uses, so
a handler that has several codes to take in should call `tk_end_tex(FALSE)` in a
loop.

The call works with interrupts and dispatch disabled and leaves them as they
were. With dispatch disabled, the handler that it starts runs with dispatch
disabled too.

`tk_end_tex` returns `E_CTX` in these cases:

- in an ISR,
- before the first task,
- when no handler has started or the last one has ended,
- in the handler of code 0.

The specification leaves the detection of the last two to the implementation.

## Contexts

The specification marks the task-independent portion × for all six calls, so an
ISR gets `E_CTX`.

A task may call `tk_def_tex`, `tk_ena_tex`, `tk_dis_tex`, `tk_ref_tex` and
`tk_end_tex` with interrupts or dispatch disabled.

The specification also refuses `tk_ras_tex` with dispatch disabled, and this
kernel adds the cases of the
[wait calls](../behavior.md#context-rules-for-wait-calls): `tk_ras_tex` returns
`E_CTX` with interrupts disabled and before the first task as well.

`TSK_SELF` names the calling task in the five calls that take a task ID, and is
`E_ID` from an ISR or before the first task (see
[TSK_SELF](../api-support-status.md#tsk_self)).

## Errors

Each call checks its errors in this order, and a refusal changes nothing:

| Call                       | Errors                                                                                                                             |
| -------------------------- | ---------------------------------------------------------------------------------------------------------------------------------- |
| `tk_def_tex`               | `E_ID`; `E_RSATR` for `texatr`; `E_PAR` for a NULL `texhdr`; `E_CTX` in an ISR; `E_NOEXS`; `E_OBJ` for a `TA_RNG0` task            |
| `tk_ena_tex`, `tk_dis_tex` | `E_ID`; `E_CTX` in an ISR; `E_NOEXS` for a task that does not exist and for one without a handler                                  |
| `tk_ref_tex`               | `E_ID`; `E_PAR` for a NULL packet; `E_CTX` in an ISR; `E_NOEXS`                                                                    |
| `tk_ras_tex`               | `E_ID`; `E_PAR` for a code outside 0 to 31; `E_CTX`; `E_NOEXS`; `E_OBJ` for a dormant task; `E_NOEXS` for a task without a handler |
| `tk_end_tex`               | `E_CTX`                                                                                                                            |

For a task without a handler, `tk_ref_tex` returns `E_OK` and writes 0 to
`texmask` and `pendtex`.

`tk_ena_tex` and `tk_dis_tex` never return `E_PAR`, which the specification lists
for an invalid `texptn`: every `texptn` is a set of codes, and a pattern of 0
changes nothing.

## Tests

| Test                                         | What it checks                                                                                                                                                                                                                                                                                                   |
| -------------------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `test/host/test_task_exception.c`, on the PC | The order of the checks of each call in each context, `TSK_SELF`, what each call does to `texmask` and `pendtex`, the loss of the handler when a task ends, the codes that may start over a handler that has not ended, the record and the frame that start a handler, and what `tk_end_tex` returns and leaves. |
| `task-exception` QEMU suite                  | The cases listed below this table.                                                                                                                                                                                                                                                                               |
| `minimal-app-symbols` tests                  | An application that does not call these functions does not link the module.                                                                                                                                                                                                                                      |

The `task-exception` suite checks:

- a handler that starts before `tk_ras_tex` returns, after a wait that a call or
  the timer ends and after a preemption, with 23 registers of the task kept,
- a wait that a handler interrupts and a wait inside the handler,
- `tk_end_tex(FALSE)` in a loop, taking the codes in lowest first,
- code 0 over another handler,
- `tk_end_tex(TRUE)` with dispatch disabled,
- a handler that returns without `tk_end_tex`,
- the loss of the handler with `tk_ext_tsk`,
- `TA_RNG0` refused and `TA_RNG3` accepted,
- the calls from an alarm handler.
