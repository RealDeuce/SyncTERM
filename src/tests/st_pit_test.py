"""Replay original PIT 4.17 returning-player sessions through the bitmap console."""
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

# Remaining digests use original PTERM 4.17 screenshots, retaining one logical
# scanline per doubled EGA pair. The menu crops exclude the DOS mouse cursor.
FAST_LOGIN = "9ce7276ed1b7a2596436b03a076ef43778f7804d70a58fc9fa192af0c4791702"
SHOP = "f2765b2a170de8809ada3236cdb57f3cbc77d78598260ccec5e753a0aeebd9d4"
SHOP_MENU = "2ba6947734110da128366610c583078d9849cf142afb83193a1f9c87d3e86e16"
VILLAGE_MENU = "28ec3b1766c1abf12357213bd5c688c37597856a733280d89fa4d4c4fbce0b3a"
VILLAGE_STATS = "1813cc0814e1f24e5575edaaf78e1c07117586bec094a104d217e22b90ef75c8"
CATALOG_TITLE = "7fbfd0ab737ed4f58455e791934487e0fc006deaf19f6fadaa05c1aa82905931"
CATALOG_SCROLL = "958074a479fdb9624af255ff44d503e972f8b5e61e7c4766cdc1f4f3a7dbf791"
CATALOG_ROWS = ("1d251d555771543b58c5fc01943000d44870700f2bbd755813f2bfa6111b5bed",
                "7aabd342f3f058f3f3b14f12e750328e164538e4bd533a2acd201409de53540e")


def region(frame, bounds, digest):
    if (frame.metadata["plane_width"], frame.metadata["plane_height"]) != (640, 200):
        return False
    for plane in (frame.primary, frame.alternate):
        indices = bytearray()
        left, top, right, bottom = bounds
        for y in range(top, bottom):
            for value in plane[640*y + left:640*y + right]:
                rgb = (value if value & 0x80000000 else frame.palette[value]) & 0xffffff
                if rgb not in EGA:
                    return False
                indices.append(EGA.index(rgb))
        if hashlib.sha256(indices).hexdigest() != digest:
            return False
    return True


def village(frame):
    return region(frame, (160, 0, 240, 100), VILLAGE)


def click(client, frame, x, y, buttons=1):
    m = frame.metadata
    px = m["destination_x"] + (2*x+1) * m["destination_width"] // (2*m["plane_width"])
    py = m["destination_y"] + (2*y+1) * m["destination_height"] // (2*m["plane_height"])
    client.mouse(px, py, action=1, buttons=buttons)
    client.mouse(px, py, action=1, buttons=0)


def catalog(frame, selection):
    return (region(frame, (92, 10, 547, 21), CATALOG_TITLE)
            and region(frame, (218, 28, 249, 95), CATALOG_SCROLL)
            and region(frame, (256, 29, 539, 99), CATALOG_ROWS[selection]))


def shop(frame):
    return (region(frame, (160, 0, 240, 100), SHOP)
            and region(frame, (6, 130, 264, 185), SHOP_MENU)
            and region(frame, (283, 101, 640, 188), VILLAGE_STATS))


def village_menu(frame):
    return (village(frame) and region(frame, (6, 116, 264, 185), VILLAGE_MENU)
            and region(frame, (283, 101, 640, 188), VILLAGE_STATS))


def pointer_reply(client, peer, chunk, actions):
    if not actions:
        return False
    key, position, ready = actions[0]
    marker = bytes((5, 24, 1, 0, ord(key)))
    if marker not in chunk:
        return False
    begin = chunk.index(marker)
    receive(peer, chunk[:begin])
    frame = client.wait_for(ready)
    if key == "W":
        click(client, frame, 630, 197)
        click(client, frame, *position, buttons=4)
    click(client, frame, *position)
    # The original recording used the keyboard for Fast Login. Clicking Yes
    # sends its uppercase shortcut, as in the later native PIT.MNU clicks.
    expected = bytes.fromhex("05 18 01 00 59 56 1e 04") if key == "y" else chunk[begin:]
    receive(peer, expected)
    actions.pop(0)
    return True


# PTERM 4.17 offline challenge, in offer order. Each digest covers the whole
# opaque dialog, including the comparison fields and both action buttons.
OFFERS = (
    ("T", "94db93ead085ae2c304022c63cb584f42df2f9d12b7c8eaf645e64f1f7a79eed"),
    ("L", "3c78140442f39b9240ede2e86c943fdf76d658b4810a19caa4132795b42f119e"),
    ("L", "85c7a95b518d8715b4f6eb56f338e23d17d9bec1a82d11128953cadfd34bccd4"),
    ("T", "055919d8c6f27ad85f324d8ea6333a1d010cd7b0dd7970493e931a81980aaa3c"),
)


def offer_reply(client, peer, chunk, offers):
    # The fixture's raw entries are the rank and the empty victory comment.
    prefix = len(chunk) - len(chunk.lstrip(b"\x06"))
    receive(peer, chunk[:prefix])
    data = chunk[prefix:]
    if data in (b"1\r", b"\r"):
        if data.startswith(b"1"):
            client.text("1")
        client.key("enter")
    elif data.startswith(b"\x05\x18\x01\x00") and data[4] >= 32:
        key = chr(data[4])
        if key in ("T", "L"):
            expected, digest = next(offers)
            assert key == expected
            frame = client.wait_for(lambda f: region(f, (11, 45, 627, 153), digest))
            click(client, frame, 175 if key == "T" else 460, 133)
        else:
            client.text(key)
    receive(peer, data)


def run(args, encoding, manual=False, capture="bbs-handoff-village-exit"):
    pointer = capture == "multiline-weapon-shop"
    loot = capture == "victory-equipment-offers"
    offers = iter(OFFERS)
    root = Path(__file__).resolve().parents[1] / "terminal/pit/tests"
    path = root / (capture + ".jsonl")
    actions = [
        ("y", (381, 136), lambda f: region(f, (332, 131, 433, 142), FAST_LOGIN)),
        ("W", (52, 122), village_menu),
        ("H", (65, 122), shop),
        ("2", (238, 90), lambda f: catalog(f, 0)),
        ("Q", (152, 93), lambda f: catalog(f, 1)),
        ("Q", (202, 178), shop),
        ("X", (185, 178), village_menu),
    ]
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
                        if loot:
                            offer_reply(client, peer, chunk, offers)
                            continue
                        if pointer:
                            if not pointer_reply(client, peer, chunk, actions):
                                receive(peer, chunk)
                            continue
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
                if pointer or loot:
                    assert not pointer or not actions
                    assert not loot or next(offers, None) is None
                    peer.sendall(b"\r\nBBS-PROMPT>")
                prompt = client.wait_text("BBS-PROMPT>")
                if not manual and not pointer and not loot:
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
    run(args, "CP437", capture="multiline-weapon-shop")
    run(args, "UTF-8", capture="victory-equipment-offers")
