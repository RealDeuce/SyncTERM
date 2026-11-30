"""Drive the native bitmap client through a turn originally captured from METAL.EXE."""
from hashlib import sha256
from itertools import groupby
from pathlib import Path
import select
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tests"))
from st_migrated_control_test import connection, receive
from replay import groups, explicit_conquest_tail, turns, units, replace_final_units

trace = [line.split()[1:] for line in Path(__file__).with_name("turn.trace").read_text().splitlines()]
exchanges = [b"".join(bytes.fromhex(data) for _, data in rows)
             for _, rows in groupby(trace, key=lambda row: row[0])]


def palette_frame(color):
    header = b"Metal Knights PIC File".ljust(128, b"\0")
    full, rest = divmod(64000, 63)
    pixels = bytes((255, 1)) * full + bytes((192 + rest, 1))
    return header + pixels + b"\x0c" + (bytes(3) + bytes(color)).ljust(768, b"\0")


def glyphs_match(frame, word, x, y, digest, ink=0x606060, face=0xa5a5a5):
    if frame.metadata["plane_width"] != 320:
        return False
    for plane in (frame.primary, frame.alternate):
        pixels = [plane[row*320+col] & 0xffffff for row in range(y, y+8)
                  for col in range(x, x+6*len(word))]
        if set(pixels) != {ink, face} or sha256(bytes(c == ink for c in pixels)).hexdigest() != digest:
            return False
    return True


