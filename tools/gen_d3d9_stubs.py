#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Writes D3D9Stubs.h for the Direct3D 9 bridge from this project's own d3d9.h.

    gen_d3d9_stubs.py <client-native/wincompat/include/d3d9.h> <out D3D9Stubs.h>

For each interface the bridge implements there is one class that gives every method of the interface and of its bases
a neutral body (E_NOTIMPL, a zero value or nothing); the bridge derives from these classes and overrides what a client
really calls. The input is the project's own header in wincompat/include, never a DirectX SDK header: it is parsed as
written there (`struct I : public Base { STDMETHOD...(...) PURE; ... };`). The three IUnknown methods are added here.
The build runs this tool (CMake target m2native_d3d9bridge); the output is not checked in. Python 3.12 or later.
"""
import os
import re
import sys

# the interfaces the bridge creates, in the order the stub classes are written
INTERFACES = [
    "IDirect3D9Ex", "IDirect3DDevice9Ex", "IDirect3DTexture9", "IDirect3DCubeTexture9",
    "IDirect3DSurface9", "IDirect3DVertexBuffer9", "IDirect3DIndexBuffer9",
    "IDirect3DVertexDeclaration9", "IDirect3DVertexShader9", "IDirect3DPixelShader9",
    "IDirect3DSwapChain9", "IDirect3DStateBlock9", "IDirect3DQuery9",
]
UNKNOWN = [
    "STDMETHOD(QueryInterface)(REFIID riid, void** ppvObj)",
    "STDMETHOD_(ULONG, AddRef)()",
    "STDMETHOD_(ULONG, Release)()",
]
STRUCT = re.compile(r"^struct\s+(\w+)\s*:\s*public\s+(\w+)\s*\n\{\n(.*?)^\};", re.S | re.M)
METHOD = re.compile(r"(STDMETHOD_?\(.*?\)\s*\(.*?\))\s*PURE\s*;", re.S)
NAME = re.compile(r"STDMETHOD_?\((?:[^,()]+,\s*)?(\w+)\)")


class StubError(Exception):
    pass


def parse(text):
    """interface name -> (base name, [method declarations in order])"""
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    text = re.sub(r"//[^\n]*", "", text)
    out = {}
    for m in STRUCT.finditer(text):
        name, base, body = m.groups()
        out[name] = (base, [" ".join(d.split()) for d in METHOD.findall(body)])
    return out


def methods_of(ifaces, name):
    """All methods of name and its bases, the root first (vtable order); IUnknown from UNKNOWN."""
    order = []
    while name != "IUnknown":
        if name not in ifaces:
            raise StubError("interface %s is not declared in the header" % name)
        order.append(name)
        name = ifaces[name][0]
    methods, seen = list(UNKNOWN), {"QueryInterface", "AddRef", "Release"}
    for n in reversed(order):
        for decl in ifaces[n][1]:
            key = NAME.match(decl).group(1)
            if key in seen:
                raise StubError("%s: method %s declared twice in the chain" % (n, key))
            seen.add(key)
            methods.append(decl)
    return methods


def stub_line(decl):
    m = re.match(r"STDMETHOD_\(\s*([^,]+?)\s*,", decl)
    if not m:
        body = "{ return E_NOTIMPL; }"
    elif m.group(1) == "void":
        body = "{}"
    else:
        body = "{ return %s{}; }" % m.group(1)
    return "\t%s override %s" % (decl, body)


def render(ifaces):
    lines = [
        "// SPDX-License-Identifier: MIT",
        "// D3D9Stubs.h - written by tools/gen_d3d9_stubs.py from client-native/wincompat/include/d3d9.h at build time.",
        "// Every method of the interface with a neutral default; the bridge overrides what it needs.",
        "#pragma once",
        "",
        "namespace m2d3d9",
        "{",
    ]
    for name in INTERFACES:
        lines += ["class Stub_%s : public %s" % (name, name), "{", "public:", "\tvirtual ~Stub_%s() = default;" % name]
        lines += [stub_line(d) for d in methods_of(ifaces, name)]
        lines += ["};", ""]
    lines.append("}")
    return "\n".join(lines) + "\n"


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    if len(argv) != 2:
        print("usage: gen_d3d9_stubs.py <d3d9.h> <out D3D9Stubs.h>", file=sys.stderr)
        return 2
    src, dst = argv
    try:
        with open(src, encoding="utf-8") as f:
            text = render(parse(f.read()))
    except (OSError, StubError) as e:
        print("gen_d3d9_stubs: %s" % e, file=sys.stderr)
        return 1
    # unchanged output keeps its time stamp, so the bridge is not rebuilt for nothing
    try:
        with open(dst, encoding="utf-8") as f:
            if f.read() == text:
                return 0
    except OSError:
        pass
    os.makedirs(os.path.dirname(os.path.abspath(dst)), exist_ok=True)
    with open(dst, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
