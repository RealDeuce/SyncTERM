"""C64 screen and wire expectations from the Turbo56K v0.8 command table."""
import argparse
import contextlib
import struct
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/testing"))
from syncterm_control import SHIFT
from syncterm_fixture import fixture, listener, check_pixel_planes, click_text

ID = b"RT" + b"SYNCTERM".ljust(20) + bytes([0, 8])


def exchange(peer, wire, expected):
    peer.sendall(wire)
    actual = bytearray()
    while len(actual) < len(expected):
        part = peer.recv(len(expected) - len(actual))
        assert part, bytes(actual)
        actual.extend(part)
    assert actual == expected, (actual, expected)


@contextlib.contextmanager
def connected(opts, transport, script=None):
    with listener() as server:
        entry = (f"[Turbo test]\nGraphics=Turbo56K (C64)\nScreenMode=80x25\n"
                 f"ConnectionType={transport}\nTelnetDeferNegotiate=false\n"
                 f"Address=127.0.0.1\nPort={server.getsockname()[1]}\n")
        with fixture(opts.exe, entries=entry, script=script, reports=opts.reports) as (client, root):
            client.wait_text("Turbo test")
            client.key("enter")
            with server.accept()[0] as peer:
                peer.settimeout(5)
                yield client, root, peer


def block(preset, payload):
    return bytes([0x81, preset, 0x82]) + struct.pack("<H", len(payload)) + payload


def check_keys(client, peer, pasted_a):
    client.text("aAzZ")
    client.key(ord("a"))
    client.key(ord("z"), SHIFT)
    exchange(peer, b"", bytes.fromhex("41 c1 5a da 41 da"))
    client.clipboard("A")
    client.key("insert", SHIFT)
    exchange(peer, b"", bytes([pasted_a]))
    client.key("backspace")
    client.key("left")
    client.text("_←")
    client.key("escape")
    exchange(peer, b"", bytes.fromhex("14 9d 5f 5f 1b"))


