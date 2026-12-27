# SPDX-FileCopyrightText: 2026 Daisuke Nagao
#
# SPDX-License-Identifier: MIT

"""Check a UF2 file and its ELF against what the RP2350 boot ROM needs.

    uv run check_image.py [--boot {sram,flash}] <image.elf> <image.uf2>
    uv run check_image.py --self-test

The boot ROM runs the UF2 only if every block is in the selected boot memory,
is an RP2350 RISC-V block, and an IMAGE_DEF block starts the image. A file that
fails one of these still copies to the board without an error, and the board
then shows the RP2350 drive again or does nothing, so each condition is checked
here. The check also compares the UF2 with the loadable segments of the ELF,
because the ROM copies the file to the addresses in its blocks and not to the
ones the linker chose.
"""

import argparse
import contextlib
import io
import struct
import sys
import tempfile
from pathlib import Path

# Python would write uf2.pyc into the source tree otherwise.
sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
import uf2 as uf2lib  # noqa: E402

SRAM_END = 0x20082000
FLASH_BASE = 0x10000000
FLASH_SIZE = 4 * 1024 * 1024
FLASH_END = FLASH_BASE + FLASH_SIZE
IMAGE_DEF_START = 0xFFFFDED3
IMAGE_DEF_END = 0xAB123579
IMAGE_TYPE_RISCV_EXE_RP2350 = 0x11010142
ENTRY_POINT_ITEM = 0x00000344
LAST_ITEM_4_WORDS = 0x000004FF
IMAGE_DEF_SIZE = 32
EM_RISCV = 243
PT_LOAD = 1


def check_image(uf2, entry, segments, boot="sram"):
    """Return the problems of the UF2 file as messages; no message means none.

    entry and segments (a list of (address, bytes) for the loadable segments)
    are those of the ELF that the file was made from.
    """
    if boot not in ("sram", "flash"):
        return [f"unknown boot mode {boot!r}"]
    if not uf2:
        return ["empty file"]
    try:
        blocks = uf2lib.parse_uf2(uf2)
    except ValueError as e:
        return [str(e)]
    errors = []
    first = blocks[0][1]
    for index, (flags, addr, size, number, total, family, _) in enumerate(blocks):
        where = f"block {index}"
        if flags != uf2lib.FLAG_FAMILY_ID_PRESENT:
            errors.append(f"{where}: flags {flags:#x} lack the family ID flag only")
        if size != uf2lib.PAYLOAD_SIZE:
            errors.append(f"{where}: payload size {size} is not 256")
        if number != index:
            errors.append(f"{where}: block number is {number}")
        if total != len(blocks):
            errors.append(f"{where}: block count is {total}, the file has {len(blocks)}")
        if family != uf2lib.FAMILY_RP2350_RISCV:
            errors.append(f"{where}: family {family:#x} is not the RISC-V one")
        if addr != first + index * uf2lib.PAYLOAD_SIZE:
            errors.append(f"{where}: address gap, {addr:#x} does not follow the block before")
    end = first + len(blocks) * uf2lib.PAYLOAD_SIZE
    image_base, image_end = (
        (FLASH_BASE, FLASH_END) if boot == "flash" else (uf2lib.SRAM_BASE, SRAM_END)
    )
    if first < image_base:
        errors.append(f"image starts below {boot} at {first:#x}")
    if end > image_end:
        errors.append(f"image ends above {boot} at {end:#x}")

    head = blocks[0][6]
    if len(head) < IMAGE_DEF_SIZE:
        return errors
    words = struct.unpack("<8I", head[:IMAGE_DEF_SIZE])
    start, image_type, entry_item, pc, sp, last, next_block, end_marker = words
    if start != IMAGE_DEF_START:
        errors.append(f"IMAGE_DEF start marker is {start:#x}, not at the image start")
    if image_type != IMAGE_TYPE_RISCV_EXE_RP2350:
        errors.append(f"image type is {image_type:#x}, not a RISC-V executable")
    if entry_item != ENTRY_POINT_ITEM:
        errors.append(f"entry item is {entry_item:#x}")
    if last != LAST_ITEM_4_WORDS or next_block != 0:
        errors.append(f"last item {last:#x} or next block {next_block:#x} is wrong")
    if end_marker != IMAGE_DEF_END:
        errors.append(f"end marker is {end_marker:#x}")
    if pc != entry:
        errors.append(f"entry in IMAGE_DEF is {pc:#x}, the ELF has {entry:#x}")
    if not first + IMAGE_DEF_SIZE <= pc < end or pc % 2:
        errors.append(f"entry {pc:#x} is not in the image after the IMAGE_DEF")
    if not uf2lib.SRAM_BASE < sp <= SRAM_END or sp % 16:
        errors.append(f"stack pointer {sp:#x} is outside sram or not 16-byte aligned")

    if not segments:
        errors.append("the ELF has no loadable segment")
    elif all(size == uf2lib.PAYLOAD_SIZE for _, _, size, *_ in blocks):
        memory = b"".join(block[6] for block in blocks)
        lowest = min(addr for addr, _ in segments)
        if lowest != first:
            errors.append(f"the file starts at {first:#x}, the lowest segment of the ELF at {lowest:#x}")
        for addr, data in segments:
            if addr < first or addr + len(data) > end:
                errors.append(f"segment at {addr:#x} lies outside the file")
            elif memory[addr - first : addr - first + len(data)] != data:
                errors.append(f"segment at {addr:#x} differs from the file")
    return errors


