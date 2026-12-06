# JapanOSINT — house rules

Read these before writing collector, pipeline or API code. Both rules are about
the same thing: what we display is exactly what we actually obtained.

## 1. Never fabricate data

Real fetch or honest empty. No fixture rows, no placeholder records, no
hardcoded registry/source names emitted as if they were findings, no seeded
values standing in for a failed fetch. A failure degrades to an explicit
`error` / `not_found` / "needs credential" note, never to invented content.

*Full text, measurements and incident history: [`docs/house-rules/01-1-never-fabricate-data.md`](docs/house-rules/01-1-never-fabricate-data.md).*

## 1b. A source that stops working is kept and marked down

The repository owner's decision of 2026-11-29. A source we found by a real
probe, on a publisher's own endpoint, is NOT removed when it stops answering.
It stays registered and is marked down in two places:

* at run time by the machinery that already exists: the fetch-failure record
  names the cause (rule 1), `sources.status` reads offline, and after 12
  consecutive failures the scheduler quarantines the row and re-probes it once
  a week (`JO_SCHED_QUARANTINE_AFTER`, `JO_SCHED_QUARANTINE_PROBE_SEC`), so a
  source that comes back is picked up without anyone restoring it;
* in `docs/down-sources.tsv`, one line per row: the date, the last reading, the
  reason, and what would bring it back. Take the line out when the row stores
  records again.

*Full text, measurements and incident history: [`docs/house-rules/02-1b-a-source-that-stops-working-is-kept-and-marked-down.md`](docs/house-rules/02-1b-a-source-that-stops-working-is-kept-and-marked-down.md).*

## 2. Never discard data — a source that is called must be used exhaustively

**If we spend a request on a source, we use everything it gave back.** Every
record, every field, every page, and the detail endpoint behind each list hit.
Nothing is dropped at a seam between collector, sink, API and client.

*Full text, measurements and incident history: [`docs/house-rules/03-2-never-discard-data-a-source-that-is-called-must-be-used-ex.md`](docs/house-rules/03-2-never-discard-data-a-source-that-is-called-must-be-used-ex.md).*

## Source pages API (2026-10-12)

`core/sourceapi.c` serves the Sources, source detail and Collectors pages:
`GET /api/sources/search` (server-searched, paged, `meta.facets`),
`GET /api/sources/:id/detail` (the row as declared via `hp_describe_json`,
schedule, status, data shape, notices, runs, credentials, pacing, provenance),
`GET /api/sources/:id/summary` (small-model summary from measured facts only —
on any LLM failure it returns the status code AND the facts, never prose),
`GET /api/collectors`, `GET /api/collectors/:key`. Three things changed
underneath them that older notes in this file predate:

* **`sources.status` is now written** by `scheduler_run_source()` after every
  run (`sources_row_record`): online / degraded (ok, stored nothing) / offline
  / pending (never ran). Until then nothing wrote it after the seed, so every
  row read `pending` forever and `/api/status`'s online count was the seed.
