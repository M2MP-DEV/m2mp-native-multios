<!-- SPDX-License-Identifier: MIT -->
# Server core API

Headers in `server-native/core/include/m2native/`, sources in `server-native/core/src/`, CMake target `m2native::server_core`
(static library, C99, no dependency besides pthreads). `M2NATIVE_API_VERSION` (in `platform_switch.h`) is raised on
incompatible changes; the current value is 1. All headers are usable from C and C++.

    add_subdirectory(<path>/server-native/core)
    target_link_libraries(<your target> PRIVATE m2native::server_core)

Options: `M2NATIVE_ENGINE_ALIASES` (default OFF) also builds `alias_fdwatch.c` and `alias_md5.c`, which export the
function names of an `fdwatch`-style event loop and libmd-style MD5 so the engine's own files can leave the build.
`M2NATIVE_BUILD_TESTS` (default ON when the core is the top-level project) builds `m2native_selftest`.

Integration points (`docs/integrate-server.md` has the full list): ES1 is the source file list of the server build, ES2 the platform
switches and database header, ES3 calls to semaphore, signal, MD5 and helper functions.

## platform_switch.h (ES2)

`M2NATIVE_API_VERSION`. Exactly one of `M2_OS_WINDOWS`, `M2_OS_MACOS`, `M2_OS_LINUX`, `M2_OS_BSD` is defined, and the
polling backend `M2_POLL_KQUEUE`, `M2_POLL_EPOLL` or `M2_POLL_WSAPOLL`. `M2_EXTERN_C_BEGIN` and `M2_EXTERN_C_END`
wrap declarations for C++. Replaces per-file switches such as `__FreeBSD__` or a select fallback in an engine's `stdafx.h`.

## poll.h (ES1)

Readiness polling with the semantics of `fdwatch`: level triggered, one event per descriptor and direction, client
data per descriptor. Backends: kqueue (macOS, BSD), epoll (Linux) and WSAPoll (Windows, `M2_POLL_WSAPOLL`; descriptors
are socket handles, so `nfiles` must be larger than the highest socket handle in use).

| Function | Meaning |
|---|---|
| `m2_poll_new(nfiles)`, `m2_poll_delete` | Poller for descriptors `0..nfiles-1`. |
| `m2_poll_add(p, fd, data, rw, oneshot)` | Adds `M2_POLL_READ` or `M2_POLL_WRITE`; ignored if already set. With `oneshot` the write interest ends after its first event. |
| `m2_poll_remove(p, fd)` | Removes the interest from the kernel and forgets the data. |
| `m2_poll_forget(p, fd)` | Forgets data and interest without a kernel call (descriptor already closed). |
| `m2_poll_wait(p, timeout_us)` | Returns the event count (indexes `0..n-1`) or -1 with `errno`. Negative timeout blocks, 0 returns at once. |
| `m2_poll_check(p, fd, idx)` | `M2_POLL_READ`, `M2_POLL_WRITE`, `M2_POLL_EOF`, or 0 if the event belongs to another descriptor, was cleared, or its descriptor was removed during the loop. Callers treat 0 as "close the connection". |
| `m2_poll_clear_event(p, fd, idx)` | Invalidates an event already handled. |
| `m2_poll_event_fd`, `m2_poll_event_data` | Descriptor and client data of event `idx`. |
| `m2_poll_buffer_space(p, fd)` | Free send-buffer bytes: from the write event of this round, otherwise asked from the kernel (needed when a flush runs while a read event is handled). |
| `m2_poll_set_error_hook(fn)` | Receives misuse and kernel error messages. |

Engine aliases (`M2NATIVE_ENGINE_ALIASES`): `fdwatch_new`, `fdwatch_delete`, `fdwatch_add_fd`, `fdwatch_del_fd`,
`fdwatch_clear_fd`, `fdwatch`, `fdwatch_check_event`, `fdwatch_clear_event`, `fdwatch_get_client_data`,
`fdwatch_get_ident`, `fdwatch_get_buffer_size`. `fdwatch(w, NULL)` polls without waiting. Drop the engine's own
`fdwatch.c` from the file list; its header stays and only declares them.

## sync.h (ES3)

Counting semaphore on a mutex and condition variable (unnamed POSIX semaphores do not exist on macOS), a Windows semaphore
handle on Windows. `m2_sem_init(s, initial)`, `m2_sem_post(s, n)`, `m2_sem_wait(s)` (0 on success, 1 once closed),
`m2_sem_trywait`, `m2_sem_close` (wakes all waiters, later waits return 1), `m2_sem_destroy`. A class such as
`CSemaphore` keeps its interface and calls these in its method bodies.

## signal.h (ES3)

`m2_signal_install(&cfg)` sets handlers that use only async-signal-safe calls:

- SIGHUP, SIGINT, SIGTERM set `*shutdown_flag`; a second one ends the process at once.
- SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT append a report with a backtrace to `crash_file` (default `crash.txt`)
  and stderr, then die of the original signal. The unwinder is loaded during install, a fault inside the handler ends
  the process, and an alarm ends it after 10 seconds should the handler get stuck.
- SIGVTALRM watchdog (CPU time, `watchdog_seconds`, default 30): if `*heartbeat` is still 0 the loop stalled, `on_stall`
  runs and `abort()` follows when `*abort_on_stall` is set; otherwise the counter is reset to 0. The main loop
  increments `*heartbeat`. NULL disables the watchdog.
- SIGUSR1 calls `on_user1`; SIGCHLD reaps children; SIGPIPE and SIGALRM are ignored.

`m2_signal_timer_enable(seconds)` and `m2_signal_timer_disable()` control the watchdog timer. On Windows install does nothing.
An engine whose globals differ from the configuration fields wraps the call in a small glue file; an example in this
repository is `reference/2.2.16/glue/signal_glue.c`.

## md5.h (ES1 or ES3)

`m2_md5_init`, `m2_md5_update`, `m2_md5_final`, `m2_md5_hex(data, len, out33)`. RFC 1321; for checksums, not for security.
Aliases (`M2NATIVE_ENGINE_ALIASES`): `MD5Init`, `MD5Update`, `MD5Final`, `MD5End`, `lutil_md5_data`, `lutil_md5_file`.

## compat.h (ES3)

`m2_strlcpy`, `m2_strlcat` always; `strlcpy` and `strlcat` are mapped to them only where the system lacks them (Windows,
glibc before 2.38). Include after `<string.h>`.

## mysql_compat.h (ES2)

Include instead of `<mysql/mysql.h>`. Finds the header of MariaDB Connector/C or libmysqlclient, declares `my_bool` for
MySQL 8 headers, and offers `m2_mysql_set_reconnect(mysql, on)`.

## Tests

`m2native_selftest` covers poll on a socketpair (read, one-shot write, end of file, buffer space), semaphore across threads,
signal install (SIGUSR1, SIGTERM, a crashing child), the RFC 1321 vectors and the string helpers. Run with
`ctest` in the build folder, or `tests/run_all.sh` (needs cmake).
