# Batch 90 — 251 further WFS layers from the batch 86 GeoServers

Batches 87 and 88 registered the best types of each batch 86 GeoServer
(`docs/candidate-roots-batch86.wfs.tsv`), ten a server and then the rest of
what batch 87 had probed. Batch 90 goes deeper on the same servers: on
2026-12-11 `wfs_sweep.py caps` re-read their GetCapabilities and
`wfs_sweep.py probe --per-root 30` probed up to thirty more of each server's
unregistered types, ranked by the sweep's value score (1,798 types on 68
servers; every type the registry already holds was skipped, read from
`--source-meta`). The manifest keeps five a server (`manifest --per-root 5`):
252 candidates on 52 hosts.

Numbered 90, not 89: open PR #107 held a batch 89 when this was generated,
and main has since taken 91.

Gates: `batch_exclusions.py --bin` 0 collisions, `audit_batch_pagination.py` 0,
`audit_batch_reachable.py` 0 never-runs.

## Engine reading

`audit_registry_emit.py --match '^JO90_'` under `JO_PAGE_MAX=3`, 900 s:
**251 of 252 store records, 406,446 emitted, 406,403 stored**, 235 rows paging
by offset and reading their whole type each run, 16 fitting one request.

- **Rejected, `ENGINE_FETCH_FAILED`:** EMODnet Geology `bgs:P_Submerged_Karst`.
  GetFeature answered HTTP 400 on both runs. Fetched directly, with or without
  gzip, the server streams the features, fails partway (char 130,853,
  `java.lang.ArrayIndexOutOfBoundsException`) and appends an
  `ows:ExceptionReport`. The body is never a complete FeatureCollection, and
  the probe had read only `count=1`. The engine's failed-fetch disclosure was
  the right reading.
- **Kept, `COLLISION`:** National Land Survey of Iceland
  `Grunnkerfi:HeightStation`, 3,000 emitted and 2,957 stored in three pages.
  Fetched directly in one request, the layer holds 3,578 features and 3,529
  distinct ids. All 49 repeated ids are byte-identical copies, and the page
  walk reads the same set, so the uid dedupe loses nothing (as with batch
  88's Helsinki layers).

## Rejections

`docs/rejected-sources-batch90.tsv` records every type the probe read and the
manifest left out, with its reason: 511 over the five-a-server cap (still
usable for a later batch), 409 under ten features, 307 that refuse
`startIndex`, 132 same-title series, 104 with no JSON output, 51 with titles
that say nothing, 30 the
engine refused on batch 86, 2 with no feature id, and the one engine failure
above. A further 104 rows are candidate servers, not types: their
GetCapabilities did not answer on 2026-12-11 (`NO_CAPABILITIES`, the status
or error in the last column), so none of their types was read.

## Files

- `collectors/pivot/table/hp3b90_wfs{europe,latam,intl,africa,asiapac,namerica}.c`
  (142, 60, 19, 10, 10, 10 rows)
- `docs/candidate-sources-batch90.*.txt`, `docs/probe-sources-batch90.tsv`,
  `docs/verified-sources-batch90.tsv`, `docs/rejected-sources-batch90.tsv`
