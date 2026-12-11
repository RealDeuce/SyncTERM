"""Compare PTERM 4.17 screenshots at their recorded serial input boundary."""
import csv
import hashlib
import itertools
from pathlib import Path
import subprocess
import sys
import tempfile

from audio import enable_effects
from replay import write_capture


# These wire captures end at an input wait or a transport disconnect.
INTERRUPTED = {"arena-melee", "arena-mercy", "blackjack-refusal", "carrier-loss", "page-node1", "page-node2",
               "arena-projectile-style-1", "arena-projectile-beam-diagonal", "arena-magic-aimed",
               "audio-arena-defeat-entrance", "arena-enemy-salvo-defeat", "arena-enemy-retreat-notice",
               "multiline-magic-aimed-trace-node2"}


# First local second change, indexed by the last acknowledged byte at the
# idle poll that drew "29 Mins" in the original DOS .trace. The JSONL relay
# clock and BIOS clock have independent origins.
FIRST_TICK_AFTER = {
    "arena-defeat": 1566, "arena-melee": 1566, "arena-victory": 1566,
    "gambling": 1566, "hangup-penalty": 1566, "magic-shop": 1566,
    "arena-forfeit": 1603, "arena-mercy": 1603, "arena-ranged": 1603, "arena-save": 1603,
    "carrier-loss": 1630, "tavern-rankings": 1630,
}


def presentations(executable, directory, serial, boundary, no_audio=False):
    output = directory / "frames.ega"
    args = [executable, str(serial), boundary, str(output), str(serial.with_suffix(".clock"))]
    if serial.stem in INTERRUPTED:
        args.append("--allow-eof")
    if no_audio:
        args.append("--no-audio")
    events = subprocess.check_output(args, text=True).splitlines()
    return events, output.read_bytes()


def roulette_background(frame, reference, x, y):
    # Original BALL_M.PCC and BALL_I.PCC. A dot preserves the wheel pixel.
    sprite = ("..00000000..", ".00fffff800.", "00ff77778800",
              "00ff77778800", ".00f8888800.", "..00000000..")
    restored = bytearray(frame)
    for row, cells in enumerate(sprite):
        for col, ink in enumerate(cells):
            at = (y + row) * 640 + x + col
            background = reference[at]
            if frame[at] != (background if ink == "." else int(ink, 16)):
                return None
            restored[at] = background
    return restored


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
            if name == "gambling-roulette-first-pocket-update":
                # DOS captured the number between restoring and stamping the
                # ball. Verify the concurrent sprite, then compare all 128000
                # underlying pixels to DOS, using the verified first ball frame
                # for the 12x6 patch where its wheel is unobstructed.
                previous = memoryview(pixels)[(first-1)*size:first*size]
                frame = roulette_background(frame, previous, 369, 22)
                if frame is None:
                    continue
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


def check_blackjack_refusals(executable, root, directory):
    # The recorded player wagers 11. Keep the same deal and ACKs, with an
    # ace face up and just enough cash to take or decline insurance.
    serial = directory / "blackjack-refusal.bin"
    write_capture(root / "display-gambling-draw-sequence.jsonl", serial, timed=True)
    original = serial.read_bytes()
    assert original[2*1477+1:2*1487:2] == bytes.fromhex("18040010270000c92c04")
    assert original[2*1691+1:2*1707:2] == bytes.fromhex("180a000f001c00020016000500de9704")
    for cash, actions, expected in (
        ("1804000b000000c5a704", "d", "898a6c52c0b5af7ffabdb2bd5fd93c3fbce2757dd763ac788c7e73c00e30930a"),
        ("1804000b000000c5a704", "i", "361ccfb91ec918ff9eca8b0b8940195dd17948fa78a3b2c0861e2f31d14b3c9e"),
        ("180400100000004c7804", "id", "eac6eeb2d844867b4b53e181445b06b0b7578e84eb490f9ce968f2cde108c173"),
    ):
        end = 1709 + 10 * len(actions)
        data = bytearray(original[:2*end])
        data[2*1477+1:2*1487:2] = bytes.fromhex(cash)
        data[2*1691+1:2*1707:2] = bytes.fromhex("180a000d001c00020016000500781804")
        for i, key in enumerate(actions):
            start = 1709 + 10 * i
            packet = "0518010069661e040606" if key == "i" else "05180100646b1e040606"
            data[2*start+1:2*(start+10):2] = bytes.fromhex(packet)
        serial.write_bytes(data)
        check([(serial.stem, actions, str(end), expected, "6,63,157,72")],
              *presentations(executable, directory, serial, str(end)))


