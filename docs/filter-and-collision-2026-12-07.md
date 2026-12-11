# Frozen filter values and the collision queue — 2026-12-07

Two pieces of work, each measured through the real engine before a row was
changed. Per-test readings: `docs/scheduled-filter-2026-12-07.tsv` (3,860
lines, a `run` column and a `hand_check` column) and
`docs/collision-queue-2026-12-07.tsv` (25 rows). Removals:
`docs/removed-sources-2026-12-07-ignored-filter.tsv`. Registry:
**114,560 → 114,540** (`make source-count` on the merged tree): six rows removed in the first pass, 14 in the follow-up (section C), none added.

## A. Filter values frozen into scheduled URLs

### What the tool could not see, and what changed in it

`tools/audit_scheduled_filter.py` already grouped rows that differ in one path
segment (the 2026-11-16 run measured 93 path families); what it missed was
rows, not shapes:

* **VRSS / RSSX / VCSV rows were never read** — 6,972 macro invocations. They are
  read now for their request (`audit_distinctness.feed_rows_from_text`,
  scheduled rows only, literal URLs only), as HP_XML / HP_CSV. This tool reads
  them; `audit_distinctness.py` itself still reports them `NOT_READABLE`,
  because their uid is decided by `lib/rss_atom.c`, which it does not model.
