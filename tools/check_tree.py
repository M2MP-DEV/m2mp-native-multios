#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Checks the repository tree before a release; CI runs it on every push.

    python3 tools/check_tree.py [folder]          default: the repository

- no file of the proprietary Granny, SpeedTree, Miles or DirectX SDKs (by name or by their notice text)
- no game data, archives or binaries; images only below docs/
- every own source file starts with an SPDX licence line
- third_party/deps.tsv: every row pins a version, a SHA-256 and a licence
Exit code 1 lists every finding.
"""
import os
import re
import sys

SDK_NAMES = re.compile(r"^(granny[0-9.]*\.(h|lib|dll|so|dylib|a)|rrcore[0-9.]*\.h|speedtreert[0-9._-]*\.(h|lib|dll|so|dylib|a)|"
                       r"mss[0-9]*\.h|mss32\.(lib|dll)|bink[^/]*\.(h|lib|dll)|d3dx[^/]*|d3d8[^/]*|d3drm[^/]*|d3d\.h|"
                       r"d3dtypes\.h|d3dcaps\.h|dxfile\.h|dxtrans\.h|amstream\.h|qedit\.h|dxerr[^/]*)$", re.I)
# own replacement headers that carry an SDK file name; their content is checked like any other file
OWN_SDK_NAMES = {"client-native/wincompat/include/d3dx9.h"}
# notice lines of the closed SDKs, split so that this file does not match itself
SDK_TEXT = re.compile("|".join(["RAD Game" + " Tools", "Interactive Data" + " Visualization", "PROPRIETARY" + " INFORMATION",
                                r"Copyright \(c\) Microsoft" + r" Corporation\.\s+All rights reserved"]).encode(), re.I)
BINARY = {".eix", ".epk", ".gr2", ".dds", ".tga", ".wav", ".mp3", ".ogg", ".bin", ".pak", ".msm", ".msa", ".mdatr", ".bmp",
          ".psd", ".dll", ".exe", ".so", ".dylib", ".a", ".lib", ".obj", ".o", ".zip", ".7z", ".gz", ".xz", ".tar"}
IMAGES = {".png", ".jpg", ".jpeg", ".gif"}
SOURCE = {".applescript", ".c", ".cc", ".cpp", ".h", ".hpp", ".inl", ".py", ".sh", ".cmake", ".hlsl", ".hlsli"}
SKIP_DIRS = {".git", "build", "__pycache__"}


def spdx_ok(text):
    head = text.split("\n", 3)[:3]
    return any("SPDX-License-Identifier:" in line for line in head)


def check(root):
    findings = []
    for folder, dirs, files in os.walk(root):
        dirs[:] = sorted(d for d in dirs if d not in SKIP_DIRS)
        for name in sorted(files):
            path = os.path.join(folder, name)
            rel = os.path.relpath(path, root).replace(os.sep, "/")
            suffix = os.path.splitext(name)[1].lower()
            with open(path, "rb") as f:
                raw = f.read()
            if (SDK_NAMES.match(name) and rel not in OWN_SDK_NAMES) or SDK_TEXT.search(raw):
                findings.append("%s: file or notice of a proprietary SDK" % rel)
                continue
            if suffix in BINARY or (suffix in IMAGES and not rel.startswith("docs/")):
                findings.append("%s: binary or game data file" % rel)
                continue
            if suffix in IMAGES:
                continue
            try:
                text = raw.decode("utf-8")
            except UnicodeDecodeError:
                findings.append("%s: not UTF-8 text" % rel)
                continue
            if (suffix in SOURCE or name == "CMakeLists.txt") and not spdx_ok(text):
                findings.append("%s: no SPDX licence line at the top" % rel)
    deps = os.path.join(root, "third_party", "deps.tsv")
    if os.path.exists(deps):
        with open(deps, encoding="utf-8") as f:
            for n, line in enumerate(f, 1):
                if not line.strip() or line.startswith("#"):
                    continue
                cols = line.rstrip("\n").split("\t")
                if len(cols) != 8 or not cols[1] or not re.fullmatch(r"[0-9a-f]{64}", cols[4]) or not cols[5]:
                    findings.append("third_party/deps.tsv:%d: needs name, version, kind, url, SHA-256, licence, dest, use" % n)
    return findings


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    root = argv[0] if argv else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    findings = check(root)
    for line in findings:
        print(line)
    print("%d finding(s)" % len(findings))
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main())
