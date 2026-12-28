#!/usr/bin/env python3
"""End-to-end package manager checks with independent ZIPs and a local registry."""
# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
import argparse
import contextlib
import hashlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import io
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "testing"))
from syncterm_fixture import (application, check_centered_choice, click_text, environment,
                              listener, receive, write_script)


COMMON = '''
import "syncterm" for Host
import "syncterm_menu" for PackageManager

class Check {
  static that(ok, message) {
    if (!ok) Fiber.abort(message)
  }
  static call(action, a, b, c) { PackageManager.request(action, a, b, c) }
  static call(action) { call(action, null, null, null) }
  static ok(result) {
    if (result != null) Fiber.abort(result)
  }
}
'''


def literal(value):
    return json.dumps(value, ensure_ascii=False).replace("%", r"\%")


def won(data):
    return json.dumps(data, ensure_ascii=False, separators=(",", ":")).encode()


def release(base, ident, version, payloads, dependencies=(), **extra):
    manifest = {
        "schema": 1, "id": ident, "name": ident, "version": version,
        "url": base + "/" + ident + ".zip", "dependencies": list(dependencies),
        "files": list(payloads),
    }
    manifest.update(extra)
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", compression=zipfile.ZIP_DEFLATED) as archive:
        archive.writestr("package.won", won(manifest))
        for name, payload in payloads.items():
            archive.writestr(name, payload)
    return buf.getvalue()


@contextlib.contextmanager
def server():
    routes = {}
    requests = []

    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            requests.append((self.path, self.headers.get("If-None-Match"),
                             self.headers.get("If-Modified-Since")))
            entry = routes.get(self.path)
            if entry is None:
                self.send_error(404)
                return
            if isinstance(entry, str):
                self.send_response(302)
                self.send_header("Location", entry)
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            body, etag = entry
            unchanged = self.headers.get("If-None-Match") == etag
            self.send_response(304 if unchanged else 200)
            self.send_header("ETag", etag)
            self.send_header("Last-Modified", "Mon, 30 Nov 2026 12:00:00 GMT")
            self.send_header("Cache-Control", "max-age=3600")
            self.send_header("Content-Length", str(0 if unchanged else len(body)))
            self.end_headers()
            if not unchanged:
                self.wfile.write(body)

        def log_message(self, fmt, *args):
            pass

    with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as http:
        worker = threading.Thread(target=http.serve_forever, daemon=True)
        worker.start()
        try:
            yield f"http://127.0.0.1:{http.server_port}", routes, requests
        finally:
            http.shutdown()
            worker.join()


def run_menu(executable, root, reports, source, expected=(), *, interact=None):
    write_script(root, "zzz_package_test", COMMON + source + '\nHost.print("PACKAGE-CHECK-OK")\n', "menu")
    with application(executable, root, reports=reports) as client:
        client.wait_text("Package Fixture")
        assert b"PACKAGE-CHECK-OK" in client.stderr, client.diagnostics()
        for marker in expected:
            assert marker in client.stderr, client.diagnostics()
        if interact is not None:
            interact(client)
        return bytes(client.stderr)


def package_build(executable, root, available):
    source = root / "source"
    source.mkdir()
    (source / "scripts").mkdir()
    (source / "scripts" / "cli_module.wren").write_bytes(b"var value = 1\n")
    manifest = {
        "schema": 1, "id": "cli", "name": "CLI example", "version": 4, "url": "http://localhost/cli.zip",
        "files": ["scripts/cli_module.wren"], "dependencies": [],
    }
    path = source / "package.won"
    path.write_bytes(won(manifest))
    args = [executable, "--build-package", str(path), "--test-directory", str(root)]
    build = subprocess.run(args, env=environment(), capture_output=True, text=True, timeout=15)
    output = root / "downloads" / "cli-4.zip"
    if not available:
        assert build.returncode != 0 and not output.exists()
        return
    assert build.returncode == 0, build.stderr
    assert Path(build.stdout.strip()) == output
    with zipfile.ZipFile(output) as archive:
        assert archive.testzip() is None
        assert json.loads(archive.read("package.won")) == manifest
        assert archive.read("scripts/cli_module.wren") == b"var value = 1\n"
    assert subprocess.run(args, env=environment(), capture_output=True, timeout=15).returncode != 0
    manifest["version"] += 1
    manifest["files"] = ["scripts/missing.wren"]
    path.write_bytes(won(manifest))
    assert subprocess.run(args, env=environment(), capture_output=True, timeout=15).returncode != 0
    assert not (root / "downloads" / "cli-5.zip").exists()


