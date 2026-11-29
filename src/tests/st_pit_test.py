"""Replay the original PIT 4.17 returning-player conversation through SyncTERM."""
# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
import argparse
import hashlib
import itertools
import json
from pathlib import Path
import socket
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "testing"))
from syncterm_fixture import click_text, fixture


def receive(peer, expected):
    buf = bytearray()
    while len(buf) < len(expected):
        part = peer.recv(len(expected) - len(buf))
        assert part, (bytes(buf), expected)
        buf.extend(part)
    assert bytes(buf) == expected, (bytes(buf), expected)


# Original PITPCX.NDF VILLAGE.PCC, rectangle (160,0) through (239,99), between building hotkeys.
# The digest covers the independently extracted EGA indices in row order.
EGA = (0, 0xaa, 0xaa00, 0xaaaa, 0xaa0000, 0xaa00aa, 0xaa5500, 0xaaaaaa,
       0x555555, 0x5555ff, 0x55ff55, 0x55ffff, 0xff5555, 0xff55ff, 0xffff55, 0xffffff)
VILLAGE = "c79835196f71ab9b12cfdace0cd3277f4792690d9b3354d1c43b3c467747d081"


def village(frame):
    if (frame.metadata["plane_width"], frame.metadata["plane_height"]) != (640, 200):
        return False
    for plane in (frame.primary, frame.alternate):
        indices = bytearray()
        for y in range(100):
            for value in plane[640*y + 160:640*y + 240]:
                rgb = (value if value & 0x80000000 else frame.palette[value]) & 0xffffff
                if rgb not in EGA:
                    return False
                indices.append(EGA.index(rgb))
        if hashlib.sha256(indices).hexdigest() != VILLAGE:
            return False
    return True


def run(args, encoding, manual):
    path = Path(__file__).resolve().parents[1] / "terminal/pit/tests/bbs-handoff-village-exit.jsonl"
    rows = [json.loads(line) for line in path.read_text().splitlines()]
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        listener.listen()
        listener.settimeout(10)
        entry = (f"[Dungeon]\nConnectionType=Raw\nAddress=127.0.0.1\nPort={listener.getsockname()[1]}\n"
                 f"ScreenMode=80x25\nEncoding={encoding}\nGraphics=Off\n")
        with fixture(args.executable, entries=entry, reports=args.reports) as (client, _):
            client.wait_text("Dungeon")
            client.key("enter")
            with listener.accept()[0] as peer:
                peer.settimeout(7)
                client.wait_for(lambda f: f.application.get("connected") == 1)
                for index, (side, group) in enumerate(itertools.groupby(rows, key=lambda r: r[1])):
                    chunk = b"".join(bytes.fromhex(r[2]) for r in group)
                    if side == "host":
                        if index == 0 and manual:
                            client.command_key(44)
                            click_text(client, client.wait_text("SyncTERM Online Menu"), "Start The PIT! Terminal")
                        else:
                            # Fragment the invitation including the two final cursor homes.
                            if not index:
                                peer.sendall(chunk[:-3])
                                chunk = chunk[-3:]
                            peer.sendall(chunk)
                    else:
                        for key in b"yx":
                            suffix = bytes((5, 24, 1, 0, key))
                            if suffix in chunk:
                                split = chunk.index(suffix)
                                receive(peer, chunk[:split])
                                if key == ord("x"):
                                    client.wait_for(village)
                                client.text(chr(key))
                                chunk = chunk[split:]
                        receive(peer, chunk)
                prompt = client.wait_text("BBS-PROMPT>")
                if not manual:
                    # Cancel a second session while it is waiting for its first ACK.
                    invitation = b"".join(bytes.fromhex(r[2]) for r in
                                         itertools.takewhile(lambda r: r[1] == "host", rows))
                    peer.sendall(invitation)
                    receive(peer, bytes.fromhex("05 18 01 00 05 0a 1e 04"))
                    client.key("escape", modifiers=2)
                    client.wait_for(lambda f: f.metadata["plane_height"] == prompt.metadata["plane_height"])
                    peer.sendall(b"\r\nCANCEL-RESUMED>")
                    client.wait_text("CANCEL-RESUMED>")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("executable")
    parser.add_argument("--reports", required=True)
    args = parser.parse_args()
    run(args, "CP437", False)
    run(args, "UTF-8", True)
