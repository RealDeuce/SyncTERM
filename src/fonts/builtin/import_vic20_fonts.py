#!/usr/bin/env python3
"""Extract both PETSCII font banks from a local Commodore 901460-03 ROM."""
import argparse
import hashlib
from pathlib import Path


def screen_code(byte):
    if 0x20 <= byte <= 0x3f:
        return byte
    if 0x40 <= byte <= 0x5f:
        return byte - 0x40
    if 0x60 <= byte <= 0x7f:
        return byte - 0x20
    if 0xa0 <= byte <= 0xbf:
        return byte - 0x40
    if 0xc0 <= byte <= 0xfe:
        return byte - 0x80
    if byte == 0xff:
        return 0x5e
    return None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rom", type=Path)
    rom = parser.parse_args().rom.read_bytes()
    if hashlib.sha256(rom).hexdigest() != "bda280726cfe069ca70ef5e2f2d95a29f69d3950c859a12e6979464963fcf502":
        parser.error("expected VIC-20 character ROM 901460-03")
    lines = ["/* MOS 901460-03 character ROM in PETSCII byte order. See UPSTREAM.md. */",
             "static const uint8_t vic20_bitmap[2][256 * 8] = {"]
    for bank in (0, 2048):
        lines.append("\t{")
        for byte in range(256):
            code = screen_code(byte)
            rows = bytes(8) if code is None else rom[bank + 8 * code:bank + 8 * code + 8]
            lines.append("\t\t" + ", ".join(f"0x{row:02x}" for row in rows) + ",")
        lines.append("\t},")
    lines.extend(["};", ""])
    Path(__file__).with_name("st_vic20_fonts.inc").write_text("\n".join(lines), encoding="ascii")


if __name__ == "__main__":
    main()
