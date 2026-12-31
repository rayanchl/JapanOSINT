# Batch 113 — Southeast Asia: catalogue tables, registers, GIS layers, government sites

Manifests `docs/candidate-sources-batch113.<beat>.txt`; readings
`docs/verified-sources-batch113.tsv`, `docs/probe-sources-batch113.tsv`; everything
that did not ship, with its stage and reason, `docs/rejected-sources-batch113.tsv`;
WFS endpoints asked, `docs/candidate-roots-batch113.wfs.tsv`. (Authored as batch 93
on 2026-12-11; renumbered when main took 89–95.)

The method is batch 86's: ask the server what it serves, probe, and write only
what measured to work. Each family was asked through its own catalogue: a WFS
GetCapabilities, an ArcGIS `?f=json` service directory, data.gov.my's catalogue
index, data.gov.sg's v2 dataset list, a WordPress REST root.

| beat | publisher(s) | rows | records emitted under the 3-page brake |
| --- | --- | --- | --- |
| `mydata` | data.gov.my / OpenDOSM catalogue (DOSM, MOH, BNM, JPN, KTMB, MOE, Imigresen, PDRM, ...) | 348 | 3,737,022 |
| `sgdata` | data.gov.sg datasets of 40 Singapore agencies (HDB, LTA, MOH, NEA, ICA, MinLaw, SPF, ACRA, BCA, HSA, MAS, ...) | 475 | 428,176 |
| `arcgissea` | BNPB (80), DKI Jakarta (80), Thai DGR (69) / GISTDA (49) / DMR (35) / DWR (14), MGB and GeoRiskPH (11) | 338 | 486,676 |
| `wfssea` | Sleman Regency (100), Open Development Mekong (95), HCMGIS (73), RIMES (24) | 292 | 169,226 |
| `wpsea` | WordPress REST collections of 26 government sites (BN, KH, ID, MY, PH, TH, LA) | 61 | 7,818 |
| `sgreg` | Singapore registers as entity pivots (data.gov.sg `q=`), MAS Investor Alert List and site index | 25 | 6,733 (one real term each) |
| `arcgisbig` | BIG Indonesia: One Map Policy (KSP) thematic layers and RBI topographic layers | 133 | 74,372 |

1,672 rows. 196 carry an engine reading of 2026-12-31 (`sgreg`, `arcgisbig`, and 38 re-read rows), 1,476 one of 2026-12-19: column `engine_read` of the verified TSV says which. A full re-read on 2026-12-31 was started and stopped at 41 rows for lack of shared CPU: 38 stored again, 3 BNPB layers answered HTTP 503 or a refusal that day and keep their 2026-12-19 reading.

## What each family is

* **mydata.** The catalogue index lists 368 datasets, each with the CSV it is built
  from (`storage.dosm.gov.my`, `storage.data.gov.my`). A row reads that CSV whole
  (no limit, no page), and is keyed on the set of dimension columns the probe found
  distinct over every row (`date+state+sex+age+ethnicity` for the population
  tables). 6 datasets have no such set (two byte-identical rows in the file) and
  are rejected `NO_UNIQUE_KEY`; 11 are date-templated daily files whose template
  the catalogue prints literally (`..._YYYY-MM-DD.csv`), rejected `FETCH_FAILED`;
  2 are already read through `api.data.gov.my`.
* **sgdata.** 5,595 datasets are listed; 3,252 are SingStat tables (already
  reachable through the tablebuilder pivot) and were not taken. From 46 other
  agencies the CSV datasets were probed through `datastore_search` (five rows, then
  rows 3–4 by `offset`): 485 probed, 478 written, 475 stored by the engine. Rows
  page 1000 at a time by `offset` under `sort=_id asc`, as the tree's existing
  data.gov.sg rows do.
* **arcgissea.** One row per queryable layer, `f=geojson` in EPSG:4326 ordered by
  the layer's own object-id field, paged by `resultOffset` (the offset was checked
  against the first page before a row was written); geometry is stored whole in the
  item's geometry column. Layers whose server answers "Pagination is not supported"
  are kept only when one request returns the whole layer.
* **wfssea.** `tools/wfs_sweep.py` over four GeoServers, at most 100 types a server;
  322 measured types over the cap are in the rejected TSV as `OVER_ROOT_CAP`, a pool
  for a later batch. Open Development Mekong is the server batches 86–88 and main's
  batch 90 already read: types they hold were excluded, and 5 that main registered
  while this batch was in flight are dropped as `DUPLICATE`.
* **wpsea.** `tools/wp_routes_sweep.py` asked 336 of 544 candidate hosts before it
  was stopped; posts and the custom post types that are publications (tenders,
  bids and awards, announcements, documents, events) are kept. Static pages, theme
  machinery and `wp/v2/users` registers are not shipped.
* **sgreg.** Entity pivots: 22 registers on data.gov.sg that accept a full-text `q`
  (BCA licensed builders and registered contractors, Board of Architects registers,
  MinLaw registered precious-stones dealers, HSA poison and tobacco licensees, NEA
  licensed eating establishments, ECDA centres, ACRA's entities registered with
  other UEN agencies, ...), each asked a real term and an impossible word (0 rows)
  before it was written; 12 more answer "This dataset can't be searched with plain
  text in q" and are rejected. MAS: the Investor Alert List (927 entries) as a
  pivot and as a daily feed, and the site index (enforcement actions, notices) as
  a pivot. MAS serves its HTML shell to any agent that is not browser-shaped, so
  the three rows declare a `header1` User-Agent; that belongs in
  `core/host_agents.def` when the beat is integrated.

* **arcgisbig.** Both BIG hosts answered an empty reply on 2026-12-19 and were
  not judged that day. On 2026-12-31 the probe passed 137 of 145 and the engine
  stored 133; 12 answered HTTP 500 or a refusal in the body and are rejected.

## Measured through the engine

`tools/audit_registry_emit.py --match '^JO113_'` on a private binary linked from
`native/obj` plus this batch's generated tables, `JO_PAGE_MAX=3`. Every kept row
emitted and stored; `stored` is the distinct-uid count beside `emitted` in the
verified TSV. Not kept: 7 `FETCH_FAILED` (HTTP 500/503 from BNPB, HTTP 413 from two
data.gov.sg tables), 1 `COLLISION` (a BNPB layer that repeats one object id),
1 `SLOW`, and every row whose probe did not pass.

## Hosts this container could not reach

`data.go.th`, `opend.data.go.th` (403 to this egress), `katalog.data.go.id`,
`data.jakarta.go.id`, `lpse.lkpp.go.id`, `sirup.lkpp.go.id`, `data.gov.vn`,
`www.gso.gov.vn`, `data.gov.kh`, `www.nis.gov.kh`, `opendata.gov.la`,
`www.statistics.gov.tl`, `geonode.themimu.info` (403), `cuaca.bmkg.go.id` API
(403), `elitigation.sg` (Singapore addresses only), `putusan3.mahkamahagung.go.id`
(protection wall), `peraturan.bpk.go.id` (Cloudflare challenge), `psa.gov.ph`
(403), PhilGEPS and the NAMRIA geoportal GeoServer (401). None of them is judged
here; they are places this batch could not look from this container.
