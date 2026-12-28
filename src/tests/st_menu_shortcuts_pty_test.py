#!/usr/bin/env python3
"""Drive the real ANSI/curses BBS menu through an isolated pseudo-terminal."""
# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
import contextlib
import errno
import fcntl
import os
from pathlib import Path
import pty
import re
import select
import signal
import socket
import struct
import sys
import tempfile
import termios
import time

ESCAPES = re.compile(rb"\x1b(?:\[[0-?]*[ -/]*[@-~]|\][^\x07\x1b]*(?:\x07|\x1b\\)|.)")


def main():
    assert ESCAPES.sub(b"", b"\x1b]4;1;rgb:00/00/aa\x1b\\Directory: Name"
                       b"\x1b]4;2;rgb:aa/00/00\x1b\\") == b"Directory: Name"
    executable, backend = str(Path(sys.argv[1]).resolve()), sys.argv[2]
    redirect = sys.argv[3:] == ["--redirect-stderr"]
    with tempfile.TemporaryDirectory(prefix="syncterm-shortcut-pty-") as directory, contextlib.ExitStack() as stack:
        root = Path(directory)
        env = dict(os.environ)
        for name in ("DISPLAY", "WAYLAND_DISPLAY", "WAYLAND_SOCKET", "XAUTHORITY", "XDG_RUNTIME_DIR"):
            env.pop(name, None)
        for name, leaf in (("XDG_CONFIG_HOME", "config"), ("XDG_DATA_HOME", "data"),
                           ("XDG_CACHE_HOME", "cache"), ("XDG_DOWNLOAD_DIR", "downloads")):
            env[name] = str(root / leaf)
        env["TERM"] = "xterm-256color"
        config = root / "config" / "syncterm"
        config.mkdir(parents=True)
        (config / "syncterm.ini").write_text("[SyncTERM]\nAudioModes=0\nMidiModes=0\nConfirmClose=false\n")
        entries = "[Alpha]\n"
        connections = backend in ("a", "c")
        diagnostics = root / "diagnostics.log"
        missing = root / "missing-launch.wren"
        if connections:
            server = stack.enter_context(socket.socket())
            server.bind(("127.0.0.1", 0))
            server.listen()
            server.settimeout(10)
            entries += f"ConnectionType=Raw\nAddress=127.0.0.1\nPort={server.getsockname()[1]}\nEncoding=CP437\n"
        (config / "syncterm.lst").write_text(entries + "[Target One]\n[Target Two]\n")
        scripts = root / "data" / "syncterm" / "scripts" / "auto" / "menu"
        scripts.mkdir(parents=True)
        (scripts / "zzz_shortcut.wren").write_text('''
import "syncterm" for Host, Mod
import "main_menu" for MainMenu
MainMenu.registerCommand(121, Mod.control, "Ctrl-Y", "Capture selection", Fn.new {|app, connected|
  Host.print("PTY-SELECTION " + app.root.children[1].children[0].selectedItem)
})
''')
        pid, master = pty.fork()
        if pid == 0:
            fcntl.ioctl(0, termios.TIOCSWINSZ, struct.pack("HHHH", 25, 80, 0, 0))
            args = [executable, "-q"]
            if connections:
                # Produce a predictable diagnostic during each connection without
                # needing an audio device or a particular library installation.
                args.extend(["-w", str(missing)])
            if redirect:
                with diagnostics.open("wb") as log:
                    os.dup2(log.fileno(), 2)
            if backend != "auto":
                args.append("-i" + backend)
            os.execve(executable, args, env)
        pending = bytearray()
        transcript = bytearray()
        reaped = False

        def wait(text):
            needle = text.encode()
            deadline = time.monotonic() + 10
            while needle not in ESCAPES.sub(b"", pending):
                remaining = deadline - time.monotonic()
                if remaining <= 0 or not select.select([master], [], [], remaining)[0]:
                    raise AssertionError(f"{backend}: waiting for {text!r}\n{transcript[-6000:]!r}")
                try:
                    data = os.read(master, 65536)
                except OSError as error:
                    if error.errno != errno.EIO:
                        raise
                    data = b""
                if not data:
                    raise AssertionError(f"{backend}: exited waiting for {text!r}\n{transcript[-6000:]!r}")
                pending.extend(data)
                transcript.extend(data)
            matched = ESCAPES.sub(b"", pending)
            pending.clear()
            return matched

        def send(data):
            pending.clear()
            assert os.write(master, data) == len(data)

        try:
            wait("Directory: Name")
            if connections:
                up = b"\x1bOA" if backend == "c" else b"\x1b[A"

                def dial(label):
                    send(b"\r")
                    deadline = time.monotonic() + 10
                    while True:
                        ready = select.select([master, server], [], [], max(0, deadline - time.monotonic()))[0]
                        if server in ready:
                            break
                        assert master in ready, ESCAPES.sub(b"", transcript[-6000:])
                        transcript.extend(os.read(master, 65536))
                    peer = stack.enter_context(server.accept()[0])
                    peer.settimeout(5)
                    peer.sendall(label.encode() + b"\x1b[0m")
                    # Each marker ends in a unique printable cell. The backend may
                    # deliver the rest of the label in several partial redraws.
                    wait(label[-1])
                    return peer

                def show_connections():
                    send(b"\x13")
                    wait("Connections")
                    # Wrap past Exit and Disconnect to Connections. The
                    # commands above it vary with the session capabilities.
                    send(up * 3 + b"\r")
                    wait("New connection...")

                first = dial("PTY-FIRST~")
                show_connections()
                send(up + b"\r")
                wait("Directory: Name")
                second = dial("PTY-SECOND^")
                first.sendall(b"\r\nPTY-BACKGROUND@\x1b[5n")
                reply = b""
                while b"\x1b[0n" not in reply:
                    chunk = first.recv(64)
                    assert chunk
                    reply += chunk
                show_connections()
                send(up + b"\r")
                wait("@")
                for peer, label, returned in ((first, "FIRST-READY{", "^"),
                                              (second, "SECOND-READY}", "Directory: Name")):
                    # Switching consoles can repaint saved contents before the
                    # session resumes. Wait for fresh output from that peer.
                    peer.sendall(b"\r\n" + label.encode())
                    wait(label[-1])
                    send(b".")
                    assert peer.recv(1) == b".", label
                    send(b"\x11")
                    wait("Are you sure?")
                    send(b"y")
                    wait(returned)
                first.close()
                second.close()
                assert missing.name.encode() not in transcript, transcript[-6000:]
                if redirect:
                    assert diagnostics.read_bytes().count(missing.name.encode()) == 2
            send(b"\x06")
            wait("Find")
            send(b"Target\r")
            send(b"\x19")
            wait("PTY-SELECTION Target One")
            send(b"\x07\x19")
            wait("PTY-SELECTION Target Two")
            send(b"\x07\x19")
            wait("PTY-SELECTION Target One")
            send(b"\x13")
            wait("Sort Profiles")
            send(b"\x1b")
            wait("Directory: Name")
            send(b"\x04")
            wait("Quick Connect")
            send(b"\x1b")
            wait("Directory: Name")
            # Byte-stream terminals have no distinct Ctrl+` physical event.
            # The shipped console shortcut in these backends is Ctrl+Q.
            send(b"\x11")
            # The renderer can position the cursor across the prompt's space.
            prompt = wait("wren>")
            assert b"(main_menu)" in prompt[:prompt.index(b"wren>")], prompt
            send(b"\x1b")
            wait("Directory: Name")
            send(b"\x1b")
            deadline = time.monotonic() + 5
            while time.monotonic() < deadline:
                child, status = os.waitpid(pid, os.WNOHANG)
                if child:
                    reaped = True
                    assert os.waitstatus_to_exitcode(status) == 0, status
                    break
                if select.select([master], [], [], 0.05)[0]:
                    try:
                        transcript.extend(os.read(master, 65536))
                    except OSError as error:
                        if error.errno != errno.EIO:
                            raise
            assert reaped, f"menu did not exit\n{transcript[-6000:]!r}"
        finally:
            if not reaped:
                os.kill(pid, signal.SIGKILL)
                os.waitpid(pid, 0)
            os.close(master)
    print(f"{backend}: Ctrl+F/G/S/D and Ctrl+Q console fallback passed")


if __name__ == "__main__":
    main()
