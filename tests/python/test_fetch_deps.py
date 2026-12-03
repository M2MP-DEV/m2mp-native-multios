# SPDX-License-Identifier: MIT
"""Tests of fetch_deps.py with small archives made here; nothing is downloaded."""
import contextlib
import hashlib
import io
import os
import shutil
import sys
import tarfile
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.normpath(os.path.join(HERE, "..", "..", "tools")))

import fetch_deps  # noqa: E402

ROW = "Lib\t1.0\tarchive\thttps://example.org/lib-1.0.tar.gz\t%s\tMIT (COPYING)\tlib\ttest\n"


def sha(data):
    return hashlib.sha256(data).hexdigest()


def tar_bytes(members):
    """A .tar.gz from (name, data or None for a folder, link target or None) entries."""
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode="w:gz") as t:
        for name, data, link in members:
            info = tarfile.TarInfo(name)
            if link is not None:
                info.type = tarfile.SYMTYPE
                info.linkname = link
                t.addfile(info)
            elif data is None:
                info.type = tarfile.DIRTYPE
                t.addfile(info)
            else:
                info.size = len(data)
                t.addfile(info, io.BytesIO(data))
    return buf.getvalue()


class ReadDeps(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.tmp, True)

    def table(self, *rows):
        path = os.path.join(self.tmp, "deps.tsv")
        with open(path, "w", encoding="utf-8") as f:
            f.write("# name\tversion\tkind\turl\tsha256\tlicence\tdest\tused\n")
            f.writelines(rows)
        return path

    def test_the_shipped_table_is_valid(self):
        rows = fetch_deps.read_deps()
        self.assertTrue(rows)
        self.assertIn("SDL3", [r["name"] for r in rows])
        for r in rows:
            if r["kind"] == "archive":
                self.assertIsNotNone(fetch_deps.licence_member(r), r["name"])

    def test_good_row(self):
        rows = fetch_deps.read_deps(self.table(ROW % ("a" * 64)))
        self.assertEqual(rows[0]["dest"], "lib")

    def test_bad_rows_stop(self):
        good = ROW % ("a" * 64)
        bad = [
            good.replace("https://", "http://"),                 # plain HTTP
            good.replace("a" * 64, "A" * 64),                    # not lower-case hex
            good.replace("a" * 64, "a" * 63),                    # too short
            good.replace("\tlib\t", "\t../lib\t"),               # outside --dest
            good.replace("\tlib\t", "\t/tmp/lib\t"),             # absolute
            good.replace("\tlib\t", "\tlib/./x\t"),              # dot part
            good.replace("\tarchive\t", "\tscript\t"),           # unknown kind
            good.replace("\ttest\n", "\n"),                      # seven columns
        ]
        for row in bad:
            with self.subTest(row=row):
                with self.assertRaises(fetch_deps.DepError):
                    fetch_deps.read_deps(self.table(row))
        with self.assertRaises(fetch_deps.DepError):
            fetch_deps.read_deps(self.table(good, good))         # twice


class FetchAndLayOut(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.tmp, True)
        self.cache = os.path.join(self.tmp, "cache")
        os.makedirs(self.cache)

    def dep(self, data, kind="archive", dest="lib", name="Lib"):
        return {"name": name, "version": "1.0", "kind": kind, "url": "https://example.org/" + name + ".tar.gz",
                "sha256": sha(data), "licence": "MIT (COPYING)", "dest": dest, "used": "test"}

    def put(self, dep, data):
        with open(os.path.join(self.cache, fetch_deps.cache_name(dep)), "wb") as f:
            f.write(data)

    def test_offline_takes_a_checked_file_only(self):
        data = b"payload"
        dep = self.dep(data)
        with self.assertRaises(fetch_deps.DepError):
            fetch_deps.fetch(dep, self.cache, offline=True)       # missing
        self.put(dep, b"changed")
        with self.assertRaises(fetch_deps.DepError):
            fetch_deps.fetch(dep, self.cache, offline=True)       # wrong SHA-256 is not taken
        self.put(dep, data)
        self.assertTrue(fetch_deps.fetch(dep, self.cache, offline=True).endswith(fetch_deps.cache_name(dep)))

    def test_lay_out_archive_and_file(self):
        archive = tar_bytes([("lib-1.0/", None, None), ("lib-1.0/COPYING", b"MIT text", None),
                             ("lib-1.0/src/a.c", b"int a;", None)])
        single = b"/* one header */"
        deps = [self.dep(archive), self.dep(single, kind="file", dest="stb/one.h", name="one.h")]
        for d, data in zip(deps, (archive, single)):
            self.put(d, data)
        dest = os.path.join(self.tmp, "deps")
        with contextlib.redirect_stdout(io.StringIO()):
            fetch_deps.lay_out(deps, dest, self.cache, offline=True)
        with open(os.path.join(dest, "lib", "src", "a.c"), "rb") as f:
            self.assertEqual(f.read(), b"int a;")
        with open(os.path.join(dest, "stb", "one.h"), "rb") as f:
            self.assertEqual(f.read(), single)
        lic = os.path.join(self.tmp, "licences")
        fetch_deps.write_licences(deps, self.cache, lic)
        with open(os.path.join(lic, "Lib-1.0.txt"), "rb") as f:
            self.assertEqual(f.read(), b"MIT text")

    def test_hostile_archives_are_refused(self):
        hostile = {
            "parent path": [("lib-1.0/", None, None), ("lib-1.0/../../evil.txt", b"x", None)],
            "link outside": [("lib-1.0/", None, None), ("lib-1.0/up", None, "../../../etc")],
            "two top folders": [("a/x", b"x", None), ("b/y", b"y", None)],
        }
        for what, members in hostile.items():
            with self.subTest(what=what):
                path = os.path.join(self.tmp, what.replace(" ", "-") + ".tar.gz")
                with open(path, "wb") as f:
                    f.write(tar_bytes(members))
                dest = os.path.join(self.tmp, "out", what.replace(" ", "-"))
                os.makedirs(os.path.dirname(dest), exist_ok=True)
                with self.assertRaises((fetch_deps.DepError, tarfile.TarError)):
                    fetch_deps.unpack(path, dest)
                self.assertFalse(os.path.exists(os.path.join(self.tmp, "evil.txt")))

    def test_absolute_names_stay_inside(self):
        path = os.path.join(self.tmp, "absolute.tar.gz")
        with open(path, "wb") as f:
            f.write(tar_bytes([("/m2n-top/evil.txt", b"x", None)]))
        dest = os.path.join(self.tmp, "out", "absolute")
        os.makedirs(os.path.dirname(dest), exist_ok=True)
        fetch_deps.unpack(path, dest)
        self.assertTrue(os.path.isfile(os.path.join(dest, "evil.txt")))
        self.assertFalse(os.path.exists("/m2n-top"))

    def test_unknown_only_name_stops(self):
        err = io.StringIO()
        with contextlib.redirect_stderr(err):
            rc = fetch_deps.main(["--dest", os.path.join(self.tmp, "d"), "--cache", self.cache, "--offline",
                                  "--only", "NoSuchLibrary"])
        self.assertEqual(rc, 1)
        self.assertIn("NoSuchLibrary", err.getvalue())


if __name__ == "__main__":
    unittest.main()
