# Batch 72 — WFS layers from 71 public GeoServers outside the INSPIRE set

456 sources, every one measured through the engine on 2026-12-01. Tables:
`collectors/pivot/table/hp3b72_wfs{latam,namerica,asiapac,africa,intl,europe}.c`;
manifests `docs/candidate-sources-batch72.<beat>.txt`; tool `tools/wfs_sweep.py`;
the endpoints that were asked, `docs/candidate-roots-batch72.wfs.tsv`.

Batch 63 swept 34 European national geoportals this way. This batch asks the
servers nobody had asked: city and regional GeoServers, Latin American
statistics and mapping agencies, East African regional centres, humanitarian
and UN servers, an Australian state warehouse, British Columbia's whole data
warehouse, and two university libraries that keep copies of government layers
their publishers have since withdrawn.

| beat | servers | rows | features declared | cycle |
| --- | --- | --- | --- | --- |
| `hp3b72_wfseurope` | 37 | 242 | 22,911,082 | 12 |
| `hp3b72_wfslatam` | 16 | 98 | 3,425,186 | 3 |
| `hp3b72_wfsintl` | 6 | 42 | 730,033 | 2 |
| `hp3b72_wfsnamerica` | 6 | 40 | 564,634 | 0 |
| `hp3b72_wfsasiapac` | 4 | 20 | 6,494,508 | 4 |
| `hp3b72_wfsafrica` | 2 | 14 | 24,421 | 0 |

At most seven layers a server, chosen by what the layer's own title names:
mining cadastres and oil-and-gas permits, schools, hospitals and police
stations, power lines and substations, ports, railways and bus stops,
addresses and cadastral parcels, protected areas, planning zones, radar sites.
172 point layers are placed on the map (`lon_key`/`lat_key` on the GeoJSON
coordinates, requested in EPSG:4326).

## Method

1. **Ask the server.** 178 candidate endpoints were sent one GetCapabilities.
   79 answered, listing **50,791 feature types** (IBGE Brazil 10,188, the
   Flanders subsoil database 4,335, NYU 2,173). 99 did not: 43 are refused by
   this container's egress, 14 answer 404, the rest time out, want a login or
   answer an exception. They are in the rejected TSV as `NO_CAPABILITIES`, as
   a record of where not to look again from here.
2. **Probe before writing a row.** For the 30 highest-ranked unread types on
   each server (2,054 in all) the tool reads five features as GeoJSON and then
   asks for features 3 and 4 by offset.
3. **Write only what was measured to work.** One row per type that serves
   JSON, carries a distinct feature `id`, and either pages or fits in one
   request.

## What the probe measured

| | types |
| --- | --- |
| serve GeoJSON with features | 1,925 |
| no JSON (exception, HTTP 500, login) | 123 |
| empty | 6 |
| offset pages as asked | 1,199 |
| offset pages only under `sortBy` | 227 |
| whole type is on the five-feature sample | 199 |
| offset refused or mis-served | 300 |

* **A request with no `startIndex` and one with `startIndex=0` are different
  pages on 278 of the 1,426 types that page.** The first is the store's
  natural order, the second the primary-key order. CLAUDE.md records this from
  one Hungarian cadastre layer, where it cost one parcel a run; here it is one
  type in five. The first version of the probe compared an unbound sample with
  a bound page and called 308 working types unpageable. Every row binds
  `startIndex=0` in its own URL.
* **GeoServer refuses an offset on a type with no primary key** (HTTP 400,
  "Cannot do natural order without a primary key"). Batch 63 met this in the
  engine, on 123 rows already registered. Here it is asked first: 227 types
  page under a `sortBy` on an integer property that was distinct and ascending
  on the sample (68 registered rows carry one), and 192 that exceed one
  request with no such property are rejected as `OFFSET_REFUSED`.
* **The probe can pass a server the engine cannot reach.** The tools' TLS
  context (`tools/jo_tls.py`) lowers the cipher security level so that it can
  see hosts the engine reaches; `geo.pacioos.hawaii.edu` is the opposite case.
  It offers a Diffie-Hellman key OpenSSL calls too small, the tool accepted
  it, and the engine refused the handshake twice. Its seven rows are out
  (`ENGINE_REFUSED`, `docs/engine-refused-batch72.tsv`); the engine's security
  level is not lowered for one server.

## Page size, and no bound on a run (changed 2026-12-02)

As first shipped, this batch bounded a page at 2.5 MB and a RUN at 50 MB, and
the engine cut each polygon ring at 256 vertices. Both are gone, on the
owner's instruction that nothing we receive is capped by size.

