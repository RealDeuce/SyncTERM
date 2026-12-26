#!/usr/bin/env python3
"""Select CompuServe B+ in both connected transfer menus."""
# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
from pathlib import Path
import sys

from st_test_control_test import click_text, fixture, listener, receive

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "net" / "transfer" / "tests"))
from test_bplus import ack, expect, negotiate


def run(executable):
    payload = b"\x00B+\x03\x10\x91\xff"

    def prepare(root):
        (root / "out").mkdir()
        (root / "out/local.bin").write_bytes(payload)
        with (root / "syncterm.lst").open("a") as listing:
            listing.write(f"UploadPath={root / 'out'}\n")

    with listener() as server:
        entry = ("[CompuServe]\nConnectionType=Raw\nAddress=127.0.0.1\n"
                 f"Port={server.getsockname()[1]}\nNoStatus=true\nHidePopups=true\n")
        script = 'import "syncterm" for Conn\nConn.sendText("READY")\n'
        with fixture(executable, entries=entry, script=script, prepare=prepare) as (client, root):
            client.wait_text("CompuServe")
            client.key("enter")
            with server.accept()[0] as peer:
                receive(peer, b"READY")
                peer.sendall(b"\x05Still online")
                assert not client.wait_text("Still online").application["transfer.active"]
                client.command_key(32)  # Physical D
                client.wait_text("CompuServe B+")
                client.key("end")
                client.key("enter")
                client.wait_for(lambda f: f.application.get("transfer.protocol") == 14)
                seq, frame = negotiate(peer, 3)
                peer.sendall(frame(seq, b"TDBdemo.bin") + frame(seq + 1, b"N" + payload))
                expect(peer, ack(seq) + ack(seq + 1))
                peer.sendall(frame(seq + 2, b"TC") + b"Back online")
                expect(peer, ack(seq + 2))
                client.wait_text("Back online")
                assert (root / "downloads/demo.bin").read_bytes() == payload
                client.command_key(22)  # Physical U
                client.wait_text("CompuServe B+")
                client.key("end")
                client.key("up")
                client.key("up")
                client.key("enter")
                click_text(client, client.wait_text("local.bin"), "local.bin")
                client.key("enter")
                client.wait_for(lambda f: f.application.get("transfer.protocol") == 14)
                seq, frame = negotiate(peer, 1)
                peer.sendall(frame(seq, b"TUBremote.bin"))
                expect(peer, frame(seq + 1, b"N" + payload))
                peer.sendall(ack(seq + 1))
                expect(peer, frame(seq + 2, b"TC"))
                peer.sendall(ack(seq + 2) + b"Upload complete")
                client.wait_text("Upload complete")


if __name__ == "__main__":
    run(sys.argv[1])
