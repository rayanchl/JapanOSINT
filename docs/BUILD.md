# Building, testing and CI

The product is a single C binary: `native/bin/japanosint`. Everything below is
about producing and trusting it.

---

## 1. Prerequisites

| Need | Debian/Ubuntu | macOS (Homebrew) |
|---|---|---|
| libcurl (**with WebSocket support**) | `libcurl4-openssl-dev` | `brew install curl` — Apple's shipped libcurl has no WS, `lib/ws.c` needs it, and the Makefile links keg-only Homebrew curl with an rpath when it finds it |
| OpenSSL 3 | `libssl-dev` | `brew install openssl@3` |
| MeCab + a dictionary | `libmecab-dev mecab mecab-ipadic-utf8` | `brew install mecab mecab-ipadic` |
| zlib | `zlib1g-dev` | system |
| `sqlite3` CLI — not for the build, for CLAUDE.md §4b's `select count(*) from intel_items` check and `tools/bench_concurrency_setup.sh` | `sqlite3` | system |
| `setarch` — only for `make tsan-test` / `make tsan-sched`, which need ASLR off | `util-linux` | n/a (TSan targets are Linux) |

SQLite, cJSON and picohttpparser are vendored in `native/third_party/` — do not
install them (the `sqlite3` row above is the command-line shell, not the
library). MeCab is only needed for Japanese FTS segmentation; without a
dictionary `core/fts.c` sets `g_init_failed` and Latin text still indexes, so
the build and the selftest pass but the Japanese search path is untested.

In Claude Code on the web, `.claude/hooks/session-start.sh` installs all of the
above at session start, so a web session builds without this step. The hook and
`.github/workflows/ci.yml` must keep the same list; the hook's header says which
two packages it adds beyond CI's and why.

### 1b. Runtime media decoders (optional, not needed to build)

The binary builds and runs without any of these. Each one that is missing
turns a feature OFF rather than failing, and the server says which:
`GET /api/camera-stills/capabilities` (operator-gated) reports every decoder
(`data.decoders`), the features they enable (`data.features`, each with a
`missing` hint), and how much of the stored frames they have actually reached
(`data.coverage`: "pHash on N of M", "OCR on N of M" — frames captured before a
package was installed stay unhashed). `./launch.sh preflight` prints the same
check, and `./launch.sh serve` runs it before starting the server.

| Tool | Enables | Debian/Ubuntu | macOS (Homebrew) |
|---|---|---|---|
| `ffmpeg` | RTSP/HLS camera stills (`core/ffmpeg.c`); first-choice pHash decoder for stills and media | `ffmpeg` | `brew install ffmpeg` |
| ImageMagick (`magick`/`convert`) or GraphicsMagick (`gm`) | pHash fallback when ffmpeg is absent or refuses a format (`core/media.c`) | `imagemagick` (or `graphicsmagick`) | `brew install imagemagick` (or `graphicsmagick`) |
| `tesseract` | OCR on stills and fetched images | `tesseract-ocr` | `brew install tesseract` |
| tesseract Japanese data (`jpn.traineddata`) | OCR of Japanese signage — the default `MEDIA_OCR_LANG` is `jpn+eng`; without it Japanese text OCRs as noise | `tesseract-ocr-jpn` | `brew install tesseract-lang` |

`MEDIA_NO_TOOLS=1` keeps the media module from running ImageMagick/tesseract
even when installed (capabilities reports `media_tools_disabled: true`);
`CAM_STILLS_NO_FFMPEG=1` does the same for ffmpeg on the stills path.

No face or person detection exists anywhere in this pipeline, and none of the
tools above is used for it: pHash is a 64-bit global brightness fingerprint for
"did the scene change", OCR reads text. See `core/camera_privacy.h` for which
camera channels may be indexed at all.

**No single machine runs everything in this repo.** The Makefile knows about
macOS/Homebrew, `launch.sh` sets `DYLD_LIBRARY_PATH` (macOS) while
`native/llama/` ships mostly `.so` (Linux), and `native/tests/audit/` assumes
WSL paths. A Windows checkout has no compiler at all; build under WSL.

