# Batch 104 — 1,000 Japanese prefectural and municipal datastore tables

Batches 92 and 96 took BODIK. This batch takes CKAN portals of Japanese
prefectures and cities outside BODIK, chiefly two the registry barely read:
Yamaguchi (the prefecture and its municipalities) and Yamanashi. Numbered 104
because 97-103 are used or reserved on other branches.

| portal | rows |
| --- | --- |
| catalog.dataplatform-yamanashi.jp | 475 |
| yamaguchi-opendata.jp/ckan | 439 |
| catalog.data.metro.tokyo.lg.jp | 25 |
| catalog.city.kobe.lg.jp | 11 |
| gifu-opendata.pref.gifu.lg.jp | 10 |
| ckan.hoda.jp | 9 |
| data.city.fukuyama.hiroshima.jp | 7 |
| catalog.city.utsunomiya.tochigi.jp | 6 |
| opendata.city.minato.tokyo.jp, catalog-data.city.kanazawa.ishikawa.jp | 5 each |
| ckan.pf-sapporo.jp | 4 |
| data.city.sendai.jp | 3 |
| data.data4citizen.jp | 1 |

70 publishing bodies, 505 datasets, 652,289 declared rows (median 65 a table;
105 tables over 1,000 rows, 5 over 20,000). Many are yearly editions of one
statistic (Yamanashi's statistics division above all): each is its own
resource with its own figures, taken at most six deep per dataset.

## Selection

Enumerated 2027-01-01 (`ckan_enum.py`); 2,006 candidates taken round-robin over
(publisher, dataset). Every one left out is in
`docs/rejected-sources-batch104.tsv` with its reason.

A 200 with records was not enough here. Beyond the probe and the head/tail
digest, these were read for and left out:

- **template rows**: 15 tables whose records are the recommended-dataset
  template's examples (`北海道 札幌市 ○○博物館`, `○○病院`), published by the
  municipality in place of its data; 14 hold nothing else and one mixes 4 into
  24 rows. Registering one would present invented places as data
  (rule 1).
- **mojibake**: 50 tables the portal loaded from Shift_JIS as if it were UTF-8
  or Latin-1 (field names like `Ώ۔N`), at 2% of letters.
- no header row, a single-column cover sheet, mostly blank rows, one row.
- **CSV and XLSX copies of one table**: their digests differ (types, dates), so
  they are matched on dataset and file title with the format words removed,
  against each other (65) and against registered rows (27), besides 287 caught
  on equal content.
- 240 that could not be compared with every registered table of the same portal
  and size (168 share their row count with more than 60 registered tables; 72
  met a registered table that did not answer). Not duplicates, only unproven.

## Engine reading

`audit_registry_emit.py`, `JO_PAGE_MAX=3`, four jobs: 1,000 of 1,000 OK, no uid
collision, 346,957 emitted, 347,016 stored (the difference is
`collector-truncation-notice` rows from the audit's three-page limit). Every row
emitted exactly min(declared, 3,000).

`ckan_paging_check.py` without that limit: 8 of 8 tables of 3,000-20,000 rows
FULL, and 3 of 3 over 20,000 RESUME where the last run stopped, every uid distinct.

292 tables have no column that names a record (coded or purely numeric
statistics); their records are titled by `_id`, as in batches 92 and 96.

## Portals tried and not taken

- opendata.city.machida.tokyo.jp: 170 of 170 probes 404, as batches 64-66 found.
  Its catalogue calls 1,490 resources datastore-active; the datastore has none.
- data.e-gov.go.jp: 165 of 171 datastores answer with total 0.
- ckan.pref.akita.lg.jp (502) and opendata-api-kakogawa.jp (503 on most
  requests at two a second, answers on some): one afternoon's reading. Kakogawa
  has 808 unregistered tables that answer; try it again slowly.

## Seen in passing, not changed here

Registered tables read for the comparison answered 404 once on 2027-01-01: 131
of Kobe's, 42 of Tokyo's, 9 of Fukuyama's. Kobe appears to publish yearly files
under new resource ids. One reading decides nothing (rule 1b).

Batches 75-96 were not read for template rows or mojibake; some of their
Japanese tables may carry them.

## Left for later

About 53,200 BODIK tables, 808 at Kakogawa and the remaining years of the
Yamanashi and Yamaguchi datasets.
