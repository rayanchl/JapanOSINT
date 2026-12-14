# Local geocoder — 2026-12-09

Branch `world/local-geocoder`. Code: `native/core/localgeo.{c,h}`,
`native/core/localgeo_build.c`, `native/core/localgeo_db.h`,
`native/core/recgeo.{c,h}`, `native/core/crs.{c,h}`,
`native/collectors/pod/localgeo_pod.c`, the ingest hook in
`native/core/intel.c`, `/api/geocode` in `native/core/geoproxyapi.c`.
Tests: `native/tests/unit/test_localgeo.c`.

## Why

The coverage audit (`docs/layer-coverage-audit-2026-12-09.md`) counted
5.79 M stored rows across 130 sources that carry an address or place name and
no coordinate, plus 2.09 M with "other coordinates", 0.47 M with only a
country and 0.09 M with only an IP. The only forward geocoder was the online
Nominatim → Photon → GSI cascade at 25 lookups per 5 minutes (about two years
for that backlog), and the owner decided on a local geocoder.

## What existed before

- **iOS has no on-device geocoder.** `Search/GeocodeSearchModel.swift` and
  `Map/popups/Shared/CoordinateAddressView.swift` call the engine's
  `/api/geocode` and `/api/geocode/reverse` (`API.swift`). There is no
  `CLGeocoder` or `MKLocalSearch` anywhere in `ios/`, and no local dataset.
- **`core/geoproxyapi.c`**: the online cascade (Nominatim → Photon → GSI,
  Japan-only filters, 24 h in-process cache of 256 entries).
- **`collectors/pod/camera_geocode_pod.c`**: upgrades camera rows sitting on
  a prefecture or city centroid through that online cascade, 25 per 5 min. It
  writes `geo_precision: "exact"` for any provider hit, whatever the
  provider's own precision. This branch leaves it on the online cascade
  (`geoproxy_geocode_forward_online`) and does not change that labelling.
- **`world-geonames-places` + `core/worldplaces.c`**: GeoNames `cities5000`
  (about 68 k towns of 5,000+ people), countries and admin1, stored as
  intel rows and indexed in memory for nearest-town, place search and news
  geotagging. It is a different job: too coarse for addresses (no villages,
  no admin2, no postcodes, no alternate names), so the local geocoder
  fetches the full dump instead.
- **`hp_auto_geo`** (`lib/hpengine.c`): takes a `*lat`/`*lon` sibling pair
  a record carries. It does not read ArcGIS `geometry.x/.y` or GeoJSON.

## Datasets

All fetched by the `localgeo-datasets` `_maint` pod (every 7 days), kept
under `localgeo_dir()/src` (default `<dir of JO_DB>/localgeo/src`, gitignored
as part of `/data/`), and built into ONE SQLite file of their own,
`<dir of JO_DB>/localgeo/localgeo.db` (override `JO_LOCALGEO_DB`). Nothing
goes into git or into the main database.

| dataset | source | licence | download | rows kept |
|---|---|---|---|---|
| geonames | `download.geonames.org/export/dump/allCountries.zip` + `admin2Codes.txt`; countries and admin1 are read from the rows `world-geonames-places` already stores (it fetches `countryInfo.txt` / `admin1CodesASCII.txt`; not fetched twice) | CC BY 4.0 | 423 MB zip (1.79 GB text) + 2.4 MB | 5,779,502 places (classes P and A), 12,448,180 name keys, 331,076 admin names, 252 countries |
| geonames-postal | `export/zip/allCountries.zip` + `GB_full`, `NL_full`, `CA_full` | CC BY 4.0 | 20 + 15 + 3.6 + 6.4 MB | 5,012,150 postcodes |
| mlit-isj-b | MLIT 位置参照情報 大字・町丁目レベル 19.0b, 47 prefectures | PDL 1.0 (政府標準利用規約, CC BY 4.0 compatible); credit 「出典：位置参照情報ダウンロードサービス（国土交通省）」 | 3.2 MB | 191,106 町字 points |
| mlit-isj-a | MLIT 位置参照情報 街区レベル 24.0a, 47 prefectures | same | 128 MB | 17,895,301 街区 / 地番 representative points |

Measured 2026-12-09 in WSL: the pod downloads 605.6 MB in 106 requests and
builds the index in 85–92 s (1.0 GB peak RSS); the index is 4.11 GB; the
downloads 574 MB. The newest MLIT versions are found by probing upward from
24.0a / 19.0b (25.0a and 20.0b answered 404 on 2026-12-09);
`JO_LOCALGEO_ISJ_A` / `_B` pin a version.

**Not used, and why.**

