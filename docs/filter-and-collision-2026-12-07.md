# Frozen filter values and the collision queue — 2026-12-07

Two pieces of work, each measured through the real engine before a row was
changed. Per-test readings: `docs/scheduled-filter-2026-12-07.tsv` (2,250
lines, a `run` column and a `hand_check` column) and
`docs/collision-queue-2026-12-07.tsv` (25 rows). Removals:
`docs/removed-sources-2026-12-07-ignored-filter.tsv`. Registry:
**114,560 → 114,554** (`make source-count`), six rows removed, none added.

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

## Proposed CLAUDE.md paragraph

**FROZEN FILTERS, SECOND PASS (2026-12-07,
`docs/filter-and-collision-2026-12-07.md`).** `audit_scheduled_filter.py` now
reads VRSS/RSSX/VCSV rows (6,972 macro invocations it never opened) and POST rows by their body
(a POST row had been asked as a GET). 975 tests: 765 honoured, 8 IGNORED, 3
SIBLINGS_IDENTICAL, 199 unmeasured; 1,275 families still NOT_RUN. Read by
hand, three IGNORED were redirects or an ignored parameter collapsing rows
onto one feed (cert.be's three languages 301 to one file; an nsm.no category
301s to a feed another row reads; IBGE ignores `qtd`) — six rows removed, the
registry 114,560 → 114,554. **One was a wrong VALUE, not an ignored
parameter**: the Federal Register's `documents.rss` answers an unknown agency
slug with every document, and 15 of 27 rows used slugs that do not exist
(`department-of-justice` for `justice-department`); only the JSON endpoint
says `invalid value`. Two IGNORED were the tool's: same count and size within
1% is not evidence on a 50-item or one-item feed, so it now needs 100
records. Collision queue: of 25 KEY_QUESTION rows four were re-keyed over the
whole collection, each confirmed by the engine (`codigo_postal` 3,681 of
3,681; Strasbourg `$record`, 77,361 distinct only as whole records; INVIMA's
key widened 143,197 → 156,007 of 156,281, the last field being an amount and
not taken), and **`lat-co-pep`'s `:id` churned after it was chosen**: every
row was re-created on 2026-11-24, ten days after the reading that justified
the key. A `:created_at` reading is a date, not a guarantee; re-read it before
trusting a `:id` key again.
