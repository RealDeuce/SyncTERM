#!/usr/bin/env python3
"""Scrollback raster geometry, panning and selection across viewport edges."""
# Copyright (c) 2026 Stephen Hurd
# SPDX-License-Identifier: BSD-2-Clause
import argparse
import socket
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "testing"))
from syncterm_fixture import fixture, listener, receive

SCRIPT = '''
import "syncterm" for Screen, Hook, Key, Scrollback, Conn, PixelBuffer, PixelBlit, PixelColor
Hook.onKey(Key.f8) {|ev|
  var p = PixelBuffer.new(8, 8, PixelColor.rgb(0x224466))
  p.fillAlternate(PixelColor.rgb(0x993311))
  p.setFastBlink(0, 0, true)
  var b = PixelBlit.new()
  b.destinationX = 600
  b.destinationY = 16
  Screen.checked_(Screen.blitPixels(p, b))
  Conn.sendBytes("SEEDED\n")
  return true
}
Hook.onKey(Key.f7) {|ev|
  Conn.sendBytes("%(Scrollback.height)\n")
  return true
}
'''


def pixel(frame, x, y, alternate=False):
    plane = frame.alternate if alternate else frame.primary
    colour = plane[y * frame.metadata['plane_width'] + x]
    return (colour if colour & 0x80000000 else frame.palette[colour]) & 0xffffff


