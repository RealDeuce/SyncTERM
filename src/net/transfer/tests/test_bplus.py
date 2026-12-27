#!/usr/bin/env python3
"""Act as the CompuServe host on the other side of the transfer worker."""
# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
import binascii
import contextlib
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile

CLASSIC = set(range(32))
ALL = CLASSIC | set(range(128, 160))
QUICK = {0, 3, 5, 16, 17, 19, 21}
PLUS = (QUICK - {0}) | {30, 145, 147}
EXTRA = {0, 135}


def expect(peer, value):
    data = b""
    while len(data) < len(value):
        chunk = peer.recv(len(value) - len(data))
        assert chunk, (data, value)
        data += chunk
    assert data == value, (data, value)


def check(data, method):
    if method == 1:
        return binascii.crc_hqx(data, 0xffff).to_bytes(2, "big")
    if method == 2:
        # Reflect the input and output of the forward CCITT polynomial.
        reflected = bytes(int(f"{b:08b}"[::-1], 2) for b in data)
        crc = binascii.crc_hqx(reflected, 0xffff) ^ 0xffff
        return int(f"{crc:016b}"[::-1], 2).to_bytes(2, "little")
    if method == 3:
        return binascii.crc32(data).to_bytes(4, "little")
    total = 0
    for byte in data:
        total = ((total * 2) % 256 | total >> 7) + byte
        if total > 255:
            total -= 255
    return bytes([total])


def packet(seq, data, method=0, quotes=CLASSIC):
    raw = bytes([48 + seq % 10]) + data + b"\x03"

    def quote(body):
        return b"".join(bytes([16, b + (64 if b < 32 else -32)]) if b in quotes else bytes([b])
                        for b in body)

    return (b"\x10B" + raw[:2] + quote(data[1:]) + b"\x03" + quote(check(raw, method))
            + (b"\x1e" if method >= 2 else b""))


def ack(seq):
    return bytes((16, 48 + seq % 10))


@contextlib.contextmanager
def transfer(driver, root, *paths, success=True, discard_expected=None):
    with socket.socket() as server:
        server.bind(("127.0.0.1", 0))
        server.listen()
        server.settimeout(5)
        args = [driver, str(server.getsockname()[1]), "send" if paths else "receive",
                "14", str(root), *map(str, paths)]
        env = os.environ.copy()
        if success and not paths:
            env["ST_TRANSFER_RECEIVE_EVENTS"] = "1"
        if discard_expected:
            env["ST_TRANSFER_DISCARD_EXPECTED"] = discard_expected
        with subprocess.Popen(args, stderr=subprocess.PIPE, env=env) as proc:
            try:
                with server.accept()[0] as peer:
                    peer.settimeout(6)
                    yield peer
                log = proc.communicate(timeout=8)[1]
                assert proc.returncode == (0 if success else 1), log
            finally:
                if proc.poll() is None:
                    proc.kill()


def negotiate(peer, method):
    for _ in range(2):
        peer.sendall(b"\x05")
        expect(peer, b"\x10++\x100")
    if method is None:
        return 1, packet
    request = bytes([1, 1, 4, method, 0])
    reply = bytes([0, 1, 16, 1 if method == 1 else 3, 0])
    if method != 1:
        request += bytes.fromhex("00 80 00 00 00 01 00 00 00 02 01 01 ff")
        reply += bytes.fromhex("00 14 00 d4 02 00 00 50 00")
    peer.sendall(packet(1, b"+" + request, quotes=ALL))
    expect(peer, packet(2, b"+" + reply, quotes=ALL))
    peer.sendall(ack(2))
    return 3, lambda seq, data: packet(seq, data, method, QUICK if method == 1 else PLUS | EXTRA)


