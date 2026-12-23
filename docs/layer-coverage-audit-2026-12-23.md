# Layer coverage audit — 2026-12-23

Question: does every source whose records carry coordinates, or a place the
local geocoder can turn into coordinates, reach a curated map layer, and is
every registered source in a collector? Follows
`docs/layer-coverage-audit-2026-12-09.md`; per-source decisions are in
`docs/layer-coverage-audit-2026-12-23.tsv`.

## How it was measured

- **Registry**: `./bin/japanosint --layer-coverage` (new in this change): one row
  per registered source with the layer `layertab_layer_for_source()` gives it,
  the real resolver behind `/api/layers`, and what the row *declares* about
  coordinates: `lat_key`, `latlon`/`lonlat`, an ArcGIS `outSR=`, a WFS
  `srsName=`, or the VGEO engine. An empty `geo` means "not declared", not "no
  coordinates": a hand-written `run()` and `hp_auto_geo` are only visible in
  the database.
- **Database**: the local `data/japanmap.db` (4.9 GB, 1,143,359 `intel_items`
  rows from 1,016 sources), opened read-only (`mode=ro`) while the server ran:
  `GROUP BY source_id, record_type` with `SUM(lat IS NOT NULL)`. 173 sources
  hold 218,602 geocoded rows.
- **Classification**: every unlayered source was read, never guessed from its
  name or publisher. For rows with database records, up to 400 geocoded records
  each: properties, distinct coordinates, `geo_precision`/`geo_from_fields`. For
  rows without, the C row's own description (measured fields, `esriGeometry*`).

## 1. Collectors

`make collectors-def-check` on this tree: 1,046 collectors, 23 groups, 0
unassigned; no key defined twice. Every registered source is in a collector,
and every collector in a group.

## 2. Before

| | sources |
|---|---:|
| registered | 257,706 |
| resolving to a curated or declared layer | 81,181 |
| declaring coordinates | 27,432 |
| declaring coordinates, no layer | **4,418** |
| with geocoded rows in the database, no layer | 88 source/record_type groups, 114,520 rows |

The 4,418 were 4,322 registry category `safety` rows (ArcGIS `outSR=4326`
layers and world WFS types: no `cat:safety` row existed, unlike hazard,
infrastructure, environment …) and 96 in seven small categories. The database
groups were 74 open-data datasets (CKAN, Socrata, OpenDataSoft) placed by
`hp_auto_geo` or the local geocoder, plus 14 safety sources.

The themed collectors these rows sit in (`*_gis_safety_emergency`, …) were
assigned by name keywords (`tools/split_beats_by_theme.py`), so they were not
used as a data type.

## 3. What changed in `core/layers.def`

- **`public-safety`** (new, last row, `cat:safety`, modality NULL): the broad row
  the other categories already had. It mixes points and polygons, so NULL, as
  hazard and infrastructure do. Last, so every specific row above keeps its
  members.
- **`fire-station-map`** curated under its existing id. It was only the
  source's declared `.layer` (resolved at step 2), and `cat:safety` (step 1)
  would have taken it from the layer web and iOS draw.
- **`safety-equipment`**: `idp:JO30_GOV_SETAGAYA_EXTINGUISHER_` instead of the one
  id, so the five district rows the source was split into are all here.
- **70 sources added by `id:` to 23 existing layers** whose data type fits:
  commerce, construction, environment, geodata, demographics, health, labour,
  and others. No source was put in a layer whose declared modality contradicts
  its records (checked by script).
- **12 new layers** named for the data type:
  - health-facilities (7)
  - cultural-heritage (50)
  - points-of-interest (12)
  - sports-recreation-facilities (4)
  - public-facilities (3)
  - resource-extraction (4)
  - traffic-counts (2)
  - service-requests (2)
  - childcare-facilities (2)
  - footfall-counts (2)
  - mortality-cases (1)
  - space-weather (`cat:spaceweather`: all 50 members are space-weather
    products; one is geocoded today)

A broad `cat:` row was checked for culture, industry, agriculture,
statistics, defense and aviation-safety and refused: their geo members do not
share a data type (polling places, trees and incident areas are all filed under
culture).

## 4. After

| | sources |
|---|---:|
| resolving to a layer | 85,759 (+4,578; none moved away from a layer it had) |
| declaring coordinates, no layer | **1** |

That one is `JO32_ARC_SHIBUYA_GARBAGE`: city-wide daily tonnage with no place
field.

Nine database sources stay in the `rt-*` catch-all (`SKIP` in the TSV). Their
stored points are not locations: 1 to 4 distinct coordinates for hundreds of
records, all placed at a city or postcode centre. In one case
(`JO77_CKAN_E09D01D7D8`, Pittsburgh bridges) latitude and longitude are swapped
upstream, so the points land near -80° latitude.

## 4b. On the merge with main (faa6ddae: batch 95 and others)

Remeasured on the merged tree:
- 293,312 registered sources;
- 116,952 resolving to a layer;
- 31,087 declaring coordinates;
- 5 of those with no layer.

The 4 new ones are batch 95 data-fair search rows that declare `latlon`:
- Monuments historiques → `cultural-heritage`;
- RPG 2025 agricultural parcels → `geodata`;
- the RNA (Vienne) and associations reconnues d'utilité publique → a new
  `association-registrations` row (point; not business-registrations, which
  is companies).

After: 116,956 resolve to a layer, and 1 source declaring coordinates has none
(`JO32_ARC_SHIBUYA_GARBAGE`, above).

## 5. Open

- Five datasets carry real polygons or lines in their properties while the map
  gets one geocoded point: `JO63_EUODS_20E9730309`, `JO64_EUODS_26214C0198`,
  `JO65_EUODS_AC480D4DEB`, `JO71_SOCRATA_3B7BA146D1`, `JO74_SOCRATA_FFAE0F1FDF`.
  Reading their geometry would give the true modality.
- Many open-data points are geocoder centres, not exact sites. The TSV
  evidence column gives the distinct-coordinate count per source.
- The web client still lists 96 source ids as their own entries while the same
  source is a member of a curated server layer (e.g. `pharmacy-map` in
  `health`, `submarine-cables` in `telecom`), so turning both on draws those
  points twice. This predates the change; nothing was removed.
- The database here holds 1,016 sources. A source that has never run on this
  machine is judged only by what its row declares.
