# Whole-system audit, 2027-01-01

Measured at `5f328e80` (main) by eight parallel read-only auditors: build and gates,
engine correctness, API and security, hand-written collectors, the generated
catalogue, architecture, performance, and unfinished work / client / iOS / deploy.
Nothing in the tree was changed. Each item says how it is known:

- **confirmed**: the code path was read, or the command was run
- **plausible**: inferred, not read end to end or not measured
- **estimated**: a size or saving computed from counts, not measured

Six items were re-read by the coordinating session after the auditors reported:
A1, A2 (`scheduler.c:48-55`, `:94-98`), A5 (`hpengine.c:9105-9108`), B1
(`wifi_lookup.c:27-35`), B4 (the register-endpoint table) and D1
(`worldmobapi.c:293-301`). The rest stands on the auditor's own reading.

Limits: no upstream was probed. Unit tests did not finish (119 of 272 ran, 0
failures, stopped at a 20-minute cap). The security pass did not read every
handler end to end; cross-tenant checks were spot checks.

## State of the tree

| Check | Result |
|---|---|
| `make -j4` | 225 s, 2,232 compiles, 0 warnings |
| Registry / static count | 294,464 / 294,416, equal to CLAUDE.md and the floor files |
| selftest, hptest, authtest, pagewalktest, htmlparsetest, rsstest, gtfsrttest | pass |
| lint-sources, source-floor, registry-floor, audit-sources, collectors-def-check, static-cadence-check | pass |
| Concurrency gate at 1.0 | pass, worst health latency 0.036 s |
| Manifest pagination (`audit_batch_pagination`) | **fail**: `JO101_JSHIS_MESHSEARCH` |
| Client: eslint, vitest (614 tests), vite build | pass |
| Main CI | **red** on the pagination step and the macOS unit job; nightly-macos red for at least 4 nights |

## Fix

### A. Engine: what the scheduler records about a failed fetch (rules 1, 1b, 2)

1. **A dead hpengine row is recorded as healthy (confirmed).** `count_emit`
   (`core/scheduler.c:48-55`) only excludes `collector-*-notice`, so the engine's
   `collector-fetch-failure` counts as a record, and `hp_run` returns 0 on a page-1
   401/403/404/429. The row gets fetch_log "ok", `status='online'`,
   `last_success=now`, `consecutive_failures=0`. It never backs off and is never
   marked down. The pivot path already does this correctly
   (`core/osint_dispatch.c:911-922`). Fix: one `intel_item_is_disclosure()`
   predicate; status is "error" when the only thing emitted is a fetch-failure.
2. **A bespoke collector returning 0 after every host refused is silent
   (confirmed).** `run_status` returns "ok" on `rc >= 0` (`core/scheduler.c:96`),
   so the run is `records=0 stored=0 rc=0` with no notice. Fix: disclose when
   `n == 0 && hosts > 0 && hosts_ok == 0`, reusing `refused_by_status()` so a
   404/410 stays an honest empty.
3. **A `window_days` row advances past a window it did not finish (confirmed).**
   `lib/hpengine.c:9188-9190` looks at page 1 only; a 503 on page 3 of a backfill
   window loses the rest of that window for good. Fix:
   `served &&= !failed_midwalk && !st.truncated`.
4. **A fetch-failure record is never retired on recovery (confirmed).**
   `core/sourceapi.c:313,468` reports "failing" while any such record exists.
   Fix: supersede `<id>|fetch-failure:*` on a successful run.
5. **Offset paging multiplies instead of accumulating (confirmed).**
   `lib/hpengine.c:9105-9108`: without `page_size`, the step is this page's
   record count times the page number. Pages of 100, 80, 100 give offsets 0, 100,
   160, 300; records 260-299 are skipped with no trace. Fix: a running offset.
6. **`page_resume` discards the cycle position on a mid-walk failure
   (confirmed).** `lib/hpengine.c:9221-9241`. A persistently failing page N means
   nothing after N is ever read.
7. **Charsets are guessed, never read (confirmed).** `lib/rss_atom.c:473-491`,
   `lib/hpengine.c:1226-1228`, `lib/feedlib.c:115`. GBK, Big5, EUC-KR and CP1251
   feeds are stored as wrong text. Fix: one `jo_body_to_utf8()` reading
   Content-Type, the XML prolog and `<meta charset>`.
8. **Retry-After capped at 60 s host-wide; a 429 is retried inside the request
   (confirmed).** `core/hostgate.c:46,580`, `core/httpclient.c:1588`.
