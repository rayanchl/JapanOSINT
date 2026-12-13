<!-- Dated history from the branch claude/categorise-uncategorised-sources-oozztu (PR #106), moved verbatim out of CLAUDE.md when it merged into main's short-form CLAUDE.md on 2026-12-09. Current rules are in docs/rules/; where this file contradicts them, the rules are current. -->

# Batches 84–86, no size caps, the flatten and static cadence (2026-12-01 to 2026-12-09)

**Renumbered on 2026-12-09**: the DKAN, Medicaid and WFS batches this text calls 75, 76 and 77 are **84, 85 and 86** (`hp3b84_*`, `hp3b85_*`, `hp3b86_*`, ids `JO84_`/`JO85_`/`JO86_`), because main merged its own batches 75 to 83 (CKAN datastore tables) first and 81 was on another branch. File paths below are already the new ones; the prose keeps the numbers of its day. The eleventh renumbering this project records.

**The cadence default described below as "global 24 h" did not survive the merge.** Main had shipped the owner's other decision of 2026-12-06 (ENG-18: each row at its declared interval with a 6 h FLOOR); asked on 2026-12-09, the owner chose the floor design with the floor at a day (`CAD_DEFAULT_MIN_SEC 86400L`). Static rows, real-time rows and pods stay outside the floor as before. See `docs/rules/cadence.md`.

**The registered count is 130,357** (2026-12-07, `make source-count` on the
merge of main's 129,150 — its batch 74 of 14,590 Socrata datasets, below —
with this branch's 115,767, the binary's registry agreeing, both floors
re-recorded). `make static-cadence` was re-run on the merged tree: 53,534 of
128,075 scheduled rows are static (12,537 of them batch 74's, most declared
weekly or slower), so the batch costs ~3,565 runs a day under the 24 h policy
(`--schedule`: 201,976 → 205,541). `docs/static-cadence-2026-12-07.tsv` is
that reading.

It was **115,767** earlier on 2026-12-07 (`make source-count` on the
merge of main's 114,560 — its batch 72 of five NHS prescribing rows and the
camera pass, which added one row and removed one — with this branch's 115,762,
the binary's registry agreeing, both floors re-recorded). It was **115,762** on
2026-12-06, `make source-count` on the
merge of main's 114,555 with this branch, the binary's registry agreeing with
0 duplicates, 0 dropped and 0 never-runs, both floors re-recorded from that
build): main's 114,555 plus this branch's 1,207 — the DKAN, Medicaid and WFS
batches, renumbered to 72, 73 and 74 because main had taken 70 and 71
(below), and again the same evening to **75, 76 and 77** because main had
taken 72 and 73 (the next paragraph), less the 19 CKAN twins. The arithmetic and the measurement agree to
the row.

**Overpass's `remark` was read by two sessions the same week, and there is
ONE rule** (merged 2026-12-04): `jo_overpass_runtime_error()` in
`lib/jocore.h`, which `overpass_doc_runtime_error()` (lib/overpass.h, main's
spelling) returns. Main fixed `lib/overpass.c` and added the fifth mirror;
this branch had also found the two other readers that looked at `elements`
alone — `lib/hpengine.c` (the 18 hpengine rows that read Overpass directly:
the error-document check could not see it because the array resolved, to
nothing) and `OVERPASS_GLOBAL` in `geodata_world.c`. A walk with another
mirror to ask drops a partial list beside the remark (main's rule); a reader
with one endpoint asks only when it was handed no elements, so what one
request returned is kept. `hptest` 64–64e, `test_overpass_remark.c` 1–8.

**This branch's count was 112,811** (2026-12-04, `make source-count` on the rebase onto main's 111,604, the
binary's registry agreeing with 0 duplicates, 0 dropped and 0 never-runs, both
floors re-recorded): 112,355 plus **batch 77's 456 rows**, WFS layers from 71
public GeoServers outside batch 63's INSPIRE set — city and regional servers,
Latin American statistics and mapping agencies, East African regional centres,
UN and humanitarian servers, Victoria's and British Columbia's warehouses, two
university libraries (`collectors/pivot/table/hp3b86_wfs*.c`,
`native/collectors/OSINT_SOURCES_BATCH_86_WFS_WORLD.md`, `tools/wfs_sweep.py`).
178 endpoints were asked for their capabilities; 79 answered with 50,791
feature types; 2,054 were probed. Engine-measured: 456 of 456 store records,
442,895 emitted and 442,746 stored under a three-page brake. Three things:

* **A WFS request with no `startIndex` and one with `startIndex=0` are
  different pages on one type in five** (278 of 1,426): natural order against
  primary-key order. The probe's first version compared an unbound sample with
  a bound page and called 308 working types unpageable. Bind the offset in the
  row's URL, and bind it in the PROBE that judges the row.
* **Ask whether an offset works before the row exists.** Batch 63 learned
  GeoServer's "Cannot do natural order without a primary key" from 123
  registered rows answering 400. `wfs_sweep.py probe` asks for features 3 and
  4 by offset, then under `sortBy` on each integer property distinct on the
  sample: 227 types page only that way, and 192 that exceed one request with
  no such property are rejected.
* **The probe can pass a server the engine cannot reach.** `tools/jo_tls.py`
  lowers the cipher security level so the tools can see hosts the engine
  reaches; `geo.pacioos.hawaii.edu` offers a Diffie-Hellman key OpenSSL calls
  too small, the tool accepted it and the engine refused it twice. The seven
  rows are out and the engine's level stays. The engine's reading outranks
  the probe's, in this direction too.

**NOTHING A SOURCE ANSWERS IS CAPPED BY SIZE** (2026-12-02, the owner's
decision: "no 60mb or 50mb cap anywhere"). The HTTP client lost its default
ceiling on 2026-11-30; this pass removed the bounds that had been written
around it, and each was a discard with a truncation notice nobody acted on:

* **The sanctions collectors read a prefix of their file and stopped at 5,000
  rows.** Read whole now (`sanc_max_rows()`, `sanc_prefix_range()` in
  `sanc_common.inc`; the `JO_SANC_*` variables still bound a deployment that
  sets them). Measured: `ofac-sdn-advanced` 5,000 → **19,629** parties (one
  129 MB request where it had read the last 48 MB), `us-trade-csl` 5,000 →
  **26,336**, `hhs-oig-exclusions` 5,000 → at least **80,918** (the run was
  cut by a container restart and the host reset this container two days
  later), `os-ua-war-sanctions` 17,464, `os-finra-actions` 14,593. Stored
  alias and cross-reference arrays are no longer cut at twelve.
* **Lifting a row bound exposes the key under it.** The screening list's `id`
  is unique per LIST: 96 parties are on two of its eleven lists (90 on SDN and
  SSI) under one id, with different programs and remarks, and collapsed once
  all 26,336 were read. `id` + `source` is 26,336 of 26,336.
* `ofcom-wtr` read the first 16 MB of a 53.9 MB register: 204,887 rows now.
  `od_ods_geonames.c` and the French charging-station collector no longer
  pass a ceiling of their own (192 and 256 MB — lower than the default once
  the default was gone). `lib/zipread.c`'s per-entry default is the format's
  4 GiB, not 256 MB (`JO_ZIP_MAX_OUT` sets one). `tools/jo_http.py` and
  `probe_hp_batch.py` no longer refuse a body over 64 MB.
* **Left in place on 2026-12-02, then lifted on 2026-12-06** (the owner:
  "keep all data"): the XLSX ceilings (`JO_XLSX_MAX_BYTES` 512 MB,
  `JO_XLSX_MAX_CELLS` 2,000,000) and the 16 MB WebSocket message bound are
  now unset by default and still set a ceiling when an operator sets the
  variable; the HTML table's 1,000,000-row bound is only an int-overflow
  guard; and the hpengine flatten keeps every field and every array element
  (below). The audit tools' own `--max-bytes` sample flags and the 200-page
  request convention stay.

**THE FLATTEN DROPS NOTHING** (2026-12-06, `hptest` 32, 36b, 36c, 67j–67m).
Its three bounds dated from the engine's first day (2026-07-30): 160 fields,
12 elements, depth 4, silent; raised the same day to 2,048 / 256 / 8 and
stamped, "set well above any real record". That was reasoned about records of
NAMED fields, and hpengine only started reading WFS and ArcGIS `features` in
August, where a polygon flattens to one key per coordinate — so every ring past
256 vertices was cut (NatureScot's River Tweed) and nobody measured a polygon,
because `lat_key`/`lon_key` worked for points. Now: no field count, no array
length; a numeric array over 256 elements at a level (or 1,024 numbers) is
stored whole as its JSON text under its own key; past 32 levels a JSON subtree
is stored whole as text and an XML subtree as markup under `<key>.#xml`, so the
recursion is bounded on a 512 KB thread stack and nothing is lost; keys are
built on the heap when they outgrow the stack buffer, never cut. The XML key
index is a `seen_set`, because without a field bound a linear lookup is
quadratic. `_fields_dropped` now means only a failed allocation.
`_array_truncated` is never stamped. Below those sizes a record flattens byte
for byte as before, so no uid moved.

**An hpengine row stores a shape whole** (2026-12-02, `hptest` 65–65j). The
flatten cut every array at 256 elements, so a polygon ring kept 256 vertices
(stamped `_array_truncated`) and a polygon of several rings spent the
2,048-field budget on coordinates and dropped the `properties` after it. A
record's GeoJSON `geometry` now goes whole to the item's `geometry` column, as
VGEO rows always did, and places the record at its representative point when
the row declares no `lat_key`/`lon_key` (`hp_geom_capture`, one centroid rule
in `lib/geompoint.c`). A projected CRS stays off the map and is kept whole in
the properties; so is an Esri `rings`/`paths` array or any numeric array over
1,024 numbers (`hp_keep_whole`). A geometry under that size is flattened as
before, so a record that was complete keeps its properties and uid. The
collision guard's content hash covers the geometry. **`ring_point()` indexed a
linked list in a loop**: 2,000 polygons took 148 s of CPU, 8.9 s once it
iterates — the same code had been slowing every VGEO row.

**A page is sized by what it costs to HOLD, and that is measured**
(`tools/wfs_sweep.py`, `docs/measured-page-bytes-batch86.tsv`). There is no
byte bound on a run: 69 batch-77 rows cycled under a 50 MB run bound and 21 do
now, each because it needs more than 200 requests. The five-feature sample had
over-estimated a layer's weight tenfold, so all 179 re-paged rows were run at
1,000 a page (178 stored; one type had been withdrawn by its publisher). One of
them is why a page still has a size: 1,000 EMODnet polygons are a 578 MB
response and **7.5 GB of memory as a parsed tree, thirteen times the text**.
A page is the largest step whose measured response stays near 32 MB.

**The registered count was 112,355** (2026-12-01, `make source-count`, the
binary's registry agreeing with 0 duplicates, 0 dropped and 0 never-runs, both
floors re-recorded): 111,906 plus **batch 76's 468 rows**, less 19 CKAN twins.

* **Batch 76** is the pool batch 75 probed and left out: data.medicaid.gov
  (313 rows: State Drug Utilization from 1991, the drug rebate files, NADAC,
  enrolment, CMS-64, the Scorecard) and the 155 older HealthCare.gov plan-year
  files (`collectors/pivot/table/hp3b85_*.c`,
  `native/collectors/OSINT_SOURCES_BATCH_85_US_MEDICAID_DKAN.md`). 468 of 468
  OK in the engine, 376,745 emitted and stored under a three-page brake, four
  rows read unbraked. **A portal's metastore can list its own applications'
  backing tables in every environment**: of data.medicaid.gov's 430 usable
  datasets, 134 are DQ Atlas and Scorecard tables (`devAuto_*`, `featAuto_*`,
  `implAuto_*`, `prodAuto_*`; `Scorecard … (Development | ETL Test | Staging |
  Production)`), and only 17 are the production copy. The other 117 are
  rejected by name — each answers, parses and stores, so no count tells a test
  copy from the real table. **And a page ceiling of "pages needed plus four"
  is not headroom on a table that grows**: one went 1,905 → 2,141 rows between
  its probe and its first run and landed exactly on the ceiling, storing
  everything and filing a truncation notice. The headroom is a quarter of the
  pages now.
* **The 21 CKAN twin pairs are measured, both rows of each into one database**
  (`docs/removed-sources-2026-12-01-ckan-twins.tsv`): 19 generated
  `JO6x_CKANDS_*` rows removed, 2 kept. In eleven pairs the curated row reads
  the resource whole and the generated row its first 2,000. In eight the two
  stored the same records `_id` for `_id` and NEITHER was right to keep as it
  stood — the curated VJSON row titled every record "<category> <n>" and could
  not cycle, the generated row had real titles under a host's name — so those
  eight curated rows are hpengine rows now under their own ids
  (`collectors/pivot/table/hp3_ckan_curated.c`): 461, 2,380, 2,307 and 32,110
  read whole, and the four large Israeli registers (trademarks 364,924, holders
  381,000, patents 288,131, inheritance applications 1,302,783) cycle where
  both rows had read the first 2,000 for ever. Their uids change
  (`<id>|<_id>` → `<id>|<id>|<_id>`); `tools/cleanup_stale_uids.py` is for the
  rows an old database keeps. The two pairs kept (NESO carbon intensity and
  generation mix) share no `_id` — newest-first beside oldest-first — and the
  oldest-first row, which had read the same 2,000 every week, cycles the whole
  series now. **When a duplicate pair is measured, read one stored TITLE from
  each row before choosing the keeper**: the record sets were identical and the
  rows were not. One curated row had also been cut at exactly 14,000 by a
  `page_max` of 14 on a resource that had grown to 14,120.

**The registered count was 111,906** (2026-12-01, `make source-count`, the
binary's registry agreeing with 0 duplicates, 0 dropped and 0 never-runs, both
floors re-recorded): main's 111,604 (below) plus **batch 75's 302
rows**, US federal health
data read off three DKAN portals' own metastores — the whole CMS Provider Data
catalogue (208), the whole Open Payments catalogue (74) and the 20 HealthCare.gov
datasets modified in the last year (`collectors/pivot/table/hp3b84_*.c`,
`native/collectors/OSINT_SOURCES_BATCH_84_US_CMS_DKAN.md`,
`tools/dkan_sweep.py`). Every row engine-measured: 302 of 302 OK, 517,890
emitted and stored under a page brake; 235 read their table whole each run and
67 cycle. Three things from it:

* **A SWEEP VERDICT OF `OK` ON A PAGED ROW SAYS NOTHING ABOUT COMPLETENESS.**
  Four rows read `OK` having stopped after one or two pages: `stored ==
  emitted`, and the truncation notice said `page 2 answered 200, unreadable`.
  The verdict compares identity, so a walk cut short is green. Read the notice
  (or `audit_cycle_advance.py`) before believing a braked sweep.
* **A LARGE PAGE CAN BE CUT SHORT UNDER CONCURRENCY, WITH HTTP 200 — AND THE
  CUT IS THEN CACHED.** openpaymentsdata.cms.gov ends a 5.7 MB page mid-record
  with no error: 0 of 24 pages read one at a time, 4 of 24 at two concurrent
  requests (the engine's per-host default), 3 of 18 at six; 0 of 60 at 2.3 MB
  or less. The portal's cache then serves the cut copy for up to an hour, so the
  engine's retries read the same truncated bytes — two cache nodes answered one
  URL with a 92,730-byte and a 101,606-byte body. The fix is the page size, set
  from each row's measured bytes per record (13 rows read 200 or 100 a page),
  not a retry and not a gap. **Size a page by its BYTES when the rows are wide,
  and re-measure a batch at the concurrency the scheduler will really use.**
* **The key is the datastore's own serial, asked for by name**: these datasets
  publish no row id, `rowIds=true` adds `record_number`, and the sort on it is
  validated (an unknown column is HTTP 400) where an unknown PARAMETER is
  ignored — so the validation of the value is the evidence the order holds.

had generated as 69 became batch 70 — the eighth renumbering this file records —
and on 2026-12-06 batches 70, 71 and 72 became **72, 73 and 74**, the ninth: main
had merged its own batch 70 (OSINTsaas) and batch 71 (Socrata, NHSBSA) while this
branch waited. Renumbered before merging, so the merge had no both-added file.
**And the tenth, the same evening**: main merged its batch 72 (NHS England's
prescribing data, `hp3b72_nhsbsa_epd.c`) and batch 73 (the camera fleet,
`hp3b73_cameras.c`) before this branch's PR existed, so 72, 73 and 74 became
**75, 76 and 77**, again before the merge. Two renumberings in one day is the
argument for opening the PR as soon as a batch passes its gates: a batch number
is claimed by merging, not by generating.
**The compiled default is global 24 h** (`CAD_DEFAULT_GLOBAL_SEC`). It was 6 h
from the owner's decision of 2026-10-22 ("this interval system should be osint
software wide") and is a day since their decision of 2026-12-06 ("make the 6
hours base cadence 24h"). An empty database with a silent environment runs
every GOVERNED scheduled row every 86400 s and the pages say `source: default`;
"declared" is a choice an operator makes by saving zeros from the Sources page,
not the silence of an unset knob. A source that must be fresher is set from its
own page (Settings › Collection interval), which outranks the policy. Measured
with `--schedule` on 2026-12-06 (116,000-odd registered rows): **398,119
runs/day under 6 h, 201,976 under 24 h** — the governed rows go 261,524 →
65,381, while maintenance pods (5,281), real-time rows (127,400, the two rules
below) and static rows (3,914) do not move, because the policy does not govern
them. When the 6 h default shipped (2026-10-22, 55,174 scheduled rows) it was
594,367 runs/day as declared against 220,696. Older paragraphs below that speak
of "the 6 h policy" are readings of that default and are kept as dated records;
the worker arithmetic in them halves fourfold for the governed rows. `JO_SCHED_INTERVAL_SEC` / `JO_SCHED_MIN_INTERVAL_SEC` /
**STATIC ROWS RUN SLOWER THAN THE POLICY, AND THE POLICY NO LONGER SPEEDS UP
A SLOW DECLARATION** (2026-12-06, the owner: "sources that correspond to
registries and datasets that do not move in time … pulled once a month or a
year even … unify systems"). Until then the compiled global 6 h ran EVERY
governed row at six hours whatever it declared: 38,522 rows declaring a week
or a month, and every adaptive feed whose newest item was a year old (the
weekly freshness bucket), were read four times a day. There was no system for
"already pulled, nothing moves": the freshness measure is for feeds with item
dates, conditional headers are per row, and nothing read whether a run changed
anything. One mechanism now, in the one composition:

* **`core/static_cadence.def`** (generated by `tools/static_cadence_sweep.py`
  from `./bin/japanosint --source-meta`; `make static-cadence`, then `make`)
  names 40,997 static rows, the evidence per row in
  `docs/static-cadence-2026-12-06.tsv`: GIS layers 16,511 (ArcGIS, WFS) and
  reference datasets 4,155 (a register's own words) monthly, WordPress pages
  and users 1,973 monthly, dataset catalogues 6,723 weekly, and 11,635 rows
  their author already declared a week or slower. Conservative by design,
  because the costs are not symmetric: a candidate has no time token, no date
  window, is not adaptive, transport or realtime, carries no volatile word
  (incident, alert, price, procurement, news, observation, sanctions,
  vulnerability, position … and their Japanese and European forms) in its
  name, description, record type or URL PATH, and must still match a positive
  class. **The query string is not read**: the first sweep read it and kept
  every WFS layer live because `request=GetFeature` contains "request".
* **`cadence_row_is_static()`**: a row in that table, or an adaptive row whose
  measured base is a week or slower, with a base of at least
  `CAD_STATIC_SEC` (7 d), runs at its base above a global or a floor; an
  operator's ceiling still holds it, and a per-source interval outranks it.
  Every other row is governed exactly as before. A weekly declaration the
  sweep did NOT classify (volatile: a crime-incident register declared weekly)
  stays under the policy, which is the control in `test_sched_backoff.c`.
* **While a page_resume or window cycle has a stored position the row is not
  static**: it runs at the policy cadence until the collection has been read
  once, then rests. So the 21 large batch-77 layers need no lift of the
  200-request convention — they read whole over a cycle and rest a month.
* **The stability stretch** (`sched_stable_apply`, `sched_stable_stretch`):
  a static row's COMPLETE read — from the start, to the end, no truncation
  notice — that stored records and changed none (`intel_sink_changed()`, the
  sink's own content-hash comparison) doubles its interval, to at most twelve
  times its base and `$JO_SCHED_STABLE_MAX_SEC` (default a year); the first
  run that changes a record resets it. Persisted as
  `source_sched_state.stable_runs`; the pages show basis `static`.

Measured on the registry (`--schedule`, default policy): 44,848 rows static,
runs a day 573,597 → 398,119 before any stretch. NOT measured: how many
classified rows change within their new interval — that is what the stretch
reads at run time, and a misclassified row costs up to a month's lag, which is
why the volatile list errs wide.

| `tools/dkan_sweep.py` | the DKAN method as a tool (batch 75): `probe` reads a portal's `/api/1/metastore/schemas/dataset/items` and asks each dataset's datastore once (declared count, columns, `record_number`); `manifest` writes the beats and a rejected TSV, keys every row on `record_number` under a validated ascending sort, and with `--page-bytes <probe TSV>` sizes each row's page to stay under 2.5 MB — a wide page is cut short under concurrency on these hosts and the cut is cached. Four CMS portals are built in (data.medicaid.gov is batch 76). `--stale-before <date>` gives a dataset last modified before it a 30-day interval; on a portal marked `app_stores` it rejects development, test and staging copies of application tables by name (`NON_PRODUCTION`) |
| `tools/wfs_sweep.py` | the WFS method as a tool (batch 77): `caps` sends each endpoint of a roots TSV one GetCapabilities; `probe` reads five features of each chosen type as GeoJSON and asks for features 3 and 4 by `startIndex` (then under `sortBy`), so a type that refuses an offset is known before a row is written; `manifest` writes the beats and a rejected TSV, sizes a page so its response stays near 32 MB (from the engine's own bytes per feature with `--page-bytes`, else the sample) with no bound on a run, places point layers (`lon_key`/`lat_key`), and with `--engine-refused` drops servers the engine could not read. `--self-test` is in `make tools-selftest` |
