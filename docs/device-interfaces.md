# Device driver interfaces

This page is for authors of applications and of device drivers. It describes the
interfaces that the headers in `include/device/` define. An application and a
driver that follow the same interface work together.

The kernel library contains no driver for them.
[examples/serial](../examples/serial/README.md) has one for the serial port.
[Device management](kernel/behavior/devices.md) describes how to register a
driver, and the calls that an application uses.

The names and the attribute data numbers are those of the μT-Kernel 3.0
reference implementation.

## Rules for all interfaces

- A `start` of 0 or more selects the data of the device. A negative `start` is
  an attribute data number.
- An attribute data number that the driver does not support is `E_PAR`. So is a
  read of a write-only attribute, and a write of a read-only one.
- For an attribute, a `size` of 0 transfers nothing and gives the size of the
  attribute in `asize`. A `size` that is smaller than the attribute is `E_PAR`.

## Serial port

Include `<device/dev_ser.h>`.

### Serial device

The physical device name is `ser` and one letter for the port: `sera`, `serb`
and so on. The device has no subunits. In `T_DDEV`, `devatr` is `TDK_UNDEF`,
`nsub` is 0 and `blksz` is 1.

### Serial data

Use a `start` of 0. The unit of `size` and `asize` is one byte.

- A read ends when `size` bytes have arrived, and a write when the driver has
  taken `size` bytes.
- If the time limit passes first, the error of the request is `E_TMOUT`. `asize`
  is the number of bytes transferred until then.
- A read with a `size` of 0 gives the number of bytes that have arrived and that
  no one has read.
- A write with a `size` of 0 gives the number of bytes that the driver can take
  now without waiting.

### Serial attributes

| Data number      | Access     | Type  | Content                                                      |
| ---------------- | ---------- | ----- | ------------------------------------------------------------ |
| `TDN_SER_MODE`   | Read/write | `UW`  | Data length, stop length, parity and flow control            |
| `TDN_SER_SPEED`  | Read/write | `UW`  | Speed in bits per second                                     |
| `TDN_SER_SNDTMO` | Read/write | `TMO` | Time limit for the driver to take the next byte, in ms       |
| `TDN_SER_RCVTMO` | Read/write | `TMO` | Time limit for the next byte to arrive, in ms                |
| `TDN_SER_COMERR` | Read       | `UW`  | Errors since the last read of this attribute                 |
| `TDN_SER_BREAK`  | Write      | `UW`  | A value other than 0 starts a break condition, and 0 ends it |

- The initial values belong to the driver. Set each attribute that your
  application depends on.
- A mode or a speed that the hardware cannot do is `E_PAR`.
- The time limits start again with each byte. `TMO_FEVR` waits without a limit.
- Reading `TDN_SER_COMERR` with a `size` of 0 does not clear the errors.

`TDN_SER_MODE` is the OR of one value from each of the first three rows, and of
the flow controls to use:

| Part         | Values                                                         |
| ------------ | -------------------------------------------------------------- |
| Data length  | `DEV_SER_MODE_7BIT`, `DEV_SER_MODE_8BIT`                       |
| Stop length  | `DEV_SER_MODE_1STOP`, `DEV_SER_MODE_2STOP`                     |
| Parity       | `DEV_SER_MODE_PNON`, `DEV_SER_MODE_PODD`, `DEV_SER_MODE_PEVEN` |
| Flow control | `DEV_SER_MODE_RTSEN` (receiver), `DEV_SER_MODE_CTSEN` (sender) |

The bits of `TDN_SER_COMERR`:

| Bit                | Error                                     |
| ------------------ | ----------------------------------------- |
| `DEV_SER_ERR_FE`   | Framing error                             |
| `DEV_SER_ERR_PE`   | Parity error                              |
| `DEV_SER_ERR_OE`   | The hardware lost a byte (overrun)        |
| `DEV_SER_ERR_ROVR` | The receive buffer of the driver was full |

Use the names and not their values. In the reference implementation, the values
of the mode and error bits depend on the microcontroller. An application for it
that uses the names needs only `<device/dev_ser.h>` in its `#include` line and a
new build. One with the values as numbers does not work.

### Serial example

```c
// Opens the first serial port at 115200 bit/s with 8 data bits, no parity and
// 1 stop bit, sends a command and receives a reply, within 1 s per byte. A reply
// of fewer than size bytes is E_TMOUT, and *received is its length.
ER serial_example(UB *reply, SZ size, SZ *received) {
  *received = 0; // The command can be E_TMOUT too.
  const ID dd = tk_opn_dev((CONST UB *)"sera", TD_UPDATE);
  if (dd < E_OK) {
    return dd;
  }
  UW mode = DEV_SER_MODE_8BIT | DEV_SER_MODE_1STOP | DEV_SER_MODE_PNON;
  UW speed = 115200;
  TMO limit = 1000;
  SZ asize;
  ER er = tk_swri_dev(dd, TDN_SER_MODE, &mode, sizeof mode, &asize);
  if (er >= E_OK) {
    er = tk_swri_dev(dd, TDN_SER_SPEED, &speed, sizeof speed, &asize);
  }
  if (er >= E_OK) {
    er = tk_swri_dev(dd, TDN_SER_SNDTMO, &limit, sizeof limit, &asize);
  }
  if (er >= E_OK) {
    er = tk_swri_dev(dd, TDN_SER_RCVTMO, &limit, sizeof limit, &asize);
  }
  if (er >= E_OK) {
    er = tk_swri_dev(dd, 0, "AT\r", 3, &asize);
  }
  if (er >= E_OK) {
    er = tk_srea_dev(dd, 0, reply, size, received);
  }
  tk_cls_dev(dd, 0);
  return er;
}
```
