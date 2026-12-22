# Catalogue audit and unification — 2026-12-06

Triggered by a person search whose run view was a column of red `failed`
rows: eight WEKO3 university repositories, a Kenyan DSpace repository,
CiNii, the NDL authority file. None of them was broken. This file records
what was measured, what branch `catalogue-unify` changed, and what is still
open. Figures are from `japanosint --list-pivots` / `--dump-source-cards`
on the day.

## What the screen was saying

| Row | What it really was |
|---|---|
| `JO35_WEKO_*`, `JP25_JPARCH_WEKO_*` | One WEKO3 tenant (a JAIRO Cloud institutional repository) per row; the prefix is the authoring batch (35, 25), not what the row does |
| `KE_KARATINA_REPOSITORY` | A DSpace 7 repository in Kenya, from the Africa batch |
| `DB SEARCH` | `JP_CORPUS_LOOKUP`, the local database (the client renames it) |
| every `failed … no_data` | The upstream answered and held nothing for the name — an honest empty, drawn as a failure |

Why they were asked: the router ranks ~2,300 entity pivots by embedding
similarity to the query, and a personal name sits close to "repository
record: every creator with affiliation", so the LLM's 60-slot menu filled
with repository tenants.

## Findings

1. **Empty answers shown as failures.** `pipeline.c` mapped every
   unsuccessful dispatch to `failed`; `results_count` was hard-coded to 1 on
   success.
2. **One platform, many services.** 14 URL-template families hold 300+
   pivots; the largest is WEKO3 with 158 tenants. Each tenant was routed,
   dispatched and drawn on its own.
3. **Pivots did not say what they accept.** 162 of 2,278 pivots carried an
   entity-type label; 2,116 did not, so nothing kept a personal name away
   from IP-, vessel- or aircraft-only lookups.
4. **No national aggregator in front of the repositories.** IRDB has no
   search API (its OAI-PMH endpoint answers; search pages 403/404). CiNii
   Research's OpenSearch does, with `dataSourceType=IRDB`.
5. **Category sprawl.** 195 distinct category strings across 114,517
   sources; 50.2% use one of the 31 canonical values. The rest were left to
   an embedding vote even when the word is a plain synonym ("open-data"
   25,993, "local-gov" 8,725, "corporate" 2,619, "opendata" 1,938).
6. **Exact duplicate endpoints.** 18 groups / 43 pivots call the same
   method + URL. Real twins among them: `RIPESTAT_*` vs `RIPE_*` (five
   pairs, stat.ripe.net), the six `JP_GBIZINFO_*` rows (same search, each
   with a different detail hop — legitimate facets, now one family),
   `DK_CVRAPI_ENTITY` / `DK_VIRK_PARTICIPANTS` / `DK_CVR_BRANCH_UNITS`, and
   `JP25_JPARCH_WIKISOURCE_JA_SEARCH` vs `JP25_JPMEDIA_JA_WIKISOURCE_SEARCH`.
   **Reported, not removed** (house rule 1b).
