#!/usr/bin/env python3
"""Connected ScreenMode wire, page and native byte semantics."""
# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
import argparse
from contextlib import contextmanager
from st_graphics_apc_test import ANSI_APC, VT52_APC, check, fixture, listener
from syncterm_fixture import cell_at, check_pixel_planes


def apc(start, payload):
    return start + b'SyncTERM:' + payload.encode('ascii') + b'\x1b\\'


def request(body, start=ANSI_APC):
    return apc(start, 'ScreenMode;' + body)


def result(start=ANSI_APC, engine=0, ok=1):
    return apc(start, f'ScreenMode;Result;{engine};{ok}')


@contextmanager
def connected(args, encoding='CP437', status=False, screen_mode='80x25', options='', settings=''):
    with listener() as server:
        entry = ('[Mode test]\nConnectionType=Raw\nAddress=127.0.0.1\n'
                 f'Port={server.getsockname()[1]}\nScreenMode={screen_mode}\nEncoding={encoding}\n'
                 f'NoStatus={"false" if status else "true"}\n{options}')
        with fixture(args.exe, entries=entry, reports=args.reports,
                     settings='ScrollBackLines=128\n' + settings) as (client, _):
            client.wait_text('Mode test')
            client.key('enter')
            with server.accept()[0] as peer:
                peer.settimeout(5)
                client.wait_for(lambda f: f.application.get('connected') == 1)
                yield client, peer


def read_frame(peer):
    data = bytearray()
    while not data.endswith(b'\x1b\\'):
        byte = peer.recv(1)
        assert byte
        data.extend(byte)
    return bytes(data)


def geometry(frame, columns, rows, width, height):
    actual = tuple(frame.metadata[k] for k in ('columns', 'rows', 'plane_width', 'plane_height'))
    assert actual == (columns, rows, width, height), actual


def display_aspect(frame, width, height):
    w, h = (frame.metadata[k] for k in ('destination_width', 'destination_height'))
    assert abs(w * height - h * width) <= max(width, height), (w, h, width, height)


def reversible(args, encoding):
    with connected(args, encoding, status=True) as (client, peer):
        check(peer, b'KEEP' + request('0'), result())
        original = client.wait_text('KEEP')
        assert original.application['cterm.scrollback_pos'] == 0
        for bad in ('999', '', 'x', '0;0', '0;9999999999999', '1;8', '0;;;;2;4', '1;;;;3', '0;;16;16'):
            check(peer, request(bad), result(ok=0))
        client.wait_text('KEEP')
        # Observe the marker before sending the final byte of the terminator.
        peer.sendall(result() + b'BEFORE' + request('1;641;350;8;2;5;4')[:-1])
        client.wait_text('BEFORE')
        line = '─'.encode() if encoding == 'UTF-8' else b'\xc4'
        check(peer, b'\\' + line + b'ODD', result())
        frame = client.wait_text('ODD')
        geometry(frame, 71, 43, 641, 350)
        cell = cell_at(frame, 0, 0)
        # The IBM single horizontal rule extends through the ninth VGA dot.
        assert cell.foreground != cell.background
        scanlines = [frame.primary[y * 641] for y in range(8)]
        assert scanlines.count(cell.foreground) == 1 and scanlines.count(cell.background) == 7
        for y, colour in enumerate(scanlines):
            check_pixel_planes(frame, [colour] * 9, start=y * 641, context=(encoding, y))
        assert 'KEEP' not in frame.text
        assert frame.application['cterm.scrollback_pos'] == 24
        assert frame.application['cterm.status_display'] == 1
        check(peer, request('1;;;;1') + b'SQUARE', result())
        square = client.wait_text('SQUARE')
        assert 'ODD' not in square.text
        assert square.application['cterm.scrollback_pos'] == 24 + 42
        start = ANSI_APC
        for code, cols, rows, w, h in ((10,80,25,640,200), (11,80,50,640,400),
                                      (20,40,25,320,200), (21,80,25,640,200), (22,80,25,640,400)):
            marker = 'MODE' + str(code)
            check(peer, request(f'{code};ignored;;;1', start) + marker.encode(), result(start))
            frame = client.wait_text(marker)
            geometry(frame, cols, rows, w, h)
            display_aspect(frame, w, h)
            if code >= 20:
                assert frame.application['cterm.encoding'] == 1 and frame.application['cterm.codepage'] == 28
                peer.sendall(apc(VT52_APC, 'VER'))
                version = read_frame(peer)
                assert version.startswith(VT52_APC + b'SyncTERM:VER;SyncTERM '), version
            start = VT52_APC if code >= 20 else ANSI_APC
        check(peer, request('22;;;;2;0;4', start), result(start, ok=0))
        check(peer, request('22;;;;1', start) + b'REPEAT', result(start))
        assert marker in client.wait_text('REPEAT').text
        check(peer, request('22', start) + b'PRESET', result(start))
        frame = client.wait_text('PRESET')
        assert 'REPEAT' not in frame.text
        display_aspect(frame, 4, 3)
        check(peer, apc(start, 'G;5;1'), apc(start, 'Graphics;Result;5;1'))
        check(peer, request('20;;;;2;5;4', start) + b'IGS' + apc(start, 'Q;Graphics'),
              result(start, 5) + apc(start, 'Graphics;5;5'))
        display_aspect(client.wait_text('IGS'), 5, 4)
        check(peer, b'G#R 1,2:' + b'LIVE' + request('21', start), result(start, 5))
        geometry(client.wait_text('LIVE'), 80, 25, 640, 200)
        check(peer, request('0;640;400;16;0', start) + b'BACK' +
              ('é'.encode() if encoding == 'UTF-8' else b'\x82'), result(start))
        geometry(client.wait_text('BACKé'), 80, 25, 640, 400)
        client.text('é')
        check(peer, b'', 'é'.encode() if encoding == 'UTF-8' else b'\x82')


