"""Compare PTERM 4.17 screenshots at their recorded serial input boundary."""
import csv
import hashlib
import itertools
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


def presentations(executable, directory, serial, boundary):
    output = directory / "frames.ega"
    args = [executable, str(serial), boundary, str(output), str(serial.with_suffix(".clock"))]
    if serial.stem in INTERRUPTED:
        args.append("--allow-eof")
    events = subprocess.check_output(args, text=True).splitlines()
    return events, output.read_bytes()


def check(rows, events, pixels):
    pages = [int(event.split()[1]) for event in events if event.startswith("page ")]
    size = 640 * 200
    assert len(pixels) == len(pages) * size
    first = 0
    for capture, name, boundary, digest, *options in rows:
        region, page = (options + ["", ""])[:2]
        # Draw checkpoints indexed to the same record must occur in order.
        for i in range(first if page else 0, len(pages)):
            if page and pages[i] != int(page):
                continue
            frame = memoryview(pixels)[i*size:(i+1)*size]
            if region:
                left, top, right, bottom = map(int, region.split(","))
                assert 0 <= left < right <= 640 and 0 <= top < bottom <= 200
                frame = b"".join(frame[640*y + left:640*y + right] for y in range(top, bottom))
            if hashlib.sha256(frame).hexdigest() == digest:
                first = i + 1
                break
        else:
            raise AssertionError(f"{name} at serial byte {boundary}, pages {pages}")


def check_card_pacing(executable, root, directory):
    # The two DOS controls deal the same hands at the same wire offsets.
    for capture, effects in (("gambling-draw-sequence", False), ("gambling-effects-timing", True)):
        serial = directory / (capture + ".bin")
        write_capture(root / ("display-" + capture + ".jsonl"), serial, timed=True)
        for boundary, stamps in (("1709", 4), ("1846", 10)):
            events, _ = presentations(executable, directory, serial, boundary)
            paced = [event for event in events if event.startswith("sound ") or not event.endswith(" 0")]
            stamp = ["sound 49", "page 0 188"] if effects else ["page 0 8"]
            assert paced == stamp * stamps, (capture, boundary, paced)


def main(executable):
    root = Path(__file__).resolve().parent
    with tempfile.TemporaryDirectory() as tmp:
        directory = Path(tmp)
        with (root / "display.tsv").open() as manifest:
            rows = csv.reader(manifest, delimiter="\t")
            next(rows)
            for (capture, boundary), group in itertools.groupby(rows, key=lambda row: (row[0], row[2])):
                serial = directory / (capture + ".bin")
                if not serial.exists():
                    # carrier-loss.trace records 326 ms between the village
                    # wait at 5205.182 and carrier loss at 5531.082.
                    write_capture(root / ("display-" + capture + ".jsonl"), serial, timed=True,
                                  first_tick_after=FIRST_TICK_AFTER.get(capture),
                                  disconnect_delay=326 if capture == "carrier-loss" else 0)
                check(group, *presentations(executable, directory, serial, boundary))
        check_card_pacing(executable, root, directory)


if __name__ == "__main__":
    main(sys.argv[1])
