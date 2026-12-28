# RV32 64-bit division in timer edge counting

The normal branch of [`pass_elapsed_periods()`](../../../kernel/timer.c), which
reads the machine time once before its loop, must keep its add-and-compare loop.
The empty inline assembly in that loop makes the updated compare value opaque to
Clang's loop optimizer. It emits no machine instruction, but prevents Clang from
replacing the loop with 64-bit division. That matters because this RV32 kernel
links without a C runtime: a generated `__udivdi3` cannot be resolved.

## Reproduction

The experiment used an isolated source copy with only the empty assembly
statement beside the loop increment removed. It used Clang 21.1.8 for
`riscv32-unknown-none-elf`, `-march=rv32imac` and `-mabi=ilp32`. The
project toolchain links with `-nostdlib -nostartfiles` and the project linker
script.

Run the commands from the isolated source root. Use a separate build tree
for each configuration and check `CMAKE_HOME_DIRECTORY` in its
`CMakeCache.txt` to verify the source root. For example:

```shell
cmake --preset relwithdebinfo -B build/division-relwithdebinfo
cmake --build build/division-relwithdebinfo --target tsukumo-core-test-timer-wrap.elf
cmake --preset release -B build/division-release-lto -DCMAKE_INTERPROCEDURAL_OPTIMIZATION=ON
cmake --build build/division-release-lto --target tsukumo-core-test-timer-wrap.elf
```

Repeat with the assembly restored to confirm a successful link. The results
below were measured with `tsukumo-core.elf`, an image that this repository does
not build; a test ELF links the same kernel code.

| Preset with the assembly removed | Kernel ELF link               |
| -------------------------------- | ----------------------------- |
| `debug`                          | Passed                        |
| `debug-lto`                      | Passed                        |
| `relwithdebinfo`                 | Failed: undefined `__udivdi3` |
| `relwithdebinfo-lto`             | Failed: undefined `__udivdi3` |
| `minsizerel`                     | Passed                        |
| `minsizerel-lto`                 | Failed: undefined `__udivdi3` |
| `release`                        | Failed: undefined `__udivdi3` |
| `release-lto`                    | Failed: undefined `__udivdi3` |

The failures are at the final freestanding link. The non-LTO `RelWithDebInfo`
and `Release` timer objects each contain four call relocations to `__udivdi3`.
With ThinLTO (a form of link-time optimization, LTO), the `relwithdebinfo-lto`
and `minsizerel-lto` optimized IR (LLVM intermediate representation) contains
`udiv i64 ..., 100000`; the generated RV32 timer object calls `__udivdi3`, and
LLD reports that symbol as undefined.

## What the compiler changes

Without the assembly, optimized `RelWithDebInfo` IR replaces the repeated
addition in the add-and-compare loop with an unsigned 64-bit quotient by
`TICK_COUNTS` (100000 for this target). Since `pass_elapsed_periods()` is
inlined, the division appears in the timer handler, wait registration, and UTC
get/set paths. The RV32 object has `R_RISCV_CALL_PLT __udivdi3` relocations at
those call sites, and the final link fails because the kernel does not provide
the helper.

The empty assembly is the guard: its constraint keeps `udiv i64` out of the
`RelWithDebInfo` IR. The guarded timer object has no compiler division helper,
and the `tsukumo-core.elf` link passes. A standalone probe with a variable
64-bit denominator also produces `__udivdi3` and fails under the same
freestanding link flags, confirming that the link catches this class of runtime
dependency.

The object-only code size at `RelWithDebInfo` was 2308 bytes of text without the
guard and 1882 bytes with it. The unguarded build failed before producing a
final ELF.

## Alternatives

- Calculating the missed-edge count with a 64-bit division has the same
  `__udivdi3` dependency. Keep the repeated addition instead.
- Providing compiler-rt builtins or a local `__udivdi3` would add a runtime
  component and its maintenance to a kernel that currently has no C runtime.
  The timer does not need that dependency when it can count edges in the loop.
- Keep the freestanding link of a test ELF, which contains the kernel, as the
  check. It fails at the point where an unsupported helper is introduced, so no
  separate symbol scan is needed.

## Timer instruction cost with the guard

The guarded `RelWithDebInfo` build passed `qemu-timer-cost` with clang 20.1.7 on
QEMU 11.1.0 with `-icount shift=5`. The suite reads the instruction counter
around the timer handler; these counts exclude trap entry and task dispatch. The
budget is 31250 instructions per call.

| Case                     | Edges counted | Handler instructions |
| ------------------------ | ------------: | -------------------: |
| One wait, one tick       |             1 |                  372 |
| No waits, one tick late  |             2 |                  268 |
| No waits, 200 ticks late |           201 |                 2059 |
| 29 waits, 30 edges due   |            30 |                 8263 |

All four cases passed the budget. The broader timer-handler cost results are in
[`timer-delay-budget.md`](timer-delay-budget.md).
