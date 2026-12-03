<!-- SPDX-License-Identifier: MIT -->
# Set up the server side on macOS, Linux and Windows

From a fresh machine to a built and tested server core and a running `stackctl` stack with a private database. The
stack here is `examples/stack-demo` (two small services and MariaDB), so no game files are needed. For your own server
source continue with `integrate-server.md`; when something fails, see `troubleshooting.md`.

| System | State |
|---|---|
| macOS 14 or later (arm64, x86_64) | followed in a clean clone with an empty home folder (macOS 27 arm64) |
| Ubuntu 24.04, Debian 13 | followed as a normal user in a fresh Ubuntu 24.04 container (arm64); the CI runs it on x64 and arm64 |
| Windows 10 and 11 (x64) | the server core: built and tested by the CI (MSVC x64 and x86); `stackctl` and the demo: run by the CI job `stack-windows`, not verified on a desktop yet |

Everything runs as your normal user. Nothing is installed as a system service, and the database stays in the stack's
folder.

## 1. Tools

**macOS** (with Homebrew):

    xcode-select --install
    brew install python cmake mariadb

Homebrew's MariaDB is used only for its programs. Do not start it with `brew services`; `stackctl` runs a private
instance with its own data folder and port.

**Ubuntu and Debian:**

    sudo apt-get install python3 cmake g++ make git mariadb-server

The package starts the system's own MariaDB on port 3306. The stack uses its own instance on another port, so both can
run side by side; `sudo systemctl disable --now mariadb` stops the system one when you do not need it.

**Windows:**

- Python 3.12 or later from python.org (tick "Add python.exe to PATH"; 3.11 is enough for `stackctl` alone).
- CMake 3.20 or later and the Visual Studio Build Tools with "Desktop development with C++".
- Git for Windows.
- MariaDB as ZIP archive (`mariadb-<version>-winx64.zip` from mariadb.org, 11.8 is what the CI uses), unpacked to a
  folder of your choice. No installer and no Windows service are needed.

`stackctl` needs Python 3.11 or later on every system; the tests need 3.12 or later and run in the CI on 3.12, 3.13
and 3.14.

## 2. Get the repository and run the tests

    git clone https://github.com/M2MP-DEV/m2mp-native-multios.git
    cd m2mp-native-multios

macOS and Linux:

    tests/run_all.sh

This runs the Python tests and builds the server core with its self test; the database tests run when MariaDB is found
on the `PATH` (Linux: `/usr/sbin` must be on it) or in `M2NATIVE_MARIADB_BASEDIR`.

Windows (Developer PowerShell, x64 or x86 for `-A`):

    cmake -S server-native/core -B build/core -A x64
    cmake --build build/core --config Release
    build\core\Release\m2native_selftest.exe
    $env:M2NATIVE_MARIADB_BASEDIR = "<folder of the extracted mariadb-11.8.10-winx64 ZIP>"
    python -m unittest discover -s tests/python -p test_stackctl.py

**Check.** `run_all.sh` exits 0: the unit tests end with `OK` and `ctest` reports `100% tests passed` for both builds of
the core. On Windows the self test prints `m2native_selftest ok (api <n>)` and the unit tests end with `OK`.

## 3. Run the demo stack

The quickest way is the end-to-end test. It copies the demo to a temporary folder with free ports, starts it, sends a
line through the echo service, runs a query in the private database and stops everything:

    python3 tests/stack_demo.py --require-db       # Windows: python tests\stack_demo.py --require-db

To run it by hand, copy `examples/stack-demo` somewhere and set `enabled = true` under `[database]` in its
`stack.toml`. On Windows also replace `"python3"` with `"python"` in the two `command` lines, and set
`basedir = "C:/path/to/mariadb-11.8.10-winx64"` under `[database]` (or `M2NATIVE_MARIADB_BASEDIR`). Then:

    S=<repository>/server-native/stack/stackctl     # Windows: python <repository>\server-native\stack\stackctl
    $S -c stack.toml db init
    $S -c stack.toml start
    $S -c stack.toml status
    echo "SELECT VERSION();" | $S -c stack.toml db sql
    $S -c stack.toml logs echo -n 20
    $S -c stack.toml stop

**Check.** `status` shows `db`, `echo` and `clock` as running and exits 0; after `stop` it shows them as stopped and
exits 3. The database, its root password (`secrets/root.cnf`, readable only by you) and the logs are in the `state`
folder next to `stack.toml`.

On macOS, `apps/macos/` builds Stack Control, a small app that does the same with buttons (`apps/macos/README.md`).

## 4. Your own server

`integrate-server.md` takes a server source of the classic engine family through the server core (event loop,
semaphore, signals, MD5), the build and a `stack.toml` for its `db`, `auth` and `game` processes. `reference/2.2.16/`
is a worked example of those edits.
