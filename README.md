# M2MP – Native MultiOS

Native build and run tooling for Metin2-style servers and clients on macOS, Linux and Windows, without containers. This project is not affiliated with or endorsed by the owners of Metin2.

## Status

Pre-release, version 0.2.0. "Tested" means the tests in this repository pass on that system; "not verified" means
nobody has built or run it there yet.

| Component | macOS | Linux | Windows |
|---|---|---|---|
| `server-native/core/` – event loop (kqueue, epoll, poll), semaphore, signals and crash report, MD5 for servers of the classic engine family | built, tested | built, tested (x86_64, arm64) | built, tested (MSVC x64 and x86, WSAPoll backend, `m2native_selftest`); MD5 engine aliases not verified |
| `server-native/stack/` – `stackctl`, a process and MariaDB supervisor (Python 3, standard library only) | tested | tested | implemented (stop event, Ctrl+Break, job objects, database over TCP); not verified |
| `reference/2.2.16/` – one worked server adaptation: file list, six small engine edits as patches, replacement files, `prepare_source.py` | scripts tested; patches checked against the release files they target | not verified | not verified |
| `client-native/platform`, `client-native/wincompat` – platform layer (Win32 and SDL3 backends) and Windows compatibility headers for macOS and Linux | built in a full client, offline tests, `platform-demo` self test | built, offline tests, `platform-demo` self test (Ubuntu 24.04 arm64, SDL dummy video driver) | platform layer (Win32 backend) built with MSVC x64; SDL3 backend and wincompat tests not verified |
| `client-native/render` – render hardware interface with SDL3 GPU (Metal, Vulkan, Direct3D 12), Direct3D 11 and GLES3 (OpenGL ES 3.0, WebGL2) backends, a Direct3D 9 bridge, the fixed-function uber-shader and its shader pack tool | built in a full client, translator test; GLES3 end-to-end test in Chrome (WebGL2), same image as SDL3 GPU on Metal | built, translator test (Ubuntu 24.04 arm64; no GPU run) | Direct3D 11 backend built with MSVC x64, translator test passes; SDL3 GPU not verified |
| `client-native/python27` – build script for the embedded Python 2.7.17 as a static library from the unchanged python.org release, with a self test of the built-in modules | built, self test passes, linked into a full client | built, self test passes (Ubuntu 24.04 and Debian 13, arm64) | not supported (use the release's `PCbuild`) |
| `client-native/audio` – sound engine on miniaudio with Ogg Vorbis and Ogg Opus | built in a full client | built (Ubuntu 24.04 arm64) | not verified |
| `client-native/trees` – SpeedTreeRT Lite on converted `.m2tree` files and the converter | built with your own SpeedTreeRT header; off by default | not verified | converter needs the SpeedTreeRT SDK |
| `tools/fetch_deps.py`, `third_party/deps.tsv` – free third-party libraries with pinned version and SHA-256 | tested | tested | not verified |
| `examples/stack-demo/` – a small demo stack for `stackctl` | works | works | not verified |
| `apps/macos/` – Stack Control, a small app that starts, stops and watches one `stackctl` stack and opens its logs | built, script tested; window checked against `stack-demo` by calling its handlers | – | – |
| `examples/platform-demo/` – window, events, clock, folders, settings, worker thread and TCP echo on the client platform layer alone | works | works (self test) | not verified |

The CI requires the server side on Linux and macOS, the reference scripts and the server core on Windows, the client
side on macOS and the tree check. `stackctl` on Windows and the client side on Linux and Windows run as visible jobs that
do not fail the run while they are not verified.

### Known gaps

- **Video:** no video playback on macOS and Linux yet.
- **Linux client:** a full client has only been built as a probe on Linux, never started.
- **Tree shader:** drawing converted trees through the SDL3 GPU backend is not verified.
- **Trees need the SDK header:** `client-native/trees` and the converter need your own copy of `SpeedTreeRT.h` (the
  converter also needs `SpeedTreeRT.dll` on Windows); none of it is shipped.
- **OpenGr2ndma tools:** the command-line tools and the API test of the patched OpenGr2ndma do not link on macOS outside a
  client build; the library itself builds in the client.

Not included and never shipped: engine source of a game server or client, game data, a game database schema, and the
proprietary Granny, SpeedTree, Miles and DirectX SDK files. `docs/integrate-server.md` and `docs/integrate-client.md` say
what you bring yourself and where it goes.

## Try it

```
tests/run_all.sh
```

This runs the tests of `stackctl` and the reference scripts (Python 3.12 or later) and, when CMake is installed, builds
the server core and runs its self test. See `server-native/stack/README.md` for the commands and the configuration file.
`docs/server-setup.md` goes from a fresh macOS, Linux or Windows machine to a running demo stack; `docs/troubleshooting.md`
lists messages and what to do.
The offline tests of the client side need no third-party library:

```
cmake -S client-native -B build/client -DM2N_PLATFORM_SDL3=OFF
cmake --build build/client
ctest --test-dir build/client
```

`tests/build_client.sh` builds the render layer and the sound engine against the pinned free libraries
(`tools/fetch_deps.py` downloads them), runs their tests and the self test of `examples/platform-demo`. `tools/check_tree.py` checks the tree before a release.

`tests/ci.sh all` runs every step of the CI on Linux or macOS with the same commands as `.github/workflows/ci.yml`:
the tests above, `examples/stack-demo` end to end (with the private database when MariaDB is installed), the tree and
link checks and, when installed, gitleaks. `tests/ci.sh server` (or `stack-demo`, `client`, `app`, `check`) runs one job.

## Related project

[M2MP – Play Together](https://github.com/M2MP-DEV/m2mp-play) (repository `m2mp-play`) lets players join a friend's world. It builds
on a server that runs under `stackctl`.

## Licence

MIT, see `LICENSE`. Third-party notices are in `NOTICE`.
