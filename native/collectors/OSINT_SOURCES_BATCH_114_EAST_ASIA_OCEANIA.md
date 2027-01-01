# Batch 114 — East Asia (outside Japan) and Oceania: servers asked what they serve

1,038 sources, every one read through the engine on 2026-12-31 under
`JO_PAGE_MAX=3` (`docs/verified-sources-batch114.tsv`: 6,150,820 records
emitted, 6,151,126 rows stored, notices included). First numbered 94; renumbered
because main took 94. Manifests `docs/candidate-sources-batch114.<beat>.txt`
hold kept rows only; everything else is in `docs/rejected-sources-batch114.tsv`
with its stage and reading.

| beat | rows | what | emitted (3-page brake) |
| --- | --- | --- | --- |
| `wfsasiapac` | 200 | WFS 2.0 types of GNS Science (NZ geology, petroleum), Geoscience Australia (earth resources, boreholes, geophysical surveys), Atlas of Living Australia, NIWA, SARIG, TERN, NSW and Queensland geological surveys, WA DMIRS, DEA | 299,472 |
| `wfskorea` | 40 | KIGAM (Korea geoscience) data server | 41,073 |
| `wfsintl` | 24 | SPC ocean prediction and monitoring GeoServer | 10,582 |
| `arcgisau` | 144 | ArcGIS REST layers: Queensland, NSW (Spatial Services, environment, DPI), WA SLIP, Tasmania LIST, Location SA, federal environment department, Brisbane City Council | 232,829 |
| `arcgisnz` | 203 | ArcGIS REST layers: ECan, Wellington City, Greater Wellington, Christchurch, Taranaki, Southland, Waikato, Tauranga, Bay of Plenty, NZTA, DOC, Auckland Council, Stats NZ, Palmerston North | 249,582 |
| `arcgishk` | 16 | Hong Kong CSDI portal layers | 11,000 |
| `twtaipei` | 144 | Taipei City datastore resources (data.taipei v1 API, `_id` identity, offset paging) | 40,410 |
| `twntpc` | 141 | New Taipei City datasets (data.ntpc.gov.tw JSON API, page number from 0) | 67,674 |
| `pdhsdmx` | 118 | every dataflow of the Pacific Data Hub .Stat SDMX service (SPC) that reads whole as SDMX-CSV | 5,194,405 |
| `auregs` | 8 | ASX listed-company pivots by ticker (profile with directors, header, key statistics, latest announcements), the ASX directory and market-announcement stream, and the Federal Register of Legislation OData API (title search pivot + all titles, cycling) | 3,793 |

## Method

* **WFS**: `tools/wfs_sweep.py` on `docs/candidate-roots-batch114.wfs.tsv` (51
  endpoints asked, 23 answered GetCapabilities; 28 `NO_CAPABILITIES`, most refused
  by this container's egress). Up to 45 types probed per server.
* **ArcGIS REST**: the same method on a service directory (`?f=json` on the root,
  each folder, each service, each layer): metadata, `returnCountOnly`, five
  features ordered by the layer's own `objectIdField`, then offset 2 count 2
  compared with features 3 and 4. A row is written only for a layer that serves
  distinct object ids and either pages as asked or fits one request. 27 roots,
  7,920 layers listed, 40 probed a root (3 a service), 16 kept a root; the 276
  measured-and-usable layers over that cap are `OVER_ROOT_CAP`, a pool for a
  later batch. Multi-tenant `services*.arcgis.com` rows are attributed by the
  organisation the portal names for the org id, never the host.
* **Taiwan**: datasets enumerated from data.gov.tw's own export (53,612
  datasets); the first resource of each Taipei / New Taipei dataset with 20 rows
  or more, sampled round-robin over the publisher's own service classes, 150 a
  site. New Taipei rows carry no identifier, so identity is `$record`; six
  datasets whose rows repeat byte for byte were rejected (`COLLISION`).
* **Pacific Data Hub**: all 129 dataflows read whole; identity is the tuple of
  dimensions and `TIME_PERIOD`, measured distinct on every row of every kept
  flow. URLs carry no dataflow version (the service resolves the latest), after
  six `DF_BP50_*` flows read on 2026-12-19 were withdrawn by 2026-12-31. Four
  merchandise-trade flows that did not end in ten minutes are `UNMEASURED`.
* **auregs**: an unknown ASX code answers the upstream's own HTTP 400 "Symbol
  not found", so `--check-filter` reads `FILTER_UNCHECKED` on the four ticker
  rows; BHP and CBA return different records through the engine. Re-run on
  the shipped binary on 2027-01-01 with BHP: profile 1, header 1, key statistics
  1, announcements 5, all stored. The
  per-company announcements endpoint serves five items whatever `count` is
  asked (declared in the row). The legislation pivot: 'Privacy' 159 titles in
  three pages, a nonsense phrase none.

## Readings worth keeping

* eAtlas (`maps.eatlas.org.au`, 30 rows) stored on 2026-12-19 and answered HTTP
  503 on every read on 2026-12-31: rejected as unmeasured today, not as dead.
  WA DMIRS answered 4 of its rows with a 503 wall the same day.
* Hosts this container's egress refuses (nothing could be measured): the
  Seoul/data.go.kr/assembly APIs, Kaohsiung, Taichung and Taoyuan open-data
  APIs, opendata.1212.mn, ACT ArcGIS, several NZ council ArcGIS servers,
  geofabric.bom.gov.au, NT and Vic geology servers.
* Already in the tree and therefore not added: AusTender OCDS, GCIS company
  API, Control Yuan donations, SFC register, NZ charities OData, HK judiciary.
