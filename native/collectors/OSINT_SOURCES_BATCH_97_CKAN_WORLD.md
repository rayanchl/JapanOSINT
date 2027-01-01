# Batch 97 — 4,000 CKAN datastore tables on 33 portals

Tables of CKAN portals, one row each, read 1,000 records a page in `_id` order.
Measured 2027-01-01. Japanese portals were taken first, then tables with more than one
row and a title column.

## Selection

| step | result |
| --- | --- |
| in | tables of the enumerated portals not registered in any collector file and not in a `docs/removed-`, `rejected-` or `down-` record |
| left out by file name | PDFs, data dictionaries, readme files |
| read at both ends (`ckan_probe.py` and a head/tail digest) | 3,134 rejected, each with its reading in `docs/rejected-sources-batch97.tsv` |
| engine audit (`audit_registry_emit.py`, `JO_PAGE_MAX=3`) | 4,250 run, 4,249 stored records, 1 TLS refusal (left out) |
| kept | 4,000 |

The rejections are mostly empty tables. They also include 121 tables whose row count,
first 100 rows and last 100 rows equal a registered table's, and 123 that equal another
table of this batch. Most of e-Gov's unregistered tables hold no rows.

## Engine reading

4,000 of 4,000 stored records: 3,611,043 emitted, 3,611,946 stored, no uid collision.
The 903 extra are `collector-truncation-notice` rows, one a table, from the audit's
three-page limit. The tables declare 130,244,745 rows. 587 hold more than the engine's
20,000 a run; they carry `page_resume` and are read over a cycle.

Titles of about a third of the candidates were improved after the audit (a column that
says what a row is about, where none is unique). `_id` stays the identity. 200 of the
final rows, drawn at random, were run again on the final tables: 200 stored records.

## Portals

| portal | rows |
| --- | --- |
| open.canada.ca/data | 1289 |
| catalog.data.metro.tokyo.lg.jp | 672 |
| admin.opendatani.gov.uk | 672 |
| ckan.pbh.gov.br | 350 |
| www.datosabiertos.gob.pa | 316 |
| dados.es.gov.br | 130 |
| dadesobertes.gva.es | 105 |
| data.gov.ua | 104 |
| data.virginia.gov | 59 |
| data.e-gov.go.jp/data | 48 |
| data.ontario.ca | 45 |
| dati.comune.milano.it | 22 |
| data.ok.gov | 20 |
| data.gov.lv | 15 |
| catalogodatos.gub.uy | 15 |
| www.opendata.nhs.scot | 15 |
| ckan.pf-sapporo.jp | 13 |
| gifu-opendata.pref.gifu.lg.jp | 12 |
| discover.data.vic.gov.au | 12 |
| data.gov.il | 11 |
| api.neso.energy | 10 |
| ckan0.cf.opendata.inter.prod-toronto.ca | 9 |
| podatki.gov.si | 8 |
| opendata.aragon.es | 7 |
| opendata.hawaii.gov | 7 |
| data.qld.gov.au | 7 |
| data.ca.gov | 6 |
| opendata.city.minato.tokyo.jp | 5 |
| catalog-data.city.kanazawa.ishikawa.jp | 4 |
| donnees.ville.montreal.qc.ca | 4 |
| data.gov.ie | 4 |
| data.wprdc.org | 3 |
| opendata.com.pk | 1 |

## Limits of this batch

- The comparison with registered tables covered those on the same portal that declare the
  same number of rows. A table whose registered twin has since grown would not be seen.
- It compares the first and last 100 rows, not the middle.
- 163 registered tables answered 404 during the comparison, 149 of them on
  catalog.data.metro.tokyo.lg.jp. One reading each: rule 1b decides them, not this batch.

## Left for later

`docs/staging-sources-batch97.tsv`: 522 BODIK tables that read well before
data.bodik.jp stopped answering (504, then no answer, then 403), and 490 tables
over the 4,000. This scan may have added to BODIK's load, so it was stopped and not
retried. Wait, then read that host one request at a time.
