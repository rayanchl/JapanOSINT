# Layer coverage audit — 2026-12-09

Branch `world/layers-country`. Two questions:

1. Is every registered source really in a collector, and is every catalogue
   or manifest row either registered or accounted for?
2. Do the records that carry a location (or could carry one) reach a map
   layer?

Per-source evidence is in `docs/layer-coverage-audit-2026-12-09.tsv`, one row
per source that has rows in the database.

## How it was measured

- **Database.** The live `data/japanmap.db` (231 GB, 46,589,265
  `intel_items` rows), opened READ-ONLY (`mode=ro`) while the server ran.
  Nothing was written to it.
  - `GROUP BY record_type, source_id` over the covering index took 769 s.
  - `GROUP BY source_id, record_type, geom_source WHERE lat IS NOT NULL` took
    2,624 s.
- **Registry.** The binary built from this branch:
  - `--list-sources`: 232,190 rows.
  - A scratch harness linked against the same objects printed
    `layertab_layer_for_source()` for every registered id. This is the real
    resolver, not a re-implementation.
- **Geocodability.** For the 600 sources with the most ungeocoded rows,
  3 rows each were read through `idx_intel_items_geom_pending`. Their
  flattened `properties` keys were classified as:
  - coordinate pair
  - other coordinates
  - address or place
  - IP
  - country only
  - no location field

  These 600 sources hold 29.6 M of the 43.8 M ungeocoded rows. The other
  24,656 sources (14.2 M rows) are marked `unsampled` in the TSV, not guessed.

## 1. Registry vs collectors vs manifests

| check | result |
|---|---|
| `make registry-floor` | ok: 232,190 >= 232,171, 0 duplicates, 0 dropped, 0 never-runs, 0 kind-mismatches |
| `make source-floor` | ok: 232,172 >= 232,171 |
| `make source-count` | 232,172 registered source_defs (1,175 direct + 230,997 macro-expanded) |
| `make collectors-def-check` | 956 collectors, 23 groups, 0 unassigned |
| manifest rows (`docs/candidate-sources-batch*.txt`, 276 files, 99,664 rows, read with `tools/manifest.py`) not in the registry | 2,778 |
| ... of which already accounted for in an existing evidence file | **2,778 (all)** |
| DB sources with rows but no registry entry | 2: `JO63_EUODS_AC6B49C87E` (2,006 rows), `CA_CORPORATIONS` (1 row) |

Where the 2,778 unregistered manifest rows are already accounted for:

| evidence file | rows |
|---|---|
| `manifest-drift-2026-12-07.tsv` (verdict `NOT_IN_C`) | 2,364 |
| `amp-decode-*` | 225 |
| `existing_ids.txt` | 88 |
| path-stale, re-read, refused-triage and dup-endpoint files | the rest |

So no manifest row claims a source that silently has no collector.

The two DB-only sources are retired ids. Their geocoded rows, if any, are
still served by the catch-all (`miscapi_list_layers`, step 3).

## 2. Geocoded rows → layers

| | rows |
|---|---|
| geocoded rows (`lat IS NOT NULL`) | 2,774,972 (6.0 %) from 460 sources |
| `geom_source` | native 2,774,899; geocoded 72; exif 1 |
| served by a curated or declared layer | 2,676,506 (45 layers) |
| served only by the generated catch-all (`rt-*`) | **98,466** (11 `rt-*` layers) |

The catch-all populations, and what this branch did about each. New rows are
at the end of `core/layers.def`. They are named for the data type and
modality, never for the publisher or country.

