"""Replay DOS boundary maps and the 36-slot readback; exercise the native retry paths."""
from pathlib import Path
import sys

from replay import groups, run


def altered_checksum(block):
    return block[:-1] + bytes([block[-1] ^ 1])


def main(exe):
    root = Path(__file__).parent
    original = groups(root / "turn.trace")
    # Inject isolated bit errors and NAKs at the boundaries of the unchanged DOS turn.
    exchanges = []
    for i, (who, data) in enumerate(original):
        if i == 6:  # Corrupt greeting record, restart at registration.
            exchanges.extend([(b"D", altered_checksum(data)), (b"C", b"\0" + original[3][1]),
                              (b"D", b"\x0c"), (b"C", b"\1")])
        if i in (30, 32):
            # The status byte or slot count appears just once, outside the retried block.
            prefix = 1 if i == 30 else 2
            exchanges.extend([(b"D", altered_checksum(data)), (b"C", b"\0")])
            data = b"OK" + data[prefix:]
        if i in (49, 51):
            exchanges.extend([(b"C", data), (b"D", b"\0")])
            data = b"O" + (data if i == 49 else data[2:])
        exchanges.append((who, data))
    run(exe, "first", exchanges, "session, roster and unit retries")
    run(exe, "first-cut", original[:52] + [(b"D", b"\1")], "carrier cut at final acknowledgment")

    readback = groups(root / "save-recovery.trace.gz", b"readback")
    assert readback[7] == (b"C", b"\1D\1") and readback[13] == (b"C", b"\1N")
    run(exe, "readback", [(b"C", b"D\1"), *readback[8:13], (b"C", b"\1")], "committed DOS readback")
    for length in (999, 1000):
        frames = groups(root / "map-boundaries.trace.gz", str(length).encode())
        assert frames[11] == (b"C", b"\1T")
        # Our client probes before T. The DOS test peer requested T directly.
        turn = [(b"C", b"Y"), (b"D", b"\1"), (b"C", b"T")]
        last = 13 if length == 999 else 15
        assert frames[last] == (b"C", b"\1Y")
        turn.extend(frames[12:last])
        run(exe, "map", turn + [(b"C", b"\1")], f"{length}-byte DOS map")
        for i in range(3, len(turn), 2):
            bad = [(b"D", altered_checksum(turn[i][1])), (b"C", b"\0")]
            run(exe, "map-bad", turn[:i] + bad, f"{length}-byte DOS map bad checksum block {i}")


if __name__ == "__main__":
    main(sys.argv[1])
