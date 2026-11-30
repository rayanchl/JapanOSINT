# Batch 68 — repairs to batches 63–67, Japan disaster layers, webcams, Asia

Registry 105,229 → **109,801** (`make source-count`, both floors re-recorded):
+5,058 new rows, −486 removed. Every new row was run through the engine
(`audit_registry_emit.py`, `JO_PAGE_MAX=2`); readings in
`docs/verified-sources-batch68.tsv`, rejects in `docs/rejected-sources-batch68.tsv`,
removals with reasons in `docs/removed-sources-2026-11-23-batch68.tsv`.

## New rows

| table | rows | what |
|---|---|---|
| `hp3b68_jpdisaster.c` | 4,199 | Token-free feature layers of ISUT (Cabinet Office), NIED, Tokyo, MLIT and five municipal crisis offices on ArcGIS Online. 4,199 of 4,199 OK, 1,290,815 emitted / 1,291,322 stored in a two-page pass. Each layer on its own objectIdField and maxRecordCount. |
| `hp3b68_webcams.c` | 86 | Camera lists published by their operators. 49 are river.go.jp per-prefecture lists (~11,300 river cameras) with a detail hop for coordinates, owner and image URL. 86 of 86 OK (Houston needed `Accept: */*`: 406 → 1,123). |
| `hp3b68_asia.c` | 773 | Taiwan 451 (TWSE/TPEx OpenAPI, gov.tw notices, feeds), Korea 189, China 82, India 58. 790 probed PASS; 17 dropped by the engine (10 store nothing, 2 answer 307, 5 with a non-unique key). 3 kept failing on this path (502, 503, refused handshake). |

Not registered, on purpose: 8,730 ISUT hourly heat-index / daily heatstroke-alert
snapshot services (one static service per hour, no "latest"); 371 Asian homepage
rows whose anchor shape matched navigation rather than notices
(`docs/staging-sources-batch68.asia-heldback.txt`); ~220 third-party re-uploads
of camera lists and four layers exposing internal device fields.
The `.gov.cn` re-probe reached 110 of 2,870 hosts (3.8%); the rest is unmeasured
from this container, not dead.

## Repairs to batches 63–67

* **CKAN datastore, stable sort** (`docs/measured-ckan-sort-2026-11-16.tsv`):
  6,753 of 7,419 rows now carry `sort=_id asc`, one measured request per row.
  Montreal IGNORES it (desc returns the same rows; 229 unchanged), NHSBSA
  refuses it (BigQuery backend, no `_id`; 85), 352 unmeasured. 5,382 rows get
  title keys from the resource's own `fields`.
* **OpenDataSoft, stable order** (`docs/measured-ods-order-2026-11-16.tsv`):
  7,048 of 7,419 rows carry an `order_by` verified accepted and honoured —
  5,794 TOTAL (tuple measured unique by `group_by` max count 1, or the whole
  dataset in the sample), 1,254 PARTIAL. `count(distinct)` is approximate on
  ODS (312,521 for 300,001 unique rows) and was not used as evidence.
