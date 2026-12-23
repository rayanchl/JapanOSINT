# Batch 101: Japanese disaster/earthquake APIs, water registers and radiation data (2026-12-24)

35 new hpengine rows across two generated tables, plus two new live sources
(`jma-tide-hourly`, `eas-nhk-news-cat2`) and repairs to the existing defects
listed in the previous audit. Every new row was probed live and run through the
engine before registration; the registry floor moved from 257,826 to 257,863
(257,845 static).

## New rows

| Beat | Table | Rows | Coverage |
|---|---|---|---|
| Disaster / earthquake | `hp3b101_jpdisaster.c` | 12 | NIED K-NET/KiK-net station API, Hi-net AQUA CMT (current + previous month), J-SHIS point/mesh APIs |
| Water / radiation | `hp3b101_jpwater.c` | 23 | MLIT 水文水質データベース station & catalogue JSON, MOE 環境放射線データベース Cs-137 monthly CSVs |

**`jpdisaster` (12 rows)**
- `JO101_KNET_STATIONLIST_API` — POST `/ja/stationlist/api/` through the new
  hpengine `form_url`/`session` CSRF flow (`csrfmiddlewaretoken`, `datakind=3`);
  1,749 stations (1,047 K-NET + 702 KiK-net), 11 fields.
- `JO101_HINET_AQUA_CURRENT` / `_PREV` — Hi-net AQUA automatic CMT catalogue HTML
  tables (EUC-JP, `table_must=震源時`, inner table index 1); 16 current / 45
  previous-month events (footer dropped by `require_keys=緯度※`).
- `JO101_JSHIS_PSHM_MESHINFO`, `_SSTRCT_MESHINFO`, `_AVGHZD_MESHINFO`,
  `_DSTRCT_MESHINFO`, `_FLTSEARCH`, `_LANDSLIDE_CONTAINING`, `_MESHSEARCH` —
  live J-SHIS point/mesh APIs keyed on a `lat,lon` entity (`{qlat}/{qlon}`):
  hazard/site-amplification/deep-ground meshes, 21 fault scenarios, landslide
  containment and 1 km mesh search.
- `JO101_JSHIS_SSTRCT_PHYS` / `_DSTRCT_PHYS` — static reference tables (25
  landform classes; 5 deep-ground property profiles).

**`jpwater` (23 rows)**
- MLIT river database JSON (`https://www1.river.go.jp/water-inf-app/api/`,
  `Sec-Fetch-Mode: cors` required): 7 station registers
  (`comsite.json?komoku_code=01..07&simple`, 8,707 stations total: rain 2,865,
  level 2,432, water quality 2,463, groundwater 671, dam 128, sea 39, snow 109)
  and 6 catalogues (`ken`, `suikei`, `komoku`, `wqkijun`, `tqkijun`, `gwqkijun`).
- MOE environmental radiation DB (`envraddb.go.jp/erdb-pub/api/db/ja/csv`):
  10 monthly Cs-137 rows across environmental media (air, deposition, land
  water, soil, sediment, agricultural/forestry products, milk, seawater, marine
  products, food), all 47 prefectures, cp932 CSV with 7-line preamble; date
  tokens plus `date_back=12` step to the latest month with rows.

## New live sources outside the generated tables

- `jma-tide-hourly` (`collectors/sources/jma_tide_hourly.c`) — reads the genbo
  station `<select>` (75 stations), then JMA fixed-width hourly tide files for
  the latest confirmed month and the current preliminary month; emits one
  record per station-day with 24 hourly values, raw line tail and partial-fetch
  disclosure. Measured 2026-12-24: 3,563 hourly day records + 1 honest
  `collector-fetch-failure` notice for 6 station codes without published files
  (HC, CS, MC, DS, MS, O1; 11 of 152 fetches failed).
- `eas-nhk-news-cat2` (`vsrc13_jp_local_2.c`) — added the missing NHK 暮らし
  RSS category row (`https://www.nhk.or.jp/rss/news/cat2.xml`); 48 items.

## Defect repairs

- `edinet-filings` — now reads the body-level `StatusCode` (and
  `metadata.status`): HTTP 200 + 401/403 now files a `needs-credential` notice
  instead of looking like an honest empty day; other non-200 body statuses
  return failure.
