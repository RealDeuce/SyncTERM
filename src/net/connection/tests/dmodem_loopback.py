# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause
"""Exercise the real SyncTERM transport against an independent D-Modem process."""
import os
import select
import socket
import subprocess
import sys
import time


def receive_until(peer, marker, timeout):
    deadline = time.monotonic() + timeout
    data = bytearray()
    while marker not in data:
        if not select.select([peer.stdout], [], [], max(0, deadline - time.monotonic()))[0]:
            raise TimeoutError(f"Waiting for {marker!r}, received {data!r}")
        chunk = os.read(peer.stdout.fileno(), 4096)
        if not chunk:
            raise RuntimeError(f"Peer exited after {data!r}")
        data.extend(chunk)


def rejected(client, local, remote, server, destination, user):
    # Return an untrusted reason phrase. Only the status code should escape.
    server.settimeout(10)
    host = f"127.0.0.1:{remote}"
    with subprocess.Popen([client, local, f"{destination}@{host}", "SIP 403 Forbidden"]) as caller:
        try:
            invite, address = server.recvfrom(8192)
            request = invite.split(b"\r\n", 1)[0]
            expected = f"INVITE sip:{user}@{host} SIP/2.0".encode()
            if request != expected:
                raise RuntimeError(f"Expected {expected!r}, got {request!r}")
            headers = [b"SIP/2.0 403 private-reason"]
            for header in invite.split(b"\r\n\r\n", 1)[0].split(b"\r\n"):
                if header.startswith((b"Via:", b"From:", b"To:", b"Call-ID:", b"CSeq:")):
                    headers.append(header + b";tag=local" if header.startswith(b"To:") else header)
            server.sendto(b"\r\n".join(headers + [b"Content-Length: 0", b"", b""]), address)
            if caller.wait(timeout=15):
                raise RuntimeError("Missing SIP rejection diagnostic")
        finally:
            if caller.poll() is None:
                caller.kill()


def call(client, responder, local, remote, scenario=None):
    peer_args = [responder, "-p", remote, "-L", "-A", "127.0.0.1", "-s"]
    client_args = [client, local, f"sip:bbs@127.0.0.1:{remote}"]
    failure = scenario in ("answered", "remote hung up")
    if failure:
        peer_args.extend(["-S", "3"])
    if scenario:
        client_args.append(scenario)
    with subprocess.Popen(peer_args, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT if failure else None) as peer:
        try:
            peer.stdin.write(b"ATS0=1\r")
            peer.stdin.flush()
            receive_until(peer, b"OK", 10)
            with subprocess.Popen(client_args) as caller:
                try:
                    if scenario == "answered":
                        # Let the caller time out waiting for carrier with SIP still up.
                        receive_until(peer, b": CONFIRMED", 15)
                        if caller.wait(timeout=12):
                            raise RuntimeError("Missing local carrier timeout diagnostic")
                    elif scenario == "remote hung up":
                        # Hang up after SIP answer, before modem negotiation finishes.
                        receive_until(peer, b": CONFIRMED", 15)
                        time.sleep(0.3)
                    else:
                        receive_until(peer, b"CONNECT 64000" if scenario == "clear" else b"CONNECT", 95)
                        time.sleep(1)
                        message = b"SyncTERM\r\nNO CARRIER\r\n\0\xff!\0"
                        peer.stdin.write(message)
                        peer.stdin.flush()
                        receive_until(peer, message, 25)
                    peer.stdin.close()
                    if peer.wait(timeout=10) or caller.wait(timeout=25):
                        raise RuntimeError("D-Modem failed to terminate cleanly")
                finally:
                    if caller.poll() is None:
                        caller.kill()
        finally:
            if peer.poll() is None:
                peer.kill()


def hostname_cleanup(responder, local, remote):
    # Hostname resolution creates libre's asynchronous DNS worker queue.
    with subprocess.Popen([responder, "-p", local, "-L", "-A", "127.0.0.1", "-S", "3", "-s"],
                          stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as peer:
        try:
            peer.stdin.write(f"ATX3\rATDsip:bbs@localhost:{remote}\r".encode())
            peer.stdin.flush()
            receive_until(peer, b": dialling ", 10)
            output, _ = peer.communicate(timeout=10)
            if peer.returncode or b"fd_close err" in output:
                raise RuntimeError(f"SIP hostname cleanup failed: {output!r}")
        finally:
            if peer.poll() is None:
                peer.kill()


def main(client, responder):
    # A permissive SIP peer would answer even if the user part was corrupted.
    for destination, user in (("virtual", "virtual"), ("sip:bbs", "bbs"),
                              ("Local", "Local"), ("S1bbs", "S1bbs")):
        with socket.socket(type=socket.SOCK_DGRAM) as a, socket.socket(type=socket.SOCK_DGRAM) as b:
            for sock in (a, b):
                sock.bind(("127.0.0.1", 0))
            local, remote = (str(sock.getsockname()[1]) for sock in (a, b))
            a.close()
            rejected(client, local, remote, b, destination, user)
    hostname_cleanup(responder, local, remote)
    call(client, responder, local, remote, "remote hung up")
    call(client, responder, local, remote, "answered")
    call(client, responder, local, remote, "clear")
    call(client, responder, local, remote, "silent")
    call(client, responder, local, remote)


if __name__ == "__main__":
    main(*sys.argv[1:])
