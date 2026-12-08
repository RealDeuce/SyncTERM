"""Compare SyncTERM with ProTERM 3.1 routine captures from MAME 0.289, enhanced IIe.

The original receiver was injected with the listed chunks; its two video RAM
banks, modem output and $C030 edges were captured before returning to the UI.
The status flag affects PSE home. The extra physical row in the test lets
SyncTERM own a status line while the reference retains all 24 terminal rows.
"""
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys


def run(*args):
    return subprocess.check_output([sys.argv[1], "st_cterm_proterm_test", *map(str, args)], text=True)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def check(v):
    tx, cursor, video, pcm = run(int(v.get("status_bar", False)), int(v.get("destructive_backspace", False)),
                                *v["chunks"]).splitlines()
    assert tx.upper() == v["tx"], tx
    assert list(map(int, cursor.split())) == v["cursor"], cursor
    assert digest(bytes.fromhex(video)) == v["screen_sha256"], video
    if "duration_cycles" in v:
        chunks = [bytes.fromhex(c) for c in v["chunks"]]
        cmd = b"".join(chunks)
        offset = next(i for i, ch in enumerate(cmd) if ch & 127 == 20)
        index = offset + 3
        for chunk in chunks:
            if index < len(chunk):
                break
            index -= len(chunk)
        edges = list(map(int, run("tone", *(ch & 127 for ch in cmd[offset+1:offset+4]), index).split()))
        duration = edges.pop()
        assert (len(edges), edges[0], duration) == (v["speaker_edges"], v["first_edge_cycle"], v["duration_cycles"])
        assert digest(b"".join(struct.pack("<I", c - edges[0]) for c in edges)) == v["edge_cycles_sha256"]
        expected = []
        prev, sign = 0, "-"
        for cycle in [*edges, duration]:
            frame = (cycle * 44100 + 1021799) // 1021800
            expected.append(sign * (frame - prev))
            prev, sign = frame, "-" if sign == "+" else "+"
        assert pcm == "".join(expected), (len(pcm), prev)
    elif v.get("speaker_edges"):
        assert 7300 < len(pcm) < 7500
        assert sum(a != b for a, b in zip(pcm, pcm[1:])) == v["speaker_edges"]
    else:
        assert not pcm


for vector in json.loads(Path(__file__).with_name("vectors.json").read_text()):
    try:
        check(vector)
    except (AssertionError, ValueError) as error:
        raise AssertionError(vector["name"]) from error
