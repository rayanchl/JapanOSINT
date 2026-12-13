# Batch 87 — 563 more WFS layers from the batch 86 GeoServers

Batch 86 read 71 public GeoServers and kept at most seven types a server
(`--per-root 7`); 856 types it had measured as usable were left out by that
cap alone. Batch 87 goes back to the same servers. Every reading below was
taken again on 2026-12-11, not copied from batch 86.

## Method (`tools/wfs_sweep.py`, unchanged)

1. `caps` sent one GetCapabilities to each of the 178 roots in
   `docs/candidate-roots-batch86.wfs.tsv`: 81 answered, listing 53,441
   feature types.
2. `probe --per-root 30 --tree-urls <registered URLs>` asked up to 30
   UNREGISTERED types a server (1,874 types): five features as GeoJSON in
   EPSG:4326, then features 3 and 4 by `startIndex`, then the same under
   `sortBy` where the offset was refused. The registered set came from
   `./bin/japanosint --source-meta`, so no type batch 86 or any other row
   reads was asked again.
3. `manifest --per-root 10 --engine-refused docs/engine-refused-batch86.tsv`
   wrote 564 rows on 62 hosts. The rest are in
   `docs/rejected-sources-batch87.tsv` with the stage that stopped each one:
   565 usable but over the per-server cap of 10, 295 under 10 features,
   228 offset refused with no sortable property, 104 servers with no
   capabilities this time, 92 yearly editions of a type already kept, 67 no
   JSON output, 31 opaque titles, 30 on servers the engine refused in
   batch 86, 2 with no feature id.
4. The registry gates: `batch_exclusions.py --bin` 0 collisions,
   `audit_batch_pagination.py` 0, `audit_batch_reachable.py` 0 never-runs.

## Engine reading

`audit_registry_emit.py --match '^JO87_'` under `JO_PAGE_MAX=3` (each row's
first three pages), 300 s, then 900 s for the rows that ran long:

| | rows |
| --- | ---: |
| OK, stored what it emitted | 563 |
| COLLISION, left out | 1 |

**735,209 records emitted and 735,209 stored**; 526 rows page by offset and
read their whole type each run, 37 fit one request.

`JO87_WFS_80A5829045` (GéoBretagne, ANFR radio antennas) stored 2,982 of
3,000: the type pages by offset in natural order and GeoServer offered no
sortable property, so records moved across the page seams. That is drift,
not a key, and the row is out (`ENGINE_COLLISION` in the rejected TSV).
`JO87_WFS_18BD343F2B` (Estonian Environment Agency) refused the TLS handshake
once and stored 3,000 of 3,000 on its one re-run, so it stays.

## What the first engine pass found: a use-after-free on main

The first pass had **119 rows segfault** about a second into their run.
`hp_run_json_stream` (main's streaming reader, for bodies of 1 MiB or more)
freed each record after flattening it, while `hp_geom_capture` (batch 86's
whole-geometry capture) still pointed at its geometry, which the emit then
printed. Each feature was tested on its own; they met in the merge of
2026-12-09, and every large GeoJSON page on main read freed memory. Fixed in
`lib/hpengine.c` (the record lives until its emit); `hptest` 67n streams the
1,000-vertex polygon fixture and is a heap-use-after-free report under ASan
without the fix. All 119 rows store records with it.

## Files

- `collectors/pivot/table/hp3b87_wfs{europe,latam,intl,namerica,asiapac,africa}.c`
  (309, 130, 48, 32, 24, 20 rows)
- `docs/candidate-sources-batch87.*.txt`, `docs/probe-sources-batch87.tsv`,
  `docs/verified-sources-batch87.tsv`, `docs/rejected-sources-batch87.tsv`
