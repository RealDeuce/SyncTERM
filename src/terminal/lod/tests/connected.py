"""Replay the GTERM.EXE serial probe and inspect an independent SVGA test tile."""
from pathlib import Path
import json
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tests"))
from st_migrated_control_test import connection


def library(name, plain, *, bitmap=False):
    stride = 24 if bitmap else 19
    directory = bytearray(2 * stride)
    directory[:7] = b"\x06HEADER"
    struct.pack_into("<H", directory, 13, 2)
    directory[stride:stride + 1 + len(name)] = bytes([len(name)]) + name
    packed = bytes([len(plain)]) + plain
    struct.pack_into("<IHHH", directory, stride + 9, 2 * stride, len(packed), len(plain), sum(plain))
    if bitmap:
        struct.pack_into("<BHH", directory, stride + 19, 1, 2, 2)
    return directory + packed


def prepare(root):
    owner, = (root / "cache").glob("*/syncterm-cache-name.txt")
    assert owner.read_text() == "Capture"
    assets = owner.parent / "LOD"
    assets.mkdir()
    # A synthetic strike encodes each CP437 glyph as its byte on every row.
    (assets / "FONT8X8.FNT").write_bytes(b"".join(bytes([i if i != 32 else 0]) * 8 for i in range(256)))
    # Byte sum 0x0ACA, the value requested for WMENU5X5 in the DOS capture.
    ansi = bytes([80] * 34 + [42])
    (assets / "ANSI.DEF").write_bytes(library(b"WMENU5X5", ansi))
    # DOS order starts at the bottom. Two distinct pixels plus two padding bytes per row.
    (assets / "BMPSTD.RES").write_bytes(library(b"T1", bytes([3, 4, 0, 0, 1, 2, 0, 0]), bitmap=True))
    (assets / "LODVGA.PAL"
     ).write_bytes(struct.pack("<H", 5) + bytes.fromhex("00000000 0000ff00 00ff0000 ff000000 ffffff00"))


def receive(peer, expected):
    actual = bytearray()
    while len(actual) < len(expected):
        part = peer.recv(len(expected) - len(actual))
        assert part, (actual, expected)
        actual.extend(part)
    assert actual == expected, (actual, expected)


def pixels(frame, coords):
    if frame.metadata["plane_width"] != 800 or frame.metadata["plane_height"] != 600:
        return False
    for x, y, expected in coords:
        for plane in (frame.primary, frame.alternate):
            value = plane[y * 800 + x]
            rgb = (value if value & 0x80000000 else frame.palette[value]) & 0xffffff
            if rgb != expected:
                return False
    return True


def glyphs(x, y, string, ink):
    paper = 0x101820
    return [(x + i * 8 + k, y, ink if char != " " and ord(char) & (128 >> k) else paper)
            for i, char in enumerate(string) for k in range(8)]


