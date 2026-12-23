# Documentation index

This index lists the documents of tsukumo-core by what you want to do, with the
question each one answers. Start with the [README](../README.md) to build the
kernel and run its tests on QEMU.

## Use the kernel

| Document | Question it answers |
| --- | --- |
| [API support status](kernel/API_Support_Status.md) | Which μT-Kernel 3.0 calls does the kernel provide? |
| [Kernel behavior](kernel/behavior.md) | What happens when startup fails, which calls work in which context, how long do mailbox calls keep interrupts disabled, and which rules does this kernel set where the specification leaves the choice to the implementation? |
| [Assembly entries](kernel/assembly-entry.md) | How do assembly tasks and external-interrupt handlers enter, call C and return? |
| [Interrupts](kernel/interrupts.md) | How do I use `DI()` and `EI()`, define an interrupt handler, and size stacks for traps and nested interrupts? |
| [Using tsukumo-core as a library](developer/library-structure.md) | How do I take the kernel into my CMake project, choose a board and the kernel limits, and what must my linker script define? |
| [TASKBALLS graphics demo](../examples/taskballs/README.md) | What do task priorities and periods look like on screen, and how do I show graphics on QEMU's `ramfb` display? |
| [HOSHIFURI example game](../examples/hoshifuri/README.md) | How do the kernel features fit together in an application, and how do I build and play the example game? |

## Understand behavior and specification conformance

| Document | Question it answers |
| --- | --- |
| [Specification review](kernel/spec-conformance-review.md) | How does each implemented call compare with the μT-Kernel 3.0 specification, and which differences and evidence gaps remain? |
| [Specification review history](kernel/spec-conformance-history.md) | Which differences were found and fixed, and when were the checks run? |

## Build, test and change the kernel

| Document | Question it answers |
| --- | --- |
| [Contributing](../CONTRIBUTING.md) | How do I set up the repository, check a change and submit a pull request? |
| [Code of conduct](../CODE_OF_CONDUCT.md) | How do we expect everyone who takes part to behave? |
| [Changelog](../CHANGELOG.md) | What changed in each release, and what has changed since the last one? |
| [Building and running the tests](developer/testing.md) | How do I run the QEMU and PC tests, at every optimization level, and how is each result judged? |
| [Running on QEMU](developer/notes/run_qemu.md) | How do I run a QEMU test suite, and what does each one check? |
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