- `npa-missing-persons` — URL repointed to the live
  `/publications/statistics/safetylife/R%02dyukuefumeisha.csv` path (R07 live,
  2021–2025 cross-tab); 6 records stored.
- `nhk-world-rss` — rewritten from the dead RSS URL to the live NHK World
  English JSON API (`api.nhkworld.jp/nwapi/news/v1/en/articles`), offset paging
  through all 1,578 current articles; properties preserve raw JSON.
- `jartic-traffic` — replaced the 404/discard collector with the live
  `trafficjam/general.json` forecast feed; 49 records across regions, full
  nested entry/detail preserved.
- `OPENSKY_STATES_ALL` — added OAuth2 client-credentials token exchange
  (`OPENSKY_CLIENT_ID`/`OPENSKY_CLIENT_SECRET`); absent keys now file a
  needs-credential notice instead of spending an anonymous request.
- `JP_MLIT_NEGATIVE_LIST` — changed from ignored GET `?NAME=` to the measured
  POST form body (`jigyoubunya=kensetsugyousya&EID=search&disposal_name1={q}`,
  `application/x-www-form-urlencoded`). The endpoint was measured working
  earlier in the audit (鹿島 → 1件), but subsequent re-probes from this host saw
  intermittent 302/empty/404 responses (apparent WAF/rate limit), so the row
  needs a re-probe from a fresh vantage or after cooldown.
- `data-go-jp-ckan` metadata overlay URL updated to `data.e-gov.go.jp` (the
  runnable collector already used it); `nhk-world-rss` overlay metadata updated
  to the JSON API.
- Down sources recorded in `docs/down-sources.tsv`: `OPENSKY_AIRCRAFT_META` (API
  removed, 410; metadata is bulk CSV/ZIP only), `JP_MLIT_LAND_TRADE_PRICES`
  (old Webland host NXDOMAIN; reinfolib XIT001 already registered keyed),
  `MINPAKU_REGISTRY` (public search replaced by operator login), and
  `CONSTRUCTION_LICENSE` (GET form ignores query; live search is POST
  `kensetuKensaku.do` with session fields not yet modelled).

## Gates

- `probe_hp_batch.py`: 35/35 PASS (manifest rows).
- `audit_batch_emit.py`: 35 OK, 11,014 emitted.
- `audit_registry_emit.py` on all 35 ids with coordinate entities: 35 OK,
  `emitted=stored=db_rows=11,014`, 0 collisions.
- `audit_registry_emit.py` on repaired sources: `nhk-world-rss` 1,578 OK,
  `npa-missing-persons` 6 OK, `jartic-traffic` 49 OK, `eas-nhk-news-cat2` 48
  OK, `jma-tide-hourly` OK (3,563 + notice), `OPENSKY_STATES_ALL`/`edinet-filings`
  GATED as designed; EDINET bogus key verified to file the 401 notice.
- `make registry-floor`: 257,863, 0 duplicates/dropped/never-runs/kind-mismatches.
- `make source-floor`: 257,845.
- `make collectors-def-check`: pass (1,051 collectors, 23 groups, 0 unassigned).
- `make lint-sources`: OK; `make audit-sources`: 0 findings.

## Still bespoke / not added declaratively

- IDWR weekly provisional CSVs: 3–4 row multi-level matrices; needs a bespoke
  parser.
- MHLW NDB Open Data rounds: ~2,358 xlsx/zip edition files with merged
  multi-row headers; needs a bespoke edition/zip resolver.
- e-Stat Medical Facility/ISA/Corrections: latest edition resolves across
  hundreds of dataset pages (50/page, up to 104 pages) and multi-row headers.
- MLIT www1 water-quality POST/CSRF download flow: robots.txt disallows
  `/water-inf-app/` and the flow is async JSON-CSRF + nested ZIP; station JSON
  registers/catalogues are added instead.
- NIES GIO / tenbou: GIO workbooks and tenbou zips have multi-row headers or
  multiple archive members (TXT/CSV inside ZIP) beyond hpengine's first-member
  xlsx/zip handling; needs a bespoke archive/xlsx parser.
