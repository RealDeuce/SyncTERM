#!/usr/bin/env python3
"""Commodore-only Punter menu, passive startup, wire capture, and stream handoff."""
# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
from pathlib import Path
import sys

from st_test_control_test import click_text, fixture, listener, receive

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "net" / "transfer" / "tests"))
from test_punter import TABS, END, expect, recv_file, send_file


class RecordingPeer:
    def __init__(self, peer):
        self.peer = peer
        self.wire = bytearray()

    def sendall(self, data):
        self.wire.extend(data)
        self.peer.sendall(data)

    def recv(self, size):
        return self.peer.recv(size)


def exercise(executable, mode, enabled, capture=False, unavailable=False):
    commodore = mode != "80x25"
    script = '''import "syncterm" for Capture, Conn, Hook, Host, Transfer
import "transfer_pick" for TransferFlow
'''
    if capture:
        script += '''var file = Host.pickSavePath(null, "punter.cap")
if (file == null || Capture.start(file, true) != null) Fiber.abort("capture")
'''
    # TAB has no visible glyph in PETSCII. A normal wire hook supplies a
    # printable replacement so delivery to the terminal can be observed.
    script += '''Hook.onWire(9, Fn.new {|byte| "7" })
var uploads = TransferFlow.uploadRows.map {|r| r[0] }.toList
var downloads = TransferFlow.downloadRows.map {|r| r[0] }.toList
for (kind in ["punter", "multi-punter"]) {
'''
    if commodore:
        script += '  if (!uploads.contains(kind) || !downloads.contains(kind)) Fiber.abort("missing protocol")\n'
    else:
        script += '''  if (uploads.contains(kind) || downloads.contains(kind)) Fiber.abort("unexpected protocol")
  for (work in [Fn.new { Transfer.download(kind, "demo") }, Fn.new { Transfer.upload(kind, "demo", 0) }]) {
    var attempt = Fiber.new(work)
    attempt.try()
    if (!(attempt.error is String) || !attempt.error.contains("Commodore")) Fiber.abort("mode check")
  }
'''
    script += '}\nConn.sendText("READY")\n'
    with listener() as server:
        entry = ("[Punter peer]\nConnectionType=Raw\nAddress=127.0.0.1\n"
                 f"Port={server.getsockname()[1]}\nScreenMode={mode}\nNoStatus=true\nHidePopups=true\n")
        if not enabled:
            entry += "AutoDetectMultiPunter=false\n"
        if unavailable:
            entry += "DownloadPath=/missing-punter-download-directory\n"
        with fixture(executable, entries=entry, script=script) as (client, root):
            client.wait_text("Punter peer")
            client.key("enter")
            with server.accept()[0] as connection:
                if capture:
                    frame = client.wait_text("punter.cap")
                    click_text(client, frame, str(Path("downloads") / "punter.cap"))
                    client.key("enter")
                receive(connection, b"READY")
                peer = RecordingPeer(connection)
                if not commodore or not enabled:
                    peer.sendall(TABS + b"123")
                    frame = client.wait_text("7" * 16 + "123")
                    assert not frame.application["transfer.active"]
                    if not commodore:
                        return
                    client.command_key(32)  # Physical D
                    client.wait_text("Multi-Punter")
                    client.key("end")
                    client.key("enter")
                    client.wait_for(lambda f: f.application.get("transfer.protocol") == 13)
                    peer.sendall(TABS)
                elif unavailable:
                    peer.sendall(TABS + b"DEMO,P\r")
                    frame = client.wait_text("Multi-Punter Download")
                    assert "Download Path" in frame.text and not frame.application["transfer.active"]
                    assert frame.application["transfer.reserved"]
                    client.text("y")
                    click_text(client, client.wait_text("Choose Download Directory"), "Select")
                elif capture:
                    peer.sendall(b"\x939")
                    for n in range(1, 16):
                        peer.sendall(b"\t")
                        frame = client.wait_text("9" + "7" * n)
                        assert not frame.application["transfer.active"]
                    peer.sendall(b"8")
                    client.wait_text("9" + "7" * 15 + "8")
                    peer.sendall(TABS[:15])
                    frame = client.wait_text("8" + "7" * 15)
                    assert not frame.application["transfer.active"]
                    peer.sendall(TABS[-1:])
                else:
                    peer.sendall(TABS + b"DEMO,P\r")
                if capture or not enabled:
                    peer.sendall(b"DEMO,P\r")
                if mode == "C128-40col":
                    existing = root / "downloads/DEMO.prg"
                    existing.write_bytes(b"original")

                    def skip():
                        client.wait_text("File Already Exists")
                        client.key("enter")  # Skip is initially selected.

                    def rename():
                        client.wait_text("File Already Exists")
                        client.key("end")
                        client.key("enter")
                        client.wait_text("New Filename")
                        client.text("other.prg")
                        client.key("enter")

                    send_file(peer, b"skipped", 1, skip)
                    peer.sendall(TABS + b"DEMO,P\r")
                    send_file(peer, b"renamed", 1, rename)
                    peer.sendall(TABS + b"NEXT,P\r")
                send_file(peer, b"\x01\x08\x00\xff", 1)
                peer.sendall(END + b"123456")
                frame = client.wait_text("123456")
                assert not frame.application["transfer.active"]
                downloaded = "DEMO.prg"
                if mode == "C128-40col":
                    assert existing.read_bytes() == b"original"
                    assert (root / "downloads/other.prg").read_bytes() == b"renamed"
                    downloaded = "NEXT.prg"
                assert (root / "downloads" / downloaded).read_bytes() == b"\x01\x08\x00\xff"
                if capture:
                    assert "9" + "7" * 15 + "8" + "7" * 16 in frame.text
                if not enabled:
                    client.command_key(32)  # Physical D
                    client.wait_text("Punter C1")
                    client.key("end")
                    client.key("up")
                    client.key("enter")
                    client.wait_text("Download Filename")
                    client.text("cancel.prg")
                    client.key("enter")
                    receive(connection, b"GOO")
                    client.wait_text("File type")
                    peer.sendall(b"ACK")
                    receive(connection, b"S/B")
                    peer.sendall(bytes.fromhex("03 02 46 04 04 ff 01"))
                    receive(connection, b"BAD")
                    short = client.wait_text("7 of 8 bytes")
                    assert "File type: received 7 of 8 bytes" in short.text
                    assert "ETA:" not in short.text
                    client.key("escape")
                    done = client.wait_text("Hit any key")
                    assert done.text.count("Abort key pressed") == 1
                    assert done.text.count("Transfer cancelled") == 1
                    client.wait_for(lambda f: not f.application["transfer.active"])
                    peer.sendall(b"987654")
                    client.wait_text("987654")
                    assert not (root / "downloads/cancel.prg").exists()
            if capture:
                client.wait_for(lambda f: not f.application.get("session_active"))
                assert (root / "downloads/punter.cap").read_bytes() == bytes(peer.wire)


