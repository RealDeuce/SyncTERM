#!/usr/bin/env python3
"""Application and rendering regressions migrated from embedded C harnesses."""
# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
import argparse
import contextlib
import hashlib
import json
import re
import select
import socket
import struct
import subprocess
import tempfile
import threading
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "testing"))
from syncterm_control import ProtocolError, COMMAND, SHIFT
from syncterm_fixture import (SOURCE, application, cell_at, check_centered_choice, check_pixel_planes,
                              click_text, fixture,
                              environment, install_suite, listener, receive, write_script)

SUITES = {
    "draw": ("ui_draw_test", "UiDrawTest", "run"),
    "widget": ("ui_widget_test", "UiWidgetTest", "run"),
    "radio": ("ui_radio_test", "UiRadioTest", "run"),
    "input": ("ui_input_test", "UiInputTest", "run"),
    "form": ("ui_form_test", "UiFormTest", "run"),
    "color": ("ui_color_picker_test", "UiColorPickerTest", "run"),
    "menubar": ("ui_menubar_test", "UiMenubarTest", "run"),
    "spinbox": ("ui_spinbox_test", "UiSpinboxTest", "run"),
    "popup": ("ui_popup_test", "UiPopupTest", "run"),
    "help": ("ui_help_test", "UiHelpTest", "run"),
    "progress": ("ui_progress_test", "UiProgressTest", "run"),
    "menu": ("menu_ui_test", "MenuUiTest", "run"),
    "logview": ("ui_logview_test", "UiLogviewTest", "run"),
    "console": ("wren_console_test", "WrenConsoleTest", "run"),
    "main_menu_address": ("main_menu_test", "MenuTest", "run"),
    "settings": ("menu_settings_ui_test", "SettingsMenuTest", "run"),
    "entry_editor": ("menu_bbs_editor_test", "MenuTest", "run"),
    "list": ("ui_list_test", "UiListTest", "run"),
    "style": ("ui_style_test", "UiStyleTest", "run"),
    "theme_indicator": ("menu_theme_editor_test", "MenuTest", "runIndicatorTests"),
    "button": ("ui_button_test", "UiButtonTest", "run"),
    "checkbox": ("ui_checkbox_test", "UiCheckboxTest", "run"),
    "date": ("ui_date_picker_test", "UiDatePickerTest", "run"),
    "palette": ("menu_palette_picker_test", "MenuPalettePickerTest", "runAudit"),
    "statusbar": ("ui_statusbar_test", "UiStatusbarTest", "run"),
    "pixels": ("pixel_vm_test", "PixelVmTest", "run"),
}


def wren_suite(executable, name, reports):
    module, klass, method = SUITES[name]

    def prepare(root):
        write_script(root, module, (SOURCE / "scripts" / (module + ".wren")).read_text(encoding="utf-8"))
        source = 'import "syncterm_menu" for Menu\nif (Menu.load(null) != null) Fiber.abort("fixture load")\n'
        source += f'import "{module}" for {klass}\nvar result = {klass}.{method}()\n'
        if name != "settings":
            source += '''
import "syncterm" for Console, Host
for (entry in Console) if (entry[2].contains("FAIL")) Host.print(entry[2] + "\n")
if (!(result is List) || result.count != 2 || result[0] <= 0 || result[1] != 0) {
  Fiber.abort("suite failed: %(result)")
}
Host.print("Assertions: %(result[0]) passed, %(result[1]) failed\n")
'''
        install_suite(root, source, name)
        if name == "pixels":
            write_script(root, "zzz_pixel_contract", '''
import "pixel_vm_test" for PixelVmTest
import "syncterm" for Host
var result = PixelVmTest.run()
if (result[0] <= 0 || result[1] != 0) Fiber.abort("picker pixel contracts: %(result)")
Host.print("PICKER-PIXELS-PASS")
''', "picker")

    with fixture(executable, entries="[Existing]\nAddress=existing.example\n",
                 prepare=prepare, reports=reports) as (client, root):
        if name == "console":
            client.wait_text("(main_menu) wren>")
            client.text("/edit Aé一Z")
            for key in ("left", "backspace", "left", "right", "left", "delete"):
                client.key(key)
            client.text("Ω")
            client.key("enter")
            client.text("/edit keep éword")
            client.key(23, 2)
            client.text("done")
            client.key("enter")
            client.key("escape")
        client.wait_text("TEST-COMPLETE " + name)
        if name == "pixels":
            assert b"PICKER-PIXELS-PASS" in client.stderr


def square_canvas(width, height):
    """Custom raster with 8×8 entry cells and square display pixels."""
    return (f"CustomColumns={width // 8}\nCustomRows={height // 8}\nCustomFontHeight=8\n"
            f"CustomAspectWidth={width}\nCustomAspectHeight={height}\n")


@contextlib.contextmanager
def connection(executable, reports, *, encoding="CP437", options="", settings="", script=None,
               menu_grid=None, prepare=None, hide_popups=True, extra=(), transport="Raw"):
    with listener() as server:
        entries = (f"[Capture]\nConnectionType={transport}\nAddress=127.0.0.1\n"
                   f"Port={server.getsockname()[1]}\nScreenMode=80x25\n"
                   f"NoStatus=true\nHidePopups={str(hide_popups).lower()}\nForceLCF=true\nRIP=Off\n"
                   + (f"Encoding={encoding}\n" if encoding is not None else "") + options)
        with fixture(executable, entries=entries, settings=settings, script=script,
                     reports=reports, prepare=prepare, quiet=hide_popups, extra=extra) as (client, root):
            client.wait_text("Capture")
            if menu_grid:
                client.grid_resize(*menu_grid)
                client.wait_for(lambda s: (s.metadata["columns"], s.metadata["rows"]) == menu_grid)
            client.key("enter")
            with server.accept()[0] as peer:
                peer.settimeout(10)
                client.wait_for(lambda s: s.application.get("connected") == 1)
                def send(data):
                    with (root / "wire.bin").open("ab") as stream:
                        stream.write(data)
                    peer.sendall(data)
                yield client, root, peer, send
            client.wait_for(lambda s: s.application.get("session_active") == 0)
            client.wait_text("Directory: Name")


def terminal(executable, encoding, reports):
    # Screen contents and terminal state must describe the same capture.
    for expanded in (False, True):
        with connection(executable, reports, encoding=encoding,
                        options=f"LFExpand={'true' if expanded else 'false'}\nBPSRate=9600\n") as (client, root, peer, send):
            send(b"\x1bP$q*r\x1b\\")
            receive(peer, b"\x1bP1$r;6*r\x1b\\", root / "wire.bin")
            for reset in (b"", b"\x1bc"):
                send(reset + b"\x1b[2J\x1b[HAB\nC\r\nD\x1b[0m")
                frame = client.wait_for(lambda s: s.lines[2].startswith("D"))
                assert frame.lines[0].startswith("AB")
                assert frame.lines[1][0 if expanded else 2] == "C"
                assert frame.application["cterm.x"] == 2 and frame.application["cterm.y"] == 3
            # DSR goes through the actual connection, not a substituted callback.
            send(b"\x1b[6n")
            receive(peer, b"\x1b[3;2R", root / "wire.bin")
            # NBSP + ZWNJ newsletter padding at the right margin. CP437
            # sends plain NBSP. Both must leave the same blank cells.
            padding = ("\u00a0\u200c".encode() if encoding == "UTF-8" else b"\xff")
            send(b"\x1bc\x1b[?25l\x1b[1;79H\x1b[44m" + padding * 2 + b"X\x1b[6n")
            receive(peer, b"\x1b[2;2R", root / "wire.bin")
            frame = client.capture()
            assert (frame.application["cterm.x"], frame.application["cterm.y"]) == (2, 2)
            assert frame.lines[1].startswith("X")
            for x in (78, 79):
                cell = cell_at(frame, x, 0)
                assert cell.glyph == 255 and cell.background == 20, (encoding, cell)
                for y in range(16):
                    start = (frame.metadata["pixel_top"] + y) * frame.metadata["plane_width"] + x * 8
                    for plane in (frame.primary, frame.alternate):
                        assert all(pixel == 20 for pixel in plane[start:start + 8])
            # Reset preserves local profile policy and configured output speed.
            send(b"\x1bP$q*r\x1b\\")
            receive(peer, b"\x1bP1$r;6*r\x1b\\", root / "wire.bin")


def cterm_reset(executable, encoding, reports):
    source = '''
import "syncterm" for CTerm, Conn, Hook, Key, Error
var resets = 0
Hook.onWire(35) {|byte|
  Conn.sendText("RESET-STAGED")
  return true
}
Hook.onKey(Key.f10) {|event|
  var result = CTerm.reset()
  if (result is Error) Fiber.abort(result)
  resets = resets + 1
  Conn.sendText("RESET-DONE-%(resets)")
  return true
}
Hook.onInput(88) {|scalar|
  var result = CTerm.reset()
  if (result is Error) Fiber.abort(result)
  Conn.sendText("RESET-HOOK")
  return true
}
Conn.sendText("RESET-READY")
'''
    for rip in ("Off", "RIPv1"):
        with connection(executable, reports, encoding=encoding, script=source,
                        options=f"RIP={rip}\n") as (client, root, peer, send):
            receive(peer, b"RESET-READY", root / "wire.bin")
            send(b"\x1b[2J\x1b[HKEEP\x1b[31m\x1b[3;20r\x1b[?2004h\x1b[5;6H\x1b]0;unfinished#")
            receive(peer, b"RESET-STAGED", root / "wire.bin")
            client.key("f10")
            receive(peer, b"RESET-DONE-1", root / "wire.bin")
            send(b"Z\x1b[6n")
            receive(peer, b"\x1b[1;2R", root / "wire.bin")
            frame = client.wait_for(lambda f: f.lines[0].startswith("ZEEP"))
            assert frame.application["cterm.top_margin"] == 1 and frame.application["cterm.bottom_margin"] == 25
            assert frame.application["cterm.ext_attr.bracket_paste"] == 0
            assert frame.application["cterm.x"] == 2 and frame.application["cterm.y"] == 1
            cell = cell_at(frame, 0, 0)
            def rgb(word):
                return word & 0xffffff if word & 0x80000000 else frame.palette[word]
            assert rgb(cell.foreground) == 0xa8a8a8
            assert rgb(cell.background) == 0
            assert (frame.metadata["columns"], frame.metadata["rows"]) == (80, 25)
            # Reset finishes a partial decoder without treating raw bytes as Wren text.
            send(b"\x1b[2;5H" + (b"\xe2\x82" if encoding == "UTF-8" else b"\x82") + b"#")
            receive(peer, b"RESET-STAGED", root / "wire.bin")
            client.key("f10")
            receive(peer, b"RESET-DONE-2", root / "wire.bin")
            send(b"Y\x1b[6n")
            receive(peer, b"\x1b[1;2R", root / "wire.bin")
            frame = client.wait_for(lambda f: f.lines[0].startswith("YEEP"))
            replacement = cell_at(frame, 4, 1)
            if encoding == "UTF-8":
                # The presentation font's boxed-cross .decodeerror has no text
                # mapping. Check its independently specified 8x16 raster; glyph
                # ordinals vary with the bundled base bank's coverage.
                assert replacement.glyph_font == 0 and frame.cell_text(replacement) == ""
                assert (frame.metadata["cell_width"], frame.metadata["cell_height"]) == (8, 16)
                rows = (0xff, 0xc3, 0xc3, 0xc3, 0xa5, 0xa5, 0xa5, 0x99,
                        0x99, 0x99, 0x99, 0x99, 0x99, 0xa5, 0xa5, 0xff)
                for y, bits in enumerate(rows):
                    for x in range(8):
                        index = (16 + y + frame.metadata["pixel_top"]) * frame.metadata["plane_width"] + 32 + x
                        expected = replacement.foreground if bits & (0x80 >> x) else replacement.background
                        assert frame.primary[index] == expected, (rip, x, y)
            else:
                assert frame.cell_text(replacement) == "é"
            assert frame.application["cterm.encoding"] == (1 if encoding == "CP437" and rip == "Off" else 0)
            # Reset from onInput runs within native input dispatch, including RIP.
            send(b"\x1b[4;5HXQ\x1b[6n")
            # Both replies may arrive in one recv; validate their order
            # together rather than discarding a coalesced cursor reply.
            receive(peer, b"RESET-HOOK\x1b[1;2R", root / "wire.bin")
            frame = client.wait_for(lambda f: f.lines[0].startswith("QEEP"))
            assert frame.application["cterm.x"] == 2 and frame.application["cterm.y"] == 1
            if rip != "Off":
                # Native finish dispatches a buffered RIP_DEFINE through the
                # existing menu-VM prompt before rebuilding the RIP engine.
                send(b"\r!|1D00000TMP,5:?Reset prompt?Start#")
                receive(peer, b"RESET-STAGED", root / "wire.bin")
                client.key("f10")
                client.wait_text("Reset prompt")
                client.key("enter")
                receive(peer, b"RESET-DONE-3", root / "wire.bin")
                send(b"\x1b[6n")
                receive(peer, b"\x1b[1;1R", root / "wire.bin")


def local_echo(executable, encoding, reports):
    script = """
import "syncterm" for Conn, Hook
Hook.onInput(64) {|scalar|
  Conn.sendText("SCRIPT-OUTPUT")
  return true
}
Hook.onInput(126) {|scalar|
  Conn.paste()
  return true
}
"""
    with connection(executable, reports, encoding=encoding, options="LocalEcho=On\n", script=script) as (client, root, peer, send):
        def query(command, expected):
            send(command + b"\x1b[12$p")
            receive(peer, b"\x1b[12;" + expected + b"$y", root / "wire.bin")

        query(b"@", b"2")
        # The hook saw the host's @. An echoed @ bypasses the hook, and
        # script output and terminal replies never enter the local display.
        client.text("@")
        receive(peer, b"@")
        frame = client.wait_text("@")
        assert "SCRIPT-OUTPUT" not in frame.text
        client.text("caf\u00e9")
        receive(peer, "caf\u00e9".encode("cp437" if encoding == "CP437" else "utf-8"))
        client.wait_text("caf\u00e9")
        send(b"\x1b[6;3HM\x1b[")
        client.wait_for(lambda s: s.lines[5][2] == "M")
        client.key("escape")
        client.text("[A")
        receive(peer, b"\x1b[A")
        client.text("K")
        receive(peer, b"K")
        client.wait_for(lambda s: s.lines[4][3] == "K")
        send(b"2JHOST")
        client.wait_for(lambda s: "HOST" in s.text and "caf\u00e9" not in s.text)
        client.key("escape")
        client.text("]0;unfinished")
        receive(peer, b"\x1b]0;unfinished")
        query(b"\x1b[12h", b"1")
        client.text("invisible")
        receive(peer, b"invisible")
        query(b"\x1bc", b"2")
        client.text("visible")
        receive(peer, b"visible")
        frame = client.wait_text("visible")
        assert "invisible" not in frame.text
        send(b"\x1b[?2004h")
        query(b"", b"2")
        client.clipboard("PASTE")
        client.key("insert", 1)
        receive(peer, b"\x1b[200~PASTE\x1b[201~")
        frame = client.wait_text("visiblePASTE")
        assert frame.text.count("PASTE") == 1
        client.clipboard("N")
        send(b"~\x1b[6n")
        receive(peer, b"\x1b[200~N\x1b[201~\x1b[1;14R")
        client.wait_text("visiblePASTEN")


def telnet_echo(executable, reports):
    will, wont, do, dont = (bytes([255, cmd, 1]) for cmd in (251, 252, 253, 254))
    query = b"\x1b[12$p"
    on, off = b"\x1b[12l", b"\x1b[12h"
    half, full = b"\x1b[12;2$y", b"\x1b[12;1$y"
    startup = bytes.fromhex("ff fb 03 ff fd 03 ff fb 00 ff fd 00")

    lease_script = """
import "syncterm" for Conn, Hook, Key, Session
var lease
Hook.onKey(Key.f10) {|event|
  lease = Session.current.claimWire()
  lease.sendBytes("LEASE")
  return true
}
Hook.onKey(Key.f9) {|event|
  lease.release()
  Conn.sendText("RELEASED")
  return true
}
"""
    for preference, deferred in ((None, False), ("Default", False), ("Off", False), ("On", False), (None, True)):
        options = f"TelnetDeferNegotiate={str(deferred).lower()}\n"
        if preference is not None:
            options += f"LocalEcho={preference}\n"
        with connection(executable, reports, options=options, transport="Telnet", script=lease_script) as (client, root, peer, send):
            def expect(expected):
                wire = b""
                while len(wire) < len(expected):
                    part = peer.recv(len(expected) - len(wire))
                    assert part, wire
                    wire += part
                assert wire == expected, (wire, expected)

            if deferred:
                send(query)
                expect(full)
                send(on + bytes([255, 241]) + query)  # IAC NOP triggers deferred startup.
                expect(startup + half)
                send(will + query)
                expect(do + full)
            elif preference == "On":
                send(query)
                expect(startup + half)
                send(will + query)
                expect(do + full)
            else:
                expect(startup + do)
                send(query)
                expect(full)
                send(wont + query)
                expect(half)
                send(will + query)
                expect(do + full)

            # STATUS sees ECHO in input order, even if two requests and changes
            # to the worker-owned SGA state arrive in the same socket read.
            enable_status = bytes.fromhex("ff fd 05")
            request_status = bytes.fromhex("ff fa 05 01 ff f0")
            send(enable_status)
            expect(bytes.fromhex("ff fb 05"))
            send(wont + request_status + bytes.fromhex("ff fb 03") + will + request_status)
            expect(dont + bytes.fromhex("ff fa 05 00 fb 05 ff f0") +
                   do + bytes.fromhex("ff fa 05 00 fd 01 fd 03 fb 05 ff f0"))
            send(bytes.fromhex("ff fe 05") + request_status + query)
            expect(bytes.fromhex("ff fc 05") + full)

            # Reversal while DONT is outstanding. Only the newest mode is
            # displayed, even when the earlier WONT and a query arrive together.
            send(on + off + query)
            expect(dont + full)
            send(wont + query)
            expect(do + full)
            send(will + will + query)
            expect(full)
            send(on + off + on + query)
            expect(dont + half)
            send(wont + query)
            expect(half)
            # Reverse a DO before acknowledgment, then return to the settled
            # baseline with RIS. IAC parser state can span socket reads.
            send(off + on + query)
            expect(do + half)
            for byte in will:
                send(bytes([byte]))
            send(query)
            expect(dont + half)
            send(wont + query)
            expect(half)
            client.text("local")
            expect(b"local")
            client.wait_text("local")
            send(will + off + b"\x1bc" + query)
            expect(do + full)
            client.key("f10")
            expect(b"LEASE")
            send(wont)
            expect(dont)
            client.key("f9")
            expect(b"RELEASED")
            send(query)
            expect(half)


