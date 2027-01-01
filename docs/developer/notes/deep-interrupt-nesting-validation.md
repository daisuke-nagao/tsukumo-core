# Deep interrupt nesting validation

How much of the interrupt stack did the tested handlers use when external
interrupts were nested three to seven levels deep on QEMU `virt`, and what was
each level checked for? The [interrupt
guide](../../kernel/interrupts.md#stack-size-and-nesting) notes that external
interrupts can nest as deep as the PLIC has priorities, all on the 2048-byte
interrupt stack. The highest use measured was 1988 bytes, at seven levels in the
`debug` and `debug-lto` presets.

## Scope

This page is about RV32, except the section [RV64](#rv64).

The tests cover a single hart on QEMU `virt`, PLIC context 0, priorities 1
to 7, the 32-byte external-entry record and the 2048-byte interrupt stack.

Level k of a chain is served at priority k, so seven levels is the deepest chain
whose priorities rise by one per level. Level 1 is the outermost level. On this
page, the level above level k is level k-1, which level k interrupted, and the
child of level k is level k+1.

A chain of exactly `NEST_DEPTH` levels was built for each depth from 3 to 7. One
more case at each depth builds a chain of two levels whose inner handler makes
the system calls of `test/isr_probes.h` (see [the case with handler
probes](#the-case-with-handler-probes)).

The results apply to the handlers in `test/suites/interrupt_depth.c`. They do
not guarantee the stack use of an arbitrary handler, or of any handler after
a compiler or option change. These are outside this record:

- real hardware;
- more than one hart or PLIC context;
- handlers that lower the threshold through MMIO;
- the nested-ISR behavior of every service call;
- stack use outside the measured interrupted-task window.

## Reproducing

Build a preset and run the depth suites with CTest:

```sh
cmake --preset debug
cmake --build --preset debug
ctest --test-dir build/debug -R interrupt-depth --output-on-failure
```

Each depth registers three tests:

- `qemu-interrupt-depth-N` runs on the instruction-count clock;
- `qemu-interrupt-depth-N-hostclock` runs on the host clock;
- `qemu-interrupt-depth-N-trace` checks the PLIC completion order.

To see the stack figures, run one ELF directly. [Guest clock and host-clock
runs](../testing.md#guest-clock-and-host-clock-runs) gives the QEMU command
lines. To measure stack use, a case first fills ("paints") the unused stack with
a pattern and later looks for the words that changed; see [Stack
measurement](#stack-measurement). Each case prints this line before its result:

```text
STACK used=<hex> task_frame_bytes=<hex> task_painted_used=<hex> task_frame_used=<hex> task_bound_used=<hex> task_bound_left=<hex> task_mie=<hex>,... level_sp=<hex>,... ctx_sp=<hex>,...
```

- `used` is the high-water mark of the interrupt stack.
- `level_sp` gives, for each level of the case's chain, the distance from the
  top of the interrupt stack to the level's stack pointer.
- `ctx_sp` gives the distance from the interrupt-stack top to each context
  record. The calculation in [Reserved stack space](#reserved-stack-space)
  starts from these distances.
- `task_frame_bytes` is the distance from the task SP sampled during paint
  preparation to the outermost trap frame.
- `task_painted_used` is a conservative task-stack bound from the painted
  prefix. `task_frame_used` includes the complete outer-frame reservation.
  `task_bound_used` takes the larger value and `task_bound_left` is its
  remaining space in the 2048-byte case-task stack.
- `task_mie` records the interrupt-source mask at chain entry, before and
  after paint preparation, and after the chain.

## How the chain is raised

QEMU `virt` has two interrupt sources that software can raise: the UART's
transmitter-empty interrupt (source 10) and the goldfish RTC alarm (source 11).
The chain alternates them, with source 10 on odd levels and source 11 on even
levels.

Each level runs these steps:

1. It quiets its own device, so that no source is raised again while the
   chain unwinds.
2. From level 2 on, it completes with `EndOfInt` the claim that the level
   above it holds on the source it is about to reuse.
3. It raises that source's priority to k+1 with `EnableInt`.
4. It turns interrupts on with `EI(0)`.
5. It raises the device from an assembly wait. The wait fills every free
   register with a pattern and checks the patterns after the child returns.

The deepest level starts nothing.

Handler kind is fixed per source, because `tk_def_int` cannot be called from
an ISR. Each depth runs ten cases:

| Case                                                                     | Odd levels         | Even levels        | Outermost exit                              |
| ------------------------------------------------------------------------ | ------------------ | ------------------ | ------------------------------------------- |
| `nested_interrupt_c_handlers_nest_to_full_depth`                         | C                  | C                  | C return                                    |
| `nested_interrupt_asm_handlers_with_tk_ret_int_outside`                  | ASM                | ASM                | `tk_ret_int`; even levels return directly   |
| `nested_interrupt_asm_handlers_with_direct_return_outside`               | ASM                | ASM                | direct return; even levels use `tk_ret_int` |
| `nested_interrupt_c_odd_asm_even_levels_with_tk_ret_int`                 | C                  | ASM (`tk_ret_int`) | C return                                    |
| `nested_interrupt_c_odd_asm_even_levels_with_direct_return`              | C                  | ASM (direct)       | C return                                    |
| `nested_interrupt_asm_odd_c_even_levels_with_tk_ret_int`                 | ASM (`tk_ret_int`) | C                  | `tk_ret_int`                                |
| `nested_interrupt_asm_odd_c_even_levels_with_direct_return`              | ASM (direct)       | C                  | direct return                               |
| `nested_interrupt_c_handler_calls_match_single_level_and_defer_dispatch` | C                  | C                  | C return; two levels only                   |
| `nested_interrupt_same_priority_request_waits_for_deepest_level`         | C                  | C                  | C return                                    |
| `nested_interrupt_lower_priority_request_waits_for_whole_chain`          | C                  | C                  | C return                                    |

The last two cases test requests that must wait:

1. The deepest level marks the next entry as a late request.
2. It completes the claim of the level above it, which opens that source's
   gateway.
3. It raises the source at priority `NEST_DEPTH` or 1 and checks with
   `CheckInt` that the request is pending.
4. It waits with interrupts on. During this wait, the handler of the late
   request must not run.

The same-priority request is taken at depth `NEST_DEPTH` inside the level
above, after the deepest level returns. The lower-priority request is taken
after the outermost exit.

### The case with handler probes

`nested_interrupt_c_handler_calls_match_single_level_and_defer_dispatch`
builds a chain of two levels at every depth. Its inner handler runs the calls
of `test/isr_probes.h`, which `task-context-isr` runs from the timer trap, and
must get the same results
(see [Calls from a handler](../../kernel/interrupts.md#calls-from-a-handler)).
The case also checks that no task those calls make ready has run when the
inner handler returns to the outer one, and that all of them have run when
the case gets back from the chain. Its `STACK` line lists two levels. It uses at
most 796 bytes of the interrupt stack, in `debug`, at every depth.

## What each case checks

Handlers record into per-level arrays and print nothing. The case checks the
records after it has put the devices, sources and handlers back.

- **Order.** Level k enters k-th and leaves (2·N+1−k)-th of the chain's 2·N
  entries and exits, where N is the depth of the chain.
- **Kernel state at entry:**
  - the depth;
  - the source and depth in the active context record;
  - the record's link to the level above;
  - the record's place on the interrupt stack and its 16-byte alignment;
  - the threshold, which must equal k;
  - MIE off, with the timer and software bits of `mie` off;
  - the stack pointer, inside the interrupt stack and 16-byte aligned.

  The outermost trap frame must lie just below the task's stack pointer.
- **After the child returns:**
  - the threshold is k again;
  - interrupts are still on;
  - the full `mie` mask matches the value at entry;
  - the stack pointer is unchanged;
  - no patterned register changed.

  A trap that returned to the wrong place would fail the register check or
  the per-level exit order.
- **After the chain:**
  - the threshold is 0, the depth is 0 and no context record is active;
  - `mie` is as it was before;
  - the interrupted task kept its registers.
- **Dispatch.** Every case checks deferred dispatch; there is no separate
  case for it. Two tasks that outrank the case wait on a semaphore, one count
  each. The middle level's signal makes the first task ready, and the deepest
  level's signal makes the second ready. Both requests must wait for the
  outermost exit, and each task must run once, after that exit:
  - after a C or `tk_ret_int` outer exit, from the external trap, with exactly
    one task switch in that trap;
  - after a direct outer return, from the software trap that follows, with
    none in the external trap.
- **Completion.** Each depth's trace test records the writes to the PLIC
  claim/complete register, which are the completions.
  `test/check_interrupt_completion.py` compares them per case, in order,
  against the expected list:
  - a plain chain completes the claims of levels 1 to N−2 from `EndOfInt`,
    then the deepest claim, then the claim of level N−1;
  - the late-request cases add one completion.

  A write outside a case, an extra write and a missing write each fail the
  check.

Only a level that calls `EndOfInt` while two records of the same source are
active can show which record it completes. `EndOfInt` searches from the
newest record, so it finds the open claim before the older record, which is
already complete. A wrong choice of the older record leaves the open claim
pending, so the next request on that source never arrives.

In a plain chain, level 4 is the first level that calls `EndOfInt` with two such
records active, so depth 5 is the shallowest plain chain that exposes the
choice. In the late-request cases, the deepest level makes that call itself from
depth 4 on. No case at depth 3 can expose the choice.

## Stack measurement

Before each case, the whole interrupt stack and the 1024-byte boot stack below
it are painted. The boot stack is unused after the first task starts; only the
fatal exception entry takes it again.

A case fails if any of these holds:

- a level's stack pointer falls outside the interrupt stack;
- any boot-stack word changed;
- the painted high-water mark reaches 2048 bytes (4096 on RV64).

The scan of the painted words finds only writes. The painted boot stack detects
writes below the interrupt stack. Each level also checks its stack pointer at
entry, before it raises its child and after the child returns. A frame can
reserve space without writing its lowest slots, so a separate calculation covers
that space (see [Reserved stack space](#reserved-stack-space)).

The high-water mark includes any timer trap taken between the paint and the
chain. The test code of the suite (the fixture) also records how much of the
task stack is used across the interrupted wait, the trap return and the deferred
dispatch. An assembly leaf function paints only the unused part of the task
stack, with MIE disabled. It allocates no frame and leaves the caller's live
frames intact. The bottom word of the task stack is a canary, and the 256 bytes
below the stack pointer at that moment stay unpainted.

The case-task bounds come from the runner's 512-word allocation contract.
`initial_sp` points at the initial saved-register frame, 128 bytes below the
allocation top. The measurement adds that frame before computing the bottom.
Without that step, the painting would start 128 bytes below the allocation and
could overwrite the adjacent runner stack. The record of the task-stack figures
starts zeroed. If the preparation fails, the case raises no interrupt, runs the
same cleanup as the other cases and prints defined values.

If no painted word changed, the scan stops at the top of the painted part. The
count then includes the unpainted gap, so it is an upper bound. The outer trap
frame gives an independent bound on reserved space. All task metrics are
collected before reporting and assertions, after the interrupted task resumes
from dispatch.

### Reserved stack space

The bounds were calculated from the disassembly of the final ELFs, for all five
depths in eight cross presets. The call chain of the case with handler probes is
not part of the calculation. No CTest repeats it. Starting at each
recorded `ctx_sp`, add the largest fixed stack-frame chain among handler
execution, prepare, finish and `tk_ret_int`. The outermost schedule wrapper
is included too. The recorded context bases already include suspended
handlers, their register waits and nested trap frames. The ASM entry and
direct-return macro add no further frame.

Frame sizes come from each reachable function's stack adjustments. Branches
and tail calls are conservatively combined. The only calls through registers on
these paths go to the routines of the service call hook and the dispatch hook.
The fixture sets no hook, so they are left out. Fatal paths (an invalid context
or a stack overflow) and restoring SP to an existing saved frame are outside the
normal return budget.

The call from `tkmc_sem_serve_waiters` completes a waiter with `E_OK`.
`tkmc_complete_wait` serves the semaphore waiters again only for `E_TMOUT` or
`E_RLWAI`, so the calculation leaves out the call from `tkmc_complete_wait` back
to `tkmc_sem_serve_waiters`. Both woken tasks must observe `E_OK`. Timer and
software interrupts stay masked during external nesting. These conditions limit
the calculation to the exercised call paths.

For example, the deepest context in `debug` begins 1760 bytes below the top. Its
largest call chain adds 240 bytes, giving a reservation bound of 2000 and 48
bytes left. That chain consists of the 64-byte handler, `wake_the_task` (16),
the body of `tk_sig_sem` (32), semaphore serving (32), wait completion (48),
list append (16) and list insertion (32). The written high-water is 1988 bytes.

To inspect the same frames, build the corresponding preset and use its ELF:

```sh
llvm-objdump -d --no-show-raw-insn build/debug/test/tsukumo-core-test-interrupt-depth-7.elf
```

Trace the fixed frames below each context base through `level_handler` or
`depth_asm_callback`, `tkmc_prepare_external_interrupt`,
`tkmc_finish_external_interrupt`, `tkmc_ret_int_from_sp` and `__wrap_schedule`.
Check the source condition on each excluded error or timeout edge. Repeat
after compiler, build-option or handler changes.

## Environment and results

The figures and the fault table below cover the nine cases other than the case
with handler probes. The faults were injected in a separate run with Clang
21.1.8 and a QEMU 9.2.50 development build.

The figures were measured with clang 20.1.7 and QEMU 11.1.0 (`rv32imac`,
`ilp32`) on the instruction-count clock. All depth suites passed in each of the
eight presets of the table.

The table gives the interrupt-stack high-water mark in bytes. A single value
means all nine cases matched. A range spans the per-case values that each case's
`STACK` line printed.

| Preset                              | Depth 3    | Depth 4    | Depth 5      | Depth 6      | Depth 7      | Least left at depth 7 |
| ----------------------------------- | ---------- | ---------- | ------------ | ------------ | ------------ | --------------------- |
| `debug`, `debug-lto`                | 836        | 1124       | 1412         | 1700         | 1988         | 60                    |
| `release`, `relwithdebinfo`         | 632        | 888        | 1144         | 1400         | 1656         | 392                   |
| `release-lto`, `relwithdebinfo-lto` | 616        | 872        | 1128         | 1384         | 1640         | 408                   |
| `minsizerel`                        | 632 to 680 | 888 to 952 | 1144 to 1224 | 1400 to 1496 | 1656 to 1768 | 280                   |
| `minsizerel-lto`                    | 620        | 876        | 1132         | 1388         | 1644         | 404                   |

In `minsizerel` at depth 7, the two all-ASM cases use 1768 bytes, the ASM-odd
mixed cases 1720 and the C-odd ones 1704. The C-only case and the late-request
cases use 1656.

Each level adds 288 bytes in `debug` and `debug-lto`, 256 to 272 bytes in
`minsizerel` depending on the case, and 256 bytes in the other optimized
presets:

- the 128-byte trap frame;
- the 32-byte entry record;
- one handler frame;
- the 64-byte frame of the register-checking wait.

The reserved-stack bounds across all nine cases are below. They include
unwritten frame slots and use the conditions in the reservation method.

| Preset                                             | Depth 3 | Depth 4 | Depth 5 | Depth 6 | Depth 7 | Least reserved space left at depth 7 |
| -------------------------------------------------- | ------- | ------- | ------- | ------- | ------- | ------------------------------------ |
| `debug`, `debug-lto`                               | 848     | 1136    | 1424    | 1712    | 2000    | 48                                   |
| `release`, `relwithdebinfo` and their `-lto` twins | 640     | 896     | 1152    | 1408    | 1664    | 384                                  |
| `minsizerel`                                       | 688     | 960     | 1232    | 1504    | 1776    | 272                                  |
| `minsizerel-lto`                                   | 640     | 896     | 1152    | 1408    | 1664    | 384                                  |

The task-stack bounds include all depths and the nine cases.

| Preset                                             | Painted bound | Outermost frame bound | Least space left |
| -------------------------------------------------- | ------------- | --------------------- | ---------------- |
| `debug`                                            | 752 to 768    | 656 to 672            | 1280             |
| `debug-lto`                                        | 672           | 576                   | 1376             |
| `release`, `relwithdebinfo` and their `-lto` twins | 592           | 528                   | 1456             |
| `minsizerel`, `minsizerel-lto`                     | 576 to 608    | 512 to 544            | 1440             |

`task_frame_bytes` is 160 bytes in `debug` and `debug-lto` and 192 bytes in the
optimized presets. It is measured from the paint-preparation SP. The total task
bounds above include the caller's already-live frames as well.

The fixture keeps one C handler frame on each level, including ASM callbacks.
The measured margin belongs to this fixture. Additional handler frames
require a new reservation calculation.

### RV64

`debug-rv64` and `release-lto-rv64` run the same suites on the board
`boards/qemu-virt-rv64`, whose interrupt stack has 4096 bytes and whose boot
stack has 2048. The record of an external entry has 48 bytes there and the trap
frame 256. The figures were measured with the same tools (`rv64imac`, `lp64`) on
the instruction-count clock, and the host-clock runs gave the same. The table
gives the largest high-water mark of all cases in bytes.

| Preset             | Depth 3 | Depth 4 | Depth 5 | Depth 6 | Depth 7 | Least left at depth 7 |
| ------------------ | ------- | ------- | ------- | ------- | ------- | --------------------- |
| `debug-rv64`       | 1496    | 2024    | 2552    | 3080    | 3608    | 488                   |
| `release-lto-rv64` | 1176    | 1672    | 2168    | 2664    | 3160    | 936                   |

Each level adds 528 bytes in `debug-rv64` and 496 in `release-lto-rv64`. The
reserved stack space was not calculated for RV64.

## Fault detection

Each fault was introduced in its own copy of the source and build trees. Each
one failed the cases named below through the check described, not through a
build failure or a runner timeout. All cases passed again after each fault was
reverted.

| Fault                                                            | Where                             | What detected it                                                                                                                                                              |
| ---------------------------------------------------------------- | --------------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `EndOfInt` completes the oldest matching record                  | `kernel/intctl_plic.h`            | Depth 5: all nine cases fail because level 5 never arrives (bounded wait). Depth 3 does not exercise the repeated-record choice.                                              |
| C and `tk_ret_int` exits restore threshold 0                     | `kernel/intctl_plic.h`            | Depth 3: all nine cases fail on the threshold after the child returned.                                                                                                       |
| Direct ASM return restores threshold 0                           | `include/tk/asm/rv32/interrupt.h` | Depth 3: exactly the four cases that have a direct-return child fail on the threshold after the child returned.                                                               |
| A non-inlined deepest-level helper writes a 512-byte local array | test fixture                      | Depth 7 `debug`: all nine cases fail on the boot-stack check. They also print `used=00000800` (2048 bytes), so the limit is reached too. The boot-stack assertion runs first. |
| A boot-stack word is overwritten                                 | test fixture                      | Depth 3: all nine cases fail on the boot-stack check.                                                                                                                         |
| Task-stack preparation fails before assigning metrics            | test fixture                      | Depth 3: all nine cases report the preparation assertion, print defined metrics, recover the children and reach a result.                                                     |

The first fault also exercises recovery. Level 5 never arrives, so level 4's
bounded wait ends. The level then quiets and disables the next source and
unwinds. The case collects its woken tasks and fails. Once the chain has
unwound, cleanup quiets both devices, disables both sources and calls ClearInt
for each latched request before unregistering the handlers. All nine faulted
cases then enter through the intended register wait, report nonzero ISR
high-water marks and reach a result. In `debug`, `task_frame_bytes` is 160 bytes
in every case. These checks would also catch an interrupt that arrives during
the setup of the next case, before that case paints the stacks and raises its
first interrupt.

## Limits

The two QEMU sources allow only an alternating chain. A chain with three or
more distinct active sources, or one that skips priorities, is not covered.

The figures depend on the fixture handlers and the compiler. The `debug` margin
at seven levels is small. After a change of handler, compiler version or option,
measure writes and reserved space again before you rely on that depth.
