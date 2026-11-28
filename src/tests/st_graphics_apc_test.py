#!/usr/bin/env python3
"""Negotiate graphics on the connected terminal and exercise same-read switches."""
# Copyright (c) 2026 Stephen Hurd
# SPDX-License-Identifier: BSD-2-Clause
import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "testing"))
from syncterm_fixture import cell_at, fixture, listener


def apc(body):
    return b'\x1b_SyncTERM:' + body.encode('ascii') + b'\x1b\\'


def check(peer, wire, expected):
    peer.sendall(wire)
    data = bytearray()
    while len(data) < len(expected):
        part = peer.recv(len(expected) - len(data))
        assert part, bytes(data)
        data.extend(part)
    assert data == expected, (bytes(data), expected)


def run(exe, reports, mode, encoding, engines, initial=0):
    query = apc('Q;Graphics')

    def report(active, supported):
        return apc('Graphics;' + ';'.join(str(i) for i in (active, *supported)))

    def switch(engine, enabled):
        return apc(f'G;{engine};{enabled}')

    def result(active, ok=1):
        return apc(f'Graphics;Result;{active};{ok}')

    reserved = mode == '80x25'
    home = b'\x1bH' if mode.startswith('AtariST') else b'\x1b[H'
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
    with listener() as server:
        entry = ('[Graphics negotiation]\nConnectionType=Raw\nAddress=127.0.0.1\n'
                 f'Port={server.getsockname()[1]}\nScreenMode={mode}\nEncoding={encoding}\n'
                 f'NoStatus={"false" if reserved else "true"}\n' + ('Graphics=IGS (2.21)\n' if initial == 5 else ''))
        with fixture(exe, entries=entry, reports=reports, script=script, settings='ScrollBackLines=64\n') as (client, _):
            client.wait_text('Graphics negotiation')
            client.key('enter')
            with server.accept()[0] as peer:
                peer.settimeout(6)
                client.wait_for(lambda f: f.application.get('connected') == 1)
                peer.sendall(query[:-1])
                check(peer, query[-1:], report(initial, engines))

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

                if initial:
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
                    other = next(i for i in engines if i != engine)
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
                    check(peer, switch(engine, 1) + switch(other, 1) + switch(other, 0),
                          result(engine) + result(engine, 0) + result(engine))
                    if engine == 7 and mode == 'EGA80x25':
                        # Disable from a full-graphics text page, which owns its own parser.
                        check(peer, b'\x1d{LIGMODE}\x1d{LIGMODE}' + query,
                              report(7, [1, 2, 3, 4, 6, 7]))
                    check(peer, switch(engine, 0) + query, result(0) + report(0, engines))
                    peer.sendall(home + b'BACK')
                    restored = client.wait_text('BACK')
                    assert cell_at(restored, 0, 0).font == base_font
                inspect(0)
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
    run(args.exe, args.reports, 'AtariST80x25', 'UTF-8', [5, 7], 5)