def status(executable, encoding, reports):
    cases = ((b"M\x1b[2$~\x1b[1$}S\x1b[0$}N", "MN", "S", 2),
             (b"M\x1b[2$~\x1b[1$}S\x1b[1$~N", "MN", " ", 1),
             (b"M\x1b[2$~\x1b[1$}S\x1b[0$~N\x1b[2$~\x1b[1$}T\x1b[0$}O", "MNO", "T", 2))
    with connection(executable, reports, encoding=encoding,
                    options="NoStatus=false\n") as (client, root, peer, send):
        for stream, text, status_text, display_type in cases:
            send(b"\x1bc\x1b[2J\x1b[H" + stream + b"\x1b[0m")
            frame = client.wait_for(lambda s: s.lines[0].startswith(text)
                                    and s.application.get("cterm.status_display") == display_type)
            assert frame.cell_text(cell_at(frame, 0, 24)) == status_text


def rendering(executable, encoding, reports):
    with connection(executable, reports, encoding=encoding) as (client, root, peer, send):
        for style in range(1, 5):
            send(f"\x1b[{style} qPrompt\r\n".encode())
            frame = client.wait_for(lambda s: s.metadata["cursor_blink"] == style % 2
                                    and s.metadata["cursor_start"] == (0 if style <= 2 else 14))
            assert frame.metadata["cursor_end"] == 15 and frame.metadata["cursor_visible"]
        send(b"\x1b[?25l\x1b[2J\x1b[H\x1b[0;5;41mX\x1b[0m")
        frame = client.wait_for(lambda s: s.primary != s.alternate)
        for milliseconds in (1000, 1266):
            client.presentation_time(milliseconds)
            phase = client.capture()
            if milliseconds == 1000:
                first = phase
            else:
                assert first.cells == phase.cells and first.primary == phase.primary
                assert first.alternate == phase.alternate and first.rgb != phase.rgb
        art = client.art_checksums()
        assert set(art) == {"blink_on", "blink_off"} and art["blink_on"] != art["blink_off"]
        client.presentation_time(1000)
        client.resize(777, 611)
        assert client.art_checksums() == art
        # Rectangular checksum distinguishes BlinkBG and returns to its baseline.
        replies = []
        for mode in (b"", b"\x1b[?33h", b"\x1b[?33l"):
            send(mode + b"\x1b[1;1H\x1b[0;5;41m \x1b[1;1;1;1;1;1*y")
            reply = receive(peer, b"\x1b\\", root / "wire.bin")
            replies.append(reply)
        assert replies[0] != replies[1] and replies[0] == replies[2]
        client.presentation_time()
        # Exact black letterboxing and drawable geometry use composed RGB.
        frame = client.capture()
        m = frame.metadata
        assert (m["output_width"], m["output_height"]) == (777, 611)
        for y in range(m["output_height"]):
            if y < m["destination_y"] or y >= m["destination_y"] + m["destination_height"]:
                assert not any(frame.rgb[y * 777:(y + 1) * 777])


def art_checksums(executable, reports):
    def expected(frame):
        def pack(words):
            return struct.pack(f"<{len(words)}I", *words)

        palette = pack(frame.palette)
        return {"blink_on": hashlib.sha256(pack(frame.primary) + palette).hexdigest(),
                "blink_off": hashlib.sha256(pack(frame.alternate) + palette).hexdigest()}

    for mode in ("Prestel", "BBCMicro7"):
        with connection(executable, reports, options=f"ScreenMode={mode}\n",
                        encoding=None) as (client, root, peer, send):
            field = "cterm.prestel_reveal"
            send(b"\x0cPLAIN")
            plain = expected(client.wait_text("PLAIN"))
            assert plain["blink_on"] == plain["blink_off"]
            assert client.art_checksums() == {"concealed": plain, "revealed": plain}

            # Flash B, then draw a steady concealed S. The two effects are independent.
            send(b"\x0c\x88B\x89\x98S\r\nDONE")
            concealed = client.wait_text("DONE")
            assert concealed.application[field] == 0
            client.key("f3")
            revealed = client.wait_for(lambda s: s.application.get(field) == 1)
            want = {"concealed": expected(concealed), "revealed": expected(revealed)}
            assert len({h for pair in want.values() for h in pair.values()}) == 4
            for initial in (1, 0):
                if initial == 0:
                    client.key("f3")
                    client.wait_for(lambda s: s.application.get(field) == 0)
                assert client.art_checksums() == want
                assert client.capture().application[field] == initial


def profile(executable, reports):
    def prepare(root):
        write_script(root, "entry_options", '''
import "syncterm" for Session, CTerm, Conn, Host
if (CTerm.music != 2 || !CTerm.lastColumnFlag.forced || !CTerm.hasPaletteOverride || CTerm.paletteOverride[6] != 66051) Fiber.abort("presentation options")
if (Session.current.calls != 6 || Session.current.lastConnected <= 0 || Host.logLevel != 7 || Session.current.profile.ctermLogLevel != 7 || Session.current.profile.wrenScripts.count != 1) Fiber.abort("session options")
var error = CTerm.write("\\U0010ffff\\n")
if (error != null) Fiber.abort(error)
if (!Conn.sessionLog.contains("CTerm Debug: Missing glyph (.noglyph)")) Fiber.abort("session log snapshot")
Conn.sendText("PROFILE-READY")
''')

    with listener() as server:
        # Each launch exercises real log ownership, counters, and teardown.
        with fixture(executable, prepare=prepare, reports=reports,
                     settings="AudioModes=0\n") as (initial, root):
            initial.wait_text("Directory: Name")
            initial.close()
            log = root / "session.log"
            entries = ("[Options]\nConnectionType=Raw\nAddress=127.0.0.1\n"
                       f"Port={server.getsockname()[1]}\nScreenMode=80x25\n"
                       "NoStatus=true\nHidePopups=true\nForceLCF=true\nYellowIsYellow=true\n"
                       "ANSIMusic=2\nPalette=66051,16448250\nTotalCalls=5\n"
                       "ProtocolLogLevel=Debug\nTransferLogLevel=Debug\nCTermLogLevel=Debug\n"
                       "WrenScripts= entry_options ,entry_options\n"
                       f"LogFile={log}\nAppendLogFile=false\n")
            (root / "syncterm.lst").write_text(entries, encoding="utf-8")
            with application(executable, root, reports=reports) as client:
                client.wait_text("Options")
                client.key("enter")
                with server.accept()[0] as peer:
                    receive(peer, b"PROFILE-READY", root / "wire.bin")
                    frame = client.capture()
                    assert frame.application["cterm.last_column_flag.forced"] == 1
                client.wait_for(lambda s: s.application.get("session_active") == 0)
            contents = log.read_text(encoding="utf-8")
            assert "Log opened\n" in contents and "Log closed\n---------------\n" in contents
            assert "CTerm Debug: Missing glyph (.noglyph)" in contents and "U+10FFFF" in contents
            assert "TotalCalls=6" in (root / "syncterm.lst").read_text(encoding="utf-8")
            # Subsequent ordinary sessions test append, truncate, safe mode,
            # and a log destination that cannot be opened as a file.
            entries = entries.replace("TotalCalls=5", "TotalCalls=6").replace(
                "WrenScripts= entry_options ,entry_options", "WrenScripts=")
            for append, safe, invalid in ((True, False, False), (False, False, False),
                                           (False, True, False), (False, False, True)):
                value = entries.replace("AppendLogFile=false", f"AppendLogFile={'true' if append else 'false'}")
                if invalid:
                    value = value.replace(f"LogFile={log}", f"LogFile={root / 'cache'}")
                (root / "syncterm.lst").write_text(value, encoding="utf-8")
                before = log.read_bytes()
                with application(executable, root, extra=("-s",) if safe else (), reports=reports) as client:
                    client.wait_text("Options")
                    client.key("enter")
                    with server.accept()[0] as peer:
                        peer.sendall(b"LOG-SESSION")
                        client.wait_text("LOG-SESSION")
                    client.wait_for(lambda s: s.application.get("session_active") == 0)
                after = log.read_bytes()
                opened_count = after.replace(b"\r\n", b"\n").count(b"Log opened\n")
                if safe or invalid:
                    assert after == before
                elif append:
                    assert after.startswith(before) and opened_count == 2
                else:
                    assert b"Missing glyph" not in after and opened_count == 1
                if safe:
                    assert (root / "syncterm.lst").read_text(encoding="utf-8") == value


def petscii_banks(executable, reports):
    reset = '''
import "syncterm" for CTerm, Conn, Hook, Key
Hook.onKey(Key.f9) {|event|
  Conn.sendText("A")
  return true
}
Hook.onKey(Key.f10) {|event|
  CTerm.reset()
  Conn.sendBytes("1")
  return true
}
'''
    # Ticket 306 identifies these seven shifted bytes in the C-Net logo.
    logo = bytes.fromhex("cf cd d0 cc ce d4 d6")
    graphics = "\U0001fb7d╲\U0001fb7e\U0001fb7c╱\U0001fb70╳"
    for mode, bank_options, lower in (("C64", "", False), ("C64", "Encoding=PETSCIIL\n", True),
                                      ("C64", "Font=Commodore 64 (Lower)\n", True),
                                      ("C128-40col", "Font=Commodore 128 (Lower)\n", True),
                                      ("C128-80col", "Font=Commodore 128 (Lower)\n", True)):
        options = f"ScreenMode={mode}\n" + bank_options
        background = 0
        if bank_options:
            options += "CommodoreBackground=13\n"
            background = 0xff54ff if mode == "C128-80col" else 0xa9ff9f
        with connection(executable, reports, options=options, encoding=None,
                        script=reset) as (client, root, peer, send):
            initial = "aO" if lower else "A" + graphics[0]
            send(b"A\xcf1")
            frame = client.wait_text("1")
            assert frame.lines[0].startswith(initial + "1"), (options, frame.lines[0])
            assert frame.palette[cell_at(frame, 0, 0).background] == background
            assert frame.application["cterm.codepage"] == (25 if lower else 24)
            # CGTerm's unshifted and shifted letter tables are independent of the font.
            client.text("azAZ£~1")
            assert receive(peer, b"1") == bytes.fromhex("41 5a c1 da 5c 7e 31")
            client.key(ord("a"))
            client.key(ord("z"), SHIFT)
            client.text("A", modifiers=SHIFT)
            client.key("escape")
            client.key("left")
            client.key("backspace")
            client.text("_")
            client.text("1")
            assert receive(peer, b"1") == bytes.fromhex("41 da c1 1b 9d 14 5f 31")
            if not lower:
                client.text("♠1")
                assert receive(peer, b"1") == bytes.fromhex("61 31")

            send(b"\r\x8e\x15\x93BULLETIN BOARD SYSTEM\r\x05" + logo +
                 b"\x0eAZ" + logo + b"\x8eAZ2")
            frame = client.wait_text("2")
            assert frame.lines[0].rstrip() == "BULLETIN BOARD SYSTEM"
            assert frame.lines[1].rstrip() == graphics + "azOMPLNTVAZ2"
            assert (frame.application["cterm.x"], frame.application["cterm.y"]) == (20, 2)
            assert frame.application["cterm.codepage"] == 24
            # $CF and $D0 are two-pixel-thick upper corners in the Commodore font.
            for x, left in ((0, True), (2, False)):
                cell = cell_at(frame, x, 1)
                assert cell.font == cell.glyph_font
                assert frame.palette[cell.foreground] == 0xffffff
                assert frame.palette[cell.background] == background
                for y in range(8):
                    pixels = [cell.foreground if y < 2 or (i < 2 if left else i >= 6)
                              else cell.background for i in range(8)]
                    offset = (8 + y) * frame.metadata["plane_width"] + 8 * x
                    check_pixel_planes(frame, pixels, start=offset, context=(mode, x, y))

            # Reset from the opposite bank and print without another shift.
            send((b"\x8e" if lower else b"\x0e") + b"3")
            frame = client.wait_text("3")
            assert frame.application["cterm.codepage"] == (24 if lower else 25)
            client.text("A1")
            assert receive(peer, b"1") == bytes.fromhex("c1 31")
            client.clipboard("A1")
            client.key("insert", SHIFT)
            assert receive(peer, b"1") == (b"a1" if lower else b"A1")
            client.key("f10")
            receive(peer, b"1")
            send(b"A\xcf4")
            frame = client.wait_text("4")
            assert frame.lines[0].startswith(initial + "4")
            assert frame.palette[cell_at(frame, 0, 0).background] == background
            assert frame.application["cterm.codepage"] == (25 if lower else 24)

            # Select the adjacent Commodore font in the actual Alt+F picker.
            client.command_key(33)
            client.wait_text("Font Setup")
            client.key("up" if lower else "down")
            client.key("enter")
            client.wait_for(lambda s: "Font Setup" not in s.text and
                            s.application.get("cterm.codepage") == (24 if lower else 25))
            send(b"\x93A\xc15")
            glyphs = "A♠" if lower else "aA"
            assert client.wait_text(glyphs + "5").lines[0].startswith(glyphs + "5")
            client.text("aA1")
            assert receive(peer, b"1") == bytes.fromhex("41 c1 31")
            client.key("f9")
            encoded_a = b"A" if lower else b"a"
            assert receive(peer, encoded_a) == encoded_a
            client.key("f10")
            receive(peer, b"1")
            send(b"A\xc16")
            assert client.wait_text(glyphs + "6").lines[0].startswith(glyphs + "6")

            if mode == "C64" and not bank_options:
                client.command_key(33)
                client.wait_text("Font Setup")
                client.key("home")  # Codepage 437 English
                client.key("enter")
                client.wait_for(lambda s: "Font Setup" not in s.text and s.application.get("cterm.codepage") == 0)
                client.text("aA£1")
                assert receive(peer, b"1") == bytes.fromhex("61 41 9c 31")


def vic20(executable, reports):
    with connection(executable, reports, options="ScreenMode=VIC-20\nForceLCF=false\n", encoding=None) as (client, root, peer, send):
        # ROM 901460-03, screen code 1 in each bank and upper/graphics corner $4F.
        send(b"\x93A\x0eA\x8e\xcf\x1cA\x95A\x12A\x92!")
        frame = client.wait_text("Aa\U0001fb7dAAA!")
        assert (frame.metadata["columns"], frame.metadata["rows"]) == (22, 23)
        assert (frame.metadata["plane_width"], frame.metadata["plane_height"]) == (176, 184)
        # NTSC native pixel aspect 1.50411479, applied to the borderless raster.
        m = frame.metadata
        assert abs(m["destination_width"] - m["destination_height"] * (176 / 184) * 1.50411479) <= 1.5
        for x, glyph in enumerate(("1824427e42424200", "000038043c443a00", "ff80808080808080")):
            cell = cell_at(frame, x, 0)
            assert frame.palette[cell.foreground] == 0xb2b2b2
            assert frame.palette[cell.background] == 0
            for y, row in enumerate(bytes.fromhex(glyph)):
                pixels = [cell.foreground if row & (128 >> bit) else cell.background for bit in range(8)]
                check_pixel_planes(frame, pixels, start=y * 176 + 8 * x, context=("VIC-20", x, y))
        assert frame.palette[cell_at(frame, 3, 0).foreground] == 0xf91137
        assert cell_at(frame, 3, 0).foreground == cell_at(frame, 4, 0).foreground
        assert cell_at(frame, 5, 0).background == cell_at(frame, 4, 0).foreground
        client.text("aA1")
        assert receive(peer, b"1") == bytes.fromhex("41 c1 31")
        # VIC COLTAB order, interleaved with unsupported C64 colours.
        primary = bytes.fromhex("90 05 1c 9f 9c 1e 1f 9e")
        extended = bytes.fromhex("81 95 96 97 98 99 9a 9b")
        send(b"\x93" + b"".join(bytes((a, b, ord("A") + i)) for i, (a, b) in enumerate(zip(primary, extended))))
        frame = client.wait_text("ABCDEFGH")
        expected = (0x000000, 0xffffff, 0xf91137, 0x35f9f6, 0xff3cc6, 0x3ceda9, 0x0f57f7, 0xfee963)
        assert tuple(frame.palette[cell_at(frame, i, 0).foreground] for i in range(8)) == expected
        assert all(frame.palette[cell_at(frame, i, 0).background] == 0 for i in range(8))
        # The VIC editor sends both return codes through NXT1, clearing reverse.
        send(b"\x93\x12R\x8dS!")
        frame = client.wait_text("S!")
        assert [line.rstrip() for line in frame.lines[:2]] == ["R", "S!"]
        assert cell_at(frame, 0, 0).background == cell_at(frame, 0, 1).foreground
        assert cell_at(frame, 0, 0).foreground == cell_at(frame, 0, 1).background
        # DEL at column 1 erases the previous row's last cell.
        send(b"\x93" + b"A" * 22)
        client.wait_text("A" * 22)
        send(b"\x14")
        frame = client.wait_for(lambda s: s.lines[0] == "A" * 21 + " ")
        assert (frame.application["cterm.x"], frame.application["cterm.y"]) == (22, 1)
        send(b"\x93" + b"X" * 22 + b"Y")
        assert client.wait_text("Y").lines[:2] == ["X" * 22, "Y" + " " * 21]
        send(b"\x93" + b"\r" * 22 + b"B\rC!")
        assert [line.rstrip() for line in client.wait_text("C!").lines[-2:]] == ["B", "C!"]

    reset = '''import "syncterm" for CTerm, Conn, Hook, Key
Hook.onKey(Key.f10) {|event|
  CTerm.reset()
  Conn.sendBytes("RESET")
  return true
}
'''
    with connection(executable, reports, options="ScreenMode=VIC-20\nFont=VIC-20 (Lower)\nCommodoreBackground=15\n",
                    encoding=None, script=reset, transport="Telnet") as (client, root, peer, send):
        send(bytes.fromhex("ff fd 1f"))
        receive(peer, bytes.fromhex("ff fa 1f 00 16 00 17 ff f0"))
        send(bytes.fromhex("ff fd 18 ff fa 18 01 ff f0"))
        receive(peer, b"\xff\xfa\x18\x00PETSCII\xff\xf0")
        send(b"\x1cA1\x8eA2")
        client.wait_text("a1A2")
        client.key("f10")
        receive(peer, b"RESET")
        send(b"\x93A3")
        frame = client.wait_text("a3")
        assert frame.lines[0].startswith("a3")
        cell = cell_at(frame, 0, 0)
        assert (frame.palette[cell.foreground], frame.palette[cell.background]) == (0xb2b2b2, 0xf7daa5)
        assert frame.application["cterm.codepage"] == 25


