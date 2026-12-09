# Entity fusion audit, 2026-12-09

Owner request (translated): "for entity layers with several sources (aircraft, ports, …), as a
safety rule, when the same entity is returned several times, merge it." Plus: the OSIRIS camera
regions that were attached to existing hpengine camera sources must appear on the `cameras` layer.

This file records what was measured, the rules that were chosen, and what each rule does to each
layer. The rules live in `native/core/fusion_keys.def` (read its header); the code in
`native/core/entity_fusion.{h,c}` (pure grouping and merging) and `native/core/dataapi.c`
(the cached, paged view behind `/api/layers/:id/geojson` and `/api/data/<layer>`).

## How it was measured

- **Real database, read-only.** `C:\Users\rayan\source\repos\JapanOSINT\data\japanmap.db`
  (232.6 GB + 0.77 GB WAL), opened with `node:sqlite` `readOnly: true` (the WAL is honoured).
  Nothing was written to it.
- **Layer membership** is the engine's own resolver (`layertab_layer_for_source`, dumped from the
  built binary for all 232,267 registered sources), after the camera bridge below.
- **Row counts** are `COUNT(*) WHERE source_id = ? AND lat IS NOT NULL` per member, i.e. exactly
  the rows a layer serves.
- **Duplicates are measured by the engine itself.** The geocoded rows of every entity layer that
  has rows in the real DB (565,962 rows; `flightradar-jp` with its properties trimmed to
  `flight_id, registration, callsign, aircraft`, which is all the rule reads) were copied into a
  scratch database under WSL, and each layer was served through `dataapi_layer_fc_ex()` — the
  production path — fused and unfused. The figures below are its `_meta.fusion`. The scratch copy
  and the export were deleted afterwards.
- **The Americas cameras** (`cam-world-*`) were merged into the integration branch the same day and
  have never run against the real DB, so their known duplicates (Idaho, WSDOT, Durham) were
  measured on a live run instead: `cam-world-wsdot`, `-durham`, `-ibi511`, `-arcgis`,
  `-cars-graphql`, `-iteris-atis`, `-cars511x`, `-ohgo`, `JO29A_CAM_511IDAHO_MAPICONS` and
  `CAM_OHGO_OHIO` run once each (`--run`) into a scratch DB, then served the same way.

"Duplicate rate" below = rows folded / stored rows = (rows − features) / rows.

## Entities vs events

Only layers whose records are ENTITIES with a stable identity get a rule. Event and measurement
layers (earthquakes, alerts, GDELT, news, crime reports, weather/air/radiation observations,
fireballs, traffic incidents …) have none and are served exactly as stored: two reports of one
quake are two reports. A layer is fused only when its `data_type` (layers.def) has a FUSE row.

## Per layer: identity keys, measured duplicates, sources

### Real database

| Layer (data_type) | Identity keys declared | Stored rows | Features after | Rows folded (rate) | Sources involved in merges |
|---|---|---:|---:|---:|---|
| `unified-flights` (aircraft-position, moving) | icao24 (hex6: icao24, hex, …), registration, FR24 flight_id (per source), airport ICAO4 / IATA3 | 486,498 | 17,426 | 469,072 (96.4 %) | 2,102 aircraft in flight-adsb + flightradar-jp + unified-flights; 1,947 in flight-adsb + unified-flights; 1,882 flightradar-jp only (its own history); 10 flightradar-jp + unified-flights; 8 flight-adsb + flightradar-jp |
| `cameras` (camera-feed) | camera_uid (per source), IBI 511 host+id, still/stream/page URL across sources, name ≤ 30 m | 7,993 | 7,990 | 3 (0.04 %) | cam-curated-jp + cam-webcamendirect_list (same page URL, Fukushima Daiichi reactors 1 and 4, Tokyo) |
| `unified-subways` (rail-transit) | station_id / osm_id (namespaced), Wikidata QID, name ≤ 150 m | 4,329 | 1,773 | 2,556 (59.0 %) | osm-transport-subways + its unified-subways re-emit (705 on the id alone, 974 on id and name+place) |
| `satellite-orbits` (satellite-orbit, moving) | NORAD id, COSPAR id | 218 | 216 | 2 (0.9 %) | satellite-tracking stores NORAD 62391 (LASARSAT) three times |
| `bike-share-stations` | station_id (per source) | 15,950 | 15,946 | 4 (0.03 %) | jpx-odpt-hello-station lists 4 station ids twice under different uids |
| `unified-ais-ships` (vessel-position, moving) | MMSI, IMO (check digit), OSM id | 29,021 | 29,021 | 0 | no AIS vessel rows in this DB (the layer holds buoys, ports, OSM harbours) |
| `unified-port-infra` (port-facility) | UN/LOCODE, WPI no., OSM id, QID, name ≤ 1 km | 1,522 | 1,522 | 0 | one source only (osm-transport-ports) |
| `webcams` (webcam-feed) | as cameras | 1,470 | 1,470 | 0 | one source with rows; the opendatahub DSS/FERATEL pairs share a name but are ONE source, so they are not merged |
| `satellite-ground-stations` | gs_id/station_id (per source), QID, name ≤ 1 km | 4,395 | 4,395 | 0 | satnogs only |
| `police-facilities` (facility-location) | facility_id (namespaced), name ≤ 50 m | 12,588 | 12,588 | 0 | koban-map only |
| `offshore-platforms` | platform id (per source) | 1,617 | 1,617 | 0 | one source |
| `geomagnetic-observatories` | IAGA code, name ≤ 1 km | 361 | 361 | 0 | one source |

