#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Builds client-native with the render layer and the sound engine against the pinned free libraries, runs its offline
# tests and the self test of examples/platform-demo and, on macOS and Linux, builds the embedded Python 2.7.
#   tests/build_client.sh [work folder]          default: build/client-full
# FETCH_DEPS_CACHE: folder with the original downloads (used without network); PYTHON: interpreter (default python3).
set -euo pipefail
cd "$(dirname "$0")/.."
work="${1:-build/client-full}"
mkdir -p "$work"
work="$(cd "$work" && pwd)"
deps="$work/deps"
fetch=(--dest "$deps")
[ -n "${FETCH_DEPS_CACHE:-}" ] && fetch+=(--cache "$FETCH_DEPS_CACHE" --offline)
for name in SDL3 miniaudio miniaudio_libopus.c miniaudio_libopus.h stb_vorbis stb_image libogg opus opusfile Python; do
    fetch+=(--only "$name")
done
"${PYTHON:-python3}" tools/fetch_deps.py "${fetch[@]}"

# SDL3 as a static library, as the clients ship it: no SDL3 library has to be installed next to the program
cmake -S "$deps/SDL3-3.2.30" -B "$work/sdl3" -DCMAKE_BUILD_TYPE=Release -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF \
    -DSDL_EXAMPLES=OFF -DSDL_SHARED=OFF -DSDL_STATIC=ON -DCMAKE_POSITION_INDEPENDENT_CODE=ON
cmake --build "$work/sdl3" --config Release --parallel
cmake --install "$work/sdl3" --config Release --prefix "$work/sdl3-install"

cmake -S client-native -B "$work/client" -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$work/sdl3-install" \
    -DM2N_RENDER=ON -DM2N_AUDIO=ON -DM2N_STB_INCLUDE_DIR="$deps/stb" -DM2N_MINIAUDIO_DIR="$deps/miniaudio" \
    -DM2N_XIPH_DIR="$deps/xiph"
cmake --build "$work/client" --config Release --parallel
ctest --test-dir "$work/client" -C Release --output-on-failure
# no test program may load SDL3 at run time
case "$(uname -s)" in
    Darwin) deps_of() { otool -L "$1"; } ;;
    Linux) deps_of() { ldd "$1" 2>/dev/null || true; } ;;
    *) deps_of() { :; } ;;
esac
checked=0
while IFS= read -r program; do
    checked=$((checked + 1))
    if deps_of "$program" | grep -qi "libSDL3"; then echo "$program loads SDL3 dynamically" >&2; exit 1; fi
done < <(find "$work/client" -maxdepth 2 -type f -perm -u+x -name "m2native_*")
echo "SDL3 static: $checked test programs checked"

# examples/platform-demo: the layer used from another project, self test with a local echo server
cmake -S examples/platform-demo -B "$work/platform-demo" -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$work/sdl3-install" \
    -DM2N_STB_INCLUDE_DIR="$deps/stb"
cmake --build "$work/platform-demo" --config Release --parallel
ctest --test-dir "$work/platform-demo" -C Release --output-on-failure

# the embedded Python 2.7 (static library and self test); Windows builds it with the release's PCbuild projects
case "$(uname -s)" in
    Darwin|Linux) bash client-native/python27/build_python27.sh "$deps/python27/Python-2.7.17" "$work/python27" ;;
esac
