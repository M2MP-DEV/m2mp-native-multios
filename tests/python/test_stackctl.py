# SPDX-License-Identifier: MIT
"""Tests of stackctl: the stack file, the log rotation, services started and stopped as real processes, and
(where a MariaDB is installed) the private database."""
import gzip
import json
import os
import stat
import subprocess
import sys
import tempfile
import textwrap
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
STACK_DIR = os.path.normpath(os.path.join(HERE, "..", "..", "server-native", "stack"))
STACKCTL = os.path.join(STACK_DIR, "stackctl")
sys.path.insert(0, STACK_DIR)

from m2native_stack import config as cfg  # noqa: E402
from m2native_stack.database import DatabaseError, find_binary, INSTALL_NAMES, SERVER_NAMES  # noqa: E402
from m2native_stack.templates import TemplateError, render_service  # noqa: E402
from m2native_stack.logs import RotatingLog, tail  # noqa: E402
from m2native_stack import procs  # noqa: E402


def write_stack(directory, body):
    """Writes stack.toml. Paths in the body go through json.dumps: a JSON string is a valid TOML basic string, so
    Windows backslashes are escaped."""
    path = os.path.join(directory, "stack.toml")
    with open(path, "w") as f:
        f.write(textwrap.dedent(body))
    return path


def stackctl(config, *args, check=True):
    env = dict(os.environ, M2NATIVE_RESTART_DELAY="0.5")
    result = subprocess.run([sys.executable, STACKCTL, "-c", config, *args], capture_output=True, text=True, env=env, timeout=120)
    if check and result.returncode != 0:
        raise AssertionError(f"stackctl {' '.join(args)} failed: {result.stdout}{result.stderr}")
    return result


class ConfigTests(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()

    def test_services_come_after_what_they_need(self):
        path = write_stack(self.dir, """
            [stack]
            name = "t"
            [database]
            enabled = true
            [service.game]
            command = ["x"]
            depends_on = ["auth", "db"]
            [service.auth]
            command = ["x"]
            depends_on = ["db"]
        """)
        stack = cfg.load(path)
        self.assertEqual(cfg.order(stack.services), ["auth", "game"])
        self.assertTrue(stack.root.endswith("state"))

    def test_mistakes_are_reported(self):
        for body in ('[service.a]\ncommand = "x"\n',
                     '[service.a]\ncommand = ["x"]\nrestart = "sometimes"\n',
                     '[service.a]\ncommand = ["x"]\ndepends_on = ["missing"]\n',
                     '[service.a]\ncommand = ["x"]\ndepends_on = ["db"]\n',
                     '[service.a]\ncommand = ["x"]\ndepends_on = ["b"]\n[service.b]\ncommand = ["x"]\ndepends_on = ["a"]\n',
                     '[service.db]\ncommand = ["x"]\n',
                     '[stack]\nname = "a b"\n',
                     "not toml ["):
            with self.subTest(body=body):
                with self.assertRaises(cfg.ConfigError):
                    cfg.load(write_stack(self.dir, body))


class LogTests(unittest.TestCase):
    def test_rotation_keeps_the_newest_files(self):
        with tempfile.TemporaryDirectory() as d:
            log = RotatingLog(os.path.join(d, "a.log"), 100, 2)
            for i in range(8):
                log.write(f"line {i} ".encode() + b"x" * 40 + b"\n")
            log.close()
            names = sorted(os.listdir(d))
            self.assertEqual(names, ["a.log", "a.log.1", "a.log.2"])
            self.assertIn("line 7", tail(os.path.join(d, "a.log"), 5) + tail(os.path.join(d, "a.log.1"), 5))

    def test_tail(self):
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "a.log")
            with open(path, "w") as f:
                f.write("".join(f"{i}\n" for i in range(1000)))
            self.assertEqual(tail(path, 3), "997\n998\n999\n")
            self.assertEqual(tail(os.path.join(d, "none"), 3), "")


