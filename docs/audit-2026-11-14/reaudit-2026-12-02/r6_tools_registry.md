# R6 re-audit: tools, CI, tests, registry data, docs (read-only)

Registry listing saved: `.../reaudit/r6_sources.txt` (111,255 lines, scratch DB `r6.db`). Also `r6_groups.json`.

## Findings

### R6-01 (med) CLAUDE.md "Cadence policy" still carries unresolved merge text that contradicts the merged code
- CLAUDE.md:232 "Real-time feeds (`wolfx-eew`, `jma-tsunami`) are held at the policy until given their own interval."
- Code: `native/core/cadence.c:168-174` `cadence_exempt_reason()` returns "realtime" for category `transport` and for any interval below `realtime_max_sec` (default `CAD_DEFAULT_REALTIME_SEC` = 3599, `cadence.h:57-58`). `wolfx-eew` (interval=10) and `jma-tsunami` (interval=60) are in the registry, so both are exempt, not held.
- CLAUDE.md:233 (CONFLICT line) names `CAD_REALTIME_SEC (300 s)`. That symbol exists nowhere (grep over core/lib/collectors/tests). The real constants are `SCHED_FRONT_SEC 300` and `SCHED_RT_RESERVE 64` (`core/scheduler.c:1264-1265`). The scheduler comment says the exemption covers 3,168 rows.
- CLAUDE.md:234 (JO_SCHED_WORKERS CONFLICT) is resolved in code (`scheduler.c:2198` default 96, clamp 1-256) but still reads as an open conflict.
- Fix: delete the two false statements, state the merged rule (exempt: pod, transport, interval < `realtime_max_sec`; `SCHED_FRONT_SEC` governs queue reserve only), drop the resolved CONFLICT lines.

### R6-02 (med) OpenAlex key: the gate accepts a workspace key but the request never sends it
- `native/lib/hpengine.c:4999-5000`: `key = hp_run_key_for(s->key_env); if (!key) key = getenv(s->key_env);` The gate passes when a workspace supplied the key.
- `native/core/httpclient.c:952`: `const char *key = getenv("OPENALEX_API_KEY");` appends `api_key` only from the process environment.
- Result: a workspace-only OpenAlex key passes the `key_env` gate (about 10+ rows in hp3b22_deeparchive.c:3323,3344 and hp3b38_africa.c:1018-1207) and the request goes out keyless. That is the 429 "no API key" refusal the row's comment says the key was added to avoid. CLAUDE.md names this exact class ("a direct `getenv` of a credential is a workspace key that never arrives").
- Related: hpengine.c:5000 also reads `getenv`, not `jo_getenv()`. Two per-thread credential mechanisms coexist (`hp_run_key_set`/`hp_run_key_for` and `jo_env_resolver_set`/`jo_getenv`), which is the "keep one API" CONFLICT in CLAUDE.md, not reconciled. `tools/lint_env_readers.py` only checks numeric parsing, so it cannot see this.
- Fix: read the key with `jo_getenv`, or pass the resolved key into the URL decorator. Add a lint for `getenv("*KEY|TOKEN|SECRET*")` in core/lib.

### R6-03 (med) Tools that fetch outside `jo_tls.py` / `jo_http.py` (one TLS context rule, CLAUDE.md 4c)
Bare `curl` with the system CA and default ciphers, no `JO_CURL_TLS`. Legacy-cipher Japanese hosts will read as dead:
- `native/tools/wp_title_scan.py:37` (the rule-named WordPress scan; `UA` at :14 is hardcoded and includes a URL)
- `native/tools/socrata_id_churn.py:70` (own `UA` at :41)
- `native/tools/wd_harvest.py:31` (own `UA` at :27, contains a URL and a GitHub handle)
- `native/tools/audit_distinctness.py:514` (UA from `AK`, but no `JO_CURL_TLS`; sibling tools build_feed_manifest, discover_feeds, feed_collision_check do pass it)
Fix: pass `*_jo_tls.curl_args()` and `jo_http.curl_header_args(url)` as the sibling tools do.
Note: `measure_thresholds.py` and `probe_hp_batch.py` (uses jo_tls) are fine; `measure_thresholds` urllib calls only reach the operator's own API and an embedding server.