The 96 % on `unified-flights` is mostly flightradar-jp's position history (462,537 rows for a few
thousand aircraft): each aircraft is now one feature drawn at its freshest fix, with every stored
fix kept in `members`. The re-emit duplicate the owner named is the 4,049 aircraft that flight-adsb
and unified-flights both served (2,102 + 1,947): each drew twice before.

### Live run of the Americas cameras (scratch DB, 2026-12-09)

| Layer | Stored rows | Features after | Rows folded | Merges |
|---|---:|---:|---:|---|
| `cameras` | 33,664 | 32,614 | 1,050 (3.1 %) | 457 cam-world-ibi511 (Idaho tenant) + JO29A_CAM_511IDAHO_MAPICONS on host+id; 225 cam-world-wsdot + cam-world-arcgis (Seattle) on the WSDOT still URL; 368 cam-world-durham + cam-world-ibi511 (NC tenant): 21 on URL, 342 on URL and name+place, 5 on name+place |

Idaho: the map-icon row carries only `itemId` and a point; 457 of 457 carry the id of an ibi511
camera at the same point (checked before the key was declared). The two ibi511 Idaho-tenant
cameras run by WSDOT (`agency: WSDOT`) are NOT merged with cam-world-wsdot: their still is served
through 511.idaho.gov and their names differ, so no declared key links them — they stay two.

### Layers with a rule and no rows in the measured DB

`unified-airports`, `nuclear-facilities`, `jp-power-grid`, `jp-power-utilities`, `world-places`,
`malware-c2`, `unified-trains`, `unified-buses`, `transit-vehicles`, `maritime-chokepoints`,
`jp-cam-discovery`: declared (keys in `fusion_keys.def`), not measured — no stored rows.
`world-aircraft` (adsb.fi/OpenSky) and `aisstream-world` are members of unified-flights /
unified-ais-ships and carry `hex`/`icao24` and `mmsi`; they had no rows in this DB.

## The rules

1. **Declared, never guessed.** Two records fuse only on a key their layer's data_type declares.
2. **Id classes** (`class:pattern:scope=prop,…`). Strict patterns: ICAO hex = 6 hex digits
   (`~` non-ICAO addresses refused), MMSI = 9 digits (placeholders refused), IMO = 7 digits with a
   valid check digit, ICAO airport = 4 alnum, IATA = 3 letters, UN/LOCODE = 5, QID, namespaced id
   (`OSM_…`; a bare number never crosses sources), IP. Scope `g` = globally unique; scope `s` = only
   inside one source (a station number "17"). A shared id merges unconditionally. A key may compose
   with `+` (`platform_host+upstream_id`) and name `@host:<prop>`.
3. **URL** (cameras): still/stream/page URLs and the image `core/camera_feed.c` resolves from any key
   shape; scheme, host case, trailing `/` and cache-buster parameters (`t, ts, _, rand, cb, v=<digits>`
   …) ignored. Across SOURCES only, and a URL one source uses for two rows is no identity
   (ibi511 rows sharing a still keep their own uid).
4. **Proximity + name** (static layers only): equal normalised names (case, spaces, ASCII
   punctuation dropped; under 3 bytes is no name) within the declared distance (cameras 30 m,
   facilities 50 m, bus stops 50 m, rail stations 150 m, ports/ground stations/plants 1 km,
   airports/nuclear plants 2 km). Different sources only; a name one source uses twice within the
   distance matches nothing; a point that is approximate (`geo_uncertain`, `geo_precision` coarser
   than exact) or GEOCODED from the record's own text (`geo_provenance: geocoded:*`, `llm*`) is not
   used — measured: two webcams called "Tokyo" sat at Nominatim's Tokyo point with
   `geo_precision: exact`, and the first version of the rule merged them. Moving entities never
   match on proximity.
5. **Chain guard.** A URL or name link that would put two records of one source into one group is
   refused (src1:A ~ src2:B ~ src1:C does not make A and C one).
