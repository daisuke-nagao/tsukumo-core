# Using tsukumo-core as a library

This page is for developers who build their own application on tsukumo-core. It
shows how to take the kernel into your CMake project, what a board directory
must contain, how to set the kernel's limits, and which parts of the structure
are not built yet.

The kernel is a library. The build of this repository makes no kernel image to
boot; the application provides `usermain()`, its own board if it needs one, and
the final link.

## Take the kernel into your project

The kernel is taken in as source, with `add_subdirectory()`. The toolchain is
yours: the kernel's `CMakeLists.txt` sets no compiler and no linker script.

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
`consumer-build` and `qemu-consumer`), with `add_subdirectory()`.
[examples/lwip](../../examples/lwip) is a larger one: the lwIP network stack on
the kernel, which answers a UDP echo on QEMU's user-mode network.

The library is built only for RISC-V: configure with a toolchain file that
makes CMake cross-compile. The toolchain is the application's choice.
[cmake/toolchain.cmake](../../cmake/toolchain.cmake) is the one that this
repository uses for its own build and tests, and an example of what the kernel
needs: Clang and LLD for `riscv32-unknown-none-elf` with `rv32imac` and `ilp32`.
Without a toolchain file the library is not defined.

What the application must do:

- Define `void usermain(INT stacd)`. The kernel's initial task calls it. There
  is no default, so a missing definition is a link error.
- Link with a linker script of its own choice, usually the board's. The library
  does not pass `-T`.
- Compile with `-ffreestanding`, and with `-nostdinc` unless the code needs the
  compiler's own headers (`<stddef.h>`, `<stdint.h>`). The kernel and the
  consumer test use `-nostdinc`; the [lwIP example](../../examples/lwip) does
  not.

The options `TKERNEL_CHECK_CONST` and `TKERNEL_CHECK_ISR_STACK` are CMake
options of the library, both on by default. Set them before
`add_subdirectory()`, or with `-D`.

When tsukumo-core is not the top-level project, its tests are off. Set
`TSUKUMO_CORE_BUILD_TESTS` to turn them on.

## The board

A board is a directory with two files. `TSUKUMO_BOARD_DIR` names it, and its
default is [boards/qemu-virt](../../boards/qemu-virt), the QEMU `virt` machine
with one RV32 hart. The library puts the directory on its include path, so the
kernel and the application both find `<tsukumo_board.h>`. The path must be absolute,
as the example above writes it, and CMake stops with an error if it is relative or if
the directory has no `tsukumo_board.h`.

### tsukumo_board.h

Every macro of the file expands to a plain integer literal, because the assembly files include it: the
assembler takes no suffix such as `UL` and no cast.

| Macro | Meaning |
| --- | --- |
| `TKM_BOARD_CLINT_BASE_ADDRESS` | Base address of the CLINT (`msip`, `mtimecmp`, `mtime`). |
| `TKM_BOARD_PLIC_BASE_ADDRESS` | Base address of the PLIC. The kernel uses context 0, the machine-mode external interrupt of hart 0. |
| `TKM_BOARD_PLIC_SOURCE_COUNT` | Number of PLIC sources. Source 0 does not exist, so the sources are 1 to the count minus 1. |
| `TKM_BOARD_PLIC_MAX_PRIORITY` | Highest PLIC priority. The priorities are 1 to this value. |
| `TKM_BOARD_RAM_BASE_ADDRESS` | Address of the first byte of the RAM of the machine. |
| `TKM_BOARD_RAM_SIZE` | Size of that RAM in bytes. It is the memory that the machine has, not the part that `linker.ld` uses, and it must end below 4 GiB. `SetCacheMode()` with `CM_CONT` takes it as the only block of contiguous memory. |
| `TKM_BOARD_MTIME_FREQUENCY` | Frequency of `mtime` in Hz. The kernel tick is 10 ms, so this must be a multiple of 100. |

The register layout inside the CLINT and the PLIC is the same on every board
and is not configurable.

### linker.ld

The kernel's assembly and C code use these linker symbols and sections. Your
linker script must define them.

