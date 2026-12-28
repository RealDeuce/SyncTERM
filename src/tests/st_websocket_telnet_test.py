"""Exercise binary WebSocket Telnet through the headless SyncTERM application."""
# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
import argparse
import base64
import hashlib
import json
from pathlib import Path
import ssl
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "testing"))
from syncterm_fixture import environment, fixture, listener, write_script


GUID = b"258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
CONNECTED = r'''
import "syncterm" for Conn, Hook, Key
Hook.onKey(Key.f10) {|event|
  Conn.sendBytes("key\x00\xff")
  return true
}
'''
TARGET = "/wss%2Fbbs?token=a%23b&tag=a+b&tag=@two"


def exact(peer, count):
    data = bytearray()
    while len(data) < count:
        piece = peer.recv(count - len(data))
        assert piece, (count, bytes(data))
        data.extend(piece)
    return bytes(data)


def request_key(peer, port, target, host="127.0.0.1"):
    request = bytearray()
    while not request.endswith(b"\r\n\r\n"):
        request.extend(exact(peer, 1))
        assert len(request) < 8192
    lines = bytes(request).split(b"\r\n")
    assert lines[0] == f"GET {target} HTTP/1.1".encode(), lines
    headers = dict((name.lower(), value.strip()) for name, value in
                   (line.split(b":", 1) for line in lines[1:] if line))
    assert headers[b"host"] == f"{host}:{port}".encode(), lines
    assert headers[b"upgrade"].lower() == b"websocket", lines
    assert headers[b"connection"].lower() == b"upgrade", lines
    assert headers[b"sec-websocket-protocol"] == b"telnet", lines
    assert headers[b"sec-websocket-version"] == b"13", lines
    assert b"authorization" not in headers, lines
    key = headers[b"sec-websocket-key"]
    assert len(base64.b64decode(key, validate=True)) == 16, lines
    return key


def response(key, protocol=True):
    accept = base64.b64encode(hashlib.sha1(key + GUID).digest())
    assert base64.b64encode(hashlib.sha1(b"dGhlIHNhbXBsZSBub25jZQ==" + GUID).digest()) == b"s3pPLMBiTxaQ9kYGzzhZRbK+xOo="
    headers = (b"HTTP/1.1 101 Switching Protocols\r\n"
               b"Connection: keep-alive, UpGrAdE\r\nUpgrade: WebSocket\r\n"
               b"Sec-WebSocket-Accept: " + accept + b"\r\n")
    if protocol:
        headers += b"Sec-WebSocket-Protocol: telnet\r\n"
    return headers + b"\r\n"


def server_frame(opcode, data, final=True):
    first = (0x80 if final else 0) | opcode
    if len(data) > 125:
        return bytes((first, 126)) + struct.pack("!H", len(data)) + data
    return bytes((first, len(data))) + data


def client_frame(peer):
    first, length = exact(peer, 2)
    assert first & 0xf0 == 0x80 and length & 0x80, (first, length)
    length &= 0x7f
    if length == 126:
        length = struct.unpack("!H", exact(peer, 2))[0]
    elif length == 127:
        length = struct.unpack("!Q", exact(peer, 8))[0]
    assert length <= 4096, length
    mask = exact(peer, 4)
    return first & 0x0f, bytes(byte ^ mask[i % 4] for i, byte in enumerate(exact(peer, length)))


def wren_string(text):
    return json.dumps(str(text)).replace("%", r"\%")


