# SPDX-License-Identifier: MIT
"""Tests of tools/check_links.py."""
import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.normpath(os.path.join(HERE, "..", "..", "tools")))

import check_links  # noqa: E402


def tree(files):
    root = tempfile.mkdtemp()
    for name, text in files.items():
        path = os.path.join(root, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)
    return root


class CheckLinksTests(unittest.TestCase):
    def test_good_links_pass(self):
        root = tree({
            "README.md": "See [the guide](docs/guide.md#first-steps), [a folder](docs/), [top](#title), "
                         "[web](https://example.org/x) and ![image](docs/a.png).\n# Title\n",
            "docs/guide.md": "# Guide\n## First steps\ntext\n## First steps\n",
            "docs/a.png": "x",
        })
        self.assertEqual(check_links.check(root), [])

    def test_missing_file_and_heading(self):
        root = tree({"README.md": "[gone](docs/missing.md)\n[bad anchor](docs/guide.md#nowhere)\n",
                     "docs/guide.md": "# Guide\n"})
        problems = check_links.check(root)
        self.assertEqual(len(problems), 2)
        self.assertIn("README.md:1: docs/missing.md: no such file", problems[0])
        self.assertIn("README.md:2: docs/guide.md#nowhere: no such heading", problems[1])

    def test_code_is_not_checked(self):
        root = tree({"README.md": "```\n[x](nothing.md)\n```\n    [y](indented.md)\nuse `[z](inline.md)` here\n"})
        self.assertEqual(check_links.check(root), [])

    def test_second_heading_of_the_same_name(self):
        root = tree({"a.md": "# A\n## Run\n## Run\n[second](#run-1)\n[third](#run-2)\n"})
        self.assertEqual(check_links.check(root), ["a.md:5: #run-2: no such heading"])

    def test_skipped_folders(self):
        root = tree({"build/x.md": "[gone](nothing.md)\n", "deps/y.md": "[gone](nothing.md)\n"})
        self.assertEqual(check_links.check(root), [])


if __name__ == "__main__":
    unittest.main()
