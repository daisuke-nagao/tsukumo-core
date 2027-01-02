# Serial port driver of the examples

This driver gives an application the device `sera`, the serial port that
[Serial port](../../docs/device-interfaces.md#serial-port) describes. It is for
one port and is not part of the kernel library.

| File                     | Content                                                            |
| ------------------------ | ------------------------------------------------------------------ |
| `ser.c`                  | The part for every UART: two rings, the handler and the attributes |
| `ser.h`                  | `ser_register()`, and `SerHw`, which describes one kind of UART    |
| `ns16550.c`, `ns16550.h` | The 16550 of QEMU `virt`, at 3.6864 MHz                            |
| `pl011.c`, `pl011.h`     | UART0 of the RP2350 (Raspberry Pi Pico 2 W), at 12 MHz             |

## Use

Compile `ser.c` and the file of your UART into the application. A task registers
the driver once and opens the device:

```c
ER er = ser_register(&ns16550);
ID dd = er < E_OK ? er : tk_opn_dev(SER_DEVICE_NAME, TD_UPDATE);
```

Do this in a task with a stack of 2048 bytes. The initial task has 512 bytes on
RV32, which is too close to what these calls need.

## Behavior

- The port starts with 115200 bit/s, 8 data bits, no parity, 1 stop bit and no
  time limits. A setting stays when the device is closed.
- The receive ring holds 64 bytes. A byte that finds it full is lost and sets
  `DEV_SER_ERR_ROVR`.
- The transmit ring holds 256 bytes. A write returns when its last byte is in
  the ring, which can be before it is sent.
- One read and one write can run at the same time. A second request in the same
  direction is `E_BUSY`. Tasks that share the port need a lock.
- `tk_rea_dev()` and `tk_wri_dev()` return only after the transfer, as the
  driver does it in its start function.
- The last close, and a new mode or speed, wait until everything is sent. They
  are `E_TMOUT` when no byte leaves for 1 s. The close then drops the rest.
- A close ends a read, a write or a new mode or speed of another task that waits
  with `E_ABORT`. One that is already complete can be `E_ID`.
- A wait that `tk_rel_wai()` ends, or that `tk_dis_wai()` forbids, ends a read or
  a write with `E_RLWAI` or `E_DISWAI`.
- A break ends with the attribute, with a new mode or speed, and at the next
  open. A close does not end it.
- RTS and CTS flow control is `E_PAR`.
- On the Raspberry Pi Pico 2 W, neither sending nor reception has been verified on
  hardware.
- A task that ends inside a transfer leaves its direction busy for good.
