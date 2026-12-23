<!--
SPDX-FileCopyrightText: 2026 Daisuke Nagao

SPDX-License-Identifier: MIT
-->

# lwIP on tsukumo-core

A small application that runs [lwIP](https://savannah.nongnu.org/projects/lwip/)
2.2.1 on the kernel, on QEMU's `virt` machine. It takes the kernel in as a
subdirectory, the way
[Using tsukumo-core as a library](../../docs/developer/library-structure.md)
describes, and shows that the threaded lwIP (`NO_SYS 0`) runs on the
semaphores, mutexes, tasks and interrupts of the kernel.

What it does, with the address `10.0.2.15` that QEMU's user-mode network gives
a guest:

- It sends an ICMP echo request to the gateway `10.0.2.2` and prints `PING OK`
  when the reply comes.
- It echoes every UDP datagram that arrives at port 7, up to 1472 bytes. QEMU forwards a port of
  the host to it (`hostfwd`), so the host can talk to it.

The features of lwIP are IPv4, ARP, ICMP, UDP and the socket API. TCP, DHCP
and DNS are off (`lwipopts.h`). A Debug build uses about 203 KiB of the 520 KiB
of RAM that the board's linker script gives.

## Build and run

lwIP is not part of this repository. Clone it and check out the tag
`STABLE-2_2_1_RELEASE`, then give the directory to CMake as `LWIP_DIR`. The
path of the toolchain file must be absolute. The build directory is outside
the repository, like the build directories of the presets. Configuring writes
two files of the lwIP clone (`src/include/lwip/init.h` and
`doc/doxygen/lwip.Doxyfile`), because lwIP's `Filelists.cmake` generates them
there; the clone must be writable, and `git status` there may show the two
files as modified (for example when the line endings differ).

```sh
cmake -S examples/lwip -B ../build/lwip -G Ninja \
  --toolchain /path/to/tsukumo-core/cmake/toolchain.cmake \
  -DCMAKE_BUILD_TYPE=Debug -DLWIP_DIR=/path/to/lwip
cmake --build ../build/lwip
qemu-system-riscv32 -machine virt -bios none -nographic \
  -global virtio-mmio.force-legacy=false \
  -netdev user,id=n0,hostfwd=udp:127.0.0.1:5007-:7 \
  -device virtio-net-device,netdev=n0 \
  -kernel ../build/lwip/lwip.elf
```

The serial port shows `LWIP READY` and then `PING OK`. From another terminal,
`echo hello | nc -u -w1 127.0.0.1 5007` gets `hello` back. The driver speaks
the modern interface of virtio-mmio only, which is why `force-legacy=false` is
there.

## Test

[test/echo.py](test/echo.py) starts QEMU, reads the serial port and sends a
datagram to the forwarded port. It checks these promises: the example boots
and prints `LWIP READY`, the guest gets a reply from the gateway, a task that
waits for a lwIP mutex lifts the lower task that holds it, datagrams of
1, 1024, 1025 and 1472 bytes (one full Ethernet frame) come back unchanged, 40
datagrams in a row all come back, and the guest never prints a line with
`:FAIL:`. When `LWIP_DIR` is set at the configuration of this repository's
build and QEMU is found, ctest runs it as `lwip-configure`, `lwip-build` and
`qemu-lwip`:

```sh
cmake --preset debug -DLWIP_DIR=/path/to/lwip
cmake --build --preset debug
ctest --test-dir build/debug -R lwip
```

The CI of this repository does not run it, because it needs the lwIP clone.

## How the port is made

| File                                               | Content                                                                                               |
| -------------------------------------------------- | ----------------------------------------------------------------------------------------------------- |
| [CMakeLists.txt](CMakeLists.txt)                   | The project: the kernel by `add_subdirectory()`, lwIP from its own `Filelists.cmake`, the executable. |
| [config/tsukumo_config.h](config/tsukumo_config.h) | The limits of the kernel for lwIP: 8 tasks, 64 semaphores.                                            |
| [lwipopts.h](lwipopts.h), [arch/](arch)            | The options of lwIP and the types of the port.                                                        |
| [sys_arch.c](sys_arch.c)                           | Semaphores, mailboxes, threads, time and critical sections on the kernel (below).                     |
| [virtio_net.c](virtio_net.c)                       | The driver of QEMU's virtio-net: queues, interrupt handler, the task that passes frames to lwIP.      |
| [libc_min.c](libc_min.c), [libc/](libc)            | The few C library functions and headers that lwIP needs, since there is no C library.                 |
| [virtio_net.h](virtio_net.h)                       | The interface of the driver: the function that initializes the network interface.                     |
| [test/echo.py](test/echo.py)                       | The test on QEMU (see Test).                                                                          |
| [main.c](main.c)                                   | `usermain()`, the network interface, the ping, the check of the mutex and the echo task.              |

The kernel has no bounded queue of pointers, so `sys_arch.c` makes one. A
semaphore is a kernel semaphore, and a mutex is a kernel mutex with priority
inheritance (`TA_INHERIT`): a task of low priority that holds the core lock of
lwIP runs at the priority of the highest task that waits for it. A mailbox is a
ring buffer with one semaphore that counts its messages and one that counts its
free slots, and `sys_arch_protect()` disables interrupts with `DI()`.

## Limits

- There is one `errno` for the whole system. The code of the example reads the
  return values of the socket functions.
- The receive path takes one frame per pbuf and drops a frame when the pool of
  pbufs is empty or the queue of the tcpip thread is full.

## Not done

TCP, DHCP and DNS; IPv6; a receive path that polls instead of using the
interrupt; a run in this repository's CI (it needs the lwIP clone and a QEMU
with the network backends).
