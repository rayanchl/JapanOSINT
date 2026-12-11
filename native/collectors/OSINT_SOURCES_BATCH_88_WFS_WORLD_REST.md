# Batch 88 — the 565 WFS layers batch 87 measured and left over its cap

Batch 87 (`OSINT_SOURCES_BATCH_87_WFS_WORLD_MORE.md`) probed 1,874 unregistered
types on the batch 86 GeoServers on 2026-12-11 and kept ten a server
(`--per-root 10`). 565 types it measured as usable were left out by that cap
alone (`OVER_ROOT_CAP` in `docs/rejected-sources-batch87.tsv`). Batch 88 is
those 565, from the same probe readings: `wfs_sweep.py manifest --per-root 30`
less every row batch 87 holds. Nothing was rediscovered; every other rejection
in batch 87's file still stands.

Gates: `batch_exclusions.py --bin` 0 collisions, `audit_batch_pagination.py` 0,
`audit_batch_reachable.py` 0 never-runs.

## Engine reading

`audit_registry_emit.py --match '^JO88_'` under `JO_PAGE_MAX=3`, 900 s:
**565 of 565 store records, 604,507 emitted, 603,625 stored**, 539 rows paging
by offset and reading their whole type each run, 26 fitting one request.

Six rows read COLLISION, 294 emitted and 147 stored each, all City of Helsinki
`Aluesarjat_*_2025` area-statistics layers. The difference is the upstream's:
fetched directly, the response holds 294 features with `numberMatched` 294,
147 distinct ids and 147 distinct whole records. The server lists every
feature twice, byte for byte, so storing 147 is correct dedupe and the rows
ship with the measurement in `docs/verified-sources-batch88.tsv`.

## Files

- `collectors/pivot/table/hp3b88_wfs{europe,latam,namerica,intl,africa,asiapac}.c`
  (318, 128, 46, 28, 26, 19 rows, 50 hosts)
- `docs/candidate-sources-batch88.*.txt`, `docs/probe-sources-batch88.tsv`,
  `docs/verified-sources-batch88.tsv`; rejections are batch 87's file