def run(exe, reports, codec):
    with connection(exe, reports, encoding=codec, settings="AudioModes=0\n") as (client, root, peer, send):
        def expect(data):
            receive(peer, data, root / "wire.bin")

        def replay(first, last):
            for i in range(first, last + 1):
                (expect if i % 2 else send)(exchanges[i])

        def wait_at_splash():
            replay(1, 6)
            # The DOS trace groups the handshake ACK and first lobby probe.
            # SyncTERM sends only the ACK until the user dismisses the title.
            assert receive(peer, b"\x01", root / "wire.bin") == b"\x01"

            def splash(frame):
                # Stock INTRO.PIC pixels and the P from the DATA.PIC glyph sheet.
                mask = "77ee7459a1aac63117f3c796451a5131be2e1aaf5a4efc6e34f381ec7fa21067"
                return glyphs_match(frame, "P", 85, 192, mask, 0xeaeaea, 0) and all(
                    plane[y*320+x] & 0xffffff == color for plane in (frame.primary, frame.alternate)
                    for x, y, color in ((160, 88, 0x202020), (158, 119, 0xcacaca)))

            client.wait_for(splash)
            client.command_key(44)
            client.wait_text("SyncTERM Online Menu")
            client.key("escape")
            client.wait_for(splash)
            assert not select.select([peer], [], [], 0.1)[0], "Lobby request before splash dismissal"

        owner, = (root / "cache").glob("*/syncterm-cache-name.txt")
        other = root / "cache" / "another-entry" / "MK"
        other.mkdir(parents=True)
        (other / "ECRAN.PIC").write_bytes(palette_frame((204, 0, 0)))
        if codec == "UTF-8":
            (owner.parent / "MK").mkdir(exist_ok=True)
            (owner.parent / "MK/ECRAN.PIC").write_bytes(palette_frame((40, 80, 120)))
        send(b"BBS MAIN\r\n*METAL ")
        client.wait_text("BBS MAIN")
        send(b"KNIGHTS*")
        wait_at_splash()
        if codec == "CP437":
            client.text("q")  # Dismissal must not also quit the lobby.
        else:
            client.key("f2")
        expect(b"Y")
        replay(8, 9)
        # Three callers joined between inspections on the DOS door. Open as Alice.
        send(b"\xfe\x01\xfe\xfe\x01\xfe\x01\xfe\x01")
        # METAL.EXE 0.83b, protected-lobby.trace after enrollment. Sample the
        # landscape, outer bevel and title bevel, then compare whole 6x8 glyph
        # cells to ink masks from the original 2x DOSBox capture.
        samples = ((0, 0, 0x554aa0), (6, 8, 0xdadada), (7, 9, 0xaaaaaa),
                   (310, 190, 0x757575), (104, 16, 0xdadada), (201, 28, 0x757575))
        frame = client.wait_for(lambda f: f.metadata["plane_width"] == 320 and all(
            plane[y*320+x] & 0xffffff == color for plane in (f.primary, f.alternate)
            for x, y, color in samples))
        for word, x, y, digest in (
                ("Metal Knights!", 110, 19, "39ba1d30838691345413250ae1013b5d5d730518be41b61f12d1d011780aa6c4"),
                ("Waiting:", 12, 64, "5b54b5d3e92138aeb29448aa89422abd64966e3210bfc1edc064ce58eec6eb2f"),
                ("1", 82, 75, "130088a0784443fad26b92f990e3c5051e9cb97012f77074ed9c002f57670fb6"),
                ("J)oin a Game", 20, 126, "c8f56d3624c7a028961810a676df04ee214bc8427374e2a3606a7e66c0b25b41")):
            assert glyphs_match(frame, word, x, y, digest, 0x656565, 0xaaaaaa), word
        def mouse_at(x, y, buttons):
            m = frame.metadata
            px = m["destination_x"] + (2*x+1)*m["destination_width"] // (2*m["plane_width"])
            py = m["destination_y"] + (2*y+1)*m["destination_height"] // (2*m["plane_height"])
            client.mouse(px, py, action=1, buttons=buttons)

        def click(x, y):
            mouse_at(x, y, 1)
            mouse_at(x, y, 0)

        if codec == "CP437":
            client.text("m")
            expect(b"M")
            # The map list is still on the server. Type ahead its View command,
            # open and cancel Disconnect, then let that same command run.
            client.text("v")
            client.command_key(35)
            client.wait_text("Are you sure?")
            client.key("escape")
            send(exchanges[12])
            expect(b"W\0")
            # The stock and live maps have identical payloads. The original stock
            # file omits the five-byte MK2 header counted by the game's T size.
            send(bytes.fromhex("137b") + exchanges[36][2:])
            replay(37, 44)
            expect(b"\1")
            def selected_at_center(f):
                return f.metadata["plane_width"] == 320 and all(
                    plane[(95+y)*320+110+x] & 0xffffff == 0xffffff
                    for plane in (f.primary, f.alternate) for y in (0, 14) for x in range(15))

            def terrain(f, x):
                return [plane[y*320+x:y*320+x+90] for plane in (f.primary, f.alternate)
                        for y in range(30, 60)]

            before = client.wait_for(selected_at_center)
            shifted = terrain(before, 115)
            assert shifted != terrain(before, 10)
            client.key("right")
            client.wait_for(lambda f: selected_at_center(f) and terrain(f, 10) == shifted)
            client.key("left")
            client.key("enter")  # Exit during the return pan.
            client.text("v")
            client.key("enter")
            client.key("escape")
            expect(b"Y")  # The second preview read the per-entry stock cache locally.
            send(b"\1")
            expect(b"G")
            # Fill the first line with three-digit IDs, then inspect the first
            # ID on the second page by clicking its displayed position.
            send(b"\xfe" + bytes(range(230, 240)) + b"\xfe"*4 + b"\x0a")
            client.key("page_down")
            mouse_at(92, 55, 1)
            expect(b"S\xef")
            send(b"\x03")  # Game was removed before inspection.
            mouse_at(92, 55, 0)
            client.key("enter")
            expect(b"Y")
            send(b"\x01")
            expect(b"G")
            send(b"\xfe\x01\xfe\xfe\x01\xfe\x01\xfe\x01")
            stock, = (owner.parent / "MK").glob("stock-*.map")
            assert stock.read_bytes().startswith(b"MK2dd")
        client.text("p1")
        client.key("enter")
        replay(27, 44)
        expect(b"\x01")
        def field(frame):
            if frame.metadata["plane_width"] != 320:
                return False
            value = frame.primary[95 * 320 + 110]  # Top-left pixel of selected tile at 40,32.
            return (value & 0xffffff) == 0xffffff
        frame = client.wait_for(field)
        for plane in (frame.primary, frame.alternate):
            frame_color = plane[184 * 320 + 319] & 0xffffff
            assert frame_color == 0x6f6f6f, hex(frame_color)  # Original ECRAN.PIC, even with a cached PIC.
        assert not (other / "game-1.map").exists()
        assert (owner.parent / "MK/game-1.map").read_bytes().startswith(b"MK2dd")
        assert not (root / "cache/MK").exists()
        if codec == "CP437":
            client.text("m2")
            client.key("enter")
            client.text("Local fixture.")
            client.key("escape")
            client.text("y")
            for who, data in groups(Path(__file__).with_name("mail-compose.trace.gz")):
                (send if who == b"D" else expect)(data)
        client.text("by")
        if codec == "UTF-8":
            click(117, 102)  # Base under the inspection cursor.
            # The original base.png places this action in the left pane.
            client.wait_for(lambda f: glyphs_match(f, "Ground Units", 22, 27,
                "1acfd8459341594a045e905b9f396d42e0544efd81fa2430c3b7213c948316ff"))
            click(24, 30)    # Ground shop.
        else:
            client.key("enter")
            client.text("g")
        expect(b"H")
        if codec == "UTF-8":
            # Column headers from the original upper-research-air32-shop.png.
            client.wait_for(lambda f: glyphs_match(f, "Grd Air Def Ran Spd Cst", 121, 11,
                "f9f503f71c4395121d1e8f302c8bb1998c1b08a0bf17fbb9c28c5bcb7ea90776"))
            click(25, 29)    # Top of the first unit sprite, above the text baseline.
        else:
            client.key("enter")
        expect(b"P")
        client.key("escape")  # Leave soldier activation.
        client.key("escape")
        client.text("y")
        expect(b"Y")
        replay(46, 56)
        client.text("q")
        expect(b"Q")
        send(b"\r\nBACK AT BBS\x1b[5n")
        expect(b"\x1b[0n")
        client.wait_text("BACK AT BBS")
        # Revision mismatch gives the door its text-mode response and releases the wire.
        send(b"\r\n*METAL KNIGHTS*")
        expect(b"\x01")
        send(b"\xfe")
        expect(exchanges[3])
        send(b"\x0d")
        expect(b"\x02")
        send(b"\r\nTEXT LOBBY\x1b[5n")
        expect(b"\x1b[0n")
        client.wait_text("TEXT LOBBY")

        send(b"\r\n*METAL KNIGHTS*")
        wait_at_splash()
        if codec == "CP437":
            client.key("enter")
            expect(b"Y")
            replay(8, 10)
            client.wait_for(lambda f: f.metadata["plane_width"] == 320)
        # The door can time out in the lobby or while the splash is paused.
        send(b"\r\nReturning to BBS...\x1b[5n")
        expect(b"\x1b[0n")
        client.wait_text("Returning to BBS...")