def menu_build(executable, root, reports):
    downloads = root / "downloads"
    (downloads / "RIP").mkdir()
    (downloads / "RIP" / "MENU.ICN").write_bytes(b"RIP payload")
    manifest = {
        "schema": 1, "id": "menu-build", "name": "Menu builder", "version": 1,
        "url": "https://example.invalid/menu.zip",
        "files": ["RIP/MENU.ICN"], "dependencies": [],
    }
    (downloads / "package.won").write_bytes(won(manifest))
    with application(executable, root, reports=reports) as client:
        click_text(client, client.wait_text("Package Manager"), "Package Manager")
        click_text(client, client.capture(), "Package Manager")
        client.wait_text("Build ZIP")
        client.key("f1")
        client.wait_text("create a ZIP from")
        client.key("escape")
        client.wait_text("Check for Updates")
        for _ in range(4):
            client.key("down")
        client.key("enter")
        client.wait_text("package.won")
        client.key("enter")
        client.wait_text("RIP/MENU.ICN")
        client.key("escape")
        client.wait_text("Continue with these changes?")
        # This confirmation has no topic. F1 must leave it ready to accept Y.
        client.key("f1")
        client.text("y")
        # A long temporary directory can wrap the filename inside the alert.
        alert = client.wait_for(lambda s: "Build Package ZIP" in s.text and "[ OK ]" in s.text)
        assert "menu-build-1.zip" in "".join(line.strip(" ░║") for line in alert.lines), alert.text
        client.key("enter")
        client.wait_text("Check for Updates")
    with zipfile.ZipFile(downloads / "menu-build-1.zip") as archive:
        assert json.loads(archive.read("package.won")) == manifest
        assert archive.read("RIP/MENU.ICN") == b"RIP payload"


def browse_categories(client):
    click_text(client, client.wait_text("Package Manager"), "Package Manager")
    click_text(client, client.capture(), "Package Manager")
    click_text(client, client.wait_text("Registries"), "Registries")
    registries = client.wait_text("Test Registry")
    assert registries.lines[2][4] == "╔", registries.text
    click_text(client, registries, "Test Registry")
    actions = client.wait_text("Browse Packages")
    assert actions.lines[-4][-5] == "╝", actions.text
    click_text(client, actions, "Browse Packages")

    categories = client.wait_text("Uncategorized")
    assert categories.lines[2][-5] == "╗", categories.text
    assert "Scripts" in categories.text and "Themes" in categories.text, categories.text
    click_text(client, categories, "Scripts")
    scripts = client.wait_text("Script Tools")
    assert scripts.lines[-4][4] == "╚", scripts.text
    assert "Terminal" in scripts.text and "Color Scheme" not in scripts.text, scripts.text
    assert "Legacy Package" not in scripts.text, scripts.text
    assert scripts.text.index("Terminal") < scripts.text.index("Script Tools"), scripts.text
    client.key("escape")
    click_text(client, client.wait_text("Uncategorized"), "Uncategorized")
    legacy = client.wait_text("Legacy Package")
    assert "Terminal" not in legacy.text and "Color Scheme" not in legacy.text, legacy.text
    click_text(client, legacy, "Legacy Package")
    check_centered_choice(client.wait_text("Install Legacy Package"), "Install Legacy Package")