def session_modes(executable, reports):
    # All four entries use Custom in the same process. The directory has
    # its own geometry, also used by the entry that inherits Program Settings.
    menu_shape = (86, 31, 16, 4, 3)
    # RIP3 advertises its active default 80x24 text window after startup.
    modes = (
        ("Alpha", "CustomScreenMode=96,32,8,3,1", (96, 32, 8, 3, 1), 31),
        ("Beta", "CustomScreenMode=80,50,14,32,35\nGraphics=RIPv3", (80, 50, 14, 32, 35), 24),
        ("Gamma", "CustomScreenMode=80,50,14,4,3\nGraphics=RIPv3", (80, 30, 16, 4, 3), 24),
        ("Omega", "", menu_shape, 30),
    )

    def check_shape(frame, shape):
        columns, rows, height, aspect_w, aspect_h = shape
        m = frame.metadata
        assert (m["columns"], m["rows"], m["cell_height"]) == (columns, rows, height)
        assert (m["plane_width"], m["plane_height"]) == (columns * 8, rows * height)
        assert abs(m["destination_width"] * aspect_h - m["destination_height"] * aspect_w) <= max(aspect_w, aspect_h)

    with listener() as server:
        entries = "".join(f"[{name}]\nConnectionType=Telnet\nAddress=127.0.0.1\n"
                          f"Port={server.getsockname()[1]}\nScreenMode=Custom\n"
                          f"HidePopups=true\nNoStatus=false\n{options}\n"
                          for name, options, _, _ in modes)
        settings = "ScreenMode=Custom\nCustomColumns=86\nCustomRows=31\nCustomFontHeight=16\n"
        with fixture(executable, entries=entries, settings=settings, reports=reports) as (client, root):
            check_shape(client.wait_text("Directory: Name"), menu_shape)
            for i, (name, _, shape, advertised_rows) in enumerate(modes):
                if i:
                    client.key("down")
                client.key("enter")
                with server.accept()[0] as peer:
                    client.wait_for(lambda s: s.application.get("connected") == 1)
                    peer.sendall(b"\xff\xfd\x1f")  # IAC DO NAWS
                    receive(peer, b"\xff\xfa\x1f" + struct.pack("!HH", shape[0], advertised_rows) + b"\xff\xf0")
                    check_shape(client.capture(), shape)
                restored = client.wait_for(lambda s: s.application.get("session_active") == 0
                                           and "Directory: Name" in s.text)
                check_shape(restored, menu_shape)
    for graphics, mode, encoding, wire in (
        ("IGS (2.21)", "AtariST40x25", "ATARI-ST",
         b"G#X>5,0:G#P>10000,1:\x1bHOKG#X>10,17,23:"),
        ("IGS (2.21)", "AtariST40x25", "CP437",
         b"G#X>5,0:G#P>10000,1:\x1bHOKG#X>10,17,23:"),
        ("IGS (2.21)", "AtariST40x25", "UTF-8",
         b"G#X>5,0:G#P>10000,1:\x1bHOKG#X>10,17,23:"),
        ("RIPv1", "80x43", "CP437",
         b"!|1R00000000missing.rip|c02\r\n\x1b[31m\x1b[HOK"),
        ("RIPv1", "80x43", "UTF-8",
         b"!|1R00000000missing.rip|c02\r\n\x1b[31m\x1b[HOK"),
    ):
        for hide_popups in (False, True):
            options = f"Graphics={graphics}\nScreenMode={mode}\nCTermLogLevel=Warning\n"
            with connection(executable, reports, options=options, encoding=encoding,
                            hide_popups=hide_popups) as (client, root, peer, send):
                send(wire)
                frame = client.wait_for(lambda s: s.lines[0].startswith("OK"))
                assert frame.application["connected"] == 1
                if graphics.startswith("IGS"):
                    assert (frame.application["cterm.igs_draw_x"], frame.application["cterm.igs_draw_y"]) == (17, 23)
                else:
                    assert frame.application["cterm.attr"] & 15 == 4  # ANSI red
                # A command rejection leaves the real transport usable in
                # both directions; only actual EOF enters disconnect UI.
                client.text("z")
                receive(peer, b"z")
                send((b"\x1bH" if graphics.startswith("IGS") else b"\x1b[H") + b"STILL-HERE")
                client.wait_text("STILL-HERE")
                peer.shutdown(socket.SHUT_RDWR)
                if not hide_popups:
                    client.wait_text("Disconnected: Enter exits, F1 details")
                    client.key("enter")
    for mode, shape in (("80x25", (80, 25, 16)), ("C128-40col", (40, 25, 8)),
                        ("Current", (80, 28, 14)), ("Custom", (91, 27, 8))):
        options = f"ScreenMode={mode}\n"
        if mode == "C128-40col":
            options += "Font=Commodore 128 (Lower)\n"
        settings = ("ScreenMode=80x28\nCustomColumns=91\nCustomRows=27\n"
                    "CustomFontHeight=8\nCustomAspectWidth=5\nCustomAspectHeight=4\n")
        with connection(executable, reports, options=options, settings=settings,
                        encoding=None if mode == "C128-40col" else "CP437") as (client, root, peer, send):
            send(b"completed session")
            frame = client.wait_text("COMPLETED SESSION" if mode == "C128-40col" else "completed session")
            assert tuple(frame.metadata[k] for k in ("columns", "rows", "cell_height")) == shape
            if mode == "C128-40col":
                assert frame.application["cterm.codepage"] == 25  # Codepage.petsciiLower
            peer.shutdown(socket.SHUT_RDWR)
            restored = client.wait_for(lambda s: s.application.get("session_active") == 0
                                       and "Directory: Name" in s.text)
            assert tuple(restored.metadata[k] for k in ("columns", "rows", "cell_height")) == (80, 28, 14)
            assert restored.metadata["cursor_range"] == 14
            if mode == "C128-40col":
                entry = (root / "syncterm.lst").read_text(encoding="utf-8")
                assert "ScreenMode=C128-40col" in entry and "Font=Commodore 128 (Lower)" in entry
    with connection(executable, reports, options="ScreenMode=Current\n",
                    settings="ScreenMode=80x28\n", menu_grid=(93, 31)) as (client, root, peer, send):
        send(b"RESIZED-CURRENT")
        frame = client.wait_text("RESIZED-CURRENT")
        assert (frame.metadata["columns"], frame.metadata["rows"]) == (93, 31)
        peer.shutdown(socket.SHUT_RDWR)
        frame = client.wait_for(lambda s: s.application.get("session_active") == 0)
        assert (frame.metadata["columns"], frame.metadata["rows"]) == (93, 31)
    with connection(executable, reports, settings="ScreenMode=Prestel\n") as (client, root, peer, send):
        send(b"ANSI-OVER-PRESTEL")
        client.wait_text("ANSI-OVER-PRESTEL")
        peer.shutdown(socket.SHUT_RDWR)
        frame = client.wait_for(lambda s: s.application.get("session_active") == 0)
        assert tuple(frame.metadata[k] for k in ("columns", "rows", "cell_height")) == (40, 25, 20)
        assert frame.palette[4] == 0x0000ff and frame.metadata["blink_mode"] == 1


def scrollback_petscii(executable, reports):
    def check_indicators(viewer):
        width = viewer.metadata["columns"]
        assert (width, viewer.metadata["cell_width"], viewer.metadata["cell_height"]) == (40, 8, 8)
        # Both indicators use the IBM 8x8 S in PC yellow on blue.
        for x in (0, width - 10):
            assert viewer.lines[0][x:x + 10] == "Scrollback"
            for cell in viewer.cells[x:x + 10]:
                assert (cell.foreground, cell.background) == (0x80ffff54, 0x800000a8)
                assert cell.font == cell.glyph_font != cell_at(viewer, 0, 1).font
            for y, bits in enumerate(bytes.fromhex("78 cc e0 70 1c cc 78 00")):
                offset = y * viewer.metadata["plane_width"] + 8 * x
                expected = [0x80ffff54 if bits & (0x80 >> i) else 0x800000a8 for i in range(8)]
                assert list(viewer.primary[offset:offset + 8]) == expected

    def inspect(client):
        client.command_key(48)
        newest = client.wait_text("Scrollback")
        check_indicators(newest)
        client.key("home")
        oldest = client.wait_text("ROW 00")
        check_indicators(oldest)
        client.key("escape")
        return newest

    with connection(executable, reports, options="ScreenMode=C64\n", encoding=None,
                    settings="ScrollBackLines=100\n", hide_popups=False) as (client, root, peer, send):
        rows = [b" " * 12 + f"ROW {i:02d}".encode() for i in range(40)]
        send(b"\x93" + b"\r".join(rows))
        live = client.wait_text("ROW 39")
        newest = inspect(client)
        assert newest.cells[40:] == live.cells[40:]
        assert client.wait_text("ROW 39").cells == live.cells
        peer.shutdown(socket.SHUT_RDWR)
        notice = "Disconnected: Enter exits, F1 details"
        client.wait_text(notice)
        inspect(client)
        client.wait_text(notice)
        client.key("enter")
        client.wait_text("Directory: Name")
        inspect(client)


def scrollback(executable, encoding, reports):
    def check_text_colours(frame, label, expected):
        y = next(i for i, line in enumerate(frame.lines) if label in line)
        x = frame.lines[y].index(label)
        cell = cell_at(frame, x, y)
        colours = frame.palette[cell.foreground], frame.palette[cell.background]
        assert colours == expected, (label, colours)
        cw, ch = frame.metadata["cell_width"], frame.metadata["cell_height"]
        for plane in (frame.primary, frame.alternate):
            indices = set()
            for row in range(y * ch, (y + 1) * ch):
                start = row * frame.metadata["plane_width"] + x * cw
                indices.update(plane[start:start + cw])
            assert indices == {cell.foreground, cell.background}

    def check_viewer_row(frame, has_status=True):
        width = frame.metadata["columns"]
        if has_status:
            assert frame.lines[-1] == " " * width
        for cell in frame.cells[-width:]:
            color = cell.background
            rgb = color & 0xffffff if color & 0x80000000 else frame.palette[color]
            assert rgb == (0xaa0000 if has_status else 0)

    def check_terminal_unchanged(before, after, scrolled=False):
        for field in ("cterm.bottom_margin", "cterm.right_margin", "cterm.status_display",
                      "cterm.scrollback_start", "cterm.x", "cterm.y"):
            assert after.application[field] == before.application[field], field
        capacity = before.application["cterm.scrollback_lines"]
        assert after.application["cterm.scrollback_pos"] == (
            before.application["cterm.scrollback_pos"] + int(scrolled)) % capacity

    def check_completed_screen(completed, viewer):
        width = completed.metadata["columns"]
        assert viewer.metadata["rows"] == completed.metadata["rows"]
        for index, cell in enumerate(completed.cells):
            # Only the two ten-cell Scrollback indicators replace output.
            if index < 10 or width - 10 <= index < width:
                continue
            assert viewer.cells[index] == cell, index

    for hide_popups in (True, False):
        with connection(executable, reports, encoding=encoding,
                        settings="ScrollBackLines=100\n", hide_popups=hide_popups) as (client, root, peer, send):
            sample = "é".encode("utf-8") if encoding == "UTF-8" else b"\x82"
            # Keep the oldest label clear of the viewer's top-left indicator.
            rows = [b" " * 12 + sample + f" row {i:02d}".encode() for i in range(45)]
            send(b"\x1b[2J\x1b[H" + b"\r\n".join(rows))
            client.wait_text("row 44")
            # RIS preserves the existing history instead of rotating it.
            send(b"\x1bc\x1b[2J\x1b[HAFTER-RESET\r\n"
                 b"\x1b]4;1;rgb:12/34/56\x1b\\\x1b]4;200;rgb:78/9a/bc\x1b\\"
                 b"\x1b[31;48;5;200mSUMMARY\x1b[0m\x1b[25;1HTAIL-ROW")
            client.wait_text("SUMMARY")
            client.command_key(48)
            client.wait_text("Scrollback")
            client.key("home")
            oldest = client.wait_text("row 00")
            assert oldest.text.index("row 00") < oldest.text.index("row 01")
            assert "é row 00" in oldest.text
            client.key("page_down")
            client.wait_text("SUMMARY")
            client.key("page_up")
            client.wait_text("row 00")
            client.key("end")
            newest = client.wait_text("SUMMARY")
            client.key("up")
            client.wait_text("AFTER-RESET")
            client.key("escape")
            completed = client.wait_text("TAIL-ROW")
            check_text_colours(completed, "SUMMARY", (0x123456, 0x789abc))
            peer.shutdown(socket.SHUT_RDWR)
            if not hide_popups:
                notice = client.wait_text("Disconnected: Enter exits, F1 details")
                check_terminal_unchanged(completed, notice, scrolled=True)
                assert "TAIL-ROW" in notice.lines[-2]
                # Current-session history is available before leaving the notice.
                client.command_key(48)
                viewer = client.wait_text("Scrollback")
                check_terminal_unchanged(notice, viewer)
                check_completed_screen(completed, viewer)
                check_text_colours(viewer, "SUMMARY", (0x123456, 0x789abc))
                # NoStatus sessions retain all 25 rows in the viewer.
                check_viewer_row(viewer, has_status=False)
                assert "TAIL-ROW" in viewer.lines[-1]
                assert "SUMMARY" in viewer.text
                client.key("home")
                oldest = client.wait_text("row 00")
                check_viewer_row(oldest, has_status=False)
                check_terminal_unchanged(notice, oldest)
                client.key("escape")
                notice = client.wait_text("Disconnected: Enter exits, F1 details")
                assert "SUMMARY" in notice.text
                # Logical shortcuts also work for ANSI/curses-style input.
                client.key(98, COMMAND)
                client.wait_text("Scrollback")
                client.key("escape")
                client.wait_text("Disconnected: Enter exits, F1 details")
                client.key("f1")
                client.wait_text("Remote host dropped connection")
                client.key("escape")
                client.wait_text("Disconnected: Enter exits, F1 details")
                client.key("enter")
            directory = client.wait_text("Directory: Name")
            # The offline viewer must retain the same ordering and final screen.
            client.command_key(48)
            client.wait_text("Scrollback")
            newest = client.wait_text("SUMMARY")
            check_text_colours(newest, "SUMMARY", (0x123456, 0x789abc))
            assert "TAIL-ROW" in newest.text
            assert "Disconnected:" not in newest.text
            client.key("home")
            check_text_colours(client.wait_text("row 00"), "row 00", (0xa8a8a8, 0))
            client.key("escape")
            assert client.wait_text("Directory: Name").palette == directory.palette

    # A host close must unwind the standalone viewer and the notice. Also
    # exercise a session with the ordinary status row enabled.
    with listener() as server:
        entries = ("[Capture]\nConnectionType=Raw\nAddress=127.0.0.1\n"
                   f"Port={server.getsockname()[1]}\nScreenMode=80x25\nRIP=Off\n"
                   f"Encoding={encoding}\n")
        with fixture(executable, entries=entries, quiet=False, reports=reports) as (client, root):
            client.wait_text("Capture")
            client.key("enter")
            with server.accept()[0] as peer:
                peer.sendall(b"\x1b[2J\x1b[HCLOSE-VIEWER\x1b[24;1HSTATUS-TAIL")
                completed = client.wait_text("STATUS-TAIL")
                peer.shutdown(socket.SHUT_RDWR)
                notice = client.wait_text("Disconnected: Enter exits, F1 details")
                check_terminal_unchanged(completed, notice)
                client.key(98, COMMAND)
                viewer = client.wait_text("Scrollback")
                check_viewer_row(viewer)
                check_terminal_unchanged(completed, viewer)
                assert "STATUS-TAIL" in viewer.lines[-2]
                client.key("home")
                client.key("end")
                newest = client.wait_text("STATUS-TAIL")
                check_viewer_row(newest)
                assert "STATUS-TAIL" in newest.lines[-2]
                # Shutdown can close the transport before its event reply.
                client.close()
                assert client.process.returncode == 0


