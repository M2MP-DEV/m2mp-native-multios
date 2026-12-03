# SPDX-License-Identifier: MIT
"""Tests of apps/macos/stack-control.sh, the part of Stack Control.app that runs stackctl: with the PATH an app
started from the Finder has, against a copy of examples/stack-demo. POSIX only (the script is a shell script)."""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
HELPER = os.path.join(ROOT, "apps", "macos", "stack-control.sh")
DEMO = os.path.join(ROOT, "examples", "stack-demo")


@unittest.skipIf(os.name == "nt", "stack-control.sh is for macOS (and runs on any POSIX shell)")
class StackControlTests(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.stack = os.path.join(self.dir, "demo")
        shutil.copytree(DEMO, self.stack)
        self.config = os.path.join(self.stack, "stack.toml")
        # what launchd gives an app: no Homebrew, no user PATH; the Python of this test stands in for a found one
        self.env = {"HOME": os.environ.get("HOME", self.dir), "PATH": "/usr/bin:/bin", "STACK_CONTROL_PYTHON": sys.executable,
                    "STACKCTL": os.path.join(ROOT, "server-native", "stack", "stackctl")}

    def tearDown(self):
        self.helper(self.config, "stop")
        shutil.rmtree(self.dir, ignore_errors=True)

    def helper(self, *args):
        return subprocess.run(["/bin/sh", HELPER, *args], capture_output=True, text=True, env=self.env, timeout=120)

    def status(self):
        result = self.helper(self.config, "status")
        self.assertIn(result.returncode, (0, 3), result.stdout + result.stderr)
        return {s["name"]: s["state"] for s in json.loads(result.stdout)["services"]}

    def test_python_is_found(self):
        result = self.helper("python")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(os.path.realpath(result.stdout.strip()), os.path.realpath(sys.executable))

    def test_start_one_stop_all(self):
        self.assertEqual(self.status(), {"echo": "stopped", "clock": "stopped"})
        self.assertEqual(self.helper(self.config, "start").returncode, 0)
        self.assertEqual(self.status(), {"echo": "running", "clock": "running"})
        self.assertEqual(self.helper(self.config, "stop", "clock").returncode, 0)
        self.assertEqual(self.status(), {"echo": "running", "clock": "stopped"})
        self.assertEqual(self.helper(self.config, "stop").returncode, 0)
        self.assertEqual(self.status(), {"echo": "stopped", "clock": "stopped"})

    def test_relative_stack_file(self):
        result = subprocess.run(["/bin/sh", HELPER, os.path.join("demo", "stack.toml"), "status"], capture_output=True,
                                text=True, env=self.env, cwd=self.dir, timeout=60)
        self.assertEqual(json.loads(result.stdout)["config"], os.path.realpath(self.config))

    def test_errors_are_plain_text(self):
        result = self.helper(os.path.join(self.dir, "missing.toml"), "status")
        self.assertEqual(result.returncode, 2)
        self.assertIn("does not exist", result.stderr)
        self.assertEqual(self.helper(self.config, "remove").returncode, 2)


if __name__ == "__main__":
    unittest.main()