- Digital Agency アドレス・ベース・レジストリ: the catalogue
  (`dataset.address-br.digital.go.jp`, an ArcGIS Hub) lists the files, but
  every file URL on `data.address-br.digital.go.jp` answered **403 from
  CloudFront** from this network on 2026-12-09. Its 住居表示 住居 level would
  give address precision in Japan; wire it in when it is reachable.
- OpenAddresses: the ungeocoded rows are overwhelmingly US parcel/licence
  data. Its US address points are tens of GB, and batch downloads now need an
  account token. Not fetched; postcode and city precision is what the US rows
  get today.

## Design

### 1. The point a record already carries (`recgeo`, `crs`)

Reading the audit's rows back showed that a large share are ArcGIS features
fetched with `returnGeometry=true&outSR=4326`: the point is in
`geometry.x/.y` (or `centroid.x/.y` with `returnCentroid=true`). Those need no
geocoder. `recgeo_point()` takes:

- ArcGIS REST `/query` URLs that declare `outSR=` (any spelling: `4326`,
  `{"wkid":102100}`), reading `geometry.x/.y`, else `centroid.x/.y`, else a
  one-point multipoint;
- GeoJSON `geometry.type: Point` only when the request declares `srsName=`
  (a WFS serves its native CRS when none is asked; an OGC URN for a
  geographic CRS is read latitude first).

`crs_to_wgs84()` converts the declared CRS: Japan plane rectangular zones
I–XIX (JGD2011 6669–6687, JGD2000 2443–2461; Krüger series), UTM
(WGS84/ETRS89/NAD83/JGD), Web Mercator (3857, 102100…), Lambert-93. Datums
that need a shift (OSGB36) and US State Plane are refused. Such rows are
stored with `geom_source = 'record-crs'` and `geo_from_fields`, `geo_crs`,
`geo_basis` in their properties; no `geo_precision` (it is the record's own
point).

**Lines and polygons (2026-12-11).** A record whose own geometry is a line
or polygon with no server centroid (ArcGIS `geometry.rings` / `geometry.paths`,
GeoJSON Polygon / MultiPolygon / LineString / MultiLineString), under the same
declared-CRS rules, is reduced by `recgeo_shape_point()` to one point computed
from that geometry, and `geo_precision` says which: `polygon-centroid` (the
area-weighted centroid of the largest ring, only when it lies inside the
shape), `polygon-label-point` (the midpoint of the widest interior span on the
horizontal through that centroid, holes respected; for a concave shape whose
centroid falls outside) or `line-midpoint` (half-way along the longest part by
length). Refused when hpengine stamped the record `_array_truncated` /
`_fields_dropped` (a partial ring gives a wrong point), when a vertex does not
convert, or when the shape spans more than 180° of longitude. Pinned in
`test_localgeo`.

**ArcGIS rows without `outSR` (2026-12-11).** The 146 literal ArcGIS `/query`
URLs in the tree that asked for geometry without `outSR`: 86 are `f=geojson`
(WGS84 by the format, read by the GeoJSON path), 60 `f=json`. Each `f=json`
URL was fetched with and without `&outSR=4326`; 30 answered with
`spatialReference.wkid = 4326` and coordinates in range (native SRs 2277 Texas
State Plane, 2157, 2932, 3057, 3857, 4203, 4269) and were converted. Not
converted: 13 failed to fetch (Tel Aviv `IView2` answers 571, SEGEMAR 500),
10 serve no geometry (tables), 6 carry an entity token (pivots, not probed
generically), 1 requires a token.

**US State Plane `point_x`/`point_y`.** Still refused: no source in the tree
declares the State Plane zone of those attributes. Of the rows whose layer
publishes `POINT_X`/`POINT_Y`, every one but one already asks `outSR=4326`, so
it is placed from its geometry; the one exception (`JO53_AGS_SERVICES_EU1_
BOLLARD`) asks `returnGeometry=false`. The Austin crime layer (native SR 2277,
Texas State Plane) is now asked for `outSR=4326`: the server converts it.

**Projection self-check on real data.** Every 街区 row of MLIT 24.0a carries
both its plane rectangular X/Y and its latitude/longitude, so the builder
inverts every row's X/Y and compares: of 17,895,301 rows, 15,575,569 agree
within 1 m (mean 0.072 m, max 0.988 m). 2,319,607 rows publish the easting
WITHOUT its minus sign (latitude exact, longitude mirrored about the zone
meridian — a source-data quirk, counted as such), 125 disagree otherwise.
The index stores the published latitude/longitude, never X/Y-derived points.
The counts are in the index's `meta` table.

### 2. The geocoder (`localgeo`)