def installs(executable, root, reports):
    with server() as (base, routes, requests):
        registry = base + "/indexes/catalog"
        alpha = base + "/alpha.zip"
        beta = base + "/beta.zip"
        entries = [
            {"name": "Terminal", "url": base + "/mirror.zip", "category": "Scripts"},
            {"name": "Color Scheme", "url": base + "/colors.zip", "category": "Themes"},
            {"name": "Script Tools", "url": base + "/tools.zip", "category": "Scripts"},
            {"name": "Legacy Package", "url": base + "/legacy.zip"},
        ]
        routes["/indexes/catalog"] = "../registry.won"
        routes["/registry.won"] = (won({"schema": 1, "packages": entries}), '"catalog-1"')
        payload = {
            "scripts/pkg_menu_test.wren": b'import "syncterm" for Host\nHost.print("PKG-MENU-AUTO")\n',
            "scripts/pkg_picker_test.wren": b'import "syncterm" for Host\nHost.print("PKG-PICKER-AUTO")\n',
            "scripts/pkg_connected_test.wren": b'import "syncterm" for Conn\nConn.sendText("PKG-CONNECTED-AUTO")\n',
            "dosbox-x/PKG/TEST.COM": b"\xb8\x00\x4c\xcd\x21",
            "RIP/PKG.RIP": b"!|*\r\n",
            "themes/pkg.ini": b"Name=Package Theme\n",
        }
        auto = {"menu": ["pkg_menu_test"], "picker": ["pkg_picker_test"], "connected": ["pkg_connected_test"]}
        routes["/alpha.zip"] = (release(base, "alpha", 1, payload, [beta], auto=auto), '"alpha-1"')
        routes["/mirror.zip"] = routes["/alpha.zip"]
        routes["/beta.zip"] = (release(base, "beta", 1, {"RIP/BETA.RIP": b"beta"}), '"beta-1"')
        prelude = f"var registry = {literal(registry)}\nvar alpha = {literal(alpha)}\nvar beta = {literal(beta)}\n"

        logs = run_menu(executable, root, reports, prelude + '''
Check.ok(Check.call("setRegistry", null, "Test Registry", registry))
var registryData = Check.call("registry", registry, true, null)
Check.that(registryData is List && registryData[0][0][0] == "Terminal", registryData)
Check.that(registryData[0][0][2] == "Scripts", "explicit category missing")
Check.that(registryData[0][3][2] == "Uncategorized", "legacy category missing")
var plan = Check.call("plan", [registryData[0][0][1]], false, null)
Check.that(plan is List && plan.contains(alpha) && plan.contains(beta), plan)
Check.ok(Check.call("apply"))
Check.that(Check.call("installed").count == 2, "dependency missing")
Check.that(Check.call("remove", beta, null, null) is String, "removed a required dependency")
''', interact=browse_categories)
        assert b"PKG-MENU-AUTO" not in logs and b"PKG-PICKER-AUTO" not in logs
        assert ("/registry.won", '"catalog-1"', "Mon, 30 Nov 2026 12:00:00 GMT") in requests
        assert {target for target, _, _ in requests} >= {
            "/indexes/catalog", "/registry.won", "/mirror.zip", "/alpha.zip", "/beta.zip",
        }
        for name, body in payload.items():
            assert (root / name).read_bytes() == body
        assert not (root / "script-data" / "packages").exists()

        invalid = dict(entries[0], category="")
        routes["/registry.won"] = (won({"schema": 1, "packages": [invalid]}), '"bad"')
        run_menu(executable, root, reports, prelude + '''
var cached = Check.call("registry", registry, true, null)
Check.that(cached is List && cached[1] is String && cached[0].count == 4, "lost last good registry")
Check.that(cached[0][0][2] == "Scripts", "lost cached category")
Check.ok(Check.call("mode", alpha, true, null))
''')
        routes["/registry.won"] = (won({"schema": 1, "packages": []}), '"catalog-2"')
        run_menu(executable, root, reports, prelude + '''
var empty = Check.call("registry", registry, true, null)
Check.that(empty is List && empty[0].count == 0, "delisting failed")
Check.that(Check.call("installed").count == 2, "delisting removed packages")
var updates = Check.call("updates")
Check.that(updates is List && updates[0].count == 0, "same version offered")
''', expected=(b"PKG-MENU-AUTO", b"PKG-PICKER-AUTO"))

        with listener() as bbs:
            (root / "syncterm.lst").write_text(
                f"[Package Fixture]\nConnectionType=Raw\nAddress=127.0.0.1\n"
                f"Port={bbs.getsockname()[1]}\nHidePopups=true\n"
            )
            with application(executable, root, reports=reports) as client:
                client.wait_text("Package Fixture")
                client.key("enter")
                with bbs.accept()[0] as peer:
                    receive(peer, b"PKG-CONNECTED-AUTO")
        assert not any((root / "cache").glob("**/packages/alpha"))
        cycle = base + "/cycle.zip"
        routes["/cycle.zip"] = (release(base, "cycle", 1, {"RIP/CYCLE.RIP": b"cycle"}, [cycle]), '"cycle"')
        run_menu(executable, root, reports, f'var cycle = {literal(cycle)}\n' + """
var rejected = Check.call("plan", [cycle], true, null)
Check.that(rejected is String && rejected.contains("Dependency cycle"), rejected)
Check.that(Check.call("apply") is String, "a rejected plan was retained")
""")
        assert not (root / "RIP" / "CYCLE.RIP").exists()

        routes["/alpha.zip"] = (release(base, "alpha", 2, payload, [beta], auto=auto), '"alpha-2"')
        modified = root / "RIP" / "PKG.RIP"
        modified.write_bytes(b"local edit")
        run_menu(executable, root, reports, prelude + '''
var updates = Check.call("updates")
Check.that(updates is List && updates[0].count == 1, "missing new version")
Check.that(Check.call("plan", [alpha], false, null) is List, "update plan failed")
Check.that(Check.call("apply") is String, "overwrote a local edit")
''')
        assert modified.read_bytes() == b"local edit"
        modified.write_bytes(payload["RIP/PKG.RIP"])
        run_menu(executable, root, reports, prelude + '''
Check.that(Check.call("plan", [alpha], false, null) is List, "update plan failed")
Check.ok(Check.call("apply"))
Check.that(Check.call("updates")[0].count == 0, "updated version still offered")
''')

        candidate = {**payload, "RIP/PKG.RIP": b"startup update"}
        run_menu(executable, root, reports, 'Check.ok(Check.call("startup", true, null, null))')
        routes["/alpha.zip"] = (release(base, "alpha", 3, candidate, [beta], auto=auto), '"alpha-3"')
        with application(executable, root, reports=reports) as client:
            client.wait_text("Choose an update to review")
            client.key("escape")
            client.wait_text("Package Fixture")
        assert modified.read_bytes() == payload["RIP/PKG.RIP"]
        with application(executable, root, reports=reports) as client:
            client.wait_text("Choose an update to review")
            client.key("enter")
            client.wait_text("Review Package Updates")
            client.key("escape")
            client.wait_text("Apply this plan?")
            client.key("down")
            client.key("enter")
            client.wait_text("Package Fixture")
        assert modified.read_bytes() == candidate["RIP/PKG.RIP"]
        run_menu(executable, root, reports, 'Check.ok(Check.call("startup", false, null, null))')

        state = (root / "packages" / "state.ini").read_text()
        generation = int(next(line.split("=", 1)[1] for line in state.splitlines()
                              if line.split("=", 1)[0].strip() == "Generation")) + 1
        backup = modified.with_name(f".syncterm-pkg-{generation}-0.old")
        modified.rename(backup)
        modified.write_bytes(b"interrupted publication")
        old = hashlib.sha256(backup.read_bytes()).hexdigest()
        new = hashlib.sha256(modified.read_bytes()).hexdigest()
        journal = root / "packages" / "transaction.ini"
        journal.write_text(f"Generation={generation}\nPublishing=true\n[Change0]\n"
                           f"Path=RIP/PKG.RIP\nOld={old}\nNew={new}\n")
        run_menu(executable, root, reports, prelude + '''
Check.that(Check.call("installed").count == 2, "installed state unavailable during recovery")
Check.ok(Check.call("mode", alpha, false, null))
''')
        assert modified.read_bytes() == candidate["RIP/PKG.RIP"] and not backup.exists() and not journal.exists()

        (root / "script-data" / "packages" / "alpha").mkdir(parents=True)
        saved = root / "script-data" / "packages" / "alpha" / "saved"
        saved.write_bytes(b"keep")
        logs = run_menu(executable, root, reports, prelude + '''
Check.ok(Check.call("remove", alpha, null, null))
Check.ok(Check.call("remove", beta, null, null))
Check.that(Check.call("installed").count == 0, "uninstall left packages")
''')
        assert b"PKG-MENU-AUTO" not in logs and b"PKG-PICKER-AUTO" not in logs
        assert saved.read_bytes() == b"keep"
        assert not modified.exists() and not (root / "RIP" / "BETA.RIP").exists()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable")
    parser.add_argument("available", type=int, choices=(0, 1))
    parser.add_argument("--reports", required=True)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="syncterm-packages-") as temporary:
        root = Path(temporary)
        (root / "syncterm.ini").write_text("[SyncTERM]\nConfirmClose=false\nAudioModes=0\nMidiModes=0\n")
        (root / "syncterm.lst").write_text("[Package Fixture]\nAddress=127.0.0.1\n")
        package_build(args.executable, root, args.available)
        if args.available:
            menu_build(args.executable, root, args.reports)
            installs(args.executable, root, args.reports)


if __name__ == "__main__":
    main()
