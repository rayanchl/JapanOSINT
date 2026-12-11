# Platform row ids on replaced datasets, batches 74-80 (2026-12-09)

The 2026-12-07 pass (`docs/socrata-id-replaced-2026-12-07.md`) re-keyed the
Socrata rows whose dataset is replaced wholesale, because a replace mints a new
`:id` for every row and a row keyed on `:id` then stores its whole dataset
again on every refresh. Batches 74 (Socrata) and 75-80 (CKAN datastore) were
generated after it and key on the platform's row id: 13,025 batch-74 rows on
`:id` (its other 1,565 rows already on `$record`), all 103,022 CKAN rows on
`_id`. This pass asks the same question of them. Per-row results:
`docs/id-rekey-replaced-2026-12-09.tsv`.

## 1. Socrata, batch 74

One request per dataset on 2026-12-09:
`$select=min(:created_at),max(:created_at),count(*)`, failures retried once.

| reading | rows |
| --- | ---: |
| oldest row created before 2026-11-09 (`:id` kept) | 12,972 |
| **every row created on 2026-12-07 or 12-08 (replaced)** | **24** |
| request failed twice (503, 404, 403, connection reset) | 29 |

Batch 74 read every dataset on 2026-12-06 and already put the datasets then
created inside thirty days on `$record`, so all 24 are replaces observed after
the batch's own reading: the rows it read no longer exist.

Key, by the 2026-12-07 rule (a single identifier-named column present on every
row and reaching the distinct-whole-record ceiling over the whole dataset;
surrogate-named columns not taken; fewer than 20 rows or not read whole ->
`$record`): 3 on a field (`commendation_number`, `matricula`, `cadetid`),
21 on `$record`. The three keyed rows select `*` instead of `*,:id`.

## 2. CKAN, batches 75-80

`_id` is not Socrata's `:id`. An xloader/datapusher reload truncates the table
and numbers it from 1 again, so a reload of the same file gives the same
`_id`s. The trap exists where the publisher deletes and re-inserts rows
through the datastore API: the sequence continues and every re-inserted row
gets a new `_id`.

Readings (2026-12-09): `package_search` for every portal (resource
`last_modified` / `metadata_modified`), then for every row whose resource or
package changed after 2026-11-09, or after the batch's own 2026-12-07 reading (22,022 rows),
one `sort=_id desc, limit=1`
request (max `_id` and total), and `sort=_id asc` when they differ.

| `_id` shape | rows |
| --- | ---: |
| 1..N, contiguous | 20,080 |
| **min `_id` > 1: every row it holds was minted after the first load** | **134** |
| 1..max with gaps, **more than half the ids ever minted gone** | **12** |
| 1..max with smaller gaps (deletes; kept) | 18 |
| 1..max, min unread (7) or `_id` not sortable / not an integer (93) | 100 |
| empty | 5 |
| request failed | 622 |
| not read (`datos.madrid.es` too slow, `opendata.com.pk` resetting) | 1,051 |

Observed, not only inferred: the 1,067 rows changed since 2026-12-07 were snapshotted twice, about two
hours apart (the first 20 rows by `_id`, a content hash beside each `_id`).
Four `data.wprdc.org` rows in the 134 were reloaded in between: 20 of 20
content-identical rows came back under new `_id`s (e.g. `136885..` became
`136926..`). The 146 rows of the two bold classes were read whole
(`_id` order, `_`-fields removed) and keyed by the same rule as Socrata:
**37 on a publisher field** (17 Allegheny delinquent-tax years on `ar_id`,
Toronto `PERMIT_NUMBER`, Malaga `ID_*`, WPRDC `license_number`, `pin`, ...),
**109 on `$record`** (no identifier column reaches, fewer than 20 rows, or
more than 200,000 rows). `JO79_CKAN_8B62C3C6F8`'s only reaching column is
`Number of Debts`, a count, so it is on `$record`.

## 3. Engine confirmation

All 170 changed rows were run through the binary (`audit_registry_emit.py`,
one run at a time, a fresh database each) and the stored row count compared
with the distinct count of what that run reads (the whole dataset when it holds
at most 20,000 rows, else the first 20 pages of 1,000 in the row's own order,
re-read for the comparison): **170 of 170 CONFIRMED**. The COLLISION verdicts
the tool prints for 4 Socrata and 31 CKAN rows are byte-identical records in
the upstream, exactly the ceiling's gap.

## 4. Found, not changed

* **Positional drift on CKAN reloads.** In the two-read comparison 9 contiguous
  `1..N` rows (8 on `data.gov.lv`) were reloaded with rows inserted or
  re-sorted, so the same `_id` now names a different record (e.g. 4 of 20
  kept, 4 moved, 12 gone). That does not grow a table — the uid is reused —
  but it overwrites one record with another. 809 of the 826 measured were
  stable and 4 more changed content under the same `_id`s (a real update).
  Choosing a key for the `1..N` class is per dataset and was not attempted
  here; the nine observed tables were re-keyed on 2026-12-11
  (`docs/ckan-id-reuse-2026-12-11.tsv`).
* The 81,000 CKAN rows unchanged for thirty days were not range-read, nor the
  1,051 above; the 29 failed Socrata reads were not re-keyed.