| Symbol or section | What the kernel needs |
| --- | --- |
| `_start`, in section `.reset` | The entry point. The code in `.reset` must be at the first byte of RAM, where the machine starts. |
| `__global_pointer$` | The value of `gp`, for linker relaxation. |
| `_stack_end` | The top of the boot stack, which the kernel starts on. |
| `_bss_start`, `_bss_end` | The range that the kernel clears at boot. |
| `_isr_stack_end` | The top of the interrupt stack, which every external-interrupt handler shares. |
| `_isr_stack_guard` | The start of the guard: `TKMC_ISR_STACK_GUARD_BYTES` (16) bytes directly below the interrupt stack. |

[boards/qemu-virt/linker.ld](../../boards/qemu-virt/linker.ld) places the
interrupt stack after the boot stack, so that an overflow of the interrupt
stack reaches the boot stack, which nothing uses after boot, and not the
kernel's tables. The 2048 bytes are sized for the seven nesting levels of the
priorities 1 to 7, so a board with a higher highest priority needs a larger
stack. The script also defines `_isr_stack_start`, which the tests use.
[Interrupts](../kernel/interrupts.md#interrupt-stack) gives the size of the
interrupt stack and the reason for its layout.

To write a board of your own, copy the files of `boards/qemu-virt` and change
them. The consumer test shows a board that includes the QEMU `virt` files and
adds a marker to each.

## Kernel modules that are linked only when used

The kernel library is a static library, and the linker takes an object file out
of a static library only when the application refers to a symbol in it. The
kernel uses this to leave out the modules that the application does not use:

| Module | Linked when the application calls |
| --- | --- |
| Event flags (`event_flag.c`) | `tk_cre_flg`, `tk_del_flg`, `tk_set_flg`, `tk_clr_flg`, `tk_wai_flg`, `tk_wai_flg_u`, `tk_ref_flg`, `td_lst_flg`, `td_ref_flg` or `td_flg_que` |
| Mailboxes (`mailbox.c`) | `tk_cre_mbx`, `tk_del_mbx`, `tk_snd_mbx`, `tk_rcv_mbx`, `tk_rcv_mbx_u`, `tk_ref_mbx`, `td_lst_mbx`, `td_ref_mbx` or `td_mbx_que` |
| Semaphores (`semaphore.c`) | `tk_cre_sem`, `tk_del_sem`, `tk_sig_sem`, `tk_wai_sem`, `tk_wai_sem_u`, `tk_ref_sem`, `td_lst_sem`, `td_ref_sem` or `td_sem_que` |
| Message buffers (`message_buffer.c`) | `tk_cre_mbf`, `tk_del_mbf`, `tk_snd_mbf`, `tk_snd_mbf_u`, `tk_rcv_mbf`, `tk_rcv_mbf_u`, `tk_ref_mbf`, `td_lst_mbf`, `td_ref_mbf`, `td_smbf_que` or `td_rmbf_que` |
| Mutexes (`mutex.c`) | `tk_cre_mtx`, `tk_del_mtx`, `tk_loc_mtx`, `tk_loc_mtx_u`, `tk_unl_mtx`, `tk_ref_mtx`, `td_lst_mtx`, `td_ref_mtx` or `td_mtx_que` |
| Fixed-size memory pools (`fixed_memory_pool.c`) | `tk_cre_mpf`, `tk_del_mpf`, `tk_get_mpf`, `tk_get_mpf_u`, `tk_rel_mpf`, `tk_ref_mpf`, `td_lst_mpf`, `td_ref_mpf` or `td_mpf_que` |
| Variable-size memory pools (`variable_memory_pool.c`) | `tk_cre_mpl`, `tk_del_mpl`, `tk_get_mpl`, `tk_get_mpl_u`, `tk_rel_mpl`, `tk_ref_mpl`, `td_lst_mpl`, `td_ref_mpl` or `td_mpl_que` |
| Task events (`task_event.c`) | `tk_sig_tev`, `tk_wai_tev` or `tk_wai_tev_u` |
| System state (`system.c`) | `tk_get_tid`, `tk_ref_ver`, `tk_ref_sys`, `tk_rot_rdq`, `tk_dis_dsp`, `tk_ena_dsp`, `td_ref_sys`, `td_ref_dsname` or `td_set_dsname` |
| System call hook registration (`svc_hook_api.c`) | `td_hok_svc` |
| Task exceptions (`task_exception.c`) | `tk_def_tex`, `tk_ena_tex`, `tk_dis_tex`, `tk_ref_tex`, `tk_ras_tex`, `tk_end_tex` or `td_ref_tex` |
| Subsystems (`subsystem.c`) | `tk_def_ssy`, `tk_ref_ssy`, `tk_evt_ssy`, `td_lst_ssy` or `td_ref_ssy` |
| Micro wait (`micro_wait.c`) | `WaitUsec` or `WaitNsec` |
| Cache control (`cache.c`) | `SetCacheMode` or `ControlCache` |
| Power saving (`power.c`) | `tk_set_pow` |
| System configuration information (`sysconf.c`) | `tk_get_cfn` or `tk_get_cfs` |
| Fast locks (`fastlock.c`) | `CreateLock`, `DeleteLock`, `Lock` or `Unlock` |
| Fast multi-locks (`fastmlock.c`) | `CreateMLock`, `DeleteMLock`, `MLock`, `MLockTmo`, `MLockTmo_u` or `MUnlock` |
| Device registration (`device.c`) | `tk_def_dev`, `tk_ref_idv`, `tk_get_dev`, `tk_ref_dev`, `tk_oref_dev` or `tk_lst_dev`; also the table of `CFN_MAX_REGDEV` devices and the table of `CFN_MAX_OPNDEV` open devices |
| Device I/O (`deviceio.c`) | `tk_opn_dev`, `tk_cls_dev`, `tk_rea_dev`, `tk_srea_dev`, `tk_wri_dev`, `tk_swri_dev`, `tk_wai_dev`, `tk_rea_dev_du`, `tk_srea_dev_d`, `tk_wri_dev_du`, `tk_swri_dev_d`, `tk_wai_dev_u`, `tk_sus_dev` or `tk_evt_dev`; also the table of `CFN_MAX_REQDEV` requests |
| Task registers (`regops.c`) | `tk_get_reg`, `tk_set_reg`, `td_get_reg` or `td_set_reg` |
| System memory allocation (`kmalloc.c`) | `Kmalloc`, `Kcalloc`, `Krealloc` or `Kfree`; also the area of `TKM_KMALLOC_SIZE` bytes and `variable_memory_pool.c` |
| Cyclic handlers (`cyclic.c`) | `tk_cre_cyc`, `tk_del_cyc`, `tk_sta_cyc`, `tk_stp_cyc`, `tk_ref_cyc`, `tk_cre_cyc_u`, `tk_ref_cyc_u`, `td_lst_cyc`, `td_ref_cyc` or `td_ref_cyc_u` |
| Alarm handlers (`alarm.c`) | `tk_cre_alm`, `tk_del_alm`, `tk_sta_alm`, `tk_stp_alm`, `tk_ref_alm`, `tk_sta_alm_u`, `tk_ref_alm_u`, `td_lst_alm`, `td_ref_alm` or `td_ref_alm_u` |
| Interrupt management (`intctl.c`) | `tk_def_int`, `td_hok_int`, `tk_ret_int`, `EnableInt`, `DisableInt`, `CheckInt`, `ClearInt`, `EndOfInt`, `SetCtrlIntLevel` or `GetCtrlIntLevel` |

The kernel build includes `kernel/svc_trace_rename.h` before the C sources
so calls between kernel modules bypass the public trace wrappers. Startup
uses the public entry points. Each module emits its own wrappers through
`kernel/svc_trace_wrappers.h` to preserve archive selection. When adding a
`tk_` call, keep the rename, wrapper and negative `TFN_*` code in
`<tk/dbgspt.h>` in sync. See [trace hooks](../kernel/behavior.md#td_hok_svc-td_hok_dsp-and-td_hok_int).

The application needs no setting for this, and its CMake stays
`add_subdirectory()` and `target_link_libraries()`. `tkmc_start()` calls the
initializer of each of these modules except task events and task exceptions,
which keep their state in the task control blocks, and subsystems, whose table
is zero at start (a priority of 0 means undefined). `kernel/start.c` defines an
empty weak version of each initializer, which does not make the linker take the
module in; when the application uses the module, the module's own definition
replaces the empty one. The task code calls into the semaphore, message buffer,
variable-size memory pool and mutex modules too (to serve the waiters after a
time-out, to release the mutexes of an ending task, and to change a priority);
`kernel/task.c` defines a weak default of each call, which does nothing, or
answers for a task that holds no mutex, so that task.c does not link the
modules. The dispatch calls `tkmc_resume_frame()`, which starts the handler of
a task exception in the task about to run; `kernel/task.c` defines a weak
default of it that returns the frame it is given, so that the dispatch does not
link the task exception module. The timer handler calls into the cyclic
and alarm handler modules on every tick; `kernel/timer.c` defines a weak default
of each call, which does nothing, so that timer.c does not link the modules. The
external-interrupt entry in `kernel/asm/rv32/start.S` calls into the interrupt
management module; `start.S` defines a weak default of each call, which stops
the system, and `tk_ret_int` has an object file of its own (`ret_int.S`) so that
calling it links the module. The tasks, the timer and the dispatch are still
always linked.

Enter `_start` with global interrupts disabled (`mstatus.MIE` clear), as at
reset. The boot code clears `mie.MEIE` even if firmware left it set, then sets
`mie.MSIE` and `mie.MTIE`. Only `tkmc_init_intctl()` enables external interrupts,
after initializing the PLIC. Without the interrupt management module,
`mie.MEIE` stays clear. `DI()` and `EI()` are inline and do not link the module.

Linking the kernel with `--whole-archive`, or compiling its sources into your
executable, links every module.

The `minimal-app-symbols` test checks that an application that calls task APIs
only has none of these modules' symbols (see
[Other CTest tests](testing.md#other-ctest-tests)).

## The configuration

The limits of the kernel are the `CFN_*` macros of
[include/sys/config.h](../../include/sys/config.h), such as `CFN_MAX_TSKID`
(tasks), `CFN_MAX_CYCID` (cyclic handlers) and `CFN_MAX_ALMID` (alarm
handlers). To change one, put a
`tsukumo_config.h` in a directory, name it with `TSUKUMO_CONFIG_DIR`, and define
the values there (the path is absolute, like `TSUKUMO_BOARD_DIR`):

```c
#define CFN_MAX_TSKID 8
#define CFN_MAX_CYCID 1
```

With `TSUKUMO_CONFIG_DIR` set, the kernel library puts the directory on its
include path and defines `TKM_HAS_CONFIG` for everyone who links it.
`sys/config.h` includes `<tsukumo_config.h>` on that definition, and a value
that the file does not define keeps its default. The kernel and the application
therefore read the same file, and CMake stops with an error if the directory has
no `tsukumo_config.h`. The same file sets `TKM_VER_MAKER` and `TKM_VER_PRID`, the
maker code and product ID that `tk_ref_ver` reports (16 bits each). Their
defaults, 0 and 0, are the identity of the TRON Forum reference code, so a
product sets the maker code that TRON Forum assigned to it. The kernel keeps its range checks: a `CFN_MAX_PRI` below
16, or a `CFN_MAX_INTNO` above the number of PLIC sources of the board, is a
compile error. `TKM_KMALLOC_SIZE` (8192 by default) is the size in bytes of the
area of the memory allocation library; it is not a `CFN_` setting.

## What is not built yet

These items were left out on purpose. Each has a trigger: the first need that
the current structure cannot meet.

| Item | Start it when |
| --- | --- |
| A `board.cmake` in the board directory | A board needs sources, compile options or definitions that `tsukumo_board.h` and `linker.ld` cannot give. Today the architecture options are in the toolchain file. |
| A board initialization hook | A board must set up a clock, a UART or memory before the scheduler starts. `tkmc_start()` has no hook, so such code runs in `usermain()` after the kernel is up. |
| `install()` and `find_package()` | A project wants a prebuilt library. What the library contains depends on `tsukumo_board.h`, `tsukumo_config.h` and the `TKERNEL_CHECK_*` options, so the package would be one configured build, and a change of configuration would need a new install. |
| Targets other than RV32 | A second architecture is needed. The kernel's names are bound to RV32: `kernel/asm/rv32`, `include/tk/asm/rv32` and the CLINT and PLIC layout of the board. |
