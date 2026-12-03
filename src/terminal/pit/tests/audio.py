"""Check PTERM 4.17 sound selections against original serial recordings."""
from binascii import crc_hqx
from pathlib import Path
import subprocess
import sys
import tempfile

from replay import write_capture


def enable_effects(serial):
    # Reuse the original conversation with only the player preference changed.
    data = bytearray(serial.read_bytes())
    wire = data[1::2]
    start = wire.index(b"\x18\x25\x01") + 3
    assert data[2*(start-3):2*(start+293+3):2] == b"H" * (293 + 6)
    wire[start + 0xd2] = 1
    crc = 0xffff
    for byte in wire[start:start + 293]:
        crc = crc_hqx(b"\x00", crc) ^ (byte if byte < 128 else 0xff00 | byte)
    wire[start + 293:start + 295] = (crc ^ 0xffff).to_bytes(2, "little")
    data[1::2] = wire
    serial.write_bytes(data)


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
        # These original captures have effects disabled. Enable the profile
        # bit to exercise the same local sound branches without changing traffic.
        ("display-arena-defeat", True, (
            (1576, 65, 1), (2166, 52, 0), (2203, 13, 0), (2212, 18, 0), (2261, 63, 1), (2261, 64, 1))),
        ("bbs-handoff-arena-save", True, ((1576, 65, 1), (1980, 52, 0), (2093, 63, 1), (2093, 64, 1))),
        ("display-magic-shop", True, ((1576, 65, 1), (1892, 62, 1), (2393, 63, 1), (2393, 64, 1))),
        ("display-tavern-salesman", True, (
            (1576, 65, 1), (1962, 61, 1), (1962, 32, 1), (1992, 63, 1), (1992, 64, 1))),
        ("equipment-shop-native-projectiles", True, (
            (1576, 65, 1), (1973, 59, 1), (2052, 63, 1), (2052, 64, 1))),
        ("equipment-shop-native-hands", True, (
            (1576, 65, 1), (1650, 58, 1), (1669, 58, 1),
            (1679, 56, 1), (1679, 57, 1), (1679, 26, 1), (1679, 20, 1), (1679, 28, 1),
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
            output = subprocess.check_output([executable, str(serial), "--sounds"], text=True)
            sounds = tuple(tuple(map(int, line.split())) for line in output.splitlines())
            if capture == "display-gambling-effects-timing":
                # Individual card stamps already have a display pacing check.
                sounds = tuple(event for event in sounds if event[1] != 49)
            if capture == "multiline-combat-node1":
                sounds = tuple(event for event in sounds if event[0] <= 2579 or event[0] >= 5425)
            assert sounds == expected, (capture, expected, sounds)


if __name__ == "__main__":
    main(sys.argv[1])
