# SPDX-License-Identifier: MIT
"""Reads stack.toml and orders the services.

    [stack]
    name = "demo"
    dir = "state"                      # instance folder, relative to this file; holds run/, logs/, db/, secrets/

    [logs]
    max_mb = 50                        # a log is rotated at this size
    keep = 4                           # rotated files kept: <name>.log.1 ... .log.4

    [database]                         # optional: a private MariaDB for the stack
    enabled = true
    port = 13306                       # 127.0.0.1 only
    basedir = ""                       # folder with bin/mariadbd; empty: look in PATH and in M2NATIVE_MARIADB_BASEDIR
    options = ["innodb_buffer_pool_size=512M"]

    [service.game]
    command = ["./game"]
    cwd = "game"                       # relative to this file
    env = { TZ = "UTC" }
    depends_on = ["db"]                # "db" is the database
    restart = "never"                  # or "on-failure", "always"
    stop_timeout = 30                  # seconds between SIGTERM and SIGKILL
    port = 12345                       # optional, available to templates as {{port}}
    vars = { channel = "1" }           # optional free keys, available to templates as {{channel}}

    [[service.game.template]]          # rendered into cwd before every start of the service
    src = "templates/game.conf.in"     # relative to this file
    dst = "CONFIG"                     # relative to cwd of the service
"""
import os
import re
import tomllib
from dataclasses import dataclass, field

RESTART_MODES = ("never", "on-failure", "always")
DB = "db"
_KEY = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")


class ConfigError(Exception):
    pass


@dataclass
class Service:
    name: str
    command: list
    cwd: str
    env: dict = field(default_factory=dict)
    depends_on: list = field(default_factory=list)
    restart: str = "never"
    stop_timeout: int = 30
    port: int = 0                                   # 0: not set
    vars: dict = field(default_factory=dict)        # free keys for templates
    templates: list = field(default_factory=list)   # (absolute source, destination relative to cwd)


@dataclass
class Database:
    enabled: bool = False
    port: int = 13306
    basedir: str = ""
    options: list = field(default_factory=list)


@dataclass
class Stack:
    name: str
    root: str            # the instance folder
    config_dir: str      # the folder of stack.toml
    log_max_mb: int
    log_keep: int
    database: Database
    services: dict       # name -> Service, in the order of the file

    def path(self, *parts):
        return os.path.join(self.root, *parts)


def _expand(base, value):
    value = os.path.expanduser(os.path.expandvars(value))
    return value if os.path.isabs(value) else os.path.normpath(os.path.join(base, value))


def load(path):
    path = os.path.abspath(path)
    base = os.path.dirname(path)
    try:
        with open(path, "rb") as f:
            raw = tomllib.load(f)
    except OSError as e:
        raise ConfigError(f"cannot read {path}: {e}")
    except tomllib.TOMLDecodeError as e:
        raise ConfigError(f"{path} is not valid TOML: {e}")

    stack = raw.get("stack", {})
    name = str(stack.get("name", "stack"))
    if not name.replace("-", "").replace("_", "").isalnum():
        raise ConfigError("stack.name may hold letters, digits, - and _ only")
    root = _expand(base, str(stack.get("dir", "state")))

    logs = raw.get("logs", {})
    log_max = int(logs.get("max_mb", 50))
    log_keep = int(logs.get("keep", 4))
    if log_max < 0 or log_keep < 0:
        raise ConfigError("logs.max_mb and logs.keep must not be negative")

    db_raw = raw.get("database", {})
    database = Database(enabled=bool(db_raw.get("enabled", False)), port=int(db_raw.get("port", 13306)),
                        basedir=str(db_raw.get("basedir", "")), options=[str(o) for o in db_raw.get("options", [])])
    if not 1024 <= database.port <= 65535:
        raise ConfigError("database.port must be between 1024 and 65535")

    services = {}
    for svc_name, svc in raw.get("service", {}).items():
        if svc_name == DB or not svc_name.replace("-", "").replace("_", "").isalnum():
            raise ConfigError(f"service name {svc_name!r} is not allowed")
        command = svc.get("command")
        if not isinstance(command, list) or not command or not all(isinstance(c, str) for c in command):
            raise ConfigError(f"service.{svc_name}.command must be a list of strings")
        restart = str(svc.get("restart", "never"))
        if restart not in RESTART_MODES:
            raise ConfigError(f"service.{svc_name}.restart must be one of {', '.join(RESTART_MODES)}")
        port = int(svc.get("port", 0))
        if not 0 <= port <= 65535:
            raise ConfigError(f"service.{svc_name}.port must be between 0 and 65535")
        svc_vars = svc.get("vars", {})
        if not isinstance(svc_vars, dict):
            raise ConfigError(f"service.{svc_name}.vars must be a table")
        for key in svc_vars:
            if not _KEY.match(key):
                raise ConfigError(f"service.{svc_name}.vars: key {key!r} is not a valid placeholder name")
        templates = []
        for t in svc.get("template", []):
            if not isinstance(t, dict) or not isinstance(t.get("src"), str) or not isinstance(t.get("dst"), str):
                raise ConfigError(f"service.{svc_name}.template needs src and dst (strings)")
            templates.append((_expand(base, t["src"]), t["dst"]))
        services[svc_name] = Service(
            port=port, vars={str(k): str(v) for k, v in svc_vars.items()}, templates=templates,
            name=svc_name, command=command, cwd=_expand(base, str(svc.get("cwd", "."))),
            env={str(k): str(v) for k, v in svc.get("env", {}).items()},
            depends_on=[str(d) for d in svc.get("depends_on", [])], restart=restart,
            stop_timeout=int(svc.get("stop_timeout", 30)))
    for svc in services.values():
        for dep in svc.depends_on:
            if dep != DB and dep not in services:
                raise ConfigError(f"service.{svc.name} depends on {dep!r}, which is not defined")
            if dep == DB and not database.enabled:
                raise ConfigError(f"service.{svc.name} depends on the database, which is not enabled")
    order(services)    # reports a cycle now
    return Stack(name=name, root=root, config_dir=base, log_max_mb=log_max, log_keep=log_keep,
                 database=database, services=services)


def order(services):
    """The service names, every service after the ones it depends on; a cycle is an error."""
    done, visiting, result = set(), set(), []

    def visit(name):
        if name in done or name == DB:
            return
        if name in visiting:
            raise ConfigError(f"the dependencies of {name!r} form a cycle")
        visiting.add(name)
        for dep in services[name].depends_on:
            visit(dep)
        visiting.discard(name)
        done.add(name)
        result.append(name)

    for name in services:
        visit(name)
    return result
