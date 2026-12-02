# SPDX-License-Identifier: MIT
"""start, stop, status and logs of the services of a stack."""
import os
import sys
import time

from . import config as cfg
from .database import Database
from .templates import TemplateError, render_service
from .logs import RotatingLog, tail
from .procs import wait_until


class ControlError(Exception):
    pass


def _read_int(path):
    try:
        with open(path) as f:
            return int(f.read().strip())
    except (OSError, ValueError):
        return 0


class Controller:
    def __init__(self, stack, backend, entry_script):
        self.stack = stack
        self.backend = backend
        self.entry = entry_script
        self.database = Database(stack)

    # -- paths ---------------------------------------------------------------------------------------------------
    def pid_file(self, name):
        return self.stack.path("run", f"{name}.pid")

    def log_file(self, name):
        return self.stack.path("logs", f"{name}.log")

    def pid(self, name):
        pid = _read_int(self.pid_file(name))
        return pid if pid and self.backend.is_alive(pid) else 0

    def child_pid(self, name):
        pid = _read_int(os.path.splitext(self.pid_file(name))[0] + ".child")
        return pid if pid and self.backend.is_alive(pid) else 0

    # -- the services in order -----------------------------------------------------------------------------------
    def _all(self):
        """name -> Service for the database (when enabled) and the services, in start order."""
        result = {}
        if self.stack.database.enabled:
            result[cfg.DB] = self.database.service()
        for name in cfg.order(self.stack.services):
            result[name] = self.stack.services[name]
        return result

    def _select(self, names):
        everything = self._all()
        if not names:
            return list(everything)
        unknown = [n for n in names if n not in everything]
        if unknown:
            raise ControlError("unknown service: " + ", ".join(unknown))
        # keep the start order
        return [n for n in everything if n in names]

    # -- start ---------------------------------------------------------------------------------------------------
    def start(self, names=None, say=print):
        os.makedirs(self.stack.path("run"), exist_ok=True)
        os.makedirs(self.stack.path("logs"), exist_ok=True)
        selected = self._select(names)
        everything = self._all()
        if cfg.DB in selected:
            self._prepare_database(say)
        for name in selected:
            if self.pid(name):
                say(f"{name}: already running")
                continue
            service = everything[name]
            for dep in getattr(service, "depends_on", []):
                if dep == cfg.DB and not self.database.wait_ready(5):
                    raise ControlError(f"{name} needs the database, which is not answering")
                elif dep != cfg.DB and not self.pid(dep):
                    raise ControlError(f"{name} needs {dep}, which is not running")
            if getattr(service, "templates", None):
                try:
                    for path in render_service(self.stack, service):
                        say(f"{name}: wrote {path}")
                except TemplateError as e:
                    raise ControlError(str(e))
            self._start_service(name, service)
            if name == cfg.DB and not self.database.wait_ready(60):
                raise ControlError("the database did not become ready; see " + self.log_file(cfg.DB))
            say(f"{name}: started")

    def _prepare_database(self, say):
        if self.database.initialised() and os.path.exists(self.database.password_file):
            self.database.write_config()
            return
        log = RotatingLog(self.log_file(cfg.DB), self.stack.log_max_mb * 1024 * 1024, self.stack.log_keep)
        try:
            say("db: first start, creating the data folder")
            self.database.install(log)
        finally:
            log.close()
        self._start_service(cfg.DB, self.database.service())
        try:
            if not self.database.wait_ready(60):
                raise ControlError("the database did not become ready; see " + self.log_file(cfg.DB))
            if not os.path.exists(self.database.password_file):
                self.database.set_password()
                say("db: root password made (secrets/root.cnf, mode 600)")
        finally:
            self._stop_service(cfg.DB, 60)

    def _start_service(self, name, service):
        env = dict(os.environ)
        env.update(service.env)
        argv = [sys.executable, self.entry, "_run", "--name", name, "--log", self.log_file(name),
                "--pid", self.pid_file(name), "--restart", service.restart, "--max-mb", str(self.stack.log_max_mb),
                "--keep", str(self.stack.log_keep), "--stop-wait", str(service.stop_timeout), "--cwd", service.cwd,
                "--"] + service.command
        self.backend.spawn_detached(argv, env, service.cwd if os.path.isdir(service.cwd) else self.stack.root)
        if not wait_until(lambda: self.pid(name) != 0, 10):
            raise ControlError(f"{name} did not start; see {self.log_file(name)}")

    # -- stop ----------------------------------------------------------------------------------------------------
    def stop(self, names=None, say=print):
        for name in reversed(self._select(names)):
            if not self.pid(name):
                say(f"{name}: not running")
                continue
            service = self._all()[name]
            self._stop_service(name, service.stop_timeout)
            say(f"{name}: stopped")

    def _stop_service(self, name, timeout):
        pid = self.pid(name)
        if not pid:
            return
        self.backend.terminate(pid)
        if not wait_until(lambda: not self.pid(name), timeout + 10):
            self.backend.kill(pid)
            wait_until(lambda: not self.pid(name), 5)

    # -- status and logs -----------------------------------------------------------------------------------------
    def status(self):
        """A list of (name, state, runner pid, command pid)."""
        rows = []
        for name in self._all():
            pid = self.pid(name)
            rows.append((name, "running" if pid else "stopped", pid, self.child_pid(name) if pid else 0))
        return rows

    def logs(self, name, lines=50, follow=False, out=sys.stdout):
        if name not in self._all():
            raise ControlError(f"unknown service: {name}")
        path = self.log_file(name)
        out.write(tail(path, lines))
        out.flush()
        if not follow:
            return
        try:
            with open(path, "rb") as f:
                f.seek(0, os.SEEK_END)
                while True:
                    data = f.read()
                    if data:
                        out.write(data.decode("utf-8", "replace"))
                        out.flush()
                    else:
                        time.sleep(0.5)
                        if os.path.getsize(path) < f.tell():	# rotated
                            f.seek(0)
        except KeyboardInterrupt:
            pass
