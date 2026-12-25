#!/usr/bin/env python3
"""End-to-end tests of the normal SyncTERM executable's testing bitmap driver."""
# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
import binascii
import itertools
import json
import os
from pathlib import Path
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import queue
import threading

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "testing"))
from syncterm_control import ALT, COMMAND, SHIFT, Cell, Client, CommandError, ProtocolError, Snapshot
from syncterm_fixture import (application, environment, fixture, click_cell, click_text, listener,
                              receive, check_pixel_planes, write_script)


def basic(executable):
    with fixture(executable, settings="[Unrelated]\nPreserve=yes\n") as (client, root):
        first = client.wait_text("Information")
        assert client.hello[1] & (1 << 12)
        assert first.application["session_active"] == 0
        if os.name == "posix":
            # Executable policy must cover process-directed signals too.
            os.kill(client.process.pid, signal.SIGPIPE)
            assert client.capture().application["session_active"] == 0
        original = bytes(first.primary)
        client.grid_resize(90, 30)
        client.wait_for(lambda snap: (snap.metadata["columns"], snap.metadata["rows"]) == (90, 30))
        client.grid_resize(80, 25)
        client.wait_for(lambda snap: (snap.metadata["columns"], snap.metadata["rows"]) == (80, 25))
        client.key("enter", ALT)
        assert client.capture().metadata["fullscreen"] == 1
        client.key("enter", ALT)
        assert client.capture().metadata["fullscreen"] == 0
        client.clipboard("private \U0001f4b0 clipboard")
        assert client.capture().clipboard == "private \U0001f4b0 clipboard"
        client.physical_key(29, True)  # focus loss must release held keys normally
        client.focus(False)
        client.focus(True)
        client.wait_for(lambda snap: snap.metadata["events_dequeued"] >= first.metadata["events_dequeued"] + 6)
        client.key("right", ALT)
        enlarged = client.wait_for(lambda s: s.metadata["scaling_millionths"] == 2000000)
        assert enlarged.metadata["output_width"] == first.metadata["output_width"] * 2
        client.resize(777, 611)
        resized = client.capture()
        assert (resized.metadata["output_width"], resized.metadata["output_height"]) == (777, 611)
        client.key("left", ALT)
        client.key("right", ALT)
        client.wait_for(lambda s: s.metadata["scaling_millionths"] == 2000000)
        assert bytes(first.primary) == original  # client capture owns storage too
        click_text(client, client.capture(), "Information")
        click_text(client, client.capture(), "Information")
        click_text(client, client.wait_text("Build Options"), "Build Options")
        client.wait_text("SyncTERM Build Options")
        for columns, rows in ((80, 25), (72, 24)):
            client.grid_resize(columns, rows)
            client.key("end")
            options = client.wait_text("MIDI")
            for method in ("WinMM", "Apple DLS", "ALSA Sequencer", "FluidSynth", "libADLMIDI"):
                assert any(method in line for line in options.lines), (method, options.lines)
        client.grid_resize(80, 25)
        client.key("end")
        options = client.wait_text("MIDI")
        while "Testing bitmap backend" not in options.text:
            assert "SyncTERM Build Options" not in options.text, options.lines
            previous = options.lines[1:-1]
            client.key("page_up")
            options = client.wait_for(lambda s: s.lines[1:-1] != previous)
        assert any("Testing bitmap backend" in line and "√" in line for line in options.lines)
        client.key("escape")
        client.wait_text("File Locations")
        client.key("escape")
        client.wait_text("Directory: Name")
        client.close()
        assert "ScalingFactor=2" in (root / "syncterm.ini").read_text()
        assert "[Unrelated]" in (root / "syncterm.ini").read_text()
        assert "Preserve=yes" in (root / "syncterm.ini").read_text()
        with application(executable, root) as restarted:
            frame = restarted.wait_text("Directory: Name")
            assert frame.metadata["scaling_millionths"] == 2000000


def session(executable, utf8):
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        listener.listen(1)
        listener.settimeout(15)
        port = listener.getsockname()[1]
        entries = ("[Capture]\nConnectionType=Raw\nAddress=127.0.0.1\n"
                   f"Port={port}\nScreenMode=80x25\nNoStatus=true\nHidePopups=true\n"
                   f"Encoding={'UTF-8' if utf8 else 'CP437'}\nRIP=Off\nForceLCF=true\n")
        with fixture(executable, entries=entries) as (client, root):
            client.wait_text("Capture")
            client.key("enter")
            with listener.accept()[0] as peer:
                peer.sendall(b"\x1b[2J\x1b[H\x1b[?7h" + b"A" * 80 + b"\x1b[0m")
                full = client.wait_for(lambda s: s.application.get("cterm.last_column_flag.set") == 1 and s.lines[0] == "A" * 80)
                assert full.application["connected"] == 1
                peer.sendall(b"\r\nNEXT\x1b[0m")
                next_frame = client.wait_text("NEXT")
                assert next_frame.application["cterm.last_column_flag.set"] == 0
                sample = "\U0001f579\ufe0f \U0001f4b0" if utf8 else "│ß"
                data = sample.encode("utf-8") if utf8 else b"\xb3\xe1"
                peer.sendall(b"\r\n" + data + b"\x1b[0m")
                seen = client.wait_text("💰" if utf8 else sample)
                assert any(seen.cell_text(cell) == ("💰" if utf8 else "│") for cell in seen.cells)
                # Private clipboard still uses the actual connection paste path.
                client.clipboard("PASTED-CONTROL")
                client.key("insert", SHIFT)
                receive(peer, b"PASTED-CONTROL")
                client.text("WIRE-INPUT")
                receive(peer, b"WIRE-INPUT")
                # Browser opening is observable through the driver's normal host op.
                url = b"https://example.invalid/control"
                peer.sendall(b"\r\n\x1b]8;;" + url + b"\x1b\\LINK\x1b]8;;\x1b\\\x1b[0m")
                link = client.wait_text("LINK")
                click_text(client, link, "LINK")
                opened = client.wait_for(lambda s: s.metadata["url_serial"] != 0)
                assert opened.url == url.decode()
                # Capture both blink phases via a driver-local timestamp override.
                peer.sendall(b"\x1b[4 q\x1b[?25h\x1b[24;1H\x1b[0m")
                solid = client.wait_for(lambda s: s.metadata["cursor_visible"] == 1 and s.metadata["cursor_blink"] == 0)
                client.presentation_time(1000)
                a = client.capture()
                client.presentation_time(1700)
                b = client.capture()
                assert a.rgb == b.rgb, "Solid cursor changed between presentation phases"
                peer.sendall(b"\x1b[3 q")
                client.wait_for(lambda snap: snap.metadata["cursor_blink"] == 1)
                client.presentation_time(1000)
                blink_a = client.capture()
                client.presentation_time(1133)
                blink_b = client.capture()
                assert blink_a.cells == blink_b.cells and blink_a.primary == blink_b.primary
                assert blink_a.alternate == blink_b.alternate and blink_a.rgb != blink_b.rgb
                client.presentation_time()
                client.key(ord('h'), ALT)
            client.wait_for(lambda s: s.application.get("session_active") == 0)
            client.wait_text("Directory: Name")
            assert full.lines[0] == "A" * 80  # valid after session teardown


