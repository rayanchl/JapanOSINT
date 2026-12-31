# Batch 116 — OGC API Features collections and record sources, Western Europe

547 sources, every one probed and run through the engine on 2026-12-31
(`docs/verified-sources-batch116.tsv`, braked at three pages: 967,225 records
emitted, 967,553 rows stored including in-band notices). Manifests
`docs/candidate-sources-batch116.<beat>.txt` hold kept rows only; everything
else is in `docs/rejected-sources-batch116.tsv` with its stage and reason.
(Generated as batch 96 and renumbered; ids are `JO116_`.)

| beat | publisher | rows |
| --- | --- | --- |
| `ogcnl` | PDOK, the Dutch national geodata platform (api.pdok.nl) | 238 |
| `ogcnordic` | NGU, Geological Survey of Norway (geo.ngu.no) | 93 |
| `ogcnrw` | Geobasis NRW (ogc-api.nrw.de) | 91 |
| `ogces` | IDEE and IGN España (api-features.idee.es, api-features.ign.es) | 41 |
| `ogcpt` | Direção-Geral do Território (ogcapi.dgterritorio.gov.pt) | 37 |
| `ogcflanders` | Digitaal Vlaanderen (geo.api.vlaanderen.be) | 28 |
| `beparl` | Flemish Parliament open data API (ws.vlpar.be) | 8 |
| `nofoi` | eInnsyn, Norway's joint public records journal (api.einnsyn.no) | 6 |
| `chproc` | simap.ch, Swiss public procurement | 3 |
| `ukplan` | PlanIt, UK planning applications | 2 |

## Method (OGC API Features)

The tree read WFS and ArcGIS from this region and almost no OGC API Features.
Each API was asked for its own `/collections` (643 API roots, `docs/candidate-roots-batch116.ogcapi.tsv`: PDOK's index of
132, ogc-api.nrw.de's 49, api.hamburg.de's 414, NGU's 29, and single-root
servers; 8 answered no collection list), 2,671 collections in all, 2,668 of them feature collections. For each: five items as GeoJSON,
then the server's own `rel=next` link, kept only where page two is a distinct
set of feature ids. Kept collections were then read once at the page size
that ships (1,000 a page unless the measured response passes ~32 MB).

* Paging is the server's `rel=next` link (`next_path=links.rel=next.href`):
  PDOK pages by an opaque cursor and declares no total, ldproxy by offset with
  `numberMatched`. A collection whose total is unknown or needs more than 200
  requests cycles (`page_max=200;page_resume=1`); one that ends sooner stores
  no position.
* Not taken: PDOK datasets the tree already reads through service.pdok.nl WFS
  (BAG, kadastrale kaart, CBS gebiedsindelingen and wijken/buurten, NWB,
  Natura 2000) and IDEE's four registered collections (`ALREADY_READ`); one
  edition of a yearly series; collections under ten features; over a per-API
  cap (PDOK 6, NRW 8, NGU 5, Hamburg 1) — `OVER_ROOT_CAP` is a measured pool
  for a later batch, not failures.
* Two PDOK collections (waterschappen-hydrografie `damorweir`,
  `crossingline`) answered on 2026-12-19 and 404 on 2026-12-31: rejected,
  never registered.

## Record sources

* **eInnsyn**: full-text search pivot with correspondents and document
  descriptions expanded in the answer, four newest-first feeds (journal
  entries, case files, meeting folders, meeting items) and the register of
  publishing bodies. The API's `next` is a relative path, which the engine
  does not follow; `startingAfter=<last id>` alone was measured to return the
  same next page, so rows page with `next_path=items.$last.id` + `next_tmpl`.
* **simap.ch**: project search pivot and newest tenders/awards feeds, paged by
  the API's `lastItem` cursor, the project header read behind each hit.
* **Flemish Parliament**: members (with the member record behind each hit),
  former members, address list, committees (composition behind each hit),
  upcoming and past meetings, and a contact search pivot. Needs
  `Accept: application/json` (XML otherwise).
* **PlanIt**: planning application search pivot and a recent-changes feed.

All four pivots passed `probe_hp_batch.py --check-filter` (an impossible
entity returns nothing) and carry `accepts=` (person for the Flemish contact
search, text for the others).

## Not finished

api.hamburg.de (Hamburg Urban Data Platform, 414 APIs, 1,585 collections):
361 collections were probed and measured on 2026-12-19, and on 2026-12-31 the
host reset every TLS connection from this container (curl and the engine
alike), so none was run through the engine and none ships. They are listed
`UNMEASURED` in the rejected TSV; the remedy is to wait and re-run.
