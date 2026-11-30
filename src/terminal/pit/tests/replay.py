"""Drive the native PIT terminal with independent serial conversations."""
from array import array
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def write_capture(source, serial, timed=False, first_tick_after=None, disconnect_delay=0):
    stream = bytearray()
    times = array("Q")
    for timestamp, side, data in map(json.loads, Path(source).read_text().splitlines()):
        direction = {"host": ord("H"), "client": ord("C")}[side]
        octets = bytes.fromhex(data)
        for octet in octets:
            stream.extend((direction, octet))
        if timed:
            times.extend([int(timestamp * 1000)] * len(octets))
    serial.write_bytes(stream)
    if timed:
        # The final entry times EOF when the relay closes after its last byte.
        times.append(times[-1] + disconnect_delay)
        if first_tick_after is not None:
            phase = -(times[first_tick_after - 1] + 1) % 1000
            times = array("Q", (t + phase for t in times))
        serial.with_suffix(".clock").write_bytes(times.tobytes())


def replay(executable, capture):
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "serial.bin"
        write_capture(capture, path)
        subprocess.run([executable, str(path)], check=True)


if __name__ == "__main__":
    for capture in sys.argv[2:]:
        replay(sys.argv[1], capture)