| catch-all layer | rows | source | fix |
|---|---|---|---|
| rt-business-licence | 72,437 | socrata-sf-business-registrations | `business-registrations` (point) |
| rt-transit | 15,950 | jpx-odpt-hello-station (HELLO CYCLING GBFS) | `bike-share-stations` (point) |
| rt-transit | 199 | eco-austin-traffic | `traffic-incidents` (point) |
| rt-satnogs-ground-station | 4,395 | satnogs-network-stations | `satellite-ground-stations` (point) |
| rt-health-prevalence-estimate | 2,000 | socrata-cdc-places | `health-estimates` (modality NULL: undecided) |
| rt-offshore-platform | 1,617 | emodnet-offshore-platforms | `offshore-platforms` (point) |
| rt-street-fire-extinguisher | 1,214 | JO30_GOV_SETAGAYA_EXTINGUISHER_SETAGAYA | `safety-equipment` (point) |
| rt-spaceweather | 361 | geo-bgs-geomag-observatories | `geomagnetic-observatories` (point) |
| rt-fireball-detection | 99 | jpl-fireballs | `fireball-events` (point) |
| rt-astronomy | 192 | sci-exoarchive-direct-imaging | left in catch-all (sky coordinates; not a ground position, needs a human read) |
| rt-satellite-subpoint / rt-dataset-record | 1 + 1 | iss-live-position, JO64_EUODS_ECDF1D0486 | left (space layers are another agent's scope; 1 row) |

After this branch, 98,272 of the 98,466 catch-all rows are served by a
curated layer. The 194 rows left are those in the last two table rows.

## 3. Rows that carry a location but have no coordinates

Classified from the 600-source sample (ungeocoded rows):

| class | sources | rows | what happened |
|---|---|---|---|
| WGS84 lat/lon sibling pair in `properties` | 57 | 2,928,118 | **fixed** for 56 hpengine sources (2,874,073 rows), see below; 1 non-hpengine collector (`eur-ods-odspub-osm-australia-food-service`) not fixed |
| other coordinates | 46 | 2,087,459 | not fixed: projected CRS (`point_x/point_y`, `Y_COORD`), statistical codes (`geo_id`, INSEE), WFS `geometry_name`, text ("36.6 N 139.9 E"). There is no reprojection path, and rule 1 rules out guessing a CRS. |
| address or place name | 130 | 5,789,585 | not fixed, see "What is not done" |
| IP only | 2 | 91,081 | not fixed: no passive IP→location path is wired to `intel_items` |
| country only | 9 | 465,170 | not fixed: a country centroid pin would need a `geo_precision: country` convention that does not exist yet |
| no location field | 356 | 18,276,935 | nothing to place |

### Fix: `hp_auto_geo` (`lib/hpengine.c`)

The rule applies to an hpengine row that declares **no** coordinate key
(`lat_key`, `lon_key`, `latlon_key` and `lonlat_key` all unset). Such a row
now takes the coordinates its record carries when all of these hold:

- one key ends `lat`, `latitude` or `y_latitude`;
- a key with the same prefix ends `lon`, `lng`, `long`, `longitude` or
  `x_longitude`;
- both values are wholly numeric;
- the values are in WGS84 range;
- the point is not (0,0).

The fields used are recorded in-band as `properties.geo_from_fields`.

Projected values, (0,0) and text are refused (hptest 26e/26f). Rows that
declare a coordinate key are untouched. These sources get their coordinates
on their next scheduled run: the C does not rewrite stored rows.

Examples of sources this places:

- Opendatasoft `geo_point_2d.lat/.lon`
- ArcGIS `attributes.Latitude/.Longitude`
- `coordonnees.lat/.lon`
- `mapping_address.latitude/.longitude` (Hawaii campaign contributions)

## 4. Country scope

`/api/layers` now carries `countries`, `global` and `countries_basis` on every
layer. The rule is stated in the header of `core/layers.def` and in
`core/layer_country.h`.

The per-row tally is computed by the `layer-country-tally` `_maint` pod into
`geo_country_tally`. **It was not run against the live database**: this
audit is read-only on production. It was exercised end to end on a scratch
database (`tests/unit/test_layer_country.c`).

On the first run against the live DB, expect one `GROUP BY` over the 2.77 M
geocoded rows. The 2,624 s measured above is the cost of a comparable scan.

## What is not done

- **Address or place geocoding (130 sources, 5.8 M rows).**
  - The only forward-geocoding path in the engine is
    `core/geoproxyapi`'s Nominatim → Photon → GSI cascade.
  - Today it is used only by `camera_geocode_pod`, at a polite budget of
    25 lookups per 5 minutes, with a Japan bounding box.
  - At that budget, 5.8 M rows would take about 2 years.
  - Wiring it in needs an owner decision on:
    - throughput and a local geocoder;
    - which address fields count;
    - how precision is recorded per row.
- **The 46 "other coordinates" sources.** They need a declared CRS per row,
  plus reprojection, to be placed honestly.
- **Live-DB country tally.** See section 4.
