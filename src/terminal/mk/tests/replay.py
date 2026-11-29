"""Check both directions of the native wire exchange against the DOS recordings."""
from itertools import groupby
from pathlib import Path
import struct
import gzip
import subprocess
import sys
import tempfile


def groups(path, channel=None):
    data = path.read_bytes()
    if path.suffix == ".gz":
        data = gzip.decompress(data)
    rows = [line.split() for line in data.splitlines()]
    if channel:
        rows = [row for row in rows if row[1] == channel]
    return [(who, b"".join(bytes.fromhex(r[-1].decode()) for r in group))
            for who, group in groupby(rows, key=lambda row: row[-2])]


def run(exe, case, chunks, label):
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "exchange"
        with path.open("wb") as stream:
            for sender, data in chunks:
                stream.write(sender + len(data).to_bytes(4, "big") + data)
        subprocess.run([exe, case, path, label], check=True, timeout=10)


def turns(path, channel=None):
    chunks = groups(path, channel)
    for i, entry in enumerate(chunks):
        if entry == (b"C", b"D\x01"):
            save = chunks.index((b"C", b"U\x01\x02"), i)
            end = chunks.index((b"D", b"\x01\xfe"), save)
            yield chunks[i:end + 1]


def units(block):
    count = int.from_bytes(block[:2], "big")
    assert count <= 35
    pos = 2
    records = []
    for _ in range(count):
        end = block.index(0, pos) + 20
        records.append(bytearray(block[pos:end]))
        pos = end
    assert pos == len(block) - 2
    return records


def explicit_conquest_tail(chunks):
    # Original METAL.EXE shortened its final batch. The door readback in
    # door-victory.trace establishes that every omitted piece stays alive.
    # Preserve the captured prefix and require all nine original slots on upload.
    before, saved = units(chunks[3][1]), units(chunks[-2][1])
    assert len(before) == 9 and len(saved) in (3, 8)
    for record in before[len(saved):]:
        attrs = len(record) - 11
        assert not record[attrs + 4] or record[attrs + 5] == 1
        record[attrs + 4] = record[attrs + 6] = 0
        saved.append(record)
    return replace_final_units(chunks, saved)


def replace_final_units(chunks, saved):
    checksum = sum(sum(r[:-19]) + sum(struct.unpack(">4H", r[-19:-11])) + sum(r[-11:]) for r in saved)
    chunks[-2] = (b"C", struct.pack(">H", len(saved)) + b"".join(saved) + struct.pack(">H", checksum & 65535))
    return chunks