def picker(executable, reports):
    def prepare(root):
        # Supply NFD to the picker and access the NFC directory on disk.
        picker_dir = root / "downloads" / "café"
        picker_dir.mkdir()
        # File.read() is binary; keep the expected LF on Windows too.
        (picker_dir / "alpha.txt").write_bytes(b"picked\n")
        (picker_dir / "pixel.ppm").write_text("P3\n1 1\n255\n255 255 255\n", encoding="utf-8")
        # Call the public picker API, using the shipped picker and normal input.
        source = '''
import "syncterm" for Host, Screen, FilePickerOptions, PixelBuffer, PixelColor
var original = Screen.window.position
Screen.checked_(Screen.window.setPosition([8, 5]))
Screen.checked_(Screen.window.print("PICKER-MARKER"))
var file = Host.pickFile(PATH, "alpha.txt", 1, "Read fixture")
if (file == null || !file.path.endsWith("alpha.txt")) Fiber.abort("selected path")
file.open()
if (!file.isOpen || file.read() != "picked\\n") Fiber.abort("selected readable file")
file.close()
var cancelled = Host.pickFile(PATH, "alpha.txt", 1, "Cancel fixture")
if (cancelled != null) Fiber.abort("cancelled picker returned file")
for (option in [FilePickerOptions.pathMustExist, FilePickerOptions.fileMustExist]) {
  if (Host.pickFile(PATH, "alpha.txt", FilePickerOptions.allowEntry | option,
      "Existing path fixture %(option)") != null) Fiber.abort("cancelled existing-path picker")
}
Host.print("PICKER-STAGE multi")
var files = Host.pickFiles(PATH, "alpha.txt", 1)
if (files == null || files.count != 1 || !files[0].path.endsWith("alpha.txt")) Fiber.abort("multiple selection")
Host.print("PICKER-STAGE multi-cancel")
if (Host.pickFiles(PATH, "alpha.txt", 1) != null) Fiber.abort("cancelled multi-selection")
var directory = Host.pickFile(PATH, "*", FilePickerOptions.selectDirectory, "Directory fixture")
if (directory == null || (directory.path.replace("\\\\", "/").trimEnd("/") != NFC_PATH.replace("\\\\", "/").trimEnd("/"))) Fiber.abort("directory selection")
Host.print("PICKER-STAGE overwrite")
var output = Host.pickSavePath(PATH, "alpha.txt", FilePickerOptions.allowAppend)
if (output == null) Fiber.abort("overwrite selection")
output.open()
output.write("overwritten\\n")
output.close()
var used = Fiber.new { output.open() }
used.try()
if (used.error == null) Fiber.abort("write consent reused")
Host.print("PICKER-STAGE append")
output = Host.pickSavePath(PATH, "alpha.txt", FilePickerOptions.allowAppend)
if (output == null) Fiber.abort("append selection")
output.open()
output.write("appended\\n")
output.close()
for (name in ["new-enter", "new-ok", "new-cancel"]) {
  Host.print("PICKER-STAGE " + name)
  output = Host.pickSavePath(PATH, "*")
  if (name == "new-cancel") {
    if (output != null) Fiber.abort("cancelled new filename")
  } else {
    var filename = name == "new-enter" ? "résumé.txt" : "new-ok.txt"
    if (output == null || output.path.replace("\\\\", "/") !=
        NFC_PATH.replace("\\\\", "/") + "/" + filename) Fiber.abort("new filename path")
    output.open()
    output.write(name)
    output.close()
  }
}
var pixels = Host.pickFile(PATH, "pixel.ppm", 1, "Pixel fixture")
var image = PixelBuffer.fromPpm(pixels)
if (image == null || image.width != 1 || PixelColor.toRgb(image[0]) != 0xffffff) Fiber.abort("readable File pixel decode")
Host.print("PICKER-STAGE pixel-write")
var writeOnly = Host.pickSavePath(PATH, "pixel.ppm")
var rejected = Fiber.new { PixelBuffer.fromPpm(writeOnly) }
rejected.try()
if (rejected.error == null) Fiber.abort("write File accepted by pixel decoder")
'''.replace("NFC_PATH", json.dumps(str(picker_dir))).replace(
            "PATH", json.dumps(str(root / "downloads" / "cafe\u0301")))
        install_suite(root, source, "picker")
    with fixture(executable, prepare=prepare, reports=reports) as (client, root):
        first = client.wait_text("Read fixture")
        assert "[ New ]" not in first.text
        picker_id = first.metadata["console_id"]
        client.key("enter")
        client.wait_text("Cancel fixture")
        client.key("escape")
        for option in (16, 32):
            assert "[ New ]" not in client.wait_text(f"Existing path fixture {option}").text
            client.key("escape")
        def stage(name):
            return client.wait_for(lambda s: ("PICKER-STAGE " + name + "\n").encode() in client.stderr
                                    and "alpha.txt" in s.text)
        assert "[ New ]" not in stage("multi").text
        client.key(1, 2)
        client.key(10, 2)
        stage("multi-cancel")
        client.key("escape")
        assert "[ New ]" not in client.wait_text("Directory fixture").text
        client.key(10, 2)
        for name, key in (("overwrite", "o"), ("append", "a")):
            frame = stage(name)
            if name == "overwrite":
                assert "[ New ]" in frame.text
                # Files -> Mask -> Path -> New, then activate by keyboard.
                for _ in range(3):
                    client.key("tab")
                client.key("enter")
            client.key("enter")
            client.wait_text("File exists")
            client.text(key)
        for name in ("new-enter", "new-ok", "new-cancel"):
            frame = stage(name)
            click_text(client, frame, "[ New ]")
            if name == "new-enter":
                for invalid in ("", ".", "..", "../escape.txt", "sub/file.txt", "sub\\file.txt", "*.txt"):
                    client.text(invalid)
                    client.key("enter")
                    client.wait_text("Enter a filename without a directory or wildcards.")
                    client.key("enter")
                    click_text(client, client.wait_text("[ New ]"), "[ New ]")
                # Home and Backspace must never erase the fixed directory.
                client.key("home")
                client.key("backspace")
                client.text("résumé.txt")
                client.key("enter")
            elif name == "new-ok":
                client.text("new-ok.txt")
                click_text(client, client.wait_text("new-ok.txt"), "[ OK ]")
            else:
                client.text("cancelled.txt")
                client.key("escape")
        client.wait_text("Pixel fixture")
        client.key("enter")
        client.wait_for(lambda s: b"PICKER-STAGE pixel-write\n" in client.stderr and "Save as" in s.text)
        client.key("enter")
        client.wait_text("File exists, overwrite?")
        client.text("y")
        restored = client.wait_text("TEST-COMPLETE picker")
        assert restored.metadata["console_id"] != picker_id and "PICKER-MARKER" in restored.text
        assert (root / "downloads" / "café" / "alpha.txt").read_text(encoding="utf-8") == "overwritten\nappended\n"
        assert (root / "downloads" / "café" / "résumé.txt").read_text(encoding="utf-8") == "new-enter"
        assert (root / "downloads" / "café" / "new-ok.txt").read_text(encoding="utf-8") == "new-ok"
        assert not (root / "downloads" / "café" / "cancelled.txt").exists()


def check_lower_menu(frame):
    # Leave four columns on the right and the shadow and two footer rows below.
    assert frame.lines[-4][-5] == "╝", frame.text


def online_menu(executable, reports):
    # UIFC starts the frame at (1, 3) or (5, 3), in one-based coordinates.
    online_menu_at_width(executable, reports, columns=40, left=1)
    online_menu_at_width(executable, reports, columns=80, left=5)


def online_menu_at_width(executable, reports, columns, left):
    settings = f"CustomRows=25\nCustomColumns={columns}\nCustomFontHeight=16\nAudioModes=0\n"
    options = ("ScreenMode=Custom\nProtocolLogLevel=Error\nCTermLogLevel=Error\n"
               "TransferLogLevel=Warning\n")
    modifier = "Cmd" if sys.platform == "darwin" else "Alt"
    with connection(executable, reports, encoding="UTF-8", transport="Telnet",
                    settings=settings, options=options) as (client, root, peer, send):
        def check(frame, label, hint):
            assert any(label in line and hint in line for line in frame.lines), frame.lines

        def check_help(example, back_to):
            client.key("f1")
            help_frame = client.wait_text(example)
            assert "Enter selects" not in help_frame.text.split(example)[0], help_frame.lines
            client.key("escape")
            return client.wait_for(lambda f: example not in f.text and back_to in f.text)

        def check_position(frame, first_label):
            # The list text is two cells right and three rows below the frame origin.
            assert frame.lines[5][left + 1:].startswith(first_label), frame.lines

        def cycle(frame, label, values):
            click_text(client, frame, label)
            for i, value in enumerate(values):
                if i:
                    client.key("enter")
                frame = client.wait_for(lambda f: any(
                    label in line and value in line.split() for line in f.lines))
            return frame

        def exit_colours(frame):
            y = next(y for y, line in enumerate(frame.lines) if "Exit" in line)
            cell = cell_at(frame, frame.lines[y].index("Exit"), y)
            return cell.foreground, cell.background

        def probe(option, char, marker):
            send(bytes([255, 251, option]) + char.encode() + b"\r\n" + marker.encode())
            client.wait_text(marker)

        probe(200, "\U0010fffe", "BEFORE")
        client.command_key(44)
        menu = client.wait_text("SyncTERM Online Menu")
        assert menu.metadata["columns"] == columns
        assert "The PIT! Terminal" not in menu.text
        for label, key in (("Scrollback", "B"), ("Insert Emoji", "P"), ("Connections", "J"),
                           ("Edit Directory", "E"), ("Disconnect", "H"), ("Exit", "X")):
            check(menu, label, modifier + "+" + key)
        check(menu, "Paste", "Shift+Ins")
        check(menu, "Wren Console", "Ctrl+`")
        menu = check_help("scrolled", "SyncTERM Online Menu")
        active = exit_colours(menu)
        client.key("left")  # The root has no parent.
        client.key("right")  # Scrollback is a command and must stay closed.
        for group, items in (("Login", [("Send Login", "L"), ("Send Password", "K")]),
                             ("File Transfers", [("Upload", "U"), ("Download", "D")]),
                             ("Terminal", [("Font Setup", "F"), ("Remote Mouse", "O")]),
                             ("Audio", [("ANSI Music Control", "M")])):
            check(menu, group, ">")
            click_text(client, menu, group)
            sub = client.wait_text(items[0][0])
            check_position(sub, items[0][0])
            assert exit_colours(sub) != active, sub.lines
            for label, key in items:
                check(sub, label, modifier + "+" + key)
            examples = {"Login": "username", "File Transfers": "protocol",
                        "Terminal": "256-character", "Audio": "deleting"}
            sub = check_help(examples[group], items[0][0])
            if group == "Terminal":
                assert "Start The PIT! Terminal" in sub.text, sub.lines
                click_text(client, sub, "Output Rate")
                rates = client.wait_text("115200")
                check_centered_choice(rates, "Output Rate")
                assert "300" in rates.text, rates.text
                client.key("left")  # A value picker is not a submenu.
                client.key("end")
                client.key("enter")
                sub = client.wait_for(lambda f: "115200" not in f.text and "Font Setup" in f.text)
                check(sub, "Output Rate", "Unlimited")
                sub = cycle(sub, "Doorway Mode", ("On", "Off"))
                sub = cycle(sub, "Remote Mouse", ("Off", "On"))
                check(sub, "Remote Mouse", modifier + "+O")
                cycle(sub, "Operation Overkill ][", ("OOTerm", "OOTerm1", "OOTerm2", "Off", "OOTerm", "OOTerm1"))
            if group == "Audio":
                assert "Start Musicomm (any key stops)" in sub.text
            client.key("escape")
            menu = client.wait_for(lambda f: "SyncTERM Online Menu" in f.text and items[0][0] not in f.text)
            assert exit_colours(menu) == active
            client.key("right")  # Reopen the highlighted submenu.
            reopened = client.wait_text(items[0][0])
            check_position(reopened, items[0][0])
            if group == "Terminal":
                check(reopened, "Operation Overkill ][", "OOTerm1")
            client.key("right")  # Do not activate the first command inside it.
            client.key("left")
            menu = client.wait_for(lambda f: "SyncTERM Online Menu" in f.text and items[0][0] not in f.text)
            assert exit_colours(menu) == active
        client.key("enter")  # Left kept Audio highlighted.
        client.wait_text("Audio Channels")
        client.key("escape")
        menu = client.wait_for(lambda f: "SyncTERM Online Menu" in f.text and "Audio Channels" not in f.text)
        click_text(client, menu, "Logs & Capture")
        logs = client.wait_text("View Combined Session Log")
        check_position(logs, "View Combined Session Log")
        assert exit_colours(logs) != active
        check(logs, "View Combined Session Log", modifier + "+V")
        check(logs, "Capture Control", modifier + "+C")
        client.key("f1")
        help_frame = client.wait_text("session log combines")
        assert all(word in help_frame.text for word in ("transfers", "protocols", "CTerm")), help_frame.lines
        client.key("escape")
        logs = client.wait_for(lambda f: "session log combines" not in f.text and "View Combined Session Log" in f.text)
        for label, old, example in (("Transfer Log Level", "Warning", "retries"),
                                    ("Protocol Log Level", "Error", "Telnet"),
                                    ("CTerm Log Level", "Error", "glyphs")):
            check(logs, label, old)
            click_text(client, logs, label)
            check_centered_choice(client.wait_text("Emergency"), label)
            check_help(example, "Emergency")
            client.key("end")
            client.key("enter")
            logs = client.wait_text("View Combined Session Log")
            check(logs, label, "Debug")
        # The selected source comes first even when it would normally be off screen.
        client.key("f1")
        focused = client.wait_text("glyphs")
        assert focused.text.index("CTerm Log Level") < focused.text.index("View Combined Session Log"), focused.lines
        client.key("end")
        client.wait_text("submenu")
        client.key("escape")
        client.wait_for(lambda f: "submenu" not in f.text and "View Combined Session Log" in f.text)
        client.key("enter")  # Reopen the current CTerm level and cancel a change.
        client.wait_text("Emergency")
        client.key("home")
        client.key("escape")
        check(client.wait_text("View Combined Session Log"), "CTerm Log Level", "Debug")
        client.key("escape")
        client.wait_text("SyncTERM Online Menu")
        client.key("escape")
        client.wait_for(lambda f: "BEFORE" in f.text and "SyncTERM Online Menu" not in f.text)
        client.command_key(46)  # Capture Control
        client.wait_text("Capture Plain Text")
        check_help("UTF-8", "Capture Plain Text")
        client.key("escape")
        client.wait_for(lambda f: "BEFORE" in f.text and "Capture Plain Text" not in f.text)
        # A fresh menu reads the actual terminal mode again.
        client.command_key(44)
        click_text(client, client.wait_text("SyncTERM Online Menu"), "Terminal")
        check(client.wait_text("Font Setup"), "Operation Overkill ][", "OOTerm1")
        client.key("escape")
        client.key("escape")
        probe(201, "\U0010ffff", "AFTER")
        client.command_key(47)
        frame = client.wait_text("U+10FFFF")
        # At 40 columns the Telnet option wraps onto a continuation line.
        assert "Telnet Info" in frame.text and "option 201" in frame.text, frame.lines
        assert "option 200" not in frame.text and "U+10FFFE" not in frame.text
        client.key("escape")
        client.wait_text("AFTER")
        peer.shutdown(socket.SHUT_RDWR)
        client.wait_text("Directory: Name")
        saved = (root / "syncterm.lst").read_text(encoding="utf-8")
        for line in options.splitlines()[1:]:
            assert line in saved, saved


def menu_exit(executable, reports):
    with connection(executable, reports) as (client, root, peer, send):
        send(b"MENU-EXIT-SESSION")
        client.wait_text("MENU-EXIT-SESSION")
        client.command_key(18)  # Alt-E opens the connected directory.
        client.wait_text("Directory: Name")
        client.key("escape")
        frame = client.wait_text("MENU-EXIT-SESSION")
        assert frame.application["connected"] == 1
    with fixture(executable, reports=reports) as (client, root):
        client.wait_text("Directory: Name")
        try:
            client.key("escape")
        except ProtocolError as error:
            # Normal shutdown can close the response pipe before the queue
            # acknowledgement is written. The process must still exit cleanly.
            if not isinstance(error.__cause__, (EOFError, BrokenPipeError)):
                raise
        client.process.wait(timeout=15)
        assert client.process.returncode == 0


