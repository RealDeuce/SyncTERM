"""Replay the GTERM.EXE serial probe and inspect an independent SVGA test tile."""
from pathlib import Path
import hashlib
import json
import select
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
    (assets / "BMPUSER.RES").write_bytes(library(b"T1", bytes([3, 4, 0, 0, 1, 2, 0, 0]), bitmap=True))
    (assets / "BMPSTD.RES").write_bytes(library(b"T1", bytes([2] * 8), bitmap=True))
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


# Expected RGB for the four centered header lines, using the original GTERM FONT8X8 strike.
HEADER = (578, 0, 220, 40, "5c1a927cfa53fb26ed4526584350df83f4116e5dabc0f0f01f22a66388323bb9")


def matches_regions(frame, regions):
    if (frame.metadata["plane_width"], frame.metadata["plane_height"]) != (800, 600):
        return False
    for plane in (frame.primary, frame.alternate):
        for x, y, w, h, expected in regions:
            digest = hashlib.sha256()
            for j in range(y, y + h):
                row = plane[j * 800 + x:j * 800 + x + w]
                digest.update(b"".join(((v if v & 0x80000000 else frame.palette[v]) & 0xffffff)
                                       .to_bytes(3, "big") for v in row))
            if digest.hexdigest() != expected:
                return False
    return True


def glyphs(x, y, string, ink):
    paper = 0x101820
    return [(x + i * 8 + k, y, ink if char != " " and ord(char) & (128 >> k) else paper)
            for i, char in enumerate(string) for k in range(8)]


def send_record(send, peer, kind, body):
    chunks = (body[i:i + 128] for i in range(0, len(body), 128))
    packed = b"".join(bytes([len(chunk)]) + chunk for chunk in chunks)
    frame = bytes([kind]) + len(packed).to_bytes(2, "big") + packed
    send(b"\x01" + frame + (sum(frame) & 65535).to_bytes(2, "big"))
    receive(peer, b"\x06")


