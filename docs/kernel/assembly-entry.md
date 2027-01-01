# Assembly task and external-interrupt entries

How do you write a task or an external-interrupt handler in assembly? This
single-hart port, for RV32 (`rv32imac`, `ilp32`) and RV64 (`rv64imac`, `lp64`),
provides `TA_ASM` task and external-interrupt entries, and `TK_SUPPORT_ASM`
advertises them. The external-interrupt entries need an interrupt controller: a
PLIC (platform-level interrupt controller), or the Xh3irq of the Raspberry Pi
Pico 2 W. A [board without one](interrupts.md#boards-without-a-plic) does not
have them, although `TK_SUPPORT_ASM` is true there too. The entry conventions
below are the implementation-defined part of the
[task](https://tron-forum.github.io/mtk3_spec_jp/utk_os_functions.html) and
[interrupt](https://tron-forum.github.io/mtk3_spec_jp/interrupt_management_functions_os.html)
contracts in μT-Kernel 3.0 Ver.3.00.01.

## Task entry and termination

Pass the address of an assembly routine in `T_CTSK.task` and select
`TA_ASM | TA_USERBUF`. The task starts with the following state.

| Register | Value                                                                                                                                                                                |
| -------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| `a0`     | Signed `stacd` passed to `tk_sta_tsk`                                                                                                                                                |
| `a1`     | `exinf` from task creation                                                                                                                                                           |
| `sp`     | Validated upper end (`bufptr + stksz`) of the user stack, lower for a `TA_FPU` task by the size of its [floating-point registers](behavior/floating-point.md#stack); 16-byte aligned |
| `ra`     | `tk_ext_tsk`                                                                                                                                                                         |

See [Task stacks](behavior/tasks.md#task-stacks) for the buffer constraints and
stack-sizing requirements.

Follow the calling convention of the ABI (application binary interface), ILP32
on RV32 and LP64 on RV64, when calling C or kernel APIs. Keep `gp` and `tp`
unchanged. The other initial general-register values are unspecified.

Reserve stack space for the trap frame, 128 bytes on RV32 and 256 on RV64, as
well as the task's own call frames. A task that has a task exception handler
needs more (see [Task stacks](behavior/tasks.md#task-stacks)).

The routine may finish in one of these ways:

| End of the routine         | Result                                         |
| -------------------------- | ---------------------------------------------- |
| `ret` or `tail tk_ext_tsk` | The task becomes dormant and can be restarted. |
| `tail tk_exd_tsk`          | The task is deleted.                           |

Each way requires task context, a current task, enabled interrupts and enabled
dispatch. In particular, if a task disabled interrupts or dispatch, enable them
again before you return. An invalid termination records a fatal context error
and stops with interrupts disabled.

Restart reconstructs the entry frame and supplies the new `stacd` with the
original creation-time `exinf`. Deleted task-control blocks can be reused
without restoring a previous task's frame.

## External-interrupt entry

Register an assembly symbol through `T_DINT.inthdr` with `intatr = TA_ASM`.
For source numbers, priorities, registration errors and device control, see
[Interrupts](interrupts.md). The kernel saves the interrupted registers and
reads from the controller which source to serve, which claims it on a PLIC. It
jumps to the assembly entry after its preparation calls have returned.

On the Pico 2 W the entry and both exits are checked with a model of Xh3irq on
QEMU. They have not been verified on the board.

| Entry state            | Value                                         |
| ---------------------- | --------------------------------------------- |
| `a0`                   | Interrupt number of the source                |
| `a1`                   | Read-only pointer to this trap's saved frame  |
| `sp`                   | 16-byte-aligned interrupt-stack entry pointer |
| `mstatus.MIE`          | Disabled                                      |
| `mie.MSIE`, `mie.MTIE` | Masked until the outermost external trap ends |
| `ra`                   | Fatal-return guard                            |

### Stack and registers

The handler owns its downward-growing stack below entry `sp`. A kernel context
record of `TKMC_IRQCTX_SIZE` bytes, 32 on RV32 and 48 on RV64, begins at entry
`sp`.

- Leave that record and the saved frame unchanged.
- Restore the exact entry `sp` before either interrupt exit. If the handler
  calls C, save the entry `sp` in a normal stack frame or a callee-saved
  register.
- Follow the calling convention of the ABI for each call.
- Keep `gp` and `tp` unchanged. Other entry register values are unspecified,
  and the saved frame provides the interrupted values.

### Interrupt state

- The handler may change `mstatus.MIE` to allow higher-priority external
  nesting, then must disable it before exiting.
- Preserve `mstatus.MPIE` and all other CSR (control and status register) state.
- Keep `mie.MSIE` and `mie.MTIE` masked throughout the handler, including during
  nesting. The timer and software trap paths rely on that exclusion when using
  the shared interrupt stack.

### Device and completion

Silence the device before exiting. Use `EnableInt` and `DisableInt` for source
control.

`EndOfInt(intno)` issues an optional explicit EOI (end of interrupt, the PLIC
completion write) through the C ABI. It returns to the handler with the caller's
interrupt state and context intact. The exit paths issue the EOI only if the
handler has not. They also restore the PLIC threshold and update the context
chain and the ISR (interrupt service routine) depth.

Xh3irq has no EOI: `EndOfInt` does nothing there, and the exits restore
`MEICONTEXT`, which holds the priorities of the hart, in place of the threshold.

Do not end the handler with a normal `ret`: it stops the kernel through the
fatal-context path.

### Saved frame

The frame is an array of 32 registers, each four bytes on RV32 and eight on RV64.
The interrupted `sp` is the frame address plus 128 bytes on RV32 and 256 on RV64.

| Register | Saved value                                                                |
| -------- | -------------------------------------------------------------------------- |
| 0        | `ra`                                                                       |
| 1 to 3   | `t0` to `t2`                                                               |
| 4 to 5   | `s0` to `s1`                                                               |
| 6 to 13  | `a0` to `a7`                                                               |
| 14 to 23 | `s2` to `s11`                                                              |
| 24 to 27 | `t3` to `t6`                                                               |
| 28       | `mepc`                                                                     |
| 29       | Outer trap's saved `mie.MSIE`/`mie.MTIE` bits                              |
| 30       | Reserved                                                                   |
| 31       | Reserved. On RV64 with `TKERNEL_CHECK_ISR_STACK`, 0 after an external trap |

### Returning with delayed dispatch

After restoring entry `sp` and disabling MIE, use `tail tk_ret_int`.
`tk_ret_int` completes the current source when needed, pops its context and
restores the interrupted frame. It never returns to its caller.

- At the outermost exit it services a pending dispatch request before restoring
  the selected task.
- Nested exits resume the enclosing handler and defer dispatch to the outermost
  exit.

`tk_ret_int` requires a current task and the active, matching-depth `TA_ASM`
external entry. The following record `TKMC_CONTEXT_RET_INT` and stop with
interrupts disabled:

- a call from a task, a `TA_HLNG` handler, or a timer or software trap;
- a call with an incorrect stack or interrupt state.

### Direct return

Include `<tk/asm/rv32/interrupt.h>` in a preprocessed `.S` file. After restoring
entry `sp` and disabling MIE, expand `TKMC_RET_INT_ASM`. On a valid entry the
macro performs the return inline, without a C exit call or a scheduler call. It:

1. restores the PLIC threshold, or `MEICONTEXT` with Xh3irq;
2. on a PLIC, completes the source if EOI is still needed, and preserves a
   source disabled by the handler;
3. pops the context;
4. restores the saved registers and outer interrupt masks;
5. executes `mret`.

Invalid use takes the fatal-context path.

A pending software-dispatch request remains pending. The CPU can take that
software interrupt immediately after `mret`, before the interrupted task
executes another instruction. Dispatch then occurs in the software trap.

### Rules for both exits

Both exits read the per-record completion flag, so `EndOfInt` followed by either
exit issues one EOI per claim. Call `EndOfInt` through the ordinary C ABI from
an aligned call frame, then restore entry `sp` before the interrupt exit.

Both exits restore machine privilege before `mret`. The public macro and
kernel context layout are checked together by target-side static assertions.
Use the matching header and kernel build together.

## Nesting and stack limits

`TA_ASM` and `TA_HLNG` handlers can nest in either order. Only a higher priority
can interrupt an active handler, so up to 7 handlers nest on the PLIC of
`qemu-virt` and up to 15 with Xh3irq. Each external entry keeps a separate
context record on the shared interrupt stack, which has 2048 bytes on
`qemu-virt`, 4096 on `qemu-virt-rv64` and 5120 on `pico2w`. A nested entry also
needs its saved frame and handler call frames.

The kernel finds an overflow only afterwards, by the guard below the interrupt
stack (see [Interrupt stack](interrupts.md#interrupt-stack)). With
`TKERNEL_CHECK_ISR_STACK` enabled, `TKMC_RET_INT_ASM` checks the guard on the
outermost return. With `TKERNEL_SUPPORT_FPU` it turns the FPU on again for a
`TA_FPU` task. Assembly handlers built outside the CMake kernel target must use
the same setting of both as the kernel: without the second one, a `TA_FPU` task
that they interrupt stops the system at its next floating-point instruction.

Software can raise the UART and RTC (real-time clock) interrupts on QEMU `virt`.
The tests alternate the two to nest up to the seven PLIC priorities. All-ASM
chains, alternating `TA_ASM`/`TA_HLNG` chains and both ASM exits were tested at
three to seven levels (see the [deep nesting
record](../developer/notes/deep-interrupt-nesting-validation.md)). Safe depth
depends on handler stack use. The record distinguishes observed writes from
reserved stack bounds, including handler and exit call frames. Size application
handlers for that stack budget and repeat the measurement after compiler or
handler changes. Hardware-device behavior requires platform-specific validation.

## Verification

| Tests                                | Checks                                                              |
| ------------------------------------ | ------------------------------------------------------------------- |
| `asm-task` QEMU suite                | Runs assembly tasks: entry, the ways to end, restart and TCB reuse. |
| `interrupt` QEMU suite               | Uses assembly interrupt fixtures through the real trap paths.       |
| `qemu-xh3irq`                        | Compares both exits with the return of a C handler on Xh3irq.       |
| Host tests                           | Exercise registration and controller bookkeeping.                   |
| Dedicated invalid-context QEMU tests | Observe fatal records.                                              |

See the [testing guide](../developer/testing.md) for configure, build and CTest
commands, and [Interrupts](interrupts.md#how-the-interrupt-behavior-is-tested)
for the existing PLIC and stack checks. The
[validation record](../developer/notes/assembly-entry-validation.md) records
the build matrix, isolated faults, observed failures and restoration checks.