SERVICE = textwrap.dedent("""
    import signal, sys, time
    mode = sys.argv[1]
    # Windows has no SIGTERM for another process: there the runner sends Ctrl+Break (SIGBREAK)
    asks = [signal.SIGTERM] + ([signal.SIGBREAK] if hasattr(signal, "SIGBREAK") else [])
    for ask in asks:
        if mode == "stubborn":
            signal.signal(ask, signal.SIG_IGN)
        elif mode == "polite":
            signal.signal(ask, lambda *a: (print("bye", flush=True), sys.exit(0)))
    print("hello from", mode, flush=True)
    if mode == "crash":
        sys.exit(3)
    while True:
        time.sleep(0.2)
""")


class ProcessTests(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        with open(os.path.join(self.dir, "service.py"), "w") as f:
            f.write(SERVICE)
        self.config = write_stack(self.dir, f"""
            [stack]
            name = "t"
            [logs]
            max_mb = 1
            [service.polite]
            command = [{json.dumps(sys.executable)}, "service.py", "polite"]
            stop_timeout = 5
            [service.later]
            command = [{json.dumps(sys.executable)}, "service.py", "polite"]
            depends_on = ["polite"]
            stop_timeout = 5
            [service.stubborn]
            command = [{json.dumps(sys.executable)}, "service.py", "stubborn"]
            stop_timeout = 1
            [service.crash]
            command = [{json.dumps(sys.executable)}, "service.py", "crash"]
            restart = "on-failure"
        """)

    def tearDown(self):
        stackctl(self.config, "stop", check=False)

    def test_start_status_logs_stop(self):
        stackctl(self.config, "start", "polite", "later")
        status = stackctl(self.config, "status", check=False)
        self.assertIn("running", status.stdout)
        self.assertEqual(status.returncode, 3)	# stubborn and crash are stopped
        time.sleep(0.5)
        self.assertIn("hello from polite", stackctl(self.config, "logs", "polite").stdout)
        stackctl(self.config, "stop", "polite", "later")
        time.sleep(0.2)
        log = stackctl(self.config, "logs", "polite").stdout
        # the request reached the service (SIGTERM, on Windows Ctrl+Break through the runner's hidden console):
        # it said goodbye and ended by itself, nothing was killed
        self.assertIn("bye", log)
        self.assertIn("ended with code 0", log)
        self.assertNotIn("killing it", log)
        self.assertNotIn("running", stackctl(self.config, "status", check=False).stdout)

    def test_status_as_json(self):
        stackctl(self.config, "start", "polite")
        result = stackctl(self.config, "status", "--json", check=False)
        self.assertEqual(result.returncode, 3)	# the same status as the table: not everything runs
        doc = json.loads(result.stdout)
        self.assertEqual(doc["stack"], "t")
        self.assertEqual(doc["config"], os.path.abspath(self.config))
        services = {s["name"]: s for s in doc["services"]}
        self.assertEqual(sorted(services), ["crash", "later", "polite", "stubborn"])
        self.assertEqual(services["polite"]["state"], "running")
        self.assertGreater(services["polite"]["process"], 0)
        self.assertEqual((services["later"]["state"], services["later"]["runner"]), ("stopped", 0))
        time.sleep(0.5)
        with open(services["polite"]["log"]) as f:
            self.assertIn("hello from polite", f.read())

    def test_start_twice_does_nothing_new(self):
        stackctl(self.config, "start", "polite")
        self.assertIn("already running", stackctl(self.config, "start", "polite").stdout)

    def test_dependency_must_run(self):
        result = stackctl(self.config, "start", "later", check=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("needs polite", result.stderr)

    def test_a_service_that_ignores_the_request_is_killed(self):
        stackctl(self.config, "start", "stubborn")
        began = time.monotonic()
        stackctl(self.config, "stop", "stubborn")
        self.assertLess(time.monotonic() - began, 12)
        self.assertIn("killing it", stackctl(self.config, "logs", "stubborn").stdout)

    def test_restart_policy(self):
        stackctl(self.config, "start", "crash")
        time.sleep(2.5)
        log = stackctl(self.config, "logs", "crash").stdout
        self.assertGreaterEqual(log.count("hello from crash"), 2)	# started again after the failure
        stackctl(self.config, "stop", "crash")

    def test_unknown_service(self):
        result = stackctl(self.config, "start", "nothing", check=False)
        self.assertEqual(result.returncode, 1)
        self.assertIn("unknown service", result.stderr)


class RunnerStartFailureTests(unittest.TestCase):
    """A command that cannot be started (no such program; on Windows no job object) ends the runner with a log line."""

    class Backend:
        def on_stop_request(self, handler):
            pass

        def start_child(self, argv, env, cwd):
            raise OSError("no job object for x (error 5)")

    def test_the_runner_reports_and_ends(self):
        from m2native_stack import runner
        folder = tempfile.mkdtemp()
        log, pid = os.path.join(folder, "x.log"), os.path.join(folder, "x.pid")
        code = runner.run(self.Backend(), "x", ["x"], None, {}, log, pid, "always", 1, 1, 5)
        self.assertEqual(code, 127)
        with open(log) as f:
            self.assertIn("x could not be started: no job object", f.read())
        self.assertFalse(os.path.exists(pid))


class WindowsJobTests(unittest.TestCase):
    """WindowsBackend.start_child: the service starts suspended, joins its job and only then runs; without a job, or
    when it cannot be resumed, it is ended and the start fails. Checked everywhere with a stand-in for the kernel
    calls; on Windows (CI job stack-windows) also with the real ones."""

    class Api:
        def __init__(self, job="job", resumes=True):
            self.job, self.resumes = job, resumes
            self.calls = []

        def job_for(self, popen):
            self.calls.append(("job", popen.pid))
            return self.job

        def resume(self, pid):
            self.calls.append(("resume", pid))
            return self.resumes

        def terminate_process(self, pid):
            self.calls.append(("terminate", pid))

        def end_job(self, job):
            self.calls.append(("end_job", job))

        def close(self, handle):
            self.calls.append(("close", handle))

        def last_error(self):
            return 5

    class Popen:
        pid = 4321
        stdout = None
        flags = None
        ends = True	# False: the process stays although it was killed
        events = []

        def __init__(self, *args, **kwargs):
            type(self).flags = kwargs.get("creationflags")
            type(self).events = []
            self.stdout = type(self).Pipe()
            type(self).last = self

        def kill(self):
            self.events.append("kill")

        class Pipe:
            closed = False

            def close(self):
                self.closed = True

        def wait(self, timeout=None):
            self.events.append(("wait", timeout))
            if not self.ends:
                raise procs.subprocess.TimeoutExpired("x", timeout)

    def start(self, api, ends=True):
        from unittest import mock
        self.Popen.ends = ends
        backend = procs.WindowsBackend.__new__(procs.WindowsBackend)
        backend.api = api
        with mock.patch.object(procs.subprocess, "Popen", self.Popen):
            return backend.start_child(["mariadbd"], {}, None)

    def test_suspended_until_in_its_job(self):
        api = self.Api()
        child = self.start(api)
        self.assertTrue(self.Popen.flags & procs.WindowsBackend.SUSPENDED)
        self.assertTrue(self.Popen.flags & procs.WindowsBackend.NEW_GROUP)
        self.assertEqual(api.calls, [("job", 4321), ("resume", 4321)])
        self.assertEqual(child._job, "job")

    def test_no_job_means_no_service(self):
        api = self.Api(job=None)
        with self.assertRaises(OSError) as raised:
            self.start(api)
        self.assertIn("no job object for mariadbd", str(raised.exception))
        self.assertNotIn("could not be ended", str(raised.exception))
        # ended through the handle Popen holds, never through a new handle by pid; the wait is bounded
        self.assertEqual(api.calls, [("job", 4321)])
        self.assertEqual(self.Popen.events, ["kill", ("wait", 10)])
        self.assertTrue(self.Popen.last.stdout.closed)

    def test_a_child_that_does_not_end_is_reported_without_waiting_for_ever(self):
        api = self.Api(job=None)
        with self.assertRaises(OSError) as raised:
            self.start(api, ends=False)
        self.assertIn("process 4321 could not be ended", str(raised.exception))
        self.assertEqual(self.Popen.events, ["kill", ("wait", 10)])

    def test_not_resumed_means_no_service(self):
        api = self.Api(resumes=False)
        with self.assertRaises(OSError) as raised:
            self.start(api)
        self.assertIn("could not be resumed", str(raised.exception))
        self.assertEqual(api.calls, [("job", 4321), ("resume", 4321), ("end_job", "job"), ("close", "job")])
        self.assertEqual(self.Popen.events, ["kill", ("wait", 10)])

    @unittest.skipUnless(sys.platform == "win32", "the kernel calls exist on Windows only")
    def test_real_suspended_start_runs(self):
        child = procs.WindowsBackend().start_child([sys.executable, "-c", "print('running')"], None, None)
        out = child.stream.read()	# ends only when the process ran and closed its output
        self.assertEqual(child.wait(), 0)
        child.end_group()
        self.assertIn(b"running", out)


class PlatformTests(unittest.TestCase):
    """The Windows branches of the platform layer, checked on every system (the processes themselves only on Windows)."""

    def setUp(self):
        from m2native_stack import osdeps
        self.osdeps = osdeps
        self.saved = osdeps.WINDOWS

    def tearDown(self):
        self.osdeps.WINDOWS = self.saved

    def test_windows_reaches_the_database_over_tcp(self):
        self.osdeps.WINDOWS = True
        args, lines = self.osdeps.connection("\\".join(["C:", "s", "run", "mariadb.sock"]), 13306)
        self.assertEqual(args, ["--protocol=tcp", "--host=127.0.0.1", "--port=13306"])
        self.assertIn("port=13306", lines)
        self.assertEqual(self.osdeps.program_names(("mariadbd", "mysqld")), ("mariadbd.exe", "mysqld.exe"))
        self.assertEqual(self.osdeps.config_path("\\".join(["C:", "s", "db", "data"])), "C:/s/db/data")
        command = self.osdeps.install_command("mariadb-install-db.exe", "my.cnf", "C:/m", "C:/s/db/data", 13306)
        self.assertNotIn("--defaults-file=my.cnf", command)
        self.assertIn("--datadir=C:/s/db/data", command)

    def test_posix_keeps_the_socket(self):
        self.osdeps.WINDOWS = False
        args, lines = self.osdeps.connection("/s/run/mariadb.sock", 13306)
        self.assertEqual(args, ["--protocol=socket", "--socket=/s/run/mariadb.sock"])
        self.assertEqual(lines, ["socket=/s/run/mariadb.sock"])
        self.assertEqual(self.osdeps.program_names(("mariadbd",)), ("mariadbd",))
        self.assertIn("--skip-test-db", self.osdeps.install_command("i", "c", "b", "d", 1))

    def test_windows_gives_root_on_127_0_0_1_the_same_password(self):
        from m2native_stack.database import root_password_sql
        self.osdeps.WINDOWS = True
        sql = root_password_sql("pw")
        self.assertIn("ALTER USER 'root'@'localhost' IDENTIFIED BY 'pw';", sql)
        self.assertIn("CREATE USER IF NOT EXISTS 'root'@'127.0.0.1' IDENTIFIED BY 'pw';", sql)
        self.assertIn("GRANT ALL PRIVILEGES ON *.* TO 'root'@'127.0.0.1' WITH GRANT OPTION;", sql)
        self.osdeps.WINDOWS = False
        self.assertNotIn("127.0.0.1", root_password_sql("pw"))

    def test_the_database_is_not_started_as_root_without_an_account(self):
        from m2native_stack import database
        saved = self.osdeps.running_as_root
        try:
            self.osdeps.running_as_root = lambda: True
            with self.assertRaises(DatabaseError) as raised:
                database.check_server_user(["innodb_buffer_pool_size=512M"])
            self.assertIn("normal user", str(raised.exception))
            database.check_server_user(["user=mysql"])
            self.osdeps.running_as_root = lambda: False
            database.check_server_user([])
        finally:
            self.osdeps.running_as_root = saved
        self.osdeps.WINDOWS = True
        self.assertFalse(self.osdeps.running_as_root())

    def test_a_socket_path_too_long_is_refused_before_the_start(self):
        from m2native_stack import database
        self.osdeps.WINDOWS = False
        limit = self.osdeps.socket_path_limit()
        self.assertIn(limit, (103, 107))
        database.check_socket_path("/" + "s" * (limit - 1))
        with self.assertRaises(DatabaseError) as raised:
            database.check_socket_path("/" + "s" * limit)
        self.assertIn("shorter stack.dir", str(raised.exception))
        self.osdeps.WINDOWS = True
        self.assertIsNone(self.osdeps.socket_path_limit())
        database.check_socket_path("C:/" + "s" * 300)

    def test_the_backend_fits_the_system(self):
        from m2native_stack import procs
        expected = procs.WindowsBackend if sys.platform == "win32" else procs.PosixBackend
        self.assertIsInstance(procs.default_backend(), expected)
        self.assertEqual(procs.STOP_EVENT.format(42), "Local\\m2mp-stop-42")	# the name the game cores wait on


class TemplateTests(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        os.makedirs(os.path.join(self.dir, "t"))

    def stack(self, template, extra=""):
        with open(os.path.join(self.dir, "t", "a.in"), "w") as f:
            f.write(template)
        return cfg.load(write_stack(self.dir, f"""
            [stack]
            name = "t"
            [database]
            enabled = true
            port = 15555
            [service.a]
            command = ["x"]
            cwd = "work/a"
            port = 4242
            vars = {{ channel = "3" }}
            [[service.a.template]]
            src = "t/a.in"
            dst = "{extra or 'sub/out.conf'}"
        """))

    def test_rendering(self):
        stack = self.stack("p={{port}} c={{ channel }} h={{db_host}}:{{db_port}} u={{db_user}} d={{data_dir}} n={{name}}\n")
        secrets_dir = os.path.join(stack.root, "secrets")
        os.makedirs(secrets_dir)
        written = render_service(stack, stack.services["a"])
        self.assertEqual(written, [os.path.realpath(os.path.join(self.dir, "work", "a", "sub", "out.conf"))])
        with open(written[0]) as f:
            self.assertEqual(f.read(), f"p=4242 c=3 h=127.0.0.1:15555 u=root d={stack.root} n=a\n")

    def test_password_from_the_secrets_file_with_private_mode(self):
        stack = self.stack("pw={{db_password}}\n")
        os.makedirs(os.path.join(stack.root, "secrets"))
        with open(os.path.join(stack.root, "secrets", "root.cnf"), "w") as f:
            f.write("[client]\nuser=root\npassword=s3cret\n")
        path = render_service(stack, stack.services["a"])[0]
        with open(path) as f:
            self.assertEqual(f.read(), "pw=s3cret\n")
        if os.name != "nt":	# Windows has no POSIX mode bits; the file lies in the user's own folder
            self.assertEqual(stat.S_IMODE(os.stat(path).st_mode), 0o600)

    def test_unknown_placeholder_is_an_error_and_writes_nothing(self):
        stack = self.stack("ok={{port}} bad={{no_such_key}}\n")
        with self.assertRaises(TemplateError) as caught:
            render_service(stack, stack.services["a"])
        self.assertIn("no_such_key", str(caught.exception))
        self.assertFalse(os.path.exists(os.path.join(self.dir, "work", "a", "sub", "out.conf")))

    def test_password_without_database_secret_is_an_error(self):
        stack = self.stack("{{db_password}}")
        with self.assertRaises(TemplateError):
            render_service(stack, stack.services["a"])

    def test_destination_must_stay_in_the_work_folder(self):
        stack = self.stack("x", extra="../../escape.conf")
        with self.assertRaises(TemplateError):
            render_service(stack, stack.services["a"])

    def test_start_reports_the_error(self):
        config = write_stack(self.dir, """
            [service.a]
            command = ["true"]
            [[service.a.template]]
            src = "t/bad.in"
            dst = "o"
        """)
        with open(os.path.join(self.dir, "t", "bad.in"), "w") as f:
            f.write("{{nope}}")
        result = stackctl(config, "start", check=False)
        self.assertEqual(result.returncode, 1)
        self.assertIn("unknown placeholder {{nope}}", result.stderr)

    def test_bad_template_entries(self):
        with self.assertRaises(cfg.ConfigError):
            cfg.load(write_stack(self.dir, '[service.a]\ncommand = ["x"]\n[[service.a.template]]\nsrc = "x"\n'))
        with self.assertRaises(cfg.ConfigError):
            cfg.load(write_stack(self.dir, '[service.a]\ncommand = ["x"]\nvars = { "bad key" = "1" }\n'))


FAKE_CLIENT = """#!/bin/sh
# stands in for the mariadb client: records the arguments and what it reads on stdin
case "$*" in *" -e "*) ;; *) echo "ARGS $*" >> "$FAKE_LOG";; esac
case "$*" in *" -e "*) exit 0;; esac    # the readiness probe
if [ -n "$FAKE_FAIL" ]; then echo "boom" >&2; exit 1; fi
cat >> "$FAKE_LOG"
"""


# The stand-in client is a shell script; on Windows stackctl looks for mariadb.exe and cannot run a script, so the tests
# that need the client run on Linux and macOS only. On Windows, DatabaseTests imports into the real private server.
FAKE_CLIENT_RUNS = sys.platform != "win32"


class DatabaseImportTests(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        base = os.path.join(self.dir, "fake", "bin")
        os.makedirs(base)
        client = os.path.join(base, "mariadb")
        with open(client, "w") as f:
            f.write(FAKE_CLIENT)
        os.chmod(client, 0o755)
        self.log = os.path.join(self.dir, "fake.log")
        self.config = write_stack(self.dir, f"""
            [stack]
            name = "t"
            [database]
            enabled = true
            basedir = {json.dumps(os.path.join(self.dir, 'fake'))}
        """)
        self.sql = os.path.join(self.dir, "sql")
        os.makedirs(self.sql)
        for name, text in (("b.sql", "SELECT 2;\n"), ("a.sql", "SELECT 1;\n"), ("notes.txt", "x")):
            with open(os.path.join(self.sql, name), "w") as f:
                f.write(text)
        with gzip.open(os.path.join(self.sql, "c.sql.gz"), "wb") as f:
            f.write(b"SELECT 3;\n")

    def run_import(self, *args, fail=False):
        env = dict(os.environ, FAKE_LOG=self.log)
        if fail:
            env["FAKE_FAIL"] = "1"
        return subprocess.run([sys.executable, STACKCTL, "-c", self.config, "db", "import", *args],
                              capture_output=True, text=True, env=env, timeout=60)

    def logged(self):
        with open(self.log) as f:
            return f.read()

    @unittest.skipUnless(FAKE_CLIENT_RUNS, "the stand-in client is a shell script")
    def test_folder_is_read_sorted_and_gz_is_unpacked(self):
        result = self.run_import("-d", "account", self.sql)
        self.assertEqual(result.returncode, 0, result.stderr)
        imported = [l for l in result.stdout.splitlines() if l.startswith("imported")]
        self.assertEqual([os.path.basename(l.split()[1]) for l in imported], ["a.sql", "b.sql", "c.sql.gz"])
        log = self.logged()
        self.assertLess(log.index("SELECT 1;"), log.index("SELECT 2;"))
        self.assertIn("SELECT 3;", log)
        self.assertIn("CREATE DATABASE IF NOT EXISTS `account`", log)
        self.assertIn("mariadb.sock account", log)	# the connection, then the default database

    @unittest.skipUnless(FAKE_CLIENT_RUNS, "the stand-in client is a shell script")
    def test_files_keep_the_given_order_and_need_no_database_name(self):
        first = os.path.join(self.sql, "b.sql")
        second = os.path.join(self.sql, "a.sql")
        self.assertEqual(self.run_import(first, second).returncode, 0)
        log = self.logged()
        self.assertLess(log.index("SELECT 2;"), log.index("SELECT 1;"))
        self.assertNotIn("CREATE DATABASE", log)

    def test_bad_arguments_read_nothing(self):
        empty = os.path.join(self.dir, "empty")
        os.makedirs(empty)
        for args in (("-d", "bad name;", self.sql), (os.path.join(self.dir, "missing.sql"),),
                     (self.sql, os.path.join(self.dir, "missing.sql")), (empty,)):
            with self.subTest(args=args):
                result = self.run_import(*args)
                self.assertEqual(result.returncode, 1)
                self.assertTrue(result.stderr.startswith("stackctl:"))
        self.assertFalse(os.path.exists(self.log))

    @unittest.skipUnless(FAKE_CLIENT_RUNS, "the stand-in client is a shell script")
    def test_client_failure_is_reported(self):
        result = self.run_import(os.path.join(self.sql, "a.sql"), fail=True)
        self.assertEqual(result.returncode, 1)
        self.assertIn("a.sql failed: boom", result.stderr)

    @unittest.skipUnless(FAKE_CLIENT_RUNS, "the stand-in client is a shell script")
    def test_sql_reads_stdin_and_names_the_database(self):
        env = dict(os.environ, FAKE_LOG=self.log)
        result = subprocess.run([sys.executable, STACKCTL, "-c", self.config, "db", "sql", "-d", "account"], input="SELECT 5;\n",
                                capture_output=True, text=True, env=env, timeout=60)
        self.assertEqual(result.returncode, 0, result.stderr)
        log = self.logged()
        self.assertIn("-N -B account", log)
        self.assertIn("SELECT 5;", log)
        bad = subprocess.run([sys.executable, STACKCTL, "-c", self.config, "db", "sql", "-d", "bad name"], input="SELECT 1;",
                             capture_output=True, text=True, env=env, timeout=60)
        self.assertEqual(bad.returncode, 1)


def mariadb_available():
    """A server and its install-db script (MySQL 8 has the server but no install-db)."""
    try:
        find_binary(SERVER_NAMES)
        find_binary(INSTALL_NAMES)
        return True
    except DatabaseError:
        return False


@unittest.skipUnless(mariadb_available(), "no MariaDB server with mariadb-install-db on this machine")
class DatabaseTests(unittest.TestCase):
    def test_private_instance_dump_and_import(self):
        d = tempfile.mkdtemp()
        # as root (a container) the account has to be named, see check_server_user
        account = ', "user=root"' if hasattr(os, "geteuid") and os.geteuid() == 0 else ""
        config = write_stack(d, f"""
            [stack]
            name = "dbtest"
            [database]
            enabled = true
            port = 23333
            options = ["innodb_buffer_pool_size=64M", "innodb_log_file_size=16M"{account}]
        """)
        try:
            started = stackctl(config, "start")
            output = started.stdout + started.stderr
            password_file = os.path.join(d, "state", "secrets", "root.cnf")
            if os.name != "nt":	# Windows has no POSIX mode bits; the file lies in the user's own folder
                self.assertEqual(stat.S_IMODE(os.stat(password_file).st_mode), 0o600)
            with open(password_file) as f:
                password = [l.split("=", 1)[1].strip() for l in f if l.startswith("password=")][0]
            self.assertNotIn(password, output)	# never shown
            self.assertIn("answers", stackctl(config, "db", "status").stdout)
            client = find_binary(("mariadb", "mysql"))
            subprocess.run([client, f"--defaults-extra-file={password_file}", "-e",
                            "CREATE DATABASE t1; CREATE TABLE t1.a (id INT); INSERT INTO t1.a VALUES (7)"], check=True)
            dump = os.path.join(d, "all.sql.gz")
            stackctl(config, "db", "dump", dump)
            with gzip.open(dump) as f:
                text = f.read()
            self.assertIn(b"INSERT INTO `a` VALUES", text)
            self.assertIn(b"(7)", text)
            subprocess.run([client, f"--defaults-extra-file={password_file}", "-e", "DROP DATABASE t1"], check=True)
            stackctl(config, "db", "import", dump)
            result = subprocess.run([client, f"--defaults-extra-file={password_file}", "-N", "-e", "SELECT id FROM t1.a"],
                                    capture_output=True, text=True, check=True)
            self.assertEqual(result.stdout.strip(), "7")
        finally:
            stackctl(config, "stop", check=False)


if __name__ == "__main__":
    unittest.main()
