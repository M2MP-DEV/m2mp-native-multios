#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Builds the client's embedded Python 2.7 as a static library on macOS (arm64, x86_64) and Linux (x86_64, arm64) from
# the unchanged python.org release (tools/fetch_deps.py --only Python lays it out as <dest>/python27/Python-2.7.17).
#
#   client-native/python27/build_python27.sh <python source folder> <out folder>
#
# Result: <out>/lib/libpython2.7.a, <out>/include (Python.h and the pyconfig.h of this platform),
# <out>/lib/python2.7 (standard library .py files), <out>/lib/link-libs.txt (what the library needs from the
# system) and <out>/LICENSE-Python-2.7.txt (ship it with the program). Needs the zlib headers (Debian/Ubuntu
# zlib1g-dev, Fedora zlib-devel; part of the macOS SDK). The built-in modules are those of the Windows build
# (PC/config.c) minus the Windows-only ones (msvcrt, _subprocess, _winreg); posix, pwd and the like come from Python's
# own Setup for Unix. A self test embeds the interpreter and imports every built-in module. CC (default: clang, a versioned clang, then gcc) and JOBS may be set;
# the source folder itself is not changed.
set -euo pipefail
SRC="$(cd "${1:?usage: $0 <python source folder> <out folder>}" && pwd)"
OUT="$(mkdir -p "${2:?usage: $0 <python source folder> <out folder>}" && cd "$2" && pwd)"
if [ -z "${CC:-}" ]; then
  for c in clang clang-22 clang-21 clang-20 clang-19 clang-18 gcc; do
    CC="$(command -v "$c" || true)"; [ -n "$CC" ] && break
  done
fi
[ -n "${CC:-}" ] || { echo "no C compiler found (clang or gcc); set CC" >&2; exit 1; }
JOBS="${JOBS:-$(getconf _NPROCESSORS_ONLN)}"
VERSION=2.7.17
W="$OUT/src"

