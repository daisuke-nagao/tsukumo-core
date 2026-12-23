# Documentation index

This index lists the documents of tsukumo-core by what you want to do, with the
question each one answers. Start with the [README](../README.md) to build the
kernel and run its tests on QEMU.

## Use the kernel

| Document | Question it answers |
| --- | --- |
| [API support status](kernel/api-support-status.md) | Which μT-Kernel 3.0 calls does the kernel provide? |
| [Kernel behavior](kernel/behavior.md) | Which rules do all calls share: which calls work in which context, and what happens when the kernel stops the system? The page links to one page per topic. |
| Tasks: [tasks](kernel/behavior/tasks.md), [task events](kernel/behavior/task-events.md), [task exceptions](kernel/behavior/task-exceptions.md), [task registers](kernel/behavior/task-registers.md) | How do I create, end, suspend and signal a task, and how large must its stack be? |
| Synchronization: [semaphores, event flags and mailboxes](kernel/behavior/synchronization.md), [message buffers](kernel/behavior/message-buffers.md), [mutexes](kernel/behavior/mutexes.md), [fast locks](kernel/behavior/fast-locks.md) | In which order are waiting tasks served, and what ends a wait? |
| Memory: [memory pools](kernel/behavior/memory-pools.md), [system memory allocation](kernel/behavior/system-memory-allocation.md) | How large must a pool be, and which blocks does the kernel hand out? |
| Time: [system time](kernel/behavior/system-time.md), [cyclic and alarm handlers](kernel/behavior/timed-handlers.md) | How are time limits rounded, and when do handlers run? |
| System: [system state](kernel/behavior/system-state.md), [subsystems](kernel/behavior/subsystems.md), [cache and power](kernel/behavior/cache-and-power.md), [system configuration](kernel/behavior/system-configuration.md), [object names](kernel/behavior/object-names.md) | What do the calls that read or change the state of the system do? |
| [Devices](kernel/behavior/devices.md) | How do I register a device driver, and how do its functions run, abort and close? |
| [Debugger support](kernel/behavior/debugger-support.md) | What do the `td_` calls return, and what do the trace hooks report? |
| [Assembly entries](kernel/assembly-entry.md) | How do assembly tasks and external-interrupt handlers enter, call C and return? |
| [Interrupts](kernel/interrupts.md) | How do I use `DI()` and `EI()`, define an interrupt handler, and size stacks for traps and nested interrupts? |
| [Using tsukumo-core as a library](developer/library-structure.md) | How do I take the kernel into my CMake project, choose a board and the kernel limits, and what must my linker script define? |
| [TASKBALLS graphics demo](../examples/taskballs/README.md) | What do task priorities and periods look like on screen, and how do I show graphics on QEMU's `ramfb` display? |
| [HOSHIFURI example game](../examples/hoshifuri/README.md) | How do the kernel features fit together in an application, and how do I build and play the example game? |

## Understand behavior and specification conformance

| Document | Question it answers |
| --- | --- |
| [Specification review](kernel/spec-conformance-review.md) | How does each implemented call compare with the μT-Kernel 3.0 specification, and which differences and evidence gaps remain? |
| [Implementation choices](kernel/spec-conformance-choices.md) | Which behavior does the kernel choose where the specification allows a choice, and what is the basis? |
| [Specification review history](kernel/spec-conformance-history.md) | Which differences were found and fixed, and when were the checks run? |

## Build, test and change the kernel

| Document | Question it answers |
| --- | --- |
| [Contributing](../CONTRIBUTING.md) | How do I set up the repository, check a change and submit a pull request? |
| [Code of conduct](../CODE_OF_CONDUCT.md) | How do we expect everyone who takes part to behave? |
| [Changelog](../CHANGELOG.md) | What changed in each release, and what has changed since the last one? |
| [Building and running the tests](developer/testing.md) | How do I run the QEMU and PC tests, at every optimization level, and how is each result judged? |
| [Running on QEMU](developer/notes/run-qemu.md) | What does each QEMU test suite check? |
| [RISC-V calling convention](developer/notes/calling-convention.md) | Which registers must a function save, and how large is each C type on RV32? |
| [First program on the Pico 2 W](developer/notes/pico2w-bringup.md) | How do I build the UF2 file, wire the serial line and run the first program (without the kernel) on a Raspberry Pi Pico 2 W? |

## Measurement and test records

These notes record a measurement or an experiment on a given date: the method,
the results and the limits.

| Document | Question it answers |
| --- | --- |
| [Timer handler cost](developer/notes/timer-handler-cost.md) | How many instructions does the timer handler take when many waits end in one tick? |
| [Timer handler budget](developer/notes/timer-delay-budget.md) | What is the timer handler's instruction budget, and does its worst case stay inside it? |
| [Message buffer interrupt-disabled time](developer/notes/mbf-di-budget.md) | How long does a message buffer send or receive keep interrupts disabled, and for which message sizes and waiting senders does the budget hold? |
| [Mutex interrupt-disabled time](developer/notes/mutex-di-budget.md) | How long does a mutex call keep interrupts disabled, and does the timer handler stay inside its budget when many mutex waits time out in one tick? |
| [Mailbox interrupt-disabled time](developer/notes/mailbox-di-budget.md) | How long does a mailbox send into a long queue keep interrupts disabled, and for how many messages does the budget hold? |
| [Optimization and LTO validation](developer/notes/optimization-lto-validation.md) | Do the memory copy routines and mailbox links stay correct at every optimization level, with and without link-time optimization? |
| [Semaphore order checks](developer/notes/semaphore-order-mutation.md) | Which wrong versions of the semaphore request-order rule do the tests catch? |
| [Interrupt completion checks](developer/notes/interrupt-completion-validation.md) | How do explicit and automatic interrupt exits produce one EOI per claim? |
| [Deep interrupt nesting](developer/notes/deep-interrupt-nesting-validation.md) | Do external interrupts nest three to seven levels deep correctly, and how much of the interrupt stack do they use? |
| [Pending clear checks](developer/notes/clearint-validation.md) | How does ClearInt discard the selected pending request while preserving other sources and active claims? |
| [Interrupt pending checks](developer/notes/checkint-validation.md) | How are non-destructive pending queries and their fault detection verified? |
| [Assembly entry checks](developer/notes/assembly-entry-validation.md) | Which entry, return, completion and dispatch faults do the RV32 assembly tests detect? |
| [Wake-up context checks](developer/notes/wakeup-context-mutation.md) | Which faults in the `tk_wup_tsk` context check do the tests detect? |
| [Timer wake-up and the direct switch](developer/notes/timer-direct-switch-cost.md) | How many instructions and traps did the direct switch from the timer trap save? |
| [Calls from an interrupt handler](developer/notes/isr-api-evaluation.md) | Does any call that the specification leaves to the implementation need a restriction in a handler? |
| [RV32 64-bit division](developer/notes/rv32-64-bit-division-runtime.md) | Why must the timer keep its add-and-compare loop when it counts tick edges? |
| [Semihosting experiment](developer/notes/semihosting-experiment.md) | Does semihosting work on QEMU virt, and should the test runner use it? |
| [APT cache experiment](developer/notes/kernel-ci-apt-cache.md) | Does caching the APT packages shorten the tool installation in Kernel CI? |
| [Container image experiment](developer/notes/kernel-ci-container-image.md) | Can Kernel CI take its build tools from a prebuilt container image? |
