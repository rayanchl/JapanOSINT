# Batch 97 — 2,000 tables of French public bodies (data.gouv.fr tabular API)

data.gouv.fr parses the CSV and spreadsheet files publishers upload to it and
serves each as a table at `tabular-api.data.gouv.fr`. Batches 93 and 95 read
about 600 of them as entity pivots. This batch reads 2,000 others whole, on a
weekly schedule: 1,840 datasets from 449 ministries, agencies, departments,
intercommunal bodies and communes.

| collector | rows | subject |
| --- | --- | --- |
| `hp3b97_frgov` | 491 | ministries and local authorities, other tables |
| `hp3b97_frfin` | 329 | budgets, grants, procurement, tax |
| `hp3b97_frmob` | 264 | transport, roads, charging points, car-pooling |
| `hp3b97_frcult` | 236 | culture, heritage, sport, tourism |
| `hp3b97_frenv` | 193 | environment, energy, water, agriculture |
| `hp3b97_frpol` | 187 | elections, elected officials, council decisions |
| `hp3b97_frhealth` | 171 | health and care |
| `hp3b97_fredu` | 95 | schools, higher education, research |
| `hp3b97_frsafe` | 34 | crime, justice, rescue, road safety |

The theme comes from the publisher's own title, then from its tags when one
theme has a majority; otherwise the row is in `frgov`. It is a word match, so
some rows sit in a neighbouring theme.

## Selection

From the catalogue export of 2027-01-01 (712,151 resources), `tools/frtab/`:

| step | left |
| --- | --- |
| parsed without error | 124,184 |
| uploaded to data.gouv.fr itself (portal-hosted files are usually portal rows already) | 33,228 |
| one table per dataset, not archived, harvested, documentation or already registered | 6,729 |
| publisher marked public-service or local-authority by data.gouv.fr | 3,811 |
| without municipal address bases (in the national BAN), AGEC and fleet forms, one-row buyer-profile stubs, files under 400 bytes | 2,470 |
| plus up to three further tables of each national dataset | 3,635 probed |

The probe (one request each) found 14 deleted by their producer (410) and one
404. Also left out: under 5 rows, over 300,000 rows, no column that names a
record, a dataset title another registered row carries, content equal to
another candidate's (same total and first 100 rows), and more than 45 tables
from one publisher. 2,060 went to the engine; 2,000 were kept after the size
limit was set.

## Engine reading

2,060 of 2,060 OK (`audit_registry_emit.py`, `JO_PAGE_MAX=3`). The 2,000 kept:
589,754 records emitted, 589,754 stored, no uid collision, and every row
emitted exactly its declared count or the audit's 600-row limit. The 690
tables over 600 rows each filed a truncation notice for that limit.
Declared rows over the batch: 21,153,628. At the production ceiling 1,616
tables are read whole in one run; the 384 over 3,800 rows carry `page_resume`
with 50 pages (10,000 rows) a run. One of those was followed through a
whole cycle (ceiling lowered to 14 pages): 2,800 then 1,536 of 4,336, all stored.

## Paging

The rows follow the API's `links.next`, not a page number. A page past the
last one answers HTTP 500. A page-number walk asked for it on every table
(7 requests and 9.6 s for a 13-row table, against 1 request and 0.7 s), and a
table of exactly N x 200 rows never gives the short page that excuses that
500. The sort parameter is honoured: an unknown column answers 400.

`__id` is the row's position in the published file. When a publisher replaces
a file, position N is overwritten by the new row N.

## Left for later

- The 105 probed tables over 300,000 rows.
- The batch 93 and 95 pivots on this API page by number and so spend retries
  on the page past the end. Not changed here.
- The same steps apply to the candidates the publisher cap and the row limit
  left out, and to portal-hosted tables once checked against the portal rows.
