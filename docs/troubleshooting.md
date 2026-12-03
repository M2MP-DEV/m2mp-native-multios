<!-- SPDX-License-Identifier: MIT -->
# Troubleshooting

Messages and what to do, for the server side. Problems while adapting a server source are listed at the end of
`integrate-server.md`; the client side is covered in `integrate-client.md`.

First look in the logs: `stackctl -c stack.toml logs <service> -n 100` shows a service's log, and the database writes
its own to `logs/db.log` in the stack folder (`stack.dir`). The lines the runner adds carry the time (UTC) and
`[stackctl]` (`starting`, `ended with code`, `starting ... again in 15 s`).

## stackctl and the configuration

| Message | Cause | What to do |
|---|---|---|
| `stackctl: cannot read stack.toml` or `... is not valid TOML` | Wrong path or a syntax error | `-c` takes the path of the file; the TOML message names the line. |
| `unknown service: <name>` | The name is not a `[service.<name>]` in the file | `stackctl -c stack.toml status` lists the names. |
| `service.<name> depends on the database, which is not enabled` | `depends_on = ["db"]` without a database | Set `enabled = true` under `[database]`, or drop the dependency. |
| `the dependencies of <name> form a cycle` | Two services wait for each other | Remove one direction of `depends_on`. |
| `<file>: unknown placeholder {{key}}` | A template names a key that does not exist | The keys are listed in `server-native/stack/README.md`; your own go into the service's `vars`. Nothing is written until all are known. |
| `{{db_password}} needs the private database` | The template uses the password, but the database is off or was never started | Enable the database and run `db init` (or `start`) once. |
| `<name> needs <dep>, which is not running` | A single service was started without what it depends on | Start the dependency first, or run `start` without names. |
| `<name> did not start; see <log>` | The command ended at once | The log names the reason; often a wrong `cwd` or a program that is not executable. |
| `<name> could not be started: ...` in the log | The program does not exist, or (Windows) no job object could be created for it | Check the `command` path; on Windows see below. |
| `<name> did not end within <n> s after the request: killing it` | The service ignores the stop request | Raise `stop_timeout` for slow shutdowns (game cores save their state), or make the service end on SIGTERM (Windows: on its stop event or Ctrl+Break). |

## The private database

| Message | Cause | What to do |
|---|---|---|
| `cannot find mariadbd or mysqld; set database.basedir or M2NATIVE_MARIADB_BASEDIR` | No MariaDB server program found | Install MariaDB (see `server-setup.md`) or point `basedir` at an unpacked MariaDB folder. On Linux the server is in `/usr/sbin`, which must be on the `PATH`. |
| `MariaDB does not start as root` | stackctl runs as root | Run it as a normal user, or name the account in `database.options`, for example `"user=mysql"`. |
| `mariadb-install-db failed (see the log of the database)` | The first start failed | `logs/db.log`; a data folder left from an older MariaDB version or a full disk are the usual causes. |
| `the database socket <path> is <n> bytes long, but this system takes at most <limit>` | The stack folder is too deep: macOS takes socket paths up to 103 bytes, Linux up to 107 | Use a shorter `stack.dir`, or keep the stack file in a shorter path. (Before 0.2.1 MariaDB stopped with `The socket file path is too long` in `logs/db.log` and stackctl only reported that the database did not become ready.) |
| `the database did not become ready; see <log>` | MariaDB did not answer in time | The log usually says why: the port is taken (`Address already in use`), or the data folder belongs to another user. |
| The port is taken | Another MariaDB (the system's own, or another stack) listens there | Choose another `port` under `[database]`; each stack needs its own. |
| `cannot set the root password: ...` | A data folder from an earlier attempt with another password | Keep the old `secrets/root.cnf` with that data folder, or start over with a new `stack.dir`. |
| `the import of <file> failed: ...` | An SQL error in the file | The message carries MariaDB's text and line. Files run in the order given, folders sorted by name. |

Data, logs and the root password (`secrets/root.cnf`, mode 600) live in the stack folder. Removing that folder removes
the database; `db dump` first if you need it.

## macOS

- **Homebrew's MariaDB starts on its own.** If `brew services list` shows `mariadb` as started, it takes port 3306 and
  uses Homebrew's data folder. That does not disturb a stack on another port; `brew services stop mariadb` ends it.
- **Stack Control does not find Python.** The app looks in the Homebrew and python.org folders first and uses
  `/usr/bin/python3` last, which may be too old. Install Python 3.11 or later with Homebrew or from python.org.
- **The app is blocked on first open.** A locally built app is signed for this Mac only; open it once with right click
  and Open.

## Linux

- **`mariadbd` is not found as a normal user.** It is in `/usr/sbin`. Add it to the `PATH` or set
  `M2NATIVE_MARIADB_BASEDIR=/usr` (stackctl also looks in `<basedir>/sbin`).
- **Permission denied in `logs/db.log` although the folder is yours.** A security module may confine `mariadbd` to
  its standard folders. `sudo dmesg | grep -i -e apparmor -e avc` shows such denials; allow the stack folder in the
  profile, or put the stack where the profile allows it.

## Windows

- **`python3` is not found, or the Microsoft Store opens.** The python.org installer provides `python` and `py`, not
  `python3`. Use `python` in the `command` lines of your `stack.toml` (the demo test does this itself).
- **No socket.** The services reach the database over TCP on 127.0.0.1 and the stack's port; configuration that names a
  socket file does not work there.
- **A service is ended hard instead of stopping.** stackctl asks it to end through its stop event
  (`Local\m2mp-stop-<process id>`) and, when the service has none, with Ctrl+Break. A program that ignores both ends
  only when `stop_timeout` is over.
- **`started inside a job that allows no breakaway`.** stackctl was started from a tool that keeps its children in a
  job (some terminals and CI runners). The services then end together with that tool. Start stackctl from a normal
  console to keep them running.
- **`no job object for <program>` or `could not be resumed`.** Windows refused to create or use the job object that
  holds the service and everything it starts; the service is not run then. The number in brackets is the Windows error
  code.
- **The private MariaDB.** Use the ZIP archive, not the installer, and point `database.basedir` at the unpacked folder.
  The secrets file relies on the access list of your user folder, so keep the stack inside it.

## Building the server core

| Message | Cause | What to do |
|---|---|---|
| `cmake not found: skipping the server core tests` | CMake is missing | Install CMake 3.20 or later; the Python tests have run already. |
| `CMake 3.20 or higher is required` | An older CMake | Install a newer one (Homebrew, the CMake site, or `pip install cmake`). |
| `m2native_selftest: <n> failure(s)` | A check of the core failed on this system | The `FAIL` lines above it name the file and the check; please report them with the system and compiler. |