7. **Three id styles.** 94,293 batch-prefixed (`JO35_…`), 13,864
   lower-kebab, 6,349 upper-snake. The prefix records the authoring batch,
   not the subject. Ids were **kept** (owner's decision): stored records,
   alerts, saved searches and cases reference them.
8. **Manifest drift — not re-measured.** `CLAUDE.md` records 48 of 79 beats
   differing from their manifests (62,461 lines) on 2026-09-11. The C is
   the maintained copy by policy; re-measuring needs each beat's generator
   settings reconstructed and was out of scope.

## What changed (branch `catalogue-unify`)

| Area | Change | Where |
|---|---|---|
| Status | `no_data` → `empty` (neutral), `needs_credential` → `gated`; real record counts; `empty_services` / `gated_services` stats | `core/pipeline.c`, `core/progress.c`, web `PipelineView.jsx` / `SearchCard.jsx`, iOS `PipelineView.swift` |
| Families | 12 platform services registered as pivots, fanning out to members matched by URL pattern; members hidden from both menus but runnable by id; records filed under the family with `sub_source_id` = member | `core/source_family.{c,h}`, `collectors/sources/platform_families.c`, `core/service_vec.c`, `core/osint_dispatch.c` |
| Index gate | WEKO3 asks CiNii (IRDB) first: a clean zero → no tenant asked (1 request instead of 158); anything else → every tenant. `JO_FAMILY_INDEX_FIRST=0` disables | `platform_families.c` |
| Entity types | New `text` type (free-text search parameters, incl. other-language spellings); `source_def.accepts`; evidence table for 380 hand-written pivots; follow-up menus drop pivots that are labelled, take no free text and accept none of the known entity types | `core/source_card.{c,h}`, `core/source_accepts.{c,h}`, `source.h`, `core/pipeline.c` |
| Categories | 115-word synonym table → `category_provenance='synonym'`, confidence 1.0; the vote no longer guesses those | `core/source_category.{c,h}` |

Labelled pivots: **162 → 1,504 of 2,290.**

Live checks (scratch DB): WEKO3 for a nonsense name → index total 0, 0 of
158 asked, `empty`. For 山中伸弥 → index 99 records, 158 asked in ~30 s,
4 records stored with per-tenant uids, TKFD's 403 counted as failed.

### Platform families

| Family | Members | Platform |
|---|---|---|
| `WEKO3_REPOSITORIES` | 158 | WEKO3 / JAIRO Cloud (CiNii IRDB gate) |
| `CKAN_PORTALS` | 46 | CKAN `package_search` |
| `DSPACE_REPOSITORIES` | 23 | DSpace 7 discover |
| `AT_RIS_SEARCH` | 18 | Austrian RIS |
| `EIDA_WFCATALOG` | 13 | EIDA WFCatalog |
| `FDSN_STATION_AVAILABILITY` | 12 | FDSN availability |
| `MASTODON_TAG_TIMELINES` | 6 | Mastodon tag timeline |
| `WIKIMEDIA_JA_SEARCH` | 6 | MediaWiki search |
| `GBIZINFO_BY_NAME` | 6 | gBizINFO |
| `KR_LAW_SEARCH` | 5 | law.go.kr (key-gated) |
| `RIPEDB_ROUTES_BY_ORIGIN` | 4 | RIPE DB inverse origin |
| `RIPEDB_AUTNUM_GRS` | 4 | RIPE DB mirrored aut-num |

## Deliberate limits

* **The gate does not narrow.** CiNii's dc:source named exactly the
  tenants that answered for 山中伸弥, but 10 of 99 records had no
  dc:source and 42 only a handle, so a narrowed fan-out could not be shown
  complete. A zero from the index can still miss a record the index has
  not harvested or that matches only a repository's full text; the notice
  says so on every run.
* **Phase 1 is not filtered by entity type** — entity types are not known
  until the analysis that also picks phase-1 services. Families fix the
  phase-1 clutter; the type filter applies from round 2.
* **36 hand-written pivots stay unlabelled** (counted 2026-12-21 on the
  merge of PR #145 with main 8fdde9b6: `--list-pivots` rows with engine
  `native` and an empty `route_types`; 45 on 2026-12-14): those whose
  2026-12-13 reading was gated, refused, unanswered or empty, fixed pages
  that only filter their own links by it (CAA and JFTC among them),
  PASSWORD_CHECKER and CWE ids. The 10 listing pages that ignored the
  entity (EARTHQUAKE_MONITOR, CUSTOMS_TRADE, JPX_SHORT_SELLING, ROSENKA,
  PMDA_APPROVALS, MHLW_LABOR_VIOLATIONS, MLIT_NEGATIVE_INFO,
  FSA_ENFORCEMENT, POLITICAL_FUNDS, DRONE_REGISTRY) are scheduled feeds
  since PR #145 and are no longer pivots. The 2026-12-14 measurement
  labelled 43; 36 already carried a hand-table label, 7 were added to `core/source_accepts.c`, and 3 hand-table labels
  were corrected (`core/route_labels.def`).
* **Synonym table omissions** — research, education, science, registry,
  repository, technology, humanitarian … have no single home among the 31
  and stay with the vote.

## Follow-up, 2026-12-07 (owner's decisions)

1. **Duplicates fused.** Among hpengine rows (a hand-written collector's
   listed URL is its portal, not its endpoint) the exact groups were 8, not
   18. gBizINFO was already `GBIZINFO_BY_NAME`; USASPENDING awards/subawards
   POST different queries and stay separate. The other six are now one
   service each, as families with an explicit member list:
   `RIPESTAT_WHOIS_LOOKUP`, `RIPESTAT_ABUSE_CONTACT_LOOKUP`,
   `RIPESTAT_PREFIX_OVERVIEW_LOOKUP`, `RIPESTAT_ADDRESS_HIERARCHY_LOOKUP`,
   `RIPESTAT_REVERSE_DNS_LOOKUP`, `DK_CVR_LOOKUP`. Live: 193.0.6.139 →
   2 members, 15 records. (Since 2026-12-08 a fused run fetches the
   endpoint once — see 6.)
2. **WEKO3 routes when provable.** Every IRDB record must name a member
   repository in dc:source, directly or through a handle resolved one by one
   via the Handle.net API (≤ 40 per run, ≤ 1,000 records). Live: a title held
   by one repository asks 1 of 158 and finds it; 山中伸弥 (records carrying
   only publisher/NDL links) still asks all 158.
3. **Phase 1 uses the type filter** when the whole query is one email,
   IPv4/IPv6, hostname or phone number (`query_shape_mask`, unit-tested:
   names, postcodes, dates and bare numbers stay unfiltered).
4. **Manifest drift re-measured** row by row with the generator's own
   `emit_row()` (`tools/audit_manifest_drift.py`; rows in
   `docs/manifest-drift-2026-12-07.tsv`). Over 276 manifests / 99,664 rows:

   | verdict | rows |
   |---|---|
   | SAME | 78,175 |
   | ANNOTATED (only `lang`, added to the C by a later sweep) | 13,460 |
   | DESC_ONLY | 13 |
   | **DRIFTED** (a behavioural field differs) | **4,981** in 140 beats |
   | NOT_IN_C (rejected at a gate, renamed or retired) | 3,031 |
   | UNRENDERED (the generator refuses the row) | 4 |

   Most-drifted fields: url 2,228, adaptive_interval 1,779, interval 1,081,
   id_keys 720, page_resume 540, page_size 506, headers 490. Sampled url
   drifts are real repairs (CFTC `$limit=200` → `500&$order=:id`, World
   Bank `per_page` 200 → 1000, Comtrade's fixed 2022 → `{date-1y:%Y}`).
   The C is the maintained copy, so this is the size of what regenerating
   would revert — not something to "fix" in the C. The September figure
   (48 of 79 beats, by whole-file diff) is not comparable: it counted
   header and grouping differences.

5. **Manifests now match the C** (2026-12-08). `tools/mirror_c_to_manifest.py`
   rewrote 18,598 manifest lines in 197 manifests — url, mode, want, the
   column fields and every known opt, taken from the C; prose untouched.
   Fixing the drift tool on the way (comments that closed a row early,
   `.headers` values containing `{key}`, omitted enums) showed 125 more
   drifted rows and 200 rows wrongly reported NOT_IN_C. After:
   **0 DRIFTED, 0 ANNOTATED**; 96,383 SAME, 446 differ only in prose,
   2,831 not in the C, 4 the generator refuses. Every manifest still parses
   clean; `make tools-selftest` passes. `docs/manifest-drift-2026-12-07.tsv`
   is the record of the drift BEFORE the mirror.

6. **One fetch per fused endpoint** (2026-12-08). A per-run response memo
   on the HTTP client (`http_memo_new`, keyed on method, effective URL,
   every header and the body; only completed 2xx answers; never outlives
   the run) is attached to every platform run; fused twins run in sequence,
   so the second reads the first's answer. Live on 193.0.6.139:
   `RIPESTAT_WHOIS_LOOKUP` and `RIPESTAT_PREFIX_OVERVIEW_LOOKUP` each made one
   request instead of two, records unchanged (15 and 2). Unit-tested in
   `test_http_memo.c`.

7. **Rebuilt on main** (2026-12-09). The branch was replayed onto
   `origin/main` (batches to 80, 232,171 sources) instead of its old base:
   - Main had split `CLAUDE.md` into `docs/rules/` and `docs/history/` in
     parallel; its split is kept, this branch's copy dropped, and rule 5
     added to it.
   - Main's typed phase-1 router (`core/route_types.c`) replaces this
     branch's own query-shape filter, which did the same thing more coarsely.
     It listed platform-family MEMBERS by label, which put single WEKO
     repositories back on the menu; members are now skipped there too.
   - The manifest mirror was re-run against main's C: 42,613 lines in 205
     manifests (main had re-grouped 24,359 rows into themed collectors and
     repaired others in the C). After: **0 DRIFTED, 0 ANNOTATED**; 96,356
     SAME, 525 differ only in prose, 2,779 not in the C, 4 the generator
     refuses. All 276 manifests parse.
   - Registry: 232,189 = main's 232,171 + the 18 platform services.

8. **A search's prompts fit the model's context** (2026-12-09). A live run
   was degraded at follow-up round 2 and at the synthesis, both HTTP 400
   from llama-server: the results view was bounded per service (8 records)
   but never in total, so every round's new services grew it past the
   context; round 2's menu was squeezed to its 2,048-byte floor (4
   services) and the prompt still did not fit, and the synthesis had no
   budget at all. `results_view_for_prompt()` now takes the measured budget
   (60% of the room for a round, leaving the rest for its menu; 90% for the
   synthesis) and gives up records per service first (8, 4, 2, 1, 0), then
   the latest services, each step stated in the view and as a
   `results_view_bounded` stage note. Stored results are untouched. Tested
   in `test_prompt_rank.c`.

## Open

1. More families as they appear: the pattern table is in
   `core/source_family.c`; `test_source_family.c` holds a member floor per
   family so a pattern that stops matching fails the build.