* **An hpengine row's default collector is its table file's basename**
  (`hp3b25_jpmedia`), not `osint`. Every source has a collector; 593 keys
  (2026-10-20; 554 at round 4 on 2026-10-19); `core/collectors.def` labels and groups them (below).
  Round 4 also moved batches 43/44's 400 Japanese web-media RSS feeds off
  `social` (their macro's label) onto `jp_webmedia` under News & media.
  **There is no `osint` collector any more** (round 5, 2026-10-20). Round 3
  moved 968 scheduled feeds that had been authored under that label (Google
  News editions and keyword monitors, world outlets, arXiv, think tanks,
  threat feeds, Reddit multireddits) onto `gnews`, `gnews_monitors`,
  `world_outlets`, `conflict_press`, `trade_press`, `thinktanks`,
  `ngo_rights`, `arxiv`, `science_press`, `finance_press`, `reddit`, `cyber`;
  round 5 split the 492 hand-written entity pivots that remained by their
  CATEGORY: `DEFR`/`DEF` in `_source_macros.inc` label a pivot
  `"osint_" CAT` (string concatenation, so a file-level `#define CAT` works
  too) and every explicit `.collector = "osint"` row became
  `"osint_" <its category>` — `osint_government` 143, `osint_cyber` 120,
  `osint_investigation` 62, … The generator files `osint_<cat>` under the
  category's topical group (`CATEGORY_GROUP`), else under Investigation
  pivots, and labels it "OSINT pivots — <cat>". Safe because the pivot rule
  below never read the label; a scheduled row's `collector` must name its
  beat, not a macro's default.
* **The table name is the wrong collector for a REGISTER** (2026-10-24). Half
  the registry read as Government because three tables were one collector
  each: `hp3b47_frgov` 9,619 rows, `hp3b47_itgov` 5,716, `hp3b48_news` 3,992,
  every row `category = "government"` / `record_type = "government-notice"`
  (or `news`). The rows themselves said otherwise — 6,450 "Mairie - X", 1,163
  CCAS and care services, 2,725 Italian state schools and 821 professional
  orders filed as public administration, 1,096 US newspapers in one world
  bucket. Every row of the three tables now names its collector explicitly
  (`.collector`, the field the default fills) and the category of its body
  type, derived from the body's NAME by ordered regex rules in
  `tools/split_beats_by_body_type.py` (`plan` → `apply` → `manifest`): France
  by the type prefix the service-public.fr directory writes first, Italy by the
  name plus the IPA category in parentheses, the press by the `(CC)` country
  code into seven regions. 29 collectors replace 3 — `frgov_mairies` 6,450,
  `frgov_social` 1,163, `itgov_scuole` 2,725 (education, under Culture),
  `itgov_ordini` 821 (Legal), `news_europe_west` 1,251, `news_northam` 1,146 …
  — and a row no rule types goes to an honest residue (`itgov_altri`, 181),
  never a guessed type. Measured over the census: Government 29,746 → 24,222
  (51.7% → 42.1%), Culture 751 → 3,650, Legal 980 → 1,931, Health 2,542 →
  2,987, Infrastructure 633 → 1,096; 621 collectors, 0 unassigned; the id set
  is byte-identical to main's (57,529 both ways), no URL or key changed, so no
  emit measurement is invalidated. Both batch notes carry the per-collector
  table. **When a beat is a register of everything a country's public sector
  publishes, the file name is not a collector — read the names before
  shipping it as one.** The 118 singleton collectors are the hand-written
  one-family beats and stay: a collector is the beat a source was authored and
  probed in, and that provenance is what a singleton records.
* **"Entity pivot" is `registry_is_entity_pivot()`** in `registry.c`, the one
  rule both the dispatcher and `service_vec` use: interval 0, not a `_` pod,
  and (hpengine) an entity token in the URL/body OR `filter_query=1` (a bulk
  file filtered by the entity locally — 18 such rows, OFAC's sdn.csv among
  them, read as "never runs" until that counted). `collector=="osint"` is no
  longer part of the definition, and `registry.c`'s NEVER-RUNS check (the
  `make registry-floor` gate) is the complement of this same rule.

*Full text, measurements and incident history: [`docs/house-rules/04-source-pages-api.md`](docs/house-rules/04-source-pages-api.md).*

## Cadence policy (2026-10-20)

Every source still declares its own `update_interval_sec` — that is the
measured value it was authored with — but ONE policy sits above all of them:
`core/cadence.{c,h}`. It is the operator's, system-wide, and lives in the
database (`app_settings`, keys `sched.global_interval_sec`,
`sched.min_interval_sec`, `sched.max_interval_sec`), so it survives restarts
and is edited from the Sources page (`GET`/`PUT /api/sources/cadence`, PUT
gated like `/api/sources/:id/schedule`: platform operator). Three shapes:

* **global** — every scheduled row runs at one interval;
* **clamped** — a floor and/or a ceiling the declared values are held inside;
* **declared** — zeros saved, each row as authored.

*Full text, measurements and incident history: [`docs/house-rules/05-cadence-policy.md`](docs/house-rules/05-cadence-policy.md).*

## Where things live