* **A POST row was read as a GET of its URL** — another request — and two POST
  rows on one URL could never form a family. Rows on one URL whose bodies
  differ in exactly one JSON leaf (or one form field) are now a `body` family,
  sent as the engine sends them (POST, the row's content type). The body is
  read out of the C with its escapes resolved (`_c_unescape`), and the body is
  part of every URL family's key.
* **`count equal and bytes within 1%` read two honoured filters as IGNORED**:
  tugatech.com.pt (`?f=`, a fixed 50 items per category) and weather.go.kr
  (`zone=`, one forecast item per region). It now needs a page of at least
  100 records (`SAME_SIZE_MIN`), which still covers the d-portal shape it was
  written for (500).
* A JSON table (rows are arrays — the Austrian Parliament) counted as zero
  records; rows are wrapped now.

Fixtures 20d, 20e, 30, 31, 32, 33, 33b, 33c, 33d, 34, 35 were run against the
2026-11-16 tool and fail there (32b is the control and passes on both); the
self-test runs from `make unit` as before.

### Runs (one member per family, two for a family of 20+; 3 requests each)

| run | tests | HONOURED | IGNORED | SIBLINGS_IDENTICAL | UNMEASURED |
|---|---|---|---|---|---|
| the 78 UNMEASURED of 2026-11-16 (68 families; 5 no longer a family) | 77 | 22 | 5 | 0 | 50 |
| new coverage: feed and POST families (270) | 288 | 249 | 3 | 1 | 35 |
| NOT_RUN of 2026-11-16, budget 1,800 requests | 600 | 489 | 0 | 2 | 109 |
| confirmation after the fixes | 10 | 5 | 0 | 0 | 5 |

1,275 families from 2026-11-16 are still NOT_RUN (request budget), and are a
row each in the TSV, not an absence.

### Every IGNORED / SIBLINGS_IDENTICAL, read by hand

* **cert.be** (`/{en,fr,nl}/rss`, 3 rows): all three and an impossible
  `/zz/rss` 301 to `https://ccb.belgium.be/advisories.xml`, byte-identical
  (6,714 bytes). Engine: 30 rows for 10 titles. `cyb-certbe-fr` and
  `cyb-certbe-nl` removed; `cert-be` re-pointed at the redirect target, 10 of
  10 stored.
* **nsm.no** (SIBLINGS_IDENTICAL): `kronikker-og-innlegg-fra-nsm/` 301s to
  `alle-oppdateringer-fra-nsm/`, which `cert-no` reads. Engine: 20 rows for 10
  titles. `JO47_WD_Q56409313_3` removed.
* **IBGE news** (`qtd=30/50/100`, 3 rows): the API ignores `qtd` (30, 50, 100
  and 99999 each give the same 30 items of a declared 6,917). Engine: 90 rows
  for 30 titles from the same 34,255 bytes. `eco-ibge-noticias` and
  `gov-br-ibge-noticias` removed; `lat-ibge-noticias` (hourly) kept.
* **Federal Register agency feeds** (27 rows): `documents.rss` answers an
  UNKNOWN agency slug with every document instead of an error, and **15 of the
  27 rows used slugs that do not exist** (`department-of-justice`; the API
  names it `justice-department`). The JSON endpoint says so
  (`{"errors":{"agencies":"invalid value"}}`). Re-pointed from the API's own
  `/api/v1/agencies.json`, all 27 now valid there; engine: DOJ 55, DHS 69,
  HHS 168 records where each had stored the same 200. Five of the re-pointed
  agencies are also read as `documents.json` by `vsrc_geopolitics_1.c`; the
  two formats are not merged here.
* **`&amp;type=` municipal feeds** (Kasama, Hokota, Ibaraki-Yachiyo; the
  2026-11-16 shape): decoded, `type=0..3` are honoured on all three hosts
  (type=99 falls back to the default). 8 rows decoded or set to the feed they
  always read; `JO57_Q845851_2` removed (its request was `?mode=news`, which
  `JO43_MUNI_082163` reads: 494 rows for 244 titles). Engine after: 469 / 21 /
  12 / 11, 54 / 10, 28 / 3, 48, each stored = emitted.
* **tugatech.com.pt, weather.go.kr**: honoured (the tool rule above).
* **cloudflarestatus.com summary vs components, USGS M1.0 vs all**
  (SIBLINGS_IDENTICAL): different endpoints whose first five records overlap;
  the counts differ (487/487 different bytes; 189 vs 224). Not duplicates.
* **Austrian Parliament** (the one POST family, `{"GP":[…]}`): honoured —
  XXIV 51,970 rows, XXV 51,979, an impossible period 0.

### Bespoke collectors

The same family grouping over the 2,079 literal URLs in `REGISTER_SOURCE`
files finds 29 families. The filter-like ones were asked an impossible value
by hand: Yahoo News topics (9 bytes), Hatena hotentry (404), Lyft GBFS (403),
OpenSanctions datasets (404), EMODnet `typeName` (400) — all honoured. One
by-catch: `gbfs.nextbike.net/maps/gbfs/v2/nextbike_vw/gbfs.json` (Veturilo
Warsaw) answers 404 while its siblings answer 200; not changed here.

### Unmeasured

199 tests stayed UNMEASURED, mostly a real request refused (HTTP 403/404/5xx)
or a transport failure from this container; 1,275 families NOT_RUN. The
reasons are per row in the TSV.

## B. The collision queue (25 KEY_QUESTION rows)

Re-read with `audit_distinctness.py --pages 4`; candidate keys measured over
the WHOLE collection where one was proposed.

| outcome | rows |
|---|---|
| re-keyed | 4: `lat-co-cod-postal` → `codigo_postal`; `eur-ods-stras-signal-longitudinale` → `$record`; `lat-co-medicamentos` → 8-part; `lat-co-pep` `:id` → `$record` |
| keep (key at the ceiling) | 12 |
| byte-identical upstream duplicates / fallback at the ceiling | 7 |
| marked down (rule 1b) | 1: `JO29A_CAM_US_HI_HONOLULU`, dataset 404 `dataset.missing` |
| unmeasured | 1: `fr-datagouv-q-departement`, connection reset |

* **cod-postal**: read whole, 3,681 rows; `codigo_postal` 3,681 = the
  ceiling, `noid` 3,678, the fallback 1,999 of 2,000 over four pages. Engine:
  3,681 / 3,681, the whole register.
* **Strasbourg road markings**: no identifier; read whole through
  `/exports/json` (77,361 records), `id_sous_troncon` 18,196, geometry 77,359,
  the whole record 77,361. The fallback was 11 of 400. Engine: 2,000 / 2,000.
* **INVIMA medicines**: read whole (156,281 rows, all distinct). Declared
  5-part key 143,197; + `viaadministracion+tiporol+atc` 156,007 with every
  field on every row. `cantidad` would reach 156,281 and is not taken (an
  amount). Engine: 10,000 / 10,000.
* **PEP register**: the 2026-11-14 `:id` key rested on "every sampled row
  created 2026-04-10"; on 2026-12-07 all 42,678 rows read `:created_at`
  2026-11-24, so the dataset was replaced and every `:id` minted again. Read
  whole: 42,673 distinct whole records, best key short of all seven fields
  42,671. Re-keyed `$record`. Engine: 10,000 / 10,000.
* The other nine `:id` rows were re-read for `:created_at`: none was replaced
  since its key was chosen (single creation days in 2019, 2021, 2026-04-17,
  2026-07-08, 2026-09-23, or appended over time).
* `FPDS_PSC_AIRCRAFT_FIXED` reads KEY_UNMATCHED in the tool (its XML reader
  drops the `ns1:` prefix the engine keeps, a documented limit); the engine
  stores 200 of 200 with no id-keys notice.

## C. Follow-up the same day: everything the first pass left open

Every family the first pass left UNMEASURED (128) or NOT_RUN (1,272) was run:
**1,400 families, 1,610 tests**, appended to the TSV as
`followup_pass1_2026-12-07` and `followup_pass2_2026-12-07` with a
`measured_at=` stamp in `hand_check`. Three changes to the tool made the
readings safe to attribute:

* **One request in flight per host** (`fetch_paced`). The old pacing spaced
  the START of requests; a slow answer let a second worker open another
  connection to the same host.
* **Back-off on a transport failure** (`--backoff`: 20 s, then 60 s).
* **LOCAL_EGRESS**: when a failure survives the back-off, the agent proxy's
  `$HTTPS_PROXY/__agentproxy/status` is read, and a relay failure it lists for
  that host since the request started makes the reading LOCAL_EGRESS. That
  verdict is about this container, never the source. Fixtures 27 and 27b.
* **Resume-safe shards** (`--keys-file`, `--append-out`): eight shards; each
  result is written and flushed as it completes, and a test already in the
  file is skipped.

**Pass 1** (1,433 tests): 1,167 honoured, 7 SIBLINGS_IDENTICAL, 0 IGNORED,
212 UNMEASURED, 47 LOCAL_EGRESS. **Pass 2**: the 165 families whose first
reading had FAILED (transport, HTTP error, rate limit, LOCAL_EGRESS). It
started 10 minutes after the last pass-1 reading, with 4 workers. Result:
177 tests, 10 honoured, 120 failed again, 47 LOCAL_EGRESS.

### Final, per family (1,400)

| verdict | families |
|---|---|
| FILTER_HONOURED | 1,159 |
| FILTER_IGNORED | 0 |
| SIBLINGS_IDENTICAL | 7 (5 duplicate groups, 2 kept) |
| still UNMEASURED | 191 |
| LOCAL_EGRESS, both readings | 43 |

**Still unmeasured, and why:**

* **Two failed readings at least 10 minutes apart (115 families):**
  * HTTP 403: 37
  * HTTP 404: 26
  * HTTP 408: 13
  * HTTP 401: 12
  * HTTP 503: 7
  * transport failure the proxy did not list: 6
  * HTTP 406: 4
  * HTTP 500: 3
  * rate-limited: 3
  * HTTP 400, 405, 410 and 502: 1 each
* **The upstream answered but there was nothing to compare (76 families):**
  * a value returned zero records: 44
  * a body that did not parse in the row's mode: 20
  * AMBIGUOUS: 12. Seven were read by hand: EC presscorner, aktuality.sk,
    tugatech, KMA, FNN and the Federal Register are honoured, and RRC Texas is
    a duplicate (below). crates.io and four ArcGIS layer families stay
    unread.
* **LOCAL_EGRESS on both readings (43 families):** the proxy reported
  `ws_closed_mid_exchange` for the host each time. These are unmeasured from
  this container, not dead.

### SIBLINGS_IDENTICAL and AMBIGUOUS, read by hand

Five groups were one ArcGIS feature class published as several MapServer or
FeatureServer layers (renderings or label layers). For each group, every layer
reports the same `returnCountOnly` and a byte-identical first page. The engine
(`JO_PAGE_MAX=1`) stored the same OBJECTID keys under every row of the group:

* **York Region businesses**: layers 0–4, 30,326 features each. Engine: 10,000
  rows on 2,000 keys. Four rows removed.
* **Ekurhuleni street centrelines**: layers 4/5/6, 39,076 each. Engine: 4,000
  rows on 2,000 keys. One row removed.
* **Austin neighbourhoods**: layers 0/1/2, 61 each. Engine: 183 rows on 61
  keys. Two rows removed.
* **NOAA C-CAP watersheds**: layers 0, 1, 11, 12 and 13, 36,278 each.
  Engine: 10,000 rows on 2,000 keys. Four rows removed.
* **RRC Texas Well Number / Well Locations** (reached through an AMBIGUOUS
  verdict): 1,398,631 each. Engine: 2,000 rows on 1,000 keys. One row removed.

The other two SIBLINGS_IDENTICAL verdicts:

* **veridica.ro** `/feeds`, `/feeds/en` and `/feeds/ru` serve the same 50 item
  links; only the channel `<language>` differs. Engine: 150 rows on 50 links.
  `/en` and `/ru` removed. One engine read of `/feeds` got a 12 KB "Loader"
  page, which the row disclosed as a parse failure; two re-reads stored 50 of
  50.
* **Kept, not duplicates**: the CREEQ exports (58 against 70 records), and
  Shiki city's `list3` and `list8` (two different feeds).

**14 rows removed** in the follow-up, all second readings of another row;
none was re-pointed. Registry on the merged tree: **114,554 → 114,540**
(`make source-count`).

## Proposed CLAUDE.md paragraph

**FROZEN FILTERS, SECOND PASS (2026-12-07,
`docs/filter-and-collision-2026-12-07.md`).** `audit_scheduled_filter.py` now
reads VRSS/RSSX/VCSV rows (6,972 macro invocations it had never opened) and
reads POST rows by their body (a POST row had been asked as a GET).

It now attributes failures honestly:

* one request in flight per host;
* a back-off on transport failure;
* a reading the agent proxy lists as its own relay failure is `LOCAL_EGRESS`,
  never a verdict on the source;
* a family is unmeasured only after two failed readings at least 10 minutes
  apart.

**Coverage.** Every family the 2026-11-16 run left NOT_RUN or UNMEASURED was
measured: 2,585 tests over the day. Of the 1,400 families in the closing pass:
1,159 honoured, 0 ignored, 7 SIBLINGS_IDENTICAL, 191 unmeasured, 43
LOCAL_EGRESS. The 191 unmeasured break down as:

* 115 refused twice, most often HTTP 403, 404, 408 or 401;
* 44 a value returned zero records;
* 20 a body did not parse;
* 12 AMBIGUOUS.

**What it found:**

* **Ignored parameters.** Redirects or ignored parameters collapsed rows onto
  one feed: cert.be's languages, an nsm.no category, IBGE's `qtd`,
  veridica.ro's `/en` and `/ru`.
* **One identical layer, many rows.** **Five ArcGIS feature classes were
  registered once per MapServer RENDERING**: York businesses ×5, NOAA
  watersheds ×5, Austin neighbourhoods ×3, Ekurhuleni centrelines, RRC wells.
  Each layer reports the same count and the same OBJECTIDs, so the engine
  stored one feature class under several source ids. A layer is not a
  dataset; compare `returnCountOnly` and the first page before registering a
  sibling layer.
* **Wrong value, not an ignored parameter.** The Federal Register's
  `documents.rss` answers an unknown agency slug with every document, and 15
  of 27 rows used slugs that do not exist. Only the JSON endpoint says
  `invalid value`. All 15 were re-pointed from `/api/v1/agencies.json`.
* **The tool's own false positives.** Two IGNORED verdicts were the tool's:
  same count plus size within 1% is no evidence on a 50-item or one-item feed,
  so that rule now needs 100 records.

20 rows removed in all, registry **114,560 → 114,540**.

**Collision queue.** Of 25 KEY_QUESTION rows, four were re-keyed over the
whole collection and each confirmed by the engine:

* `codigo_postal`: 3,681 of 3,681;
* Strasbourg markings: `$record`;
* INVIMA medicines: key widened from 143,197 to 156,007 of 156,281; the last
  field is an amount and was not taken;
* `lat-co-pep`: `$record`.

**`lat-co-pep`'s `:id` churned after it was chosen**: every row was
re-created on 2026-11-24, ten days after the reading that justified the key.
A `:created_at` reading is a date, not a guarantee.
