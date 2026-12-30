#!/usr/bin/env python3
"""Compile SyncTERM's own -T output and exercise it against a default ANSI session."""
# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

from st_terminal_conformance_test import Terminal, cell_at, click_cell, colour, connection, tile

try:
    import curses
except ImportError:
    sys.exit(77)


def cap(name, *args):
    value = curses.tigetstr(name)
    assert value is not None, name
    return curses.tparm(value, *args) if args else value


def capabilities(bitmap):
    for name in ("am", "bce", "mir", "msgr", "AX"):
        assert curses.tigetflag(name) == 1, name
    for name in ("da", "ndscr", "xenl"):
        assert curses.tigetflag(name) == 0, name
    assert curses.tigetnum("U8") == 1
    assert dict(zip(cap("acsc")[::2], cap("acsc")[1::2]))[ord("{")] == 0xe3
    assert curses.tigetnum("colors") == (256 if bitmap else 8)
    for index in range(256 if bitmap else 8):
        for side, code in (("f", 30), ("b", 40)):
            if index < 8:
                value = str(code + index)
            elif index < 16:
                value = str(code + 60 + index - 8)
            else:
                value = f"{code + 8};5;{index}"
            assert cap("seta" + side, index) == f"\x1b[{value}m".encode(), (side, index)
    assert cap("u8") == b"\x1b[=67;84;101;114;109;%[;0123456789]c"
    for mask in range(128):
        args = [(mask >> bit) & 1 for bit in range(7)] + [0, 0]
        so, ul, rev, blink, dim, bold, invis = args[:7]
        modes = [(so or bold, 1), (bitmap and dim, 2), (bitmap and ul, 4),
                 (blink, 5), (so or rev, 7), (invis, 8)]
        expected = "0" + "".join(f";{code}" for enabled, code in modes if enabled)
        assert cap("sgr", *args) == f"\x1b[{expected}m".encode(), args
    for offset, suffix in ((0, ""), (12, ";2"), (24, ";5"), (48, ";3")):
        for n, code in enumerate((11, 12, 13, 14, 15, 17, 18, 19, 20, 21, 23, 24), 1):
            if offset == 48 and n == 4:  # Alt-F4 closes the application.
                assert curses.tigetstr("kf52") is None
                continue
            assert cap(f"kf{offset + n}") == f"\x1b[{code}{suffix}~".encode()


def common(t):
    t.reply(cap("u9"), re.compile(rb"\x1b\[=67;84;101;114;109;\d+;\d+c"))
    t.check("cursor", cap("cup", 2, 4) + cap("u7"), (5, 3), expected=b"\x1b[3;5R")
    for name, start in (("cvvis", 0), ("cnorm", 14), ("cvvis", 0), ("Se", 14)):
        m = t.exchange(cap(name)).metadata
        assert (m["cursor_visible"], m["cursor_start"], m["cursor_end"], m["cursor_blink"]) == (
            True, start, 15, True)
    frame = t.check("margins", cap("smglr", 5, 69) + cap("smglp", 7) + cap("smgrp", 49))
    assert (frame.application["cterm.left_margin"], frame.application["cterm.right_margin"]) == (8, 50)
    frame = t.exchange(cap("mgc"))
    assert (frame.application["cterm.left_margin"], frame.application["cterm.right_margin"]) == (1, 80)
    # Neither the scrollback buffer nor a scrolling region feeds discarded lines back.
    t.check("reverse-index", b"TOP" + cap("ll") + cap("ind") + cap("home") + cap("ri"),
            (1, 1), [(1, 1, "   ")])
    t.check("region", cap("csr", 1, 3) + cap("cup", 3, 0) + b"END" + cap("cup", 1, 0)
            + cap("ri") + cap("dl1"), (1, 2), [(1, 4, "   ")])
    t.check("insert", b"AB" + cap("smir") + cap("cup", 0, 1) + b"X" + cap("rmir"),
            (3, 1), [(1, 1, "AXB")])
    t.check("wrap", cap("cup", 0, 79) + b"Z", (1, 2), [(80, 1, "Z")])
    frame = t.check("standout", cap("setaf", 2) + cap("smso") + b"S" + cap("rmso") + b"N")
    assert colour(frame, cell_at(frame, 0, 0), True) == 0x54ff54
    assert colour(frame, cell_at(frame, 1, 0)) == 0x00a800
    frame = t.check("rendition", cap("rev") + cap("cup", 1, 2) + b"R" + cap("invis") + b"H"
                    + cap("sgr0") + b"N", (6, 2), [(3, 2, "RHN")])
    assert colour(frame, cell_at(frame, 2, 1), True) == 0xa8a8a8
    assert len(set(tile(frame, 4, 2))) == 1
    assert len(set(tile(frame, 5, 2))) == 2