**Fields.** `localgeo_query_from_props()` reads a record's flattened keys by
role (locality, postcode, admin1, admin2, country, INSEE code, address line),
on word boundaries (`VELOCITY` and `capacity` are not cities; `SITUSCITY`
is). Keys group by prefix: site groups (`situs`, `site`, `phy`, `location`…)
are merged and preferred; owner, taxpayer and deed groups are never used;
mailing groups only for records that are organisations, never for a GIS
feature or parcel. In a GIS record that names an owner, unprefixed
CITY/ZIP fields are refused as the owner's address (`owner_address`):
measured on the sample below, those fields placed parcels hundreds of km from
their own geometry.

**Country evidence**, in order: a country field; the request host's
country-code TLD (`.gov`/`.mil`/`.us` → US; generic-use ccTLDs such as `.io`,
`.co`, `.tv` ignored); a country tag on the row (`usa`, `de`, `japan`; two
letter English words and names shared with US states never count). A US
state government host (`data.ct.gov`, `data.oregon.gov`, `*.state.or.us`)
also names the state when the row does not. With no country, a postcode and a
locality that agree in exactly one country establish it; anything else is
`no_country`.

**Strict answers for rows.** A name matching places more than 25 km apart
is `ambiguous`; a postcode and a locality more than 50 km apart are a
`conflict`; a postcode that fails the country's own pattern (GeoNames
`postal_code_regex`) is ignored. A country is never a point for a row.

**Japanese addresses.** `lg_norm_jp()`: 全角 → ASCII, spaces removed,
ヶ/ヵ/が → ケ, ノ → の, 大字 dropped, kanji numerals before 丁目/番/号/地割
→ arabic, 番地/番/号/の between numbers → `-`. Then prefecture (47 names) →
municipality (longest prefix; 郡 optional; unique nationally when the
prefecture is missing) → 町字 (longest prefix, or `永田町` + `1-` →
`永田町1丁目`) → 小字 → 街区/地番 number.

**Precision** says what the POINT stands for:

| precision | point | dataset |
|---|---|---|
| address | a single address point | (none yet; ABR 住居 or OpenAddresses would give it) |
| block | 街区 / 地番 representative point | mlit-isj-a |
| town | 町字 / 大字・丁目 point | mlit-isj-b |
| city | populated place or municipality (GeoNames P, ADM3–5) | geonames |
| postcode | postal-code point | geonames-postal |
| admin | county / district / prefecture point (GeoNames ADM1–2) | geonames |
| country | a country (search box only) | geonames |

A geocoded row gets `geom_source = 'localgeo'` and, in its properties,
`geo_precision`, `geo_from_fields`, `geo_provenance` (`localgeo:<dataset>`),
`geo_dataset`, `geo_matched` and `geo_country_basis`.

### 3. Pipeline

- **On ingest** (`core/intel.c`, `pend_make`): a record with no coordinate and
  no geometry is placed before it is written — record-carried point first,
  then the geocoder. A coordinate the source gives is never touched; a geocode
  never displaces an EXIF position on re-emit. `JO_LOCALGEO_INGEST=0` turns it
  off; no index file = no-op.
- **Backfill** (`localgeo-backfill`, every 10 min): the sources with pending
  rows (`idx_intel_items_geom_pending`) are listed once per index build into
  `localgeo_backfill`; each is walked by rowid cursor in chunks of 500, one
  transaction per chunk, `JO_LOCALGEO_BACKFILL_BATCH` rows per run (default
  50,000). The UPDATE is guarded `WHERE lat IS NULL AND lon IS NULL AND
  geom_source IS NULL`, and every placed row is re-mirrored into the search
  index (`intel_fts_remirror`). `detail` records why the rest was not placed
  and at what precision the placed rows landed. A new index restarts all
  cursors.
- **Per-source address check.** Before a source is walked, up to 3,000 of
  its pending rows that carry BOTH their own point and address fields are
  placed both ways; if more than 5% of at least 20 pairs land over 50 km
  apart, the source's address fields do not describe where its records are and
  it is refused for geocoding (backfill and ingest); its own points are still
  placed. Evidence in `detail.address_check`.
- **Country-only rows are not placed.** A country is not a point, and rule 1
  rules out an invented centroid. They stay unplaced and untagged; the
  existing country tally (`geo_country_tally`) counts geocoded rows only, and
  a per-country count of these rows is a reporting question, not a map pin.
- **IP-only rows**: out of scope (no passive IP→location dataset is wired
  for intel_items; `c2_ipgeo_pod` serves C2 rows only).

### 4. `/api/geocode`

Local index first (`localgeo_search`: Japanese addresses, "City, Region",
"Lyon France", postcodes, one-line addresses), then the online cascade. The
response names the provider (`local:geonames`, `local:mlit-isj-a`,
`nominatim`…); local hits carry `precision`, `dataset`, `country`; when the
local index did not answer, the online body says so in `local`
(`no_match` / `no_index`). `JO_GEOCODE_LOCAL=0` skips the local step. The site
search bar shows the precision and zooms to it; the iOS `GeocodeHit` decodes
`precision` and `dataset` (Swift not compiled here).

