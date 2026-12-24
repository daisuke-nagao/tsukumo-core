# System configuration information

`tk_get_cfn()` and `tk_get_cfs()` read a constant table of names. A name has an
array of numbers or one string.

## Defined names

The kernel defines these names:

| Name                                                                                                                                          | Kind    | Value                                |
| --------------------------------------------------------------------------------------------------------------------------------------------- | ------- | ------------------------------------ |
| `TSysName`                                                                                                                                    | string  | `tsukumo-core`                       |
| `TMaxTskId`, `TMaxSemId`, `TMaxFlgId`, `TMaxMbxId`, `TMaxMtxId`, `TMaxMbfId`, `TMaxMpfId`, `TMaxMplId`, `TMaxCycId`, `TMaxAlmId`, `TMaxSsyId` | numbers | the `CFN_MAX_*ID` limit of the build |
| `TMaxSsyPri`                                                                                                                                  | numbers | `CFN_MAX_SSYPRI`                     |
| `TMaxRegDev`                                                                                                                                  | numbers | `CFN_MAX_REGDEV`                     |
| `TMaxOpnDev`                                                                                                                                  | numbers | `CFN_MAX_OPNDEV`                     |
| `TMaxReqDev`                                                                                                                                  | numbers | `CFN_MAX_REQDEV`                     |
| `TTimPeriod`                                                                                                                                  | numbers | 10, the tick in milliseconds         |

The specification names `TSysStkSz`, `TSVCLimit` and `TDEvtMbfSz` too. They are
not defined: a task brings its own stack, the kernel has no protection levels,
and it has no event message buffer for the device management.

## Reading a value

- The return value is the number of values, or the length of the string, even
  if it exceeds `max`. A `max` of 0 only counts.
- Up to `max` values or characters are stored.
- `tk_get_cfs()` appends a `'\0'` only if the string is shorter than `max`.
- A name that is not defined, a NULL name, or a name that has the other kind of
  data is `E_NOEXS`, and nothing is stored.
- A negative `max` or a NULL array stores nothing, as a `max` of 0 does.
- The calls read constant data, so they work in every context, including the
  task-independent portion, which the specification marks as unavailable without
  giving an error code.
- The kernel links the calls only when a program uses them.

## Tests

| Test                              | What it covers                                                                                                                                           |
| --------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `test/host/test_sysconf.c`        | Every name, the rules for `max` and the NUL, the errors and the contexts.                                                                                |
| `test/host/test_sysconf_limits.c` | Builds `kernel/sysconf.c` again with a different limit for every object, because the default limits repeat (16 four times, 8 four times, 4 three times). |
| `sysconf` QEMU suite              | The values on the target, the tick and a call in an alarm handler.                                                                                       |
