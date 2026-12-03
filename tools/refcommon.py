# SPDX-License-Identifier: MIT
"""Helpers shared by fetch_base.py and prepare_source.py."""
import hashlib
import os
import sys
import zipfile

DEFAULT_REFERENCE = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "reference", "2.2.16"))
DEFAULT_CLIENT_REFERENCE = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "reference", "ms59-client"))
ENGINE_REVISION = "41023"


class RefError(Exception):
    pass


def sha256_file(path, normalise_eol=False):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        if normalise_eol:
            h.update(f.read().replace(b"\r\n", b"\n"))
        else:
            for chunk in iter(lambda: f.read(1 << 20), b""):
                h.update(chunk)
    return h.hexdigest()


def read_base_tsv(path):
    rows = {}
    with open(path, encoding="utf-8") as f:
        header = f.readline().rstrip("\n").split("\t")
        for line in f:
            line = line.rstrip("\n")
            if line and not line.startswith("#"):
                row = dict(zip(header, line.split("\t")))
                rows[row["id"]] = row
    return rows


def read_checksums(path):
    """Returns {relative path: sha256 or None for 'unverified'}."""
    out = {}
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            digest, _, rel = line.partition("  ")
            if not rel:
                raise RefError("bad line in %s: %s" % (path, line))
            out[rel] = None if digest == "unverified" else digest
    return out


def safe_extract_zip(archive, dest):
    """Extracts a zip into dest. Backslashes in names are path separators; absolute names and '..' are refused."""
    dest = os.path.realpath(dest)
    with zipfile.ZipFile(archive) as z:
        for info in z.infolist():
            name = info.filename.replace("\\", "/")
            parts = [p for p in name.split("/") if p not in ("", ".")]
            if name.startswith("/") or ".." in parts or (parts and ":" in parts[0]):
                raise RefError("unsafe path in archive: %s" % info.filename)
            if not parts:
                continue
            target = os.path.join(dest, *parts)
            if os.path.commonpath([dest, os.path.realpath(target)]) != dest:
                raise RefError("unsafe path in archive: %s" % info.filename)
            if name.endswith("/"):
                os.makedirs(target, exist_ok=True)
                continue
            os.makedirs(os.path.dirname(target), exist_ok=True)
            with z.open(info) as src, open(target, "wb") as dst:
                while True:
                    chunk = src.read(1 << 20)
                    if not chunk:
                        break
                    dst.write(chunk)


def log(msg):
    print(msg, file=sys.stderr)
