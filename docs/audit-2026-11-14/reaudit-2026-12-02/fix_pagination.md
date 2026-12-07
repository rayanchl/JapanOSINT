# RA-16: manifest pagination, triaged to zero (2026-12-02 to 2026-12-05)

The CI step `Manifest pagination` was report-only with 187 of 99,164 rows
flagged. It gates now: 0 untriaged rows of 99,513.

| Outcome | Rows | Evidence |
|---|---|---|
| Declared `pagination_ok=<measured reason>` in the manifest | 2,818 in total (56 added in this pass) | each reason carries the upstream's declared total against the page size and the date |
| Paged in the shipped C (the maintained copy) | 121 | `page_param` / `next_path` / `page_walk` on the row |
| Of those, WFS layers given a stable order in this pass | 20 | table below |
| Unmeasured: upstream did not answer | 7 | `docs/pagination-unmeasured.tsv` |

## The 20 WFS layers

Each read 1,000 features of a larger layer. `sortBy=<attribute>` (measured
unique on the layer by a distinct count) plus `startIndex` paging; every row
was then run through the engine and stores the layer's `numberMatched` exactly.

| Row | Sort attribute | Stored (was 1,000) | Requests |
|---|---|---|---|
| `JO63_EUWFS_17183E9CF8` | `id` | 2,141 | 4 |
| `JO63_EUWFS_5664559147` | `id` | 72,233 | 74 |
| `JO63_EUWFS_8C5CD63DB7` | `id` | 86,738 | 88 |
| `JO63_EUWFS_1850063E8B` | `id` | 6,905 | 8 |
| `JO63_EUWFS_DB5BF2A144` | `id` | 5,527 | 7 |
| `JO63_EUWFS_A2A0E18FF2` | `ogr_fid` | 7,201 | 9 |
| `JO63_EUWFS_6CA89E57D7` | `ogr_fid` | 7,201 | 9 |
| `JO63_EUWFS_F330E23C49` | `ogr_fid` | 1,051 | 3 |
| `JO63_EUWFS_E1298867FB` | `id` | 1,497 | 3 |
| `JO63_EUWFS_7C5A1F50FA` | `id` | 34,335 | 36 |
| `JO63_EUWFS_C4E07D07DA` | `ogr_fid` | 4,140 | 6 |
| `JO63_EUWFS_207ACA200B` | `ogr_fid` | 6,961 | 8 |
| `JO63_EUWFS_1B0C0EA43B` | `ogr_fid` | 6,961 | 8 |
| `JO63_EUWFS_11F0EEDB5E` | `ogr_fid` | 1,084 | 3 |
| `JO63_EUWFS_24CB971966` | `ogr_fid` | 3,883 | 5 |
| `JO63_EUWFS_E29C1FB34B` | `ogr_fid` | 6,736 | 8 |
| `JO63_EUWFS_DA6EFF63BF` | `ogr_fid` | 6,736 | 8 |
| `JO63_EUWFS_6D3CD27800` | `gid` | 3,223 | 5 |
| `JO63_EUWFS_7078671285` | `gid` | 3,223 | 5 |
| `JO63_EUWFS_5629A07552` | `ogr_fid` | 3,954 | 5 |

Total stored across the 20: 271,730 (20,000 before).

## The 7 unmeasured rows

Not fixed and not declared clean. The audit prints each on every run with the
date of the failed reading; a line older than 60 days, or one that no longer
matches a flagged row, fails the audit.

- `FR_DATA_GOUV`, `DE_GOVDATA_SEARCH`, `ME_DATAGOV_CATALOGUE`: TLS handshake
  reset from the build container. TLS here terminates at the egress gateway, so
  this says nothing about the publisher.
- `JVN_VULN_LIST`: the whole host answers 404 from the build container.
- `JO63_EUWFS_B1984E7600`, `JO63_EUWFS_2B4B3450F2`: connection refused.
- `JO63_EUWFS_52975BE6C0`: no attribute on the layer is unique, so an offset
  walk has no stable order.

All seven stay registered (rule 1b). One engine run from a host that reaches
them settles each; the ledger says what to add.
