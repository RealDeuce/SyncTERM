"""Replay Atari Thieves' Guild V2.0 negotiation, local artwork and menus."""
# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
import argparse
import hashlib
from pathlib import Path
import socket
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "testing"))
from syncterm_fixture import click_text, fixture


def frame(command):
    return b"\x12" + str(command).encode() + b"\x14"


def receive(peer, expected):
    data = b""
    while len(data) < len(expected):
        part = peer.recv(len(expected) - len(data))
        assert part, data
        data += part
    assert data == expected, data


def scene(snapshot, digest):
    if snapshot.metadata["plane_width"] != 320:
        return False
    for plane in (snapshot.primary, snapshot.alternate):
        rgb = bytearray()
        for y in range(200):
            for color in plane[y * 320:(y + 1) * 320]:
                color = snapshot.palette[color] if color < 65536 else color
                rgb.extend(((color >> 16) & 255, (color >> 8) & 255, color & 255))
        if hashlib.sha256(rgb).hexdigest() != digest:
            return False
    return True


# Indexed-pixel digests from TG_TITLE.DAT and the four 32x43 torch
# rectangles in FRAMES.NEO from the original Atari distribution.
TORCHES = {
    "b6fc035ed489f2c940cf92061408c7ebb2efb14e41507b53c19e8fa839264f6d",
    "38500cd51f22b7f4223be62c8c3ff6918a8797fc506ec5e237a842015195a913",
    "ecfe79f1905ad1e7da8a1b1aec7e505d0c159a2d1bcd191f06f1abc93882f946",
    "597df4e0d2b62e033f3df63f10614e64111439dbeacf1224847183819b3b1884",
}


def title_torch(snapshot):
    if snapshot.metadata["plane_width"] != 320:
        return None
    if snapshot.primary != snapshot.alternate:
        return None
    plane = snapshot.primary
    base = plane[0] & ~15
    if list(snapshot.palette[base + 1:base + 4]) != [0xee0000, 0xee8800, 0xeeee00]:
        return None
    lower = bytes(p & 15 for p in plane[320 * 96:])
    if hashlib.sha256(lower).hexdigest() != "6adbd8f1980154f9481006997cc06b43ad7b22cfbe8e10c1bd0f7448d63ca0c3":
        return None
    torch = bytes(p & 15 for y in range(53, 96) for p in plane[y * 320:y * 320 + 32])
    return hashlib.sha256(torch).hexdigest()


def wrapped_word(snapshot):
    # "Stab" from the original battle menu. The same 32 pixels start a new
    # line when the fourth character reaches the right edge of the window.
    rows = (0x3c000060, 0x66180060, 0x607e3c7c, 0x3c180666,
            0x06183e66, 0x66186666, 0x3c0e3e7c, 0)
    for plane in (snapshot.primary, snapshot.alternate):
        for y in range(16):
            row = plane[(120 + y) * 320:(121 + y) * 320]
            for x, index in enumerate(row):
                lit = y >= 8 and x < 32 and rows[y - 8] & (1 << (31 - x))
                if snapshot.palette[index] != (0xeeeeee if lit else 0):
                    return False
    return True


def glyph_colors(snapshot):
    # The title uses ESC b/c with ASCII color digits. Inspect the foreground and
    # background of one printed glyph in both blink planes of this capture.
    cell = snapshot.cells[0]
    if snapshot.cell_text(cell) != "X":
        return None
    width = snapshot.metadata["plane_width"]
    for plane in (snapshot.primary, snapshot.alternate):
        pens = {plane[y * width + x] for y in range(8) for x in range(8)}
        if pens != {cell.foreground, cell.background}:
            return None
    return snapshot.palette[cell.foreground], snapshot.palette[cell.background]


def sea_phase(snapshot):
    if snapshot.metadata["plane_width"] != 320:
        return None
    # In TG_19.DAT the water at (25,82) uses register 1. The six-color
    # ring below is the release palette, rotated by EMULATOR.PRG at 1d4a.
    water = (0x000088, 0x0000aa, 0x0000ee, 0x6666ee, 0x0000ee, 0x0000aa)
    pen = snapshot.primary[90 * 320 + 105]
    if pen >= 65536 or pen != snapshot.alternate[90 * 320 + 105]:
        return None
    colors = tuple(snapshot.palette[pen:pen + 6])
    for phase in range(6):
        if colors == water[-phase:] + water[:-phase]:
            return phase
    return None


