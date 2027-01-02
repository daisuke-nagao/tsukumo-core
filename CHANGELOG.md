# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added

- Add an opt-in Flash boot image for [Pico 2 W tasks](docs/developer/notes/pico2w-bringup.md#flash-build).
  SRAM remains the default. Flash boot has not been verified on hardware.
- Add TASKBALLS, an example graphics demo on QEMU's `ramfb` display in which each ball is a task, with a linker
  script of its own that adds a `.framebuffer` section to the board's (see
  [examples/taskballs/README.md](examples/taskballs/README.md))
- Add HOSHIFURI, an example terminal game that runs on QEMU and combines the serial port driver, event flags,
  semaphores and the UTC system time (see [examples/hoshifuri/README.md](examples/hoshifuri/README.md))
- Add `examples/lwip`, a port of lwIP 2.2.1 to the kernel that pings the gateway and echoes UDP on QEMU's
  user-mode network, with a test that runs it when `LWIP_DIR` names a clone of lwIP (see
  [examples/lwip/README.md](examples/lwip/README.md))
- Add `boards/pico2w`, a board definition with which the kernel builds for the Raspberry Pi Pico 2 W
  (see [docs/developer/notes/pico2w-bringup.md](docs/developer/notes/pico2w-bringup.md))
- Add `examples/pico2w-tasks`, the kernel with two tasks on the Raspberry Pi Pico 2 W, which logs over UART0
  (see [docs/developer/notes/pico2w-bringup.md](docs/developer/notes/pico2w-bringup.md))
