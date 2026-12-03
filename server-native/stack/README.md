<!-- SPDX-License-Identifier: MIT -->
# stackctl

Runs a game server stack as plain processes of one user: a private MariaDB and the services listed in `stack.toml`
(see `stack.example.toml`). Python 3.11 or newer, standard library only; macOS, Linux and Windows.

    stackctl -c stack.toml start [service...]     # the database first, then the services after what they need
    stackctl -c stack.toml stop [service...]      # in the reverse order; SIGKILL after stop_timeout
    stackctl -c stack.toml status                 # exit code 3 when something is stopped
    stackctl -c stack.toml status --json          # the same as one JSON object (used by apps/macos)
    stackctl -c stack.toml logs game1 -n 100 -f
    stackctl -c stack.toml db init|dump|shell|status
    stackctl -c stack.toml db sql [-d NAME] < statements.sql      # rows on stdout, tab separated
    stackctl -c stack.toml db import [-d NAME] <file|folder>...   # any SQL files, folders sorted by name

Each service runs under its own runner, which keeps the log (rotated at `logs.max_mb`, `logs.keep` files), applies the
restart policy (`never`, `on-failure`, `always`) and ends the command on request. State, logs and the database are in
the instance folder (`stack.dir`). `m2native_stack/procs.py` is the only place that knows about signals and
process groups, `m2native_stack/osdeps.py` the only one that knows the other differences (program names, how the
clients reach the database, its first start).

**Windows.** There are no signals for other processes. A service is asked to end through its named event
`Local\m2mp-stop-<process id>` (the game cores and the runners wait on it), else through Ctrl+Break (MariaDB); the
runner keeps the command and all it starts in a job object, so killing the runner ends them all. Take MariaDB from its
ZIP archive and point `database.basedir` at the unpacked folder; the clients reach it over TCP on 127.0.0.1 and the
stack's port, since there is no socket. The secrets file relies on the access list of the user's folder.

## Your own source

stackctl assumes nothing about the game server it runs: no engine, no file names, no configuration keys.
`stack.example.toml` is a neutral starting point (auth, database, game channel as generic services).

**Config templates.** A service lists template files; stackctl renders them into its work folder (`cwd`) before every
start, after the database is up:

    [service.game1]
    command = ["./game"]
    cwd = "server/game1"
    port = 13000
    vars = { channel = "1" }

    [[service.game1.template]]
    src = "templates/server.conf.in"     # relative to the stack file
    dst = "server.conf"                  # relative to cwd; must stay inside it

A placeholder is `{{key}}`. Available keys: `name`, `work_dir`, `data_dir` (the instance folder), `db_host`,
`db_port`, `db_user`, `db_password` (the private database; the file is then written with mode 600), `port` (when set)
and every key of the service's `vars` table. An unknown key stops the start with a message naming the template and
the key; no file is written then. Write the template in whatever format your server reads; stackctl does not parse it.

**Database import.** `db init` creates the private MariaDB. `db import` feeds SQL files to it: files in the order
given, a folder as its `.sql` and `.sql.gz` files sorted by name. `-d NAME` makes the database when missing and uses it
as the default for files without their own `USE`. Every argument is checked before the first file is read.

Tests: `tests/run_all.sh` (the database test runs where a MariaDB is installed). Demo: `examples/stack-demo/`.