```
native/source.h                    the ONE data-acquisition ABI (source_def + intel_sink)
native/lib/hpengine.{c,h}          declarative deep-record collector engine
native/collectors/sources/*.c      hand-written collectors, one file per family
native/collectors/feed/generated/  generated scheduled feed collectors (vsrc*)
native/collectors/pivot/table/*.c  hpengine tables (hp*, hp2*, hp3*) — the strict set
native/collectors/pod/*.c          enrichment/maintenance pods
native/core/                       db, http, intel sink, dispatcher, pipeline, HTTP API
native/core/source_family.c        platform families: one routable service per platform
native/core/source_accepts.c       what hand-written pivots accept, with evidence
native/data/tls/                   the intermediates our upstreams omit (core/catrust.c)
native/tools/                      lint_sources.py, gen_hp_batch.py, probe_hp_batch.py
docs/                              plans, pipeline notes, and the two house rules above
```

The Makefile globs `collectors/` RECURSIVELY, so a collector registers from any
depth. Do not flatten it back.

*Full text, measurements and incident history: [`docs/house-rules/06-where-things-live.md`](docs/house-rules/06-where-things-live.md).*

## 3. A registered source must actually be reachable

`lib/hpengine.c` (hp_run) reaches a row in exactly two ways:

* it references an entity token (`{q}`, `{qd}`, `{qh}`, …) in its URL or POST
  body, so it is dispatchable as an entity pivot; or
* it declares `interval > 0`, so the scheduler picks it up.

*Full text, measurements and incident history: [`docs/house-rules/07-3-a-registered-source-must-actually-be-reachable.md`](docs/house-rules/07-3-a-registered-source-must-actually-be-reachable.md).*

## Batch tooling

New sources are AUTHORED as a pipe-delimited manifest and scaffolded, not
hand-written: `docs/candidate-sources-batch<N>.<beat>.txt` goes through the
probe/exclusion/reachability gates below and then through `gen_hp_batch.py`,
which is how a beat of 100+ rows gets written at all.

*Full text, measurements and incident history: [`docs/house-rules/08-batch-tooling.md`](docs/house-rules/08-batch-tooling.md).*

## 4. Fetching is not emitting — prove the second one

`probe_hp_batch.py` proves an endpoint answers and that its body parses. It says
nothing about whether the **engine** turns those records into `intel_items`, and
the gap between the two is not small. Batch 18 was fully probe-verified, and
when its 223 rows were first run through the actual binary, **59 of them fetched
real records and stored none** — `DATAPLANE_TELNET` fetched 36,166 and emitted
0, exit code 0, run reported successful. That is the same invisible nothing as
an `EMPTY_RESULTSET` source.

### 4b. Emitting is not storing either

`records=N` counts `emit()` CALLS. The sink upserts on `remote_key`, so a source
whose records key onto each other reports a healthy N and stores one row — and
**every check in this file is blind to it**, because emit really was called.

### 4d. Answering is not answering THE QUESTION

Every gate above counts records. None of them asks whether the records are about
the thing you asked for. Three APIs in batch 21 accept a filter, **silently
ignore it, and return the whole unfiltered collection with HTTP 200**:

* EPA Envirofacts, given a column that does not exist
  (`tri_reporting_form/facility_name`) → 10,000 unrelated records
* the German BMJ portal, on `court` / `documentNumber` / `dateFrom`
* Health Canada MDALL, on an unvalidated query → the entire 21 MB table

### 4c. Two tools reading one manifest must read it the same way

`OSM_API_CHANGESETS_BLACKSEA` carried `interval=86400\;pagination_ok=…;interval=86400`.
`gen_hp_batch.py` resolved the duplicated key last-wins and generated correct C;
`audit_batch_reachable.py` resolved it first-wins, and reported a row that runs
daily as one that can never run (house rule 3). Seven tools read these
manifests and each brought its own parser.

*Full text, measurements and incident history: [`docs/house-rules/09-4-fetching-is-not-emitting-prove-the-second-one.md`](docs/house-rules/09-4-fetching-is-not-emitting-prove-the-second-one.md).*

## Pivot sweep under sanitizers (2026-12-04)

