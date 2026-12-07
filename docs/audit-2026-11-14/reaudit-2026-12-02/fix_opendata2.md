# fix_opendata2: RA-14 remainder, open-data rows placed by the PUBLISHER'S OWN category (2026-12-06)

Local commits only, not pushed. Tool: `native/tools/od_publisher_categories.py` (`plan`, `fetch`, `map`, `plan-file`; applied through `split_beats_by_theme.py apply|manifest`, groups through `gen_collectors_def.py`, `make collectors-def`; `core/collectors.def` never hand-edited).
Evidence: `opendata-publisher-categories.tsv` (one line per unplaced row: id, table, platform, host, category as served, tags as served, assigned subject or blank, note, date). 14,580 lines.

## What was done
- The 14,580 rows with no title subject (`.collector` empty after the first pass) were read through the first pass's `od_rows()`. Platform per row: 4,684 Socrata, 5,398 CKAN datastore, 4,481 OpenDataSoft; 17 `ckanhost` rows are catalogue rows, not datasets (never placeable).
- Metadata fetched politely (one host at a time, 0.3 s between requests, every response cached in `/tmp/od_cache`, trimmed to the fields read): Socrata `api.us.socrata.com/api/catalog/v1?ids=` (100 ids per call; `classification.domain_category`, else `categories`); CKAN `package_search` of the whole host (resource id -> package `groups`; `resource_show`+`package_show` per row for hosts over 3,000 packages); OpenDataSoft `/catalog/datasets` listing `metas.default.theme` (or `/catalog/datasets/<id>` per row for hosts over 3,000 datasets). Tags and keywords are stored in the TSV but never used to place a row.
- Mapping (`pub_subject`): publisher category -> the first pass's 11 subjects plus 3 new ones that each had at least 50 rows (telecom 52, population 537, housing_planning 736; groups grp_telecom, grp_opendata, grp_infrastructure). A row with several categories is placed only when every category that maps agrees. Generic buckets and department names ("Government", "Administration", "Services", "Community", "Reference Data", "Other", "Territoire", "Health & Human Services", "Energy and Environment", mixed admin+finance titles) are never a subject.

## Rows placed: 5,565 of 14,580
Per platform: OpenDataSoft 2,091; CKAN 1,673; Socrata 1,801.
Per subject: housing_planning 736, transport 664, environment 659, health 581, population 537, economy 433, safety 349, budget 311, geo 308, culture 286, education 255, government 219, energy_utilities 175, telecom 52.
Cumulative with the first pass: 14,232 of 23,247 rows (61.2%) now sit in a subject collector; 9,015 stay in their portal collector.

## Left unplaced: 9,015
| reason | rows |
|---|---|
| publisher gives no category (CKAN 1,607, Socrata 1,385, ODS 372) | 3,364 |
| category uninformative (generic bucket, department, programme, EU "Population and society", "Administration, Government...") | 3,933 |
| category mixed (two or more subjects, e.g. "Education, culture and sport", "Housing; health") | 964 |
| host unreachable from this container (connection reset / timeout / HTML on 200): ckan.pbh.gov.br, dadosabertos.bndes.gov.br, dadosabertos.go.gov.br, datosabiertos.malaga.eu, opendata.gov.je, zabal-agriculture.opendata-paysbasque.fr | 383 |
| host answered 403 (stopped, not retried): ckan.publishing.service.gov.uk, data.virginia.gov, www.offenesdatenportal.de | 126 |
| host answered 429 (stopped): data.teo-paysdelaloire.fr | 31 |
| host served, row's dataset not found in its listing (no-metadata) | 197 |
| catalogue rows, not datasets (`hp3b67_ckanhost`) | 17 |
Nothing is guessed for an unreachable or blocked host; those rows have a `note` in the TSV.

## Accuracy: 150 random newly placed rows, read by hand
Seed 20261206 over the 5,565 (`/tmp/od_sample.py`, listing title + category + subject). Judged on whether the dataset's title fits the assigned subject:
- clearly right: 118 (78.7%)
- doubtful: 27 (18.0%) - the publisher's category is real but the fit is loose: social-welfare items under "Santé / Social" -> health (adoptions, RSA, childminders), nursery vacancy lists under "子育て・教育" -> education, LODES commute matrices under Census -> population, utility billing under "Economía", public contracts under "Citoyenneté / Institution" -> government (they are budget), a rainfall table under Drainage -> energy_utilities
- clearly wrong: 5 (3.3%): "Cobertura 5G" under Urbanismo e infraestructuras (housing_planning; is telecom), "都市計画区域指定状況" under 国土・気象 (environment; is planning), "Référentiel Adresse - Lieux" under Mobilité (transport; is geo), "Environmental Resource Inventory" under Housing & Properties, "APD Drug Seizures" under Drug Use (health; is safety).
So 96.7% not clearly wrong, 78.7% clearly right. The first pass measured about 95% on a comparable read, so this pass trades precision for coverage; the doubtful class is concentrated in a few broad publisher categories ("Santé / Social", "Citoyenneté", "子育て・教育", Census). The category is the publisher's own, but a publisher category is a department-level bucket, not a statement about each dataset.

## Verification
- `--list-sources` before/after: 111,603 ids, identical set; 5,565 rows changed, 0 changed in any field except the collector.
- `make -j6`: 0 warnings (`-Wall -Wextra`). `make lint-sources`, `source-floor` (111603 >= 111603), `registry-floor` (111603 >= 111603, 0 duplicates, 0 never-runs, 0 kind-mismatches), `collectors-def-check`, `audit-sources` (0 findings), `tools-selftest`: all rc 0. `make source-count` 111,603 (unchanged). No floor was re-recorded.
- Collectors: 893 -> 915 (23 groups, 0 unassigned; the new keys are `<table>_<subject>` for telecom, population, housing_planning, plus combinations new to the first pass's subjects). 117 distinct collectors received rows in this pass. The six "no human label" warnings are the pre-existing residue collectors.
- Manifests `docs/candidate-sources-batch63..67` (12 OD files) mirrored through `manifest.py`.
- The census TSV `docs/source-pages-revamp/collector-census-2026-12-06.tsv` was written by `make collectors-def`.

## Caveats
- A host that answers 429/403/reset is final for this run; a later run from another network may place its 540 rows (rerun `fetch` then `map`; the cache is `/tmp/od_cache`, not committed).
- Socrata catalog `domain_category` is empty for 1,385 of the unplaced Socrata rows; their `domain_tags` are free-form and were not used.
- Subject rules are in `PUB_RULES` / `PUB_NEVER` of the tool; new category spellings place nothing until a rule names them.
