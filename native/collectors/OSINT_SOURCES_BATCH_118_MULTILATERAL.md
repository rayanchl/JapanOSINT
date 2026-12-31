# Batch 118 — multilateral and global publishers, asked what they serve

Scope: bodies that belong to no single country — the UN system, the Bretton
Woods institutions, the OECD, the central banks' bank and the euro-area
central bank, Eurostat, one international arbitration centre, the
Inter-Parliamentary Union and two international NGOs. Worked as batch 98 on
2026-12-11 and 2026-12-19 and renumbered 118 on 2026-12-31 (main took 98's
neighbours); the scratch directory kept the old name.

Manifests `docs/candidate-sources-batch118.<beat>.txt` hold the KEPT rows
only. Per-row readings: `docs/verified-sources-batch118.tsv` (the probe's and
the engine's, each with its date). Everything that did not ship, by stage:
`docs/rejected-sources-batch118.tsv`. What each catalogue sweep measured for
every candidate it asked: `docs/probe-sources-batch118.tsv`. The catalogues
that were asked: `docs/candidate-roots-batch118.catalogues.tsv`.
**645 rows kept**, every one probed and run through the engine on 2026-12-31
(11,640,989 records emitted under a three-page brake, 11,641,044 rows stored,
the difference being truncation notices):

| beat | rows | what |
| --- | --- | --- |
| `sdmxestat` | 124 | Eurostat dataflows |
| `whogho` | 126 | WHO GHO indicator entity sets |
| `owid` | 75 | Our World in Data chart datasets |
| `unescouis` | 73 | UNESCO UIS indicators |
| `sdmxoecd` | 60 | OECD dataflows |
| `sdmxun` | 52 | UNICEF (28) and FAO (24) dataflows |
| `sdmxcb` | 47 | European Central Bank dataflows |
| `unsdsdg` | 33 | UN SDG Global Database series |
| `sdmximf` | 24 | IMF dataflows |
| `wbwdi` | 23 | World Bank WDI series |
| `parline` | 5 | IPU Parline collections |
| `intlrecords` | 3 | ICSID cases, World Bank documents search, OCDS registry |

Not kept although the engine stored them on 2026-12-19: 17 BIS dataflows
(HTTP 503 to every request on 2026-12-31) and 12 ILOSTAT dataflows (403/500).
They are in the rejected TSV with both readings and the remedy WAIT; a re-run
on a day the publishers answer restores them without new authoring.

## Method

The tree read these hosts through a handful of rows each (one OECD dataflow,
three ECB series, two WHO indicators, one SDG series). Each publisher was
asked for its own catalogue, and a row was written only for a member that
was then fetched whole and measured.

| family | catalogue asked | members listed | fetched and measured | measured OK |
| --- | --- | --- | --- | --- |
| OECD SDMX | `sdmx.oecd.org/public/rest/dataflow/all` | 1,557 | 118 | 60 |
| Eurostat SDMX | catalogue TOC (codes and value counts) | about 8,000 | 138 | 137 |
| ECB SDMX | `data-api.ecb.europa.eu/service/dataflow` | 125 | 102 | 47 |
| BIS SDMX | `stats.bis.org/api/v1/dataflow/BIS/all/latest` | 29 | 29 | 17 |
| IMF SDMX | `api.imf.org/external/sdmx/2.1/dataflow` | 234 | 106 | 24 |
| ILOSTAT SDMX | `sdmx.ilo.org/rest/dataflow/ILO` | 1,220 | 24 | 12 |
| UNICEF SDMX | `sdmx.data.unicef.org/.../dataflow/all/all/latest` | 58 | 55 | 28 |
| FAO SDMX | `nsi-release-ro-statsuite.fao.org/rest/dataflow/all` | 27 | 27 | 24 |
| WHO GHO OData | `ghoapi.azureedge.net/api/Indicator` | about 2,300 | 165 | 130 |
| UNESCO UIS | `api.uis.unesco.org/api/public/definitions/indicators` | 5,556 | 73 | 73 |
| UN SDG database | `unstats.un.org/sdgapi/v1/sdg/Series/List` | 713 | 44 | 33 |
| World Bank WDI | `api.worldbank.org/v2/source/2/indicators` | about 1,500 | 25 | 23 |
| Our World in Data | sitemap, grapher chart slugs | 13,941 | 101 | 75 |

The members asked are a seeded random sample of each catalogue (OECD: four
per directorate), not a ranking; the catalogues hold several thousand more
members of the same shape, and the same scripts would reach them.

## What a row is

* **SDMX: one row per dataflow, read whole.** The row asks the publisher's
  REST data query for every series and every period as SDMX-CSV. SDMX offers
  no paging, so each row states `pagination_ok` with the rows and bytes
  measured, and only dataflows that came back under 22 MB were written (228
  larger ones are in the rejected TSV as `TOO_BIG`: they need a time window,
  which this batch did not build). Nothing is sliced: no `lastNObservations`,
  no start period.
* **Identity is measured, not assumed.** For each dataflow the sweep took
  the dimension columns before `OBS_VALUE`, checked the tuple was distinct
  over the whole file, then dropped free-text columns one at a time while it
  stayed distinct. ECB files carry the publisher's own series `KEY`, so
  `KEY+TIME_PERIOD`. Where the tuple was not distinct but whole lines were,
  the row keys on `$record`. OECD and FAO are asked for
  `csvfilewithlabels`, so a record carries the code and its label and the
  title is built from labels.
* **WHO GHO: one row per indicator entity set**, answered whole (no
  `@odata.nextLink` on any measured). Keyed on the indicator, location,
  period, three disaggregation dimensions and data source where that tuple
  was distinct over the set, else on the publisher's `Id`.
* **UNESCO UIS: one row per indicator**, keyed `indicatorId+geoUnit+year`.
* **UN SDG series and World Bank WDI series page by page NUMBER**, size in
  the URL, `page_max` set above the measured page count. The SDG rows were
  checked for a stable order (record 501 of the whole read equals the first
  record of page 2 at 500 a page).
* **Our World in Data: one row per chart's full CSV**, keyed
  `Entity+Year` (or `Day`). Charts the publisher may not redistribute answer
  a JSON 403 and are rejected as `SHAPE`.
* **Records, not tables (2026-12-31).** ICSID's case register (claimant,
  respondent, status, proceedings, read whole); the World Bank Documents and
  Reports full-text search as an entity pivot (`object_map`, 100 a page by
  offset, PDF and text URL on each hit); the IPU Parline collections
  (parliaments, chambers, elections, specialised bodies, countries); the Open
  Contracting Partnership's registry of OCDS publications.