---

## 2. Build

```sh
cd native
make -j              # -> bin/japanosint
make selftest        # DB integrity + schema object count + llama probe
make unit            # tests/unit/run.sh
make lint-sources    # mechanical checks over the collector tree
make source-count    # the real registered-source count
make clean           # removes obj/, bin/ AND every obj-* tree
```

Useful overrides:

```sh
make -j OBJ=/tmp/obj-mine BIN=/tmp/jo-mine    # private object tree (parallel agents)
make CFLAGS='-O0 -g'                          # optimisation only; see below
make asan  / make asan-test                   # AddressSanitizer build + tests
make tsan  / make tsan-test / make tsan-sched # ThreadSanitizer build + tests
```

`CFLAGS` is split deliberately. The tunable half is `?=`, so you can override
it. The correctness half — `-DJO_REPO_ROOT`, `-Ithird_party`, `-MMD -MP` — is
`override CFLAGS +=`, so a command-line `CFLAGS=` **cannot** silently delete
it. Before that split, `make CFLAGS=-O0` disabled the `.d` header-dependency
mechanism, which is the thing that guarantees a `source.h` change rebuilds
every translation unit; without it a `source_def` layout change leaves stale
objects linked against the old layout and you get garbage field reads at
runtime rather than a compile error.

The sanitizer targets each build into their **own** object tree (`obj-asan`,
`obj-tsan`) because every TU has to carry the sanitizer flag; a single object
compiled without it makes the report meaningless.

---

## 3. `JO_REPO_ROOT` — how the binary finds the repo

The binary reads files from the checkout at runtime: `core/schema.sql`, the
seven `grammars/*.gbnf` LLM grammars, `grammars/*.schema.json`, the default DB
under `data/`, and the upload/evidence/media directories. It locates them
through the compile-time constant `JO_REPO_ROOT`.

The Makefile derives it correctly and portably:

```make
REPO_ROOT := $(abspath ..)
override CFLAGS += -DJO_REPO_ROOT='"$(REPO_ROOT)"'
```

so any `make`-produced binary resolves against its own checkout. Verified: all
seven `.gbnf` files exist under `grammars/` and resolve.

**The fallback.** A TU compiled without `-DJO_REPO_ROOT` (a hand-rolled `cc`
line, an IDE index, an ad-hoc test harness) used to fall back, in twelve files,
to a path on one developer's laptop. Since 2026-12-13 there is one fallback,
in `core/reporoot.h`, included by every reader: `".."`, native/'s parent, which
is the repo root as seen from where the binary normally runs (cwd `native/`).
`core/catrust.c` and `core/breach_index.c` also honour a runtime
`$JO_REPO_ROOT` (a relocated install) before the compiled-in value. A wrong
root is still silent in one place, because:

**`grammar_load()` (`core/prompts.c`, ~line 800) caches the empty string on
failure.** A missing grammar file is cached as `""` for the process lifetime,
`llm_chat` is then called with no grammar, and the LLM happily returns
unconstrained prose that fails to parse — with no message anywhere saying "I
could not find the grammar". A wrong root is therefore permanent, silent, and
presents as "the LLM got worse". This wants a one-time `fprintf(stderr, …)` on
the miss; it is a C-side change and is not fixed here.

`JO_DB`, `JO_SCHEMA` and `JO_BREACH_DIR` override individual paths at runtime
regardless.

---

## 4. Tests

