#!/usr/bin/env python3
"""Exercise connected Kermit pickers, file grants and terminal handoff."""
# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
from pathlib import Path
import sys

from st_test_control_test import click_text, fixture, listener, receive

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "net" / "transfer" / "tests"))
from test_kermit import BASIC, INIT, MSDOS, TEXT, get, packet, send


def run(executable):
    def prepare(root):
        (root / "out").mkdir()
        (root / "out/local.bin").write_bytes(b"\x82\n")
        with (root / "syncterm.lst").open("a") as listing:
            listing.write(f"UploadPath={root / 'out'}\n")

    with listener() as server:
        entry = ("[File peer]\nConnectionType=Raw\nAddress=127.0.0.1\n"
                 f"Port={server.getsockname()[1]}\nNoStatus=true\nHidePopups=true\n")
        script = 'import "syncterm" for Conn\nConn.sendText("READY")\n'
        with fixture(executable, entries=entry, script=script, prepare=prepare) as (client, root):
            client.wait_text("File peer")
            client.key("enter")
            with server.accept()[0] as peer:
                receive(peer, b"READY")
                client.command_key(32)
                client.wait_text("Kermit")
                client.key("end")
                client.key("up")
                client.key("enter")
                client.wait_text("Kermit Mode")
                client.key("enter")
                client.wait_for(lambda f: f.application.get("transfer.protocol") == 15)
                send(peer, 0, b"S", BASIC)
                send(peer, 1, b"F", b"demo.bin")
                send(peer, 2, b"D", b"##k#@")
                send(peer, 3, b"Z")
                peer.sendall(packet(4, b"B") + b"Back online")
                get(peer, 4, b"Y")
                client.wait_text("Back online")
                assert (root / "downloads/demo.bin").read_bytes() == b"#k\x00"
                client.command_key(32)
                client.wait_text("Kermit")
                client.key("end")
                client.key("up")
                client.key("enter")
                client.wait_text("Automatic")
                client.key("down")
                client.key("enter")
                client.wait_for(lambda f: f.application.get("transfer.protocol") == 15)
                assert send(peer, 0, b"S", MSDOS)[7:8] == b"1"
                send(peer, 1, b"F", b"TEST2.ZIP")
                send(peer, 2, b"A", b'."U8"#AMJ*!A@ ')
                send(peer, 3, b"D", b"PK#C#D#\xc2#M#J")
                send(peer, 4, b"Z")
                peer.sendall(packet(5, b"B") + b"Binary complete")
                get(peer, 5, b"Y")
                client.wait_text("Binary complete")
                assert (root / "downloads/TEST2.ZIP").read_bytes() == b"PK\x03\x04\x82\r\n"
                client.command_key(22)
                client.wait_text("Kermit Batch")
                client.key("end")
                for _ in range(4):
                    client.key("up")
                client.key("enter")
                off = client.wait_text("Force-3 CRC: Off")
                client.key("end")
                for state in ("On", "Off", "On"):
                    client.key("enter")
                    frame = client.wait_text("Force-3 CRC: " + state)
                    # Only the toggle value should change in the menu text.
                    assert frame.text.replace("Force-3 CRC: On ", "Force-3 CRC: Off") == off.text, frame.lines
                client.key("up")
                client.key("up")
                client.key("enter")
                click_text(client, client.wait_text("local.bin"), "local.bin")
                client.key("enter")
                params = INIT.replace(b"3", b"5")
                assert get(peer, 0, b"S", 3)[:17] == params[:17]
                peer.sendall(packet(0, b"Y", params, 3))
                for seq, kind in enumerate((b"F", b"A", b"D", b"Z", b"B"), 1):
                    data = get(peer, seq, kind, 3)
                    if kind == b"A":
                        assert TEXT in data
                    elif kind == b"D":
                        assert data == b"\xc3\xa9#M#J"
                    peer.sendall(packet(seq, b"Y", method=3) + (b"Upload complete" if kind == b"B" else b""))
                client.wait_text("Upload complete")


if __name__ == "__main__":
    run(sys.argv[1])
