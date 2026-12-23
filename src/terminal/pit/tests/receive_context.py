"""Replay alternate PTERM input branches against complete door conversations."""
from pathlib import Path
import subprocess
import sys
import tempfile

from packets import ACK, YES, Door, entry, gameplay, packet
from replay import write_capture


def wire(side, data):
    return b"".join(side + bytes([value]) for value in data)


def record(value):
    # Independent wire-415 frame for a single 7-bit value.
    return bytes((0x18, 1, 0, value, value ^ 0x0f, 0x1e, 4))


def answer(value):
    return wire(b"H", record(value)) + wire(b"C", b"\x06\x06")


def event(selector):
    return wire(b"H", b"\x05") + answer(6) + answer(selector)


def local_key(key):
    return wire(b"C", b"\x05" + record(key)) + wire(b"H", b"\x06\x06")


def check(executable, capture, changes, directory):
    serial = directory / "input.bin"
    write_capture(Path(__file__).with_name(capture + ".jsonl"), serial)
    stream = serial.read_bytes()
    for before, after in changes:
        assert before in stream, (capture, before)
        stream = stream.replace(before, after, 1)
    serial.write_bytes(stream)
    subprocess.run([executable, serial], check=True)


def replay_packets(executable, directory, start, pairs):
    serial = directory / "packet.bin"
    stream = b"".join(wire(b"H", h) + wire(b"C", c) for h, c in pairs)
    serial.write_bytes(start + stream)
    subprocess.run([executable, serial], check=True)


