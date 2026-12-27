#!/usr/bin/env python3
"""Patch Mystic BBS 1.12 A48 and A49 MIS to announce Telnet WILL BINARY.

Both versions support Linux and Windows x86 and x64. A48 also supports
Linux ARMHF and ARM64, and A49 supports Raspberry Pi 32-bit. Only the
2024-05-29 prealpha builds of A49 are recognized.

Run with Python 3 on a copy of the installed mis or mis.exe, for example

    python3 patch_mystic_telnet.py --check mis
    python3 patch_mystic_telnet.py mis
    py patch_mystic_telnet.py mis.exe

The default output is mis.patched or mis.patched.exe. Stop MIS before
swapping in the new file and keep the original for rollback. This replaces
the SEND-LOCATION request, leaves DO BINARY intact, and does not change
the server's handling of later Telnet negotiations.
"""

import argparse
import hashlib
import os
from pathlib import Path


DO_SEND_LOCATION = bytes.fromhex("ff fd 17")
WILL_BINARY = bytes.fromhex("ff fb 00")

# Sizes select a candidate only. Verify the complete original MIS image.
# File size -> (version, platform, offset of the Telnet command, SHA-256).
BUILDS = {
    # https://mysticbbs.com/downloads.html
    639464: ("A48", "Linux x86", 0x879D0,
             "ee940df68116cca319faf8959d37a52920112b191d5c683d6001a08cda43a57c"),
    702904: ("A48", "Linux x64", 0x8E460,
             "9e5405d6b11ef2f5c0b694760685ca0baf61ef563ee9a3930a0db905d62b33c8"),
    742984: ("A48", "Linux ARMHF", 0xA1138,
             "e72eb56bea38151c1e322ed23dd78aa8c4694e27e78bf2ffa55a34473d7b24f6"),
    895040: ("A48", "Linux ARM64", 0xBA018,
             "a49010be0ff48cb0ddbefeb4f19aee62cb82b70bfe5af717ce30094af917f9fa"),
    557056: ("A48", "Windows x86", 0x78DA8,
             "67feef51538f1619d3634041541003fd2e52f5b1eb25ea4a727f41d6e20f4e60"),
    711168: ("A48", "Windows x64", 0x88F20,
             "69825a115ff572e9884ca94cd18801152cd52389c34201374220aa519d0afdc2"),
    # https://mysticbbs.com/downloads/prealpha/ (2024-05-29)
    # Linux x64 support originally contributed for Jerry (StingRay).
    1708664: ("A49", "Linux x86", 0x16CBA0,
              "a91526ceeda56a97ab151092e0b8eb4888f386a9cb1d35e17173eaea3fcf3f5f"),
    1987784: ("A49", "Linux x64", 0x195650,
              "8887332b70a24ebb7c6012e6c869d2805d5d2b56d473066e13ad3d6c518c0832"),
    2125888: ("A49", "Raspberry Pi 32-bit", 0x1D2030,
              "aff36cfc2afde2e7ed286bf35d1a5bc953ce3531029b345cc45d3c41c8b383e9"),
    1532928: ("A49", "Windows x86", 0x1478D8,
              "ca1af6d99e383a10248ccb74616d15357f9a9266f24e750e4e7b44d3e303cc29"),
    2070016: ("A49", "Windows x64", 0x17A3D0,
              "696a81cb3db7916c706e635275aa022e22652a188dbe4acab0d4c0e64340f458"),
}


def identify(data):
    build = BUILDS.get(len(data))
    if build is None:
        raise ValueError("expected a supported Mystic 1.12 A48/A49 mis or mis.exe executable")
    version, platform, offset, digest = build
    command = data[offset:offset + 3]
    if command not in (DO_SEND_LOCATION, WILL_BINARY):
        raise ValueError("unexpected Telnet command at the MIS startup offset")
    # Recognize a previously patched copy only if every other byte matches.
    original = data[:offset] + DO_SEND_LOCATION + data[offset + 3:]
    if hashlib.sha256(original).hexdigest() != digest:
        raise ValueError(f"file does not match the supported Mystic 1.12 {version} MIS build")
    return version, platform, offset, command == WILL_BINARY


def write_copy(path, data, mode):
    output = path.open("xb")
    try:
        with output:
            output.write(data)
            if os.name == "posix":
                os.fchmod(output.fileno(), mode & 0o777)
    except OSError:
        path.unlink()
        raise


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("source", type=Path, help="path to mis or mis.exe")
    action = parser.add_mutually_exclusive_group()
    action.add_argument("--check", action="store_true", help="identify the build and patch status only")
    action.add_argument("-o", "--output", type=Path, help="new file to create (never overwritten)")
    args = parser.parse_args()
    source = args.source
    try:
        with source.open("rb") as stream:
            mode = os.fstat(stream.fileno()).st_mode
            data = stream.read(max(BUILDS) + 1)
        version, platform, offset, patched = identify(data)
        status = "already patched (WILL BINARY)" if patched else "original (DO SEND-LOCATION)"
        print(f"{source}: Mystic 1.12 {version} MIS, {platform}, {status} at 0x{offset:x}")
        if args.check or patched:
            return
        output = args.output or source.with_name(source.stem + ".patched" + source.suffix)
        write_copy(output, data[:offset] + WILL_BINARY + data[offset + 3:], mode)
        print(f"Created {output} with WILL BINARY and DO BINARY")
    except (OSError, ValueError) as exc:
        parser.exit(1, f"{parser.prog}: {exc}\n")


if __name__ == "__main__":
    main()