def raw(opts):
    script = '''import "syncterm" for Conn, CTerm, Hook, Key
Hook.onKey(Key.f9) {|event|
  CTerm.reset()
  Conn.sendBytes("RESET")
  return true
}
Hook.onWire(88, Fn.new {|byte| "HI" })
'''
    with connected(opts, "Raw", script) as (client, root, peer):
        exchange(peer, bytes.fromhex("ff a2 fe"), ID)
        exchange(peer, bytes.fromhex("ff a3 9c a3 a1 a4 01 fe"), bytes([10, 128, 2, 40, 25]))
        load = bytes.fromhex("ff fe 09 00 58")
        exchange(peer, bytes.fromhex("ff 80 ff ff 82 05 00") + load + bytes.fromhex("a3 85 fe"), b"\x00")
        exchange(peer, bytes.fromhex("ff b5 05 15 b0 03 02") + b"X" + bytes.fromhex("ff b4"), bytes([5, 2]))
        exchange(peer, bytes.fromhex("ff b5 00 18 b1 00 01 b0 00 01") + b"DONE" +
                 bytes.fromhex("ff b4"), bytes([4, 1]))
        frame = client.wait_text("DONE")
        assert frame.metadata["columns"] == 40 and frame.metadata["rows"] == 25
        assert frame.lines[0] == "A" * 40 and frame.lines[7][3:5] == "HI"

        exchange(peer, bytes.fromhex("0e ff b4"), bytes([4, 1]))
        check_keys(client, peer, 0x61)
        exchange(peer, bytes.fromhex("8e ff b4"), bytes([4, 1]))
        check_keys(client, peer, 0x41)

        # The multicolor pairs 00/01/10/11 select background, screen high,
        # screen low and color RAM. Text editing stays below the split.
        image = block(0, b"%") + block(16, b"\x1b") + block(32, b"\x07")
        exchange(peer, b"\xff" + image + bytes.fromhex("b3 82 06 b0 00 00") +
                 b"MARK" + bytes.fromhex("ff b4"), bytes([4, 0]))
        frame = client.wait_text("MARK")
        assert frame.lines[2].startswith("MARK")
        check_pixel_planes(frame, [278,278,274,274,277,277,279,279],
                           start=frame.metadata["pixel_top"] * 320)

        # Verify hires pixels and pen changes, a diagonal, a filled rectangle,
        # an oval and a flood-fill enclosed by an outline on the same frame.
        draws = (bytes.fromhex("b3 03 00 99 01 02 98")
                 + struct.pack("<BBHH", 0x9a,1,1,0)
                 + struct.pack("<BB4H", 0x9b,1,8,0,11,3)
                 + struct.pack("<BB4HB", 0x9c,1,16,1,18,3,1)
                 + struct.pack("<BB4H", 0x9d,1,32,8,4,3)
                 + struct.pack("<BB4HB", 0x9c,1,40,0,44,4,0)
                 + struct.pack("<BBHH", 0x9e,1,42,2))
        exchange(peer, b"\xff" + draws + bytes.fromhex("b0 00 00") + b"HIRES" +
                 bytes.fromhex("ff b4"), bytes([5,0]))
        frame = client.wait_text("HIRES")
        assert frame.lines[3].startswith("HIRES")
        def at(x, y, values):
            check_pixel_planes(frame, [272+v for v in values], start=(frame.metadata["pixel_top"]+y)*320+x)
        at(0,0,[0,2,0])
        at(8,0,[2,0])
        at(8,2,[0,0,2,0])
        at(15,2,[0,2,2,2,0])
        at(31,5,[2,2,2])
        at(27,8,[0,2,0])
        at(39,2,[0,2,2,2,2,2,0])

        # The underlying screen RAM remains writable while a full bitmap
        # is visible. Switching back to text reveals the same screen code.
        exchange(peer, bytes.fromhex("ff b3 00 00 91 00 00 b0 00 00") + b"Q" +
                 bytes.fromhex("ff b4"), bytes([1,0]))
        exchange(peer, bytes.fromhex("ff 90 00 00 0c b7 07") + b"Y" +
                 bytes.fromhex("ff b4"), bytes([2,0]))
        frame = client.wait_text("qy")
        assert frame.lines[0].startswith("qy")
        assert frame.cells[1].foreground == 279 and frame.cells[1].background == 284, frame.cells[1]
        check_keys(client, peer, 0x61)
        exchange(peer, bytes.fromhex("8e ff b5 02 04 b1 02 01 b1 03 02 b1 04 03 b6 01 fe ff b4"), bytes([0,0]))
        frame = client.wait_text("B" * 40)
        assert frame.lines[2:5] == ["B" * 40, "C" * 40, " " * 40]
        assert frame.cells[1].foreground == 279 and frame.cells[1].background == 284
        exchange(peer, bytes.fromhex("ff b6 ff fe ff b4"), bytes([0,0]))
        frame = client.wait_text("C" * 40)
        assert frame.lines[2:5] == [" " * 40, "B" * 40, "C" * 40]

        # A prompt accepts only complete checked blocks. The name is a
        # suggestion and the local picker supplies the destination.
        peer.sendall(bytes.fromhex("ff 86 f0") + b"PROGRAM\0")
        frame = client.wait_text("Save Turbo56K file")
        assert "PROGRAM.prg" in frame.text
        click_text(client, frame, "[ New ]")
        client.key("enter")
        exchange(peer, b"", b"\x81")
        exchange(peer, bytes.fromhex("00 09 29 b1") + b"123456789", b"\x81")
        exchange(peer, bytes(6) + bytes.fromhex("ff a2 fe"), ID)
        assert (root / "downloads/PROGRAM.prg").read_bytes() == b"123456789"

        # Zero count denotes a complete 64 KiB transfer. This preset wraps
        # through the C64 address space and leaves the previous raw load intact.
        exchange(peer, bytes.fromhex("ff 81 10 82 00 00") + bytes(range(256))*256 +
                 bytes.fromhex("a2 fe"), ID)
        # The muted device still provides the synchronisation the BBS waits for.
        exchange(peer, bytes.fromhex("ff 84") + bytes.fromhex("04 00 00 00 00")*50, b"\x01")
        client.text("z")
        exchange(peer, b"", b"\xff")
        exchange(peer, bytes.fromhex("00 ff a2 fe"), ID)

        # A local reset interrupts an incomplete raw transfer. Its prefix
        # cannot replace the completed transfer in the menu.
        exchange(peer, bytes.fromhex("ff a2 80 00 09 82 10 00 be ef"), ID)
        client.key("f9")
        exchange(peer, b"", b"RESET")
        exchange(peer, b"AFTER" + bytes.fromhex("ff b4"), bytes([5,0]))

        client.command_key(44)
        click_text(client, client.wait_text("SyncTERM Online Menu"), "File Transfers")
        menu = client.wait_text("Save last load as PRG")
        click_text(client, menu, "Save last load as PRG")
        click_text(client, client.wait_text("[ New ]"), "[ New ]")
        client.text("raw.prg")
        client.key("enter")
        client.wait_text("AFTER")
        assert (root / "downloads/raw.prg").read_bytes() == b"\xff\xff" + load


def telnet(opts):
    with connected(opts, "Telnet") as (_, _, peer):
        exchange(peer, b"", bytes.fromhex("ff fb 03 ff fd 03 ff fb 00 ff fd 00 ff fd 01"))
        peer.sendall(bytes.fromhex("ff fd 00 ff fb 00"))
        # IAC doubling belongs to Telnet. CR, NUL and embedded Turbo56K
        # delimiters each consume one payload byte in negotiated binary mode.
        wire = bytes.fromhex("ff 80 00 20 82 05 00 ff 0d 00 fe ff a2 fe")
        exchange(peer, wire.replace(b"\xff", b"\xff\xff"), ID)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("exe")
    parser.add_argument("--reports", default="reports/test-control")
    opts = parser.parse_args()
    raw(opts)
    telnet(opts)
