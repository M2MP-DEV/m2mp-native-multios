#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Runs `platform-demo --selftest` against a TCP echo server on 127.0.0.1 (a free port) and passes its output on.

    selftest.py <path to platform-demo>

Outside Windows the window goes to SDL's dummy video driver unless SDL_VIDEO_DRIVER is already set, so the test
needs no display. The exit status is the demo's.
"""
import os
import socket
import subprocess
import sys
import threading


def echo_server(listener):
    while True:
        try:
            conn, _ = listener.accept()
        except OSError:
            return
        with conn:
            while True:
                data = conn.recv(4096)
                if not data:
                    break
                conn.sendall(data)


def main():
    if len(sys.argv) != 2:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    listener.bind(("127.0.0.1", 0))
    listener.listen(1)
    threading.Thread(target=echo_server, args=(listener,), daemon=True).start()
    env = dict(os.environ)
    if os.name != "nt":
        env.setdefault("SDL_VIDEO_DRIVER", "dummy")
    port = listener.getsockname()[1]
    run = subprocess.run([sys.argv[1], "--selftest", "--echo", "127.0.0.1:%d" % port], env=env,
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=50)
    listener.close()
    sys.stdout.write(run.stdout.decode("utf-8", "replace"))
    return run.returncode


if __name__ == "__main__":
    sys.exit(main())