def launch_script(executable):
    auto = 'import "syncterm" for Host\nHost.print("RUN-auto")\n'
    entry = 'import "syncterm" for Host\nHost.print("RUN-entry")\n'
    launch = ('import "syncterm" for Host\n'
              'if (Host.launchScript.endsWith("launch.wren")) Host.print("RUN-launch")\n')

    def prepare(root):
        write_script(root, "entry", entry)

    with tempfile.TemporaryDirectory(prefix="syncterm-launch-") as directory, listener() as server:
        path = Path(directory) / "launch.wren"
        entries = ("[Launch test]\nConnectionType=Raw\nAddress=127.0.0.1\n"
                   f"Port={server.getsockname()[1]}\nWrenScripts=entry\nHidePopups=true\n")

        def run(options, count=1):
            with fixture(executable, entries=entries, script=auto, prepare=prepare, extra=options) as (client, _):
                for _ in range(count):
                    client.wait_text("Launch test")
                    client.key("enter")
                    with server.accept()[0] as peer:
                        peer.sendall(b"SESSION-READY")
                        client.wait_text("SESSION-READY")
                        client.key(ord("h"), COMMAND)
                    client.wait_text("Directory: Name")
            log = bytes(client.stderr)
            assert b"continuing without scripts" not in log, log
            return log

        path.write_text(launch, encoding="utf-8")
        for options, count in ((["-w", str(path)], 2), (["-W" + str(path)], 1)):
            log = run(options, count)
            assert [line for line in log.splitlines() if line.startswith(b"RUN-")] == [
                b"RUN-auto", b"RUN-entry", b"RUN-launch"] * count, log

        # A module already run by the directory entry must not run twice.
        duplicate = Path(directory) / "entry.wren"
        duplicate.write_text('Fiber.abort("duplicate launch")\n', encoding="utf-8")
        log = run(["-w", str(duplicate)])
        assert log.count(b"RUN-entry") == 1 and b"[wren-connected]" not in log, log

        path.unlink()
        log = run(["-w", str(path)])
        assert b"cannot read" in log and b"launch.wren" in log, log
        path.write_text("var Broken =\n", encoding="utf-8")
        log = run(["-w", str(path)])
        assert b"compile launch:" in log, log
        path.write_text('Fiber.abort("launch failure")\n', encoding="utf-8")
        log = run(["-w", str(path)])
        assert b"runtime launch failure" in log, log


def frame(serial, op, payload=b""):
    return struct.pack("<IIIII", 16 + len(payload), 1, serial, op, 0) + payload


def raw_process(executable, root, extra=()):
    return subprocess.Popen([executable, "--test-control", "--test-directory", str(root), *extra],
                            stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, env=environment(),
                            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))


def read_exact(process, size, timeout=15):
    result = queue.Queue()
    def read():
        try:
            result.put(process.stdout.read(size))
        except BaseException as error:
            result.put(error)
    thread = threading.Thread(target=read, daemon=True)
    thread.start()
    try:
        data = result.get(timeout=timeout)
    except queue.Empty:
        process.kill()
        process.wait(timeout=timeout)
        raise TimeoutError("Raw control read timed out")
    finally:
        thread.join(timeout=timeout)
    if isinstance(data, BaseException):
        raise data
    if len(data) != size:
        raise EOFError(f"Expected {size} bytes; got {len(data)}")
    return data


def capture_reader():
    # Literal wire data verifies deferred cell ownership independently of the
    # server and rejects malformed cell lengths before any cells are accessed.
    def string(value):
        return struct.pack('<I', len(value)) + value
    metadata = dict(columns=1, rows=1, plane_width=1, plane_height=1, output_width=1, output_height=1)
    fields = struct.pack('<I', len(metadata)) + b''.join(
        string(k.encode()) + struct.pack('<Iq', 0, v) for k, v in metadata.items())
    cell = struct.pack('<IIIIHHHH', 65, 0x12345678, 0x81234567, 0, 2, 2, 0, 0)
    def payload(cells):
        sections = (fields, cells, bytes(65536*4), struct.pack('<I', 0x12345678),
                    struct.pack('<I', 0x12345678), struct.pack('<I', 0x10203),
                    struct.pack('<III', 1, 2, 65) + string(b'A'), struct.pack('<I', 0), string(b'')*3)
        return bytearray(b''.join(struct.pack('<II', tag, len(data)) + data
                                  for tag, data in enumerate(sections, 1)))
    raw = payload(cell)
    shown = Snapshot(raw)
    raw[:] = bytes(len(raw))
    assert shown.cells == (Cell(65, 0x12345678, 0x81234567, 0, 2, 2, 0, 0),)
    assert shown.lines == ['A']
    for cells in (b'', cell[:-1], cell+b'\0', cell*2):
        try:
            Snapshot(payload(cells))
        except ProtocolError:
            pass
        else:
            raise AssertionError('Malformed cell section accepted')
    check_pixel_planes(shown, [0x12345678])
    for phase in ('primary', 'alternate'):
        plane = getattr(shown, phase)
        plane[0] ^= 1
        try:
            check_pixel_planes(shown, [0x12345678])
        except AssertionError:
            pass
        else:
            raise AssertionError(f'{phase} mismatch accepted')
        plane[0] ^= 1