9. **RSS items default to language "ja" (confirmed).** `lib/rss_atom.c:706`.
10. Lower: binary page hash stops at the first NUL (`lib/hpengine.c:8678`); a sink
    refusal is tallied as a shape drop (`lib/jsonlist.c:1012`); a legitimate 302
    under strict no-follow is retried (`core/httpclient.c:1587`); quiet
    out-of-memory paths (`lib/hpengine.c:8043`, `lib/csv.c:168`,
    `core/httpclient.c:1288`); hrefs over 2,047 bytes are fetched truncated
    (`lib/hpengine.c:8146`).

### B. Hand-written collectors (rules 1 and 2)

1. **Wrong hard-coded vendor table emitted as data (confirmed).**
   `collectors/sources/wifi_lookup.c:27-35`: `DC:A6:32` as "Apple" is Raspberry
   Pi, `3C:5A:B4` as "Apple" is Google. Delete the table.
2. **Invented defaults in 25 Overpass collectors (confirmed).** e.g.
   `koban_map.c:57` `opening_hours` "24/7", `aed_map.c:35` `access` "public",
   `hi_net.c:52` `operator` "NIED" when the tag is absent.
3. **Refusals read as honest empty (confirmed).** Ten `cyi_*` collectors return 0
   on any 4xx (`cyi_asrank_asn.c:38` and nine more, plus
   `cyi_pdns_mnemonic.c:295`); also `mac_vendor_lookup.c:42`,
   `ip_geolocation.c:54` (plain http), `trademark_search.c:91,122`,
   `av_adsbdb.c:82,215,238`, `soc_news_media.c:309`, `sanctions_world.c:470`.
   `global_icij.c`, `wikimedia_commons_jp.c` and `reg_ro.c` always return 0.
   Fix: `jo_fail_rc(status, 1)`, already used in 128 files.
4. **`social_search.c` posts to live register endpoints (plausible for the
   effect, confirmed for the code).** `holehe_sites[]` (`:43-65`) sends the
   target's email with a dummy username and password to Discord, Spotify and
   Tumblr signup; a 200 would be an account creation. The POST body also inserts
   the email unencoded (`:124`). Drop the register rows; build bodies with cJSON.
5. **Silent credential gates (confirmed).** `dehashed_search.c:105`,
   `wifi_lookup.c:139`, `reg_ro.c:131` skip without `jo_needs_credential`.
6. **Limit with no paging and no notice (confirmed).** 63 files, e.g.
   `gbizinfo.c:100` (`limit=10`), `reg_il_data.c:137`, `reg_sg_data.c:95`,
   `sanc_ris_austria.c:114` (page 1 of 50 only).
7. **Hard caps in code (confirmed).** `people_finder.c:208,290,333`,
   `geocoding.c:148`, `pastebin_monitor.c:151`, `soc_aggregators.c:63`,
   `sanc_us_trade_csl.c:84,95`.
8. **98 Overpass collectors drop every tag they did not hand-pick (confirmed).**
9. **Frozen dates (confirmed).** `od_stats_pt_ine.c:17` (`S7A2023`),
   `fr_feeds_batch50.c:1373` (`2026-10`).
10. Lower: `email_reputation.c:138-141` maps a string to typed-in scores; 8 direct
    `getenv` in 5 pod files.

### C. Generated catalogue

1. **3,508 Socrata tables are read twice a week (measured).** Batch 74
   re-registered datasets batches 66/67 and hand rows already read, differing
   only in `$limit`. A further 464 datasets sit on alias hosts (681 excess rows).
2. **The CKAN duplicate lint is host-exact (measured).** 85 pairs differ only by
   `www.`; 219 more share a resource across alias hosts; 116 ArcGIS layers are
   read by two scheduled rows; 157 spelling-only twin groups.
   Items 1 and 2 are rule 1b removals: owner's decision plus an evidence TSV.
3. **36 of 265 `key_env` rows never send the key (measured).**
   `ETHERSCAN_ACCOUNT_BALANCE` (`hp3_corp.c:219`) sends `apikey=YourApiKeyToken`;
   11 rows carry a literal key in the URL.
4. **58 rows with a frozen year in a date parameter (measured)**, e.g.
   `UNCOMTRADE_ARMS_AMMO_EXP` (`period=2022`).
5. **295 scheduled rows with a URL limit and no paging (measured)**; 170 are WFS
   `count=`/`maxFeatures=`.
6. **1,794 pivots without a route-type label (measured)**, mostly batch 95.
7. Two batch 102 rows look like pivots scheduled by mistake:
   `JO102_JPLIC_JICPA_CPA_SEARCH`, `JO102_JPLIC_BENRISHI_NAVI_PATENT`.
