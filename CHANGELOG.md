# Changelog

All notable changes to this project are documented in this file.
The format follows [Keep a Changelog](https://keepachangelog.com/), and the project uses [Semantic Versioning](https://semver.org/).

## [Unreleased]

## [0.1.0] - 2026-12-02

### Added
- Server core `server-native/core` with `m2native/*.h` (poll, sync, signal, md5, compat, mysql_compat, platform_switch), `m2native_selftest` and `docs/api/server.md`.
- `stackctl` (`server-native/stack`): process and MariaDB supervisor with a TOML configuration, service templates and tests; demo stack in `examples/stack-demo`.
- Reference adaptation for the public 2.2.16 line (`reference/2.2.16`): file list with checksums, patches, replacement files, `fetch_base.py`, `prepare_source.py` and `scan_source.py`.
- `client-native`: platform layer (Win32 and SDL3), Windows compatibility headers, render hardware interface (SDL3 GPU, Direct3D 11, Direct3D 9 bridge, fixed-function uber-shader), sound engine on miniaudio, SpeedTreeRT Lite for converted trees (off by default).
- `third_party/deps.tsv` and `tools/fetch_deps.py`: free third-party libraries with pinned version, SHA-256 and licence.
- Integration guides `docs/integrate-server.md` and `docs/integrate-client.md`.
- CI (`.github/workflows/ci.yml`): `tests/run_all.sh` and the client-native offline tests on Linux and macOS, the reference scripts on Windows, syntax checks.
