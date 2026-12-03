<!-- SPDX-License-Identifier: MIT -->
# Integrate the server core into your source

How to build a game server of the classic engine family (`game`, `db`) on macOS and Linux with the m2native server core and run it with
`stackctl`. Set up the tools first and try the demo stack as in `server-setup.md`. You bring the server source; this repository contains none. Every step has four parts: what it does, where
in your source it goes, how (a call into the core), and a check.

The steps were followed on a foreign server source of this engine family (a scratch copy, treated as unknown) up to a linked `game` and `db` on macOS arm64. Section "What was verified" says what that covers.

The integration points are ES1 (file list), ES2 (switches and database header) and ES3 (semaphore, signals, MD5).
`reference/2.2.16/` is one worked example; its patches are written against the text of that source and will not apply to
yours as they are, so make the same small edits by hand. Adaptations for other sources are welcome as contributions and
are not maintained here.

## Prerequisites

| Need | Detail |
|---|---|
| Server source | C and C++ with a `libthecore`-style base (event loop `fdwatch`, `CSemaphore`, signal setup, MD5). The loop must be the `fdwatch` interface or a drop-in for it (`docs/api/server.md`). |
| Tools | CMake 3.20 or later, a C99 and C++17 (or later) compiler, Python 3.11 or later. |
| Libraries | MariaDB Connector/C (or libmysqlclient), OpenSSL 3, zlib. Whatever else your source links (DevIL, Crypto++, Lua) stays as it is. |
| MariaDB server | Only to run: `stackctl` starts a private instance from `bin/mariadbd` (`basedir` in `stack.toml` or `$M2NATIVE_MARIADB_BASEDIR`). |
| Windows | The core builds and passes `m2native_selftest` with MSVC (WSAPoll backend); signal install does nothing there. `stackctl` on Windows is implemented but not verified, and a full server build (game, db) is not verified on Windows. |

Line ends: many server trees keep CRLF. Check with `file <path>`; edit with a tool that keeps the existing line ends, or the
next commit shows the whole file as changed.

## Step 0: survey the tree

**What.** Find the places the later steps touch and the Windows, FreeBSD and DirectX call sites.

**Where.** The whole server folder.

**How.**

    python3 tools/scan_source.py <server folder> -I <folder with third-party headers>

Each hit is printed as `file:line: [category] text  in function`. Categories: `windows`, `bsd`, `directx`, `include`
(spelling that does not match the file on disk) and `packed` (wide types inside `#pragma pack`, step W1). The function
name is a hint from a brace counter, not a parser. The tool does not recognise source families and changes nothing.
Expect many `windows` hits in `__WIN32__` branches that never build on Linux; look only at those outside such branches.

**Check.** The last line lists the counts per category. Keep the output; steps ES2, ES3 and W1 refer to it.

## Step ES1: file list

**What.** Build the server libraries from your own file list, with the core replacing the event loop and MD5, and link the
core into every target.

**Where.** Your build files: the Makefile or project files of `libthecore`, `libsql`, `libgame`, `libpoly`, the Lua
library, `game` and `db`. The core does not know your file names; you keep the list.

**How.** The core is one static library, `m2native::server_core` (`docs/api/server.md`). In a new top-level
`CMakeLists.txt` next to your tree:

    set(M2NATIVE_ENGINE_ALIASES ON CACHE BOOL "" FORCE)    # export fdwatch_* and MD5* names
    set(M2NATIVE_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    add_subdirectory(<m2native>/server-native/core core)

    add_library(srv_flags INTERFACE)                       # one interface target for the flags every library shares
    target_link_libraries(srv_flags INTERFACE m2native::server_core Threads::Threads)
    target_compile_options(srv_flags INTERFACE -fsigned-char -fno-strict-aliasing -fexceptions)

Then, for each of your libraries, one `add_library(... STATIC <files>)` that links `srv_flags`:

- `libthecore`: leave out the engine's `fdwatch.c` and `xmd5.c` (the aliases export their function names) and `signal.c`
  (step ES3 replaces it). Your headers stay and only declare these functions. Files named `*.c` that your Makefile builds
  with the C++ compiler need `set_source_files_properties(<files> PROPERTIES LANGUAGE CXX)`.
- Every target that includes the thecore `stdafx.h` needs the core's include folder, not only the targets that call the
  core. Linking `srv_flags` into all of them does it (without it `libsql` and `libgame` fail on `m2native/...` not found
  after step ES2).
- `game` and `db`: sources by glob, the libraries above plus MariaDB Connector/C, OpenSSL, zlib and your own third-party
  libraries. Take preprocessor definitions and the C++ standard from your source's own Makefile (`-DNAME` and `-std=`
  lines); a missing one shows up as undeclared identifiers in one or two files.
