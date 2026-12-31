# Batch 112 — South Asia: Himalayan and government GIS layers, Parliament of India, NSE filings

712 sources, every one run through the engine on 2026-12-31 under `JO_PAGE_MAX=3`:
573,153 records emitted, 572,780 stored (`docs/verified-sources-batch112.tsv`).
Manifests `docs/candidate-sources-batch112.<beat>.txt`; roots asked,
`docs/candidate-roots-batch112.{arcgis,wfs}.tsv`; everything not shipped, with its stage
and reason, `docs/rejected-sources-batch112.tsv` (2,850 lines). First generated as batch
92 and renumbered when main took 89-95.

| beat | rows | what | emitted | stored |
| --- | --- | --- | --- | --- |
| `agsgov` | 357 | ArcGIS Online feature layers of 12 South Asian public bodies | 303,321 | 303,432 |
| `agshkh` | 270 | ICIMOD ArcGIS Server layers (Afghanistan, Bangladesh, Bhutan, Nepal, HKH) | 188,283 | 188,345 |
| `sansad` | 46 | Parliament of India public JSON API (sansad.in) | 61,813 | 61,378 |
| `nsefeeds` | 22 | National Stock Exchange of India corporate-filing RSS | 2,098 | 1,980 |
| `wfshkh` | 14 | ICIMOD GeoServer WFS (`tools/wfs_sweep.py`) | 17,028 | 17,033 |
| `saofficial` | 3 | Sri Lanka DCS microdata catalogue (feed + search pivot), TRAI feed | 610 | 612 |

(`stored` counts disclosure notices too, so it can exceed `emitted`.)

## Method

The method of batch 86, on ArcGIS: ask the root what it serves, probe each layer, write
only what measured to work.

1. **Find the roots.** 235 South Asian endpoints were asked from this container; most Indian
   state and central GIS hosts do not answer here (list below). ArcGIS Online was searched
   for feature services by 86 country, state and city words; the organisation id was read
   from each item's service URL and named from `/sharing/rest/portals/<id>` — never from
   the shared host `services*.arcgis.com`. The organisations in `docs/candidate-roots-batch112.arcgis.tsv` were enumerated;
   NGO, laboratory and university organisations were measured and held out (77 rows).
2. **Enumerate and probe.** Every service directory was read; for each layer: its
   metadata (type, objectIdField, pagination), `returnCountOnly`, and features 3-5 by
   `orderByFields=<OID> ASC&resultOffset=2`. 5,320 layers and service errors were listed; 1,463 are rasters.
3. **Probe as shipped.** Five features as GeoJSON in EPSG:4326 with geometry; the page is
   the largest of 1000/500/200/100/50/20/10 whose measured response stays under 16 MB
   and under the layer's maxRecordCount.
4. **Select.** At most eight layers a service (248 `OVER_SERVICE_CAP`, measured usable,
   a pool for later), a layer repeated in another service of the same root once
   (79 `SAME_LAYER_REPEATED`), no layer under five features, no test/copy/demo names.

Every row binds `resultOffset=0` and `orderByFields=<objectIdField> ASC`, keys on the
object id, and declares `page_max` three pages above the measured need; layers over 200
pages cycle with `page_resume`.

`agsgov` by organisation: Irrigation Department of Sri Lanka 118, DGHS Bangladesh 78,
Central Environmental Authority of Sri Lanka 56, Center for Geo-Information of Bhutan
49, Directorate of Urban Land Transport (Karnataka) 17, Groundwater Surveys and
Development Agency (Maharashtra) 10, Department of Archaeology (Sri Lanka) 8, Living
Atlas of India 6 (IMD live weather stations and port warnings among them), Maldives
environment ministry 5, Directorate of Mines & Minerals 5, Directorate of Environment &
Climate Change 4, Forest Department of Sri Lanka 1. Three organisations are named as
they name themselves and no state is guessed for them. 338 listed services answered an
error instead of their layers (`SERVICE_ERROR`; the reading of each is in the rejected TSV).

## Parliament of India

sansad.in is a Next.js site over a JSON API (`/api_ls`, `/api_rs`). The endpoint list was
read from the site's own JavaScript chunks, each public GET path was asked once, 100
distinct collections were measured (page 1 and 2, which field is distinct) and 59 were
written. Page-number API: the size is in the URL, `page_param=page`. Year-scoped lists use `{date:%Y}`; rows scoped to the sitting Lok Sabha
say so. Main merged its own sansad rows (batch 93) while this batch waited: 8 rows that
read the same collection are out as `DUPLICATE`; the 46 kept are other collections
(committee reports, meetings and press releases, government assurances of both houses,
bills, papers laid, Bulletin Part II, party representation, vacancies, Speaker's events
and speeches, secretariat documents).

Four rows are out on identity, measured over the whole collection: committee subjects
(8,290 read, 7,648 distinct), Rajya Sabha assurances, members' papers and PRIDE alumni
repeat records across pages and no field tells a server repeat from a drifting walk.
Rajya Sabha papers laid is one response of 39,253 records of which 38,801 are distinct
byte for byte; it is kept and the distinct count is what is stored.

## NSE feeds need one line in `core/host_agents.def`

`nsearchives.nseindia.com` refuses the engine's default agent. Bisected 2026-12-31:
an agent that carries the repository URL, and `curl/...`, are refused;
`JapanOSINT/1.0 (contact via repo issues)` (HA_CONTACT) is answered 200. The 22 rows were measured with a private build whose table adds
`HOST_AGENT("nsearchives.nseindia.com", HA_CONTACT)`; without that line they are
TRANSPORT_FAIL, and `tools/probe_hp_batch.py` (which reads the same table) fails them
too, so their probe column is empty. Ship the beat with the line or not at all.
The feeds carry no guid and several give every item the same link: `id_keys=$record`.
Eight feeds repeat items byte for byte (InsiderTrading 110 items, 56 distinct); the
engine stored exactly the distinct count each time (`note` column of the verified TSV).

## Not reachable from this container (2026-12-11 and 2026-12-31)

Connection refused or timed out: bhukosh.gsi.gov.in, kgis.ksrsac.in, portal.mrsac.org.in,
gsdl.org.in, webgis.nic.in, gis.indiawris.gov.in, arc.indiawris.gov.in, geoportal.mp.gov.in,
opengis.kerala.gov.in, erddap.incois.gov.in, tsunami.incois.gov.in, api.data.gov.in,
india-water.gov.in, egazette.gov.in, ncrb.gov.in, cpcb.nic.in, gem.gov.in,
censusindia.gov.in (answered on 12-11), geodash.gov.bd, bbs.gov.bd, cptu.gov.bd,
data.gov.lk, promise.lk, geo.gov.bt, nationalgeoportal.gov.np, seismonepal.gov.np,
ocds.ppmo.gov.np, mof.gov.np, opendata.kp.gov.pk, geo.urbanunit.gov.pk, na.gov.pk,
dps.psx.com.pk (answered on 12-11), eproc.punjab.gov.pk, nsia.gov.af, asdc.immap.org.
Answer but refuse: Bhuvan and NESDR GeoServers ("Service WFS is disabled"),
incois.gov.in and mosdac.gov.in GeoServers (403), sbp.org.pk, secp.gov.pk,
supremecourt.gov.pk (403), api.bseindia.com (403), nepalstock.com.np API (401),
livingatlas.esri.in (its own portal is unreachable from its server). The IMD nowcast
RSS answered on 12-11 and reset every connection on 12-31; it is in the rejected TSV,
unmeasured, to be asked again.