def run(args, mode, encoding, igs=False):
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        listener.listen()
        listener.settimeout(10)
        entries = (f"[Guild]\nConnectionType=Raw\nAddress=127.0.0.1\nPort={listener.getsockname()[1]}\n"
                   f"ScreenMode={mode}\nNoStatus={str(not igs).lower()}\nEncoding={encoding}\n"
                   f"Graphics={'IGS (2.21)' if igs else 'Off'}\n")
        with fixture(args.executable, entries=entries, reports=args.reports) as (client, _):
            client.wait_text("Guild")
            client.key("enter")
            with listener.accept()[0] as peer:
                peer.settimeout(4)
                client.wait_for(lambda f: f.application.get("connected") == 1)

                def terminal_menu():
                    client.command_key(44)
                    click_text(client, client.wait_text("SyncTERM Online Menu"), "Terminal")
                    return client.wait_text("Font Setup")

                def toggle_guild(menu, state):
                    click_text(client, menu, "Thieves' Guild")
                    client.wait_for(lambda f: any("Thieves' Guild" in line and state in line.split()
                                                  for line in f.lines))
                    client.key("escape")
                    client.key("escape")
                    client.wait_for(lambda f: "SyncTERM Online Menu" not in f.text and "Font Setup" not in f.text)

                menu = terminal_menu()
                if mode == "80x25":
                    assert "Thieves' Guild" not in "\n".join(menu.lines)
                    return
                toggle_guild(menu, "On")
                marker = b"\x1bY  \x1bb1\x1bc2X\x1bb0\x1bc3B\r\n"
                peer.sendall(marker)
                baseline = glyph_colors(client.wait_for(lambda f: glyph_colors(f) is not None))
                peer.sendall(b"Reading the Scrolls...\r")
                client.wait_text("Reading the Scrolls...")
                peer.sendall(b"\n")
                receive(peer, b"\x120001\x12")
                first = title_torch(client.wait_for(lambda f: title_torch(f) in TORCHES))
                client.wait_for(lambda f: title_torch(f) in TORCHES - {first})
                peer.sendall(b"Thieves' Guild Emulator Acknowledged..." + frame(252) + frame(101))
                client.wait_text("Emulator Acknowledged...")
                peer.sendall(frame(1051))
                if mode.endswith("Mono"):
                    client.wait_for(lambda f: glyph_colors(f) == (0, 0xffffff))
                else:
                    # Sustained levels from an idle 8 MHz ST palette trace.
                    # No host bytes arrive between these captures.
                    for colors in ((0x440000, 0x00ee00), (0xcc0000, 0x006600)):
                        title = client.wait_for(lambda f: glyph_colors(f) == colors)
                        cell = title.cells[1]
                        assert (title.palette[cell.foreground], title.palette[cell.background]) == (0xeeeeee, 0)
                peer.sendall(frame(1052))
                if not mode.endswith("Mono"):
                    normal = client.wait_for(lambda f: glyph_colors(f) == (0x660000, 0x00cc00)
                                             and f.palette[f.cells[1].foreground] == 0)
                    assert normal.palette[normal.cells[1].background] == 0xeeeeee
                peer.sendall(b"\x1240000\x14\x121x\x14\x129" + frame(402) + frame(301))
                # 320x200 frame from EMULATOR.PRG under Hatari 2.6.1, US TOS 1.04.
                client.wait_for(lambda f: scene(f, "7f599992a51edcdeadc652d8b4e423dd132cae9a34ca33103e417c5e18a26a7c"))
                peer.sendall(frame(600) + frame(303) + frame(1062) + frame(124))
                receive(peer, b"\x11")
                client.wait_for(lambda f: scene(f, "64ad4eea692a5b3173249364a80561da86dae93a0a6ec3596e65843d55966f66"))
                peer.sendall(b"\x1bE" + b" " * 36 + b"Stab" + frame(124))
                receive(peer, b"\x11")
                client.wait_for(wrapped_word)
                client.key("enter")
                receive(peer, b"\r")
                peer.sendall(frame(505))
                receive(peer, b"\x11")
                peer.sendall(frame(419) + frame(699) + frame(303))
                phase = sea_phase(client.wait_for(lambda f: sea_phase(f) is not None))
                client.wait_for(lambda f: sea_phase(f) == (phase + 1) % 6)
                peer.sendall(frame(300))
                restored = client.wait_text("Reading the Scrolls...")
                assert restored.metadata["columns"] == (40 if mode == "AtariST40x25" else 80)
                assert restored.metadata["cell_height"] == (16 if mode.endswith("Mono") else 8)
                peer.sendall(frame(1051) + frame(1052) + b"\x1bE" + frame(1053))
                client.wait_text("Arisilon")
                peer.sendall(frame(0) + marker)
                client.wait_for(lambda f: glyph_colors(f) == baseline)
                peer.sendall(b"Reading the Scrolls...\r\n" + frame(124))
                receive(peer, b"\x120001\x12\x11")
                peer.sendall(b"\x1bEBACK" + frame(402) + frame(301) + b"\x124")
                client.wait_for(lambda f: scene(f, "7f599992a51edcdeadc652d8b4e423dd132cae9a34ca33103e417c5e18a26a7c"))
                toggle_guild(terminal_menu(), "Off")
                restored = client.wait_text("BACK")
                assert restored.application["cterm.emulation"] == 5
                peer.sendall(b"\x1bEOrdinary text")
                client.wait_text("Ordinary text")
                if mode == "AtariST80x25" and not igs:
                    toggle_guild(terminal_menu(), "On")
                    start, end = b"\x1b;SyncTERM:ScreenMode;", b"\x1b\\"
                    peer.sendall(start + b"20" + end + b"Reading the Scrolls...\r\n" + frame(402) + frame(301))
                    receive(peer, start + b"Result;0;1" + end + b"\x120001\x12")
                    peer.sendall(start + b"0" + end + b"ANSI")
                    receive(peer, start + b"Result;0;1" + end)
                    recovered = client.wait_text("ANSI")
                    assert recovered.application["cterm.emulation"] == 0
                    assert "Thieves' Guild" not in terminal_menu().text



if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("executable")
    parser.add_argument("--reports", required=True)
    args = parser.parse_args()
    for mode in ("80x25", "AtariST40x25", "AtariST80x25", "AtariST80x25Mono"):
        for encoding in ("CP437", "UTF-8"):
            for igs in ((False,) if mode == "80x25" else (False, True)):
                run(args, mode, encoding, igs)
