# SPDX-License-Identifier: MIT
"""Tests of gen_d3d9_stubs.py on the project's own d3d9.h and on small headers made here."""
import contextlib
import io
import os
import re
import shutil
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(TOP, "tools"))

import gen_d3d9_stubs as gen  # noqa: E402

OWN_HEADER = os.path.join(TOP, "client-native", "wincompat", "include", "d3d9.h")


class GenD3D9StubsTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.tmp, True)

    def test_own_header_gives_every_stub_class(self):
        with open(OWN_HEADER, encoding="utf-8") as f:
            text = gen.render(gen.parse(f.read()))
        classes = re.findall(r"^class Stub_(\w+) : public (\w+)$", text, re.M)
        self.assertEqual([c for c, _ in classes], gen.INTERFACES)
        self.assertNotIn("PURE", text)
        self.assertNotIn("THIS", text)
        # the device chain: IUnknown first, then IDirect3DDevice9, then the Ex methods
        device = text.split("class Stub_IDirect3DDevice9Ex")[1].split("\n};")[0]
        names = re.findall(r"STDMETHOD_?\((?:[^,()]+,\s*)?(\w+)\)", device)
        self.assertEqual(names[:4], ["QueryInterface", "AddRef", "Release", "TestCooperativeLevel"])
        self.assertLess(names.index("Present"), names.index("PresentEx"))
        self.assertEqual(len(names), len(set(names)))

    def test_bodies_follow_the_return_type(self):
        self.assertTrue(gen.stub_line("STDMETHOD(Reset)(UINT a)").endswith("{ return E_NOTIMPL; }"))
        self.assertTrue(gen.stub_line("STDMETHOD_(void, SetX)(int x)").endswith("override {}"))
        self.assertTrue(gen.stub_line("STDMETHOD_(UINT, Count)()").endswith("{ return UINT{}; }"))

    def test_missing_interface_and_double_method_stop(self):
        header = "struct IDirect3D9 : public IUnknown\n{\n\tSTDMETHOD(A)() PURE;\n};\n"
        with self.assertRaises(gen.StubError):
            gen.methods_of(gen.parse(header), "IDirect3D9Ex")
        header += "struct IDirect3D9Ex : public IDirect3D9\n{\n\tSTDMETHOD(A)() PURE;\n};\n"
        with self.assertRaises(gen.StubError):
            gen.methods_of(gen.parse(header), "IDirect3D9Ex")

    def test_comments_are_not_methods(self):
        header = ("struct IDirect3DQuery9 : public IUnknown\n{\n"
                  "\t// STDMETHOD(Old)() PURE;\n\t/* STDMETHOD(Older)() PURE; */\n"
                  "\tSTDMETHOD(Issue)(DWORD dwIssueFlags) PURE;\n};\n")
        names = [gen.NAME.match(d).group(1) for d in gen.methods_of(gen.parse(header), "IDirect3DQuery9")]
        self.assertEqual(names, ["QueryInterface", "AddRef", "Release", "Issue"])

    def test_unchanged_output_is_not_rewritten(self):
        out = os.path.join(self.tmp, "gen", "D3D9Stubs.h")
        self.assertEqual(gen.main([OWN_HEADER, out]), 0)
        os.utime(out, (1, 1))
        self.assertEqual(gen.main([OWN_HEADER, out]), 0)
        self.assertEqual(os.stat(out).st_mtime, 1)

    def test_bad_input_stops(self):
        bad = os.path.join(self.tmp, "d3d9.h")
        with open(bad, "w", encoding="utf-8") as f:
            f.write("struct IDirect3D9 : public IUnknown\n{\n};\n")
        with contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(gen.main([bad, os.path.join(self.tmp, "out.h")]), 1)
            self.assertEqual(gen.main([bad]), 2)
        self.assertFalse(os.path.exists(os.path.join(self.tmp, "out.h")))


if __name__ == "__main__":
    unittest.main()
