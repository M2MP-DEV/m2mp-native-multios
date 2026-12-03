<!-- SPDX-License-Identifier: MIT -->
# platform-demo

A small program on the client platform layer alone: one window whose events are printed on the console, the clock, the
program and user folders, a settings file, a worker thread and a TCP echo through `Platform::Net`. It builds the layer
from `client-native/` the way an application does (`add_subdirectory`, link `m2native::platform`) and has no system
switch of its own: Windows uses the Win32 backend, macOS and Linux the SDL3 backend.

## Build

The free libraries come from `tools/fetch_deps.py` (see `docs/integrate-client.md`, Prerequisites); SDL3 3.2 is built
from `deps/SDL3-3.2.30` or taken from the system.

    python3 tools/fetch_deps.py --dest deps --only SDL3 --only stb_image
    cmake -S deps/SDL3-3.2.30 -B build/sdl3 -DCMAKE_BUILD_TYPE=Release -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TESTS=OFF
    cmake --build build/sdl3 --parallel
    cmake --install build/sdl3 --prefix build/sdl3-install
    cmake -S examples/platform-demo -B build/platform-demo -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_PREFIX_PATH=build/sdl3-install -DM2N_STB_INCLUDE_DIR=deps/stb
    cmake --build build/platform-demo --parallel

On Windows add `--config Release` to the build and test commands when the Visual Studio generator is used.

## Run

| Command | What it does |
|---|---|
| `build/platform-demo/platform-demo` | opens a window and prints every key, mouse, wheel, text and window event; Esc or closing the window ends it |
| `... --echo 127.0.0.1:7000` | first sends one line to an echo server at that address and checks the answer |
| `... --selftest [--echo host:port]` | checks each part once without waiting for input and ends with `platform-demo ok` |

`ctest --test-dir build/platform-demo` runs the self test through `selftest.py`, which starts an echo server on a free
local port. Outside Windows it selects SDL's `dummy` video driver, so no display is needed; set `SDL_VIDEO_DRIVER`
yourself (`cocoa`, `x11`, `wayland`) to run it against the real window system.

The self test writes `platform-demo-selftest.cfg` into the user folder of the application name
`m2native-platform-demo` (macOS: `~/Library/Application Support/`, Linux: `~/.local/share/`, Windows: `%APPDATA%`) and
removes it again; the folder itself stays.

## Verified

macOS 27 arm64 (dummy and Cocoa driver) and Ubuntu 24.04 arm64 in a container (dummy driver), with SDL3 3.2.30 built
as a static library. Windows: not built yet.