8. 23 ids listed in two `removed-sources` TSVs are registered again; batches 31,
   54 and 56 have no verified-sources TSV.

### D. Security (no critical or high finding)

1. **Host allow-list bypass in `/api/world/cameras/resolve` (medium,
   confirmed).** `core/worldmobapi.c:293-301` ends the host at the first `:` and
   ignores userinfo, so `https://skylinewebcams.com:x@other.example/p` passes
   while curl connects to `other.example`. Any signed-in user can make the server
   fetch an arbitrary public URL. Fix: parse with `curl_url`, refuse `@`, use
   `http_request_strict`.
2. **Egress proxy drops the per-connection address check (medium, plausible).**
   `core/httpclient.c:205-210`. `cameraproxy.c:150-162` has the opposite problem:
   no proxy exemption.
3. **HS256 admitted while JWKS has not loaded (medium/low, plausible).**
   `core/auth.c:480-490`.
4. **Unchecked `RAND_bytes` in about a dozen id generators; the search stream key
   falls back to unseeded `rand()` (low, confirmed).** `core/searchapi.c:21`.
5. Lower: SSE slots are global (64); the stream capability travels in the query
   string; `launch.sh:350` lists two settings nothing reads.

Found sound: route gate, JWT validation, cookie flags and CSRF, CORS,
forwarded-for trust, the HTTP parser, DB explorer SQL, subprocess spawning, the
camera proxy, prompt fencing, the systemd unit and Docker user.

### E. CI

1. **Main is red (confirmed).** `JO101_JSHIS_MESHSEARCH`
   (`docs/candidate-sources-batch101.jpdisaster.txt:20`) carries `limit=100` with
   no pagination declaration. PR #190 claims to fix it and the macOS job.
2. Because steps have no `if: always()`, the concurrency gate did not run on main.
3. Four recent main push runs show `cancelled` although the workflow says main is
   never cancelled.
4. Two UNMEASURED ledger rows (`JVN_VULN_LIST`, `ME_DATAGOV_CATALOGUE`) expire
   about 2027-02-02 and will then fail the pagination step.

## Finish

| Item | State |
|---|---|
| Production route for the web UI | Missing: no static handler, no proxy config, Dockerfile ignores `client/` |
| Backup and restore of the SQLite DB | Missing |
| `/ws` | Never implemented (`core/httpd.c:6726`); web and iOS socket clients are switched off |
| `hp_run` split plan | Not done for the engine (`hp_run_body` is 2,340 lines); MapView partly done |
| Storage plan (one writer, split DBs) | Not started |
| Crawler plan | Partly landed; status table stale |
| `dam_water_level.c` | Registered, emits "not implemented" |
| `/api/admin/restart` | 501 by design; `AdminPage.jsx:1495` still renders the control |
| OPEN_ITEMS C2, C3, E5, D2-D4 | Open per the doc, not re-measured |
| Tests | 82 of 1,076 collector files, 6 of 15 pods, no iOS test target |
| Docs | `README.md:120-126` wrong about iOS targets; `docs/osintsaas-port-audit-2026-12-07.tsv` still says DEFECT on 4 fixed rows; `SOURCE_REALITY_REPORT.md` covers 0.4% of the registry |
| GitHub | PRs #172 and #168 are 9-10 days old; 138 remote branches against 3 open PRs |

## Optimize

1. **Layer GeoJSON paging is quadratic (confirmed).** `core/dataapi.c:322` pages
   by `LIMIT/OFFSET` with a fresh `COUNT(*)` per page, and the client loops over
   every page. Keyset paging on `rowid`.
2. **Per-source aggregates by full scan in four places (confirmed).**
   `source_aggs.c:82-90`, `intelapi.c:1106`, `miscapi.c:503,579`,
   `sourceindexapi.c:115`. One delta-maintained counts table.
3. **No conditional requests anywhere (confirmed).** `lib/hpengine.c:7178`.
   ETag/Last-Modified on page 1; a 304 must never read as empty.
4. **Vector search is brute force over float32 in one partition (design
   confirmed, sizes estimated).** `lib/vecindex.c:334-340`. The embedder's
   ceiling (1.44M rows a day) is below ingest.
5. **Host concentration (counts confirmed, capacity plausible).** The top 8
   hosts hold about 140k rows behind a per-host cap of 2. A per-host ready queue
   and a "days to drain" figure in the minute log.
6. **Filtered item feed has no matching index and runs on the event loop
   (confirmed).** `core/intelapi.c:303-311`.
7. **A new SQLite connection per off-loop request, 64 MB cache each
   (confirmed).** `core/db.c:1085`.
8. **Trust-score rebuild scans 30 days of `fetch_log` every 300 s (confirmed
   query).** `core/source_trust.c:88-95`.
