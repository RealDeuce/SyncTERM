#!/usr/bin/env python3
"""Exercise the actual external frontend through the control bitmap backend."""
# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
import argparse
import importlib.util
from pathlib import Path
import re
import sys
import threading
from http.server import HTTPServer, BaseHTTPRequestHandler

ROOT = Path(__file__).resolve().parents[1]
PROJECT = ROOT.parents[1]
sys.path.insert(0, str(PROJECT / 'tools/testing'))
from syncterm_fixture import fixture, application, click_text, click_cell, listener, receive, write_script

spec = importlib.util.spec_from_file_location('modern_install', ROOT / 'install.py')
installer = importlib.util.module_from_spec(spec)
spec.loader.exec_module(installer)

ENTRIES = '[Alpha]\nAddress=alpha.example\nComment=First connection\n[München]\nAddress=second.example\n[Zulu]\nAddress=zulu.example\n'


def install(root):
    installer.install(root / 'scripts')
    write_script(root, 'zzz_modern_test_capabilities', """
import "syncterm" for Host
import "syncterm_menu" for Menu
var fonts = Menu.buildOptions.where {|row| row[1] == "Unifont (SyncTERM Unicode)" }.toList
if (fonts.count != 1) Fiber.abort("missing Unifont build option")
Host.print("MODERN-TEST-CAPS %(fonts[0][2]) %(Menu.encryptionAvailable) %(Menu.dosShellAvailable)")
""", 'menu')


def capabilities(client):
    pattern = rb'MODERN-TEST-CAPS (true|false) (true|false) (true|false)'
    client.wait_for(lambda frame: re.search(pattern, client.stderr) is not None)
    return tuple(value == b'true' for value in re.search(pattern, client.stderr).groups())


def settings_categories(client):
    _, encryption, dos_shell = capabilities(client)
    labels = ['Web Lists', 'Connection Defaults', 'Current Screen Mode',
              'Font Management', 'Amiga Font Management', 'Program Settings', 'Themes', 'File Locations',
              'Build Options', 'Licenses']
    if encryption:
        labels.append('List Encryption')
    if dos_shell:
        labels.append('DOS Shell')
    return labels


