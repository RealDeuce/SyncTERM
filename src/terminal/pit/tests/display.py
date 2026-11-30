"""Compare PTERM 4.17 screenshots at their recorded serial input boundary."""
import csv
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile

from replay import write_capture


# These wire captures end at an input wait or a transport disconnect.
INTERRUPTED = {"arena-melee", "arena-mercy", "carrier-loss", "page-node1", "page-node2"}


# First local second change, indexed by the last acknowledged byte at the
# idle poll that drew "29 Mins" in the original DOS .trace. The JSONL relay
# clock and BIOS clock have independent origins.
FIRST_TICK_AFTER = {
    "arena-defeat": 1566, "arena-melee": 1566, "arena-victory": 1566,
    "gambling": 1566, "hangup-penalty": 1566, "magic-shop": 1566,
    "arena-forfeit": 1603, "arena-mercy": 1603, "arena-ranged": 1603, "arena-save": 1603,
    "carrier-loss": 1630, "tavern-rankings": 1630,
}


def check(executable, directory, row, serial):
    name, boundary, digest, *region = row
    offset = int(boundary)
    output = directory / "frames.ega"
    args = [executable, str(serial), boundary, str(output), str(serial.with_suffix(".clock"))]
    if serial.stem in INTERRUPTED:
        args.append("--allow-eof")
    subprocess.run(args, check=True)
    pixels = output.read_bytes()
    size = 640 * 200
    assert len(pixels) % size == 0
    for start in range(0, len(pixels), size):
        # A completed key or record can present more than one page at this offset.
        frame = memoryview(pixels)[start:start + size]
        if region:
            left, top, right, bottom = map(int, region[0].split(","))
            assert 0 <= left < right <= 640 and 0 <= top < bottom <= 200
            frame = b"".join(frame[640*y + left:640*y + right] for y in range(top, bottom))
        if hashlib.sha256(frame).hexdigest() == digest:
            return
    raise AssertionError(f"{name} at serial byte {offset}, {len(pixels) // size} presentations")


def main(executable):
    root = Path(__file__).resolve().parent
    with tempfile.TemporaryDirectory() as tmp:
        directory = Path(tmp)
        with (root / "display.tsv").open() as manifest:
            for capture, *row in list(csv.reader(manifest, delimiter="\t"))[1:]:
                serial = directory / (capture + ".bin")
                if not serial.exists():
                    # carrier-loss.trace records 326 ms between the village
                    # wait at 5205.182 and carrier loss at 5531.082.
                    write_capture(root / ("display-" + capture + ".jsonl"), serial, timed=True,
                                  first_tick_after=FIRST_TICK_AFTER.get(capture),
                                  disconnect_delay=326 if capture == "carrier-loss" else 0)
                check(executable, directory, row, serial)


if __name__ == "__main__":
    main(sys.argv[1])
