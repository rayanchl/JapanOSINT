# Batch 96 — 470 BODIK municipal datastore tables (data.bodik.jp), second tranche

BODIK (data.bodik.jp) hosts the open data of Japanese prefectures, cities,
towns and villages on one CKAN. Batch 92 took the first 500 of the 53,649
unregistered datastore tables the 2026-12-11 enumeration found; this batch
takes the next 500, the same way.

## Selection

The 2026-12-11 enumeration was filtered against every resource registered on
main 0af548a2, in any collector file (`ckan_common.registered_rids_anywhere()`,
which also reads batches 64-67's `hp3b6*_ckands.c`: batch 92 first carried
three tables those batches already read). File names that say PDF were left
out. That left 52,023 tables over 333 publishing bodies; 500 were chosen
round-robin over the bodies, in resource-id order within each.

| step | in | kept | out |
| --- | --- | --- | --- |
| probe (`ckan_probe.py`, one request a second) | 500 | 470 OK | 29 HTTP 404, 1 unparseable |
| both ends against every registered BODIK table, the middle where they matched (`ckan_fullscan.py`, `ckan_dupcontent.py --middle`) | 470 | 470 | no duplicate; no scanner payload in any head or tail |
| engine audit (`audit_registry_emit.py`, `JO_PAGE_MAX=3`, one job) | 470 | 470 OK | none |

The 470 kept cover 318 publishing bodies. Batch 92's audit met intermittent
403s from BODIK's nginx under several jobs; at one job this audit met none.

## Engine reading

470 of 470 store records: 85,089 emitted, 85,103 stored, no uid collision.
The 14 extra stored rows are `collector-truncation-notice` rows from the
audit's three-page limit: 13 tables hold more than 3,000 rows, and one holds
2,832, all emitted, where the engine still wrote the notice (batch 92 saw the
same on a table of 2,880). Under the engine's own 20-page limit the tables
are read whole; the three over 20,000 rows (45,360, 46,872 and 82,242) carry
`page_resume` and are read over a cycle. Declared rows over the batch:
315,096; 21 tables hold more than 1,000.

## Files

- `collectors/pivot/table/hp3b96_ckan_1.c` (470 rows)
- `docs/verified-sources-batch96.tsv` (per row: declared rows, title column, engine verdict, emitted and stored)

## Seen in passing, not changed here

The content check also read the 88 BODIK resources registered outside the
CKAN tables. In batches 65 and 66 it found five pairs whose two tables hold
the same data (equal count and equal first, middle and last 100 records), and
four tables that answered 404 once on 2026-12-31. Neither is decided on one
reading; they are left for a check of their own.

## Left for later

About 51,500 BODIK datastore tables remain unregistered. The same steps
apply; keep the probe and the engine audit to one request at a time on this
host.