def run(driver, root):
    # Published examples in CompuServe's B Plus specification, section C.1.
    assert packet(7, b"TDAS.C") == bytes.fromhex("10 42 37 54 44 41 53 2e 43 03 2a")
    assert packet(7, b"TDAS.C", 1).endswith(b"\x57\xff")
    data = bytes(range(256)) * 22 + b"\x00\x03\x1a"
    source = root / "local.dat"
    source.write_bytes(data)
    target = root / "keep.bin"
    target.write_bytes(b"original")
    with transfer(driver, root, discard_expected=source.name) as peer:
        peer.sendall(packet(1, b"TDBkeep.bin"))
        expect(peer, ack(1))
        for seq, pos in enumerate(range(0, len(data), 512), 2):
            peer.sendall(packet(seq, b"N" + data[pos:pos + 512]))
            expect(peer, ack(seq))
        peer.sendall(packet(seq + 1, b"TC"))
        expect(peer, ack(seq + 1))
    assert target.read_bytes() == b"original"
    for method in (None, 0, 1, 2, 3):
        with transfer(driver, root) as peer:
            seq, frame = negotiate(peer, method)
            peer.sendall(frame(seq, b"TDBsample.bin"))
            expect(peer, ack(seq))
            peer.sendall(frame(seq + 2, b"Nwrong"))
            expect(peer, b"\x15")
            peer.sendall(frame(seq + 1, b"N"))
            seq += 1
            expect(peer, ack(seq))
            for pos in range(0, len(data), 512):
                seq += 1
                block = frame(seq, b"N" + data[pos:pos + 512])
                if pos == 0:
                    peer.sendall(block.replace(b"xyz", b"xy!", 1))
                    expect(peer, b"\x15")
                    peer.sendall(block + b"\x05\x05")
                    expect(peer, ack(seq) * 3)
                peer.sendall(block)
                expect(peer, ack(seq))
            peer.sendall(frame(seq + 1, b"TC"))
            expect(peer, ack(seq + 1))
        assert (root / "sample.bin").read_bytes() == data
        with transfer(driver, root, source) as peer:
            seq, frame = negotiate(peer, method)
            peer.sendall(frame(seq, b"TUBother.dat"))
            for pos in range(0, len(data), 512):
                seq += 1
                block = frame(seq, b"N" + data[pos:pos + 512])
                expect(peer, block)
                if pos == 0:
                    peer.sendall(b"\x15")
                    if method is not None:
                        expect(peer, b"\x05\x05")
                        peer.sendall(ack(seq - 1) * 2)
                    expect(peer, block)
                peer.sendall(ack(seq))
            expect(peer, frame(seq + 1, b"TC"))
            peer.sendall(ack(seq + 1))
    # Accept a full-size block. Reject data beyond the agreed limit.
    with transfer(driver, root) as peer:
        peer.sendall(packet(1, b"+\x01\x00\x10\x03\x00\x00", quotes=ALL))
        expect(peer, packet(2, b"+" + bytes.fromhex("00 01 10 03 00 00 14 00 d4 02 00 00 50 00"), quotes=ALL))
        peer.sendall(ack(2) + packet(3, b"TDIfull.bin", 3, PLUS))
        expect(peer, ack(3))
        peer.sendall(packet(4, b"N" + data[:2048], 3, PLUS))
        expect(peer, ack(4))
        peer.sendall(packet(5, b"TC", 3, PLUS)[:-1])  # No optional RS.
        expect(peer, ack(5))
    assert (root / "full.bin").read_bytes() == data[:2048]
    with transfer(driver, root) as peer:
        peer.sendall(packet(1, b"TDAempty"))
        expect(peer, ack(1))
        peer.sendall(packet(2, b"N" + data[:513]))
        expect(peer, b"\x15")
        peer.sendall(packet(2, b"TC"))
        expect(peer, ack(2))
    assert (root / "empty").read_bytes() == b""
    with transfer(driver, root, root / "empty") as peer:
        peer.sendall(packet(1, b"TUB"))
        expect(peer, packet(2, b"TC"))
        peer.sendall(ack(2))
    for request in (b"TUBlocal.dat", b"TDB../escape", b"TDBbad\x00name", b"TDBbad\rname", b"TDBC:name"):
        with transfer(driver, root, success=False) as peer:
            peer.sendall(packet(1, request))
            expect(peer, packet(2, b"FA"))
            peer.sendall(ack(2))
    with transfer(driver, root, source, success=False) as peer:
        peer.sendall(packet(1, b"TDBlocal.dat"))
        expect(peer, packet(2, b"FA"))
        peer.sendall(ack(2))
    assert source.read_bytes() == data
    for abort in (packet(9, b"FA"), b"\x10" * 4, b""):
        with transfer(driver, root, success=False) as peer:
            peer.sendall(packet(1, b"TDBincomplete"))
            expect(peer, ack(1))
            peer.sendall(abort)
        assert not (root / "incomplete").exists()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        run(sys.argv[1], Path(directory))
