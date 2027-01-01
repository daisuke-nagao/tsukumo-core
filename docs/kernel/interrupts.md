# Interrupts

How do `DI()` and `EI()` work, how do you write an external interrupt handler,
and which kernel calls may a handler make? This page answers these questions for
tsukumo-core, and also covers the interrupt stack and nested interrupts. For the
rules of each kernel call in each calling context, see
[Kernel behavior](behavior.md).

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
- Keep the handler short. Every handler shares one interrupt stack, of 2048
  bytes on `qemu-virt`, 4096 on `qemu-virt-rv64` and 5120 on `pico2w`.
- The Raspberry Pi Pico 2 W has a different interrupt controller, and some of
  these calls behave differently there (see [Interrupts on
  Xh3irq](#interrupts-on-xh3irq)).
- The kernel finds a stack overflow only afterwards, and only when it writes
  into the guard below the stack (see [Interrupt stack](#interrupt-stack)).
- A `TA_HLNG` handler may turn interrupts on and return with them on. The
  kernel turns them off when the handler returns.
- A `TA_ASM` handler must disable interrupts (clear `mstatus.MIE`) before it
  exits (see [assembly entry conventions](assembly-entry.md)).
- `CheckInt()` reports the pending bit of a source in the PLIC, the
  [interrupt controller](#external-interrupts), without claiming the source.
- `ClearInt()` discards one pending controller request for a selected source. On
  the Raspberry Pi Pico 2 W it cannot discard the request of a device.
- `SetCtrlIntLevel(level)` and `GetCtrlIntLevel()` set and read the mask level of
  the interrupt controller (see [The mask level](#the-mask-level)).
- `SetCpuIntLevel()`, `GetCpuIntLevel()` and `SetIntMode()` are unavailable.

## Disabling and restoring interrupts with DI and EI

`DI(intsts)` disables interrupts and saves the previous interrupt state in the
variable `intsts`. `EI(intsts)` puts back the state that `DI()` saved.
`isDI(intsts)` tells whether interrupts were already disabled when `DI()` saved
`intsts`.

On this kernel the interrupt state is `mstatus.MIE`, the machine-mode
interrupt-enable bit of the `mstatus` register. The specification describes these
macros in its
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
MIE state is when `EI()` runs.

- Pass `EI()` either the value that `DI()` saved or zero. `EI(0)` enables
  interrupts.
- The saved value is the token that `DI()` writes, and `isDI()` tests the saved
  MIE bit in it.
- `EI()` changes only `mstatus.MIE`. The other `mstatus` bits keep their values,
  and so does `mie`, the register that enables each kind of interrupt source.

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
entries for three interrupts:

- the timer interrupt;
- the external interrupt;
- the software interrupt that the kernel raises to switch tasks (software
  dispatch).

While the CPU is inside any of these traps, the kernel is in the ISR state
(ISR: interrupt service routine). `tkmc_isr_depth` counts the traps that are
running. The ISR state, which `tkmc_in_isr()` reports, holds while that count is
not 0.

## External interrupts

This section and the ones up to [Nested interrupts](#nested-interrupts) describe
the kernel on a board with a PLIC (platform-level interrupt controller), such as
the QEMU `virt` machine. For the Raspberry Pi Pico 2 W, see
[Interrupts on Xh3irq](#interrupts-on-xh3irq). The interrupt number of a source
is its PLIC source ID:

| Source                         | Interrupt number |
| ------------------------------ | ---------------- |
| virtio devices                 | 1 to 8           |
| UART                           | 10               |
| goldfish RTC (real-time clock) | 11               |

The kernel keeps a handler for each number from 1 to `CFN_MAX_INTNO - 1`.
`CFN_MAX_INTNO` is set in `include/sys/config.h` (32 at present). Number 0 does
not exist.

### Defining a handler and enabling its source

| Call                         | Behavior                                                                                            |
| ---------------------------- | --------------------------------------------------------------------------------------------------- |
| `tk_def_int(intno, pk_dint)` | Defines the handler of `intno`, replacing an earlier one. `pk_dint == NULL` cancels the definition. |
| `EnableInt(intno, level)`    | Sets the PLIC priority of the source to `level` (1 to 7) and enables it.                            |
| `DisableInt(intno)`          | Disables the source.                                                                                |
| `EndOfInt(intno)`            | Completes the newest matching active claim once, preserving its context until exit.                 |
| `ClearInt(intno)`            | Discards one pending request for the selected source and restores controller settings.              |
| `CheckInt(intno)`            | Returns whether the source's PLIC pending bit is set at the time of one pending-register read.      |

`TA_HLNG` selects a C function `void inthdr(UINT intno)`. `TA_ASM` selects
an assembly entry with the [assembly contract](assembly-entry.md).

`tk_def_int` returns these errors. It makes the `E_CTX` check first.

| Error     | When                                                                |
| --------- | ------------------------------------------------------------------- |
| `E_CTX`   | The call comes from an ISR or runs with interrupts disabled.        |
| `E_PAR`   | `intno` is 0 or beyond the table, or `pk_dint` has a NULL `inthdr`. |
| `E_RSATR` | `intatr` is anything other than exactly `TA_HLNG` or `TA_ASM`.      |

The specification says that a call from an ISR returns `E_CTX`, but does not say
this for a call with interrupts disabled. Because the `E_CTX` check comes first,
`tk_def_int(0, p)` with interrupts disabled returns `E_CTX`, not `E_PAR`.

`tk_def_int` never returns `E_NOMEM`, because the handler table is static.

`EnableInt` and `DisableInt` have no error return, and the specification does
not define a bad argument. In this kernel a bad `intno`, or a `level` outside
1 to 7, changes nothing.

### Querying a pending request

`CheckInt` returns `FALSE` without reading a register for `intno == 0` or
`intno >= CFN_MAX_INTNO`. For a valid source it reads its PLIC pending word
once.

The result is a snapshot of that bit: source enable, priority, threshold and
handler registration do not affect it. A claimed source normally has its pending
bit cleared, so `CheckInt` can return `FALSE` while its handler is running. The
call does not claim or complete the source and does not change interrupt state.

### Clearing a pending request

`ClearInt(UINT intno)` discards at most one pending request for the selected
PLIC source. It is available in tasks and handlers, including with interrupts
already disabled and without a current task. Invalid numbers, including 0 and
numbers at or above `CFN_MAX_INTNO`, return without MMIO (memory-mapped I/O).

The call works in this order:

1. It disables CPU interrupts.
2. It saves all context-0 source-enable words and disables every source. This
   covers all 96 PLIC source positions, including sources outside the kernel's
   handler table.
3. If the selected priority is 0, the priority temporarily becomes 1. Then only
   the selected source is enabled.
4. After isolation, it temporarily sets the threshold to 0.
5. A single claim read consumes the selected pending request, if present. The
   call completes a nonzero claim while its source is enabled.
6. It restores the priority and all enable words.
7. It restores the caller's threshold, which also refreshes QEMU notification
   state, as `EnableInt` does.
8. It restores the caller's MIE.

`mie` remains unchanged. Other sources keep their requests.
MIE remains off throughout the isolated claim and controller restoration.

The PLIC specification defines claim selection independently of threshold. The
tested QEMU build filters claims by threshold, which requires the temporary zero
value.

The call preserves all active handler contexts and their completion flags. This
includes the case where it clears a new request for a source whose earlier
handler has called `EndOfInt`. It does not complete an outstanding handler claim
or request dispatch. Later C and ASM exits retain their completion behavior.

The driver clears the device's interrupt cause. A device whose cause remains
asserted can request another interrupt after completion. This call can discard a
request that arrives before the one claim read. A later request can remain
pending. The function returns after that single attempt.

### How the kernel runs a handler

A handler runs in the ISR state, on the interrupt stack (see
[Interrupt stack](#interrupt-stack)), with interrupts disabled unless it turns
them on (see [Nested interrupts](#nested-interrupts)).

The kernel claims the source before it calls the handler. Completion lets the
PLIC accept a new request from that source. `EndOfInt` can complete the claim
during the handler. If the handler has not completed it explicitly, the normal C
or assembly exit completes it automatically.

- A handler must silence its device. Completion permits a new request from a
  source whose device condition is still asserted.
- A handler should be short and use little stack. The interrupt stack is 2048
  bytes on `qemu-virt`, 4096 on `qemu-virt-rv64` and 5120 on `pico2w`, shared by
  every function the trap calls, and nothing stops an overflow as it happens. The
  kernel can only find one afterwards (see [Overflow check](#overflow-check)).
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
handler's record. It issues EOI (end of interrupt, the PLIC completion write)
synchronously and marks that record completed.

- A repeated call stops at the same completed record.
- The call preserves the source's enabled/disabled state and restores the
  caller's MIE state.
- Valid numbers are `1 <= intno < CFN_MAX_INTNO`. An invalid number, an
  inactive source or an already-completed matching record causes no controller
  access.
- The operation is available in task and ISR contexts and requires no current
  task. A task with no active matching claim simply returns.

Complete the device's work before calling `EndOfInt`. EOI permits the gateway
to report another request, so a device that continues asserting its condition
can become pending again. To query a pending source, see
[Querying a pending request](#querying-a-pending-request).

The context stays linked with its original depth and threshold until its real
exit. C return, `tk_ret_int` and `TKMC_RET_INT_ASM` still restore threshold,
remove the context and restore the frame. Each retains its dispatch policy.
Their completion block runs only for a claim that needs EOI. The kernel also
handles a source disabled by its handler by briefly enabling it for EOI and
restoring its disabled state.

### Sources without a handler

The default handler switches off a source that has no handler: the kernel
completes it, clears its enable bit and does nothing else. If the source stayed
enabled, the device would raise it again at once for as long as it asserts it.

### EnableInt and a source that is already pending

The specification says `EnableInt` generates the interrupt of a source that is
already pending. In the tested QEMU build, setting the enable bit of an already
pending source does not raise it until the PLIC looks for a source again.
Writing the PLIC threshold makes it look, so `EnableInt` also writes the
threshold, with the value it already has.

## The mask level

`SetCtrlIntLevel(level)` lets through the sources whose priority is at least
`level` and holds back the others. A held back source stays pending and is
served when the level is lowered. `GetCtrlIntLevel()` returns the level now in
force.

| Level                                                   | Effect                         |
| ------------------------------------------------------- | ------------------------------ |
| `INTLEVEL_EI` (1)                                       | Lets every source through.     |
| `INTLEVEL_DI`, the highest priority of the board plus 1 | Lets none through.             |
| Outside that range                                      | Cut to the nearest of the two. |

- On a PLIC the level is the threshold plus 1: the PLIC lets through a priority
  above the threshold, and the call lets through a priority at the level or
  above. On [Xh3irq](#interrupts-on-xh3irq) the level is `PREEMPT` in
  `MEICONTEXT`, the lowest priority that gets in.
- `EnableInt(intno, level)` takes a priority on the same scale.
- The calls change no flag of the CPU, so `DI()` and `EI()` and the level are
  independent. They work in every context and return no error.
- The level is global. A task that sets it and then waits leaves it set for
  every other task until some task sets it again.

### The level in a handler

These rules are the same on both controllers:

- `GetCtrlIntLevel()` in a handler returns the priority of its source plus 1, or
  the level that was in force at the trap if that is higher.
- A level that a handler sets lasts until the handler returns. Then the level is
  again the one from before the interrupt.
- A handler can raise the level but not lower it below the priority of its own
  source: the call raises a lower level to that priority plus 1. Only a source
  of a higher priority nests in a handler, which keeps the nesting within the
  number of priorities that the interrupt stack is sized for (see
  [Nested interrupts](#nested-interrupts)).

On a PLIC:

- The kernel also never lowers the threshold on entry. A claim can return a
  source below a level that was raised just before the trap was taken, while the
  PLIC still asserted the interrupt. The handler then runs with the level in
  force.
- The floor is the priority that the source has when the call is made. A handler
  that lowers its own source's priority with `EnableInt()` therefore lowers the
  floor too, and the bound on the nesting no longer holds.

On Xh3irq:

- The floor is the level with which the handler was entered. `EnableInt()` in the
  handler does not change it.
- Without the floor, a handler that lowers the level could run inside itself.
  Xh3irq has no claim, so the source asks until its cause is cleared.

### Tests

| Test                      | Checks                                                                                                                                              |
| ------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------- |
| `test/host/test_intctl.c` | Every level against the threshold, the levels out of range, which sources get through at each level, the interrupt flag and the level of a handler. |
| `int-level` QEMU suite    | The level on the PLIC of the machine.                                                                                                               |

`test/host/test_xh3irq.c` and the `qemu-xh3irq` test check the same on the model
of Xh3irq. The two calls have not been verified on the board.

## Calls from a handler

An interrupt handler runs in what the specification calls the
task-independent portion: code that runs outside any task. The specification
lists a set of calls that must be callable there and makes the availability of
other calls implementation-dependent. Its
[System Calls](https://tron-forum.github.io/mtk3_spec_jp/system_calls.html#system_call_possible_from_task_independent_portion)
and [API Notation](https://tron-forum.github.io/mtk3_spec_jp/api_notation.html#api_notation_context)
sections describe this distinction. This kernel accepts the required calls it
implements and applies the policy below to the others.

### Result of each call

In the first `E_CTX` row, `tk_def_int` makes the `E_CTX` check first. The other
calls check their arguments first: see
[the wait calls](behavior.md#context-rules-for-wait-calls),
[the clock calls](behavior/system-time.md#errors-and-contexts) and
[the cyclic and alarm handler calls](behavior/timed-handlers.md).

| Result in a handler                                                            | Calls                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                     |
| ------------------------------------------------------------------------------ | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Allowed; required callable APIs                                                | `tk_sta_tsk`, `tk_rel_wai`, `tk_wup_tsk`, `tk_ref_tsk`, `tk_sus_tsk`, `tk_sig_sem`, `tk_set_flg`, `tk_sig_tev`, `tk_sta_cyc`, `tk_stp_cyc`, `tk_ref_cyc`, `tk_sta_alm`, `tk_stp_alm`, `tk_ref_alm`, `tk_get_tid`, `tk_ref_sys`, `tk_rot_rdq`                                                                                                                                                                                                                                                              |
| Allowed; implementation-dependent in the specification                         | `tk_cre_tsk`, `tk_cre_sem`, `tk_cre_flg`, `tk_cre_mbx`, `tk_del_sem`, `tk_del_flg`, `tk_del_mbx`, `tk_clr_flg`, `tk_snd_mbx`, `tk_ref_sem`, `tk_ref_flg`, `tk_ref_mbx`                                                                                                                                                                                                                                                                                                                                    |
| `E_CTX`, no change                                                             | `tk_slp_tsk`, `tk_dly_tsk`, `tk_wai_sem`, `tk_wai_flg`, `tk_rcv_mbx`, `tk_snd_mbf`, `tk_rcv_mbf`, `tk_loc_mtx`, `tk_wai_tev`, `tk_get_mpf`, `tk_get_mpl`, `tk_def_int`, `tk_set_utc`, `tk_get_utc`, `tk_set_tim`, `tk_get_tim`, `tk_get_otm`, `tk_cre_cyc`, `tk_del_cyc`, `tk_cre_alm`, `tk_del_alm`                                                                                                                                                                                                      |
| `E_CTX`, no change, after the checks in [the next table](#checks-before-e_ctx) | `tk_cre_mbf`, `tk_del_mbf`, `tk_ref_mbf`, `tk_cre_mtx`, `tk_del_mtx`, `tk_unl_mtx`, `tk_ref_mtx`, `tk_cre_mpf`, `tk_del_mpf`, `tk_rel_mpf`, `tk_ref_mpf`, `tk_cre_mpl`, `tk_del_mpl`, `tk_rel_mpl`, `tk_ref_mpl`, `tk_chg_pri`, `tk_del_tsk`, `tk_ter_tsk`, `tk_can_wup`, `tk_rsm_tsk`, `tk_frsm_tsk`, `tk_dis_wai`, `tk_ena_wai`, `tk_def_tex`, `tk_ena_tex`, `tk_dis_tex`, `tk_ref_tex`, `tk_ras_tex`, `tk_end_tex`, `tk_def_ssy`, `tk_ref_ssy`, `tk_evt_ssy`, `tk_ref_ver`, `tk_dis_dsp`, `tk_ena_dsp` |
| Stops the kernel                                                               | `tk_ext_tsk`, `tk_exd_tsk`                                                                                                                                                                                                                                                                                                                                                                                                                                                                                |

Some allowed calls act on the interrupted task or on the dispatch:

- With `tk_sus_tsk`, a handler may suspend the task it interrupted: the task
  stops, and the switch at the end of the handler goes to the next ready task
  (see [Tasks](behavior/tasks.md#cancelling-wake-up-requests-and-suspending-tasks)).
- With `tk_sig_tev`, a task that waits for the event ends its wait, and the
  switch to it is made when the handler ends. `TSK_SELF` is `E_ID` (see
  [Task events](behavior/task-events.md)).
- For `tk_get_tid`, `tk_ref_sys` and `tk_rot_rdq`, the running task is the task
  that the handler interrupted. `tk_ref_sys` reports `TSS_INDP` alone.
  `tk_rot_rdq` with `TPRI_RUN` rotates the priority of the interrupted task, and
  the switch is made when the handler ends (see
  [System state and dispatch](behavior/system-state.md)).

### Checks before E_CTX

The calls make these checks in the order shown, and then return `E_CTX`. The
specification marks the task-independent portion × for every call in this table.
From `tk_chg_pri` to `tk_end_tex` in the table, `E_CTX` comes before the call
looks for the task.

| Calls                                                                                                                                                                                                            | Checks before `E_CTX`                                                                                                                    |
| ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------- |
| `tk_cre_mbf`, `tk_del_mbf`, `tk_ref_mbf`, `tk_cre_mtx`, `tk_del_mtx`, `tk_unl_mtx`, `tk_ref_mtx`, `tk_cre_mpf`, `tk_del_mpf`, `tk_rel_mpf`, `tk_ref_mpf`, `tk_cre_mpl`, `tk_del_mpl`, `tk_rel_mpl`, `tk_ref_mpl` | Validation of the creation packet, the ID, the state packet or a NULL block address.                                                     |
| `tk_chg_pri`                                                                                                                                                                                                     | First, ID out of range or `TSK_SELF`: `E_ID`, as the text of the specification for this call says. Then, priority out of range: `E_PAR`. |
| `tk_del_tsk`, `tk_ter_tsk`                                                                                                                                                                                       | ID out of range or `TSK_SELF`: `E_ID`.                                                                                                   |
| `tk_can_wup`, `tk_rsm_tsk`, `tk_frsm_tsk`                                                                                                                                                                        | ID out of range or `TSK_SELF`: `E_ID`.                                                                                                   |
| `tk_dis_wai`, `tk_ena_wai`                                                                                                                                                                                       | First, ID out of range or `TSK_SELF`: `E_ID`. Then, for `tk_dis_wai` only, a `waitmask` with a bit that is no wait factor is `E_PAR`.    |
| `tk_def_tex`, `tk_ena_tex`, `tk_dis_tex`, `tk_ref_tex`, `tk_ras_tex`                                                                                                                                             | First, ID out of range or `TSK_SELF`: `E_ID`. Then, the `E_RSATR` and `E_PAR` checks of the packet or the code.                          |
| `tk_end_tex`                                                                                                                                                                                                     | None; it has no argument.                                                                                                                |
| `tk_def_ssy`                                                                                                                                                                                                     | First, ID out of range: `E_ID`. Then `ssyatr`: `E_RSATR`. Then `ssypri`: `E_PAR`.                                                        |
| `tk_ref_ssy`                                                                                                                                                                                                     | First, ID out of range: `E_ID`. Then, NULL packet: `E_PAR`.                                                                              |
| `tk_evt_ssy`                                                                                                                                                                                                     | ID out of range: `E_ID`.                                                                                                                 |
| `tk_ref_ver`                                                                                                                                                                                                     | NULL packet: `E_PAR`.                                                                                                                    |
| `tk_dis_dsp`, `tk_ena_dsp`                                                                                                                                                                                       | None.                                                                                                                                    |

- A task may make the message buffer, mutex and memory pool calls of this table
  with interrupts disabled.
- `tk_ref_ver`, `tk_dis_dsp` and `tk_ena_dsp` also write nothing.
- The task that the handler interrupted could be the target of `tk_ter_tsk` (see
  [Tasks](behavior/tasks.md#deleting-a-task-and-ending-another-task)).
- For the other rules, see [Tasks](behavior/tasks.md#disabling-waits-with-tk_dis_wai)
  (`tk_dis_wai`, `tk_ena_wai`) and [Task exceptions](behavior/task-exceptions.md).

### What is verified

- Single-level handler: every rule in the two tables above, except the rules
  listed under "PC tests only".
- Single-level handler only: `tk_def_int`, `tk_set_utc`,
  `tk_get_utc`, `tk_set_tim`, `tk_get_tim`, `tk_get_otm`, `tk_ext_tsk`,
  `tk_exd_tsk`, `tk_del_tsk`, `tk_ter_tsk`, `tk_sus_tsk`, `tk_rsm_tsk`,
  `tk_frsm_tsk`, `tk_sig_tev`, `tk_def_tex`, `tk_ena_tex`, `tk_dis_tex`,
  `tk_ref_tex`, `tk_ras_tex` and the cyclic and alarm handler calls.
- Inner handler of a nest of two levels (a `TA_HLNG` handler of an external
  interrupt that interrupts another one): `tk_sta_tsk`, `tk_rel_wai`,
  `tk_wup_tsk`, `tk_sig_sem`, `tk_set_flg`, the calls that are
  implementation-dependent in the specification, `tk_cre_mbf`, `tk_del_mbf`,
  `tk_ref_mbf`, and the waits `tk_slp_tsk`, `tk_dly_tsk`, `tk_wai_sem`,
  `tk_wai_flg`, `tk_rcv_mbx`, `tk_snd_mbf` and `tk_rcv_mbf`.
- Cyclic handler: the cyclic handler calls.
- Alarm handler, which the timer trap runs: the alarm handler calls,
  `tk_del_tsk`, `tk_ter_tsk`, `tk_sus_tsk`, `tk_rsm_tsk`, `tk_frsm_tsk`,
  `tk_sig_tev` and the five task exception calls (`tk_def_tex`, `tk_ena_tex`,
  `tk_dis_tex`, `tk_ref_tex`, `tk_ras_tex`).
- Alarm handler only, in the `system-state` suite: `tk_get_tid`, `tk_ref_ver`,
  `tk_ref_sys`, `tk_rot_rdq`, `tk_dis_dsp` and `tk_ena_dsp`. The timer trap runs
  the handler that calls `tk_get_tid` and `tk_ref_sys`. For the others,
  `tk_sta_alm` with an `almtim` of 0 calls the handler at once.
- PC tests only: `tk_ref_tsk`, `tk_chg_pri`, `tk_can_wup`, `tk_dis_wai`,
  `tk_ena_wai`, `tk_wai_tev`, `tk_end_tex`, the three subsystem calls, the five
  mutex calls, the ten memory pool calls, and the `E_ID` of `tk_del_tsk`,
  `tk_ter_tsk`, `tk_rsm_tsk` and `tk_frsm_tsk`.
- Not yet validated: calls from a handler nested more deeply, or from a `TA_ASM`
  handler. They need separate validation.

The inner handler of the nest runs the same check as the timer trap and must get
the same results. The check shows these points:

- `tk_sta_tsk`, `tk_rel_wai` and `tk_wup_tsk` each request a dispatch.
- The tasks they make ready do not run before the outermost handler returns, even
  when the inner handler has returned to the outer one.
- All of those tasks have run by the time the interrupted task resumes.

For `tk_cre_mbf`, `tk_del_mbf` and `tk_ref_mbf`, that check uses valid
arguments. The PC tests check that the packets and IDs are validated before
`E_CTX`.

### Quasi-task portion

A task is in the quasi-task portion while it runs one of these:

- the event function that `tk_evt_ssy` calls (see
  [Subsystems](behavior/subsystems.md))
- a function of a device driver, or the whole of a `tk_def_dev` that can wait
  or of a `tk_cls_dev` (see [Devices](behavior/devices.md))
- a trace hook of a system call (see
  [Debugger support](behavior/debugger-support.md))

The code runs in the calling task, so it follows the rules of the task portion,
and `tk_ref_sys` adds `TSS_QTSK` to `sysstat` while it runs.

## Interrupt stack

Each trap (software dispatch, timer and external interrupt) pushes its frame of
saved registers, 128 bytes on RV32 and 256 on RV64, on the stack of the task it
interrupted, then moves to the interrupt stack for its C code: the handler and
`schedule()`. A nested external interrupt is already on the interrupt stack,
so it pushes its frame there and stays.

A task stack therefore needs room for that frame and nothing more, however deep
a handler calls. There are these exceptions:

- The first call of a cyclic handler that `tk_cre_cyc` makes itself, with
  `TA_STA` and a phase of 0, runs on the stack of the calling task.
- The call of an alarm handler that `tk_sta_alm` makes with an `almtim` of 0
  runs on the stack of the calling task.
- A task that has a task exception handler also needs the room that starts the
  handler, below that frame (see
  [task stacks](behavior/tasks.md#task-stacks)).

The interrupt stack is the `.isr_stack` section of the board's `linker.ld`
(`boards/qemu-virt/linker.ld`), 2048 bytes on that board and 4096 on
`qemu-virt-rv64`, placed after the boot stack (`.stack`, the stack the kernel
starts on). Stacks grow down, so an overflow runs into the boot stack, which
nothing uses after boot, and not into the kernel's tables. The two stacks are
also separate because the fatal exception entry takes the boot stack anew.
`tkmc_start` runs on the boot stack with interrupts still off from reset. They
come on only as the first task starts, so no trap is taken there.

### Overflow check

RAM is flat and the kernel uses no PMP (the RISC-V physical memory protection
unit), so nothing stops an overflow as it happens. The kernel finds one
afterwards, with a guard: 16 bytes just below the interrupt stack and not part
of it, that an overflow writes first.

With the CMake option `TKERNEL_CHECK_ISR_STACK` (on by default), the start code
fills the guard with a fixed word. The outermost return checks it after the
handler has run, including when an assembly handler uses `TKMC_RET_INT_ASM`.

If a word has changed, the system stops through `tkmc_fatal_trap()`, as for a
fatal exception, on the boot stack taken anew. `tkmc_last_trap` then holds:

- the cause `TKMC_TRAP_ISR_STACK_OVERFLOW` (24, an exception code the RISC-V
  privileged specification leaves for custom use);
- the resume address of the frame the exit was about to resume;
- the guard's address.

The constants are in `kernel/asm/rv32/isr_guard.h`.

The check has limits:

- It finds an overflow only after the trap that caused it has run, so the
  memory below the guard, the boot stack, may already be overwritten.
- It finds only a write into the guard. A write that skips over it, for
  example a large local array, goes unseen.
- Inner trap exits defer the check until the outermost return.

Each checked exit runs 12 more instructions. The exit of `tk_ret_int` runs 4
more to read the interrupt depth, and checks the guard only at depth 0. To build
without the check, configure with `-DTKERNEL_CHECK_ISR_STACK=OFF`, on the
command line or in a `CMakeUserPresets.json` preset of your own (for example on
for Debug and off for Release).

### No memory protection

Because the kernel uses no PMP, nothing protects memory at run time. All code,
the kernel, the handlers and every task, runs in machine mode and can write and
execute all of RAM. `boards/qemu-virt/linker.ld` declares the one RAM
region `wxa` (writable, executable, allocated) and places code and data in it.

### Stack size and nesting

The interrupt stack held seven levels of the tested handlers in each of the
eight cross presets that the [deep nesting
record](../developer/notes/deep-interrupt-nesting-validation.md) names.

A trap that starts inside a handler pushes its saved registers (128 bytes on
RV32, 256 on RV64), an external-entry record (32 bytes on RV32, 48 on RV64) and
its own handler's frames on the same stack. The PLIC
has 7 priorities. A chain admitted only at strictly increasing priorities can
therefore reach seven levels. Handler call frames also consume this stack.

The deep nesting record gives the tested handlers' written high-water marks and
separate bounds on reserved stack space for each build configuration.

On the Pico 2 W the interrupt stack has 5120 bytes, because the 15 priorities of
Xh3irq can nest. It holds 15 levels of the tested handlers, which use at most
3484 bytes (see [Stack use on the Pico 2 W](#stack-use-on-the-pico-2-w)). The
other 1636 bytes are for handlers that need more: 96 bytes more in each of the
15 levels (109, rounded down to the 16 bytes in which the stack pointer moves).
A handler of a physical timer and a routine of `td_hok_svc()` need some of that
for the kernel functions that call them. If yours need more than that, make
`.isr_stack` larger in the linker script that you use
(`boards/pico2w/linker.ld`, or `linker_flash.ld` for a Flash image). The size
follows from the measured use, times 1.25 and rounded up to a multiple of 1024.
It has not been checked on the board.

### Measured stack use

The `interrupt` QEMU suite (`test/suites/interrupt.c`; QEMU suites are
described in
[Running the test suites on QEMU](../developer/notes/run-qemu.md)) measures the
most of the interrupt stack that its paths use, its high-water mark, and fails
above a limit. The counts below were measured in the `debug` build preset
(`CMakePresets.json`) using the instruction-count clock. On RV64 the suite allows
twice the limits of the table.

| Paths                                                                 | Observed bytes | Test fails above |
| --------------------------------------------------------------------- | -------------- | ---------------- |
| One level with external/timer work and a task switch                  | 212            | 768              |
| Two levels with high-level UART and RTC handlers                      | 468            | 1024             |
| ASM outer handler with a high-level inner handler                     | 484            | 1024             |
| High-level outer handler with a direct-return ASM inner handler       | 484            | 1024             |
| High-level outer handler with an ASM inner handler using `tk_ret_int` | 484            | 1024             |

The suite checks the limits but does not print the counts. Diagnostic-only
copies of the suite recorded them. They are observed counts, and interrupt
timing can affect them. The suite covers its tested paths, not the worst case
of a handler you write.

The `interrupt-depth-3` to `interrupt-depth-7` suites
(`test/suites/interrupt_depth.c`) nest three to seven levels by alternating
the two sources that the QEMU `virt` board lets software raise. They fail if:

- a level's stack pointer leaves the interrupt stack;
- the boot stack below it changes; or
- the high-water mark reaches the size of the interrupt stack.

The largest seven-level count is 1988 bytes in `debug` and `debug-lto`, and 1640
to 1768 bytes in the optimized presets. On RV64, where the interrupt stack has
4096 bytes, it is 3608 bytes in `debug-rv64` and 3160 in `release-lto-rv64`. The
[deep nesting record](../developer/notes/deep-interrupt-nesting-validation.md)
lists every depth and preset, and the limits of these figures.

These suites set no hook. While `td_hok_int()` has a hook set, each level with a
`TA_HLNG` handler also holds one more C frame of the kernel. That function calls
`enter()`, the handler and `leave()` one after the other, so the level needs its
frame and the largest use of the three, not their sum. A `TA_ASM` handler is not
hooked, so its level needs no more than without the hook. All of this counts
against the size of the interrupt stack.

#### Stack use on the Pico 2 W

The suite `test/pico2w-kernel/xh3irq_depth.c` nests 1 to 15 handlers, one for
each priority, and prints how many bytes of the interrupt stack each depth uses.
These are the counts for 7 and 15 levels on QEMU `virt` with a model of Xh3irq
(`qemu-xh3irq-depth`), built with Clang 20.1.7:

| Presets                                                              | Levels | C    | C with hooks | `TA_ASM`, `tk_ret_int` | `TA_ASM`, direct return | C and `TA_ASM` in turn |
| -------------------------------------------------------------------- | ------ | ---- | ------------ | ---------------------- | ----------------------- | ---------------------- |
| `debug`, `debug-lto`, `debug-const-off`, `debug-isr-stack-check-off` | 7      | 1360 | 1564         | 1456                   | 1456                    | 1408                   |
|                                                                      | 15     | 3024 | 3484         | 3248                   | 3248                    | 3136                   |
| `release`, `relwithdebinfo`                                          | 7      | 1208 | 1320         | 1320                   | 1320                    | 1256                   |
|                                                                      | 15     | 2744 | 2984         | 2984                   | 2984                    | 2856                   |
| `minsizerel`                                                         | 7      | 1100 | 1212         | 1212                   | 1212                    | 1148                   |
|                                                                      | 15     | 2508 | 2748         | 2748                   | 2748                    | 2620                   |
| `release-lto`                                                        | 7      | 992  | 1104         | 1008                   | 992                     | 992                    |
|                                                                      | 15     | 2272 | 2512         | 2288                   | 2272                    | 2272                   |
| `relwithdebinfo-lto`                                                 | 7      | 992  | 1104         | 1100                   | 1100                    | 1040                   |
|                                                                      | 15     | 2272 | 2512         | 2508                   | 2508                    | 2384                   |
| `minsizerel-lto`                                                     | 7      | 992  | 1104         | 1104                   | 1100                    | 1040                   |
|                                                                      | 15     | 2272 | 2512         | 2512                   | 2508                    | 2384                   |

- The handlers do only what the suite needs: they note the level, ask for the
  next interrupt and wait for it. The `TA_ASM` handlers do that in a C function.
  The hooks of `td_hok_int()` write one byte each.
- The model adds nothing to the counts, because it runs on a stack of its own.
- The timer interrupt is masked during each chain and is not in the counts.
- The suite fails if 15 levels use more than 80 % of the stack.
- The counts have not been measured on the board. `xh3irq-depth.uf2` prints them
  there.

## Nested interrupts

A handler may turn interrupts on with `EI()`. Only a source of a higher priority
can then interrupt the handler. A cyclic or alarm handler may not turn
interrupts on, because the timer trap that calls it is never nested.

Before the kernel calls a handler, it raises the PLIC threshold to the priority
of the source it serves, and it puts the threshold back after the handler
returns. The PLIC raises only a source whose priority is above the threshold, so
a source of the same or a lower priority waits until the handler returns.
Nesting is at most 7 deep, the number of priorities. With Xh3irq the hart keeps
the priority and nesting is at most 15 deep (see
[Interrupts on Xh3irq](#interrupts-on-xh3irq)).

### Exiting with interrupts on

A `TA_HLNG` handler may return with interrupts on, and needs no `DI()` before it
returns:

1. As soon as the handler returns, the kernel clears MIE.
2. It then puts back the PLIC threshold and completes the source, or with
   Xh3irq puts back the saved priorities of the hart. It unlinks the
   context and restores the trap frame with interrupts off, so no interrupt
   finds that work half done.
3. The code that resumes, the interrupted code or the task the exit switches to,
   runs with interrupts on, because `mret` restores MIE from `MPIE`.

A `TA_ASM` handler does not get this protection. It must disable MIE before
`tk_ret_int` or the direct-return macro, as the exit conditions in
[assembly entry conventions](assembly-entry.md) say.

### Timer and software interrupts

The timer and software interrupts do not nest. The kernel masks them (it clears
`MTIE` and `MSIE`, their enable bits in `mie`) from the entry of the outermost
external interrupt trap until its exit, whether the handler turns interrupts on
or not. A tick that falls due meanwhile is served once the handler has returned,
and the software interrupt that a task switch asks for never happens inside a
handler.

### Task switches and kernel calls

- Nested traps defer a requested task switch to the outermost exit. `TA_HLNG`
  and `tk_ret_int` service that request at the outermost external exit. A direct
  ASM exit leaves it to the subsequent software trap.
- `EnableInt`, `DisableInt` and every kernel call that disables interrupts for a
  moment put the interrupt flag back as they found it. So they are safe in a
  handler that has interrupts on.

## Interrupts that the kernel uses

[Physical timers](behavior/physical-timers.md) take interrupt numbers of the
board: 11 on `qemu-virt` and 4 to 7 on `pico2w`. `StartPhysicalTimer` defines the
interrupt handler of its timer. An application that starts a physical timer must
not define a handler for that number or change its enable state or level.

## Interrupt calls that are not provided

The kernel provides `EnableInt`, `DisableInt`, `CheckInt`, `ClearInt` and
`EndOfInt` under `TK_SUPPORT_INTCTRL`. `TK_HAS_ENAINTLEVEL` selects the
priority argument to `EnableInt`. `TK_SUPPORT_CTRLINTLEVEL` selects
`SetCtrlIntLevel` and `GetCtrlIntLevel`.

| Unavailable                        | Macro that is false      | Reason                                             |
| ---------------------------------- | ------------------------ | -------------------------------------------------- |
| `SetCpuIntLevel`, `GetCpuIntLevel` | `TK_SUPPORT_CPUINTLEVEL` | The CPU of the target has no interrupt mask level. |
| `SetIntMode`                       | `TK_SUPPORT_INTMODE`     | The PLIC has no interrupt mode to set.             |

## Boards without a PLIC

A board whose `tsukumo_board.h` does not define `TKM_BOARD_PLIC_BASE_ADDRESS`
has either Xh3irq, the interrupt controller of the Hazard3 core, or no interrupt
controller that the kernel supports. The timer interrupt, the software interrupt
that switches tasks, `DI()` and `EI()` work on every board.

This table shows which of the calls that need an interrupt controller each board
has:

| Calls                                         | `qemu-virt` (PLIC) | `pico2w` (Xh3irq) | No controller |
| --------------------------------------------- | ------------------ | ----------------- | ------------- |
| `tk_def_int` with `TA_HLNG`                   | Yes                | Yes               | No            |
| `tk_def_int` with `TA_ASM`                    | Yes                | Yes               | No            |
| `EnableInt`, `DisableInt`                     | Yes                | Yes               | No            |
| `tk_ret_int`, `TKMC_RET_INT_ASM`              | Yes                | Yes               | No            |
| `CheckInt`, `ClearInt`, `EndOfInt`            | Yes                | Yes               | No            |
| `SetCtrlIntLevel`, `GetCtrlIntLevel`          | Yes                | Yes               | No            |
| `td_hok_int`                                  | Yes                | Yes               | `E_NOSPT`     |
| The five physical timer calls                 | Yes                | Yes               | No            |

On a board without an interrupt controller:

- `TK_SUPPORT_INTCTRL`, `TK_HAS_ENAINTLEVEL` and `TK_SUPPORT_CTRLINTLEVEL` are
  false. They are true on the other boards.
- A call with "No" in the table is declared but not defined, so an application
  that uses it does not link. For `tk_ret_int` the linker names
  `tkmc_ret_int_from_sp` as the undefined symbol. The assembly macro
  `TKMC_RET_INT_ASM` is not defined.
- `TK_SUPPORT_ASM` stays true, because `TA_ASM` tasks, cyclic handlers and alarm
  handlers work. It does not say that `tk_ret_int` or `TA_ASM` interrupt
  handlers are available, and no other macro does: see the table above.
- `INTLEVEL_EI` and `INTLEVEL_DI` are not defined.
- The kernel never enables the machine external interrupt.
- `CFN_MAX_INTNO` is defined, with the default of 32. It does not say that an
  interrupt number can be used.
- `td_hok_int` returns `E_NOSPT`, because no interrupt handler can be defined.
- With the default `off_pow()`, `tk_set_pow(TPW_DOSUSPEND)` does not return
  unless a dispatch request is already pending, because no enabled interrupt is
  left to end the suspend. The same is true of the suspend of `tk_sus_dev`,
  which makes that call. A board that suspends needs its own `off_pow()` (see
  [Suspend](behavior/cache-and-power.md#suspend)).

An application for the Pico 2 W that makes none of the calls with "Yes" in its
column does not link the interrupt management. The external interrupt then stays
disabled, and the last point applies to it too.

### Interrupts on Xh3irq

The PC unit tests and a suite on QEMU check the kernel against a model of the
controller that follows section 3.8.6.1 of the RP2350 datasheet. On QEMU the
kernel really enters and leaves the handlers. An earlier suite, from
before handlers could nest, has also passed on the board, in a MinSizeRel build,
with IRQ 0 and the spare IRQ 51 as the sources (see [Running the kernel on the
Raspberry Pi Pico 2 W](../developer/notes/pico2w-bringup.md#result-on-the-board)).
That a source of a higher level is served first and that it nests in a handler
are checked only on the model, not yet on the board. No automatic test runs the
suite on the board.

The interrupt number is the IRQ number of the RP2350:

| Interrupt number | Source                                                                                                     |
| ---------------- | ---------------------------------------------------------------------------------------------------------- |
| 0 to 45          | The IRQs of the peripherals. Number 0 exists: it is `TIMER0_IRQ_0`.                                        |
| 46 to 51         | The spare IRQs. No peripheral raises them, only a write to the force array (`MEIFA`). The calls take them. |
| 52 and above     | Do not exist. `tk_def_int` returns `E_PAR`. `CheckInt` returns `FALSE`. The other calls do nothing.        |

- `CFN_MAX_INTNO` is 52 by default on this board. An application can lower it,
  and a value above 52 is a compile error. Below 8 it leaves no
  [physical timers](behavior/physical-timers.md#settings) by default.
- The `level` of `EnableInt` is the Xh3irq priority, 1 to 15. 1 is the lowest.
  Any other level changes nothing. Of the pending sources, the one of the
  highest priority is served first, and of equal priorities the lowest number.
- A `TA_ASM` handler leaves through `tk_ret_int` or `TKMC_RET_INT_ASM`, as on a
  PLIC (see [assembly entry conventions](assembly-entry.md)). Neither has been
  verified on the board.

Xh3irq has no claim and no completion:

- A request stays up until its cause is gone. The handler must clear the cause
  in the device. A handler that leaves this to a task calls `DisableInt` on its
  source, and the task calls `EnableInt` after it has cleared the cause.
  Otherwise the interrupt comes again as soon as the handler returns.
- Read the device's register back after the write that clears the cause. If the
  handler returned before the write arrived, the interrupt would come again.
- `EnableInt` on a source whose request is up takes the interrupt.
- The kernel switches off a source that has no handler, as on a PLIC. After the
  handler is defined, the source needs `EnableInt` again.
- When a trap finds that the request has gone, no handler runs.

The calls on a request differ from those on a PLIC. They work in tasks and in
handlers, and with interrupts disabled:

| Call              | On Xh3irq                                                                                               |
| ----------------- | ------------------------------------------------------------------------------------------------------- |
| `CheckInt(intno)` | Returns whether the source asks for an interrupt now (`MEIPA`), also while it is disabled.              |
| `ClearInt(intno)` | Takes back a request that software made with the force array (`MEIFA`). A device's request stays.       |
| `EndOfInt(intno)` | Does nothing, whatever the number. It lets a handler written for a PLIC link and run.                   |

- In a handler `CheckInt` is `TRUE` for a device until its cause is cleared. On a
  PLIC it can be `FALSE` there, because the kernel has claimed the source. For a
  request made with `MEIFA` before the handler started it is `FALSE`: the kernel
  took that request back when it read which source to serve. If a device asks
  with the same number at the same time, `CheckInt` stays `TRUE` until its cause
  is cleared.
- To drop the request of a device that came while its source was disabled, clear
  the cause in the device. Xh3irq keeps no copy of the request, so `ClearInt` has
  nothing to clear there.
- `EndOfInt` has nothing to tell the controller. A handler that relies on it to
  let the next request of its source in before it returns has to return first,
  because its own level cannot interrupt it (see below).

A handler may turn interrupts on with `EI()`. Only a source of a higher level can
then interrupt it, up to 15 deep. A source of the same or a lower level waits
until the handler returns, and the kernel
[masks the timer and software interrupts](#timer-and-software-interrupts) as on a
PLIC.

- The hart does the work of the PLIC threshold: `PREEMPT` in `MEICONTEXT` is the
  lowest priority that gets in. While a handler runs it is one above the priority
  of its source. When the handler returns, it is as before the interrupt.
- `SetCtrlIntLevel()` changes the same field (see
  [The mask level](#the-mask-level)). `INTLEVEL_DI` is 16 on this board, one
  above the highest level.
- If a source of a higher level asks after the trap and before the kernel has
  read which source to serve, the kernel serves the higher one first, at its
  level.
- Do not raise the `level` of a source with `EnableInt` while its handler runs,
  neither in that handler nor in one that interrupts it. If the source asks
  again, its handler would run a second time inside the first. The kernel does
  not check this.

### When a profile macro may become true

Support for another interrupt controller can arrive in steps. A macro becomes
true for a board only when every call that it covers works there:

| Macro                     | Condition                                                                                         |
| ------------------------- | ------------------------------------------------------------------------------------------------- |
| `TK_SUPPORT_INTCTRL`      | `EnableInt`, `DisableInt`, `CheckInt`, `ClearInt` and `EndOfInt` all work.                        |
| `TK_HAS_ENAINTLEVEL`      | `TK_SUPPORT_INTCTRL` is true, and the level given to `EnableInt` sets the priority of the source. |
| `TK_SUPPORT_CTRLINTLEVEL` | `SetCtrlIntLevel` and `GetCtrlIntLevel` work, and `INTLEVEL_EI` and `INTLEVEL_DI` are defined.    |

Until then the macro stays false, and the table of calls per board says which
calls already work. No macro announces `tk_def_int`.

## How the interrupt behavior is tested

Two kinds of test check these rules. QEMU suites run on the emulated RV32
and RV64 machines (see [Running the test suites on QEMU](../developer/notes/run-qemu.md)).
PC unit tests compile the kernel sources for the development PC and run them on a
fake machine, without QEMU (see
[Building and running the tests](../developer/testing.md)).

| Test                                                                 | Checks                                                                                                                                                     |
| -------------------------------------------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `interrupt-state` QEMU suite (`test/suites/interrupt_state.c`)       | `DI()` and `EI()`; see the list below.                                                                                                                     |
| `test/host/test_interrupt_state.c`                                   | The PC regression test for `DI()` and `EI()`.                                                                                                              |
| `interrupt` QEMU suite                                               | External interrupts, with the UART and the RTC as sources. [The interrupt suite](../developer/notes/run-qemu.md#the-interrupt-suite) lists what it checks. |
| `test/host/test_intctl.c` (PC unit tests)                            | What QEMU cannot be made to produce (a claim with no source, a source beyond the table) and the PLIC threshold.                                            |
| `test/host/test_xh3irq.c` (PC unit tests)                            | [Interrupts on Xh3irq](#interrupts-on-xh3irq), on a model of the controller.                                                                               |
| `test/pico2w-kernel/xh3irq.c` (on QEMU as `qemu-xh3irq`)             | The same with the trap entry, the return and the task switch, on that model.                                                                               |
| `test/pico2w-kernel/xh3irq_depth.c` (on QEMU as `qemu-xh3irq-depth`) | 1 to 15 nested handlers and how much of the interrupt stack they use.                                                                                      |

The `interrupt-state` suite:

- restores a saved MIE state, enabled and disabled, after each of the two MIE
  states just before `EI()`;
- checks `EI(0)`;
- checks that restoring a disabled state does not briefly take a pending software
  interrupt;
- runs nested `DI()`/`EI()` with interrupts initially on and off.

These records give further validation results:

| Record                                                                                | Covers                                                                   |
| ------------------------------------------------------------------------------------- | ------------------------------------------------------------------------ |
| [ClearInt validation record](../developer/notes/clearint-validation.md)               | Target isolation, controller-state restoration and fault detection.      |
| [Completion validation record](../developer/notes/interrupt-completion-validation.md) | Explicit EOI cases, actual MMIO counts and isolated fault detection.     |
| [CheckInt validation record](../developer/notes/checkint-validation.md)               | Host and real-ISR checks, public consumer linkage and fault experiments. |