def protocol(executable):
    capture_reader()
    with fixture(executable) as (client, root):
        for op, payload, error in ((999, b"", -18), (2, b"unexpected", -1),
                                   (4, struct.pack("<II", 0, 1), -12),
                                   (4, struct.pack("<II", 4096, 4096), -12),
                                   (5, b"\xff", -2),
                                   (3, struct.pack("<9I", 2, 0xd800, *([0] * 7)), -2)):
            try:
                client.request(op, payload)
            except CommandError as exception:
                assert exception.status == error
            else:
                raise AssertionError(f"Command {op} unexpectedly succeeded")
        assert isinstance(client.capture(), Snapshot)
    # Exercise transport fragmentation and shutdown while its reader is idle.
    with tempfile.TemporaryDirectory(prefix="syncterm-pipes-") as directory:
        root = Path(directory)
        (root / "syncterm.ini").write_text("[SyncTERM]\nConfirmClose=false\n")
        for malformed in (b"\x00\x00\x00\x00", struct.pack("<I", 1024 * 1024 + 1), frame(1, 1)[:-1]):
            process = raw_process(executable, root)
            try:
                process.communicate(malformed, timeout=15)
                assert process.returncode == 0
            finally:
                if process.poll() is None:
                    process.kill()
                process.wait()
        process = raw_process(executable, root)
        try:
            for byte in frame(42, 1):
                process.stdin.write(bytes([byte]))
                process.stdin.flush()
            header = read_exact(process, 4)
            size, = struct.unpack("<I", header)
            response = read_exact(process, size)
            assert struct.unpack_from("<IIII", response) == (1, 42, 1, 0)
            # Requests arriving while the application is servicing a reply or
            # returning to its event wait must retain ordering and wake it.
            process.stdin.write(b"".join(frame(serial, 1) for serial in range(43, 75)))
            process.stdin.flush()
            for serial in range(43, 75):
                size, = struct.unpack("<I", read_exact(process, 4))
                response = read_exact(process, size)
                assert struct.unpack_from("<IIII", response) == (1, serial, 1, 0)
            # Closing both control ends while a large frame is being written
            # must also close the app, rather than killing it with SIGPIPE.
            process.stdin.write(frame(75, 2))
            process.stdin.flush()
            size, = struct.unpack("<I", read_exact(process, 4))
            assert size > 1024 * 1024  # ensure the snapshot writer has started
            process.stdout.close()
            process.stdin.close()
            process.wait(timeout=15)
            assert process.returncode == 0, (process.returncode, process.stderr.read().decode())
        finally:
            if process.poll() is None:
                process.kill()
            process.wait()
            for stream in (process.stdin, process.stdout, process.stderr):
                if not stream.closed:
                    stream.close()


        # Startup must reject non-pipe input, without opening a desktop window.
        rejected = subprocess.run([executable, "--test-control", "--test-directory", str(root)],
                                  stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                  stderr=subprocess.PIPE, env=environment(), timeout=15,
                                  creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        assert rejected.returncode != 0 and b"requires redirected pipe" in rejected.stderr
        # Natural application exit must join a writer blocked on an unread
        # snapshot, even when the parent keeps both pipe endpoints open.
        with socket.socket() as listener:
            listener.bind(("127.0.0.1", 0))
            listener.listen(1)
            listener.settimeout(15)
            process = raw_process(executable, root, ["-q", f"raw://127.0.0.1:{listener.getsockname()[1]}"])
            try:
                with listener.accept()[0] as peer:
                    process.stdin.write(frame(1, 1)); process.stdin.flush()
                    size, = struct.unpack("<I", read_exact(process, 4))
                    read_exact(process, size)
                    process.stdin.write(frame(2, 2)); process.stdin.flush()
                    size, = struct.unpack("<I", read_exact(process, 4))
                    assert size > 1024 * 1024  # far larger than the pipe buffer
                process.wait(timeout=15)
                assert process.returncode == 0, process.stderr.read().decode()
            finally:
                if process.poll() is None:
                    process.kill()
                process.wait()
                for stream in (process.stdin, process.stdout, process.stderr):
                    stream.close()


def cp437_delivery(executable):
    for mode in ("Off", "RIPv1", "RIPv3"):
        controls = {0, 7, 8, 9, 10, 12, 13, 27}
        if mode != "Off":
            controls.update((1, 2))  # SOH/STX can introduce RIP commands.
        if mode == "RIPv1":
            controls.update((11, 14, 15))  # Cursor down, suppressed SI/SO.
        printable = [byte for byte in range(256) if byte not in controls]
        with listener() as server:
            entry = ("[CP437 delivery]\nConnectionType=Raw\nAddress=127.0.0.1\n"
                     f"Port={server.getsockname()[1]}\nScreenMode=80x30\nEncoding=CP437\n"
                     f"RIP={mode}\nNoStatus=true\nHidePopups=true\n")
            with fixture(executable, entries=entry) as (client, root):
                client.wait_text("CP437 delivery")
                client.key("enter")
                with server.accept()[0] as peer:
                    peer.sendall(b"\x1b[2J\x1b[44m\x1b[?25l")
                    rows = [(b"", printable[i:i + 64]) for i in range(0, len(printable), 64)]
                    if mode == "Off":
                        rows.append((b"\0", sorted(controls)))
                    for row, (prefix, codes) in enumerate(rows, 2):
                        if prefix:
                            peer.sendall(b"\x1b[=255h")
                        # Start away from the margin so '!' is literal in every mode.
                        peer.sendall(f"\x1b[{row};2H".encode())
                        previous = client.wait_for(lambda f: f.application.get("cterm.x") == 2
                                                   and f.application.get("cterm.y") == row)
                        for column, byte in enumerate(codes, 2):
                            peer.sendall(prefix + bytes([byte]))
                            try:
                                frame = client.wait_for(lambda f: f.application["cterm.x"] == column + 1
                                                        and f.application["cterm.y"] == row, timeout=3)
                            except TimeoutError as error:
                                raise AssertionError(f"{mode}: no cursor advance for 0x{byte:02x}") from error
                            # Blue background on a fresh cell makes even space and NBSP observable.
                            assert frame.primary != previous.primary, (mode, hex(byte), column, row)
                            if mode == "Off":
                                cell = frame.cells[(row - 1) * frame.metadata["columns"] + column - 1]
                                assert cell.glyph == byte, (hex(byte), cell)
                            previous = frame


def automatic_zmodem(executable):
    with listener() as server:
        entry = ("[Transfer peer]\nConnectionType=Raw\nAddress=127.0.0.1\n"
                 f"Port={server.getsockname()[1]}\nEncoding=CP437\nRIP=Off\nNoStatus=true\nHidePopups=true\n")
        def prepare(root):
            with (root / "syncterm.lst").open("a") as profile:
                profile.write(f"DownloadPath={root / 'incoming-files'}\n")
        with fixture(executable, entries=entry, prepare=prepare) as (client, root):
            client.wait_text("Transfer peer")
            client.key("enter")
            with server.accept()[0] as peer:
                request = b"rz\r**\x18B00000000000000\r\x8a\x11"
                peer.sendall(request)
                notice = client.wait_text("ZMODEM Download")
                assert "incoming-files" in notice.text and "Download Path" in notice.text
                assert notice.application["transfer.active"] == 0
                assert notice.application["transfer.reserved"]
                client.key("escape")
                peer.sendall(request + b"BACK AT THE BBS")
                client.wait_text("BACK AT THE BBS")
                client.text("x")
                assert receive(peer, b"x") == b"x"
                (root / "incoming-files").mkdir()
                # Observe each partial write before allowing its successor onto the wire.
                peer.sendall(b"prompt*")
                client.wait_text("prompt*")
                peer.sendall(b"*")
                client.wait_text("prompt**")
                peer.sendall(b"\x18")
                client.wait_text("prompt**↑")
                peer.sendall(b"B")
                client.wait_text("prompt**↑B")
                peer.sendall(b"0")
                client.wait_text("prompt**↑B0")
                peer.sendall(b"X")
                client.wait_text("prompt**↑B0X")
                # The four-byte upload trigger has neither padding nor a header CRC.
                peer.sendall(b"\x18B01")
                picker = client.wait_text("Pick a file")
                assert picker.title == "SyncTERM - Transfer peer", picker.title
                client.key("escape")
                receive(peer, b"\x18" * 8)
                peer.sendall(b"\x18B00")
                receive(peer, b"**\x18B01")
                # Finish the triggering header, then end the batch and resume text.
                peer.sendall(b"000000000000\r\n**\x18B0800000000022d\r\n")
                receive(peer, b"**\x18B08")
                peer.sendall(b"OORESUMED*")
                client.wait_text("RESUMED*")


def transfer_directories(executable):
    script = '''import "syncterm" for Conn, Hook, Host, Session
import "sftp_app" for SftpFmt
var original = Session.current.profile
Hook.onWire(35) {|byte|
  var current = Session.current.profile
  if (current.ulDir.endsWith("downloads")) Conn.sendText("CHANGED")
  if (original.ulDir == "" && original.dlDir == "" && current.readOnly &&
      current.ulDir == Host.uploadPath && current.ulDir.endsWith("outgoing") &&
      current.dlDir.endsWith("downloads") && Host.downloadDir != null &&
      SftpFmt.statusChip(false, false, "local.txt", "/local.txt", 1, 0, null) == "[<>]") {
    Conn.sendText("UPDATED")
  }
  return true
}
Conn.sendText("READY")
'''
    with listener() as server:
        entry = ("[Directory peer]\nConnectionType=Raw\nAddress=127.0.0.1\n"
                 f"Port={server.getsockname()[1]}\nNoStatus=true\nHidePopups=true\n"
                 "DownloadPath=\nUploadPath=\n")
        with fixture(executable, entries=entry, script=script) as (client, root):
            (root / "downloads/local.txt").write_bytes(b"local")
            (root / "downloads/outgoing").mkdir()
            (root / "downloads/outgoing/send.txt").write_bytes(b"PAYLOAD")
            client.wait_text("Directory peer")
            client.key("enter")
            with server.accept()[0] as peer:
                receive(peer, b"READY")
                peer.sendall(b"CONNECTED")
                client.wait_text("CONNECTED")
                for cancel in (True, False):
                    client.command_key(22)  # Physical U
                    client.wait_text("Upload Protocol")
                    client.key("end")  # Raw
                    client.key("enter")
                    client.wait_text("Upload Path is blank")
                    client.text("y")
                    client.wait_text("Choose Upload Directory")
                    if cancel:
                        client.key("escape")
                        client.wait_for(lambda f: "CONNECTED" in f.text and "Confirm" not in f.text)
                    else:
                        client.key("down")  # Skip the parent directory.
                        client.key("enter")
                        click_text(client, client.wait_text("send.txt"), "Select")
                assert "send.txt" in client.wait_text("Pick a file").text
                client.key("enter")
                receive(peer, b"PAYLOAD")
                client.wait_for(lambda f: "CONNECTED" in f.text and not f.application["transfer.active"])
                client.command_key(32)  # Physical D
                client.wait_text("Download Protocol")
                client.key("enter")
                client.wait_text("Download Path is blank")
                client.text("y")
                click_text(client, client.wait_text("Choose Download Directory"), "Select")
                receive(peer, b"**\x18B01")
                peer.sendall(b"**\x18B0800000000022d\r\n")
                receive(peer, b"**\x18B08")
                peer.sendall(b"OOFINISHED")
                client.wait_text("Hit any key")
                client.key("enter")
                client.wait_text("FINISHED")
                peer.sendall(b"#")
                receive(peer, b"UPDATED")
                peer.sendall(b"\x18B01")
                client.wait_text("Pick a file")
                client.key("escape")
                receive(peer, b"\x18" * 8)
                # The menu can replace a valid session path, starting from the current directory.
                client.command_key(44)
                click_text(client, client.wait_text("SyncTERM Online Menu"), "File Transfers")
                click_text(client, client.wait_text("Upload Directory..."), "Upload Directory...")
                client.wait_text("send.txt")
                client.key("enter")  # Parent directory
                click_text(client, client.wait_text("local.txt"), "Select")
                peer.sendall(b"#")
                receive(peer, b"CHANGED")
            client.wait_text("Directory:")
            assert str(root / "downloads") not in (root / "syncterm.lst").read_text()
            # Even the default picker location can be unavailable.
            (root / "downloads").rename(root / "moved")
            client.key("enter")
            with server.accept()[0] as peer:
                receive(peer, b"READY")
                peer.sendall(b"\x18B01")
                client.wait_text("Upload Path is blank")
                client.text("y")
                client.wait_text("Choose Upload Directory")
                client.key("escape")
                receive(peer, b"\x18" * 8)


def door_detection(executable):
    entry = "[Door]\nConnectionType=Raw\nAddress=example.invalid\nPort=23\n"
    for retro in (False, True):
        settings = "MainUI=Retro\n" if retro else "MainUI=Classic\n"
        with fixture(executable, entries=entry, settings=settings) as (client, root):
            client.wait_text("Door")
            client.key("f2")
            frame = client.wait_text("Edit Directory Entry")
            click_text(client, frame, "Terminal")
            click_text(client, client.wait_text("Door Detection"), "All On" if retro else "Door Detection")
            frame = client.wait_text("Operation Overkill  On")
            click_text(client, frame, "Operation Overkill")
            client.wait_text("Operation Overkill  Off")
            client.key("escape")
            client.wait_for(lambda s: "Door Detection" in s.text and "Operation Overkill" not in s.text)
            if not retro:
                client.key("escape")
                client.wait_for(lambda s: "Edit Directory Entry" in s.text and "Door Detection" not in s.text)
            client.key("f10" if retro else "escape")
            client.wait_for(lambda s: "Directory:" in s.text and "Edit Directory Entry" not in s.text)
            saved = (root / "syncterm.lst").read_text()
            assert "DetectOOII=false" in saved and "DetectPIT=" not in saved, saved

    capture = Path(__file__).resolve().parents[1] / "terminal/pit/tests/bbs-handoff-village-exit.jsonl"
    rows = (json.loads(line) for line in capture.read_text().splitlines())
    pit = b"".join(bytes.fromhex(row[2]) for row in itertools.takewhile(lambda row: row[1] == "host", rows))
    ooii = b"".join(bytes((0xdb, 8, c)) for c in b"  [[ Maintenance Complete ]] ")
    ooii += b"\x08\r\n\r\n\r\n\x1b[0;0;36mDo you have the Overkill Ansiterm installed? (y/N)  \xe9 "
    invitations = {"OOII": ooii, "PIT": pit, "MK": b"*METAL KNIGHTS*", "LoD": b"\\GE\b\b\b"}
    for encoding in ("CP437", "UTF-8"):
        for door, invitation in invitations.items():
            with listener() as server:
                port = server.getsockname()[1]
                entry = (f"[Door]\nConnectionType=Raw\nAddress=127.0.0.1\nPort={port}\n"
                         f"ScreenMode=80x25\nEncoding={encoding}\nDetect{door}=false\n")
                with fixture(executable, entries=entry) as (client, root):
                    client.wait_text("Door")
                    client.key("enter")
                    with server.accept()[0] as peer:
                        wire = invitation.decode("cp437").encode("utf-8") if door == "PIT" and encoding == "UTF-8" else invitation
                        peer.sendall(wire[:-1])
                        peer.sendall(wire[-1:])
                        if door == "OOII":
                            peer.sendall("½?_2|".encode(encoding))
                        peer.sendall(b"\r\nANSI-READY>\x1b[5n")
                        assert receive(peer, b"\x1b[0n") == b"\x1b[0n", (door, encoding)
                        assert client.wait_text("ANSI-READY>").application["session_active"] == 1
                        if door == "PIT":
                            peer.sendall(ooii + "½?_2|".encode(encoding))
                            assert receive(peer, b"\xaf2|") == b"\xaf2|"


def kiosk(executable):
    for settings in ("", "MainUI=Retro\n"):
        with fixture(executable, extra=("-k",), settings=settings,
                     entries="[Kiosk]\nAddress=example.invalid\n") as (client, root):
            assert client.wait_text("Directory:").metadata["fullscreen"] == 1
            client.key("escape")
            client.key("enter", ALT)
            client.key("f4", ALT)
            client.physical_key(62, True, ALT)
            client.physical_key(62, False)
            client.event(7)  # Native window close.
            client.key("f2")
            client.wait_text("Edit Directory Entry")
            client.key("escape")
            assert client.wait_text("Directory:").metadata["fullscreen"] == 1
            client.process.stdin.close()
            client.process.wait(timeout=client.timeout)

    with listener() as server:
        port = server.getsockname()[1]
        with fixture(executable, extra=("-k", f"raw://127.0.0.1:{port}"),
                     settings="PromptSave=false\n") as (client, root):
            with server.accept()[0] as peer:
                peer.sendall(b"KIOSK CONNECTED")
                client.wait_text("KIOSK CONNECTED")
                client.key("f4", ALT)
                client.key(ord("x"), ALT)
                client.event(7)
                peer.sendall(b"KIOSK STILL CONNECTED")
                frame = client.wait_text("KIOSK STILL CONNECTED")
                assert frame.application["session_active"] == 1
                assert frame.metadata["fullscreen"] == 1
            assert client.wait_text("Directory:").metadata["fullscreen"] == 1
            client.process.stdin.close()
            client.process.wait(timeout=client.timeout)


def zmodem_dialog(executable, columns):
    from st_ddofx_package_test import header, subpacket

    with listener() as server:
        entry = ("[Dialog peer]\nConnectionType=Raw\nAddress=127.0.0.1\nScreenMode=Custom\n"
                 f"Port={server.getsockname()[1]}\nRIP=Off\nNoStatus=true\nHidePopups=true\n")
        prefix = b"R" * 1024

        def prepare(root):
            (root / "downloads/RESUME.ZIP").write_bytes(prefix)
            with (root / "syncterm.lst").open("a") as profile:
                profile.write(f"LogFile={root / 'session.log'}\nTransferLogLevel=Debug\n")
                if columns == 80:
                    profile.write(f"DownloadPath={root / 'missing'}\n")
        with fixture(executable, entries=entry, prepare=prepare,
                     settings=f"CustomColumns={columns}\nCustomRows=25\n") as (client, root):
            client.wait_text("Dialog peer")
            client.key("enter")
            with server.accept()[0] as peer:
                peer.sendall(b"BEFORE" + header(0))
                if columns == 80:
                    client.wait_text("Download Path")
                    client.text("y")
                    click_text(client, client.wait_text("Choose Download Directory"), "Select")
                client.wait_text("ZMODEM Download")
                peer.sendall(header(4) + subpacket(b"EXAMPLE.ZIP\0" + b"4096 0 0 0 2 8192\0", b"k")
                             + header(10) + subpacket(b"A" * 1024, b"i"))
                frame = client.wait_text("25%")
                width = min(columns, 66)
                assert frame.metadata["columns"] == columns
                assert "File (1 of 2): EXAMPLE.ZIP" in frame.text
                assert "Byte: 1024 of 4096" in frame.text
                assert "Block: 1024/CRC-16" in frame.text and "ETA:" in frame.text
                assert "╟" + "─" * (width - 2) + "╢" in frame.text
                bar = "[" + "▒" * ((width - 4) // 4)
                bar_row = next(i for i, line in enumerate(frame.lines) if bar in line and "]" in line)
                assert "25%" in frame.lines[bar_row - 1]
                assert "╟" in frame.lines[bar_row + 1]
                assert "ZFILE) data" not in frame.text
                if columns == 80:
                    client.grid_resize(40, 25)
                    narrow = client.wait_for(lambda f: f.metadata["columns"] == 40 and "╟" + "─" * 38 + "╢" in f.text)
                    assert "25%" in narrow.text and "1024/CRC-16" in narrow.text
                    client.grid_resize(80, 25)
                    client.wait_for(lambda f: "╟" + "─" * 64 + "╢" in f.text)
                peer.sendall(subpacket(b"A" * 3072, b"h") + header(11, 4096)
                             + header(4) + subpacket(b"RESUME.ZIP\0" + b"4096 0 0 0 1 4096\0", b"k"))
                receive(peer, header(13, len(prefix))[:18])
                peer.sendall(header(13, binascii.crc32(prefix)))
                receive(peer, header(9, len(prefix))[:18])
                peer.sendall(header(10, len(prefix), binary32=True) + subpacket(b"B" * 1024, b"i", binary32=True))
                resumed = client.wait_text("50%")
                assert "File (2 of 2): RESUME.ZIP" in resumed.text
                assert "From: 1024" in resumed.text and "Byte: 2048 of 4096" in resumed.text
                assert "Block: 1024/CRC-32" in resumed.text
                peer.sendall(subpacket(b"B" * 2048, b"h", binary32=True) + header(11, 4096) + header(8) + b"OO")
                done = client.wait_text("Hit any key")
                assert done.text.count("Transfer complete") == 1
                client.key(ord(" "))
                restored = client.wait_for(lambda f: not f.application["transfer.active"] and "BEFORE" in f.text)
                assert "ZMODEM Download" not in restored.text
                assert (root / "downloads/EXAMPLE.ZIP").read_bytes() == b"A" * 4096
                assert (root / "downloads/RESUME.ZIP").read_bytes() == prefix + b"B" * 3072
            client.wait_for(lambda f: not f.application.get("session_active"))
            assert "ZFILE) data" in (root / "session.log").read_text()


def zmodem_upload_dialog(executable):
    from st_ddofx_package_test import header

    script = '''import "syncterm" for Session, Transfer
import "transfer_app" for TransferApp
Fiber.new {
  var dir = Session.current.profile.ulDir
  var error = Transfer.uploadBatch("zmodem", [dir + "/FIRST.ZIP", dir + "/NEXT.ZIP"], 0)
  if (error != null) Fiber.abort(error)
  var app = TransferApp.new("ZMODEM Upload")
  app.waitTimeoutMs = 0
  app.run()
  Transfer.endSession()
}.call()
'''
    with listener() as server:
        entry = ("[Upload peer]\nConnectionType=Raw\nAddress=127.0.0.1\n"
                 f"Port={server.getsockname()[1]}\nRIP=Off\nNoStatus=true\nHidePopups=true\n")

        def prepare(root):
            for name in ("FIRST.ZIP", "NEXT.ZIP"):
                (root / name).write_bytes(b"U" * 4096)
            with (root / "syncterm.lst").open("a") as profile:
                profile.write(f"UploadPath={root}\n")

        with fixture(executable, entries=entry, prepare=prepare, script=script) as (client, _):
            client.wait_text("Upload peer")
            client.key("enter")
            with server.accept()[0] as peer:
                client.wait_text("ZMODEM Upload")
                receive(peer, b"**\x18B00")
                peer.sendall(header(1, 0x20000000))
                receive(peer, b"FIRST.ZIP")
                peer.sendall(header(9, 1024))
                receive(peer, b"U" * 128)
                frame = client.wait_text("50%")
                assert "File (1 of 2): FIRST.ZIP" in frame.text
                assert "From: 1024  Byte: 2048 of 4096" in frame.text
                assert "Block: 1024/CRC-32" in frame.text
                client.key("escape")
                client.wait_for(lambda f: not f.application["transfer.active"])


def transfer(executable):
    automatic_zmodem(executable)
    transfer_directories(executable)
    zmodem_upload_dialog(executable)
    for columns in (80, 40):
        zmodem_dialog(executable, columns)
    # Real receivers wait for input: inspection/cancellation needs no timer race.
    for kind, action in (("xmodem-crc", "cancel"), ("xmodem-g", "cancel"),
                         ("xmodem-g", "success"), ("xmodem-g", "corrupt")):
        expected = "null" if action == "success" else ("IOErr.protocol" if action == "corrupt" else "IOErr.cancelled")
        check = 'result == null' if action == "success" else f'result != null && result.code == {expected}'
        script = ('import "syncterm" for Transfer, IOErr\nimport "transfer_app" for TransferApp\n'
                  'Fiber.new {\n'
                  f'  var error = Transfer.download("{kind}", "capture.bin")\n'
                  '  if (error != null) Fiber.abort(error)\n'
                  '  var app = TransferApp.new("Control transfer")\n'
                  '  app.waitTimeoutMs = 0\n  app.run()\n'
                  '  var result = Transfer.result\n'
                  f'  if (!({check})) Fiber.abort("Wrong transfer result")\n'
                  '  Transfer.endSession()\n}.call()\n')
        with socket.socket() as listener:
            listener.bind(("127.0.0.1", 0))
            listener.listen(1)
            listener.settimeout(15)
            port = listener.getsockname()[1]
            entries = f"[Transfer]\nConnectionType=Raw\nAddress=127.0.0.1\nPort={port}\nHidePopups=true\nNoStatus=true\n"
            with fixture(executable, entries=entries, script=script,
                         settings="AudioModes=0\n") as (client, root):
                client.wait_text("Transfer")
                client.key("enter")
                with listener.accept()[0] as peer:
                    receive(peer, b"G" if kind == "xmodem-g" else b"C")
                    payload = b"X" * 128
                    crc = binascii.crc_hqx(payload, 0) ^ (1 if action == "corrupt" else 0)
                    peer.sendall(b"\x01\x01\xfe" + payload + struct.pack(">H", crc))
                    if action != "corrupt":
                        if kind == "xmodem-crc":
                            receive(peer, b"\x06")
                        progress = client.wait_for(lambda s: s.application.get("transfer.active") == 1
                                                   and s.application.get("transfer.bytes_current") == 128)
                        assert progress.application["transfer.protocol"] == (11 if kind == "xmodem-g" else 5)
                        assert progress.application["transfer.done"] == 0
                        block = client.wait_text("Block (128): 1")
                        assert "Byte: 128" in block.text and "ETA:" not in block.text
                        assert "▒" not in block.text and "Control transfer" in block.text
                        if action == "cancel":
                            client.key("escape")
                        else:
                            peer.sendall(b"\x04")
                            receive(peer, b"\x06")
                    client.wait_for(lambda s: s.application.get("transfer.active") == 0)
                    if action == "success":
                        assert (root / "downloads" / "capture.bin").read_bytes() == payload
                    peer.sendall(b"TRANSFER-HANDOFF\x1b[0m")
                    client.wait_text("TRANSFER-HANDOFF")
                    client.key(ord('h'), ALT)
                client.wait_text("Directory: Name")


def multiple(executable):
    with listener() as server:
        entries = "".join(
            f"[{name}]\nConnectionType=Raw\nAddress=127.0.0.1\nPort={server.getsockname()[1]}"
            f"\nScreenMode={mode}\nEncoding={encoding}\nRIP={rip}\n"
            for name, mode, encoding, rip in (("Alpha", "80x25", "CP437", "Off"), ("Beta", "80x43", "UTF-8", "RIPv1")))
        script = '''import "syncterm" for Conn
import "sftp_queue" for SftpQueue
Conn.sendText(SftpQueue.FILENAME)
'''
        with fixture(executable, entries=entries, script=script) as (client, _):
            def connections():
                client.key(ord("j"), COMMAND)
                return client.wait_text("New connection...")

            def directory():
                connections()
                client.key("home")
                client.key("enter")
                client.wait_text("Directory: Name")

            def connect(index, text, queue=b"sftp_queue.won"):
                client.key("home")
                for _ in range(index):
                    client.key("down")
                client.key("enter")
                peer = server.accept()[0]
                receive(peer, queue)
                peer.sendall(text + b"\x1b[0m")
                client.wait_text(text.decode("ascii"))
                return peer

            client.wait_text("Directory: Name")
            popup = connections()
            assert "Directory: Name" in popup.text
            client.key("escape")
            client.wait_for(lambda f: "Directory: Name" in f.text and "New connection..." not in f.text)
            with connect(0, b"FIRST") as a:
                client.resize(901, 619)
                frame = client.wait_for(lambda f: f.lines[-1].startswith(" Alpha "))
                assert frame.title == "SyncTERM - Alpha", frame.title
                row = len(frame.lines) - 1
                click_cell(client, frame, 6, row)  # Padding immediately after Alpha.
                client.text("P")
                receive(a, b"P")
                a.sendall(b"\x1b[2$~\x1b[1$} Alpha \x1b[0$}")
                frame = client.wait_for(lambda f: f.application.get("cterm.status_display") == 2
                                        and f.lines[-1].strip() == "Alpha")
                click_cell(client, frame, 1, row)  # Same name on a remote-owned status row.
                client.text("R")
                receive(a, b"R")
                a.sendall(b"\x1b[0$~")
                frame = client.wait_for(lambda f: f.application.get("cterm.status_display") == 0)
                click_cell(client, frame, 5, row)
                client.text("H")
                receive(a, b"H")
                a.sendall(b"\x1b[1$~")
                frame = client.wait_for(lambda f: f.lines[-1].startswith(" Alpha ") and "menu" in f.lines[-1])
                click_cell(client, frame, 5, row)  # Last character of the local BBS name.
                popup = client.wait_text("New connection...")
                assert popup.title == "SyncTERM - Connections", popup.title
                new_row = next(line for line in popup.lines if "New connection..." in line)
                alpha_row = next(line for line in popup.lines if "Alpha (Online)" in line)
                assert alpha_row.index("Alpha") == new_row.index("New connection..."), popup.lines
                assert popup.lines[0].startswith("FIRST"), popup.lines
                title = next(i for i, line in enumerate(popup.lines) if "Connections" in line)
                assert 0 < title < len(popup.lines) - 2 and popup.lines[title].index("Connections") > 1
                assert (popup.metadata["output_width"], popup.metadata["output_height"]) == (901, 619)
                client.grid_resize(100, 35)
                client.wait_for(lambda f: f.metadata["columns"] == 100 and
                                f.text.count("New connection...") == 1 and
                                any("Connections" in line for line in f.lines[13:20]))
                a.sendall(b"\x1b[5n")
                receive(a, b"\x1b[0n")
                client.key("f1")
                client.wait_text("Choose a connection")
                client.command_key(36)
                client.wait_for(lambda f: f.lines[0].startswith("FIRST") and "New connection..." not in f.text)
                directory()
                client.key("escape")
                client.wait_text("FIRST")
                directory()
                with connect(1, b"SECOND") as b:
                    client.resize(1003, 832)
                    a.sendall(b"\x1b[12l\r\nBACKGROUND\x1b[6n")
                    receive(a, b"\x1b[2;11R")
                    client.key("enter", ALT)
                    frame = client.wait_for(lambda f: f.metadata["fullscreen"] == 1)
                    assert frame.title == "SyncTERM - Beta", frame.title
                    client.key("page_up", COMMAND)
                    frame = client.wait_text("BACKGROUND")
                    assert frame.title == "SyncTERM - Alpha", frame.title
                    assert frame.metadata["fullscreen"] == 1
                    client.key("enter", ALT)
                    frame = client.wait_for(lambda f: f.metadata["fullscreen"] == 0)
                    assert (frame.metadata["output_width"], frame.metadata["output_height"]) == (901, 619)
                    assert frame.lines[-1][0] != "*"
                    # Draw a red RIP pixel at (100,100) on the hidden bitmap.
                    b.sendall(b"\r!|c04|X2S2S\r\n\x1b[5n")
                    receive(b, b"\x1b[0n")
                    client.key("page_down", COMMAND)
                    frame = client.wait_text("SECOND")
                    assert frame.title == "SyncTERM - Beta", frame.title
                    pixel = frame.primary[100 * frame.metadata["plane_width"] + 100]
                    rgb = pixel if pixel & 0x80000000 else frame.palette[pixel]
                    assert rgb & 0xffffff == 0xaa0000, hex(rgb)
                    assert (frame.metadata["output_width"], frame.metadata["output_height"]) == (1003, 832)
                    # A native shortcut switches away even while a Wren dialog
                    # is consuming input. Returning resumes that exact dialog.
                    client.command_key(44)
                    client.wait_text("SyncTERM Online Menu")
                    client.command_key(104)
                    client.wait_text("BACKGROUND")
                    client.command_key(109)
                    client.wait_text("SyncTERM Online Menu")
                    client.key("escape")
                    client.wait_text("SECOND")
                    client.command_key(36)
                    overlay = client.wait_text("New connection...")
                    assert overlay.lines[0].startswith("SECOND"), overlay.lines
                    pixel = overlay.primary[100 * overlay.metadata["plane_width"] + 100]
                    rgb = pixel if pixel & 0x80000000 else overlay.palette[pixel]
                    assert rgb & 0xffffff == 0xaa0000, hex(rgb)
                    assert (overlay.metadata["output_width"], overlay.metadata["output_height"]) == (1003, 832)
                    click_text(client, overlay, "New connection...")
                    client.wait_text("Directory: Name")
                    with connect(0, b"THIRD", b"sftp_queue2.won") as c:
                        click_text(client, connections(), "Alpha #1 (Online)")
                        client.wait_text("BACKGROUND")
                        client.text("FIRST-INPUT")
                        receive(a, b"FIRST-INPUT")
                        client.wait_text("BACKGROUNDFIRST-INPUT")
                        click_text(client, connections(), "Alpha #3 (Online)")
                        client.wait_text("THIRD")
                        client.text("THIRD-INPUT")
                        receive(c, b"THIRD-INPUT")
                        c.sendall(b"\x1b[6n")
                        receive(c, b"\x1b[1;6R")
                        client.command_key(104)
                        client.wait_text("SECOND")
                        client.command_key(44)
                        client.wait_text("SyncTERM Online Menu")
                        client.command_key(109)
                        client.wait_text("THIRD")
                        a.shutdown(socket.SHUT_RDWR)
                        frame = client.wait_for(lambda f: f.lines[-1].startswith("*Alpha"))
                        click_cell(client, frame, frame.lines[-1].index("Alpha"), len(frame.lines) - 1)
                        client.wait_text("New connection...")
                        b.shutdown(socket.SHUT_RDWR)
                        frame = client.wait_for(lambda f: f.text.count("Disconnected") == 2)
                        assert "* Alpha #1 (Disconnected)" in frame.text, frame.lines
                        assert "* Beta (Disconnected)" in frame.text, frame.lines
                        assert "Alpha #3 (Online)" in frame.text, frame.lines
                        client.key("escape")
                        client.wait_for(lambda f: "THIRD" in f.text and f.lines[-1].startswith("*"))
                        connections()
                        client.key("page_down", COMMAND)
                        client.wait_text("BACKGROUND")
                        client.key("page_down", COMMAND)
                        client.wait_text("SyncTERM Online Menu")
                        client.key("escape")
                        client.wait_text("SECOND")
                        client.key("page_down", COMMAND)
                        client.wait_for(lambda f: "THIRD" in f.text and not f.lines[-1].startswith("*"))
                        connections()  # Exercise application shutdown with the popup open.


if __name__ == "__main__":
    executable, variant = sys.argv[1:3]
    if variant == "basic":
        basic(executable)
    elif variant == "multiple":
        multiple(executable)
    elif variant == "launch_script":
        launch_script(executable)
    elif variant in ("cp437", "utf8"):
        session(executable, variant == "utf8")
    elif variant == "cp437_delivery":
        cp437_delivery(executable)
    elif variant == "protocol":
        protocol(executable)
    elif variant == "transfer":
        transfer(executable)
    elif variant == "kiosk":
        kiosk(executable)
    elif variant == "door_detection":
        door_detection(executable)
    else:
        raise ValueError(variant)
