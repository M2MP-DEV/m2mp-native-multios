<!-- SPDX-License-Identifier: MIT -->
# Reference adaptation: client (MartySama 5.9 base)

The worked example of the client integration points EC1 to EC7 (`docs/integrate-client.md`). The 2.2.16 line has no
public client source (see `reference/2.2.16/README.md`, section "Client"), so the client reference targets a client
source you bring yourself: the client of the "MartySama 5.9" package. This folder contains no file of that source and
no game data; the patches carry at most one context line per hunk side and add no foreign lines.

**Status:** work in progress. The layout, the identity check and the tooling are in place; the patches for EC2 to EC7
and the file list (EC1) follow step by step. Until then `prepare_source.py --client` lays out and verifies the base and
applies no patch.

## What the base is

| Part | What | How to obtain | Check |
|---|---|---|---|
| `martysama-5.9-client` | the client source folder (`Srcs/Client` with `UserInterface/`, `EterLib/` and the other libraries) of the package "FULL MartySama 5.9 DX9Ex", RAR archive of 4 404 101 594 bytes | you bring it; it is not distributed here and nothing downloads it | SHA-256 of the archive `bc2899382bad27ef1be1e11fbb537440f2f62be1cb5311cb5a7d37de6e5a352c`; after extraction, `files.sha256.tsv` |

`base.tsv` has the row. The license of that package is unclear, so nothing of it goes into this project: credits
only, and the patches are written so that they carry none of its lines beyond the one context line per hunk side.

## Layout

| Path | Content |
|---|---|
| `base.tsv` | the base above |
| `files.sha256.tsv` | SHA-256 (line ends normalised to LF) of four identity files and, as patches are added, of every file a patch touches, relative to the client folder |
| `patches/client/` | one patch per integration point, named after it (`EC2-…patch`); none yet |
| `cmake/` | the file list of the reference client (EC1); not yet |

## Use

Check the archive, extract it with a tool of your choice, then:

    shasum -a 256 "FULL #MartySama 5.9 DX9Ex.rar"
    python3 tools/prepare_source.py --client /path/to/extracted/package --out work/client-source

`prepare_source.py` finds the folder that holds `UserInterface/UserInterface.cpp` and `EterLib/`, copies it to
`work/client-source/client`, verifies `files.sha256.tsv` (a changed or missing file stops the run) and applies the
patches with `patch -p1` after a `--dry-run` (CRLF files are patched as LF and written back as CRLF). `--base` and
`--client` can be given together; the server then lands in `server/` of the same folder.

## What is verified

- The identity checksums match the client source folder (`Srcs/Client`) of the archive above.
- The tooling is tested on small synthetic trees (`tests/python/test_reference.py`).

## What is not verified

- No patch, no build: the client of this base is not built from it yet. Windows parts stay open until the Windows
  build of the platform layer is done.