**An entity pivot is code nothing runs until somebody asks.** The scheduler
does not run it, so `audit_registry_emit.py` does not either, and the unit
suite runs fixtures. What a pivot does with a real answer had only ever been
executed for the entities people happened to type — on a plain build, where a
use-after-free reads the bytes that are usually still there and reports a
clean run. The sibling project's version of this found four use-after-frees
in 112 handlers; this is the same question asked of 2,231.

*Full text, measurements and incident history: [`docs/house-rules/10-pivot-sweep-under-sanitizers.md`](docs/house-rules/10-pivot-sweep-under-sanitizers.md).*

## Embedding pipeline and tenancy (audit of 2026-10-02)

`embedding-backfill` (core/embed_pod.c) embeds new and changed rows into
`intel_vec_v2`; `/api/intel/semantic` queries it on a worker thread, never the
event loop. What it guarantees now, each pinned by `tests/unit/test_embed_pod.c`:

* Re-fetched rows whose text did not change are marked seen, and the delta walk
  resumes from a saved keyset — it used to rescan the same first 2,000 uids
  every tick and stop embedding new rows for good. `JO_EMBED_MAX_PER_RUN`
  counts rows SENT; `JO_EMBED_MAX_WALK` bounds rows looked at.
* A batch the server refuses is retried row by row; a row that fails alone goes
  to `intel_vec_failed` and is skipped until its text changes. Coverage reports
  `failed_count` and a sample. Text is cleaned to valid UTF-8 before sending.
* The model is identified from `/v1/models` and stored only with the first
  successful write; a failed detection skips the tick. A same-dimension model
  swap is refused by the pod AND by queries (503), and `service_vec` uses the
  same identity rule.
* A row's date is `published_at` only when it is ISO, else `fetched_at` — epoch
  and dd/mm/yyyy dates used to make rows ineligible and uncounted.
* Distance is L2. llama-server returns unit vectors, so the ranking equals
  cosine (d² = 2 − 2cos).

*Full text, measurements and incident history: [`docs/house-rules/11-embedding-pipeline-and-tenancy.md`](docs/house-rules/11-embedding-pipeline-and-tenancy.md).*

## Infrastructure audit (W1a–W2a, merged 2026-10-12)

The `claude/audit-fixes-and-embeddings` work, integrated into main with its two
failing tests repaired. What it guarantees, and the knobs it adds:

* **Auth off the loop.** The JWKS is refreshed on its own thread, never fetched
  inside a request; break-glass tokens verify and every use is audited.
* **The audit log is a hash chain** (`audit_events`); verification reports
  unchained rows. Collector runs started through the API are gated by role and
  a per-user budget.
