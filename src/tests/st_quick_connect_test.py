#!/usr/bin/env python3
"""Quick-connect persistence through the executable and control bitmap backend."""
# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
import argparse
import contextlib
from pathlib import Path
import selectors
import subprocess
import sys
from urllib.parse import urlsplit

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "testing"))
from syncterm_fixture import click_text, fixture, listener, receive, write_script, environment


def run(executable, reports, urls, *, save=True, prompt=True, command_line=False,
        alt_h=False, ssh=False, accept=None, recover_upload=False):
    entries = len(urls) if prompt and save else 0
    source = r'''
import "syncterm_menu" for Menu
import "syncterm" for Host
class MainMenu {
  static prepare() {
    if (Menu.load(null) != null) Fiber.abort("load failed")
    return true
  }
  static run(current, connected) {
    if (!prepare()) return null
    if (__started == null) __started = 0
    if (__started == URLS.count) {
      if (Menu.entries.count != ENTRIES) Fiber.abort("wrong number of saved entries")
      Host.print("QUICK CONNECT PASS\n")
      Menu.quitApplication()
      return null
    }
    var profile = Menu.quickConnect(URLS[__started])
    if (profile == null) Fiber.abort("quick connect parse failed")
    if (RECOVER_UPLOAD) profile.ulDir = ""
    if (SSH) {
      profile.termName = "ansi"
      profile.encoding = 255
      profile.flowControl = 3
    }
    __started = __started + 1
    return profile
  }
  static passwordAction_(profile, action, name, source) {
    if (profile.ulDir != "") Fiber.abort("session directory leaked into password manager")
    Host.print("ORIGINAL UPLOAD PATH")
    return null
  }
  static offerSave(source, name) {
    var prior = Menu.entries.count
    Host.print("QUICK CONNECT OFFER %(source.addr) %(source.port) %(prior)")
    if (SSH && source.sshFingerprint.bytes.count != 32) Fiber.abort("missing accepted host key")
    if (RECOVER_UPLOAD && source.ulDir != "") Fiber.abort("session upload directory leaked into save")
    if (!SAVE) return false
    var entry = Menu.copy(source, "Saved %(prior + 1)")
    if (entry == null || entry.profile.addr != source.addr || entry.profile.port != source.port) Fiber.abort("copy lost endpoint")
    if (entry.save() != null) Fiber.abort("save failed")
    return true
  }
}
'''
    # URLs in this fixture are generated loopback ASCII values.
    source = source.replace("URLS", str(urls).replace("'", '"'))
    source = source.replace("ENTRIES", str(entries)).replace("RECOVER_UPLOAD", str(recover_upload).lower())
    source = source.replace("SAVE", str(save).lower()).replace("SSH", str(ssh).lower())

    def prepare(root):
        write_script(root, "main_menu", source, "menu")
        write_script(root, "quick_disconnect", '''
import "syncterm" for Hook, Key, Conn, Host, Session
Hook.onKey(Key.f9) {|event|
  var chosen = Session.current.profile.ulDir
  Host.passwordManager_(false)
  if (chosen == "" || Host.uploadPath != chosen) Fiber.abort("lost session upload directory")
  Conn.sendText("CHECKED")
  return true
}
Hook.onKey(Key.f10) {|event|
  Conn.endSession(false)
  return true
}
''', "connected")

    with fixture(executable, reports=reports, prepare=prepare, quiet=False,
                 settings=f"PromptSave={str(prompt).lower()}\n",
                 extra=[urls[0]] if command_line else []) as (client, root):
        for _ in urls:
            peer = accept() if accept else None
            try:
                client.wait_for(lambda s: s.application.get("connected") == 1)
                if recover_upload:
                    peer.sendall(b"\x18B01")
                    client.wait_text("Upload Path is blank")
                    client.text("y")
                    click_text(client, client.wait_text("Choose Upload Directory"), "Select")
                    client.wait_text("Pick a file")
                    client.key("escape")
                    receive(peer, b"\x18" * 8)
                    client.key("f9")
                    receive(peer, b"CHECKED")
                if alt_h:
                    client.command_key(35)  # evdev H: real default disconnect flow
                    client.wait_text("Disconnect... Are you sure?")
                    client.text("y")
                else:
                    client.key("f10")
                # The next session can already be starting when we capture.
                if peer:
                    peer.settimeout(10)
                    while peer.recv(4096):
                        pass
            finally:
                if peer:
                    peer.close()
        client.process.wait(timeout=15)
        client.close()
        assert client.process.returncode == 0, client.diagnostics()
        assert b"[wren" not in client.stderr, bytes(client.stderr)
        if recover_upload:
            assert b"ORIGINAL UPLOAD PATH" in client.stderr, bytes(client.stderr)
        # Each disconnect has its own menu VM. Compare its offer against the
        # dialed endpoint and the number of entries saved by earlier sessions.
        offers = [line for line in client.stderr.splitlines() if line.startswith(b"QUICK CONNECT OFFER")]
        endpoints = [urlsplit(url) for url in urls] if prompt else []
        assert offers == [f"QUICK CONNECT OFFER {url.hostname} {url.port} {i if save else 0}".encode()
                          for i, url in enumerate(endpoints)], offers
        if not command_line:
            assert b"QUICK CONNECT PASS" in client.stderr, bytes(client.stderr)
        saved = (root / "syncterm.lst").read_text()
        assert saved.count("[Saved ") == entries, saved
        if ssh and entries:
            assert "SSHFingerprint" in saved, saved
        print("quick-connect", dict(save=save, prompt=prompt, command_line=command_line,
                                    alt_h=alt_h, ssh=ssh), "passed", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--reports", type=Path, default=Path("reports/test-control"))
    parser.add_argument("--ssh-fixture", type=Path)
    args = parser.parse_args()
    args.reports.mkdir(parents=True, exist_ok=True)
    with listener() as server:
        url = f"raw://127.0.0.1:{server.getsockname()[1]}"
        accept = lambda: server.accept()[0]
        run(args.executable, args.reports, [url], accept=accept, recover_upload=True)
        for options in ({}, {"save": False}, {"prompt": False}, {"alt_h": True}, {"command_line": True}):
            run(args.executable, args.reports, [url] if options.get("command_line") else [url, url],
                accept=accept, **options)
    if args.ssh_fixture:
        for options in ({"prompt": False}, {"save": False}, {}):
            with contextlib.ExitStack() as stack:
                log = stack.enter_context(open(args.reports / "quick-connect-ssh.log", "wb"))
                server = subprocess.Popen([str(args.ssh_fixture), "none"], stdout=subprocess.PIPE,
                                          stderr=log, env=environment())
                try:
                    with selectors.DefaultSelector() as ready:
                        ready.register(server.stdout, selectors.EVENT_READ)
                        assert ready.select(10), "SSH fixture did not listen"
                    port = int(server.stdout.readline())
                    run(args.executable, args.reports, [f"ssh://guest@127.0.0.1:{port}"], ssh=True, **options)
                finally:
                    if server.poll() is None:
                        server.terminate()
                    server.wait(timeout=5)
                    server.stdout.close()


if __name__ == "__main__":
    main()