### R6-04 (low) Manifest and registry read outside the shared parsers
- `native/tools/split_beats_by_body_type.py:169-181` and `split_beats_by_theme.py:533-545` read and rewrite manifest lines with their own `line.split('|')`, `fld[12]` edit and pad-to-13-fields. They are not on `manifest.py` (CLAUDE.md 4c: "do not write another"). Neither is in CI. A `\;`-swallow or a duplicate key is not seen.
- `native/tools/batch_exclusions.py:350-362` runs `--list-sources` and parses it with its own regex, although `jo_registry.list_sources/parse_list_sources` exists (`jo_registry.py:76-92`). It also imports only `manifest.iter_lines`.
- Other TSV readers (analyze_fleet, compare_sweep, feed_batch_tsv, promote_candidates, etc.) parse tool result files, not manifests. I did not flag them.

### R6-05 (low) Silent skip in unit tests when a python stub cannot start
- `native/tests/unit/test_arcgis_dir.c:132-135` prints "stub unavailable, skipped" and `return 0`, so the whole test passes with zero assertions. Same shape at `test_ckan_paging.c:130-131` and `test_alert_semantic.c:110-113` (the second half of the semantic test).
- The stubs use fixed ports (18377, 18480). A port clash or a missing python3 in a runner turns the test green silently. CI installs python3, so it is not firing today, but `make unit` cannot tell a skip from a pass.
- Fix: return non-zero unless `JO_UNIT_ALLOW_STUB_SKIP=1`; or bind port 0.

### R6-06 (low) Descriptions that state a row's status, and a removed-sources ledger that is now stale
- `native/collectors/sources/wifi_networks_mls.c:36`: `.description = "Retired upstream (Mozilla Location Service shut down); emits no rows."` Rule 1b: never put "down" (or a status) in name/tags/description. The `run` also returns 0 with a stderr line only ("nothing fetched is not an error", :25-28); it is the hardcoded "reasoned empty" CLAUDE.md says goes stale. It gets a fetch with no request. Row is `wifi-networks-mls`, collector cyber, interval 86400.
- No other name carries a status word. The "down", "RETIRED", "Discontinued" and "dead" hits (about 159 names contain "down") are publisher titles or the word "download", "breakdown", "Downing". Not a violation.
- Seven ids in `docs/removed-sources-2026-10-25-html-dead.tsv` are registered: CZ_CUZK_CADASTRE, EU_ECB_SUPERVISED_ENTITIES, FI_EDUSKUNTA_RECORDS, NO_STORTINGET_DATA, US_FCC_ENFORCEMENT, ZA_GOVERNMENT_GAZETTE, ZA_MUNICIPAL_MONEY. All are re-pointed rows (C comments "RE-POINTED 2026-10-2x (open item B2)"; fcc_enforcement.c uses `/api/content.json`). They are not the 2026-11-30 restoration. The removal TSV does not say they came back. Add one line to each file or to the ledger so the "removed but registered" check is explainable.
- Every other `removed-sources-*.tsv` id is unregistered (0 of 19 files, checked on column 1; `2026-11-11-twins.tsv` column 1 is `removed_id`, 0 registered).

