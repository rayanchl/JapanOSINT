# Batch 115 — Eastern and South-Eastern Europe: ArcGIS and WFS layers, Sofiaplan, parliaments, Slovak justice, procurement

476 sources, every one probed and stored by the engine on 2026-12-31
(`docs/verified-sources-batch115.tsv`). First staged as batch 95 on
2026-12-11 and renumbered when main took 95. Manifests
`docs/candidate-sources-batch115.<beat>.txt`; the endpoints that were asked,
`docs/candidate-roots-batch115.{arcgis,wfs}.tsv`; everything not kept, with
its stage and reason, `docs/rejected-sources-batch115.tsv` (1,257 lines).

| beat | rows | emitted | stored | what |
| --- | --- | --- | --- | --- |
| `agscz` | 92 | 112,578 | 112,610 | ČÚZK, AOPK ČR, City of Brno, South Moravian Region |
| `agsbaltic` | 72 | 83,612 | 83,636 | City of Tallinn, City of Tartu, Vilniaus planas |
| `agssi` | 24 | 36,391 | 36,403 | GeoHub Slovenia |
| `agssk` | 23 | 37,859 | 37,870 | National Forest Centre (NLC) |
| `agshu` | 19 | 20,181 | 20,186 | OVF water directorate |
| `wfseeurope` | 119 | 212,263 | 212,329 | RAE Greece, Bioportal Croatia, ZGS Slovenia, Estonian Environment Agency |
| `sofiaplan` | 70 | 296,249 | 296,249 | Sofiaplan open data API, 70 whole datasets |
| `parl` | 32 | 5,920 | 5,929 | Riigikogu API (26 feeds and searches), Riigi Teataja, Bulgarian National Assembly |
| `skjustice` | 22 | 5,641 | 5,655 | Slovak Ministry of Justice portal: 11 registers, each as a feed and as a search |
| `proc` | 3 | 1,893 | 1,832 | CRZ latest contracts, Estonian procurement notices and awards |

Counts are under the audit's three-page brake (`JO_PAGE_MAX=3`); `stored`
includes each run's notices, which is why it can exceed `emitted`.

## Method

None of these hosts was read by the tree (checked host by host against
`native/collectors` and the registry's URLs before anything was asked).

1. **ArcGIS service directories** (new for this batch, the WFS method applied
   to ArcGIS REST): 17 roots were asked for their folders, services and
   layers (`?f=json`, `/layers?f=json`): 10,719 layers on 16 roots (the seventeenth, PIG-PIB, throttled). Up to 75
   layers a root, round-robin across services, were probed: `returnCountOnly`,
   five features as `f=geojson` in EPSG:4326 ordered by the object id, then
   features 3 and 4 by `resultOffset`. A row is written only for a layer that
   serves GeoJSON, carries a distinct feature id and lands its offset where
   asked. Every row orders by the layer's own object id field and sizes its
   page under the layer's `maxRecordCount`. At most four layers a service and
   24 a root; yearly editions of one layer and map-sheet grids are rejected.
2. **WFS** (`tools/wfs_sweep.py`, unchanged): four GeoServers, 1,530 types
   listed, 70 unregistered types a server probed, 32 a server kept.
3. **Sofiaplan** publishes 404 datasets through one keyless API that serves a
   dataset whole as one GeoJSON FeatureCollection. Every dataset of ten rows
   or more under 32 MB was read whole (206 usable); 70 are kept, at most six a
   publisher category, the rest are `OVER_ROOT_CAP` (a pool, not failures).
4. **Record sources.** The Slovak justice portal's API
   (`obcan.justice.sk/pilot/api/ress-isu-service/v1`) had no row: court
   decisions (4,743,648), hearings, judges, courts, the courts' contracts and
   invoices (436,708), and the registers of experts, mediators, insolvency
   administrators, interpreters and translators. Each is registered twice: a
   scheduled feed (the two largest cycle with `page_resume`) and a `query={q}`
   search (`accepts=text`) whose hits are read from the detail endpoint
   (`detail_url`, 25 a run). All 11 searches passed `--check-filter`. The
   Riigikogu API gives 21 feeds and 5 title/name searches with detail hops;
   Riigi Teataja a title search of every act.

## What the readings established

* **A host can answer the probe and be gone a week later.** arc.sazp.sk,
  gs-pub.praha.eu and mapy.geology.cz stopped accepting connections from this
  container and geoportal.bratislava.sk now answers a Cloudflare 403; all four
  passed the probe on 2026-12-11. Their 91 rows are not in this batch (no
  engine reading on the day it was banked) and are in the rejected TSV with
  that reading, as a pool to re-measure from another network.
* **Repeats that are the publisher's.** The Estonian procurement register's
  monthly file repeats some notices byte for byte (November: 906 elements,
  844 distinct ids). The Riigikogu lists some interpellations and "other
  questions" twice: the same uuid on adjacent positions under
  `sort=uuid,asc`. The distinct count is what is stored in each case.
* **Riigi Teataja's `tekst` parameter is ignored** (an impossible value
  returned all 166,750 acts), so only the title search is registered.
* **CRZ's empty answer has no words.** A search with no match is the same
  page without its result table. The five CRZ searches work by hand but
  neither the probe nor the engine can tell that empty from a layout change,
  so they are rejected (`FILTER_UNCHECKED`) until the engine has a declarative
  cure; only the newest-contracts feed ships. Its header cells carry the
  page's own commented-out sort markup, hence keys ending in `-->`.
* **Riigikogu's name search validates its input** (letters only): the probe's
  impossible entity answers HTTP 400, so the member search is rejected as
  unjudged though a letters-only impossible name answers `[]`.
* api.riigikogu.ee answers 429 to bursts; its rows passed when asked eight
  seconds apart. A host gap in `core/hostgate.c` may be wanted.

## Rejected

1,257 lines: 549 measured and usable but over a cap (`OVER_ROOT_CAP`), 260
under ten features, 91 on the four hosts above, 39 no GeoJSON, 29 yearly
editions, 28 no count, 25 Sofiaplan datasets over one 32 MB response, 22 over
the four-a-service cap, 15 grid layers, 8 duplicates of rows main registered
first (five Estonian WFS types in batch 90, the Bulgarian MP list in batch
95, two same-endpoint month rows), 6 `FILTER_UNCHECKED`, and the roots that
could not be read from here (PIG-PIB throttled with 503, GDOŚ, ITMS2014+,
NAZK, data.gov.rs and YPEN refused, ARSO and GURS in maintenance on
2026-12-11).

## Gates (2026-12-31, on the final manifests)

`batch_exclusions.py --bin ./bin/japanosint --check`: 0 collisions against a
registry of 297,240. `audit_batch_pagination.py`: 0. `audit_batch_reachable.py`:
0. `probe_hp_batch.py` (`--check-filter` on the pivots): 476 PASS.
`audit_batch_emit.py` under `JO_PAGE_MAX=3`: 476 OK, 812,587 emitted and 812,699 stored.