def menu_position(executable, reports):
    with listener() as server:
        def entries(count=40, omitted=None):
            return "".join(f"[Entry {i:02d}]\nConnectionType=Raw\nAddress=127.0.0.1\n"
                           f"Port={server.getsockname()[1]}\nNoStatus=true\nHidePopups=true\n"
                           for i in range(count) if i != omitted)
        def prepare(root):
            write_script(root, "zzz_position", '''
import "syncterm" for Key, Host, WON, Mod
import "main_menu" for MainMenu
MainMenu.registerCommand(121, Mod.command, "Alt-Y", "Capture position", Fn.new {|app, connected|
  var list = app.root.children[1].children[0]
  Host.print("MENU-POSITION " + WON.serialize([connected, list.selectedItem, list.selected, list.scrollTop, list.bounds.h]))
})
''', "menu")
        with fixture(executable, entries=entries(), prepare=prepare, reports=reports) as (client, root):
            def position():
                pattern = rb"MENU-POSITION (\[[^\r\n]+\])"
                count = len(re.findall(pattern, client.stderr))
                client.command_key(21)
                client.wait_for(lambda s: len(re.findall(pattern, client.stderr)) > count)
                return json.loads(re.findall(pattern, client.stderr)[-1])
            def visit(action=None):
                client.key("enter")
                with server.accept()[0] as peer:
                    peer.sendall(b"POSITION-SESSION")
                    client.wait_text("POSITION-SESSION")
                    if action:
                        action(peer)
                client.wait_for(lambda s: s.application.get("session_active") == 0
                                and "Directory: Name" in s.text)
            client.wait_text("Entry 00")
            for _ in range(30):
                client.key("down")
            for _ in range(3):
                client.key("up")
            before = position()
            assert before[1] == "Entry 27" and before[2] == 27 and before[3] > 0
            visit()
            assert position() == before
            visit(lambda peer: (root / "syncterm.lst").write_text(entries(omitted=0), encoding="utf-8"))
            shifted = position()
            assert shifted[1:4] == ["Entry 27", 26, before[3]]
            def connected_directory(peer):
                (root / "syncterm.lst").write_text(entries(), encoding="utf-8")
                client.command_key(18)
                client.wait_text("Directory: Name")
                assert position() == [True, *before[1:]]
                client.key("end")
                client.key("escape")
                client.wait_text("POSITION-SESSION")
                client.command_key(18)
                client.wait_text("Directory: Name")
                # Each visit starts from the offline bookmark, even after
                # browsing elsewhere during the previous connected visit.
                assert position() == [True, *before[1:]]
                client.key("down")
                assert position()[0] is True
                client.key("escape")
                client.wait_text("POSITION-SESSION")
            visit(connected_directory)
            assert position() == before
            def shifted_connected_directory(peer):
                # Move the connected entry outside the offline viewport.
                added = "".join(f"[Added {i:02d}]\n" for i in range(40))
                (root / "syncterm.lst").write_text(added + entries(), encoding="utf-8")
                client.command_key(18)
                client.wait_text("Directory: Name")
                current = position()
                assert current[:3] == [True, "Entry 27", 67]
                assert current[3] == min(67 - current[4] // 2, 81 - current[4])
                client.key("escape")
                client.wait_text("POSITION-SESSION")
                (root / "syncterm.lst").write_text(entries(), encoding="utf-8")
            visit(shifted_connected_directory)
            assert position() == before
            visit(lambda peer: (root / "syncterm.lst").write_text(entries(omitted=27), encoding="utf-8"))
            removed = position()
            assert removed[1:4] == ["Entry 28", 27, before[3]]
            visit(lambda peer: (root / "syncterm.lst").write_text(entries(3), encoding="utf-8"))
            clamped = position()
            assert clamped[2:4] == [3, 0]


def autodetect(executable, reports):
    with listener() as server:
        port = server.getsockname()[1]
        with fixture(executable, entries="[Alpha]\nAddress=127.0.0.1\n",
                     settings="MainUI=Classic\n", reports=reports) as (client, root):
            client.wait_text("Alpha")
            client.key("insert")
            client.wait_text("Entry name")
            client.text("Probe")
            client.key("enter")
            client.wait_text("Connection Type")
            client.key("end")
            client.wait_text("Autodetect")
            client.key("enter")
            client.wait_text("Address")
            client.text(f"127.0.0.1:{port}")
            client.key("enter")
            with server.accept()[0] as peer:
                peer.sendall(b"\xff\xfb\x01")
                assert receive(peer, b"\xff\xfd\x00") == b"\xff\xfb\x00\xff\xfd\x00"
                peer.sendall(b"\xff\xfd\x00\xff\xfc\x00")
                client.wait_text("Use Telnet with Force Binary Mode on?")
                client.text("y")
                client.wait_for(lambda s: "Probe" in s.text and "Force Binary Mode" not in s.text)
            saved = (root / "syncterm.lst").read_text().split("[Probe]")[1]
            assert f"Port={port}\n" in saved and "ConnectionType=Telnet" in saved
            assert "TelnetForceBinary=true" in saved and "Autodetect" not in saved

        entries = f"[Alpha]\nAddress=127.0.0.1\nConnectionType=Telnet\nPort={port}\n"
        with fixture(executable, entries=entries, settings="MainUI=Retro\n",
                     reports=reports) as (client, root):
            client.wait_text("Alpha")
            client.key("f2")
            client.wait_text("Connection Type")
            client.key("down")
            client.key("down")
            for cancel in (True, False):
                client.key("enter")
                client.wait_text("Raw TCP")
                client.key("end")
                client.wait_text("Autodetect")
                client.key("enter")
                client.wait_text("TCP port")
                client.key("enter")
                with server.accept()[0] as peer:
                    if cancel:
                        client.wait_text("Detecting protocol")
                        client.key("escape")
                        client.wait_for(lambda s: "Detecting protocol" not in s.text and "Telnet" in s.text)
                        continue
                    peer.sendall(b"SSH-2.0-fixture\r\n")
                    peer.shutdown(socket.SHUT_WR)
                    client.wait_text("SSH detected")
                client.text("n")
                client.wait_text("Use SSH")
                client.wait_text("Allow AES128-CBC unchanged")
                client.text("y")
                frame = client.wait_for(lambda s: "Accept Early Data" in s.text and "Confirm" not in s.text
                                        and "SSH" in s.text)
                assert str(port) in frame.text, frame.text
            client.key("tab")
            client.key("enter")
            client.wait_for(lambda s: "Alpha" in s.text and "Edit Directory Entry" not in s.text)
            saved = (root / "syncterm.lst").read_text()
            assert "ConnectionType=SSH" in saved and f"Port={port}\n" in saved


def menu_shortcuts(executable, reports):
    for interface in ("Classic", "Retro"):
        with listener() as server:
            entries = "".join(f"[{name}]\nConnectionType=Raw\nAddress=127.0.0.1\n"
                              f"Port={server.getsockname()[1]}\nHidePopups=true\nComment={comment}\n"
                              for name, comment in (("Alpha", "Start here"), ("Café One", "First match"),
                                                    ("Beta", "Skip this"), ("Café Two", "Second match")))
            with fixture(executable, entries=entries, settings=f"MainUI={interface}\n",
                         reports=reports) as (client, root):
                client.wait_text("Start here")
                if interface == "Classic":
                    client.key("tab")
                    client.key("f1")
                    client.wait_text("Entry Comment")
                    client.key("escape")
                    client.key("escape")
                    client.wait_text("Start here")
                client.key(6, 2)  # Ctrl-F
                client.wait_text("Find")
                client.text("FÉ")
                client.key("enter")
                client.wait_text("First match")
                client.key("enter")
                with server.accept()[0] as peer:
                    peer.sendall(b"FIND-SESSION")
                    client.wait_text("FIND-SESSION")
                client.wait_text("First match")
                client.key(7, 2)  # Ctrl-G
                client.wait_text("Second match")
                client.key(7, 2)
                client.wait_text("First match")

    def prepare(root):
        write_script(root, "zzz_shortcut_position", '''
import "syncterm" for Host, WON, Mod
import "main_menu" for MainMenu
MainMenu.registerCommand(121, Mod.command, "Alt-Y", "Capture selection", Fn.new {|app, connected|
  var list = app.root.children[1].children[0]
  Host.print("SHORTCUT-SELECTION " + WON.serialize(list.selectedItem))
})
''', "menu")

    with fixture(executable, entries="[Alpha]\n[Café One]\n[Café Two]\n",
                 prepare=prepare, reports=reports) as (client, root):
        def selection():
            pattern = rb'SHORTCUT-SELECTION ("[^\r\n]+")'
            count = len(re.findall(pattern, client.stderr))
            client.command_key(21)
            client.wait_for(lambda s: len(re.findall(pattern, client.stderr)) > count)
            return json.loads(re.findall(pattern, client.stderr)[-1])

        client.wait_text("Directory: Name")
        # Native backends supply C0 key events; logical text with Control is
        # also a supported input form. Both must reach the same commands.
        for text_form in (False, True):
            def shortcut(letter):
                if text_form:
                    client.text(letter, 2)
                else:
                    client.key(ord(letter) - 96, 2)

            client.key("home")
            shortcut("f")
            client.wait_text("Find")
            client.text("FÉ")
            client.key("enter")
            assert selection() == "Café One"
            shortcut("g")
            assert selection() == "Café Two"
            shortcut("g")
            assert selection() == "Café One"
            shortcut("s")
            client.wait_text("Sort Profiles")
            client.key("escape")
            client.wait_text("Directory: Name")
            shortcut("d")
            client.wait_text("Quick Connect")
            client.key("escape")
            client.wait_text("Directory: Name")

        # Desktop Ctrl+` is a physical shortcut: the key may produce no text.
        client.physical_key(41, True, 2)
        client.physical_key(41, False, 2)
        client.wait_text("(main_menu) wren>")
        client.key("escape")
        client.wait_text("Directory: Name")
        for text_form in (False, True):
            if text_form:
                client.text("`", 2)
            else:
                client.key(96, 2)
            client.wait_text("(main_menu) wren>")
            client.key("escape")
            client.wait_text("Directory: Name")


def bbs_setters(executable, reports):
    source = (SOURCE / "src/tests/wren/bbs_setters.wren").read_text(encoding="utf-8")
    with fixture(executable, entries="[Audit]\nAddress=example.invalid\nPalette=1,2\nWrenScripts=original\n",
                 prepare=lambda root: install_suite(root, source, "bbs-setters"), reports=reports) as (client, root):
        client.wait_text("TEST-COMPLETE bbs-setters")

    # A palette saved in a different screen mode may have extra entries.
    # A whole-palette reset must remove the override from the saved profile.
    entries = ("[Mono]\nAddress=test.invalid\nScreenMode=AtariST80x25Mono\n"
               "Graphics=IGS (2.21)\nPalette=16777215,16711680,65280,0\n")
    for shortcut in (False, True):
        with fixture(executable, entries=entries, reports=reports) as (client, root):
            client.wait_text("Directory: Name")
            client.key("f2")
            frame = client.wait_text("Edit Directory Entry")
            assert "Palette" not in frame.text and "Login & Passwords" in frame.text, frame.text
            for label in ("Display", "Terminal", "File Transfers", "Log Configuration", "Wren Scripts"):
                assert any(label in line and "> ║" in line for line in frame.lines), frame.text
            for label, marker in (("Log Configuration", "Append Log File"), ("Wren Scripts", "Enter Add")):
                client.key("home")
                client.text(label)
                client.key("right")
                client.wait_text(marker)
                client.key("left")
                client.wait_for(lambda s: "Edit Directory Entry" in s.text and marker not in s.text)
            client.key("home")
            client.text("Display")
            client.key("right")
            frame = client.wait_text("Screen Mode")
            assert frame.lines[5][6:].startswith("Screen Mode"), frame.text
            client.key("end")
            client.wait_text("4 custom colors")
            if shortcut:
                client.key("delete")
            else:
                client.key("enter")
                check_lower_menu(client.wait_text("Reset to Default"))
                client.key("home")
                client.key("enter")
            client.wait_for(lambda s: any("Palette" in line and "Default" in line for line in s.lines))
            client.key("left")
            client.wait_for(lambda s: "Edit Directory Entry" in s.text and "Palette" not in s.text)
            client.key("escape")
            client.wait_text("Directory: Name")
            saved = (root / "syncterm.lst").read_text()
            assert "Palette=" not in saved and "ScreenMode=AtariST80x25Mono" in saved


def autoload(executable, reports):
    def prepare(root):
        source = '''
import "syncterm" for Console, Host
var messages = Console.entries.map {|entry| entry[2] }.toList
var previous = -1
for (text in ["EVENT-imported", "EVENT-importer", "EVENT-override"]) {
  if (messages.count {|message| message == text } != 1) Fiber.abort("module did not run exactly once: %(text)")
  var current = messages.indexOf(text)
  if (current <= previous) Fiber.abort("wrong module loading order")
  previous = current
}
'''
        install_suite(root, source.replace("EVENT", "menu"), "autoload")
        for event in ("menu", "picker"):
            write_script(root, "a_importer", f'import "z_imported"\nSystem.print("{event}-importer")\n', event)
            write_script(root, "z_imported", f'System.print("{event}-imported")\n', event)
            module = "main_menu" if event == "menu" else "file_picker"
            path = root / "scripts/auto" / event / (module + ".wren")
            original = path.read_text(encoding="utf-8") if path.exists() else (
                SOURCE / "scripts/auto" / event / (module + ".wren")).read_text(encoding="utf-8")
            write_script(root, module, original + f'\nSystem.print("{event}-override")\n', event)
            write_script(root, module, 'class Broken {\n')  # A different role must not override the entry point.
        write_script(root, "zzz_picker_assert", source.replace("EVENT", "picker") +
                     'Host.print("PICKER-AUTOLOAD-PASS")\n', "picker")
    with fixture(executable, prepare=prepare, reports=reports) as (client, root):
        client.wait_text("TEST-COMPLETE autoload")
        assert b"PICKER-AUTOLOAD-PASS" in client.stderr

    def entry_scripts(root):
        write_script(root, "after_missing", '''
import "syncterm" for Console, Conn, LogSource
if (Console.entries.any {|entry| entry[1] == LogSource.runtimeError && entry[2].contains("removed_login.wren") }) {
  Conn.sendText("script loaded")
}
''')
    options = ("WrenScripts=removed_login,after_missing\nUserName=demo\nPassword=test\n"
               "Graphics=DDO F/X 2.0\n")
    with connection(executable, reports, options=options, prepare=entry_scripts) as (client, root, peer, send):
        receive(peer, b"script loaded", root / "wire.bin")
        send(b"Login: ")
        client.wait_text("Login: ")
        client.command_key(38)  # L on the desktop keyboard.
        assert receive(peer, b"demo\r") == b"demo\r"
        send(b"\r\nPassword: ")
        assert receive(peer, b"test\r") == b"test\r"
        for _ in range(2):
            client.command_key(37)  # K sends just the password, including on confirmation.
            assert receive(peer, b"test\r") == b"test\r"
        send(b"\r\nUN: ")
        client.wait_text("UN:")
        client.command_key(38)  # No system password, so no second login or Return.
        assert not select.select([peer], [], [], 0.6)[0]
        assert b"removed_login.wren" in client.stderr

    def failing_view(root):
        write_script(root, "scrollback_view", '''
class ScrollbackView {
  static run() { Fiber.abort("test scrollback failure") }
}
''', "connected")

    # Both calls run outside Hook.dispatch_. An abort must leave the next
    # queued wake, the connected VM and ordinary terminal input usable.
    script = '''
import "syncterm" for Conn, Hook, Key, Wake
Hook.onKey(Key.f10) {|event|
  var worker = Fiber.new {
    Fiber.yield()
    Fiber.abort("test wake failure")
  }
  worker.call()
  Wake.post(worker, null)
  Wake.post(Fiber.new { Conn.sendText("awake") }, null)
  return true
}
Hook.onKey(Key.f11) {|event|
  Conn.scrollback()
  return true
}
'''
    with connection(executable, reports, script=script, prepare=failing_view) as (client, root, peer, send):
        client.key("f10")
        receive(peer, b"awake")
        client.wait_for(lambda f: b"runtime test wake failure" in client.stderr)
        client.key("f11")
        client.wait_for(lambda f: b"runtime test scrollback failure" in client.stderr)
        client.text("ok")
        receive(peer, b"ok")
        send(b"still connected")
        client.wait_text("still connected")


def login(executable, reports):
    def quiet(peer):
        assert not select.select([peer], [], [], 0.6)[0], "unsolicited login output"

    options = "UserName=demo\nPassword=test\nSystemPassword=extra\n"
    # The same Telnet negotiation can lead to either an empty name field
    # or a printed alias and a password prompt before Alt+L is pressed.
    for accepted in (True, False):
        with connection(executable, reports, transport="Telnet", options=options) as (client, root, peer, send):
            send(bytes.fromhex("ff fd 00 ff fb 00 ff fd 27 ff fa 27 01 00") + b"USER\xff\xf0")
            receive(peer, b"\xff\xfa\x27\x00\x00USER\x01demo\xff\xf0")
            send(b"\r\nLogin: ")
            if accepted:
                send(b"De\x1b[1;36mMo\x1b[0m\r\nPassword: ")
                client.wait_text("Password:")
            else:
                client.wait_text("Login:")
            client.command_key(38)
            if not accepted:
                assert receive(peer, b"demo\r") == b"demo\r"
                quiet(peer)
                send(b"demo")
                quiet(peer)
                send(b"\r\n")
                quiet(peer)
                send(b"Pass\x1b[1;36mword:\x1b[0m ")
            assert receive(peer, b"test\r") == b"test\r"
            quiet(peer)
            send(b"\r\nSY: ")
            assert receive(peer, b"extra\r") == b"extra\r"
            quiet(peer)
            send(b"\r\nAnother field > ")
            client.wait_text("Another field")
            client.physical_key(38, True, COMMAND, repeat=True)
            client.physical_key(38, False, COMMAND)
            quiet(peer)
            for _ in range(2):
                client.command_key(38)
                assert receive(peer, b"\r") == b"extra\r"

    # No prompt vocabulary. An ANSI form can simply move the cursor to
    # another field. A repaint at the original position is not a new field.
    with connection(executable, reports, options=options) as (client, root, peer, send):
        send(b"\x1b[3;5HUN: \x1b[5;5H*** \x1b[3;9H")
        client.wait_for(lambda s: "UN:" in s.text and s.application["cterm.y"] == 3)
        client.command_key(38)
        assert receive(peer, b"demo\r") == b"demo\r"
        send(b"\x1b[3;5HUN: ")
        quiet(peer)
        send(b"\x1b[5;9H")
        assert receive(peer, b"test\r") == b"test\r"
        client.text("!")
        assert receive(peer, b"!") == b"!"
        send(b"\r\nNext field > ")
        quiet(peer)

    options_utf8 = "UserName=Étoile\nPassword=test\n"
    with connection(executable, reports, encoding="UTF-8", options=options_utf8) as (client, root, peer, send):
        send("Nom > Éto".encode())
        client.wait_text("Éto")
        client.command_key(38)
        send(b"ile")
        quiet(peer)
        send(b"\r\nSecret > ")
        assert receive(peer, b"test\r") == b"test\r"

    # A longer word ending in the alias isn't an autofilled name.
    with connection(executable, reports, options=options) as (client, root, peer, send):
        send(b"Superdemo\r\nQui etes-vous ? ")
        client.wait_text("Qui etes-vous")
        client.command_key(44)
        click_text(client, client.wait_text("Login & Passwords"), "Login & Passwords")
        click_text(client, client.wait_text("Send Login"), "Send Login")
        assert receive(peer, b"demo\r") == b"demo\r"
        client.command_key(37)
        assert receive(peer, b"test\r") == b"test\r"
        send(b"\r\nSecret > ")
        quiet(peer)
        # The menu and shortcut share an attempt, even after Alt+K took over.
        client.command_key(38)
        assert receive(peer, b"\r") == b"extra\r"

    # A name can have just been printed, with no prompt on the new line yet.
    with connection(executable, reports, options=options) as (client, root, peer, send):
        send(b"UN:demo\r\n")
        client.wait_for(lambda s: "UN:demo" in s.text and s.application["cterm.y"] == 2)
        client.command_key(38)
        quiet(peer)
        send(b"> ")
        assert receive(peer, b"test\r") == b"test\r"
        send(b"****")
        quiet(peer)
        send(b"\r\n> ")
        assert receive(peer, b"extra\r") == b"extra\r"

    # Ignore a second shortcut during the wait. Even a timed-out first
    # attempt counts as the login for this connection.
    with connection(executable, reports, options=options) as (client, root, peer, send):
        send(b"Name? ")
        client.wait_text("Name?")
        client.command_key(38)
        assert receive(peer, b"demo\r") == b"demo\r"
        client.command_key(38)
        assert not select.select([peer], [], [], 10.5)[0]
        send(b"\r\nAnother prompt > ")
        quiet(peer)
        client.command_key(38)
        assert receive(peer, b"\r") == b"extra\r"


def passwords(executable, reports):
    def check_default_password(password):
        assert re.fullmatch(rb"[A-Za-z0-9!@#$%^&*_=+-]{16}", password)
        assert all(re.search(pattern, password) for pattern in (b"[A-Z]", b"[a-z]", b"[0-9]"))
        assert not password.isalnum()

    # Classic uses the regular Settings list and keeps the directory underneath.
    with fixture(executable, reports=reports, settings="MainUI=Classic\n", entries="[Alpha]\nAddress=alpha.example\n") as (client, root):
        click_text(client, client.wait_text("Password Manager"), "Password Manager")
        click_text(client, client.capture(), "Password Manager")
        frame = client.wait_text("Manage Entry")
        y = next(i for i, line in enumerate(frame.lines) if "Manage Entry" in line)
        assert "[■][?]" in frame.lines[y - 3] and "Password Manager" in frame.lines[y - 2], frame.text
        # The centred manager covers part of the shorter Settings pane's title.
        assert "Personal dialing list" not in frame.text, frame.text
        assert "Directory: Name" in frame.text and "Information" in frame.text, frame.text
        client.key("f1")
        client.wait_text("Manage Entry changes")
        client.key("escape")
        client.wait_text("Manage Entry")
        client.key("escape")
        client.wait_for(lambda s: "Manage Entry" not in s.text and "Password Manager" in s.text
                        and "SyncTERM Settings" in s.text)

        # Save a fixture password locally through the real Settings menu.
        client.key("enter")
        check_centered_choice(client.wait_text("Manage Entry"), "Password Manager")
        client.key("enter")
        assert client.wait_text("Select entries").lines[2][4] == "╔"
        client.key("enter")
        check_lower_menu(client.wait_text("System Password"))
        client.key("enter")
        entry = client.wait_text("Link System Credential")
        assert entry.lines[2][-5] == "╗", entry.text
        client.key("enter")
        generator = client.wait_text("Symbol alphabet")
        assert generator.lines[-4][4] == "╚", generator.text
        client.key("escape")
        client.wait_for(lambda f: "Symbol alphabet" not in f.text and "Link System Credential" in f.text)
        client.key("end")
        client.key("enter")
        check_centered_choice(client.wait_text("Save password to"), "Save password to")
        client.key("enter")
        client.wait_text("Enter Password - Personal List")
        client.text("sample123")
        frame = client.wait_text("*********")
        y = next(y for y, row in enumerate(frame.lines) if "Enter Password - Personal List" in row)
        assert "Password: *********" in frame.lines[y + 1] and "╚" in frame.lines[y + 2], frame.text
        assert "sample123" not in frame.text
        client.key("enter")
        client.wait_for(lambda s: "Enter Password" not in s.text and "Manage Entry" not in s.text and "SyncTERM Settings" in s.text)
        assert "Password=sample123" in (root / "syncterm.lst").read_text()

    # Force a pending poll for each linked field without accessing a real store.
    # The next connection popup must not inherit a password dialog underneath it.
    def pending_lookup(root):
        store = """
class Store {
  static secretStart_(action, p, sys, ref, password, name) {
    __pending = true
    __value = ref
  }
  static secretPoll_(cancel) {
    if (cancel) Fiber.abort("unexpected cancellation")
    if (!__pending) return [__value]
    __pending = false
  }
}
"""
        module = (SOURCE / "scripts/menu_password.wren").read_text(encoding="utf-8")
        write_script(root, "menu_password", store + module.replace("Menu.secret", "Store.secret"))
        install_suite(root, """
import "syncterm_menu" for Menu
import "menu_password" for PasswordManager
if (Menu.load(null) != null) Fiber.abort("load")
var p = PasswordManager.resolve_(Menu.entries[0].profile.copy(), "Alpha")[0]
if (p.password != "login" || p.syspass != "extra") Fiber.abort("lookup")
""")

    with fixture(executable, reports=reports, prepare=pending_lookup,
                 entries="[Alpha]\nPasswordRef=login\nSystemPasswordRef=extra\n") as (client, _):
        frame = client.wait_text("TEST-COMPLETE DONE")
        assert "Password Manager" not in frame.text and "Escape cancels" not in frame.text, frame.text

    # Only an exact, linked field match can be removed. Check both persistence and the live model.
    policy = """
import "syncterm_menu" for Menu
import "menu_password" for PasswordManager
class Store {
  static request_(action, p, sys, ref, password, name) {
    if (action != 1 || ref == "") Fiber.abort("unexpected lookup")
    return [sys ? "mismatch" : "verified"]
  }
}
if (Menu.load(null) != null) Fiber.abort("load")
var s = Menu.settings
s.requireSystemPasswords = true
if (s.apply() == null || Menu.settings.requireSystemPasswords) Fiber.abort("migration bypassed")
import "ui_app" for App
var app = App.new()
if (!app.runModalSync_(Fn.new { PasswordManager.clear_(app, Store) })) Fiber.abort("verification")
var entry = Menu.entries[0]
if (entry.profile.password != "" || entry.profile.syspass != "keep" ||
    entry.profile.passwordRef != "login" || Menu.defaults.password != "default") Fiber.abort("unsafe removal")
if (Menu.entries[1].profile.password != "unlinked") Fiber.abort("unlinked")
if (s.save() == null || Menu.settings.requireSystemPasswords) Fiber.abort("partial migration accepted")
"""
    entries = ("Password=default\n[Alpha]\nAddress=test.invalid\nPassword=verified\nPasswordRef=login\n"
               "SystemPassword=keep\nSystemPasswordRef=extra\n[Beta]\nPassword=unlinked\n")
    with fixture(executable, reports=reports, entries=entries,
                 prepare=lambda root: install_suite(root, policy)) as (client, root):
        client.wait_text("Delete only local copies")
        client.text("y")
        client.wait_text("Deleted 1 verified")
        client.key("enter")
        client.wait_text("TEST-COMPLETE DONE")
        saved = (root / "syncterm.lst").read_text()
        assert "Password=verified" not in saved and "PasswordRef=login" in saved
        assert all(text in saved for text in ("Password=default", "SystemPassword=keep", "Password=unlinked"))

    policy = """
import "syncterm_menu" for Menu, MenuError
import "menu_password" for PasswordManager
if (Menu.load(null) != null) Fiber.abort("load")
var s = Menu.settings
s.requireSystemPasswords = true
if (s.save() != null || !Menu.settings.requireSystemPasswords) Fiber.abort("require")
var entry = Menu.entries[0]
var p = entry.profile.copy()
p.password = "blocked"
if (entry.saveDraft(p, entry.name, entry.sortOrder) == null) Fiber.abort("update")
if (!(Menu.createFromProfile("Copy", p, entry.sortOrder) is MenuError)) Fiber.abort("create")
if (Menu.saveDefaults(p) == null) Fiber.abort("defaults")
import "ui_app" for App
var app = App.new()
if (app.runModalSync_(Fn.new { PasswordManager.settings(app) })) Fiber.abort("cancel")
"""
    with fixture(executable, reports=reports, entries="[Alpha]\nAddress=bbs.invalid\nUserName=test\n",
                 settings='PasswordGenerator=[16,1,1,1,-1,"!@",""]\n',
                 prepare=lambda root: install_suite(root, policy)) as (client, root):
        assert "Import from System Store" not in client.wait_text("Manage Entry").text
        client.key("enter")
        client.wait_text("Select entries")
        client.key("enter")
        client.wait_text("System Password")
        client.key("enter")
        assert "Import to Personal List" not in client.wait_text("Link System Credential").text
        client.key("end")
        client.key("enter")
        client.wait_text("Enter Password - System Store")
        client.key("escape")
        client.wait_text("Link System Credential")
        client.key("home")
        client.key("enter")
        assert f"{'Symbols':24}Off" in client.wait_text(f"{'Length':24}16").text
        client.key("enter")
        assert "Save to Personal List" not in client.wait_text("Save to System Store").text
        for label in (f"{'Length':24}16", "Link System Credential", "System Password", "Select entries",
                      "Manage Entry", "TEST-COMPLETE DONE"):
            client.key("escape")
            client.wait_text(label)
        assert "blocked" not in (root / "syncterm.lst").read_text()

    # Follow the default in both editors, then cancel before any system store access.
    editors = """
import "syncterm_menu" for Menu
import "menu_bbs_editor" for BbsEditor
import "menu_dos_forms" for DosForms
import "ui_app" for App
if (Menu.load(null) != null) Fiber.abort("load")
var app = App.new()
var entry = Menu.entries[0]
var draft = BbsEditor.draft_(entry)
var rows = BbsEditor.rows_(app, entry, draft, false)
app.runModalSync_(Fn.new {
  rows.where {|r| r[3][0] == "Password" }.toList[0][1].call()
  var fields = DosForms.entryFields_(app, entry.profile.copy(), draft, false, 0)
  fields.where {|f| f[0] == "System Password" }.toList[0][6].call()
})
if (!BbsEditor.sameDraft_(draft, BbsEditor.draft_(entry))) Fiber.abort("cancel modified the draft")
"""
    with fixture(executable, reports=reports, settings="PreferSystemPasswords=true\n",
                 entries="[Alpha]\nConnectionType=Telnet\nAddress=test.invalid\nUserName=test\n",
                 prepare=lambda root: install_suite(root, editors)) as (client, root):
        for _ in range(2):
            client.wait_text("Save password to")
            client.key("enter")
            client.wait_text("Enter Password - System Store")
            client.key("escape")
        client.wait_text("TEST-COMPLETE DONE")

    # Change SSH to Telnet in the live editor. No store access is needed to keep a link.
    change = """
import "syncterm_menu" for Menu
import "syncterm" for ConnType
import "menu_bbs_editor" for BbsEditor
if (Menu.load(null) != null) Fiber.abort("load")
var before = Menu.entries[0].profile.copy()
BbsEditor.editStandalone(Menu.entries[0], false, false)
if (Menu.load(null) != null) Fiber.abort("reload")
var after = Menu.entries[0].profile
if (after.connType != ConnType.telnet || after.port != 23 || after.password != "" ||
    after.passwordRef == before.passwordRef || after.systemPasswordRef != "" ||
    after.syspass != "local-copy" ||
    Menu.rebindSecret_(after, before, false, "Alpha") != before.passwordRef) Fiber.abort("saved links")
"""
    entries = ("[Alpha]\nConnectionType=SSH\nPort=22\nAddress=test.invalid\nUserName=test\n"
               "PasswordRef=ssh:22:0:12:test.invalid:4:test:login\nSystemPassword=local-copy\n"
               "SystemPasswordRef=ssh:22:1:12:test.invalid:4:test:extra\n")
    with fixture(executable, reports=reports, entries=entries,
                 prepare=lambda root: install_suite(root, change)) as (client, root):
        client.wait_text("Edit Directory Entry")
        client.key("down")
        client.key("down")
        for attempt in range(2):
            client.key("enter")
            client.wait_text("Raw TCP")
            client.key("up")
            client.key("up")
            client.key("enter")
            frame = client.wait_text("Keep using this credential")
            assert "no local password" in frame.text and "unencrypted" in frame.text, frame.text
            assert "local-copy" not in frame.text
            if not attempt:
                client.key("f1")
                client.wait_text("Keeping a credential")
                client.key("escape")
                client.wait_text("Keep using this credential")
            client.key("home")
            client.key("enter")
            frame = client.wait_text("use local password")
            assert "System Password" in frame.text and "local-copy" not in frame.text, frame.text
            if not attempt:
                client.key("escape")
                client.wait_for(lambda s: "Keep using this credential" not in s.text and
                                any("Connection Type" in line and "SSH" in line for line in s.lines))
            else:
                client.key("end")
                client.key("up")
                client.key("enter")
                client.wait_for(lambda s: "Keep using this credential" not in s.text and
                                any("Connection Type" in line and "Telnet" in line for line in s.lines))
        client.key("escape")
        client.wait_text("TEST-COMPLETE DONE")

    # Batch policy runs against a private in-memory store, never the desktop keyring.
    source = """
import "menu_ui" for MenuUi
import "syncterm_menu" for Menu
import "menu_password" for PasswordManager
class Store {
  static request_(action, p, sys, ref, password, name) {
    if (p.user == "existing") {
      if (action != 0) Fiber.abort("unselected match accessed")
      return ["", ["external", "Shared account"]]
    }
    if (ref != "") {
      if (action != 1) Fiber.abort("overwrote a linked credential")
      return ["other"]
    }
    if (action == 0) return [""]
    if (action != 2 || password == "") Fiber.abort("unexpected operation")
    return [password, [sys ? "system-link" : "login-link", "Test"]]
  }
}
if (Menu.load(null) != null) Fiber.abort("load failed")
import "ui_app" for App
var app = App.new()
if (app.runModalSync_(Fn.new { PasswordManager.settings(app) })) Fiber.abort("back navigation saved a change")
MenuUi.choiceStandalone("Password Manager", "System password for test@sbbs:10023",
    ["telnet 10023  test@sbbs (telnet:10023 system)", "Create a new credential"], null)
if (app.runModalSync_(Fn.new { PasswordManager.exportAll_(app, Menu.entries, Store) })) Fiber.abort("cancel exported")
if (!app.runModalSync_(Fn.new { PasswordManager.exportAll_(app, Menu.entries, Store) })) Fiber.abort("export failed")
"""
    entries = ("[First]\nUserName=test\nAddress=one.invalid\nPassword=first\nSystemPassword=second-fixture\n"
               "[Second]\nUserName=test\nAddress=two.invalid\nPassword=third\n"
               "[Unlinked]\nUserName=existing\nAddress=three.invalid\nPassword=local\n"
               "[Linked]\nUserName=test\nAddress=four.invalid\nPassword=local\nPasswordRef=linked\n"
               "[Empty]\nUserName=test\nAddress=five.invalid\n")
    with fixture(executable, reports=reports, entries=entries,
                 prepare=lambda root: install_suite(root, source)) as (client, root):
        def navigate(key, expected):
            client.key(key)
            client.wait_text(expected)

        client.wait_text("Manage Entry")
        navigate("enter", "Select entries")
        client.key("down")
        client.key("down")
        navigate("enter", "System Password")
        navigate("escape", "Select entries")
        navigate("enter", "four.invalid")
        navigate("enter", "Unlink System Credential")
        navigate("enter", f"{'Length':24}16")
        client.key("down")
        client.key("down")
        navigate("enter", "Set minimum")
        navigate("enter", "Enter 0 to 128")
        navigate("escape", "Set minimum")
        navigate("escape", f"{'Length':24}16")
        client.key("home")
        navigate("enter", "Generated Password")
        navigate("enter", "Replace the existing password?")
        navigate("escape", "Generated Password")
        navigate("escape", f"{'Length':24}16")
        navigate("escape", "Unlink System Credential")
        navigate("escape", "System Password")
        navigate("escape", "Select entries")
        client.key("up")
        navigate("enter", "one.invalid")
        client.key("down")
        navigate("enter", "Show Current Password")
        client.key("down")
        navigate("enter", "Current Password")
        client.wait_text("second-fixture")
        navigate("escape", "Show Current Password")
        assert "second-fixture" not in client.capture().text
        navigate("escape", "System Password")
        navigate("escape", "Select entries")
        navigate("escape", "Manage Entry")
        client.key("down")
        client.key("down")
        navigate("enter", "All Personal Entries")
        navigate("enter", "Export all")
        navigate("escape", "All Personal Entries")
        navigate("escape", "Manage Entry")
        client.key("escape")
        client.wait_text("telnet 10023  test@sbbs (telnet:10023 system)")
        client.key("escape")
        client.wait_text("Export all")
        client.text("n")
        assert (root / "syncterm.lst").read_text() == entries
        client.wait_text("Export all")
        assert b"second-fixture" not in client.stderr
        client.text("y")
        summary = client.wait_text("3 passwords exported")
        assert "Existing match" in summary.text and "Linked password differs" in summary.text
        client.key("enter")
        client.wait_text("TEST-COMPLETE DONE")
        saved = (root / "syncterm.lst").read_text()
        assert saved.count("login-link") == 2 and saved.count("system-link") == 1
        assert "PasswordRef=linked" in saved and "external" not in saved
        assert all(value in saved for value in ("first", "second", "third"))

    for encoding in ("CP437", "UTF-8"):
        options = "UserName=demo\nSystemPassword=extra\n"
        with connection(executable, reports, encoding=encoding, options=options) as (client, root, peer, send):
            send(b"Registration")
            client.wait_text("Registration")
            client.command_key(37)
            client.wait_text(f"{'Symbols':24}Minimum 1")
            client.key("f1")
            client.wait_text("Symbol alphabet controls")
            client.key("escape")
            client.wait_text(f"{'Symbols':24}Minimum 1")
            client.key("escape")
            client.wait_text("Registration")
            client.command_key(37)
            client.wait_text("Generate Password")
            client.key("enter")
            preview = client.wait_text("Generated Password")
            assert "****************" in preview.text
            client.key("enter")
            client.wait_text("Registration")
            contents = (root / "syncterm.lst").read_text(encoding="utf-8")
            match = re.search(r"(?mi)^Password\s*=\s*(\S{16})$", contents)
            assert match, "generated password not saved"
            password = match[1].encode("ascii")
            check_default_password(password)
            assert password not in client.stderr
            # A marker before either shortcut detects accidental transmission on save.
            client.text("!")
            assert receive(peer, b"!") == b"!"
            for _ in range(2):
                client.command_key(37)
                assert receive(peer, password + b"\r") == password + b"\r"
            send(b"\r\nUser Name: ")
            client.wait_text("User Name:")
            client.command_key(38)
            assert receive(peer, b"demo\r") == b"demo\r"
            send(b"\r\nPassword: ")
            assert receive(peer, password + b"\r") == password + b"\r"
            send(b"\r\nSystem password: ")
            assert receive(peer, b"extra\r") == b"extra\r"

    # ATASCII Return is 0x9b. Both shortcuts must use the terminal key mapping.
    with listener() as server:
        entries = ("[Atari]\nConnectionType=Raw\nAddress=127.0.0.1\n"
                   f"Port={server.getsockname()[1]}\nScreenMode=Atari\nEncoding=ATASCII\n"
                   "UserName=USER\nPassword=PASS\nSystemPassword=EXTRA\nHidePopups=true\n")
        with fixture(executable, entries=entries, reports=reports) as (client, root):
            client.wait_text("Atari")
            client.key("enter")
            with server.accept()[0] as peer:
                client.wait_for(lambda s: s.application.get("connected") == 1)
                client.key("enter")
                assert receive(peer, b"\x9b") == b"\x9b"
                for _ in range(2):
                    client.command_key(37)
                    assert receive(peer, b"\x9b") == b"PASS\x9b"
                client.command_key(38)
                for prompt, expected in ((b"NAME?", b"USER"), (b"PW:", b"PASS"), (b"SY:", b"EXTRA")):
                    peer.sendall(b"\x9b" + prompt + b" ")
                    assert receive(peer, b"\x9b") == expected + b"\x9b"
                client.command_key(38)
                assert receive(peer, b"\x9b") == b"EXTRA\x9b"
            client.wait_text("Directory: Name")
            # Reconnecting the same entry starts a new first login.
            client.key("enter")
            with server.accept()[0] as peer:
                client.wait_for(lambda s: s.application.get("connected") == 1)
                peer.sendall(b"NAME? ")
                client.command_key(38)
                assert receive(peer, b"\x9b") == b"USER\x9b"
            client.wait_text("Directory: Name")

    # Regenerate from the Online Menu using the saved global rules.
    rules = 'PasswordGenerator=[8,-1,-1,-1,8,"+!","!"]\n'
    with connection(executable, reports, options="Password=existing\n", settings=rules) as (client, root, peer, send):
        client.command_key(44)  # Z
        click_text(client, client.wait_text("SyncTERM Online Menu"), "Login")
        click_text(client, client.wait_text("Generate Password"), "Generate Password")
        client.wait_text(f"{'Length':24}8")
        client.key("enter")
        client.wait_text("Generated Password")
        client.key("enter")
        client.wait_text("Replace the existing password?")
        client.text("y")
        client.command_key(37)
        assert receive(peer, b"\r") == b"++++++++\r"

    # An invalid link must not silently fall back to a stale local copy.
    with listener() as server:
        entries = ("[Changed]\nConnectionType=Raw\nAddress=127.0.0.1\nUserName=test\n"
                   f"Port={server.getsockname()[1]}\nPassword=stale\nPasswordRef=other-host\n")
        with fixture(executable, entries=entries, reports=reports) as (client, root):
            client.wait_text("Changed")
            client.key("enter")
            client.wait_text("Enter for this session")
            client.key("down")
            client.key("down")
            client.key("enter")
            client.wait_text("Password Manager")
            client.text("temporary")
            client.key("enter")
            with server.accept()[0] as peer:
                client.wait_for(lambda s: s.application.get("connected") == 1)
                client.command_key(37)
                assert receive(peer, b"\r") == b"temporary\r"
            client.wait_text("Directory: Name")
            assert "temporary" not in (root / "syncterm.lst").read_text(encoding="utf-8")

    with connection(executable, reports, extra=("-S",)) as (client, root, peer, send):
        send(b"Session only")
        client.wait_text("Session only")
        client.command_key(37)
        client.wait_text("Generate Password")
        client.key("enter")
        client.wait_text("Save for This Session")
        client.key("enter")
        client.wait_text("Session only")
        client.command_key(37)
        sent = receive(peer, b"\r")
        assert sent.endswith(b"\r")
        check_default_password(sent[:-1])
        assert "Password=" not in (root / "syncterm.lst").read_text(encoding="utf-8")

    # A session-only Quick Connect must not re-offer the generated password at disconnect.
    with listener() as server, fixture(
            executable, reports=reports, quiet=False, settings="PromptSave=true\n",
            extra=[f"raw://127.0.0.1:{server.getsockname()[1]}"]) as (client, root):
        with server.accept()[0] as peer:
            client.wait_for(lambda s: s.application.get("connected") == 1)
            client.command_key(37)
            client.wait_text("Save a personal entry")
            client.key("down")
            client.key("enter")
            client.wait_text("Generate Password")
            client.key("enter")
            client.wait_text("Save for This Session")
            client.key("enter")
            client.command_key(37)
            sent = receive(peer, b"\r")
            assert sent.endswith(b"\r")
            check_default_password(sent[:-1])
            client.command_key(35)
            client.wait_text("Disconnect... Are you sure?")
            client.text("y")
        client.process.wait(timeout=10)
        assert client.process.returncode == 0, client.diagnostics()
        assert "Password=" not in (root / "syncterm.lst").read_text(encoding="utf-8")


def recovery(executable, reports, close=False):
    def prepare(root):
        install_suite(root, '''
import "syncterm" for Host
if (Host.pickFile(".", "*", 0) != null) Fiber.abort("recovery returned a selection")
''', "recovery")
        write_script(root, "file_picker", 'class Broken {\n', "picker")
    with fixture(executable, prepare=prepare, reports=reports) as (client, root):
        client.wait_text("File picker error")
        if close:
            client.close()
        else:
            client.key("escape")
            client.wait_text("TEST-COMPLETE recovery")


def menu_error(executable, reports):
    with tempfile.TemporaryDirectory(prefix="syncterm-menu-error-") as directory:
        root = Path(directory)
        (root / "syncterm.ini").write_text("[SyncTERM]\nConfirmClose=false\n", encoding="utf-8")
        write_script(root, "broken_addon", "class Broken {\n", "menu")
        process = subprocess.run([executable, "--test-control", "--test-directory", directory, "-q"],
                                 input=b"", stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                 env=environment(), timeout=15,
                                 creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        assert process.returncode != 0 and b"cannot initialize the menu" in process.stderr, process.stderr


def cancel_web_lists(executable, reports):
    cached = b"[Cached BBS]\nAddress=cached.example\n"

    def prepare(root):
        cache = root / "cache" / "syncterm-system-cache"
        cache.mkdir(parents=True)
        (cache / "Slow.lst").write_bytes(cached)

    with listener() as slow, listener() as fast:
        settings = (f"[WebLists]\nSlow=http://127.0.0.1:{slow.getsockname()[1]}/list\n"
                    f"Fast=http://127.0.0.1:{fast.getsockname()[1]}/list\n")
        with fixture(executable, settings=settings, prepare=prepare, reports=reports) as (client, root):
            with slow.accept()[0] as stalled, fast.accept()[0] as ready:
                receive(stalled, b"\r\n\r\n")
                receive(ready, b"\r\n\r\n")
                stalled.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: 1024\r\n\r\n[Partial]\n")
                body = b"[Updated BBS]\nAddress=updated.example\n"
                ready.sendall(f"HTTP/1.1 200 OK\r\nContent-Length: {len(body)}\r\n\r\n".encode() + body)
                frame = client.wait_for(lambda s: "Reading response" in s.text and "Done" in s.text,
                                        timeout=3)
                assert "Esc to cancel" in frame.text, frame.text
                client.key("escape")
                frame = client.wait_for(lambda s: "Cached BBS" in s.text and "Updated BBS" in s.text,
                                        timeout=3)
                # Enter a submenu to catch Escape leaking through after the first directory frame.
                click_text(client, frame, "Program Settings")
                click_text(client, client.capture(), "Program Settings")
                client.wait_text("Directory & Passwords", timeout=3)
                stalled.settimeout(2)
                with contextlib.suppress(ConnectionResetError):
                    assert stalled.recv(1) == b""
                cache = root / "cache" / "syncterm-system-cache"
                assert (cache / "Slow.lst").read_bytes() == cached
                assert not (cache / "Slow.new").exists()

    # A close request must still reach the application after interrupting the wait.
    with listener() as server:
        settings = f"[WebLists]\nClose=http://127.0.0.1:{server.getsockname()[1]}/list\n"
        with fixture(executable, settings=settings, reports=reports) as (client, root):
            with server.accept()[0] as peer:
                receive(peer, b"\r\n\r\n")
                client.wait_text("Reading headers", timeout=3)
                client.event(7)
                assert client.process.wait(timeout=3) == 0


def cancel_web_add(executable, reports):
    with listener() as server:
        def prepare(root):
            install_suite(root, f'''
import "syncterm" for IOErr
import "syncterm_menu" for Menu
if (Menu.load(null) != null) Fiber.abort("load fixture")
var error = Menu.addWebList("Slow", "http://127.0.0.1:{server.getsockname()[1]}/list", 0)
if (error == null || error.code != IOErr.cancelled) Fiber.abort("expected cancellation")
if (Menu.webListsDirty || Menu.webLists.count != 0) Fiber.abort("cancelled addition persisted")
''', "cancel-add")

        with fixture(executable, prepare=prepare, reports=reports) as (client, root):
            with server.accept()[0] as peer:
                receive(peer, b"\r\n\r\n")
                client.text("\x1b")
                client.wait_text("TEST-COMPLETE cancel-add", timeout=3)


def web_list(executable, reports):
    cancel_web_lists(executable, reports)
    cancel_web_add(executable, reports)
    with listener() as server:
        errors = []
        def serve():
            try:
                with server.accept()[0] as peer:
                    receive(peer, b"\r\n\r\n")
                    body = b"[Downloaded]\nAddress=downloaded.example\n"
                    peer.sendall(f"HTTP/1.1 200 OK\r\nContent-Length: {len(body)}\r\nConnection: close\r\n\r\n".encode() + body)
            except BaseException as error:
                errors.append(error)
        worker = threading.Thread(target=serve)
        worker.start()
        try:
            source = f'''
import "syncterm_menu" for Menu
if (Menu.load(null) != null) Fiber.abort("load fixture")
if (Menu.addWebList("Fetched", "http://127.0.0.1:{server.getsockname()[1]}/list", 0) != null) Fiber.abort("web add failed")
if (!Menu.webListsDirty || Menu.webLists.count != 1) Fiber.abort("web add state")
if (Menu.saveWebLists() != null || Menu.webListsDirty) Fiber.abort("web save")
if (Menu.addWebList("Bad", "invalid", 0) == null) Fiber.abort("fetch failure accepted")
if (Menu.webLists.count != 1 || Menu.webLists[0][0] != "Fetched" || Menu.webListsDirty) Fiber.abort("failed fetch changed configuration")
if (Menu.load(null) != null || !Menu.entries.any {{|entry| entry.name == "Downloaded" }}) Fiber.abort("downloaded list was not loaded")
if (Menu.updateWebList(0, "https://example.invalid/changed") != null || !Menu.webListsDirty) Fiber.abort("web URI edit")
if (Menu.addWebList("Bad", "invalid", 0) == null || !Menu.webListsDirty || Menu.webLists.count != 1) Fiber.abort("fetch failure lost earlier edits")
import "menu_settings_ui" for SettingsMenu
import "menu_settings_ui_test" for SettingsTestApp, SettingsMenuTest
var app = SettingsTestApp.new([
  SettingsMenuTest.row_("Directory & Passwords"), SettingsMenuTest.row_("Web Lists"),
  SettingsMenuTest.row_("Fetched"), SettingsMenuTest.answer_("https://example.invalid/edited"),
  SettingsMenuTest.cancel_, SettingsMenuTest.cancel_,
  SettingsMenuTest.row_("Prompt to Save"), SettingsMenuTest.cancel_
])
if (!SettingsMenu.program_(app, false) || app.remaining != 0 || app.alerts != 0 ||
    Menu.webLists[0][1] != "https://example.invalid/edited" || Menu.webListsDirty) Fiber.abort("program save reverted web edit")
if (Menu.deleteWebList(0) != null || Menu.webLists.count != 0 || Menu.saveWebLists() != null) Fiber.abort("web delete/save")
'''
            def prepare(root):
                write_script(root, "menu_settings_ui_test",
                             (SOURCE / "scripts/menu_settings_ui_test.wren").read_text(encoding="utf-8"))
                install_suite(root, source, "web-list")

            with fixture(executable, prepare=prepare, reports=reports) as (client, root):
                client.wait_text("TEST-COMPLETE web-list")
        finally:
            worker.join(timeout=16)
            assert not worker.is_alive(), "HTTP fixture did not shut down"
        if errors:
            raise errors[0]


def settings_ui(executable, reports):
    def edges(frame, label):
        row = next(row for row in frame.lines if label in row)
        column = row.index(label)
        return row.rindex("║", 0, column), row.index("║", column)

    def toggle_emoji(client, frame, value):
        before = edges(frame, "Colour Emoji")
        old = "No" if value == "Yes" else "Yes"
        assert any("Colour Emoji" in row and old in row for row in frame.lines), frame.text
        click_text(client, frame, "Colour Emoji")
        frame = client.wait_for(lambda s: any("Colour Emoji" in row and value in row for row in s.lines))
        assert edges(frame, "Colour Emoji") == before, frame.text
        assert any("Classic Theme Colours" in row and row[before[1] - 2:].startswith("> ║")
                   for row in frame.lines), frame.text
        return frame

    with connection(executable, reports) as (client, root, peer, send):
        send(b"ONLINE-SETTINGS")
        client.wait_text("ONLINE-SETTINGS")
        client.command_key(18)  # Alt-E opens the connected directory.
        client.wait_text("SyncTERM Settings")
        client.key("right")
        client.key("down")
        client.key("right")
        client.wait_text("Main Interface")
        client.key("left")
        client.wait_for(lambda s: "SyncTERM Settings" in s.text and "Main Interface" not in s.text)
        client.key("right")  # Settings keeps focus and the Program Settings selection.
        client.wait_text("Main Interface")
        client.key("enter")
        client.wait_text("Retro")
        client.key("left")  # A value picker has no submenu to leave.
        client.key("escape")
        client.wait_for(lambda s: "Main Interface" in s.text and "Retro" not in s.text)
        client.key("left")
        client.wait_for(lambda s: "SyncTERM Settings" in s.text and "Main Interface" not in s.text)
        client.key("left")  # Back in the docked pane, Left switches to the directory.
        client.key("enter")
        client.wait_text("Edit Directory Entry")
        client.key("left")  # The directory editor itself is a navigation root.
        client.key("escape")
        client.wait_for(lambda s: "SyncTERM Settings" in s.text and "Edit Directory Entry" not in s.text)
        client.key("escape")
        client.wait_for(lambda s: "ONLINE-SETTINGS" in s.text and "SyncTERM Settings" not in s.text)

    with fixture(executable, settings="ColorEmoji=false\n", reports=reports) as (client, root):
        frame = client.wait_text("Appearance")
        for label in ("Default Connection Settings", "Program Settings", "Appearance",
                      "Password Manager", "Package Manager", "Information"):
            assert any(re.search(re.escape(label) + r" +> ║", row) for row in frame.lines), frame.text
        for label in ("Current Screen Mode", "DOS Shell"):
            assert not any(label in row and "> ║" in row for row in frame.lines), frame.text
        for label in ("Web Lists", "List Encryption", "Font Management", "Themes", "Licenses"):
            assert label not in frame.text, frame.text
        client.key("tab", SHIFT)
        client.text("Current Screen Mode")
        client.key("right")
        client.wait_text("F2 Edit Item")  # Unmarked rows switch back to the directory.
        client.key("tab", SHIFT)
        client.text("Appearance")
        client.key("right")
        frame = client.wait_text("Colour Emoji")
        assert frame.lines[5][6:].startswith("Themes"), frame.text
        for label in ("Classic Theme Colours", "Font Management", "Amiga Font Management"):
            assert label in frame.text, frame.text
        client.key("right")  # Themes opens a preview browser.
        client.wait_text("F6 Online")
        client.key("left")
        frame = client.wait_for(lambda s: "Colour Emoji" in s.text and "F6 Online" not in s.text)
        frame = toggle_emoji(client, frame, "Yes")
        click_text(client, frame, "Classic Theme Colours")
        check_lower_menu(client.wait_text("Frame Colour"))
        client.key("left")
        client.wait_for(lambda s: "Colour Emoji" in s.text and "Frame Colour" not in s.text)
        client.key("left")
        frame = client.wait_for(lambda s: "Appearance" in s.text and "Colour Emoji" not in s.text)
        assert "ColorEmoji=true" in (root / "syncterm.ini").read_text(encoding="utf-8")
        click_text(client, frame, "Information")
        frame = client.wait_text("File Locations")
        assert frame.lines[5][6:].startswith("File Locations"), frame.text
        assert "Licenses" in frame.text and "Build Options" in frame.text, frame.text
        client.key("left")
        client.wait_for(lambda s: "Information" in s.text and "File Locations" not in s.text)

    with fixture(executable, settings="ColorEmoji=true\n", extra=("-S",), reports=reports) as (client, root):
        client.wait_text("Appearance")
        client.grid_resize(40, 25)
        frame = client.wait_for(lambda s: s.metadata["columns"] == 40)
        for label in ("Default Connection Settings", "Appearance", "Package Manager"):
            assert any(label in row and "> ║" in row for row in frame.lines), frame.text
        # Safe mode replaces the password menu with a read-only notice.
        assert not any("Password Manager" in row and "> ║" in row for row in frame.lines), frame.text
        client.key("tab", SHIFT)
        client.text("Appearance")
        client.key("enter")
        frame = client.wait_text("Colour Emoji")
        assert frame.lines[5][2:].startswith("Themes"), frame.text
        assert not any(row[2:].startswith("Font Management") for row in frame.lines), frame.text
        toggle_emoji(client, frame, "No")
        client.key("escape")

    with fixture(executable, reports=reports) as (client, root):
        client.wait_text("Password Manager")
        client.key("tab", SHIFT)
        client.text("Password Manager")
        client.key("right")
        client.wait_text("Manage Entry")
        client.key("left")
        client.wait_for(lambda s: "Manage Entry" not in s.text and "Package Manager" in s.text)
        client.key("down")
        client.key("right")
        frame = client.wait_text("Build ZIP")
        before = edges(frame, "Check at Startup")
        new_value = "(Off)" if "Check at Startup (On)" in frame.text else "(On)"
        click_text(client, frame, "Check at Startup")
        frame = client.wait_for(lambda s: "Check at Startup " + new_value in s.text)
        assert edges(frame, "Check at Startup") == before, frame.text
        client.key("left")
        client.wait_for(lambda s: "Build ZIP" not in s.text and "SyncTERM Settings" in s.text)

    with fixture(executable, reports=reports) as (client, root):
        frame = client.wait_text("Default Connection Settings")
        click_text(client, frame, "Default Connection Settings")
        client.key("right")
        frame = client.wait_text("Login & Passwords")
        assert any("Connection Options" in line and "> ║" in line for line in frame.lines), frame.text
        assert "Wren Scripts" not in frame.text and "Address Family" not in frame.text, frame.text
        click_text(client, frame, "Connection Options")
        frame = client.wait_text("Address Family")
        assert frame.lines[5][6:].startswith("Address Family"), frame.text
        client.key("f1")
        client.wait_text("Happy Eyeballs")
        client.key("end")
        client.wait_text("Left Arrow returns")
        client.key("escape")
        frame = client.wait_text("Enter Edit")
        click_text(client, frame, "Address Family")
        check_centered_choice(client.wait_text("Happy Eyeballs"), "Address Family")
        client.key("escape")
        client.wait_for(lambda f: "Address Family" in f.text and "Happy Eyeballs" not in f.text)
        client.key("escape")
        client.wait_for(lambda f: "Login & Passwords" in f.text and "Address Family" not in f.text)
        client.key("left")
        client.wait_for(lambda f: "Directory: Name" in f.text and "Login & Passwords" not in f.text)

    with fixture(executable, reports=reports) as (client, root):
        client.wait_text("Program Settings")
        client.key("tab", SHIFT)
        client.key("down")
        client.key("right")
        frame = client.wait_text("Main Interface")
        for group in ("Display", "Audio", "Terminal & Input", "Modem", "Directory & Passwords", "TLS Security"):
            assert any(group in row and "> ║" in row for row in frame.lines), frame.text
        assert "Atari ST Key Clicks" not in frame.text, frame.text
        client.text("Display")
        client.key("right")
        frame = client.wait_text("Startup Screen Mode")
        assert frame.lines[5][6:].startswith("Startup Screen Mode"), frame.text
        assert "Classic Theme Colours" not in frame.text and "Colour Emoji" not in frame.text, frame.text
        assert any("Custom Screen Mode" in row and "> ║" in row for row in frame.lines), frame.text
        click_text(client, frame, "Custom Screen Mode")
        check_lower_menu(client.wait_text("Aspect Ratio Width"))
        client.key("left")
        client.wait_for(lambda s: "Startup Screen Mode" in s.text and "Aspect Ratio Width" not in s.text)
        client.key("right")  # The parent should still highlight Custom Screen Mode.
        check_lower_menu(client.wait_text("Aspect Ratio Width"))
        client.key("escape")
        client.wait_for(lambda s: "Startup Screen Mode" in s.text and "Aspect Ratio Width" not in s.text)
        client.key("left")
        frame = client.wait_for(lambda s: "Main Interface" in s.text and "Startup Screen Mode" not in s.text)
        click_text(client, frame, "Audio")
        frame = client.wait_text("Atari ST Key Clicks")
        assert any("Atari ST Key Clicks" in row and "Yes" in row for row in frame.lines)
        click_text(client, frame, "Atari ST Key Clicks")
        frame = client.wait_for(lambda s: any("Atari ST Key Clicks" in row and "No" in row for row in s.lines))
        client.key("escape")
        frame = client.wait_for(lambda s: "Prompt to Save" in s.text and "Atari ST Key Clicks" not in s.text)
        click_text(client, frame, "Prompt to Save")
        # The normal editor keeps the draft open after a persistence error.
        settings = root / "syncterm.ini"
        backup = root / "settings.backup"
        settings.rename(backup)
        settings.mkdir()
        client.key("left")
        client.wait_text("The settings could not be saved.")
        client.key("enter")
        client.wait_text("Prompt to Save")
        settings.rmdir()
        backup.rename(settings)
        client.key("escape")
        client.wait_text("Directory: Name")
        client.close()
        contents = settings.read_text(encoding="utf-8")
        assert "PromptSave=false" in contents, contents
        assert "AtariSTKeyClicks=false" in contents, contents
        # Verify persisted values through a fresh application instance.
        with application(executable, root, reports=reports) as restarted:
            restarted.wait_text("Program Settings")
            restarted.grid_resize(40, 25)
            frame = restarted.wait_for(lambda s: s.metadata["columns"] == 40)
            click_text(restarted, frame, "Program Settings")
            click_text(restarted, restarted.capture(), "Program Settings")
            frame = restarted.wait_text("Prompt to Save")
            assert any("Prompt to Save" in row and "No" in row for row in frame.lines)
            assert any("Display" in row and "> ║" in row for row in frame.lines), frame.text
            click_text(restarted, frame, "Display")
            frame = restarted.wait_text("Startup Screen Mode")
            assert frame.lines[5][2:].startswith("Startup Screen Mode"), frame.text
            assert any("Video Output Mode" in row and "Automatic" in row for row in frame.lines), frame.text
            click_text(restarted, frame, "Custom Screen Mode")
            check_lower_menu(restarted.wait_text("Aspect Ratio Width"))
            restarted.key("escape")
            restarted.key("escape")
            frame = restarted.wait_for(lambda s: "Prompt to Save" in s.text and "Startup Screen Mode" not in s.text)
            click_text(restarted, frame, "Audio")
            frame = restarted.wait_text("Atari ST Key Clicks")
            assert any("Atari ST Key Clicks" in row and "No" in row for row in frame.lines)
            restarted.key("escape")
            restarted.key("escape")


def graphics(executable, encoding, reports):
    marker = "½".encode("utf-8" if encoding == "UTF-8" else "cp437")
    # A partial raw banner reaches the terminal before detection completes.
    banner = b"".join(b"\xdb\x08" + bytes([c]) for c in b"  [[ Maintenance Complete ]] ")
    banner += b"\x08\r\n\r\n\r\n\x1b[0;0;36mDo you have the Overkill Ansiterm installed? (y/N)  "
    with connection(executable, reports, encoding=encoding) as (client, root, peer, send):
        send(banner)
        client.wait_text("Overkill Ansiterm installed?")
        send(b"\xe9 " + marker + b"?_2|")
        receive(peer, b"\xaf2|", root / "wire.bin")
        if encoding == "UTF-8":
            send(b"\x1b[2J\x1b[HA\xc3")
            client.wait_text("A")
            send(b"\xabX|Z" + "«".encode() + b"\xabX|END")
            frame = client.wait_text("X|END")
            text = [frame.cell_text(cell_at(frame, x, 0)) for x in range(12)]
            assert text == list("AëX|Z«") + [""] + list("X|END"), text
            # An OO][ command between two malformed bytes must not join them into ë.
            send(b"\r\nP\xc3" + marker + b"?_2|\xabQ\x1b[6n")
            receive(peer, b"\xaf2|\x1b[2;5R", root / "wire.bin")
            frame = client.capture()
            assert [frame.cell_text(cell_at(frame, x, 1)) for x in range(4)] == ["P", "", "", "Q"]
        send(marker + b"a|")
        client.wait_text("Supply Room")
        client.text("U")
        receive(peer, b"U", root / "wire.bin")
        send(b"55" + marker + b"\\|AFTER")
        client.wait_text("55AFTER")
    if encoding == "CP437":
        with connection(executable, reports, encoding="ISO-8859-1",
                        script='import "syncterm" for CTerm\nCTerm.ooiiMode = 1\n') as (client, root, peer, send):
            send(b"\xabX|Z\xbd?_2|")
            receive(peer, b"\xaf2|", root / "wire.bin")
            # The profile decodes the OO][ marker. The default CP437 font
            # displays byte 0xab as one half.
            client.wait_text("½X|Z")
    with connection(executable, reports, encoding=encoding,
                    options="RIP=RIPv1\n") as (client, root, peer, send):
        send(b"!|*\r\n!|X2S2S\r")
        frame = client.wait_for(lambda s: s.primary[100 * s.metadata["plane_width"] + 100] == 0x14)
        assert (frame.metadata["columns"], frame.metadata["rows"], frame.metadata["cell_width"], frame.metadata["cell_height"]) == (80, 43, 8, 8)
        send(b"!|1\x1b0000\x82^M\r\n")
        receive(peer, b"\x82\r", root / "wire.bin")
        send(b"\x82\r" if encoding == "CP437" else "é\r".encode("utf-8"))
        client.wait_text("é")


def wire_capture(executable, encoding, reports):
    source = '''
import "syncterm" for Capture, Conn, Host, Hook
var file = Host.pickSavePath(null, "capture.ans")
if (file == null || Capture.start(file, true) != null) Fiber.abort("start raw capture")
Hook.onWire(35, Fn.new {|byte| true })
Hook.onWire(88, Fn.new {|byte| "REPLACED" })
Conn.sendText("CAPTURE-READY")
'''
    with connection(executable, reports, encoding=encoding, script=source) as (client, root, peer, send):
        frame = client.wait_text("capture.ans")
        # The picker scrolls long paths horizontally, including macOS TMPDIRs.
        click_text(client, frame, str(Path("downloads") / "capture.ans"))
        client.key("enter")
        receive(peer, b"CAPTURE-READY", root / "wire.bin")
        expected = b"A#XZ\x1b[32m\x80\xff\x00\xef\xbf\xbd\xc3"
        send(expected)
        client.wait_text("REPLACED")
        peer.shutdown(socket.SHUT_RDWR)
        client.wait_for(lambda s: s.application.get("session_active") == 0)
        assert (root / "downloads/capture.ans").read_bytes() == expected


def emoji(executable, reports):
    for height in (8, 14, 16):
        for colour in (False, True):
            settings = (f"CustomRows=25\nCustomColumns=80\nCustomFontHeight={height}\n"
                        f"ColorEmoji={'true' if colour else 'false'}\n")
            with connection(executable, reports, encoding="UTF-8", settings=settings,
                            options="ScreenMode=Custom\n") as (client, root, peer, send):
                send("\x1b[?25l\x1b[2J\x1b[H💰\x1b[0m".encode("utf-8"))
                frame = client.wait_text("💰")
                assert frame.metadata["cell_height"] == height
                span = 2 if cell_at(frame, 1, 0).flags & (1 << 19) else 1
                pixels = {frame.primary[y * frame.metadata["plane_width"] + x]
                          for y in range(height) for x in range(span * frame.metadata["cell_width"])}
                if colour:
                    assert len(pixels) > 2, "colour glyph was rendered as monochrome"
                else:
                    cell = cell_at(frame, 0, 0)
                    assert pixels <= {cell.foreground, cell.background}, "monochrome setting retained colour pixels"


CASES = {"login": login, "passwords": passwords, "telnet_echo": telnet_echo,
         "echo_cp437": lambda e, r: local_echo(e, "CP437", r),
         "echo_utf8": lambda e, r: local_echo(e, "UTF-8", r),
         "cterm_reset_cp437": lambda e, r: cterm_reset(e, "CP437", r),
         "cterm_reset_utf8": lambda e, r: cterm_reset(e, "UTF-8", r),
         "terminal_cp437": lambda e, r: terminal(e, "CP437", r),
         "terminal_utf8": lambda e, r: terminal(e, "UTF-8", r),
         "status_cp437": lambda e, r: status(e, "CP437", r),
         "status_utf8": lambda e, r: status(e, "UTF-8", r),
         "art_checksums": art_checksums,
         "rendering_cp437": lambda e, r: rendering(e, "CP437", r),
         "rendering_utf8": lambda e, r: rendering(e, "UTF-8", r),
         "scrollback_petscii": scrollback_petscii,
         "scrollback_cp437": lambda e, r: scrollback(e, "CP437", r),
         "scrollback_utf8": lambda e, r: scrollback(e, "UTF-8", r),
         "profile": profile, "session_modes": session_modes, "petscii_banks": petscii_banks, "vic20": vic20, "picker": picker,
         "online_menu": online_menu, "menu_exit": menu_exit, "menu_position": menu_position, "menu_shortcuts": menu_shortcuts,
         "autoload": autoload, "recovery": recovery,
         "recovery_close": lambda e, r: recovery(e, r, True),
         "menu_error": menu_error, "web_list": web_list, "bbs_setters": bbs_setters,
         "settings_ui": settings_ui, "autodetect": autodetect,
         "graphics_cp437": lambda e, r: graphics(e, "CP437", r),
         "graphics_utf8": lambda e, r: graphics(e, "UTF-8", r),
         "capture_cp437": lambda e, r: wire_capture(e, "CP437", r),
         "capture_utf8": lambda e, r: wire_capture(e, "UTF-8", r), "emoji": emoji}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable")
    parser.add_argument("case")
    parser.add_argument("--reports", default="reports/test-control")
    args = parser.parse_args()
    if args.case in SUITES:
        wren_suite(args.executable, args.case, args.reports)
    else:
        CASES[args.case](args.executable, args.reports)


if __name__ == "__main__":
    main()
