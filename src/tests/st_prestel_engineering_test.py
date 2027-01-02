#!/usr/bin/env python3
"""Replay Synchronet src/syncterm/prestest/engtest.pst (commit 4ce11e5922).

The RGB digests come from the legacy SyncTERM screenshots engtest.png and
engtest-revealed.png at 0e3e441301. Crop the 1333x920 page at (5, 29),
resize to 480x460 with nearest-neighbour sampling, then hash RGB triplets in
row order. This excludes the window frame, shell prompt and status line.
"""
# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
import argparse
import hashlib
from pathlib import Path

from st_migrated_control_test import connection
from syncterm_fixture import cell_at, receive


CONCEALED = "3be64911b2e2e26c5b2fdb2874c56fb9600fde55817dce52f1ed865430cf1f89"
REVEALED = "e65ab90d0eb47668f2f24e73c27a283345e877cd79e677811d1c13e74fe44e48"


def send_and_capture(client, peer, send, root, data):
    # Slot 1's identity reply fences parsing without painting another cell.
    send(data + b"\x1b1\x1b2\x1b3\x05")
    identity = b":2:496789:1"
    assert receive(peer, identity, root / "wire.bin") == identity
    return client.capture()


def check_page(frame, revealed, expected_cursor):
    assert (frame.metadata["plane_width"], frame.metadata["plane_height"]) == (480, 500)
    assert (frame.application["cterm.x"], frame.application["cterm.y"]) == expected_cursor
    assert frame.application["cterm.prestel_reveal"] == revealed
    for row in range(16):
        assert frame.lines[row][38:40] == f"{row + 1:02}", (row, frame.lines[row])
    assert frame.lines[16] == "White Yellow Cyan Green Magenta Red Blue"
    # The alpha square and full mosaic have distinct SAA5050 rasters.
    assert cell_at(frame, 1, 3).glyph == 0x7f
    assert cell_at(frame, 39, 22).glyph == 0xff

    # The historical captures show the visible flash phase.
    palette = [int(rgb & 0xffffff).to_bytes(3, "big") for rgb in frame.palette]
    stride = frame.metadata["plane_width"]
    width, height = frame.metadata["cell_width"], frame.metadata["cell_height"]
    rgb = b"".join(palette[p] for p in frame.primary[:23 * height * stride])
    actual = hashlib.sha256(rgb).hexdigest()
    assert actual == (REVEALED if revealed else CONCEALED), ("engineering raster", revealed, actual)
    # The asterisk flashes; the following Steady label appears in both phases.
    y = 22 * height
    for x, visible_off in ((16, False), (23, True)):
        cell = cell_at(frame, x, 22)
        for plane, coverage, visible in ((frame.primary, frame.primary_foreground, True),
                                         (frame.alternate, frame.alternate_foreground, visible_off)):
            offsets = [(y + dy) * stride + x * width + dx for dy in range(height) for dx in range(width)]
            assert any(plane[i] == cell.foreground for i in offsets) == visible
            for i in offsets:
                assert bool(coverage[i // 8] & (0x80 >> (i % 8))) == (plane[i] == cell.foreground)


def check_flash_timing(client):
    # v1.9 shows flashing text for the last three 314 ms quarters.
    for elapsed, visible in ((0, False), (313, False), (314, True), (1255, True), (1256, False)):
        client.presentation_time(1000 + elapsed)
        frame = client.capture()
        m = frame.metadata
        for column, expected in ((16, visible), (23, True)):
            left = m["destination_x"] + column * m["destination_width"] // 40
            right = m["destination_x"] + (column + 1) * m["destination_width"] // 40
            top = m["destination_y"] + 22 * m["destination_height"] // 25
            bottom = m["destination_y"] + 23 * m["destination_height"] // 25
            ink = frame.palette[cell_at(frame, column, 22).foreground] & 0xffffff
            present = any(ink in frame.rgb[y * m["output_width"] + left:y * m["output_width"] + right]
                          for y in range(top, bottom))
            assert present == expected, (elapsed, column, present, expected)
    client.presentation_time()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable")
    parser.add_argument("--reports", required=True)
    args = parser.parse_args()
    page = Path(__file__).with_name("prestel").joinpath("engtest.pst").read_bytes()
    for force_lcf, expected_cursor in ((False, (1, 24)), (True, (40, 23))):
        options = f"ScreenMode=Prestel\nForceLCF={str(force_lcf).lower()}\n"
        with connection(args.executable, args.reports, encoding=None, options=options) as (client, root, peer, send):
            frame = send_and_capture(client, peer, send, root, page)
            check_page(frame, False, expected_cursor)
            check_flash_timing(client)
            client.key("f3")
            frame = client.wait_for(lambda f: f.application["cterm.prestel_reveal"] == 1)
            check_page(frame, True, expected_cursor)
            frame = send_and_capture(client, peer, send, root, b"\x0c\x81OK")
            assert frame.lines[0] == " OK" + " " * 37
            assert frame.palette[cell_at(frame, 1, 0).foreground] == 0xff0000
            assert frame.application["cterm.prestel_reveal"] == 0


if __name__ == "__main__":
    main()
