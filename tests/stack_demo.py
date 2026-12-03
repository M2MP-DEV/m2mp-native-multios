#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Runs examples/stack-demo end to end with stackctl, the way an operator would: start, status, a line through the
echo service, the private database when MariaDB is installed, stop. Works on macOS, Linux and Windows.

    python3 tests/stack_demo.py [--require-db]

The demo is copied to a temporary folder and given free ports, so it never meets a stack that already runs on this
machine. --require-db fails when no MariaDB is found (the CI installs one); without it the database part is skipped.
"""
import argparse
import json
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
STACK_DIR = os.path.join(ROOT, "server-native", "stack")
STACKCTL = os.path.join(STACK_DIR, "stackctl")
DEMO = os.path.join(ROOT, "examples", "stack-demo")
sys.path.insert(0, STACK_DIR)

from m2native_stack.database import DatabaseError, INSTALL_NAMES, SERVER_NAMES, find_binary  # noqa: E402


def free_port():
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def mariadb_found():
    try:
        find_binary(SERVER_NAMES)
        find_binary(INSTALL_NAMES)
        return True
    except DatabaseError:
        return False


def stackctl(config, *args, check=True):
    result = subprocess.run([sys.executable, STACKCTL, "-c", config, *args], capture_output=True, text=True, timeout=180)
    if check and result.returncode != 0:
        raise SystemExit(f"stackctl {' '.join(args)} failed ({result.returncode}):\n{result.stdout}{result.stderr}")
    return result


def states(config):
    result = stackctl(config, "status", "--json", check=False)
    if result.returncode not in (0, 3):
        raise SystemExit(f"stackctl status failed:\n{result.stdout}{result.stderr}")
    return {s["name"]: s["state"] for s in json.loads(result.stdout)["services"]}


def echo(port, line):
    with socket.create_connection(("127.0.0.1", port), timeout=10) as s:
        s.sendall(line + b"\n")
        data = b""
        while not data.endswith(b"\n"):
            chunk = s.recv(256)
            if not chunk:
                break
            data += chunk
    return data.rstrip(b"\r\n")


def wait_for_port(port, seconds=20):
    import time
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        try:
            with socket.create_connection(("127.0.0.1", port), timeout=1):
                return True
        except OSError:
            time.sleep(0.2)
    return False


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--require-db", action="store_true", help="fail when no MariaDB is installed")
    args = ap.parse_args()
    with_db = mariadb_found()
    if args.require_db and not with_db:
        print("stack-demo: no MariaDB found (mariadbd and mariadb-install-db), but --require-db was given")
        return 1
    work = tempfile.mkdtemp(prefix="stack-demo-")
    demo = os.path.join(work, "stack-demo")
    shutil.copytree(DEMO, demo, ignore=shutil.ignore_patterns("state", "__pycache__"))
    config = os.path.join(demo, "stack.toml")
    echo_port, db_port = free_port(), free_port()
    with open(config) as f:
        text = f.read()
    text = re.sub(r"(?m)^port = 7001$", f"port = {echo_port}", text)
    text = re.sub(r"(?m)^port = 13306$", f"port = {db_port}", text)
    # the services run with the interpreter of this test, not whatever python3 is on the PATH
    text = text.replace('command = ["python3",', f'command = [{json.dumps(sys.executable)},')
    if with_db:
        options = ', "user=root"' if hasattr(os, "geteuid") and os.geteuid() == 0 else ""
        text = text.replace("enabled = false", f'enabled = true\noptions = ["innodb_buffer_pool_size=64M"{options}]', 1)
    with open(config, "w") as f:
        f.write(text)
    expected = {"echo", "clock"} | ({"db"} if with_db else set())
    try:
        if states(config) != {name: "stopped" for name in expected}:
            raise SystemExit(f"stack-demo: unexpected services before the start: {states(config)}")
        stackctl(config, "start")
        running = states(config)
        if running != {name: "running" for name in expected}:
            raise SystemExit(f"stack-demo: not everything runs after the start: {running}")
        if not wait_for_port(echo_port):
            raise SystemExit(f"stack-demo: the echo service does not listen on {echo_port}")
        if echo(echo_port, b"hello stack") != b"hello stack":
            raise SystemExit("stack-demo: the echo service did not answer with the same line")
        if with_db:
            if "answers" not in stackctl(config, "db", "status").stdout:
                raise SystemExit("stack-demo: the database does not answer")
            rows = subprocess.run([sys.executable, STACKCTL, "-c", config, "db", "sql"], input="SELECT 6*7;",
                                  capture_output=True, text=True, timeout=60)
            if rows.returncode != 0 or rows.stdout.strip().splitlines()[-1:] != ["42"]:
                raise SystemExit(f"stack-demo: db sql failed:\n{rows.stdout}{rows.stderr}")
        stackctl(config, "restart", "clock")
        if states(config).get("clock") != "running":
            raise SystemExit("stack-demo: clock does not run after a restart")
    finally:
        stackctl(config, "stop", check=False)
    after = states(config)
    if any(state != "stopped" for state in after.values()):
        raise SystemExit(f"stack-demo: still running after the stop: {after}")
    shutil.rmtree(work, ignore_errors=True)
    print("stack-demo ok (%s)" % ("echo, clock and the private database" if with_db else "echo and clock; no MariaDB here"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
