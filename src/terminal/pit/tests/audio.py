"""Check PTERM 4.17 sound selections against original serial recordings."""
from binascii import crc_hqx
from pathlib import Path
import subprocess
import sys
import tempfile

from replay import write_capture


def enable_effects(serial, *, blind=False):
    # Replay the same exchange with effects enabled, optionally while blind.
    data = bytearray(serial.read_bytes())
    wire = data[1::2]
    start = wire.index(b"\x18\x25\x01") + 3
    assert data[2*(start-3):2*(start+293+3):2] == b"H" * (293 + 6)
    wire[start + 0xd2] = 1
    if blind:
        wire[start + 0x7d] = 1
    crc = 0xffff
    for byte in wire[start:start + 293]:
        crc = crc_hqx(b"\x00", crc) ^ (byte if byte < 128 else 0xff00 | byte)
    wire[start + 293:start + 295] = (crc ^ 0xffff).to_bytes(2, "little")
    data[1::2] = wire
    serial.write_bytes(data)


def sounds(executable, serial, allow_eof=False):
    args = [executable, str(serial), "--sounds"]
    if allow_eof:
        args.append("--allow-eof")
    output = subprocess.check_output(args, text=True)
    return tuple(tuple(map(int, line.split())) for line in output.splitlines())


def check_empty_aimed_spell(executable, root, serial):
    write_capture(root / "arena-magic-aimed.jsonl", serial)
    enable_effects(serial)
    # At the aimed spell prompt, shoot north into empty space instead of
    # east toward the Thief. Stop at the ACK of that key, before the door's
    # damage record from the original hit. #GE_10 frames for '6' and '8'.
    data = bytearray(serial.read_bytes()[:2*2267])
    assert data[-20:][1::2] == bytes.fromhex("05 18 01 00 36 39 1e 04 06 06")
    data[-11:-7:2] = b"87"
    serial.write_bytes(data)
    events = sounds(executable, serial, allow_eof=True)
    assert [event for event in events if event[0] == 2267 and not event[2]] == [(2267, 13, 0)], events


def check_duel_variants(executable, root, serial):
    write_capture(root / "multiline-combat-node2.jsonl", serial)
    original = serial.read_bytes()
    enable_effects(serial, blind=True)
    events = sounds(executable, serial)
    # Blindness suppresses the opponent's swing while the two hits and the
    # ranged firing cue are still audible.
    assert [event for event in events if event[0] in (2714, 4363)] == [
        (2714, 13, 0), (2714, 18, 0), (4363, 18, 0)], events

    # End at the ACK of the substituted packet. The rest of the capture
    # assumes the recorded position change or hit.
    for boundary, original_frame, replacement, expected in (
        # #MEM_10, send the opponent's current tile (10, 45).
        (2578, "18 02 00 09 2e de eb 04 06 06", "18 02 00 0a 2d dd e8 04 06 06", []),
        # #MEF_10, change the result from hit to miss.
        (2714, "18 04 00 01 36 09 47 dc 17 04 06 06", "18 04 00 00 36 09 47 ed 24 04 06 06",
         [(2714, 13, 0)]),
    ):
        data = bytearray(original[:2*boundary])
        frame = bytes.fromhex(original_frame)
        tail = slice(-2*len(frame) + 1, None, 2)
        assert data[tail] == frame
        data[tail] = bytes.fromhex(replacement)
        serial.write_bytes(data)
        events = sounds(executable, serial, allow_eof=True)
        assert [event for event in events if event[0] == boundary and not event[2]] == expected, events