* **Outbound politeness / SSRF** (`core/hostgate.c`): per-host capacity and
  `Retry-After`; the camera proxy refuses LAN, metadata and link-local
  targets, always — there is no LAN opt-in (`JO_CAMERA_ALLOW_LAN` was removed
  2026-10-20; tests use `hostgate_camera_test_allow_lan()`).
  **ffmpeg's own sockets are boxed too** (2026-10-22, `core/netjail.{c,h}`):
  every network run of ffmpeg/ffprobe goes through a per-child forward proxy
  (http/https/hls) or a pinned relay (rtsp/rtsps) that resolves each name once,
  judges every answer under the camera policy and connects to what it judged —
  so a live playlist's later segments and a re-resolved name are judged, not
  just the first URL. On Linux the child also runs in its own network
  namespace (a user namespace when not root) whose only listener is that
  proxy, so an RTSP redirect or a `tcp://` segment has no route at all. Where
  namespaces are unavailable it degrades to proxy-only, and
  `GET /api/admin/ffmpeg/capabilities` → `network_sandbox` says which.
  rtmp/tcp/udp network inputs have no boxed path and are refused.
  `test_netjail.c` decodes a real HLS frame through the box when ffmpeg is
  installed (CI installs it), as root and as an unprivileged user.
  **Every outbound fetch refuses private addresses BY DEFAULT** (2026-11-12,
  the owner's decision "block by default"): loopback, RFC1918, CGNAT,
  unique-local, link-local and metadata, on the URL, every redirect and the
  resolved address. `JO_HTTP_BLOCK_PRIVATE=0` restores the old floor (metadata
  and link-local only). The operator's own service endpoints — the LLM,
  embedding and vision servers, the IdP's JWKS — are exempt by an explicit
  per-call flag, `http_request_service()`, never by a host list (a list built
  from those URLs would also admit a collector URL naming the same
  `127.0.0.1:8080`). A unit test talking to a 127.0.0.1 stub sets
  `JO_HTTP_BLOCK_PRIVATE=0` before its first request; `test_llm_queue` does not,
  on purpose, so it proves the exemption end to end. **The operator's egress
  proxy is not a target either** (2026-11-14): behind a forward proxy the peer
  libcurl connects to is the PROXY, and this tree's own cloud container runs
  one on `127.0.0.1` — the first strict build refused every fetch the engine
  made, in under a second, while `JO_HTTP_BLOCK_PRIVATE=0` stored 429 records
  for the same run. A peer that is exactly an endpoint named in the proxy
  variables libcurl reads (`https_proxy`, `http_proxy`, `all_proxy`) is
  allowed, matched on address AND port, so another port on the same loopback
  address is still refused (`test_http_egress_proxy.c`). **A security default
  must be measured through the real egress before it ships**: every unit test
  passed, because no unit test runs behind a proxy.
* **Workspace keys are used for that workspace's pivots** (2026-11-12, the
  owner's decision): a pivot dispatched for a workspace
  (`osint_dispatch_tenant()`) resolves the hp row's `key_env` from that
  workspace's saved key (`keysapi_tenant_secret()`) before the environment, and
  a scrub sink redacts the key from every record the run emits or stores —
  `core/intel.c` only redacts environment values. Scheduled runs keep the
  environment. **The records such a run fetches are that workspace's**
  (2026-11-14, the owner's decision): stored under its tenant and a
  workspace-qualified uid (`<source>|ws:<tenant>|<key>`), because the upsert
  never rewrites `tenant_id` — under the plain uid a record the shared corpus
  already held would stay shared. A run with no workspace key stores in the
  shared corpus as before. `test_tenant_pivot_key.c` pins it end to end.
  **Hand-written collectors see workspace keys too** (2026-11-16): a
  collector names its credential only when it reads it, so the dispatcher
  installs a thread-local resolver for the run (`jo_env_resolver_set`,
  `lib/joenv.c`) and decides privacy and scrubbing LAZILY — from the first emit
  after a workspace key was handed out, the rows are the workspace's (tenant +
  `ws:` uid) and every value handed out is redacted. **So a collector reads a
  credential through `jo_getenv()` or `jo_env()`, never `getenv()`** — 177
  such reads across 123 collector files and `lib/threatintel.c` were moved
  when this landed, because a direct `getenv` is a workspace key that silently
  never arrives. Only a known-credential name resolves
  (`keysapi_tenant_secret` checks the list on READ, not only on save), so a
  stray `tenant_secrets` row named `JO_HTTP_BLOCK_PRIVATE` cannot reach a
  collector's configuration; both halves are pinned, and each fails the test
  when removed.
* **The platform audit chain is readable**: `GET /api/audit[/verify]?scope=platform`
  reads the rows written under the reserved `platform` tenant (break-glass,
  cadence/threshold edits, collector runs, raw evidence reads), for a platform
  operator only (`opgate_check`, the `/api/admin/thresholds` gate) and 403
  otherwise; an unknown scope is a 400, never the workspace's chain
  (`tenantapi_audit_chain()`, `test_audit_chain.c`).
* **LLM queue**: bounded lanes (`JO_LLM_QUEUE_MAX`, default 64 waiting; a job
  waits at most `JO_LLM_QUEUE_WAIT_FACTOR` × its timeout, default 4), no retry
  after a timeout, queue time reported apart from model time;
  `JO_EMBED_QUERY_URL` (default `JO_EMBED_URL`) serves query-time embeds on
  their own slot, and both servers' `/v1/models` must agree. Triage and
  translation inputs are FENCED as untrusted text; a run's synthesis row is
  neither translated nor mined for entities. An LLM outage is NOT charged to
  the items it was asked about (only an answer the model gave is).
* **Scheduler**: `JO_SCHED_WORKERS` defaults to **40** (ceiling 128; was 8 and
  32, the owner's decision of 2026-11-16) — the fleet needs ~38 busy workers to
  hold the 6 h policy (~529,000 runs a day at a 6.2 s mean run), and the old
  ceiling SILENTLY clamped a request for 40 to 32 (`busy=32/32`); every
  scheduler knob now says on stderr when its value is clamped. Measured
  against one database, 240 s each, boot ramp off: 8 workers 250 runs (median
  run 1.8 s), 32 483 (3.8 s), 40 479 (5.2 s); no `EMIT-FAILED` and no
  "database is locked" at any of them, so SQLite is not the limit. **In this
  container throughput plateaus at ~2 runs/s between 32 and 40** — extra
  workers only lengthened each run, which is this container's egress, not the
  database — so whether 40 delivers the ~6 runs/s the 6 h lap needs is a
  property of the deployment's network and is unmeasured from here. Read the
  heartbeat's `deferred=N` on the real host before raising it further. **Re-measured
  2026-12-01 above the default** (fresh database, 240 s each, ramp off,
  110,959 sources): 40 workers 423 runs (1.76/s, median run 2.7 s), 64 536
  (2.23/s, 3.1 s), 96 619 (2.58/s, 4.4 s). Throughput rises well under
  linearly, **and write batches are now refused with "database is locked": 7
  at 40 workers, 30 at 64, 67 at 96** — each a batch of up to 64 records not
  stored, disclosed as `EMIT-FAILED` on the run line. The November reading saw
  none at 40, so this is a second reading that disagrees, not a settled fact.
  The default stays 40: more workers buy little here and cost stored records.
  The 6 h policy's ~5 runs/s was not reached at any setting from this
  container. A boot ramp (`JO_SCHED_RAMP_SEC`, 900 s) instead of a stampede,
  a maintenance lane (`JO_SCHED_MAINT_WORKERS`, 2) that collectors and pods
  never share, real cancellation; `log-retention` prunes fetch_log, anomalies,
  repairs and alert deliveries/events in `JO_RETAIN_BATCH` (5,000) batches.
* **Alerts**: shared-corpus rows meet every tenant's rules, and alert_events is
  UNIQUE(rule_id, item_uid) — one event per (rule, item), even under racing
  double-fires.
* **Breach**: an audited reveal that carries a reason (iOS sends it), paged
  search off the loop, a keyed lookup hash, and a corpus root of
  `$JO_BREACH_DIR`, else `$JO_REPO_ROOT/data/breach`, else the repo the binary
  was built from — never a path written into the source.
* **Detail hops** (hpengine): one admission point, `hp_detail_admit()`, spends a
  per-run budget of a count (default 1,000, was 25) and a clock
  (`JO_HP_DETAIL_SEC`); every record it did not reach carries
  `_detail_pending`, and the run files a `detail-truncation` notice with the
  counts. Every mode deepens, not only JSON.

*Full text, measurements and incident history: [`docs/house-rules/12-infrastructure-audit.md`](docs/house-rules/12-infrastructure-audit.md).*

## 5. One service per platform; every pivot says what it accepts

A platform many institutions run (WEKO3, DSpace, CKAN, FDSN, …) is ONE routable
service: a family in `core/source_family.c` whose members are matched by URL
pattern, hidden from the LLM's menu and fanned out to by
`collectors/sources/platform_families.c`. Members keep their ids and stay
runnable by id. A new tenant row joins its family automatically; a new
platform with several tenants gets a family row, not N menu entries.

Every entity pivot should carry an entity-type label: derived from the
parameter its `{q}` is bound to (hpengine rows), declared with
`source_def.accepts`, or recorded with its evidence in
`core/source_accepts.c` (hand-written run()). `text` means a free-text search.
No label is ever guessed from a source's name. An empty answer is `empty`,
not `failed`.

*Measurements and what is still open: [`docs/catalogue-audit-2026-12-06.md`](docs/catalogue-audit-2026-12-06.md).*
