#!/usr/bin/env python3
"""Independent CCGMS C1 and Multi-Punter peer. See src/net/transfer/README.adoc."""
# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
import contextlib
from pathlib import Path
import socket
import struct
import subprocess
import sys
import tempfile

TABS = b"\t" * 16
END = TABS + b"\x04" * 16 + b"\r"


def read(peer, length):
    result = bytearray()
    while len(result) < length:
        chunk = peer.recv(length - len(result))
        assert chunk, (length, bytes(result))
        result.extend(chunk)
    return bytes(result)


def expect(peer, value):
    actual = read(peer, len(value))
    assert actual == value, (actual, value)


def block(index, following, data=b""):
    body = struct.pack("<BH", following, index) + data
    cyclic = 0
    for byte in body:
        cyclic ^= byte
        cyclic = ((cyclic << 1) | (cyclic >> 15)) & 0xffff
    return struct.pack("<HH", sum(body) & 0xffff, cyclic) + body


def send_blocks(peer, packets, corrupt):
    for packet in packets:
        expect(peer, b"GOO")
        peer.sendall(b"ACK")
        expect(peer, b"S/B")
        if corrupt:
            peer.sendall(bytes([packet[0] ^ 1]) + packet[1:])
            expect(peer, b"BAD")
            peer.sendall(b"ACK")
            expect(peer, b"S/B")
        peer.sendall(packet)
    expect(peer, b"GOO")
    peer.sendall(b"ACK")
    expect(peer, b"S/B")
    peer.sendall(b"SYN")
    expect(peer, b"SYN")
    peer.sendall(b"S/B" * 3)


def send_file(peer, data, kind, after_type=None):
    peer.sendall(b"GOO")
    send_blocks(peer, [block(0xffff, 4, bytes([kind]))], False)
    if after_type:
        after_type()
    chunks = [data[i:i + 248] for i in range(0, len(data), 248)] or [b""]
    packets = [block(0, 7 + len(chunks[0]))]
    for index, chunk in enumerate(chunks, 1):
        last = index == len(chunks)
        packets.append(block(0xff00 | index if last else index, 4 if last else 7 + len(chunks[index]), chunk))
    send_blocks(peer, packets, True)


def recv_block(peer, size, ready=b"GOO"):
    peer.sendall(ready)
    expect(peer, b"ACK")
    peer.sendall(b"S/B")
    packet = read(peer, size)
    following, index = struct.unpack_from("<BH", packet, 4)
    assert packet == block(index, following, packet[7:])
    return index, following, packet[7:]


def finish_phase(peer):
    peer.sendall(b"GOO")
    expect(peer, b"ACK")
    peer.sendall(b"S/B")
    expect(peer, b"SYN")
    peer.sendall(b"SYN")
    expect(peer, b"S/B" * 3)


def recv_file(peer, kind):
    expect(peer, b"GOO")
    index, _, data = recv_block(peer, 8)
    assert index == 0xffff and data == bytes([kind])
    finish_phase(peer)
    index, size, _ = recv_block(peer, 7)
    assert index == 0 and size >= 7
    result = bytearray()
    while True:
        packet = recv_block(peer, size)
        if not result:
            assert recv_block(peer, size, b"BAD") == packet
        index, size, data = packet
        result.extend(data)
        if index >> 8 == 0xff:
            break
    finish_phase(peer)
    return bytes(result)


@contextlib.contextmanager
def transfer(driver, root, send, batch, *files, success=True):
    with socket.socket() as server:
        server.bind(("127.0.0.1", 0))
        server.listen()
        server.settimeout(5)
        args = [driver, str(server.getsockname()[1]), "send" if send else "receive",
                "13" if batch else "12", str(root), *map(str, files)]
        with subprocess.Popen(args, stderr=subprocess.PIPE) as proc:
            try:
                with server.accept()[0] as peer:
                    peer.settimeout(8)
                    yield peer
                log = proc.communicate(timeout=10)[1]
                assert (proc.returncode == 0) == success, log
            finally:
                if proc.poll() is None:
                    proc.kill()


def check(driver, root):
    # Literal 8-byte C1 type and 7-byte block-zero wire vectors, independent
    # of the script's general packet builder.
    assert block(0xffff, 4, b"\x01") == bytes.fromhex("03 02 46 04 04 ff ff 01")
    assert block(0xffff, 4, b"\x02") == bytes.fromhex("04 02 40 04 04 ff ff 02")
    assert block(0, 255) == bytes.fromhex("ff 00 f8 07 ff 00 00")
    data = bytes(range(248)) + b"\x00\xff"
    for batch in (False, True):
        with transfer(driver, root, False, batch, *([] if batch else ["local.bin"])) as peer:
            if batch:
                peer.sendall(TABS + b"DEMO,P\r")
            send_file(peer, data, 1)
            if batch:
                peer.sendall(TABS + b"EMPTY,S\r")
                send_file(peer, b"", 2)
                peer.sendall(END + b"NEXT")
        assert (root / ("DEMO.prg" if batch else "local.bin")).read_bytes() == data
        if batch:
            assert (root / "EMPTY.seq").read_bytes() == b""

    sources = [root / ("g" * 15 + "£.PrG"), root / "empty.SeQ", root / "unmarked"]
    for path, payload in zip(sources, (data[:248], b"", data)):
        path.write_bytes(payload)
    for batch in (False, True):
        with transfer(driver, root, True, batch, *(sources if batch else sources[:1])) as peer:
            for i, path in enumerate(sources if batch else sources[:1]):
                if batch:
                    expect(peer, TABS + [b"G" * 15 + b"\x5c,P\r", b"EMPTY,S\r", b"UNMARKED,P\r"][i])
                assert recv_file(peer, 2 if i == 1 else 1) == path.read_bytes()
            if batch:
                expect(peer, END)

    invalid = root / "this-name-is-too-long.seq"
    invalid.touch()
    with transfer(driver, root, True, True, sources[0], invalid, success=False) as peer:
        assert not peer.recv(1), "batch started before validating all names"
    for header in (b"../ESCAPE,P\r", b"NUL.TXT,S\r", b"A" * 17 + b",P\r",
                   b"\x04" * 15 + b"\r", b"NAME,P\n\r"):
        with transfer(driver, root, False, True, success=False) as peer:
            peer.sendall(TABS + header)
            assert not peer.recv(1)
    with transfer(driver, root, False, False, "interrupted", success=False) as peer:
        expect(peer, b"GOO")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="st-punter-") as directory:
        check(sys.argv[1], Path(directory))