def read_elf(elf):
    """Return the entry address and the loadable segments (address, bytes)."""
    if len(elf) < 52 or elf[:4] != b"\x7fELF" or elf[4] != 1 or elf[5] != 1:
        raise ValueError("not a 32-bit little-endian ELF file")
    (machine,) = struct.unpack_from("<H", elf, 18)
    if machine != EM_RISCV:
        raise ValueError(f"ELF machine {machine} is not RISC-V")
    (entry,) = struct.unpack_from("<I", elf, 24)
    (phoff,) = struct.unpack_from("<I", elf, 28)
    phentsize, phnum = struct.unpack_from("<HH", elf, 42)
    segments = []
    for index in range(phnum):
        at = phoff + index * phentsize
        if phentsize < 32 or at + 32 > len(elf):
            raise ValueError("program header outside the ELF file")
        kind, offset, _, paddr, filesz, *_ = struct.unpack_from("<8I", elf, at)
        if kind != PT_LOAD or filesz == 0:
            continue
        if offset + filesz > len(elf):
            raise ValueError("segment outside the ELF file")
        segments.append((paddr, elf[offset : offset + filesz]))
    return entry, segments


def self_test():
    def patch(uf2, index, offset, value):
        out = bytearray(uf2)
        struct.pack_into("<I", out, index * uf2lib.BLOCK_SIZE + offset, value)
        return bytes(out)

    def make(entry=0x20000020, sp=SRAM_END, base=uf2lib.SRAM_BASE, length=1000):
        """Return the UF2 file and the segments of the ELF that it comes from."""
        words = [
            IMAGE_DEF_START,
            IMAGE_TYPE_RISCV_EXE_RP2350,
            ENTRY_POINT_ITEM,
            entry,
            sp,
            LAST_ITEM_4_WORDS,
            0,
            IMAGE_DEF_END,
        ]
        data = struct.pack("<8I", *words).ljust(length, b"\x13")
        return uf2lib.bin_to_uf2(data, base=base), [(base, data)]

    entry = 0x20000020
    good, segments = make()
    assert check_image(good, entry, segments) == []

    flash_entry = FLASH_BASE + 0x40
    flash_good, flash_segments = make(entry=flash_entry, base=FLASH_BASE)
    assert check_image(flash_good, flash_entry, flash_segments, boot="flash") == []

    # The checker's own constants against the literal values of the format, as
    # in uf2.py: a changed constant would otherwise pass with the good image.
    assert struct.unpack_from("<8I", good) == (
        0x0A324655, 0x9E5D5157, 0x2000, 0x20000000, 256, 0, 4, 0xE48BFF5A)
    assert (IMAGE_DEF_START, IMAGE_TYPE_RISCV_EXE_RP2350, ENTRY_POINT_ITEM) == (
        0xFFFFDED3, 0x11010142, 0x344)
    assert (LAST_ITEM_4_WORDS, IMAGE_DEF_END, SRAM_END) == (
        0x4FF, 0xAB123579, 0x20082000)

    # The image may end exactly at the end of the SRAM.
    top, top_segments = make(entry=0x20081F20, base=0x20081F00, length=256)
    assert check_image(top, 0x20081F20, top_segments) == []
    flash_top_base = FLASH_END - 256
    flash_top, flash_top_segments = make(
        entry=flash_top_base + 0x20, base=flash_top_base, length=256
    )
    assert check_image(
        flash_top, flash_top_base + 0x20, flash_top_segments, boot="flash"
    ) == []

    def block(uf2, index):
        return uf2[index * uf2lib.BLOCK_SIZE : (index + 1) * uf2lib.BLOCK_SIZE]

    flipped = bytearray(segments[0][1])
    flipped[500] ^= 1
    # Each case breaks one condition and names what the messages must say.
    cases = [
        ("family", patch(good, 1, 28, 0xE48BFF57), entry, segments),
        ("flag", patch(good, 0, 8, 0), entry, segments),
        ("size", patch(good, 0, 16, 128), entry, segments),
        ("size", patch(good, 0, 16, 16), entry, segments),
        ("block number", patch(good, 2, 20, 0), entry, segments),
        ("block count", patch(good, 0, 24, 9), entry, segments),
        ("magic", patch(good, 0, 0, 0), entry, segments),
        ("gap", block(good, 0) + block(good, 2) + block(good, 3), entry, segments),
    ]
    over, over_segments = make(base=0x20081F00)
    cases += [
        ("sram", over, entry, over_segments),
        ("below sram", patch(good, 0, 12, 0x10000000), entry, segments),
        ("image type", patch(good, 0, 32 + 4, 0x11010100), entry, segments),
        ("entry item", patch(good, 0, 32 + 8, 0x00000144), entry, segments),
        ("last item", patch(good, 0, 32 + 20, 0x000001FF), entry, segments),
        ("next block", patch(good, 0, 32 + 24, 0x20), entry, segments),
        ("end marker", patch(good, 0, 32 + 28, 0), entry, segments),
    ]
    other, other_segments = make(entry=0x20000040)
    at_def, at_def_segments = make(entry=0x20000000)
    odd, odd_segments = make(entry=0x20000021)
    outside, outside_segments = make(entry=0x20100000)
    bad_sp, bad_sp_segments = make(sp=0x20090000)
    low_sp, low_sp_segments = make(sp=0x20000000)
    odd_sp, odd_sp_segments = make(sp=0x20081FF8)
    cases += [
        ("stack", low_sp, entry, low_sp_segments),
        ("stack", odd_sp, entry, odd_sp_segments),
        ("entry", other, entry, other_segments),
        ("entry", at_def, 0x20000000, at_def_segments),
        ("entry", odd, 0x20000021, odd_segments),
        ("entry", outside, 0x20100000, outside_segments),
        ("stack", bad_sp, entry, bad_sp_segments),
        ("lowest segment", good, entry, [(0x20000100, segments[0][1])]),
        ("outside the file", good, entry, [(0x20000000, bytes(2000))]),
        ("differs", good, entry, [(0x20000000, bytes(flipped))]),
        ("loadable", good, entry, []),
        ("empty", b"", entry, segments),
    ]
    for keyword, broken, broken_entry, broken_segments in cases:
        errors = check_image(broken, broken_entry, broken_segments)
        assert errors, f"accepted a broken image: {keyword}"
        assert any(keyword in e for e in errors), (keyword, errors)

    # Flash boot rejects an SRAM destination, an out-of-range stack, an entry
    # that differs from the ELF, and an image that crosses the flash boundary.
    flash_bad_sp = patch(flash_good, 0, 32 + 16, 0x20090000)
    flash_bad_entry = patch(flash_good, 0, 32 + 12, flash_entry + 4)
    sram_delivery = uf2lib.bin_to_uf2(flash_segments[0][1], base=uf2lib.SRAM_BASE)
    flash_over, flash_over_segments = make(
        entry=FLASH_END - 0xC0, base=FLASH_END - 256, length=512
    )
    flash_cases = [
        ("stack", flash_bad_sp, flash_entry, flash_segments),
        ("entry", flash_bad_entry, flash_entry, flash_segments),
        ("flash", sram_delivery, flash_entry, flash_segments),
        ("flash", flash_over, FLASH_END - 0xC0, flash_over_segments),
    ]
    for keyword, broken, broken_entry, broken_segments in flash_cases:
        errors = check_image(broken, broken_entry, broken_segments, boot="flash")
        assert errors, f"accepted a broken flash image: {keyword}"
        assert any(keyword in e for e in errors), (keyword, errors)

    # The ELF reader: entry and segments, and the headers it refuses.
    # Three program headers: the one to read, a note (not loaded) and a
    # segment with no bytes in the file (.bss), which the reader skips.
    data = bytes(range(40))
    header = bytearray(148 + len(data))
    header[:4] = b"\x7fELF"
    header[4] = 1
    header[5] = 1
    struct.pack_into("<H", header, 18, EM_RISCV)
    struct.pack_into("<I", header, 24, 0x20000020)
    struct.pack_into("<I", header, 28, 52)
    struct.pack_into("<HH", header, 42, 32, 3)
    size = len(data)
    # The address in the file is the load address (p_paddr), which objcopy uses,
    # and not the link address (p_vaddr), which is different here.
    struct.pack_into("<8I", header, 52, PT_LOAD, 148, 0x80000000, 0x20000000, size, size, 5, 4)
    struct.pack_into("<8I", header, 84, 4, 148, 0x30000000, 0x30000000, size, size, 4, 4)
    struct.pack_into("<8I", header, 116, PT_LOAD, 148, 0x20000400, 0x20000400, 0, 100, 6, 4)
    header[148:] = data
    assert read_elf(bytes(header)) == (0x20000020, [(0x20000000, data)])
    # Class 64, no ELF magic, little endian lost, an ARM machine (40), a
    # program header table past the end and a segment past the end.
    for offset, value in ((4, 2), (0, 0), (5, 2), (18, 40), (28, 200), (68, 200)):
        bad = bytearray(header)
        if offset in (28, 68):
            struct.pack_into("<I", bad, offset, value)
        else:
            bad[offset] = value
        try:
            read_elf(bytes(bad))
        except ValueError:
            continue
        raise AssertionError(f"accepted a bad ELF header at {offset}")

    # The command line: ctest judges the check by the exit status of main().
    def make_elf(elf_entry, elf_segments):
        data_offset = 52 + 32 * len(elf_segments)
        out = bytearray(data_offset)
        out[:4] = b"\x7fELF"
        out[4] = 1
        out[5] = 1
        struct.pack_into("<H", out, 18, EM_RISCV)
        struct.pack_into("<I", out, 24, elf_entry)
        struct.pack_into("<I", out, 28, 52)
        struct.pack_into("<HH", out, 42, 32, len(elf_segments))
        for index, (addr, seg) in enumerate(elf_segments):
            struct.pack_into("<8I", out, 52 + 32 * index, PT_LOAD, data_offset, addr, addr, len(seg), len(seg), 5, 4)
            out += seg
            data_offset += len(seg)
        return bytes(out)

    with tempfile.TemporaryDirectory() as tmp:
        elf_path = Path(tmp) / "image.elf"
        uf2_path = Path(tmp) / "image.uf2"

        def run(elf_bytes, uf2_bytes, elf_file=elf_path, boot="sram"):
            elf_path.write_bytes(elf_bytes)
            uf2_path.write_bytes(uf2_bytes)
            try:
                with contextlib.redirect_stdout(io.StringIO()):
                    args = ["--boot", boot, str(elf_file), str(uf2_path)]
                    main(args if boot != "sram" else args[2:])
            except SystemExit as e:
                return e.code
            raise AssertionError("main() returned instead of exiting")

        assert run(make_elf(entry, segments), good) == 0
        assert run(make_elf(flash_entry, flash_segments), flash_good, boot="flash") == 0
        assert run(make_elf(flash_entry, flash_segments), flash_good) == 1
        assert run(make_elf(0x20000040, segments), good) == 1
        assert run(b"not an ELF file", good) == 1
        assert run(make_elf(entry, segments), good, Path(tmp) / "missing.elf") == 1
    print("check_image self-test passed")


def main(argv):
    if argv == ["--self-test"]:
        return self_test()
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--boot", choices=("sram", "flash"), default="sram")
    parser.add_argument("elf")
    parser.add_argument("uf2")
    args = parser.parse_args(argv)
    try:
        entry, segments = read_elf(Path(args.elf).read_bytes())
        errors = check_image(Path(args.uf2).read_bytes(), entry, segments, args.boot)
    except (OSError, ValueError) as e:
        errors = [str(e)]
    for error in errors:
        print(f"error: {error}")
    raise SystemExit(1 if errors else 0)


if __name__ == "__main__":
    main(sys.argv[1:])
