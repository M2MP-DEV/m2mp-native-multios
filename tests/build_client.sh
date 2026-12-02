#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Builds client-native with the render layer and the sound engine against the pinned free libraries and runs its
# offline tests.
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
for name in SDL3 miniaudio miniaudio_libopus.c miniaudio_libopus.h stb_vorbis stb_image libogg opus opusfile; do
    fetch+=(--only "$name")
done
"${PYTHON:-python3}" tools/fetch_deps.py "${fetch[@]}"

cmake -S "$deps/SDL3-3.2.30" -B "$work/sdl3" -DCMAKE_BUILD_TYPE=Release -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF \
    -DSDL_EXAMPLES=OFF
cmake --build "$work/sdl3" --config Release --parallel
cmake --install "$work/sdl3" --config Release --prefix "$work/sdl3-install"

cmake -S client-native -B "$work/client" -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$work/sdl3-install" \
    -DM2N_RENDER=ON -DM2N_AUDIO=ON -DM2N_STB_INCLUDE_DIR="$deps/stb" -DM2N_MINIAUDIO_DIR="$deps/miniaudio" \
    -DM2N_XIPH_DIR="$deps/xiph"
cmake --build "$work/client" --config Release --parallel
ctest --test-dir "$work/client" -C Release --output-on-failure
