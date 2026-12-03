# Changelog

All notable changes to this project are documented in this file.
The format follows [Keep a Changelog](https://keepachangelog.com/), and the project uses [Semantic Versioning](https://semver.org/).

## [Unreleased]

### Added
- `client-native/render/GLES3/`: GLES3 backend of the RHI for OpenGL ES 3.0, in the browser WebGL2 (Emscripten), with the uber-shader as GLSL ES 3.00. Render targets keep the Direct3D row order, BGRA and the 16-bit formats are converted on upload, BC1/2/3 go to S3TC or are decoded on the CPU when the driver lacks it, multisample targets are resolved at the end of the pass. Option `M2N_RENDER_GLES3`; `RHI.h` gains `ShaderFormat::GLSL` and `DeviceDesc::window`. `build_shaders.py --formats glsl` writes `ff_uber.glsl.pack` (part of the default formats). `rhi_sdl_test --backend gles3` runs the same scene and pixel checks, plus new checks of BGRA8, BC1 and the 16-bit formats on both backends and a checksum of the whole image; in Chrome (ANGLE on Metal and SwiftShader) the image is bit for bit the one of SDL3 GPU on Metal. Not verified on a native OpenGL ES driver.
- `reference/ms59-client/`: the start of the client reference on a client source you bring yourself (MartySama 5.9 package, identified by the SHA-256 of its archive and four file checksums); no patch yet. `tools/prepare_source.py --client <folder>` finds the client folder, copies it, verifies `files.sha256.tsv` and applies `patches/client/`; `--base` and `--client` work alone or together. Tests in `tests/python/test_reference.py`.
- `docs/server-setup.md`: from a fresh macOS, Linux or Windows machine to a tested server core and a running demo stack with the private database.
- `docs/troubleshooting.md`: messages of `stackctl`, the private database and the core build, and what to do, with notes per system.
- `server-native/README.md`: what the server side contains and where to start.

### Fixed
- `tests/python/test_stackctl.py`: the four import tests that use a shell script as stand-in for the `mariadb` client are skipped on Windows, where `stackctl` looks for `mariadb.exe` and cannot run a script (they reported "the database is not running"). The import on Windows is covered by `DatabaseTests` against the real private server.
- `stackctl` on Windows: a service that may not run (no job object, or not resumed) is ended through the handle `Popen` already holds, and the wait for it is limited to 10 seconds; before, a refused new handle left the start waiting for ever. The message says when the process could not be ended. Its output pipe is closed as well.
- `stackctl` refuses a stack folder so deep that the database socket path exceeds what the system takes (103 bytes on macOS, 107 on Linux) with a message before the start; before, MariaDB stopped at once and the start only timed out. The configuration of the database is now also written when an earlier first start stopped after the data folder was made.
- `stackctl` on Windows starts every service suspended, puts it into its job object and only then lets it run, so nothing the service starts in its first moments can stay outside the job. A service that cannot be resumed is ended and logged like one without a job. Tests in `tests/python/test_stackctl.py`, on Windows also with the real kernel calls (CI job `stack-windows`).

## [0.2.0] - 2026-12-03

### Added
- `examples/platform-demo/`: a small program on the client platform layer alone (window with its events on the console, clock, folders, settings file, worker thread, TCP echo), built the way an application uses the layer; `selftest.py` runs it against a local echo server without a display. `tests/build_client.sh` builds it and runs the self test.
- `Platform::Net::Ipv4Address`: the address of a dotted IPv4 text and a port for `ConnectStart`, so callers need no socket header of their own.
- `docs/integrate-client.md`: step 0 (try the layer with `platform-demo`, survey the client with `scan_source.py`, keep a list of known places).
- `tools/scan_source.py --known <list>` reports only places that are not in a list of known places and ends with status 1 when there are new ones; `--write-known` writes such a list (file, category, match and number of hits, independent of line numbers, no source text). `reference/2.2.16/scan-known.tsv` is the list for the prepared reference server folder.
- Tests of `tools/fetch_deps.py` (`tests/python/test_fetch_deps.py`): table checks, offline cache, layout, licence texts and refused archives.
- `client-native/wincompat/include/d3dx9.h`: the D3DX names outside the maths that the classic client uses on macOS and Linux (filters, buffer and mesh interfaces, `D3DXGetFVFVertexSize`, `D3DXLoadSurfaceFromSurface`), so no DirectX SDK header is needed there; the maths come from the engine's own header. `WinCompatD3DX.cpp` builds without the SDK, `M2N_WINCOMPAT_D3DX` is now on by default, and the offline test `wincompat_d3dx` checks it.
- `client-native/python27/build_python27.sh`: builds the embedded Python 2.7.17 as a static library on macOS and Linux from the unchanged python.org release (new line `Python` in `third_party/deps.tsv`, fetched and checked by `tools/fetch_deps.py`), with the built-in modules of the Windows build and a self test; on macOS for `MACOSX_DEPLOYMENT_TARGET` (default 13.0). `tests/build_client.sh` builds it on macOS and Linux.
- `stackctl` on Windows: services end through a named stop event (game cores and runners) or Ctrl+Break (MariaDB), each service runs in its own job object together with everything it starts, and the private database is reached over TCP on 127.0.0.1. Not verified on Windows yet; the CI job `stack-windows` runs the tests against the official MariaDB ZIP and is shown, not required.
- `apps/macos/`: Stack Control, a small macOS app (built with `osacompile`, no Xcode project) that starts, stops and restarts one `stackctl` stack or single services and opens their logs; `stack-control.sh` finds a Python 3.11 or newer also when the app is started from the Finder. Tests in `tests/python/test_stack_control.py`; the CI builds the app on macOS.
- `stackctl status --json`: the stack, its file and every service with state, process numbers and log file, for programs.
- `tests/ci.sh`: the CI steps for Linux and macOS as one script; the workflow calls it per job, so a local run uses the same commands (`tests/ci.sh all`).
- `tests/stack_demo.py`: `examples/stack-demo` end to end on free ports (start, status, a line through the echo service, the private database when MariaDB is installed, restart, stop); on Linux, macOS and Windows.
- `tools/check_links.py`: relative links and their headings in the Markdown files, offline.
- `.gitleaks.toml`: gitleaks with its default rules; libsodium size constants are not reported as keys.

### Changed
- The target `m2native::platform` requires C++17 (it already used C++17 features; a project built in an older standard got warnings).
- `D3D9Stubs.h` of the Direct3D 9 bridge is no longer checked in: the build writes it from the project's own `wincompat/include/d3d9.h` with the new `tools/gen_d3d9_stubs.py` (CMake needs Python 3.12 for the bridge). Tests in `tests/python/test_gen_d3d9_stubs.py`.
- `tests/build_client.sh` builds SDL3 as a static library and checks that no test program loads SDL3 at run time.
- `tools/fetch_deps.py` checks every row of `deps.tsv` (eight columns, https address, SHA-256 as 64 lower-case hex digits, destination inside `--dest`, no duplicate names) and stops on an unknown name after `--only`.
- CI reworked: runners named by version (Ubuntu 24.04 x64 and arm64, macOS 15, Windows 2022); server side with gcc and clang and stack-demo with MariaDB; Python tests on 3.12, 3.13 and 3.14; gitleaks 8.30.1 (pinned checksum) over the whole history; server core on Windows also for x86; client side on Linux also for arm64.
- `tools/check_tree.py` also wants the licence line in AppleScript sources.

### Fixed
- CI: the macOS jobs run on `macos-15`; GitHub no longer offers `macos-14`, so `server` (macOS) and `client-macos` were cancelled at the start.
- `tests/python/test_stackctl.py` on Windows: paths go into the test stack files as escaped TOML strings (a backslash in a Windows path was read as an escape), and the check of the file mode 0600 is left out where Windows has no POSIX mode bits. `stackctl` itself only reads stack files, and `tests/stack_demo.py` already writes them escaped.
- Stack Control reads only the standard output of `stackctl status --json` as JSON (a warning on standard error no longer spoils the status), shows standard error in its messages, survives output that is not UTF-8 and a status without the expected fields, and reports a log that cannot be opened instead of stopping. `stack-control.sh` tries the full paths of Homebrew and python.org first and `/usr/bin/python3` last.
- `tests/ci.sh check` passes the shell scripts to `bash -n` separated by NUL, so a path with spaces is checked as one file.
- Documentation: the Windows state of the server core (WSAPoll backend, self test) is described as it is, and no page points to files outside this repository any more; small wording fixes.
- `stackctl` started as root without an account in `[database] options` now stops with a clear message instead of waiting for a database that MariaDB refuses to start; the database test names the account when it runs as root.
- `stackctl` on Windows: every runner gets a hidden console of its own that the service shares, so Ctrl+Break reaches the service's process group (before, a runner without a console could not deliver it and the job object ended MariaDB hard after the stop time). A service whose job object cannot be created is not run: the runner ends it at once and logs `could not be started` with the Windows error. Tests in `tests/python/test_stackctl.py`; the CI job `stack-windows` runs them on Windows.
- `client-native/python27/build_python27.sh` builds with gcc 14 and later (incompatible pointer types are no longer an error there) and finds versioned clang names (`clang-18` to `clang-22`); a failed `make` shows the end of its log. The result includes `LICENSE-Python-2.7.txt`, and the zlib headers are named as a requirement.

## [0.1.1] - 2026-12-02

Pre-release. The server core now also builds and passes its self test on Windows (MSVC x64 and x86).

### Added
- Server core on Windows: socket waiting through WSAPoll (compact descriptor list, failed connects and resets reported as end of file, peer close detected). The self test now runs poll, semaphore and signal checks on Windows too, and the CI job `server-core-windows` is required.

### Fixed
- `docs/integrate-client.md`: Windows notes (Python launcher, CMake generators, running ctest on Windows).

## [0.1.0] - 2026-12-02

Pre-release. Built and tested on macOS; Linux and Windows are partly verified, see the status table in `README.md`.

### Added
- Server core `server-native/core` with `m2native/*.h` (poll, sync, signal, md5, compat, mysql_compat, platform_switch), `m2native_selftest` and `docs/api/server.md`.
- `stackctl` (`server-native/stack`): process and MariaDB supervisor with a TOML configuration, service templates and tests; demo stack in `examples/stack-demo`.
- Reference adaptation for the public 2.2.16 line (`reference/2.2.16`): file list with checksums, patches, replacement files, `fetch_base.py`, `prepare_source.py` and `scan_source.py`.
- `client-native`: platform layer (Win32 and SDL3), Windows compatibility headers, render hardware interface (SDL3 GPU, Direct3D 11, Direct3D 9 bridge, fixed-function uber-shader), sound engine on miniaudio, SpeedTreeRT Lite for converted trees (off by default).
- `third_party/deps.tsv` and `tools/fetch_deps.py`: free third-party libraries with pinned version, SHA-256 and licence.
- Integration guides `docs/integrate-server.md` and `docs/integrate-client.md`.
- `tests/build_client.sh` (client side against the pinned free libraries) and `tools/check_tree.py` (release check: no proprietary SDK files, no binaries, licence lines, pinned dependencies).
- CI (`.github/workflows/ci.yml`): server side on Linux and macOS, reference scripts on Windows, client side on macOS and the tree check as required jobs; server core on Windows and client side on Linux and Windows as visible, non-blocking jobs.

### Fixed
- CI: the client job on Linux installs the X11, Wayland and sound development files SDL3 needs.
- CI: the server job installs MariaDB on Linux; the stackctl database test skips cleanly when no MariaDB install-db is found (a MySQL server alone is not enough).
