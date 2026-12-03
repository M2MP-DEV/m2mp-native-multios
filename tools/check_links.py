#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Checks the links of the documentation: every relative link in a Markdown file points at a file or folder of the
tree, and a link with #anchor into a Markdown file names a heading there. Web addresses are not fetched (the check
runs offline); code blocks and inline code are skipped.

    python3 tools/check_links.py [folder]          default: the repository

Exit code 1 lists every broken link.
"""
import os
import re
import sys

SKIP_DIRS = {".git", "build", "deps", "__pycache__", "node_modules"}
LINK = re.compile(r"!?\[(?:[^\]\\]|\\.)*\]\(\s*<?([^)\s>]+)>?(?:\s+\"[^\"]*\")?\s*\)")
FENCE = re.compile(r"^\s*(```|~~~)")
INLINE_CODE = re.compile(r"`[^`]*`")


def anchor_of(heading):
    """The anchor GitHub makes from a heading: lower case, punctuation removed, spaces to hyphens."""
    text = re.sub(r"[`*_]", "", heading.strip().lower())
    text = re.sub(r"[^\w\- ]", "", text)
    return text.replace(" ", "-")


def anchors(path):
    found, fenced = set(), False
    with open(path, encoding="utf-8") as f:
        for line in f:
            if FENCE.match(line):
                fenced = not fenced
                continue
            m = re.match(r"^#{1,6}\s+(.*?)\s*#*\s*$", line)
            if m and not fenced:
                base = anchor_of(m.group(1))
                name, n = base, 1
                while name in found:
                    name, n = f"{base}-{n}", n + 1
                found.add(name)
    return found


def links(path):
    fenced = False
    with open(path, encoding="utf-8") as f:
        for number, line in enumerate(f, 1):
            if FENCE.match(line):
                fenced = not fenced
                continue
            if fenced or line.startswith("    "):
                continue
            for m in LINK.finditer(INLINE_CODE.sub("", line)):
                yield number, m.group(1)


def check(root):
    problems = []
    cache = {}
    for folder, dirs, files in os.walk(root):
        dirs[:] = sorted(d for d in dirs if d not in SKIP_DIRS)
        for name in sorted(files):
            if not name.endswith(".md"):
                continue
            path = os.path.join(folder, name)
            rel = os.path.relpath(path, root).replace(os.sep, "/")
            for number, target in links(path):
                if re.match(r"^[a-z][a-z0-9+.-]*:", target, re.I):
                    continue    # https:, mailto: and the like
                file_part, _, fragment = target.partition("#")
                dest = path if not file_part else os.path.normpath(os.path.join(folder, file_part))
                if not os.path.exists(dest):
                    problems.append(f"{rel}:{number}: {target}: no such file")
                    continue
                if fragment and dest.endswith(".md") and os.path.isfile(dest):
                    if dest not in cache:
                        cache[dest] = anchors(dest)
                    if fragment.lower() not in cache[dest]:
                        problems.append(f"{rel}:{number}: {target}: no such heading")
    return problems


def main(argv):
    root = os.path.abspath(argv[1] if len(argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
    problems = check(root)
    for line in problems:
        print(line)
    print(f"{len(problems)} broken link(s)")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
