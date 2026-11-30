#!/usr/bin/env python3
"""Verify ScriptData sharing and scope through real Wren VMs and a private data root."""
# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause

import argparse
import json
import os
from pathlib import Path
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "testing"))
from syncterm_fixture import application, listener, receive, write_script


READ = '''
import "syncterm" for ScriptData, Directory, File, WON

class ReadState {
  static from(directory, name) {
    var file = directory.list[name]
    if (!(file is File) || file.open() != null) Fiber.abort("state file unavailable")
    var bytes = file.read()
    if (file.close() != null || !(bytes is String)) Fiber.abort("state file read failed")
    return WON.deserialize(bytes)
  }
}
'''

WRITE_FIRST = r'''
import "syncterm" for ScriptData, Host, Conn, Cache, Directory, Download, WON

if (!(ScriptData is Directory) || !(Host.scriptDataDirectory is Directory)) {
  Fiber.abort("ScriptData grant unavailable")
}
if (Download != null) Fiber.abort("fixture must have no Download")
if (ScriptData.replace("state.won", WON.serialize({"visits": 1})) != null) {
  Fiber.abort("could not save shared state")
}
var nested = ScriptData.createDir("assets")
if (!(nested is Directory) || nested.replace("test.dat", "data") != null) {
  Fiber.abort("could not save nested data")
}
var invalid = Fiber.new { nested.create("with space") }
invalid.try()
if (invalid.error == null) Fiber.abort("relaxed filename accepted in a child")
if (Cache.replace("local.won", "true") != null) Fiber.abort("could not save private state")
if (ScriptData.replace("data_only.wren", "var value = 1\n") != null) {
  Fiber.abort("could not save module lookup fixture")
}
Conn.sendText("SCRIPT-DATA-WRITTEN")
'''

WRITE_SECOND = READ + '''
import "syncterm" for Cache, Conn, Download

if (Download != null) Fiber.abort("fixture must have no Download")
var state = ReadState.from(ScriptData, "state.won")
if (state["visits"] != 1) Fiber.abort("shared state was lost")
if (Cache.contains("local.won") != false) Fiber.abort("cache state crossed BBS entries")
var module = Fiber.new {
  import "data_only"
}
module.try()
if (module.error == null) Fiber.abort("shared data was loaded as Wren code")
state["visits"] = 2
if (ScriptData.replace("state.won", WON.serialize(state)) != null) {
  Fiber.abort("could not update shared state")
}
Conn.sendText("SCRIPT-DATA-UPDATED")
'''

PICKER = '''
import "syncterm" for ScriptData, Host
if (ScriptData != null || Host.scriptDataDirectory != null) Fiber.abort("picker got ScriptData")
Host.print("SCRIPT-DATA-PICKER-OK")
'''

MENU = READ + '''
import "syncterm" for Host
if (ReadState.from(ScriptData, "state.won")["visits"] != 2) Fiber.abort("menu did not see shared state")
Host.print("SCRIPT-DATA-MENU-OK")
'''

UNAVAILABLE = '''
import "syncterm" for ScriptData, Host
if (ScriptData != null || Host.scriptDataDirectory != null) Fiber.abort("invalid ScriptData grant")
Host.print("SCRIPT-DATA-UNAVAILABLE-OK")
'''


def write_settings(root):
    (root / "syncterm.ini").write_text(
        "[SyncTERM]\nConfirmClose=false\nAudioModes=0\nMidiModes=0\n", encoding="utf-8"
    )


def connect(executable, reports, root, name, source, expected):
    write_script(root, "zzz_script_data_test", source, "connected")
    with listener() as server:
        (root / "syncterm.lst").write_text(
            f"[{name}]\nConnectionType=Raw\nAddress=127.0.0.1\n"
            f"Port={server.getsockname()[1]}\nHidePopups=true\nNoStatus=true\n"
            f"DownloadPath={root / 'missing-download'}\n",
            encoding="utf-8",
        )
        with application(executable, root, reports=reports) as client:
            client.wait_text(name)
            assert b"SCRIPT-DATA-PICKER-OK" in client.stderr, client.diagnostics()
            client.key("enter")
            with server.accept()[0] as peer:
                receive(peer, expected)


def shared_data(executable, reports):
    with tempfile.TemporaryDirectory(prefix="syncterm-script-data-") as directory:
        root = Path(directory)
        write_settings(root)
        write_script(root, "zzz_script_data_test", PICKER, "picker")
        data = root / "script-data"
        assert not data.exists()
        connect(executable, reports, root, "Data Writer", WRITE_FIRST, b"SCRIPT-DATA-WRITTEN")
        assert json.loads((data / "state.won").read_bytes()) == {"visits": 1}
        assert (data / "assets" / "test.dat").read_bytes() == b"data"

        connect(executable, reports, root, "Data Reader", WRITE_SECOND, b"SCRIPT-DATA-UPDATED")
        assert json.loads((data / "state.won").read_bytes()) == {"visits": 2}

        write_script(root, "zzz_script_data_test", MENU, "menu")
        with application(executable, root, reports=reports) as client:
            client.wait_text("Directory: Name")
            assert b"SCRIPT-DATA-MENU-OK" in client.stderr, client.diagnostics()
            assert b"SCRIPT-DATA-PICKER-OK" in client.stderr, client.diagnostics()


def unavailable_data(executable, reports, link):
    with tempfile.TemporaryDirectory(prefix="syncterm-script-data-blocked-") as directory:
        root = Path(directory)
        write_settings(root)
        (root / "syncterm.lst").write_text("[Offline]\nAddress=127.0.0.1\n", encoding="utf-8")
        data = root / "script-data"
        if link:
            (root / "elsewhere").mkdir()
            data.symlink_to("elsewhere", target_is_directory=True)
        else:
            data.write_bytes(b"keep")
        write_script(root, "zzz_script_data_test", UNAVAILABLE, "menu")
        with application(executable, root, reports=reports) as client:
            client.wait_text("Offline")
            assert b"SCRIPT-DATA-UNAVAILABLE-OK" in client.stderr, client.diagnostics()
        if link:
            assert data.is_symlink() and list((root / "elsewhere").iterdir()) == []
        else:
            assert data.read_bytes() == b"keep"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable")
    parser.add_argument("--reports", required=True)
    args = parser.parse_args()
    shared_data(args.executable, args.reports)
    unavailable_data(args.executable, args.reports, link=False)
    if os.name != "nt":
        unavailable_data(args.executable, args.reports, link=True)
