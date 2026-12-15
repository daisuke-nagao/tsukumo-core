# tsukumo-core

tsukumo-core is a real-time operating system (RTOS) kernel for 32-bit RISC-V,
based on the
[μT-Kernel 3.0 specification](https://tron-forum.github.io/mtk3_spec_jp/index.html)
(also written uT-Kernel 3.0). It runs on the QEMU `virt` machine and is built
on Windows with Clang.

## Status

The project is in an early stage. The kernel implements a subset of the
μT-Kernel 3.0 API: creating and starting tasks, a task ending itself, sleep,
delay, wake-up and wait release, reading a task's state and changing its
priority, semaphores, event flags, mailboxes, setting
and reading the system time, external interrupt handlers, interrupt control and
I/O port access. The
[API support status](docs/kernel/API_Support_Status.md) lists which calls
exist. The goal is to implement more of the μT-Kernel 3.0 API.

- Target: RV32 (`rv32imac`, `ilp32` ABI), a single hart (hardware thread)
- Emulator: QEMU `virt` machine
- Build hosts: Windows and Linux, with Clang as the compiler. Linux builds are
  verified by Kernel CI on Ubuntu 26.04.

## Requirements

- Windows or Linux
- Clang, with the LLD linker (`cmake/toolchain.cmake` links with `-fuse-ld=lld`). On
  Ubuntu 26.04, the Kernel CI image installs `clang-21`, `lld-21`, and `llvm-21`.
- CMake 3.22 or later
- Ninja (the presets use the Ninja generator)
- QEMU (`qemu-system-riscv32`), to run the kernel and the tests. The Kernel CI
  image installs it with the `qemu-system-riscv` package.

The first configure of each build directory downloads the Unity test framework,
so it needs network access.
[Building and running the tests](docs/developer/testing.md#configure-without-network-access)
explains how to configure without it.

## Build

1. Clone the repository:

   ```shell
   git clone https://github.com/daisuke-nagao/tsukumo-core.git
   cd tsukumo-core
   ```

2. Configure the build with a preset. The preset selects the RISC-V toolchain.
   A plain `cmake ..` has no toolchain and builds only the PC unit tests.

   ```shell
   cmake --preset debug
   ```

3. Build the project. The build directory is `build/debug`, inside the
   repository and ignored by Git.

   ```shell
   cmake --build --preset debug
   ```

## Use the kernel in your project

The kernel is a library for your CMake project. Take it in with
`add_subdirectory()`, link `tsukumo-core::kernel`, define `usermain()`, and link
your executable with the linker script of your board:

```cmake
set(TSUKUMO_BOARD_DIR ${CMAKE_CURRENT_SOURCE_DIR}/board)    # optional
set(TSUKUMO_CONFIG_DIR ${CMAKE_CURRENT_SOURCE_DIR}/config)  # optional
add_subdirectory(external/tsukumo-core)
target_link_libraries(my-app.elf PRIVATE tsukumo-core::kernel)
target_link_options(my-app.elf PRIVATE LINKER:-T,${TSUKUMO_BOARD_DIR}/linker.ld)
```

The board (`tsukumo_board.h` and `linker.ld`, QEMU virt by default), the kernel limits
(`tsukumo_config.h`) and the toolchain are yours to choose. See
[Using tsukumo-core as a library](docs/developer/library-structure.md).

## Run the tests

The kernel is a library, so the build makes no kernel image to boot. Each test
suite is an ELF that runs on QEMU.

After the build above, run the QEMU tests:

```shell
ctest --test-dir build/debug --output-on-failure --no-tests=error
```

To run the PC unit tests, which need no QEMU and no RISC-V toolchain:

```shell
cmake --preset host
cmake --build --preset host
ctest --preset host
```

[Building and running the tests](docs/developer/testing.md) explains how CTest
judges each suite, how to run the tests at every optimization level, and what
the PC tests cover.

## Documentation

The [documentation index](docs/README.md) lists every document by the question
it answers. The main ones are:

- [API support status](docs/kernel/API_Support_Status.md): which μT-Kernel 3.0
  calls exist.
- [Kernel behavior](docs/kernel/behavior.md): startup failure, which calls work
  in which context, and how long mailbox calls keep interrupts disabled.
- [Interrupts](docs/kernel/interrupts.md): `DI()` and `EI()`, interrupt
  handlers, the interrupt stack and nested interrupts.
- [Specification review](docs/kernel/spec-conformance-review.md): how each
  implemented call compares with the specification.
- [Building and running the tests](docs/developer/testing.md).

## Contributing

Fork the repository and open a pull request, or open an issue in the issue
tracker for a bug or a suggestion.

By submitting a contribution, you agree that it is provided under the same MIT
License as the project (see [LICENSE](LICENSE)).

See [CONTRIBUTING.md](CONTRIBUTING.md) for how to set up, test and submit a
change. Everyone who takes part follows the
[code of conduct](CODE_OF_CONDUCT.md). [CHANGELOG.md](CHANGELOG.md) lists the
changes of each release and those not yet released.

## License

This project is licensed under the MIT License. See the [LICENSE](LICENSE) file
for details.

The tests download [Unity](https://github.com/ThrowTheSwitch/Unity) v2.6.1
(MIT License) when you configure the build. It is a test-only dependency and is
not part of the kernel.