### R6-07 (low) Collector grouping: a keyword splitter misfiles rows; one group is a platform bucket
- Counts (`r6_sources.txt`): kind feed 109,003, pivot 2,232, pod 19, probe 1 = 111,255. Every registered collector key has a parent in `core/collectors.def` (799 entries, 0 unassigned).
- Group sizes: grp_opendata 25,798; grp_government 24,688; grp_geo 8,376; grp_media 7,453; grp_safety 6,613; grp_environment 6,035; grp_corporate 5,507; grp_health 4,877; grp_science 3,925; grp_culture 3,517; grp_education 2,962; grp_infrastructure 2,809; grp_transport 2,769; grp_legal 2,019; grp_cyber 1,333; grp_social 1,170; then 12 groups under 330 (grp_internal 19).
- Over 5,000: grp_opendata (portal-platform bucket, classified by software not subject, e.g. a Telstra payphone layer and a Virginia health CSV sit together), grp_government (collector `frgov_mairies` alone is 6,185), grp_geo, grp_media, grp_safety, grp_environment, grp_corporate. Only `frgov_mairies` (6,185) is a single collector over 5,000.
- Sample of 40 (4 from each of the 10 largest groups). Misfiled:
  - `hp3b57_jpedu` (1,150 rows, "universities & colleges", e.g. 北陸学院 staff register) is parented to grp_science, not grp_education (`collectors.def:499`).
  - `uk_gov_health_social`: "Parliamentary Contributory Pension Fund" under grp_health.
  - `jp_gis_economy_business`: 千葉ブランド水産物取扱飲食店 (a restaurant layer) under grp_corporate.
  - `eu_gis_culture_recreation` (379 rows): Portuguese "Culturas" means crops (`...OB_313_Bio_ServicosEco_PolinizacaoCulturas`, `...Agua_CulturasRegadio`); `split_beats_by_theme.py:106` has bare `'cultura'`, `'mercado'`, `'kultur'`. Random 12 of those 379 included "Thema", "Structuur", "Afvoer", "Canicule - vigilance rouge", which no keyword in the list explains.
  - The other 28 samples fit their group.
- Fix: move hp3b57_jpedu to grp_education; require word boundaries or Portuguese `cultura` exclusion in the splitter; audit rows with no keyword hit.

### R6-08 (low) CI: one report-only step is stale; no gate fakes success
- `.github/workflows/ci.yml:275-285` "Manifest pagination" is `continue-on-error: true` by design and discloses itself in the step summary; the "104 rows untriaged" text dates from 2026-10-06. It is the only `continue-on-error`; no `|| true` anywhere.
- Every CLAUDE.md "Commands" gate is run in ci.yml (selftest, unit, hptest, authtest, pagewalktest, htmlparsetest, rsstest, lint-sources, source-floor, registry-floor, audit-sources, collectors-def-check, ci_concurrency_gate; also env-doc-check, tools-selftest). Only `make source-count` is absent (a measurement, not a gate).

## Checked and sound
- Personal addresses: none outside docs TSVs. All `@gmail`/`@proton` hits are prompt/test examples (`core/prompts.c`, `core/breach_monitor.h`). `ops@example.test` in `jo_http.py` self-test. `host_agents.def` HA_SEC is a `%CONTACT%` template. UAs in `hp3b38_africa.c` use `contact@japanosint.local` (non-personal).
- `docs/down-sources.tsv`: 736 rows, 736 unique ids, 0 unregistered (648 + 88, matches the 2026-11-30 note).
- `lint_env_readers.py`: 0 findings. `gen_env_doc.py --check`: ENVIRONMENT.md current (473 variables). `lint-sources` runs `lint_env_readers`.
- Referenced paths and symbols: scanned every `native/ docs/ core/ lib/` path and every backticked snake_case C identifier in tools, tests, Makefile, ci.yml, CLAUDE.md. Only misses are examples or generated outputs (`core/a.c`, `tools/.reg.c`, `docs/threshold-labels.json`, `tests/contract/verdicts.tsv` output). 60+ named symbols and env vars all exist except `CAD_REALTIME_SEC` (R6-01).
- All 14 `docs/history/*.md` names in CLAUDE.md exist (15 files incl. `source-count-ledger-notes.md`); every pointer in "Pointers" exists.
- Unit tests: 159 `test_*.c`, none with fewer than 3 assertions, no duplicate file names, `assert()` is live (no `NDEBUG`). `run.sh:32` builds with `-Werror=implicit-function-declaration`. No test references removed behaviour; `geojson-file` fixture is compiled out unless `-DJO_TEST_PODS`, and no test needs it.
- Tools using `manifest.py`: audit_batch_emit, audit_batch_pagination, audit_batch_reachable, gen_hp_batch, probe_hp_batch (`parse_opts`, `opt`).
- Floors: `registry-floor.txt` and `source-floor.txt` = 111255 = binary's line count; CLAUDE.md headline 111,255 matches. `docs/history/rule1b-down-sources.md:42` says 111,256 (main's count, explained in CLAUDE.md:8 by the `geojson-file` fixture).
