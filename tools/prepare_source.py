#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Builds the patched reference server tree from the output of fetch_base.py.

    prepare_source.py --base <fetch_base folder> --out <new folder> [--reference <reference/2.2.16>] [--dry-run]

Steps: copy the engine server folder to <out>/server, lay the update archive over it, copy the overlay, verify
files.sha256.tsv (SHA-256 with LF line ends; a mismatch stops), copy the replacement files of replace.tsv, apply every
patches/server/*.patch with `patch -p1` (each one is tried with --dry-run first), and add the file list (cmake/ and glue/)
as <out>/m2native-reference. Files with CRLF line ends are patched as LF and written back as CRLF.
"""
import argparse
import os
import re
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from refcommon import DEFAULT_REFERENCE, RefError, log, read_checksums, sha256_file  # noqa: E402

UPDATE_SERVER = os.path.join("linux-port", "docker", "game", "src", "server")


def find_server_dir(engine):
    for dirpath, dirnames, filenames in os.walk(engine):
        if dirpath[len(engine):].count(os.sep) > 4:
            dirnames[:] = []
            continue
        if "__REVISION__" in filenames:
            return dirpath
    raise RefError("no __REVISION__ file below %s" % engine)


def verify(server, checks):
    bad, missing, unverified = [], [], []
    for rel, want in checks.items():
        path = os.path.join(server, *rel.split("/"))
        if not os.path.isfile(path):
            (unverified if want is None else missing).append(rel)
        elif want is None:
            unverified.append(rel)
        elif sha256_file(path, True) != want:
            bad.append(rel)
    return bad, missing, unverified


def read_replace(path):
    rows = []
    if os.path.exists(path):
        with open(path, encoding="utf-8") as f:
            for line in f:
                line = line.rstrip("\n")
                if line and not line.startswith("#"):
                    src, _, dst = line.partition("\t")
                    rows.append((src, dst))
    return rows


def patch_targets(patch_file):
    with open(patch_file, encoding="utf-8") as f:
        return re.findall(r"^\+\+\+ b/(\S+)", f.read(), re.M)


def run_patch(server, patch_file, dry):
    cmd = ["patch", "-p1", "-s", "-N", "-i", os.path.abspath(patch_file)]
    if dry:
        cmd.insert(1, "--dry-run")
    res = subprocess.run(cmd, cwd=server, capture_output=True, text=True)
    if res.returncode != 0:
        raise RefError("patch %s failed:\n%s%s" % (os.path.basename(patch_file), res.stdout, res.stderr))


def apply_patch(server, patch_file):
    """Patches as LF and restores CRLF files afterwards."""
    crlf = []
    for rel in patch_targets(patch_file):
        path = os.path.join(server, *rel.split("/"))
        if not os.path.isfile(path):
            raise RefError("%s: target %s is missing" % (os.path.basename(patch_file), rel))
        with open(path, "rb") as f:
            data = f.read()
        if b"\r\n" in data:
            crlf.append(path)
            with open(path, "wb") as f:
                f.write(data.replace(b"\r\n", b"\n"))
    try:
        run_patch(server, patch_file, True)
        run_patch(server, patch_file, False)
    finally:
        for path in crlf:
            with open(path, "rb") as f:
                data = f.read()
            with open(path, "wb") as f:
                f.write(data.replace(b"\r\n", b"\n").replace(b"\n", b"\r\n"))


def prepare(base, out, ref, dry_run=False, copy_overlay=True):
    server_src = find_server_dir(os.path.join(base, "engine"))
    update_src = os.path.join(base, "update", UPDATE_SERVER)
    if not os.path.isdir(update_src):
        raise RefError("update archive has no %s" % UPDATE_SERVER.replace(os.sep, "/"))
    if os.path.exists(out) and os.listdir(out):
        raise RefError("%s exists and is not empty" % out)
    server = os.path.join(out, "server")
    shutil.copytree(server_src, server)
    shutil.copytree(update_src, server, dirs_exist_ok=True)
    log("engine + update archive laid out")
    overlay = os.path.join(base, "overlay")
    if copy_overlay and os.path.isdir(overlay):
        shutil.copytree(overlay, os.path.join(out, "overlay"), symlinks=True)

    bad, missing, unverified = verify(server, read_checksums(os.path.join(ref, "files.sha256.tsv")))
    if bad or missing:
        raise RefError("checksum check failed; changed: %s; missing: %s" % (", ".join(bad) or "-", ", ".join(missing) or "-"))
    for rel in unverified:
        log("unverified (no checksum or not present): %s" % rel)

    for src, dst in read_replace(os.path.join(ref, "replace.tsv")):
        shutil.copyfile(os.path.join(ref, "glue", *src.split("/")), os.path.join(server, *dst.split("/")))
    patch_dir = os.path.join(ref, "patches", "server")
    applied = []
    for name in sorted(os.listdir(patch_dir)) if os.path.isdir(patch_dir) else []:
        if name.endswith(".patch"):
            apply_patch(server, os.path.join(patch_dir, name))
            applied.append(name)
            log("applied %s" % name)

    dest = os.path.join(out, "m2native-reference")
    for sub in ("cmake", "glue"):
        shutil.copytree(os.path.join(ref, sub), os.path.join(dest, sub))
    with open(os.path.join(out, "PREPARED.txt"), "w", encoding="utf-8") as f:
        f.write("patches: %s\nunverified files: %s\n" % (" ".join(applied), " ".join(unverified) or "-"))
    return applied, unverified


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--base", required=True, help="folder made by fetch_base.py")
    ap.add_argument("--out", required=True, help="new folder for the prepared tree")
    ap.add_argument("--reference", default=DEFAULT_REFERENCE)
    ap.add_argument("--no-overlay-copy", action="store_true", help="do not copy the overlay into the result")
    ap.add_argument("--dry-run", action="store_true", help="work in a temporary folder and remove it afterwards")
    args = ap.parse_args(argv)
    out = os.path.abspath(args.out)
    try:
        applied, unverified = prepare(os.path.abspath(args.base), out, os.path.abspath(args.reference),
                                      copy_overlay=not args.no_overlay_copy)
    except (RefError, OSError) as e:
        print("prepare_source: %s" % e, file=sys.stderr)
        return 1
    if args.dry_run:
        shutil.rmtree(out)
    print("%s: %d patches applied, %d files unverified" % ("checked" if args.dry_run else "prepared", len(applied), len(unverified)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
