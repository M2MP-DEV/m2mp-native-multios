# SPDX-License-Identifier: MIT
"""A stand-in for a game core: `echo <port>` answers every line it gets on 127.0.0.1, `clock` writes the time."""
import signal
import socketserver
import sys
import time


def stop(*_):
    print("asked to end", flush=True)
    sys.exit(0)


signal.signal(signal.SIGTERM, stop)

if sys.argv[1] == "echo":
    if sys.argv[2] == "--config":    # the port comes from a file that stackctl rendered from a template
        with open(sys.argv[3]) as conf:
            sys.argv[2] = dict(l.strip().split(" = ", 1) for l in conf if " = " in l)["listen_port"]
    class Handler(socketserver.StreamRequestHandler):
        def handle(self):
            for line in self.rfile:
                self.wfile.write(line)

    class Server(socketserver.ThreadingTCPServer):
        allow_reuse_address = True

    print(f"echo on 127.0.0.1:{sys.argv[2]}", flush=True)
    Server(("127.0.0.1", int(sys.argv[2])), Handler).serve_forever()
else:
    while True:
        print(time.strftime("%H:%M:%S"), flush=True)
        time.sleep(5)
