"""Play against a disposable copy of MK.EXE. Requires DOSBox, NASM and the 0.83β release."""
from contextlib import contextmanager
from pathlib import Path
import os
import select
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time

from replay import groups, units

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tests"))
from st_migrated_control_test import connection


def prepare(root, release):
    for name in ("MK.EXE", "MK.CFG", "METAL.ENG", "METAL.FRE"):
        shutil.copyfile(release / name, root / name)
    for path in release.glob("*.MAP"):
        shutil.copyfile(path, root / path.name)
    for ext in ("ASC", "ANS"):
        (root / ("TEMPLE." + ext)).write_bytes(b"Hall of Fame\r\n")
    subprocess.run(["nasm", "-f", "bin", Path(__file__).with_name("modem.asm"),
                    "-o", root / "MODEM.COM"], check=True)
    # BIOS wait before DOSBox exits, allowing the last modem bytes to drain.
    (root / "DRAIN.COM").write_bytes(bytes.fromhex("b486b90f00ba4042cd15cd20"))


@contextmanager
def door(root, caller):
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    lines = ["MK TEST", "LAB", "SYSOP", "COM1", "19200 BAUD,N,8,1", "0", caller,
             "SMITH", "LAB", "1", "50", "90", "0", ""]
    (root / "DORINFO1.DEF").write_bytes("\r\n".join(lines).encode())
    conf = root / "go.conf"
    conf.write_text(f"""[sdl]
output=surface
[mixer]
nosound=true
[cpu]
cycles=fixed 14000
[serial]
serial1=modem listenport:{port}
[autoexec]
mount c "{root}"
c:
modem
mk dorinfo1.def
drain
exit
""")
    env = {k: v for k, v in os.environ.items()
           if k not in ("DISPLAY", "WAYLAND_DISPLAY", "XAUTHORITY", "XDG_RUNTIME_DIR")}
    env.update(SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    with (root / "dosbox.log").open("ab") as log:
        proc = subprocess.Popen(["dosbox", "-conf", conf], env=env, stdout=log, stderr=log)
        try:
            for attempt in range(150):
                try:
                    sock = socket.create_connection(("127.0.0.1", port), .5)
                    break
                except ConnectionRefusedError:
                    if proc.poll() is not None:
                        raise RuntimeError("DOSBox exited before modem startup")
                    time.sleep(.05)
            else:
                raise TimeoutError("DOSBox modem")
            with sock:
                sock.settimeout(15)
                yield sock
        finally:
            if proc.poll() is None:
                proc.terminate()
            proc.wait(timeout=5)


def visit(root, exe, reports, art, caller, task):
    with door(root, caller) as dos, connection(exe, reports, settings="AudioModes=0\n") as (ui, profile, peer, _):
        marker, = (profile / "cache").glob("*/syncterm-cache-name.txt")
        cache = marker.parent / "MK"
        cache.mkdir()
        for path in art.iterdir():
            if path.suffix in (".PIC", ".SND") or path.name == "VILLE.DAT":
                shutil.copyfile(path, cache / path.name)
        outgoing, incoming = bytearray(), bytearray()
        stop, cut = threading.Event(), threading.Event()

        def relay():
            while not stop.is_set():
                for source in select.select((peer, dos), (), (), .1)[0]:
                    data = source.recv(8192)
                    if not data:
                        return
                    if source == peer:
                        outgoing.extend(data)
                        dos.sendall(data)
                    else:
                        incoming.extend(data)
                        # The final unit upload for this fixture is one batch.
                        # Sever the client link after MK.EXE commits, before SyncTERM gets FE.
                        upload = outgoing.find(b"U\x01\x02")
                        if (task == "victory" and upload >= 0 and len(outgoing) > upload + 530
                                and incoming.endswith(b"\x01\xfe")):
                            peer.shutdown(socket.SHUT_RDWR)
                            cut.set()
                            return
                        peer.sendall(data)

        worker = threading.Thread(target=relay)
        worker.start()

        def wait(predicate):
            deadline = time.monotonic() + 20
            while not predicate():
                if time.monotonic() > deadline:
                    raise TimeoutError(f"{caller} {task}: client {outgoing[-32:].hex()}, door {incoming[-40:].hex()}")
                time.sleep(.02)

        def enter(text=""):
            if text:
                ui.text(text)
            ui.key("enter")

        try:
            wait(lambda: b"YG" in outgoing)
            ui.wait_for(lambda f: f.metadata["plane_width"] == 320)
            if task == "create":
                enter("cAce")
                wait(lambda: b"M" in outgoing[30:])
                enter()
                enter("10")
                enter()
            elif task == "join":
                enter("j1")
                wait(lambda: b"S\x01" in outgoing)
                enter("y" + caller.title())
            else:
                enter("p1")
                wait(lambda: (cache / "game-1.map").is_file())
                if task == "play":
                    ui.text("by")
                    enter()
                    ui.text("g")
                    wait(lambda: outgoing.endswith(b"H"))
                    enter()
                    wait(lambda: outgoing.endswith(b"HP"))
                    ui.key("escape")
                else:
                    ui.key("tab")
                    enter()
                    wait(lambda: outgoing.endswith(b"P"))
                    ui.key("right")
                    wait(lambda: b"destroyed it!" in outgoing)
                    enter()
                ui.key("escape")
                ui.text("y")
            if task == "victory":
                wait(cut.is_set)
            else:
                wait(lambda: outgoing.count(b"YG") == 2)
                ui.text("q")
                wait(lambda: b"Returning to BBS" in incoming)
        finally:
            stop.set()
            worker.join(2)
        print(f"{caller} {task} passed", flush=True)


class Readback:
    def __init__(self, sock):
        self.sock = sock
        self.until(b"*METAL KNIGHTS*")
        sock.sendall(b"\1")
        self.until(b"\xfe")
        sock.sendall(b"Non-Enregistre".ljust(26, b"\0"))
        assert self.read(1) == b"\x0c"
        sock.sendall(b"\1")
        self.read(35)
        sock.sendall(b"\1D\1")
        assert self.read(1) == b"\0"
        self.header = self.read(525)
        sock.sendall(b"\1")
        count = int.from_bytes(self.read(2), "big")
        assert count <= 35
        batch = count.to_bytes(2, "big")
        for _ in range(count):
            batch += self.until(b"\0") + self.read(19)
        self.pieces = units(batch + self.read(2))
        sock.sendall(b"\1")

    def read(self, n):
        data = bytearray()
        while len(data) < n:
            chunk = self.sock.recv(n - len(data))
            if not chunk:
                raise EOFError("DOS modem disconnected")
            data.extend(chunk)
        return bytes(data)

    def until(self, suffix):
        data = bytearray()
        while not data.endswith(suffix):
            data.extend(self.read(1))
        return bytes(data)

    def prepare_final_battle(self):
        capture = groups(Path(__file__).with_name("client-victory.trace.gz"))
        roster = bytearray(capture[38][1][14:-2])
        assert len(roster) == 510
        for i in range(10):
            roster[51*i:51*i+13] = self.header[13+51*i:26+51*i]
        # Use real game time and leave this test turn eligible today.
        roster[41] = 0
        self.sock.sendall(b"U\1\2")
        assert self.read(1) == b"\xfe"
        header = self.header[:12] + b"\0\0"
        checksum = sum(struct.unpack(">H4B4H", header))
        for i in range(0, len(roster), 51):
            checksum += sum(roster[i:i+33]) + sum(struct.unpack_from(">4H", roster, i+33)) + sum(roster[i+41:i+51])
        self.sock.sendall(header + roster + struct.pack(">H", checksum & 65535))
        assert self.read(1) == b"\1"
        self.sock.sendall(capture[40][1])
        assert self.read(2) == b"\x01\xfe"

    def quit(self):
        self.sock.sendall(b"Q")
        self.until(b"Returning to BBS")


def main(exe, reports, reference):
    release = reference / "mkdoor"
    with tempfile.TemporaryDirectory(prefix="st-mk-door-") as tmp:
        root = Path(tmp)
        prepare(root, release)
        art = release / "metal/METAL"
        for caller, task in (("ALICE", "create"), ("BOB", "join"), ("CAROL", "join"), ("ALICE", "play")):
            visit(root, exe, reports, art, caller, task)
        with door(root, "ALICE") as sock:
            readback = Readback(sock)
            assert [bytes(u[:-20]) for u in readback.pieces] == [b"Base", b"Soldier"]
            assert readback.header[46:48] == b"\0\xae"
            readback.prepare_final_battle()
            readback.quit()
        visit(root, exe, reports, art, "ALICE", "victory")
        with door(root, "BOB") as sock:
            readback = Readback(sock)
            assert readback.header[13+43] == 3 and readback.header[13+51+43] == 2
            assert len(readback.pieces) >= 3 and all(not u[-7] for u in readback.pieces[3:])
            sock.sendall(b"N")
            assert readback.read(1) == b"\xfe" and b"destroyed it!" in readback.until(b"\xfe")
            sock.sendall(b"*")
            hall = readback.until(b"\xfe")
            assert b"ALICE SMITH" in hall and b"15" in hall, hall
            readback.quit()
        print("Fresh MK.EXE confirmed victory, cleared slots, defeat mail and score after the carrier cut.")


if __name__ == "__main__":
    main(Path(sys.argv[1]).resolve(), sys.argv[2], Path(sys.argv[3]).resolve())
