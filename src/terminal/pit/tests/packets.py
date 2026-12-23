"""Build PIT 421 door output independently from DOS serial recordings."""
import itertools
import json
from pathlib import Path
import struct
import zlib

ACK = b"\x06\x06"
OFFER_415 = bytes.fromhex("18 02 00 9f 01 01 63 04")
YES = bytes.fromhex("18 01 00 59 56 1e 04")


def entry(data, raw=False):
    return struct.pack("<H", len(data) | (0x8000 if raw else 0)) + data


def packet(sequence, entries):
    body = bytes([sequence]) + entries
    body += struct.pack("<I", zlib.crc32(body))
    return b"\x18" + body.replace(b"\x10", b"\x10\x30").replace(
        b"\x04", b"\x10\x24").replace(b"\x18", b"\x10\x38") + b"\x04"


def gameplay(capture):
    rows = map(json.loads, Path(__file__).with_name(capture + ".jsonl").read_text().splitlines())
    chunks = (b"".join(bytes.fromhex(r[2]) for r in group)
              for _, group in itertools.groupby(rows, key=lambda r: r[1]))
    for chunk in chunks:
        if chunk == ACK + OFFER_415:
            break
    status, reply = next(chunks), next(chunks)
    assert status == ACK + YES and reply == ACK
    for host in chunks:
        yield host, next(chunks, b"")


class Door:
    def __init__(self, sequence=0):
        self.sequence = sequence

    def send(self, entries):
        sequence = self.sequence
        self.sequence ^= 1
        return packet(sequence, entries), (ACK if sequence == 0 else b"\x16\x16")

    def convert(self, pairs, split=False):
        """Group typed records, announcements and music until the next input."""
        pending = bytearray()
        for host, reply in pairs:
            if host.startswith(ACK):
                yield ACK, b""
                host = host[2:]
            if host.startswith(b"\x05"):
                pending.extend(entry(host[:1], raw=True))
                host = host[1:]
            if host.startswith(b"\x18"):
                assert int.from_bytes(host[1:3], "little") == len(host) - 6 and reply.startswith(ACK)
                pending.extend(entry(host[3:-3]))
                reply = reply[2:]
            elif host.startswith(b"\x1b[M"):
                pending.extend(entry(host, raw=True))
            elif host:
                assert host.startswith(b"\x1b[0m") and not reply and not pending
                yield host, b""
            if pending and (reply or split):
                yield self.send(pending)
                pending.clear()
            if reply:
                yield b"", reply
        assert not pending
