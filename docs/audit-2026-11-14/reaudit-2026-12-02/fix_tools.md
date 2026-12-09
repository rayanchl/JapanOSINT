# Fix report: R6-03 .. R6-08 (tools, tests, registry data, CI)

Worktree: /home/user/JapanOSINT/.claude/worktrees/agent-adba817ed1ce0dfea, branch base origin/claude/peaceful-ritchie-i7e0hj (39ffc335). Nothing pushed.
Untouched: CLAUDE.md, native/core/*.c, native/lib/*, client/, ios/.

## R6-03 fetchers outside jo_tls/jo_http: CONFIRMED, FIXED
`wp_title_scan.py`, `socrata_id_churn.py`, `wd_harvest.py`, `audit_distinctness.py` now run curl with `*jo_tls.curl_args()` (verification stays on) and `*jo_http.curl_header_args(url)` (the engine's agent/headers per core/host_agents.def). Their hard-coded UA strings (two contained URLs / a GitHub handle) are gone; `--compressed` added where the tool decodes. wd_harvest keeps its explicit `Accept: text/tab-separated-values`.

## R6-04 manifest / registry readers: CONFIRMED, FIXED
- `split_beats_by_body_type.py` and `split_beats_by_theme.py` `manifest` mode now read and write through `manifest.iter_lines` plus two new helpers in `manifest.py` (`set_opt`, `join_row`). A malformed line or a row whose opts repeat a key is left as it is, named on stderr and counted ("not checked") instead of being silently skipped; an existing `collector=` opt is replaced, not duplicated.
- `batch_exclusions.ids_from_binary` uses `jo_registry.parse_list_sources`.
- Tests: `tools/test_audit_tools.py` (already part of `make tools-selftest`) gained `test_split_beats_manifest_uses_shared_parser` and `test_batch_exclusions_reads_registry_through_jo_registry` (8 tests pass).

## R6-05 silent skip in three unit tests: CONFIRMED, FIXED
New `tests/unit/free_port.h` (`jo_free_port()`, bind port 0). `test_arcgis_dir.c`, `test_ckan_paging.c`, `test_alert_semantic.c` take their port from it (no more 18377 / 18731 / 18480; the arcgis expected service_url is now built from the live base) and a stub that does not start prints `FAIL ...` and returns 1 instead of "skipped" with return 0.
**Extra finding:** making the skip a failure showed `test_arcgis_dir` had been skipping (= passing with no assertions) since the outbound private-address floor of 2026-11-12: loopback was refused, so its readiness probe never got an answer. It now sets `JO_HTTP_BLOCK_PRIVATE=0` and `NO_PROXY` for loopback (as test_ckan_paging does) and its assertions run and pass. test_ckan_paging and test_alert_semantic pass too.

## R6-06 status words and stale removed-sources ledger: CONFIRMED, FIXED
- `wifi_networks_mls.c` description is now "Wi-Fi access point (BSSID) location observations of the Mozilla Location Service." The fact moved to `docs/down-sources.tsv` (one line, the file's six columns, date 2026-12-02, comes back when a successor with a public BSSID endpoint is wired with a real fetch). The collector still makes no request and returns 0 with a stderr line; I did not invent a fetch (rule 1).
- `docs/removed-sources-2026-10-25-html-dead.tsv` has no comment syntax and no reader besides humans, so the note went into `docs/SOURCE_COUNT_LEDGER.md` (a paragraph above the fifth-merge section) naming the seven ids (CZ_CUZK_CADASTRE, EU_ECB_SUPERVISED_ENTITIES, FI_EDUSKUNTA_RECORDS, NO_STORTINGET_DATA, US_FCC_ENFORCEMENT, ZA_GOVERNMENT_GAZETTE, ZA_MUNICIPAL_MONEY): re-pointed at another URL and measured there; the TSV's reading is of the old URL. I checked each id's registered file; all seven are registered, in hp3b31_* tables or fcc_enforcement.c.

## R6-07 collector grouping
### Findings checked
- `hp3b57_jpedu` -> Education: **WRONG, skipped.** It is in Science on purpose: `gen_collectors_def.py` documents "universities, grandes écoles and research institutes stay under Science" (itgov_universita, frgov_enseignement, hp3b41_jpuniwp, hp3b42_jpcptuni), and an OVERRIDES comment records that hp3b57_jpedu is 1,151 of 1,160 *.ac.jp university/college sites. I counted the rows by name: 1,088 of 1,150 are universities/colleges, 30 schools, 32 other. Moving it would split it from its siblings.
- Portuguese "Culturas": CONFIRMED, tiny effect. `split_beats_by_theme.py` had bare `cultura` and `mercado`/`mercati` in the culture rule. Fixed: `cultura\b`, and `mercado`/`mercati` added to economy_business. Real rows affected in the whole registry: 2, both re-keyed in C to `eu_gis_economy_business` (`JO60_EUGIS_4DEC4DD077` Mafra pollination-of-crops layer in hp3b60_eu.c; `JO62_EUGIS_799E6F5A03` Sevilla APP_Mercados in hp3b62_eu.c). `..Agua_CulturasRegadio` (irrigated crops, water) is already in environment_hazards.
- `eu_gis_culture_recreation` noise ("Thema", "Structuur", "Afvoer", "Canicule"): CONFIRMED but not fixable at group level; those rows are classified by SERVICE name when the layer name is a placeholder (`theme_of` falls back to the service). Rows cannot be moved without re-planning that table; reported, not changed. Same for `jp_gis_economy_business` (Chiba brand-seafood restaurant layer) and `uk_gov_health_social` (one pension-fund body): row-level noise inside a body-type/theme collector, group is right for the collector.

### Group changes applied (gen_collectors_def.py only; then `make collectors-def` + rebuild)
| collector | rows | from | to | reason |
|---|---|---|---|---|
| hp3b68_webcams | 86 | infrastructure | surveillance | webcams/river cameras; siblings hp3b29a_webcams, hp3b30_jpcam are surveillance |
| hp3b68_jpdisaster | 4,199 | safety | environment | ISUT/NIED flood depth, damage, shelter data; Environment's description names flood and disaster feeds; key had no `_` before `disaster` so no keyword matched and a category tie (1,707 / 1,648) decided |
| hp3b22_pastechat | 148 | cyber | social | 148/148 rows are Mastodon/Lemmy/PeerTube/Discourse/Nostr/Matrix directories (category social); no paste site |
| igo_other | 70 | government | corporate | 16/16 sampled rows are game studios/small companies (same as igo_companies_blogs); the BODY_COLLECTORS tuple edited |
| ua_legal | 5 | legal | safety | wanted persons, stolen vehicles/devices, firearms, missing persons registers (police) |
| hp3b57_jpinfra | 27 | infrastructure | media | 16 community-radio broadcasters, 5 airports, 3 railways, 3 tourism offices; label corrected to "community radio, airports, railways & tourism offices" |
| hp3b54_jpwpmedia | 15 | media | government | co-ops, medical/land-surveyor associations, a zoo; "information/event" is the WP post type; its own label says public facilities & local bodies |
| korea_gov | 41 | government | media | 23 newspaper feeds, 16 KMA forecasts, 2 government (precedent seasia_gov/sasia_gov) |
| taiwan_gov | 31 | government | corporate | 21 TWSE/TPEx rows, 8 Legislative Yuan, 2 CWA |
| hp3b52_statsgov | 2 | environment | opendata | ONS Algeria statistics releases + a council's notices (label: "Statistics & council notices") |
| bh_statistics | 1 | opendata | environment | one air-quality monitoring-stations row |
| qa_statistics | 1 | opendata | environment | one coastal environmental monitoring row |

Read: all 775 registered collectors (key, group, rows, label, top categories, three sampled names) in `.../scratchpad/grp/dump.txt`; plus an automatic check of every collector whose category histogram disagrees with its group (about 65 flagged; nearly all are authoring-category artefacts of collectors already hand-placed in OVERRIDES with a recorded reason, e.g. hp3b19_landreg, europe_env, the ckan/socrata catalogue rows, the BODY_COLLECTORS split). Left as they are, noted as ambiguous: `news` (1,003 rows, includes org sites with RSS), `wdgov_health_education`, `mena_gov`, `africa_gov`, `uk_gov_justice_police`, `hp3b69_wwenvfeeds`, `africa_hazard` (label says Africa, rows are Turkey/Israel).

### grp_opendata (25,798 rows): proposal, nothing applied
Of the 25,798, 23,247 sit in 12 dataset-per-row portal collectors (hp3b67/66 socrata 8,483; hp3b64/65/67/66 ods 5,559+; hp3b64/65/66/67 ckands 7,332; hp3b63_euods 1,854; hp3b67_ckanhost 19). All carry category `open-data`, so no collector category/tag states a subject; per the brief I did not split them. A first-match keyword classifier on the dataset title (EN/FR/ES/PT/DE/NL/IT terms: transport/transit/traffic/parking; health/food/agriculture; environment/climate/water/waste/energy; education; safety/crime/police; business/budget/spending/licence/tax/contract; culture/library/tourism/sport; geo boundaries/parcels/address/zoning; government elections/council/311) simulated on those 23,247 rows would move 8,672 (37%) and leave 14,575 (63%) unmatched: transport 1,651; corporate 1,603; environment 1,404; health 1,098; geo 703; culture 682; safety 554; education 494; government 483. That needs a per-row `.collector` (a re-plan of each table, as the theme splitter did for GIS) and a labelled sample to check the false-positive rate; 63% staying in the platform bucket argues for keeping grp_opendata as "portal catalogues" and adding the subject as a facet rather than a group. Recommended: do it as a facet, not a regroup.

`make collectors-def-check`: see Checks.

## R6-08 ci.yml pagination step: CONFIRMED stale; text updated, still report-only
Ran `python3 tools/audit_batch_pagination.py ../docs/candidate-sources-batch*.txt` locally: exit 1, 187 of 99,164 rows (2,762 declare pagination_ok). Breakdown: batch 18 = 96, batch 19 = 19, batch 31 = 1, batch 63.euwfs = 71 (WFS URLs with a page size of 1000). It cannot be a gate without triage, so it stays `continue-on-error` (no `|| true`, nothing skipped); step name, comment and summary line now carry 187 and the breakdown and date. No other `continue-on-error`.

## Checks
Run with JO_DB on a scratch file, after `make collectors-def` and a rebuild:
- `make -j4`: 0 `warning:` lines.
- `make lint-sources`, `tools-selftest`, `test-coverage-list`, `collectors-def-check` (775 collectors, 23 groups, 0 unassigned), `registry-floor` (111255 >= 111255, 0 never-runs), `source-floor` (111255): all rc 0.
- `JO_UNIT_MATCH=arcgis_dir|ckan_paging|alert_semantic|sourceapi make unit`: pass (arcgis_dir really runs now).
- Not run: the whole `make unit` (only the affected tests, as asked).

Commits (local, not pushed), oldest first: c037e38b R6-03, 2af60fae R6-04, 58262c4c R6-08, a77e4517 R6-06, bc900bf9 R6-05, 6620f53b R6-07 (final).
Warnings left: `make collectors-def` still prints "hp key hp3b67_ckanhost has no human label" (pre-existing, not touched).
