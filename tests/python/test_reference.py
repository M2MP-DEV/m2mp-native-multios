# SPDX-License-Identifier: MIT
"""Tests of fetch_base.py and prepare_source.py on small synthetic trees (no foreign code), server and client."""
import hashlib
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.normpath(os.path.join(HERE, "..", "..", "tools"))
sys.path.insert(0, TOOLS)

import fetch_base  # noqa: E402
import prepare_source  # noqa: E402
from refcommon import RefError, read_base_tsv, read_checksums, safe_extract_zip  # noqa: E402

REAL_REFERENCE = os.path.normpath(os.path.join(HERE, "..", "..", "reference", "2.2.16"))
REAL_CLIENT_REFERENCE = os.path.normpath(os.path.join(HERE, "..", "..", "reference", "ms59-client"))
UPDATE_ROOT = "linux-port/docker/game/src/server"
HAVE_PATCH = shutil.which("patch") is not None


def sha(data):
    return hashlib.sha256(data).hexdigest()


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


class Fixture(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.tmp, True)
        t = self.tmp
        # engine package: a server folder with the revision file and one file the update does not replace
        self.engine = os.path.join(t, "engine", "pkg", "Server")
        write(os.path.join(self.engine, "__REVISION__"), b"41023\n")
        write(os.path.join(self.engine, "lib", "keep.h"), b"keep\n")
        write(os.path.join(self.engine, "lib", "old.h"), b"one\ntwo\n")
        # update archive: a CRLF file, with backslash separators as in the real archive
        self.update_zip = os.path.join(t, "update.zip")
        with zipfile.ZipFile(self.update_zip, "w") as z:
            z.writestr((UPDATE_ROOT + "/lib/old.h").replace("/", "\\"), b"one\r\nalpha\r\nthree\r\n")
            z.writestr("docs\\readme.txt", b"x")
        # overlay: a local git repository
        self.repo = os.path.join(t, "repo")
        os.makedirs(self.repo)
        git = lambda *a: subprocess.run(["git", "-C", self.repo, "-c", "user.name=t", "-c", "user.email=t@example.org"] + list(a),
                                        check=True, capture_output=True)
        git("init", "-q")
        write(os.path.join(self.repo, "port", "script.py"), b"print(1)\n")
        git("add", "-A")
        git("commit", "-q", "-m", "x")
        self.commit = subprocess.run(["git", "-C", self.repo, "rev-parse", "HEAD"], capture_output=True, text=True).stdout.strip()
        tar = subprocess.run(["git", "-C", self.repo, "archive", self.commit], capture_output=True).stdout
        with open(self.update_zip, "rb") as f:
            zip_sha = sha(f.read())
        self.base_tsv = os.path.join(t, "base.tsv")
        with open(self.base_tsv, "w") as f:
            f.write("id\tkind\tsource\tref\tversion\tsha256\tcheck\n")
            f.write("tieru-overlay\tgit\t%s\t%s\t1\t%s\tgit-archive-tar\n" % (self.repo, self.commit, sha(tar)))
            f.write("tieru-server-update\turl\tfile:///none\t-\t1\t%s\tzip\n" % zip_sha)
            f.write("engine-r41023\tbyo\t-\t-\tr41023\t-\t-\n")
        # reference folder with one patch, one replacement and checksums
        self.ref = os.path.join(t, "ref")
        write(os.path.join(self.ref, "patches", "server", "E1-test.patch"),
              b"--- a/lib/old.h\n+++ b/lib/old.h\n@@ -1,3 +1,3 @@\n one\n-alpha\n+beta\n three\n")
        write(os.path.join(self.ref, "replace.tsv"), b"# glue\ttarget\nlib/keep.h\tlib/keep.h\n")
        write(os.path.join(self.ref, "glue", "lib", "keep.h"), b"glue\n")
        write(os.path.join(self.ref, "cmake", "files.cmake"), b"# list\n")
        self.write_checksums(sha(b"one\nalpha\nthree\n"))

    def write_checksums(self, old_h):
        write(os.path.join(self.ref, "files.sha256.tsv"),
              ("# test\n%s  lib/old.h\nunverified  lib/keep.h\n" % old_h).encode())

    def fetch(self, **kw):
        base = os.path.join(self.tmp, "base")
        args = ["--dest", base, "--engine", kw.get("engine", os.path.join(self.tmp, "engine")), "--base-tsv", self.base_tsv,
                "--update-zip", self.update_zip, "--overlay-repo", self.repo]
        return base, fetch_base.main(args)


