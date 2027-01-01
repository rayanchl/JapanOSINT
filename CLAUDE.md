# JapanOSINT — house rules

Rules and pointers only; this is the summary. Each section names its full current rule text in `docs/rules/` (read it before working on that topic). Dated history lives in `docs/history/`. Where history contradicts this file, this file is current. Both core rules are one idea: what we display is exactly what we actually obtained.

<!-- source-count:begin (generated: make source-count-line; do not edit) -->
**Registered source count: 298,051** (the binary's registry, `native/tools/registry-floor.txt`, recorded by `make registry-floor-record`); `make source-count`, which reads the C statically, gives 298,003 (`native/tools/source-floor.txt`): it does not see rows registered from tables at load time.
<!-- source-count:end -->

How it moved (hand-written history; the line above is generated from the floors): 298,051 on 2027-01-01, main 5f328e80 (294,464) plus three batches, each row probed (pivots with `--check-filter`) and run through the engine: batch 99, 834 US-vantage rows (`hp3b99_*`: restored batch 95 rows, state registries, courts, jails, county parcel-owner and state records searches; `docs/verified-sources-batch99.tsv`, `native/collectors/OSINT_SOURCES_BATCH_99_US_VANTAGE.md`); batch 103, 1,276 global entity pivots in five regional beats (`hp3b103_*`; `docs/verified-sources-batch103.tsv`, `native/collectors/OSINT_SOURCES_BATCH_103_GLOBAL_ENTITY.md`); batch 104, 1,477 more BODIK municipal CKAN datastore tables, 16 content duplicates dropped (`docs/verified-sources-batch104.tsv`, `native/collectors/OSINT_SOURCES_BATCH_104_BODIK_CKAN.md`). Before that, 294,464 on 2026-12-31, main 0af548a2 (293,994) plus batch 96: 470 more BODIK municipal CKAN datastore tables (318 publishing bodies), each stored by the engine; no resource already registered in any collector file (`docs/verified-sources-batch96.tsv`, `native/collectors/OSINT_SOURCES_BATCH_96_BODIK_CKAN.md`). Before that, measured 2026-12-24 on the merge of main 2eb6c23c (294,029) into chore/lint-ckan-resource-dups: 293,994, less the 35 CKAN datastore rows retired as same-resource_id duplicates of a row that reads the whole table (`docs/removed-sources-2026-12-23-duplicate.tsv`; the two api.neso.energy pairs are a measured hourly-latest / weekly-archive split and stay). 294,029 on 2026-12-23, the merge of main 284c4602 (293,312) with the Japan follow-up branch: 117 rows in batch 100 (`hp3b100_jpgeo`, `hp3b100_jpstats`, `hp3b100_jpmlit`; 502,254 stored records), 35 rows in batch 101 (`hp3b101_jpdisaster`, `hp3b101_jpwater`; 11,014 stored records) plus `jma-tide-hourly` and `eas-nhk-news-cat2`, nine follow-up gap collectors (`idwr-weekly-provisional`, `jma-tide-prediction`, three `estat-*-latest` resolvers, `mlit-river-water-quality`, `nies-tenbou-gisplus`, `nies-gio-ghg-inventory`, `mhlw-ndb-open-data`), and 554 rows in batch 102 (`hp3b102_jpcorp`, `hp3b102_jplegal2`, `hp3b102_jpprop`, `hp3b102_jplic`, `hp3b102_jpproc`; 492 unique endpoints, 618,895 emitted records); the branch batches were renumbered from 95-97 to 100-102 because main #160 claimed 95 first; `make source-count` gives 293,981 static; four duplicate rows were dropped at merge lint. Before that, 293,312 on 2026-12-23, the integration of main be8e8a5d (257,706; #159, #169, #157 and #171 merged with no rows) with #158, #162, #163, #164, #165 (no rows) and #160: the public-records batch, renumbered from 94 to 95 because main's parties-and-unions beat (#154) had claimed 94 first (ids JO95_*, tables hp3b95_*.c, `docs/verified-sources-batch95.tsv`, `native/collectors/OSINT_SOURCES_BATCH_95_PUBLIC_RECORDS.md`); 293,429 with every batch 95 row, less 117 batch 95 rows that fetched the same endpoint as a batch 93 row main merged first (85 PACER RSS feeds, 17 MLIT negative-information registers, 10 Sénat open-data files, CNIL sanctions, MIC dissolved-group funding reports, NFRA penalties, CNINFO search, IdRef persons; `docs/removed-sources-2026-12-23-merge-duplicates.tsv`), measured with `make registry-floor-record` on the merged tree. Batch 95's own history (measured on its branch, before main's batch 93 and #159): 292,675 on 2026-12-22 on batch94-public-records after the owner's follow-ups: 140 rows rejected at the audit re-read slowly and restored (126 NFRA registers, now read five pages a run with page_resume, and 14 Energy-Charts series) and two family rows (GOV.UK search per publisher, RDAP by the domain's TLD). Before that, 292,533 on 2026-12-22, the merge of main 50191452 (256,952) into batch94-public-records: batch 95's 35,553 public-records and open-information rows in 38 beats, each run through the engine (`docs/verified-sources-batch95.tsv`; 263 rejected with their readings in `docs/rejected-sources-batch95.<beat>.tsv`), and 28 new platform-family rows (`native/collectors/OSINT_SOURCES_BATCH_95_PUBLIC_RECORDS.md`). Main's own: 257,706 on 2026-12-22, the merge of main 9910cda0 (257,155) with batch 93 (branch cams/jp-rejects-and-sources, first numbered 89; renumbered because #107 holds batch 89 and #152 batch 92, #154 batch 94): 550 camera and OSINT rows across Japan, Asia, China, Hong Kong, Macau, Taiwan, the US and France, each stored by the engine (`docs/verified-sources-batch93.tsv`), plus de-opensensemap-boxes and vn-admin-provinces-v2, less us-scotus-slip-opinions-rss removed as wrong data (`docs/removed-sources-2026-12-13-wrong-data.tsv`). Before that, 257,155 on 2026-12-21, the merge of main 50191452 (256,952) with batch 94: 203 party and union feeds from batch 89's staging record, each stored by the engine (`docs/verified-sources-batch94.tsv`, `native/collectors/OSINT_SOURCES_BATCH_94_PARTIES_UNIONS_MORE.md`); first generated as batch 92 and measured 256,702 there, before three lapsed party domains were removed at review. Before it, main's 256,952 on 2026-12-21, the merge of main a8f82b4d (256,496; #149 and #142 added no rows) with batch 92: 456 BODIK municipal CKAN datastore tables (data.bodik.jp, 359 publishing bodies), each stored by the engine; three more it first carried were already registered by batches 64 and 65 under the same resource_id and were dropped (`docs/verified-sources-batch92.tsv`, `native/collectors/OSINT_SOURCES_BATCH_92_BODIK_CKAN.md`). Before that, 256,496 on 2026-12-20, the merge of main a1cd350 (255,959) into PR #107, which adds 537 rows: batch 70's reference rows (6 duplicates of main's batch 81 removed, `docs/removed-sources-2026-12-10-merge-duplicates.tsv`) and batch 89's parties/unions/transport/exchanges feeds. Main's 255,959 on 2026-12-19, the merge of main a0056b5f with batch 90: main's 255,708 plus 251 WFS layers, up to thirty further types probed on each batch 86 GeoServer and five kept a server, each stored by the engine (`docs/verified-sources-batch90.tsv`, `native/collectors/OSINT_SOURCES_BATCH_90_WFS_WORLD_DEEPER.md`). Before that, measured 2026-12-13 on the merge of main 878bd954 into weko-search-rows: the binary's registry, `make registry-floor`; `make source-count`, which reads the C statically, gives 255,690 for the same reason as below. This branch adds batch 91: 72 WEKO3 `/api/records` search rows for the JAIRO Cloud repositories that had only an OAI-PMH harvest row, each probed with `--check-filter` and stored by the engine, `docs/verified-sources-batch91.tsv`; they join `WEKO3_REPOSITORIES`, 158 members to 230). It was 255,546 on 2026-12-12 (the merge of main 66988431 into concurrency-models-wal: the binary's registry, `make registry-floor`; `make source-count`, which reads the C statically, gives 255,528 because it does not see the 18 platform-family rows `collectors/sources/platform_families.c` registers from its table at load time. Against main: less 53 NHSBSA SCMD tables removed on that branch (5f43799d), plus its 15 batch-73 Chinese sources and the 18 family rows). Main measured 255,566 on 2026-12-11: 255,001 plus batch 88's 565 WFS layers, the types batch 87 measured and left over its per-server cap, each stored by the engine, `docs/verified-sources-batch88.tsv`, `native/collectors/OSINT_SOURCES_BATCH_88_WFS_WORLD_REST.md`). It was 255,001 after batch 87's 563 WFS layers from the batch 86 GeoServers (`docs/verified-sources-batch87.tsv`), and 254,438 on 2026-12-10 (`make source-count` on the merge of main's 253,231 (259,160 less 5,929 CKAN cross-title duplicates, #125, `docs/removed-sources-2026-12-10-duplicate.tsv`) with PR #106: batches 84–86 (1,226 rows: CMS/HealthCare.gov DKAN, Medicaid DKAN, world WFS layers; first generated as 75–77), less 19 CKAN twin rows that branch removed). `make source-count` and `native/tools/registry-floor.txt` (plus `source-floor.txt`) are authoritative; measure after every merge, never add arithmetic. Detail: `docs/rules/overview-source-count.md`.

## 1. Never fabricate data

Real fetch or honest empty. No fixture rows, placeholders or seeded values standing in for a failed fetch. A failure degrades to an explicit `error` / `not_found` / "needs credential" note.

- A refused fetch must not look like an empty source (`records=0 stored=0 rc=0`): hpengine and `sched_disclose_fetch_failure` store a `collector-fetch-failure`.
- A 2xx body that is not a feed is a failed fetch; read the body on a 200. An upstream's own "nothing matched" is an honest empty (discriminate on body words, never status).
- A site in MAINTENANCE: remedy is WAIT; never decide a row's fate on a reading taken while its publisher is down.
- A credential gate must call `jo_needs_credential`.

Detail: `docs/rules/rule1-never-fabricate.md` — read it before working on fetch failures or gates. History: `docs/history/rule1-fetch-failure-disclosure.md`.

## 1b. A source that stops working is kept and marked down

Owner's decision 2026-11-29: a source found by a real probe is NOT removed when it stops answering; it is marked down at run time and listed in `docs/down-sources.tsv`. Never put "down" in a row's name, tags or description. Removed only for wrong or duplicate data (evidence in `docs/removed-sources-<date>-<why>.tsv`).

Detail: `docs/rules/rule1b-down-sources.md` — read it before removing or marking a source. History: `docs/history/rule1b-down-sources.md`.

## 2. Never discard data

Use everything a call returns: every record, field, page, and the detail endpoint behind each hit. Anything bounded or left unused is stated in-band (`collector-truncation-notice`), never only in a log. Silent slicing is the violation.

- Page through `jsonlist_emit_paged()`, `pw_walk`/`pw_walk_max` or hpengine paging.
- `make audit-sources` must stay at 0 findings; deliberate exceptions carry `/* exhaustive-ok: <reason> */` on the flagged line.
- A limit spelled into a URL with no paging is a discard; ask the upstream's default ORDER.
- `page_param` must be spelled exactly as the URL spells it.

Detail: `docs/rules/rule2-exhaustiveness.md` — read it before touching paging or limits. History: `docs/history/rule2-exhaustiveness-and-paging.md`.

## 3. A registered source must actually be reachable

`hp_run` reaches a row via an entity token (`{q}`, ...) in URL/body, or `interval > 0`. A static URL with interval 0 never runs. The explicit `.kind` (`SOURCE_KIND_FEED|PIVOT|POD|PROBE`, via `source_def_kind_of()`) decides, never the collector's `_` prefix. `make registry-floor` fails on `NEVER-RUNS` and `KIND-MISMATCH`.

Detail: `docs/rules/rule3-reachability.md` — read it before adding or converting rows. History: `docs/history/rule3-reachability.md`.

## 4. Fetching is not emitting, and emitting is not storing

Probe PASS does not say the engine emits; run `python3 native/tools/audit_batch_emit.py <manifest> --bin ./bin/japanosint --jobs 6` (`DROPS_EVERYTHING` matters).

- `records=N` counts `emit()` calls; read `stored=` (DISTINCT-UID) beside it. `UID-COLLISION` means identity is wrong or the walk drifts.
- In `id_keys`, `+` COMPOSES and `,` CHOOSES. Declare identity unique per record, not per group.
- An entity pivot whose API ignores its filter returns an unrelated 200: run `python3 native/tools/probe_hp_batch.py <manifest> --check-filter`; `FILTER_IGNORED` is fatal.
- `native/tools/manifest.py` is THE manifest parser; `native/tools/jo_tls.py` the one TLS context for tools.
- Measure before changing a key, a URL, a sort or a window.
- Entity pivots run only when asked: sweep them under ASan+UBSan with `tools/audit-harness/pivot_sweep.py` (`make sweep-san`). `jo_sv()` points into its cJSON tree: log before `cJSON_Delete()` (`lint-sources` `use-after-delete`). A probe `CHALLENGE` is a reading of urllib: give the row an engine run before rejecting it.

Detail: `docs/rules/rule4-emit-store-identity.md` — read it before authoring or auditing rows. History: `docs/history/rule4-emit-store-identity.md`, `docs/history/manifest-parser-and-tls.md`.

## 5. One service per platform; every pivot says what it accepts

A platform many institutions run (WEKO3, DSpace, CKAN, FDSN, …) is ONE routable service: a family in `core/source_family.c`, members matched by URL pattern (or listed, for fused exact-duplicate endpoints), hidden from the LLM's menu and fanned out to by `collectors/sources/platform_families.c`. Members keep their ids and stay runnable by id. A new tenant row joins its family automatically; a new platform with several tenants gets a family row, not N menu entries.

- Every entity pivot should carry an entity-type label: derived from the parameter its `{q}` is bound to (hpengine rows), declared with `source_def.accepts`, or recorded with its evidence in `core/source_accepts.c` (hand-written run()). `text`/`*` means a free-text search. Never guess a label from a source's name.
- ONE vocabulary (2026-12-13): the router's 26 types in `core/route_types.c` (one parameter-name table `RT_PARAMS`, the hand table, declared accepts). The card's coarse `entity_types` mask is derived from it by `route_card_bits()` only; never add a name or a type on the card side. After any name/label change, diff `--list-pivots` before/after with `tools/diff_pivot_labels.py` and justify every CHANGED label in the commit: `docs/rules/entity-types.md`.
- An empty answer is `empty`, not `failed`; a missing key is `gated`.
- A family run with any member's records is data; the family notice states answered/failed/quarantined/not-run/not-asked member counts in-band.

Detail: `docs/rules/rule5-platform-families.md` — read it before adding a family or a pivot's label. Measurements and what is still open: `docs/catalogue-audit-2026-12-06.md`.

## Engine subtleties for row authors

- `page_size` makes `page_param` an OFFSET; on a page-NUMBER API put the size in the URL (`make lint-sources` fails `page-size-on-page-number`).
- Never freeze a date into a URL: use `{date}`, `{date-7d}`, `{ago:N}`.
- Declare `title_keys`/`id_keys` for anything not named `name`/`title`/`id`.
- Adding an `hp_source` field: add it to `STR_OPTS`/`INT_OPTS` in `native/tools/gen_hp_batch.py` in the same change.
- Collectors read credentials through `jo_getenv()`/`jo_env()`, never a direct `getenv`.
- No response-size limit on a source since 2026-12-02 (owner's decision); memory is the bound, so large JSON arrays stream record by record. Detail in `docs/rules/source-pages-api.md`.

Detail: `docs/rules/engine-row-authoring.md` — read it before authoring rows. History: `docs/history/engine-row-authoring-history.md`.

## Process rules (standing instructions)

- Batch numbers are claimed by whoever merges first: check `origin/main` before generating, re-check at merge, renumber BEFORE merging main.
- After a beat ships, the C is the maintained copy; generators refuse to overwrite without `--force`.
- Every UA/contact decision lives in `core/host_agents.def`; bisect the agent before writing off a 403.
- SEC contact is a credential, `SEC_CONTACT`; unset, no request goes to an SEC host. No personal address belongs in the tree.
- Run every gate on the merged TREE; commit and push a merge as soon as it builds and passes.
- Never an empty commit to re-trigger CI; "just flaky" is a question, do not widen slack.
- A new beat's group goes in `native/tools/gen_collectors_def.py`, never hand-edited in `core/collectors.def`.

Detail: `docs/rules/process.md` — read it before generating batches, merging or touching CI. History: `docs/history/ci-and-tests.md`, `docs/history/tls-and-agents.md`, `docs/history/batches-and-tooling.md`.

## Commands (run from `native/`; use `JO_DB` on a scratch file)

```sh
make                 # full build (-Wall -Wextra), tree at 0 warnings
make selftest        # DB integrity, schema objects, llm probe
make unit            # tests/unit/run.sh against a scratch DB
make hptest          # offline check of the hpengine guarantees
make authtest        # JWT / tenant auth
make pagewalktest    # paging + disclosure engine
make htmlparsetest   # the one anchor scanner
make rsstest         # dead feed = failed fetch, empty feed is not
make lint-sources    # dup ids/endpoints, quarantine-empty, snprintf guards, page-size/csv-delim/detail-self-hop
make source-floor    # collectors still register (tools/source-floor.txt)
make registry-floor  # the binary's registry: no DUPLICATE/OVERFLOW/NEVER-RUNS
make source-count    # the authoritative registered count
make audit-sources   # discard patterns, 0 findings expected
make collectors-def-check   # every collector key has a group
tools/ci_concurrency_gate.sh ./bin/japanosint 1.0   # event loop stays free under load
```

CI also runs TSan and ASan builds and the client's `vitest`/`vite build` (`.github/workflows/ci.yml`).

## Where things live

```
native/source.h                    the ONE data-acquisition ABI (source_def + intel_sink)
native/lib/hpengine.{c,h}          declarative deep-record collector engine
native/collectors/sources/*.c      hand-written collectors, one file per family
native/collectors/feed/generated/  generated scheduled feed collectors (vsrc*)
native/collectors/pivot/table/*.c  hpengine tables (hp*, hp2*, hp3*) — the strict set
native/collectors/pod/*.c          enrichment/maintenance pods
native/core/                       db, http, intel sink, dispatcher, pipeline, HTTP API
native/data/tls/                   the intermediates our upstreams omit (core/catrust.c)
native/tools/                      lint_sources.py, gen_hp_batch.py, probe_hp_batch.py, audits
docs/                              plans, evidence TSVs, docs/history/ (dated history)
```

The Makefile globs `collectors/` recursively; do not flatten it. Batch tooling table (probe, exclusions, pagination, reachability, emit audits, feed discovery, WordPress sweep, `cleanup_stale_uids.py`) is in `docs/history/batches-and-tooling.md`.

## Search results: outcome, provenance, sourced edges, cache-friendly prompts

- Every pivot result is judged `data`, `empty` or `not_obtained` (`core/result_judge.{c,h}`); `success` means data, confidence 0 otherwise. A collector does not judge itself (honest empty = no record, refusal = failure / jo_needs_credential); an hpengine row may declare `outcome_when = "path=value:outcome"`: the dispatcher hands the declaration to the judge (`rj_declared`), which reads it against the record; the engine never stamps an outcome into a record. A row whose payload is mostly static text, links or the echoed entity must say so rather than rely on the fallback.
- Every finding carries a `provenance` block (how obtained, host, HTTP status, time, `is_evidence`); what is not known is `unknown`, never `live_query`.
- A graph edge without evidence is refused and counted. Search records one `reported_by` edge per finding that actually obtained the value, weighted by its provenance — never seed × discovered fan-out.
- Analysis and follow-up prompts keep everything fixed first and the fenced query last, so llama-server reuses the prefix (`cache_prompt`, `id_slot`, `LLAMA_PARALLEL`). Do not put per-query text ahead of the examples; with an embedding server the example block opens with the fixed `core`/`spine` examples and the retrieved ones follow. `test_prompt_prefix` pins it.
- An answer a source gives for ANY entity is not a finding: `pivot_sweep.py run --impossible` + `template` asks two impossible values and compares answer shapes; `native/data/answer-templates.tsv` lists the measured templates, judged not_obtained (`core/answer_template.h`). Prefer fixing the row (`href_must`, `outcome_when`) when the template has a declarative cure.

History and measurements: `docs/history/osintsaas-mechanics.md`.
## Code ported from OSINTsaas

The 68 hand-written files and 7 tables taken from OSINTsaas were audited on 2026-12-07 against what OSINTsaas itself later found (`docs/osintsaas-port-audit-2026-12-07.tsv`). What it established, for any collector:
- Never parse a number out of an error or deprecation body (`strtod`/`atof` on Etherscan V1's notice gave `balance_eth: 0`); a refused or failed upstream returns -1, not 0 records with rc 0.
- A key that is read must be sent; a keyed upstream with no key is not called, and its refusal is never "nothing found" or a clean verdict (CLEAR, SAFE, "appears secure").
- A 403/429 or a bot wall is not a profile; a page's own chrome is not a mention.
- A duplicate of an existing source stays registered and runs the one better implementation; it is never deleted.
- HTTP log lines never print query strings (keys live there).

History: `docs/history/osintsaas-port-audit.md`.

## Cadence, source pages API, embeddings and tenancy

Every source declares `update_interval_sec`; `sched_row_interval()` is the one composition and `sched_next_due()` the one next-due function. Source settings keys are a CLOSED set. Every similarity threshold lives in `core/thresholds.{c,h}` (`threshold_get`), never a bare constant. CORS is an explicit allow-list (`JO_CORS_ORIGINS`). Measure a search-routing change with `JO_DB=<scratch> japanosint --route-eval docs/routing-eval.tsv` before and after (the binary refuses the default DB without `JO_DB` or `--live-db`).

Detail: `docs/rules/cadence.md`, `docs/rules/source-pages-api.md`, `docs/rules/embeddings-thresholds-tenancy.md` — read the one for your topic. History: `docs/history/cadence-and-scheduling.md`, `docs/history/batches-84-86-caps-static-cadence.md`, `docs/history/source-pages-api-and-settings.md`, `docs/history/embeddings-and-thresholds.md`, `docs/history/infra-audit.md`.

## Pointers

`docs/SOURCE_EXHAUSTIVENESS.md` (rule 2), `docs/SOURCE_COUNT_LEDGER.md`, `native/collectors/SOURCE_REALITY_REPORT.md`, `docs/OPEN_ITEMS_2026-10-20.md`, `docs/registry-health-sweep-2026-10-25.tsv`, `docs/source-scheduling-audit-2026-11-14.md`, `docs/DOCS_PRUNE_2026-11-16.md`, and `docs/history/*.md` (the topic files named in the sections above).
