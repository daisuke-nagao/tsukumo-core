# Subsystems

A subsystem is a set of functions that middleware registers under a subsystem
ID. `tk_def_ssy` defines one, `tk_ref_ssy` reads its priority and `tk_evt_ssy`
calls its event function.

## Support in the service profile

`TK_SUPPORT_SUBSYSTEM` and `TK_SUPPORT_SSYEVENT` are both false. The three APIs
are still declared and work as described here, outside the service profile.

The specification describes a subsystem as an extended supervisor call (SVC)
handler, which takes the requests of applications directly, together with a
break function and an event function. The kernel has no entry through which an
application could call an extended SVC handler, so it does not claim the
subsystem management functions. The specification ties `tk_evt_ssy` to both
`TK_SUPPORT_SUBSYSTEM` and `TK_SUPPORT_SSYEVENT`, and its own profile example
sets the two false together.

## IDs and priorities

- The kernel keeps the definitions in a static table of `CFN_MAX_SSYID` (16)
  entries, so it needs no initialization and `tk_def_ssy` never returns
  `E_NOMEM`.
- A subsystem ID is 1 to `CFN_MAX_SSYID`. The specification reserves 1 to 9 for
  μT-Kernel, which uses none, so they can be defined.
- A priority is 1 to `CFN_MAX_SSYPRI` (16), and a smaller number is a higher
  priority.

## Defining and reading a subsystem

`tk_def_ssy` keeps the priority and the addresses `svchdr`, `breakfn` and
`eventfn`. It checks none of the addresses, so a subsystem may have none. The
kernel has no extended SVC entry, so it never calls `svchdr` or `breakfn`. A
NULL packet removes the definition, and the ID can be defined again.

`tk_def_ssy` checks in this order:

1. The ID: `E_ID`.
2. For a packet, `ssyatr`: `E_RSATR`, as 0 is the only value.
3. For a packet, `ssypri`: `E_PAR`.
4. The context: `E_CTX` for an interrupt handler and before the first task. A
   call with interrupts disabled is allowed.
5. The state: `E_OBJ` for a defined ID, `E_NOEXS` when a NULL packet names an
   undefined one.

`tk_ref_ssy` checks in this order and writes nothing when it refuses:

1. The ID: `E_ID`.
2. A NULL packet: `E_PAR`.
3. The context: `E_CTX`, as for `tk_def_ssy`.
4. The state: `E_NOEXS` for an undefined ID.

## Calling event functions

`tk_evt_ssy` calls the event function `ER eventfn(INT evttyp, INT info)` in the
calling task, and returns the result of that function. A subsystem without an
event function is not an error. The function runs outside the kernel's critical
section with interrupts as the caller had them. It may call the kernel,
`tk_def_ssy` on its own subsystem included.

`tk_evt_ssy` checks in this order, and a refusal calls nothing:

1. The ID: `E_ID`. ID 0 names every subsystem.
2. The context: `E_CTX` for an interrupt handler, before the first task and
   while dispatch is disabled. A call with interrupts disabled is allowed.
3. For a nonzero ID, that the subsystem is defined: `E_NOEXS`.

### All subsystems (ssid 0)

With ssid 0 the kernel calls the event function of every defined subsystem:

- The order goes from the highest priority down for an odd `evttyp`, from the
  lowest up for an even one.
- The specification leaves the order of equal priorities open. The kernel calls
  the smaller ID first.
- The kernel reads the table again before each call. A subsystem that an earlier
  function removed is therefore not called, and one that a function removes and
  defines again with a lower place in the order is called a second time.
- An error from a function does not stop the calls, and `tk_evt_ssy` returns the
  first error in the order of the calls.
- With no subsystem defined it returns `E_OK`.

## Task exceptions in event functions

While a task is in an event function it is in the [quasi-task
portion](../interrupts.md#quasi-task-portion). `tk_ref_sys` adds `TSS_QTSK` to
`sysstat`, and the TCB field `qtskcnt` counts the calls of the task that have
not returned, so a call from inside a function nests.

A task exception raised for the task in that time, code 0 included, waits in
`pendtex`. When the outermost call returns and a code is pending, the kernel
asks for the dispatch trap:

- With interrupts enabled, the handler starts before `tk_evt_ssy` returns to its
  caller.
- With interrupts disabled, which includes a function that returns with them
  disabled, the handler starts when the caller enables them, as for
  `tk_end_tex`.

A handler that has started and not ended still holds back every code but 0.
`tk_end_tex(FALSE)` called in the function takes a waiting code in as it does
anywhere, because the caller asks for it. A task that becomes dormant while in a
function loses the count.

## Tests

| Test                        | What it covers                                                                                                                                                         |
| --------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `subsystem` QEMU suite      | The caller and `TSS_QTSK`, the order for ssid 0, and the handler of a code that the task raises on itself or that another task raises while it sleeps in the function. |
| PC tests                    | The order of the checks, the table and the dispatch request.                                                                                                           |
| `minimal-app-symbols` tests | An application that does not call these functions does not link the module.                                                                                            |
