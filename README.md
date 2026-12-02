# M2MP – Native MultiOS

Native build and run tooling for Metin2-style servers and clients on macOS, Linux and Windows, without containers. This project is not affiliated with or endorsed by the owners of Metin2.

## Status

Early, version 0.1.0.

| Component | State |
|---|---|
| `server-native/core/` – event loop (kqueue, epoll, poll), semaphore, signals and crash report, MD5 for servers of the classic engine family | builds and passes its self test on macOS and Linux (x86_64, arm64); Windows not built (no WSAPoll backend yet) |
| `server-native/stack/` – `stackctl`, a process and MariaDB supervisor (Python 3, standard library only) | works on macOS and Linux; tests included |
| `reference/2.2.16/` – one worked server adaptation: file list, six small engine edits as patches, replacement files, `prepare_source.py` | patches checked against the release files they target; a full server start from the reference not done |
| `client-native/platform`, `client-native/wincompat` – platform layer (Win32 and SDL3 backends) and Windows compatibility headers for macOS and Linux | a full client builds with it on macOS; offline tests |
| `client-native/render` – render hardware interface with SDL3 GPU (Metal, Vulkan, Direct3D 12) and Direct3D 11 backends, a Direct3D 9 bridge, the fixed-function uber-shader and its shader pack tool | a full client builds with it on macOS; translator test; not built on Linux or Windows from this tree |
| `client-native/audio` – sound engine on miniaudio with Ogg Vorbis and Ogg Opus | a full client builds with it on macOS |
| `client-native/trees` – SpeedTreeRT Lite on converted `.m2tree` files and the converter | needs your own SpeedTreeRT SDK header; off by default |
| `tools/fetch_deps.py`, `third_party/deps.tsv` – free third-party libraries with pinned version and SHA-256 | tested on macOS |
| `examples/stack-demo/` – a small demo stack for `stackctl` | works |

Not included and never shipped: engine source of a game server or client, game data, a game database schema, and the
proprietary Granny, SpeedTree, Miles and DirectX SDK files. `docs/integrate-server.md` and `docs/integrate-client.md` say
what you bring yourself and where it goes.

## Try it

```
tests/run_all.sh
```

This runs the tests of `stackctl` and the reference scripts (Python 3.12 or later) and, when CMake is installed, builds
the server core and runs its self test. See `server-native/stack/README.md` for the commands and the configuration file.
The offline tests of the client side need no third-party library:

```
cmake -S client-native -B build/client -DM2N_PLATFORM_SDL3=OFF
cmake --build build/client
ctest --test-dir build/client
```

The CI (`.github/workflows/ci.yml`) runs both on Linux and macOS and the reference scripts on Windows.

## Related project

[M2MP – Play Together](https://github.com/M2MP-DEV/m2mp-play) (repository `m2mp-play`) lets players join a friend's world. It builds
on a server that runs under `stackctl`.

## Licence

MIT, see `LICENSE`. Third-party notices are in `NOTICE`.