9. Lower: no gzip in the embedded server; `PRAGMA optimize` only at boot; no
   VACUUM; likely duplicate tenant-prefixed indexes on `intel_items` (needs
   `dbstat`).
10. **CI time (measured).** `lint_sources.py` and `static_cadence_sweep.py` are
    18.2 of build-and-test's 22.5 minutes, both single-threaded full re-parses;
    the lint runs twice per job. Each unit test relinks about 450 MB of tables
    (about 10 s per test over 272 tests and 12 shards); TSan is the critical path
    at 106 minutes. A per-file cache or process pool for the lint, and one shared
    object for the tables.
11. Client: MapPage chunk 2.23 MB, no manual chunking, production source maps on,
    four dependencies never imported.

## Unify and simplify

1. **Bulk platform rows as data, not C (estimated).** Five platforms (CKAN
   datastore 133,164 rows, Socrata, ArcGIS, Opendatasoft, WFS) are about 197,600
   rows, 70% of the hpengine rows. A compact member table per platform, expanded
   at load as `platform_families.c` already does, saves an estimated 200 MB of
   the 345 MB of table C, shrinks the 458 MB binary, and makes the duplicates in
   C1/C2 structurally impossible through one key (platform, canonical host,
   resource). Largest payoff, largest risk: the floors and lints must be
   re-pointed.
2. **One run verdict.** `run_status` (scheduler) and `refused_by_status`
   (dispatch) overlap and disagree; one disclosure predicate and one verdict
   function fix A1 and A2 at the root.
3. **Routing stated twice.** `core/httpd.c` `fn()` is about 3,500 lines beside
   the `core/routes.c` table. Give each route row a handler pointer and captured
   parameters; this removes 39 method checks, 39 tenant re-resolves, 26 inline
   operator checks.
4. **API helpers.** 12 private error helpers with four signatures, 6 `role_rank`
   copies, 14 body-copy blocks, about 14 UUID generators, 39 `atoi` on
   `limit`/`offset`.
5. **What a pivot accepts lives in four places**: `route_types.c`,
   `route_labels.def`, `source_accepts.c`, `source_def.accepts`. One `.def`.
6. **Source metadata overlay.** `source_registry.gen.c` is hand-edited despite
   its name and restates fields `source_def` has. `credtab.c` (137 hand rows) is
   missing real credentials collectors read (`CENSYS_API_ID`, `FRED_KEY`,
   `FINNHUB_KEY`, `BINARYEDGE_API_KEY`, `AISSTREAM_KEY`); generate it.
7. **`static_cadence.def` is 72% redundant (measured)**: 115,969 of 160,268
   lines restate the row's own interval. Emit deltas only.
8. **Overpass: 98 files, 7,224 lines** into one table with full-tag passthrough;
   this removes B2 and B8 together.
9. **222 single-GET JSON collectors (25,719 lines)** are candidates for hpengine
   rows; 64 local fetch wrappers, 7 RSS macro definitions, 10 CSV splitters.
10. **Duplicate utilities (measured):** at least 8 URL-encoders in core/lib plus
    14 in collectors, 8 haversines, about 13 FNV-1a hashes, 4 ISO parsers, 769
    raw `sqlite3_prepare_v2` beside a nearly unused `dbutil.h`.
11. **User-agent strings:** 509 hard-coded outside `host_agents.def`, about 497
    per-row in hp tables.
12. **Repo bulk (measured):** `docs/` is about 532 MB tracked. Ten dated
    `static-cadence-<date>.tsv` snapshots are 247 MB; 364 candidate manifests are
    151 MB and duplicate the shipped C. Keep the latest snapshot.
13. **CLAUDE.md:** the 7,200-character source-count history paragraph belongs in
    `docs/SOURCE_COUNT_LEDGER.md`, by the file's own rule.
14. **Tools:** 106 scripts; 8 referenced nowhere, 22 only in docs prose. A
    `make ci-local` target listing CI's offline steps would have caught E1
    before merge.

## Suggested order

1. Merge the CI fix (E1), then add `if: always()` so one failure does not hide
   other gates.
2. A1-A6: the scheduler and paging defects. They decide whether everything else
   the system reports about its sources is true.
3. B1-B5 and D1: small, local, confirmed.
4. C1-C2 with the owner's decision; extend the duplicate lint to Socrata, ArcGIS,
   Opendatasoft, WFS and to `www.`/alias hosts.
5. Backup/restore and the production web route.
6. Optimize 1, 2, 6, 10: low risk, measured cost.
7. The structural moves (unify 1, 3), last and one at a time.
