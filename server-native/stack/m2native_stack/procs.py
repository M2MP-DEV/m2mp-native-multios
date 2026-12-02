# SPDX-License-Identifier: MIT
"""How processes are started, asked to end and killed, behind one small interface.

The rest of stackctl uses a ProcessBackend only; the POSIX one is here. A Windows backend (job objects, console
events instead of signals) is a second class with the same methods.
"""
import os
import signal
import subprocess
import sys
import time


class ProcessBackend:
    """What stackctl needs from the operating system."""

    def spawn_detached(self, argv, env, cwd):
        """Starts a process that outlives this one, with no terminal; returns its process id."""
        raise NotImplementedError

    def is_alive(self, pid):
        raise NotImplementedError

    def terminate(self, pid):
        """Asks a process to end (SIGTERM on POSIX)."""
        raise NotImplementedError

    def kill(self, pid):
        """Ends a process and what it started, at once."""
        raise NotImplementedError

    def start_child(self, argv, env, cwd):
        """Starts a supervised child with stdout and stderr in one pipe; returns a Child."""
        raise NotImplementedError

    def on_stop_request(self, handler):
        """Calls handler() when this process is asked to end (SIGTERM, SIGINT)."""
        raise NotImplementedError


class Child:
    def __init__(self, popen):
        self._popen = popen
        self.pid = popen.pid
        self.stream = popen.stdout

    def poll(self):
        return self._popen.poll()

    def terminate(self):
        """To the child only: a supervisor ends its own children in its own order."""
        try:
            os.kill(self.pid, signal.SIGTERM)
        except ProcessLookupError:
            pass

    def kill_group(self):
        try:
            os.killpg(self.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass

    def end_group(self):
        """What the child left running in its group ends with it."""
        try:
            os.killpg(self.pid, signal.SIGTERM)
        except (ProcessLookupError, PermissionError):
            pass

    def wait(self):
        return self._popen.wait()


class PosixBackend(ProcessBackend):
    def spawn_detached(self, argv, env, cwd):
        process = subprocess.Popen(argv, env=env, cwd=cwd, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                   stderr=subprocess.DEVNULL, start_new_session=True)
        return process.pid

    def is_alive(self, pid):
        if pid <= 0:
            return False
        try:
            os.kill(pid, 0)
        except ProcessLookupError:
            return False
        except PermissionError:
            return True
        # a child of this process that has ended is a zombie until it is waited for
        try:
            done, _ = os.waitpid(pid, os.WNOHANG)
            return done == 0
        except ChildProcessError:
            return True

    def terminate(self, pid):
        try:
            os.kill(pid, signal.SIGTERM)
        except ProcessLookupError:
            pass

    def kill(self, pid):
        try:
            os.killpg(pid, signal.SIGKILL)
        except (ProcessLookupError, PermissionError):
            try:
                os.kill(pid, signal.SIGKILL)
            except ProcessLookupError:
                pass

    def start_child(self, argv, env, cwd):
        return Child(subprocess.Popen(argv, env=env, cwd=cwd, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                      stderr=subprocess.STDOUT, start_new_session=True))

    def on_stop_request(self, handler):
        signal.signal(signal.SIGTERM, lambda *_: handler())
        signal.signal(signal.SIGINT, lambda *_: handler())
        signal.signal(signal.SIGHUP, signal.SIG_IGN)


def default_backend():
    if sys.platform == "win32":
        raise NotImplementedError("stackctl on Windows is not available yet")
    return PosixBackend()


def wait_until(condition, seconds, step=0.1):
    """True as soon as condition() is true, False after `seconds`."""
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        if condition():
            return True
        time.sleep(step)
    return bool(condition())
