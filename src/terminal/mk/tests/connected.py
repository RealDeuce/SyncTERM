"""Drive the native bitmap client through a turn originally captured from METAL.EXE."""
from itertools import groupby
from pathlib import Path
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


def run(exe, reports, codec):
    with connection(exe, reports, encoding=codec, settings="AudioModes=0\n") as (client, root, peer, send):
        def expect(data):
            receive(peer, data, root / "wire.bin")

        def replay(first, last):
            for i in range(first, last + 1):
                (expect if i % 2 else send)(exchanges[i])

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
        replay(1, 9)
        # Three callers joined between inspections on the DOS door. Open as Alice.
        send(b"\xfe\x01\xfe\xfe\x01\xfe\x01\xfe\x01")
        # Original INTRO.PIC pixels in the lobby, clear of the menu labels.
        def lobby_art(f):
            return f.metadata["plane_width"] == 320 and all(
                (plane[y*320+x] & 0xffffff) == color
                for plane in (f.primary, f.alternate)
                for x, y, color in ((160, 88, 0x202020), (158, 119, 0xcacaca), (190, 101, 0x202020)))
        frame = client.wait_for(lobby_art)
        # The gaps between commands and the unlit pixels of the S in "S Inspect"
        # retain INTRO.PIC, while the adjacent stroke uses the menu foreground.
        for plane in (frame.primary, frame.alternate):
            for x, y, color in ((53, 146, 0x555555), (64, 148, 0x858585),
                                (99, 146, 0x9a9a9a), (98, 146, 0xeeeeea)):
                assert (plane[y*320+x] & 0xffffff) == color, (x, y, hex(plane[y*320+x]))
        if codec == "CP437":
            client.text("m")
            expect(b"M")
            send(exchanges[12])
            client.text("v")
            expect(b"W\0")
            # The stock and live maps have identical payloads. The original stock
            # file omits the five-byte MK2 header counted by the game's T size.
            send(bytes.fromhex("137b") + exchanges[36][2:])
            replay(37, 44)
            expect(b"\1")
            client.key("right")
            client.key("enter")
            client.text("v")
            client.key("enter")
            client.key("escape")
            expect(b"Y")  # The second preview read the per-entry stock cache locally.
            send(b"\1")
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
        def click(x, y):
            m = frame.metadata
            px = m["destination_x"] + (2*x+1)*m["destination_width"] // (2*m["plane_width"])
            py = m["destination_y"] + (2*y+1)*m["destination_height"] // (2*m["plane_height"])
            client.mouse(px, py, action=1, buttons=1)
            client.mouse(px, py, action=1, buttons=0)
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
            click(12, 27)    # Ground shop.
        else:
            client.key("enter")
            client.text("g")
        expect(b"H")
        if codec == "UTF-8":
            click(20, 19)    # First unit in the shop.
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
        replay(1, 10)
        client.wait_for(lambda f: f.metadata["plane_width"] == 320)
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

        play(packets[:11])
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

        play(packets[:11])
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
        play(packets[:11])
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
