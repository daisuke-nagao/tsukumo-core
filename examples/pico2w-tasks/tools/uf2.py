# SPDX-FileCopyrightText: 2026 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

"""Convert a raw binary into a UF2 file that the RP2350 boot ROM runs from SRAM.

    uv run uf2.py <in.bin> <out.uf2> [--base 0x20000000]
    uv run uf2.py --self-test

The family ID is the RISC-V one. The boot ROM accepts only blocks with a
256-byte payload and the family-ID flag, so both are fixed.
"""

import argparse
import struct
import sys

MAGIC_START0 = 0x0A324655
MAGIC_START1 = 0x9E5D5157
MAGIC_END = 0x0AB16F30
FLAG_FAMILY_ID_PRESENT = 0x00002000
PAYLOAD_SIZE = 256
BLOCK_SIZE = 512
SRAM_BASE = 0x20000000
FAMILY_RP2350_RISCV = 0xE48BFF5A


def bin_to_uf2(data, base=SRAM_BASE):
    if not data:
        raise ValueError("empty input")
    if base < 0 or base % PAYLOAD_SIZE:
        raise ValueError("base is not a multiple of 256")
    total = -(-len(data) // PAYLOAD_SIZE)
    if base + total * PAYLOAD_SIZE > 1 << 32:
        raise ValueError("the image does not fit below 4 GiB")
    out = bytearray()
    for number in range(total):
        payload = data[number * PAYLOAD_SIZE : (number + 1) * PAYLOAD_SIZE]
        header = struct.pack(
            "<8I",
            MAGIC_START0,
            MAGIC_START1,
            FLAG_FAMILY_ID_PRESENT,
            base + number * PAYLOAD_SIZE,
            PAYLOAD_SIZE,
            number,
            total,
            FAMILY_RP2350_RISCV,
        )
        # The payload area is 476 bytes; the boot ROM reads the first 256.
        out += header + payload.ljust(476, b"\0") + struct.pack("<I", MAGIC_END)
    return bytes(out)


def parse_uf2(uf2):
    """Return the header fields and payload of every block, in file order."""
    if len(uf2) % BLOCK_SIZE:
        raise ValueError("size is not a multiple of 512")
    blocks = []
    for offset in range(0, len(uf2), BLOCK_SIZE):
        block = uf2[offset : offset + BLOCK_SIZE]
        (m0, m1, flags, addr, size, number, total, family) = struct.unpack_from(
            "<8I", block
        )
        (end,) = struct.unpack_from("<I", block, BLOCK_SIZE - 4)
        if (m0, m1, end) != (MAGIC_START0, MAGIC_START1, MAGIC_END):
            raise ValueError(f"block {offset // BLOCK_SIZE}: bad magic")
        blocks.append((flags, addr, size, number, total, family, block[32 : 32 + size]))
    return blocks


def self_test():
    # The values the boot ROM expects, written out so that a wrong constant
    # above does not agree with itself.
    header = struct.unpack_from("<8I", bin_to_uf2(bytes(1000)))
    assert header == (0x0A324655, 0x9E5D5157, 0x2000, 0x20000000, 256, 0, 4, 0xE48BFF5A)
    assert struct.unpack_from("<I", bin_to_uf2(bytes(1)), 508) == (0x0AB16F30,)
    for length in (1, 255, 256, 257, 1000):
        data = bytes(i * 7 & 0xFF for i in range(length))
        blocks = parse_uf2(bin_to_uf2(data))
        count = -(-length // PAYLOAD_SIZE)
        assert len(blocks) == count, (length, len(blocks))
        for index, (flags, addr, size, number, total, family, _) in enumerate(blocks):
            assert flags == FLAG_FAMILY_ID_PRESENT, (length, index)
            assert addr == SRAM_BASE + index * PAYLOAD_SIZE, (length, index)
            assert size == PAYLOAD_SIZE, (length, index)
            assert (number, total) == (index, count), (length, index)
            assert family == FAMILY_RP2350_RISCV, (length, index)
        joined = b"".join(block[6] for block in blocks)
        assert joined == data + bytes(count * PAYLOAD_SIZE - length), length
    # The base is the caller's, not a constant of the format.
    assert parse_uf2(bin_to_uf2(b"x", base=0x20001000))[0][1] == 0x20001000
    # The last block may end exactly at 4 GiB, and no block may pass it.
    assert bin_to_uf2(b"x", base=(1 << 32) - 256)
    bad_inputs = (
        dict(data=b""),
        dict(data=b"x", base=0x20000001),
        dict(data=b"x", base=-256),
        dict(data=bytes(257), base=(1 << 32) - 256),
    )
    for bad in bad_inputs:
        try:
            bin_to_uf2(**bad)
        except ValueError:
            continue
        raise AssertionError(f"accepted {bad}")
    print("uf2 self-test passed")


def main(argv):
    if argv == ["--self-test"]:
        return self_test()
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("input")
    parser.add_argument("output")
    parser.add_argument("--base", type=lambda s: int(s, 0), default=SRAM_BASE)
    args = parser.parse_args(argv)
    with open(args.input, "rb") as f:
        data = f.read()
    try:
        uf2 = bin_to_uf2(data, args.base)
    except ValueError as e:
        raise SystemExit(f"error: {e}")
    # Open the output after the conversion, so a failure leaves no empty file.
    with open(args.output, "wb") as f:
        f.write(uf2)


if __name__ == "__main__":
    main(sys.argv[1:])