def victory(exe, reports):
    path = Path(__file__).with_name("client-victory.trace.gz")
    packets = groups(path)
    turn = explicit_conquest_tail(list(turns(path))[1])
    with connection(exe, reports, settings="AudioModes=0\n") as (client, root, peer, send):
        def expect(data):
            receive(peer, data, root / "wire.bin")

        def play(chunks):
            for who, data in chunks:
                (send if who == b"D" else expect)(data)

        play(packets[:7])
        client.key("enter")
        play(packets[7:11])
        client.wait_for(lambda f: f.metadata["plane_width"] == 320)
        client.text("p1")
        client.key("enter")
        play(packets[35:37])
        play(turn[:8])
        expect(b"\x01")
        client.key("tab")
        client.key("enter")
        expect(b"P")
        client.key("right")
        expect(turn[8][1][2:])
        play(turn[9:10])  # The door acknowledges the defeat message.
        client.key("enter")
        client.key("escape")
        client.text("y")
        play(turn[10:])
        play(packets[55:59])
        client.text("q")
        expect(b"Q")
        send(b"\r\nVICTORY AT THE BBS\x1b[5n")
        expect(b"\x1b[0n")
        client.wait_text("VICTORY AT THE BBS")


def protected_lobby(exe, reports):
    packets = groups(Path(__file__).with_name("protected-lobby.trace.gz"))
    with connection(exe, reports, settings="AudioModes=0\n") as (client, root, peer, send):
        def play(chunks):
            for who, data in chunks:
                if who == b"D":
                    send(data)
                else:
                    receive(peer, data, root / "wire.bin")

        play(packets[:7])
        client.text("雪")  # Text outside CP437 also dismisses the splash.
        play(packets[7:11])
        client.wait_for(lambda f: f.metadata["plane_width"] == 320)
        for password, first in (("wrong", 11), ("secret", 13)):
            client.text("j1")
            client.key("enter")
            play(packets[first:first+2])
            client.text("y" + password)
            client.key("enter")
            if password == "wrong":
                client.key("enter")
                play([(b"C", b"Y"), *packets[8:11]])
        client.text("ScoutAce")
        client.key("enter")
        play(packets[15:21])
        client.text("q")
        play(packets[21:])
        client.wait_text("Returning to BBS")


