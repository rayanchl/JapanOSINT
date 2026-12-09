# fix_opendata3: open-data rows placed by publisher TAGS, keywords and the dataset's own title (2026-12-06)

Local commits only, not pushed. Tool: `native/tools/od_publisher_tags.py` (`map`, `plan-file`, `sample`), applied through `split_beats_by_theme.py apply|manifest`, groups through `gen_collectors_def.py`, `make collectors-def`; `core/collectors.def` never hand-edited.
Evidence: `opendata-publisher-tags.tsv` (one line per row examined: id, table, platform, host, category and tags as served, subject or blank, basis, note). Pass 2's `opendata-publisher-categories.tsv` was refreshed by the host re-fetch.

## What was done
- Step 1: the hosts pass 2 recorded as blocked/unreachable were retried. The pass 2 user agent without the `Mozilla/5.0 (compatible; ...)` prefix drew 403s; `od_publisher_categories.py` now sends the 1.1 agent and has `retry-hosts`. Now served: ckan.pbh.gov.br, datosabiertos.malaga.eu, and in part data.virginia.gov, ckan.publishing.service.gov.uk, www.offenesdatenportal.de. Still failing (recorded, never guessed): dadosabertos.bndes.gov.br and opendata.gov.je (connection reset through the egress gateway), dadosabertos.go.gov.br ("Acesso Negado" HTML on a 200), zabal-agriculture.opendata-paysbasque.fr and the other Pays Basque ODS hosts (HTML on 200 / 404), data.corangamite.vic.gov.au, opendata.rcrc.gov.sa, data.biarritz.fr; 403 on www.offenesdatenportal.de (85 rows), data.virginia.gov (8), ckan.publishing.service.gov.uk (3); 429 on data.teo-paysdelaloire.fr (31).
- Step 2: signals not used by passes 1 and 2, all read from what the publishers serve (stored in the pass 2 evidence): CKAN package tags, Socrata `domain_tags`, ODS keywords, and for CKAN the package's own title (the row's description). Rules (tool header): a row is placed only when ALL tags that name a subject name the same one (tags naming nothing are ignored; two subjects = left unplaced); the subject must lie inside the subjects the publisher's category names (a category naming two or more needs two agreeing tags); the dataset title run through the first pass's title rules may only confirm, never contradict; a tax tag (`impuesto`, `iptu`, `property tax`) vetoes `housing_planning`; generic words (station, gis, map, community, service, survey, water, property, permits, planning, internet, agro*) never decide. No new subject was added.
- Not used: dataset descriptions/notes (not fetched; free text cannot be mapped at the precision asked).

## Rows placed: 2,117 of 9,015
By basis: tags 1,840, tags+title 174, package-title only (CKAN, no tags) 96, category (host re-fetched, pass 2 rules) 7. By platform: CKAN 1,131, OpenDataSoft 587, Socrata 399.
By subject: population 309, environment 265, budget 260, transport 255, government 177, economy 142, housing_planning 134, health 125, energy_utilities 120, culture 97, education 81, geo 66, safety 51, telecom 35.
Cumulative with passes 1 and 2: 16,349 of 23,247 rows (70.3%) sit in a subject collector; 6,898 stay in their portal collector.
Large families dominate some subjects (Greek HNMS weather stations, Munich cycle counters, Cadent gas pipe layers, Karlsruhe demography, Espirito Santo expenditure files); they read as right in every sample and raise the read below.

## Left unplaced: 6,898
| reason | rows |
|---|---|
| tags name no subject (places, programme names, dates, formats, generic words) | 3,341 |
| publisher serves no tags and no category (CKAN 538, Socrata 1,285, ODS 434) | 2,257 |
| tags name two or more subjects | 342 |
| category names several subjects and only one tag agrees | 239 |
| tag names a subject outside the category's subjects | 101 |
| host unreachable from this container | 270 |
| host answered 403 / 429 (stopped, not retried) | 96 / 31 |
| row's dataset not found in its listing (podatki.gov.si 85, ckan.opendata.swiss 31, others) | 188 |
| tax-tag veto / tag contradicts dataset title | 11 / 5 |
| catalogue rows, not datasets | 17 |

## Accuracy: 150 random newly placed rows, read by hand
Three reads; the first two failed the 85% bar and the rules were tightened between them:
1. First rules (seed 20261206): clearly right 119 (79.3%), doubtful 24, wrong 7. Fixed: `emergency` (an A&E table is health), `covid` (a Covid bonus is pay), `gaz` in "gaz a effet de serre", English `mobility` (student mobility), a dict-shaped package title, `wildlife`, bare `safety`/`violence`/`address`/`geo`/`shapefile`, `subvencion`, property-tax tables (veto), a category naming two subjects needing two tags.
2. Second rules (seed 4242): clearly right 127 (84.7%), doubtful 17, wrong 6. Fixed: bare `financ` (research funding "financement"), `mobilier`, anchored `school`/`student`/`education` (a family benefit named "education", "school-age" inside a population tag), singular `finance`.
3. Shipped rules (seed 99; the last two one-line tweaks, `financial assistance` and `zonage`, were made after this read and each removes one of the wrong rows below): clearly right 134 (89.3%), doubtful 10 (6.7%), clearly wrong 6 (4.0%).
Wrong in the last read: school-holiday dates under "school" (education), vacant business premises under "garaze" (transport, two rows), underground cables (environment), cantons under "zonage" (housing_planning), a financial-assistance call centre (budget). Doubtful: garage lists, vital-events tables (health vs population), a state library's press releases, 311 street calls, a property database, an alcohol licence (economy).
Caveat: the sample is random over rows, so large families weight it; one reader (the author of the rules), not a blind second read.

## Verification
- Registered count unchanged: `make source-count` 114,554; `source-floor` 114554 >= 114554; `registry-floor` 114554 >= 114554, 0 duplicates, 0 never-runs, 0 kind-mismatches.
- `make -j6`: 0 warnings, rc 0. With `JO_DB=/tmp/od.db`: `collectors-def-check`, `source-floor`, `registry-floor`, `lint-sources`, `tools-selftest`, `audit-sources` (0 findings): all rc 0.
- Only `.collector` was added to 2,117 rows (11 table files; 11 manifests mirrored through `manifest.py`, 0 not checked); collectors 915 -> 932, 23 groups, 0 unassigned.

## Caveats
- A later run from another network may place rows of the hosts listed above (`od_publisher_categories.py retry-hosts`, `fetch`, then `od_publisher_tags.py map`; the cache `/tmp/od_cache` is not committed).
- The tag vocabulary is `TAG_RULES` in the tool; a tag spelling not named there places nothing.
