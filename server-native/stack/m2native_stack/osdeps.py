# SPDX-License-Identifier: MIT
"""What differs between the operating systems outside the processes (procs.py): program names, how the clients
reach the private database, its first start and private files. Nothing else in stackctl asks which system it runs on.

POSIX: the database is reached through its socket in the instance folder. Windows: MariaDB has no such socket, so
the clients use TCP on 127.0.0.1 and the port of the stack; the installer there takes other options.
"""
import os
import sys

WINDOWS = sys.platform == "win32"


def program_names(names):
    """The file names a program may have: mariadbd, and mariadbd.exe on Windows."""
    return tuple(n + ".exe" for n in names) if WINDOWS else tuple(names)


def config_path(path):
    """A path as MariaDB reads it from an option file (a backslash there starts an escape)."""
    return path.replace("\\", "/") if WINDOWS else path


def connection(socket, port):
    """Client options that reach the private instance, for a command line and for the secrets file."""
    if WINDOWS:
        return ["--protocol=tcp", "--host=127.0.0.1", f"--port={port}"], ["protocol=tcp", "host=127.0.0.1", f"port={port}"]
    return ["--protocol=socket", f"--socket={socket}"], [f"socket={socket}"]


def socket_path_limit():
    """The longest socket path the system takes (sun_path less its closing NUL: 104 bytes on macOS and the BSDs, 108 on
    Linux); None on Windows, where the database has no socket."""
    if WINDOWS:
        return None
    return 107 if sys.platform.startswith("linux") else 103


def extra_root_hosts():
    """Hosts root logs in from besides localhost. Windows clients come over TCP from 127.0.0.1, which with
    skip-name-resolve is its own account."""
    return ["127.0.0.1"] if WINDOWS else []


def running_as_root():
    """True for the superuser on POSIX, under which MariaDB only starts when its configuration names an account."""
    return not WINDOWS and os.geteuid() == 0


def install_command(installer, config, basedir, data, port):
    """The first start of the data folder; root has no password afterwards (set_password gives it one)."""
    if WINDOWS:
        # mariadb-install-db.exe knows neither --defaults-file nor --basedir; our my.cnf is passed at every start
        return [installer, f"--datadir={data}", f"--port={port}", "--silent"]
    return [installer, f"--defaults-file={config}", f"--basedir={basedir}", f"--datadir={data}",
            "--auth-root-authentication-method=normal", "--skip-test-db"]


def write_private(path, text):
    """A file only this user may read: mode 600 on POSIX. On Windows a file in the user's own folder inherits its
    access list, which already keeps other users out."""
    descriptor = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(descriptor, "w") as f:
        f.write(text)
    if not WINDOWS:
        os.chmod(path, 0o600)
