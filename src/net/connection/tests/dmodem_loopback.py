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


def main(client, responder):
    with socket.socket(type=socket.SOCK_DGRAM) as a, socket.socket(type=socket.SOCK_DGRAM) as b:
        for sock in (a, b):
            sock.bind(("127.0.0.1", 0))
        local, remote = (str(sock.getsockname()[1]) for sock in (a, b))
    with subprocess.Popen([responder, "-p", remote, "-L", "-A", "127.0.0.1", "-s"],
                          stdin=subprocess.PIPE, stdout=subprocess.PIPE) as peer:
        try:
            peer.stdin.write(b"ATS0=1\r")
            peer.stdin.flush()
            receive_until(peer, b"OK", 10)
            with subprocess.Popen([client, local, remote]) as caller:
                try:
                    receive_until(peer, b"CONNECT", 95)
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


if __name__ == "__main__":
    main(*sys.argv[1:])
