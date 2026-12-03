#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Fetch the free third-party libraries listed in third_party/deps.tsv, check them and lay them out.

    python3 tools/fetch_deps.py --dest deps                        download what is missing, then unpack
    python3 tools/fetch_deps.py --dest deps --cache <folder> --offline   use only files already in <folder>
    python3 tools/fetch_deps.py --cache <folder> --download-only   fill <folder> with the original files
    ... --licences <folder>                                          also write the licence text of every archive
    ... --copy-to <folder>                                           also copy the checked originals there (a cache)

Every download is checked against the SHA-256 in deps.tsv before it is used; a mismatch stops the run. Archives are
unpacked without links or paths outside the destination. After the OpenGr2ndma files, third_party/patches/OpenGr2ndma.patch
is applied (local changes, MPL-2.0 like the library). The layout below --dest matches the CMake inputs:
M2N_MINIAUDIO_DIR=<dest>/miniaudio, M2N_XIPH_DIR=<dest>/xiph, M2N_STB_INCLUDE_DIR=<dest>/stb, SDL3 from
<dest>/SDL3-3.2.30 (build it, or use a system SDL3 of the same version). Python 3.12 or later.
"""
import argparse
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.dirname(HERE)
DEPS = os.path.join(TOP, "third_party", "deps.tsv")
PATCHES = {"OpenGr2ndma": os.path.join(TOP, "third_party", "patches", "OpenGr2ndma.patch")}


class DepError(Exception):
    pass


def read_deps(path=DEPS):
    """The rows of deps.tsv; a row that could fetch from plain HTTP, skip the check or write outside --dest stops."""
    rows = []
    with open(path, encoding="utf-8") as f:
        for number, line in enumerate(f, 1):
            if not line.strip() or line.startswith("#"):
                continue
            cells = line.rstrip("\n").split("\t")
            if len(cells) != 8:
                raise DepError("%s:%d: %d columns, expected 8" % (path, number, len(cells)))
            name, version, kind, url, sha, licence, dest, used = cells
            if kind not in ("archive", "file"):
                raise DepError("%s: unknown kind %s" % (name, kind))
            if not url.startswith("https://"):
                raise DepError("%s: the address must use https" % name)
            if not re.fullmatch(r"[0-9a-f]{64}", sha):
                raise DepError("%s: SHA-256 must be 64 lower-case hex digits" % name)
            parts = dest.split("/")
            if not dest or dest.startswith("/") or "\\" in dest or any(p in ("", ".", "..") for p in parts):
                raise DepError("%s: destination %r must be a relative path inside --dest" % (name, dest))
            if any(r["name"] == name for r in rows):
                raise DepError("%s: listed twice" % name)
            rows.append({"name": name, "version": version, "kind": kind, "url": url, "sha256": sha,
                         "licence": licence, "dest": dest, "used": used})
    return rows


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def cache_name(dep):
    return dep["sha256"][:12] + "-" + dep["url"].rsplit("/", 1)[-1]


def fetch(dep, cache, offline):
    path = os.path.join(cache, cache_name(dep))
    if os.path.exists(path) and sha256(path) == dep["sha256"]:
        return path
    if offline:
        raise DepError("%s: %s is missing in %s" % (dep["name"], cache_name(dep), cache))
    os.makedirs(cache, exist_ok=True)
    tmp = path + ".part"
    with urllib.request.urlopen(dep["url"], timeout=120) as r, open(tmp, "wb") as f:
        shutil.copyfileobj(r, f)
    got = sha256(tmp)
    if got != dep["sha256"]:
        os.remove(tmp)
        raise DepError("%s: SHA-256 %s, expected %s" % (dep["name"], got, dep["sha256"]))
    os.replace(tmp, path)
    return path


def unpack(archive, dest):
    """Unpack the single top folder of the archive as dest."""
    if os.path.exists(dest):
        shutil.rmtree(dest)
    with tempfile.TemporaryDirectory(dir=os.path.dirname(dest)) as tmp:
        with tarfile.open(archive) as t:
            t.extractall(tmp, filter="data")
        tops = os.listdir(tmp)
        if len(tops) != 1:
            raise DepError("%s: expected one top folder, found %d" % (archive, len(tops)))
        shutil.move(os.path.join(tmp, tops[0]), dest)


def apply_patch(folder, patch_file):
    tool = shutil.which("patch")
    if tool:
        cmd = [tool, "-p1", "--forward", "--batch", "-i", patch_file]
        subprocess.run(cmd + ["--dry-run"], cwd=folder, check=True, stdout=subprocess.DEVNULL)
        subprocess.run(cmd, cwd=folder, check=True, stdout=subprocess.DEVNULL)
    elif shutil.which("git"):
        subprocess.run(["git", "apply", "-p1", "--unsafe-paths", "--directory=.", patch_file], cwd=folder, check=True)
    else:
        raise DepError("neither patch nor git found to apply %s" % patch_file)


def licence_member(dep):
    """Path of the licence file inside an archive, from the licence column, e.g. "zlib (LICENSE.txt)"."""
    text = dep["licence"]
    if "(" not in text or ")" not in text:
        return None
    return text[text.index("(") + 1:text.index(")")].strip()


def write_licences(deps, cache, folder):
    os.makedirs(folder, exist_ok=True)
    for dep in deps:
        if dep["kind"] != "archive":
            continue
        member = licence_member(dep)
        with tarfile.open(os.path.join(cache, cache_name(dep))) as t:
            top = t.getnames()[0].split("/")[0]
            data = t.extractfile("%s/%s" % (top, member)).read()
        with open(os.path.join(folder, "%s-%s.txt" % (dep["name"], dep["version"])), "wb") as f:
            f.write(data)


def lay_out(deps, dest, cache, offline):
    os.makedirs(dest, exist_ok=True)
    groups = set()
    for dep in deps:
        src = fetch(dep, cache, offline)
        target = os.path.join(dest, *dep["dest"].split("/"))
        os.makedirs(os.path.dirname(target), exist_ok=True)
        if dep["kind"] == "archive":
            unpack(src, target)
        else:
            shutil.copyfile(src, target)
        groups.add(dep["dest"].split("/")[0])
        print("ok  %-28s %s" % (dep["name"], dep["version"]))
    for group, patch_file in PATCHES.items():
        if group in groups:
            apply_patch(os.path.join(dest, group), patch_file)
            print("ok  %-28s local changes applied" % group)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dest", help="folder for the unpacked libraries")
    ap.add_argument("--cache", help="folder for the original downloads (default: <dest>/_downloads)")
    ap.add_argument("--offline", action="store_true", help="never download; every file must be in --cache")
    ap.add_argument("--download-only", action="store_true", help="only fill --cache")
    ap.add_argument("--only", action="append", help="name of one entry (repeatable)")
    ap.add_argument("--licences", help="folder for the licence texts of the archives")
    ap.add_argument("--copy-to", help="copy the checked original files there, named as in the cache")
    a = ap.parse_args(argv)
    if not a.dest and not a.download_only:
        ap.error("--dest is required")
    cache = a.cache or os.path.join(a.dest, "_downloads")
    try:
        deps = read_deps()
    except (DepError, ValueError) as e:
        print("error: %s" % e, file=sys.stderr)
        return 1
    if a.only:
        unknown = sorted(set(a.only) - {d["name"] for d in deps})
        if unknown:
            print("error: not in deps.tsv: %s" % ", ".join(unknown), file=sys.stderr)
            return 1
        deps = [d for d in deps if d["name"] in a.only]
    try:
        if a.download_only:
            for dep in deps:
                fetch(dep, cache, a.offline)
                print("ok  %-28s %s" % (dep["name"], cache_name(dep)))
        else:
            lay_out(deps, a.dest, cache, a.offline)
        if a.licences:
            write_licences(deps, cache, a.licences)
        if a.copy_to:
            os.makedirs(a.copy_to, exist_ok=True)
            for dep in deps:
                shutil.copyfile(os.path.join(cache, cache_name(dep)), os.path.join(a.copy_to, cache_name(dep)))
    except (DepError, OSError, KeyError, subprocess.CalledProcessError) as e:
        print("error: %s" % e, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
