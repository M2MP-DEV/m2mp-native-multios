# SPDX-License-Identifier: MIT
"""A private MariaDB of the stack: its folders, configuration, first start, password, dump and import.

The instance listens on 127.0.0.1 and (not on Windows) a socket in the instance folder only. The root password is made
at the first start, kept in secrets/root.cnf (mode 600) and never printed or put on a command line.
"""
import gzip
import os
import re
import secrets
import shutil
import subprocess
import sys

from . import osdeps
from .config import Service
from .procs import wait_until

SERVER_NAMES = ("mariadbd", "mysqld")
INSTALL_NAMES = ("mariadb-install-db", "mysql_install_db")
CLIENT_NAMES = ("mariadb", "mysql")
DUMP_NAMES = ("mariadb-dump", "mysqldump")


class DatabaseError(Exception):
    pass


def _search_dirs(basedir):
    dirs = []
    for base in (basedir, os.environ.get("M2NATIVE_MARIADB_BASEDIR", "")):
        if base:
            dirs += [os.path.join(base, "bin"), os.path.join(base, "scripts"), os.path.join(base, "sbin")]
    dirs += [d for d in os.environ.get("PATH", "").split(os.pathsep) if d]
    return dirs


def find_binary(names, basedir=""):
    for directory in _search_dirs(basedir):
        for name in osdeps.program_names(names):
            path = os.path.join(directory, name)
            if os.path.isfile(path) and os.access(path, os.X_OK):
                return path
    raise DatabaseError(f"cannot find {' or '.join(names)}; set database.basedir or M2NATIVE_MARIADB_BASEDIR")


def check_server_user(options):
    """MariaDB refuses to start as root unless its configuration names the account to run under; say so before the
    start instead of waiting for a database that never comes up."""
    if osdeps.running_as_root() and not any(re.match(r"\s*user\s*=", o) for o in options):
        raise DatabaseError("MariaDB does not start as root: run stackctl as a normal user, or name the account in "
                            "database.options, for example \"user=mysql\"")


def check_socket_path(socket):
    """MariaDB stops at once when its socket path is longer than the system allows, and the start only times out;
    say so before the start."""
    limit = osdeps.socket_path_limit()
    length = len(os.fsencode(socket))
    if limit and length > limit:
        raise DatabaseError(f"the database socket {socket} is {length} bytes long, but this system takes at most "
                            f"{limit}: use a shorter stack.dir (or move the stack file to a shorter path)")


