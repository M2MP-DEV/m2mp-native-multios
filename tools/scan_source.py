#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Lists the places of a C/C++ source tree that an integration has to look at.

    scan_source.py <folder> [-I <include folder>]... [--category windows|bsd|directx|include|packed] [--json]
    scan_source.py <folder> ... --known <file.tsv>         only places not in the list; exit status 1 if there are any
    scan_source.py <folder> ... --write-known <file.tsv>   write the list of the places found now

Reports by file, line and enclosing function:

  windows   Windows API, Winsock and Win32 switches
  bsd       FreeBSD-only calls, headers and switches
  directx   DirectX (D3D8, D3D9, DirectInput, DirectSound) calls and headers
  include   #include lines whose spelling does not match the file on disk (case, backslashes), which breaks on
            Linux and on macOS volumes that are case sensitive
  packed    long, unsigned long, time_t, size_t, pointers and intptr_t inside #pragma pack regions
            (their width differs between i386 and x64: integration step W1)

A list of known places (--known, --write-known) has one row per file, category and match with the number of hits, so
it does not depend on line numbers; it holds names and paths only, no source text. With --known a place counts as new
when its file, category and match have more hits than the list allows.

The tool reads files only. It does not detect which source family a tree belongs to and changes nothing. The function
name comes from a light brace tracker, not a parser; treat it as a pointer for searching.
"""
import argparse
import json
import os
import re
import sys

EXTENSIONS = {".c", ".cc", ".cpp", ".cxx", ".h", ".hpp", ".hxx", ".inl"}

PATTERNS = {
    "windows": [
        r"\b_?_?WIN32_?_?\b", r"\b_WIN64\b", r"\bWINAPI\b", r"\bHWND\b", r"\bHINSTANCE\b",
        r"\bCreateThread\b", r"\bCreateEvent\w*\b", r"\bWaitForSingleObject\b", r"\bGetTickCount\w*\b", r"\bSleep\s*\(",
        r"\bLoadLibrary\w*\b", r"\bGetProcAddress\b", r"\bReg(Open|Create|Query|Set)\w*\b", r"\bMessageBox\w*\b",
        r"\bOutputDebugString\w*\b", r"\bWSA\w+\b", r"\bclosesocket\b", r"\bioctlsocket\b", r"\bFindFirstFile\w*\b",
        r"\bGetModuleFileName\w*\b", r"\bQueryPerformanceCounter\b", r"\bSetUnhandledExceptionFilter\b",
        r"\b_beginthread\w*\b", r"\bInterlocked\w+\b", r"\bCRITICAL_SECTION\b", r"<windows\.h>", r"<winsock2?\.h>",
        r"<process\.h>", r"<io\.h>", r"<direct\.h>",
    ],
    "bsd": [
        r"\b__FreeBSD__\b", r"\b__OpenBSD__\b", r"\b__NetBSD__\b", r"<sys/event\.h>", r"\bkqueue\b", r"\bkevent\b",
        r"\bsrandomdev\b", r"<md5\.h>", r"<libutil\.h>", r"\bsem_init\b", r"\bsem_t\b", r"\bsem_wait\b",
        r"\bsem_post\b", r"\bsetproctitle\b", r"\bEVFILT_\w+\b", r"\bMD5End\b", r"<sys/sysctl\.h>", r"\bsysctl\b",
    ],
    "directx": [
        r"<d3d(8|9|x8|x9)\w*\.h>", r"<dinput\.h>", r"<dsound\.h>", r"<dxgi\w*\.h>", r"\bIDirect3D\w*\b",
        r"\bLPDIRECT3D\w*\b", r"\bD3DX\w+\b", r"\bD3DPRESENT_\w+\b", r"\bD3DFMT_\w+\b", r"\bD3DRS_\w+\b",
        r"\bDirect3DCreate\w*\b", r"\bDirectInput\w*\b", r"\bIDirectInput\w*\b", r"\bIDirectSound\w*\b",
        r"\bDirectSound\w*\b", r"\bD3DDEVTYPE_\w+\b", r"\bD3DXMATRIX\b",
    ],
}
COMPILED = {k: [re.compile(p) for p in v] for k, v in PATTERNS.items()}

INCLUDE_RE = re.compile(r'^\s*#\s*include\s*([<"])([^>"]+)[>"]')
PACK_PUSH = re.compile(r"^\s*#\s*pragma\s+pack\s*\(\s*(push\s*,\s*\d+|\d+)\s*\)")
PACK_POP = re.compile(r"^\s*#\s*pragma\s+pack\s*\(\s*(pop|)\s*\)")
WIDE = re.compile(r"\b(unsigned\s+long|long|time_t|size_t|ssize_t|intptr_t|uintptr_t|ptrdiff_t)\b|\w+\s*\*\s*\w+\s*;")
LONG_LONG = re.compile(r"\blong\s+long\b")
SCOPE_WORD = re.compile(r'\b(namespace|class|struct|union|enum)\b|extern\s*"C(\+\+)?"')
FUNC_TAIL = re.compile(r"([~\w:]+)\s*\((?:[^()]|\([^()]*\))*\)\s*(?:const\s*)?(?:noexcept\s*)?(?:->[^{]*)?(?::[^{]*)?$", re.S)
KEYWORDS = {"if", "for", "while", "switch", "catch", "return", "sizeof", "else", "do"}


def strip_code(line, state):
    """Removes comments and string contents. state[0] is True inside a block comment."""
    out = []
    i = 0
    n = len(line)
    while i < n:
        if state[0]:
            j = line.find("*/", i)
            if j < 0:
                return "".join(out)
            state[0] = False
            i = j + 2
            continue
        c = line[i]
        if c == "/" and i + 1 < n and line[i + 1] == "/":
            break
        if c == "/" and i + 1 < n and line[i + 1] == "*":
            state[0] = True
            i += 2
            continue
        if c in "\"'":
            q = c
            out.append(q)
            i += 1
            while i < n and line[i] != q:
                if line[i] == "\\":
                    i += 1
                i += 1
            out.append(q)
            i += 1
            continue
        out.append(c)
        i += 1
    return "".join(out)


class Scanner:
    def __init__(self, root, include_dirs):
        self.root = os.path.abspath(root)
        self.include_dirs = [os.path.abspath(d) for d in include_dirs]
        self.index = {}
        for base, _dirs, files in os.walk(self.root):
            for f in files:
                rel = os.path.relpath(os.path.join(base, f), self.root).replace(os.sep, "/")
                self.index.setdefault(rel.lower(), []).append(rel)
        self.findings = []

    def add(self, path, line, category, what, func):
        self.findings.append({"file": path, "line": line, "category": category, "what": what, "function": func})

    def check_include(self, rel_file, lineno, text, func):
        m = INCLUDE_RE.match(text)
        if not m:
            return
        name = m.group(2).strip()
        if "\\" in name:
            self.add(rel_file, lineno, "include", "backslash in include path: " + name, func)
        norm = name.replace("\\", "/")
        bases = [os.path.dirname(rel_file)]
        bases += [os.path.relpath(d, self.root).replace(os.sep, "/") for d in self.include_dirs if d.startswith(self.root)]
        bases.append("")
        exact = False
        wrong = None
        for b in bases:
            cand = os.path.normpath(os.path.join(b, norm)).replace(os.sep, "/")
            hits = self.index.get(cand.lower())
            if not hits:
                continue
            if cand in hits:
                exact = True
                break
            wrong = hits[0]
        for d in self.include_dirs:
            if os.path.exists(os.path.join(d, norm)) and not d.startswith(self.root):
                exact = True
        if not exact and wrong:
            self.add(rel_file, lineno, "include", "spelling %s, file on disk %s" % (name, wrong), func)

    def scan_file(self, path):
        rel = os.path.relpath(path, self.root).replace(os.sep, "/")
        try:
            with open(path, "rb") as f:
                lines = f.read().decode("utf-8", errors="replace").splitlines()
        except OSError:
            return
        state = [False]
        stack = []          # entries: ("func", name) or ("scope", None) or ("other", None)
        chunk = ""          # code since the last ; { or } at this level
        pack_depth = 0
        for no, raw in enumerate(lines, 1):
            code = strip_code(raw, state)
            func = next((n for k, n in stack if k == "func"), "")
            stripped = code.strip()
            if stripped.startswith("#"):
                self.check_include(rel, no, raw, func)
                if PACK_PUSH.match(code):
                    pack_depth += 1
                elif PACK_POP.match(code):
                    if pack_depth:
                        pack_depth -= 1
                elif re.match(r"^\s*#\s*pragma\s+pack\s*\(\s*\d+\s*\)", code):
                    pack_depth = 1
                for cat, pats in COMPILED.items():
                    for p in pats:
                        m = p.search(code)
                        if m:
                            self.add(rel, no, cat, m.group(0), func)
                            break
                continue
            if stripped:
                for cat, pats in COMPILED.items():
                    for p in pats:
                        m = p.search(code)
                        if m:
                            self.add(rel, no, cat, m.group(0), func)
                            break
                if pack_depth and not LONG_LONG.search(code):
                    m = WIDE.search(code)
                    if m and not re.search(r"\b(return|typedef)\b", code):
                        self.add(rel, no, "packed", m.group(0).strip(), func)
            for ch in code:
                if ch == "{":
                    kind = ("other", None)
                    head = chunk.strip()
                    if SCOPE_WORD.search(head) and "(" not in head.split("{")[0].rsplit(")", 1)[-1]:
                        kind = ("scope", None)
                    else:
                        m = FUNC_TAIL.search(head)
                        if m and m.group(1) not in KEYWORDS and not any(k == "func" for k, _ in stack):
                            kind = ("func", m.group(1))
                    stack.append(kind)
                    chunk = ""
                elif ch == "}":
                    if stack:
                        stack.pop()
                    chunk = ""
                elif ch == ";":
                    chunk = ""
                else:
                    chunk += ch
            chunk += "\n"

    def run(self):
        for base, dirs, files in os.walk(self.root):
            dirs.sort()
            for f in sorted(files):
                if os.path.splitext(f)[1].lower() in EXTENSIONS:
                    self.scan_file(os.path.join(base, f))
        return self.findings


KNOWN_HEADER = "# category\tfile\tmatch\tcount"


def known_key(f):
    """Row key of a finding; a pointer declaration in a packed region is listed as "pointer", without its source text."""
    what = "pointer" if f["category"] == "packed" and "*" in f["what"] else f["what"]
    return (f["category"], f["file"], what)


def group(findings):
    counts = {}
    for f in findings:
        key = known_key(f)
        counts[key] = counts.get(key, 0) + 1
    return counts


def write_known(path, findings):
    with open(path, "w", encoding="utf-8", newline="\n") as out:
        out.write(KNOWN_HEADER + "\n")
        for (cat, file, what), n in sorted(group(findings).items()):
            out.write("%s\t%s\t%s\t%d\n" % (cat, file, what, n))


def read_known(path):
    known = {}
    with open(path, encoding="utf-8") as f:
        for number, line in enumerate(f, 1):
            if not line.strip() or line.startswith("#"):
                continue
            cells = line.rstrip("\n").split("\t")
            if len(cells) != 4 or not cells[3].isdigit():
                raise ValueError("%s:%d: expected category, file, match and count" % (path, number))
            known[(cells[0], cells[1], cells[2])] = int(cells[3])
    return known


def new_places(findings, known):
    """Findings beyond the known counts, in scan order (the first hits of a group are the known ones)."""
    seen = {}
    out = []
    for f in findings:
        key = known_key(f)
        seen[key] = seen.get(key, 0) + 1
        if seen[key] > known.get(key, 0):
            out.append(f)
    return out


def main(argv=None):
    ap = argparse.ArgumentParser(description="List Windows, FreeBSD and DirectX call sites and include-case mismatches.")
    ap.add_argument("folder")
    ap.add_argument("-I", dest="includes", action="append", default=[], help="extra include folder (repeatable)")
    ap.add_argument("--category", action="append", choices=["windows", "bsd", "directx", "include", "packed"])
    ap.add_argument("--json", action="store_true")
    ap.add_argument("--known", help="list of known places; report only the others (exit status 1 if any)")
    ap.add_argument("--write-known", help="write the places found as a list of known places")
    args = ap.parse_args(argv)
    if not os.path.isdir(args.folder):
        print("scan_source: not a folder: " + args.folder, file=sys.stderr)
        return 2
    findings = Scanner(args.folder, args.includes).run()
    if args.category:
        findings = [f for f in findings if f["category"] in args.category]
    if args.write_known:
        write_known(args.write_known, findings)
    gone = 0
    if args.known:
        try:
            known = read_known(args.known)
        except (OSError, ValueError) as e:
            print("scan_source: %s" % e, file=sys.stderr)
            return 2
        now = group(findings)
        gone = sum(1 for k in known if k not in now)
        findings = new_places(findings, known)
    status = 1 if args.known and findings else 0
    if args.json:
        json.dump(findings, sys.stdout, indent=1)
        print()
        return status
    for f in findings:
        print("%s:%d: [%s] %s%s" % (f["file"], f["line"], f["category"], f["what"],
                                    "  in " + f["function"] if f["function"] else ""))
    counts = {}
    for f in findings:
        counts[f["category"]] = counts.get(f["category"], 0) + 1
    summary = ", ".join("%s %d" % kv for kv in sorted(counts.items()))
    if args.known:
        print("-- new places: " + (summary or "none") + ("; %d known no longer found" % gone if gone else ""))
    else:
        print("-- " + (summary or "no findings"))
    return status


if __name__ == "__main__":
    sys.exit(main())
