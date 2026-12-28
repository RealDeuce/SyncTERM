#!/usr/bin/env python3
"""Negotiate graphics on the connected terminal and exercise same-read switches."""
# Copyright (c) 2026 Stephen Hurd
# SPDX-License-Identifier: BSD-2-Clause
import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "testing"))
from syncterm_fixture import cell_at, check_centered_choice, click_text, fixture, listener


ANSI_APC = b'\x1b_'
VT52_APC = b'\x1b;'


def check(peer, wire, expected):
    peer.sendall(wire)
    data = bytearray()
    while len(data) < len(expected):
        part = peer.recv(len(expected) - len(data))
        assert part, bytes(data)
        data.extend(part)
    assert data == expected, (bytes(data), expected)


def run(exe, reports, mode, encoding, engines, initial=0):
    vt52 = mode.startswith('AtariST')
    start = VT52_APC if vt52 else ANSI_APC

    def apc(body, intro=start):
        return intro + b'SyncTERM:' + body.encode('ascii') + b'\x1b\\'

    query = apc('Q;Graphics')

    def report(active, supported):
        return apc('Graphics;' + ';'.join(str(i) for i in (active, *supported)))

    def switch(engine, enabled):
        return apc(f'G;{engine};{enabled}')

    def result(active, ok=1):
        return apc(f'Graphics;Result;{active};{ok}')

    reserved = mode == '80x25'
    home = b'\x1bH' if vt52 else b'\x1b[H'
    script = '''
import "syncterm" for CTerm, Hook, Key, Conn, Scrollback
Hook.onKey(Key.f7) {|ev|
  Conn.sendBytes("%(CTerm.graphicsMode) %(Scrollback.height)\\n")
  return true
}
'''
    script += '''
Hook.onKey(Key.f8) {|ev|
  var first = Scrollback.height - %d
  Conn.sendBytes(Scrollback.row(first).historyText_(0, 7, false))
  return true
}
''' % (24 if reserved else 25)
    graphics = {0: '', 5: 'Graphics=IGS (2.21)\n', 7: 'Graphics=DDO F/X 2.0\n'}[initial]
    with listener() as server:
        entry = ('[Graphics negotiation]\nConnectionType=Raw\nAddress=127.0.0.1\n'
                 f'Port={server.getsockname()[1]}\nScreenMode={mode}\nEncoding={encoding}\n'
                 f'NoStatus={"false" if reserved else "true"}\n' + graphics)
        with fixture(exe, entries=entry, reports=reports, script=script, settings='ScrollBackLines=64\n') as (client, _):
            client.wait_text('Graphics negotiation')
            client.key('enter')
            with server.accept()[0] as peer:
                peer.settimeout(6)
                client.wait_for(lambda f: f.application.get('connected') == 1)
                # Observing the marker ensures ESC and its final arrive in separate reads.
                peer.sendall(home + b'SPLIT' + query[:1])
                client.wait_text('SPLIT')
                peer.sendall(query[1:-1])
                check(peer, query[-1:], report(initial, engines))
                other_start = ANSI_APC if vt52 else VT52_APC
                check(peer, home + apc('G;7;1', other_start) + query, report(initial, engines))
                client.wait_text('SyncTERM:G;7;1')

                def inspect(engine):
                    client.key('f7')
                    line = bytearray()
                    while not line.endswith(b'\n'):
                        byte = peer.recv(1)
                        assert byte
                        line.extend(byte)
                    active, height = map(int, line.split())
                    assert active == engine, line
                    return height

                def graphics_menu(active, choices, select=None):
                    names = ['Off', 'RIP v1', 'RIP v3', 'SkyPix 1.3', 'SkyPix 3.1',
                             'IGS 2.21', 'BIG 1.03', 'DDO F/X 2.0']
                    client.command_key(44)
                    click_text(client, client.wait_text('SyncTERM Online Menu'), 'Terminal')
                    menu = client.wait_text('Font Setup')
                    if not choices:
                        assert 'Graphics Mode' not in menu.text, menu.text
                    else:
                        def shows(frame, engine):
                            return any('Graphics Mode' in line and names[engine] in line
                                       for line in frame.lines)

                        assert shows(menu, active), menu.text
                        click_text(client, menu, 'Graphics Mode')
                        picker = client.wait_for(lambda f: any(part.strip() == 'Graphics Mode'
                                                               for line in f.lines for part in line.split('║')))
                        check_centered_choice(picker, 'Graphics Mode')
                        for i, name in enumerate(names[1:], 1):
                            assert (name in picker.text) == (i in choices), picker.text
                        if select is None:
                            client.key('escape')
                        else:
                            client.key('home')
                            for _ in range(([0] + choices).index(select)):
                                client.key('down')
                            client.key('enter')
                            client.wait_for(lambda f: shows(f, select))
                    client.key('escape')
                    client.key('escape')
                    client.wait_for(lambda f: 'SyncTERM Online Menu' not in f.text and 'Font Setup' not in f.text)
                    # A local change sends no unsolicited Graphics;Result to the peer.
                    check(peer, query, report(active if select is None else select, engines))

                if vt52:
                    for engine in (1, 2, 3, 4, 6, 7):
                        check(peer, switch(engine, 1) + switch(engine, 0), result(initial, 0) * 2)
                    peer.sendall(apc('VER'))
                    version = bytearray()
                    while not version.endswith(b'\x1b\\'):
                        byte = peer.recv(1)
                        assert byte
                        version.extend(byte)
                    assert version.startswith(VT52_APC + b'SyncTERM:VER;SyncTERM '), version
                if initial == 7:
                    graphics_menu(7, [])
                    # A configured DDO engine still owns its Lite commands and ANSI text window.
                    check(peer, switch(5, 1) + b'\x1d{dLITERM}', result(7, 0) + b'LITERM Ver. 2.00\xff')
                    check(peer, b'\x1d{LIGMODE}\x1d{LIGMODE}' + apc('G;7;0', ANSI_APC) + query,
                          apc('Graphics;Result;0;1', ANSI_APC) + report(0, engines))
                elif initial:
                    check(peer, switch(initial, 0), result(0))
                # Malformed controls and echoed reports produce no reply.
                check(peer, apc('G;2;10') + apc('G;2;') + report(0, engines) + query,
                      report(0, engines))
                incompatible = next(i for i in range(1, 8) if i not in engines)
                check(peer, switch(incompatible, 1), result(0, 0))
                peer.sendall(home + b'BASE')
                base_font = cell_at(client.wait_text('BASE'), 0, 0).font
                for engine in engines:
                    prefix = home + b'RETIRED' if engine != 7 else b''
                    check(peer, prefix + switch(engine, 1) + query, result(engine) + report(engine, engines))
                    height = inspect(engine)
                    if engine != 7:
                        assert height >= (24 if reserved else 25)
                        client.key('f8')
                        check(peer, b'', b'RETIRED')
                    if engine == 7:
                        check(peer, b'\x1d{dLITERM}', b'LITERM Ver. 2.00\xff')
                    elif engine == 5:
                        check(peer, b'G#R 0,2:' + query, report(5, engines))
                        assert client.wait_for(lambda f: f.metadata['columns'] == 40).application['cterm.graphics_mode'] == 5
                    check(peer, switch(engine, 1), result(engine))
                    if not vt52:
                        other = next(i for i in engines if i != engine)
                        check(peer, switch(other, 1) + switch(other, 0), result(engine, 0) + result(engine))
                    if engine == 7 and mode == 'EGA80x25':
                        # Disable from a full-graphics text page, which owns its own parser.
                        check(peer, b'\x1d{LIGMODE}\x1d{LIGMODE}' + query,
                              report(7, [1, 2, 3, 4, 6, 7]))
                    check(peer, switch(engine, 0) + query, result(0) + report(0, engines))
                    peer.sendall(home + b'BACK')
                    restored = client.wait_text('BACK')
                    assert cell_at(restored, 0, 0).font == base_font
                inspect(0)
                if not initial:
                    graphics_menu(0, engines)  # Cancel the picker.
                    for engine in engines:
                        split_utf8 = encoding == 'UTF-8' and engine == 2
                        peer.sendall(home + b'PREMENU' + (b'\xc3' if split_utf8 else b''))
                        client.wait_text('PREMENU')
                        graphics_menu(0, engines, engine)
                        inspect(engine)
                        if engine == 7:
                            check(peer, b'\x1d{dLITERM}', b'LITERM Ver. 2.00\xff')
                        else:
                            # The retired page must be the BBS display, not the menu.
                            client.key('f8')
                            check(peer, b'', b'PREMENU')
                            if split_utf8:
                                # An unfinished scalar belongs to the retired page.
                                check(peer, b'FRESH' + query, report(engine, engines))
                                fresh = client.wait_for(lambda f: f.application['cterm.x'] >= 6)
                                assert (fresh.application['cterm.x'], fresh.application['cterm.y']) == (6, 1)
                        graphics_menu(engine, [engine], 0)
                        inspect(0)
                    check(peer, switch(engines[0], 1), result(engines[0]))
                    graphics_menu(engines[0], [engines[0]], 0)
                if mode == 'EGA80x25':
                    check(peer, b'\x1b[8;25;53t' + query, report(0, [2, 3, 4, 7]))
                    check(peer, switch(6, 1), result(0, 0))
                    check(peer, switch(2, 1) + switch(2, 0), result(2) + result(0))
                peer.sendall(b'OKAY')
                frame = client.wait_text('OKAY')
                if mode == 'EGA80x25':
                    assert frame.metadata['columns'] == 53


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('exe')
    parser.add_argument('--reports', required=True)
    args = parser.parse_args()
    run(args.exe, args.reports, 'EGA80x25', 'CP437', [1, 2, 3, 4, 6, 7])
    run(args.exe, args.reports, '80x25', 'UTF-8', [1, 2, 3, 4, 7])
    run(args.exe, args.reports, 'AtariST80x25', 'CP437', [5])
    run(args.exe, args.reports, 'AtariST80x25', 'UTF-8', [5], 5)
    run(args.exe, args.reports, 'AtariST80x25', 'CP437', [5], 7)