def check_status_updates(client, send, peer):
    # Literal fields from the 5.11 Pascal records. DOS GTERM's status window
    # gives distance / zone, percentage danger and five named hunger states.
    misc = bytearray(330)
    misc[0] = 1
    struct.pack_into("36p", misc, 44, b"Scout of the Northern Wastes Patrol")
    struct.pack_into("36p", misc, 152, b"Outpost of the Northern Wastes BBS")
    misc[188] = 1
    struct.pack_into("<4HB", misc, 189, 100, 65535, 65534, 65533, 3)
    struct.pack_into("<iBB", misc, 291, 100, 200, 4)
    struct.pack_into("<H", misc, 298, 50)
    send_record(send, peer, 4, misc)

    full = bytearray(815)
    # Asymmetric tile from Pascal map[x,y], in both the local view and the saved scan.
    full[5 * 9 + 2] = 1
    full[649] = 1
    full[81:86] = bytes([2, 9, 25, 60, 47])
    struct.pack_into("<HiiB", full, 86, 75, 300, -123456, 3)
    full[97:193] = bytes([255]) * 96
    full[97 + 20] = full[145 + 20] = 0
    full[121 + 20] = 17  # equipped armor with 25 of 50 points left
    full[169 + 20] = 25
    full[193:212] = b"Plasma field armor\0"
    full[193 + 19 * 20] = 1  # equipped item refers to inventory slot 1
    full[650:652] = bytes([4, 120])
    full[733:738] = b"\x04City"
    send_record(send, peer, 1, full)

    ink, accent = 0xe0e6dd, 0xd2b86a
    location = (glyphs(570, 44, "City", accent) + glyphs(662, 54, "2, 9, 25", ink)
                + glyphs(662, 64, "60 / 3", ink) + glyphs(662, 74, "47%", ink))
    checks = (location + glyphs(654, 280, "No mapper device", ink) + glyphs(570, 84, "Scout of the Northern Wastes", accent)
              + glyphs(570, 92, " Patrol", accent)
              + glyphs(662, 101, "75/100", ink)
              + glyphs(662, 119, "300", ink) + glyphs(662, 128, "3", ink)
              + glyphs(662, 137, "Extreme", 0xff7777) + glyphs(662, 146, "-123456", ink)
              + glyphs(662, 155, "Quiet", ink) + glyphs(662, 164, "120 min", ink)
              + glyphs(570, 185, "Outpost of the Northern Wast", ink) + glyphs(570, 193, "es BBS", ink))
    checks += [(192, 12, 0xff0000), (452, 65, 0xff0000)]
    # The longest three attributes need 17 cells.
    checks += glyphs(570, 110, "Str/Dex/Agi", 0xa1b5bd) + glyphs(662, 110, "65535/65534/65533", ink)
    # Six-cell captions end four pixels before their respective tracks.
    for x, caption in ((4, "Health"), (116, " Enemy"), (228, " Armor"), (340, "    XP")):
        checks += glyphs(x, 208, caption, ink)
        checks.extend((x + dx, 208, 0x101820) for dx in range(48, 52))
    # Last filled and first unfilled pixel of each 56-pixel gauge.
    for x, width, color in ((56, 42, 0x68ca88), (168, 0, 0), (280, 28, accent), (392, 28, 0x859fff)):
        if width:
            checks.append((x + width - 1, 212, color))
        checks.append((x + width, 212, 0x344752))
    client.wait_for(lambda f: pixels(f, checks) and matches_regions(f, [HEADER]))

    client.key("f1")
    client.wait_for(lambda f: pixels(f, glyphs(408, 78, "Armor", accent)
                                     + glyphs(408, 88, "Plasma field armor", ink)
                                     + glyphs(408, 98, "Uses 25", ink)))
    # A NOMAP updates vitals and preserves the last terrain. Extreme -> Slight
    # must also clear the end of the longer word in the same capture.
    partial = full[86:652] + full[750:]
    struct.pack_into("<HiiB", partial, 0, 0, 500, -2147483648, 1)
    send_record(send, peer, 2, partial)
    checks = (location + glyphs(662, 101, "0/100", ink) + glyphs(662, 137, "Slight ", 0x68ca88)
              + glyphs(662, 146, "-2147483648", ink)
              + [(56, 212, 0x344752), (447, 212, 0x859fff)])
    client.wait_for(lambda f: pixels(f, checks))
    for value, name, color in ((2, "Moderate", accent), (4, "Dying", 0xff7777), (255, "Unknown (255)", ink)):
        partial[10] = value
        send_record(send, peer, 2, partial)
        client.wait_for(lambda f: pixels(f, location + glyphs(662, 137, name, color)))
    misc[1] = 1  # invalidated metadata must clear the old registration and max HP
    send_record(send, peer, 4, misc)
    client.wait_for(lambda f: pixels(f, location + glyphs(570, 185, "       ", ink)
                                     + glyphs(662, 101, "0    ", ink)))