def menu_script(url, cert=None, address_type="wsTelnet", expected=TARGET):
    trust = (f"    p.tlsTrustWebPki = false\n    p.tlsTrustedCert = {wren_string(cert)}"
             if cert else "")
    return rf'''
import "syncterm" for ConnType, Host
import "syncterm_menu" for Menu
class MainMenu {{
  static prepare() {{ Menu.load(null) == null }}
  static run(current, connected) {{
    if (__started == true) {{
      Menu.quitApplication()
      return null
    }}
    if (!prepare()) Fiber.abort("Could not load the directory")
    __started = true
    var p = Menu.quickConnect({wren_string(url)})
    if (p == null || p.connType != ConnType.{address_type} || p.webSocketTarget != {wren_string(expected)}) {{
      if (p == null) Fiber.abort("Could not parse WebSocket profile")
      Fiber.abort("Unexpected WebSocket profile: %(p.connType) %(p.webSocketTarget)")
    }}
{trust}
    p.encoding = {255 if cert else 0}
    p.user = "Web 雪"
    return p
  }}
  static offerSave(profile, name) {{
    var entry = Menu.copy(profile, "Saved websocket")
    if (entry == null || entry.save() != null || !prepare()) {{
      Fiber.abort("Could not save/reload the WebSocket profile")
    }}
    var saved = Menu.entries[0].profile
    if (saved.webSocketTarget != {wren_string(expected)} || saved.connType != ConnType.{address_type}) {{
      Fiber.abort("WebSocket target lost on reload")
    }}
    Host.print("WS-SAVED\n")
    return true
  }}
}}
'''


def autodetect(args, server, kind, tls=None, cert=None, target=None, failure=None):
    """The editor must identify the transport before applying binary settings."""
    port = server.getsockname()[1]
    hint = kind if target else "Raw"
    target = target or "/"
    entries = (f"[Probe]\nAddress=127.0.0.1\nConnectionType={hint}\nPort={port}\n"
               f"WebSocketTarget={target}\nTelnetForceBinary=true\n")
    if cert:
        entries += f"TLSTrustWebPKI=false\nTLSTrustedCertificate={cert}\n"
    with fixture(args.executable, entries=entries, settings="MainUI=Retro\n",
                 reports=args.reports) as (client, root):
        client.wait_text("Probe")
        client.key("f2")
        client.wait_text("Connection Type")
        client.key("down")
        client.key("down")
        client.key("enter")
        client.wait_text("Raw TCP")
        client.key("end")
        client.wait_text("Autodetect")
        client.key("enter")
        client.wait_text("TCP port")
        client.key("enter")
        if "?" in target:
            client.wait_text("Include the WebSocket query")
            client.text("y")
        if hint == "Raw":
            # On an arbitrary port the server can reject the plain Telnet request.
            with server.accept()[0] as first:
                first.settimeout(6)
                assert exact(first, 3) == b"\xff\xfb\x00"
            if not tls and not args.provider_free:
                with server.accept()[0] as plain:
                    plain.settimeout(6)
                    assert exact(plain, 1) == b"\x16"
                    plain.sendall(b"HTTP/1.1 400 Bad Request\r\n\r\n")
        raw, _ = server.accept()
        raw.settimeout(8)
        if tls and not cert:
            reject_untrusted(raw, tls)
            client.wait_text("TLS verification failed")
            return
        with tls.wrap_socket(raw, server_side=True) if tls else raw as peer:
            if kind == "TelnetS":
                peer.sendall(b"\xff\xfb\x01")
                assert exact(peer, 6) == b"\xff\xfb\x00\xff\xfd\x00"
                peer.sendall(b"\xff\xfd\x00\xff\xfb\x00")
            else:
                key = request_key(peer, port, target)
                if failure == "bad-accept":
                    peer.sendall(response(b"wrong"))
                    client.wait_text("WebSocket upgrade")
                    return
                if failure == "no-telnet":
                    peer.sendall(response(key, protocol=False))
                    opcode, payload = client_frame(peer)
                    assert (opcode, payload) == (2, b"\xff\xfb\x00")
                    peer.sendall(server_frame(opcode, payload))
                    client.wait_text("did not negotiate Telnet")
                    return
                if tls:
                    # No selected subprotocol. Require a real, fragmented Telnet command.
                    peer.sendall(response(key, protocol=False) + server_frame(2, b"\xff\xfb", False)
                                 + server_frame(0, b"\x01"))
                    assert client_frame(peer) == (2, b"\xff\xfb\x00\xff\xfd\x00")
                else:
                    peer.sendall(response(key))
                    assert client_frame(peer) == (2, b"\xff\xfb\x00")
                    peer.sendall(server_frame(2, b"\xff\xfd\x00"))
                    assert client_frame(peer) == (2, b"\xff\xfd\x00")
                reply = b"\xff\xfd\x00\xff\xfc\x00" if tls else b"\xff\xfb\x00"
                peer.sendall(server_frame(2, reply))
            force = kind == "WSSTelnet"
            client.wait_text("Force Binary Mode " + ("on?" if force else "off?"))
            client.text("y")
            client.wait_for(lambda s: "Confirm" not in s.text and "Force Binary Mode" in s.text)
        client.key("tab")
        client.key("enter")
        client.wait_for(lambda s: "Probe" in s.text and "Edit Directory Entry" not in s.text)
        saved = (root / "syncterm.lst").read_text()
        assert f"ConnectionType={kind}\n" in saved and f"Port={port}\n" in saved
        assert ("TelnetForceBinary=true" in saved) == force
        if target != "/":
            assert f"WebSocketTarget={target}" in saved


