<!-- SPDX-License-Identifier: MIT -->
# Reference adaptation: 2.2.16

One worked example of the integration points ES1 to ES3 (server). It targets the public 2.2.16 line of the Tieru
playerbot overlay on top of an engine package you bring yourself. This folder contains no engine file and no game data;
the patches carry at most one context line per hunk side and only add calls into the core
(`server-native/core`) or guard code the core replaces. Other sources can follow the same steps in the integration guide;
adaptations for them are welcome as contributions and are not maintained here.

## What the base is

| Part | What | How to obtain | Check |
|---|---|---|---|
| `tieru-overlay` | Port scripts, containers and client root of the 2.2.16 overlay, MIT | public Git repository, commit `e066dcf037fde42ef17d12b451786811ea7502a0` (`fetch_base.py` fetches it) | SHA-256 of the `git archive` tar: `cc5ddce2...8da4` |
| `tieru-server-update` | Server update archive of release v2.2.16 (50 731 387 bytes): the engine files that the overlay changes, already ported, plus the playerbot overlay sources | `fetch_base.py` downloads it from the release of the same repository | SHA-256 of the archive: `6ad6a267...6054` |
| `engine-r41023` | The engine package "Mt2009 r41023" (server folder with `__REVISION__` = 41023) | you bring it (`--engine <archive-or-folder>`); it is not distributed here and no public source is known | `__REVISION__` must read `41023`; the files the patches touch are checked by `files.sha256.tsv` |

`base.tsv` has one row per part.

## Layout

| Path | Content |
|---|---|
| `base.tsv` | the three parts above |
| `files.sha256.tsv` | SHA-256 (line ends normalised to LF) of every file a patch touches or the reference replaces, relative to the server folder |
| `patches/server/ES2-switch.patch` | platform switches and database header: `platform_switch.h` in `libthecore/include/stdafx.h`, `include_next` for macOS in `libthecore/include/signal.h`, `mysql_compat.h` in `libsql/AsyncSQL.h` and `db/src/DBManager.h` |
| `patches/server/ES3-sync-signal-md5.patch` | signals and MD5: the engine's signal code leaves the build when the core is on (`M2NATIVE_CORE`), `cmd_general.cpp` takes MD5 from the library path the core replaces |
| `cmake/server-files.cmake` | ES1, the file list: libthecore without `fdwatch.c` and `xmd5.c` (the core exports their function names), the signal glue, the core and `M2NATIVE_CORE` |
| `glue/signal_glue.c` | maps `signal_setup` of libthecore onto `m2_signal_install` |
| `glue/libsql/Semaphore.{h,cpp}`, `replace.tsv` | ES3 semaphore: `CSemaphore` on `m2_sem`; `prepare_source.py` copies these over the engine's two files (unnamed POSIX semaphores do not exist on macOS) |
| `scan-known.tsv` | the places `tools/scan_source.py` reports in the prepared server folder (file, category, match and number of hits; names and paths only, no source text) |

## Use

    python3 tools/fetch_base.py --dest work/base --engine /path/to/your-engine-package
    python3 tools/prepare_source.py --base work/base --out work/source

`fetch_base.py` downloads the overlay and the update archive, so run it only where you accept those downloads. Python
3.12 or later. `prepare_source.py` lays the update archive over the engine, copies the overlay, verifies `files.sha256.tsv`
(a changed file stops the run), applies the replacement files and then each patch with `patch -p1` after a `--dry-run`
(files with CRLF line ends are patched as LF and written back as CRLF), and adds `m2native-reference/` with the
file list and glue. Then include `m2native-reference/cmake/server-files.cmake` from your own CMake file; the integration
guide describes the calls.

## What is verified

- The two patches apply cleanly (`patch --dry-run` and real) to the files of the server update archive
  (SHA-256 above, extracted into an empty folder): `libthecore/include/stdafx.h`, `libthecore/include/signal.h`,
  `libthecore/src/signal.c`, `game/src/cmd_general.cpp`. These four and `fdwatch.c` have verified checksums.
- The semaphore glue builds and passes a thread test against the core.
- The tools are tested on small synthetic trees (`tests/python/test_reference.py`).
- The scan of the prepared server folder reports only the places in `scan-known.tsv`:
  `python3 tools/scan_source.py work/source/server --known reference/2.2.16/scan-known.tsv` (exit status 1 and a list
  when a place is new). Made with the engine as imported in MT2009 PLUS 2.12.0, so the rows of the two unverified
  header files may differ for a pristine r41023 package.

## What is not verified

- `libsql/AsyncSQL.h`, `db/src/DBManager.h`, `libsql/Semaphore.{h,cpp}` and `libthecore/src/xmd5.c` are not in the update archive.
  They are marked `unverified` in `files.sha256.tsv`; the hunks for the first two were made against the imported
  MT2009 PLUS 2.12.0 text of those files, which may differ from a pristine r41023 package. Add checksums from an
  original r41023 package when one is at hand.
- A full build and start of the server (engine-only files are missing here): not done. The Windows server build is not
  verified: the core's WSAPoll backend passes its self test there, while `signal.c` keeps its Windows stubs and `stackctl`
  on Windows is not verified yet.
- Link-time checks of `xmd5.h` against the exported MD5 function names need the full engine.

## Client

Blocked. A reference for the client integration points needs a public client source for 2.2.16. The release of the
overlay repository offers the client update archive 2.0.34 (96 342 920 bytes, SHA-256
`ebdb2d03...0620`); its contents are eight files: two pack archives with index files, the client executable, a batch
and a PowerShell script and a text file. It contains no C++ source, no project files and no headers. Without
a client source there is no base to patch, so no client reference patches are provided and none are invented here.
