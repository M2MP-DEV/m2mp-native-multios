# SPDX-License-Identifier: MIT
"""The supervisor of one service: starts its command, keeps its log, restarts it by the policy, ends it on request.

stackctl starts one runner per service (`stackctl _run ...`); stopping a service means asking its runner to end,
and the runner then ends the command, SIGKILL after the stop timeout.
"""
import os
import threading
import time

from .logs import RotatingLog

RESTART_DELAY = float(os.environ.get("M2NATIVE_RESTART_DELAY", "5"))


def _write_atomic(path, text):
    tmp = path + ".tmp"
    with open(tmp, "w") as f:
        f.write(text)
    for attempt in range(20):
        try:
            os.replace(tmp, path)
            return
        except PermissionError:	# Windows: stackctl has the file open for a moment
            if attempt == 19:
                raise
            time.sleep(0.05)


def run(backend, name, command, cwd, env, log_path, pid_path, restart, log_max_mb, log_keep, stop_timeout):
    """Runs until asked to end, or until the command ends and the policy says not to start it again.
    Returns the exit code of the last run."""
    log = RotatingLog(log_path, log_max_mb * 1024 * 1024, log_keep)
    child_path = os.path.splitext(pid_path)[0] + ".child"
    state = {"stop": False, "child": None}

    def stop():
        state["stop"] = True
        child = state["child"]
        if child is not None and child.poll() is None:
            child.terminate()

    # listening first: once the pid file names this runner, a stop request must reach it
    backend.on_stop_request(stop)
    _write_atomic(pid_path, f"{os.getpid()}\n")
    code = 0
    try:
        while True:
            log.say(f"starting {name}")
            try:
                child = backend.start_child(command, env, cwd)
            except OSError as e:	# no such program, or (Windows) no job object for it
                log.say(f"{name} could not be started: {e}")
                code = 127
                break
            state["child"] = child
            _write_atomic(child_path, f"{child.pid}\n")
            if state["stop"]:
                child.terminate()

            def pump(stream=child.stream):
                for chunk in iter(lambda: stream.read1(65536), b""):
                    log.write(chunk)

            reader = threading.Thread(target=pump, daemon=True)
            reader.start()
            deadline = None
            while child.poll() is None:
                if state["stop"]:
                    deadline = deadline or time.monotonic() + stop_timeout
                    if time.monotonic() > deadline:
                        log.say(f"{name} did not end within {stop_timeout} s after the request: killing it")
                        child.kill_group()
                        break
                time.sleep(0.2)
            code = child.wait()
            child.end_group()
            reader.join(timeout=2)
            log.say(f"{name} ended with code {code}")
            if state["stop"]:
                break
            if restart == "never" or (restart == "on-failure" and code == 0):
                break
            log.say(f"starting {name} again in {int(RESTART_DELAY)} s")
            slept = 0.0
            while slept < RESTART_DELAY and not state["stop"]:
                time.sleep(0.2)
                slept += 0.2
            if state["stop"]:
                break
    finally:
        for path in (pid_path, child_path):
            try:
                os.remove(path)
            except OSError:
                pass
        log.close()
    return code
