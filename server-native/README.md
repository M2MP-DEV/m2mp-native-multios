<!-- SPDX-License-Identifier: MIT -->
# server-native

The server side of this project: what a game server of the classic engine family needs to build and run on macOS,
Linux and Windows. It contains no game server; you bring your own source (`docs/integrate-server.md`).

| Folder | What it is |
|---|---|
| `core/` | C library with an event loop (kqueue on macOS and BSD, epoll on Linux, WSAPoll on Windows), a semaphore, signal setup with a crash report, and MD5. With `M2NATIVE_ENGINE_ALIASES=ON` it also exports the names a `libthecore`-style source calls (`fdwatch_*`, `MD5Init` and so on), so such a source needs only small edits. `core/test/selftest.c` checks it. |
| `stack/` | `stackctl`, which runs a server stack as plain processes of one user: a private MariaDB and the services from `stack.toml`, with logs, restart policies, status, dump and import. Python 3.11 or later, standard library only. |

Build and test the core:

    cmake -S server-native/core -B build/core -DM2NATIVE_ENGINE_ALIASES=ON
    cmake --build build/core
    ctest --test-dir build/core --output-on-failure

On Windows add `-A x64` (or `-A Win32`) and `--config Release`. The interface is described in `docs/api/server.md`.

Start here:

- `docs/server-setup.md`: tools, tests and the demo stack on macOS, Linux and Windows.
- `docs/integrate-server.md`: your server source with the core and `stackctl`.
- `stack/README.md`: the commands of `stackctl` and its configuration file.
- `docs/troubleshooting.md`: messages and what to do.