grep -Eq "PY_VERSION[[:space:]]+\"$VERSION\"" "$SRC/Include/patchlevel.h" || { echo "$SRC is not Python $VERSION" >&2; exit 1; }
rm -rf "$W"; mkdir -p "$W"
( cd "$SRC" && tar -cf - --exclude=PCbuild --exclude='PC/VS*' --exclude=Doc . ) | ( cd "$W" && tar -xf - )
# generated files after their inputs: make must not rebuild the grammar or the AST
( cd "$W" && touch Parser/*.asdl Grammar/Grammar && sleep 1 \
  && touch Include/graminit.h Python/graminit.c Include/Python-ast.h Python/Python-ast.c )
# configure of 2.7 maps `arch` on macOS only for i386 and ppc; Apple Silicon reports arm64 (the value only feeds
# framework builds, which are not made here)
perl -0pi -e 's/(case `\/usr\/bin\/arch` in\n(\s*))i386\)/$1arm64) MACOSX_DEFAULT_ARCH="arm64" ;;\n$2i386)/g' "$W/configure"
[ "$(grep -c 'MACOSX_DEFAULT_ARCH="arm64"' "$W/configure")" = 2 ] || { echo "configure: arm64 change not applied" >&2; exit 1; }

# the built-in modules of the Windows client (PC/config.c) as Unix Setup lines
cat > "$W/Modules/Setup.local" <<'EOF'
*static*
array arraymodule.c
audioop audioop.c
binascii binascii.c
cmath cmathmodule.c
future_builtins future_builtins.c
imageop imageop.c
math mathmodule.c _math.c
_md5 md5module.c md5.c
operator operator.c
_sha shamodule.c
_sha256 sha256module.c
_sha512 sha512module.c
strop stropmodule.c
time timemodule.c
cStringIO cStringIO.c
cPickle cPickle.c
_locale _localemodule.c
_hotshot _hotshot.c
_random _randommodule.c
_bisect _bisectmodule.c
_heapq _heapqmodule.c
_lsprof _lsprof.o rotatingtree.c
itertools itertoolsmodule.c
_collections _collectionsmodule.c
mmap mmapmodule.c
_csv _csv.c
parser parsermodule.c
_struct _struct.c
datetime datetimemodule.c
_functools _functoolsmodule.c
_json _json.c
zlib zlibmodule.c -lz
_multibytecodec cjkcodecs/multibytecodec.c
_codecs_cn cjkcodecs/_codecs_cn.c
_codecs_hk cjkcodecs/_codecs_hk.c
_codecs_iso2022 cjkcodecs/_codecs_iso2022.c
_codecs_jp cjkcodecs/_codecs_jp.c
_codecs_kr cjkcodecs/_codecs_kr.c
_codecs_tw cjkcodecs/_codecs_tw.c
select selectmodule.c
fcntl fcntlmodule.c
EOF

cd "$W"
# current clang and gcc reject some C89 habits of 2.7 by default
CFLAGS_EXTRA="-fPIC -Wno-implicit-function-declaration -Wno-int-conversion -fwrapv"
# clang names the pointer-type check per kind; gcc 14 and later turn incompatible pointer types into an error
if "$CC" --version 2>/dev/null | grep -qi clang; then
  CFLAGS_EXTRA="$CFLAGS_EXTRA -Wno-incompatible-function-pointer-types"
else
  CFLAGS_EXTRA="$CFLAGS_EXTRA -Wno-incompatible-pointer-types"
fi
# macOS: the oldest system the client supports (MACOSX_DEPLOYMENT_TARGET, default 13.0), not the build machine's
if [ "$(uname -s)" = Darwin ]; then
  export MACOSX_DEPLOYMENT_TARGET="${MACOSX_DEPLOYMENT_TARGET:-13.0}"
  CFLAGS_EXTRA="$CFLAGS_EXTRA -mmacosx-version-min=$MACOSX_DEPLOYMENT_TARGET"
fi
./configure CC="$CC" CFLAGS="$CFLAGS_EXTRA" --prefix="$OUT" --disable-shared --without-ensurepip \
  --enable-unicode=ucs2 > "$OUT/configure.log" 2>&1 || { tail -30 "$OUT/configure.log"; exit 1; }
make -j"$JOBS" libpython2.7.a > "$OUT/make.log" 2>&1 || { tail -30 "$OUT/make.log"; exit 1; }

mkdir -p "$OUT/lib" "$OUT/include"
cp libpython2.7.a "$OUT/lib/"
cp Include/*.h "$OUT/include/"; cp pyconfig.h "$OUT/include/"
# Three header changes for engines written against the Windows headers: BYTE becomes a type (it meets the Windows
# BYTE), snprintf is not redefined, and symtable.h knows mod_ty without Python-ast.h.
perl -pi -e 's|^#define BYTE\t\tchar$|typedef unsigned char BYTE; /* m2native: was a macro for char */|' "$OUT/include/bitset.h"
perl -pi -e 's|^(# define v?snprintf _v?snprintf)$|/* m2native: $1 */|' "$OUT/include/pyerrors.h"
perl -0pi -e 's|(#ifndef Py_SYMTABLE_H\n#define Py_SYMTABLE_H\n)|$1typedef struct _mod *mod_ty; /* m2native */\n|' "$OUT/include/symtable.h"
for h in bitset.h pyerrors.h symtable.h; do
  grep -q "m2native" "$OUT/include/$h" || { echo "header change not applied: $h" >&2; exit 1; }
done
rm -rf "$OUT/lib/python2.7"; cp -R Lib "$OUT/lib/python2.7"
# the licence of the library linked into the program and of the standard library shipped with it (PSF-2.0)
cp LICENSE "$OUT/LICENSE-Python-2.7.txt"
# no compiled files and no Windows installer stubs of distutils in the standard library folder
find "$OUT/lib/python2.7" \( -name '*.pyc' -o -name '*.pyo' -o -name 'wininst-*.exe' \) -delete
# system libraries of the static library, for the client's build
printf 'm2native-print-libs:\n\t@echo $(LOCALMODLIBS) $(LIBS) $(SYSLIBS) $(LIBM) $(LIBC)\n' \
  | make -s -f Makefile -f - m2native-print-libs > "$OUT/lib/link-libs.txt"

# self test: embed the interpreter and import every built-in of the list above
cat > "$OUT/embedtest.c" <<'EOF'
#include <Python.h>
int main(void) {
    Py_NoSiteFlag = 1; Py_IgnoreEnvironmentFlag = 1; Py_FrozenFlag = 1; Py_DontWriteBytecodeFlag = 1;
    Py_Initialize();
    int r = PyRun_SimpleString(
        "import sys\n"
        "mods = 'array audioop binascii cmath future_builtins imageop math _md5 operator _sha _sha256 "
        "_sha512 strop time cStringIO cPickle _locale _hotshot _random _bisect _heapq _lsprof itertools "
        "_collections mmap _csv parser _struct datetime _functools _json xxsubtype zlib _multibytecodec "
        "_codecs_cn _codecs_hk _codecs_iso2022 _codecs_jp _codecs_kr _codecs_tw posix errno gc signal "
        "thread _codecs _weakref _sre _symtable zipimport _ast imp marshal'.split()\n"
        "missing = [m for m in mods if m not in sys.builtin_module_names]\n"
        "assert not missing, missing\n"
        "for m in mods: __import__(m)\n"
        "import zlib, cPickle, math\n"
        "assert zlib.decompress(zlib.compress('abc' * 100)) == 'abc' * 100\n"
        "assert cPickle.loads(cPickle.dumps({1: u'\\u00e4'})) == {1: u'\\u00e4'}\n"
        "assert abs(math.sqrt(2.0) ** 2 - 2.0) < 1e-12\n"
        "print 'python', sys.version.split()[0], len(sys.builtin_module_names), 'built-ins ok'\n");
    Py_Finalize();
    return r != 0;
}
EOF
# shellcheck disable=SC2046
"$CC" -I"$OUT/include" "$OUT/embedtest.c" "$OUT/lib/libpython2.7.a" $(cat "$OUT/lib/link-libs.txt") -o "$OUT/embedtest"
"$OUT/embedtest"
echo "python27 static ok: $OUT"