* **A title pass changes identity on a row with no `id_keys`.** hpengine keys
  such a record on its title, so giving 4,862 ODS rows real titles collapsed
  records sharing one (Bondoufle's register: 109 of 200). Found by the engine
  re-run of a per-host sample, not by the probe. 4,501 TOTAL rows now key on
  their measured-unique order tuple (`a+b+c`), 1,282 on a single unique field;
  the four worst re-read 200 of 200. PARTIAL rows have no unique key to give.
* **Retries.** `data.chhs.ca.gov` is the "collector" token filter again
  (`HA_NOCOLLECTOR`; 146 of 151 rows recover). 95 WFS rows rewritten: NRW needs
  `application/json; subtype=geojson`; 35 geopf/PDOK "network" failures were the
  64 MB body ceiling at `count=1000` and are sized per row; 51 Polish MapServer
  layers publish GML only and are `HP_XML` now (51 of 51 OK); ICNF's feature
  `id` is generated per request, so it keys on `properties.id`.
* **Removed, 486:** 213 ODS rows whose records are restricted to domain members
  (metadata 200, `/records` 403 under every agent), 176 CKAN datastore rows on
  two hosts that 403 the datastore path while the catalogue answers, 47 on
  Fort Collins' retired Socrata portal, 43 CKAN resources that answer JSON 404,
  6 dead or empty, 1 duplicate of `ods-public-geonames`. None was an agent wall:
  every 403 host was bisected across five honest agents.

Still failing and kept: 154 batch-67 rows on seven hosts the egress gateway
cannot connect to (unmeasured), 3 rows over the body ceiling.

## Follow-up, 2026-11-24 (registry 109,801 → 109,647)

* **Every Socrata row of batches 66 and 67 failed on page 2 — 8,282 rows.**
  Their URLs spell the offset `%24offset=0` and the rows declared
  `page_param = "$offset"`. The engine replaces a parameter it finds by NAME and
  appends one it does not, so page 2 asked for `…%24offset=0&$offset=100`, which
  Socrata refuses with HTTP 400. Each row stored its first 100 records and filed
  a truncation notice naming `failed_page: 2` — and the batch sweeps, run under
  `JO_PAGE_MAX=2`, read that as OK because page 1 stored. `page_param` is
  `%24offset` now, the spelling the URL carries. Measured: VA 52 of 52 and
  Hawaii 18 of 18 across 6–7 requests; a 50-row sample under `JO_PAGE_MAX=3` is
  50 OK with 27 reaching the three-page limit (300 records).
  **A sweep that brakes at two pages cannot see a failed second page unless it
  reads the notice**; `audit_cycle_advance.py` does, and was not run on these.
* **154 rows removed**: seven Socrata domains the federated catalogue still
  lists have no address in public DNS (five NXDOMAIN, two with no A/AAAA/CNAME,
  asked of dns.google and cloudflare-dns), and three engine readings over eight
  days never connected. Listed in `docs/removed-sources-2026-11-23-batch68.tsv`.
* **Three rows over the 64 MB body ceiling** carry megabytes of geometry per
  record; their page size is 10, 3 and 10 now and each reads whole
  (49 / 18 / 52).
* The verified lists of batches 63–67 are refreshed: removed rows dropped,
  URLs re-read from the C, and the newer engine readings folded in. The 51
  Polish WFS descriptions no longer claim the rows read one page.

Not done, with the reason: the 8,730 ISUT heat-index snapshot services stay out
(one static service per hour; the Ministry of the Environment's own WBGT
forecast file is already registered and its observation files 404 out of
season, so they could not be measured now); the 371 held-back Asian homepage
rows stay staged; the `.gov.cn` hosts remain unreachable from this container.

## Gap cleanup, 2026-11-29 (registry 109,647 → 109,464)

* **841 OpenDataSoft rows read their dataset in ONE request** (`/exports/json`,
  `array_path = "."`) instead of paging by offset. These were the rows with only
  a partial order, or no sortable field, on datasets of 101–20,000 records. A
  single-request read has no page seam, and the in-page guard keeps every record
  that differs, so both the unstable-sort and the title-collision gaps close.
  Measured through the engine: 827 converted, 790 OK, 19 with byte-identical
  repeats only, 18 reverted to paging (over the 64 MB ceiling or unparseable as
  an export — one dataset is 260 MB of geometry); then 33 of 36 on
  `data.teo-paysdelaloire.fr`, which had been unmeasured behind a daily quota.
* **88 CKAN rows on `justicehub.in` and `data.gov.ua` carry `sort=_id asc`**
  now that both hosts answer: asc returns ids 1,2,3 and desc the highest.
* **183 rows removed**, each listed with its reason in
  `docs/removed-sources-2026-11-23-batch68.tsv`: 85 on `opendata.nhsbsa.net`
  (BigQuery-backed, no `_id`, sort refused, so no stable order and no identity),
  88 on `dadosabertos.bndes.gov.br` (never read through the engine in three
  readings; the host resolves, so this is unmeasured rather than dead — restore
  them from an environment that reaches it), 6 on `dadosabertos.go.gov.br`
  behind an HTML wall, 3 OpenDataSoft datasets answering 500 or 404, and 1 that
  became a duplicate of an existing export row.
* **`make lint-sources` has `page-param-spelling`**: a `page_param` the URL
  spells differently (the `$offset` / `%24offset` defect). Checked by
  reintroducing one: 0 findings clean, 1 and FAILED with it.

Left as they are, with the reason: Montreal's 229 CKAN rows (the sort is
ignored, but the datastore's natural order is ascending `_id`, so the offset
walk is stable); 251 Argentine CKAN rows whose portals serve no `_id` (the
engine content-hashes each record — nothing is lost, but a revised record lands
as a new row); 367 OpenDataSoft rows over 20,000 records with a partial order;
and the ~2,500 CKAN titles taken from a first text column, which is the best
those tables offer.

## Follow-up, 2026-11-29

* The manifests of all 1,044 export-converted OpenDataSoft rows now match the C.
* 203 more partially-ordered rows (20,000 to 300,000 records) read whole from
  `/exports/json`; 72 were tried and reverted to paging because the export
  exceeds the 64 MB response ceiling. Eight of the 203 collapse repeats, which
  in a single-request read are byte-identical records.
* The 88 `dadosabertos.bndes.gov.br` rows are restored and listed in
  `docs/down-sources.tsv` (CLAUDE.md rule 1b): unreadable from the measuring
  container, not known to be dead.
* `JO63_EUODS_67C6DE3BA3` removed as a duplicate of
  `eur-ods-stras-prenom-nouveaux-nes`.
* Registered count 110,282.
