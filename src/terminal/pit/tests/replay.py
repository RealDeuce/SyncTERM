"""Drive the native PIT terminal with independent serial conversations."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def replay(executable, capture):
    stream = bytearray()
    for line in Path(capture).read_text().splitlines():
        _, side, hex_bytes = json.loads(line)
        for octet in bytes.fromhex(hex_bytes):
            stream.extend(({"host": ord("H"), "client": ord("C")}[side], octet))
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "serial.bin"
        path.write_bytes(stream)
        subprocess.run([executable, str(path)], check=True)


if __name__ == "__main__":
    for capture in sys.argv[2:]:
        replay(sys.argv[1], capture)