def button_geometry(frame, rect, foreground=0x2563eb):
    """Check actual label ink and body pixels in one coherent capture."""
    x, y, w, h = rect
    m = frame.metadata
    cw, ch, stride = m['cell_width'], m['cell_height'], m['plane_width']
    left, top, width, height = (x - 1) * cw, (y - 1) * ch, w * cw, h * ch
    ink = [(px, py) for py in range(height) for px in range(width)
           if frame.primary[(top + py) * stride + left + px] & 0xffffff == foreground]
    assert h in (2, 3) and ink, (rect, 'missing label')
    xs, ys = zip(*ink)
    assert abs(min(xs) + max(xs) + 1 - width) <= 2, (rect, 'horizontal', min(xs), max(xs))
    assert abs(min(ys) + max(ys) + 1 - height) <= 3, (rect, 'vertical', min(ys), max(ys))
    for py in (0, height - 1):
        colour = frame.primary[(top + py) * stride + left + width // 2] & 0xffffff
        assert colour in (0xdbeafe, 0x2563eb), (rect, py, hex(colour))


def directory(executable, reports):
    with fixture(executable, entries=ENTRIES, settings='AudioModes=0\n', prepare=install,
                 reports=reports) as (client, root):
        def painted(frame):
            # Wait for the post-composition raster chrome as well as text;
            # inspect both from the same coherent capture.
            m = frame.metadata
            # Sort is the last control decorated, after all table/button ink.
            corner = 6 * m['cell_height'] * m['plane_width'] + 29 * m['cell_width']
            return 'Connection directory' in frame.text and frame.primary[corner] == 0x80f1f5f9
        frame = client.wait_for(painted)
        unifont, _, _ = capabilities(client)
        assert 'MODERN UI' in frame.text and 'Alpha' in frame.text
        # Curved edges need coverage colours, rather than binary cut-outs.
        m = frame.metadata
        px = 1 * m['cell_width'] + 4
        py = 4 * m['cell_height']
        edge = frame.primary[py * m['plane_width'] + px] & 0xffffff
        assert edge not in (0xdbeafe, 0x0f172a), hex(edge)
        for rect in [(2, 5, 15, 3), (2, 9, 15, 3), (2, 20, 15, 3),
                     (69, 1, 10, 3), (20, 7, 8, 2), (30, 7, 8, 2),
                     (20, 23, 9, 2), (31, 23, 10, 2), (66, 23, 13, 2)]:
            button_geometry(frame, rect)
        # Entries fill consecutive lines, with separate name/address columns;
        # the selection's metadata and comment occupy exactly two bottom rows.
        assert 'Name' in frame.lines[8] and 'Address' in frame.lines[8]
        assert 'Alpha' in frame.lines[9][:48] and 'alpha.example' in frame.lines[9][48:]
        assert 'München' in frame.lines[10][:48] and 'second.example' in frame.lines[10][48:]
        assert 'Zulu' in frame.lines[11][:48] and 'zulu.example' in frame.lines[11][48:]
        assert 'Selected connection' in frame.lines[18]
        assert 'Alpha' in frame.lines[19] and 'SSH :22 / Personal' in frame.lines[19]
        assert 'First connection' in frame.lines[20]
        # A faint one-pixel separator occupies the row boundary, with no
        # blank cell row reserved for it.
        sep = (10 * m['cell_height'] - 1) * m['plane_width'] + 47 * m['cell_width']
        assert frame.primary[sep] & 0xffffff == 0xe2e8f0
        reports.mkdir(parents=True, exist_ok=True)
        frame.save_image(reports / 'directory.ppm')
        click_text(client, frame, 'Zulu')
        frame = client.wait_text('zulu.example')
        assert frame.application['session_active'] == 0
        client.key(6, 2)
        client.text('SECOND.EXAMPLE')
        frame = client.wait_text('1 connections')
        assert 'München' in frame.text and 'Zulu' not in frame.text
        client.command_key(25)
        client.wait_text('Insert Emoji')
        client.key('escape')
        client.key('escape')
        client.wait_text('3 connections')
        # Cancel a new record: its creation/deletion must not leave stale handles.
        client.key('insert')
        client.wait_text('New connection')
        client.text('Cancelled')
        client.key('enter')
        client.wait_text('Connection Type')
        client.key('escape')
        frame = client.wait_text('3 connections')
        assert 'Error:' not in frame.text and 'Cancelled' not in frame.text
        assert 'Cancelled' not in (root / 'syncterm.lst').read_text(encoding='utf-8')
        client.key('insert')
        client.wait_text('New connection')
        client.text('Created')
        client.key('enter')
        client.wait_text('Connection Type')
        client.key('enter')
        client.wait_text('Address / device / command')
        client.text('created.example')
        client.key('enter')
        client.wait_text('4 connections')
        saved = (root / 'syncterm.lst').read_text(encoding='utf-8')
        assert '[Created]' in saved and 'created.example' in saved
        # A directory mutation expires old handles; filtering remains usable.
        client.key(6, 2)
        client.text('Alpha')
        frame = client.wait_text('1 connections')
        click_text(client, frame, 'Delete')
        client.wait_text('Delete Alpha?')
        client.key('enter')
        client.wait_text('0 connections')
        client.key('escape')
        client.wait_text('3 connections')
        assert '[Alpha]' not in (root / 'syncterm.lst').read_text(encoding='utf-8')

    entries = ''.join(f'[Card {i:02}]\nAddress=card{i:02}.example\n' for i in range(12))
    with fixture(executable, entries=entries, settings='AudioModes=0\n', prepare=install,
                 reports=reports) as (client, root):
        frame = client.wait_text('Connection directory')
        client.key('end')
        frame = client.wait_for(lambda f: 'Card 11' in f.lines[17])
        assert 'Card 03' in frame.lines[9] and 'Card 10' in frame.lines[16]
        assert 'Selected connection' in frame.lines[18] and 'Card 11' in frame.lines[19]
        m = frame.metadata
        x = 20 * m['cell_width']
        def colour(row):
            return frame.primary[(row * m['cell_height']) * m['plane_width'] + x] & 0xffffff
        assert colour(18) == 0xf1f5f9 and colour(19) == 0xe8eef6
        frame.save_image(reports / 'directory-last-selected.ppm')
        client.key('home')
        frame = client.wait_for(lambda f: 'Card 00' in f.lines[9])
        m = frame.metadata
        px = m['destination_x'] + 22 * m['cell_width'] * m['destination_width'] // m['plane_width']
        py = m['destination_y'] + (11 * m['cell_height'] + m['pixel_top']) * m['destination_height'] // m['plane_height']
        client.mouse(px, py, action=2, wheel_y=-1)
        frame = client.wait_for(lambda f: 'Card 01' in f.lines[9])
        # Wheel scrolling preserves the selection, including its detail panel.
        assert 'Card 00' in frame.lines[19]
        click_text(client, frame, 'Card 02')
        frame = client.wait_for(lambda f: 'Card 02' in f.lines[19])
        assert frame.application['session_active'] == 0
        client.key('page_down')
        client.wait_for(lambda f: 'Card 10' in f.lines[19])
    adaptive_directory(executable, reports, unifont)


def adaptive_directory(executable, reports, unifont):
    long_name = 'B connection name with suffix'
    long_address = 'long-address.for.this.connection.example:2222'
    # Keep identical column widths without requiring optional CJK glyphs.
    wide = '界' if unifont else 'WW'
    wide_address = 'unicode-' + wide * 12 + '.example'
    huge_address = 'e' * 52 + '.example'
    records = [('A compact', 'a.example'), (long_name, 'b.example'),
               ('C long address', long_address), ('D Unicode', wide_address),
               ('E huge address', huge_address)]
    records += [(f'F{i:02}', f'f{i:02}.example') for i in range(12)]
    wrapped_wide = 'u' * 44 + wide * 4 + '.example'
    joined = '👨\u200d💻'
    wrapped_joined = 'j' * 52 + joined + 'z'
    records[5] = ('F00', wrapped_wide)
    records[6] = ('F01 joined', wrapped_joined)
    entries = ''.join(f'[{name}]\nAddress={address}\n'
                      + ('Comment=Expandable entries\n' if i < 5 else '')
                      for i, (name, address) in enumerate(records))
    with fixture(executable, entries=entries, settings='AudioModes=0\n', prepare=install,
                 reports=reports) as (client, root):
        frame = client.wait_text('Connection directory')
        assert 'A compact' in frame.lines[9] and 'a.example' in frame.lines[9]
        assert long_name in frame.lines[10] and 'b.example' in frame.lines[11]
        assert 'C long address' in frame.lines[12] and long_address in frame.lines[13]
        assert 'D Unicode' in frame.lines[14] and wide_address in frame.lines[15]
        click_text(client, frame, long_address)
        frame = client.wait_for(lambda f: 'C long address' in f.lines[19])
        click_text(client, frame, long_name)
        frame = client.wait_for(lambda f: long_name in f.lines[19])
        m = frame.metadata
        for row in (10, 11):
            pixel = (row * m['cell_height'] + m['cell_height'] // 2) * m['plane_width'] + 73 * m['cell_width']
            assert frame.primary[pixel] & 0xffffff == 0xdbeafe
        for row, colour in ((10, 0xdbeafe), (11, 0xe2e8f0)):
            pixel = ((row + 1) * m['cell_height'] - 1) * m['plane_width'] + 60 * m['cell_width']
            assert frame.primary[pixel] & 0xffffff == colour
        client.key('home')
        client.key('page_down')
        frame = client.wait_for(lambda f: 'E huge address' in f.lines[19])
        # An address longer than even the full list width uses continuation
        # lines. Every byte survives; selecting it reveals the whole entry.
        shown = ''.join(frame.lines[y][21:74].rstrip() for y in (16, 17))
        assert shown == huge_address, repr(shown)
        client.key('page_up')
        frame = client.wait_for(lambda f: 'A compact' in f.lines[19])
        m = frame.metadata
        px = m['destination_x'] + 22 * m['cell_width'] * m['destination_width'] // m['plane_width']
        py = m['destination_y'] + (10 * m['cell_height'] + m['pixel_top']) * m['destination_height'] // m['plane_height']
        client.mouse(px, py, action=2, wheel_y=-2)
        frame = client.wait_for(lambda f: 'b.example' in f.lines[9])
        client.key('home')
        frame = client.wait_for(lambda f: 'A compact' in f.lines[9])
        client.mouse(px, py, action=2, wheel_y=-2)
        frame = client.wait_for(lambda f: 'b.example' in f.lines[9])
        # Clicking a continuation line selects the record, and makes its
        # name visible again. Wheel movement itself preserves the selection.
        assert 'A compact' in frame.lines[19]
        click_text(client, frame, 'b.example')
        frame = client.wait_for(lambda f: long_name in f.lines[9])
        assert 'b.example' in frame.lines[10] and long_name in frame.lines[19]
        reports.mkdir(parents=True, exist_ok=True)
        frame.save_image(reports / 'directory-expanded.ppm')
        client.key('end')
        frame = client.wait_for(lambda f: 'F11' in f.lines[19])
        assert 'F11' in frame.lines[17]
        def content(frame, y):
            # Slice by cells, so wide glyphs before the scrollbar cannot
            # shift its metadata glyph into the text being verified.
            width = frame.metadata['columns']
            cells = frame.cells[y * width + 21:y * width + 74]
            return ''.join(frame.cell_text(c) for c in cells if not c.flags & (1 << 19)).rstrip()
        for steps, name, address in [(5, 'F00', wrapped_wide), (6, 'F01 joined', wrapped_joined)]:
            client.key('home')
            for _ in range(steps):
                client.key('down')
            frame = client.wait_for(lambda f: name in f.lines[19])
            assert content(frame, 16) + content(frame, 17) == address
        assert content(frame, 16) == 'j' * 52 and content(frame, 17) == joined + 'z'
        client.key('home')
        client.grid_resize(120, 25)
        frame = client.wait_for(lambda f: f.metadata['columns'] == 120
                               and long_name in f.lines[10] and 'b.example' in f.lines[10])
        assert 'C long address' in frame.lines[11] and long_address in frame.lines[11]
        assert 'D Unicode' in frame.lines[12] and wide_address in frame.lines[12]
        client.grid_resize(80, 25)
        client.wait_for(lambda f: f.metadata['columns'] == 80)
        client.key(6, 2)
        client.text('Expandable')
        frame = client.wait_text('5 connections')
        # Five entries need ten physical rows. The scrollbar is based on
        # rendered height, and its gutter must participate in measuring.
        assert frame.lines[8].index('Address') == 47
        assert long_name in frame.lines[10] and long_address in frame.lines[13]
        client.key(6, 2)
        client.text('A compact')
        frame = client.wait_text('1 connections')
        assert frame.lines[8].index('Address') == 48
        assert 'A compact' in frame.lines[9] and 'a.example' in frame.lines[9]
        client.key('escape')
        client.wait_text('17 connections')


def settings(executable, reports):
    with fixture(executable, entries=ENTRIES, settings='AudioModes=0\n', prepare=install,
                 reports=reports) as (client, root):
        frame = client.wait_text('Connection directory')
        click_text(client, frame, 'Settings')
        labels = settings_categories(client)
        last = len(labels) - 1
        pitch = 3 if len(labels) > 10 else 4
        def painted_settings(frame):
            m = frame.metadata
            corner = ((5 + last // 2 * pitch) * m['cell_height'] * m['plane_width']
                      + (19 + last % 2 * 30) * m['cell_width'])
            return 'Choose a settings category' in frame.text and frame.primary[corner] == 0x80f1f5f9
        frame = client.wait_for(painted_settings)
        for index, label in enumerate(labels):
            assert label in frame.text
            row, col = divmod(index, 2)
            button_geometry(frame, (20 + col * 30, 6 + row * pitch, 28, 3),
                            0xffffff if index == 0 else 0x2563eb)
        assert ('List Encryption' in frame.text) == ('List Encryption' in labels)
        reports.mkdir(parents=True, exist_ok=True)
        frame.save_image(reports / 'settings.ppm')
        click_text(client, frame, 'Amiga Font Management')
        frame = client.wait_text('Install a font family...')
        client.key('escape')
        frame = client.wait_text('Choose a settings category')
        click_text(client, frame, 'Program Settings')
        frame = client.wait_text('Prompt to Save')
        click_text(client, frame, 'Prompt to Save')
        client.key('escape')
        frame = client.wait_text('Choose a settings category')
        assert 'PromptSave=false' in (root / 'syncterm.ini').read_text(encoding='utf-8')
        click_text(client, frame, 'Licenses')
        client.wait_text('Unicode data')
        client.key('escape')
        client.wait_text('Choose a settings category')
        client.key('escape')
        frame = client.wait_text('Connection directory')
        assert 'Alpha' in frame.text and 'Error:' not in frame.text
        client.close()
        with application(executable, root, reports=reports) as restarted:
            frame = restarted.wait_text('Connection directory')
            click_text(restarted, frame, 'Settings')
            frame = restarted.wait_text('Choose a settings category')
            click_text(restarted, frame, 'Program Settings')
            frame = restarted.wait_text('Prompt to Save')
            assert any('Prompt to Save' in line and 'No' in line for line in frame.lines)
            restarted.key('escape')


def connection(executable, reports):
    with listener() as server:
        entries = f'[Local]\nConnectionType=Raw\nAddress=127.0.0.1\nPort={server.getsockname()[1]}\n'
        with fixture(executable, entries=entries, settings='AudioModes=0\n', prepare=install,
                     reports=reports) as (client, root):
            frame = client.wait_text('Connection directory')
            for y, row in enumerate(frame.lines):
                match = re.search(r'\bConnect\b', row)
                if match:
                    click_cell(client, frame, match.start() + 2, y)
                    break
            with server.accept()[0] as peer:
                peer.sendall(b'ADDON-SESSION')
                client.wait_text('ADDON-SESSION')
                client.command_key(18)
                frame = client.wait_text('SESSION DIRECTORY')
                assert 'Edit entry' in frame.text and 'Local' in frame.text
                click_text(client, frame, 'Return')
                client.wait_text('ADDON-SESSION')
                client.text('returned')
                receive(peer, b'returned')
            client.wait_text('Connection directory')


def recovery(executable, reports):
    with fixture(executable, settings='AudioModes=0\n', prepare=install, reports=reports) as (client, root):
        frame = client.wait_text('Your directory is empty.')
        assert '0 connections' in frame.text
        client.key('f1')
        client.wait_text('Use Directory and Settings')
        client.key('escape')
        client.physical_key(41, True, 2)
        client.physical_key(41, False, 2)
        client.wait_text('(main_menu) wren>')
        client.key('escape')
        client.wait_text('Your directory is empty.')
        client.close()
        installer.uninstall(root / 'scripts')
        with application(executable, root, reports=reports) as restored:
            frame = restored.wait_text('Directory: Name')
            assert 'MODERN UI' not in frame.text
    with fixture(executable, settings='AudioModes=0\nScreenMode=Custom\nCustomRows=18\nCustomColumns=40\nCustomFontHeight=16\n',
                 prepare=install, reports=reports) as (client, root):
        frame = client.wait_text('Modern UI needs 72 columns')
        assert frame.metadata['columns'] == 40
        client.key('enter')
        frame = client.wait_text('Connection directory')
        assert frame.metadata['columns'] == 80 and frame.metadata['rows'] == 25
    with fixture(executable, entries=ENTRIES, settings='AudioModes=0\n', extra=('-S',),
                 prepare=install, reports=reports) as (client, root):
        frame = client.wait_text('Connection directory')
        assert 'SAFE MODE' in frame.text
        original = (root / 'syncterm.lst').read_bytes()
        client.key('insert')
        client.wait_text('Directory changes are disabled')
        client.key('enter')
        client.wait_text('Connection directory')
        assert (root / 'syncterm.lst').read_bytes() == original
    for font_height in (8, 14):
        mode = ('AudioModes=0\nScreenMode=Custom\nCustomRows=24\nCustomColumns=72\n'
                f'CustomFontHeight={font_height}\n')
        with fixture(executable, entries=ENTRIES, settings=mode, prepare=install,
                     reports=reports) as (client, root):
            def directory_painted(frame):
                m = frame.metadata
                corner = 6 * m['cell_height'] * m['plane_width'] + 29 * m['cell_width']
                return 'Connection directory' in frame.text and frame.primary[corner] == 0x80f1f5f9
            frame = client.wait_for(directory_painted)
            assert 'Alpha' in frame.lines[9][:44] and 'alpha.example' in frame.lines[9][44:]
            assert 'München' in frame.lines[10] and 'Zulu' in frame.lines[11]
            assert 'Selected connection' in frame.lines[17]
            assert 'Alpha' in frame.lines[18] and 'SSH :22 / Personal' in frame.lines[18]
            assert 'First connection' in frame.lines[19] and '3 connections' in frame.lines[23]
            for rect in [(20, 7, 8, 2), (30, 7, 8, 2), (20, 22, 9, 2),
                         (31, 22, 10, 2), (58, 22, 13, 2)]:
                button_geometry(frame, rect)
            if font_height == 8:
                # The p descender reaches the last scanline of this font.
                # A separator must leave those foreground pixels intact.
                m = frame.metadata
                y = 10 * m['cell_height'] - 1
                ink = [frame.primary[y * m['plane_width'] + x] & 0xffffff
                       for x in range(21 * m['cell_width'], 26 * m['cell_width'])]
                assert 0x2563eb in ink
            click_text(client, frame, 'Settings')
            labels = settings_categories(client)
            last = len(labels) - 1
            pitch = 3 if len(labels) > 10 else 4
            def painted(frame):
                m = frame.metadata
                corner = ((4 + last // 2 * pitch) * m['cell_height'] * m['plane_width']
                          + (19 + last % 2 * 26) * m['cell_width'])
                return 'Choose a settings category' in frame.lines[23] and frame.primary[corner] == 0x80f1f5f9
            frame = client.wait_for(painted)
            for index, label in enumerate(labels):
                assert label in frame.text
                row, col = divmod(index, 2)
                button_geometry(frame, (20 + col * 26, 5 + row * pitch, 24, 3),
                                0xffffff if index == 0 else 0x2563eb)
            # The final row remains fully above the status bar in either build.
            final_label_row = 5 + last // 2 * pitch
            assert final_label_row < 23 and labels[-1] in frame.lines[final_label_row]


def web_list(executable, reports):
    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            body = b'[Fetched web entry]\nAddress=downloaded.example\n'
            self.send_response(200)
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        def log_message(self, *args):
            pass
    server = HTTPServer(('127.0.0.1', 0), Handler)
    worker = threading.Thread(target=server.serve_forever, kwargs={'poll_interval': 0.05})
    worker.start()
    try:
        with fixture(executable, entries=ENTRIES, settings='AudioModes=0\n', prepare=install,
                     reports=reports) as (client, root):
            frame = client.wait_text('Connection directory')
            click_text(client, frame, 'Settings')
            frame = client.wait_text('Choose a settings category')
            click_text(client, frame, 'Web Lists')
            client.wait_text('INS Add')
            client.key('enter')
            client.wait_text('Add Web List')
            client.key('enter')
            client.wait_text('http://syncterm.bbsdev.net/syncterm.lst')
            client.text(f'http://127.0.0.1:{server.server_port}/list')
            client.key('enter')
            client.wait_for(lambda s: 'SyncTERM BBS List' in s.text and 'Add Web List' not in s.text)
            client.key('escape')
            frame = client.wait_for(lambda s: 'Choose a settings category' in s.text
                                   and 'SyncTERM BBS List' not in s.text)
            click_text(client, frame, 'Directory')
            frame = client.wait_text('4 connections')
            # Find the fetched entry through the public search after reload.
            client.key(6, 2)
            client.text('Fetched web entry')
            frame = client.wait_text('1 connections')
            assert 'Fetched web entry' in frame.text and 'Error:' not in frame.text
            assert '[WebLists]' in (root / 'syncterm.ini').read_text(encoding='utf-8')
    finally:
        server.shutdown()
        server.server_close()
        worker.join(timeout=5)
        assert not worker.is_alive()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('executable', type=Path)
    parser.add_argument('case', choices=('directory', 'settings', 'connection', 'recovery', 'web_list'))
    parser.add_argument('--reports', type=Path, required=True)
    args = parser.parse_args()
    globals()[args.case](args.executable, args.reports)


if __name__ == '__main__':
    main()