def university(exe, reports, member):
    # DOS factory snapshot with an owned city, no university and 1000 credits.
    # The expected order is derived from the documented Ground cost and queue layout.
    path = Path(__file__).with_name("stock-purchases.trace.gz")
    packets = groups(path, b"ground")
    def adjust(wire, offset, fmt, value):
        old, = struct.unpack_from(fmt, wire, offset)
        checksum, = struct.unpack_from(">H", wire, len(wire)-2)
        struct.pack_into(fmt, wire, offset, value)
        struct.pack_into(">H", wire, len(wire)-2, (checksum + value - old) & 65535)

    handshake = bytearray(packets[6][1])
    adjust(handshake, 28, "B", member)
    if not member:
        adjust(handshake, 29, "B", 1)  # This guest is already enrolled in one game.
    packets[6] = (b"D", handshake)
    for pos in (14, 25):
        who, data = packets[pos]
        roster = bytearray(data)
        adjust(roster, 14+44, "B", 6)
        if pos == 25:
            adjust(roster, 14+33, ">H", 920)  # 3 * Panther price (40) - 40.
            adjust(roster, 14+49, "B", 1)     # Ground queue is the last queue byte.
        packets[pos] = who, roster
    records = units(packets[27][1])
    assert records[2][:-20] == b"Riga"
    records[2][-8] = 7
    packets[27] = replace_final_units([packets[27], None], records)[0]
    with connection(exe, reports, settings="AudioModes=0\n") as (client, root, peer, send):
        def play(chunks):
            for who, data in chunks:
                if who == b"D":
                    send(data)
                else:
                    receive(peer, data, root / "wire.bin")
        play(packets[:7])
        client.key("enter")
        play(packets[7:11])
        if not member:
            client.text("c")
            client.key("enter")
            play([(b"C", b"Y"), *packets[8:11]])  # Guest limit returns to lobby before creation.
        client.text("p1")
        client.key("enter")
        play(packets[11:21])
        receive(peer, b"\1", root / "wire.bin")
        for key in ("right", "right", "right", "down", "enter"):
            client.key(key)
        receive(peer, b"V", root / "wire.bin")
        # METAL.EXE city-menu.png. The city name goes inside VILLE's engraved title.
        client.wait_for(lambda f: glyphs_match(f, "City", 12, 13,
            "d6943a5345c8849043670e6838ee48f042e585cc3669942285d9196cb4fbbe73"))
        client.text("bugy")
        for _ in range(3):
            client.key("escape")
        client.text("y")
        receive(peer, b"Y", root / "wire.bin")
        play(packets[22:33])
        client.text("q")
        receive(peer, b"Q", root / "wire.bin")
        send(b"\r\nReturned from research")
        client.wait_text("Returned from research")


if __name__ == "__main__":
    for encoding in ("CP437", "UTF-8"):
        run(Path(sys.argv[1]), sys.argv[2], encoding)
    victory(Path(sys.argv[1]), sys.argv[2])
    protected_lobby(Path(sys.argv[1]), sys.argv[2])
    for member in (0, 1):
        university(Path(sys.argv[1]), sys.argv[2], member)
