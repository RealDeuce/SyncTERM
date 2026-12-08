#!/usr/bin/env python3
"""Extract the US alternate character banks from local MESS/MAME ROM sets."""

import argparse
import hashlib
from pathlib import Path
from zipfile import ZipFile


# Apple II screen codes $40..$5F, in display order. $46/$47 changed on the IIgs.
MOUSETEXT = (
    0xF813, 0xF812, 0x1FBB0, 0x231B, 0x2713, 0x1FBB1, 0x1FBB2, 0x1FBB3,
    0x2190, 0x2026, 0x2193, 0x2191, 0x2594, 0x21B2, 0x2589, 0x1FBB5,
    0x1FBB6, 0x1FBB7, 0x1FBB8, 0x2500, 0x1FB7C, 0x2192, 0x2592, 0x1FB90,
    0x1FBB9, 0x1FBBA, 0x2595, 0x25C6, 0x1FB80, 0x1FBBB, 0x1FBBC, 0x258F,
)


def extract(directory, archive, member, digest, face, invert):
    with ZipFile(directory / archive) as romset:
        rom = romset.read(member)
    if hashlib.sha256(rom).hexdigest() != digest:
        raise ValueError(f"Unexpected character ROM in {archive}/{member}")

    # Toggle screen-code bit 7 to place normal printable ASCII at $20..$7E.
    # The ROM sends bit 0 first. Console rasters put the left pixel in bit 7.
    rows = [f"static const uint8_t {face}_bitmap[] = {{"]
    for glyph in range(256):
        address = (glyph ^ 0x80) * 8
        pixels = []
        for row in rom[address:address + 8]:
            bits = f"{(row ^ invert) & 0x7f:07b}"[::-1]
            pixels.append(f"0x{int(bits, 2) << 1:02x}")
        rows.append("\t" + ", ".join(pixels) + ",")
    rows += ["};", "", f"static const struct st_console_font_mapping {face}_mapping[] = {{"]
    mapping = {code: code for code in range(0x20, 0x7f)}
    mapping[0x2427] = 0x7f  # SYMBOL FOR DELETE SQUARE CHECKER BOARD FORM
    symbols = list(MOUSETEXT)
    if face == "apple_iigs":
        symbols[6:8] = (0x1FBB4, 0x1FB81)
    for i, code in enumerate(symbols):
        mapping[code] = 0xc0 + i
    for code, glyph in sorted(mapping.items()):
        rows.append(f"\t{{0x{code:04x}, 0x{glyph:02x}}},")
    return rows + ["};", ""]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bios_directory", type=Path)
    args = parser.parse_args()
    lines = ["/* Generated from US Apple II character ROMs by import_apple_fonts.py. */", ""]
    lines += extract(args.bios_directory, "apple2c.zip", "a2eealt.chr",
                     "52c3b87900ac939f6525402cab1ccfd8f8259290fc6df54da48fb4c98ae3ed0f",
                     "apple_iic", 0x7f)
    lines += extract(args.bios_directory, "apple2gs.zip", "344s0047.bin",
                     "3b5fd244527da93ef66e17f61dbe9465ce5174651b82d8e7b2ab19f75815e390",
                     "apple_iigs", 0)
    Path(__file__).with_name("st_apple_fonts.inc").write_text("\n".join(lines), encoding="ascii")


if __name__ == "__main__":
    main()
