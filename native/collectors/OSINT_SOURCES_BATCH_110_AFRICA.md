# Batch 110 — Africa: GeoServers, ArcGIS directories, two central-bank APIs, statistics catalogues, official feeds

473 sources, every one probed and run through the engine (emit and store) on 2026-12-31.
Manifests `docs/candidate-sources-batch110.<beat>.txt`; readings `docs/verified-sources-batch110.tsv`,
`docs/probe-sources-batch110.tsv`; everything that did not ship, with its stage and reason,
`docs/rejected-sources-batch110.tsv`. First generated as batch 89 (main took that number).

| beat | publisher | family | rows kept |
| --- | --- | --- | --- |
| `hp3b110_wfsrcmrd` | RCMRD (regional centre for mapping, East Africa), geoportal.rcmrd.org | WFS | 60 |
| `hp3b110_wfsicpac` | ICPAC (IGAD climate centre), geoportal.icpac.net | WFS | 52 |
| `hp3b110_wfsswalim` | FAO SWALIM Somalia, spatial.faoswalim.org | WFS | 75 |
| `hp3b110_wfstanzania` | Resilience Academy Tanzania (climate risk database) | WFS | 73 |
| `hp3b110_agsgrid3` | GRID3 (ArcGIS Online organisation) | ArcGIS FeatureServer | 60 |
| `hp3b110_agswcape` | Western Cape Government, gis.westerncape.gov.za/server2 | ArcGIS MapServer | 60 |
| `hp3b110_cbnng` | Central Bank of Nigeria | JSON API | 29 |
| `hp3b110_sarbza` | South African Reserve Bank | JSON API | 28 |
| `hp3b110_nada` | Statistics offices of Ghana, Botswana, Zambia; DataFirst (UCT) | NADA catalogue + study detail | 4 |
| `hp3b110_nadasearch` | the same four catalogues | NADA keyword pivot + study detail | 4 |
| `hp3b110_feeds` | 28 official bodies (statistics offices, regulators, courts, revenue and electoral bodies, Africa CDC, EACJ, African Court) | RSS/Atom | 28 |

## Method

Ask the server what it serves, probe, write only what measured to work (batch 86's method).

1. **WFS.** 228 candidate African GeoServer endpoints were sent one GetCapabilities
   (`tools/wfs_sweep.py caps`). Seven answered; 139 are refused by this container's egress
   (tunnel 502), 31 answer 404, the rest fail TLS, reset or do not parse. The ninety
   highest-ranked unread types of each answering server were probed (five features, then
   features 3-4 by offset); rows were written for types of ten features or more that serve
   GeoJSON with a distinct feature id and page by `startIndex`. Kartoza's server answers
   HTTP 500 to every GetFeature and has no row.
2. **ArcGIS.** The REST directory of each root was walked (folders, services, layers).
   Each chosen layer was asked for its metadata, `returnCountOnly`, five features ordered
   by its own object-id field, and features 3-4 again by `resultOffset`. A row is the
   layer queried as GeoJSON in EPSG:4326, `orderByFields=<objectIdField> ASC`, paged by
   `resultOffset`; at most 60 layers a root and 8 a service, one edition of a layer that
   is published per version. GRID3 is attributed by its ArcGIS organisation, not by
   `services3.arcgis.com`. `maps.rcmrd.org` has one public service (H3 hexagon grids of one
   analysis) and has no row; most folders of the RCMRD, Western Cape `server3`, NEMA Kenya,
   Ekurhuleni and Durban servers answer "Token Required".
3. **Central-bank APIs.** The Central Bank of Nigeria's website script (`/js/japis.js` and
   the pages' own calls) names its `/api/Get…` collections; each is one JSON array with a
   distinct `id`. The South African Reserve Bank publishes a swagger document; the
   parameterless operations and the full history of each "release of selected data" group
   (`MonthlyIndicatorsAll/{DataType}`, key `CategoryCode+TimeSeriesCode+Period`) are rows.
   The four SDDS sector operations return the latest and previous value of each series, so
   their key includes `ValueDate` (measured: `SectionId+TsCode` alone was 63 distinct of 126).
4. **NADA.** Statistics offices' microdata catalogues: the whole catalogue as a scheduled
   row and a keyword pivot (`sk={q}`, `--check-filter`: an impossible word answers 0), both
   with the study record behind each hit (`/api/catalog/{idno}`).
5. **Feeds.** 246 official sites were asked for the feeds their homepage declares
   (`japanosint --discover-feeds`); feeds already registered, empty feeds, comment feeds
   and Atom twins are in the rejected TSV.

## Gates (2026-12-31, private binary linked from `native/obj` plus these tables)

* `python3 tools/probe_hp_batch.py` on 510 candidate rows: 479 PASS after one re-run of failures
  (`--check-filter` on the four pivots: 4/4 PASS, an impossible word answers 0).
* `python3 tools/batch_exclusions.py --bin ./bin/japanosint --check`: 10 collisions, all WFS
  layers main's batch 90 registered in the meantime; dropped as `DUPLICATE`. 0 on the kept set.
* `audit_batch_pagination.py`, `audit_batch_reachable.py` on the 473 kept rows: 0 and 0.
* `audit_batch_emit.py` under `JO_PAGE_MAX=3`: 483 OK of 510 (the 27 others are the probe's failures).
* `audit_registry_emit.py` (stored) on the 473: 472 OK, 1 COLLISION read and kept: Ghana's
  catalogue lists study id 43 twice (found 73, total 72), so 72 distinct are stored.
  631,966 records emitted, 631,965 stored, at three pages a row.

## What did not ship

* 15 layers of the Mauritius government geoportal: measured working on 2026-12-11, its
  `/geoserver/ows` answers 404 since 2026-12-19.
* 10 layers of Digital Earth Africa's GeoServer: HTTP 503 on 2026-12-19 and 2026-12-31.
  Both servers passed every gate on 2026-12-11; nothing was decided about them beyond
  "not shipped while the publisher does not answer" — they are candidates for a later batch.
* 1 Tanzania layer answers HTTP 400; 1 feed (PPDA Uganda) HTTP 500.
* 131 ArcGIS layers measured usable but over the per-root cap (`OVER_ROOT_CAP`): a pool.
* The directories of City of Cape Town, Johannesburg, Ekurhuleni and Durban were walked
  (about 3,200 layers listed) and not probed: a pool for a later batch.

## Not reachable from here

AfricanLII-family sites (peachjam): their search API returns result HTML inside a JSON
envelope (`results_html`), which no engine mode reads, and their listing pages answer 403
to this container; an engine mode for HTML-in-JSON would open about fifteen national court
corpora. `ocds-api.etenders.gov.za`, `nocopo.bpp.gov.ng`, `data.gov.tn`, `data.vulekamali.gov.za`,
`csggis.drdlr.gov.za` and most national `geoportal.*`/`geonode.*` hosts in the roots list are
refused by the egress proxy.