| Harness | What it is | Runs where |
|---|---|---|
| `make selftest` | `--selftest`: SQLite integrity check, schema object count, llama-server reachability probe | anywhere; llama "down" is a pass |
| `make unit` → `native/tests/unit/run.sh` | each test `#include`s the `.c` it exercises so it can reach static functions; links every object except `main.o` and the file under test | needs `obj/` (run `make` first) |
| `make hptest` | offline test of the deep-record engine (`lib/hpengine.c`); its own `http_request` stub replaces libcurl, so both house rules (truncation notices, pagination, detail hops, missing-credential-is-an-honest-empty) are asserted with no network and no key | anywhere |
| `make authtest` | offline JWT round-trip for `core/auth.c`: generates real RSA-2048 and P-256 keys, publishes them as JWKs and verifies real tokens — a wrong public key does not crash, it silently stops verifying every legitimate token | anywhere |
| `make pagewalktest` | offline test of the paging + disclosure engine (`lib/pagewalk.c`) against a scripted upstream: when we may keep asking for more, and what we must disclose when we stop | anywhere |
| `make htmlparsetest` | offline test of the HTML attribute scanner (`lib/htmlparse.c`); pins the boundary rule that keeps `data-src=` from answering a lookup for `src` | anywhere |
| `make audit-sources` | house rule 2's mechanical scan (`tests/audit_source_exhaustiveness.py`) for discarded data. Gates `collectors/sources/hp*_*.c` strictly (held at 0); reports the wider tree's heuristic count without failing on it — see `docs/SOURCE_EXHAUSTIVENESS.md` | anywhere (python3) |
| `make asan-test` / `make tsan-test` | the same unit tests under ASan / TSan | Linux |
| `make tsan-sched` | 90 s of the real scheduler worker pool under TSan | Linux (`setarch -R`) |
| `make contract` → `native/tests/contract/run.sh` | route/JSON parity of the C server against committed Node fixtures (scratch DB unless `JO_DB` is set) | needs a built binary; by hand, not a CI gate |
| `make rank-contract` → `native/tests/contract/rank_contract.sh` | `/api/intel/items` ranking/total/snippet/collapse shapes | `JO_DB` = a copy of a populated DB; by hand |
| `native/tests/contract/source_contract.py` | runs sources and judges the rows they persisted | network; by hand |
| `make bench` → `native/tests/bench/run.sh` | per-route latency table | needs a built binary; by hand |
| `make bench-sink` → `native/tests/bench/bench_sink_rewrite.c` | sink cost of re-storing an unchanged feed (`N=` records) | scratch DB; by hand |

**The contract fixtures are irreplaceable.** They were captured from
`server/src/index.js`, deleted 2026-05-17 and not recoverable from git. Treat
`native/tests/contract/*.node.json` as read-only test data. The harness used to
contain a capture branch that truncated them (`curl … > fixture || true`
truncates before curl fails); it is gone, and every fetch now writes to a temp
file that is moved into place only on success.

---

## 5. `make lint-sources`

`native/tools/lint_sources.py` (python3, stdlib only) is the mechanical
counterpart to the audit's central finding: every fix already exists somewhere
in this tree, and the dominant failure mode is that nothing notices when it is
missing elsewhere. It checks:

| Check | What it catches |
|---|---|
| `dup-id` | two `source_def`s with the same `.id` — `registry_get()` returns the first, so the second is scheduled but never dispatchable |
| `unresolved-id` | a `REGISTER_SOURCE` whose `.id` the tool could not statically resolve (makes the count a lower bound) |
| `registry-orphan` | a row in `core/source_registry.gen.c` with no implementation — a source that can never run but still appears in `/api/sources` |
| `quarantine-empty` | `return n > 0 ? 0 : -1` and casted variants — see [`pipeline.md`](./pipeline.md) §1 |
| `snprintf-guard` | `off += snprintf(buf + off, sizeof buf - off, …)` with no clamp: `off` runs past the buffer and the size argument underflows |
| `rowid-unchecked` | `sqlite3_last_insert_rowid()` read after a `sqlite3_step()` whose status was discarded |
| `geo-precision` | a collector emitting geometry with no `geo_precision` property |

It **counts macro expansion**. `RSSX()` in `collectors/sources/arxiv_feeds.c`
expands to a whole `source_def` plus its own `REGISTER_SOURCE`, so one line
there is 41 sources; the tool inlines local `.inc` includes and expands the
file's own macros before counting. A `grep -c REGISTER_SOURCE` does not, which
is how six different wrong source counts ended up committed to this repo.