def graphics(t):
    assert curses.tigetflag("Tc") == 1
    assert curses.tigetflag("ccc") == 1
    data = cap("Sync", 1) + cap("initc", 196, 1000, 0, 500)
    data += cap("setaf", 196) + cap("setab", 12) + b"A"
    data += cap("setrgbf", 1, 2, 3) + cap("setrgbb", 254, 253, 252) + b"B" + cap("Sync", 0)
    frame = t.check("colours", data, (3, 1), [(1, 1, "AB")])
    for x, expected in enumerate(((0xff007f, 0x5454ff), (0x010203, 0xfefdfc))):
        cell = cell_at(frame, x, 0)
        assert (colour(frame, cell), colour(frame, cell, True)) == expected
        assert set(tile(frame, x + 1)) == {cell.foreground, cell.background}
    t.reply(cap("oc") + b"\x1b]4;196;?\x1b\\", b"\x1b]4;196;rgb:ff/00/00\x1b\\")
    assert cap("kmous") == b"\x1b[<"
    frame = t.exchange(cap("XM", 1))
    click_cell(t.client, frame, 4, 5)
    t.input(b"\x1b[<0;5;6M\x1b[<0;5;6m")
    assert t.exchange(cap("XM", 0)).metadata["pointer_shape"] == 1


def main(executable, term, reports):
    tic = shutil.which("tic")
    if not tic or not hasattr(curses, "ncurses_version"):
        sys.exit(77)
    with tempfile.TemporaryDirectory() as tmp:
        source = Path(tmp) / "syncterm.ti"
        source.write_bytes(subprocess.check_output([executable, "-T"]))
        # tparm can silently substitute zero for a missing stack operand.
        check = subprocess.run([tic, "-x", "-c", "-v", source], check=True,
                               stderr=subprocess.PIPE, env=dict(os.environ, LC_ALL="C"))
        assert b"tparam error" not in check.stderr, check.stderr
        subprocess.run([tic, "-x", "-o", tmp, source], check=True)
        sizes = {80: (25, 28, 30, 43, 50, 60), 132: (25, 28, 30, 34, 37, 43, 50, 52, 60)}
        entries = source.read_text(encoding="ascii")
        for columns, heights in sizes.items():
            for height in heights:
                for rows in (height - 1, height):
                    name = f"syncterm-{rows}" + ("-w" if columns == 132 else "") + term[len("syncterm"):]
                    assert re.search(rf"^{name}\|[^\n]*\n\s*cols#{columns},lines#{rows},use={term},",
                                     entries, re.MULTILINE), name
        os.environ["TERMINFO"] = tmp
        curses.setupterm(term, fd=1)
        bitmap = term == "syncterm-bitmap"
        capabilities(bitmap)
        if not bitmap:
            assert curses.tigetflag("Tc") != 1 and curses.tigetstr("Sync") is None
        for encoding in ("CP437", "UTF-8"):
            with connection(executable, reports, encoding=encoding, options="ForceLCF=false\n",
                            settings="AudioModes=0\n") as session:
                t = Terminal(*session)
                common(t)
                if bitmap:
                    graphics(t)


if __name__ == "__main__":
    main(Path(sys.argv[1]), sys.argv[2], Path(sys.argv[3]))
