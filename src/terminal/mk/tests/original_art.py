"""Compare native bitmap captures with the original DOS reference materials in ~/MK."""
import sys
from pathlib import Path

from PIL import Image
from replay import groups, units

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tests"))
from st_migrated_control_test import connection, receive


def match(frame, reference, x, y):
    for plane in (frame.primary, frame.alternate):
        value = plane[y * 320 + x]
        color = (value if value & 0x80000000 else frame.palette[value]) & 0xffffff
        rgb = (color >> 16, color >> 8 & 255, color & 255)
        if any(abs(a - b) > 8 for a, b in zip(rgb, reference.getpixel((2 * x, 2 * y)))):
            return False
    return True


def run(exe, reports, reference, capture):
    shots = reference / "examples"
    packets = groups(shots / (capture + ".trace"))
    pieces = units(packets[16][1])
    positions = {tuple(r[-11:-9]) for r in pieces}
    with connection(exe, reports, settings="AudioModes=0\n") as (client, profile, peer, send):
        def playback(first, end):
            for who, chunk in packets[first:end]:
                if who == b"D":
                    send(chunk)
                else:
                    receive(peer, chunk, profile / "wire.bin")

        playback(0, 7)
        client.key("enter")
        playback(7, 11)
        client.text("p1")
        client.key("enter")
        playback(11, 21)
        receive(peer, b"\x01", profile / "wire.bin")

        def check_field(name, target):
            with Image.open(shots / name) as image:
                shot = image.convert("RGB")
            # Ignore the original DOS mouse pointer, selection outline and dashed city border
            # only within the stated pixel allowances. All piece and terrain interiors count.
            allowance = {(40, 32): 65, (41, 30): 35, (43, 32): 65}
            tx, ty = target
            frame = client.wait_for(lambda f: f.metadata["plane_width"] == 320 and
                                    match(f, shot, 5 + (tx-33)*15+7, 5 + (ty-26)*15+7))
            for x, y in positions:
                px, py = 5 + (x-33)*15, 5 + (y-26)*15
                errors = sum(not match(frame, shot, px+dx, py+dy) for dy in range(15) for dx in range(15))
                assert errors <= allowance.get((x,y), 0), (name, x, y, errors)
            # The source's clock and the native game-day readout use this row differently.
            # Compare all other panel lettering, values, logo and frame in one capture.
            for y in [*range(0, 70), *range(84, 169)]:
                for x in range(237, 320):
                    assert match(frame, shot, x, y), (name, "inspection panel", x, y)
            return frame

        def check_dialog(name, regions):
            with Image.open(shots / name) as image:
                shot = image.convert("RGB")
            points = [(x, y) for left, top, width, height in regions
                      for y in range(top, top + height) for x in range(left, left + width)]
            client.wait_for(lambda f: f.metadata["plane_width"] == 320 and
                            all(match(f, shot, x, y) for x, y in points))

        if capture == "satellite":
            client.key("f2")
            for name, left in (("satellite.png", 31), ("satellite-panned.png", 33)):
                with Image.open(shots / name) as image:
                    shot = image.convert("RGB")
                # All terrain classes, the terrain under two units and the viewport edge.
                points = [(75+x, 43+55) for x in range(50, 71)] + [(144, 88), (121, 79)]
                points.extend((75+left+x, 68) for x in range(15))
                points.extend((x, y) for y in range(33, 41) for x in range(224, 290))
                points.extend((x, y) for y in range(48, 56) for x in range(224, 274))
                client.wait_for(lambda f: f.metadata["plane_width"] == 320 and
                                all(match(f, shot, x, y) for x, y in points))
                if left == 31:
                    client.key("right")
            client.key("enter")
        else:
            check_field("visibility-before.png", (38, 31))
            client.text("i")
            check_dialog("battlefield-information.png", [(30, 40, 180, 2), (80, 50, 66, 8),
                         (40, 70, 120, 8), (40, 126, 120, 8)])
            client.key("enter")
            client.key("f10")
            check_dialog("battlefield-statistics.png", [(75, 25, 54, 8), (130, 55, 30, 32)])
            client.key("escape")
            client.key("enter")
            client.text("ry")
            receive(peer, b"#R", profile / "wire.bin")
            client.key("escape")
            check_field("visibility-after.png", (39, 31))
            client.key("up")
            client.key("up")
            client.key("right")
            client.key("right")
            with Image.open(shots / "visibility-stack.png") as image:
                stack = image.convert("RGB")
            client.wait_for(lambda f: f.metadata["plane_width"] == 320 and
                            all(match(f, stack, x, y) for y in range(170, 185) for x in range(239, 269)))
            client.text("r")
            with Image.open(shots / "visibility-overview.png") as image:
                overview = image.convert("RGB")
            client.wait_for(lambda f: f.metadata["plane_width"] == 320 and
                            all(match(f, overview, 65+x, 43+y) for x, y in positions))
            client.key("escape")
        client.key("escape")
        client.text("y")
        receive(peer, b"Y", profile / "wire.bin")
        playback(22, 33)
        client.text("q")
        receive(peer, b"Q", profile / "wire.bin")
        send(b"\r\nReturned from Metal Knights")
        client.wait_text("Returned from Metal Knights")


if __name__ == "__main__":
    exe, reports, materials = sys.argv[1:]
    for capture in ("visibility", "satellite"):
        run(Path(exe), Path(reports), Path(materials), capture)