if __name__ == "__main__":
    exe, filename = sys.argv[1:]
    path = Path(filename)
    if path.name == "turn.trace":
        run(exe, "first", groups(path), path.name)
    else:
        for name, channel, cases in (
            ("client-turns", None, range(3)),
            ("city-income", None, range(6)),
            ("upper-research", b"completion", range(6)),
            ("client-city-defeat", None, [1]),
        ):
            captures = list(turns(path / (name + ".trace.gz"), channel))
            for i in cases:
                run(exe, "day", captures[i], f"{name} turn {i + 1}")
        for name, actions in (
            ("diplomacy", ["100", "accept", "decline", "break", "poor", "300", "25", "day"]),
            ("city-shortcuts", ["forecast", "no-starvation"]),
            ("battlefield-inspection", ["day", "statistics"]),
            ("client-victory", ["conquer", "conquer", "fort"]),
            ("combat", ["contact", "ranged"]),
        ):
            captures = list(turns(path / (name + ".trace.gz")))
            assert len(captures) == len(actions)
            for i, action in enumerate(actions):
                chunks = captures[i]
                if action == "conquer":
                    explicit_conquest_tail(chunks)
                run(exe, action, chunks, f"{name} turn {i + 1}")
        for name, channel, actions in (
            ("road-edges", None, ["road"] * 12),
            ("stationary-movement", b"steps", ["day", *(["east"] * 5), "skip", "skip"]),
            ("stock-purchases", b"ground", ["day", *[f"shop{i}" for i in range(1, 19)], "shop5", "day"]),
            ("stock-purchases", b"navy", ["day", *[f"shop{i}" for i in range(20, 25)], "shop20"]),
            ("stock-purchases", b"air", ["day", *[f"shop{i}" for i in range(26, 33)], "shop32", "shop32"]),
            ("stock-purchases", b"first-rows", ["day", "shop0", "shop19", "shop25"]),
        ):
            captures = list(turns(path / (name + ".trace.gz"), channel))
            assert len(captures) == len(actions)
            for i, action in enumerate(actions):
                run(exe, action, captures[i], f"{name}/{channel} turn {i + 1}")
        captures = list(turns(path / "resources.trace.gz", b"main"))
        for i, action in enumerate(["claim"] * 4):
            run(exe, action, captures[i], f"resource claim {i + 1}")

        def replay_moves(name, channel, scripts):
            cases = list(turns(path / (name + ".trace.gz"), channel))
            for index, script in scripts.items():
                chunks = cases[index]
                if name == "unit-sales" and index == 9:
                    before, saved = units(chunks[3][1]), units(chunks[-2][1])
                    assert len(before) == 3 and len(saved) == 2
                    before[-1][-7] = 0  # Sold slot must be cleared on the original door.
                    replace_final_units(chunks, saved + before[2:])
                run(exe, "moves " + script, chunks, f"{name}/{channel} case {index + 1}")

        # The DOS save names the first new city Shanghai and gives it 1,100 residents.
        replay_moves("client-turns", None, {-1: "select2 seed3333 east visit-city"})
        replay_moves("movement", None, dict(enumerate((
            "select2 east east", "select2 northwest north southeast", "select2 hold"))))
        replay_moves("unit-sales", None, dict(enumerate((
            "select2 sell", "select2", *(["select2 sell"] * 7), "select3 sell", ""))))
        replay_moves("transport", b"main", {i: "select2 east" for i in (0, 1, 2, 3, 4, 5, 7, 8, 9, 10, 11)})
        replay_moves("transport", b"extra", dict(enumerate((
            *(["select2 east"] * 5), "select2 select3 east", "select2 east", "select2 sell"))))
        replay_moves("transport", b"nested", {0: "select2 east hold", 1: "select2 east"})
        replay_moves("transport", b"unload", {0: "select2 east"})
        replay_moves("contested-carriers", b"stacks", {
            **{i: "select2 fire3" for i in (0, 1, 2, 3, 8)}, **{i: "select2 east" for i in (4, 6, 7)}})
        replay_moves("contested-carriers", b"owners", {0: "select2 fire3", 1: "select2 fire3"})
        replay_moves("resources", b"main", {
            6: "select2 east unload select2", 7: "select2 east", 8: "select2 east city-sale",
            9: "select2 east city-sale", 10: "select2 east", 11: "select2 east city-sale"})
        replay_moves("resources", b"extra", {
            0: "select2 east factory select2", 1: "select2 east load select2",
            2: "select2 east load select2", 3: "select2 east load select2", 4: "select2 east city-sale"})

        # Reproduce the recorded wreck outcomes with a deterministic DOS random state.
        for channel, offset, rolls in ((b"main", 12, [175]), (b"cap", 1, [150, 50]),
                                       (b"blast", 1, [25]),
                                       (b"extra", 5, [150, 125, 75, 175, 75, 50, 150, 175])):
            scripts = {}
            for i, reward in enumerate(rolls, offset):
                seed = next(n for n in range(10000)
                            if 25 * (1 + (((n * 214013 + 2531011) >> 16) & 32767) // (32767 // 7)) == reward)
                scripts[i] = f"select2 seed{seed} east"
            replay_moves("resources", channel, scripts)

        replay_moves("structure-battles", b"sites", dict(enumerate((
            "select2 east load5 load5", "select2 east unload5", "select2 east load5",
            "select2 east load5", "select2 east", "select2 east factory", *(["select2 east"] * 3)))))
        replay_moves("special-combat", b"main", {
            7: "select2 east", 8: "select2 east", 12: "select2 decline east inspect",
            13: "select2 decline east inspect", 15: "select2 decline east"})
        replay_moves("special-combat", b"extra", {
            0: "select2 fire3", 1: "select2 fire1", 5: "select2 fire3", 7: "select2 east", 8: "select2 east"})
        replay_moves("special-combat", b"terrain", {0: "select2 fire2", 1: "select2 fire4", 2: "select2 fire2"})
        replay_moves("special-combat", b"direct", {0: "select2 fire3", 1: "select2 fire3"})
