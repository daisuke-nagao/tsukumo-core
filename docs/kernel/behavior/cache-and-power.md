# Memory cache and power saving

This page tells you what `ControlCache` and `SetCacheMode` return and which
cache they leave alone, when the idle task calls `low_pow()`, and what `tk_set_pow`
does.

## Memory cache

The kernel controls no cache. The RAM of the boards has none, and the
specification says a system without a cache does nothing for `ControlCache`. For
RAM, `SetCacheMode` can only set `CM_OFF`, as the cache is off already. Flash on
the Raspberry Pi Pico 2 W does have a cache, which the calls
[do not reach](#the-xip-cache-of-the-pico-2-w).

| Profile item                                      | Value |
| ------------------------------------------------- | ----- |
| `TK_SUPPORT_CACHECTRL`, `TK_SUPPORT_SETCACHEMODE` | TRUE  |
| `TK_SUPPORT_WBCACHE`, `TK_SUPPORT_WTCACHE`        | FALSE |

The calls take no lock and change no state. They work in every context,
including the task-independent portion, which the specification marks as
unavailable without giving an error code.

### Size and area

Both calls return the size of the area, which is `len`, when they succeed. The
one exception is `SetCacheMode` with [`CM_CONT`](#cm_cont).

The area is checked first: a `len` below 1, or an area that ends past the last
byte of the first 4 GiB, is `E_PAR`. The limit is the same on RV32 and RV64. The
address is not checked against a memory map, except for `CM_CONT`.

### `CM_CONT`

- `SetCacheMode` with `CM_CONT` sets only the contiguous area from `addr`, and
  stops just before memory that does not exist.
- The kernel has no memory map, so it takes the RAM of the board
  (`TKM_BOARD_RAM_BASE_ADDRESS` and `TKM_BOARD_RAM_SIZE`) as the only memory: it
  returns `len`, or the number of bytes from `addr` to the end of the RAM if
  that is less.
- For an `addr` outside the RAM it returns 0, a size, as the specification
  allows, not an error.
- Without `CM_CONT` the call returns `len` wherever the area lies.
- `ControlCache` has no such rule in the specification and always returns `len`.

### The XIP cache of the Pico 2 W

The RP2350 reads its external Flash through a 16 kB cache, the XIP
(execute-in-place) cache. Reads from the window at 0x10000000 use it, so it holds
code and constants of the
[Flash build](../../developer/notes/pico2w-bringup.md#flash-build). Accesses to
the SRAM do not pass through it.

Neither call has any effect on this cache, although both succeed for an address
in Flash:

- `ControlCache` returns `len`, but the cache keeps its contents.
- `SetCacheMode` with `CM_OFF` returns `len`, but does not turn the cache off.
  With `CM_CONT` it returns 0, because Flash is outside the RAM of the board.

This matters only to a program that erases or programs the Flash, which the
kernel does not do. Such a program must invalidate the XIP cache itself
afterwards, or it can read the old contents. The RP2350 datasheet describes two
ways:

- the boot ROM function `flash_flush_cache`, for the whole cache (section
  5.4.8.8);
- a write to the maintenance window at 0x18000000, for one line of 8 bytes
  (section 4.4.1.1).

The repository has no code for either, and no test covers them.

### Modes

| Call           | Mode                                                          | Result                                                             |
| -------------- | ------------------------------------------------------------- | ------------------------------------------------------------------ |
| `SetCacheMode` | `CM_OFF`, with `CM_CONT` if wanted                            | Succeeds                                                           |
| `SetCacheMode` | `CM_WB` or `CM_WT`                                            | `E_NOSPT`                                                          |
| `SetCacheMode` | A bit of an implementation-specific mode                      | `E_NOSPT`                                                          |
| `SetCacheMode` | The value that has both `CM_WB` and `CM_WT`; it names no mode | `E_PAR`, unless it also has an unknown bit, which is checked first |
| `ControlCache` | `CC_FLUSH`, `CC_INVALIDATE` or both                           | Succeeds and changes nothing                                       |
| `ControlCache` | 0                                                             | `E_PAR`                                                            |
| `ControlCache` | Any other bit                                                 | `E_NOSPT`                                                          |

The specification gives no values for the mode names. `include/sys/cache.h`
defines them, so a program must use the names.

### Tests

| Test                     | What it covers                                                            |
| ------------------------ | ------------------------------------------------------------------------- |
| `test/host/test_cache.c` | The sizes, the end of the address space, every mode row and the contexts. |
| `cache` QEMU suite       | The calls on a RAM area and in an alarm handler.                          |

## Power saving

The kernel has no dispatcher that runs when no task is ready, because the idle
task takes its place. While no `tk_set_pow(TPW_DISLOWPOW)` request is pending,
the idle task calls `low_pow()` with interrupts disabled. Otherwise it spins and
yields.

`TK_SUPPORT_LOWPOWER` is TRUE, and `tk_sus_dev`, which the specification ties to
it, is provided; see [Device I/O](devices.md#device-io). The kernel links
`tk_set_pow` only when a program calls it.

### Request count

`tk_set_pow(TPW_DISLOWPOW)` and `tk_set_pow(TPW_ENALOWPOW)` count the requests.
The idle task halts only at a count of 0.

- `TPW_ENALOWPOW` with none pending is `E_OBJ`.
- A `TPW_DISLOWPOW` at 65535 pending requests is `E_QOVR`. The specification
  asks for at least 255.

### Suspend

`tk_set_pow(TPW_DOSUSPEND)` masks the machine timer interrupt, calls `off_pow()`
with interrupts disabled, and then restores the timer interrupt and the
interrupt state. Only another interrupt therefore ends the suspend.

- A dispatch request that is pending ends the suspend at once. This happens when
  a caller with interrupts disabled has just made a task ready.
- The suspend leaves the request count as it was.
- The system time does not stop. The ticks that fell due are counted when the
  timer interrupt is taken again, in a loop with interrupts disabled whose
  length grows with the time suspended.
- The default `off_pow()` waits for any interrupt that is enabled. A program
  without such a source, for example one that links no interrupt management and
  enables no interrupt source, does not return from `tk_set_pow(TPW_DOSUSPEND)`.
- On a
  [board without an interrupt controller](../interrupts.md#boards-without-a-plic)
  the kernel enables only the timer and software interrupts, so there the default
  `off_pow()` returns only for a dispatch request that is already pending. A
  board that suspends defines its own `off_pow()`, which sets up what wakes it.

### Board functions

`low_pow()` and `off_pow()` are weak functions that execute `wfi`, so a board
with a real low-power or suspend mode defines its own.

- A board's `low_pow()` and `off_pow()` must be in an object file that is linked
  directly, or in a library linked with `--whole-archive`. The linker keeps the
  weak definitions of the kernel library when the board's strong definitions are
  only in a later library.
- `low_pow()` runs on the stack of the idle task, which has 512 bytes on RV32 and
  1024 on RV64.

### Errors

- A `powmode` outside 1 to 3 is `E_PAR` in every context.
- A call from an ISR or before the first task starts is `E_CTX`, because the
  specification marks the task-independent portion as unavailable without an
  error code.

### Tests

| Test                     | What it covers                                  |
| ------------------------ | ----------------------------------------------- |
| `test/host/test_power.c` | The errors, the count and the suspend sequence. |
| `power` QEMU suite       | The idle task and the suspend on the target.    |
