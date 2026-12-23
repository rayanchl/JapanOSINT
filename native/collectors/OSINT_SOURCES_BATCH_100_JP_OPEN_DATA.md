# Batch 100: Japanese open catalogues, public-safety microdata and traffic census (2026-12-23)

117 rows across three hpengine tables, each probed live and run through the
engine:

| Beat | Table | Rows | Category focus |
|---|---|---|---|
| Open catalogues | `hp3b100_jpgeo.c` | 14 | transport, geospatial, population, satellites, statistics, radar |
| Public-safety & market statistics | `hp3b100_jpstats.c` | 11 | coast-guard accidents, NPA traffic, JPX historical |
| MLIT road traffic census | `hp3b100_jpmlit.c` | 92 | 2021 national road & street traffic census |

## What the rows are

**`jpgeo` (14 rows)**
- ODPT keyless public API (`api-public.odpt.org/api/v4/`): Toei `odpt:Station`
  (149), `odpt:BusstopPole` (3,692), `odpt:BusroutePattern` (782), `odpt:Operator`
  (1). The exact `TrainInformation`, `Railway` and `Calendar` rows were dropped
  at merge because upstream batch 95 already registers those endpoints. The
  keyed `api.odpt.org` rows already registered stay separate; these are the
  keyless Toei dataset.
- WorldPop country data API `/rest/data/pop/wpgp?iso3=JPN` (21 datasets,
  2000–2020).
- NASA CMR STAC provider collections: `JAXA` (1,024 collections) and `CDDIS`
  (213), cursor-paged by `links.rel=next.href`.
- e-Stat dashboard catalogue-wide indicator metadata
  (`getIndicatorInfo?Lang=JP`, 5,828 indicators).
- MLIT XRAIN radar master area tables `xrd/1.json` (70), `xrd/2.json` (127),
  `xrd/3.json` (395) and `rdtime.json` timestamp (1).
- GSI key-free coordinate lookups (`{qlat}/{qlon}` pivots): elevation
  (`getelevation.php`, e.g. 3.5 m at Tokyo Station) and reverse geocoder
  (`LonLatToAddress`).

**`jpstats` (11 rows)**
- Japan Coast Guard accident microdata CSVs (Shift_JIS, `occurrence_rows=1`
  because every column is categorical): vessel accidents 2022–2024 (3 files)
  and personal accidents 2022–2025 (4 files); the existing
  `JO28_JCG_VESSEL_ACCIDENT_CSV` already covers 2025 vessel. Live files are on
  `www6.kaiho.mlit.go.jp/info/keihatsu/`, linked from the JCG accident page;
  the `www.kaiho.mlit.go.jp/doc/hakkou/toukei/` path in older notes 404s.
- JPX historical trading workbooks, every sheet: `historical-genbutsu.xlsx`
  (582 records) and `historical-toushin.xlsx` (414).
- NPA traffic accident open data 2025: `kosokuhyo_2025.csv` (5,961 records)
  and `hojuhyo_2025.csv` (57,827); the 61 MB `honhyo_2025.csv` was left out.

**`jpmlit` (92 rows)**
- MLIT 2021 national road & street traffic census (令和3年度):
  - 45 `kasyoNN.csv` prefecture tables (existing JO40 rows cover 01 Hokkaido
    and 23 Aichi; 89,850 records; `id_keys=交通調査基本区間番号`).
  - 47 `zkntrfNN.csv` hourly traffic volume tables (172,174 records;
    `id_keys=都道府県指定市コード+交通量調査単位区間番号+上り・下りの別+車種区分`).
- `syuukei01-05.csv` were omitted: Excel merged-cell layouts leave the
  prefecture/road columns blank on most rows, so no honest stable identity
  exists without a forward-fill/index feature in hpengine.

## Gates

- `probe_hp_batch.py` (engine request conditions): **117/117 PASS**.
- `audit_batch_emit.py --bin ./bin/japanosint --jobs 6`: **117 OK**, 502,254
  records emitted, 0 drops.
- `audit_registry_emit.py --match '^JO100_' --entities ...`: **117 OK**,
  `emitted=stored=db_rows=502,254`, **0 UID collisions**.
- Per row: `docs/verified-sources-batch100.tsv`; manifests:
  `docs/candidate-sources-batch100.{jpgeo,jpstats,jpmlit}.txt`.

## What the pasted 2026-12-23 source list contained

The list was audited against the live registry (257,156 sources then) and live
probes.

- **Already covered** (existing rows/collectors): JMA earthquake list/tsunami/
  tide/AMEDAS tables/forecast XML/volcano register/Himawari metadata; JMA and
  MLIT river announcements/cameras; SORAMAME station collectors; NIED F-net
  moment tensors and J-SHIS PSHM GeoJSON; PLATEAU via `geospatial.jp` CKAN;
  GSI address search/landform/tiles; MLIT KSJ root; JAXA Earth STAC/ALOS/CMR
  fallbacks; PLATEAU/Aizuwakamatsu/Kakogawa/Tokyo/Yokohama/Sapporo/Kobe CKAN;
  Nagoya and Fukuoka via BODIK organisations; e-Stat dashboard indicators and
  e-Gov CKAN; RESAS/JSTAT MAP/Tellus/Houjin/EDINET/ACLED/GFW gated rows;
  Copernicus CDSE STAC/OData; OpenSky/adsb.fi/adsb.lol; ODPT keyed APIs,
  GTFS-JP/RT; JARTIC Open Traffic WFS + notices; JPX existing datasets;
  Yahoo/NHK/Hatena/Niconico/Google Trends/5ch (blocked, disclosed).
- **Not eligible** (paid, request-only, classified, PDF-only, dead or no
  machine-readable data): NESID/IHIS live API (no public API), KDB, JMDC, MDV,
  RWD, FDMA ambulance (PDF-only), ITARDA microdata, MOJ/ISA e-Stat items needing
  appId/latest-edition resolvers, JAFIC raw STR, J-PlatPat (maintenance/no
  public API), raw JCG AIS, MSDF/JASDF tracking, MOD satellite constellation,
  MarineTraffic/VesselFinder keys, ETC 2.0, docomo MSS/Agoop/Zenrin DataCom/
  LocationMind/NAVITIME, TEPCO smart meters, X API, SmartNews, LINE, commercial
  SAR, pollen (discontinued), soil contamination HTML-only, AW3D30/P-Tree
  maintenance, GADM direct (FAO WFS already covers GADM).
- **Still requiring a bespoke/latest-edition collector or a human-labelled
  threshold set**: IDWR weekly CSVs (year/week resolver), MHLW NDB Open Data
  rounds (hundreds of edition-specific xlsx/zip), e-Stat Medical Facility/ISA/
  corrections download pages, JMA hourly tide HTML tables, NIED K-NET CSRF
  station API, Hi-net AQUA monthly HTML table, MLIT www1 water-quality POST/
  CSRF downloads, NIES GIO/tenbou file catalogues, MOE envraddb monthly CSV
  API (prefecture/month parameters).
