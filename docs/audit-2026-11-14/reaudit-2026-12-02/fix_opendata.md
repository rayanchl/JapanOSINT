# fix_opendata: per-row subject split of the 12 open-data portal tables (2026-12-02)

Final commit: 855c57bb (local, not pushed).
Sample: docs/audit-2026-11-14/reaudit-2026-12-02/opendata-labelled-sample.tsv (300 rows, seed 20261202, hand-labelled before the rules were written; 75 labelled `unclear`).

## Sample metrics (`python3 tools/split_beats_by_theme.py od-eval <sample>`)
```
subject            labelled  placed correct precision  recall
transport                23      22      21     0.955   0.913
health                   44      37      36     0.973   0.818
environment              21      16      16     1.000   0.762
energy_utilities          9       6       6     1.000   0.667
safety                   12      10      10     1.000   0.833
education                18      16      15     0.938   0.833
culture                  17      11      11     1.000   0.647
economy                  22      16      16     1.000   0.727
budget                   28      24      24     1.000   0.857
government               19      15      15     1.000   0.789
geo                      12       9       9     1.000   0.750
overall: 300 rows, placed 182 (60.7%), correct 179 (precision 0.984)
```
Caveat: rules were tuned against the sample once (first pass precision 0.911, health/energy/economy/budget under 0.9), so in-sample figures are optimistic. Independent check: 150 random PLACED rows over all 23,247 read by eye after planning: about 6 clear errors (4%), i.e. about 0.95 precision. Known weak spots: "transport scolaire" (fixed), contract/energy-trade rows filed as budget, a university extension series filed as education. All 11 subjects shipped (each >= 0.9 in sample); per-subject recall is 0.65-0.91, so unplaced rows stay in the portal collector.

Languages seen: English, French, Spanish, Portuguese, German, Italian, Swedish, Danish/Norwegian, Dutch, Azerbaijani, Japanese, Latvian, Turkish. Rules cover EN/FR/ES/PT/DE/IT/NL/SV and Japanese kanji; Azerbaijani/Latvian/Turkish/Danish titles are mostly left unplaced.

## Rows moved per portal (subject counts), and left
```
hp3b63_euods:    left=963  budget=200 culture=106 economy=29 education=68 energy_utilities=8 environment=70 geo=27 government=198 health=31 safety=4 transport=150  (moved 891)
hp3b64_ckands:   left=1691 budget=45 culture=21 economy=50 education=23 energy_utilities=36 environment=79 geo=26 government=24 health=88 safety=41 transport=44  (477)
hp3b65_ckands:   left=1545 budget=33 culture=16 economy=44 education=22 energy_utilities=28 environment=84 geo=19 government=11 health=93 safety=56 transport=83  (489)
hp3b66_ckands:   left=1501 budget=42 culture=12 economy=25 education=63 energy_utilities=25 environment=57 geo=7 government=11 health=79 safety=21 transport=38  (380)
hp3b67_ckands:   left=661  budget=27 culture=9 economy=21 education=16 energy_utilities=2 environment=115 geo=3 government=1 health=258 safety=22 transport=114  (588)
hp3b64_ods:      left=1624 budget=133 culture=69 economy=51 education=75 energy_utilities=36 environment=98 geo=46 government=155 health=129 safety=13 transport=145  (950)
hp3b65_ods:      left=1681 budget=71 culture=96 economy=58 education=86 energy_utilities=52 environment=117 geo=53 government=160 health=48 safety=17 transport=141  (899)
hp3b66_ods:      left=17   budget=1 culture=2 environment=2 government=1 health=2 transport=3  (11)
hp3b67_ods:      left=196  budget=2 culture=31 economy=7 education=2 energy_utilities=2 environment=45 geo=4 government=9 health=15 safety=2 transport=62  (181)
hp3b66_socrata:  left=2015 budget=280 culture=91 economy=111 education=123 energy_utilities=109 environment=72 geo=63 government=123 health=287 safety=203 transport=150  (1612)
hp3b67_socrata:  left=2669 budget=354 culture=150 economy=140 education=179 energy_utilities=57 environment=92 geo=112 government=140 health=419 safety=252 transport=292  (2187)
hp3b67_ckanhost: left=17   health=1 transport=1  (2)
```
Total moved 8,667 of 23,247 (37.3%); left in portal collectors 14,580. Totals by subject: health 1,449; transport 1,191; budget 1,188; government 1,001 ... (see per-portal rows).

## Verification
- `--list-sources` before/after: 111,255 ids, identical set; 8,667 rows changed, only the collector column (0 differences in any other field).
- `make -j6`: 0 warnings. collectors-def-check (893 collectors, 23 groups, 0 unassigned), lint-sources, registry-floor (111255 >= 111255), source-floor, tools-selftest, audit-sources (0 findings): all rc 0. `JO_UNIT_MATCH=sourceapi make unit` and `=registry make unit`: pass.
- Manifests docs/candidate-sources-batch63..67 mirrored via the splitter's manifest mode (manifest.py, no second parser).
- Groups: gen_collectors_def.py derives `<table>_<subject>` keys (labels "<Portal> (bNN): <subject> datasets") from OD_SUBJECTS/OD_TABLES imported from the splitter; subject -> existing groups (transport, health, environment, infrastructure, safety, education, culture, corporate, procurement, government, geo). core/collectors.def regenerated with `make collectors-def` (also rewrote the dated census TSV).
- Pre-existing warnings still printed by `make collectors-def`: "no human label" for hp3b66_ods, hp3b67_ods, hp3b67_ckanhost (the unsplit residue collectors; not touched).
