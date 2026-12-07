# fix_opendata5: open-data rows placed by widened publisher tags (group A) and dataset descriptions (group B) (2026-12-07)

Local commits only, not pushed. Tools: `native/tools/od_pass4.py` (`map`, `plan-file`, `sample A|B N SEED`, `tags`) and `native/tools/od_pass4_fetch.py` (descriptions). Applied the way pass 3 was: `split_beats_by_theme.py apply|manifest`, groups through `gen_collectors_def.py`, `make collectors-def`; `core/collectors.def` never hand-edited. No subject was added; no LLM and no per-row judgement placed anything: placement is a pure function of the served text and the rules in the tool.
Evidence: `opendata-pass4.tsv` (one line per row of groups A and B: served category/tags, subject or blank, basis, matched tags/keywords, note), `opendata-pass4-descriptions.tsv` (group B title and description as served, first 600 chars).

## Rules
- Group A (3,341 rows whose tags named no subject under pass 3): pass 3's `TAG_RULES` plus `TAG_RULES4` (about 230 multilingual stems, e.g. `cours d'eau`, `arrete`, `Diario Oficial`, `Voltage`, `Elektriciteit`, `assainissement`, `committee of adjustment`, `limites administratives`, `orthophoto`, `veteran population`, `prenoms`, `Arbeitsmarkt`, `Stadtrat`, `fornecedor`, OpenWifi). Same agreement rules as pass 3: all subject-naming tags agree; the subject lies inside the publisher category's subjects; a multi-subject category needs two agreeing tags; a package title naming another subject vetoes; generic words never decide.
- Group B (2,257 rows without tags or category): the dataset title and description are fetched from the publisher's API (CKAN `package_show` notes, Socrata catalog `description`, ODS `metas.default.description`; ArcGIS Hub rows do not occur in these tables). `DESC_RULES` (keyword regexes per subject): place only when exactly ONE subject has a hit and no other subject has any; a hit in the title decides, a description-only hit needs two distinct keywords; the first pass's title rule may confirm but never contradict.

## Rows placed: 415
Group A 290: budget 18, culture 12, economy 5, education 2, energy_utilities 32, environment 48, geo 14, government 41, health 38, housing_planning 24, population 42, safety 4, telecom 8, transport 2.
Group B 125: budget 13, culture 2, economy 4, education 10, energy_utilities 11, geo 1, government 2, health 3, housing_planning 40, population 22, safety 7, telecom 8, transport 2.
Cumulative with passes 1-3: 16,349 + 415 = 16,764 of 23,247 (72.1%); 6,483 stay in their portal collector.

## Left unplaced (groups A and B: 5,183)
| group | reason | rows |
|---|---|---|
| A | tags still name no subject | 3,029 |
| A | category names several subjects and one tag agrees / tag outside category / tag vs title | 15 / 5 / 2 |
| B | description names no subject (publisher serves a title only: Socrata 873, ODS 259, CKAN 74 have no description at all) | 2,004 |
| B | one description-only keyword (needs two) | 70 |
| B | description names several subjects | 52 |
| B | no description and no title obtained | 6 |
Not touched, as briefed: tags disagree 342, vetoed 16, category/tag conflicts 340, unreachable hosts 397 (270 unreachable, 96 x 403, 31 x 429), not-found 188 (another agent), 17 catalogue rows.
Unreachable hosts for descriptions: none new; the group B fetch reached every host it asked.

## Accuracy: read by hand (title, evidence, description)
Group A (pool at the read 306 placed):
1. Seed 20261207, first rules: about 98 of 150 clearly right (about 65%); wrong included `taxing` matched as `taxi`, `habitation` as `habitat`, Great Lakes as `lakes`, household/income tables as `household`, snow-removal contracts under `contrat`, `Haushalt` (households) as budget, postal-code table under `imprese`. Fixed: those stems, plus `highway`, `immigra`, `marriage`, `carbon`, `sustainab`, `historic`, `residential`/`rental`, `PLU`, `ordinance`, salary/wage, broad commerce words, 防災.
2. Seed 777, tightened rules: clearly right 131 (87.3%), doubtful 12 (8.0%), wrong 7 (4.7%). Doubtful: sales-tax revenue as economy, SNAP lists under `nutrition`, film permits, family gardens as culture; wrong: sewer manholes under `sanitaire`, a wine market under `proveedores`, a phone list, road-works notices under `georeferenziato`, drinking fountains under `street art`, street-maintenance metrics under `tree`. Shipped after removing those seven stems (`sanitaire`, `proveedor`, `telefon`, `georeferenc`, singular `tree`, `art`, `retail`), which only removes rows (306 -> 290).
Group B:
1. Seed 5151, first rules (75 of the 150 read before stopping): about 50 right (about 67%); wrong from bare `population`, `household(s)`, `residents`, `econom`, `manufactur`, `legislat`, `meteorolog`. Fixed: those words removed, description-only evidence needs two keywords, census tracts/supervisor districts go to geo (so conflict with population and stay out).
2. Seed 9001 (the pool was 132, so the whole pool was read): clearly right 113 (85.6%), doubtful 16, wrong 3-4. Doubtful: five ACS commute tables, health-spending file under `depenses`, dams database, a homeless-services demographics file. Shipped after removing `commute`, `travel time to work`, `depenses` and `cartograph` (132 -> 125; of the 125, 113 right = 90.4% on the same reading).
Both groups clear 85% on the read made after the tightening; group B's final pool is a subset of the fully read 132, so no fresh draw exists and the whole pool was the read.
Caveat: one reader (the author of the rules), not blind; large families (Kyiv legal acts, Montreal ruisseaux, Recife Diario Oficial, Toronto Committee of Adjustment, VA VetPop, USC census tables) weight the sample. Group B yields little because most Socrata/ODS rows publish no description.

## Verification
- Only `.collector` was added to 415 rows (11 table files, 11 manifests mirrored through `manifest.py`, 0 not checked). Collectors 932 -> 934, 23 groups, 0 unassigned; census file `collector-census-2026-12-06.tsv` regenerated.
- `make source-count` 114,559 (unchanged); `source-floor` 114559 >= 114559; `registry-floor` 114559 >= 114559, 0 duplicates, 0 never-runs, 0 kind-mismatches; `collectors-def-check` ok; `make -j6` 0 compiler warnings (the only output matching "warning" is the existing `hp key hp3b66_ods has no human label` note). `lint-sources`, `tools-selftest`, `audit-sources`: see the commit message / final report.

## Caveats
- Descriptions are cached in `/tmp/od_desc` (not committed); `od_pass4_fetch.py dump` rebuilds the descriptions TSV. `od_pass4.py map` is idempotent over already placed rows.
- The vocabulary is `TAG_RULES4` / `DESC_RULES` in the tool; a word not named there places nothing.