def run(executable, reports, encoding):
    capture = json.loads(Path(__file__).with_name("dos-client-probe.json").read_text())
    with connection(executable, reports, encoding=encoding, settings="AudioModes=0\n") as (client, root, peer, send):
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
                # Start the record, then let its remainder arrive under the
                # dialog. Only a genuine two-second receive gap warrants a NAK.
                send(b"\x1b[5n" + data[:5])
                receive(peer, b"\x1b[0n")
                client.command_key(35)
                client.wait_text("Are you sure?")
                send(data[5:])
                assert not select.select([peer], [], [], 2.1)[0], "GTERM replied under the dialog"
                client.key("escape")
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
                frame = client.wait_for(lambda f: pixels(
                    f, [(1, 219, 0x112233), (11, 11, 0xff0000), (59, 11, 0x00ff00), (11, 39, 0x0000ff),
                        (59, 39, 0xffffff), (654, 277, 0), (655, 277, 0xaaaaaa), (656, 277, 0x5555ff),
                        (657, 277, 0xffffff), (663, 296, 0xff5555)]))
                # Click the eastern tile in the displayed map, including display scaling.
                m = frame.metadata
                x = m["destination_x"] + 215 * m["destination_width"] // 800
                y = m["destination_y"] + 100 * m["destination_height"] // 600
                client.mouse(x, y, action=1, buttons=1)
                client.mouse(x, y, action=1, buttons=0)
                receive(peer, b"6")
        # DSR behind a silent quick packet also detects an unexpected ACK.
        send(b"\x1b[H" + ("é".encode() if encoding == "UTF-8" else b"\x82") + b"\x1b[6n")
        receive(peer, b"\x1b[1;2R")
        for key, expected in (("up", b"8"), ("left", b"4"), ("right", b"6"), ("down", b"2")):
            client.key(key)
            receive(peer, expected)
        checks = (glyphs(456, 208, "Enemy HP 45/60", 0xe0e6dd) + glyphs(662, 101, "80/100", 0xe0e6dd)
                  + glyphs(662, 137, "Minimal", 0x68ca88) + glyphs(570, 185, "UNREGISTERED", 0xff7777)
                  + glyphs(702, 210, "FIRE", 0xe0e6dd) + glyphs(654, 222, "No local playback", 0xe0e6dd)
                  + glyphs(4, 459, "1>", 0xd2b86a) + glyphs(110, 459, "4>", 0xd2b86a)
                  + [(209, 212, 0x68ca88), (210, 212, 0x344752)])
        client.wait_for(lambda f: pixels(f, checks))
        for key, title in (("f1", "Equipment"), ("f2", "Ranking profile"), ("f3", "#  Player"),
                           ("f4", "#  Player"), ("f5", "No LR scan received")):
            client.key(key)
            checks = glyphs(310, 0 if key in ("f3", "f4") else 8, title, 0xd2b86a)
            if key == "f1":
                for i, role in enumerate(("Close weapon", "Ranged weapon", "Armor", "Laptop",
                                          "Medical lining", "Aux weapon")):
                    checks += glyphs(408, 16 + i * 31, role, 0xd2b86a)
            if key == "f2":
                for y in (48, 77, 106, 135, 164):
                    checks += [(563, y, 0xe0e6dd), (563, y + 6, 0x85b7ca), (563, y + 12, 0xd2b86a)]
            if key == "f4":
                checks += glyphs(310, 19, "Attr 32  Complete 50", 0xe0e6dd)
            if key == "f3":
                checks += glyphs(334, 11, "Hero", 0xe0e6dd) + glyphs(526, 11, "1,000", 0xe0e6dd)
            client.wait_for(lambda f: pixels(f, checks) and matches_regions(f, [HEADER]))
        # The DOS door leaves the separate player row empty here. It flags
        # .Scout in the listing. DOS F2 draws three equal worth bars.
        recorded = json.loads(Path(__file__).with_name("screens-511.json").read_text())
        send(bytes.fromhex(recorded["ranking"]["wire"]))
        receive(peer, b"\x06")
        client.key("f2")
        client.wait_for(lambda f: pixels(f, [(563, 48, 0xe0e6dd), (563, 54, 0x85b7ca), (563, 60, 0xd2b86a),
                                             (402, 135, 0x101820)]))
        client.key("f3")
        client.wait_for(lambda f: pixels(f, glyphs(334, 11, ".Scout", 0xd2b86a)
                                         + glyphs(486, 11, "14,039,950", 0xd2b86a)))
        client.key("f4")
        client.wait_for(lambda f: pixels(f, glyphs(310, 19, "Attr 88  Complete 3000", 0xd2b86a)))
        # A full-length name and a grouped signed COMP need two lines in the last row.
        wide = bytearray(477)
        wide[0] = 12
        last = 69 + 11 * 34
        struct.pack_into("<15pBq", wide, last, b"Fourteen chars", 0, -(2 ** 63))
        send_record(send, peer, 8, wide)
        client.key("f3")
        client.wait_for(lambda f: pixels(f, glyphs(334, 187, "Fourteen chars", 0xe0e6dd)
                                         + glyphs(358, 195, "-9,223,372,036,854,775,808", 0xe0e6dd)))
        client.key("f5")
        client.key("f5")  # toggle back to the optional combat detail view
        client.wait_for(lambda f: pixels(f, glyphs(310, 116, "HP 45/60", 0xe0e6dd)
                                         + glyphs(438, 116, "HP 80/100", 0xe0e6dd)
                                         + glyphs(438, 128, "Hit 4", 0xe0e6dd)))
        send_record(send, peer, 5, bytes(610))  # door ends the encounter
        client.key("f5")
        check_status_updates(client, send, peer)
        # Empty kind 11 song name stops the previous request, even without a local module.
        send(bytes.fromhex("010b00090000000000000000000014"))
        receive(peer, b"\x06")
        client.wait_for(lambda f: pixels(f, glyphs(702, 210, "None", 0xe0e6dd)
                                         + glyphs(654, 222, "                 ", 0xe0e6dd)))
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


