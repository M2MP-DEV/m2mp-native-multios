# SPDX-License-Identifier: MIT
"""The command line of stackctl."""
import argparse
import json
import os
import sys

from . import __version__
from . import config as cfg
from . import control, runner
from .database import DATABASE_NAME, DatabaseError, collect_sql
from .templates import TemplateError
from .procs import default_backend

DEFAULT_CONFIG = "stack.toml"


def _parser():
    parser = argparse.ArgumentParser(prog="stackctl", description="Runs a game server stack: a private MariaDB and services.")
    parser.add_argument("-c", "--config", default=os.environ.get("M2NATIVE_STACK", DEFAULT_CONFIG),
                        help="the stack file (default: $M2NATIVE_STACK or ./stack.toml)")
    parser.add_argument("--version", action="version", version=f"stackctl {__version__}")
    sub = parser.add_subparsers(dest="command", required=True)
    for name, text in (("start", "start the database and the services"), ("stop", "stop them, in the reverse order"),
                       ("restart", "stop, then start")):
        p = sub.add_parser(name, help=text)
        p.add_argument("services", nargs="*", help="only these (default: all)")
    p = sub.add_parser("status", help="which services run")
    p.add_argument("--json", action="store_true", help="one JSON object for programs (stack, file, services with log)")
    p = sub.add_parser("logs", help="show the log of a service")
    p.add_argument("service")
    p.add_argument("-n", "--lines", type=int, default=50)
    p.add_argument("-f", "--follow", action="store_true")
    db = sub.add_parser("db", help="the database").add_subparsers(dest="db_command", required=True)
    db.add_parser("init", help="create the database and its password (also done by the first start)")
    db.add_parser("start", help="start only the database")
    db.add_parser("stop", help="stop only the database")
    db.add_parser("status", help="is the database answering")
    p = db.add_parser("dump", help="write all databases to a file (.sql or .sql.gz)")
    p.add_argument("file")
    p = db.add_parser("import", help="read SQL files (.sql or .sql.gz) or folders of them, in the order given")
    p.add_argument("files", nargs="+", metavar="file", help="a file, or a folder (its files are read sorted by name)")
    p.add_argument("-d", "--database", help="default database for the files; made when missing")
    p = db.add_parser("sql", help="run SQL read from stdin, print the rows tab separated (no password on a command line)")
    p.add_argument("-d", "--database", help="default database for the statements")
    db.add_parser("shell", help="open the mariadb client as root")
    # the runner of one service, started by stackctl itself
    p = sub.add_parser("_run", help=argparse.SUPPRESS)
    p.add_argument("--name", required=True)
    p.add_argument("--log", required=True)
    p.add_argument("--pid", required=True)
    p.add_argument("--restart", default="never")
    p.add_argument("--max-mb", type=int, default=50)
    p.add_argument("--keep", type=int, default=4)
    p.add_argument("--stop-wait", type=int, default=30)
    p.add_argument("--cwd", default=".")
    p.add_argument("cmd", nargs=argparse.REMAINDER)
    return parser


def main(argv=None, entry_script=None):
    args = _parser().parse_args(argv)
    backend = default_backend()
    if args.command == "_run":
        command = args.cmd[1:] if args.cmd and args.cmd[0] == "--" else args.cmd
        cwd = args.cwd if os.path.isdir(args.cwd) else None
        return runner.run(backend, args.name, command, cwd, dict(os.environ), args.log, args.pid, args.restart,
                          args.max_mb, args.keep, args.stop_wait)
    try:
        stack = cfg.load(args.config)
        entry = entry_script or os.path.abspath(sys.argv[0])
        controller = control.Controller(stack, backend, entry)
        if args.command == "start":
            controller.start(args.services)
        elif args.command == "stop":
            controller.stop(args.services)
        elif args.command == "restart":
            controller.stop(args.services)
            controller.start(args.services)
        elif args.command == "status":
            rows = controller.status()
            if args.json:
                print(json.dumps({"stack": stack.name, "config": os.path.abspath(args.config), "services": [
                    {"name": name, "state": state, "runner": pid or 0, "process": child or 0,
                     "log": controller.log_file(name)} for name, state, pid, child in rows]}))
            else:
                print(f"{'service':<16}{'state':<10}{'runner':>8}{'process':>9}")
                for name, state, pid, child in rows:
                    print(f"{name:<16}{state:<10}{pid or '-':>8}{child or '-':>9}")
            return 0 if all(state == "running" for _, state, _, _ in rows) else 3
        elif args.command == "logs":
            controller.logs(args.service, args.lines, args.follow)
        elif args.command == "db":
            return _db(controller, args)
    except (cfg.ConfigError, control.ControlError, DatabaseError, TemplateError) as error:
        print(f"stackctl: {error}", file=sys.stderr)
        return 1
    return 0


def _db(controller, args):
    database = controller.database
    if not controller.stack.database.enabled:
        raise control.ControlError("the database is not enabled in the stack file ([database] enabled = true)")
    command = args.db_command
    if command in ("init", "start"):
        controller.start([cfg.DB])
    elif command == "stop":
        controller.stop([cfg.DB])
    elif command == "status":
        ready = database.is_ready()
        print("the database answers" if ready else "the database does not answer")
        return 0 if ready else 3
    elif command == "dump":
        _require_database(controller)
        database.dump(args.file)
        print(f"written {args.file}")
    elif command == "import":
        if args.database and not DATABASE_NAME.match(args.database):
            raise DatabaseError("the database name may hold letters, digits and _ only (up to 64)")
        files = collect_sql(args.files)    # checks every argument before anything is read
        _require_database(controller)
        if args.database:
            database.create_database(args.database)
        for path in files:
            database.load(path, args.database)
            print(f"imported {path}")
    elif command == "sql":
        if args.database and not DATABASE_NAME.match(args.database):
            raise DatabaseError("the database name may hold letters, digits and _ only (up to 64)")
        _require_database(controller)
        sys.stdout.buffer.write(database.query(sys.stdin.buffer.read(), args.database))
        sys.stdout.buffer.flush()
    elif command == "shell":
        _require_database(controller)
        return database.shell()
    return 0


def _require_database(controller):
    if not controller.database.is_ready():
        raise control.ControlError("the database is not running (stackctl db start)")
