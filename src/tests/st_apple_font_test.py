#!/usr/bin/env python3
"""Check Apple II ROM glyphs, adjacent cell edges, and display geometry."""

import argparse
from pathlib import Path
import re
import socket
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "testing"))
from syncterm_control import ALT
from syncterm_fixture import cell_at, check_pixel_planes, click_cell, fixture


# Seven pixels per row, MSB at left, from screen codes C1, 40, 41, 46, 47.
GLYPHS = {
    "A": (8, 20, 34, 34, 62, 34, 34, 0),
    "\uf813": (4, 8, 54, 127, 126, 126, 63, 54),
    "\uf812": (4, 8, 54, 65, 66, 66, 41, 54),
    "\U0001fbb2": (7, 3, 63, 70, 79, 6, 126, 32),
    "\U0001fbb3": (0, 12, 112, 0, 112, 24, 8, 7),
    "\U0001fbb4": (126, 126, 126, 110, 78, 0, 79, 111),
    "\U0001fb81": (127, 0, 127, 0, 127, 0, 0, 127),
}


def status_glyphs():
    source = (Path(__file__).resolve().parents[1] / "fonts/builtin/st_builtin_font_data.c").read_text()
    bank = source.split("font_0_8x8[] = {", 1)[1].split("};", 1)[0]
    data = bytes(int(byte, 16) for byte in re.findall(r"0x[0-9a-f]{2}", bank))
    return {data[i * 8:(i + 1) * 8]: bytes([i]).decode("cp437") for i in [0xb3, *range(32, 127)]}


CP437 = status_glyphs()


def status_text(frame, phase):
    # Decode the visible pixels independently of the terminal's 80-column cell grid.
    plane = getattr(frame, phase)
    top = (frame.metadata["pixel_top"] + 23 * 8) % 192
    line = []
    for col in range(70):
        rows = []
        for dy in range(8):
            start = ((top + dy) % 192) * 560 + col * 8
            bits = 0
            for value in plane[start:start + 8]:
                rgb = (value if value & 0x80000000 else frame.palette[value]) & 0xffffff
                bits = bits * 2 + (rgb == 0xffff54)
            rows.append(bits)
        line.append(CP437.get(bytes(rows), "?"))
    return "".join(line)


def check_status(frame):
    line = status_text(frame, "primary")
    assert re.fullmatch(r" Apple test .*│ Raw TC │ [0-9]{2}:[0-9]{2}:[0-9]{2} │ \S+-Z menu ", line), line
    assert status_text(frame, "alternate") == line


