# Using tsukumo-core as a library

How do you take the kernel into your CMake project, what must a board directory
contain, and how do you set the kernel's limits? This page answers these
questions for developers who build their own application on tsukumo-core, and
lists the parts of the structure that are not built yet.

The kernel is a library. The build of this repository makes no kernel image to
boot; the application provides `usermain()`, its own board if it needs one, and
the final link.

## Take the kernel into your project

Your project adds the kernel as source, with `add_subdirectory()`. The kernel's
`CMakeLists.txt` sets no compiler and no linker script.

```cmake
cmake_minimum_required(VERSION 3.22)
project(my-app LANGUAGES C)

# Optional. The defaults are the QEMU virt board and the kernel's own limits.
set(TSUKUMO_BOARD_DIR ${CMAKE_CURRENT_SOURCE_DIR}/board)
set(TSUKUMO_CONFIG_DIR ${CMAKE_CURRENT_SOURCE_DIR}/config)

add_subdirectory(external/tsukumo-core)

add_executable(my-app.elf main.c)
target_link_libraries(my-app.elf PRIVATE tsukumo-core::kernel)
target_link_options(my-app.elf PRIVATE LINKER:-T,${TSUKUMO_BOARD_DIR}/linker.ld)
```

`FetchContent_MakeAvailable()` calls `add_subdirectory()`, so the same
variables work with it. [test/consumer](../../test/consumer) is a complete
example that the tests build and run on QEMU (`consumer-configure`,
`consumer-build`, `qemu-consumer` and `consumer-symbols`), with
`add_subdirectory()`.
[examples/lwip](../../examples/lwip) is a larger one: the lwIP network stack on
the kernel, which answers a UDP echo on QEMU's user-mode network.

### Toolchain

The library is built only for RISC-V: configure with a toolchain file that
makes CMake cross-compile. Without a toolchain file the library is not defined.