def scripted_uploads(executable):
    script = '''import "syncterm" for Conn, Hook, Session, Transfer
var root = Session.current.profile.ulDir
Hook.onWire(35) {|byte|
  var error = Transfer.upload("punter", root + "/demo.seq", 0)
  if (error != null) Fiber.abort(error)
  return true
}
Hook.onWire(36) {|byte|
  var error = Transfer.uploadBatch("multi-punter", [root + "/demo.seq"], 0)
  if (error != null) Fiber.abort(error)
  return true
}
Hook.every(20) {
  if (Transfer.active && Transfer.done) {
    var result = Transfer.result
    Transfer.endSession()
    if (result != null) Fiber.abort(result)
    Conn.sendText("DONE")
  }
}
Conn.sendText("READY")
'''
    def prepare(root):
        (root / "out").mkdir()
        (root / "out/demo.seq").write_bytes(b"\x00SEQ\xff")
        with (root / "syncterm.lst").open("a") as listing:
            listing.write(f"UploadPath={root / 'out'}\n")

    with listener() as server:
        entry = ("[Uploader]\nConnectionType=Raw\nAddress=127.0.0.1\n"
                 f"Port={server.getsockname()[1]}\nScreenMode=C64\nNoStatus=true\nHidePopups=true\n")
        with fixture(executable, entries=entry, script=script, prepare=prepare) as (client, _):
            client.wait_text("Uploader")
            client.key("enter")
            with server.accept()[0] as peer:
                receive(peer, b"READY")
                for batch in (False, True):
                    peer.sendall(b"$" if batch else b"#")
                    if batch:
                        expect(peer, TABS + b"DEMO,S\r")
                    assert recv_file(peer, 2) == b"\x00SEQ\xff"
                    if batch:
                        expect(peer, END)
                    expect(peer, b"DONE")


if __name__ == "__main__":
    exercise(sys.argv[1], "C64", True, capture=True)
    exercise(sys.argv[1], "C128-40col", True)
    exercise(sys.argv[1], "C128-80col", False)
    exercise(sys.argv[1], "80x25", True)
    exercise(sys.argv[1], "C128-80col", True, unavailable=True)
    scripted_uploads(sys.argv[1])
