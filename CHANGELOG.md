# Changelog

All notable changes to this project are documented in this file.
The format follows [Keep a Changelog](https://keepachangelog.com/), and the project uses [Semantic Versioning](https://semver.org/).

## [Unreleased]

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
