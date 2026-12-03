#!/bin/sh
# SPDX-License-Identifier: MIT
# Builds "Stack Control.app" with osacompile (part of macOS, no Xcode project). The app carries stack-control.sh
# and a copy of stackctl, so it runs without this repository.
#
#   apps/macos/build_app.sh [output folder]     default: build/apps next to the project root
set -eu
here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../.." && pwd)"
out="${1:-$root/build/apps}"
[ "$(uname -s)" = Darwin ] || { echo "Stack Control is a macOS app; build it on macOS." >&2; exit 2; }
command -v osacompile >/dev/null 2>&1 || { echo "osacompile not found" >&2; exit 2; }
mkdir -p "$out"
out="$(cd "$out" && pwd)"
app="$out/Stack Control.app"
stage="$(mktemp -d "$out/.stack-control.XXXXXX")"
trap 'rm -rf "$stage"' EXIT
osacompile -o "$stage/Stack Control.app" "$here/StackControl.applescript"
res="$stage/Stack Control.app/Contents/Resources"
cp "$here/stack-control.sh" "$res/stack-control.sh"
chmod 755 "$res/stack-control.sh"
mkdir -p "$res/stack/m2native_stack"
cp "$root/server-native/stack/stackctl" "$res/stack/stackctl"
chmod 755 "$res/stack/stackctl"
cp "$root/server-native/stack/m2native_stack/"*.py "$res/stack/m2native_stack/"
cp "$root/LICENSE" "$res/LICENSE"
plist="$stage/Stack Control.app/Contents/Info.plist"
plutil -replace CFBundleIdentifier -string "dev.m2mp.stack-control" "$plist"
plutil -replace CFBundleShortVersionString -string "$(cat "$root/VERSION")" "$plist"
# the files added above invalidate the signature osacompile made; sign again for this machine (ad hoc)
codesign --force --deep --sign - "$stage/Stack Control.app" >/dev/null 2>&1 || echo "note: codesign failed; the app may need Open from the context menu"
rm -rf "$app"
mv "$stage/Stack Control.app" "$app"
echo "built $app"
