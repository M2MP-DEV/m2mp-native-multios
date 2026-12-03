# SPDX-License-Identifier: MIT
"""Tests of scan_source.py on small synthetic trees."""
import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.normpath(os.path.join(HERE, "..", "..", "tools")))

import scan_source  # noqa: E402


def make_tree(files):
    root = tempfile.mkdtemp()
    for rel, text in files.items():
        path = os.path.join(root, rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", newline="") as f:
            f.write(text)
    return root


def scan(files, includes=()):
    root = make_tree(files)
    return scan_source.Scanner(root, [os.path.join(root, i) for i in includes]).run()


def pick(findings, category):
    return [f for f in findings if f["category"] == category]


class ScanSourceTest(unittest.TestCase):
    def test_windows_call_reports_function(self):
        src = "#include <windows.h>\nint helper(int x)\n{\n  return x;\n}\nvoid Pump()\n{\n  Sleep(10);\n}\n"
        found = pick(scan({"a.cpp": src}), "windows")
        self.assertEqual([(f["line"], f["function"]) for f in found], [(1, ""), (8, "Pump")])

    def test_method_in_class_and_namespace(self):
        src = "namespace n {\nclass A {\n public:\n  void Go() {\n    kevent(0, 0, 0, 0, 0, 0);\n  }\n};\n}\n"
        found = pick(scan({"a.h": src}), "bsd")
        self.assertEqual(len(found), 1)
        self.assertEqual(found[0]["function"], "Go")

    def test_directx_and_freebsd_switch(self):
        src = "#ifdef __FreeBSD__\nint a;\n#endif\n#include <d3d9.h>\nvoid f() { IDirect3DDevice9 *d; }\n"
        found = scan({"x.c": src})
        self.assertEqual(len(pick(found, "bsd")), 1)
        self.assertEqual([f["line"] for f in pick(found, "directx")], [4, 5])

    def test_comments_and_strings_are_ignored(self):
        src = '// Sleep(1)\n/* WSAStartup\n   Sleep */\nconst char *s = "Sleep(2) kevent";\n'
        self.assertEqual(scan({"a.c": src}), [])

    def test_include_case_mismatch(self):
        files = {"lib/Util.h": "", "a.cpp": '#include "util.h"\n#include "lib/util.h"\n#include "lib/Util.h"\n',
                 "lib/b.cpp": '#include "util.h"\n#include "Util.h"\n'}
        found = pick(scan(files), "include")
        got = sorted((f["file"], f["line"]) for f in found)
        self.assertEqual(got, [("a.cpp", 2), ("lib/b.cpp", 1)])
        self.assertIn("lib/Util.h", found[0]["what"] + found[1]["what"])

    def test_include_folder_option_and_system_headers(self):
        files = {"inc/Core.h": "", "a.cpp": '#include <Core.h>\n#include <stdio.h>\n#include "core.h"\n'}
        found = pick(scan(files, includes=["inc"]), "include")
        self.assertEqual([f["line"] for f in found], [3])

    def test_backslash_include(self):
        found = pick(scan({"d/x.h": "", "a.cpp": '#include "d\\x.h"\n'}), "include")
        self.assertEqual(len(found), 1)
        self.assertIn("backslash", found[0]["what"])

    def test_packed_region(self):
        src = ("struct Before { long a; };\n#pragma pack(push, 1)\nstruct P\n{\n  long a;\n  int b;\n  time_t t;\n"
               "  long long c;\n  char *p;\n};\n#pragma pack(pop)\nstruct After { long z; };\n")
        found = pick(scan({"p.h": src}), "packed")
        self.assertEqual([f["line"] for f in found], [5, 7, 9])

    def test_main_prints_summary_and_json(self):
        root = make_tree({"a.c": "void f() { Sleep(1); }\n"})
        import io
        import contextlib
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            self.assertEqual(scan_source.main([root]), 0)
        self.assertIn("a.c:1: [windows] Sleep(", out.getvalue())
        self.assertIn("-- windows 1", out.getvalue())
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            scan_source.main([root, "--json", "--category", "bsd"])
        self.assertEqual(out.getvalue().strip(), "[]")
        self.assertEqual(scan_source.main([os.path.join(root, "missing")]), 2)



class KnownPlacesTest(unittest.TestCase):
    def run_main(self, args):
        import contextlib
        import io
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            rc = scan_source.main(args)
        return rc, out.getvalue()

    def test_known_list_hides_known_and_reports_new(self):
        root = make_tree({"net.cpp": "void A()\n{\n  Sleep(1);\n}\n", "dx.cpp": "#include <d3d9.h>\n"})
        known = os.path.join(root, "known.tsv")
        rc, _ = self.run_main([root, "--write-known", known])
        self.assertEqual(rc, 0)
        with open(known, encoding="utf-8") as f:
            rows = f.read().splitlines()
        self.assertEqual(rows[0], scan_source.KNOWN_HEADER)
        self.assertIn("windows\tnet.cpp\tSleep(\t1", rows)
        # unchanged tree: nothing new, also after the lines moved
        with open(os.path.join(root, "net.cpp"), "w") as f:
            f.write("// moved\n\nvoid A()\n{\n  Sleep(1);\n}\n")
        rc, out = self.run_main([root, "--known", known])
        self.assertEqual(rc, 0, out)
        self.assertIn("new places: none", out)
        # a second hit of the same call and a new file are new
        with open(os.path.join(root, "net.cpp"), "a") as f:
            f.write("void B()\n{\n  Sleep(2);\n}\n")
        with open(os.path.join(root, "bsd.c"), "w") as f:
            f.write("int k(void) { return kqueue(); }\n")
        rc, out = self.run_main([root, "--known", known])
        self.assertEqual(rc, 1)
        self.assertIn("net.cpp:9: [windows] Sleep(  in B", out)
        self.assertIn("bsd.c:1: [bsd] kqueue", out)
        self.assertNotIn("net.cpp:5:", out)

    def test_known_places_no_longer_found_are_counted(self):
        root = make_tree({"a.cpp": "void A()\n{\n  Sleep(1);\n}\n"})
        known = os.path.join(root, "known.tsv")
        self.run_main([root, "--write-known", known])
        os.remove(os.path.join(root, "a.cpp"))
        rc, out = self.run_main([root, "--known", known])
        self.assertEqual(rc, 0)
        self.assertIn("1 known no longer found", out)

    def test_known_list_holds_no_source_text(self):
        root = make_tree({"p.h": "#pragma pack(push, 1)\nstruct P {\n  char* name;\n  long size;\n};\n#pragma pack(pop)\n"})
        known = os.path.join(root, "known.tsv")
        self.run_main([root, "--write-known", known])
        with open(known, encoding="utf-8") as f:
            text = f.read()
        self.assertIn("packed\tp.h\tpointer\t1", text)
        self.assertIn("packed\tp.h\tlong\t1", text)
        self.assertNotIn("name", text)

    def test_broken_known_list_stops(self):
        root = make_tree({"a.cpp": "int a;\n"})
        known = os.path.join(root, "known.tsv")
        with open(known, "w") as f:
            f.write("windows\ta.cpp\tSleep(\n")
        import contextlib
        import io
        with contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(scan_source.main([root, "--known", known]), 2)


if __name__ == "__main__":
    unittest.main()