* **Geometry is stored whole.** `lib/hpengine.c` puts a record's GeoJSON
  geometry in the item's `geometry` column, as the VGEO collectors always
  have, and places the record at the geometry's representative point when the
  row declares no `lat_key`/`lon_key`. Measured on NatureScot's SSSI layer:
  the River Tweed site is one 2,889,230-byte MultiPolygon, stored whole, where
  it had been `geometry.coordinates.0.0.0.0 … .255.1`. `hptest` 65–65j.
* **No byte bound on a run.** A type that fits in 200 requests is read whole
  every run, whatever it weighs. 69 rows cycled under the 50 MB bound; **21**
  cycle now, every one because it holds more than 200,000 features (212 to
  14,313 requests at 1,000 a page). That is the tree's request-count
  convention, not a size limit.
* **A page is sized from the engine's own reading.** The five-feature sample
  over-estimated a layer's weight about tenfold (it put NatureScot at 20 a
  page; 1,000 of its features are 16 MB). All 179 rows whose page changed were
  re-run at 1,000 a page: 178 stored records, and the bytes each moved are in
  `docs/measured-page-bytes-batch72.tsv`. One reading set the remaining rule:
  1,000 fishing-effort polygons from EMODnet are a 578 MB response and cost
  7.5 GB of memory to hold as a parsed tree, about thirteen times the text.
  So a page is the largest of 1,000, 500, 200, 100, 50, 20, 10 or 5 features
  whose measured response stays near 32 MB. That bounds what one request
  holds in memory; every page is still read. 417 paged rows: 382 read 1,000 a
  page, 21 read 500, 7 read 200, 5 read 100, 2 read 50.
* **Re-measured at the page sizes that ship**: the 35 rows that read fewer
  than 1,000 a page were run again (34 stored, the 35th is the withdrawn type
  below), and the probe was re-run on all 456 rows on 2026-12-04: 454 PASS
  (`docs/probe-sources-batch72.tsv`). INPE's hydrography layer answered that
  probe with a 504 after 91 s and a direct read in 15 s the same minute; the
  engine had stored its two pages two days earlier, and the row stays.
  NatureScot's SSSI layer, unbraked: 15,877 of 15,877 in 17 requests, 118 MB,
  51 s, where it had needed four weekly runs.
* **One type was withdrawn between the two sweeps.** CWFIS's `public:nbac`
  (National Burned Area Composite) answered 50,831 features on 2026-12-01 and
  "Feature type public:nbac unknown" on 2026-12-02; the server's capabilities
  no longer list it. The row is kept and listed in `docs/down-sources.tsv`.

## Measured through the engine

Sweep in seven slices, one row per server per slice so that no server saw two
runs at once, braked at three pages (`docs/verified-sources-batch72.tsv`):

* **456 of 456 store records: 442,895 emitted, 442,746 stored.** 254 read
  their whole type inside the brake; 199 read exactly three full pages of a
  larger one, so pages two and three were served and parsed; one answered
  HTTP 408 on its first reading and stored 323 of 323 on its second.
* Two `COLLISION` verdicts, both the server's own repeats: a Helsinki layer
  returns each of its 147 features twice in one response, byte for byte, and
  a Rennes layer two of its 237. The distinct count is what is stored.
* A cycling row over two runs against one database: 40, then 40, 80 distinct,
  the stored position at `startIndex=80`. A British Columbia layer paging
  under `sortBy=OBJECTID`: 2,000 of 2,000 in two pages.
* Stored titles read back from each beat: `LA ISLA 4` (Córdoba mining
  cadastre), `DADDATO` (Eritrea settlements), `Forvie` (NatureScot), `Aek
  Phnum` (Cambodia economic census by district).

## Rejected

`docs/rejected-sources-batch72.tsv`, 1,697 lines: 856 measured and usable but
over a server's seven slots (`OVER_ROOT_CAP` — a pool for a later batch, not
failures), 274 under ten features, 192 `OFFSET_REFUSED`, 123 `NO_JSON`, 99
`NO_CAPABILITIES`, 97 a second edition of a layer the server publishes per
year, 30 `ENGINE_REFUSED`, 25 whose title is an accession code and not a word,
1 with no feature id.

## Naming and category

The publisher comes from the roots file, one label per endpoint, never from a
host several organisations share. A university library's server is named as
the library's: the layer may be a state agency's, and the title says so where
it does. The category is read off the words of the layer's own title (a mining
cadastre is infrastructure, a school layer education), and 209 rows whose
title names none of them are `geospatial`.