- Add external interrupts on the Raspberry Pi Pico 2 W: `tk_def_int` for C handlers, `EnableInt`, `DisableInt` and
  `td_hok_int` (see [docs/kernel/interrupts.md](docs/kernel/interrupts.md#interrupts-on-xh3irq))
- Add `CheckInt`, `ClearInt` and `EndOfInt` on the Raspberry Pi Pico 2 W, and set `TK_SUPPORT_INTCTRL` and
  `TK_HAS_ENAINTLEVEL` there
  (see [docs/kernel/interrupts.md](docs/kernel/interrupts.md#interrupts-on-xh3irq))
- Add `SetCtrlIntLevel` and `GetCtrlIntLevel` on the Raspberry Pi Pico 2 W, and set `TK_SUPPORT_CTRLINTLEVEL` there
  (see [docs/kernel/interrupts.md](docs/kernel/interrupts.md#the-mask-level))
- Add assembly interrupt handlers on the Raspberry Pi Pico 2 W: `TA_ASM` in `tk_def_int`, `tk_ret_int` and
  `TKMC_RET_INT_ASM` (see [docs/kernel/assembly-entry.md](docs/kernel/assembly-entry.md))
- Support boards without an interrupt controller, on which the interrupt management calls are not available
  (see [docs/kernel/interrupts.md](docs/kernel/interrupts.md#boards-without-a-plic))
- Add the five physical timer calls, such as `StartPhysicalTimer`, with one timer on QEMU `virt` and four on the
  Raspberry Pi Pico 2 W (see [docs/kernel/behavior/physical-timers.md](docs/kernel/behavior/physical-timers.md))
- Add DS object names (`TA_DSNAME`, `td_ref_dsname` and `td_set_dsname`) and `TK_SUPPORT_DSNAME`, which
  `TKM_USE_DSNAME` turns on
  (see [docs/kernel/behavior/debugger-support.md](docs/kernel/behavior/debugger-support.md#td_ref_dsname-and-td_set_dsname))
- Add a build for RV64 (`rv64imac`) with the board `boards/qemu-virt-rv64` and the presets `debug-rv64` and
  `release-lto-rv64` (see [docs/developer/testing.md](docs/developer/testing.md#building-for-rv64))
- Add `TKERNEL_SUPPORT_FPU`, a CMake option with which tasks created with `TA_FPU` use the single-precision FPU
  (see [docs/kernel/behavior/floating-point.md](docs/kernel/behavior/floating-point.md))
- Support `TKERNEL_SUPPORT_FPU` on RV64 with the F and D extensions, where tasks can use double precision too
  (see [docs/kernel/behavior/floating-point.md](docs/kernel/behavior/floating-point.md#building))
- Add `tk_get_cpr` and `tk_set_cpr`, which read and write the floating-point registers of a `TA_FPU` task
  (see [docs/kernel/behavior/task-registers.md](docs/kernel/behavior/task-registers.md#floating-point-registers))
- Add an image that runs 24 kernel test suites on the Raspberry Pi Pico 2 W, and a script that judges its log
  (see [docs/developer/notes/pico2w-bringup.md](docs/developer/notes/pico2w-bringup.md#regression-image))
- Add the `api-cost` QEMU suite, which counts the instructions of one API call so that changes can be compared
  (see [docs/developer/notes/run-qemu.md](docs/developer/notes/run-qemu.md#the-api-cost-suite))
- Add the CMake option `TSUKUMO_TEST_MEASURE_DI`, with which `api-cost` measures the longest interrupt-disabled section
  (see [docs/developer/notes/run-qemu.md](docs/developer/notes/run-qemu.md#the-api-cost-suite))
- Add the common attribute data numbers of devices, such as `TDN_EVENT`, and the types `DiskInfo` and `DiskInfo_D`
  (see [docs/kernel/behavior/devices.md](docs/kernel/behavior/devices.md#common-attributes))
- Add the types of device event messages, such as `T_DEVEVT_ID`, and the event types `TDE_*`
  (see [docs/kernel/behavior/devices.md](docs/kernel/behavior/devices.md#messages-of-tdn_event))
- Add `device/dev_ser.h`, the interface of serial port drivers. The kernel has no such driver
  (see [docs/device-interfaces.md](docs/device-interfaces.md))
- Add `examples/serial`, a serial port driver for the device management calls, with a part for QEMU `virt`
  (see [examples/serial/README.md](examples/serial/README.md))
- Add the UART of the Raspberry Pi Pico 2 W to `examples/serial`. It has not run on the board yet
  (see [examples/serial/README.md](examples/serial/README.md))
- Add `TKM_MPL_ALLOCATOR`, which selects how variable-size memory pools and `Kmalloc` find free memory: best fit, as
  before, Half-Fit, TLSF, or one of two variants of Half-Fit that are named after o1heap and Zephyr's `sys_heap`
  (see [docs/kernel/behavior/memory-pools.md](docs/kernel/behavior/memory-pools.md#methods-of-finding-free-memory))

### Changed

- Change the type `VW` from `long` to `int`, which has 32 bits on RV64 too
- **Breaking:** Refuse to compile the kernel itself with the F extension: a toolchain for such a CPU must set
  `RISCV_KERNEL_MARCH` (see [docs/developer/library-structure.md](docs/developer/library-structure.md#toolchain))
- Let an interrupt of a higher level nest in a C handler that calls `EI()` on the Raspberry Pi Pico 2 W, whose
  interrupt stack is now 5120 bytes (see [docs/kernel/interrupts.md](docs/kernel/interrupts.md#interrupts-on-xh3irq))
- **Breaking:** Replace the board macro `TKM_BOARD_CLINT_BASE_ADDRESS` with the addresses of `mtime`, `mtimecmp` and
  `msip` and the values that set and clear `msip`
  (see [docs/developer/library-structure.md](docs/developer/library-structure.md#tsukumo_boardh))
- Make the micro waits and the clock calls that return an offset faster when a timer count is a whole number of ns
  (see [docs/developer/notes/optimization-trials.md](docs/developer/notes/optimization-trials.md))
- Read the machine timer once instead of twice in the microsecond clock calls and in `td_get_utc` and the other calls
  with an offset
- End the search of a variable-size memory pool at the first free area of exactly the size needed
  (see [docs/developer/notes/optimization-trials.md](docs/developer/notes/optimization-trials.md))
- Skip the conversion of the time limit to milliseconds when a device driver takes it in microseconds (`TDA_TMO_U`)
  (see [docs/developer/notes/optimization-trials.md](docs/developer/notes/optimization-trials.md))
- Skip the recalculation of the holder priority when a mutex without `TA_INHERIT` or `TA_CEILING` is locked or unlocked
  (see [docs/developer/notes/optimization-trials.md](docs/developer/notes/optimization-trials.md))
- Shorten the timer interrupt when it ends many timed waits, and lengthen the start of a wait that ends early
  (see [docs/developer/notes/optimization-trials.md](docs/developer/notes/optimization-trials.md))
- HOSHIFURI and TASKBALLS use the serial port through the device management calls
  (see [examples/serial/README.md](examples/serial/README.md))
- `examples/pico2w-tasks` uses the serial port through the device management calls and repeats what you type
  (see [docs/developer/notes/pico2w-bringup.md](docs/developer/notes/pico2w-bringup.md#expected-output))

## [0.1.0] - 2026-12-22

### Added

- Expand μT-Kernel API coverage from 34 to 220 APIs.
  See [API support status](docs/kernel/api-support-status.md).
- Add task suspension, termination, priority changes and task exceptions, plus subsystem event handling.
- Add mutexes with priority inheritance and priority ceilings, message buffers, and fixed- and variable-size memory pools.
- Add alarm and cyclic handlers, UTC clock setting and reading, uptime queries, microsecond timeouts,
  and microsecond and nanosecond busy waits.
- Add device registration, enumeration, and I/O, including 64-bit device offsets and microsecond request timeouts.
- Add debugger support for task registers, object and queue inspection, clock reads, and task, interrupt, and
  system-call hooks.
- Add system memory allocation, fast locks, system configuration queries, cache and power controls, and
  interrupt-controller priority access.
- Add `CheckInt`, `ClearInt` and `EndOfInt` for PLIC interrupts, and support RV32 assembly task and interrupt handlers.
- Add `TSK_SELF` for calls that [accept the calling task](docs/kernel/api-support-status.md#tsk_self).

### Changed

- Applications must link against `tsukumo-core::kernel`, define `usermain()` and select a linker script, such as
  `boards/qemu-virt/linker.ld`. Set `TSUKUMO_BOARD_DIR` to use a different board.
  See [library integration and board selection](docs/developer/library-structure.md).
- The toolchain file moved to `cmake/toolchain.cmake`. Presets now build in `build/<preset>`.
  Configure in a fresh build directory when upgrading.
- Link optional kernel modules only when an application uses them. Applications can override `CFN_*` limits
  in `tsukumo_config.h` by setting `TSUKUMO_CONFIG_DIR`.
- Return `E_OBJ` instead of `E_ID` when a task passes `TSK_SELF` (0) to `tk_sta_tsk`, `tk_wup_tsk` or `tk_rel_wai`.
- Return `E_NOSPT` when `tk_cre_tsk` omits `TA_USERBUF` or uses unsupported `TA_USERSTACK`.

### Removed

- Remove the empty `tsukumo-core.elf` and `.bin`, the `size` target and the `run_qemu` scripts.
- Remove C++ compiler settings from the supplied C and assembly toolchain file.

### Fixed

- Return `E_PAR` when `tk_wai_flg` combines `TWF_CLR` and `TWF_BITCLR`.
- Keep interrupts masked while the kernel completes a returning `TA_HLNG` interrupt handler, even if the handler
  returns with MIE enabled.
- Apply `TKERNEL_CHECK_CONST` consistently to the RV32 library and the applications that link it.

## [0.0.1] - 2026-11-11

### Added

- Add tasks under a preemptive priority scheduler with create, start, exit, sleep, wake up, release and delay
  (see [docs/kernel/api-support-status.md](docs/kernel/api-support-status.md))
- Add semaphores with FIFO or priority wait queues and the `TA_FIRST` and `TA_CNT` request orders
- Add event flags, and mailboxes whose messages can be ordered by priority (`TA_MPRI`)
- Add time limits on waits, counted in 10 ms ticks of the 64-bit machine timer
- Add PLIC external interrupt handling and support priority nesting up to seven
  levels. Tests cover two-level nesting.
  (see [docs/kernel/interrupts.md](docs/kernel/interrupts.md))
- Add a shared 2048-byte interrupt stack for trap-handler C code, with the initial trap frame on each task stack
- Add I/O port access through `in_b`, `in_h`, `in_w`, `in_d`, `out_b`, `out_h`, `out_w` and `out_d`
- Add debugger-visible records and replaceable hooks for a failed startup and a fatal CPU trap
  (see [docs/kernel/behavior.md](docs/kernel/behavior.md))
- Add the RV32 port (`rv32imac`, `ilp32`) for the QEMU `virt` machine, with an idle task that halts with `wfi`
- Add CMake presets for three optimization levels, with and without link-time optimization, and for the PC tests
- Add QEMU test suites for instruction-count and host-clock runs
  (see [docs/developer/testing.md](docs/developer/testing.md))
- Add PC unit tests of the kernel logic on a fake machine, built with AddressSanitizer and UBSan
- Add instruction budgets for the interrupt-disabled time of the timer handler and of a mailbox send
  (see [docs/developer/notes/timer-delay-budget.md](docs/developer/notes/timer-delay-budget.md))
- Add documentation of the kernel's behavior, its interrupts and its conformance to the μT-Kernel 3.0 specification
  (see [docs/README.md](docs/README.md))
- Add a license check (`reuse lint`) and a Markdown check (`markdownlint-cli2`) to the pre-commit hooks

[Unreleased]: https://github.com/daisuke-nagao/tsukumo-core/compare/v0.1.0...HEAD
[0.1.0]: https://github.com/daisuke-nagao/tsukumo-core/compare/v0.0.1...v0.1.0
[0.0.1]: https://github.com/daisuke-nagao/tsukumo-core/releases/tag/v0.0.1