class FetchTests(Fixture):
    def test_fetch_layout(self):
        base, rc = self.fetch()
        self.assertEqual(rc, 0)
        self.assertTrue(os.path.isfile(os.path.join(base, "update", *UPDATE_ROOT.split("/"), "lib", "old.h")))
        self.assertTrue(os.path.isfile(os.path.join(base, "overlay", "port", "script.py")))
        self.assertTrue(os.path.isfile(os.path.join(base, "engine", "pkg", "Server", "__REVISION__")))

    def test_wrong_revision(self):
        write(os.path.join(self.engine, "__REVISION__"), b"40250\n")
        self.assertEqual(self.fetch()[1], 1)

    def test_wrong_update_checksum(self):
        with open(self.base_tsv) as f:
            text = f.read()
        with open(self.base_tsv, "w") as f:
            f.write(text.replace(text.splitlines()[2].split("\t")[5], "0" * 64))
        self.assertEqual(self.fetch()[1], 1)

    def test_unsafe_zip_names(self):
        bad = os.path.join(self.tmp, "bad.zip")
        with zipfile.ZipFile(bad, "w") as z:
            z.writestr("..\\evil.txt", b"x")
        with self.assertRaises(RefError):
            safe_extract_zip(bad, os.path.join(self.tmp, "out"))

    def test_real_base_tsv(self):
        rows = read_base_tsv(os.path.join(REAL_REFERENCE, "base.tsv"))
        self.assertEqual(sorted(rows), ["engine-r41023", "tieru-overlay", "tieru-server-update"])
        self.assertEqual(len(rows["tieru-overlay"]["ref"]), 40)
        self.assertEqual(len(rows["tieru-server-update"]["sha256"]), 64)


@unittest.skipUnless(HAVE_PATCH, "patch not installed")
class PrepareTests(Fixture):
    def prepare(self):
        base, rc = self.fetch()
        self.assertEqual(rc, 0)
        out = os.path.join(self.tmp, "out")
        return out, prepare_source.main(["--base", base, "--out", out, "--reference", self.ref])

    def test_prepare(self):
        out, rc = self.prepare()
        self.assertEqual(rc, 0)
        with open(os.path.join(out, "server", "lib", "old.h"), "rb") as f:
            self.assertEqual(f.read(), b"one\r\nbeta\r\nthree\r\n")
        with open(os.path.join(out, "server", "lib", "keep.h"), "rb") as f:
            self.assertEqual(f.read(), b"glue\n")
        self.assertTrue(os.path.isfile(os.path.join(out, "m2native-reference", "cmake", "files.cmake")))

    def test_checksum_mismatch(self):
        self.write_checksums("0" * 64)
        self.assertEqual(self.prepare()[1], 1)

    def test_patch_that_does_not_apply(self):
        write(os.path.join(self.ref, "patches", "server", "E2-bad.patch"),
              b"--- a/lib/old.h\n+++ b/lib/old.h\n@@ -1,3 +1,3 @@\n one\n-gamma\n+beta\n three\n")
        self.assertEqual(self.prepare()[1], 1)

    def test_dry_run_removes_output(self):
        base, _ = self.fetch()
        out = os.path.join(self.tmp, "out")
        self.assertEqual(prepare_source.main(["--base", base, "--out", out, "--reference", self.ref, "--dry-run"]), 0)
        self.assertFalse(os.path.exists(out))


