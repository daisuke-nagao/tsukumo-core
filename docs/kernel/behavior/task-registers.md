# Task registers

`tk_get_reg()` reads and `tk_set_reg()` writes the registers that a task has
saved when it stopped running. The task is not the caller, and the calls work in
every state of a task but dormant: ready, waiting, suspended and
waiting-suspended. `TK_SUPPORT_REGOPS` is true.

## Register packets

The registers go in three packets, and a NULL pointer leaves a packet out:

| Packet    | Contents                                                                                |
| --------- | --------------------------------------------------------------------------------------- |
| `T_REGS`  | ra, t0 to t2, s0, s1, a0 to a7, s2 to s11 and t3 to t6, in the order of the saved frame |
| `T_EIT`   | `pc`, the address the task resumes at (mepc)                                            |
| `T_CREGS` | `sp`, the stack pointer the task resumes with                                           |

`T_REGS` does not hold the zero register, gp or tp. The kernel never changes gp
and tp.

`sp` is the end of the stack for a task that was started and has not run. A task
that has run gives the stack pointer it had when it stopped.

`tk_get_cpr()` and `tk_set_cpr()` are not provided, as the target has no
coprocessor (see the
[conformance review](../spec-conformance-review.md#task-registers)).

## Tasks that have not run

A task that was started and has not run has the registers of its start:

| Register        | Value                                                      |
| --------------- | ---------------------------------------------------------- |
| a0              | The start code                                             |
| a1              | The extended information                                   |
| `pc`            | The function                                               |
| ra              | `tk_ext_tsk()`, so the task ends when its function returns |
| Other registers | No defined value                                           |

Before the task runs, `tk_set_reg()` changes where and with what the task
starts. After the task has stopped in a call, `tk_set_reg()` changes the
registers that the task finds when the call returns.

A dormant task has no registers: `tk_sta_tsk()` makes them. The specification
gives `E_OBJ` only for the calling task; refusing a dormant task is a defined
choice.

## Effects of a register change

The calls disable interrupts while they copy, so the registers are those of one
moment.

The calls do not look at what a change does to the task. A register that holds a
value the task does not expect, such as a changed s0 or ra, is the caller's
concern. The caller must also take care with these two tasks:

- A task in a task exception handler. Its registers hold the address of the
  record that the handler's return reads.
- The idle task, which the kernel needs to stay ready.

## The stack pointer cannot change

The frame of the registers lies at the stack pointer that `tk_get_reg()` returns,
and it cannot move. So you can write the stack pointer back but not change it:
`tk_set_reg()` refuses any other `sp` with `E_PAR`.

The stack pointer that `tk_get_reg()` returns is that of the moment the task
stopped. If the task runs again before you read it again, and stops at another
call depth or after a task exception handler, it has another stack pointer. A
`tk_set_reg()` that passes back the old one then gets `E_PAR`.

## Errors

The checks run in this order:

| Order | Check                       | Errors                                                         |
| ----- | --------------------------- | -------------------------------------------------------------- |
| 1     | Context                     | `E_CTX` for a task-independent portion, also for a bad ID      |
| 2     | ID                          | `E_ID`. 0 from a task is `E_OBJ`, as the task is the caller.   |
| 3     | Task                        | `E_NOEXS`; `E_OBJ` for the calling task and for a dormant task |
| 4     | Values, `tk_set_reg()` only | `E_PAR`                                                        |

`tk_set_reg()` returns `E_PAR` for these values:

- A `pc` with bit 0 set, as bit 0 of a program counter is always 0.
- A `sp` other than the one `tk_get_reg()` returns.

A call that fails changes nothing: `tk_get_reg()` writes none of the packets and
`tk_set_reg()` none of the registers.

## Tests

| Test                      | What it checks                                                                                                                                                                  |
| ------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `test/host/test_regops.c` | The registers of the start of a task, that what is set is what is read in each state, the NULL packets, every refusal in order with nothing changed, and the values of `E_PAR`. |
| `regops` QEMU suite       | Starts a task at another pc with other arguments, wakes a task with a register that `tk_set_reg()` changed, and checks the refusal in an alarm handler.                         |