def point(frame, x, y):
    m = frame.metadata
    return (m['destination_x'] + (x * 2 + 1) * m['destination_width'] // (2 * m['plane_width']),
            m['destination_y'] + (y * 2 + 1) * m['destination_height'] // (2 * m['plane_height']))


def run(exe, reports):
    with listener() as server:
        entry = ('[Mixed history]\nConnectionType=Raw\nAddress=127.0.0.1\n'
                 f'Port={server.getsockname()[1]}\nScreenMode=AtariST80x25\n'
                 'Graphics=IGS (2.21)\nNoStatus=false\nHidePopups=false\n')
        with fixture(exe, entries=entry, settings='ScrollBackLines=256\n', script=SCRIPT,
                     reports=reports, quiet=False) as (client, root):
            menu = client.wait_text('Mixed history')
            client.key('enter')
            with server.accept()[0] as peer:
                peer.settimeout(10)
                client.wait_for(lambda f: f.application.get('connected') == 1)
                peer.sendall(b'\x1bf\x1bY#Rhttps://example.org/\x1bHSTART')
                client.wait_text('START')
                client.key('f8')
                assert receive(peer, b'SEEDED\n') == b'SEEDED\n'

                def height():
                    client.key('f7')
                    return int(receive(peer, b'\n'))

                assert height() == 0

                def switch(target, token):
                    peer.sendall(f'G#R {target},2:\x1bH{token}'.encode())
                    return client.wait_text(token)

                def inspect():
                    client.command_key(48)
                    header = client.wait_text('Scrollback')
                    for cell in header.cells[:len('Scrollback')]:
                        assert (cell.foreground, cell.background) == (0x80ffff54, 0x800000a8)
                    client.key('home')
                    for _ in range(40):
                        client.key('right')
                    frame = client.wait_for(lambda f: pixel(f, 280, 24) == 0x224466)
                    assert frame.metadata['columns'] == 40
                    assert pixel(frame, 280, 24, True) == 0x993311
                    offset = 24 * frame.metadata['plane_width'] + 280
                    assert frame.fast_blink and frame.fast_blink[offset // 8] & (0x80 >> (offset % 8))
                    # Plain URL detection also reads the original row.
                    client.mouse(*point(frame, 88, 36))
                    hover = client.wait_text('https://example.org/')
                    for x in range(89, 98):
                        client.mouse(*point(frame, x, 36))
                    stable = client.wait_for(lambda f: f.metadata['events_dequeued'] >=
                                             hover.metadata['events_dequeued'] + 9)
                    assert stable.metadata['generation'] == hover.metadata['generation']
                    # URL at source col 51, under pan of 40 cells. Select 'https'.
                    start = point(frame, 81, 36)
                    end = point(frame, 114, 36)
                    client.clipboard('previous')
                    client.mouse(*start, action=1, buttons=1)
                    client.mouse(*end, buttons=1)
                    client.mouse(*end, action=1)
                    client.wait_for(lambda f: f.clipboard == 'https')
                    client.key('escape')

                switch(0, 'LOW1')
                assert height() == 24
                inspect()
                client.wait_text('LOW1')
                switch(1, 'HIGH2')
                assert height() == 48
                switch(0, 'LOW3')
                assert height() == 72
                peer.shutdown(socket.SHUT_RDWR)
                client.wait_text('Disconnected: Enter exits, F1 details')
                inspect()
                client.wait_text('Disconnected: Enter exits, F1 details')
                client.key('enter')
            client.wait_text('Directory: Name')
            inspect()
            restored = client.wait_text('Directory: Name')
            for key in ('columns', 'rows', 'cell_width', 'cell_height'):
                assert restored.metadata[key] == menu.metadata[key]
            assert b'[wren' not in client.stderr, bytes(client.stderr)


def odd_width(exe, reports):
    with listener() as server:
        entry = ('[Odd width]\nConnectionType=Raw\nAddress=127.0.0.1\n'
                 f'Port={server.getsockname()[1]}\nScreenMode=80x25\nEncoding=UTF-8\n'
                 'NoStatus=true\nForceLCF=true\nHidePopups=false\n')
        with fixture(exe, entries=entry, settings='ScrollBackLines=160\n',
                     reports=reports, quiet=False) as (client, root):
            client.wait_text('Odd width')
            client.key('enter')
            with server.accept()[0] as peer:
                peer.settimeout(10)
                client.wait_for(lambda f: f.application.get('connected') == 1)

                def send(wire):
                    peer.sendall(wire + b'\x1b[5n')
                    assert receive(peer, b'\x1b[0n') == b'\x1b[0n'

                # R, S, T sit at 52, 53, 54. The wide glyph occupies two
                # cells and the last cell has a distinct background marker.
                tail = 'RSTé界' + '0123456789' * 2 + 'xyZ'
                send(b'\x1b[1;52H' + tail[:-1].encode() + b'\x1b[48;2;17;34;51mZ\x1b[0m\x1b[2J')
                send(b"\x1b[8;25;53t")
                client.wait_for(lambda f: f.metadata['columns'] == 53)
                send(b'\x1b[1;53HN\x1b[2J')
                client.command_key(48)
                shown = client.wait_text('Scrollback')
                client.key('home')
                # Keep the pointer down at the edge. The captured marker moves
                # into view even though the backend sends no further motion.
                start = point(shown, 51 * 8 + 1, 24)
                edge = point(shown, 423, 24)
                client.mouse(*start, action=1, buttons=1)
                client.mouse(*edge, buttons=1)
                client.wait_for(lambda f: pixel(f, 416, 16) == (0x112233 ^ 0xffffff))
                client.mouse(*edge, action=1)
                client.wait_for(lambda f: f.clipboard == tail + '\n')
                client.key('escape')
                client.grid_resize(132, 25)
                client.wait_for(lambda f: f.metadata['columns'] == 132)
                send(b'WIDE')
                client.wait_text('WIDE')


def select_pages(exe, reports, encoding):
    with listener() as server:
        entry = ('[Paged history]\nConnectionType=Raw\nAddress=127.0.0.1\n'
                 f'Port={server.getsockname()[1]}\nScreenMode=80x25\n'
                 f'Encoding={encoding}\nNoStatus=false\nHidePopups=false\n')
        with fixture(exe, entries=entry, settings='ScrollBackLines=160\n',
                     reports=reports, quiet=False) as (client, root):
            client.wait_text('Paged history')
            client.key('enter')
            with server.accept()[0] as peer:
                peer.settimeout(10)
                client.wait_for(lambda f: f.application.get('connected') == 1)
                suffix = 'é界' if encoding == 'UTF-8' else 'é'
                rows = [f'ROW {n:02d} {suffix}' for n in range(58)]
                wire = '\r\n'.join(' ' * 12 + row for row in rows)
                peer.sendall(wire.encode(encoding) + b'\x1b[5n')
                assert receive(peer, b'\x1b[0n') == b'\x1b[0n'
                client.wait_text(rows[-1])

                def open_history():
                    client.command_key(48)
                    return client.wait_text('Scrollback')

                def drag(frame, start_column, start_row, edge_column, edge_y,
                         reached_edge, text):
                    cw, ch = frame.metadata['cell_width'], frame.metadata['cell_height']
                    start = point(frame, start_column * cw + cw // 2, start_row * ch + ch // 2)
                    edge = point(frame, edge_column * cw + cw // 2, edge_y)
                    blank = pixel(frame, 60 * cw, ch)
                    client.clipboard('previous')
                    client.mouse(*start, action=1, buttons=1)
                    client.mouse(*edge, buttons=1)
                    reached = client.wait_for(reached_edge)
                    assert reached.clipboard == 'previous'
                    assert pixel(reached, 60 * cw, ch) != blank
                    client.mouse(*edge, action=1)
                    client.wait_for(lambda f: f.clipboard == text and
                                    reached_edge(f) and pixel(f, 60 * cw, ch) == blank)

                def through_top(frame):
                    start_row = next(y for y, line in enumerate(frame.lines) if rows[50] in line)
                    expected = rows[0] + '\n' + ''.join(' ' * 12 + row + '\n'
                                                        for row in rows[1:50]) + ' ' * 12 + 'ROW 50'
                    drag(frame, 17, start_row, 12, 0,
                         lambda f: rows[0] in f.lines[0], expected)

                def through_bottom():
                    frame = client.wait_for(lambda f: rows[0] in f.lines[0])
                    ch = frame.metadata['cell_height']
                    # Drag to the status row, just outside the connected
                    # terminal. The selection ends at the last terminal row.
                    expected = rows[0] + '\n' + ''.join(' ' * 12 + row + '\n' for row in rows[1:])
                    drag(frame, 12, 0, 79, 24 * ch,
                         lambda f: any(rows[-1] in line for line in f.lines), expected)

                through_top(open_history())
                through_bottom()
                client.key('escape')
                client.wait_for(lambda f: 'Scrollback' not in f.lines[0])
                peer.shutdown(socket.SHUT_RDWR)
                client.wait_text('Disconnected: Enter exits, F1 details')
                through_top(open_history())
                client.key('escape')
                client.wait_text('Disconnected: Enter exits, F1 details')
                client.key('enter')
            client.wait_text('Directory: Name')
            open_history()
            client.key('home')
            through_bottom()
            client.key('escape')
            client.wait_text('Directory: Name')
            assert b'[wren' not in client.stderr, bytes(client.stderr)


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('executable')
    parser.add_argument('--reports', default='reports/test-control')
    args = parser.parse_args()
    run(args.executable, args.reports)
    odd_width(args.executable, args.reports)
    for encoding in ('CP437', 'UTF-8'):
        select_pages(args.executable, args.reports, encoding)
