# Batch 71 — Medicaid and CHIP open data, and the older HealthCare.gov files (DKAN)

468 sources, every one measured through the engine on 2026-12-01. Tables:
`collectors/pivot/table/hp3b71_{medicaid,hcgov}.c`; manifests
`docs/candidate-sources-batch71.<beat>.txt`; tool `tools/dkan_sweep.py`.

This is the pool batch 70 probed and left out: data.medicaid.gov, and the
HealthCare.gov datasets that portal has not modified in the last twelve months.
The method, the key (`record_number`, asked for with `rowIds=true`) and the
sort are batch 70's; see `OSINT_SOURCES_BATCH_70_US_CMS_DKAN.md`.

| beat | portal | datasets listed | registered | rows declared | cycle |
| --- | --- | --- | --- | --- | --- |
| `hp3b71_medicaid` | data.medicaid.gov | 564 | 313 | 161,786,784 | 61 |
| `hp3b71_hcgov` | data.healthcare.gov | 347 (20 already in batch 70) | 155 | 53,998,013 | 39 |

What the Medicaid portal holds: State Drug Utilization Data for every year
from 1991 (the largest tables, about 5.3 million rows a year since 2022), the
Medicaid Drug Rebate Program's product and labeler files, NADAC drug pricing,
enrolment and managed-care tables by state, CMS-64 expenditure reports, and the
Scorecard and Core Set quality measures. HealthCare.gov's older files are the
plan-year public use files (Rate, Benefits and Cost Sharing, Plan Attributes,
Network, Service Area, QHP Landscape) back to 2014.

## What was left out, and why

`docs/rejected-sources-batch71.tsv`, 443 rows:

| verdict | medicaid | hcgov | meaning |
| --- | --- | --- | --- |
| `NON_PRODUCTION` | 117 | | a development, test or staging copy of an application table |
| `BELOW_MIN_ROWS` | 98 | 3 | fewer than 20 rows |
| `HTTP_400` | 32 | 169 | listed in the metastore, no datastore behind it |
| `HTTP_404` | 4 | | the same, answered 404 |
| `ALREADY_REGISTERED` | | 20 | batch 70 reads it |

**The metastore lists the portal's own applications' backing tables, in every
environment.** data.medicaid.gov is also the database behind DQ Atlas and the
Medicaid Scorecard, and their tables are published as datasets:
`devAuto_*`, `featAuto_*`, `implAuto_*` and `prodAuto_*` for DQ Atlas, and
`Scorecard <table> v<version> (<environment>)` and `CoreSet …` for the
Scorecard, where the environment is Development, ETL Test, Staging, dev,
etl-test or Production. Of the 430 datasets with 20 rows or more, 134 are such
tables and 17 of those are the production copy. The other 117 are rejected by
name (`nonprod()` in the tool): a development copy of a table is a second
reading of the production one at best and test data at worst. Nothing counts
records could tell them apart; each answers, parses and stores.

## Pages sized by bytes, down to five rows

Batch 70's rule (keep a page under 2.5 MB, because a wider page is cut short
under concurrency on these hosts) needed a longer ladder here: two DQ Atlas
tables carry a whole chart payload in one column. `prodAuto_states_measures`
is about 425 KB a row — a 100-row page answers HTTP 503 "Technical
Difficulties" — and reads 5 rows a page; `prodAuto_measure_allStates` and three
like it are about 43 KB a row and read 50. Everything else reads 500 (435 rows),
200 (26 rows) or 100 (2 rows).

## Measured

* Probe: 468 of 468 PASS (`docs/probe-sources-batch71.tsv`).
* Engine sweep, two concurrent runs per host, braked at three pages
  (`docs/verified-sources-batch71.tsv`): **468 of 468 OK, 376,745 emitted and
  stored.** 238 rows read their table whole inside the brake; 229 read exactly
  three full pages of a larger table (so page 2 and page 3 were served and
  parsed, which is what a braked `OK` alone does not say); one table had grown
  since its probe. The sweep ran before the title and page-ceiling changes
  below; neither touches a URL or a key, and five rows were re-run after them.
* Unbraked, four rows chosen for their shape:
  * `JO71_HCGOV_5I52_VASA` — 30,171 of 30,171 in 62 pages, 95 MB.
  * `JO71_HCGOV_ENPZ_M4Q6` (cycles) — 40,000, then 13,616: 53,616 of 53,616
    over two runs with no overlap, the position cleared at the end.
  * `JO71_MEDICAID_E6BDA29939` (5 rows a page, cycles) — 1,000, then 134:
    1,134 of 1,134 over two runs. 530 MB for the first run: that table is the
    most expensive row in the batch per record.
  * `JO71_MEDICAID_0A33947290` — 2,141 of 2,141. Its probe had counted 1,905,
    and a ceiling of the pages needed plus four landed exactly on the grown
    table, so the run stored everything AND filed a truncation notice. The
    headroom is a quarter of the pages now (at least four), and the row reads
    2,141 of 2,141 in 44 pages with no notice.

## Titles

The id is `record_number` on every row, so a title is only a label. The first
name-like column alone is often a dimension — "Alabama" on every row of a
state's enrolment table, one labeler on thousands of drug rows, the version
number "6" on every DQ Atlas record — so where a table also carries the usual
qualifiers (state, NDC, year, quarter, month, measure id) the first title
candidate composes them and a record missing one falls back to the bare name.
Stored after the change: `AMMONIUM C|AK|00002010102|1991` on State Drug
Utilization 1991, `6|1` on a DQ Atlas table.

## Cost

Every HealthCare.gov row and 197 of the Medicaid rows are files the portal last
modified more than a year ago; they declare a 30-day interval and the rest a
7-day one. A cycling row reads 200 pages a run (100,000 records at 500 a page),
so the largest table, State Drug Utilization 2023 at 5,326,586 rows, takes 54
runs to come round.