def battle(executable, reports, encoding):
    records = json.loads(Path(__file__).with_name("screens-511.json").read_text())["records"]
    # Top-down RGB from the original DOS GTERM capture described by the fixture.
    enemy = (5, 5, 301, 201, "6a834a8ed6ce006d03837176036cf2d0f95e502642051696ecf0f92665e8ceaa")
    sword = (310, 16, 91, 31, "f803ca223f933e933082281ba44aa4135192641f9207c456ba7444613777567e")
    terrain = (5, 5, 301, 201, "018f8f3c2a0a2282ccc996921ebcab2d0fec803d9a5cd7cd9a6b10c9c5ef7217")
    with connection(executable, reports, encoding=encoding, settings="AudioModes=0\n") as (client, root, peer, send):
        send(b"\\GE\b\b\b")
        receive(peer, b"\xaf")
        for stage, record in records.items():
            send(bytes.fromhex(record["wire"]))
            receive(peer, b"\x06")
            if stage == "road" or stage == "loot":
                client.wait_for(lambda f: matches_regions(f, [HEADER, terrain, sword])
                                and pixels(f, [(172, 212, 0x344752)]))
            elif stage in ("hit", "refresh"):
                # Refresh immediately follows a hit. Enemy 20/20, player 16/25.
                client.wait_for(lambda f: matches_regions(f, [HEADER, enemy, sword])
                                and pixels(f, [(176, 212, 0x68ca88), (79, 212, 0xd2b86a), (96, 212, 0x344752)]))
            elif stage == "battle":
                frame = client.wait_for(lambda f: matches_regions(f, [enemy, sword])
                                        and pixels(f, [(181, 212, 0xff7777), (182, 212, 0x344752)]))
                # The same location sends east while a map is visible (tested in run).
                # Here a printable key must be the first byte received after the click.
                m = frame.metadata
                x = m["destination_x"] + 215 * m["destination_width"] // 800
                y = m["destination_y"] + 100 * m["destination_height"] // 600
                client.mouse(x, y, action=1, buttons=1)
                client.mouse(x, y, action=1, buttons=0)
                client.text("v")
                receive(peer, b"v")
                client.key("f1")
                client.key("f1")
                # Whole optional detail portraits, sampled independently from the stock PNGs.
                client.wait_for(lambda f: matches_regions(f, [
                    enemy, (310, 24, 124, 83, "ec2eeea65048f8faa52c12fd0f73b81abb032392264a32b7351208dbc0f85057"),
                    (438, 24, 124, 83, "9dc11d202a421a76f93d3f2db40afc2949d034e73243b3d0f58a32338e94d7e6")]))
                client.key("f1")
            elif stage == "last_hit" or stage == "end":
                client.wait_for(lambda f: matches_regions(f, [enemy, sword])
                                and pixels(f, [(168, 212, 0x344752)]))
        client.key("f10")
        client.wait_for(lambda f: f.metadata["columns"] == 80)