def check_packets(executable, directory, start):
    def run(pairs):
        replay_packets(executable, directory, start, pairs)

    game = list(Door().convert(gameplay("bbs-handoff-village-exit")))
    startup, login, ack, village, quit_key, quit_ack, prompt = game
    # A lost final activation ACK causes a legacy Y retransmission.
    run([(YES, ACK), (YES, ACK), *game])

    # Reject bad sequence, escaping, CRC and entry boundaries before any
    # record is visible. Each following startup must still begin at zero.
    bad_crc = bytearray(startup[0])
    bad_crc[5] ^= 1
    for bad in (packet(1, entry(b"x")), packet(2, entry(b"x")), packet(0, b""),
                b"\x18\x00\x10\x25\x00\x04", bad_crc, packet(0, entry(b"x") + b"\x01"),
                packet(0, entry(b"x") + b"\x02\x00a"), packet(0, entry(b"x" * 513))):
        run([(bad, b"\x15\x15"), *game])

    # No aggregate limit. A new start supersedes a partial packet, and
    # unframed music may occur between typed records in the same packet.
    music = entry(b"\x1b[M" + b"A" * 508 + b"\x0e", raw=True)
    large = packet(0, music * 64)
    run([(b"\x18\x00\x10\x25" + large, b"\x06\x06"),
         *Door(1).convert(gameplay("bbs-handoff-village-exit"))])

    # Retry while waiting for a key and again while waiting for its ACK.
    # A key NAK still repeats just the terminal frame without another ENQ.
    run([startup, startup, login, startup, (b"\x15\x15", login[1][1:]), ack,
         (packet(1, b"\x00"), b"\x19\x19"), village, quit_key, village, quit_ack, prompt])

    # A timeout supplies Y instead of the crossing N. Split the announcement
    # at the ENQ and repeat its second packet before the next typed read.
    door = Door(1)
    enq = door.send(entry(b"\x05", raw=True))
    fallback = door.send(entry(b"y"))
    run([startup, (b"", b"\x05" + record(ord("n"))), enq, fallback, fallback,
         village, quit_key, quit_ack, prompt])


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temporary:
        tmp = Path(temporary)
        # Interleave unrelated selectors before the alias-ready event. Ordinary
        # waits consume no challenge payload. Two aliases exercise both results.
        check(sys.argv[1], "new-player-probe-duplicate", [
            (event(15), event(19) + event(20) + event(10) + event(14) + event(15)),
        ], tmp)
        # PTERM tests only for N after the version; the following login is intact.
        version = wire(b"C", bytes.fromhex("1802009f01016304")) + wire(b"H", b"\x06\x06")
        check(sys.argv[1], "new-player-probe-duplicate", [
            (version + answer(ord("Y")), version + answer(ord("?"))),
        ], tmp)
        original = (tmp / "input.bin").read_bytes()
        # Only an uppercase X in the second slot opts into negotiation.
        yes, no = answer(ord("Y")), answer(ord("N"))
        offer = wire(b"C", bytes.fromhex("180200a501015904"))
        negotiate = answer(ord("X")) + offer
        ack = wire(b"H", b"\x06\x06")
        for exchange in (answer(ord("x")) + version, no + version,
                         negotiate + ack + no + version):
            check(sys.argv[1], "new-player-probe-duplicate", [
                (yes + version, exchange),
            ], tmp)
        dismissal = wire(b"C", b"\x05" + record(ord(" "))) + wire(b"H", b"\x06\x06")
        opening = original[:original.index(yes)]
        check_packets(sys.argv[1], tmp, opening + yes + negotiate + ack + yes)
        # Reuse the DOS records and inputs, with one ACK per 421 packet.
        # Exercise both grouped output and splits inside alias events.
        for split in (False, True):
            retry = wire(b"H", b"\x15\x15") + offer if split else b""
            start = opening + yes + negotiate + retry + ack + yes
            for capture in ("new-player-probe-duplicate", "arena", "multiline-combat-node1"):
                game = Door().convert(gameplay(capture), split)
                replay_packets(sys.argv[1], tmp, start, game)
        # Initial and final status rejections wait for dismissal before ANSI.
        for prefix in (opening, opening + yes + yes + version,
                       opening + yes + negotiate + ack + no + version):
            serial = tmp / "reject.bin"
            serial.write_bytes(prefix + no + event(10) + dismissal + wire(b"H", b"BBS>"))
            subprocess.run([sys.argv[1], serial], check=True)
        quit_key = wire(b"C", b"\x05" + record(ord("x")))
        check(sys.argv[1], "new-player-probe-duplicate", [
            (quit_key, event(8) + wire(b"H", b"x\x1b[Z") + quit_key),
        ], tmp)

        # Both empty-category notices accept a dismissal outside the slot keys.
        check(sys.argv[1], "bbs-handoff-village-exit", [
            (quit_key, b"".join(local_key(k) for k in b"mi6 s6\rq") + quit_key),
        ], tmp)
        # A raw ESC or frame-start byte at the challenge number editor is
        # filtered by the field. Either prefix must leave the following digit.
        number = wire(b"C", b"2\r")
        check(sys.argv[1], "multiline-chat-challenge-gates-node1", [
            (number, wire(b"H", b"\x1b\x182") + wire(b"C", b"\r")),
        ], tmp)
        check(sys.argv[1], "multiline-challenge-control-node1", [
            (event(19), event(13) + event(15) + event(19) + answer(ord("?")) + event(19) + answer(ord("R")) + event(19)),
        ], tmp)

        # On defeat the battle has already ended. At an accepted mercy
        # prompt, DOS and current PIT still settle an interrupted fight.
        dismissal = local_key(13)
        prompt = wire(b"H", b"\x1b[0mBBS>")
        for capture, decision in (("display-arena-defeat", b""),
                                  ("arena-exit-native-mercy", answer(1))):
            serial = tmp / "combat-exit.bin"
            write_capture(Path(__file__).with_name(capture + ".jsonl"), serial)
            before, _, _ = serial.read_bytes().rpartition(dismissal)
            assert before
            dos_version = wire(b"H", bytes.fromhex("180200a101015d04"))
            native_version = wire(b"H", bytes.fromhex("180200a201015e04"))
            assert dos_version in before
            native = before.replace(dos_version, native_version, 1)
            for prefix, ending in ((before, decision), (native, decision), (native, b"")):
                serial.write_bytes(prefix + event(6) + ending + prompt)
                subprocess.run([sys.argv[1], serial], check=True)
