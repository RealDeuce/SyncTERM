"""Run an X11 regression on its own Xvfb."""
# Copyright (c) 2026 Stephen Hurd; SPDX-License-Identifier: BSD-2-Clause

import os
import select
import subprocess
import sys
import tempfile


def main(xvfb, test, variant="--stalled-server"):
    env = os.environ.copy()
    for key in ("DISPLAY", "WAYLAND_DISPLAY", "XAUTHORITY", "XDG_RUNTIME_DIR"):
        env.pop(key, None)
    with tempfile.TemporaryDirectory(prefix="st-console-x11-") as runtime:
        env["XDG_RUNTIME_DIR"] = runtime
        server = subprocess.Popen([xvfb, "-displayfd", "1", "-nolisten", "tcp", "-screen", "0",
                                   "640x480x24"], env=env, stdout=subprocess.PIPE)
        try:
            if not select.select([server.stdout], [], [], 10)[0]:
                raise RuntimeError("Xvfb startup timed out")
            env["DISPLAY"] = f":{int(server.stdout.readline())}"
            return subprocess.run([test, variant], env=env, timeout=20).returncode
        finally:
            server.terminate()
            server.wait()
            server.stdout.close()


if __name__ == "__main__":
    sys.exit(main(*sys.argv[1:]))
