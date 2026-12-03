# SPDX-License-Identifier: MIT
import os
import shutil
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools"))
import check_tree  # noqa: E402

SPDX = "# SPDX-License-Identifier: MIT\n"


class CheckTreeTest(unittest.TestCase):
    def tree(self, files):
        root = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, root)
        for rel, data in files.items():
            path = os.path.join(root, *rel.split("/"))
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "wb") as f:
                f.write(data if isinstance(data, bytes) else data.encode())
        return check_tree.check(root)

    def test_clean_tree(self):
        self.assertEqual(self.tree({"a.py": SPDX, "README.md": "# T\n", "docs/a.png": b"\x89PNG"}), [])

    def test_repository(self):
        self.assertEqual(check_tree.check(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")), [])

    def test_sdk_file_name(self):
        self.assertTrue(self.tree({"include/SpeedTreeRT.h": "x"}))
        self.assertTrue(self.tree({"lib/granny2.dll": b"x"}))
        self.assertTrue(self.tree({"d3dx9math.h": "x"}))
        self.assertTrue(self.tree({"include/d3dx9.h": "// SPDX-License-Identifier: MIT\n"}))

    def test_own_replacement_header(self):
        own = "client-native/wincompat/include/d3dx9.h"
        self.assertEqual(self.tree({own: "// SPDX-License-Identifier: MIT\n"}), [])
        notice = "// SPDX-License-Identifier: MIT\n// Copyright (c) " + "Microsoft Corporation.  All rights reserved.\n"
        self.assertTrue(self.tree({own: notice}))

    def test_sdk_notice(self):
        self.assertTrue(self.tree({"a.h": "// SPDX-License-Identifier: MIT\n// (c) " + "RAD Game" + " Tools\n"}))

    def test_binary(self):
        self.assertTrue(self.tree({"data/a.gr2": b"x"}))
        self.assertTrue(self.tree({"img/a.png": b"x"}))
        self.assertTrue(self.tree({"a.txt": b"\xff\xfe"}))

    def test_spdx(self):
        self.assertTrue(self.tree({"a.cpp": "int x;\n"}))
        self.assertEqual(self.tree({"a.cpp": "// SPDX-License-Identifier: MIT\nint x;\n"}), [])

    def test_deps_rows(self):
        good = "\t".join(["a", "1", "file", "https://example.org/a.h", "0" * 64, "MIT", "a.h", "x"]) + "\n"
        self.assertEqual(self.tree({"third_party/deps.tsv": "# h\n" + good}), [])
        self.assertTrue(self.tree({"third_party/deps.tsv": good.replace("0" * 64, "abc")}))


if __name__ == "__main__":
    unittest.main()
