# Batch 92 — 459 BODIK municipal datastore tables (data.bodik.jp)

BODIK (data.bodik.jp) hosts the open data of Japanese prefectures, cities,
towns and villages on one CKAN. The enumeration behind batches 75-83 stopped
after 600 of its 18,787 packages, so 1,055 of its datastore tables were
registered and the rest never seen. Re-run on 2026-12-11 with
`tools/ckan/ckan_enum.py` over the batch 75 portals (less data.gov.uk and
admin.opendata.az, which refuse the API), it read all 18,797 packages:
54,704 datastore tables, 53,649 not registered.

This batch takes 500 of them, chosen round-robin over the 381 publishing
bodies (in resource-id order within each, file names that say PDF left out),
so the 500 cover every body; the 459 kept cover 361. Generated first as batch 89 and
renumbered before merging: 89 and 90 are used on other branches and 91 is on
main.

| step | tool | result |
| --- | --- | --- |
| probe | `ckan_probe.py` | 476 OK, 23 HTTP 404, 1 unparseable |
| same content | `ckan_fullscan.py` + `ckan_dupcontent.py --middle` over all 1,531 BODIK tables (registered and new) | 3 new tables repeat another: two equal batch 82 tables, one equals another new table. Not added |
| engine | `audit_registry_emit.py`, `JO_PAGE_MAX=3` | 414 OK at `--jobs 6`; of the 59 refused, 23 OK at `--jobs 1`, then 22 more on a second pass; 14 never stored. Not added |

The refusals are BODIK's nginx answering 403 to bursts, not the agent or the
URL: the engine's exact URL fetched three times in a row with curl's own
agent answered 200, 403, 403, and the same URL with `sort=_id` alone 403, 200,
403; a browser agent and curl's both got 200 on a one-record request.
The 14 tables that never stored are left in the unregistered backlog, not
registered on a probe alone.

## Engine reading

459 of 459 store records: 58,367 emitted, 58,373 stored. The six extra stored
rows are `collector-truncation-notice` rows written by the audit's three-page
limit on the six tables that reach it (five hold more than 3,000 rows; the
sixth holds exactly 2,880, read whole, and the engine cannot see the end
within three pages). Under the engine's own 20-page limit these tables are
read whole. No uid collision. Declared rows over the batch: 197,853; 11 tables
hold more than 1,000.

## Files

- `collectors/pivot/table/hp3b92_ckan_1.c` (459 rows, 361 publishing bodies)
- `docs/verified-sources-batch92.tsv` (per row: declared rows, title column, engine verdict, emitted and stored)

## Left for later

About 53,000 BODIK datastore tables remain unregistered. The same steps
(`ckan_probe.py`, the content check against every registered BODIK table, an
engine audit at one job) apply; keep the engine audit to `--jobs 1` on this host.
