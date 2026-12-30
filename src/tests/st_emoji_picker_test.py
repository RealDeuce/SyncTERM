#!/usr/bin/env python3
"""Emoji picker UI and connected gating through coherent control captures."""
# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
import argparse
import contextlib
import os
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools/testing'))
from syncterm_fixture import fixture, install_suite, click_text, click_cell, cell_at, write_script, SOURCE
from st_migrated_control_test import connection
from st_terminal_conformance_test import Terminal, ESC, tile


def break_picker(root):
    broken = (SOURCE / 'scripts/ui_emoji_picker.wren').read_text(encoding='utf-8').replace(
        '    super.onPaint_()', '    super.onPaint_()\n    Fiber.abort("picker paint fixture")')
    write_script(root, 'ui_emoji_picker', broken)


@contextlib.contextmanager
def unavailable_settings(root):
    path = root / 'syncterm.ini'
    backup = root / 'syncterm.ini.emoji-backup'
    path.rename(backup)
    path.mkdir()
    try:
        yield
    finally:
        path.rmdir()
        backup.rename(path)


RECENTS_FAILURE_CHECK = '''
var failures = Console.entries.where {|row| row[2].contains("Recent emoji were updated for this session") }.toList
if (failures.count != 1 || !failures[0][2].contains("FileError") ||
    Emoji.recent[0].text != "😀") Fiber.abort("recents failure was hidden or repeated")
Host.print("RECENTS-FAILURE-REPORTED")
'''