def run(executable, reports, model, sample, foreground, background, status=False):
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        listener.listen()
        listener.settimeout(12)
        entry = ("[Apple test]\nConnectionType=Raw\nAddress=127.0.0.1\n"
                 f"Port={listener.getsockname()[1]}\nScreenMode=ProTERM-{model}\n")
        if status:
            entry += "NoStatus=false\nEncoding=CP437\n"  # Saved by earlier ProTERM builds.
        with fixture(executable, entries=entry, reports=reports) as (client, _):
            client.wait_text("Apple test")
            client.key("enter")
            with listener.accept()[0] as peer:
                client.wait_for(lambda frame: frame.application.get("connected") == 1)
                client.resize(800, 600)
                x, row = 80 - len(sample), 20
                peer.sendall(bytes([0x0c, 0x1e, x + 32, row + 32]) + b"A\x10@AFG\x0e\x18DONE\x05")
                peer.settimeout(8)
                assert peer.recv(1) == b"\x1d"
                frame = client.wait_text("DONE")
                assert frame.application["cterm.codepage"] == (29 if model == "IIc" else 30)
                m = frame.metadata
                assert (m["columns"], m["rows"], m["cell_width"], m["cell_height"]) == (80, 24, 7, 8)
                assert (m["plane_width"], m["plane_height"]) == (560, 192)
                assert (m["destination_width"], m["destination_height"]) == (800, 600)
                for i, char in enumerate(sample):
                    cell = cell_at(frame, x + i, row)
                    assert frame.cell_text(cell) == char, (model, char, cell)
                    assert cell.font == cell.glyph_font and cell.foreground != cell.background
                    assert frame.palette[cell.foreground] & 0xffffff == foreground, (model, frame.palette[cell.foreground])
                    assert frame.palette[cell.background] & 0xffffff == background
                    for y, bits in enumerate(GLYPHS[char]):
                        pixels = [cell.foreground if bits & (64 >> b) else cell.background for b in range(7)]
                        start = (m["pixel_top"] + row * 8 + y) * 560 + (x + i) * 7
                        check_pixel_planes(frame, pixels, start=start, context=(model, char, y))

                if status:
                    shown = client.wait_for(lambda s: status_text(s, "primary").startswith(" Apple test"))
                    check_status(shown)
                    # Pixel 87 is in the final letter of the name on the 8-pixel status grid.
                    click_cell(client, shown, 12, 23)
                    client.wait_text("New connection...")
                    client.key("escape")
                    client.wait_for(lambda s: "DONE" in s.text and "New connection..." not in s.text)
                for key in ("left", "right", "down", "up", "enter", "delete", "home"):
                    client.key(key)
                client.key("delete", ALT)
                with peer.makefile("rb", buffering=0) as wire:
                    assert b"".join(wire.read(1) for _ in range(8)) == bytes.fromhex("08150a0b0d7f1808")
                client.command_key(44)
                menu = client.wait_text("SyncTERM Online Menu")
                assert (menu.metadata["columns"], menu.metadata["cell_width"], menu.metadata["plane_width"]) == (70, 8, 560)
                y = next(i for i, line in enumerate(menu.lines) if "ANSI Music Control" in line)
                col = menu.lines[y].index("ANSI Music Control")
                a = cell_at(menu, col, y)
                assert a.glyph == ord("A")
                for dy, bits in enumerate((0x30, 0x78, 0xcc, 0xcc, 0xfc, 0xcc, 0xcc, 0)):
                    offset = (menu.metadata["pixel_top"] + y * 8 + dy) * 560 + col * 8
                    observed = menu.primary[offset:offset + 8]
                    rgb = [(v if v & 0x80000000 else menu.palette[v]) & 0xffffff for v in observed]
                    bg = (a.background if a.background & 0x80000000 else menu.palette[a.background]) & 0xffffff
                    assert [c != bg for c in rgb] == [bool(bits & (128 >> ix)) for ix in range(8)], (model, dy, rgb)
                client.key("escape")
                restored = client.wait_text("DONE")
                assert restored.metadata["columns"] == 80 and restored.metadata["cell_width"] == 7
                for i in range(len(sample)):
                    assert cell_at(restored, x + i, row) == cell_at(frame, x + i, row)
                for dy in range(8):
                    start = (m["pixel_top"] + row * 8 + dy) * 560 + x * 7
                    check_pixel_planes(restored, frame.primary[start:start + len(sample) * 7],
                                       start=start, context=(model, "restored glyphs", dy))
                if status:
                    check_status(restored)
                peer.sendall(b"!")
                client.wait_text("DONE!")
                # A clock tone paces subsequent host input even with audio muted.
                started = time.monotonic()
                peer.sendall(bytes.fromhex("147f017f05"))
                assert peer.recv(1) == b"\x1d" and time.monotonic() - started >= 0.75


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("executable")
    parser.add_argument("--reports", required=True)
    args = parser.parse_args()
    run(args.executable, args.reports, "IIc", "A\uf813\uf812\U0001fbb2\U0001fbb3", 0x00ff7c, 0)
    run(args.executable, args.reports, "IIgs", "A\uf813\uf812\U0001fbb4\U0001fb81", 0xffffff, 0x2222ff, status=True)
    run(args.executable, args.reports, "IIc", "A\uf813\uf812\U0001fbb2\U0001fbb3", 0x00ff7c, 0, status=True)