def check_arena_entrance_sound(executable, root, directory):
    # PTERM 4.17 calls sample 52 at 0x1503c after #PP_10 and before
    # reading the first position. Check both fresh and resumed battles.
    for capture, modifiers, setup_end in (
        ("arena-victory", "2348", "2408"),
        ("audio-arena-defeat", "2166", "2217"),
    ):
        serial = directory / (capture + "-entrance.bin")
        write_capture(root / (capture + ".jsonl"), serial, timed=True)
        for boundary, count in ((modifiers, 1), (setup_end, 0)):
            events, _ = presentations(executable, directory, serial, boundary)
            assert events.count("sound 52") == count, (capture, boundary, events)
            if count:
                assert "page 1 0" in events[:events.index("sound 52")], (capture, boundary, events)


def check_lobby_slides(executable, root, directory):
    # Add a second recorded Space exchange to the multiplayer lobby session.
    # Each toggle operates locally, before the next door poll.
    serial = directory / "lobby.bin"
    write_capture(root / "multiline-checkpoints-gambling.jsonl", serial, timed=True)
    wire = serial.read_bytes()
    toggle = wire[2*1658:2*1668]
    assert toggle[1::2] == bytes.fromhex("05 18 01 00 20 2f 1e 04 06 06")
    serial.write_bytes(wire[:2*1668] + toggle + wire[2*1668:])
    clock = serial.with_suffix(".clock")
    stamps = clock.read_bytes()
    clock.write_bytes(stamps[:8*1668] + stamps[8*1667:8*1668] * 10 + stamps[8*1668:])
    # Independent original GAMBLE1/2.PCC hashes for the complete top 101 rows.
    pictures = []
    for boundary, strip in (("1668", 80), ("1678", 160)):
        events, pixels = presentations(executable, directory, serial, boundary)
        pages = [e for e in events if e.startswith("page ")]
        indices = [i for i, e in enumerate(pages) if e in ("page 3 14", "page 0 14")]
        assert [pages[i] for i in indices] == ["page 3 14", "page 0 14"] * (640 // strip)
        frames = [pixels[i*128000:i*128000 + 640*101] for i in indices]
        pictures.append(frames)
    # The outgoing image includes the restored style-4 border of option 9
    # at (0, 91)..(639, 100). PTERM rotates that image into the backing page.
    a, b = pictures[0][0], pictures[0][-1]
    marked_b = pictures[1][0]
    for picture, digest in ((a, "268faae97c2213384a47edd92e23e3cb3ab1a0722d043124d67e32c16c5eb02a"),
                            (b, "b9d1e4ad9729e7ef9600f0863ac0d467d90950da94e3ab00dd3a254339dd4295"),
                            (marked_b, "3bcadaffc3a256654fb1655596bb45a2d16079124b137e37a1bcb5a25e3dcbcc")):
        assert hashlib.sha256(picture).hexdigest() == digest
    for frames, step, right in ((pictures[0], 80, b), (pictures[1], -160, marked_b)):
        left = a
        for i, frame in enumerate(frames):
            cut = (0 if step > 0 else 640) + ((i + 1) // 2) * step
            expected = b"".join(left[y*640+cut:(y+1)*640] + right[y*640:y*640+cut] for y in range(101))
            assert frame == expected, (step, i)


def check_theft_timer(executable, root, directory):
    for capture in ("tavern-theft-timeout", "display-tavern-theft-key"):
        serial = directory / (capture + ".bin")
        write_capture(root / (capture + ".jsonl"), serial, timed=True)
        events, _ = presentations(executable, directory, serial, "1762")
        assert events == ["page 1 0", "page 0 0", "page 0 1500", "page 0 0"]
        events, pixels = presentations(executable, directory, serial, "1771")
        steps = events.count("page 0 50")
        if capture == "tavern-theft-timeout":
            assert steps == 30
        else:
            assert 0 < steps < 30
        for i in range(steps):
            width = 6 * (i + 1) + 2
            row = i * 128000 + 136 * 640 + 277
            assert pixels[row:row+width] == bytes([4]) * width
            assert pixels[row+width] != 4
        if capture == "display-tavern-theft-key":
            events, _ = presentations(executable, directory, serial, "1781")
            assert events == ["page 0 100", "page 0 0"]
            # Give the door the recorded Space and the client its ACK instead.
            data = bytearray(serial.read_bytes())
            assert data[2*1771+1:2*1781:2] == bytes.fromhex("05 18 01 00 20 2f 1e 04 06 06")
            data[2*1771:2*1781:2] = b"H" * 8 + b"CC"
            serial.write_bytes(data)
            events, _ = presentations(executable, directory, serial, "1781")
            assert events[-2:] == ["page 0 50", "page 0 0"]


def check_offline_arena_restore(executable, root, directory):
    serial = directory / "offline-victory.bin"
    write_capture(root / "display-challenge-offline-victory.jsonl", serial, timed=True)
    events, pixels = presentations(executable, directory, serial, "2926")
    # Return from the raw victory comment. First restore the battle, then
    # replace the arena with ARENA.PCC. Exclude the eight cursor scanlines.
    assert events[:4] == ["page 1 0", "page 0 0", "page 2 0", "page 0 0"]
    frames = [pixels[i*128000:(i+1)*128000] for i in range(4)]
    assert frames[0] == frames[1] and frames[2] == frames[3]
    assert frames[0][64640:] == frames[2][64640:]
    assert frames[0][5120:64640] != frames[2][5120:64640]
    assert hashlib.sha256(frames[2][5120:64640]).hexdigest() == "c4974e3c186e4e402158679212b501bea422a0345163335c96f443381bf4c8aa"


def check_signup_tune(executable, root, directory):
    serial = directory / "signup.bin"
    write_capture(root / "mouse-registration.jsonl", serial, timed=True)
    events, pixels = presentations(executable, directory, serial, "1143")
    # DOS track 01 has seven normal-articulation eighth notes at tempo 120.
    # Each uses five BIOS ticks for sound and one for the rest.
    hold = events.index("page 0 2307")
    frame = pixels[hold*128000:(hold+1)*128000]
    assert frame[8*640:188*640] == bytes(180*640)
    assert events[hold+1:hold+3] == ["page 1 0", "page 0 0"]


def check_instruction_flips(executable, root, directory):
    serial = directory / "book.bin"
    write_capture(root / "display-battle-log-instructions.jsonl", serial, timed=True)
    for boundary, sequence in (("2703", ["page 1 0", "page 0 0"]),
                               ("2733", ["page 3 0", "page 0 0"]),
                               ("2743", ["page 2 0", "page 0 0"])):
        events, pixels = presentations(executable, directory, serial, boundary)
        first = events.index(sequence[0])
        assert events[first:first+2] == sequence
        before, after = (pixels[i*128000:(i+1)*128000] for i in (first, first+1))
        if boundary == "2703":
            # Only page zero greys Previous on the first Arena chapter page.
            for y in range(153, 164):
                area = slice(y*640+235, y*640+405)
                assert after[area] == bytes([7]) * 170
            assert before[153*640+236] != 7
        else:
            assert before == after


def check_promotion(executable, root, directory):
    serial = directory / "promotion.bin"
    write_capture(root / "arena-level-cutoff-native-terminate-missing.jsonl", serial, timed=True)
    events, pixels = presentations(executable, directory, serial, "2543")
    assert events[:3] == ["page 2 2000", "page 1 0", "page 0 0"], events
    # Scene 91 at PTERM 295e9. The full first picture and second picture
    # interior are EGA indices from the original PITWIN1/2.PCC artwork.
    check([("promotion", "PITWIN1", "2543", "4feab0a8a9187eda0daa3bf04627761d64228afc95dd22b9b9ad108ff7ec2750",
            "10,5,629,162", "2"),
           ("promotion", "PITWIN2", "2543", "d8a8874c5c94acb6114ff281985c08a7906b50bddd66b19df5e045a69b9bb7ac",
            "210,45,370,105", "1")], events, pixels)


def check_closing_sound(executable, root, directory):
    # PTERM's closing routine fills the gauge before it plays either voice.
    for capture, cues in (("gambling-effects-timing", ["sound 63", "sound 64"]),
                          ("gambling-draw-sequence", [])):
        serial = directory / (capture + ".bin")
        events, _ = presentations(executable, directory, serial, "2011")
        events = [event for event in events if not event.endswith(" 0")]
        assert events == ["page 0 100"] + ["page 0 50"] * 31 + cues, (capture, events)
        events, _ = presentations(executable, directory, serial, "2011", no_audio=True)
        assert [e for e in events if not e.endswith(" 0")] == ["page 0 100"] + ["page 0 50"] * 31 + ["page 0 1000"]

    for capture, boundary, before in (
        ("equipment-shop-native-hands", "1689", [56, 57, 26, 20, 28]),
        ("tavern-probe-alley", "1777", []),
        ("arena-level-cutoff-native-terminate-missing", "2563", []),
    ):
        serial = directory / (capture + "-closing.bin")
        write_capture(root / (capture + ".jsonl"), serial, timed=True)
        enable_effects(serial)
        events, _ = presentations(executable, directory, serial, boundary)
        events = [event for event in events if not event.endswith(" 0")]
        page = 0 if boundary == "2563" else 1
        assert events == [f"page {page} 100"] + [f"sound {cue}" for cue in before] + ["page 0 50"] * 31 + [
            "sound 63", "sound 64"], (capture, events)


def check_roulette_motion(executable, directory):
    serial = directory / "gambling-draw-sequence.bin"
    events, pixels = presentations(executable, directory, serial, "1981")
    holds = [int(event.split()[2]) for event in events if event.startswith("page ")]
    moving = [i for i, hold in enumerate(holds) if hold]
    # The original 0b spin covers 11 pockets in 616 ms.
    assert len(moving) == 37 and sum(holds) == 616, holds
    assert all(holds[i] in (16, 17) for i in moving[:-1]), holds
    assert moving == list(range(moving[0], moving[0] + 37)), "extra presentation during spin"
    def frame(i):
        return memoryview(pixels)[i*128000:(i+1)*128000]
    # The first ball is at (310,5). At the next refresh it is still on
    # the segment to (337,9). Each vacated area must equal the bare wheel.
    first, second, third = (frame(i) for i in moving[:3])
    bare = roulette_background(first, third, 310, 5)
    assert bare is not None
    assert roulette_background(second, bare, 334, 9) == bare
    assert roulette_background(third, bare, 353, 14) == bare
    # Sample the 38-entry wheel's counter at every refresh. The 11 changes
    # must land on the refresh nearest each original 56 ms pocket boundary.
    def counter(i):
        return b"".join(frame(i)[y*640+407:y*640+430] for y in range(46, 56))
    parked = moving[-1] + 1
    counters = [counter(i) for i in [*moving, parked]]
    changes = [i for i in range(1, len(counters)) if counters[i] != counters[i-1]]
    assert changes == [round(i * 0.056 * 60) for i in range(1, 12)], changes


def check_projectile_motion(executable, root, directory):
    with (root / "projectile-tiles.tsv").open() as manifest:
        tiles = list(csv.DictReader(manifest, delimiter="\t"))
    for recording, reference in (("style-1", "pixel-spin"), ("beam-diagonal", "pixel-beam")):
        serial = directory / ("arena-projectile-" + recording + ".bin")
        write_capture(root / (serial.stem + ".jsonl"), serial, timed=True)
        events, pixels = presentations(executable, directory, serial, "2223")
        holds = [int(event.split()[2]) for event in events if event.startswith("page ")]
        frames = [memoryview(pixels)[i*128000:(i+1)*128000] for i in range(len(holds))]
        assert holds[0] == 0 and 1 <= holds[1] <= 55 and holds[2:4] == [55, 55], holds[:4]
        flight = frames[4:]
        # Both original controls contain 12 BIOS-tick waits. The spinning
        # object spans 12 tiles. The beam grows six half-tiles and erases six.
        assert abs(sum(holds[4:]) - 12 * 54.9254) <= 1, holds
        assert all(h in (16, 17) for h in holds[4:12]), holds[4:12]
        starts = list(itertools.accumulate(holds[4:], initial=0))
        for step, row in enumerate(r for r in tiles if r["capture"] == reference):
            due = round(round(step * 0.0549254 * 60) * 1000 / 60)
            frame = flight[-1] if row["operation"] == "restore-target" else flight[starts.index(due)]
            x, y = int(row["x"]), int(row["y"])
            tile = b"".join(frame[t*640+x:t*640+x+20] for t in range(y, y+10))
            assert hashlib.sha256(tile).hexdigest() == row["after_tile_sha256"], (reference, step)
        assert flight[-1][:64000] == frames[0][:64000], reference
        if recording == "style-1":
            # Original RNG00 AND/OR planes over the two captured floor tiles,
            # at horizontal offsets 0, 7 and 13. Overlapping moves leave no trail.
            for frame, expected in zip(flight, (
                "b8e3d92d95217af63f6f9071623146ae83489bd995aed5da7183c6ee601c9888",
                "ca5d897ce1cc571d0a899b4e95f3435d02b8d8e696eb8cfecdaeba33cf0f4041",
                "98af2217eaf1bb6a42699929815398958cf4ba53895e8461878375f2f1a582f8",
            )):
                pixels = b"".join(frame[y*640+120:y*640+160] for y in range(50, 60))
                assert hashlib.sha256(pixels).hexdigest() == expected
            events, pixels = presentations(executable, directory, serial, "2253")
            impact = [int(event.split()[2]) for event in events if event.startswith("page ")]
            assert len(impact) == 9 and 1 <= impact[0] <= 55 and impact[-1] == 0, impact
            assert all(h in (54, 55) for h in impact[1:8]), impact
            restored = memoryview(pixels)[-128000:]
            assert restored[:64000] == frames[0][:64000]
        else:
            assert flight[1][:64000] != flight[0][:64000], "beam tip did not advance"


def check_ranged_bursts(executable, root, directory):
    # See the original PTERM typed traces and routines 0x108e4 and 0x0fd1a.
    # The player's first shot misses. The opponent finishes all three shots
    # even though the first hit is lethal. Every shot uses FIRE03 and a Sling.
    for capture, offsets, shooter, first_missile, ticks in (
        ("arena-ranged-native-burst", (2223, 2253, 2313), 180, 220, 3),
        ("arena-enemy-salvo-defeat", (2203, 2242, 2281), 300, 260, 5),
    ):
        serial = directory / (capture + ".bin")
        write_capture(root / (capture + ".jsonl"), serial, timed=True)
        enable_effects(serial)
        for shot, offset in enumerate(offsets):
            events, pixels = presentations(executable, directory, serial, str(offset))
            timed = [event for event in events if not event.endswith(" 0")]
            assert len(timed) >= 5 and timed[0] == "sound 13", (capture, offset, events)
            assert all(event.startswith("page 1 ") for event in timed[1:]), (capture, offset, events)
            holds = [int(event.split()[2]) for event in timed[1:]]
            assert 1 <= holds[0] <= 55 and holds[1:3] == [55, 55], (capture, offset, holds)
            assert abs(sum(holds[3:]) - ticks * 54.9254) <= 1, (capture, offset, holds)

            pages = [int(event.split()[2]) for event in events if event.startswith("page ")]
            active = [i for i, hold in enumerate(pages) if hold]
            restored = active[-1] + 1
            assert restored < len(pages) and pages[restored] == 0, (capture, offset, pages)

            def tile(frame, x):
                start = frame * 128000
                return b"".join(pixels[start + 640*y + x:start + 640*y + x + 20] for y in range(70, 80))

            if capture == "arena-enemy-salvo-defeat":
                # PTERM 0xfe99 refreshes the player bar inside the shot loop.
                # At 1/150 HP it has two yellow rows. At zero only the baseline remains.
                rows = 2 if shot == 0 else 1
                frame = memoryview(pixels)[active[0]*128000:(active[0]+1)*128000]
                bar = b"".join(frame[y*640+313:y*640+319] for y in range(106, 144))
                assert bar == bytes(6 * (38 - rows)) + bytes([14]) * (6 * rows), (capture, shot)

            standing = tile(restored, shooter)
            assert any(tile(frame, shooter) != standing for frame in active[:3]), (capture, offset)
            assert tile(active[3], shooter) == standing, (capture, offset)
            assert tile(active[3], first_missile) != tile(restored, first_missile), (capture, offset)


def check_spell_hits(executable, root, directory):
    # PTERM's "YOU HIT doing %d pts. of damage." in the centered CHG9.FNT
    # player field, EGA colour 4 with a one-pixel shadow in the same colour.
    zero = "bc37c830cc18bf827cef02b0fc135d5b18161e91042a60dd9d1b373fd971b29e"
    six = "6c78bd9a83111e60db29f115e848c83a0f57fd36367bf5c375b6f1eabab54b4f"
    firing = "02bb4f6d56e7898662ae05b49f50bf571e8a588980891b20528b7cf200d30a41"
    field = "9,175,317,184"
    for capture, checkpoints in (
        ("arena-magic-aimed", (("FIRING: Paralysis Missle...", "2267", firing),
                              ("paralysis scroll", "2307", zero), ("obsidian horn", "2640", six))),
        # The area spell rolls 45 against a Thief with 6 HP remaining.
        ("arena-victory", (("lethal ring", "2611", six),)),
    ):
        serial = directory / (capture + ".bin")
        write_capture(root / (capture + ".jsonl"), serial, timed=True)
        for name, boundary, digest in checkpoints:
            check([(capture, name, boundary, digest, field)],
                  *presentations(executable, directory, serial, boundary))

    serial = directory / "arena-magic-aimed.bin"
    original = serial.read_bytes()
    # End at the direction ACK. Shoot north into empty space, or move the
    # opponent's initial column from 62 to 60 so the eastward shot is blocked.
    for name, start, old, new, digest in (
        ("miss", 2258, "18010036391e04", "18010038371e04",
         "2dad5ea7f3ade9e3adff68f235a2a374a97e46341fee19a2214c33b250da144b"),
        ("blocked", 1965, "1802000a3ecee804", "1802000a3ccce804",
         "dd81e58887f3a6b597b3bca759c610195a9745b4a79e17c9616a351395d4a48c"),
    ):
        data = bytearray(original[:2*2267])
        packet = slice(2*start+1, 2*(start+len(bytes.fromhex(old))), 2)
        assert data[packet] == bytes.fromhex(old)
        data[packet] = bytes.fromhex(new)
        serial.write_bytes(data)
        check([(serial.stem, label, "2267", expected, field, "1")
               for label, expected in (("firing", firing), (name, digest))],
              *presentations(executable, directory, serial, "2267"))

    # PTERM's horn skips the hit notice when its damage resolves to zero.
    data = bytearray(original)
    assert data[2*2610+1:2*2614:2] == bytes.fromhex("18160006")
    data[2*2613+1:2*2638:2] = bytes(22) + bytes.fromhex("4b6004")
    serial.write_bytes(data)
    events, pixels = presentations(executable, directory, serial, "2640")
    assert events
    for start in range(0, len(pixels), 640*200):
        message = b"".join(pixels[start+y*640+9:start+y*640+317] for y in range(175, 184))
        assert hashlib.sha256(message).hexdigest() != zero, "zero-damage horn printed a hit"


def check_peer_attacks(executable, root, directory):
    # PTERM's #MEF_10, #MEA_10, and #EMM_10 handlers show the three
    # attack cells, any missile flight, and the eight hit cells before #EAD_10.
    for capture, boundary, cue, ranged in (
        ("multiline-combat-node2", "2714", 13, True),
        ("multiline-combat-node2", "4363", 40, False),
        ("multiline-magic-aimed-trace-node2", "2907", 13, True),
    ):
        serial = directory / (capture + ".bin")
        if not serial.exists():
            write_capture(root / (capture + ".jsonl"), serial, timed=True)
            enable_effects(serial)
        events, _ = presentations(executable, directory, serial, boundary)
        paced = [event for event in events if not event.endswith(" 0")]
        assert paced[0] == f"sound {cue}", (capture, boundary, events)
        hit = paced.index("sound 18")
        assert (hit > 4 if ranged else hit == 4) and len(paced) - hit - 1 == 8, (capture, boundary, events)
        assert all(event.startswith("page 1 ") for event in paced[1:hit] + paced[hit+1:]), events

    # Both duelists start at 100/100. A two-point hit changes the
    # defender's yellow bar on the final damage word. The attacker sees
    # the blue bar change only when #UMC_10 reports 98 HP (PTERM 0x23ec5).
    for node, boundary, x, ink, rows in (
        (2, "2754", 313, 14, 37),
        (1, "2745", 322, 1, 38),
        (1, "2792", 322, 1, 37),
    ):
        serial = directory / f"multiline-combat-node{node}.bin"
        write_capture(root / (serial.stem + ".jsonl"), serial, timed=True)
        _, pixels = presentations(executable, directory, serial, boundary)
        frame = memoryview(pixels)[-128000:]
        bar = b"".join(frame[y*640+x:y*640+x+6] for y in range(106, 144))
        assert bar == bytes(6 * (38 - rows)) + bytes([ink]) * (6 * rows), (node, boundary)

    # Receiving PTERM's peer-magic descriptor (#MEM_10), defense roll
    # (#MPD_30), and next local turn. Each uses the player field in CHG9.
    serial = directory / "multiline-magic-aimed-trace-node2.bin"
    for boundary, notice, digest in (
        ("2895", "Opponent uses Magic Item...",
         "598d121c4da7d9059417148debec0b6d56d6dc0ff7bb7ce347d1742f475dd03b"),
        ("2947", "YOU ARE PARALYZED!",
         "f742376d972ef108af21615e858bdb39616588becca489c24b1684dfd050bee1"),
        ("2966", "You are PARALYZED...",
         "059a902f21a308fe857f65a012c3280ff6cd6cdcfc8c52b53e9480c5a9fe45bc"),
    ):
        check([(serial.stem, notice, boundary, digest, "9,175,317,184")],
              *presentations(executable, directory, serial, boundary))


def check_notices(executable, root, directory):
    # Original fonts and text from PTERM's duplicate-alias scene (10),
    # rank rejections (0x1c49e), and challenge status dialogs (0x22b1d).
    notices = (
        # PTERM's loot and retreat summaries, the last Immortals row, and
        # the two panes after the sysop and caller each type one line.
        ("arena-loot-growth", "3030", "192,68,412,77",
         "2b20a1dcf6dbad8bd11feac035f9231c4c928cd7d93b029816101e41d51819e2"),
        ("arena-loot-growth", "3030", "192,78,412,87",
         "1b2b762d4abb987b62de30dcc93a5a512b21d90b2b12e9dd491b6858bc84bdfd"),
        ("arena-loot-growth", "3030", "192,88,412,97",
         "fc0765ebcd78855915b5aeb4a34a13da03e1b03fcc90b80636b9614f3261e9a7"),
        ("arena-loot-growth", "3030", "192,118,412,127",
         "45fb3af67807855d526d2d966db5d8b5db5eec7527cf1580e536375918a569ce"),
        ("arena-loot-growth", "2391", "192,68,412,77",
         "8add2f607c8d18eb0cb86e4a4d77c3d58866739d88d35b1b4716732d9641664f"),
        ("arena-enemy-retreat", "2245", "192,87,412,96",
         "4159ad68e2697e6986b40365101ec7e0d9b8ec0f3b83cc2373565316a1e158e5"),
        ("arena-enemy-retreat", "2245", "192,99,412,108",
         "3a53c94892cf7e780c1807ea5919df51b934e760b8b614fe298a53ce4475ec3c"),
        ("returning-login-probe-ten", "2150", "387,146,422,155",
         "a551a6c18c6753546f6c251fb0cdb008c05d0297c2cc926ee42608ab9fb92766"),
        ("returning-login-probe-ten", "2150", "556,146,603,155",
         "8e70a4a58f2fb36a486881064e9db49814516588e06ed3c264be468a4205bb51"),
        ("sysop-framed", "1668", "242,62,352,71",
         "1ae43f6534c9bd38ba95e7a40aa6341dc8d9c4512bd7d92cd4cb952d1dbfa65c"),
        ("sysop-framed", "1717", "335,84,366,93",
         "baec4cb240a899a533a1a80dc5b9b22c675771f98bfeaabd1a816f48d1f7caef"),
        ("sysop-framed", "1717", "335,97,366,106",
         "baec4cb240a899a533a1a80dc5b9b22c675771f98bfeaabd1a816f48d1f7caef"),
        ("raw-amount-clock-chat", "1701", "5,21,32,30",
         "52b99f749f78591d2c7cd42835f3dc7911788e8345919f8e98950aa777a1edc8"),
        ("raw-amount-clock-chat", "1701", "5,97,32,106",
         "b312c468b1084fe2d8ebd08ee108ac45b1270094c0b73040e12cd4ccc085d532"),
        ("new-player-probe-duplicate", "1229", "255,95,382,117",
         "87b3b00c40f57c7d2468f739448039558000009773e0acb5a4ea7d74370bdbba"),
        ("offline-probe-guards", "1843", "218,77,420,98",
         "06cf511a7b52242689c9d1e5422cc00b808846288233abaa84cdba4c540bef4b"),
        ("offline-probe-guards", "1893", "218,77,420,98",
         "0ba629d065b5f7bc9e2fa9e97c2961b66d84321759340a9c191a04f511648141"),
        ("offline-probe-view", "1835", "218,77,420,98",
         "b9b6798e0451a55aad82a3b564934db6284c6b21d7aafd77b2b0507904419d51"),
        ("offline-probe-view", "1878", "164,134,475,143",
         "8e4f59fa5c3167d74bb05d7562669b5ae46db9ff8e236cfbf71bfa16fa5160a2"),
        ("offline-probe-view", "2011", "236,114,375,122",
         "f87470af1198c539f2534e5e6753f8fa72fa4dfb2f57d0760bfdb0cbe80f8c02"),
        ("offline-probe-view", "2011", "236,125,375,133",
         "aec96dec7088742e921402b67ac6754367b55fe1586852cbad5ac70cf1a27773"),
        ("multiline-chat-challenge-gates-node1", "1940", "244,91,470,111",
         "68b92ac164a866c1e196dbff9172a9b6112816562c54f66ce85cc81923b635ad"),
        ("multiline-challenge-control-node1", "2031", "244,91,470,111",
         "3a867c6860f66caedc617dc76e01d50afe19357f389aec1619ea95343486a0a3"),
        ("multiline-challenge-control-node1", "2150", "244,91,470,111",
         "8add4a71595406a8c4b78303af22a503033314db3c6b86884d258e42c601b5c1"),
        ("multiline-challenge-control-node1", "2355", "244,91,470,111",
         "582bef42e258fee0f0335cbacb14a030f221def02715487188133221fe2451ff"),
        ("multiline-challenge-control-node2", "2004", "244,91,470,111",
         "8add4a71595406a8c4b78303af22a503033314db3c6b86884d258e42c601b5c1"),
    )
    for (capture, boundary), group in itertools.groupby(notices, key=lambda row: row[:2]):
        serial = directory / (capture + "-notice.bin")
        if not serial.exists():
            write_capture(root / (capture + ".jsonl"), serial, timed=True)
        events, pixels = presentations(executable, directory, serial, boundary)
        fields = list(group)
        if len(fields) > 1:
            # Related fields must coexist in the same displayed frame.
            events = [next(e for e in reversed(events) if e.startswith("page "))]
            pixels = pixels[-640*200:]
        for _, _, region, digest in fields:
            check([(capture, "notice", boundary, digest, region)], events, pixels)

    # Single-line login retains either busy state through an ordinary exit.
    serial = directory / "closing-state.bin"
    write_capture(root / "returning-login-probe-ten.jsonl", serial, timed=True)
    data = bytearray(serial.read_bytes())
    state = slice(2*2179+1, 2*2186, 2)
    assert data[state] == bytes.fromhex("180100010e1e04")
    for packet, region, digest in (
        ("180100030c1e04", "235,63,403,72", "7ec1da875cddd8c7e01ca7fc4699e0315ac071e513943e19b2dcac86af9c5fa3"),
        ("180100040b1e04", "246,63,393,72", "f8699cc775bd78fec9451fb5b85a90888af6ace152d646ee2cc56f1212f2bc55"),
    ):
        data[state] = bytes.fromhex(packet)
        serial.write_bytes(data)
        check([(serial.stem, "closing state", "2234", digest, region)],
              *presentations(executable, directory, serial, "2234"))

    # PTERM returns straight to rankings after the stale selection refresh.
    # Skip the recorded Return so Quit is the first key after the new rows.
    serial = directory / "offline-probe-stale.bin"
    write_capture(root / "offline-probe-stale.jsonl", serial)
    data = serial.read_bytes()
    assert data[2*2011:2*2021][1::2] == bytes.fromhex("05 18 01 00 0d 02 1e 04 06 06")
    serial.write_bytes(data[:2*2011] + data[2*2021:])
    subprocess.run([executable, str(serial)], check=True)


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
        check_roulette_motion(executable, directory)
        check_card_pacing(executable, root, directory)
        check_blackjack_refusals(executable, root, directory)
        check_arena_entrance_sound(executable, root, directory)
        check_lobby_slides(executable, root, directory)
        check_instruction_flips(executable, root, directory)
        check_theft_timer(executable, root, directory)
        check_signup_tune(executable, root, directory)
        check_offline_arena_restore(executable, root, directory)
        check_promotion(executable, root, directory)
        check_closing_sound(executable, root, directory)
        check_projectile_motion(executable, root, directory)
        check_ranged_bursts(executable, root, directory)
        check_spell_hits(executable, root, directory)
        check_peer_attacks(executable, root, directory)
        check_notices(executable, root, directory)


if __name__ == "__main__":
    main(sys.argv[1])