def wheel_over_search(client, frame, amount):
    y = next(i for i, line in enumerate(frame.lines) if 'Search:' in line)
    x = frame.lines[y].index('Search:')
    m = frame.metadata
    px = m['destination_x'] + (x * m['cell_width'] + m['cell_width'] // 2) * m['destination_width'] // m['plane_width']
    py = m['destination_y'] + (y * m['cell_height'] + m['cell_height'] // 2 + m['pixel_top']) * m['destination_height'] // m['plane_height']
    client.mouse(px, py, action=2, wheel_y=amount)


def picker_row(frame, y):
    search = next(line for line in frame.lines if 'Search:' in line)
    footer = next(line for line in frame.lines if 'Enter Insert' in line)
    return tuple(frame.cell_text(cell_at(frame, x, y))
                 for x in range(search.index('Search:'), footer.rindex('║')))


def scroll_picker(client, frame):
    grid_y = next(i for i, line in enumerate(frame.lines) if 'All emoji' in line)
    expected = picker_row(frame, grid_y + 1)
    wheel_over_search(client, frame, -1)
    frame = client.wait_for(lambda s: picker_row(s, grid_y) == expected)
    check_footer(frame, False, 'grinning face')
    # Respect the native magnitude and leave the logical selection alone,
    # including when it has scrolled off screen.
    expected = picker_row(frame, grid_y + 3)
    wheel_over_search(client, frame, -3)
    frame = client.wait_for(lambda s: picker_row(s, grid_y) == expected)
    check_footer(frame, False, 'grinning face')
    assert '😀' not in frame.text
    # Keyboard navigation brings its selected item back into view.
    client.key('right')
    frame = client.wait_text('grinning face with big eyes')
    assert '😀' in frame.text
    client.key('home')
    frame = client.wait_text('grinning face')
    before = picker_row(frame, grid_y)
    wheel_over_search(client, frame, -100)
    frame = client.wait_for(lambda s: picker_row(s, grid_y) != before and '😀' not in s.text)
    check_footer(frame, False, 'grinning face')
    bottom = picker_row(frame, grid_y)
    dequeued = frame.metadata['events_dequeued']
    wheel_over_search(client, frame, -1)
    frame = client.wait_for(lambda s: s.metadata['events_dequeued'] > dequeued)
    assert picker_row(frame, grid_y) == bottom, 'wheel scrolled past the last full viewport'
    wheel_over_search(client, frame, 100)
    frame = client.wait_text('All emoji')
    check_footer(frame, False, 'grinning face')
    return frame


def check_footer(frame, variants, name):
    y = next(i for i, line in enumerate(frame.lines) if 'Enter Insert' in line)
    line = frame.lines[y]
    left, right = line.index('Enter Insert'), line.rindex('║')
    assert ('F2 Variants' in line) == variants
    background = cell_at(frame, left, y).background
    assert all(cell_at(frame, x, y).background == background for x in range(left, right))
    name_y = y - 1
    if name != 'No matching emoji':
        keywords = frame.lines[name_y][left:right].strip()
        assert keywords.startswith('(') and keywords.endswith(')'), keywords
        name_y -= 1
    assert name in frame.lines[name_y], 'missing highlighted name above keywords'


def check_grid_spacing(frame):
    first = next(i for i, c in enumerate(frame.cells) if frame.cell_text(c) == '😀')
    second = next(i for i, c in enumerate(frame.cells) if frame.cell_text(c) == '😃')
    assert second - first == 3, 'more than one space between two-cell emoji'
    assert frame.cell_text(frame.cells[first - 1]) == ' '
    assert frame.cell_text(frame.cells[first + 2]) == ' '
    assert frame.cells[first - 1].background == frame.cells[first].background
    assert frame.cells[first + 2].background == frame.cells[first].background
    x = first % frame.metadata['columns']
    assert frame.cell_text(frame.cells[first - 2]) == '║', 'missing left padding'
    assert x > 1


def resize_picker(client):
    for columns, rows in ((132, 43), (160, 36), (80, 50), (40, 14), (80, 25)):
        client.grid_resize(columns, rows)
        frame = client.wait_for(lambda s: s.metadata['columns'] == columns
                                and s.metadata['rows'] == rows and 'Insert Emoji' in s.text)
        # One-cell margins on every side, independent of the terminal mode.
        for x, y, glyph in ((1, 1, '╔'), (columns - 2, 1, '╗'),
                            (1, rows - 2, '╚'), (columns - 2, rows - 2, '╝')):
            assert frame.cell_text(cell_at(frame, x, y)) == glyph, (columns, rows, x, y)
        check_footer(frame, False, 'grinning face')
        check_grid_spacing(frame)
        grid_y = next(i for i, line in enumerate(frame.lines) if 'All emoji' in line) + 1
        glyphs = [x for x in range(2, columns - 2)
                  if frame.cell_text(cell_at(frame, x, grid_y)) != ' '
                  and not cell_at(frame, x, grid_y).flags & (1 << 19)]
        assert len(glyphs) == (columns - 5) // 3, (columns, glyphs)
        # A taller screen also expands the grid down to the metadata rows.
        assert frame.cell_text(cell_at(frame, 3, rows - 6)) != ' '
        # Hovering a tile beyond column 80 must select it after reflow.
        x = glyphs[-1]
        m = frame.metadata
        px = m['destination_x'] + (x * m['cell_width'] + m['cell_width'] // 2) * m['destination_width'] // m['plane_width']
        py = m['destination_y'] + (grid_y * m['cell_height'] + m['cell_height'] // 2 + m['pixel_top']) * m['destination_height'] // m['plane_height']
        background = cell_at(frame, x, grid_y).background
        client.mouse(px, py)
        client.wait_for(lambda s: cell_at(s, x, grid_y).background != background)
        client.key('home')
        frame = client.wait_text('grinning face')
    return frame


def menu(executable, reports):
    source = '''
import "syncterm" for Screen, Key, Emoji, Host
import "ui_app" for App
import "ui_input" for TextInput
import "ui_pane" for Pane
import "ui_widget" for Rect
var app = App.new()
app.onError = Fn.new {|fiber| Host.print("EMOJI ERROR: %(fiber.error)") }
var pane = Pane.new()
pane.title = "Emoji input fixture"
pane.bounds = Rect.new(1, 1, 40, 7)
pane.focused = true
var field = TextInput.new()
field.bounds = Rect.new(3, 4, 34, 1)
field.value = "ab"
field.cursor = 1
field.maxLen = 8
pane.add(field)
app.root.add(pane)
app.root.focusedIndex = 0
pane.focusedIndex = 0
app.bind(Key.escape, Fn.new { app.quit() })
app.runSync()
'''
    def prepare(root):
        install_suite(root, source, 'emoji')
    with fixture(executable, settings='AudioModes=0\n', prepare=prepare, reports=reports) as (client, root):
        client.wait_text('Emoji input fixture')
        client.command_key(25)
        frame = client.wait_text('Insert Emoji')
        check_footer(frame, False, 'grinning face')
        check_grid_spacing(frame)
        client.key('f1')
        client.wait_text('search by name')
        client.key('escape')
        client.wait_text('All emoji')
        frame = resize_picker(client)
        frame = scroll_picker(client, frame)
        client.text('bikini')
        client.wait_text('Search: bikini')
        client.key(21, 2)
        client.text('poo')
        frame = client.wait_for(lambda s: 'Search: poo' in s.text and '(bathing, beach, bikini, clothing, pool, suit, swim)' in s.text)
        check_footer(frame, False, 'bikini')
        client.key(21, 2)
        client.text('grinning face')
        frame = client.wait_for(lambda s: 'Search: grinning face' in s.text and 'Search results' in s.text)
        grid_y = next(i for i, line in enumerate(frame.lines) if 'Search results' in line)
        footer_y = next(i for i, line in enumerate(frame.lines) if 'Enter Insert' in line)
        before = frame.lines[grid_y:footer_y]
        dequeued = frame.metadata['events_dequeued']
        wheel_over_search(client, frame, -5)
        frame = client.wait_for(lambda s: s.metadata['events_dequeued'] > dequeued)
        assert frame.lines[grid_y:footer_y] == before, 'a short result list must not scroll or change selection'
        client.key('enter')
        frame = client.wait_text('a😀b')
        assert 'Insert Emoji' not in frame.text
        assert '😀' in (root / 'syncterm.ini').read_text(encoding='utf-8')
        client.command_key(25)
        frame = client.wait_text('Recently used')
        client.text('no such emoji zzqq')
        frame = client.wait_text('No matching emoji')
        check_footer(frame, False, 'No matching emoji')
        client.key('escape')
        client.wait_text('a😀b')
        # Exact gender/tone variants are searchable and remain a single glyph.
        client.command_key(25)
        client.wait_text('Insert Emoji')
        client.text('MAN SHRUGGING: MEDIUM SKIN TONE')
        frame = client.wait_text('man shrugging: medium skin tone')
        check_footer(frame, True, 'man shrugging: medium skin tone')
        # The reverse glyph map shares artwork with the spelling without VS16.
        assert any(frame.cell_text(c) == '🤷🏽‍♂' for c in frame.cells)
        index = next(i for i, c in enumerate(frame.cells) if frame.cell_text(c) == '🤷🏽‍♀')
        m = frame.metadata
        x, y = index % m['columns'], index // m['columns']
        px = m['destination_x'] + (x * m['cell_width'] + m['cell_width'] // 2) * m['destination_width'] // m['plane_width']
        py = m['destination_y'] + (y * m['cell_height'] + m['cell_height'] // 2 + m['pixel_top']) * m['destination_height'] // m['plane_height']
        client.mouse(px, py)
        frame = client.wait_text('woman shrugging: medium skin tone')
        male = next(i for i, c in enumerate(frame.cells) if frame.cell_text(c) == '🤷🏽‍♂')
        click_cell(client, frame, male % m['columns'], male // m['columns'])
        frame = client.wait_text('a😀🤷🏽‍♂b')
        assert '🤷🏽‍♂️' in (root / 'syncterm.ini').read_text(encoding='utf-8')
        client.command_key(25)
        client.wait_text('Insert Emoji')
        client.text('grinning face')
        client.key('enter')
        frame = client.wait_text('That emoji does not fit in this field.')
        assert sum('grinning face' in line for line in frame.lines) >= 2
        client.key('escape')
        client.wait_text('a😀🤷🏽‍♂b')
        # Reopening, then F2 and Escape, returns to the exact recent variant.
        client.command_key(25)
        frame = client.wait_text('Recently used')
        check_footer(frame, True, 'man shrugging: medium skin tone')
        click_text(client, frame, 'F2 Variants')
        client.wait_for(lambda s: 'Variants' in s.text and 'F2 Variants' not in s.text)
        client.key('right')
        client.key('escape')
        client.wait_text('man shrugging: medium skin tone')
        # Compact layouts retain a wrapped highlighted name and clickable actions.
        client.grid_resize(40, 14)
        frame = client.wait_for(lambda s: s.metadata['columns'] == 40 and 'man shrugging:' in s.text and '…)' in s.text)
        assert 'medium skin tone' in frame.text
        check_footer(frame, True, 'man shrugging: medium skin tone')
        long_name = 'couple with heart: person, person, medium-light skin tone, medium-dark skin tone'
        client.key(21, 2)
        client.text(long_name)
        chunks = [long_name[i:i + 36] for i in range(0, len(long_name), 36)]
        def wrapped_name(s):
            footer = next((i for i, line in enumerate(s.lines) if 'Enter Insert' in line), None)
            return footer is not None and all(chunk in s.lines[footer - 1 - len(chunks) + i]
                                             for i, chunk in enumerate(chunks))
        frame = client.wait_for(wrapped_name)
        click_text(client, frame, 'Esc Back')
        client.wait_text('a😀🤷🏽‍♂b')
        client.key('escape')
        client.wait_text('TEST-COMPLETE emoji')

    # Seed both kinds of recents and check every route into the picker.
    for colour in (False, True):
        settings = f"AudioModes=0\nColorEmoji={str(colour).lower()}\n[RecentEmoji]\n1=🧑🏽‍🩰\n2=😀\n"
        checks = """
var colour = COLOUR
var entries = Emoji.entries
if (entries.any {|e| e.text == "🪉" } != colour) Fiber.abort("colour-only base")
if (entries.any {|e| e.text == "🛙" } != colour) Fiber.abort("lighthouse")
var thumb = entries.where {|e| e.text == "🫹" }.toList
if (thumb.count != (colour ? 1 : 0)) Fiber.abort("leftwards thumb sign")
if (colour && !thumb[0].variants.any {|e| e.text == "🫹🏽" }) Fiber.abort("thumb skin tone")
var bunny = entries.where {|e| e.text == "👯" }.toList[0]
if (bunny.variants.any {|e| e.text == "👩🏽‍🐰‍👩🏻" } != colour) Fiber.abort("colour-only variant")
if (Emoji.recent.map {|e| e.text }.join() != (colour ? "🧑🏽‍🩰😀" : "😀")) Fiber.abort("filtered recents")
""".replace('COLOUR', str(colour).lower())
        def prepare_colour(root):
            install_suite(root, source.replace('var app = App.new()', checks + 'var app = App.new()'), 'emoji')
        with fixture(executable, settings=settings, prepare=prepare_colour, reports=reports) as (client, root):
            client.wait_text('Emoji input fixture')
            client.command_key(25)
            client.wait_text('Insert Emoji')
            client.text('ballet dancer')
            if colour:
                client.wait_text('Search results')
                client.key('enter')
                client.wait_text('a🧑🏽‍🩰b')
            else:
                client.wait_text('No matching emoji')
                client.key(21, 2)
                client.text('grinning face')
                client.wait_text('Search results')
                client.key('enter')
                client.wait_text('a😀b')
                assert '🧑🏽‍🩰' in (root / 'syncterm.ini').read_text(encoding='utf-8')
            client.key('escape')
            client.wait_text('TEST-COMPLETE emoji')

    # Recording recents fails after the selected text was inserted once.
    def prepare_recents_failure(root):
        instrumented = source.replace('Emoji, Host', 'Emoji, Host, Console, Mod')
        instrumented = instrumented.replace('app.runSync()', '''
app.bind(112, Mod.command, Fn.new {|event|
  app.openEmojiPicker()
''' + RECENTS_FAILURE_CHECK + '''
})
app.runSync()
''')
        install_suite(root, instrumented, 'emoji')
    with fixture(executable, settings='AudioModes=0\n', prepare=prepare_recents_failure, reports=reports) as (client, root):
        client.wait_text('Emoji input fixture')
        with unavailable_settings(root):
            client.command_key(25)
            client.wait_text('Insert Emoji')
            client.text('grinning face')
            client.key('enter')
            frame = client.wait_for(lambda s: b'EMOJI ERROR:' in client.stderr or
                                    ('a😀b' in s.text and b'RECENTS-FAILURE-REPORTED' in client.stderr))
            assert b'RECENTS-FAILURE-REPORTED' in client.stderr, client.diagnostics()
            assert 'a😀😀b' not in frame.text and 'Insert Emoji' not in frame.text
        client.key('escape')
        client.wait_text('TEST-COMPLETE emoji')

    # A failed picker paint must pop the modal and restore its mouse mask.
    def prepare_failure(root):
        install_suite(root, source.replace(
            'app.onError = Fn.new {|fiber| Host.print("EMOJI ERROR: %(fiber.error)") }',
            '''var mouse = null
app.bind(112, Mod.command, Fn.new {
  mouse = Input.mouseEvents
  app.openEmojiPicker()
})
app.onError = Fn.new {|fiber|
  if (Input.mouseEvents != mouse) Fiber.abort("picker leaked mouse mask")
  Host.print("EXPECTED EMOJI ERROR: %(fiber.error)")
}''').replace('Emoji, Host', 'Emoji, Host, Input, Mod'), 'emoji')
        break_picker(root)
    with fixture(executable, settings='AudioModes=0\n', prepare=prepare_failure, reports=reports) as (client, root):
        client.wait_text('Emoji input fixture')
        client.command_key(25)
        client.text('!')
        client.wait_text('a!b')
        assert b'EXPECTED EMOJI ERROR: picker paint fixture' in client.stderr
        client.key('escape')
        client.wait_text('TEST-COMPLETE emoji')


def connected(executable, reports):
    for encoding in ('UTF-8', 'CP437', 'CP1251'):
        with connection(executable, reports, encoding=encoding, settings='AudioModes=0\n') as (client, root, peer, send):
            terminal = Terminal(client, root, peer, send)
            terminal.case('emoji-picker-' + encoding)
            terminal.exchange(b'LIVE', reset=True)
            client.key(16, 2)
            terminal.input(b'\x10')
            if encoding != 'UTF-8':
                client.command_key(25)
                # Fence the UI without requiring a particular remote Alt-P encoding.
                client.text('~')
                peer.settimeout(10)
                wire = b''
                while not wire.endswith(b'~'):
                    wire += peer.recv(256)
                frame = terminal.exchange()
                assert 'Insert Emoji' not in frame.text
                client.command_key(44)
                frame = client.wait_text('SyncTERM Online Menu')
                assert 'Insert Emoji...' not in frame.text
                client.key('escape')
                # A local edit field reached through Alt-E is UTF-8 even
                # while its parked terminal connection uses a codepage.
                client.command_key(18)
                client.wait_text('Directory: Name')
                client.key('f2')
                client.wait_text('Edit Directory Entry')
                client.key('home')
                client.key('enter')
                client.wait_text('Capture')
                client.command_key(25)
                client.wait_text('Insert Emoji')
                client.text('grinning face')
                client.key('enter')
                client.wait_text('😀')
                client.key('escape')
                client.wait_text('Edit Directory Entry')
                client.key('escape')
                client.wait_text('Directory: Name')
                client.key('escape')
                terminal.exchange()
                continue
            client.command_key(25)
            frame = client.wait_text('Insert Emoji')
            grid_y = next(i for i, line in enumerate(frame.lines) if 'All emoji' in line)
            expected = picker_row(frame, grid_y + 1)
            wheel_over_search(client, frame, -1)
            frame = client.wait_for(lambda s: picker_row(s, grid_y) == expected)
            glyph = next(i for i, c in enumerate(frame.cells) if frame.cell_text(c) == '😀')
            click_cell(client, frame, glyph % frame.metadata['columns'], glyph // frame.metadata['columns'])
            terminal.input('😀'.encode())
            assert '😀' in (root / 'syncterm.ini').read_text(encoding='utf-8')
            frame = terminal.exchange()
            assert 'LIVE' in frame.text and 'Insert Emoji' not in frame.text
            # Reopening starts on the recent tile; Right reaches the same
            # emoji's base tile, rather than skipping ahead in the base grid.
            client.command_key(25)
            client.wait_text('Recently used')
            client.key('right')
            client.key('enter')
            terminal.input('😀'.encode())
            # The online menu provides the same entry.
            client.command_key(44)
            client.wait_text('Insert Emoji...')
            client.key('escape')
            terminal.exchange()
            client.command_key(25)
            client.wait_text('Insert Emoji')
            client.text('woman shrugging: dark skin tone')
            client.wait_text('woman shrugging: dark skin tone')
            client.key('enter')
            terminal.input('🤷🏿‍♀️'.encode())

    # A recents failure must not repeat an already successful transmission.
    def prepare_recents_failure(root):
        instrumented = (SOURCE / 'scripts/emoji_pick.wren').read_text(encoding='utf-8')
        instrumented = instrumented.replace('Input, Conn', 'Input, Conn, Console, Host')
        instrumented = instrumented.replace('    return true\n  }\n}',
                                            RECENTS_FAILURE_CHECK + '\n    return true\n  }\n}')
        write_script(root, 'emoji_pick', instrumented)
    with connection(executable, reports, encoding='UTF-8', settings='AudioModes=0\n',
                    prepare=prepare_recents_failure) as (client, root, peer, send):
        terminal = Terminal(client, root, peer, send)
        terminal.case('emoji-recents-failure')
        terminal.exchange(b'LIVE', reset=True)
        with unavailable_settings(root):
            client.command_key(25)
            client.wait_text('Insert Emoji')
            client.text('grinning face')
            client.key('enter')
            frame = terminal.input('😀'.encode())
            client.wait_for(lambda s: b'RECENTS-FAILURE-REPORTED' in client.stderr)
            assert 'LIVE' in frame.text and 'Insert Emoji' not in frame.text

    # A failed connected picker must release output suspension and input.
    with connection(executable, reports, encoding='UTF-8', settings='AudioModes=0\n',
                    prepare=break_picker) as (client, root, peer, send):
        terminal = Terminal(client, root, peer, send)
        terminal.exchange(b'BEFORE', reset=True)
        client.command_key(25)
        client.key(16, 2)
        terminal.input(b'\x10')
        frame = terminal.exchange(b'AFTER')
        assert 'BEFOREAFTER' in frame.text and 'Insert Emoji' not in frame.text


def localized(executable, reports):
    # This group exercises the POSIX environment-discovery path. Native Windows
    # and macOS discovery is covered separately; locale lookup is tested in C
    # with explicit preferences on every platform.
    os.environ['LC_ALL'] = 'fr_CA.UTF-8'
    os.environ['LANGUAGE'] = 'fr_CA:fr:en'
    with connection(executable, reports, encoding='UTF-8', settings='AudioModes=0\n') as (client, root, peer, send):
        terminal = Terminal(client, root, peer, send)
        terminal.exchange(b'LIVE', reset=True)
        client.command_key(25)
        frame = client.wait_text('visage avec large sourire')
        check_footer(frame, False, 'visage avec large sourire')
        # Regional name override; missing regional names inherit from French.
        client.text('MANETTE DE JEU')
        client.wait_text('manette de jeu')
        client.key('enter')
        terminal.input('🕹️'.encode())
        client.command_key(25)
        client.wait_text('Insert Emoji')
        # A French substring search for "phare" would also match "gyrophare".
        client.text('LIGHTHOUSE')
        frame = client.wait_text('phare')
        check_footer(frame, False, 'phare')
        client.key('enter')
        terminal.input('🛙'.encode())
        client.command_key(25)
        client.wait_text('Insert Emoji')
        client.text('GRINNING FACE')
        client.wait_text('visage avec large sourire')
        client.key('enter')
        terminal.input('😀'.encode())
        client.command_key(25)
        client.wait_text('Insert Emoji')
        client.text('MAN SHRUGGING: MEDIUM SKIN TONE')
        frame = client.wait_text('peau légèrement mate')
        check_footer(frame, True, 'peau légèrement mate')
        client.key('enter')
        terminal.input('🤷🏽‍♂️'.encode())
    with connection(executable, reports, encoding='CP437', settings='AudioModes=0\n') as (client, root, peer, send):
        terminal = Terminal(client, root, peer, send)
        terminal.exchange(b'LIVE', reset=True)
        client.command_key(18)
        client.wait_text('Directory: Name')
        client.key('f2')
        client.wait_text('Edit Directory Entry')
        client.key('home')
        client.key('enter')
        client.wait_text('Capture')
        client.command_key(25)
        client.wait_text('Insert Emoji')
        client.text('MANETTE DE JEU')
        client.wait_text('manette de jeu')
        client.key('enter')
        client.wait_text('🕹')
        client.key('escape')
        client.wait_text('Edit Directory Entry')
        client.key('escape')
        client.wait_text('Directory: Name')
        client.key('escape')
        terminal.exchange()


def check_revision_blank(frame, x, y):
    cell = cell_at(frame, x - 1, y - 1)
    assert frame.cell_text(cell) == ' ' and not cell.flags & (1 << 19)
    assert cell.foreground == 0x800c2238 and cell.background == 0x802d4359
    for phase in (False, True):
        assert set(tile(frame, x, y, alternate=phase)) == {cell.background}


def presentation(executable, reports):
    # Fixed expected presentation widths, independent of the font merger.
    emoji = ['☺️', '☹️', '☠️', '❤️', '☝️', '🕴️', '🕷️', '🛖', '♨️', '🏎️', '✈️',
             '☀️', '☁️', '🌩️', '⛈️', '☂️', '☔', '⚡', '☄️', '💰', '☃️', '⏱️', '🛙']
    text = ['☺︎', '☹︎', '❤︎', '☀︎']
    payload = ''.join(s + '|' for s in emoji + text).encode()
    for height in (8, 14, 16):
        for colour in (False, True):
            settings = (f'AudioModes=0\nCustomRows=25\nCustomColumns=80\nCustomFontHeight={height}\n'
                        f"ColorEmoji={'true' if colour else 'false'}\n")
            with connection(executable, reports, encoding='UTF-8', settings=settings,
                            options='ScreenMode=Custom\n') as (client, root, peer, send):
                terminal = Terminal(client, root, peer, send)
                terminal.case(f'emoji-presentation-{height}-{colour}')
                for _ in range(2):
                    frame = terminal.exchange(payload, reset=True)
                    assert frame.metadata['cell_height'] == height
                    x = 0
                    for i, sequence in enumerate(emoji + text):
                        columns = 2 if i < len(emoji) else 1
                        assert not cell_at(frame, x, 0).flags & (1 << 19), sequence
                        if columns == 2:
                            assert cell_at(frame, x + 1, 0).flags & (1 << 19), sequence
                        assert frame.cell_text(cell_at(frame, x + columns, 0)) == '|', sequence
                        x += columns + 1
                    assert frame.application['cterm.x'] == x + 1
                # The joined dancer has no native or Noto monochrome outline.
                frame = terminal.exchange('🧑🏽‍🩰|'.encode(), reset=True)
                assert frame.cell_text(cell_at(frame, 0, 0)) == '🧑🏽‍🩰'
                assert cell_at(frame, 1, 0).flags & (1 << 19)
                assert frame.cell_text(cell_at(frame, 2, 0)) == '|'
                assert frame.application['cterm.x'] == 4
                cell = cell_at(frame, 0, 0)
                pixels = [frame.primary[y * frame.metadata['plane_width'] + x]
                          for y in range(height) for x in range(16)]
                if colour:
                    assert len(set(pixels)) > 2
                else:
                    for y in range(height):
                        diagonal = 1 + 13 * (y - 1) // (height - 2)
                        for x in range(16):
                            ink = y in (0, height - 1) or x in (0, 15, diagonal, 15 - diagonal)
                            assert pixels[y * 16 + x] == (cell.foreground if ink else cell.background)
                style = b'\x1b[38;2;12;34;56;48;2;45;67;89m'
                for glyph in ('☺️', '1️⃣'):
                    frame = terminal.exchange(b'\x1b[1;79HZA\x1b[1;80H' + style + (glyph + 'B').encode(), reset=True)
                    assert frame.cell_text(cell_at(frame, 78, 0)) == 'Z'
                    assert frame.cell_text(cell_at(frame, 0, 1)).replace('\ufe0f', '') == glyph.replace('\ufe0f', '')
                    assert cell_at(frame, 1, 1).flags & (1 << 19)
                    assert frame.cell_text(cell_at(frame, 2, 1)) == 'B'
                    assert (frame.application['cterm.x'], frame.application['cterm.y']) == (4, 2)
                    check_revision_blank(frame, 80, 1)
                if height == 8:
                    # Unscii's VS15 watch is one cell. Its bare emoji occupies two.
                    frame = terminal.exchange(b'ABC\x1b[1;1H' + style + '⌚︎'.encode(), reset=True)
                    assert (frame.application['cterm.x'], frame.application['cterm.y']) == (2, 1)
                    assert frame.cell_text(cell_at(frame, 0, 0)).rstrip('\ufe0e') == '⌚'
                    assert frame.cell_text(cell_at(frame, 2, 0)) == 'C'
                    check_revision_blank(frame, 2, 1)
    with connection(executable, reports, encoding='CP437', settings='AudioModes=0\n') as (client, root, peer, send):
        frame = Terminal(client, root, peer, send).exchange(b'\xb3A', reset=True)
        assert frame.cell_text(cell_at(frame, 0, 0)) == '│'
        assert frame.cell_text(cell_at(frame, 1, 0)) == 'A'
        assert frame.application['cterm.x'] == 3


def aspect(executable, reports):
    # Pinned Noto Color Emoji 2.057 u1F600 has a 118x112 alpha-ink crop
    # (9,8)-(127,120) in its 136x128 CBDT image. These extents are calculated
    # from that source ratio, cell margins, and 6:5 projection, independently
    # of the generator and emulator. Observe each result in one capture.
    expected = {8: ((8, 8), (10, 8)), 14: ((13, 12), (14, 11)),
                16: ((14, 13), (14, 11))}
    for height in (8, 14, 16):
        for tall in (False, True):
            aspect_x, aspect_y = (640 * 5, 25 * height * 6) if tall else (640, 25 * height)
            settings = (f'AudioModes=0\nColorEmoji=true\nCustomRows=25\nCustomColumns=80\n'
                        f'CustomFontHeight={height}\nCustomAspectWidth={aspect_x}\n'
                        f'CustomAspectHeight={aspect_y}\n')
            with connection(executable, reports, encoding='UTF-8', settings=settings,
                            options='ScreenMode=Custom\n') as (client, root, peer, send):
                terminal = Terminal(client, root, peer, send)
                terminal.case(f'emoji-aspect-{height}-{tall}')
                for _ in range(2):
                    frame = terminal.exchange(ESC + b'[48;2;0;0;0m' + '😀'.encode(), reset=True)
                    assert frame.metadata['cell_height'] == height
                    assert frame.cell_text(cell_at(frame, 0, 0)) == '😀'
                    assert cell_at(frame, 1, 0).flags & (1 << 19)
                    assert (frame.application['cterm.x'], frame.application['cterm.y']) == (3, 1)
                    left, right = tile(frame, 1, 1), tile(frame, 2, 1)
                    ink = [(x, y) for y in range(height) for x in range(16)
                           if ((left if x < 8 else right)[y * 8 + x % 8] & 0xffffff) != 0]
                    assert ink
                    bounds = (max(x for x, _ in ink) - min(x for x, _ in ink) + 1,
                              max(y for _, y in ink) - min(y for _, y in ink) + 1)
                    assert bounds == expected[height][tall], (height, tall, bounds)
                    assert left == tile(frame, 1, 1, alternate=True)
                    assert right == tile(frame, 2, 1, alternate=True)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('executable', type=Path)
    parser.add_argument('group', choices=('menu', 'connected', 'presentation', 'localized', 'aspect'))
    parser.add_argument('--reports', type=Path, required=True)
    args = parser.parse_args()
    globals()[args.group](args.executable, args.reports)

if __name__ == '__main__':
    main()