def session(args, server, cli=False, tls=None, cert=None, host="127.0.0.1",
            url_target=TARGET, target=TARGET):
    port = server.getsockname()[1]
    url = f"{'wss' if tls else 'ws'}+telnet://{host}:{port}{url_target}"

    def prepare(root):
        if not cli:
            write_script(root, "main_menu", menu_script(url, cert, "wssTelnet" if tls else "wsTelnet", target), "menu")

    with fixture(args.executable, extra=[url] if cli else [], prepare=prepare, script=CONNECTED,
                 settings=f"PromptSave={'false' if cli else 'true'}\n", quiet=False,
                 reports=args.reports) as (client, root):
        raw, _ = server.accept()
        raw.settimeout(8)
        with tls.wrap_socket(raw, server_side=True) if tls else raw as peer:
            key = request_key(peer, port, target, host)
            reply = response(key, protocol=not cli)
            peer.sendall(reply[:23])
            # Split a Telnet IAC command across fragments and put a Ping between them.
            peer.sendall(reply[23:] + server_frame(2, b"\xff", final=False))
            peer.sendall(server_frame(9, b"ping\x00") + server_frame(0, b"\xfd\x1f\xff\xfd\x18"))
            peer.sendall(server_frame(2, b"\xff\xfa\x18\x01\xff\xf0WS WELCOME \xff\xff\r\n"
                                      + b" " * 200))
            client.wait_text("WS WELCOME")
            client.key("f10")
            wire = bytearray()
            pong = False
            for _ in range(40):
                opcode, payload = client_frame(peer)
                if opcode == 10:
                    assert payload == b"ping\x00", payload
                    pong = True
                else:
                    assert opcode == 2, opcode
                    wire.extend(payload)
                if pong and b"key\x00\xff\xff" in wire and b"\xff\xfa\x18\x00" in wire:
                    break
            assert pong and b"key\x00\xff\xff" in wire, wire
            assert b"\xff\xfb\x1f" in wire and b"\xff\xfa\x1f" in wire, wire
            assert b"\xff\xfa\x18\x00" in wire, wire
            # The CLI profile has no login name. The menu profile's name
            # is representable in UTF-8 (WSS) but not in CP437 (WS).
            peer.sendall(server_frame(2, b"\xff\xfd\x27\xff\xfa\x27\x01\x00US") +
                         server_frame(2, b"ER\xff\xf0\xff\xfa\x27\x01\x00\xff\xf0"))
            value = "\x01Web 雪".encode() if cert else b""
            expected = b"\xff\xfb\x27\xff\xfa\x27\x00\x00USER" + value + b"\xff\xf0"
            expected += b"\xff\xfa\x27\x00" + (b"\x00USER" + value if value else b"") + b"\xff\xf0"
            # STATUS must include the local NEW-ENVIRON option.
            peer.sendall(server_frame(2, bytes.fromhex("ff fd 05 ff fa 05 01 ff")) +
                         server_frame(2, b"\xf0"))
            expected += bytes.fromhex("ff fb 05 ff fa 05 00 fb 05 fb 18 fb 1f fb 27 ff f0")
            report = bytearray()
            while len(report) < len(expected):
                opcode, payload = client_frame(peer)
                assert opcode == 2 and payload, (opcode, payload)
                report.extend(payload)
            assert report == expected, report
            peer.sendall(server_frame(8, b"\x03\xe8bye"))
            assert client_frame(peer) == (8, b"\x03\xe8bye")
        client.wait_text("Disconnected: Enter exits")
        client.key("enter")
        client.process.wait(timeout=10)
        client.close()
        assert client.process.returncode == 0, client.diagnostics()
        assert b"[wren" not in client.stderr, bytes(client.stderr)
        if not cli:
            assert b"WS-SAVED" in client.stderr, bytes(client.stderr)
            assert target in (root / "syncterm.lst").read_text(), target