@unittest.skipUnless(HAVE_PATCH, "patch not installed")
class ClientPrepareTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.tmp, True)
        t = self.tmp
        # a client package: the source folder sits a few levels down, as in an extracted archive
        self.pkg = os.path.join(t, "pkg")
        self.client = os.path.join(self.pkg, "game_client", "Srcs", "Client")
        write(os.path.join(self.client, "UserInterface", "UserInterface.cpp"), b"entry\r\nloop\r\nend\r\n")
        write(os.path.join(self.client, "EterLib", "Net.cpp"), b"net\n")
        self.ref = os.path.join(t, "ref")
        write(os.path.join(self.ref, "patches", "client", "EC2-test.patch"),
              b"--- a/UserInterface/UserInterface.cpp\n+++ b/UserInterface/UserInterface.cpp\n@@ -1,3 +1,3 @@\n entry\n-loop\n+run()\n end\n")
        write(os.path.join(self.ref, "cmake", "client-files.cmake"), b"# list\n")
        self.write_checksums(sha(b"entry\nloop\nend\n"))

    def write_checksums(self, h):
        write(os.path.join(self.ref, "files.sha256.tsv"), ("# test\n%s  UserInterface/UserInterface.cpp\n" % h).encode())

    def run_prepare(self, *extra):
        out = os.path.join(self.tmp, "out")
        return out, prepare_source.main(["--client", self.pkg, "--out", out, "--client-reference", self.ref] + list(extra))

    def test_find_client_dir(self):
        self.assertEqual(prepare_source.find_client_dir(self.pkg), self.client)
        with self.assertRaises(RefError):
            prepare_source.find_client_dir(os.path.join(self.client, "EterLib"))

    def test_prepare_client(self):
        out, rc = self.run_prepare()
        self.assertEqual(rc, 0)
        with open(os.path.join(out, "client", "UserInterface", "UserInterface.cpp"), "rb") as f:
            self.assertEqual(f.read(), b"entry\r\nrun()\r\nend\r\n")
        self.assertTrue(os.path.isfile(os.path.join(out, "m2native-reference-client", "cmake", "client-files.cmake")))
        with open(os.path.join(out, "PREPARED-client.txt"), encoding="utf-8") as f:
            self.assertIn("EC2-test.patch", f.read())

    def test_wrong_base_is_refused(self):
        self.write_checksums("0" * 64)
        self.assertEqual(self.run_prepare()[1], 1)

    def test_out_must_be_empty(self):
        write(os.path.join(self.tmp, "out", "x"), b"x")
        self.assertEqual(self.run_prepare()[1], 1)

    def test_dry_run_removes_output(self):
        out, rc = self.run_prepare("--dry-run")
        self.assertEqual(rc, 0)
        self.assertFalse(os.path.exists(out))

    def test_base_or_client_required(self):
        with self.assertRaises(SystemExit):
            prepare_source.main(["--out", os.path.join(self.tmp, "out")])


class RealReferenceTests(unittest.TestCase):
    def test_checksum_file_and_patch_targets(self):
        checks = read_checksums(os.path.join(REAL_REFERENCE, "files.sha256.tsv"))
        patch_dir = os.path.join(REAL_REFERENCE, "patches", "server")
        names = sorted(os.listdir(patch_dir))
        self.assertTrue(names)
        for name in names:
            for rel in prepare_source.patch_targets(os.path.join(patch_dir, name)):
                self.assertIn(rel, checks, "%s touches %s without a checksum entry" % (name, rel))

    def test_client_reference(self):
        base = read_base_tsv(os.path.join(REAL_CLIENT_REFERENCE, "base.tsv"))
        row = base["martysama-5.9-client"]
        self.assertEqual(row["kind"], "byo")
        self.assertRegex(row["sha256"], "^[0-9a-f]{64}$")
        checks = read_checksums(os.path.join(REAL_CLIENT_REFERENCE, "files.sha256.tsv"))
        self.assertIn("UserInterface/UserInterface.cpp", checks)
        patch_dir = os.path.join(REAL_CLIENT_REFERENCE, "patches", "client")
        for name in sorted(os.listdir(patch_dir)) if os.path.isdir(patch_dir) else []:
            for rel in prepare_source.patch_targets(os.path.join(patch_dir, name)):
                self.assertIn(rel, checks, "%s touches %s without a checksum entry" % (name, rel))

    def test_replacement_files_exist(self):
        for src, _ in prepare_source.read_replace(os.path.join(REAL_REFERENCE, "replace.tsv")):
            self.assertTrue(os.path.isfile(os.path.join(REAL_REFERENCE, "glue", *src.split("/"))), src)


if __name__ == "__main__":
    unittest.main()