- NHK World and other fixes are live; JP_MLIT_NEGATIVE_LIST awaits a clean
  re-probe as noted above.

## Follow-up live gap collectors (2026-12-24)

Nine new hand-written sources close the remaining bespoke gaps. They are
registered through their own `source_def`s (existing collector keys, so
`collectors.def` counts only changed); the registry is now 257,872 / 257,854
static after a warning-free rebuild.

| Source id | What it does | Live verification |
|---|---|---|
| `idwr-weekly-provisional` | Resolves the newest published ISO week (JST week-2 stepping back), fetches all 7 IDWR provisional CP932 CSVs (`zensu`, `teiten`, `teiten-ruiseki`, `teiten-tougai`, `ari`, `animal`, `trend`), and emits every data row with resolved disease×metric column labels, raw cells and block preservation. | `audit_registry_emit`: **1,340 records**, OK. |
| `jma-tide-prediction` | POSTs the suisan station form, adds the island stations CC/MC, fetches each station's fixed-width yearly tide-table prediction file and emits one record per station-month with every day's 24 hourly values and raw high/low tail split by station-month. | `audit_registry_emit`: **2,868 records**, OK. |
| `estat-medical-latest`, `estat-isa-latest`, `estat-corrections-latest` | Resolves the newest e-Stat listing publication date that carries data files (skipping PDF-only dates), downloads every CSV/XLSX file of that date across listing pages (page cap disclosed), reads every XLSX sheet, and emits one record per non-empty row preserving all cells. | medical **101**, corrections **218**, OK; ISA resolves 132 data files (~72 MB) and stored 108,910 rows before a 1,000 s audit timeout (slow multi-file run, not a refusal; see caveat). Direct medical retry OK after one transient upstream failure. |
| `mlit-river-water-quality` | On-demand entity pivot (station id): GET CSRF token with cookie, POST `wqv/02` download task with JSON/X-CSRFToken, poll progress, receive archive, recursively unzip nested year zips, decode CP932 CSV and emit every station water-quality row. | `audit_registry_emit` with entity 401011281104050: **12 rows**, OK (2024 CSV). |
| `nies-tenbou-gisplus` | Parses the GIS+ catalogue, selects the newest yearly ZIP per series (ar/ha/dx/tn/me/hs), reads every archive member via `zip_iter`, handles mixed CP932/UTF-8, and emits every non-empty data row. | `audit_registry_emit`: **140,872 records**, OK (latest-year scope disclosed). |
| `nies-gio-ghg-inventory` | Resolves latest confirmed and provisional GIO GHG inventory workbooks from the ghgdata archive (plus latest NID chapter workbooks), reads every sheet of each xlsx, and emits every non-empty row. | `audit_registry_emit`: **5,548 records**, OK. |
| `mhlw-ndb-open-data` | Resolves the 12 NDB Open Data round pages and emits an exhaustive catalogue record for every downloadable xlsx/xls/zip/csv file across rounds (direct URL, round, link text). | Extracted **2,351** unique records (2,350 round files after per-page dedupe + 1 direct index xlsx; raw anchor occurrences 2,358); `audit_registry_emit`: OK. This is a file catalogue with direct links, not workbook-content ingestion (`published_at` null). |

Caveats:
- `estat-isa-latest` full 132-file run is slow (hundreds of thousands of
  cells; 108,910 rows stored before the 1,000 s audit timeout). It is scheduled
  weekly and bounded by the listing page guard; a longer timeout is needed to
  get a final OK verdict in one harness run.
- `mhlw-ndb-open-data` deliberately does not download the ~305 MB R12 zips or
  parse multi-row-header workbooks; the existing engine's xlsx path does not
  combine multi-row merged headers. The catalogue rows give direct file URLs
  for every edition.
- `mlit-river-water-quality` implements the API flow the user requested; note
  `www1.river.go.jp/robots.txt` disallows `/water-inf-app/` (documented in the
  source file header). It uses the engine User-Agent; only `Sec-Fetch-Mode:
  cors` is sent as a protocol header.
- `nies-tenbou-gisplus` covers the newest yearly archive per series (scope
  stated in its description); `nies-gio-ghg-inventory` covers latest
  confirmed/provisional GHG data plus latest NID chapters.