## Things measured on the way

* **IMF needs `Accept: text/csv`** (the rows carry it as `header1`), and the
  `lastNObservations` parameter did not shrink its answer: 82 of 106 IMF
  dataflows are over the 22 MB line.
* **ILOSTAT refuses in bursts**: 403 and 504 answers after a few whole-flow
  reads in a row. Its rows passed when read apart.
* **A publisher's off day is not a verdict.** The World Bank indicator API
  answered 502 to every row on 2026-12-19 and BIS answered 503 on
  2026-12-31; such rows are in the rejected TSV with the earlier good engine
  reading beside the failure and the remedy WAIT, not written off.
* **Thirteen Eurostat datasets were already read** by a table main added
  while this batch was open (`hp3b95_euopen`); they are rejected as
  DUPLICATE.
* **`probe_hp_batch.py --check-filter` cannot judge an object map**: it
  counts the `documents` object of the World Bank search as one record for
  the real and the impossible entity alike (`FILTER_UNCHECKED`). By hand the
  impossible entity answers `total: 0` and the probe word 9,170, and the
  engine stores 300 distinct documents over three pages.
* Asked and not used: UCDP (token), IATI datastore (subscription key),
  Copernicus EMS rapid mapping (needs an activation code per call), the
  World Bank PIP API (answers its HTML app), UN ESCAP SDMX (no answer from
  this container), ICSID case detail (no JSON endpoint found; the list
  record is the record).