- `-fsigned-char` is required: the code base assumes a signed `char`, and arm64 Linux defaults to unsigned.
- Third-party headers that are named `<mysql/...>` in your tree but bundled for another library build should not win over
  the system ones: put the system folder first on the include path (a symlink folder named `mysql` in the build tree that
  points at the Connector's header folder works).

**Check.**

    cmake -S . -B build && cmake --build build --target m2native_server_core
    nm build/core/libm2native_server_core.a | grep -E ' T _?(fdwatch|MD5Init|m2_poll_new)$'

All three symbols appear. Run `<m2native>/tests/run_all.sh` once to see the core's own self test pass on your machine.

## Step ES2: switches and database header

**What.** Replace the per-file operating system switches and the `mysql.h` include with the core's central ones.

**Where.**

1. The libthecore `stdafx.h` (search for `__USE_SELECT__`): the condition that selects the select fallback, and the
   include of `<sys/event.h>` for BSD. Windows branches stay as they are.
2. The libthecore `signal.h` (the header that has the same name as the system one and shadows it: search for
   `include_next`).
3. Every file that includes `<mysql/mysql.h>` (search with `grep -rn "mysql/mysql.h"`; typically `AsyncSQL.h` of
   libsql and the db manager header).

**How.**

1. After the system includes of the non-Windows branch add `#include <m2native/platform_switch.h>` and ask the core instead
   of the compiler:

       #include <m2native/platform_switch.h>
       #if !defined(M2_POLL_KQUEUE) && !defined(M2_POLL_EPOLL)
       #define __USE_SELECT__
       #endif
       ...
       #ifdef M2_POLL_KQUEUE
       #include <sys/event.h>
       #endif

   Your own `epoll` or `SIOCOUTQ` includes for Linux stay under `__linux__`.
2. The shadowing `signal.h` must hand over to the system one on macOS too. Extend the existing guard (Linux only in many
   trees) to `|| (defined(__APPLE__) && !defined(_USER_SIGNAL_H))`, using `#include_next <signal.h>`.
3. Replace the include by `#include <m2native/mysql_compat.h>`. It finds the header of MariaDB Connector/C or libmysqlclient
   and declares `my_bool` for MySQL 8 headers.

**Check.** `grep -rn "mysql/mysql.h" <server folder>` lists no file outside `mysql_compat.h`'s own folder. A build of
`libthecore` and `libsql` compiles `stdafx.h` without `sys/event.h` or `signal.h` errors.

## Step ES3a: semaphore

**What.** macOS has no unnamed POSIX semaphores, so the engine's `sem_t` based class fails there. Keep the class and its
interface, and give its methods bodies on `m2_sem` (`sync.h`).

**Where.** The semaphore class of libsql (search for `class CSemaphore` or `sem_init`); the callers stay unchanged.

**How.** The header holds an `m2_sem` instead of `sem_t`; `Initialize` calls `m2_sem_init(&s, 0)`, `Wait` calls
`m2_sem_wait`, `Release(n)` calls `m2_sem_post(&s, n)`, `Clear` and `Destroy` call `m2_sem_close` and then
`m2_sem_destroy`. A complete example for the classic interface (`Initialize`, `Clear`, `Destroy`, `Wait`, `Release`) is
`reference/2.2.16/glue/libsql/Semaphore.{h,cpp}`; copy it if your class has the same members, otherwise adapt the member
names. Keep the file's line ends.

**Check.** `nm build/game | grep m2_sem_wait` shows the symbol once the target links (step Build).

## Step ES3b: signals

**What.** The engine's `signal.c` is replaced by `m2_signal_install`: orderly shutdown on SIGINT and SIGTERM, a crash
report with backtrace, a CPU-time watchdog, SIGUSR1 hook.

**Where.** The libthecore function `signal_setup` (also `signal_timer_enable` and `signal_timer_disable`), and the
globals the old code used: search for `tics`, `shutdowned` and the checkpoint flag.

**How.** Compile one small file instead of `signal.c` that keeps the three function names and fills `m2_signal_config`
(section `signal.h` of `docs/api/server.md`): `shutdown_flag` and `heartbeat` point at your shutdown and tick counters,
`on_stall` and `on_user1` at your own logging and core-dump functions. The example is `reference/2.2.16/glue/signal_glue.c`;
change the names of the globals and the two callbacks to yours (`grep` for them; a compile error names a missing one). The
engine's main loop must increment the heartbeat counter, as it did for its own watchdog.

If you prefer to keep `signal.c` in the list, guard its non-Windows branch with `!defined(M2NATIVE_CORE)` and define
`M2NATIVE_CORE=1` for the target, as the reference does.

**Check.** After the build: run `game` briefly and send it SIGTERM; it ends at once and does not hang
(`kill -TERM <pid>`). Send `kill -USR1 <pid>` to see your `on_user1` action.

## Step ES3c: MD5

**What.** One MD5 implementation for every platform: the engine's include of `<md5.h>` (libmd on Linux and BSD) goes,
the library header declares the same names, and the core exports them.

**Where.** The file that includes `<md5.h>` (search for `md5.h`, typically `cmd_general.cpp`).

**How.** Replace the `#if` that chooses between `<md5.h>` and the library's own header by the include of the library
header alone. The core's `alias_md5.c` provides `MD5Init`, `MD5Update`, `MD5Final`, `MD5End`, `lutil_md5_data` and
`lutil_md5_file`. Code that is written for the BSD `MD5End` already works.

**Check.** `nm build/game | grep -E ' T _?MD5Init$'` shows one symbol. On macOS the engine's own branch may already
include the library header; then there is nothing to change.

## Step W1: packet widths for x64 (only for 64-bit builds)

**What.** On i386, `long`, `time_t` and pointers are 4 bytes; on x64 Linux and macOS `long` and `time_t` are 8. A packed
packet or table that holds one of them gets a different size, and the client and the existing database no longer agree.

**Where.** Wire and table headers (search for `#pragma pack` in the `game` and `common` folders) and the places that copy
those structures with `memcpy` or print them with `%ld`.

**How.**

1. `python3 tools/scan_source.py <server folder> --category packed` lists every `long`, `unsigned long`, `time_t`,
   `size_t`, `intptr_t` and pointer declared inside a `#pragma pack` region, by file, line and struct.
2. Change each on-wire member to a fixed width (`int32_t`, `uint32_t`). Keep the width the i386 build had.
3. Fix `%ld` and `%lu` formats and arrays of such members that are indexed or copied as `long`.
4. Pin the sizes. Build a tiny program once with `-m32` on an i386-capable Linux, print `sizeof` of every packet and
   table, and write the numbers into a header of `static_assert(sizeof(T) == N, #T)` lines (own example below). Include it
   from one server source file, so a later change that moves a size fails the build.

       // packet_sizes.h, generated once from the i386 build
       static_assert(sizeof(TPacketExample) == 12, "TPacketExample");

**Check.** The x64 build compiles with the assert header included and the `packed` category lists only types you decided
to keep (fixed-width ones are not listed). A login with the original client against the server is the final check.

## Step: include case

**What.** Windows file systems ignore case, Linux and many macOS volumes do not. An include spelt differently from the file
fails there.

**Where.** `#include` lines.

**How.** `python3 tools/scan_source.py <server folder> --category include`. Each hit prints the spelling in the source and
the name on disk. Fix the include (the file name is rarely the better place to change). Backslashes in include paths are
reported too.

**Check.** The command prints `-- no findings`.

## Step Build

**What.** Compile and link `game` and `db` with the CMake file from step ES1.

**How.**

    cmake -S . -B build -DOPENSSL_ROOT_DIR=<openssl 3 prefix>
    cmake --build build -j8 -- -k 0

On macOS with Homebrew pass the keg-only prefixes (`openssl@3`, `mariadb-connector-c`) in `CMAKE_PREFIX_PATH`; a newer
OpenSSL than your source was written for may break it, so name the 3.x prefix.

**Check.**

    ls -l build/game build/db
    nm build/game | grep -E ' T _?(fdwatch|MD5Init|signal_setup|m2_sem_wait)$'

Both binaries exist and all four names are defined.

## Step: run with stackctl

**What.** Start a private database and the services as plain processes of your user.

**Where.** A folder of your own with `stack.toml` and your configuration templates.

**How.** Copy `server-native/stack/stack.example.toml`, set `command`, `cwd`, `port` and `vars` for your `db`, `auth`,
and `game` processes, and write your configuration files as templates with `{{placeholders}}` (`server-native/stack/README.md`
lists the keys: database host, port, user, password, port of the service and your own `vars`).

    S=<m2native>/server-native/stack/stackctl
    $S -c stack.toml db init
    $S -c stack.toml db import -d account <your schema folder or files>
    $S -c stack.toml db import -d player <...>
    $S -c stack.toml start
    $S -c stack.toml status

Schemas and start data are yours; `db import` takes any `.sql` and `.sql.gz` files, a folder sorted by name.

**Check.** `status` lists the services as running and exits 0 (exit code 3 when something is stopped). `logs <service> -n 50`
shows the start-up lines of the server. A login with your client is the real test. `stop` ends the stack.

## What was verified

Followed on a foreign server source (scratch copy outside this repository): ES1, ES2, ES3a, ES3b,
ES3c and the build. `libthecore`, `libsql`, `libgame`, `libpoly`, Lua, Crypto++, `db` and `game` compiled and linked on macOS
arm64 with the core aliases on; the `nm` check above passed; `scan_source.py` found no include mismatch there and 122
`packed` hits (step W1). Not done: starting the servers, a login, W1 edits and a Linux build.

## Problems and what to do

Messages of `stackctl` and of the private database are in `troubleshooting.md`; this table covers the adaptation.

| Message | Cause | Remedy |
|---|---|---|
| `'m2native/platform_switch.h' file not found` in `libsql` or `libgame` | Core include folder not on that target | Link the shared interface target of step ES1 into every library. |
| Undeclared `APPLY_*` or other source identifiers in one or two files | A preprocessor definition of your Makefile is missing | Copy the `-D` lines of the Makefile of that target. |
| `chained comparison` and similar errors | Newer compilers promote old warnings to errors | Add the matching `-Wno-...` option, as your Makefile does with `-w`. |
| Undefined symbol `fdwatch_...` | Your code calls a function the aliases do not export | Add a one-line wrapper in your tree that calls the matching `m2_poll_*` function. |
| Undefined `tics`, `shutdowned` or `core_dump` in the signal glue | Your globals are named differently | Use your names in the glue file. |
| `signal.h` errors on macOS | The shadowing header does not hand over to the system one | Step ES2, item 2. |
| Many `unsigned char` problems on arm64 Linux | `-fsigned-char` missing | Step ES1. |
| Whole files show as changed | CRLF was converted | Re-edit keeping line ends. |
| `db init` fails | MariaDB server not found | Set `basedir` in `stack.toml` or `$M2NATIVE_MARIADB_BASEDIR`. |
