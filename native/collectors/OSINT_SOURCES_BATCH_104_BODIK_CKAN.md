# Batch 104: BODIK municipal CKAN datastore tables, third tranche (2027-01-01)

Batch 104 adds 1,477 rows in `collectors/pivot/table/hp3b104_ckan_1.c`. These are datastore tables on data.bodik.jp that no collector file registered before, chosen the way batches 92 and 96 were chosen (`native/tools/ckan/README.md`).

| step | in | out | note |
|---|---:|---:|---|
| enumerate BODIK whole (`package_search` in id order, one request a second) and filter out every resource registered in any collector file | | 1,560 | PDF-named resources left out; round-robin over publishing bodies, resource-id order within each |
| probe (`ckan_probe.py`, one request a second, one job) | 1,560 | 1,493 OK | 66 × HTTP 404, 1 unparseable |
| read both ends of every new table and of the 2,069 BODIK tables already registered (batches 75, 92, 96), the middle where they matched (`ckan_fullscan.py`, `ckan_dupcontent.py --middle`) | 1,493 | 1,477 | 16 duplicates dropped: 5 of another batch 104 table, 2 of batch 75, 3 of batch 92, 6 of batch 96 |
| generate (`ckan_gen.py 104`) | 1,477 | 1,477 | 1,000 a page in `_id` order, page_max 20, page_resume above 20,000 rows |
| engine audit (`audit_registry_emit.py`, `JO_PAGE_MAX=3`) | 1,477 | 1,477 OK | 242,838 emitted, 242,878 stored |

The 40 extra stored rows are `collector-truncation-notice` rows. They come from tables above 3,000 rows, where the audit's three-page brake cut the read and the engine said so in-band.

## Files

- `docs/verified-sources-batch104.tsv`: per row, the declared rows, title column, engine verdict, and emitted and stored counts.
- `docs/candidate-sources-batch104.bodik.txt`, `docs/probe-sources-batch104.bodik.tsv`: the selection and the probe readings.
- `docs/rejected-sources-batch104.bodik.tsv`: the 404s, the unparseable table and the 16 duplicates, each with the table it duplicates.

## Open

- **Duplicates among rows already on main.** The same scan found 7 batch 96 rows that duplicate a batch 82 or batch 92 table, plus 5 duplicate pairs in rows outside the JO-numbered batches. They are left for a removal pass with evidence (`ckan_evidence.py`).
- **Registered tables the scan could not read.** Five registered BODIK tables failed their scan (four 404s, one 403), so a new table duplicating one of them would not have been caught.
