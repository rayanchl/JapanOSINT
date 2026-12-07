# fix_opendata6: batch 74 (14,590 Socrata datasets) split into subject collectors (2026-12-07)

Local commits on `od-b74` (from origin/main ea2d5d1e), not pushed. No second mapping was written: the title, publisher-category, publisher-tag and pass-4 (widened tags, descriptions) tools were extended to the five batch 74 files and run in the same order as for batch 66/67. Placement is a pure function of the served text and the rules in the tools; no per-row judgement placed or removed a row. Only `.collector` changed in the five tables (7,907 rows, one line each); the source count is unchanged (129,149).

## What was extended
- `split_beats_by_theme.py`: `OD_TABLES` + `hp3b74_socrata_1..5`; `od_base()` (hp3b74_socrata_3 -> `hp3b74_socrata`: one collector family over five files), `od_rows()` carries `base` and `placed` (batch 74 rows are written with the family key `hp3b74_socrata`, which is not a placement), `od_key()`, `JO_OD_ONLY=<prefix>` scopes a run to given tables, `apply` replaces the family key with `<family>_<subject>`.
- `od_publisher_categories.py`, `od_publisher_tags.py`, `od_pass4.py`, `od_pass4_fetch.py`: use `placed`/`od_key`; evidence writers MERGE (the earlier passes' evidence TSVs keep every earlier line); `gen_collectors_def.py` labels via `OD_BASES`, so the 14 new keys `hp3b74_socrata_<subject>` get their label and group from the same table as every earlier portal (`make collectors-def`: 949 collectors, 0 unassigned).
- Socrata keeps EU-hosted domains (dati.lombardia.it, transparenciacatalunya.cat, opendata.rdw.nl, data.cdp.net) in a separate catalogue: ids the US catalogue does not know are asked of `api.eu.socrata.com` (867 rows, 5 still not served by either).
- The publisher category and tags are read for real from `api.us.socrata.com/api/catalog/v1?ids=` (`classification.domain_category`, `categories`, `domain_tags`), descriptions from the same record.
- Batch 74 only, drop-only checks (they remove placements, never add): `TITLE_VETO` (Colombian transparency-law documents: publication scheme, classified-information index, information-asset registers, annual acquisition plans), `CAT_VETO` (department/permit buckets `Finance & Operations`, `Permits and Licensing`, `Legislacio-justicia`, `Urbanisme-infraestructures`), `CAT_CONFIRM` (a broad bucket category places a row only if the title carries a word of that subject), opaque titles (fewer than two words of 4+ letters: `layer_0`, `Zip Code`) are not placed by category, tag placements need the title and publisher labels to back the tag (`b74_check`), a geographic title (district, boundary, footprint, places, tract) is only placed as geo by description.
- No manifest was mirrored: batch 74 has no `candidate-sources-batch74` manifest in the tree (`docs/verified-sources-batch74.tsv` is an evidence table, not a parseable manifest).

## Rows placed: 7,907 of 14,590 (54.2%); 6,683 stay in `hp3b74_socrata`
By pass: title 4,861, publisher category 2,765 (2,584 US catalogue + 181 EU catalogue), publisher tags 202 (195 + 7), pass 4 group A (widened tags) 29, group B (descriptions) 50.

| subject | total | title | category | tags | p4 A | p4 B |
|---|---|---|---|---|---|---|
| health | 1,675 | 1,217 | 420 | 26 | 9 | 3 |
| education | 1,157 | 614 | 537 | 3 | 1 | 2 |
| transport | 985 | 588 | 387 | 7 | 1 | 2 |
| budget | 661 | 549 | 90 | 20 | 1 | 1 |
| environment | 506 | 275 | 215 | 13 | 1 | 2 |
| economy | 497 | 358 | 133 | 4 | 1 | 1 |
| safety | 467 | 292 | 162 | 10 | 2 | 1 |
| culture | 419 | 299 | 115 | 5 | 0 | 0 |
| geo | 405 | 238 | 156 | 2 | 4 | 5 |
| energy_utilities | 291 | 182 | 102 | 6 | 1 | 0 |
| government | 289 | 249 | 25 | 9 | 5 | 1 |
| population | 260 | 0 | 208 | 41 | 2 | 9 |
| housing_planning | 244 | 0 | 182 | 40 | 0 | 22 |
| telecom | 51 | 0 | 33 | 16 | 1 | 1 |

(population, housing_planning, telecom are assigned only from the publisher's category, tags or description, never from a title, as for the earlier portals.)

## Left unplaced: 6,683 (first reason the passes recorded)
| reason | rows |
|---|---|
| tags (or category) name no subject: places, programmes, dates, formats, generic words (pass 3 note; pass 4 widened tags still name none for 3,363) | 3,528 |
| publisher serves no tags and no category (Socrata catalogue: 875 of these have no description at all, title only; pass 4 descriptions name no subject for 1,334, one keyword 68, several subjects 40, geographic title 8) | 1,450 |
| category names no subject (uninformative / generic bucket) | 561 |
| a single tag not backed by the title or the category | 359 |
| broad category not confirmed by the title (incl. opaque titles) | 303 |
| tags name two or more subjects | 179 |
| tag outside the category's subjects | 98 |
| category names several subjects and one tag agrees / mixed category | 61 / 33 |
| vetoed (title veto, category veto, tag contradicts title, tax tag) | 55 + 24 + 2 + 11 + 14 |
| metadata not served by either Socrata catalogue (id not returned) | 5 |
Nothing is guessed for a row whose metadata was not obtained: it is counted above and stays.

## Accuracy: seeded hand reads (title vs subject), one reader (the author of the rules), not blind
Bar 85% clearly right; rules tightened (drop-only) between reads until a read cleared it.
- Title pass (unchanged rules, 4,861 rows): seed 20261207, 150 read: 131 right (87.3%), 13 doubtful, 6 wrong (`Club Militar` under culture, a migration table under geo, VA housing loans under health, an `Art.` legal procedure under culture, a camps list under safety, `power of sale` under energy). Shipped.
- Publisher category (pool after each tightening): seed 20261207 (3,546): 124 right (82.7%); seed 777 (3,348): 126 (84.0%); seed 4242 (3,328): 116 (77.3%); seed 31337 (2,702): 119 (79.3%); seed 555 (2,587): 130 right, 16 doubtful, 4 wrong (86.7%); shipped (2,584 after one more transparency-title veto). Fixes between reads: transparency-law document titles, `Finance & Operations` / `Permits and Licensing` buckets, CAT_CONFIRM title words for 9 broad bucket families, opaque-title veto. EU-catalogue increment (Catalan and Italian categories): seed 99 (pool 215): 121 right (80.7%), wrong from `Legislacio-justicia` and `Urbanisme-infraestructures` lookups (municipalities, postal codes, ordinances); both categories vetoed; seed 1234 (pool 181): 139 right, 9 doubtful, 2 wrong (92.7%); shipped (181).
- Publisher tags: seed 20261207 (pool 663): about 116 right (77%): lone `housing`/`school`/`traffic` tags on contractor, meal-payment and web-analytics tables. `b74_check` added (pool 195); seed 777: 134 right (89%); shipped. EU increment: pool 34 read whole, 24 right (70%: health-by-province tables under population, a legal-entities table under safety); rule tightened (tag placement needs the category to be unreadable by the rules only if the title says the subject), pool 7 read whole, 7 right; shipped (7).
- Pass 4: group A pool 30 read whole (5 `Colombia Mayor`/`adulto mayor` rows read as government: stem fixed), then pool 25 read whole: 22 right (88%); group B pool 58 read whole: 47 right (81%), wrong census-in-description of district/boundary layers, `ADULTO MAYOR`; rule `title-geographic` added (9 rows removed), remaining 49 about 45 right (92%). EU increment: 5 rows read whole, 3 right (covenant of mayors and a ski-masters register wrong): pass-4 b74 pooled 79 rows, about 70 right (89%); shipped.
Caveats: large families (Colombian universities, Nova Scotia air-quality hourly files, Texas meal programmes, Lombardy municipal files, CDC NNDSS) weight every sample. Doubtful rows are ones whose publisher label is faithful but the table is mostly about something else (public-safety `Calls for service` under safety is right; a food-programme contact list under health is kept).

## Also-listed
`core/also_listed.def` is NOT extended: the generator's input (the pass 3 evidence, `opendata-publisher-tags.tsv`) does cover batch 74 rows, but 60-listing reads of what it produced at three tightenings (seeds 20261207, 777, 4242) stayed near 70% right with 10-13% clearly wrong (a comptroller-reports table under health and police, an illegal-dumping table under health, a street-condition table under housing, culture from `Comercio, Industria y Turismo`), against 73% / 3% for the earlier tables. `gen_also_listed.py` now maps a subject to `<family>_<subject>` through `base` (needed for correctness) and lists no row of `hp3b74_socrata` (`NOT_LISTED_BASES`, reason in the file); the def is byte-identical (2,269 listings) and `make also-listed-check` passes.

## Verification (JO_DB=/tmp/b74.db)
- `make -j6`: 0 `warning:` lines. `selftest`, `lint-sources`, `source-floor` (129149 >= 129149), `registry-floor` (0 duplicates, 0 never-runs, 0 kind-mismatches), `audit-sources` (0 findings), `collectors-def-check` (949 collectors, 23 groups, 0 unassigned), `env-doc-check`, `also-listed-check`, `tools-selftest`, `test-coverage-list`, `hptest`: all rc 0. `make source-count`: 129,149 (no row added or removed).
- `git diff origin/main -- native/collectors`: 7,907 lines changed, all `.record_type = "dataset-record", .collector = "..."`.
- Census `docs/source-pages-revamp/collector-census-2026-12-07.tsv` regenerated; `core/collectors.def` regenerated by `make collectors-def`, never hand-edited.

## Re-run
`JO_OD_ONLY=hp3b74 python3 tools/od_publisher_categories.py fetch --table hp3b74_socrata_N` then `map --table ...`, `plan-file`, `od_publisher_tags.py map|plan-file`, `od_pass4_fetch.py fetch`, `od_pass4.py map|plan-file`, each applied with `split_beats_by_theme.py apply <plan> <files>`. The catalogue cache is `/tmp/od_cache` and `/tmp/od_desc` (not committed). A rule word not named in the tools places nothing.
