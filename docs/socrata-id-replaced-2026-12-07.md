# Socrata rows keyed on `:id` whose dataset is replaced (2026-12-07)

A row keyed on Socrata's `:id` stores its whole dataset again every time the
publisher replaces the dataset, because each replace mints a new `:id` for every
row (observed on 2026-11-15, `docs/socrata-id-churn-2026-11-15.tsv`). This pass
re-derived which `:id` rows sit on such datasets and re-keyed them.
Per-row results: `docs/socrata-id-replaced-2026-12-07.tsv`.

## 1. Which rows

Every scheduled hp row whose `id_keys` names `:id`: **10,928** (10,781 of them
in batches 66, 67 and 71). The 21 entity pivots keyed on `:id` (`$q={q}` rows in
`hp3b29b_*`) were not probed: they store only when asked.

One request per dataset, on 2026-12-06/07:
`$select=min(:created_at),max(:created_at),count(*)`.

| reading | rows |
| --- | ---: |
| oldest row created before 2026-11-07 (not replaced in 30 days; `:id` kept) | 9,410 |
| **every row created on or after 2026-11-07 (replaced)** | **1,227** |
| empty dataset (no `:created_at`) | 52 |
| request failed on three passes (503, 000, 404, 403) | 239 |

For 1,173 of the 1,227 the oldest row is younger than 2026-11-14, the day the
row's batch read the dataset (batches 66 and 67, and the older hand-written
rows), so the replace is observed, not inferred: the rows the tree read then no
longer exist. For the other 54 the oldest row dates from 2026-11-07..14, which
is also what a dataset first published in that week looks like.

## 2. Key chosen

Each replaced dataset was read in `:id` order with system columns removed:
WHOLE when it holds at most 200,000 rows (1,002 datasets), else the slice one
engine run reads. The distinct-whole-record count is the ceiling.

* **Hand-read (24 older rows, `hp3b19_*`, `hp3b22_*`, `hp3b29b_*`)**: a greedy
  composite search over the whole dataset plus the keys the 2026-11-16 pass had
  proposed. 7 get a key: `CDC_EXCESS_DEATHS_BY_WEEK` `state+start_date+end_date`
  (24,408 of 24,408), `CO_JCC_SANCIONES_CONTADORES` `c_dula+resoluci_n`
  (1,452 of 1,452), `TX_REAL_ESTATE_LICENSEES` `license_number`
  (328,398 of 328,398), `OR_PROCUREMENT_ORDERS` `record_id` (the PO reference
  plus version, 122,278 of 122,278), `MO_LAW_ENFORCEMENT_AGENCIES` `name`
  (593 of 593), `TX_DIR_COOP_CONTRACT_CUSTOMERS`
  `customer_name+customer_sector_sub_type` (411 of 411) and
  `JO29B_OAKLAND_460_SCHED_A` `filer_naml+tran_id+rpt_date+thru_date`
  (70,813 of 70,813). 17 get `$record`: no key reaches the ceiling without an
  amount, a count or most of the record, or the only column that reaches it is
  a serial (`CO_MEDICINA_LEGAL_DESAPARECIDOS`'s `id` is 1..215,058), or the
  dataset is too large to read whole (CT 10.1M, TX RRC 1.4M, SECOP 23.2M rows).
* **Batches 66, 67 and 71 (1,203 rows)**: a single column whose name says it is
  an identifier (`license_number`, `case_number`, `pd_id`, `permit_no`, ...),
  present on every row and reaching the ceiling over the whole dataset. 194 rows
  have one (43 of them ENERGY STAR's `pd_id`). Columns whose name is a
  surrogate (`id`, `uid`, `objectid`, `record_id`, ...) were NOT taken even when
  they reach the ceiling (72 rows), because whether they survive a replace is
  unmeasured; nor were counts and codes of a dimension (`fips_county_code`,
  `total_*`). Everything else gets `$record`: 651 have no identifier column that
  reaches, 69 hold fewer than 20 rows, 215 were not read whole.

Totals: **201 rows re-keyed on a publisher field, 1,024 on `$record`, 2 left on
`:id`** (the dataset read failed twice).

A keyed row also stops asking for `:id` (`$select=*` instead of `$select=*,:id`
or `:*,*`). With `:id` in the record, two byte-identical rows differ to the
in-page collision guard, which then keeps both under a content-hash suffix that
includes the re-minted `:id`: `TX_DIR_COOP_CONTRACT_CUSTOMERS` stored 412 for a
411-record ceiling until the select changed, then 411. `$order=:id` is kept; it
needs no selected column.

## 3. Engine confirmation

Every changed row was run through the binary (`audit_registry_emit.py`, a fresh
database per row) and its stored row count compared with the distinct-record
count of the slice that run reads (the whole dataset when it fits; else the
first page-ceiling x page-size rows in `:id` order, re-read with the row's own
filter).

| verdict | rows |
| --- | ---: |
| CONFIRMED, stored == distinct records | 1,202 (193 keyed, 1,009 `$record`) |
| DATASET_MOVING: rows added between the run and the re-read | 6 |
| ENGINE_WALK_CUT: a later page answered 503 | 6 |
| ENGINE_FETCH_FAILED: page 1 refused (503) on two runs | 11 |

All 17 cut or failed rows are on `data.cityofnewyork.us` and its federated alias
`bronx.lehman.cuny.edu`, which answered 503 to the engine and to the re-read
alike during the pass; their keys were chosen on a whole read made earlier and
are unconfirmed through the engine.

## Not done

* The 239 datasets whose `:created_at` request failed and the 21 entity pivots.
* No churn observation: replacement is read from `:created_at`. Whether the
  chosen publisher fields survive the next replace is not observed yet; a
  `tools/socrata_id_churn.py` snapshot of a few of them would settle it.
* Rows that are not replaced today can be replaced later; this list is a
  reading of one week.

## Proposed CLAUDE.md paragraph

**Socrata `:id` on replaced datasets, the whole tree (2026-12-07,
`docs/socrata-id-replaced-2026-12-07.{md,tsv}`).** Every scheduled row keyed on
`:id` was asked `min/max(:created_at)` and `count(*)`: 10,928 rows, 9,410 with
rows older than thirty days, **1,227 whose every row was created in the last
thirty days**, 291 unmeasured. 1,173 of the 1,227 are younger than the day the
tree first read them, so the replace is observed. 201 are keyed on a publisher
field that reaches the dataset's distinct-record ceiling over the whole dataset
with no row missing it (24 older rows read by hand, the rest by a single
identifier-named column), 1,024 on `$record`, 2 unchanged. A surrogate-named
column (`id`, `record_id`, ...) that reaches the ceiling was not taken on 72
rows: whether it survives a replace is unmeasured. **A row keyed on a
publisher field must not select `:id`**: the in-page guard hashes the whole
record, so `:id` keeps byte-identical rows apart under a suffix that re-mints
with it (412 stored for a 411-record ceiling until `$select=*,:id` became `*`).
Engine: 1,202 of 1,225 changed rows store exactly the distinct-record count of
what they read; the other 23 are a dataset moving between two readings (6) or
NYC's portal answering 503 (17).
