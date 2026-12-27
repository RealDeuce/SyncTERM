#!/usr/bin/env python3
"""Independent Kermit file sender and receiver for SyncTERM's transfer peer."""
# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
import binascii
import contextlib
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile

INIT = b"~% @-#Y3~^(~~0___B"
BASIC = b"~% @-#"
BINARY_MODE = 5
MSDOS = b"~( @-#Y1~^! ~ ___D!0"
BINARY = b'"\x22B8'
TEXT = b'"#AMJ*%CI190'


def check(data, method):
    total = sum(data)
    if method == 1:
        return bytes([32 + ((total + ((total >> 6) & 3)) & 63)])
    if method == 2:
        return bytes([32 + (total >> 6 & 63), 32 + (total & 63)])
    mirror = bytes(int(f"{b:08b}"[::-1], 2) for b in data)
    crc = int(f"{binascii.crc_hqx(mirror, 0):016b}"[::-1], 2)
    return bytes([32 + (crc >> 12), 32 + (crc >> 6 & 63), 32 + (crc & 63)])


def packet(seq, kind, data=b"", method=1):
    body = bytes([32 + seq % 64]) + kind
    size = len(data) + method
    if size > 92:
        body = b" " + body + bytes([32 + size // 95, 32 + size % 95])
        body += check(body, 1)
    else:
        body = bytes([34 + size]) + body
    return b"\x01" + body + data + check(body + data, method) + b"\r"


def read(peer, size):
    out = b""
    while len(out) < size:
        more = peer.recv(size - len(out))
        assert more, (out, size)
        out += more
    return out


def get(peer, seq, kind, method=1):
    header = read(peer, 4)
    assert header[0] == 1 and header[2:] == bytes([32 + seq % 64]) + kind, (header, seq, kind)
    size = header[1] - 34
    if size == -2:
        header += read(peer, 3)
        size = (header[4] - 32) * 95 + header[5] - 32
    assert size >= method
    rest = read(peer, size + 1)
    data = rest[:-method - 1]
    assert header + rest == packet(seq, kind, data, method), (header, rest[:80])
    return data


def send(peer, seq, kind, data=b"", method=1):
    peer.sendall(packet(seq, kind, data, method))
    return get(peer, seq, b"Y", method)


@contextlib.contextmanager
def transfer(root, *paths, success=True, mode=0, reliable=False, force3=False, discard_expected=None):
    with socket.socket() as server:
        server.bind(("127.0.0.1", 0))
        server.listen()
        server.settimeout(8)
        args = [sys.argv[1], str(server.getsockname()[1]), "send" if paths else "receive",
                "15", str(root), *map(str, paths)]
        env = dict(os.environ, ST_KERMIT_MODE=str(mode), ST_KERMIT_RELIABLE=str(int(reliable)),
                   ST_KERMIT_FORCE3=str(int(force3)))
        if success and not paths and mode != 1:
            env["ST_TRANSFER_RECEIVE_EVENTS"] = "1"
        if discard_expected:
            env["ST_TRANSFER_DISCARD_EXPECTED"] = discard_expected
        with subprocess.Popen(args, stderr=subprocess.PIPE, env=env) as proc:
            try:
                with server.accept()[0] as peer:
                    peer.settimeout(8)
                    yield peer
                log = proc.communicate(timeout=10)[1]
                assert proc.returncode == (0 if success else 1), log
            finally:
                if proc.poll() is None:
                    proc.kill()


def downloads(root):
    target = root / "keep.bin"
    target.write_bytes(b"original")
    (root / "expected").write_bytes(b"\x82\r")
    with transfer(root, mode=3, discard_expected="expected") as peer:
        send(peer, 0, b"S", INIT)
        send(peer, 1, b"F", b"keep.bin", 3)
        send(peer, 2, b"A", TEXT, 3)
        send(peer, 3, b"D", b"\xc3", 3)
        send(peer, 4, b"D", b"\xa9#M", 3)
        send(peer, 5, b"Z", method=3)
        send(peer, 6, b"B", method=3)
    assert target.read_bytes() == b"original"
    with transfer(root, success=False, discard_expected="expected") as peer:
        send(peer, 0, b"S", INIT)
        send(peer, 1, b"F", b"keep.bin", 3)
        send(peer, 2, b"A", BINARY + b"1!6", 3)
        send(peer, 3, b"D", b"short", 3)
        peer.sendall(packet(4, b"Z", method=3))
        get(peer, 4, b"E", 3)
    assert target.read_bytes() == b"original"
    with transfer(root) as peer:
        assert send(peer, 0, b"S", BASIC)[:6] == BASIC
        send(peer, 1, b"F", b"a.bin")
        send(peer, 2, b"D", b"## #@#M#J#?\xff")
        send(peer, 2, b"D", b"## #@#M#J#?\xff")
        send(peer, 3, b"Z")
        send(peer, 4, b"F", b"empty")
        send(peer, 5, b"Z")
        send(peer, 6, b"B")
    assert (root / "a.bin").read_bytes() == b"# \x00\r\n\x7f\xff"
    assert (root / "empty").read_bytes() == b""
    with transfer(root) as peer:
        init = INIT.replace(b"Y", b"&")
        response = send(peer, 0, b"S", init)
        assert response == init and send(peer, 0, b"S", init) == response
        send(peer, 1, b"F", b"window.bin", 3)
        send(peer, 2, b"A", BINARY, 3)
        bad = packet(3, b"D", b"!" * 200, 3)
        peer.sendall(bad[:-2] + b"!\r" if bad[-2] != 33 else bad[:-2] + b"?\r")
        get(peer, 3, b"N", 3)
        peer.sendall(packet(4, b"D", b"X#O~%y#P#N&#@&##", 3))
        get(peer, 3, b"N", 3)
        get(peer, 4, b"Y", 3)
        send(peer, 3, b"D", b"!" * 200 + b"#N", 3)
        send(peer, 4, b"D", b"X#O~%y#P#N&#@&##", 3)
        for seq in range(5, 70):
            send(peer, seq, b"D", b"z", 3)
        send(peer, 70, b"Z", method=3)
        send(peer, 71, b"B", method=3)
    assert (root / "window.bin").read_bytes() == b"!" * 200 + b"\xd8yyyyy\x0e\x80\xa3" + b"z" * 65
    with transfer(root, mode=3) as peer:
        send(peer, 0, b"S", INIT.replace(b"3", b"2"))
        send(peer, 1, b"F", b"text", 2)
        send(peer, 2, b"A", TEXT + b"@ ", 2)
        send(peer, 3, b"D", b"\xc3", 2)
        send(peer, 4, b"D", b"\xa9#M", 2)
        send(peer, 5, b"D", b"#J", 2)
        send(peer, 6, b"Z", method=2)
        send(peer, 7, b"B", method=2)
    assert (root / "text").read_bytes() == b"\x82\n"
    target = root / "resume"
    target.write_bytes(b"pre")
    with transfer(root, mode=1) as peer:
        send(peer, 0, b"S", INIT)
        send(peer, 1, b"F", b"resume", 3)
        assert send(peer, 2, b"A", BINARY + b'1!6+!R@ ', 3) == b"1!0"
        send(peer, 3, b"D", b"prefix", 3)
        send(peer, 4, b"Z", method=3)
        send(peer, 5, b"B", method=3)
    assert target.read_bytes() == b"prefix"
    with transfer(root, reliable=True) as peer:
        assert send(peer, 0, b"S", INIT[:-1] + b"J")[17] & 8
        send(peer, 1, b"F", b"stream", 3)
        peer.sendall(packet(2, b"D", b"one", 3) + packet(3, b"D", b"two", 3))
        send(peer, 4, b"Z", method=3)
        send(peer, 5, b"B", method=3)
    assert (root / "stream").read_bytes() == b"onetwo"

    with transfer(root) as peer:
        params = INIT.replace(b"3", b"5")
        assert send(peer, 0, b"S", params, 3) == params
        send(peer, 1, b"B", method=3)
    with transfer(root, mode=1) as peer:
        send(peer, 0, b"S", INIT)
        send(peer, 1, b"F", b"resume", 3)
        assert send(peer, 2, b"A", BINARY + b"+!R", 3) == b"1!0"
        send(peer, 3, b"D", b"prefixdiscard", 3)
        send(peer, 4, b"Z", b"D", 3)
        send(peer, 5, b"B", method=3)
    assert target.read_bytes() == b"prefix"
    # Refuse an unsupported remote disposition without touching local data.
    with transfer(root) as peer:
        send(peer, 0, b"S", INIT)
        send(peer, 1, b"F", b"resume", 3)
        assert send(peer, 2, b"A", BINARY + b"+!R", 3) == b"N+"
        send(peer, 3, b"Z", b"D", 3)
        send(peer, 4, b"B", method=3)
    assert target.read_bytes() == b"prefix"


def binary_downloads(root):
    # MS-DOS Kermit advertised ASCII text for a ZIP file. Use the captured
    # Send-Init and ZIP prefix, with a shorter size and a CRLF to preserve.
    with transfer(root, mode=BINARY_MODE, reliable=True) as peer:
        assert send(peer, 0, b"S", MSDOS) == b"~% @-#Y1~^(~~0___Z"
        send(peer, 1, b"F", b"TEST2.ZIP")
        assert send(peer, 2, b"A", b'1"13."U8"#AMJ*!A@ ') == b""
        send(peer, 3, b"D", b"PK#C#D#T~##@#H#@#\xc2#M")
        send(peer, 4, b"D", b"#J")
        send(peer, 5, b"Z")
        send(peer, 6, b"F", b"second.bin")
        assert send(peer, 7, b"A", b'"#AMJ*\x27CI6/100@ ') == b""
        send(peer, 8, b"D", b"\xe9#M#J")
        send(peer, 9, b"Z")
        send(peer, 10, b"B")
    assert (root / "TEST2.ZIP").read_bytes() == bytes.fromhex("504b0304140000000800820d0a")
    assert (root / "second.bin").read_bytes() == b"\xe9\r\n"

    # A binary override still enforces the declared size and refuses
    # unsupported data encodings.
    with transfer(root, mode=BINARY_MODE, success=False) as peer:
        send(peer, 0, b"S", MSDOS)
        send(peer, 1, b"F", b"hex")
        assert send(peer, 2, b"A", b'"#AMJ*!H@ ') == b"N*"
        send(peer, 3, b"Z", b"D")
        send(peer, 4, b"F", b"short")
        assert send(peer, 5, b"A", b'1!3"#AMJ*!A@ ') == b""
        send(peer, 6, b"D", b"#M#J")
        peer.sendall(packet(7, b"Z"))
        get(peer, 7, b"E")
    assert not (root / "hex").exists()

    # CRC from the first packet is independent of the local file mode.
    for mode, expected in ((0, b"x\n"), (BINARY_MODE, b"x\r\n")):
        with transfer(root, mode=mode, force3=True) as peer:
            peer.sendall(packet(0, b"S", MSDOS))
            get(peer, 0, b"N", 3)
            params = INIT.replace(b"3", b"5")
            assert send(peer, 0, b"S", params, 3) == params
            send(peer, 1, b"F", b"forced", 3)
            send(peer, 2, b"A", TEXT, 3)
            send(peer, 3, b"D", b"x#M#J", 3)
            send(peer, 4, b"Z", method=3)
            send(peer, 5, b"B", method=3)
        assert (root / "forced").read_bytes() == expected


def resume_overlap(root):
    target = root / "partial"
    # Start from scratch, then verify an already complete file at the boundary.
    with transfer(root, mode=1) as peer:
        send(peer, 0, b"S", INIT)
        for seq in (1, 5):
            send(peer, seq, b"F", b"partial", 3)
            assert send(peer, seq + 1, b"A", BINARY + b"1$4096+!R", 3) == b"1!0"
            send(peer, seq + 2, b"D", b"a" * 4096, 3)
            send(peer, seq + 3, b"Z", method=3)
        send(peer, 9, b"B", method=3)
    assert target.read_bytes() == b"a" * 4096

    original = b"head" + b"x" * 4093 + b"\0yy"
    target.write_bytes(original)
    with transfer(root, mode=1) as peer:
        send(peer, 0, b"S", INIT)
        send(peer, 1, b"F", b"partial", 3)
        assert send(peer, 2, b"A", BINARY + b"+!R", 3) == b"1!4"
        send(peer, 3, b"D", b"x" * 4093, 3)
        # The decoded run of five y's straddles the end of the local file.
        send(peer, 4, b"D", b"#@~%y", 3)
        send(peer, 5, b"Z", method=3)
        send(peer, 6, b"B", method=3)
    assert target.read_bytes() == original + b"yyy"

    # A mismatched last byte or early EOF must fail even without a size attribute.
    for kind, data in ((b"D", b"zmore"), (b"Z", b"")):
        target.write_bytes(original)
        with transfer(root, mode=1, success=False) as peer:
            send(peer, 0, b"S", INIT)
            send(peer, 1, b"F", b"partial", 3)
            assert send(peer, 2, b"A", BINARY + b"+!R", 3) == b"1!4"
            send(peer, 3, b"D", b"x" * 4093 + b"#@y", 3)
            peer.sendall(packet(4, kind, data, 3))
            get(peer, 4, b"E", 3)
        assert target.read_bytes() == original


def uploads(root):
    source = root / "test.txt"
    source.write_bytes(b"\x82\n")
    with transfer(root, source, mode=3) as peer:
        assert get(peer, 0, b"S")[:17] == INIT[:17]
        peer.sendall(packet(0, b"Y", INIT))
        assert get(peer, 1, b"F", 3) == b"test.txt"
        peer.sendall(packet(1, b"Y", method=3))
        assert TEXT in get(peer, 2, b"A", 3)
        peer.sendall(packet(2, b"Y", method=3))
        assert get(peer, 3, b"D", 3) == b"\xc3\xa9#M#J"
        peer.sendall(packet(3, b"Y", method=3))
        get(peer, 4, b"Z", 3)
        peer.sendall(packet(4, b"Y", method=3))
        get(peer, 5, b"B", 3)
        peer.sendall(packet(5, b"Y", method=3))
    source.write_bytes(b"0123456789" * 35)
    with transfer(root, source, root / "empty") as peer:
        assert get(peer, 0, b"S") == INIT
        peer.sendall(packet(0, b"Y", BASIC + b"Y3~$$"))
        assert get(peer, 1, b"F", 3) == b"test.txt"
        peer.sendall(packet(1, b"Y", method=3))
        blocks = [get(peer, n, b"D", 3) for n in range(2, 6)]
        assert b"".join(blocks) == source.read_bytes()
        peer.sendall(packet(3, b"Y", method=3) + packet(2, b"N", method=3))
        assert get(peer, 2, b"D", 3) == blocks[0]
        peer.sendall(b"".join(packet(n, b"Y", method=3) for n in (2, 5, 4)))
        for seq, kind in enumerate((b"Z", b"F", b"Z", b"B"), 6):
            get(peer, seq, kind, 3)
            peer.sendall(packet(seq, b"Y", method=3))
    with transfer(root, source, mode=1) as peer:
        get(peer, 0, b"S")
        peer.sendall(packet(0, b"Y", INIT))
        get(peer, 1, b"F", 3)
        peer.sendall(packet(1, b"Y", method=3))
        assert b"+!R" in get(peer, 2, b"A", 3)
        peer.sendall(packet(2, b"Y", b"1#345", 3))
        assert get(peer, 3, b"D", 3) == b"56789"
        peer.sendall(packet(3, b"Y", b"X", 3))
        assert get(peer, 4, b"Z", 3) == b"D"
        peer.sendall(packet(4, b"Y", method=3))
        get(peer, 5, b"B", 3)
        peer.sendall(packet(5, b"Y", method=3))

    with transfer(root, source, force3=True) as peer:
        params = INIT.replace(b"3", b"5")
        assert get(peer, 0, b"S", 3) == params
        peer.sendall(packet(0, b"Y", params, 3))
        for seq, kind in enumerate((b"F", b"A", b"D", b"Z", b"B"), 1):
            get(peer, seq, kind, 3)
            peer.sendall(packet(seq, b"Y", method=3))


def streaming(root):
    source = root / "streamed.dat"
    source.write_bytes(bytes(range(256)) * 40)
    with transfer(root, source, reliable=True) as peer:
        assert get(peer, 0, b"S")[17] & 8
        peer.sendall(packet(0, b"Y", INIT[:-1] + b"Z"))
        get(peer, 1, b"F", 3)
        peer.sendall(packet(1, b"Y", method=3))
        get(peer, 2, b"A", 3)
        peer.sendall(packet(2, b"Y", method=3))
        encoded = get(peer, 3, b"D", 3) + get(peer, 4, b"D", 3)
        expect = bytearray()
        for b in source.read_bytes():
            if (b & 127) in (1, 3, 13, 17, 19, 127):
                expect.extend([35, b ^ 64])
            elif (b & 127) in (35, 126):
                expect.extend([35, b])
            else:
                expect.append(b)
        assert encoded == expect
        get(peer, 5, b"Z", 3)
        peer.sendall(packet(5, b"Y", method=3))
        get(peer, 6, b"B", 3)
        peer.sendall(packet(6, b"Y", method=3))

    source.write_bytes(b"\x0e\x0f\x10\xff\x00&~#" + b"\xd8" * 15 + b"y" * 10)
    with transfer(root, source) as peer:
        get(peer, 0, b"S")
        peer.sendall(packet(0, b"Y", INIT.replace(b"Y", b"&")))
        for seq, kind in enumerate((b"F", b"A", b"D", b"Z", b"B"), 1):
            data = get(peer, seq, kind, 3)
            if kind == b"D":
                assert data == b"#P#N#P#O#P#P&#?#@#&#~###N~/X#O~*y", data
            peer.sendall(packet(seq, b"Y", method=3))


def formats(root):
    # The peer asks for two NULs and LF on the replies and quotes with '!'.
    with transfer(root) as peer:
        peer.sendall(packet(0, b"S", b'~%"@*!'))
        assert read(peer, 3) == b"\x00\x00\x01"
        length = read(peer, 1)[0] - 32
        assert read(peer, length + 1).endswith(b"\n")
        for seq, (kind, data) in enumerate(((b"F", b"pad.bin"), (b"D", b"!!#!!"), (b"Z", b""), (b"B", b"")), 1):
            peer.sendall(packet(seq, kind, data))
            expected = b"\x00\x00" + packet(seq, b"Y")[:-1] + b"\n"
            assert read(peer, len(expected)) == expected
    assert (root / "pad.bin").read_bytes() == b"!#!"
    for mode, attr, wire, local in ((2, TEXT, "雪".encode(), "雪".encode()),
                                    (4, b'"#AMJ*!A', b"ABC", b"ABC")):
        with transfer(root, mode=mode) as peer:
            send(peer, 0, b"S", INIT)
            send(peer, 1, b"F", b"lines", 3)
            send(peer, 2, b"A", attr, 3)
            send(peer, 3, b"D", wire + b"#M#Jend#M", 3)
            send(peer, 4, b"Z", method=3)
            send(peer, 5, b"B", method=3)
        assert (root / "lines").read_bytes() == local + b"\nend\r"
    with transfer(root) as peer:
        send(peer, 0, b"S", INIT)
        send(peer, 1, b"F", b"long.bin", 3)
        # Maximum base-95 length with a three-character block check.
        send(peer, 2, b"D", b"x" * 9021, 3)
        send(peer, 3, b"Z", method=3)
        send(peer, 4, b"B", method=3)
    assert (root / "long.bin").read_bytes() == b"x" * 9021


def errors(root):
    for kind, data in ((b"F", b"../escape"), (b"F", b"\xffbad"), (b"G", b"Dfoo"), (b"X", b"directory"), (b"R", b"secret")):
        with transfer(root, success=False) as peer:
            send(peer, 0, b"S", BASIC)
            peer.sendall(packet(1, kind, data))
            get(peer, 1, b"E")
    with transfer(root) as peer:
        send(peer, 0, b"S", INIT)
        send(peer, 1, b"F", b"unsupported", 3)
        assert send(peer, 2, b"A", b'"#AMJ*\x27CI6/100', 3) == b"N*"
        send(peer, 3, b"Z", b"D", 3)
        send(peer, 4, b"B", method=3)
    assert not (root / "unsupported").exists()
    with transfer(root, success=False) as peer:
        send(peer, 0, b"S", BASIC)
        send(peer, 1, b"F", b"lost")
        peer.sendall(packet(2, b"E", b"cancelled"))
    assert not (root / "lost").exists()
    for mode, data in ((2, b"\xc3"), (3, b"\xe2\x98\x83"), (4, b"\xc3\xa9")):
        with transfer(root, mode=mode, success=False) as peer:
            send(peer, 0, b"S", INIT)
            send(peer, 1, b"F", b"bad.txt", 3)
            send(peer, 2, b"A", TEXT, 3)
            peer.sendall(packet(3, b"D", data, 3))
            if mode == 2:
                get(peer, 3, b"Y", 3)
                peer.sendall(packet(4, b"Z", method=3))
            get(peer, 4 if mode == 2 else 3, b"E", 3)
        assert not (root / "bad.txt").exists()


if __name__ == "__main__":
    assert packet(0, b"S", b'~/ @-#Y3~^>J)0___J"U1@') == b'\x019 S~/ @-#Y3~^>J)0___J"U1@C\r'
    assert packet(2, b"A", b'."UN"#AMJ*\'CI6/100#120181209 09:44:49!!31$2763@ ', 3).endswith(b"'.]\r")
    with tempfile.TemporaryDirectory() as folder:
        root = Path(folder)
        downloads(root)
        binary_downloads(root)
        resume_overlap(root)
        uploads(root)
        streaming(root)
        formats(root)
        errors(root)
