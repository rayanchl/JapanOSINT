# Batch 70 — US federal health data on DKAN (CMS Provider Data, Open Payments, HealthCare.gov)

302 sources, every one measured through the engine on 2026-11-29. Tables:
`collectors/pivot/table/hp3b70_{cmspd,openpay,hcgov}.c`; manifests
`docs/candidate-sources-batch70.<beat>.txt`; tool `tools/dkan_sweep.py`.

Generated as batch 69 and renumbered before it was committed: main's own
batch 69 (Japanese WordPress collections) merged while this one was being
measured.

## Method: ask the portal's metastore what it publishes

DKAN is the open-data platform the Centers for Medicare & Medicaid Services
runs its public catalogues on. The tree reached it through 27 entity pivots
(one filtered query each) and three scheduled whole reads. Each portal answers
`<base>/api/1/metastore/schemas/dataset/items` with its whole catalogue, and
each dataset's datastore answers `<base>/api/1/datastore/query/<id>/0`.

| beat | portal | datasets listed | rows registered |
| --- | --- | --- | --- |
| `hp3b70_cmspd` | data.cms.gov/provider-data | 239 | 208 |
| `hp3b70_openpay` | openpaymentsdata.cms.gov | 74 | 74 |
| `hp3b70_hcgov` | data.healthcare.gov | 347 | 20 |

The CMS Provider Data catalogue (hospitals, nursing homes, dialysis, home
health, hospice, physicians: quality measures, ownership, penalties,
inspections) and the Open Payments catalogue (every payment a drug or device
maker reported making to a physician or teaching hospital, 2018 to 2025) are
taken whole. HealthCare.gov's catalogue is mostly superseded plan-year files,
so only the 20 datasets it says were modified in the last twelve months are
registered. data.medicaid.gov was probed too (564 datasets, 528 usable) and is
a measured pool, not registered.

## What the API was measured to do (one request each, four portals)

* `limit` is validated: 500 is the ceiling on two of the four portals (501 is
  HTTP 400 naming the bound), so 500 is the page size everywhere it fits.
* The datasets publish no row id of their own. `rowIds=true` adds
  `record_number`, the datastore's serial (step 5 on these hosts), and it is the
  only field unique on every dataset — so every row keys on it.
* `sorts[0][property]=record_number` is validated (an unknown column is HTTP
  400) and honoured (ascending and descending answer different pages), so an
  offset walk under it is stable. An unknown PARAMETER is ignored, which is why
  the validation of the value is the evidence.
* `count` is the dataset's declared total on every page, so a row that stops
  short says by how much.

## A large page is cut short under concurrency, and the cut is cached

The first engine sweep read all 302 rows `OK` — and four of them had stopped
after one or two pages. `stored == emitted` on each, so the verdict was green;
the truncation notice said `page 2 answered 200, unreadable`. Measured on
openpaymentsdata.cms.gov, on the 252-column Research Payment datasets:

| page size (decoded) | read | pages cut |
| --- | --- | --- |
| 5.7 MB (500 rows) | one at a time | 0 of 24 |
| 5.7 MB (500 rows) | two concurrent | 4 of 24 |
| 5.7 MB (500 rows) | six concurrent | 3 of 18 |
| 2.3 MB (200 rows) | two concurrent | 0 of 30 |
| 1.2 MB (100 rows) | two concurrent | 0 of 30 |

A cut page is HTTP 200 with no error: the body simply ends mid-record. The
portal's cache then serves that cut copy (`cache-control: max-age` about an
hour), so a retry reads the same truncated bytes — two cache nodes served a
92,730-byte and a 101,606-byte brotli body for the same URL, one decoding to
5,192,936 bytes and one to the complete 5,697,470. Two concurrent requests per
host is the engine's default, so the row had to change, not the reading:
`dkan_sweep.py manifest --page-bytes <probe TSV>` sizes each row's page to stay
under 2.5 MB. Thirteen rows read 200 or 100 a page; re-run four at a time on
one host, all thirteen read every page.

**A sweep verdict of OK on a paged row is a statement about identity, not about
completeness: read the truncation notice.**

## Engine readings

* Probe: 302 of 302 PASS (301 on the first pass; one transfer cut mid-read was
  re-probed once).
* Emit sweep under a 4-page brake (12 pages for the thirteen resized rows):
  302 of 302 `OK`, 517,890 emitted and 517,890 stored. 55 rows completed their
  table inside the brake.
* One complete read: `JO70_CMSPD_23EW_N7W9` 7,471 of 7,471 across 16 pages.
* After the merge of main's engine changes (2026-11-29), eight rows across the
  three beats re-run under a 6-page brake: 8 of 8 read every page.
* One cycle, two runs against one database: `JO70_OPENPAY_2316055867`
  (1,697,025 rows) read 100,000 then 100,000, 200,000 distinct, record numbers
  1 to 999,996, the position advancing `offset=100000` then `offset=200000`.
  A run is 200 requests, about 167 MB decoded and 6 to 7 minutes.

`docs/verified-sources-batch70.tsv` carries each row's reading with its
declared row count and page size; `docs/probe-sources-batch70.tsv` the probe.

## Shape of the batch

235 rows read their whole table each run (up to 200 pages). 67 hold more than
that and read 200 pages a run over a resumed cycle; the largest, the 2025
general-payment file, declares 16,131,856 rows. The 302 datasets declare
222,391,993 rows between them. Their declared interval is weekly; the cadence
that runs is the system-wide policy.

## Rejected (`docs/rejected-sources-batch70.tsv`, 358)

169 datasets the metastore lists with no datastore behind them (HTTP 400 "No
datastore storage found"), 155 HealthCare.gov datasets not modified in the
last year, 30 under 20 rows, 3 already read whole by a scheduled row, 1 HTTP
403.
