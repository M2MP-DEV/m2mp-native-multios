#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Fetches the parts of the reference base (reference/2.2.16/base.tsv) into one folder.

    fetch_base.py --dest <folder> --engine <archive-or-folder> [--update-zip <file>] [--overlay-repo <path-or-url>]

Result below <folder>: overlay/ (the overlay repository at the pinned commit), update/ (the release archive,
extracted) and engine/ (your engine package). The overlay and the update archive are downloaded, so run this
only where you accept that download; the engine package is never downloaded, you bring it. Every download is checked
against the SHA-256 of base.tsv, the engine against its revision file (r41023). Nothing is run from the fetched data.
"""
import argparse
import os
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from refcommon import DEFAULT_REFERENCE, ENGINE_REVISION, RefError, log, read_base_tsv, safe_extract_zip, sha256_file  # noqa: E402


def empty_dir(path):
    if os.path.exists(path) and os.listdir(path):
        raise RefError("%s exists and is not empty" % path)
    os.makedirs(path, exist_ok=True)


def fetch_overlay(row, dest, repo):
    """git fetch of the pinned commit, git archive, SHA-256 of the tar, extraction."""
    repo = repo or row["source"]
    commit = row["ref"]
    with tempfile.TemporaryDirectory() as tmp:
        git = os.path.join(tmp, "repo")
        env = dict(os.environ, GIT_TERMINAL_PROMPT="0")
        run = lambda *a: subprocess.run(["git", "-C", git] + list(a), check=True, env=env, stdout=subprocess.DEVNULL)
        os.makedirs(git)
        run("init", "-q")
        log("fetching commit %s from %s" % (commit, repo))
        run("fetch", "-q", "--depth", "1", repo, commit)
        tar = os.path.join(tmp, "overlay.tar")
        with open(tar, "wb") as f:
            subprocess.run(["git", "-C", git, "archive", commit], check=True, stdout=f, env=env)
        digest = sha256_file(tar)
        if digest != row["sha256"]:
            raise RefError("overlay archive SHA-256 %s differs from base.tsv (%s)" % (digest, row["sha256"]))
        os.makedirs(dest)
        with tarfile.open(tar) as t:
            t.extractall(dest, filter="data")
    log("overlay ok: %s" % commit)


def fetch_update(row, dest, local):
    with tempfile.TemporaryDirectory() as tmp:
        if local:
            archive = local
        else:
            archive = os.path.join(tmp, "update.zip")
            log("downloading %s" % row["source"])
            req = urllib.request.Request(row["source"], headers={"User-Agent": "m2native-fetch-base"})
            with urllib.request.urlopen(req) as resp, open(archive, "wb") as out:
                shutil.copyfileobj(resp, out, 1 << 20)
        digest = sha256_file(archive)
        if digest != row["sha256"]:
            raise RefError("update archive SHA-256 %s differs from base.tsv (%s)" % (digest, row["sha256"]))
        os.makedirs(dest)
        safe_extract_zip(archive, dest)
    log("update archive ok")


def find_revision(root):
    for dirpath, dirnames, filenames in os.walk(root):
        if dirpath[len(root):].count(os.sep) > 4:
            dirnames[:] = []
            continue
        if "__REVISION__" in filenames:
            return os.path.join(dirpath, "__REVISION__")
    return None


def check_engine(folder):
    rev = find_revision(folder)
    if not rev:
        raise RefError("no __REVISION__ file in the engine package")
    with open(rev, encoding="utf-8", errors="replace") as f:
        value = f.read().strip()
    if value != ENGINE_REVISION:
        raise RefError("engine revision is %r, the reference needs %s" % (value, ENGINE_REVISION))


def fetch_engine(source, dest):
    os.makedirs(dest)
    if os.path.isdir(source):
        shutil.copytree(source, dest, dirs_exist_ok=True, symlinks=False)
    elif source.lower().endswith(".zip"):
        safe_extract_zip(source, dest)
    else:
        with tarfile.open(source) as t:
            t.extractall(dest, filter="data")
    check_engine(dest)
    log("engine ok: revision %s" % ENGINE_REVISION)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dest", required=True, help="empty or new folder")
    ap.add_argument("--engine", required=True, help="your engine package (r41023): archive (zip, tar) or folder")
    ap.add_argument("--base-tsv", default=os.path.join(DEFAULT_REFERENCE, "base.tsv"))
    ap.add_argument("--update-zip", help="use this local copy of the release archive instead of downloading it")
    ap.add_argument("--overlay-repo", help="fetch the overlay commit from this path or URL instead of the one in base.tsv")
    args = ap.parse_args(argv)
    try:
        rows = read_base_tsv(args.base_tsv)
        dest = os.path.abspath(args.dest)
        empty_dir(dest)
        fetch_engine(args.engine, os.path.join(dest, "engine"))
        fetch_update(rows["tieru-server-update"], os.path.join(dest, "update"), args.update_zip)
        fetch_overlay(rows["tieru-overlay"], os.path.join(dest, "overlay"), args.overlay_repo)
    except (RefError, subprocess.CalledProcessError, OSError, tarfile.TarError, KeyError) as e:
        print("fetch_base: %s" % e, file=sys.stderr)
        return 1
    print("base ready in %s" % dest)
    return 0


if __name__ == "__main__":
    sys.exit(main())