The toolchain is the application's choice.
[cmake/toolchain.cmake](../../cmake/toolchain.cmake) is the one that this
repository uses for its own build and tests, and an example of what the kernel
needs: Clang and LLD for `riscv32-unknown-none-elf` with `rv32imac` and `ilp32`.
[cmake/toolchain-rv64.cmake](../../cmake/toolchain-rv64.cmake) is the one for
RV64, with `rv64imac` and `lp64`. A board of your own must then have stacks for
RV64 (see [linker.ld](#linkerld)).

For an application that uses single-precision floating point on a CPU with the F
extension, [cmake/toolchain-fpu.cmake](../../cmake/toolchain-fpu.cmake) sets
`rv32imafc` instead. The kernel itself is still compiled for `rv32imac`
(`RISCV_KERNEL_MARCH`), so that it never changes a floating-point register on
its own. The ABI of both is `ilp32`, without which they would not link.
[cmake/toolchain-rv64-fpu.cmake](../../cmake/toolchain-rv64-fpu.cmake) is the one
for an RV64 CPU with the F and D extensions, for single and double precision:
`rv64imafdc` for the application, `rv64imac` for the kernel, and `lp64` for both.

A toolchain file of your own for such a CPU must set `RISCV_MARCH` and
`RISCV_KERNEL_MARCH` as these two do, also without `TKERNEL_SUPPORT_FPU`. The
kernel does not compile with the F extension.

### What the application must do

- Define `void usermain(INT stacd)`. The kernel's initial task calls it. There
  is no default, so a missing definition is a link error.
- Link with a linker script of its own choice, usually the board's. The library
  does not pass `-T`.
- Compile with `-ffreestanding`, and with `-nostdinc` unless the code needs the
  compiler's own headers (`<stddef.h>`, `<stdint.h>`). The kernel and the
  consumer test use `-nostdinc`; the [lwIP example](../../examples/lwip) does
  not.

### Options

The options `TKERNEL_CHECK_CONST` and `TKERNEL_CHECK_ISR_STACK` are CMake
options of the library, both on by default. `TKERNEL_SUPPORT_FPU`, off by
default, needs a toolchain file whose `RISCV_MARCH` has the F extension:
configuring with another one fails. Set the options before `add_subdirectory()`,
or with `-D`.

When tsukumo-core is not the top-level project, its tests are off. Set
`TSUKUMO_CORE_BUILD_TESTS` to turn them on.

## The board

A board directory provides `tsukumo_board.h` and a default `linker.ld`.
`TSUKUMO_BOARD_DIR` names it. Its default is the QEMU `virt` machine with one
hart:

- [boards/qemu-virt](../../boards/qemu-virt) for RV32;
- [boards/qemu-virt-rv64](../../boards/qemu-virt-rv64), which has larger stacks,
  if the toolchain file sets `CMAKE_SYSTEM_PROCESSOR` to `riscv64`.

The library puts the directory on its include path, so the kernel and the
application both find `<tsukumo_board.h>`. The path must be absolute, as the
example above writes it. CMake stops with an error if it is relative or if the
directory has no `tsukumo_board.h`.

To write a board of your own, copy the files of the board for the same register
width and change them. The consumer test shows a board that includes
the QEMU `virt` files and adds a marker to each.

### tsukumo_board.h

Every macro of the file expands to a plain integer literal, because the assembly
files include it: the assembler takes no suffix such as `UL` and no cast.

| Macro                                 | Meaning                                                                                                                                            |
| ------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------- |
| `TKM_BOARD_MTIME_ADDRESS`             | Address of `mtime`, the 64-bit machine timer. The high word is 4 bytes above the low one.                                                          |
| `TKM_BOARD_MTIMECMP_ADDRESS`          | Address of the `mtimecmp` of the hart that runs the kernel, laid out like `mtime`.                                                                 |
| `TKM_BOARD_MSIP_ADDRESS`              | Address of the register that raises and clears the machine software interrupt of that hart. See [Software interrupt](#software-interrupt).         |
| `TKM_BOARD_MSIP_SET`                  | The value that raises the interrupt when written to that register.                                                                                 |
| `TKM_BOARD_MSIP_CLEAR`                | The value that clears it.                                                                                                                          |
| `TKM_BOARD_PLIC_BASE_ADDRESS`         | Base address of the PLIC, the platform-level interrupt controller. The kernel uses context 0, the machine-mode external interrupt of hart 0.       |
| `TKM_BOARD_PLIC_SOURCE_COUNT`         | Number of PLIC sources. Source 0 does not exist, so the sources are 1 to the count minus 1.                                                        |
| `TKM_BOARD_PLIC_MAX_PRIORITY`         | Highest PLIC priority. The priorities are 1 to this value.                                                                                         |
| `TKM_BOARD_XH3IRQ_SOURCE_COUNT`       | Number of IRQs of Xh3irq, the interrupt controller of Hazard3. IRQ 0 exists, so the IRQs are 0 to the count minus 1.                               |
| `TKM_BOARD_XH3IRQ_MAX_PRIORITY`       | Highest Xh3irq priority. The levels of `EnableInt` are 1 to this value.                                                                            |
| `TKM_BOARD_RP2350_TIMER_BASE_ADDRESS` | Address of a TIMER block of the RP2350 whose four alarms are the [physical timers](../kernel/behavior/physical-timers.md). Optional. Needs Xh3irq. |
| `TKM_BOARD_RP2350_TIMER_FIRST_INTNO`  | Interrupt number of the first alarm of that block.                                                                                                 |
| `TKM_BOARD_GOLDFISH_RTC_BASE_ADDRESS` | Address of the goldfish RTC of QEMU, whose alarm is the physical timer. Optional. Needs a PLIC.                                                    |
| `TKM_BOARD_GOLDFISH_RTC_INTNO`        | Interrupt number of the RTC.                                                                                                                       |
| `TKM_BOARD_RAM_BASE_ADDRESS`          | Address of the first byte of the RAM of the machine.                                                                                               |
| `TKM_BOARD_RAM_SIZE`                  | Size of that RAM in bytes. See [RAM size](#ram-size).                                                                                              |
| `TKM_BOARD_MTIME_FREQUENCY`           | Frequency of `mtime` in Hz. The kernel tick is 10 ms, so this must be a multiple of 100.                                                           |

The register layout inside the PLIC is the same on every board and is not
configurable.

The macros also tell the kernel which interrupt controller the board has. A
board defines the three `TKM_BOARD_PLIC_*` macros or the two
`TKM_BOARD_XH3IRQ_*` macros. Both sets together are a compile error. With
neither, the kernel has no interrupt management. See [Boards without a
PLIC](../kernel/interrupts.md#boards-without-a-plic) for what each kind of board
provides. Support for another controller may set the service profile macros to
true only under [these
conditions](../kernel/interrupts.md#when-a-profile-macro-may-become-true).

The repository has three boards: `boards/qemu-virt`, `boards/qemu-virt-rv64` and
[boards/pico2w](../../boards/pico2w), the Raspberry Pi Pico 2 W, which has
Xh3irq. No automatic test runs the kernel on the Pico 2 W:
[Kernel on the Pico 2 W](notes/pico2w-bringup.md) says how to run it by hand.

#### Software interrupt

- Bit 0 of the register at `TKM_BOARD_MSIP_ADDRESS` must read as 1 while the
  interrupt is raised. The kernel ignores the other bits.
- After a write of `TKM_BOARD_MSIP_SET`, `mip.MSIP` must become 1. The kernel
  waits for it, with interrupts disabled, each time it asks for a task switch.

#### RAM size

`TKM_BOARD_RAM_SIZE` is the memory that the machine has, not the part that
`linker.ld` uses. The RAM must end below 4 GiB. `SetCacheMode()` with `CM_CONT`
treats this RAM as the only block of contiguous memory.

### linker.ld

The kernel's assembly and C code use these linker symbols and sections. Your
linker script must define them.

| Symbol or section             | What the kernel needs                                                                               |
| ----------------------------- | --------------------------------------------------------------------------------------------------- |
| `_start`, in section `.reset` | The kernel entry point. [Board startup](#entry-point) must transfer control here.                   |
| `__global_pointer$`           | The value of `gp`, for linker relaxation.                                                           |
| `_stack_end`                  | The top of the boot stack, which the kernel starts on.                                              |
| `_bss_start`, `_bss_end`      | The range that the kernel clears at boot.                                                           |
| `_isr_stack_end`              | The top of the interrupt stack, which every external-interrupt handler shares.                      |
| `_isr_stack_guard`            | The start of the guard: `TKMC_ISR_STACK_GUARD_BYTES` (16) bytes directly below the interrupt stack. |

[boards/qemu-virt/linker.ld](../../boards/qemu-virt/linker.ld) places the
interrupt stack after the boot stack. An overflow of the interrupt stack then
reaches the boot stack, which nothing uses after boot, and not the kernel's
tables.

That script gives the interrupt stack 2048 bytes, sized for the seven nesting
levels of the priorities 1 to 7. A board whose `TKM_BOARD_PLIC_MAX_PRIORITY` is
above 7 needs a larger stack. The scripts of `boards/pico2w` give it 5120 bytes
for the 15 priorities of Xh3irq. The one of `boards/qemu-virt-rv64` gives it 4096
bytes for the same seven levels, because an RV64 register takes twice the room.
Each script also defines `_isr_stack_start`, which
the tests use. [Interrupts](../kernel/interrupts.md#interrupt-stack) gives the
size of the interrupt stack and the reason for its layout.

#### Entry point

- On QEMU `virt` the machine starts at the first byte of RAM.
- On the Pico 2 W the boot ROM reads the entry point from the IMAGE_DEF block,
  which comes first. The [two-task example](notes/pico2w-bringup.md#flash-build)
  uses `linker.ld` and enters `_start` directly by default (`PICO2W_BOOT=sram`).
  With `PICO2W_BOOT=flash`, [linker_flash.ld](../../boards/pico2w/linker_flash.ld)
  places code and constants in Flash. The example's `_flash_start` copies
  `.data` and `.sdata` into SRAM before entering `_start`. Flash boot has not
  been verified on hardware.

## Kernel modules that are linked only when used

The kernel library is a static library, and the linker takes an object file out
of a static library only when the application refers to a symbol in it. The
kernel uses this to leave out the modules that the application does not use:

| Module                                                                                     | Linked when the application calls                                                                                                                                                                                                                                 |
| ------------------------------------------------------------------------------------------ | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Event flags (`event_flag.c`)                                                               | `tk_cre_flg`, `tk_del_flg`, `tk_set_flg`, `tk_clr_flg`, `tk_wai_flg`, `tk_wai_flg_u`, `tk_ref_flg`, `td_lst_flg`, `td_ref_flg` or `td_flg_que`                                                                                                                    |
| Mailboxes (`mailbox.c`)                                                                    | `tk_cre_mbx`, `tk_del_mbx`, `tk_snd_mbx`, `tk_rcv_mbx`, `tk_rcv_mbx_u`, `tk_ref_mbx`, `td_lst_mbx`, `td_ref_mbx` or `td_mbx_que`                                                                                                                                  |
| Semaphores (`semaphore.c`)                                                                 | `tk_cre_sem`, `tk_del_sem`, `tk_sig_sem`, `tk_wai_sem`, `tk_wai_sem_u`, `tk_ref_sem`, `td_lst_sem`, `td_ref_sem` or `td_sem_que`                                                                                                                                  |
| Message buffers (`message_buffer.c`)                                                       | `tk_cre_mbf`, `tk_del_mbf`, `tk_snd_mbf`, `tk_snd_mbf_u`, `tk_rcv_mbf`, `tk_rcv_mbf_u`, `tk_ref_mbf`, `td_lst_mbf`, `td_ref_mbf`, `td_smbf_que` or `td_rmbf_que`                                                                                                  |
| Mutexes (`mutex.c`)                                                                        | `tk_cre_mtx`, `tk_del_mtx`, `tk_loc_mtx`, `tk_loc_mtx_u`, `tk_unl_mtx`, `tk_ref_mtx`, `td_lst_mtx`, `td_ref_mtx` or `td_mtx_que`                                                                                                                                  |
| Fixed-size memory pools (`fixed_memory_pool.c`)                                            | `tk_cre_mpf`, `tk_del_mpf`, `tk_get_mpf`, `tk_get_mpf_u`, `tk_rel_mpf`, `tk_ref_mpf`, `td_lst_mpf`, `td_ref_mpf` or `td_mpf_que`                                                                                                                                  |
| Variable-size memory pools (`variable_memory_pool.c`, `mpl_best_fit.c`, `mpl_class_fit.c`) | `tk_cre_mpl`, `tk_del_mpl`, `tk_get_mpl`, `tk_get_mpl_u`, `tk_rel_mpl`, `tk_ref_mpl`, `td_lst_mpl`, `td_ref_mpl` or `td_mpl_que`                                                                                                                                  |
| Task events (`task_event.c`)                                                               | `tk_sig_tev`, `tk_wai_tev` or `tk_wai_tev_u`                                                                                                                                                                                                                      |
| System state (`system.c`)                                                                  | `tk_get_tid`, `tk_ref_ver`, `tk_ref_sys`, `tk_rot_rdq`, `tk_dis_dsp`, `tk_ena_dsp` or `td_ref_sys`                                                                                                                                                                |
| DS object names (`dsname.c`)                                                               | `td_ref_dsname` or `td_set_dsname`                                                                                                                                                                                                                                |
| System call hook registration (`svc_hook_api.c`)                                           | `td_hok_svc`                                                                                                                                                                                                                                                      |
| Task exceptions (`task_exception.c`)                                                       | `tk_def_tex`, `tk_ena_tex`, `tk_dis_tex`, `tk_ref_tex`, `tk_ras_tex`, `tk_end_tex` or `td_ref_tex`                                                                                                                                                                |
| Subsystems (`subsystem.c`)                                                                 | `tk_def_ssy`, `tk_ref_ssy`, `tk_evt_ssy`, `td_lst_ssy` or `td_ref_ssy`                                                                                                                                                                                            |
| Micro wait (`micro_wait.c`)                                                                | `WaitUsec` or `WaitNsec`                                                                                                                                                                                                                                          |
| Cache control (`cache.c`)                                                                  | `SetCacheMode` or `ControlCache`                                                                                                                                                                                                                                  |
| Power saving (`power.c`)                                                                   | `tk_set_pow`                                                                                                                                                                                                                                                      |
| System configuration information (`sysconf.c`)                                             | `tk_get_cfn` or `tk_get_cfs`                                                                                                                                                                                                                                      |
| Fast locks (`fastlock.c`)                                                                  | `CreateLock`, `DeleteLock`, `Lock` or `Unlock`                                                                                                                                                                                                                    |
| Fast multi-locks (`fastmlock.c`)                                                           | `CreateMLock`, `DeleteMLock`, `MLock`, `MLockTmo`, `MLockTmo_u` or `MUnlock`                                                                                                                                                                                      |
| Device registration (`device.c`)                                                           | `tk_def_dev`, `tk_ref_idv`, `tk_get_dev`, `tk_ref_dev`, `tk_oref_dev` or `tk_lst_dev`; also the table of `CFN_MAX_REGDEV` devices and the table of `CFN_MAX_OPNDEV` open devices                                                                                  |
| Device I/O (`deviceio.c`)                                                                  | `tk_opn_dev`, `tk_cls_dev`, `tk_rea_dev`, `tk_srea_dev`, `tk_wri_dev`, `tk_swri_dev`, `tk_wai_dev`, `tk_rea_dev_du`, `tk_srea_dev_d`, `tk_wri_dev_du`, `tk_swri_dev_d`, `tk_wai_dev_u`, `tk_sus_dev` or `tk_evt_dev`; also the table of `CFN_MAX_REQDEV` requests |
| Task registers (`regops.c`)                                                                | `tk_get_reg`, `tk_set_reg`, `td_get_reg` or `td_set_reg`                                                                                                                                                                                                          |
| Floating-point registers of a task (`fpu_regops.c`)                                        | `tk_get_cpr` or `tk_set_cpr`, with `TKERNEL_SUPPORT_FPU`                                                                                                                                                                                                          |
| System memory allocation (`kmalloc.c`)                                                     | `Kmalloc`, `Kcalloc`, `Krealloc` or `Kfree`; also the area of `TKM_KMALLOC_SIZE` bytes and the variable-size memory pools                                                                                                                                         |
| Cyclic handlers (`cyclic.c`)                                                               | `tk_cre_cyc`, `tk_del_cyc`, `tk_sta_cyc`, `tk_stp_cyc`, `tk_ref_cyc`, `tk_cre_cyc_u`, `tk_ref_cyc_u`, `td_lst_cyc`, `td_ref_cyc` or `td_ref_cyc_u`                                                                                                                |
| Alarm handlers (`alarm.c`)                                                                 | `tk_cre_alm`, `tk_del_alm`, `tk_sta_alm`, `tk_stp_alm`, `tk_ref_alm`, `tk_sta_alm_u`, `tk_ref_alm_u`, `td_lst_alm`, `td_ref_alm` or `td_ref_alm_u`                                                                                                                |
| Interrupt management (`intctl.c`)                                                          | `tk_def_int`, `td_hok_int`, `tk_ret_int`, `EnableInt`, `DisableInt`, `CheckInt`, `ClearInt`, `EndOfInt`, `SetCtrlIntLevel` or `GetCtrlIntLevel`                                                                                                                   |
| Physical timers (`ptimer.c`)                                                               | `StartPhysicalTimer`, `StopPhysicalTimer`, `GetPhysicalTimerCount`, `DefinePhysicalTimerHandler` or `GetPhysicalTimerConfig`; also `intctl.c`                                                                                                                     |

The application needs no setting for this: `add_subdirectory()` and
`target_link_libraries()` are enough. The task, timer and dispatch code is
always linked.

Linking the kernel with `--whole-archive`, or compiling its sources into your
executable, links every module.

The `minimal-app-symbols` test checks that an application that calls task APIs
only has none of these modules' symbols (see
[Other CTest tests](testing.md#other-ctest-tests)).

### Module initializers

`tkmc_start()` calls an initializer for each of these modules: event flags,
mailboxes, semaphores, message buffers, mutexes, fixed-size and variable-size
memory pools, cyclic handlers, alarm handlers and interrupt management. It calls
none for the other modules in the table above. For example:

- Task events and task exceptions keep their state in the task control blocks.
- The table of subsystems is zero at start (a priority of 0 means undefined).

`kernel/start.c` defines an empty weak version of each initializer, which does
not make the linker take the module in. When the application uses the module,
the module's own definition replaces the empty one.

### Calls from the always-linked code into modules

Code that is always linked also calls into some modules. A weak default of each
call keeps that code from linking the module. The DS object name calls do the
same, although they are linked only when used.

| Caller and why it calls                                                                                              | Module                                                                                             | Weak default in   | What the default does                                   |
| -------------------------------------------------------------------------------------------------------------------- | -------------------------------------------------------------------------------------------------- | ----------------- | ------------------------------------------------------- |
| Task code: to serve the waiters after a time-out, to release the mutexes of an ending task, and to change a priority | Semaphore, message buffer, variable-size memory pool and mutex                                     | `kernel/task.c`   | Does nothing, or answers for a task that holds no mutex |
| Dispatch: `tkmc_resume_frame()` starts the handler of a task exception in the task about to run                      | Task exception                                                                                     | `kernel/task.c`   | Returns the frame it is given                           |
| Timer handler, on every tick                                                                                         | Cyclic and alarm handlers                                                                          | `kernel/timer.c`  | Does nothing                                            |
| `td_ref_dsname()` and `td_set_dsname()`, to find the name of an object                                               | Semaphore, event flag, mailbox, mutex, message buffer, memory pools, and cyclic and alarm handlers | `kernel/dsname.c` | Answers that the object does not exist (`E_NOEXS`)      |
| External-interrupt entry in `kernel/asm/rv32/start.S`                                                                | Interrupt management                                                                               | `start.S`         | Stops the system                                        |

`tk_ret_int` has an object file of its own (`ret_int.S`) so that calling it
links the interrupt management module.

### External interrupts at boot

The first instruction of `_start` disables global interrupts (`mstatus.MIE`), so
the kernel does not depend on firmware having done it. The kernel cannot stop an
interrupt before that instruction: if firmware jumps to `_start` with MIE set
and an interrupt that is enabled in `mie` pending, the hart takes the trap
first, through the `mtvec` that firmware left. Firmware must therefore clear
MIE, or leave no enabled interrupt that can become pending, before it jumps to
`_start`.

- The boot code clears `mie.MEIE` even if firmware left it set, then sets
  `mie.MSIE` and `mie.MTIE`.
- `tkmc_init_intctl()` is the first to enable external interrupts, after
  initializing the interrupt controller.
- Without the interrupt management module, `mie.MEIE` stays clear.
- `DI()` and `EI()` are inline and do not link the module.

### System call trace wrappers

The kernel build includes `kernel/svc_trace_rename.h` before the C sources, so
calls between kernel modules bypass the public trace wrappers. Startup uses the
public entry points. Each module emits its own wrappers through
`kernel/svc_trace_wrappers.h`, so that the linker still takes in only the
modules that the application uses.

When adding a `tk_` call, keep the rename, wrapper and negative `TFN_*` code in
`<tk/dbgspt.h>` in sync. See
[trace hooks](../kernel/behavior/debugger-support.md#td_hok_svc-td_hok_dsp-and-td_hok_int).

## The configuration

The limits of the kernel are the `CFN_*` macros of
[include/sys/config.h](../../include/sys/config.h), such as `CFN_MAX_TSKID`
(tasks), `CFN_MAX_CYCID` (cyclic handlers) and `CFN_MAX_ALMID` (alarm
handlers).

To change one, put a `tsukumo_config.h` in a directory, name it with
`TSUKUMO_CONFIG_DIR`, and define the values there (the path is absolute, like
`TSUKUMO_BOARD_DIR`):

```c
#define CFN_MAX_TSKID 8
#define CFN_MAX_CYCID 1
```

### How the kernel reads the file

- With `TSUKUMO_CONFIG_DIR` set, the kernel library puts the directory on its
  include path and defines `TKM_HAS_CONFIG` for everyone who links it.
- When `TKM_HAS_CONFIG` is defined, `sys/config.h` includes
  `<tsukumo_config.h>`. A value that `tsukumo_config.h` does not define keeps
  its default. The kernel and the application therefore read the same file.
- CMake stops with an error if the directory has no `tsukumo_config.h`.

### Range checks

The kernel keeps its range checks. Each of these is a compile error:

- a `CFN_MAX_PRI` below 16
- a `CFN_MAX_INTNO` above the number of PLIC sources or of Xh3irq IRQs of the
  board
- a `TKM_PTIMER_COUNT` below 0 or above the number of
  [physical timers](../kernel/behavior/physical-timers.md#settings) of the board
- with a `TKM_PTIMER_COUNT` above 0, a `TKM_PTIMER_LEVEL` that is no level of
  `EnableInt`, or a `CFN_MAX_INTNO` that does not cover the interrupts of the
  timers

### Maker code and product ID

`tsukumo_config.h` also sets `TKM_VER_MAKER` and `TKM_VER_PRID`, the maker code
and product ID that `tk_ref_ver` reports (16 bits each). Their defaults, 0 and
0, are the identity of the TRON Forum reference code, so a product sets the
maker code that TRON Forum assigned to it.

### DS object names

`TKM_USE_DSNAME` is 0 by default. Set to 1, it gives the objects a [DS object
name](../kernel/behavior/debugger-support.md#td_ref_dsname-and-td_set_dsname)
and adds the `dsname` field of the specification to the packets of their create
calls. Only 0 and 1 compile. `TK_SUPPORT_DSNAME` follows the value.

A name takes 8 bytes of RAM in the control block of every object that the limits
allow, whether the object has a name or not. That is 864 bytes for the default
limits, and less when an application does not link every kind of object.
`test/consumer` has 32 tasks and one cyclic handler, and its `.bss` grows from
10208 to 10464 bytes.

### Size of the memory allocation area

`TKM_KMALLOC_SIZE` (8192 by default) is the size in bytes of the area of the
memory allocation library; it is not a `CFN_` setting. It is a multiple of 8, at
least 32 with `TKM_MPL_BEST_FIT` and at least 128 with any other method of the
next section.

### How a variable-size memory pool finds free memory

`TKM_MPL_ALLOCATOR` selects the method for every variable-size memory pool, and
so for the memory allocation library:

| Value                        | Method                                                                                                                                                 | File              |
| ---------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------ | ----------------- |
| `TKM_MPL_BEST_FIT` (default) | The smallest free area that fits. A call walks the areas of the pool.                                                                                  | `mpl_best_fit.c`  |
| `TKM_MPL_HALF_FIT`           | Lists of free areas by power of 2. The time of a call does not depend on the number of areas, but a free area that fits can be left unused.            | `mpl_class_fit.c` |
| `TKM_MPL_TLSF`               | As `TKM_MPL_HALF_FIT`, but 8 lists for each power of 2: less is left unused, for more bytes of records in each pool.                                   | `mpl_class_fit.c` |
| `TKM_MPL_O1HEAP`             | As `TKM_MPL_HALF_FIT`, but sizes are rounded up to a power of 2: blocks take more, but a free area of the size that a call needs is never left unused. | `mpl_class_fit.c` |
| `TKM_MPL_SYS_HEAP`           | As `TKM_MPL_HALF_FIT`, but a call first tries 3 areas that could be too small: less is left unused, and a call can take a little longer.               | `mpl_class_fit.c` |

A value that names no method does not compile. [Methods of finding free
memory](../kernel/behavior/memory-pools.md#methods-of-finding-free-memory) says
what the method changes for a caller, and [Choosing how memory pools find free
memory](../kernel/memory-allocators.md) helps you to decide.

## What is not built yet

These items were left out on purpose. Each has a trigger: the first need that
the current structure cannot meet.

| Item                                   | Start it when                                                                                                                                                                                                                                                                                 |
| -------------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| A `board.cmake` in the board directory | A board needs sources, compile options or definitions that `tsukumo_board.h` and `linker.ld` cannot give. Today the architecture options are in the toolchain file.                                                                                                                           |
| A board initialization hook            | A board must set up a clock, a UART or memory before the scheduler starts. `tkmc_start()` has no hook, so such code runs in `usermain()` after the kernel is up.                                                                                                                              |
| `install()` and `find_package()`       | A project wants a prebuilt library. See [A prebuilt library](#a-prebuilt-library).                                                                                                                                                                                                            |
| Targets other than RISC-V              | Another architecture is needed. RV64 is built from the sources in `kernel/asm/rv32` and `include/tk/asm/rv32` too: they, and `tkm_ureg` in C, follow the width of a register. The kernel also needs the machine timer, the software interrupt and the interrupt controller of a RISC-V board. |

### A prebuilt library

What the library contains depends on `tsukumo_board.h`, `tsukumo_config.h` and
the `TKERNEL_*` options. The package would therefore be one configured
build, and a change of configuration would need a new install.
