# Vendored third-party code

Everything here is compiled into `bin/japanosint` from source. Versions below
are read from the version macros in the vendored files themselves.

| Library | Version | Files | Upstream | Licence |
| --- | --- | --- | --- | --- |
| SQLite (amalgamation) | 3.49.2 (`SQLITE_VERSION` in `sqlite3.h`) | `sqlite3.c`, `sqlite3.h` | https://www.sqlite.org/download.html | Public domain |
| sqlite-vec (amalgamation) | v0.1.9 (`SQLITE_VEC_VERSION` in `sqlite-vec.h`) | `sqlite-vec.c`, `sqlite-vec.h` | https://github.com/asg017/sqlite-vec | MIT or Apache-2.0 (`sqlite-vec.LICENSE-MIT`, `sqlite-vec.LICENSE-APACHE`) |
| cJSON | 1.7.18 (`CJSON_VERSION_*` in `cJSON.h`) | `cJSON.c`, `cJSON.h` | https://github.com/DaveGamble/cJSON | MIT |
| picohttpparser | `master` as fetched 2026-12-06 (the project has no version macro) | `picohttpparser.c`, `picohttpparser.h` | https://github.com/h2o/picohttpparser | MIT (or the Perl licence; the MIT text is kept in the header of `picohttpparser.c`) |

## Licence status

Every library here is permissively licensed (public domain / MIT / Apache-2.0)
and may be compiled into a proprietary binary provided each licence notice is
kept: cJSON's and picohttpparser's MIT notices are in the headers of their `.c`
files, sqlite-vec's are in `sqlite-vec.LICENSE-MIT` / `-APACHE`.

The HTTP/1.1 server (`core/httpsrv.{c,h}`) is not vendored: it is original code
written for this tree from RFC 9110/9112 and POSIX. It uses picohttpparser only
to parse the request head. (It replaced Mongoose, which is GPLv2-or-commercial
and conflicted with the project's proprietary licence; nothing of Mongoose
remains in the tree.)

## How these are built

`native/Makefile` compiles each as its own rule (not under the tree's
`-Wall -Wextra` flags, since it is not our code), with the hardening flags in
`HARDEN_CFLAGS` so the PIE link works. `sqlite3.c` takes the `SQLITE_DEFS`
(FTS5, RTREE, JSON1, math functions, `THREADSAFE=1`); `sqlite-vec.c` is built
`-DSQLITE_CORE` so it calls the linked SQLite directly.

## How to update one

1. Download the new release from the upstream URL above (for SQLite, the
   amalgamation zip; for sqlite-vec, the amalgamation release asset).
2. Replace the files in this directory and re-check the version macro against the
   table, then update the table.
3. Do not hand-edit vendored sources. If a local patch is unavoidable, record it
   here with the reason.
4. `make` (must stay at 0 warnings for our own code), then `make selftest unit`.
   For SQLite also confirm `PRAGMA compile_options` still shows FTS5/RTREE, and
   run `make fuzz-smoke` if a parser-facing library changed.
5. If the version changed, note it in the commit message.

llama.cpp runtime libraries live in `native/llama/` (not here) and are tracked
separately; see `.gitignore` for the soname-alias workaround.