def expected_failure(args, url, callback, detail=None):
    with tempfile.TemporaryDirectory(prefix="syncterm-websocket-failure-") as directory:
        root = Path(directory)
        (root / "syncterm.ini").write_text("[SyncTERM]\nAudioModes=0\nMidiModes=0\nPromptSave=false\n")
        (root / "syncterm.lst").write_text("")
        with subprocess.Popen([args.executable, "--test-control", "--test-directory", root, "-q", url],
                              env=environment(), stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE) as client:
            try:
                callback()
                status = client.wait(timeout=10)
                error = client.stderr.read()
                assert status == 1, (status, error)
                if detail is not None:
                    assert detail in error, error
            finally:
                if client.poll() is None:
                    client.kill()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--reports", required=True, type=Path)
    parser.add_argument("--openssl", type=Path)
    parser.add_argument("--provider-free", action="store_true")
    args = parser.parse_args()
    with listener() as server:
        session(args, server, cli=True, url_target="?only=%2F", target="/?only=%2F")
        session(args, server)
        autodetect(args, server, "WSTelnet")
        autodetect(args, server, "WSTelnet", target="/bbs?mode=ansi")
        autodetect(args, server, "WSTelnet", target="/bbs", failure="bad-accept")
        autodetect(args, server, "WSTelnet", target="/bbs", failure="no-telnet")
        port = server.getsockname()[1]

        def refuse_upgrade(wrong_accept=False):
            peer, _ = server.accept()
            peer.settimeout(8)
            with peer:
                request_key(peer, port, "/")
                reply = (response(b"wrong key") if wrong_accept else
                         b"HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n")
                peer.sendall(reply)
                assert not peer.recv(1)

        rejected_url = f"ws+telnet://127.0.0.1:{port}"
        expected_failure(args, rejected_url, refuse_upgrade)
        expected_failure(args, rejected_url, lambda: refuse_upgrade(wrong_accept=True))
        if args.provider_free:
            expected_failure(args, f"wss+telnet://127.0.0.1:{port}", lambda: None,
                             b"this build has no TLS provider")
            server.setblocking(False)
            try:
                peer, _ = server.accept()
            except BlockingIOError:
                pass
            else:
                peer.close()
                raise AssertionError("Provider-free WSS attempted to dial")
        if args.openssl:
            with tempfile.TemporaryDirectory(prefix="syncterm-websocket-cert-") as directory:
                cert = Path(directory) / "localhost.pem"
                key = Path(directory) / "localhost.key"
                config = Path(directory) / "openssl.cnf"
                config.write_text("[req]\ndistinguished_name=dn\n[dn]\n"
                                  "[ext]\nsubjectAltName=IP:127.0.0.1\n")
                subprocess.run([str(args.openssl), "req", "-x509", "-newkey", "rsa:2048", "-nodes",
                                "-keyout", str(key), "-out", str(cert), "-subj", "/CN=127.0.0.1",
                                "-config", str(config), "-extensions", "ext", "-days", "1"],
                               check=True, capture_output=True)
                tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
                tls.load_cert_chain(cert, key)
                session(args, server, tls=tls, cert=cert)
                autodetect(args, server, "TelnetS", tls, cert)
                autodetect(args, server, "WSSTelnet", tls, cert)

                autodetect(args, server, "WSSTelnet", tls)
                expected_failure(args, f"wss+telnet://127.0.0.1:{port}",
                                 lambda: reject_untrusted(server.accept()[0], tls))


def reject_untrusted(peer, tls):
    peer.settimeout(8)
    with peer:
        try:
            with tls.wrap_socket(peer, server_side=True) as encrypted:
                assert not encrypted.recv(1), "sent HTTP data before authenticating"
        except (ssl.SSLError, ConnectionResetError):
            pass


if __name__ == "__main__":
    main()
