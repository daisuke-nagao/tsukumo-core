# Semihosting experiment on QEMU virt

Semihosting lets a program on the target ask the host, through an emulator or
a debugger, to print text or to end the run. This note records whether it
works here and whether the test runner should use it instead of the QEMU virt
test finisher in [test/finish.h](../../../test/finish.h). It works on QEMU, but
the project does not use it now (see [Decision](#decision)).

The experiment used a small ELF, the probe, that does not link the kernel. It
prints a string and then makes one of five exit calls; the probe number in the
table is the `MODE` it was built with. Its source is [below](#reproduce) and is
not in the repository.

## Result

| Probe | Call after the string                                            | With semihosting         | Without semihosting         |
| ----- | ---------------------------------------------------------------- | ------------------------ | --------------------------- |
| 1     | `SYS_EXIT`, `a1` = `0x20026` (`ADP_Stopped_ApplicationExit`)     | string printed, status 0 | trap, `mcause` 3, status 67 |
| 2     | `SYS_EXIT`, `a1` = `0x20023` (`ADP_Stopped_RunTimeErrorUnknown`) | string printed, status 1 | trap, `mcause` 3, status 67 |
| 3     | `SYS_EXIT`, `a1` = address of `{0x20026, 3}`                     | string printed, status 1 | trap, `mcause` 3, status 67 |
| 4     | `SYS_EXIT_EXTENDED`, `a1` = address of `{0x20026, 3}`            | string printed, status 3 | trap, `mcause` 3, status 67 |
| 5     | `SYS_EXIT_EXTENDED`, `a1` = address of `{0x20026, 0}`            | string printed, status 0 | trap, `mcause` 3, status 67 |

"Status" is the exit status of the QEMU process. Status 67 (0x43) comes from the
probe's own trap handler, which exits through the finisher with 0x40 plus
`mcause`.

* **Output.** `SYS_WRITE0` prints a NUL-terminated string. QEMU writes it to
  its own standard error, not to the UART on standard output.
  `-chardev file,id=sh,path=sh.txt` with `chardev=sh` in `-semihosting-config`
  sends it to a file instead.
* **Exit on RV32.** QEMU treats RV32 as the 32-bit form: `SYS_EXIT` takes the
  reason code itself in `a1`, not the address of a block. Only
  `ADP_Stopped_ApplicationExit` gives status 0, and every other reason gives 1.
  The address of a block is read as an unknown reason (probe 3). To return
  another code, use `SYS_EXIT_EXTENDED` (0x20) with the address of
  `{reason, code}` (probe 4).
* **Without semihosting.** The `ebreak` in the call sequence raises a
  breakpoint exception (`mcause` 3) in M-mode. The program must handle the
  trap; nothing is printed and the run does not end by itself.
* **Call sequence.** `slli x0, x0, 0x1f`, `ebreak`, `srai x0, x0, 7`, with the
  operation in `a0` and its argument in `a1`. The three instructions must be
  32-bit instructions (`.option norvc`) and on one page. The probe aligns them
  to 16 bytes; with linker relaxation on, `ld.lld` refused that alignment
  ("insufficient padding bytes for R_RISCV_ALIGN"), so the probe builds with
  `-mno-relax`.

## Environment

* QEMU 11.1.0 (`v11.1.0-12130-ge470268ff4`) on Windows, the `.tools/qemu`
  build used for the recorded run.
* A second Windows run with QEMU 9.2.50 reproduced all five exit results
  with semihosting and the breakpoint result without it.
* clang 20.1.7 with `ld.lld`, `-target riscv32-unknown-none-elf
  -march=rv32imac -mabi=ilp32`.
* Not tried: the Ubuntu 26.04 QEMU package that Kernel CI installs
  (`qemu-system-riscv`). No Ubuntu machine was at hand.
* Not tried: a debugger on real hardware. OpenOCD has a semihosting switch for
  RISC-V targets, but no RV32 board is available, so its conditions are
  unknown. On hardware without a debugger attached, the `ebreak` traps as in
  the "without semihosting" column.

## Decision

Do not use semihosting for test output or for ending a test run now.

* The finisher already ends a run with any exit code from 1 to 65535
  (`FINISHER_FAIL` with the code in bits 31:16). `SYS_EXIT_EXTENDED` adds
  nothing to that.
* A run started without `-semihosting-config` traps at the first call. Every
  QEMU command line in `test/CMakeLists.txt`, the CI workflow and the manual
  instructions would need the option, and the kernel's trap handler would see
  a breakpoint where today it sees none.
* A separate output channel (standard error) is the only new ability. The
  tests read the UART today and do not need a second channel.
* The real gain would be on hardware with a debugger, where the finisher does
  not exist. That needs a board, which is the same blocker as for the
  hardware measurements.

The follow-up ticket for building semihosting into the test output and exit
paths should wait until a board and a debugger are available.

## Reproduce

Save the two files below in one directory and run `run.sh` from Git Bash.
Set `QEMU_EXECUTABLE` if your QEMU is outside `PATH`.

`semihost.S`:

```asm
/* Minimal RV32 semihosting probe for QEMU virt (-bios none).
 * MODE selects what happens after the string is written:
 *   1: SYS_EXIT, a1 = ADP_Stopped_ApplicationExit (0x20026)
 *   2: SYS_EXIT, a1 = ADP_Stopped_RunTimeErrorUnknown (0x20023)
 *   3: SYS_EXIT, a1 = pointer to {0x20026, 3}  (the 64-bit form)
 *   4: SYS_EXIT_EXTENDED (0x20), a1 = pointer to {0x20026, 3}
 *   5: SYS_EXIT_EXTENDED (0x20), a1 = pointer to {0x20026, 0}
 * A trap goes to trap_handler: it prints "TRAP mcause=<hex digit>" on the
 * UART and exits through the virt finisher with code 0x40 + mcause.
 */
#define SYS_WRITE0 0x04
#define SYS_EXIT 0x18
#define SYS_EXIT_EXTENDED 0x20
#define UART0 0x10000000
#define FINISHER 0x100000

  .option norvc
  .section .text
  .globl _start
_start:
  la t0, trap_handler
  csrw mtvec, t0
  la sp, stack_top

  li a0, SYS_WRITE0
  la a1, message
  call semihost

#if MODE == 1
  li a0, SYS_EXIT
  li a1, 0x20026
#elif MODE == 2
  li a0, SYS_EXIT
  li a1, 0x20023
#elif MODE == 3
  li a0, SYS_EXIT
  la a1, block_code3
#elif MODE == 4
  li a0, SYS_EXIT_EXTENDED
  la a1, block_code3
#elif MODE == 5
  li a0, SYS_EXIT_EXTENDED
  la a1, block_code0
#endif
  call semihost
  /* Reaching here means the exit call returned. */
  la a0, returned
  call uart_puts
  li t0, FINISHER
  li t1, 0x3333 | (0x7f << 16)
  sw t1, 0(t0)
1: wfi
  j 1b

/* The three instructions must be uncompressed and on one page. */
  .balign 16
semihost:
  slli x0, x0, 0x1f
  ebreak
  srai x0, x0, 7
  ret

uart_puts:
  li t0, UART0
2: lbu t1, 0(a0)
  beqz t1, 3f
  sb t1, 0(t0)
  addi a0, a0, 1
  j 2b
3: ret

  .balign 4
trap_handler:
  csrr s0, mcause
  la a0, trapmsg
  call uart_puts
  li t0, UART0
  andi t1, s0, 0xf
  li t2, 10
  blt t1, t2, 4f
  addi t1, t1, 'a' - 10 - '0'
4: addi t1, t1, '0'
  sb t1, 0(t0)
  li t1, '\n'
  sb t1, 0(t0)
  li t0, FINISHER
  andi t1, s0, 0x3f
  addi t1, t1, 0x40
  slli t1, t1, 16
  li t2, 0x3333
  or t1, t1, t2
  sw t1, 0(t0)
5: wfi
  j 5b

  .section .rodata
message: .asciz "semihosting: hello\n"
trapmsg: .asciz "TRAP mcause="
returned: .asciz "exit returned\n"
  .balign 4
block_code3: .word 0x20026, 3
block_code0: .word 0x20026, 0

  .section .bss
  .balign 16
  .space 1024
stack_top:
```

`run.sh`:

```bash
#!/bin/bash
# Builds semihost.S for each MODE and runs it with and without semihosting.
Q=${QEMU_EXECUTABLE:-qemu-system-riscv32}
cd "$(dirname "$0")" || exit 1
"$Q" --version | head -1
clang --version | head -1
for m in 1 2 3 4 5; do
  clang -target riscv32-unknown-none-elf -march=rv32imac -mabi=ilp32 -mno-relax \
    -nostdlib -fuse-ld=lld -Wl,-Ttext=0x80000000 -DMODE=$m \
    -o "probe$m.elf" semihost.S || { echo "build $m failed"; exit 1; }
done
for m in 1 2 3 4 5; do
  for cfg in "on" "off"; do
    if [ "$cfg" = on ]; then
      extra="-semihosting-config enable=on,target=native"
    else
      extra=""
    fi
    echo "=== MODE=$m semihosting=$cfg"
    timeout 10 "$Q" -machine virt -bios none -nographic -monitor none \
      -serial stdio $extra -kernel "probe$m.elf" < /dev/null
    echo "[exit status $?]"
  done
done
```

Output of the recorded run, with the command echo lines removed:

```text
QEMU emulator version 11.1.0 (v11.1.0-12130-ge470268ff4)
clang version 20.1.7
=== MODE=1 semihosting=on
semihosting: hello
[exit status 0]
=== MODE=1 semihosting=off
TRAP mcause=3
[exit status 67]
=== MODE=2 semihosting=on
semihosting: hello
[exit status 1]
=== MODE=2 semihosting=off
TRAP mcause=3
[exit status 67]
=== MODE=3 semihosting=on
semihosting: hello
[exit status 1]
=== MODE=3 semihosting=off
TRAP mcause=3
[exit status 67]
=== MODE=4 semihosting=on
semihosting: hello
[exit status 3]
=== MODE=4 semihosting=off
TRAP mcause=3
[exit status 67]
=== MODE=5 semihosting=on
semihosting: hello
[exit status 0]
=== MODE=5 semihosting=off
TRAP mcause=3
[exit status 67]
```
