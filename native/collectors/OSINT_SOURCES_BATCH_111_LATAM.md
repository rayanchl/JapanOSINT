# Batch 111 — Latin America and the Caribbean: GeoServer and ArcGIS layers, procurement and debtor record pivots

504 sources, every one probed and run through the engine on 2026-12-31 (first swept
2026-12-11 as batch 90, renumbered when main took 90). Manifests
`docs/candidate-sources-batch111.<beat>.txt`, readings `docs/verified-sources-batch111.tsv`
and `docs/probe-sources-batch111.tsv`, everything that did not ship
`docs/rejected-sources-batch111.tsv`, the endpoints asked
`docs/candidate-roots-batch111.wfs.tsv` (304) and `docs/candidate-roots-batch111.arcgis.tsv` (72).

| beat | rows | hosts | emitted (3-page brake) | stored |
| --- | ---: | ---: | ---: | ---: |
| `hp3b111_wfslatam` | 294 | 31 | 323,234 | 323,234 |
| `hp3b111_arcgisandes` | 86 | 7 | 142,791 | 142,791 |
| `hp3b111_arcgisco` | 65 | 6 | 59,482 | 59,482 |
| `hp3b111_arcgisbr` | 39 | 4 | 61,555 | 61,555 |
| `hp3b111_procpiv` | 16 | 5 | 8,333 | 8,188 |
| `hp3b111_procdo` | 4 | 1 | 11,991 | 11,991 |

## Method

1. **WFS (`tools/wfs_sweep.py`, unchanged).** One GetCapabilities to 304 Latin American
   endpoints: the batch 86 roots of the region plus 249 new ones (state environment
   agencies of Brazil, Argentine provincial SDIs, ANP, IPHAN, SENAMHI, CONAFOR, IDESC Cali,
   Parques Nacionales, ABT Bolivia, IDE Uruguay). 44 answered, listing 25,391 feature types.
   `probe --per-root 40 --tree-urls <registered URLs>` read 1,322 unregistered types;
   `manifest --per-root 12` wrote 385 rows. 58 of them were registered by main's batch 90
   before this batch merged and are rejected as `DUPLICATE`.
2. **ArcGIS REST (scratch tool, same questions).** 72 service roots were asked for their
   directory; 24 answered. For each, the folders and up to 80 services were read, then up to
   45 layers a server were asked four things: the layer's own JSON (type, objectIdField,
   maxRecordCount), `returnCountOnly`, five features ordered by the object id, and features
   3 and 4 again by `resultOffset` (893 layers). A row is written only for a queryable
   Feature Layer or Table with a distinct object id whose offset landed where it said, at
   most 14 a server, page size never above the server's `maxRecordCount`. 249 rows.
3. **Record sources and pivots (`procdo`, `procpiv`).** Hand-authored from the APIs' own
   documents: the Dominican Republic's DGCP procurement API (4 newest-first feeds and 2
   pivots by supplier RPE number), Brazil's `dadosabertos.compras.gov.br` (supplier register,
   certificates, awarded items, price-registration items by CNPJ; contracts by body code;
   daily award and weekly price-registration feeds; the UASG list), ChileCompra's keyless
   OCDS API (tender, award and compiled record by tender code; the month's process list),
   the Câmara dos Deputados proposition search with the detail hop to each proposition, and
   the BCRA Central de Deudores 24-month history by CUIT. Each pivot was run through the
   engine with a real id.

## Gates (2026-12-31, private binary linked from the day's `native/obj` plus the batch tables)

* `probe_hp_batch.py`: every kept row PASS; the pivots with `--check-filter`: 10 PASS, 6
  `FILTER_UNCHECKED` (ChileCompra answers an unknown code with its own 404 body, DGCP and
  BCRA refuse an impossible number with HTTP 400): read by hand, the evidence is in the
  verified TSV's note column. No `FILTER_IGNORED`.
  Re-run on the shipped binary on 2027-01-01 with a known code or number each: all six
  stored (ChileCompra tender 3, award 1, record 1; DGCP contracts 8, offers 9; BCRA 24).
* `batch_exclusions.py --bin` against the registry of 297,240: 0 collisions.
* `audit_batch_pagination.py` 0, `audit_batch_reachable.py` 0 never-runs.
* `audit_registry_emit.py --match '^JO111_'` under `JO_PAGE_MAX=3`: every kept row stored
  records. One `COLLISION` is kept with its measurement: the weekly price-registration feed
  returns 145 byte-identical repeats in 1,500 records (1,355 distinct keys, 1,355 distinct
  whole records). The daily award feed repeats 13 records in 1,500 the same way.

## What the engine could not read

Rows that passed the probe on 2026-12-11 and failed on 2026-12-31 are in the rejected TSV as
`PROBE_FAILED` / `ENGINE_FAILED` with the reading, after one retry. Whole servers: EPE
(`gisepeprd2.epe.gov.br`, the engine judges no certificate, both on 12-19 and 12-31), IDE-DF
(HTTP 503 in the engine on both days), IEDE Rio Grande do Sul and CONAFOR IDEFOR (failing on
12-31 only). They are candidates for a later batch, not registered sources.

## Rejected

| stage | rows |
| --- | ---: |
| OVER_ROOT_CAP | 511 |
| BELOW_MIN_ROWS | 366 |
| NO_CAPABILITIES | 260 |
| OFFSET_REFUSED | 214 |
| SAME_TITLE_SERIES | 193 |
| NO_JSON | 158 |
| PROBE_FAILED | 90 |
| DUPLICATE | 58 |
| NOT_QUERYABLE | 39 |
| NO_LAYER_JSON | 9 |
| OPAQUE_TITLE | 7 |
| EMPTY | 5 |
| NO_COUNT | 4 |
| NO_OBJECTID | 3 |
| ENGINE_FAILED | 2 |
| NOT_WFS_2 | 2 |

## Notes for row authors

* ChileCompra's month list gives each process's release URLs as plain `http://`, which this
  container's egress answers 503, and no call takes the listed ocid, so that row makes no
  detail hop; the three pivots read the releases by tender code.
* DGCP's API filters on `rpe` and `unidad_compra` only; a supplier name in any parameter is
  ignored (the unfiltered list comes back), so the pivots take the RPE number.
* `compras.gov.br` award and price-registration lists repeat records across a response; the
  composed keys are unique per record (measured), the repeats are the upstream's.
