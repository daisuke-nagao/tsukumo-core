# Interrupts

This document explains how interrupts work in tsukumo-core: the `DI()` and
`EI()` macros, external interrupt handlers, the stack that handlers run on,
and nested interrupts. Read it before you write a device driver or an
interrupt handler, or before you change the kernel's trap code. The rules for
which kernel calls are valid in which calling context are in
[behavior.md](behavior.md).

The specification cited here is the official Japanese
[μT-Kernel 3.0 specification Ver.3.00.01](https://tron-forum.github.io/mtk3_spec_jp/index.html).

## Rules at a glance

- Declare a `UINT intsts` variable before you call `DI(intsts)`, and pass the
  same variable to `EI(intsts)`.
- Define a handler with `tk_def_int()` as a C function
  `void inthdr(UINT intno)` with the attribute `TA_HLNG`, then enable its
  source with `EnableInt(intno, level)`. Assembly entries use `TA_ASM` and
  the [assembly entry conventions](assembly-entry.md).
- In the handler, make the device stop asserting the interrupt. Use
  `EndOfInt(intno)` for explicit completion, or let the kernel complete the
  source when the handler exits.
- Keep the handler short. Every handler shares one 2048-byte interrupt stack.
  An overflow is found only afterwards, and only when it writes into the guard
  below the stack (see [Interrupt stack](#interrupt-stack)).
- A `TA_HLNG` handler may turn interrupts on and return with them on. The
  kernel turns them off when the handler returns. A `TA_ASM` handler must
  disable MIE before it exits (see [assembly entry conventions](assembly-entry.md)).
- `CheckInt()` reports a source's PLIC pending bit without claiming it.
- `ClearInt()` discards one pending controller request for a selected source.
- `SetCtrlIntLevel(level)` and `GetCtrlIntLevel()` set and read the PLIC
  threshold as a mask level (see [The mask level](#the-mask-level)).
- `SetCpuIntLevel()`, `GetCpuIntLevel()` and `SetIntMode()` are unavailable.

## Disabling and restoring interrupts with DI and EI

`DI(intsts)` disables interrupts and saves the previous interrupt state in the
variable `intsts`. `EI(intsts)` puts back the state that `DI()` saved. On this
RV32 kernel the interrupt state is `mstatus.MIE`, the machine-mode
interrupt-enable bit of the `mstatus` register. `isDI(intsts)` tells whether
interrupts were already disabled when `DI()` saved `intsts`. The
specification describes these macros in its
[μT-Kernel/SM interrupt management chapter](https://tron-forum.github.io/mtk3_spec_jp/interrupt_management_functions_sm.html).

### Declare intsts before calling DI

The caller must declare `intsts` before it calls `DI()` or `EI()`. The
specification does not say whether the caller declares it or `DI()` manages
it, but its usage example of `isDI()` declares it in the caller. Code that
does not declare it can fail to compile or behave in an undefined way.

This function declares `intsts` first:

```c
void foo() {
    UINT intsts; // User must declare intsts
    DI(intsts);
    if (isDI(intsts)) {
        // Interrupts were already disabled
    } else {
        // Interrupts were enabled before DI()
    }
    EI(intsts);
}
```

This function does not declare it:

```c
void foo() {
    DI(intsts); // Error: intsts is not declared
    EI(intsts);
}
```

### What EI restores

`EI(intsts)` restores the MIE state that `DI(intsts)` recorded, whatever the
MIE state is when `EI()` runs. Pass it either the value that `DI()` saved or
zero. `EI(0)` enables interrupts. The saved value is the token that `DI()`
writes, and `isDI()` tests the saved MIE bit in it. `EI()` changes only
`mstatus.MIE`. The other `mstatus` bits keep their values, and so does `mie`,
the register that enables each kind of interrupt source.

A section that turns interrupts on in the middle therefore still ends with
them off if they were off before it:

```c
UINT intsts;
DI(intsts); // Interrupts were off, and intsts records it.
EI(0);      // On for a while.
/* ... */
EI(intsts); // Off again.
```

For nested critical sections, keep a separate token at each level. The inner
`EI()` restores the disabled state saved by its `DI()`, and the outer `EI()`
restores the state from before the outer `DI()`:

```c
UINT outer, inner;
DI(outer);
DI(inner);
EI(inner); // Still disabled.
EI(outer); // Restores the state from before the outer DI().
```

## Traps and the ISR state

A trap is the CPU's jump into the kernel on an interrupt. The kernel has trap
entries for the timer interrupt, the external interrupt, and the software
interrupt that it raises to switch tasks (software dispatch). While the CPU is
inside any of them, the kernel is in the ISR state
(ISR: interrupt service routine). `tkmc_isr_depth` counts the traps that are
running, and the ISR state, which `tkmc_in_isr()` reports, holds while that
count is not 0.

## External interrupts

External interrupts come through the PLIC (platform-level interrupt
controller) of the QEMU `virt` machine. The interrupt number of a source is
its PLIC source ID:

| Source | Interrupt number |
| --- | --- |
| virtio devices | 1 to 8 |
| UART | 10 |
| goldfish RTC (real-time clock) | 11 |

The kernel keeps a handler for each number from 1 to `CFN_MAX_INTNO - 1`.
`CFN_MAX_INTNO` is set in `include/sys/config.h` (32 at present). Number 0
does not exist.

### Defining a handler and enabling its source

| Call | Behavior |
| --- | --- |
| `tk_def_int(intno, pk_dint)` | Defines the handler of `intno`, replacing an earlier one. `pk_dint == NULL` cancels the definition. |
| `EnableInt(intno, level)` | Sets the PLIC priority of the source to `level` (1 to 7) and enables it. |
| `DisableInt(intno)` | Disables the source. |
| `EndOfInt(intno)` | Completes the newest matching active claim once, preserving its context until exit. |
| `ClearInt(intno)` | Discards one pending request for the selected source and restores controller settings. |
| `CheckInt(intno)` | Returns whether the source's PLIC pending bit is set at the time of one pending-register read. |

`TA_HLNG` selects a C function `void inthdr(UINT intno)`. `TA_ASM` selects
an assembly entry with the [RV32 assembly contract](assembly-entry.md).
`tk_def_int` returns these errors:

| Error | When |
| --- | --- |
| `E_CTX` | The call comes from an ISR, as the specification says, or runs with interrupts disabled, which the specification does not say. This check comes first: `tk_def_int(0, p)` with interrupts disabled returns `E_CTX`, not `E_PAR`. |
| `E_PAR` | `intno` is 0 or beyond the table, or `pk_dint` has a NULL `inthdr`. |
| `E_RSATR` | `intatr` is anything other than exactly `TA_HLNG` or `TA_ASM`. |

`E_NOMEM` is never returned, because the handler table is static.

`EnableInt` and `DisableInt` have no error return, and the specification does
not define a bad argument. In this kernel a bad `intno`, or a `level` outside
1 to 7, changes nothing.

`CheckInt` returns `FALSE` without reading a register for `intno == 0` or
`intno >= CFN_MAX_INTNO`. For a valid source it reads its PLIC pending word
once. The result is a snapshot of that bit: source enable, priority, threshold
and handler registration do not affect it. A claimed source normally has its
pending bit cleared, so `CheckInt` can return `FALSE` while its handler is
running. The call does not claim or complete the source and does not change
interrupt state.

### Clearing a pending request

`ClearInt(UINT intno)` discards at most one pending request for the selected
PLIC source. It is available in tasks and handlers, including with interrupts
already disabled and without a current task. Invalid numbers, including 0
and numbers at or above `CFN_MAX_INTNO`, return without MMIO.

The call disables CPU interrupts, saves all context-0 source-enable words,
and temporarily enables only the selected source. This covers all 96 PLIC
source positions, including sources outside the kernel's handler table.
If the selected priority is 0, it temporarily becomes 1. The threshold is
temporarily set to 0 after isolation. A single claim read
then consumes the selected pending request, if present. A nonzero claim is
completed while its source is enabled. The priority, all enable words and
the caller's MIE are restored before returning. After all enable words are
restored, the call restores the saved threshold to refresh QEMU notification
state, as `EnableInt` does. The caller's threshold value is restored and `mie`
remains unchanged. Other sources keep their requests. The PLIC specification
defines claim selection independently of threshold. The tested QEMU build
filters claims by threshold, which requires the temporary zero value. MIE
remains off throughout the isolated claim and controller restoration.

The call preserves all active handler contexts and their completion flags,
including when it clears a new request for a source whose earlier handler
has called `EndOfInt`. It does not complete an outstanding handler claim or
request dispatch. Later C and ASM exits retain their completion behavior.

The driver clears the device's interrupt cause. A device whose cause remains
asserted can request another interrupt after completion. A request that arrives
before the one claim read can be discarded by this call. A later request can
remain pending. The function returns after that single attempt.

### How the kernel runs a handler

A handler runs in the ISR state, on the interrupt stack (see
[Interrupt stack](#interrupt-stack)), with interrupts disabled unless it turns
them on (see [Nested interrupts](#nested-interrupts)).

The kernel claims the source before it calls the handler. Completion lets the
PLIC accept a new request from that source. `EndOfInt` can complete the claim
during the handler. The normal C or assembly exit completes it automatically
when explicit completion has not occurred.

- A handler must silence its device. Completion permits a new request from a
  source whose device condition is still asserted.
- A handler should be short and use little stack. The interrupt stack is 2048
  bytes, shared by every function the trap calls, and nothing checks its depth.
- A handler may call `DisableInt` on its own source to mask it until deferred
  work is done. The kernel still completes the source, which the PLIC would
  otherwise ignore because the source is disabled, and the source stays
  disabled.
- A task that a handler wakes runs at the outermost exit for `TA_HLNG` and
  `tk_ret_int`. A direct ASM return preserves the dispatch request for the
  subsequent software interrupt.

### Explicit completion

`void EndOfInt(UINT intno)` searches the active context chain from its head
and uses the first record with that source number, including an enclosing
handler's record. It issues EOI synchronously and marks that record completed.
A repeated call stops at the same completed record. It preserves the source's
enabled/disabled state and restores the caller's MIE state.

Valid numbers are `1 <= intno < CFN_MAX_INTNO`. An invalid number, an inactive
source or an already-completed matching record causes no controller access.
The operation is available in task and ISR contexts and requires no current
task. A task with no active matching claim simply returns.

Complete the device's work before calling `EndOfInt`. EOI permits the gateway
to report another request, so a device that continues asserting its condition
can become pending again. Pending-source queries are described above.

The context stays linked with its original depth and threshold until its real
exit. C return, `tk_ret_int` and `TKMC_RET_INT_ASM` still restore threshold,
remove the context and restore the frame. Each retains its dispatch policy.
Their completion block runs only for a claim that needs EOI. The kernel also
handles a source disabled by its handler by briefly enabling it for EOI and
restoring its disabled state.

### Sources without a handler

The default handler switches off a source that has no handler: the kernel
completes it, clears its enable bit and does nothing else. Leaving it enabled
would raise it again at once for as long as the device asserts it.

### EnableInt and a source that is already pending

The specification says `EnableInt` generates the interrupt of a source that is
already pending. The tested QEMU build does not raise a source that was already pending
when its enable bit was set until the PLIC looks for a source again. Writing
the PLIC threshold makes it look, so `EnableInt` also writes the threshold,
with the value it already has.

## The mask level

`SetCtrlIntLevel(level)` lets through the sources whose PLIC priority is at
least `level` and holds back the others. `INTLEVEL_EI` (1) lets every source
through. `INTLEVEL_DI`, the highest priority of the board plus 1, lets none
through. A level outside that range is cut to the nearest of the two.
`GetCtrlIntLevel()` returns the level now in force. A held back source stays
pending and is served when the level is lowered.

- The level is the PLIC threshold plus 1: the PLIC lets through a priority
  above the threshold, and the call lets through a priority at the level or
  above. `EnableInt(intno, level)` takes a priority on the same scale.
- The calls change no flag of the CPU, so `DI()` and `EI()` and the level are
  independent. They work in every context and return no error.
- While a handler runs, the threshold is the priority of its source, so
  `GetCtrlIntLevel()` in a handler returns that priority plus 1, or the level
  that was in force at the trap if that is higher. The kernel
  puts back the threshold that it found when the handler returns. A level that
  a handler sets therefore lasts until the handler returns.
- A handler can raise the level but not lower it below the priority of its own
  source: the call raises a lower level to that priority plus 1. Only a source
  of a higher priority nests in a handler, which keeps the nesting within the
  number of priorities that the interrupt stack is sized for (see
  [Nested interrupts](#nested-interrupts)). The kernel also never lowers the
  threshold on entry: when a claim returns a source below a level that was
  raised just before the trap was taken, while the PLIC still asserted the
  interrupt, the handler runs with the level in force. The floor is the
  priority that the source has when the call is made, so a handler that lowers
  its own source's priority with `EnableInt()` lowers the floor too, and the
  bound on the nesting no longer holds.
- The level is global. A task that sets it and then waits leaves it set for
  every other task until some task sets it again.

Tests: `test/host/test_intctl.c` checks every level against the threshold, the
levels out of range, which sources get through at each level, the interrupt
flag and the level of a handler. The `int-level` QEMU suite checks it on the
PLIC of the machine.

## Calls from a handler

An interrupt handler runs in what the specification calls the
task-independent portion: code that runs outside any task. The specification
lists a set of calls that must be callable there and makes the availability of
other calls implementation-dependent. Its
[System Calls](https://tron-forum.github.io/mtk3_spec_jp/system_calls.html#system_call_possible_from_task_independent_portion)
and [API Notation](https://tron-forum.github.io/mtk3_spec_jp/api_notation.html#api_notation_context)
sections describe this distinction. This kernel accepts the required calls it
implements and applies the policy in the table to the others:

| Call | In a handler |
| --- | --- |
| `tk_sta_tsk`, `tk_rel_wai`, `tk_wup_tsk`, `tk_ref_tsk`, `tk_sig_sem`, `tk_set_flg` | Required callable APIs; allowed by this kernel. |
| `tk_cre_tsk`, `tk_cre_sem`, `tk_cre_flg`, `tk_cre_mbx`, `tk_del_sem`, `tk_del_flg`, `tk_del_mbx`, `tk_clr_flg`, `tk_snd_mbx`, `tk_ref_sem`, `tk_ref_flg`, `tk_ref_mbx` | The specification makes availability implementation-dependent. This kernel allows these calls with valid arguments and their normal error returns. |
| `tk_slp_tsk`, `tk_dly_tsk`, `tk_wai_sem`, `tk_wai_flg`, `tk_rcv_mbx`, `tk_snd_mbf`, `tk_rcv_mbf`, `tk_loc_mtx`, `tk_wai_tev`, `tk_get_mpf`, `tk_get_mpl`, `tk_def_int`, `tk_set_utc`, `tk_get_utc`, `tk_set_tim`, `tk_get_tim`, `tk_get_otm`, `tk_cre_cyc`, `tk_del_cyc`, `tk_cre_alm`, `tk_del_alm` | Return `E_CTX` and change nothing (see the rules of each call in [behavior.md](behavior.md)). |
| `tk_cre_mbf`, `tk_del_mbf`, `tk_ref_mbf`, `tk_cre_mtx`, `tk_del_mtx`, `tk_unl_mtx`, `tk_ref_mtx`, `tk_cre_mpf`, `tk_del_mpf`, `tk_rel_mpf`, `tk_ref_mpf`, `tk_cre_mpl`, `tk_del_mpl`, `tk_rel_mpl`, `tk_ref_mpl` | Return `E_CTX` after validating the creation packet, the ID, the state packet or a NULL block address, and change nothing. Task-context calls with interrupts disabled are allowed. |
| `tk_chg_pri` | The specification marks the task-independent portion ×. An ID out of range and `TSK_SELF` are `E_ID`, as its text says; a priority out of range is `E_PAR`; any other call returns `E_CTX` before it looks for the task, and changes nothing. |
| `tk_del_tsk`, `tk_ter_tsk` | The specification marks the task-independent portion ×. An ID out of range and `TSK_SELF` are `E_ID`; any other call returns `E_CTX` before it looks for the task, and changes nothing. The task that the handler interrupted could be the target of `tk_ter_tsk` (see [behavior.md](behavior.md#deleting-a-task-and-ending-another-task)). |
| `tk_sus_tsk` | Required callable API; allowed by this kernel. A handler may suspend the task it interrupted: the task stops, and the switch at the end of the handler goes to the next ready task (see [behavior.md](behavior.md#cancelling-wake-up-requests-and-suspending-tasks)). |
| `tk_sig_tev` | Required callable API; allowed by this kernel. A task that waits for the event ends its wait, and the switch to it is made when the handler ends. `TSK_SELF` is `E_ID` (see [behavior.md](behavior.md#task-events)). |
| `tk_can_wup`, `tk_rsm_tsk`, `tk_frsm_tsk` | The specification marks the task-independent portion ×. An ID out of range and `TSK_SELF` are `E_ID`; any other call returns `E_CTX` before it looks for the task, and changes nothing. |
| `tk_dis_wai`, `tk_ena_wai` | The specification marks the task-independent portion ×. An ID out of range and `TSK_SELF` are `E_ID`; a `waitmask` of `tk_dis_wai` with a bit that is no wait factor is `E_PAR` next; any other call returns `E_CTX` before it looks for the task, and changes nothing (see [behavior.md](behavior.md#disabling-waits-with-tk_dis_wai)). |
| `tk_def_tex`, `tk_ena_tex`, `tk_dis_tex`, `tk_ref_tex`, `tk_ras_tex`, `tk_end_tex` | The specification marks the task-independent portion ×. An ID out of range and `TSK_SELF` are `E_ID`, and the `E_RSATR` and `E_PAR` checks of the packet or the code come next; any other call returns `E_CTX` before it looks for the task, and changes nothing. `tk_end_tex` has no argument and returns `E_CTX` (see [behavior.md](behavior.md#task-exceptions)). |
| `tk_def_ssy`, `tk_ref_ssy`, `tk_evt_ssy` | The specification marks the task-independent portion ×. An ID out of range is `E_ID` first; `tk_def_ssy` then checks `ssyatr` (`E_RSATR`) and `ssypri` (`E_PAR`) and `tk_ref_ssy` a NULL packet (`E_PAR`); any other call returns `E_CTX` and changes nothing. |
| `tk_ext_tsk`, `tk_exd_tsk` | Stop the kernel. |
| `tk_sta_cyc`, `tk_stp_cyc`, `tk_ref_cyc`, `tk_sta_alm`, `tk_stp_alm`, `tk_ref_alm` | Required callable APIs; allowed by this kernel. |
| `tk_get_tid`, `tk_ref_sys`, `tk_rot_rdq` | Required callable APIs; allowed by this kernel. The running task is the task that the handler interrupted. `tk_ref_sys` reports `TSS_INDP` alone. `tk_rot_rdq` with `TPRI_RUN` rotates the priority of the interrupted task, and the switch is made when the handler ends (see [behavior.md](behavior.md#system-state-and-dispatch)). |
| `tk_ref_ver`, `tk_dis_dsp`, `tk_ena_dsp` | The specification marks the task-independent portion ×. All three return `E_CTX`, write nothing and change nothing; `tk_ref_ver` returns `E_PAR` first for a NULL packet. |

Every rule in this table is verified for calls from a single-level handler,
except those of `tk_ref_tsk`, `tk_chg_pri`, `tk_can_wup`, `tk_dis_wai`,
`tk_ena_wai`, `tk_wai_tev`, `tk_end_tex`, the three subsystem calls, the five
mutex calls and the ten memory pool calls, and the `E_ID` of `tk_del_tsk`, `tk_ter_tsk`, `tk_rsm_tsk` and
`tk_frsm_tsk`, which only the PC tests check. Apart
from them, the calls of the first, second and fourth
rows, and the waits of the third row, are also verified from the inner handler
of a nest of two levels, a
`TA_HLNG` handler of an external interrupt that interrupts another one. That
handler runs the same check as the timer trap and must get the same results.
The check shows that `tk_sta_tsk`, `tk_rel_wai` and `tk_wup_tsk` each request a
dispatch, and that the tasks they make ready do not run before the outermost
handler returns, even when the inner handler has returned to the outer one. In
the nest, all of those tasks have run by the time the interrupted task resumes.
For `tk_cre_mbf`, `tk_del_mbf` and `tk_ref_mbf` that check uses valid
arguments; the PC tests check that the packets and IDs are validated before
`E_CTX`.
`tk_def_int`, `tk_set_utc`, `tk_get_utc`, `tk_set_tim`, `tk_get_tim`,
`tk_get_otm`, `tk_ext_tsk`, `tk_exd_tsk`, `tk_del_tsk`, `tk_ter_tsk`,
`tk_sus_tsk`, `tk_rsm_tsk`, `tk_frsm_tsk`, `tk_sig_tev`, `tk_def_tex`,
`tk_ena_tex`, `tk_dis_tex`, `tk_ref_tex`, `tk_ras_tex` and the cyclic and alarm
handler calls are verified only from a single-level handler: the cyclic handler
calls from a cyclic handler, and the alarm handler calls, `tk_del_tsk`,
`tk_ter_tsk`, `tk_sus_tsk`, `tk_rsm_tsk`, `tk_frsm_tsk`, `tk_sig_tev` and the
five task exception calls from an alarm handler, which the timer trap runs.
`tk_get_tid`, `tk_ref_ver`, `tk_ref_sys`, `tk_rot_rdq`, `tk_dis_dsp` and
`tk_ena_dsp` are verified only from an alarm handler, in the `system-state`
suite. The timer trap runs the handler that calls `tk_get_tid` and `tk_ref_sys`.
For the others, `tk_sta_alm` with an `almtim` of 0 calls the handler at once.
Calls from a handler nested more deeply, or from a `TA_ASM`
handler, also need separate validation.
The only quasi-task portion of this kernel is the event function that
`tk_evt_ssy` calls. It runs in the calling task, so it follows the rules of the
task portion, and `tk_ref_sys` adds `TSS_QTSK` to `sysstat` while it runs.

## Interrupt stack

Each trap (software dispatch, timer and external interrupt) pushes its
128-byte frame of saved registers on the stack of the task it interrupted,
then moves to the interrupt stack for its C code: the handler and
`schedule()`. A nested external interrupt is already on the interrupt stack,
so it pushes its frame there and stays. A task stack therefore needs room for
that frame and nothing more, however deep a handler calls. The two exceptions
are the first call of a cyclic handler that `tk_cre_cyc` makes itself, with
`TA_STA` and a phase of 0, and the call of an alarm handler that `tk_sta_alm`
makes with an `almtim` of 0: each runs on the stack of the calling task. A task
that has a task exception handler also needs the room that starts the handler,
below that frame (see [task stacks](behavior.md#task-stacks)).

The interrupt stack is the `.isr_stack` section of the board's `linker.ld`
(`boards/qemu-virt/linker.ld`), 2048 bytes,
placed after the boot stack (`.stack`, the stack the kernel starts on). Stacks
grow down, so an overflow runs into the boot stack, which nothing uses after
boot, and not into the kernel's tables. The two stacks are also separate
because the fatal exception entry takes the boot stack anew. `tkmc_start`
runs on the boot stack with interrupts still off from reset. They come on only
as the first task starts, so no trap is taken there.

RAM is flat and the kernel uses no PMP (the RISC-V physical memory protection
unit), so nothing stops an overflow as it happens. The kernel finds one
afterwards, with a guard: 16 bytes just below the interrupt stack, outside its
2048, that an overflow writes first. With the CMake option
`TKERNEL_CHECK_ISR_STACK` (on by default) the start code fills the guard with
a fixed word. The outermost return checks it after the handler has run,
including when an assembly handler uses `TKMC_RET_INT_ASM`. If a word has
changed, the system
stops through `tkmc_fatal_trap()`, as for a fatal exception, on the boot stack
taken anew: `tkmc_last_trap` holds the cause `TKMC_TRAP_ISR_STACK_OVERFLOW`
(24, an exception code the RISC-V privileged specification leaves for custom
use), the resume address of the frame the exit was about to resume, and the
guard's address. The constants are in `kernel/asm/rv32/isr_guard.h`.

The check has limits:

- It finds an overflow only after the trap that caused it has run, so the
  memory below the guard, the boot stack, may already be overwritten.
- It finds only a write into the guard. A write that skips over it, for
  example a large local array, goes unseen.
- Inner trap exits defer the check until the outermost return.

Each checked exit runs 12 more instructions; the exit of `tk_ret_int` runs 4
more to read the interrupt depth, and checks the guard only at depth 0. To
build without the check, configure with `-DTKERNEL_CHECK_ISR_STACK=OFF`, on the command line or
in a `CMakeUserPresets.json` preset of your own (for example on for Debug and
off for Release).

For the same reason nothing protects memory at run time. All code, the kernel,
the handlers and every task, runs in machine mode, and without a PMP all of RAM
can be written and executed. `boards/qemu-virt/linker.ld` declares the one RAM region `wxa`
(writable, executable, allocated) and places code and data in it.

### Stack size and nesting

The stack held seven levels of the tested handlers in each of the six cross
presets the record names. That measurement predates the `release` and
`release-lto` CI jobs. A trap that starts inside a handler pushes a 128-byte frame, a
32-byte external-entry record and its own handler's frames on the same stack.
The PLIC has 7 priorities. A chain admitted only at strictly increasing priorities can
therefore reach seven levels. Handler call frames also consume this stack.
The [deep nesting record](../developer/notes/deep-interrupt-nesting-validation.md)
gives the tested handlers' written high-water marks and separate bounds on
reserved stack space for each build configuration.

### Measured stack use

The `interrupt` QEMU suite (`test/suites/interrupt.c`; QEMU suites are
described in [run_qemu.md](../developer/notes/run_qemu.md)) measures the most
of the interrupt stack that its paths use, its high-water mark, and fails
above a limit. The counts below were measured on 2026-11-14 in the `debug`
build preset (`CMakePresets.json`) using the instruction-count clock.

| Paths | Observed bytes | Test fails above |
| --- | --- | --- |
| One level with external/timer work and a task switch | 196 | 768 |
| Two levels with high-level UART and RTC handlers | 436 | 1024 |
| ASM outer handler with a high-level inner handler | 420 | 1024 |
| High-level outer handler with a direct-return ASM inner handler | 452 | 1024 |
| High-level outer handler with an ASM inner handler using `tk_ret_int` | 452 | 1024 |

The suite checks the limits but does not print the counts. Diagnostic-only
copies of the suite recorded them. They are observed counts, and interrupt
timing can affect them. The suite covers its tested paths, not the worst case
of a handler you write.

The `interrupt-depth-3` to `interrupt-depth-7` suites
(`test/suites/interrupt_depth.c`) nest three to seven levels by alternating
the two sources that the QEMU `virt` board lets software raise. They fail if
a level's stack pointer leaves the interrupt stack, if the boot stack below
it changes, or if the high-water mark reaches 2048 bytes. On 2026-11-18 the
largest seven-level count was 1972 bytes in `debug` and 1600 to 1744 bytes in
the `relwithdebinfo` and `minsizerel` presets and their LTO variants. The
[deep nesting record](../developer/notes/deep-interrupt-nesting-validation.md)
lists every depth and preset, and the limits of these figures. These suites set
no hook. While `td_hok_int()` has a hook set, each level also holds one more C
frame of the kernel and the frames of the `enter()` and `leave()` routines, which
count against the same 2048 bytes.

## Nested interrupts

A handler may turn interrupts on with `EI()`; a cyclic or alarm handler may not,
because the timer trap that calls it is never nested. Only a source of a higher
priority can then interrupt it. Before the kernel calls a handler, it raises
the PLIC threshold to the priority of the source it serves, and it puts the
threshold back after the handler returns. The PLIC raises only a source whose
priority is above the threshold, so a source of the same or a lower priority
waits until the handler returns. Nesting is at most 7 deep, the number of
priorities.

- A `TA_HLNG` handler may return with interrupts on. As soon as the handler
  returns, the kernel clears MIE. It then puts back the PLIC threshold,
  completes the source, unlinks the context and restores the trap frame with
  interrupts off, so no interrupt finds that work half done. The code that
  resumes, the interrupted code or the task the exit switches to, runs with
  interrupts on, because `mret` restores MIE from `MPIE`. The handler needs no `DI()` before it returns.
- A `TA_ASM` handler does not get this protection. It must disable MIE before
  `tk_ret_int` or the direct-return macro, as the exit conditions in
  [assembly entry conventions](assembly-entry.md) say.
- The timer and software interrupts do not nest. The kernel masks them (it
  clears `MTIE` and `MSIE`, their enable bits in `mie`) from the entry of the
  outermost external
  interrupt trap until its exit, whether the handler turns interrupts on or
  not. A tick that falls due meanwhile is served once the handler has
  returned, and the software interrupt that a task switch asks for never
  happens inside a handler.
- Nested traps defer a requested task switch to the outermost exit.
  `TA_HLNG` and `tk_ret_int` service that request at the outermost external
  exit. A direct ASM exit leaves it to the subsequent software trap.
- The calls that turn interrupts off and on themselves (`EnableInt`,
  `DisableInt`, and every kernel call that disables interrupts for a moment)
  put the interrupt flag back as they found it, so they are safe in a handler
  that has interrupts on.

## Interrupt calls that are not provided

The kernel provides `EnableInt`, `DisableInt`, `CheckInt`, `ClearInt` and
`EndOfInt` under `TK_SUPPORT_INTCTRL`. `TK_HAS_ENAINTLEVEL` selects the
priority argument to `EnableInt`. `TK_SUPPORT_CTRLINTLEVEL` selects
`SetCtrlIntLevel` and `GetCtrlIntLevel`. The CPU of the target has no interrupt
mask level, so `SetCpuIntLevel` and `GetCpuIntLevel` are unavailable and
`TK_SUPPORT_CPUINTLEVEL` is false. The PLIC has no interrupt mode to set, so
`SetIntMode` is unavailable and `TK_SUPPORT_INTMODE` is false.

## How the interrupt behavior is tested

The [ClearInt validation record](../developer/notes/clearint-validation.md)
records target isolation, controller-state restoration and fault detection.

The [completion validation record](../developer/notes/interrupt-completion-validation.md)
records explicit EOI cases, actual MMIO counts and isolated fault detection.

The [CheckInt validation record](../developer/notes/checkint-validation.md)
records its host and real-ISR checks, public consumer linkage and fault
experiments.

Two kinds of test cover this document. QEMU suites run on the emulated RV32
machine (see [run_qemu.md](../developer/notes/run_qemu.md)). PC unit tests
compile the kernel sources for the development PC and run them on a fake
machine, without QEMU (see [testing.md](../developer/testing.md)).

- `DI()` and `EI()`: the `interrupt-state` QEMU suite
  (`test/suites/interrupt_state.c`) restores a saved MIE state, enabled and
  disabled, after each of the two MIE states just before `EI()`, and checks
  `EI(0)`. It checks that restoring a disabled state does not briefly take a
  pending software interrupt, and it runs nested `DI()`/`EI()` with interrupts
  initially on and off. The PC regression test is
  `test/host/test_interrupt_state.c`.
- External interrupts: the `interrupt` QEMU suite, with the UART and the RTC
  as sources. [The interrupt suite](../developer/notes/run_qemu.md#the-interrupt-suite)
  lists what it checks.
- What QEMU cannot be made to produce (a claim with no source, a source beyond
  the table) and the PLIC threshold are tested by the PC unit tests in
  `test/host/test_intctl.c`.