class Database:
    def __init__(self, stack):
        self.stack = stack
        self.settings = stack.database
        self.data = stack.path("db", "data")
        self.config = stack.path("db", "my.cnf")
        self.socket = stack.path("run", "mariadb.sock")
        self.password_file = stack.path("secrets", "root.cnf")

    # -- configuration -------------------------------------------------------------------------------------------
    def server_path(self):
        return find_binary(SERVER_NAMES, self.settings.basedir)

    def basedir(self):
        if self.settings.basedir:
            return os.path.abspath(self.settings.basedir)
        return os.path.dirname(os.path.dirname(os.path.realpath(self.server_path())))

    def write_config(self):
        check_server_user(self.settings.options)
        check_socket_path(self.socket)
        os.makedirs(os.path.dirname(self.config), exist_ok=True)
        os.makedirs(os.path.dirname(self.socket), exist_ok=True)
        p = osdeps.config_path
        lines = ["[mysqld]", f"basedir={p(self.basedir())}", f"datadir={p(self.data)}", f"port={self.settings.port}",
                 "bind-address=127.0.0.1", f"socket={p(self.socket)}",
                 f"pid-file={p(self.stack.path('run', 'mariadbd.pid'))}", "skip-name-resolve",
                 "character-set-server=utf8mb4", "collation-server=utf8mb4_general_ci"]
        lines += self.settings.options
        with open(self.config, "w") as f:
            f.write("\n".join(lines) + "\n")

    def service(self):
        """The database as a service of the stack: the same runner, log and stop rules as the others."""
        return Service(name="db", command=[self.server_path(), f"--defaults-file={self.config}"], cwd=self.stack.root,
                       restart="never", stop_timeout=60)

    # -- clients -------------------------------------------------------------------------------------------------
    def _connection(self):
        return osdeps.connection(self.socket, self.settings.port)

    def _client_args(self, program):
        """The client as root on the private instance; the password comes from the secrets file only."""
        args = [program]
        if os.path.exists(self.password_file):
            args.append(f"--defaults-extra-file={self.password_file}")
        else:
            args.append("--user=root")
        return args + self._connection()[0]

    def is_ready(self):
        try:
            client = find_binary(CLIENT_NAMES, self.settings.basedir)
        except DatabaseError:
            return False
        result = subprocess.run(self._client_args(client) + ["--connect-timeout=2", "-e", "SELECT 1"],
                                stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        return result.returncode == 0

    def wait_ready(self, seconds=60):
        return wait_until(self.is_ready, seconds, step=0.5)

    def initialised(self):
        return os.path.isdir(os.path.join(self.data, "mysql"))

    # -- first start ---------------------------------------------------------------------------------------------
    def install(self, log):
        """Creates the data folder; the root account has no password until set_password(). The configuration is
        written (and checked) also when a first start stopped after the data folder was made."""
        self.write_config()
        if self.initialised():
            return False
        os.makedirs(self.data, exist_ok=True)
        installer = find_binary(INSTALL_NAMES, self.settings.basedir)
        command = osdeps.install_command(installer, self.config, self.basedir(), self.data, self.settings.port)
        result = subprocess.run(command, cwd=self.stack.root, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        log.write(result.stdout)
        if result.returncode != 0:
            shutil.rmtree(self.data, ignore_errors=True)
            raise DatabaseError(f"{os.path.basename(installer)} failed (see the log of the database)")
        return True

    def set_password(self):
        """Gives root a new password, kept in the secrets file; the password goes through stdin only."""
        password = secrets.token_urlsafe(24)
        client = find_binary(CLIENT_NAMES, self.settings.basedir)
        statement = root_password_sql(password)
        result = subprocess.run([client, "--user=root"] + self._connection()[0], input=statement.encode(),
                                stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        if result.returncode != 0:
            raise DatabaseError("cannot set the root password: " + result.stderr.decode("utf-8", "replace").strip())
        os.makedirs(os.path.dirname(self.password_file), exist_ok=True)
        lines = ["[client]", "user=root", f"password={password}"] + self._connection()[1]
        osdeps.write_private(self.password_file, "\n".join(lines) + "\n")

    # -- dump and import -----------------------------------------------------------------------------------------
    def dump(self, target):
        dumper = find_binary(DUMP_NAMES, self.settings.basedir)
        command = [dumper, f"--defaults-extra-file={self.password_file}", "--all-databases", "--single-transaction",
                   "--routines", "--events"] + self._connection()[0]
        process = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        opener = gzip.open if target.endswith(".gz") else open
        with opener(target, "wb") as out:
            for chunk in iter(lambda: process.stdout.read(1 << 20), b""):
                out.write(chunk)
        error = process.stderr.read().decode("utf-8", "replace").strip()
        if process.wait() != 0:
            os.remove(target)
            raise DatabaseError("the dump failed: " + error)

    def create_database(self, name):
        client = find_binary(CLIENT_NAMES, self.settings.basedir)
        statement = f"CREATE DATABASE IF NOT EXISTS `{name}` CHARACTER SET utf8mb4 COLLATE utf8mb4_general_ci;\n"
        result = subprocess.run(self._client_args(client), input=statement.encode(),
                                stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        if result.returncode != 0:
            raise DatabaseError(f"cannot create database {name}: " + result.stderr.decode("utf-8", "replace").strip())

    def load(self, source, database=None):
        """Feeds one SQL file (.sql or .sql.gz) to the client; with `database` it is the default database."""
        client = find_binary(CLIENT_NAMES, self.settings.basedir)
        opener = gzip.open if source.endswith(".gz") else open
        extra = [database] if database else []
        process = subprocess.Popen(self._client_args(client) + extra, stdin=subprocess.PIPE,
                                   stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        with opener(source, "rb") as src:
            try:
                for chunk in iter(lambda: src.read(1 << 20), b""):
                    process.stdin.write(chunk)
            except BrokenPipeError:
                pass
        try:
            process.stdin.close()
        except BrokenPipeError:	# the client ended early; its error message follows
            pass
        error = process.stderr.read().decode("utf-8", "replace").strip()
        if process.wait() != 0:
            raise DatabaseError(f"the import of {source} failed: " + error)

    def query(self, statements, database=None):
        """Runs SQL read from `statements` (bytes) and returns the result rows as tab separated text (bytes), without
        column names. The SQL travels through the client's stdin only."""
        client = find_binary(CLIENT_NAMES, self.settings.basedir)
        extra = [database] if database else []
        result = subprocess.run(self._client_args(client) + ["-N", "-B"] + extra, input=statements,
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        if result.returncode != 0:
            raise DatabaseError("the statements failed: " + result.stderr.decode("utf-8", "replace").strip())
        return result.stdout

    def shell(self):
        client = find_binary(CLIENT_NAMES, self.settings.basedir)
        return subprocess.call(self._client_args(client))


def root_password_sql(password):
    """root on localhost and, where the clients come over TCP (Windows), on 127.0.0.1 too, all with one password."""
    lines = [f"ALTER USER 'root'@'localhost' IDENTIFIED BY '{password}';"]
    for host in osdeps.extra_root_hosts():
        lines += [f"CREATE USER IF NOT EXISTS 'root'@'{host}' IDENTIFIED BY '{password}';",
                  f"ALTER USER 'root'@'{host}' IDENTIFIED BY '{password}';",
                  f"GRANT ALL PRIVILEGES ON *.* TO 'root'@'{host}' WITH GRANT OPTION;"]
    return "\n".join(lines + ["FLUSH PRIVILEGES;"]) + "\n"


DATABASE_NAME = re.compile(r"^[A-Za-z0-9_]{1,64}$")


def collect_sql(paths):
    """The SQL files behind the arguments: a file stands for itself, a folder for its .sql and .sql.gz files sorted by name."""
    files = []
    for path in paths:
        if os.path.isdir(path):
            found = sorted(n for n in os.listdir(path) if n.endswith((".sql", ".sql.gz")))
            if not found:
                raise DatabaseError(f"{path} holds no .sql or .sql.gz file")
            files += [os.path.join(path, n) for n in found]
        elif os.path.isfile(path):
            files.append(path)
        else:
            raise DatabaseError(f"{path} does not exist")
    return files
