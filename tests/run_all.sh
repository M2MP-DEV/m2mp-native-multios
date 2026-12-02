#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Runs every test of the project that needs no engine source.
set -euo pipefail
cd "$(dirname "$0")/.."
python3 -m unittest discover -s tests/python -v

if command -v cmake >/dev/null 2>&1; then
    build="$(mktemp -d)"
    trap 'rm -rf "$build"' EXIT
    cmake -S server-native/core -B "$build" -DM2NATIVE_ENGINE_ALIASES=ON >/dev/null
    cmake --build "$build"
    ctest --test-dir "$build" --output-on-failure
    cmake -S server-native/core -B "$build/plain" >/dev/null
    cmake --build "$build/plain"
    ctest --test-dir "$build/plain" --output-on-failure
else
    echo "cmake not found: skipping the server core tests"
fi