It is **baselined**, in `native/tools/lint_baseline.json`. Every count in that
file is a defect that still needs fixing, not an approved exception; the check
fails only when a count goes *up*, so CI is green today and can only ratchet
down. After a batch of fixes lands, re-record the floor:

```sh
make -C native lint-baseline     # python3 tools/lint_sources.py --write-baseline
```

---

## 6. Candidate sources (batch 14)

Batch 14's 1,001 unverified `csrc14_*` candidates were probed and promoted long
ago (594 PASS became `vsrc14_*`; rejects are kept in
`docs/rejected-sources-batch14.tsv`). No `csrc14_*` file remains, and the
`verify-candidates` / `regen-candidates` targets that managed them have been
removed: `regen-candidates` ended in `gen_verified_sources.py --prefix csrc14
--unverified`, so running it would have registered ~1,000 never-probed sources
again. New sources go through the manifest gates in CLAUDE.md ("Batch tooling").

---

## 7. CI

`.github/workflows/ci.yml`, on every pull request and on pushes to `main`:

| Job | Runner | What it does |
|---|---|---|
| `build-and-test` | ubuntu | `make -j`, then `selftest`, `hptest`, `authtest`, `pagewalktest`, `htmlparsetest`, `rsstest`, `gtfsrttest`, every static gate (`lint-sources`, `audit-sources`, `source-floor`, `registry-floor`, `collectors-def-check`, the generated-doc checks, the manifest checks) and `tools/ci_concurrency_gate.sh` |
| `unit` | ubuntu, sharded | `make unit` |
| `thread-sanitizer`, `-source-category`, `-split` | ubuntu | unit tests under TSan |
| `asan` | ubuntu, sharded | unit tests under ASan, in an object tree of their own, because every TU must carry `-fsanitize=address` |
| `fuzz-smoke` | ubuntu | 20 s per fuzz target |
| `web-client` | ubuntu | `npm ci`, `npm run check` (ESLint, API paths, vitest), `npm run build` |
| `ios-build` | macOS | compiles the app and both extensions; no tests |
| `macos` | macOS | Homebrew deps, `make -j`, `selftest`, the unit tests except `test_s*`, and the offline engine tests |

`nightly-macos.yml` is separate. The workflow file is the authority; this table
is a summary of it.

`macos` exists because the Makefile's second half (`BREW_SSL`, `BREW_CURL`,
`ICONV_LIB`) is macOS-only and is the half the primary developer builds with
daily. It deliberately skips `lint-sources` and `audit-sources`: both are pure
python3 over the source text with no platform-dependent behaviour, and the
Ubuntu job already gates on them.

CI deliberately does not run collectors (they hit real third-party APIs), does
not start llama-server (an 11 GB model), and does not run the contract suite
(its fixtures need a DB with real intel rows). A CI that is red for unrelated
reasons is a CI nobody looks at.

---

## 8. Running it

`./launch.sh up` from the repo root: freeze stale processes → incremental build
→ server pod → llama pod → suggest-llama pod → status. `./launch.sh tags`
prints every knob. A failed build is now fatal there — it used to discard
`make`'s exit status and fall back to `[ -x "$BIN" ]`, and a *stale* binary is
still executable, so a broken compile booted the previous build under a green
"build green" line (an entire audit was once run against a 40-minute-stale
binary that way).

**Client on another origin.** When the web client is built with
`VITE_API_HOST` (served from a CDN or any origin other than the API), start the
server with that origin on an explicit allow-list:

```sh
JO_CORS_ORIGINS=https://app.example.com,https://staging.example.com
```

Each entry is `scheme://host[:port]`; `*` and `null` are refused. A listed
origin is reflected in `Access-Control-Allow-Origin` with `Vary: Origin`, and
OPTIONS preflights are answered before the auth gate. Unset (the default), the
server sends no CORS headers — right for the same-origin deployment.
API calls authenticate with a bearer header. The one cookie is the httpOnly
refresh token, read only by the `/api/auth/` routes, and only those send
`Access-Control-Allow-Credentials`, to a listed origin. See `native/core/cors.h`.
