<!-- SPDX-License-Identifier: MIT -->
# Client platform layer API

The platform layer (window, events, clock, paths, settings, network, worker thread, Win32 compatibility headers for
Linux and macOS) is self-contained: it includes no header of the application. Everything application-specific reaches it
through the calls below, which the application makes once at start-up. Backends: `PlatformSDL3.cpp` (Linux, macOS,
optional on Windows) and `PlatformWin32.cpp` (Windows). The public header is `Platform.h`.

Build requirements: C++17, SDL3 (SDL3 backend), `stb_image.h` on the include path of the platform target (CMake
`target_include_directories`; the layer includes it as `"stb_image.h"`, never by a relative path). Sources are in
`client-native/platform/` (`include/`, `src/`, `src/win32`, `src/sdl3`, `src/posix`), built by `client-native/CMakeLists.txt`.
Libsodium is needed for `SecretStore.cpp` outside Windows.

## Registration calls (SDL3 backend, non-Windows)

Both calls only store the pointers. The data must stay valid for the life of the process (use static arrays) and the
calls must be made before the first `Window::Create`; on Windows the application passes its icon and cursors to the Win32
API itself and does not call them.

| Call | Who calls | What |
| --- | --- | --- |
| `Platform::SetAppIcon(const unsigned char* png, std::size_t size)` | application, at start-up | PNG file bytes used as the window icon. Not called: no icon is set. |
| `Platform::SetCursorResources(const CursorResource* res, std::size_t count)` | application, at start-up | Table of `{ int id; const unsigned char* data; std::size_t size; }`, `data` = bytes of a Windows `.cur` file (PNG or DIB images). |

`Platform::CreateGameCursor(int id)` then builds an SDL cursor (with a 2x alternate image for high-density displays)
from the table entry with that id and returns `nullptr` for an unknown id; `DestroyGameCursor` frees it. The ids are the
application's own numbers (its resource ids); the layer does not interpret them.

In this project `UserInterface/PlatformAssetsPosix.cpp` makes both calls from `M2MP_RegisterPlatformAssets()`, which
`WinMain` calls right after the crash-log install. The icon and cursor arrays are generated at build time
(`tools/build/extract_icon_png.py`, `tools/build/embed_cursors.py`) and compiled into the client, not into the layer.

## Application identity and hooks

`Platform::SetAppIdentity(name, onUserFolder)` (optional, once at start-up) sets the folder name below the per-user
directory and the name of the stored-secret service (default `m2native`), and an optional callback that receives the
per-user folder path before the layer first uses it, for example to move files from an older folder name. The layer
knows nothing else about the application.

`Platform::InstallCrashHandler(version)` (Linux, macOS) installs the signal handler that appends a stack to `crashlog.txt`.

In this project `Platform/PrefixMigration.cpp` registers the folder name `m2mp` and its one-time migration through
`SetAppIdentity`; it and `m2mp_platform_ext.h` stay in the client, outside the layer.

## Not in the layer

Character-set folding of typed text (letters missing from a language's code page) and the Windows IME handling live in
the application. The layer only delivers the raw events (`TextInput`, `TextEditing`, `Native` on Windows).