6. **The merged feature** is one member's feature (moving: the freshest fix by
   `time_keys` → published_at → fetched_at; static: the first stored) plus `sources`,
   `fused_count`, `fusion_basis` (id | url | proximity+name, comma-joined), `fusion_keys`,
   `position_from {uid, source_id, at, rule}`, `conflicts {property: [{source_id, uid, value}]}`
   (each source's LATEST record compared key by key; a source's own history is not a conflict) and
   `members` (every member's uid, source_id, record_type, times, geometry and full properties).
   A record that matched nothing is served byte-for-byte as before.
7. **Storage untouched.** Fusion is a view. `?fuse=0` on `/api/layers/:id/geojson` serves the stored
   rows; `JO_FUSION=0` turns it off server-wide.

## Serving cost (measured, engine on the scratch DB, WSL ext4)

| Layer | Rows | Grouping build | First fused page | Cached page (10k) | Unfused page |
|---|---:|---:|---:|---:|---:|
| unified-flights | 486,498 | 1,632 ms | 2,486 ms (50k rows) | 183 ms | 632 ms |
| cameras (live) | 33,664 | 873 ms | 1,859 ms | 263 ms | 1,232 ms |
| cameras (real DB) | 7,993 | 48 ms | 124 ms | 64 ms | 759 ms |
| unified-ais-ships | 29,021 | 122 ms | 469 ms | 87 ms | 394 ms |
| bike-share-stations | 15,950 | 31 ms | 158 ms | 74 ms | 114 ms |

The grouping is the expensive part, so it is cached per layer (rowids and group bounds only, no
features): valid while the predicate's `COUNT(*)` and `MAX(rowid)` are unchanged and for at most
`JO_FUSION_TTL_SEC` (300 s). A live layer changes constantly, so within `JO_FUSION_GRACE_SEC` (60 s)
of a build the grouping is reused and rows stored since are served on their own after it, stated in
`_meta.fusion.stale` / `rows_since_build`. A page holds at most `limit` features AND `limit` rows (a
moving aircraft's history is a group of up to 348 rows). Paging (`next_offset`, `records_available`)
counts features; `records_raw` gives stored rows. On the real 232 GB database the build reads the
layer's rows from disk, so expect it slower than the ext4 figures above; not measured there (the
real DB was opened read-only by node, never by the engine).

## Camera bridge

`cameras` (layers.def) now has as members the hpengine camera-table rows whose upstream host is an
OSIRIS world-CCTV region (`regionTable.js` + `regions/<region>.js` hosts matched against the
`hp3b29a_webcams`, `hp3b31_survcam`, `hp3b68_webcams`, `hp3b73_cameras` URLs) and the bespoke
`511-alberta-cameras` / `511-ontario-cameras` — 102 sources moved (83 from infrastructure, 12 from
transport, 6 from law-enforcement, 1 from hazard). NSW Live Traffic "all feeds" matched a host but
mixes incidents and cameras, and stayed where it was. In the real DB the bridged sources hold 7,028
geocoded rows (511GA 4,331, TripCheck 1,174, Ottawa 432, York 394, 511AB 352, 511LA 336, Geneva 9).

The layer also serves the camera keyspace (`camera-discovery|…` rows, record_type `camera`)
whatever source wrote it, as `/api/data/cameras` always did; `/api/data/<layer>` for an entity layer
now goes through the same fused builder as `/api/layers/:id/geojson`, so the site and the app read
one collection with one cursor.

Rows are bridged as stored (a view, not a `camera_upsert` copy): writing them into the camera
keyspace would have stored every camera a second time and then needed fusion to undo it.

## Frozen frame URLs

`core/camera_store.c` merged a camera's properties "stored non-null wins". That is right for what
the camera IS (name, page url, operator, country, first_seen_at), wrong for what it SHOWS: many
operators publish the current frame at a time-stamped URL, so the stored frame froze at the
sighting that discovered it. Fixed at write time, where the value is lost (fusion cannot recover a
value that was never stored): `image_url`, `snapshot_url`, `still_url`, `stream_url`, `frame_url`,
`thumbnail_url`, `views`, `image_updated_at`, `frame_count` take the newest sighting's value when it
carries one, the stored one otherwise (test_camera_store). In the fusion view, the moving rule's
freshest-fix choice covers the top level; static entities keep every member's value in `members`.

## Left open

- Composite keys for the other bridged list/map-icon rows (511 NB/NS/YT/NL lists, the other
  `*_MAPICONS` deployments): Idaho was verified (457/457); the class covers any row with
  `endpoint` + `itemId`, but the others were not run live here.
- The ibi511 Idaho tenant's WSDOT cameras vs cam-world-wsdot: no shared key (different still host,
  different names); not merged.
- `/api/layers` record counts are per member source and do not include keyspace rows written by
  non-member sources, nor fusion; the map's "N of M" is from the fused `records_available`.
- Measuring the grouping build on the 232 GB database itself.
