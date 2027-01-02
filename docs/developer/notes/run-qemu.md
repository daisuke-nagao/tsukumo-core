# Running the test suites on QEMU

What does each test suite check on QEMU, the emulator the project uses in place
of RISC-V hardware? This reference page lists the suites for developers who run
them. The kernel is a library, so the build makes no kernel image to boot; every
ELF is a test suite.

For the steps to build and run all tests, the presets, the QEMU command lines
and the PC unit tests, see [Testing](../testing.md). For the kernel rules that
the suites check, see [Kernel behavior](../../kernel/behavior.md).

## How the test suites run

Each test suite is its own ELF, `tsukumo-core-test-<suite>.elf`, in the `test`
directory of the build directory. The testing guide describes the rest:

- [Run the QEMU tests](../testing.md#run-the-qemu-tests): the procedure.
- [The test runner](../testing.md#the-test-runner): the shared runner that most
  suites use.
- [How CTest decides a result](../testing.md#how-ctest-decides-a-result): pass
  rules, time limit and marker lines.

### Guest clock and host-clock runs

[Guest clock and host-clock runs](../testing.md#guest-clock-and-host-clock-runs)
in the testing guide explains the two clocks, the `QEMU_ICOUNT_SHIFT` options
and the instruction-count suites.

### Suites on RV64

The `debug-rv64` and `release-lto-rv64` presets run every suite below except the
`fpu-*` and `panic-fpu-*` ones. `debug-rv64-fpu` and `release-lto-rv64-fpu` run
those suites too. All four presets also run the consumer test. They leave out the
builds for the Pico 2 W, for a board without a PLIC, and of the examples.
`test/CMakeLists.txt` gives the reason where it skips them.

To run a suite by hand, give its ELF to `qemu-system-riscv64`:

```shell
qemu-system-riscv64 -machine virt -bios none -nographic -kernel build/debug-rv64/test/tsukumo-core-test-minimal-app.elf
```

It prints `MINIMAL APP OK` and QEMU ends. See
[Building for RV64](../testing.md#building-for-rv64) for the build.

## Terms used in the suite descriptions

| Term                                                                   | Meaning                                                                                                                                                                                                                   |
| ---------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `minstret`                                                             | The RISC-V counter of retired instructions.                                                                                                                                                                               |
| `mcause`, `mepc`, `mtval`                                              | RISC-V machine trap registers: the cause of a trap, the address of the instruction that trapped, and the value that caused it (such as the bad address or instruction word).                                              |
| `MIE`, `mie`, ISR, task-independent portion, PLIC, TCB, `tkmc_` prefix | See [Kernel behavior](../../kernel/behavior.md#terms-used-on-these-pages). In these suites the PLIC routes the interrupts of the UART and the RTC (real-time clock).                                                      |
| Tick, tick edge                                                        | The kernel's timer period of 10 ms, and the moment one tick ends.                                                                                                                                                         |
| Link-time wrap                                                         | The linker option `--wrap=<function>`. Calls to `<function>` go to the suite's `__wrap_<function>`, which can call the original as `__real_<function>`. Suites use it to observe a kernel function on the real trap path. |
| Start code                                                             | The `stacd` argument of `tk_sta_tsk()`, which the task's entry function receives.                                                                                                                                         |

## Test suites

Unless its section or the Notes column says otherwise, each suite below is one
test, `qemu-<suite>`, and also has a `qemu-<suite>-hostclock` run.

### Kernel API suites

| Suite                    | What it checks                                                                                                                                                                                                                                                       | Notes                                                           |
| ------------------------ | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | --------------------------------------------------------------- |
| `task-timer`             | Sleeping, waking, releasing a wait and delaying: `tk_slp_tsk()`, `tk_wup_tsk()`, `tk_rel_wai()`, `tk_dly_tsk()`.                                                                                                                                                     |                                                                 |
| `task-restart`           | Restarts one task 100 times. Its runs end both by `tk_ext_tsk()` and by returning.                                                                                                                                                                                   |                                                                 |
| `task-priority`          | Priorities set by `tk_chg_pri()` and the task switches it causes.                                                                                                                                                                                                    | [Details](#the-task-priority-suite)                             |
| `task-create`            | What `tk_cre_tsk()` refuses with `E_PAR`.                                                                                                                                                                                                                            | [Details](#the-task-create-suite)                               |
| `task-terminate`         | Ending a task with `tk_ter_tsk()` and deleting it with `tk_del_tsk()`.                                                                                                                                                                                               | [Details](#the-task-terminate-suite)                            |
| `task-suspend`           | Suspending and resuming tasks.                                                                                                                                                                                                                                       | [Details](#the-task-suspend-suite)                              |
| `task-event`             | What `tk_wai_tev()` gives a task whose wait ends.                                                                                                                                                                                                                    | [Details](#the-task-event-suite)                                |
| `task-exception`         | The handler calls of task exceptions on the target.                                                                                                                                                                                                                  | [Details](#the-task-exception-suite)                            |
| `subsystem`              | The event functions of subsystems on the target.                                                                                                                                                                                                                     | [Details](#the-subsystem-suite)                                 |
| `micro-wait`             | `WaitUsec()` and `WaitNsec()` on the target.                                                                                                                                                                                                                         | [Details](#the-micro-wait-suite)                                |
| `cache`                  | `SetCacheMode()` and `ControlCache()` on the target, which has no cache.                                                                                                                                                                                             | [Details](#the-cache-suite)                                     |
| `sysconf`                | `tk_get_cfn()` and `tk_get_cfs()` on the target.                                                                                                                                                                                                                     | [Details](#the-sysconf-suite)                                   |
| `fastlock`               | The fast lock and the fast multi-lock between real tasks.                                                                                                                                                                                                            | [Details](#the-fastlock-suite)                                  |
| `kmalloc`                | `Kmalloc()`, `Kcalloc()`, `Krealloc()` and `Kfree()` between real tasks.                                                                                                                                                                                             | [Details](#the-kmalloc-suite)                                   |
| `device`                 | `tk_def_dev()` and `tk_ref_idv()` between real tasks.                                                                                                                                                                                                                | [Details](#the-device-suite)                                    |
| `deviceio`               | Device I/O between real tasks, with a driver that blocks on a semaphore.                                                                                                                                                                                             | [Details](#the-deviceio-suite)                                  |
| `serial`                 | The serial port driver of the examples: transfers, time limits, attributes and the close with a UART made of variables, and the registers and a loop of the 16550. A `-trace` test checks the PLIC completions.                                                      | [Driver](../../../examples/serial/README.md)                    |
| `power`                  | `tk_set_pow()` and the idle task on the target.                                                                                                                                                                                                                      | [Details](#the-power-suite)                                     |
| `regops`                 | `tk_get_reg()`, `tk_set_reg()`, `td_get_reg()` and `td_set_reg()` on tasks that really run.                                                                                                                                                                          | [Details](#the-regops-suite)                                    |
| `fpu-smoke`              | The floating-point instructions of an application run, on RV64 those for `double` too. Only with `TKERNEL_SUPPORT_FPU`.                                                                                                                                              |                                                                 |
| `fpu-switch`             | Two `TA_FPU` tasks keep their own registers, rounding mode and flags over forced switches and waits, and a handler that a task calls has no FPU. On RV64, two tasks that add `double` values get the same sums as without a switch. Only with `TKERNEL_SUPPORT_FPU`. |                                                                 |
| `fpu-exception`          | A task exception handler that uses the FPU gives the task its floating-point registers back. Only with `TKERNEL_SUPPORT_FPU`.                                                                                                                                        |                                                                 |
| `fpu-interrupt`          | External interrupts keep the floating-point registers of a task through each exit of a handler, nested ones too. A `-trace` test checks the PLIC completions. Only with `TKERNEL_SUPPORT_FPU`.                                                                       |                                                                 |
| `fpu-restart`            | A `TA_FPU` task starts with 0 in its floating-point registers, whatever was left there. Only with `TKERNEL_SUPPORT_FPU`.                                                                                                                                             |                                                                 |
| `int-level`              | `SetCtrlIntLevel()` and `GetCtrlIntLevel()` on the PLIC.                                                                                                                                                                                                             | [Details](#the-int-level-suite)                                 |
| `event-flag`             | Event flags: `tk_cre_flg()`, `tk_wai_flg()`, `tk_set_flg()`.                                                                                                                                                                                                         |                                                                 |
| `semaphore`              | Semaphores: `tk_cre_sem()`, `tk_wai_sem()`, `tk_sig_sem()`, `tk_del_sem()`, including the order in which a new request may take units ahead of the tasks that wait.                                                                                                  | See [semaphore-order-mutation.md](semaphore-order-mutation.md). |
| `semaphore-wait-release` | Where a signalled unit goes when the head of the wait queue leaves unserved, by a time-out, by `tk_rel_wai()` or by the deletion of the semaphore. Each under `TA_TFIFO` and `TA_TPRI`, with `TA_FIRST` and with `TA_CNT`.                                           |                                                                 |
| `mailbox`                | Mailboxes: `tk_cre_mbx()`, `tk_snd_mbx()`, `tk_rcv_mbx()`, `tk_del_mbx()`.                                                                                                                                                                                           |                                                                 |
| `message-buffer`         | Message buffers from a task.                                                                                                                                                                                                                                         | [Details](#the-message-buffer-suite)                            |
| `mutex`                  | Mutexes from a task.                                                                                                                                                                                                                                                 | [Details](#the-mutex-suite)                                     |
| `fixed-memory-pool`      | Fixed-size memory pools, at the pointer size of the target.                                                                                                                                                                                                          | [Details](#the-fixed-memory-pool-suite)                         |
| `variable-memory-pool`   | Variable-size memory pools, at the address size of the target.                                                                                                                                                                                                       | [Details](#the-variable-memory-pool-suite)                      |
| `memset`                 | `tkmc_memset()`, built with the undefined-shift check in trap mode.                                                                                                                                                                                                  | [Details](#the-memset-suite)                                    |
| `memcpy`                 | `tkmc_memcpy()` and `tkmc_memset()` of the kernel library as callers get them, on bytes and on objects of other types.                                                                                                                                               |                                                                 |
| `ioport`                 | The port input and output functions of `sys/ioport.h`.                                                                                                                                                                                                               | [Details](#the-ioport-suite)                                    |
| `wait-context`           | The wait calls return `E_CTX` when interrupts are disabled.                                                                                                                                                                                                          | [Details](#the-wait-context-suite)                              |
| `interrupt-state`        | The interrupt state that `EI()` and `DI()` save and restore.                                                                                                                                                                                                         | [Details](#the-interrupt-state-suite)                           |
| `wakeup-context`         | `tk_wup_tsk()` called from the real timer trap.                                                                                                                                                                                                                      | [Details](#the-wakeup-context-suite)                            |
| `interrupt`              | External interrupts through the PLIC, the interrupt stack and nested handlers.                                                                                                                                                                                       | See [The interrupt suite](#the-interrupt-suite).                |
| `asm-task`               | `TA_ASM` tasks: entry, the ways to end, restart and TCB reuse.                                                                                                                                                                                                       | [Details](#the-asm-task-suite)                                  |
| `interrupt-depth-<n>`    | Five ELFs, `n` from 3 to 7: external interrupts nested `n` levels deep.                                                                                                                                                                                              | [Details](#the-interrupt-depth-suites)                          |

### Timer suites

| Suite          | What it checks                                                                                  | Notes                              |
| -------------- | ----------------------------------------------------------------------------------------------- | ---------------------------------- |
| `timer-wrap`   | A delay across the wrap of the machine timer's low 32-bit word.                                 | [Details](#the-timer-wrap-suite)   |
| `system-time`  | The UTC system time, the TRON time and the operating time.                                      | [Details](#the-system-time-suite)  |
| `system-state` | The calls that read or change the state of the system, as a task and an alarm handler see them. | [Details](#the-system-state-suite) |
| `wait-disable` | The wait factors that `tk_dis_wai()` disables.                                                  | [Details](#the-wait-disable-suite) |
| `cyclic`       | Cyclic handlers called by the real timer trap.                                                  | [Details](#the-cyclic-suite)       |
| `alarm`        | Alarm handlers called by the real timer trap.                                                   | [Details](#the-alarm-suite)        |
| `usec`         | The microsecond calls on the target.                                                            | [Details](#the-usec-suite)         |
| `ptimer`       | Physical timers on the RTC of QEMU, beside the tick of the kernel.                              | [Details](#the-ptimer-suite)       |
| `timer-switch` | Which trap switches tasks.                                                                      | [Details](#the-timer-switch-suite) |

### Instruction-count suites

These suites read `minstret`, so none has a `-hostclock` run, and CMake
registers them only when `QEMU_ICOUNT_SHIFT` is a number of 8 or less (see
[Guest clock and host-clock runs](#guest-clock-and-host-clock-runs)).

| Suite            | What it checks                                                                                                         | Notes                                                                 |
| ---------------- | ---------------------------------------------------------------------------------------------------------------------- | --------------------------------------------------------------------- |
| `api-cost`       | How many instructions one call of an API takes, to compare the kernel before and after a change.                       | See [The api-cost suite](#the-api-cost-suite).                        |
| `fpu-cost`       | How many instructions a task switch takes with and without `TA_FPU`. Only with `TKERNEL_SUPPORT_FPU`.                  | See [The fpu-cost suite](#the-fpu-cost-suite).                        |
| `idle-halt`      | The idle task halts the CPU while every task waits, and a ready task of the lowest priority still runs without a tick. | See [The idle-halt suite](#the-idle-halt-suite).                      |
| `mailbox-cost`   | How long mailbox calls keep interrupts disabled.                                                                       | See [The mailbox-cost suite](#the-mailbox-cost-suite).                |
| `mutex-cost`     | How long the mutex calls whose work grows keep interrupts disabled.                                                    | See [The mutex-cost suite](#the-mutex-cost-suite).                    |
| `mbf-cost`       | How long message buffer calls keep interrupts disabled, and how long the timer handler then runs.                      | See [The mbf-cost suite](#the-mbf-cost-suite).                        |
| `timer-cost`     | How long the timer interrupt handler runs when many timed waits end in one tick.                                       | See [The timer-cost suite](#the-timer-cost-suite).                    |
| `timer-cost-max` | The worst cases of the timer handler at the kernel's limit of 31 waits.                                                | No runner. See [The timer-cost-max suite](#the-timer-cost-max-suite). |

### Startup and fatal-stop suites

| Suite                                                                                                | What it checks                                                                                                                                                                                          | Notes                                                                                                                  |
| ---------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- | ---------------------------------------------------------------------------------------------------------------------- |
| `bss-clear`                                                                                          | The kernel clears `.bss` at boot.                                                                                                                                                                       | No runner. [Details](#the-bss-clear-suite)                                                                             |
| `minimal-app`                                                                                        | An application that calls only task APIs runs on QEMU.                                                                                                                                                  | No runner. [Details](#the-minimal-app-suite)                                                                           |
| `startup-<case>`                                                                                     | A failure to create or start the initial task or the idle task stops startup.                                                                                                                           | No runner. [Details](#the-startup-suites)                                                                              |
| `panic-isr-stack-timer`, `panic-isr-stack-software`, `panic-isr-stack-asm`, `panic-isr-stack-nested` | A broken guard below the interrupt stack stops the system.                                                                                                                                              | No runner. [Details](#the-panic-isr-stack-suites)                                                                      |
| `panic-illegal`, `panic-load-fault`, `panic-bad-stack`                                               | A fatal trap stops the kernel and reports its cause.                                                                                                                                                    | No runner. [Details](#the-fatal-trap-suites)                                                                           |
| `panic-fpu-task`, `panic-fpu-isr`                                                                    | A floating-point instruction stops the system in a task without `TA_FPU` and in a handler. Only with `TKERNEL_SUPPORT_FPU`.                                                                             | No runner.                                                                                                             |
| `task-context-<case>`                                                                                | Fifteen ELFs built from `test/suites/task_context.c`, one case each: calls made from an ISR, with interrupts disabled or with no current task. See [The task-context suites](#the-task-context-suites). | `isr` uses the runner and must print `1 Tests 0 Failures`. The others have no runner, and each requires a marker line. |

### Test-runner self-tests

These suites check the test runner in `test/runner.c`. All but `selftest-pass`
form a [self-test pair](../testing.md#self-test-pairs): run both tests of a
pair. The pairs have no `-hostclock` run.

| Suite                 | The runner must                                                                                                                                      |
| --------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------- |
| `selftest-fail`       | End only the case whose assert failed.                                                                                                               |
| `selftest-child-fail` | Fail the case whose child task failed an assert, end only the child, and leave the later cases alone.                                                |
| `selftest-hang`       | Report a case that never ends as a timeout and abort the suite.                                                                                      |
| `selftest-hang-child` | Time out a case whose child spins forever after the case has returned, and keep polling while the child spins.                                       |
| `selftest-orphan`     | Fail the case whose child fails after the case has ended, not the next case.                                                                         |
| `selftest-nocheck`    | Fail `test_join_expect()` when a child ends without reaching its checkpoint.                                                                         |
| `selftest-pass`       | Exit with status 0 when every case passes, and wait in `test_join()` for the children. This is one plain test, `qemu-selftest-pass`, that must pass. |

### Build check

| Test               | What it checks                                                                             | Notes                                                                 |
| ------------------ | ------------------------------------------------------------------------------------------ | --------------------------------------------------------------------- |
| `word-access-tbaa` | The word loops of `memcpy` and `memset` access memory as a type that may alias any object. | Runs no QEMU. See [word-access-tbaa](../testing.md#word-access-tbaa). |

### Example applications

| Test                        | What it checks                                                                                                                                                                                                                                                                                                                                                                                                                 | Notes                                                                                                                                                                                                                         |
| --------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `taskballs-play`            | Boots the graphics demo with `-device ramfb` and drives it over a serial socket on 127.0.0.1 and QMP on QEMU's stdin and stdout (`examples/taskballs/test/play.py`): the six balls in full color on a screendump, with their trails fading; the move rates of the balls above and below the hog task after the first H and after the second; exit status 0 after Q; and `RAMFB ERROR -42` from a boot without `-device ramfb`. | Not a `qemu-` suite. Runs with the Python that CMake finds and on the host clock only, with the label `host-clock` and a time limit of 90 seconds. See [examples/taskballs/README.md](../../../examples/taskballs/README.md). |
| `hoshifuri-quit-from-title` | Boots the example game with the key `q` as input (`examples/hoshifuri/test/play.cmake`): the title screen, a JST clock line of the current year from the RTC, the `BYE` line, and exit status 0.                                                                                                                                                                                                                               | Not a `qemu-` suite and has no runner. Runs on the host clock only, with the label `host-clock`. See [examples/hoshifuri/README.md](../../../examples/hoshifuri/README.md).                                                   |

## Suite details

### The task-priority suite

- A priority set by `tk_chg_pri()` lasts until the task ends.
- A task that ends is back at the priority of `tk_cre_tsk()`.
- A start uses the priority set while the task is dormant.
- A task that `tk_chg_pri()` raises above the caller runs at once.
- A task that passes its own priority to `tk_chg_pri()` lets a peer run.
- A semaphore waiter that the change moves to the head and whose request now
  fits is served.

The PC unit tests check the queues and every refusal; a task cannot end on the
PC.

### The task-create suite

The suite has one case per input that `tk_cre_tsk()` refuses with `E_PAR`:

- the priority
- the stack size
- a NULL entry or buffer
- the alignment of the stack end
- a stack end that wraps around the address space

It starts no task.

The PC unit tests check the same rules, but only this suite checks the wrap with
the address size of the target, which is 32 bits on RV32.

### The task-terminate suite

- A task that `tk_ter_tsk()` ends does not run again, whichever of these applied
  to the task before the call:
  - the scheduler had preempted it,
  - it waited for a semaphore,
  - it waited with a time limit,
  - a switch to it was already asked for (`tk_sta_tsk()` with interrupts off).
- A start after the end begins at the entry of the task.
- A mutex that the ended task held goes to the waiter of the mutex, which runs
  before `tk_ter_tsk()` returns.
- The ended task loses the priority that the waiter lent it and is back at the
  priority it was created with.
- `tk_del_tsk()` deletes a task that ended, and `tk_cre_tsk()` uses its entry in
  the task table and its stack again.
- Both calls (`tk_ter_tsk()` and `tk_del_tsk()`) refuse the calling task, an ID
  out of range and a task that does not exist.
- Both calls return `E_CTX` in an alarm handler.

The PC unit tests check the order of the checks, every queue a task leaves and
what the end of a wait does to the other tasks.

### The task-suspend suite

The suite checks these effects of `tk_sus_tsk()`:

- A suspended ready task does not run, however long the caller sleeps.
- An alarm handler suspends the task it interrupted, which makes no progress
  after the handler.
- A handler that `tk_sta_alm()` runs at once suspends the task that called it,
  which stops before its next statement.
- A sleeping task that is suspended stays suspended when `tk_wup_tsk()` or its
  time limit ends the sleep. It does not run until `tk_rsm_tsk()`, and
  `tk_slp_tsk()` then returns `E_OK` or `E_TMOUT`.
- A task that is resumed before its sleep ends goes on sleeping until a wake-up
  ends the sleep.

`tk_sus_tsk()` refusals:

- It refuses the calling task, an ID out of range, a task that does not exist
  and a dormant task.
- It returns `E_QOVR` for a request beyond the nesting limit of 4095.

Resuming:

- `tk_rsm_tsk()` undoes one request and `tk_frsm_tsk()` all of them.
- The task they resume goes on from where it stopped.
- That task runs before `tk_rsm_tsk()` returns when it outranks the caller.
- Both calls refuse the calling task, an ID out of range, a task that does not
  exist, a dormant task and a task that is not suspended.
- Both return `E_CTX` in an alarm handler.

The PC unit tests check the order of the checks, every queue a task leaves or
joins, the switches the calls ask for and the state of the tasks around.

### The task-event suite

- When `tk_sig_tev()` releases the task, `tk_wai_tev()` returns the events that
  had occurred at that moment, before the awaited ones are cleared. Only the
  events that were not awaited are left.
- Events that are not awaited do not release the task, whether it set them
  before the wait or another task sent them during it.
- A wait that `tk_rel_wai()` ends returns `E_RLWAI` and leaves the events as
  they were.
- A wait that runs out of time returns `E_TMOUT`, not before its limit, and
  leaves the events as they were.
- A task that waits and is suspended is released into the suspended state, and
  gets the events when it is resumed.
- An alarm handler can send events. The task it releases runs only after the
  handler returns and gets the events as they were at the release, while a later
  event of the handler stays set.
- `tk_sig_tev()` with `TSK_SELF` in a handler returns `E_ID`.
- A task that `tk_sta_tsk()` starts again has none of the events of its last
  run.
- While the task waits, `tk_ref_tsk()` shows the wait factors of the awaited
  events.

The PC unit tests check the order of the checks, the queues, the task states and
the events that stay, but not what a released task gets: the fake `schedule()`
of the PC tests never runs a task on after a wake-up.

### The task-exception suite

The PC unit tests check the order of the checks, the task states, the table
entries and the frames that start a handler, but not a handler that runs or a
task that ends: the fake `schedule()` of the PC tests never runs a task on.

#### Enabling and raising codes

- The enabled codes are the bits of a 32-bit pattern. `tk_ena_tex()` adds codes
  and `tk_dis_tex()` takes them away, code 31 included.
- `tk_ref_tex()` and `tk_ref_tsk()` show the result.
- A call that removes the handler disables every code.
- A task that ends through `tk_ext_tsk()` has no handler and no enabled code
  afterwards.
- `tk_def_tex()` refuses a task made with `TA_RNG0` (`E_OBJ`) and accepts one
  made with `TA_RNG3`.
- `tk_ras_tex()` keeps the enabled codes of a task that sleeps as pending (here
  codes 0 and 31) and does not wake the task.
- `tk_ras_tex()` ignores a code that is not enabled and a second raise.
- `tk_ras_tex()` refuses the codes 32 and -1 (`E_PAR`).
- `tk_dis_tex()` drops the pending code it disables, and `tk_ter_tsk()` drops
  the rest.

#### When a handler starts

- A task that raises a code on itself runs its handler, with the code, before
  `tk_ras_tex()` returns, and nothing stays pending.
- A code raised for a task that sleeps starts the handler when the task runs
  again, before the wait call returns.
- That wait call still returns why the wait ended (`E_RLWAI`) though the handler
  made a wait of its own.
- A code raised for a task that sleeps with a timeout starts the handler at the
  exit of the timer trap that ends the wait, and the call returns `E_TMOUT`
  after it.
- `tk_wai_flg()` likewise returns the pattern of its own flag when the handler
  waited for another flag and got the pattern of that one.

#### Ending a handler

- A code raised while a handler runs waits for that handler.
- `tk_end_tex(FALSE)` then takes the waiting codes in, the lowest first, and the
  handler goes on as the handler of each.
- `tk_end_tex(FALSE)` returns 0 once none is left. The handler has then ended,
  and a code raised afterwards starts a handler at once.
- The handler of code 0 starts even while another handler has not ended. In the
  case, the handler of code 2 raises code 0 on its own task, and the handler of
  code 0 runs before that call returns. In the handler of code 0, `tk_end_tex()`
  returns `E_CTX`, and the task ends there without either handler returning.
- A task started again has both handlers again.
- `tk_end_tex(TRUE)` ends the handler and leaves the pending codes pending. With
  dispatch disabled, the handler of the lowest of them still starts before the
  call returns, and runs with dispatch disabled.
- A handler that returns without `tk_end_tex()` has not ended. A code that its
  task raises on itself afterwards stays pending, and the end of the task drops
  it.

#### Preemption and alarm handlers

- A task spins with a pattern in every register that a trap could change, and a
  task of higher priority preempts it and raises codes for it. The preempted
  task runs the handlers of these codes: one handler after the higher-priority
  task waits, and one after the higher-priority task ends.
- That task goes on with every register as it was.
- An alarm handler calls `tk_def_tex()`, `tk_ena_tex()`, `tk_dis_tex()`,
  `tk_ref_tex()` and `tk_ras_tex()`. It gets `E_CTX` for a task that has a
  handler, and `E_ID` for `TSK_SELF`.
- The codes of that task stay as they were.

### The subsystem suite

- `tk_evt_ssy()` calls the event function in the calling task, with the event
  type and the information that the caller passed, and returns what the function
  returns.
- `tk_ref_sys()` reports `TSS_QTSK` while the event function runs and `TSS_TSK`
  afterwards.
- With ssid 0, `tk_evt_ssy()` calls every defined subsystem, the highest
  priority first for an odd event type and the lowest first for an even one.
- It calls them all though two return errors, and returns the first error in
  that order.
- A task exception that a task raises on itself in an event function starts its
  handler after the function returns and before `tk_evt_ssy()` returns.
- So does one that another task raises for a task that sleeps in the function:
  the wake-up ends the sleep, the function goes on and returns, and only then
  does the handler run.

The PC unit tests check the order of the checks, the table, the call order, the
dispatch request that the return makes and whether the frame of a handler is
built. They cannot check a handler that runs or a task that ends, because the
fake `schedule()` of the PC tests never runs a task on.

### The micro-wait suite

- A wait of `WaitUsec()` or `WaitNsec()` lasts no less than the time asked on
  the machine timer and far less than a tick.
- After the wait, the task is still running and the interrupt state is the same.
- Both calls work in an alarm handler, which is the task-independent portion
  with interrupts off.

The rounding, the largest times, the wrap of the timer and the contexts without
a task are checked by the PC unit tests.

### The cache suite

- Both calls return the size of an area of RAM and leave its contents as they
  were.
- `SetCacheMode()` refuses `CM_WB` and `CM_WT` with `E_NOSPT`.
- A size of 0 is `E_PAR`.
- Both calls work in an alarm handler, which is the task-independent portion.
- An area that passes the first 4 GiB is `E_PAR`, on RV64 too.

The size checks and every mode row are checked by the PC unit tests.

### The sysconf suite

- The numbers are the `CFN_` limits the kernel was built with.
- `TTimPeriod` is the length of the tick.
- `TSysName` is `tsukumo-core`.
- A name that is not defined is `E_NOEXS`.
- Both calls work in an alarm handler, which is the task-independent portion.

The rules for `max`, the NUL, the kind of data and every other context are
checked by the PC unit tests.

### The fastlock suite

- Two tasks never hold one lock or one number together.
- The waiter of the highest priority is served first.
- `Unlock()` gives the lock to a waiter that has not run yet.
- A delete releases the waiters (`E_DLT` for a multi-lock).
- `Lock()` retries after `tk_rel_wai()`, while a multi-lock returns `E_RLWAI`.
- A time limit ends a wait with `E_TMOUT` and not before the limit.
- A waiter that finds its number taken again waits again.

The calls that do not wait, the refusals and the use of the system's semaphores
and event flags are checked by the PC unit tests.

### The kmalloc suite

- The first calls of two tasks take one memory pool.
- Tasks that hold blocks together never share a byte.
- A block that `Krealloc()` moves keeps its contents among other tasks.
- One task frees what another allocated.
- A task with dispatch disabled gets no block.

The sizes, the addresses, every NULL result and a long random run are checked by
the PC unit tests.

### The device suite

Registration:

- Tasks that register different devices get different IDs, and tasks that
  register one name share one entry.
- A registration and a delete call the event function of a subsystem with the
  device ID.
- `tk_ref_idv()` gives what `tk_def_dev()` gives.
- `tk_get_dev()`, `tk_ref_dev()` and `tk_lst_dev()` read what the registration
  wrote.
- A handler of the task-independent portion is `E_CTX`.

The lock of the table:

- A second task that changes the table waits (also after `tk_rel_wai()` and
  `tk_dis_wai()`) until the first one has told the subsystems.
- A waiter that is refused does not leave the next one asleep.
- After a waiter has woken up, run and ended, a task that waits for the lock
  later is still woken.
- A task that ends in an event function releases the lock for the task that
  waits for it and for later calls.
- A task exception that an event function raises for its own task starts after
  the call.
- A task exception raised for a task that waits for the lock starts after the
  call has registered and released the lock.

The names, the limit, every refusal and a long random run against a model are
checked by the PC unit tests.

### The deviceio suite

The driver's start and wait functions block on a semaphore.

Waiting and closing:

- A completion wakes a task that waits in `tk_wai_dev()`.
- `tk_cls_dev()` aborts a task in the wait function (for one request and for any
  request) and in the start function, waits until it has left, ends the requests
  that nobody waited for and only then calls the close function.
- The close also waits when two tasks are in driver functions and one leaves
  during the abort, when `tk_rel_wai()` ends its wait, and for a driver without
  an abort function.
- A request that the driver completes during the abort keeps its result.
- If the start function accepts a request during the abort, the close waits for
  that request.

Task exceptions:

- An enabled code raised with `tk_ras_tex()` for a task in an active driver
  function calls `abortfn`, and the handler starts after that function returns.
- A handler that ends the task leaves no request behind when the start function
  refused it.
- A code raised for the closing task starts after close has finished with its
  tables.

A task that ends inside a driver function or a close:

- A task that ends in a blocked open function or close function leaves no
  descriptor and no semaphore, and the device can be deleted.
- A closing task can also end while it waits for another task to leave a driver
  function. Once the last such task has returned, no descriptor and no semaphore
  is left, and the device can be deleted.
- One task raises a task exception for a second task. The call runs the abort
  function in the first task, and the first task ends there. A close that is
  already waiting then calls the abort function for the second task itself. The
  suite checks this for a wait for one request and for any request.

Suspending, opening, contexts and 64-bit values:

- `tk_sus_dev()` runs the subsystem events, the device events and `off_pow()` in
  the specified order. The suite defines `off_pow()` itself, as a board does.
- While one task has the device open exclusively, an open by another task
  returns `E_BUSY`.
- The calls return `E_CTX` in an alarm handler.
- A driver with `TDA_DEV_D` and `TDA_TMO_U` gets a 64-bit start number, a 64-bit
  packet and 64-bit limits through `tk_srea_dev_d()`, `tk_swri_dev_d()`,
  `tk_rea_dev_du()` and `tk_wai_dev_u()`.

The tables, every error, Table 1 of the open modes and the order of the checks
are checked by the PC unit tests.

### The power suite

- The idle task calls `low_pow()` with interrupts disabled while every task
  waits.
- It stops calling it while `TPW_DISLOWPOW` is pending.
- `TPW_DOSUSPEND` runs `off_pow()` with interrupts and the machine timer
  interrupt off and gives both back.
- `tk_set_pow()` in an alarm handler is `E_CTX`.

The suite defines `low_pow()` and `off_pow()` itself, as a board does.

The count of requests, the error codes and the other contexts are checked by the
PC unit tests.

### The regops suite

- A task that was started and has not run has the registers of its start (a0 the
  start code, a1 the extended information, pc the function, ra `tk_ext_tsk()`,
  sp the end of the stack).
- A pc and registers that fill the width of a register come back whole from
  `tk_get_reg()`.
- With another pc and other arguments set, that task starts there with them and
  ends when the function returns.
- A task that sleeps has the value it put in s2, with its pc and sp in its
  stack, and wakes with the s2 that `tk_set_reg()` gave it.
- A handler of the task-independent portion gets `E_CTX` from `tk_get_reg()` and
  `tk_set_reg()`.
- With `td_get_reg()` and `td_set_reg()`, such a handler reads the s2 of a task
  that waits and sets another, which the task wakes with.
- A handler also calls `td_ref_tsk()`, `td_ref_mtx()` and `td_ref_sys()`.
  `td_ref_mtx()` gives the holder where `tk_ref_mtx()` gives `E_CTX`, and
  `td_ref_tsk()` gives a task that waits its start address and the buffer of its
  stack.

The PC unit tests check the values that the calls return and refuse: the order of
the checks, a dormant task, a pc that is odd, a stack pointer that is not the
task's, and the packets that are NULL.

### The int-level suite

- A source whose priority is below the level is held back and served once the
  level is lowered to its priority.
- `INTLEVEL_DI` holds back every source and `INTLEVEL_EI` lets the lowest
  priority through.
- A handler sees its own priority plus one as the level.
- The level that a handler sets ends when it returns.

Every level against the threshold, the levels out of range and the interrupt
flag are checked by the PC unit tests.

### The message-buffer suite

Creating and deleting:

- `tk_cre_mbf()` and `tk_del_mbf()`, including a deleted ID, every slot in use,
  and a task with interrupts disabled.

Sending and receiving without waits:

- `tk_snd_mbf()` and `tk_rcv_mbf()` with messages of odd sizes in a ring of an
  odd size at an odd address, so that the 4-byte size is split 1|3, 2|2 and 3|1
  at the end of the ring.
- The same calls between two tasks.

Receive waits:

- A waiting receiver gets the size and bytes from a send, with a ring of size 0
  and with a message larger than the ring.
- A wait that ends without a message returns `E_TMOUT`, `E_RLWAI` or `E_DLT`.

Send waits:

- A waiting sender returns `E_OK` once a receive takes its message: into a full
  ring that the receive frees, or straight from the sender with a ring of size 0
  (the send comes first) and with a message larger than the ring.
- A wait that ends without sending returns `E_TMOUT`, `E_RLWAI` or `E_DLT`.
- A sender behind a first one that leaves by its time limit or `tk_rel_wai()`
  returns `E_OK` with no receive.

Referring:

- `tk_ref_mbf()` gives the `exinf` of the creation, the waiting receiver and
  sender, the size of the next message in the ring or of the waiting sender, and
  the free bytes.

The PC unit tests check the refusals; `task-context-isr` checks the calls from a
real timer trap.

### The mutex suite

Creating and deleting:

- `tk_cre_mtx()` and `tk_del_mtx()`, including a deleted ID, every slot in use,
  and the attributes and ceilings that are refused.
- A task with interrupts disabled may create, delete and unlock, but gets
  `E_CTX` from `tk_loc_mtx()`.

`tk_loc_mtx()` and `tk_unl_mtx()` between tasks:

- The order in which waiters get the mutex under `TA_TFIFO` and `TA_TPRI`.
- A second lock and a foreign unlock (`E_ILUSE`).
- A wait that ends by time-out, `tk_rel_wai()` or `tk_del_mtx()`.
- The mutexes a task holds when it ends with `tk_exd_tsk()` or `tk_ext_tsk()`,
  including that the waiter that gets one runs before a ready task of the ending
  task's priority.

Reference and priority:

- `tk_ref_mtx()` names the holder and the first waiter, also with interrupts
  disabled.
- A `TA_CEILING` holder runs at the ceiling until its unlock, and `tk_chg_pri()`
  refuses a priority above it.
- `TA_INHERIT` ends a priority inversion and `TA_TPRI` does not.

The PC unit tests check every refusal and the queues.

### The fixed-memory-pool suite

Blocks:

- `tk_get_mpf()` hands out each block of a pool once, whole and inside the
  buffer, for the least block size (the size of a pointer) and for
  blocks of 16 bytes, and writes nothing outside the blocks.
- A poll of a pool with no free block returns `E_TMOUT`.
- `tk_rel_mpf()` takes each block back, so that every block comes out again.

Waiting:

- A task that waits for a block gets the block that `tk_rel_mpf()` releases,
  with `E_OK`.
- A wait that nothing ends returns `E_TMOUT`, not before its time limit.
- `tk_rel_wai()` ends a wait with `E_RLWAI` and `tk_del_mpf()` with `E_DLT`.
- Only `E_OK` writes the pointer that the task gave.
- The task runs on with interrupts enabled in every case.

Creating a pool:

- `tk_cre_mpf()` takes or refuses a pool by its size and address, and does not
  touch the buffer.
- It takes blocks of three pointers at an address that is no multiple of two
  pointers, the most blocks of one pointer that fit in `INT_MAX` bytes, and a
  pool that ends below the end of the address space.
- It returns `E_PAR` for:
  - blocks of one and a half pointers,
  - a buffer at an address that is no multiple of the size of a pointer,
  - a pool of more than `INT_MAX` bytes, also one whose size is 0 in 32 bits,
  - a pool that runs past the end of the address space.

Interrupts disabled:

- A task with interrupts disabled may create a pool, refer to it, release a
  block to it and delete it, and each call leaves interrupts disabled.
- `tk_get_mpf()` returns `E_CTX` for it even when a block is free, and takes
  none.

The PC unit tests check the refusals, the queues and the states, with 8-byte
pointers, but not what a released task gets: the fake `schedule()` of the PC
tests never runs a task on after a wake-up.

### The variable-memory-pool suite

The presets build the kernel at every optimization level, so the suite checks
the blocks and the headers between them at each level.

Blocks:

- `tk_get_mpl()` hands out blocks of 113, 17, 56, 24 and 241 bytes from a pool of
  1024 bytes, each at a multiple of 8 inside the buffer, whole, and with the
  headers between them intact.
- `tk_ref_mpl()` counts the memory that is left.
- A poll of a pool with no free memory returns `E_TMOUT`.
- `tk_rel_mpl()` takes the blocks back in an order that joins free areas in each
  way (neither side, both sides, the area after, the area before). When the
  blocks that filled the rest of the pool are back too, the pool is one free
  area again, so the same blocks come out in a second round.
- The guards on both sides of the buffer stay as they were.

Waiting:

- A task that waits for a block gets a block out of the area that `tk_rel_mpl()`
  frees, with `E_OK`: from an area of the size it asked for, from the front of a
  larger one (the rest stays free, with a header of its own), or from two areas
  that join.
- It keeps waiting while the free area is too small.
- A task that waits behind a first waiter gets the free area, with `E_OK`, when
  the time limit of that first waiter runs out.
- A wait that nothing ends returns `E_TMOUT`, not before its time limit.
- `tk_rel_wai()` ends a wait with `E_RLWAI` and `tk_del_mpl()` with `E_DLT`.
- Only `E_OK` writes the pointer that the task gave.
- The task runs on with interrupts enabled in every case.

Interrupts disabled:

- A task with interrupts disabled may create a pool, refer to it, release a
  block to it and delete it, and each call leaves interrupts disabled.
- `tk_get_mpl()` returns `E_CTX` for it even when a free area could hold the
  block, and takes none.

Creating a pool:

- `tk_cre_mpl()` takes or refuses a pool by its size and address.
- It takes the least pool, which has 16 bytes with the default
  `TKM_MPL_ALLOCATOR`, and a buffer at an address that is a multiple of 8 and no
  multiple of 16.
- It returns `E_PAR` for:
  - a size below the least pool or that is no multiple of 8,
  - an address that is NULL or no multiple of 8,
  - a pool that ends at the end of the address space or runs past it.

The PC unit tests check the placement, the merging and the order of the checks
against a model of the areas, with 8-byte pointers, but not what a released task
gets: the fake `schedule()` of the PC tests never runs a task on after a
wake-up.

### The memset suite

- `tkmc_memset()` comes from a copy of `kernel/memset.c` built with the
  undefined-shift check in trap mode.
- The kernel builds its fill word by a multiplication. An undefined shift there
  would stop the kernel at an illegal-instruction trap, and `test/panic_hook.c`
  prints the cause.

The suite checks every combination of a set of offsets and lengths with every
fill value. The PC unit tests run the same checks with UBSan
(`test/host/test_memset.c`).

### The ioport suite

The suite calls `in_b()`, `in_h()`, `in_d()`, `out_b()`, `out_h()` and `out_d()`
on a RAM buffer with guard bytes. It checks:

- the width and address of each access
- the low and high words of a double word

RAM cannot show the order of the two word accesses of `in_d()`/`out_d()`.

### The wait-context suite

`tk_dly_tsk()`, `tk_slp_tsk()`, `tk_wai_sem()`, `tk_wai_flg()`, `tk_rcv_mbx()`,
`tk_wai_tev()`, `tk_snd_mbf()` and `tk_rcv_mbf()` return `E_CTX` and change
nothing when a task calls them with interrupts disabled by `DI()`.

Real traps are covered by the `task-context-*` suites.

### The interrupt-state suite

- `EI()` puts back the interrupt state that `DI()` saved, whatever the state is
  when `EI()` runs.
- `EI(0)` turns interrupts on.
- `DI(status)` fills a caller's variable named `status`. A local of that name
  inside the macro would hide the caller's variable.

### The wakeup-context suite

- The ISR that interrupted a task may queue a wake-up request for that task,
  while the task itself may not.

The suite uses a link-time wrap of `tkmc_timer_handler()`. See
[wakeup-context-mutation.md](wakeup-context-mutation.md).

### The interrupt suite

`qemu-interrupt` tests `tk_def_int()`, `EnableInt()` and `DisableInt()` with
the transmitter-empty interrupt of the UART (PLIC source 10), which software
raises and clears. It checks that:

- The handler runs as an ISR with interrupts disabled and receives its
  interrupt number.
- A task that the handler wakes is switched to in the same trap. A link-time
  wrap of `schedule()` records `mcause` to show this.
- A disabled source waits until it is enabled, and the default handler
  switches off a source that has no handler.
- Bad interrupt numbers, levels and definitions are refused.
- The handler, the timer handler and `schedule()` run on the interrupt stack
  with an ISR depth of 1 in all three traps (timer, external interrupt and
  software interrupt). The suite also measures how much of that stack the
  deepest paths use; see
  [Interrupt stack](../../kernel/interrupts.md#interrupt-stack).
- A task keeps every register, `s0` included, through a trap. On RV64 the values
  fill all 64 bits.

For nesting, the suite raises the goldfish RTC of the `virt` board (PLIC
source 11) the same way, by setting an alarm at a time that has already
passed. An alarm in the future would follow the host's clock, not the guest's.
The RTC interrupt nests in a UART handler that turns interrupts on, and the
suite checks that:

- It is served inside the handler when its priority is higher, and after the
  handler when its priority is the same or lower.
- The timer interrupt waits for the handler.
- A task that the nested handler wakes runs once, after the outermost handler.
- A handler that returns with interrupts on, single or nested, has them off
  while the kernel completes the interrupt. A requested task switch is made at
  the outermost exit of the same trap, and a pending tick is taken after `mret`,
  at ISR depth 1.
- A task keeps every register through a nested trap.

Finally, a task ends while the UART interrupt is pending. `mie` masks the
interrupt until that moment, so the window always occurs. The handler then
either starts the task again or creates a new task in the TCB that
`tk_exd_tsk()` freed. The new run must begin at the task's entry with the new
start code, and the run that ended must not go on.

What QEMU cannot show is tested by the PC unit tests. See
[Nested interrupts](../../kernel/interrupts.md#nested-interrupts) for the rules.

### The asm-task suite

For `TA_ASM` tasks, the suite checks:

- the start code, `exinf` and stack pointer that a task entered in assembly gets
- its end by returning, by `tk_ext_tsk()` and by `tk_exd_tsk()`
- a restart
- a TCB that `tk_exd_tsk()` freed, reused by a new task

Its `-trace` test checks that no PLIC completion happens while the tasks run.

### The interrupt-depth suites

- External interrupts nest `n` levels deep with high-level and assembly
  handlers.
- The suites check the state each level sees and the deferred dispatch.
- They check the interrupt stack against the boot stack below it.
- A nest of two levels has an inner high-level handler that runs the calls of
  `test/isr_probes.h`, the same as `task-context-isr`. The dispatch of the tasks
  they make ready is deferred to the outermost exit.

Each also has a `-trace` test of the PLIC completion order. The suites use a
link-time wrap of `schedule()`. See
[deep-interrupt-nesting-validation.md](deep-interrupt-nesting-validation.md).

### The timer-wrap suite

- Before it starts the runner, the suite moves the machine timer to 100 ms
  before the wrap of its low 32-bit word, with a nonzero high word.
- A 300 ms delay must finish after the wrap.

A separate ELF keeps this clock jump out of the other suites.

### The system-time suite

- It sets and reads the UTC system time with `tk_set_utc()` and `tk_get_utc()`.
- It sets and reads the same clock as a TRON time with `tk_set_tim()` and
  `tk_get_tim()`.
- It reads the operating time with `tk_get_otm()`.
- It checks values across the low word and the clock after a delay.
- It checks the operating time after a delay while the clock is set forward or
  back.
- It checks timed waits of each kind while the clock is set forward or back.
- It checks refusal of the calls in a real timer interrupt, through a link-time
  wrapper of the timer handler.

A separate ELF keeps the wrapper out of the other suites. Exact tick counting is
checked by the PC unit tests.

### The system-state suite

- `tk_get_tid()` returns the calling task, and in a handler the task that it
  interrupted.
- `tk_ref_sys()` shows `TSS_TSK` with `TSS_DINT` and `TSS_DDSP` added while
  interrupts or dispatch are disabled, and `TSS_INDP` alone in a handler, with
  the interrupted task as the running one.
- `tk_ref_ver()` writes version 3.00 and refuses a handler without writing.

Rotating the ready queue:

- `tk_rot_rdq()` of the priority of the running task, as `TPRI_RUN` or by
  number, runs the next task of that priority before it returns. This works from
  a handler too, where the switch is made when the handler ends.
- A rotation of a lower priority reorders its queue and makes no switch.
- A priority out of range is `E_PAR`.

Dispatch disabled:

- `tk_dis_dsp()` holds back every switch until `tk_ena_dsp()`, which runs the
  tasks that waited before it returns. The suite checks these switches:
  - the switch to a task that outranks the caller and starts,
  - the switch to a task whose delay the timer ends,
  - the switch to a task that an alarm handler wakes,
  - a switch that a call made with interrupts disabled asked for before
    `tk_dis_dsp()` (the trap that serves it comes after `tk_dis_dsp()`),
  - the switch that `tk_rot_rdq()` asks for.
- While dispatch is disabled the wait calls return `E_CTX`.
- While dispatch is disabled, `tk_sus_tsk()` in an alarm handler refuses the
  running task with `E_CTX`.
- While dispatch is disabled, `tk_dis_dsp()` and `tk_ena_dsp()` in an alarm
  handler return `E_CTX` and leave the state as it was.

The PC unit tests check every context that the calls may be called from, the
queues a rotation changes, every wait call and that a refused call writes
nothing.

### The wait-disable suite

The suite checks how long the disabled wait factors last:

- A task that ends with `tk_ext_tsk()` takes them with it, so its next run
  starts without them.
- The factors that `tk_dis_wai()` sets for a dormant task are there when
  `tk_sta_tsk()` starts it.

It checks what a task sees when `tk_dis_wai()` ends its wait:

- In each wait call, a task that outranks the caller runs on before
  `tk_dis_wai()` returns and gets `E_DISWAI`, without a write to the flag
  pattern or the mailbox message pointer.
- A task that is also suspended gets `E_DISWAI` when it is resumed.
- A task that waits for another factor or for an object made with `TA_NODISWAI`
  goes on waiting and gets what it waited for.

The PC unit tests check:

- the order of the checks,
- the value that `tk_dis_wai()` returns for a task in each state,
- that `tk_ter_tsk()` and `tk_cre_tsk()` leave no factor behind,
- that every wait call refuses a disabled factor,
- the queues after a release, including the waiters that the released task held
  back.

### The cyclic suite

- A started handler is called every cycle in an ISR with interrupts off and not
  after its deletion.
- A handler without `TA_STA` is not called.
- A handler with `TA_STA` and a phase of 0 is called inside `tk_cre_cyc()`.
- A task a handler wakes runs only after the handler returns (from the trap and
  from `tk_cre_cyc()`).
- `tk_cre_cyc()` and `tk_del_cyc()` return `E_CTX` in a handler.
- A handler that stops itself with `tk_stp_cyc()` is not called until a task
  starts it again with `tk_sta_cyc()`.
- `tk_ref_cyc()` reports the time left from a task and from the handler itself.
- A handler starts another with `tk_sta_cyc()`.
- `tk_sta_cyc()` keeps the phase only with `TA_PHS`.
- A start with `TA_PHS` after a task kept interrupts disabled past a due time
  does not call the handler for that time.

The upper bound on the calls comes from `tk_get_otm()`. The exact schedule is
checked by the PC unit tests.

### The alarm suite

- A started handler is called once, not before its time, in an ISR with
  interrupts off, and its alarm is stopped afterwards.
- A stopped, deleted or never started alarm is not called.
- With a time of 0 the handler is called inside `tk_sta_alm()` the same way.
- A task a handler wakes runs only after the handler returns (from the trap and
  from `tk_sta_alm()`).
- `tk_cre_alm()` and `tk_del_alm()` return `E_CTX` in a handler.
- A handler starts its own alarm again with `tk_sta_alm()` and stops another
  alarm with `tk_stp_alm()`.
- `tk_ref_alm()` reports the state and the time left from a task and from the
  handler itself.
- A second `tk_sta_alm()` replaces the time of a started alarm.
- A start made after a task kept interrupts disabled for 100 ms counts the ticks
  that are pending.

The exact schedule is checked by the PC unit tests.

### The usec suite

- `tk_slp_tsk_u()`, `tk_dly_tsk_u()` and `tk_wai_sem_u()` time out no sooner
  than their limit in microseconds, and long before the same number in
  milliseconds.
- `tk_get_utc_u()` and `tk_get_otm_u()` move with a delay and return an offset
  of less than one tick in nanoseconds.
- The time and the offset of `tk_get_otm_u()` together never go back at a tick:
  over 20 tick edges the case takes each edge from `mtimecmp`, reads them on
  both sides with interrupts off, then waits for `mtimecmp` to advance before
  reading again with interrupts on.
- A time set with `tk_set_utc_u()` and `tk_set_tim_u()` is read back in
  microseconds and in milliseconds.
- An alarm started with `tk_sta_alm_u()` is called by the real timer trap no
  sooner than its time, in an ISR with interrupts off.
- A cyclic handler created with `tk_cre_cyc_u()` is called every cycle after its
  phase.

The exact tick counts and the argument ranges are checked by the PC unit tests.

### The ptimer suite

The suite checks [physical timers](../../kernel/behavior/physical-timers.md)
against `mtime`, which they do not use:

- A one-shot timer calls its handler once, at the end of its period, in an ISR
  with interrupts off. A cyclic timer keeps its phase over 25 periods.
- In 1000 periods of 2 ms a cyclic timer calls its handler once per period, and
  no call is more than 0.5 ms late.
- Periods of 1 to 40 microseconds all end with a call.
- A stopped timer keeps its count and calls nothing, also when the period ended
  while interrupts were disabled.
- A handler that was held back, or that ran longer than the period, is called
  once for the missed periods and then in phase.
- A handler wakes a task before the next tick of the kernel.
- The count follows `mtime`.
- All five calls return `E_CTX` in a handler.
- The operating time and `tk_dly_tsk()` are the same with a timer of 1 ms
  running as without it.

QEMU runs with `-rtc clock=vm`, so that the RTC follows the clock of `mtime`. The
suite has no `-hostclock` run, because the RTC can be milliseconds late there.
CMake registers it only when `QEMU_ICOUNT_SHIFT` is from 0 to 6. The larger the
value, the more guest time an instruction takes, and with 8 a debug build misses
the time limits of the suite.

`qemu-ptimer-trace` checks how many RTC interrupts each case completes. The same
source runs on the Raspberry Pi Pico 2 W (see
[Physical timer suite](pico2w-bringup.md#physical-timer-suite)).

### The timer-switch suite

A link-time wrap of `schedule()` records the `mcause` of the trap it runs in.

- A task that a timer interrupt wakes must be switched to inside that timer
  trap. This is checked over four sleeps, because the runner can wake in the
  same trap and run first.
- A task woken by `tk_wup_tsk()` is switched to in the software interrupt.
- In each of 1000 rounds `tk_sig_sem()` wakes a waiting task of higher priority,
  which runs before the call returns. A round takes exactly two software
  interrupts, so a lost or a repeated request fails the case.
- A task that a timer trap preempts keeps the registers `t0` to `t6`, `a2` to
  `a7` and `s1` to `s11` that it held.
- A system call trace hook is a pair of functions, `enter` and `leave`. The
  cookie that `enter` returns reaches the `leave` of the same pair, even across
  a task switch.
- If a new pair is installed while a traced system call is in progress, the
  `leave` of the new pair gets NULL for that call, whether its `enter` is a
  different function or the same one.

### The idle-halt suite

`qemu-idle-halt` has two cases:

- The halt case reads `minstret` around a 100 ms sleep. It checks that the
  sleep took about that long and that the guest retired between 1000 and
  100000 instructions, so an idle task that spins fails it.
- The yield case runs a child of the lowest priority through repeated
  `tkmc_yield()` calls with only software interrupts enabled. The child calls
  the kernel's own yield, the call that the idle task makes, and not
  `tk_dly_tsk(0)`, which does not yield. Each yield must resume without a timer
  tick, so an idle task that halts despite this ready child times out.

### The api-cost suite

`qemu-api-cost` counts the instructions of one call of an API, so that a change
of the kernel can be compared with the kernel before it. The other
instruction-count suites check a limit in the worst case, and this one gives a
number for the usual case.

- Each API and condition has one row. A row calls the API 16 times, each time
  just after a tick, and prints one line:

  ```text
  api-cost: tk-get-otm: avg 381 max 381 di-max -
  ```

  `avg` is rounded down. `max` must be within `BUDGET_INSTRUCTIONS` of
  `test/cost.h`.
- The counts include the measurement itself, which is the row `nothing`.
- The rows `pool-…` of the variable-size memory pool run with every
  `TKM_MPL_ALLOCATOR`, and the rows `mpl-…` only with `TKM_MPL_BEST_FIT`, because
  they set up areas for its walk. See
  [the comparison of the methods](allocator-comparison.md).
- The counts depend on the compiler and the preset, so compare two runs of the
  same preset and the same compiler. Such runs give the same numbers.
- To see the lines, run the suite with `-V`:

  ```sh
  ctest --test-dir build/minsizerel -V -R '^qemu-api-cost$'
  ```

- `di-max` is the longest single section of the call with interrupts disabled,
  from `DI()` to `EI()`, in instructions. A normal build prints `-`, because
  measuring it adds instructions to the kernel. The CMake option
  `TSUKUMO_TEST_MEASURE_DI` turns it on. Use a build directory of its own, and
  take `avg` and `max` from the normal build:

  ```sh
  cmake --preset minsizerel -B build/minsizerel-di -DTSUKUMO_TEST_MEASURE_DI=ON
  cmake --build build/minsizerel-di --target tsukumo-core-test-api-cost.elf
  ctest --test-dir build/minsizerel-di -V -R '^qemu-api-cost$'
  ```

  With the option, the case `di_probe_counts_only_while_interrupts_are_off`
  checks the probe of `test/di_probe.h` itself.

To add a row, follow the comment at the top of `test/suites/api_cost.c`.
[optimization-trials.md](optimization-trials.md) records what changes of the
kernel gained.

### The fpu-cost suite

`qemu-fpu-cost` reads `minstret` before `tk_wup_tsk()` and again when the woken
task, which has a higher priority, goes on. That section has one task switch.

- It measures the four pairs of a task with and one without `TA_FPU`. The largest
  of 10 samples of each pair must be within `BUDGET_INSTRUCTIONS` of
  `test/cost.h`.
- A switch between two tasks without `TA_FPU` must take at least 33 instructions
  fewer than one from a `TA_FPU` task, which stores 33 registers, and than one to
  a `TA_FPU` task, which loads 33.

See [fpu-switch-cost.md](fpu-switch-cost.md) for the measurements.

### The mailbox-cost suite

`qemu-mailbox-cost` reads `minstret` around one mailbox call, which gives how
long the call keeps interrupts disabled.

- Three calls must cost the same with any number of queued messages:
  `tk_del_mbx()`, a `TA_MPRI` send at or behind the last queued message, and a
  send ahead of every message. Each is measured on a mailbox that holds `QUEUED`
  messages and on an empty one, and the counts may differ by at most 100
  instructions. The two sends are also measured with 1 queued message.
- A send between two queued messages scans the queue, so its time grows with
  the queue. With `QUEUED` queued messages it is held to the budget
  `BUDGET_INSTRUCTIONS` of `test/cost.h` (a tenth of a tick at shift 5). Two
  cases check it: a send into the middle, and a send before the last message,
  which is the worst case.
- After each send, the case receives every message and checks that the sent
  one came out where the case meant it to.

See [mailbox-di-budget.md](mailbox-di-budget.md) for the budget and the
measurements.

### The mbf-cost suite

`qemu-mbf-cost` reads `minstret` around one `tk_snd_mbf()` and one
`tk_rcv_mbf()`, which gives how long each keeps interrupts disabled. Both copy
the message one byte at a time, so the time grows with the message.

- A message of `PROMISED_MESSAGE` (256) bytes is sent and received in one
  piece, with its 4-byte size split at the end of the ring, and with its body
  split there. Each call is held to the budget `BUDGET_INSTRUCTIONS` of
  `test/cost.h`.
- A message of 1 byte and one of 256 bytes give the cost of a byte, and the
  larger must cost more.
- Before each measured send the case checks where the ring's next write is,
  and afterwards that the size went there; after the receive it checks the
  bytes.
- A send of 256 bytes to a waiting receiver of a lower priority, in a ring with
  room and in one of size 0, copies the message straight to the receiver. The
  case checks that the ring is untouched, and the size and bytes the receiver
  got.
- A receive of 256 bytes from a waiting sender of a lower priority, in a ring
  too small for the message and in one of size 0, takes the message straight
  from the sender. The case checks that the ring is untouched, and the
  sender's result.

The suite also measures a receive of 256 bytes that then sends the messages of
the waiting senders into the ring:

- It runs with 1, 2 and `CHAIN_SENDERS` (29) senders of 5 bytes, in a ring of
  261 bytes that holds only the long message.
- Before the receive the case checks that the senders wait in the order they
  began. After the receive it checks that every message went into the ring, and
  that the senders woke, in that order.
- The receive with 29 senders is held to the budget. On average, each sender
  after the second may cost at most 8 instructions more than the second.

The suite also measures the timer handler, wrapped at link time as in
`qemu-timer-cost`. The handler ends the waits of the first m of 29 senders and
then sends the messages of the other 29 - m into the ring:

- m runs from 1 to 28, with the limits of the first senders one tick apart,
  longest first and shortest first, and the call made m ticks late by holding
  interrupts off.
- Before each call the case checks the order of the senders and that their
  limits began in one tick.
- After it, the case checks that one call ended every wait, the results and the
  order in which the senders woke, and the messages in the ring.
- Every call is held to the budget.

See [mbf-di-budget.md](mbf-di-budget.md) for the budget and the measurements,
and [timer-delay-budget.md](timer-delay-budget.md) for the timer handler.

### The mutex-cost suite

`qemu-mutex-cost` reads `minstret` around one mutex call, or around the timer
handler for the last cases, which gives how long the call keeps interrupts
disabled. The suite measures the mutex calls whose work grows.

- A `TA_INHERIT` chain of `CHAIN_DEPTH` (`CFN_MAX_MTXID`) holders is lifted by
  `tk_chg_pri()` on its top task and lowered by `tk_rel_wai()` on it; each is
  measured with 1 and with `CHAIN_DEPTH` hops and held to the budget
  `BUDGET_INSTRUCTIONS` of `test/cost.h`. The case checks the priority of every
  holder before and after.
- `tk_chg_pri()` on the first of `WAITERS` (`CFN_MAX_TSKID - 3`) waiters sends
  it behind the others: held to the budget, and the case checks that the
  second waiter is now first.
- `tk_unl_mtx()` must cost the same with `WAITERS` waiters as with one, within
  100 instructions, and the first waiter must hold the mutex afterwards.
- `tk_del_mtx()` with `WAITERS` waiters is held to the budget.
- The timer handler ends the time-outs of `TIMEOUT_WAITERS` waiters, each at a
  level of its own, for the mutex of the top hop of the longest chain. The
  link wrap `--wrap=tkmc_timer_handler` reads `minstret` around the handler on
  the trap path; the case checks that one call ended every wait and moved the
  holders from the highest level to the level of the chain, and holds that call
  to the budget.
- A second timer handler case puts every task but idle on the timer queue with a
  time limit, so the handler also takes the passed tick off the waits that stay.
  The case holds the call to the budget.

See [mutex-di-budget.md](mutex-di-budget.md) for the budget and the
measurements.

### The timer-cost suite

`qemu-timer-cost` wraps `tkmc_timer_handler()` at link time and reads
`minstret` around it. Its cases:

- 1, 8 and 29 timed waits that end in the same tick.
- 29 waits with limits one tick apart: on time, 1 tick late and 29 ticks late.
  Interrupts are held off, so that one handler call ends every wait it reaches.
- 29 `TA_CNT` semaphore waits that time out 29 ticks late.
- No waits, with an interrupt 1 tick and 200 ticks late.

Twenty-nine is the most the suite can reach: the kernel has 32 tasks, and the
idle task, the runner and the case task take three of them.

Each case reports the instructions of the most expensive handler call. It fails
in any of these situations:

- That count is over the budget `BUDGET_INSTRUCTIONS` of `test/cost.h` (a tenth
  of a tick at shift 5).
- The interrupt was not as late as planned.
- The waits did not end as planned or not in the order of their deadlines.
- The semaphore waits cost much more than the same delays (the semaphore
  margin).

See [timer-delay-budget.md](timer-delay-budget.md) and
[timer-handler-cost.md](timer-handler-cost.md).

### The timer-cost-max suite

`qemu-timer-cost-max` measures the worst cases of `timer-cost` again, and more,
at the kernel's limit of 31 waits (every task but the idle task):

- the two late cases with limits one tick apart, `tk_dly_tsk()` waits and
  time-outs on a `TA_CNT` semaphore
- time-outs of senders whose messages never fit the ring of a message buffer,
  with their limits longest first and shortest first
- time-outs on a `TA_FIRST` semaphore, where each time-out may serve the waits
  behind it (three cases: all waits time out, the time-outs serve the odd waits
  with limits shortest first, and the same with one limit)

`qemu-timer-cost` cannot reach that limit because its runner and case task take
two tasks.

- It has no runner. `usermain()` creates 30 tasks and waits itself.
- The link-time wrap of the handler makes the call 31 ticks late, inside the
  trap, by spinning with interrupts disabled.
- It checks the budget and the semaphore margin.
- It checks that the waits began in one tick and in the planned order.
- It checks that the call found 32 tick edges and ended 31 waits, each with the
  result planned for it.
- It checks that the children leave their waits in the order of the deadlines,
  equal ones in the order of the queue, each wait that a time-out serves right
  after that time-out.
- It prints its counts on lines that start with `timer-cost-max:` and passes
  only when it prints the
  [required marker](../testing.md#how-ctest-decides-a-result).

### The bss-clear suite

- QEMU starts with zeroed RAM, so `test/bss_dirty_entry.S`, linked first, fills
  `.bss` with 0xa5 and then starts the kernel, as a board with dirty RAM would.
- The entry also leaves a value in `a0`, as boot code does, and `usermain()`
  must receive it.

The success marker requires both the boot argument and cleared memory checks.

### The minimal-app suite

- The entry of the test starts the kernel with interrupts and the external
  interrupt enabled and a software interrupt pending, as firmware might leave
  them.
- The application calls only task APIs (`tk_cre_tsk()`, `tk_sta_tsk()`).
- It reads `mie` and finds the software and timer interrupts enabled and the
  external interrupt not.
- It then prints its marker, `MINIMAL APP OK`, which is the success marker.

Which kernel modules its ELF links is checked by the
[link-content tests](../testing.md#link-content-tests) `minimal-app-symbols` and
`minimal-app-symbols-control*`, which read the ELF with `llvm-nm`.

### The startup suites

There are six ELFs: `success`, `initial-create`, `initial-start`,
`idle-create`, `idle-start` and `idle-start-mie`.

- At startup the kernel creates and starts the initial task and the idle task.
- A link-time wrap makes one of those four calls fail, and startup must stop
  through `tkmc_startup_panic()` with the stage and error recorded, without
  reaching later steps.
- `success` checks normal startup through the same wraps, and that the vector
  table is on a 64-byte boundary.
- `idle-start-mie` injects the idle-start failure with interrupts enabled.

### The panic-isr-stack suites

- A broken guard stops the system at the exit of the timer trap (its handler
  breaks the guard) and of the software trap (a task breaks it and raises the
  switch request with interrupts off).
- The replaced `tkmc_panic()` checks the cause
  `TKMC_TRAP_ISR_STACK_OVERFLOW`, the address the trap was about to resume and
  the guard's address.
- The assembly case breaks an inner guard word in a real UART PLIC handler and
  stops in the public `TKMC_RET_INT_ASM` return. It masks timer and software
  interrupts so a later trap cannot hide a missing inline check.
- The completion trace of the assembly case checks the PLIC completion.
- In the nested case a handler has used the whole interrupt stack when another
  interrupt nests. The frame of that trap must break the guard.

These suites are registered only with `TKERNEL_CHECK_ISR_STACK` on.

### The fatal-trap suites

The three ELFs cause:

- an illegal instruction
- a load from an unmapped address
- an illegal instruction run with a stack pointer that points at nothing

The machine stops at the trap, so each ELF causes one trap. Its replaced
`tkmc_panic()` (`test/panic_hook.c`) checks `mcause`, `mepc` and `mtval`.

### The task-context suites

Each `task-context-<case>` suite is one ELF built from
`test/suites/task_context.c` with one case:

- `isr`: calls that an ISR may make, from the real timer trap, among them
  `tk_sta_tsk()`, `tk_wup_tsk()`, `tk_rel_wai()`, `tk_set_flg()` and
  `tk_del_flg()` of a flag with a waiter, and the task switch that follows. The
  suite also calls `tk_cre_mbf()`, `tk_del_mbf()` and `tk_ref_mbf()`, which the
  kernel must refuse with `E_CTX` and no change. This suite uses the runner. The
  calls and their checks are in `test/isr_probes.h`, which `interrupt-depth-<n>`
  also runs from a nested handler.
- `no-current-wait`: wait calls made before any task runs.
- `di-ext`, `di-exd`, `isr-ext`, `isr-exd`, `no-current-ext` and
  `no-current-exd`: `tk_ext_tsk()` or `tk_exd_tsk()` called with interrupts
  disabled, from an ISR, or with no current task.
- `ret-task`, `ret-task-di`, `ret-hlng`, `ret-timer`, `ret-software` and
  `ret-no-current`: `tk_ret_int()` called from a task with interrupts enabled
  or disabled, from a `TA_HLNG` handler, from the timer trap, from the dispatch
  trap, or with no current task.
- `ret-asm-task-di`: a `TA_ASM` task that returns from its entry with
  interrupts disabled, which ends in `tk_ext_tsk()`.

In every case but `isr` and `no-current-wait` the kernel must stop through
`tkmc_context_panic()` with `E_CTX` recorded and the task state unchanged.
The [CTest result rules](../testing.md#how-ctest-decides-a-result) list the
required markers.
