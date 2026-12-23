# Object names

`SetOBJNAME(exinf, name)` is a macro of `<tk/tkernel.h>`. It stores up to four
ASCII characters of `name` in the variable `exinf`, so that a debugger that
shows the `exinf` of an object as characters shows the name.

## Using the macro

The caller writes the variable itself, as in `SetOBJNAME(ctsk.exinf, "TEST")`,
not a pointer to it. The macro takes no memory and no lock, calls no kernel
function and has no error, so it works in every context. It evaluates `name`
once and is one statement, so it is safe in an `if` and `else`.

The macro casts `name` to `CONST UB *`, so a plain string literal does not draw
a warning about the signedness of the pointer.

## Bytes that the macro writes

- The first four characters go to the first four bytes of the variable in order,
  so the bytes of `"TEST"` are `T`, `E`, `S`, `T` whatever the endianness.
- The copy ends at the first NUL, and the bytes of the variable that follow
  become NUL. A name of up to three characters is therefore a NUL-ended string
  in the variable.
- The macro reads no byte past the end of the string. The reference
  implementation copies four bytes always, so it reads past a shorter string.
- A name of more than four characters gives its first four, with no NUL after
  them. A function of the C library needs the NUL added, as the specification
  says.

## Size of the variable

The variable is a 32-bit one. A larger variable (a `void *` on a host with
64-bit pointers, which the PC unit tests use) keeps its other bytes. A smaller
one is overrun, and the macro does not check the size.

## Relation to DS object names

The name goes in the `exinf` of the object and nowhere else. It does not depend
on `TK_SUPPORT_DSNAME` (false) or on `TA_DSNAME`, which the create calls refuse
with `E_RSATR`. Both belong to the object names of μT-Kernel/DS
(`td_ref_dsname`), which are separate from `exinf` and which the kernel does not
have (see [td_ref_dsname and
td_set_dsname](debugger-support.md#td_ref_dsname-and-td_set_dsname)).

## Tests

| Test                                  | What it covers                                                                                                                                                                                                                             |
| ------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| `test/host/test_objname.c`            | The bytes that the macro leaves, on a variable between guard bytes and on the `exinf` of a `T_CTSK`, for names of four, fewer and more characters; the bytes of a larger variable, the evaluation of `name`, and the use as one statement. |
| `test/public_declarations/consumer.c` | Compiles the macro for RV32.                                                                                                                                                                                                               |