def run(executable, reports, encoding):
    capture = json.loads(Path(__file__).with_name("dos-client-probe.json").read_text())
    with connection(executable, reports, encoding=encoding) as (client, root, peer, send):
        prepare(root)
        # An unsupported revision and an active probe outside the door remain ANSI.
        send(b"BBS MAIN\r\n\\GF\b\b\b\\HE\b\b\b\x1b[5n")
        receive(peer, b"\x1b[0n")
        for ex in capture["exchanges"]:
            data = bytes.fromhex(ex["peer_hex"])
            name = ex["name"]
            if name == "activate":
                send(data[:-1])
                client.wait_text("BBS MAIN")
                send(data[-1:] + b"\x1b[5n")
                receive(peer, b"\xaf\x1b[0n")
                continue
            if name == "mapper":
                send(data[:3])
                send(data[3:])
            else:
                send(data)
            receive(peer, bytes.fromhex(ex["observed_client_hex"]))
            if name == "local_ansi":
                send(b"\x1b[6n")
                receive(peer, b"\x1b[1;36R")
            if name == "probe_after_mapper":
                # CTerm background, 2x2 bottom-up sprite and all four mapper classes
                # inspected together after independent DOS FULL + mapper records.
                send(b"\x1b[H\x1b[48;2;17;34;51m  \x1b[0m\x1b[6n")
                receive(peer, b"\x1b[1;3R")
                client.wait_for(lambda f: pixels(
                    f, [(1, 205, 0x112233), (5, 23, 0xff0000), (54, 23, 0x00ff00), (5, 51, 0x0000ff),
                        (54, 51, 0xffffff), (654, 239, 0), (655, 239, 0xaaaaaa), (656, 239, 0x5555ff),
                        (657, 239, 0xffffff)]))
        # DSR behind a silent quick packet also detects an unexpected ACK.
        send(b"\x1b[H" + ("é".encode() if encoding == "UTF-8" else b"\x82") + b"\x1b[6n")
        receive(peer, b"\x1b[1;2R")
        for key, expected in (("up", b"8"), ("left", b"4"), ("right", b"6"), ("down", b"2")):
            client.key(key)
            receive(peer, expected)
        frame = client.wait_for(lambda f: pixels(f, glyphs(268, 165, "HP 45/60", 0xe0e6dd)))
        # Click the eastern tile in the displayed map, including display scaling.
        m = frame.metadata
        x = m["destination_x"] + 185 * m["destination_width"] // 800
        y = m["destination_y"] + 100 * m["destination_height"] // 600
        client.mouse(x, y, action=1, buttons=1)
        client.mouse(x, y, action=1, buttons=0)
        receive(peer, b"6")
        for key, title in (("f1", "Equipment"), ("f2", "Ranking profile"), ("f3", "Rank  Player"),
                           ("f4", "Rank  Player"), ("f5", "No LR scan received")):
            client.key(key)
            checks = glyphs(268, 8, title, 0xd2b86a)
            if key == "f3":
                checks += glyphs(304, 27, "Hero", 0xe0e6dd)
            client.wait_for(lambda f: pixels(f, checks))
        client.text("q")
        receive(peer, b"q")
        send(b"\x01\x81\x00\x10")
        receive(peer, b"\x15")
        client.key("f10")
        client.wait_for(
            lambda f: f.metadata["columns"] == 80 and any("BBS MAIN" in line for line in f.lines))
        send(b"\\GE\b\b\bBACK\x1b[5n")
        receive(peer, b"\x1b[0n")
        client.wait_text("BACK")
        # A later visit to the same door re-arms detection.
        send(b"Welcome to Land Of Devastation.\\GE\b\b\b")
        receive(peer, b"\xaf")
        # Stock 5.11 prints team standings before its registration notice on exit.
        # The registered notice is from the X-Bit stream. The unregistered ending
        # and regular RANK frame are from GAME.EXE after confirming CampOut.
        team = b"# Team Name                       Score\r\n"
        registered = b"Please thank your sysop for registering Land Of Devastation.\r\n"
        unregistered = b"is good for life!\r\n"
        notice = registered if encoding == "CP437" else unregistered
        # A notice alone and identical text inside a binary packet must keep GTERM active.
        send(registered + b"\x01\x03" + len(team).to_bytes(2, "big") + team
             + ((3 + len(team) + sum(team)) & 65535).to_bytes(2, "big") + notice + b"\\HE\b\b\b")
        receive(peer, b"\x06\xb1")
        send(team[:8])
        send(team[8:] + bytes.fromhex("010800290101b20002e803860003010005850002b80b8f00"
                                      "0301e803860003010005850002b80bff00ff00f80009f8"))
        receive(peer, b"\x06")
        send(notice[:-3])
        # A DSR after the handoff checks the cursor of the restored BBS terminal.
        send(notice[-3:] + b"\x1b[2J\x1b[HBBS MENU\x1b[6n")
        receive(peer, b"\x1b[1;9R")
        client.wait_for(lambda f: f.metadata["columns"] == 80 and f.lines[0].startswith("BBS MENU"))
        send(b"\\GE\b\b\b")
        receive(peer, b"\xaf")


def without_assets(executable, reports):
    with connection(executable, reports) as (client, root, peer, send):
        # Matching files outside the connected BBS's cache must not answer a local lookup.
        for parent in (root, root / "cache", root / "cache" / "Other BBS"):
            assets = parent / "LOD"
            assets.mkdir(parents=True)
            (assets / "ANSI.DEF").write_bytes(library(b"OUT", bytes([0])))
        owner, = (root / "cache").glob("*/syncterm-cache-name.txt")
        assets = owner.parent / "LOD"
        assert not assets.exists()
        # Missing resource with a zero checksum must still request remote ANSI.
        request = bytearray(43)
        request[2:6] = bytes([3]) + b"OUT"
        frame = bytes([7, 0, len(request)]) + request
        send(b"\\GE\b\b\b" + b"\x01" + frame + sum(frame).to_bytes(2, "big") + b"HOST SCREEN\x1b[6n")
        receive(peer, b"\xaf\x06\x1b[1;12R")
        assert assets.is_dir()
        client.key("f10")
        client.wait_for(lambda f: f.metadata["columns"] == 80)


if __name__ == "__main__":
    for codec in ("CP437", "UTF-8"):
        run(Path(sys.argv[1]), sys.argv[2], codec)
    without_assets(Path(sys.argv[1]), sys.argv[2])