def without_assets(executable, reports):
    with connection(executable, reports, settings="AudioModes=0\n") as (client, root, peer, send):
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
        # The stock ANSI screen from the DOS probe is available without a cache file.
        captured = json.loads(Path(__file__).with_name("dos-client-probe.json").read_text())
        screen = next(ex for ex in captured["exchanges"] if ex["name"] == "local_ansi")
        send(bytes.fromhex(screen["peer_hex"]))
        receive(peer, b"\x05")
        # SHA-256 of top-down RGB from the independently extracted 5.11 PNGs.
        tile = (10, 10, 51, 31, "b41600ea7a4c7cad270bac53dfd0615e604bcb8985dac6df4a8f75f637dff497")
        item = (4, 427, 91, 31, "866d0cf5334424b99cc0274eed1cc1acdcb0aa1043efb7a9edd6061db9047460")
        scenes = {
            "CITY3": "f0541d15aa9c25125e61a1b3c4496735c34983e5b8f6b94b3168c5d836483950",
            "CYCLOPS": "23b53786489a84c31ddcd491c49800c08d3052ff832cd9627977a6554ae267ab",
            "DEFSACRE": "d89c6fc1e9036c08c5362f3753faf8eb91aad8e3a18db8f70d4682157aa196e7",
        }
        for name, digest in scenes.items():
            body = bytearray(815)
            body[20] = 64
            body[121] = 17
            body[750] = len(name)
            body[751:751 + len(name)] = name.encode("ascii")
            send_record(send, peer, 1, body)
            client.wait_for(lambda f: matches_regions(f, [HEADER, item, (5, 5, 301, 201, digest)]))
        body[750] = 0
        send_record(send, peer, 1, body)
        client.wait_for(lambda f: matches_regions(f, [HEADER, tile, item]))
        assert not any(assets.iterdir())
        client.key("f10")
        client.wait_for(lambda f: f.metadata["columns"] == 80)


def font_layout(executable, reports, encoding, height, override=None):
    # Letter A from the two original DOS strikes, in top-to-bottom row order.
    glyph = bytes.fromhex({12: "0000182442427e4242420000",
                           14: "00001c366363637f636363000000"}[height])
    settings = f"AudioModes=0\nLoDFontHeight={height}\n"
    with connection(executable, reports, encoding=encoding, settings=settings) as (client, root, peer, send):
        if override is not None:
            owner, = (root / "cache").glob("*/syncterm-cache-name.txt")
            assets = owner.parent / "LOD"
            assets.mkdir()
            if override == "custom":
                glyph = bytes([0x4a] * height)
                strike = bytearray(256 * height)
                strike[65 * height:66 * height] = glyph
            else:
                strike = bytes(256 * height - 1)
            (assets / f"FONT8X{height}.FNT").write_bytes(strike)
        send(b"\\GE\b\b\b\x1b[2J\x1b[H\x1b[1;37mA\x1b[25;79HA\x1b[6n")
        receive(peer, b"\xaf\x1b[25;80R")
        body = bytearray(815)
        # Known item picture in slot six. A full redraw must preserve both ANSI glyphs.
        body[121 + 5] = 17
        send_record(send, peer, 1, body)
        coords = [(x + bit, y + row, 0xffffff if bits & (128 >> bit) else 0)
                  for x, y in [(0, 218), (78 * 8, 218 + 24 * height)]
                  for row, bits in enumerate(glyph) for bit in range(8)]
        footer = 218 + 25 * height
        coords.append((0, footer, 0x344752))
        regions = [HEADER]
        if height == 12:
            regions.append((4 + 5 * 106, footer + 9, 91, 31,
                            "866d0cf5334424b99cc0274eed1cc1acdcb0aa1043efb7a9edd6061db9047460"))
        else:
            coords.extend((x, y, 0x101820) for x in range(640) for y in (footer + 1, 590))
        client.wait_for(lambda f: pixels(f, coords) and matches_regions(f, regions))
        client.key("f10")
        client.wait_for(lambda f: f.metadata["columns"] == 80)


if __name__ == "__main__":
    for codec in ("CP437", "UTF-8"):
        for height in (12, 14):
            font_layout(Path(sys.argv[1]), sys.argv[2], codec, height)
        battle(Path(sys.argv[1]), sys.argv[2], codec)
        run(Path(sys.argv[1]), sys.argv[2], codec)
    without_assets(Path(sys.argv[1]), sys.argv[2])
    font_layout(Path(sys.argv[1]), sys.argv[2], "CP437", 12, "custom")
    font_layout(Path(sys.argv[1]), sys.argv[2], "UTF-8", 14, "truncated")
