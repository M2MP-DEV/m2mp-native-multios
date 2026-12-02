# SPDX-License-Identifier: MIT
"""Renders the template files of a service into its work folder.

A template is any text file with placeholders in double braces, for example `{{port}}`. stackctl knows no key names of
any game engine; the keys come from the stack file and from this fixed list:

    name        the service name              port        service.<name>.port (when set)
    work_dir    the cwd of the service        data_dir    the instance folder (stack.dir)
    db_host     127.0.0.1                     db_port     database.port
    db_user     root                          db_password the root password of the private database
    <key>       every key of service.<name>.vars

An unknown placeholder is an error; nothing is written then.
"""
import os
import re

PLACEHOLDER = re.compile(r"\{\{\s*([A-Za-z_][A-Za-z0-9_]*)\s*\}\}")


class TemplateError(Exception):
    pass


def _db_password(stack):
    path = stack.path("secrets", "root.cnf")
    try:
        with open(path) as f:
            for line in f:
                if line.startswith("password="):
                    return line.split("=", 1)[1].rstrip("\n")
    except OSError:
        pass
    raise TemplateError("{{db_password}} needs the private database (database.enabled = true and a first start)")


def values(stack, service):
    """The lookup of placeholder names; db_password is read only when a template asks for it."""
    result = {"name": service.name, "work_dir": service.cwd, "data_dir": stack.root,
              "db_host": "127.0.0.1", "db_port": str(stack.database.port), "db_user": "root"}
    if service.port:
        result["port"] = str(service.port)
    result.update(service.vars)
    return result


def render_text(text, lookup, where="template", stack=None):
    used_password = False

    def replace(match):
        nonlocal used_password
        key = match.group(1)
        if key == "db_password" and key not in lookup and stack is not None:
            used_password = True
            return _db_password(stack)
        if key not in lookup:
            raise TemplateError(f"{where}: unknown placeholder {{{{{key}}}}}")
        return lookup[key]

    return PLACEHOLDER.sub(replace, text), used_password


def render_service(stack, service):
    """Renders all templates of the service; returns the written files. All are checked before the first is written."""
    lookup = values(stack, service)
    work = os.path.realpath(service.cwd)
    planned = []
    for src, dst in service.templates:
        target = os.path.realpath(os.path.join(work, dst))
        if os.path.commonpath([work, target]) != work or target == work:
            raise TemplateError(f"service.{service.name}.template: dst {dst!r} leaves the work folder")
        try:
            with open(src, encoding="utf-8") as f:
                text = f.read()
        except (OSError, UnicodeDecodeError) as e:
            raise TemplateError(f"cannot read template {src}: {e}")
        planned.append((target, *render_text(text, lookup, os.path.basename(src), stack)))
    written = []
    for target, text, secret in planned:
        os.makedirs(os.path.dirname(target), exist_ok=True)
        descriptor = os.open(target, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600 if secret else 0o644)
        with os.fdopen(descriptor, "w", encoding="utf-8", newline="") as f:
            f.write(text)
        if secret:
            os.chmod(target, 0o600)
        written.append(target)
    return written