def square_pixels(args):
    with connected(args, options='NoAspectCorrection=true\n') as (client, peer):
        for wire, marker, width, height in ((b'', b'SQUARE', 640, 400),
                                            (request('0;640;350;14;2;5;4'), b'REMOTE', 640, 350)):
            peer.sendall(wire + marker)
            if wire:
                assert read_frame(peer) == result()
            frame = client.wait_text(marker.decode())
            geometry(frame, 80, 25, width, height)
            m = frame.metadata
            assert m['destination_width'] * height == m['destination_height'] * width


def big_scaling(args, blocky):
    settings = f'BlockyScaling={str(blocky).lower()}\nScalingFactor=2.5\n'
    with connected(args, settings=settings, options='HidePopups=true\n') as (client, peer):
        def ansi_text():
            check(peer, b'\x1b[?25l\x1b[0m\x1b[2J\x1b[HANSI Door Menu /XYZ\x1b[6n', b'\x1b[1;20R')
            frame = client.wait_text('ANSI Door Menu /XYZ')
            geometry(frame, 80, 25, 640, 400)
            m = frame.metadata
            assert (m['destination_width'], m['destination_height']) == (1600, 1200)
            return frame

        baseline = ansi_text()
        check(peer, request('0;640;480;16'), result())
        check(peer, request('0;640;400;16'), result())
        assert ansi_text().rgb == baseline.rgb
        for height, cell_height, resolution, change_to_480 in (
                (480, 16, 3, False), (200, 8, 1, False), (350, 14, 2, False), (350, 14, 2, True)):
            check(peer, request(f'0;640;{height};{cell_height}'), result())
            check(peer, apc(ANSI_APC, 'G;6;1'), apc(ANSI_APC, 'Graphics;Result;6;1'))
            client.wait_for(lambda f: f.application.get('cterm.big_resolution') == resolution)
            if change_to_480:
                check(peer, b'I#R 3:\x1b[6n', b'\x1b[1;1R')
                client.wait_for(lambda f: f.application.get('cterm.big_resolution') == 3)
            check(peer, apc(ANSI_APC, 'G;6;0'), apc(ANSI_APC, 'Graphics;Result;0;1'))
            check(peer, request('0;640;400;16'), result())
            restored = ansi_text()
            assert cell_at(restored, 0, 0).glyph_font == cell_at(baseline, 0, 0).glyph_font
            assert restored.primary == baseline.primary and restored.alternate == baseline.alternate
            assert restored.rgb == baseline.rgb, (blocky, height, change_to_480)
        return baseline.rgb


def one_way(args, code, dims, wire, marker):
    start = VT52_APC if code == 51 else ANSI_APC
    with connected(args, 'UTF-8', screen_mode='AtariST40x25' if code == 51 else '80x25') as (client, peer):
        if start == VT52_APC:
            peer.sendall(apc(start, 'VER'))
            assert read_frame(peer).startswith(start + b'SyncTERM:VER;SyncTERM ')
            check(peer, request('0', start) + b'PC\x82', result(start))
            client.wait_text('PCé')
            check(peer, request('21'), result())
        check(peer, request(f'{code};;;;2;5;4', start) + wire, result(start))
        frame = client.wait_text(marker)
        geometry(frame, *dims)
        display_aspect(frame, 5, 4)
        assert frame.application['cterm.emulation'] == {30:1, 31:1, 32:1, 40:2, 50:4, 51:3}[code]
        if code in (30, 31, 32):
            client.text('a')
            check(peer, b'', b'A')
        if code in (50, 51):
            cell = cell_at(frame, 1, 0)
            assert cell.flags & (1 << 5)  # SAA5050 serial attributes
            assert bool(cell.flags & (1 << 8)) == (code == 51)  # Prestel terminal font
            assert frame.palette[cell.foreground] == 0xff0000
        if code == 40:
            assert frame.lines[0].startswith('X') and frame.lines[1].startswith(marker)


def graphics(args):
    for engine in (1, 2, 3, 4, 6, 7):
        with connected(args) as (client, peer):
            check(peer, request('0;640;350;14;0') + apc(ANSI_APC, f'G;{engine};1'),
                  result() + apc(ANSI_APC, f'Graphics;Result;{engine};1'))
            if engine == 7:
                check(peer, request('0;1056;400;16;0'), result(engine=7))
                peer.sendall(b'\x1d{LIGMODE}\x1d{LIGMODE}')
            # EGA and standard VGA rasters are compatible with every engine except BIG,
            # which uses a 640x480 raster for its third native resolution.
            check(peer, request('0;640;480;16;2;5;4'), result(engine=engine))
            check(peer, request('21') + apc(VT52_APC, 'Q;Graphics'),
                  result(engine=7 if engine == 7 else 0) +
                  apc(VT52_APC, 'Graphics;7;5' if engine == 7 else 'Graphics;0;5'))


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('exe')
    parser.add_argument('--reports', required=True)
    args = parser.parse_args()
    for encoding in ('CP437', 'UTF-8'):
        reversible(args, encoding)
    pointy = big_scaling(args, False)
    blocky = big_scaling(args, True)
    assert pointy != blocky
    square_pixels(args)
    graphics(args)
    for code in (30, 31, 32):
        cols = 80 if code == 32 else 40
        one_way(args, code, (cols, 25, 8*cols, 200), b'ABC', 'abc')
    one_way(args, 40, (40, 24, 320, 192), b'X\x9bATARI', 'ATARI')
    for code in (50, 51):
        one_way(args, code, (40, 25, 480, 500), (b'\x81' if code == 50 else b'\x1bA') + b'TELETEXT', 'TELETEXT')