## Measured results (sample, 2026-12-09)

**Sample.** For each of the 187 sources the audit classed address-or-place
(130), other-coordinates (46), country-only (9) or IP (2), 200 ungeocoded rows
(fewer when the source has fewer) were read from the live `japanmap.db`
READ-ONLY (`node:sqlite`, `readOnly`, `query_only`), from an offset inside
each source's pending rows: 37,400 rows. They were loaded into a scratch DB in
WSL and the real `localgeo-backfill` pod was run on it. Nothing was written
to the live DB. The scratch DBs were deleted afterwards.

**Throughput.** 37,400 rows in 6.3 s wall (6,233 rows/s) for the pod,
including the UPDATEs and the search-index re-mirror of the 21,785 placed
rows; the placement step alone ran at 11,600 rows/s. At the pod's rate the
5.79 M address rows are about 16 minutes of work and all 43.8 M pending rows
about 2 hours (the live DB is busier and larger: expect slower).

| audit class (sample rows) | record-crs | geocoded admin | city | postcode | not placed |
|---|---|---|---|---|---|
| address-or-place (26,000) | 11,414 (43.9%) | 1,937 (7.5%) | 1,537 (5.9%) | 3,395 (13.1%) | 7,717 (29.7%) |
| other coordinates (9,200) | 2,600 (28.3%) | 200 (2.2%) | 307 (3.3%) | 395 (4.3%) | 5,698 (61.9%) |
| country only (1,800) | 0 | 0 | 0 | 0 | 1,800 (by design) |
| IP only (400) | 0 | 0 | 0 | 0 | 400 (out of scope) |

The only Japanese rows in the sample (`JO46_AGS_SERVICES8_CALS_CONSTRUCTION`)
carry their own point, so town/block precision does not appear in this table;
it appears in the validation below and in the unit test.

Why the rest was not placed (sum over the sample): no usable field 13,020
(country-only, IP, statistical codes, and audit "address" keys that are not
addresses: `DomainAddress`, `IsPreferred`, `ha_awards`, `VELOCITY`); no match
1,538; ambiguous 622; owner's address in a GIS record 400; postcode/locality
conflict 34; source refused by the address check 1 (2 sources:
`JO61_USGIS_924D930B2B`, 38 of 183 pairs over 50 km; `JO58_AGS_US_LQ_IRIS_V3_NS_21_019403`,
11 of 200).

Scaled per source by its live ungeocoded count (`sample share x rows`, an
estimate from 200 rows per source): about 3.47 M rows placed by their own
declared-CRS geometry and 1.64 M geocoded; 4.31 M of the 5.79 M
address-or-place rows.

**Accuracy, measured against ground truth.** 4,423 sampled rows carry both
their own point (record-crs) and geocodable address fields. Geocoding them
with their geometry removed, the distance to the record's own point:

| precision | n | p50 | p90 | p99 | > 50 km |
|---|---|---|---|---|---|
| town (MLIT 町字) | 74 | 1.0 km | 4.5 km | 18.6 km | 0 |
| postcode | 3,209 | 2.1 km | 8.1 km | 90 km | 34 (1.1%) |
| city | 527 | 4.0 km | 12.1 km | 253 km | 6 (1.1%) |
| admin (county) | 613 | 17.2 km | 39.7 km | 86 km | 12 (2.0%) |

The >50 km tail comes almost entirely from `JO61_USGIS_924D930B2B`, whose
City/Zip are not the features' location; the per-source address check
refuses that source, so in the pipeline those rows keep their own points and
its address-only rows are not geocoded.

## Running it on the live database

```sh
# 0. world-geonames-places must have run once (it owns countryInfo/admin1)
# 1. build the index once (downloads ~606 MB; ~3 min; writes only
#    <dir of JO_DB>/localgeo/)
JO_DB=/path/to/japanmap.db ./bin/japanosint --run localgeo-datasets
# 2. the backfill then runs on its own every 10 minutes under --serve/--sched,
#    50,000 rows per run; for a one-off pass with a bigger budget:
JO_DB=/path/to/japanmap.db JO_LOCALGEO_BACKFILL_BATCH=2000000 \
  ./bin/japanosint --run localgeo-backfill
# progress and reasons:
sqlite3 japanmap.db "SELECT source_id, scanned, placed_crs, placed_geocoded,
  detail FROM localgeo_backfill ORDER BY placed_crs+placed_geocoded DESC LIMIT 50"
```

The first backfill run lists the sources with a `SELECT DISTINCT source_id`
over the pending-geometry index (43.8 M rows on the live DB). Restrict it with
`JO_LOCALGEO_BACKFILL_SOURCES=a,b,c` to start with the audit's sources.
