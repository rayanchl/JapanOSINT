# r1 core re-audit (read-only), tree 39ffc335, scope native/core/* + registry.c

## Findings (all verified at the cited line)

### R1-01 HIGH  wal_checkpoint_pod destroys the writer-gate busy handler on the maintenance worker's connection
- collectors/pod/wal_checkpoint_pod.c:119-131 reads `PRAGMA busy_timeout` into `saved`, sets `sqlite3_busy_timeout(h, WAL_TRUNC_WAIT_MS)`, then restores `sqlite3_busy_timeout(h, saved)`.
- core/scheduler.c:1756 gives every worker connection `db_set_busy_ms(own->h, ...)`, which calls `sqlite3_busy_handler(h, db_gate_busy, ...)` (core/db.c:442). In third_party/sqlite3.c, `sqlite3_busy_handler` sets `db->busyTimeout = 0` (line 183337), and `PRAGMA busy_timeout` returns `db->busyTimeout` (line 142308).
- So `saved == 0` (not < 0, so the pod's fallback to 5000 never applies). `sqlite3_busy_timeout(h, 0)` then clears the handler. After the first checkpoint run, that maintenance-lane connection (2 workers, which run every pod) has NO busy handler. Any write it makes while another connection holds the WAL lock returns SQLITE_BUSY at once. This is the failure the 2026-11-29 writer-gate work (branch) was built to stop, reintroduced by the pod (main's copy, with main's 5000/30000 assumptions) interacting with the branch's handler.
- Fix: do not use PRAGMA/`sqlite3_busy_timeout` in the pod. Either add `db_busy_ms_get()` plus `db_set_busy_ms()` restore, or run the TRUNCATE under `db_writer_enter()` with the handler untouched. Stale comments in that file (lines 34, 51, 67: "busy_timeout=5000/30000") should be fixed with it.

### R1-02 MED  The default 64 MB ceiling was the only size bound on three caller-chosen-URL fetches, and all three rely on a `Range` header the server may ignore
- core/media.c:2085 `http_request_strict(...)` on an image URL scraped from an upstream item. The comment at 2072 says "Range is the only size cap available from outside httpclient.c ... one that ignores it answers 200 and is rejected below". The rejection (2096, `r.body_len > maxb`) runs AFTER the whole body is in memory. With no default ceiling (core/httpclient.c:94 `HTTP_MAX_BODY_DEFAULT 0u`) a hostile or misconfigured host can send GBs into one media-worker malloc.
- core/camera_stills.c:1040 `http_request(...)`, same Range-only pattern, `(long)r.body_len <= maxb` checked after buffering.
- core/alert_deliver.c:183 `http_request_strict` POST to a tenant-chosen webhook URL; the response body is buffered and thrown away (only the status is used).
- Fix: use `http_request_max(..., maxb + 1, ...)` in media/camera_stills (it clamps to an explicit `$JO_HTTP_MAX_BODY`), and a small cap (e.g. 64 KiB) for the webhook. The thread-local per-call ceiling already exists (httpclient.c:1369).
- Other callers with no cap now: feeddisc.c:317/359 (site chosen by the user), geoproxyapi.c:74 (fixed hosts), breach_jobs.c:295 (`a->url` operator-supplied, written whole to disk), pagination_probe.c:363/387, statusapi.c:921 (registry URL). These are operator-initiated or fixed-host, so low. The owner's 2026-11-29/30 decision accepts this for collectors (documented at httpclient.c:83-95); I list them only because they are the callers outside collectors.

### R1-03 MED  Per-source `http_body_ceiling_bytes` cannot be set below 64 MB, so it can no longer bound a source usefully
- core/source_settings.c:36 `{ SRCSET_BODY_CEILING, 64 * MB, 512 * MB, 0, ...` with the comment at 19-22: "a body ceiling below the 64 MB default would make a source fetch LESS while reading as an allowance, so the minimum is the default itself". That premise died when the default became "none". `source_settings_put` refuses `v < k->lo` (line 59 in the read-back listing) and the resolver ignores a stored value below `lo` (line 41).
- Effect: the help text (line 37-41) says "enable this to bound one source whose upstream could send more than this machine should hold", but the smallest bound an operator can set is 64 MB, and the largest is 512 MB (a "raise" that is really a lowering from unlimited). Same text in core/source_settings.h:3-34 and httpclient.h:76.
- Fix: `lo` = e.g. 1 MB; reword the comments. `lo`/`hi` come unchanged from main (file is byte-identical to origin/main), so this is a main-side premise the ceiling removal left behind.

### R1-04 LOW  Two spellings of "the source's ceiling", one extra read
- core/scheduler.c:936 `ctx.body_ceiling = (size_t)source_settings_int(db, d->id, SRCSET_BODY_CEILING, 0);` duplicates `sched_body_ceiling_for()` at scheduler.c:887, which core/osint_dispatch.c:1012 uses. Same value; fix by calling the helper at 936.

### R1-05 LOW  Workspace credentials: two mechanisms plus direct getenv readers
- hp rows: `hp_run_key_set` (osint_dispatch.c:1026, hpengine.c:4943-4999). Bespoke collectors: `jo_env_resolver_set` / `jo_getenv` (osint_dispatch.c:1038, lib/joenv.c:166-176, `jo_env()` at lib/jocore.h:674). They are exclusive by construction (`lazy = ... && !hps && !tkey`, osint_dispatch.c:979), so no double handling found. One job, two mechanisms, though.
- Direct `getenv` of a credential that a workspace key can never reach: core/httpclient.c:952 `getenv("OPENALEX_API_KEY")` (wire-level key in `http_optional_key_url`, applied to every api.openalex.org request including workspace pivots), core/httpclient.c:553 `SEC_CONTACT_UA`/`SEC_CONTACT`, lib/hpengine.c:5000 (the fallback after `hp_run_key_for`, correct). CLAUDE.md's rule ("a direct getenv of a credential is a workspace key that never arrives") is violated at httpclient.c:952 only; SEC is an operator credential by design.

### R1-06 LOW  Stale comments that now assert the opposite
- core/httpclient.c:131-141 and 1358-1360 still say "the 64 MB default is a security bound" and "0 means the default"; the header block at 83-95 says no default. httpclient.c:83-95 dates the removal 2026-11-29, httpclient.h:76 says 2026-11-30.
- core/scheduler.c:2188 "The clamp stays 1-32" next to `jo_env_long("JO_SCHED_WORKERS", 96, 1, 256)` (line 2198).
- core/db.c:495 says "the event loop is not affected"; true, but core/pipeline.c:368 (`dispatch_worker`) runs `PRAGMA busy_timeout=30000` after `db_attach`, which also replaces db_gate_busy with SQLite's poll-sleep default on that connection (it loses the gate wake-up only, not correctness). Use `db_set_busy_ms(own.h, 30000)`.

## (d) The five CONFLICT lines, as the merged code behaves today

1. kind vs `_` prefix. Branch rule stands, and there is no residual prefix test. `registry.c:97-102` `source_never_runs` uses `source_def_is_internal(d)` (registry.c:260: kind POD or PROBE); `registry_is_entity_pivot` registry.c:281-283 same; `registry_sampled_out` registry.c:201 same. The only reader of the `_` spelling is registry.c:164 (KIND-MISMATCH check, counted `g_kindmm`). A grep for `collector[0]` / `'_'` across native finds nothing else. Main's pods (anomaly_triage.c:571, upload_gc_pod.c:21, llm_enricher.c:26, ...) declare `.kind = SOURCE_KIND_POD`. The CONFLICT line can become: "kind, never the `_` spelling, decides; index_build reports a mismatch".

2. SEC contact. Branch rule stands. `core/host_agents.def:44-52`: `HA_SEC` is the template `"JapanOSINT/1.0 research (%CONTACT%)"`, no address in the tree. `core/httpclient.c:550-566` `http_contact_ua()`: `$SEC_CONTACT_UA` (full string) wins, else `$SEC_CONTACT`; unset = refusal. `httpclient.c:1231-1246` refuses before any network with `g_cred_refusal`. `scheduler.c:1013-1023` files `jo_needs_credential` (rc 0, GATED) when the run stored nothing; hpengine does it at hpengine.c:6447. Main's measured fact (403 without an `@` address) is enforced by `http_contact_check` (httpclient.c:517-546).

3. Cadence / real-time. The merged code is MAIN's rule for the policy and the branch's for the queue reserve, and both are active:
   - Policy exemption (main): core/cadence.c:168-174 `cadence_exempt_reason` = pod (`sched_is_pod`), category `transport`, or declared interval in `(0, realtime_max_sec]`; `CAD_DEFAULT_REALTIME_SEC = 3599` (cadence.h:57-58); DB key `sched.realtime_max_sec`, env `JO_SCHED_REALTIME_MAX_SEC` (cadence.c:57, 105-112, 122).
   - Queue reserve: core/scheduler.c:1264-1269 `SCHED_FRONT_SEC 300`, `SCHED_RT_RESERVE 64`, `sched_front_row` = interval in (0, 300) and not a pod. Wired at scheduler.c:2075, 2103, 2132 (priority key -8).
   - So CLAUDE.md is wrong in two places: "CAD_REALTIME_SEC (300 s)" does not exist (the constant is SCHED_FRONT_SEC, strictly under 300 s), and "Real-time feeds (wolfx-eew, jma-tsunami) are held at the policy until given their own interval" is false: they are exempt (`cadence_apply_for`, cadence.c:176-179), reached through the single composition `sched_row_interval` (scheduler.c:308-317). I found no second composition: scheduler.c:552, 1650, 1852, 2120 and source_interval.c:201 all call it.

4. JO_SCHED_WORKERS. Branch value: `core/scheduler.c:2198` `jo_env_long("JO_SCHED_WORKERS", 96, 1, 256)`. Main's 40 / 128 appears nowhere.

5. joenv / credentials. See R1-05. One credential reader for collectors: `jo_getenv` (lib/joenv.c:171, thread-local resolver set at osint_dispatch.c:1038 for bespoke collectors only) and `jo_env()` over it. hpengine rows use `hp_run_key_for` then `getenv` (hpengine.c:4999-5000). `lib/joenv.h` `jo_env_*` are numeric knob readers that read through `jo_getenv` too (joenv.c:45-53), so a workspace cannot supply `JO_*` (keysapi answers only known-credential names, osint_dispatch.c:846). Direct credential getenv remains at httpclient.c:952.

## (e) Body ceiling
- Works: `$JO_HTTP_MAX_BODY` (httpclient.c:113-122, strict parse, explicit flag) and the per-source ceiling (scheduler.c:955 and osint_dispatch.c:1013 set a thread-local run ceiling, restored at scheduler.c:967 and osint_dispatch.c:1052). `body_ceiling()` (httpclient.c:167-178) clamps a per-call/per-run ask to an explicit global cap, and treats explicit 0 as "disabled". `on_data` counts the decompressed stream (httpclient.c:199-205). Per-call `http_request_max` restores on exit (1369-1376). The hpengine and scheduler "body_ceiling_hit" notices match.
- Not covered: run paths that do not set the run ceiling (a `--run` from main.c, on-demand layer fetches) get only the global setting. I did not trace each.
- Event-loop callers: none found calling `http_request` from the loop. Operator-endpoint callers (llm_worker.c:78, llm.c, auth.c:113 JWKS, vecindex.c:76, image_vec.c:301, sourceapi_summary.c:180) are unbounded but point at configured services. Worker callers with caller-chosen URLs are R1-02.

## (f) routes.c vs httpd.c
- I extracted every `eq/starts/seg(u, "/...")` literal from httpd.c (122) and matched each against routes.c with the `:id`/`*` semantics. Everything resolved except bare prefixes of `seg()` calls (`/api/admin/`, `/api/cameras/` ...), which are covered by their `:id` rows. No handler without a row found. tests/unit/test_routes.c pins this too.
- Main's merged handlers: collector-ttls (routes.c, RG_OPERATOR/RR_LOOP), station-merges + approve/reject (OPERATOR/LOOP), restart (OPERATOR, handler returns 501, httpd.c:4003), maintenance family (OPERATOR/LOOP, DB-only reads), `/api/reports/template` (RG_TENANT/LOOP, routes.c:51; the owner/admin check is inside the PUT, httpd.c:4781). All DB-only, so RR_LOOP is consistent with the rest. Every `/api/admin/*` and `/api/db/*` row is RG_OPERATOR.
- Blocking handlers: probe (RR_WORKER), source run (RG_RUN/RR_WORKER), sources/semantic, layers, similar, suggest are workers. The report stream and breach/pagination jobs spawn their own threads from an RR_LOOP row, which is acceptable.

## Checked and sound
- intel.c: one distinct-uid set (`seen_hset`), one failure ledger (`failed_total`, `owed_rec/notice` decremented once at intel.c:965-978), secret scrubbing present once (intel.c:1009-1100, merely moved), writer gate entered once per transaction with no nesting (intel.c:769, 901, 922; simhash.c:644 does not re-enter), batch knobs `JO_SINK_BATCH`/`JO_INGEST_BATCH` read in one place.
- scheduler.c: one disclosure path (hp rows excluded by `cs.n==0 && cs.notices==0`, scheduler.c:1050-1058), http_run_body_ceiling_set restored on the one return path; `sched_row_interval` single composition.
- db.c: single busy handler install in `db_apply_pragmas` (db.c:497); loop connection replaced by `loopdl_install` on purpose.
- hostgate.c diff is only joenv conversion plus `hostgate_peek_ready_ms` (read-only). sourceapi.c / osint_dispatch.c diffs: kind and joenv conversions, `jo_iso_now` is an alias of `jo_iso_now_ms` (jocore.h:563), no loss.