def main(executable):
    # Offsets count both directions. PTERM calls WELCOME at 0x27419 after
    # the Fast Login ACK. The closing routine calls EXIT01 then EXIT02 at
    # 0x8a23 and 0x8a2f after its gauge and before returning to the BBS.
    cases = (
        ("display-gambling-effects-timing", False, (
            (1576, 65, 1), (1828, 48, 1), (1828, 48, 1), (2011, 63, 1), (2011, 64, 1))),
        ("display-gambling-draw-sequence", False, ()),
        ("display-registration-local-fields", False, ((1643, 65, 1), (1707, 63, 1), (1707, 64, 1))),
        # Duel setup, the first peer and local moves, then the final exit.
        ("multiline-combat-node1", False, (
            (1585, 65, 1), (2334, 52, 0), (2560, 35, 0), (2579, 35, 0), (5425, 63, 1), (5425, 64, 1))),
        # Incoming #MEF_10 and #MEA_10, before the respective #EAD_10.
        ("multiline-combat-node2", False, (
            (2714, 13, 0), (2714, 18, 0), (4363, 40, 0), (4363, 18, 0))),
        # Incoming #EMM_10 hits and applies paralysis although damage is zero.
        ("multiline-magic-aimed-trace-node2", True, (
            (2907, 13, 0), (2907, 18, 0))),
        # These original captures have effects disabled. Enable the profile
        # bit to exercise the same local sound branches without changing traffic.
        ("display-arena-defeat", True, (
            (1576, 65, 1), (2166, 52, 0), (2203, 13, 0), (2212, 18, 0), (2261, 63, 1), (2261, 64, 1))),
        ("bbs-handoff-arena-save", True, ((1576, 65, 1), (1980, 52, 0), (2093, 63, 1), (2093, 64, 1))),
        ("display-magic-shop", True, ((1576, 65, 1), (1892, 62, 1), (2393, 63, 1), (2393, 64, 1))),
        ("arena-magic-aimed", True, (
            (1576, 65, 1), (1965, 52, 0), (2044, 35, 0), (2053, 13, 0), (2062, 18, 0),
            (2267, 13, 0), (2267, 18, 0), (2610, 18, 0), (2649, 63, 1), (2649, 64, 1))),
        ("arena-ranged-native-adjacent", True, (
            (1576, 65, 1), (2166, 52, 0), (2270, 63, 1), (2270, 64, 1))),
        ("arena-timed-status-blocked", True, (
            (1576, 65, 1), (2166, 52, 0), (2261, 63, 1), (2261, 64, 1))),
        ("display-tavern-salesman", True, (
            (1576, 65, 1), (1972, 61, 1), (1972, 32, 1), (1992, 63, 1), (1992, 64, 1))),
        ("equipment-shop-native-projectiles", True, (
            (1576, 65, 1), (1983, 59, 1), (2052, 63, 1), (2052, 64, 1))),
        ("equipment-shop-native-sell", True, (
            (1576, 65, 1), (1650, 58, 1), (1727, 60, 1), (1737, 58, 1),
            (1923, 58, 1), (2090, 58, 1), (2257, 58, 1), (2434, 63, 1), (2434, 64, 1))),
        ("equipment-shop-native-hands", True, (
            (1576, 65, 1), (1650, 58, 1),
            (1689, 56, 1), (1689, 57, 1), (1689, 26, 1), (1689, 20, 1), (1689, 28, 1),
            (1689, 63, 1), (1689, 64, 1))),
        ("arena-level-cutoff-native-terminate-missing", True, (
            (1576, 65, 1), (2166, 52, 0), (2563, 63, 1), (2563, 64, 1))),
    )
    root = Path(__file__).resolve().parent
    with tempfile.TemporaryDirectory() as tmp:
        serial = Path(tmp) / "serial.bin"
        for capture, enable, expected in cases:
            write_capture(root / (capture + ".jsonl"), serial)
            if enable:
                enable_effects(serial)
            events = sounds(executable, serial, capture in ("arena-magic-aimed", "multiline-magic-aimed-trace-node2"))
            if capture == "display-gambling-effects-timing":
                # Individual card stamps already have a display pacing check.
                events = tuple(event for event in events if event[1] != 49)
            if capture == "multiline-combat-node1":
                events = tuple(event for event in events if event[0] <= 2579 or event[0] >= 5425)
            if capture == "multiline-combat-node2":
                events = tuple(event for event in events if 2714 <= event[0] <= 2754 or 4363 <= event[0] <= 4403)
            if capture == "multiline-magic-aimed-trace-node2":
                events = tuple(event for event in events if 2907 <= event[0] <= 2957)
            assert events == expected, (capture, expected, events)
        check_empty_aimed_spell(executable, root, serial)
        check_duel_variants(executable, root, serial)


if __name__ == "__main__":
    main(sys.argv[1])
