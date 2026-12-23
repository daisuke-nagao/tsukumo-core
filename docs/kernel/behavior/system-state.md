# System state and dispatch

This page tells you what `tk_get_tid`, `tk_ref_ver`, `tk_ref_sys` and
`tk_rot_rdq` return and do in each context, and what stays blocked between
`tk_dis_dsp` and `tk_ena_dsp`.

## Rules for these calls

`tk_get_tid`, `tk_ref_ver`, `tk_ref_sys`, `tk_rot_rdq`, `tk_dis_dsp` and
`tk_ena_dsp` are not wait calls. A task may call them with interrupts disabled,
and interrupts stay as they were. A refused call writes nothing and changes
nothing.

## `tk_get_tid`

`tk_get_tid` returns the ID of the running task, or 0 before the first task
starts. A handler gets the task it interrupted, which stays the running task
until the switch at the end of the handler.

## `tk_ref_ver`

`tk_ref_ver` fills a `T_RVER` packet:

| Field                           | Value                                                                                        |
| ------------------------------- | -------------------------------------------------------------------------------------------- |
| `spver`                         | `0x6300`: the specification's magic number 6 in bits 15 to 12 and the version 3.00 below it. |
| `maker`                         | `TKM_VER_MAKER` of `include/sys/config.h`. Defaults to 0.                                    |
| `prid`                          | `TKM_VER_PRID` of `include/sys/config.h`. Defaults to 0.                                     |
| `prver`, the four `prno` values | 0, because the kernel has no information of its own to report.                               |

The specification gives 0 as the maker code and product ID of the reference code
that TRON Forum provides. A product built on this kernel therefore sets its own
maker code (assigned by TRON Forum) and product ID in its `tsukumo_config.h`.

The call checks in this order:

1. The packet is NULL: `E_PAR`.
2. A handler calls: `E_CTX`, as the specification marks the task-independent
   portion × for this call.

## `tk_ref_sys`

`tk_ref_sys` fills a `T_RSYS` packet. Any context may call it, and a NULL packet
is `E_PAR`.

| Field        | Value                                                                                                                                                                                                                                                                            |
| ------------ | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `sysstat`    | In a task, `TSS_TSK`, with `TSS_DDSP` added while dispatch is disabled, `TSS_DINT` added while interrupts are disabled, and `TSS_QTSK` added in the [quasi-task portion](../interrupts.md#quasi-task-portion). In a handler, and before the first task starts, `TSS_INDP` alone. |
| `runtskid`   | The running task; in a handler, the task it interrupted. 0 when there is none.                                                                                                                                                                                                   |
| `schedtskid` | The task that should run: the first task of the ready queue of the highest priority. 0 when no task is ready.                                                                                                                                                                    |

`schedtskid` differs from `runtskid` while a task that should run instead is
ready and the switch to it has not been made, for example while dispatch is
disabled.

`TSS_DDSP` means that `tk_dis_dsp` is in effect. A task that has disabled only
interrupts gets `TSS_DINT` alone, as the specification's syntax of `sysstat`
allows.

## `tk_rot_rdq`

`tk_rot_rdq` moves the first task of the ready queue of priority `tskpri` to the
end of that queue. It asks for a switch when the first task of the ready queue
of the highest priority is not the running task. Any context may call it.

- With dispatch enabled, a task that rotates its own priority gives the CPU to
  the next task of that priority and runs again after the others.
- With dispatch disabled the caller keeps the CPU, and the task that moves to
  the end is the first of the queue, which may be another task. The
  specification does not promise that the caller ends up last there.
- A queue of fewer than two tasks stays as it is, and the call returns `E_OK`.
- A priority below `TPRI_RUN` or above `CFN_MAX_PRI` is `E_PAR`.
- `TPRI_RUN` (0) stands for the priority of the running task. In a handler that
  is the priority of the task it interrupted, and the switch is made when the
  handler ends.
- A rotation of a priority that the running task outranks reorders that queue
  and asks for no switch.
- Before the first task starts, `TPRI_RUN` changes nothing, and a priority
  number rotates its queue without asking for a switch.

## Disabling dispatch

`tk_dis_dsp` begins the dispatch-disabled state and `tk_ena_dsp` ends it.

### What the state holds back

In that state the running task keeps the CPU. A task that outranks it does not
preempt it, in any of these cases:

- A handler or the running task made that task ready.
- A delay ended.
- `tk_rot_rdq` put it first in its queue.

A call made with interrupts disabled just before `tk_dis_dsp` can leave a switch
request pending. The CPU takes that request once interrupts are enabled, but the
kernel holds the switch back too. `tk_dis_dsp` itself does not disable
interrupts, so handlers still run.

`tk_ena_dsp` asks for the switch to the task that should run. The switch is made
before the call returns, or when the caller enables interrupts if it has
disabled them.

### Nesting and contexts

- The calls do not nest. A second `tk_dis_dsp` changes nothing, and one
  `tk_ena_dsp` ends the state however many `tk_dis_dsp` came before.
- `tk_ena_dsp` with dispatch enabled returns `E_OK` and changes nothing.
- A handler gets `E_CTX` from both, as the specification marks the
  task-independent portion × for them. So does code before the first task
  starts, where no task exists whose dispatch could be disabled.

### Other calls while dispatch is disabled

The running task cannot give up the CPU in this state.

| Call                                             | Result          | Details                                                                                                       |
| ------------------------------------------------ | --------------- | ------------------------------------------------------------------------------------------------------------- |
| Its wait calls                                   | `E_CTX`         | [Context rules for wait calls](../behavior.md#context-rules-for-wait-calls)                                   |
| `tk_ext_tsk`, `tk_exd_tsk`                       | Stop the system | [Ending a task from an invalid context](../behavior.md#ending-a-task-from-an-invalid-context)                 |
| `tk_sus_tsk` from a handler, on the running task | `E_CTX`         | [Cancelling wake-up requests and suspending tasks](tasks.md#cancelling-wake-up-requests-and-suspending-tasks) |

Every other call works, and the switches it asks for wait for `tk_ena_dsp`.

## Tests

| Test                                        | What it covers                                                                                                                                                                                                                                                                                                           |
| ------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| `test/host/test_system_state.c` (on the PC) | Every context the calls may be called from, the queues a rotation changes, the switches that `tk_sta_tsk`, `tk_chg_pri` and `tk_rot_rdq` ask for while dispatch is disabled, and that a refused call changes nothing.                                                                                                    |
| `system-state` QEMU suite                   | The calls from a task and from an alarm handler, a rotation that runs the next task before it returns, and the switches that `tk_dis_dsp` holds back until `tk_ena_dsp`: a task that outranks the caller, a delay that ends, an alarm handler that wakes a task, a switch asked for before `tk_dis_dsp`, and a rotation. |
