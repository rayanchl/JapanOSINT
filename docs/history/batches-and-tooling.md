<!-- Dated history moved out of CLAUDE.md on 2026-11-16 (verbatim, unedited): batch numbering, batch measurements, ceilings, CSV delimiter, batch 31 and the Batch tooling table. -->
<!-- CLAUDE.md holds the current rules; where this text contradicts it, CLAUDE.md wins. -->

**And a THIRD branch hit the same renumbering, which is why batch 46 is the
ArcGIS beat.** PR #51 generated it as batch 45 when 44 was the highest
number in the tree; by the time it came to merge, main had merged PR #50's batch
45 AND renumbered its own 45 and 46 to 47 and 48 — so 45, 47 and 48 were all
taken and only 46 was free. `docs/verified-sources-batch45.tsv` was a direct
collision, the same file this rule's own note predicts. Renumbering BEFORE
merging main, rather than after, is what kept it to one pass: the merge then had
no both-added file to resolve. Three sessions have now been renumbered by this,
so treat the check as a merge-time step and not a generation-time one.

The lessons from batches 43–48 that a new batch must not relearn:

* **Ask the endpoint what it SERVES, rather than probing the paths you can
  name.** Batch 42 found this with WordPress route tables and batch 46 repeated
  it on a different family: the tree already reached 195 ArcGIS service roots,
  each by ONE row naming ONE layer, and asking each root for its own directory
  (`?f=json`) found thousands of services — one root alone published 899. The
  method generalises; the family does not matter.
* **Attribution keyed on a HOST is wrong wherever the host is multi-tenant.**
  `services1.arcgis.com` is ArcGIS Online's front for hundreds of unrelated
  organisations, told apart only by a 32-character org id in the PATH, so batch
  46's generator named a Wyoming EMS layer after "Wakayama City traffic accident
  record points". Live endpoint, real records, agreeing counts, false name — and
  no record-counting gate can see it. Key on the whole root, and where the
  publisher cannot be established, name the HOST (a fact about where the data
  came from) rather than guessing whose it is.
* **Classify on what the publisher named the collection.** Inferring `category`
  from COLUMN names filed a bridge layer carrying `FLOODPRONE` under `safety`
  and a power-outage layer under `health`. A column is an attribute of one
  record and says nothing about the whole, and a category is user-visible
  wherever sources are grouped. A guess read off a column is not a measurement.
* **An ArcGIS layer's `objectIdField` and `maxRecordCount` are its own**, not
  `OBJECTID` and not a constant: several batch-46 layers key on `FID`, and the
  published page size ranges from 1,000 to 16,000. `resultOffset` is a record
  OFFSET so `page_size` belongs on it, and a cycling layer needs
  `orderByFields=<oid> ASC` because ArcGIS promises no stable ordering without
  one. **`returnCentroid` works only on POLYGON layers** — ArcGIS says so with
  HTTP *200* and a 216-byte error body, so 18 polyline rows came back
  `PATH_UNRESOLVED` from a rule tested on four layers that happened to all be
  polygons. Polygon rings cost 64x the payload (125 KB -> 8.0 MB per 200
  records) and a centroid 1.7% of that; polyline paths cost 1.3-9.3x, so they
  keep full geometry. Measure per geometry type.

* **A registration count is not a website, and a build is not a registry.**
  A quarter of any official-domain register has no server at the root; and
  `MAX_SOURCES` (`registry.c`, now 131,072) silently dropped 2,392 rows at
  43,453 with a clean build — compare a beat's registration count with its
  table, and run `make registry-floor`, before believing an audit.
* **The engine's measurement outranks the probe, in both directions.** Generate
  a beat with every probe candidate and let `audit_registry_emit.py` decide:
  shared hosting that answers 502/403 to twelve concurrent probes stores its
  feed at six, and a 403 that refuses the engine too is a bot wall. Both
  readings go in the verified TSV. Re-run each FETCH_FAILED once; a row that
  fails twice leaves — and a retry pass a day later recovers a few: 63 of the
  2,724 rows batches 44–46 dropped were alive on 2026-10-19 and are back in
  their beats. **"Never rebuild the binary while an audit runs" is now
  ENFORCED rather than remembered**: `audit_registry_emit.py` copies the binary
  at startup and runs the copy (`--no-pin` opts out). It was a discipline
  nobody can hold for the two hours a 290-row sweep takes — a `make` in another
  shell replaces the file underneath it and every remaining row comes back
  shell `rc=126`, reported as `NO_RUN_LINE`, "the process died before the run
  returned". Measured 2026-10-20: **229 of 290 batch-53 rows read that way**
  from one unrelated rebuild made in the middle, and the output looks exactly
  like a batch of broken sources.

  **And when the GATE and the ENGINE disagree, the upstream can be the answer.**
  Batch 51's audit called `JO53_AGS_GIS_COASTAL_COVERAGE_AREA` `EMITS_NOTHING`
  while a direct `--run` stored 371 of 371 — the dangerous direction, since a
  gate that contradicts the engine is how a working row gets "fixed".
  Reproducing the audit's exact invocation (its `ulimit`, its env, its scratch
  database) showed the cause was neither tool: `gis.charttools.noaa.gov` FLAPS,
  answering HTTP **200** carrying `code=500 "Could not find service. Service
  may be stopped or it may not be configured."` It served 371 twice and that
  twice, inside ten minutes. **Four readings, two outcomes, one endpoint** — so
  reproduce the TOOL's invocation before believing either of them about the
  row, and a single verdict is still not a diagnosis.

  The other 289 of that batch account for themselves in
  `docs/verified-sources-batch53.tsv`: 259 store exactly their upstream count,
  25 cycle because their layer exceeds one cycle's 40,000, and 5 store slightly
  MORE because the discovery-pass count is a day stale and the layers grew
  (`returnCountOnly` re-asked agrees with the engine exactly). **1,706,171
  records stored in one pass** against 25,132,703 the layers declare.

  One of those 259 is a reminder that **`SLOW` means unmeasured, not failed**:
  it had stored 22,000 of 35,204 when the tool's 200s default kill line hit,
  and at 600s it stores 35,204 of 35,204 in 298.8s. A kill line is a property
  of the tool.

  **And a 403 is usually a wall against the default User-Agent, not against
  us** (2026-10-20): of the 523 dropped rows that had answered 403 to the
  engine's client, 495 answered the probe and **491 store their feed in the
  engine** — 11,159 emitted, 11,159 stored — under a declared
  `header1=User-Agent: Mozilla/5.0 (compatible\; JapanOSINT/1.0\; +https://github.com/RCorp/OSINTsaas)`:
  the same identified client with the browser-compatible prefix the walls
  key on, nothing hidden. They are back in their beats (86 UK, 328 FR, 58 IT,
  8 Wikidata, 4 IGO, 7 press) with the agent their hosts were proven under —
  first as a header on each row, since 2026-10-21 as an `HA_COMPAT` line in
  `core/host_agents.def`; the four that refused twice stay out. Try that
  agent before calling a 403 dead.
* **A URL changed after validation is unvalidated** (an unescaped `&amp;`
  made Joomla serve Atom where rows declared RSS), **a well-formed feed with
  zero items is `EMPTY_RESULTSET`**, **a substring count of `<item` counts the
  RSS 1.0 `<items>` container**, and **WordPress declares a comments feed
  beside every posts feed**.
* **A collision is a question**: measure the feed against itself (distinct
  keys, byte-identical surplus) before touching a key. Every collision in
  25,863 feed rows was the upstream's own duplicate; a single page cannot skip.
* **Generator defaults and Wikidata classes are claims**: the builder takes
  category, record type and tags as arguments, and a class Wikidata asserts
  goes in the description, never the name. Titles are unescaped,
  whitespace-normalised and pipe-free; a URL carrying a credential is dropped.
* **The interval follows the measured freshness** of each feed (newest item
  within 3 days → hourly, 30 days → 6 h, a year → daily, else weekly); the
  press stays hourly. **And the scheduler re-measures it** (2026-10-20): the
  four feed batches carry `adaptive_interval=1` (`hpengine.h`, through
  `source_def`), and after every run that WORKED `core/scheduler.c` re-reads
  the newest ISO `published_at` the row has stored and re-buckets it by the
  same rule (`sched_freshness_measure`, persisted as
  `source_sched_state.freshness_interval`, and what the row's
  `effective_interval` then shows). Both directions, bounded by the buckets:
  a parish council that goes quiet drifts to weekly, one that wakes before an
  election is hourly on its next run. An undated feed keeps its declared
  weekly (no evidence, no change) and a refused fetch changes nothing (a 403
  says nothing about how often the upstream publishes). It is opt-in because
  a row's author may have set a cadence the item dates cannot see — a
  forecast feed, a window the row exists to be fresh for.
  `tools/tune_intervals.py` is the authoring-time half of the same rule and
  marks the rows it tunes; `test_sched_backoff.c` pins the bucket, the base
  and the measurement. The operator's system-wide cadence policy (the
  "Cadence policy" section) applies ON TOP of this measurement, never under
  it: `sched_row_interval()` is the one composition.

**Batch 45's method is worth more than its 619 rows.** Every `.jp` host a
registered row already fetched was asked whether it also runs WordPress REST —
the homepage's `Link: rel="https://api.w.org/"` names the root (232 of 245),
a bare `/wp-json` only 13 — then for its post types and one page of each
collection; the tool is `tools/wp_routes_sweep.py`. The same sweep over 5,123
federation-member hosts (chambers of commerce, JA, medical associations, fire
chiefs, welfare councils, co-ops, professional bodies) found 5,678 live
collections on 1,372 hosts, kept in `docs/staging-sources-batch45.federations.tsv`
until they are registered as their own batch.

**Batch 33 is the one batch measured end to end against live upstreams** —
43 supply-chain and package-registry rows
(`collectors/pivot/table/hp3b33_supplychain.c`,
`native/collectors/OSINT_SOURCES_BATCH_33_SUPPLYCHAIN.md`). The environment it
was authored in reaches package-registry hosts and only those, so probe
`--check-filter`, `audit_batch_emit`, per-pivot `--run` and the registry sweep
all ran for real: every row has an emitted-AND-stored reading, and the counts
in its descriptions are what the bodies held. The same is true of the two small
beats that followed it — batch 34's `ndjson` and batch 35's `strings` — which
is why those three carry `docs/verified-sources-batch3{3,4,5}.tsv`. Note what
that environment constrains: `docs/rejected-sources-batch33.tsv` lists the hosts
the policy refused, OSV, deps.dev, libraries.io and ecosyste.ms among them, and
the staging set now at `docs/candidate-sources-batch37.*.txt` (144 rows on 140
hosts when this was measured, 80 after its dedupe) has **zero** hosts reachable
from it, so it stays unprobed.

**Batch numbers 34 and 35 each hold beats from TWO sessions, and the
`verified-sources-batch3{4,5}.tsv` files describe only one of them.** Batch 34
is `ndjson` (1 row, measured) plus `ckanbulk`/`fdsnstation`/`fdsnevent`/
`socratacat` (122 rows, measured 2026-10-20 — see below); batch 35 is `strings`
(4 rows, measured) plus `jpweko` (98 rows, measured 2026-10-20). Since that
day the per-batch TSVs cover every beat of the number, each row saying which
measurement it carries. Nothing collides — the beat names keep
every file, id and table symbol distinct — but a per-batch TSV or note is no
longer a statement about the whole number, so read the BEAT, not the batch.
This is the same hazard the paragraph below is about, hit a second time by the
session that had already renumbered itself out of it once.

**Batch numbers are claimed by whoever merges first, so check before you
generate.** Two sessions authored a "batch 33" on 2026-10-04; the one that
merged first kept the number and the other was renumbered to 34 and 35 at merge
time (ids, table symbols, file names, manifests and every textual reference).
The collision would have made `verified-sources-batch33.tsv` describe one batch
while another batch's headers said that file did not exist. The renumbering
then landed on 34 and 35, which a third session had taken in the meantime — so
the rule is not "renumber once and you are safe", it is **re-check at merge
time**, because the number you picked when you generated may have been claimed
while you worked. The same collision existed in docs: a docs-only STAGING set
of 144 global candidates had been written as `docs/candidate-sources-batch31.*.txt`
after the unrelated `hp3b31_*.c` tables had merged under 31. Once those tables
got manifests of their own, a `batch31.*.txt` glob would have fed both sets to
every gate, so the staging set moved — to 36, which a live-measured batch then
merged under first, and so to **batch 37** (`docs/batch37/STAGING_README.md`,
80 rows kept, 64 rejected as duplicates of the tree into
`docs/rejected-sources-batch37.<beat>.tsv`). **It has since been probed and
generated** — this file said "still not generated into C, still unprobed" for
a fortnight after it was, which would have cost a session a re-probe of a
settled set. Commit `5d5e1f99`: **15 of the 80 pass**, 16 rows measured into
`collectors/pivot/table/hp3b37_{eu,fr,jp,row,us}.c`, 70 rejected into the
per-beat TSVs. Before picking `<N>`:
`git ls-tree -r --name-only origin/main | grep -oE '(batch|hp3b)[0-9]+' | sort -u`.

**Batches 34 and 35 were authored unfetched (2026-10-04, a session whose
network policy allowed only Anthropic APIs, package registries and GitHub) and
MEASURED on 2026-10-20** — probe with `--check-filter`, the registry sweep for
the scheduled rows, `audit_batch_emit.py` with the manifest for the pivots, one
re-run of each `FETCH_FAILED`. `docs/verified-sources-batch3{4,5}.tsv` now
carry every beat of both numbers, one reading per row;
`docs/rejected-sources-batch3{4,5}.tsv` the rows that left.

* **Batch 34: 139 → 122 rows** (`hp3b34_{ckanbulk,fdsnstation,fdsnevent,socratacat}.c`,
  `native/collectors/OSINT_SOURCES_BATCH_34_SPEC_FAMILIES.md`). Rule 4d
  held: 0 `FILTER_IGNORED` across the 24 Socrata pivots. Removed: the three
  FDSN `event/1` rows whose node does not run that service (the batch's own
  review warned of the shape), and 14 CKAN portals that refused twice. **The
  three COLLISION verdicts were skips**: `current_package_list_with_resources`
  orders by `metadata_modified desc` with no sort parameter, so an edit during
  the walk shifts every later page. All 81 surviving CKAN rows read
  `package_search?sort=id+asc&rows=100` with `page_resume=1` now, re-measured
  the same day: Zürich 942 / 942 (was 942 / 926), govdata's 169,254 datasets
  over a cycle instead of its first 2,000 forever.
* **Batch 35: 100 → 98 rows** (`hp3b35_jpweko.c`,
  `native/collectors/OSINT_SOURCES_BATCH_35_JPWEKO.md`): 0 `FILTER_IGNORED`;
  59 store records for the probe entity, 39 answer an honest empty for it,
  two repositories answered 5xx twice and left. JAIRO Cloud's shared hosting
  answers a burst with 5xx — the probe at twelve saw twelve, the engine at six
  saw five — the reason the probe now paces per host.

Three things this branch measured on 2026-10-21 that the readings above predate:

* **A `page_max` of 20 on every surviving CKAN row reads 2,000 datasets a run
  and cycles, and 14 of them do not need to.** `package_search?rows=0` answers
  `result.count` on the same endpoint those rows now read, so the pages each
  needs is arithmetic: 19 portals measured, **792,984 datasets**, 14 needing
  ≤200 pages and now completing in ONE run (opendata.nhsbsa 2,166, Berlin
  2,627, Aragón 2,425, data.ca.gov 4,675 — each its declared total exactly,
  `stored == emitted`), 5 keeping the cycle at a 200-page cost ceiling
  (Hamburg 246,666, geoscience QLD 192,703, govdata.de 169,142). `page_resume`
  stays on all of them: a walk that completes stores no position, so it is a
  genuine no-op. `docs/measured-page-ceilings-batch34-2026-10-21.tsv`.
* **A `page_max` set to EXACTLY the pages the total needs manufactures a FALSE
  truncation notice.** data.ca.gov at `page_max = 47` stored all 4,675 records
  *and* filed "the page ceiling or a cancel stopped the walk" with
  `more_pages_pending: true`: its last page was short (75 of 100, the
  upstream's own end of data) and our ceiling bit in the same breath, which the
  engine cannot distinguish. At 52 the same 4,675 arrive with no notice. Leave
  headroom — a notice that fires when nothing was lost teaches a reader to
  ignore notices, and that is the one thing rule 2's disclosures cannot afford.
* **NOA was removed as "does not run event/1" and it does.** An FDSN
  `nodata=404` means NO DATA MATCHED, not NO SUCH SERVICE, and that parameter
  is in the row's own URL; a 400 can mean the query was too broad. The test is
  `/fdsnws/<service>/1/version`: NOA answers **1.2.4** and refuses an unbounded
  query with 400, so a rolling 30-day window — `starttime={date:%Y-%m-%d:-30}`,
  never a frozen date — stores **1,985 events** where the row stored nothing.
  The row is back. KOERI really has no event service (404 on `version` over
  https and http and on `application.wadl`, while `station/1/version` is 200)
  and ICGC's is deployed but answers "no matching events found" for every
  window including `starttime=1900-01-01`; both stay removed, and both hosts'
  station services were already wired. **Ask the `version` endpoint before
  concluding a service is absent**, and read a status against the parameters
  the row itself sent. The two surviving catalogues were also still
  `orderby=time` (FDSN's newest-first) at `page_max = 20`: ETHZ is `time-asc`
  at 52 now and stores **46,620 events**, exactly the count an offset bisection
  predicted, and SCEDC cycles ascending.

**21 of the 179 stopped dead on the ceiling, and all 21 are now measured and
fixed** (2026-10-21, `docs/measured-page-ceilings-batch34-2026-10-21.tsv`): 19
CKAN portals at exactly 2,000 (20 pages x 100) and the two surviving FDSN event
catalogues at exactly 20,000 (20 x 1,000). **A round number equal to ceiling x
page size is never the upstream's own total.** Their declared totals come to
**792,984 datasets** for the CKAN 19 alone.

Finding them needed a count the row's own endpoint does not publish:
`current_package_list_with_resources` returns a BARE LIST, which is precisely
why 19 rows could sit at 2,000 looking healthy — there was no total in the
envelope for any gate to compare against. `package_search?rows=0` on the same
host answers `result.count`, so the total comes from the upstream itself.
Offset safety was measured too, not assumed, on all 19: stable (the same
offset twice gives the same ids), disjoint, and the offset honoured.

Fixes follow this file's own 200-page split: 14 rows ≤200 pages get a measured
`page_max` (opendata.nhsbsa 2,000 → 2,166, Berlin → 2,627, Aragón → 2,425,
data.ca.gov → 4,675 — each its declared total exactly, `stored == emitted`);
5 rows over 200 get `page_max = 200` plus **`page_resume = 1`**, so the per-run
cost stays at the count this file calls sane and the collection is read over a
cycle. Verified over two runs against one database: `data.gov.ie` 20,000 then
2,881 = **22,881, its declared total exactly**, and run 2 filed no notice
because the cycle completed and cleared.

* **A `page_max` set to EXACTLY the pages the total needs manufactures a false
  truncation notice.** Measured on `data.ca.gov`: at `page_max = 47` the walk
  stored all 4,675 records and filed `"the page ceiling or a cancel stopped the
  walk"` with `more_pages_pending: true`. The last page was SHORT (75 of 100) —
  the upstream's own end of data — but our ceiling bit in the same breath, and
  the engine cannot tell the two apart. At 52 the same 4,675 records arrive with
  **no notice at all**. So leave headroom above the measured need: a notice that
  fires when nothing was lost teaches a reader to ignore notices, which is the
  one thing rule 2's disclosures cannot afford. (The cycling rows' notices are
  TRUE — they really did stop mid-collection — and say where.)
* **FDSN publishes no total, so the catalogue was sized by bisecting the
  offset** — ~20 one-row requests. ETHZ holds ~46,620 events, oldest ECOS-09's
  year-0250 entry; the walk then emitted exactly 46,620, so the probe and the
  engine agree to the record. SCEDC answers at offset 200,000 with a 1987 event
  and times out at 1,000,000, so its depth is recorded as **unmeasured rather
  than absent** and it cycles. Both were `orderby=time` — FDSN's newest-first —
  which is the drift hazard this file names: new events land at the HEAD of the
  collection the walk is reading. Both are `time-asc` now, verified accepted
  per host.

Two review findings from batch 34 that generalise:

* **A Socrata domain's own `/api/catalog/v1` is NOT scoped to that domain.**
  Without `domains=` and `search_context=`, a pivot returns matching datasets
  from every Socrata portal and attributes them to this one — rule 4d's
  confident wrong answer. 64 existing rows already passed `domains=`; batch
  34's 24 did not until review.
* **The FDSN spec defines services; a node runs only some of them.** EIDA nodes
  serve dataselect/station/availability, not event; USGS ComCat and EMSC serve
  event, not station; IRIS retired fdsnws-event. 11 batch-34 rows asking a host
  for a service it does not run were dropped before any probe.

**A CSV delimiter that defaults to comma silently unparsed a working row.**
`lib/hpengine.c` sets `char delim[64] = ","` and does NOT sniff. FDSN's
`format=text` is PIPE-delimited, so batch 31's `FDSN_STATION_INVENTORY` — cited
below as storing 151,303 records — was putting each whole line into ONE cell:
`col1`, `col2`, `col3` and `col5` all resolved to nothing, the title fell back
to the raw line, and no station got coordinates. The record COUNT was real,
which is precisely why it read as healthy for weeks. Fixed 2026-10-04 with
`csv_delim=pipe;csv_comment=#;csv_no_header=1`, and its `id_keys` moved from
`col1` to `col0+col1+col6` because a station code is not unique across networks.
**A row's record count says nothing about whether its FIELDS were parsed** —
check one record's `properties` the first time a non-comma CSV row ships.

**AND IT HAPPENED AGAIN TO 87 ROWS, THROUGH THE OPPOSITE MISTAKE: THEY SAID
`csv_delim = "comma"`** (2026-10-24). The resolver named `tab`, `pipe`, `semi`,
`ws` and `lit:<token>` and took the **first character** of anything else — so
`comma` meant **`c`**. The Japanese crime and accident files these rows read
contain no ASCII `c` at all, so every line became ONE FIELD whose NAME was the
entire header line and whose value was the entire row: 20 columns of offence,
method, police station, municipality, date, hour, place, victim age and lock
status, in one unqueryable cell, with a correct record count on every run.
77 rows in `hp3b25_jppolice.c`, 8 in `hp3b28_jppolice.c`, 2 in
`hp3b25_jpinfra.c`.

**What makes this worth a paragraph rather than a line is that a careful hand
triage of those very rows walked straight past it.** The 2026-09-08 note at the
head of `hp3b25_jppolice.c` works through the collision verdicts, fetches four
of the files, matches the duplicate-line count to the loss exactly, and
concludes "two incidents that match on all thirteen columns are, in the
published file, the same thirteen bytes" — reasoning about thirteen columns
while the engine was reading one. It reached a true conclusion about the FILE
and never asked what the engine had made of it. The cheap check its own
predecessor paragraph prescribes — read one record's `properties` — would have
shown it in a second.

So: **`comma` is accepted now**, a single character is still taken literally,
`lit:` is still how a multi-character delimiter is declared, and a WORD that
names nothing reads as the default comma with a line on stderr rather than as
its first letter. `make lint-sources`' `csv-delim-name` fails the build on the
shape (checked by introducing one: 0 findings clean, 1 and FAILED with
`"kamma"`), and `hptest` 55 and 55b pin both halves on a body containing
neither `c` nor `k`, so either mistake would leave the whole line in one field.

Measured after, through the engine: `JO28_JCG_VESSEL_ACCIDENT_CSV` 19,370 of
19,370 with **22 named fields** a record, the Gifu bicycle-theft file 1,630 of
1,630 with **20**, and both JEPX power-market rows 9,984 and 9,953 complete
with 24 and 14. Every shape notice those rows had been filing about unmatched
title keys is gone, because the keys now match.

**The two JEPX rows then showed the next layer**: with their fields finally
readable, `id_keys = "受渡日"` is the DELIVERY DAY on a file of half-hour slots
— a dimension, kept honest only by the content hash, which means an upstream
price CORRECTION would have landed as a second row instead of updating the
first. `受渡日+時刻コード` and `年月日+時刻コード` are 9,984 of 9,984 and 9,953
of 9,953. A delimiter fix is not the end of a row's repair; it is the first
time anyone can see the row.

**AND THE SAME FILES NEEDED A SECOND, INDEPENDENT FIX: `occurrence_rows = 1`.**
Once the columns were readable the collision came back smaller and real — 1,615
of Gifu's 1,630 — because **a register of EVENTS whose columns are all
categorical publishes two different events as the same bytes.** Three bicycles
taken from one parking area in Ōgaki on 2024-05-17 at 12:00, all unlocked,
victims in their twenties: three crimes, one row in the database. Japan Coast
Guard's file has one tuple appearing **forty times** — forty pleasure-boat
drift incidents in September 2018, in harbour, mooring failure, under typhoon
conditions.

The guard's content hash is exactly right for a CATALOGUE — `sec-nga-tod`
serves one product 14 times byte for byte and storing it once is real dedupe —
and exactly wrong here. **No record count can tell a catalogue from an
occurrence register**, so the row's author declares which it is
(`hp_source.occurrence_rows`, `hptest` 54–54e). The flag keys a repeat on its
occurrence number WITHIN the file, which is a fact about the published document
and not an invented identity; the first of a group keeps the uid it already
had, so turning it on adds rows and re-keys none. 85 rows carry it — every
HP_CSV row in those two files, because the flag states what the FILE is rather
than what one sampled run showed.

**That reverses the September decision, and the argument is in the file rather
than silently applied.** Its objection was that distinguishing the rows would
mean fabricating an identity; its own last paragraph is the answer — "the
incident count is therefore the EMITTED number, not the stored one, and the run
line prints both". A run line is not what anyone queries. Rule 2 says what was
left unused is reported AS DATA, and here it was not even that: the database
held fewer crimes than the police published, with nothing in it saying so.

**Batch 31 has now had its `--check-filter` run (2026-10-06), and 65 rows
failed it.** All 360 rows of `docs/candidate-sources-batch31.*.txt` were probed
live; the full result is `docs/probe-sources-batch31.tsv`. 51 PASS. Sixty-five
came back `FILTER_IGNORED` — the upstream takes the entity parameter, ignores
it, and returns the same collection for a real entity and for one that cannot
exist — which rule 4d calls a confident wrong answer and this file calls fatal.
They were REMOVED (registry 18,643 → 18,578, both floors re-recorded), after two
were confirmed by hand first, because 65 live sources is not something to delete
on one tool's say-so: `UK_INSOLVENCY_INDIVIDUAL` answered 9,213 bytes for a real
surname and 9,203 for an impossible one; `KE_BRS_BUSINESS_SEARCH` 348,130 and
348,402. The lesson generalises past batch 31: **65 of 360 means roughly one
entity pivot in six was answering about the wrong thing**, and nothing but
`--check-filter` can see it.

The rows that failed for other reasons — 146 HTTP_ERR, 39 UNPARSEABLE, 31
NET_ERR, and the rest — were NOT removed. One probe is one reading and those
verdicts can be transient, a user-agent or a bad afternoon, whereas
FILTER_IGNORED is a property of the endpoint's query handling. They disclose
themselves now instead; see the fetch-failure notice under rule 1.

**Rules 4 and 4b are now measured too (2026-10-11), and the tool you pick
decides whether the answer means anything.** `docs/emit-sources-batch31.tsv`
holds it: of the 295 live rows, **53 OK** (they fetch and store real records
for their probe entity), 99 `EMPTY_UPSTREAM` — which is not "broken", the
endpoint answered and held nothing for that particular entity — and 48 404s,
42 403s and 37 transport failures. The 65 `UNREGISTERED` are exactly the 65
removed above, which is also the proof the removal was complete.

**Use `audit_batch_emit.py` with the MANIFEST for pivot rows, never the
registry sweep.** `audit_registry_emit.py` runs every row with no entity, so
it reported **268 of these 295 as EMITS_NOTHING** — a verdict about sources
that had never been asked anything. The sweep has a `NEEDS_ENTITY` verdict for
exactly this and it could not fire, because an on-demand pivot asked with no
entity returned SILENTLY from `hp_run`: the run line read
`records=0 0ms stored=0`, byte-identical to a row that went and found nothing.
The engine says it now and the sweep matches on it.

Nothing is removed on that reading. One probe is one reading, 403 and 404 can
be a user-agent or a bad afternoon, and each of these rows now files a
collector-fetch-failure record naming its status. The 27 scheduled rows were run on
2026-10-02: 13 store real records (FDSN 151,303; Safecast 30,000; Sejm 15,000;
USGS NWIS 53,789 before the audit timeout …) and 14 need an API key and store a
"gated" notice saying so. Ten rows were removed when the branches merged: seven
dead endpoints (400/401/404 on every run) and three that re-fetch what an
existing collector already reads. See
`native/collectors/OSINT_SOURCES_BATCH_31_GOV_PUBLIC_SURVEILLANCE.md`. Treat
those pivots as registered, not proven, until they are verified.

Batch 31 was hand-written and had no manifest, so no manifest-driven gate could
reach it — and the command its own headers gave instead,
`audit_registry_emit.py --match hp3b31`, measured nothing: **`--match` is a
regex on SOURCE ID, not file name**, and no batch-31 id contains `hp3b31`.
Zero rows selected reads exactly like a clean sweep. Its 16 manifests
(`docs/candidate-sources-batch31.<beat>.txt`) were reconstructed from the C on
2026-10-05 and proven by round trip (360 rows regenerate with 0 field
mismatches); the C stays the maintained copy. Reconstructing them found
`EU_VIES_VAT_VALIDATION` unable to form a valid request for any entity (removed;
`corp_identifiers.c` already does VIES correctly), `JP_NTA_INVOICE_ISSUER`
stripping the `T` the API requires, three Socrata pivots without `domains=`, and
four rows that stopped at page 1. With network:

```sh
cd native
python3 tools/probe_hp_batch.py ../docs/candidate-sources-batch31.*.txt --check-filter
python3 tools/audit_batch_emit.py ../docs/candidate-sources-batch31.*.txt --bin ./bin/japanosint --jobs 6
```

`key_env` rows need the key set (the probe sends `{key}` literally) and
`post_body` rows need `audit_batch_emit.py` (the probe only GETs).

Three verifier/engine traps that pass exposed — check for them before trusting
any "verified" number:

* **Non-ASCII URLs.** `urllib` puts the URL in the request line, which must be
  ASCII, so a CKAN `?q=防災` died inside `fetch()` and was logged as a dead
  endpoint. 196 live sources were being discarded by that alone.
* **Empty result sets.** `{"total_count":0,"results":[]}` used to count as
  `json-object`/1 item and PASS — a source verified live that emits nothing on
  every run, forever. Now `EMPTY_RESULTSET` (172 rows across the two batches).
* **Two-level envelopes.** `lib/jsonlist.c` descended one level looking for a
  label; OpenDataSoft puts the title at `metas.default.title`, so every ODS
  catalogue record was dropped as unlabelled despite carrying a real title and
  licence. The envelope list now takes dotted paths.


## Batch tooling

New sources are AUTHORED as a pipe-delimited manifest and scaffolded, not
hand-written: `docs/candidate-sources-batch<N>.<beat>.txt` goes through the
probe/exclusion/reachability gates below and then through `gen_hp_batch.py`,
which is how a beat of 100+ rows gets written at all.

**After a beat ships, the C is the maintained copy and the manifest is the
record of how it was probed.** That is a correction of what this file used to
say ("the manifest is the source of truth; edit the manifest"), and it is a
correction to match reality rather than a change of policy: measured
2026-09-11 across every batch manifest, **48 of 79 beats already differ from
what their manifest generates — 62,461 lines** — and the direction is always
the same. The C holds `id_keys = "公司代號+姓名+職稱"` with the live counts
that proved it (27,528 rows, 26,789 distinct triples); the manifest still says
`公司代號`, the key that lost 97% of them. The manifest format has nowhere to
put that evidence, and a repair without its evidence is unreviewable.

So: **regenerating a shipped beat reverts verified repairs.** Both generators
now refuse to overwrite an existing file and report how many lines would have
changed; `--force` is for the case where the manifest really is the newer copy
(a whole beat re-authored), and a `diff` is the answer every other time. Mirror
an opts change back into the manifest when it is cheap — it keeps the probe
gates honest for a future re-probe — but never at the cost of the comment that
says why.

| tool | what it enforces |
| --- | --- |
| `tools/manifest.py` | THE manifest parser — line split, field count, and `opts` resolution — imported by every tool below. It is one file because it used to be seven, and they disagreed: see rule 4c |
| `tools/probe_hp_batch.py` | proof of life: 2xx, parses in its declared mode, ≥1 real record. Honours each row's own headers, handles JSON/CSV/XML/HTML, rejects empty result sets, HTTP-200 refusals, one-element error arrays and bot-wall challenge pages. A **declared `array_path` is resolved and judged** — it used to hunt for the densest array and once counted a response's own 252-key *schema block* as records, passing a row whose result set was empty. **`--check-filter`** additionally asks each pivot row about an IMPOSSIBLE entity and fails it `FILTER_IGNORED` when the answer is the same size — see rule 4d. Both answers are judged by the same counter (XML/CSV/HTML/xlsx/`array_path` aware); a comparison that could not be made is `FILTER_UNCHECKED`, never PASS. It waits each row's own `timeout_ms`, renders `{date:}` tokens and matches keys case-insensitively, as the engine does. **Paced per host** (2026-10-20, `--host-gap-ms`, default 1000): one request per host per gap across all workers, a 429 or `Retry-After` widening that host's gap for the rest of the run — the probe used to put every worker on one shared host at once and then report ITS OWN burst (502s, 403s) as the row's verdict. Rows on distinct hosts are not slowed |
| `tools/tune_intervals.py` | the authoring-time interval rule (newest item ≤3 d → hourly, ≤30 d → 6 h, ≤1 y → daily, else weekly), applied from the `newest <date>` each feed row's description records, and `adaptive_interval=1` so the scheduler keeps re-measuring it |
| `tools/feed_batch_tsv.py` | assembles `docs/verified-sources-batch<N>.tsv` (the probe's AND the engine's reading per shipped row) and `docs/rejected-sources-batch<N>.tsv` (every candidate that did not ship, by stage) from a feed batch's per-beat artefacts |
| `tools/feed_collision_check.py` | measures a feed row's COLLISION verdict against the feed itself — distinct keys, repeated keys, byte-identical surplus — so a collision is read as the upstream's own duplicate or as a wrong key, never guessed (rule 4b) |
| `tools/feed_reclassify.py` | re-fetches rows whose URL changed after validation and rewrites kind/opts/description from what the server serves NOW (the `&amp;` lesson) |
| `tools/manifest_repair_rows.py` | re-joins manifest rows a multi-line field split, and names the ones still malformed |
| `tools/discover_feeds.py`, `tools/build_feed_manifest.py`, `tools/wd_harvest.py` | the discovery half of batches 43–48: a register of official domains (or a Wikidata class per country) → each root fetched once → declared/linked feeds validated live and written as manifest rows |
| `tools/batch_exclusions.py` | no duplicate id or endpoint against the existing tree or within the batch (normalising `{q}` and `%s` to one form; `.portal` is documentation and is excluded). Sees **runtime-composed** endpoints too — it resolves string macros, joins adjacent literals, follows `#include "*.inc"`, and matches a `%s` URL family on its layer/dataset NAME. Pass **`--bin ./bin/japanosint`**: without it the id set is a regex approximation (4,754 of 13,193) and it says so |
| `tools/audit_batch_pagination.py` | a paged endpoint declares `page_param` or `next_path` — read from the parsed opts, not as a substring of the whole field |
| `tools/audit_batch_reachable.py` | rule 3 above. A row whose opts are ambiguous is reported UNVERIFIABLE, never "never runs" |
| `tools/audit_url_limits.py` | the seventh discard shape — a record limit asked of the UPSTREAM in a URL, with no paging to follow it. Read, not gated: 70 narrow candidates as of 2026-10-20 (103 when written, 89 after the 2026-10-11 pass), and a limit on a ranked pivot is legitimate |
| `tools/audit_cycle_health.py` | whether a `page_resume` row can actually ADVANCE its cycle. Three outcomes, one healthy: `CYCLING` (a position was stored), `COMPLETE` (the walk ended and cleared it — the measured no-op that makes page_resume safe to apply broadly), `STUCK` (a page failed, so no position was stored and the next run re-reads the same slice; the collection past that point is unreachable). Found as the generalisation of the ENA shape. It reports the failing page's STATUS and URL rather than a bare verdict, because a 400 naming a parameter is a property of the endpoint while a 429 is one reading. Walks to the real ceiling rather than probing shallow — the failure can be at any page — so it costs ~20 requests a row. Reads the `page_resume` rows out of the C, which is the maintained copy |
| `tools/audit_idkeys.py` | rule 4b's quietest shape: an `id_keys` naming a field the upstream does not send, which the engine answers by content-hashing every uid — so the row stores its records and a REVISED record lands as a new row instead of an update. One request per row, no database: one page, the first record flattened as `hp_json_flat` flattens it, each token resolved as **`hp_flat_get`** resolves it — exact flat key, else any key whose LAST dotted segment matches case-insensitively. Mirroring that fallback is the whole job: without it the check indicts most of the ArcGIS and GeoJSON fleet (its first version reported 35 rows and 30 were its own fault). It does NOT answer whether the key is UNIQUE — a key that exists and is a dimension loses records just as silently, and that is the registry sweep's COLLISION verdict. Rows come from the C, HP_JSON only, entity/date-token URLs skipped; `--all` drops the `page_resume` restriction |
| `tools/audit_page_ceiling.py` | which scheduled rows stop at the PAGE CEILING, and how many pages their own upstream says they need. Probes SHALLOW (`--probe-pages`, default 3) and then does arithmetic, because the engine's truncation notice already carries the only number that settles it: a `records_available` whose basis is "upstream declared this total". `CEILING_DECLARED` is measured (pages_needed = total / page_size, the page size derived from the probe when the row declares none); `CEILING_UNKNOWN` means the upstream publishes no total and only a full walk can size it, which is a decision to take deliberately, not a finding. Reads `collector-fetch-failure` too, so a 429 is `FETCH_FAILED` and not "this source returns nothing" |
| `tools/audit_cycle_advance.py` | which `page_resume` rows can never advance. Runs every cycling row through the real binary under **`JO_PAGE_MAX=2`** (which brakes a declared `page_max` too since 2026-10-22: `jo_page_max_for`, hptest 40f) and reads the truncation notice back: `STUCK` (page 2 refused with a 4xx that is the endpoint's — re-point the paging), `CUT` (transport/5xx/429/wall — re-run, then a hostgate gap), `ADVANCES`, `COMPLETES`, `FETCH_FAILED`, `NEEDS_ENTITY`, `SLOW`. The engine has disclosed the stuck shape per run since 2026-10-18; this is the first thing that READS the disclosures across the registry. `--from-tables collectors` takes the ids from the C, `--ids-file` for a re-run |
| `tools/audit_page_param.py` | rows whose URL already binds their own `page_param`. The engine used to APPEND (`…&pagina=1&pagina=2`) and a server binding the first occurrence then served page 1 for the whole walk — N pages emitted, one stored, `rc=0`. Fixed in `hp_url_set_param` and pinned by `hptest` "9f-bis"; the lint stays because 103 of 1,431 paged rows are that shape and their paging depends on the replacement being right |
| `tools/audit_page_two.py` | whether page TWO actually returns something different from page 1 — the one question no record count asks. Page 1 is the row's URL as written; page 2 is that URL with the row's own parameter advanced the way `hp_url_set_param` advances it. `SAME_AS_PAGE1` is THE finding (an upstream that takes a page parameter and ignores it answers every page with page 1: N pages emitted, one stored, `rc=0`), `REFUSED` carries a remedy classification, and `PAGE1_IS_ALL` is the benign majority. **`LOCAL_EGRESS` is a verdict about THIS ENVIRONMENT and never about a source** — see the note below on what the first run did to itself. Full run: `docs/page-two-2026-10-20.tsv` |
| `tools/discover_search_endpoints.py` | where a stale SEARCH path went, asked of the HOST rather than guessed: its own search form with the field names a pivot must send, its API/developer links, its declared sitemaps. Batch 42's and 46's lesson one level over. **Read, never gated, and a candidate is not a fix** — of the eight it found for B2's 44 rows that answered 200 with a plausible page, SIX ignore the query parameter (`docs/b2-path-stale-triage-2026-10-21.md`). Everything it finds goes through `--check-filter` first |
| `tools/xhr_discover.py` | the JSON behind a page that only renders in JavaScript (DSpace 7 Angular repositories, jail rosters, register SPAs): loads each page ONCE in headless Chromium (Playwright, WSL user install; setup in its docstring) under the agent `core/host_agents.def` gives the host, else `JO_USER_AGENT`, and lists every JSON/XML/CSV response with its method, body, status, the non-browser request headers it carried, and `tools/hpjson.py`'s reading of it (densest record array, sample keys, the title/id `hp_pick_s` would take), ranked by record count and whether the request carries `--query`'s term. `--verify` replays the top endpoints with **curl** under the API host's own engine agent — the reading that counts, since the engine runs no browser. Read, never gated, adds no row; a document that is a challenge/wall (the engine's vocabulary, read on the server's bytes, scripts excluded) is reported and skipped. No stealth, no clicking, no typing |
| `tools/audit-harness/pivot_sweep.py` | the ENTITY PIVOTS, which the scheduler never runs and the registry sweep therefore never executes: each row of `--list-pivots` called once through `--dispatch` under ASan + UBSan (`make sweep-san`), in its own process, against a fresh copy of a warm template DB, one call in flight per upstream host. JSONL out: the dispatcher's verdict and the numbers it was decided from, what the scratch DB holds, every sanitizer report by first in-tree frame. `rejudge` replays a recorded sweep through `osint_rejudge()` with no network and prints what changed; `run --probe-shapes` offers every unlabelled pivot that refused its sample eight entity shapes. Makes real requests and is not in `make unit`; its `--self-test` is in `make tools-selftest`. See "Pivot sweep under sanitizers" below |
| `make lint-sources` / `use-after-delete` | a `jo_sv()` string — a pointer INTO its cJSON tree — used after `cJSON_Delete()` of that tree. UNBASELINED: six when written (2026-12-04), all in a closing log line, two of them in SCHEDULED feeds that read freed memory at the end of every run; zero now. A narrow reader (one child-node hop, one alias, six lines, stops where control leaves), not an analyser |
| `tools/audit_batch_emit.py` | rule 4 below: runs each MANIFEST row through the real binary and reads back `emitted N of M`. `--timeout S` moves the kill line; a run that hits it is **`SLOW`**, carrying its partial counts — unmeasured, not failed. Each run gets a scratch DB from a warm template (it used to write the developer's live DB), and it exits non-zero on UNREGISTERED, UNPARSEABLE, NO_RUN_LINE or when nothing was measured |
| `tools/audit_registry_emit.py` | rule 4 **and** 4b for the whole REGISTRY, manifest or not — `--list-sources` is the source list, so nothing registered can hide. Measures emitted *and* stored, per run, against a fresh copy of a warm template DB. `--scheduled`/`--match`/`--only`/`--ids-file`, `--jobs`, `--timeout`, TSV out, `--resume`. A MAINTENANCE POD is reported `POD` and not run (2026-10-22): a collector whose name begins with `_` writes its own tables and nothing to `intel_items` by design, so the first registry-wide sweep reported eight of them — the embedding backfill, the translator, the camera stills lane, the vector indexers — as EMITS_NOTHING, which is this tool making the very confusion that verdict exists to expose. **`GATED`** is the same correction for a key-gated row (2026-10-23): it stores one `collector-status-notice` naming the env var it needs — rule 1's gated note — and until the database read mirrored the ENGINE's definition of a notice (`collector-%-notice` plus `collector-fetch-failure`, not a copied list of three kinds) the run line counted that row as a notice while this tool counted it as a RECORD, and the verdict was `SINK_MISMATCH`: "a collector emitting under another id, or a bug", about two rows behaving exactly as designed |
| `tools/diagnose_emit_keys.py` | why a row emitted nothing, and which `title_keys`/`id_keys` fix it |
| `tools/cleanup_stale_uids.py` | the rows identity fixes left in an OLD database: a plain-key row whose qualified siblings now hold the same record (the keyqual collectors and FRA), and wayback_jp's captures from before digest+timestamp+URL. Reports by default. `--delete` removes, in one transaction, only rows whose replacement is proven to exist and that nothing references. `--self-test` runs it on a scratch DB (also from `make unit`) |
| `tools/wp_routes_sweep.py` | the WordPress method as a tool: `sweep` asks each host for its REST root (the homepage's `Link rel="https://api.w.org/"`, else `/wp-json`), its post types and one page of each collection, writing routes.tsv/probe.tsv; `manifest` turns probe.tsv into host-type beats and a rejected TSV. Hosts are normalised (`www.` dropped, one row per REST root) because `funq.jp` and `www.funq.jp` reached the same site and only `batch_exclusions.py` noticed |
| `./bin/japanosint --host-agents` | the per-host User-Agent table (`core/host_agents.def`) as the engine resolved it: host, agent kind, the agent string, and the extra headers an `HA_BROWSER` host gets. The probe reads the same `.def`, so what it prints is what both send |
| `./bin/japanosint --discover-feeds <sites> [--jobs N]` | RSS/Atom autodiscovery in C (`core/feeddisc.c`, `test_feeddisc`): reads each homepage's own `<link rel="alternate">` declarations (relative hrefs resolve against the URL asked for, so a homepage redirecting to a squatter's domain yields nothing), skips WordPress comment feeds, decodes `&amp;`, then fetches every feed through the engine's HTTP client — same agent, per-host overrides and pacing — and prints a TSV verdict per feed: `PASS`, `TAKEOVER_SUSPECT` (gambling/pharma phrases or an unexpected script in the item titles — a question for a human, not a verdict), `REGISTERED` (any source's portal or hp row URL), or the failure. No database |
| `tools/gen_hp_batch.py` | manifest → C, one table per beat, `--prefix`/`--batch` so batches never collide — but the batch NUMBER is yours to keep unique: main shipped a batch 32 while a branch was open with its own, both created `docs/verified-sources-batch32.tsv`, and renumbering the branch to 33 after the fact meant touching the manifest, both TSVs, the table, its array name and two batch citations that had landed in `lib/hpengine.h` and `core/hostgate.c`. Rejects duplicate opts, non-integer int opts, and an opt whose value **swallowed the next one** through a stray `\;`. **Its opt table is a THIRD place a new engine field has to be added**, and it is the one that gets forgotten: `page_resume` reached the engine and 533 rows of C without reaching here, so batch 46 — the first batch to need it — had every such row rejected as an unknown opt. `page_walk` had been missed the same way before it. When you add an `hp_source` field, add it to `STR_OPTS`/`INT_OPTS` in the same change |
| `tools/audit_manifest_drift.py` | how far the shipped C has moved from its manifests, ROW by row: each manifest row rendered with `gen_hp_batch.emit_row()` and compared field by field with the row of the same id in the C (comments stripped; an omitted `mode`/`want` is its zero value). `SAME` / `DESC_ONLY` (prose) / `ANNOTATED` (only `lang`) / `DRIFTED` / `NOT_IN_C` / `UNRENDERED`. Read-only. 2026-12-07: 4,981 DRIFTED in 140 beats before the mirror below; 0 after |
| `tools/mirror_c_to_manifest.py` | the "mirror a change back into the manifest" step of this section, done for every row at once: rewrites each DRIFTED/ANNOTATED manifest LINE so `emit_row()` renders the C's behaviour (url, mode, want, category, portal, record_type, tags, every known opt, header1..3); prose columns and doc opts untouched; an expression, a `|` or newline in a value, or a field the generator cannot emit is reported, never written. Never touches the C. `--dry-run` first. Re-run `audit_manifest_drift.py` after |

| `tools/ckan/` | the CKAN datastore pipeline that built batches 75-83 (129,992 tables): enumerate every datastore-active resource of the portals the registry reads (`package_search` to the end of each catalogue), probe one `datastore_search` each, generate `hp3b<N>_ckan_*.c`, find duplicates (same title: `ckan_dupcand.py` + `ckan_dupcheck.py`; any title: `ckan_dupcontent.py` over `ckan_fullscan.py`'s head and tail digests), write the verified TSV and the removal evidence, and check paging to the end (`ckan_paging_check.py`). Requests go through `jo_http.py` (the engine's agent, `jo_tls.py`) paced per host; every step works in `$CKAN_WORKDIR` and resumes. `ckan_gen.py` reproduces batch 83's three files byte-for-byte from the probe readings. `tools/ckan/README.md` has the order and the commands |


## Added on main, 2026-11-14 to 2026-11-29

<!-- Appended verbatim at the 2026-11-29 merge of origin/main: what main added or changed after the fork point 152a492b. Base-file positions in each marker. -->

<!-- main hunk (diff 1011a2724,2824) -->

  **AND THE SAME LEVER, ON THE SAME-LOOKING CLASS SIXTEEN DAYS LATER,
  RECOVERED FOUR ROWS OF 738** (2026-11-05,
  `docs/http403-agent-sweep-2026-11-05.{md,tsv}`). The complete registry
  sweep left 738 rows measured at HTTP 403 and the paragraph above named the
  remedy, so all 555 hosts behind them were walked through the whole ladder.
  **304 hosts (404 rows) refused ALL FIVE agents**, the browser profile
  included; **214 (295 rows) answer the ENGINE agent again** — the 403 was
  nine days stale, and a sample of 20 run through the engine stores records on
  17, so ~250 rows were recovered by elapsed time and nothing else; 20 only
  ever answered with an egress-shaped failure and are unmeasured from here;
  and 17 "recovered" on one reading. **Re-measuring those 17 twice each left
  6, and the ENGINE then left 4.** Three lessons, each of which cost a wrong
  change that was nearly made:

  * **Re-ask with the ENGINE agent before writing any entry.** 8 of the 17
    were the host FLAPPING, not the agent working. Going straight to
    `HA_COMPAT` would have "recovered" 214 hosts and written 214 permanent
    table lines that do nothing.
  * **The probe and the engine disagree, and the engine wins** — this file's
    own rule, met head-on. `www.rakuten-bank.co.jp` answers 200 to
    `HA_CONTACT` twice through the sweep's client and **403 to all four agents
    through `--run`**, because the hosts in that block judge the engine's
    `Accept`/`Accept-Encoding` headers and not the agent alone. Measure a
    candidate through `--run` before writing it down.
  * **A 403 class is not one thing.** 54 of 60 refusing hosts sampled are
    Cloudflare and 52 serve a JAVASCRIPT CHALLENGE, which no agent and no
    pacing reaches — so the engine's standing 403 remedy ("a credential or a
    User-Agent it is not sending") was aiming 404 rows at a knob that cannot
    move. `lib/hpengine.c` names that shape now, and the marker had to be
    MEASURED rather than guessed: `cf_chl_opt` is in 45 of 50 walls and 0 of
    the 6 confirmed agent recoveries, while the obvious
    `cdn-cgi/challenge-platform` is in 46 of 50 **and 1 of the 6** — Cloudflare
    injects that script into ordinary error pages, and `www.salemcountynj.gov`
    serves a plain 1,901-byte 403 carrying it whose feed the agent minus
    "collector" fetches 200. Keying on it would have told the reader not to try
    the one thing that works. The engine's OWN existing markers measured **0 of
    50**, so the wall went unnamed even on the 200 path the detector covered —
    a second, independent defect. `hptest` 59–59d, 59c being that false
    positive pinned as a control.

  So: **a remedy that worked on one cohort is a hypothesis about the next
  one.** Both paragraphs are kept, each with its date and its numbers, because
  the first is not wrong — it is a measurement of a different population.

  **AND THREE WEEKS LATER THAT REMEDY RECOVERS NOTHING, WHICH IS WHY IT WAS
  SAMPLED BEFORE 555 HOSTS WERE BISECTED** (2026-11-11,
  `docs/refused-403-sample-2026-11-11.tsv`). The engine's own fetch-failure
  remedy still says to check "a User-Agent it is not sending", and 738 rows of
  the 2026-10-25 sweep carry it. The 731 of them that still exist sit on **555
  distinct hosts, 503 of them carrying a single row**, so the 2026-10-20 shape
  — one concentrated population, one agent line, 491 rows back — could not
  apply, and bisecting 555 hosts to buy one row each 503 times is not a
  measurement anyone should pay for. 40 hosts were sampled instead (the 10 with the most rows plus 30
  from the single-row tail) and walked up `core/host_agents.def`'s own ladder:
  the engine agent, the agent without "collector", a bare `JapanOSINT/1.0`, the
  `Mozilla/5.0 (compatible; …)` compat prefix. 160 requests.

  **0 of 40 recovered under any rung.** 12 answered 200 to the FIRST rung —
  their 403 was transient and nothing needed changing — and the 27 that
  refused all four refused identically on all four. So **no `HA_COMPAT` line
  was added**, which is the deliverable: the rate, written down, in place of
  503 bisections.

  The one apparent recovery is why the raw readings are kept per rung.
  `www.icmatteotti.edu.it` reads `000 200 200 200`, which looks exactly like a
  rung-1 refusal that an agent lifted — and `000` is a TRANSPORT failure, not a
  refusal: nothing was refused and no agent fixed anything. It is labelled
  `TRANSPORT_THEN_200` rather than counted.

  **What the 27 hard refusals are: 22 Cloudflare challenges, 4 plain 403s, 1
  Cloudflare 1005 IP block** (`cf-mitigated`, the interstitial's own wording,
  and a 16-byte body for the IP block). A challenge is the bot wall rule 1
  already names, whose remedy is the agent TABLE and not pacing — and the
  measurement says the table does not reach these either, because current
  Cloudflare is not keyed on the agent string at all. That is a finding about
  the remedy, so **the remedy text is the thing to fix, not the rows.**

  **And the classifier got 27 rows wrong first, from reading the wrong
  column.** The map of host → URL was built with `$1"\t"$NF`, and the last
  field of that TSV is the NOTE, not the url — so every curl was handed prose,
  returned nothing, and fell through to the `PLAIN_403` default with an empty
  `server`. It was caught because two hosts already confirmed by hand as
  Cloudflare came back `PLAIN_403`: **a classifier that disagrees with a
  reading you already took is reporting on its own input.**

  **Then the 738 were re-read through the binary, and 299 simply worked**
  (`docs/refused-403-recovery-2026-11-11.tsv`): **299 OK storing 16,615
  records**, 428 still FETCH_FAILED (414 of them 403), 3 EMITS_NOTHING, 1 SLOW
  — **40.9% of a 403 population was transient**, with no code change at all.
  Seven of the 738 are not in the file because they no longer exist: they are
  feed-format twins this branch retired, so a sweep's id list goes stale too.
  One probe is one reading, at the scale of a whole verdict column, for the
  third time in this file.

  **Reading what the recovered rows STORE is what paid for the pass.** The top
  two were clean (2,355 real Japanese association titles; 2,273 corporate
  news-release titles). The third, `au-asic-registered-auditors` at 2,002, had
  every one of its 2,000 records titled `registry-record _id` — the
  `FAA_NNUMBER_REGISTRY` lesson, and it opened the 13-row detail-hop family
  recorded under rule 2.

<!-- main hunk (diff 2661a4653) -->
| `make lint-sources` / `feed-format-twin` | two rows reading ONE feed under two format spellings (`?type=rss` beside `&type=atom`, `/feed/` beside `/feed/atom/`). 693 groups / 1,391 rows when it was written, retired to zero, so it is UNBASELINED and any new one fails. It exists apart from `dup-endpoint` because that check could not see this for two independent reasons: it groups host+path+QUERY textually, and it only reports an endpoint shared by 2+ FILES while every group sat inside one file. A publisher that really serves different content under two spellings says so with a `feed-format-twin-ok:` marker |

<!-- main hunk (diff 2668c4660) -->
| `tools/audit_batch_emit.py` | rule 4 below: runs each MANIFEST row through the real binary and reads back `emitted N of M`. `--timeout S` moves the kill line; a run that hits it is **`SLOW`**, carrying its partial counts — unmeasured, not failed. **`--file-limit MB` is the OTHER kill line** (2026-11-12): it caps a run's writes through `tools/jo_ulimit.py`'s measured block size, a run that hits it is **`SIZE_CAPPED`**, and the verdict is necessary rather than cosmetic — this tool reads no database, so such a kill used to fall through to the FATAL `NO_RUN_LINE` and blame the batch for a limit the tool imposed. Each run gets a scratch DB from a warm template (it used to write the developer's live DB), and it exits non-zero on UNREGISTERED, UNPARSEABLE, NO_RUN_LINE or when nothing was measured |


## Added on main 2026-12-01 (merged 2026-12-04, verbatim added lines)

**The registered count is 111,604** (2026-12-01, `make source-count` on the
merge with main's 111,256, the binary's registry agreeing with 0 duplicates,
0 dropped and 0 never-runs, both floors re-recorded): 111,256 plus 349 rows
that batch 69 had held back as unclassified, less `CA_CORPORATIONS`, a second
reading of the endpoint `CA_BUSINESS_REGISTRIES` now reads
(`docs/removed-sources-2026-12-01-duplicate.tsv`). Five open items were closed
in that pass:

* **The 382 staged Japanese WordPress rows were classified BY HAND**, from each
  of the 97 hosts' own WordPress site name and homepage title
  (`hp3b69_jpstaged.c`, the hand rows in `docs/batch69-host-classes.tsv`). 346
  are registered, each naming its publisher's batch-69 collector; 74 sit under
  the residue collector `hp3b69_jpother` where the host names a body but not
  its type. 36 are rejected: 8 taken-over or spam domains, 3 shops, 6
  placeholder `posts` collections. Engine reading: 334 store records; 15 on
  three hosts failed twice and are kept marked down (rule 1b). The 3 worldwide
  feeds are registered in `hp3b69_wwstaged.c`.
* **Overpass `remark` is read** (`overpass_doc_runtime_error`, lib/overpass.c,
  `test_overpass_remark.c`). A failed query answers HTTP 200 with
  `"remark": "runtime error: Query timed out in \"query\" at line 1 after 2
  seconds."` or `"runtime error: Query ran out of memory …"` and an empty
  `elements` (wording measured on maps.mail.ru, Overpass API 0.7.62.4); a
  syntax error is an HTTP 400 HTML page. Only a remark beginning
  `runtime error` is a failure. maps.mail.ru is the fifth mirror: the only one
  that answers from this container, it flaps (504 on two reads of three), and
  it served the engine end to end (`national-parks`, 14 records) with
  `JO_OVERPASS_TOTAL_MS` raised so the walk reached it — the default 300 s
  budget is spent on the four mirrors before it when they time out.
* **`CA_BUSINESS_REGISTRIES` is re-pointed, not re-keyed.** Its host
  `searchapi.mrasservice.ca` is gone from public DNS, so the suspected
  comma-for-plus key was never measurable there. The successor is
  `ised-isde.canada.ca/cbr/srch/api/v1/search`: `q=` is required, `page` is
  1-based (14 other paging spellings return page 1), results past 400 are
  refused with HTTP 400, and `MRAS_ID` is 146 distinct of 146 over five pages.
  Engine: 15 of 15 for one company, an honest empty for an impossible name,
  356 of a declared 408,143 with the truncation notice for a broad word.
* **`id_keys = "$record"`** (lib/hpengine.c, `hptest` 63–63f) keys a record on
  a hash of its own fields, skipping names beginning `:` (the platform's) or
  `_` (the engine's) and `detail.`. It is for a register with no identifier on
  a platform that re-mints its row id on every dataset replace. 29 Socrata rows
  carry it; all 18 with a same-day direct count store exactly their
  distinct-record count (`docs/socrata-record-key-2026-12-01.tsv`). The trade:
  byte-identical rows store once, and a row the publisher revises arrives as a
  new record. Two VJSON rows are unchanged, the token being hpengine's. **The
  token was wrong twice before it was right, and only the engine reading
  against an independent count showed either**: the in-page guard's content
  suffix hashes the row id, so identical rows were still kept apart (28,329
  stored for 24,889 distinct); and a plain sum of FNV field hashes let a +1 in
  one figure cancel a −1 in another (83,609 stored for 97,258 distinct). **A
  new key is checked against the distinct count of the data, not against its
  own fixtures.**
* **Scheduler workers**: see the reading under "Infrastructure audit".

**Main's count was 111,256** (2026-12-01, `make source-count` on the

  heartbeat's `deferred=N` on the real host before raising it further. **Re-measured
  2026-12-01 above the default** (fresh database, 240 s each, ramp off,
  110,959 sources): 40 workers 423 runs (1.76/s, median run 2.7 s), 64 536
  (2.23/s, 3.1 s), 96 619 (2.58/s, 4.4 s). Throughput rises well under
  linearly, **and write batches are now refused with "database is locked": 7
  at 40 workers, 30 at 64, 67 at 96** — each a batch of up to 64 records not
  stored, disclosed as `EMIT-FAILED` on the run line. The November reading saw
  none at 40, so this is a second reading that disagrees, not a settled fact.
  The default stays 40: more workers buy little here and cost stored records.
  The 6 h policy's ~5 runs/s was not reached at any setting from this
  container. A boot ramp (`JO_SCHED_RAMP_SEC`, 900 s) instead of a stampede,


## Merged from main 2026-12-06: batches 70 and 71, the count at 114,555 (moved verbatim)

**The registered count is 114,555** (2026-12-06, `make source-count` on the
merge with main's 114,418, the binary's registry agreeing with 0 duplicates,
0 dropped and 0 never-runs, both floors recomputed on the merged tree): main's
114,418 plus **batch 70's 137 rows** — 119 the engine has read, 15 that need a
credential, 3 registered down. It was 111,697 after the first pass (2026-12-04:
111,604 plus 93), which is what the next paragraphs describe; the second pass
follows them. The owner's
instruction was "take all the sources OSINTsaas has that JapanOSINT lacks and
add them to JapanOSINT". OSINTsaas is the sibling project `username_osint.c`
was ported from: a 2,224-row catalogue (148 rows callable, the rest bare site
URLs) and 112 hand-written handlers. **"All" came to 93, because most of it was
already here and most of the rest is not a source under rule 1.** Every missing
source was a candidate, what shipped is what passed the gates, and everything
else is recorded with the stage that stopped it
(`docs/rejected-sources-batch70.tsv`, 610 rows, and
`docs/rejected-sources-batch70.reference.tsv`, one row for each of the 2,076
reference rows). Four beats, in the order worked:

* **`catalogue` — the 148 callable rows: 23 ship as 16 pivots**
  (`hp3b70_catalogue.c`). Compared at ENDPOINT level with
  `batch_exclusions.norm` against `--dump-urls`, not by domain: 61 exact, 40
  the same host and path, 30 the same host, 17 absent. Read one by one, 104
  were already registered (a different page size or parameter order is not a
  new source), 13 need a key that is not set here and were not called
  (`credential`), 5 failed the probe (three 404s, a 302 to a validation error,
  an Akamai 403), 2 take a coordinate pair that no engine token splits, and 1
  (keys.openpgp.org) answers an armored key block no mode reads. Shipped: SSL
  Labs, binlist, openIBAN, proxycheck, Local Calling Guide, ReceitaWS, arXiv by
  id, the ORCID record, HackerTarget reverse IP, OpenAlex by DOI and by ORCID,
  Semantic Scholar by DOI, Open Library by ISBN, the npm latest manifest,
  Arquivo.pt's CDX index, and OSV by package URL. Engine reading: 16 of 16
  `OK`, emitted equal to available.
* **Three things that beat taught.** (1) **Eight catalogue rows were one
  endpoint**: `POST api.osv.dev/v1/query` with a different ecosystem word, which
  `batch_exclusions` reads as seven duplicates. They ship as one row whose
  entity is a package URL (`pkg:npm/lodash`), which names the ecosystem itself.
  (2) **A POST-body pivot could not be proven by either gate**: the probe asked
  it about the fixed word "tokyo" and `audit_batch_emit.py` ran it with no
  entity (`NO_ENTITY_RECOVERED`). `probe_entity=` is a documentation opt both
  tools now read (`gen_hp_batch.py` `DOC_OPTS`); the engine never sees it.
  (3) **A single-object answer needs `array_path=.`**: without it the engine
  took the densest array inside the object, and the first engine run emitted
  ReceitaWS's 41 partners, OpenAlex's 105 affiliations and Semantic Scholar's 8
  authors as the records, each `OK` and each the wrong thing. The probe's
  `json:qsa 41` was the tell. 11 of the 16 rows carry it.
* **`--check-filter` could not make its comparison on 10 of the 16**, and the
  TSV says so per row (`FILTER_UNCHECKED`) rather than `PASS`: an identifier
  lookup refuses an impossible identifier with a 400, or answers one object
  either way. No row read `FILTER_IGNORED`. Two readings on that beat were of
  THIS ENVIRONMENT's address, not of the source: proxycheck answered "100
  queries exhausted" and HackerTarget "API count exceeded" on 2026-12-04 and
  both passed from another egress address the next day.
* **`handlers` — 1,072 distinct URLs in `osint_tools/*.c`: 2 ship**
  (`hp3b70_handlers.c`). 647 are registered at exact-endpoint level. Of the
  other 425, nine API-shaped endpoints were authored as rows: vPIC `decodewmi`
  and EDGAR's company-name search ship (the second walks `start=`, 262 of 262
  over 8 pages for a broad name); six failed the probe (Ahmia, GDELT GEO
  without a mode, GeoGratis, HMRC VAT v1 and an OFAC path all 404, BGPView
  unreachable); ARIN Whois-RWS passed every gate and was held back by hand as
  the registered RDAP record in another serialisation. The remainder are
  recorded by URL shape and were NOT fetched: 239 HTML search or profile pages
  the handler hands to a model or returns as a link (rule 1), 128 parameter or
  documentation variants on a registered host, 32 keyed, 8 inexpressible, 4
  not authored.
* **Username sites: nothing to add.** `username_osint_platforms.inc` holds 511
  entries and OSINTsaas's table holds 511; a template-level diff of its five
  username handlers against this tree's lists leaves 11 URLs, all API calls
  that are registered, keyed, or two-part (WebFinger).
* **`reffeeds` — the 2,076 reference rows: 75 feeds ship**
  (`hp3b70_reffeeds.c`). These rows have no request template, so the only
  honest candidate is what the site itself declares. 477 hosts are already
  read. `--discover-feeds` over the other 1,599: 1,034 homepages answered, 135
  feeds declared on 115 hosts, 110 `PASS`. Read by hand before authoring, 23
  did not go on: 5 takeovers (the Anguilla FSC's lapsed domain serving a
  Swedish cleaning company, OpenGrey's serving supplement reviews), 1 suspect,
  2 placeholders, 6 format twins, 7 rankings of a collection a sibling row
  reads, a 48,000-item listing sitemap and a third-party generated feed. Of
  the 87 authored, 11 met a Cloudflare JS challenge and 1 a dropped
  connection at the probe; 75 passed and the engine read 75 of 75 (`OK`, one
  after a first-reading HTTP 500). 1,244 hosts answered and declare no feed,
  241 did not answer.

**The second pass (2026-12-06), and why unproven rows were admitted.** The
owner read "93" and answered: "Redo the sources, I want you to recover a
maximum; I know you have not tested them; we want the whole OSINTsaas package
if possible." So a row that could not be PROVEN from this container is no
longer rejected for that alone. It is registered in the forms this file already
has for it, and nothing new was invented: a keyed row declares `key_env` and
stores the needs-credential notice (rule 1) until the variable is set; a row
that refused us is kept under rule 1b with a line in `docs/down-sources.tsv`.
`docs/unproven-sources-batch70.tsv` lists all 18 with what would prove each.
What stayed out is what is wrong rather than unproven. Counts added in that
pass, measured:

* **Proven, 26.** 12 feeds the first pass rejected at the probe; 2 coordinate
  lookups; 11 site searches and 1 more feed found by discovery.
* **Needs a credential, 15** (`hp3b70_keyed.c`, and OpenWeatherMap in
  `hp3b70_coords.c`): Shodan host, Chainalysis, FEC by employer, Triage, EPO
  OPS biblio, Libraries.io, Kaspersky OpenTIP, SecurityTrails (two), WeatherAPI,
  Snusbase, Whoxy, Hybrid Analysis, GitLab code search. Each was run through
  the binary and stores exactly one notice and makes no request. **Their field
  names come from the publishers' documentation, not from an answer**, and each
  description says so. Not registered: ACLED and Twilio (two credentials, and
  `{keyb64}` encodes one), IMEI.info (the catalogue names a key and no place to
  put it), ABN details (JSONP), Proxycurl and UniCourt (auth form unknown).
* **Down, 3**: AnnualReports' company search (curl read 22 results, then the
  probe and the engine were refused the same hour) and two declared feeds that
  refused both discovery readings; their RSS shape is assumed.
* **THE PROBE'S `CHALLENGE` WAS THE PROBE'S.** Eleven feeds read "JS challenge
  (cf_chl_opt): no agent or pacing reaches it" on both passes. The engine read
  all eleven, and the dropped connection beside them, 12 of 12 `OK`. The probe
  is Python's TLS client and the engine is libcurl, and a CDN that fingerprints
  the client tells them apart. **A `CHALLENGE` from `probe_hp_batch.py` is a
  reading of urllib; give the row an engine run before rejecting it.**
  `tools/classify_search_candidates.py` fetches through curl for that reason.
* **Two engine additions, both small and tested.** `{qlat}`/`{qlon}` split a
  "lat,lon" entity into the two parameters a reverse geocoder takes, and a row
  using them does not fire for an entity that is not a pair (`hptest` 64–64e).
  USGS events near a point and Nominatim reverse, both recorded as
  inexpressible in the first pass, ship on it. `next_body` spends a cursor in
  the BODY of the next POST (`hptest` 65–65c), so the OSV row follows
  `next_page_token` instead of stopping at page 1; no live answer carried a
  token (pkg:pypi/tensorflow: 861 of 861 in one page), so the fixture is the
  only proof. `probe_entity` now also states the entity for a two-token URL.
  Still inexpressible: a PTR lookup (reversed octets), OpenCorporates by
  jurisdiction and number, OpenSky's epoch window, two QR-image readers.
* **The 250 handler URLs classified by shape were fetched**, each with a real
  entity and an impossible one: 75 are behind a bot wall or captcha for the
  engine's client too (the people-search and phone directories), 39 are gone
  (404/410), 33 did not connect, 15 refused otherwise, 12 answered JSON or XML
  and are variants of registered endpoints, 72 are pages where no block of
  links separates a real entity from an impossible one. **Three returned real
  result rows** and two ship (Ghostarchive, onion.live); BAILII was already
  read by `reg_courts.c`. A directory behind a captcha is not a source.
* **The 1,484 feedless or unanswered reference hosts were asked what they
  serve** (`tools/discover_search_endpoints.py`, ten shards): 923 roots
  answered 200, 280 carry a search form, 124 a GET form with a recognisable
  query field. Each of the 124 was asked a real word and an impossible one: 19
  showed result links the impossible page lacks, 89 did not, 10 were walled.
  9 of those ship as HTML pivots with the measured result prefix as
  `href_must` (`hp3b70_refsearch.c`, beside the two handler searches), a tenth
  is the down row, Data.gov's was re-pointed at its CKAN action and that
  answered 404, and 8 were held back by hand (a prefix that was a category
  menu, partial result sets, a metasearch). The retry of the 263
  unanswered or failed homepages reached 27 and found one more feed.

**What is still NOT done.** 1,200 API-worded links on those hosts
(`swagger`, `developer`, `/api`) were collected and not read. The 89 forms
that showed no result block were asked two generic words ("data", "bank"), so
a register that only answers a name or a number reads as empty. POST forms were
not tried. No WordPress route sweep was run over the reference hosts. The HTML
pivots read the first result page. `BINLIST_BIN_LOOKUP` still sends every digit
it is given (no engine token truncates), and SSL Labs has no cache-only form of
`analyze`, so both remain described rather than constrained. `hptest` and the static gates were run on the final tree; the sanitizer and
macOS jobs were not.

**Main's count was 114,418** (2026-12-05, `make source-count`, the
binary's registry agreeing with 0 duplicates, 0 dropped and 0 never-runs, both
floors re-recorded): 111,604 plus 69 NHSBSA tables restored and **batch 71's
2,745 Socrata datasets** (`collectors/pivot/table/hp3b71_socrata.c`,
`docs/verified-sources-batch71.tsv`). What that pass did, each engine-measured:

* **Batch 71** is the most-viewed unregistered datasets of 93 Socrata portals,
  at most 60 a portal. Each was probed (100 rows, its own count, the newest
  `:created_at`) and then run for three pages: 2,745 of 2,745 store. A dataset
  whose sampled rows were all created within 30 days is keyed `$record` (447
  rows), the rest on `:id`; the 46 COLLISION verdicts are all `$record` rows
  collapsing byte-identical records.
* **69 NHSBSA tables are back as whole-file CSV reads** (`hp3b71_nhsbsa.c`,
  same ids as before): the datastore could not be paged stably, the resource's
  own CSV download can be read in one request now that no response ceiling
  exists. The 16 prescribing files of about 6.3 GB each stay removed.
* **228 Argentine datastore tables with no row id read whole in one request**
  (`limit=32000`, `id_keys = "$record"`): 206 store exactly the upstream total
  and 22 collapse byte-identical rows. 21 larger tables are unchanged.
* **The down list was re-read** (`docs/down-sources-reread-2026-12-05.tsv`):
  100 of 751 rows store again and are off `docs/down-sources.tsv`.
* **46 datastore rows carry a title column measured on their own records.** Of
  1,991 rows on the generic title list, 1,144 have no text column at all.
* **OpenDataSoft exports: 11 of 94 tried read whole** and are on
  `/exports/json`; the other 83 failed, ran past 25 minutes or were killed for
  memory in the measuring container and are back on paging. **An export of
  several hundred MB is held in memory whole, so the machine's memory is now
  the bound the response ceiling used to be.**
* Not reachable from this container and unchanged: provincial `.gov.cn` hosts
  (feed discovery over 4,088 sites found no usable feed), the Korean and Indian
  key-gated APIs, about 20 camera hosts.

**The registered count was 111,604** (2026-12-01, `make source-count` on the

## Pivot sweep under sanitizers (2026-12-04)

**An entity pivot is code nothing runs until somebody asks.** The scheduler
does not run it, so `audit_registry_emit.py` does not either, and the unit
suite runs fixtures. What a pivot does with a real answer had only ever been
executed for the entities people happened to type — on a plain build, where a
use-after-free reads the bytes that are usually still there and reports a
clean run. The sibling project's version of this found four use-after-frees
in 112 handlers; this is the same question asked of 2,231.

```sh
cd native && make sweep-san                       # bin/japanosint-san: ASan + UBSan, its own obj-san tree
S=tools/audit-harness/pivot_sweep.py
python3 $S run     --bin bin/japanosint-san --out .run/pivot-sweep.jsonl --jobs 6 --resume
python3 $S run     --bin bin/japanosint-san --out .run/pivot-sweep.jsonl --probe-shapes
python3 $S rejudge --bin bin/japanosint .run/pivot-sweep.jsonl      # offline; prints CHANGED lines
python3 $S summary .run/pivot-sweep.jsonl --tsv ../docs/pivot-sweep-<date>.tsv
```

**What it enforces.** The work list is `./bin/japanosint --list-pivots` —
`registry_is_entity_pivot()`, the one definition, with the entity types each
card derives — so nothing registered as a pivot can be left out, and a pivot
the card leaves unlabelled is called anyway and says so. Each call is its own
process with a time limit, a file-size limit and a scratch database, so a
hang, a crash or a sanitizer abort costs one line. A sanitizer report is
filed by its first frame INSIDE this tree (the first frame of a
use-after-free is `strlen`). The per-host gate is kept by the tool, because
`core/hostgate.c` lives in one process and the sweep is 2,231 of them: one
call in flight per upstream host, a gap between starts, a 429 doubling it,
and `--shard i/n` splitting by HOST. An unset key is not worked around — the
gate is the code under test, makes no request, and the line is `GATED`.

**The verdict is replayable.** `osint_result` now carries what `success` and
`error` were decided from (`run_rc`, `emitted`, `refused`, `hosts`,
`hosts_ok`; `--dispatch` prints them last), and the decision itself is
`dispatch_verdict()`, called by the live path and by `osint_rejudge()` —
`./bin/japanosint --rejudge <jsonl>`, no database, no network. `test_rejudge.c`
dispatches seven fixture pivots for real and requires each replay to agree,
so "0 changed" means the deciding code did not change and not that the replay
is a different function. A change to what counts as a record is measured
against every recorded answer in seconds. **Relevance is the exception**:
`relevance-suspect` needs the embedding half, so offline only the
deterministic step runs (`relev_lexical()`, which `relev_check()` now calls
too) and it is reported as a count, never as that verdict.

**What the first run found** (`docs/pivot-sweep-2026-12-04.md`, table beside
it). 2,231 calls: 697 `DATA`, 614 `NO_DATA`, 459 `FETCH_FAILED`, 194 `GATED`,
170 `SERVICE_ERROR`, 79 `NOT_ASKED`, 18 `TIMEOUT`. Seven memory-safety
defects, all fixed:

* **A heap overflow on the write side in `lib/jsonbig.h`**, on the path every
  JSON-mode hpengine body takes before anything has decided it is JSON. The
  function sized its output in one pass and wrote it in another, and the two
  disagreed about where a quoted literal ends. **Two passes over one input
  are two readers of one thing (rule 4c) — give them one scanner.**
* **Six use-after-frees of one shape**, a `jo_sv()` string printed after
  `cJSON_Delete()` of its tree. **`jo_sv()` returns a pointer into the tree:
  log before you delete.** Two of the six are scheduled feeds
  (`aws-ip-ranges`, `gcp-ip-ranges`) and ended every run that way; the
  `use-after-delete` lint written from the first three found them.

None of the six was provoked by the first pass. They are hand-written pivots
that refuse a word, and **2,081 of the 2,231 pivots carry no entity type on
their card**, so a word is what the sweep had to ask. The probe pass exists
because of that: 79 pivots made no request for their sample, and offered
eight shapes 56 of them made one — which is both where three of the defects
were and a per-pivot record of what each card could declare.

Behavioural findings are in the docs file and are NOT fixed: the four
`BREACH_INDEX_*` services answer `{"found":false}` as a successful record
(`BREACH_INDEX_PHONE` for an IP address and a CVE id as well); a family of
pivots takes the DIGITS of any entity (`8.8.8.8` returned the Romanian company
with CUI 8888 and Swiss postcode 8888); `param:address` labels seven
blockchain-address rows as taking a `place`; `CLOUDFLARE_DNS_QUERY` mines the
echoed `Question` and discards `Answer`.

**What it does not cover.** One sample per pivot, and for 1,864 of them a
word: a `FETCH_FAILED` there is as often a 404 for an id that does not exist
as a dead source — 270 of the 459 are HTTP 404 or 400. Pages past
`--page-max` (3). Leaks (`detect_leaks=0`; a one-shot process leaks its
registry by design). Races (`make tsan`). The scheduled registry — where two
of the seven defects were. Anything behind a key: 194 pivots answered
`needs_credential` and their parse code never ran. `link_only`,
`says_failed`, `no_fetch` and the lexical count are heuristics for a human.
`local_egress` (55 calls here) is a verdict about the machine the sweep ran
on. And a recoverable UBSan report in vendored `third_party/sqlite3.c`
(`balance_nonroot`) is carried as a flag, not as a finding against this tree.

## Merged from main 2026-12-06 (second merge that day): batch 72 and the pivot repair (moved verbatim)

**The registered count is 114,560** (2026-12-06, `make source-count`, both
floors re-recorded): 114,555 plus **batch 72's five NHS prescribing rows**
(`collectors/pivot/table/hp3b72_nhsbsa_epd.c`,
`docs/verified-sources-batch72.tsv`). The English Prescribing Data is one
~18-million-line table a month, too large for one response, so it is read
through the NHSBSA portal's SQL endpoint, which answers one table per request:
every line of the newest month as a keyset walk on a SHA-256 of each line
(18,028,354 distinct of 18,028,356 in June 2025), 20,000 lines a request over
a cycle of runs; monthly totals per prescriber and per substance for every
month since January 2014, walking back one month a request on a computed
`PREV_MONTH`; and lookups by prescriber and by drug. Three engine additions,
each in `hptest` 66–66f: **`index_capture`** turns the edition a landing page
names into `{idx}`; **`snapshot`** makes a cycling row a mirror of one edition —
the position carries the cycle's start, and when the edition has been read
whole the source's rows not seen since then are deleted (`core/supersede.c`,
`source_ctx.supersede`, `test_supersede`), keeping any row a case, annotation,
alert, evidence or media row references; **`{qsql}`** escapes an entity for a
quoted SQL string. **A snapshot row holds one month, about 55 GB, and both
months coexist while the new one is read.** Not measured: a whole-month cycle
end to end (~902 requests over about nine runs), and what the embedding pod does
with 18 million new rows a month.

### Pivot repair: the right sample, then the cause (2026-12-06)

**Half of what the first pivot sweep filed as failing was the sweep's own
sample.** It asked 1,864 unlabelled pivots the word `Toyota`, so a detail
endpoint asked for a case number answered 404 and a crate registry answered
"no such crate". The repair read each pivot that answered nothing usable —
URL template, bound parameter, description, the collector — and recorded
what it takes where routing reads it too: **`core/route_labels.def`**, rows
of `RL("ID", "primary|accepted", "sample")` appended to `core/route_types.c`'s
hand table (canonical order untouched). Eight types joined the vocabulary —
`tax_id`, `vehicle` (the analysis schema's names), `document`, `package`,
`security`, `date`, `country`, `identifier` (the source's own record id) —
none with a shape, so no menu changes; they make a pivot refusable for a
shaped value it does not take, and they carry a sample. **A sample is kept
only when a live call with it answered DATA** (an id from the publisher's
own listing, a company's published registration number, a well-known
package; never a private individual). `--list-pivots` prints `route_types`
and `route_sample`; `pivot_sweep.py` asks a row's own sample first.
`test_route_types` checks each sample against its own label and hp gate.
Labelled pivots: **297 → 918** (of 2,278 after batch 70), 520 table rows
with a verified sample.

**Measured by sweeping all 2,231 again** (`docs/pivot-repair-2026-12-06.md`,
per-pivot TSV beside it), per-pivot best outcome before → after: `DATA`
728 → **1,250**, `NO_DATA` 633 → 339, `FETCH_FAILED` 459 → 256,
`SERVICE_ERROR` 176 → 156, `TIMEOUT` 18 → 15, `NOT_ASKED` 23 → 21, `GATED`
194 unchanged (not called). **550 recovered to DATA, 508 of them by their
own sample.** 28 went the other way: 7 are the gates below refusing the
wrong-type value that had been their only "success", 4 honest misses on a
new sample, 17 a 429/5xx/egress on the day. No sanitizer report with an
in-tree frame (45 calls carry the known vendored-SQLite UBSan note).

**Repairs by cause, each read off the actual answer** (`docs/pivot-repair-
2026-12-06.md` has the evidence per row): a request the row wrote wrong —
`AS{q}` turned the gate-admitted `AS2497` into `ASAS2497` on two BGP pages,
`{q}` encoded the slash of `owner/repo` that OpenSSF Scorecard routes on;
an upstream's own "nothing matched" read as a refusal — **openFDA answers
every empty search 404 `"No matches found!"`**, now a declared empty like
FDSN's wording (hptest 46g), which turned 28 `FETCH_FAILED` into honest
answers; endpoints that moved on the same publisher — UKRI GtR (`/gtr/api/`
and its own JSON media type), CFPB (drop `format=json`, now a 404),
rechtsinformationen.bund.de (the 410 names `/v1/rechtsprechung`); seven
hosts that omit their intermediate got it in `data/tls/extra-intermediates.pem`
(six AIA certificates, each chained to the system store — two Let's Encrypt
YR/YE hosts were not, their roots are not in it). **Seven
marked down** under rule 1b, each read on 12-04 and again on 12-06: a
retired RIPEstat data call, OpenAQ v1/v2 (v3 is keyed), MyJVN (404 for every
method), Keybase `discover.json`, RansomLook's search endpoint, the Estonian
Land Board's `/ky/` path (410, no forwarding address).
**Still failing, and why** (of 2,231): 339 answered nothing for the sample
(mostly HTML search pages and catalogues), 84 HTTP 400/404 (an id-taking row
with no verified sample yet), 79 refused 401/403 and 76 bot walls (not
bisected), 54 this container's egress, 43 transport/TLS handshake, 24 5xx,
19 rate-limited (no gap added without a measurement), 21 `NOT_ASKED`.

**The behavioural findings of 2026-12-04, each pinned by a test that fails
on the old code:** the four `BREACH_INDEX_*` now answer a miss with a
`collector-status-notice` (status `no_data`) saying whether an index of that
type is loaded at all, and do not look up a value of the wrong type
(`test_breach_index_svc`); digit-reading pivots — RO/PL/VN tax ids, AT/CH/DE
postcodes, CWE, the phone pivots — refuse a value with another type's shape
via `route_shape_foreign()` / `route_digits_exact()`, and `DATA_EXTRACTOR`
no longer finds an SSN inside a phone number (`test_digit_pivots`, 13 checks
that fail before); an ETH/BTC-gated row's `address=` is the wallet, not a
place (`test_source_card`); the DoH rows read `Answer`, not the echoed
`Question` (hptest 10c); callook's `{"status":"INVALID"}` is not a licence
(10d); ORSR declares windows-1250 (10e) and Bluesky cuts at a character
(`jo_snprintf_utf8`, `test_utf8_fmt`). The documentation half: 41 credentials
behind GATED pivots were on no page because hpengine reads `.key_env` at run
time; `gen_env_doc.py` now scans it (34 of the 41 documented).

**The owner's five follow-ups (same day), each with a failing-first test:**
`RIPE_WHOIS_SEARCH` takes only `AS3333`-shaped values; an anchor whose
visible text is a URL is labelled by its `title` attribute (CONSOB stored
its hits' printed links); `NASA_CMR_GRANULES` asks by collection
`short_name`; **`{qa}`/`{qb}`** split a `system:name` entity for an endpoint
with two path identifiers (`DEPSDEV_V3_PACKAGE`), and `NBP_RATE_HISTORY`
asks the API's maximum 255; the six new types are in the schema enum, the
extraction grammar and the prompt (pinned by `test_route_types`). Left:
`US_NHTSA_INVESTIGATIONS` — the API has no recalls-by-make query and a hop
with three fields per request is not expressible.

**What it does not show.** `--rejudge` of the first sweep's 2,845 recorded
answers through today's code: 0 changed — the replay re-decides the
dispatcher's verdict from the recorded records, and every fix here is in a
collector or the engine's fetch, which a replay does not re-run; the new
sweep is what measured them. The routing evaluation could not be re-run
meaningfully here (no embedding server: 0 of 63 queries ranked, so the typed
menu was not exercised). Bot walls (403/JS challenges) and rate limits were
not bisected.

## Batch 74 (main #105, 2026-12-07)

**The registered count is 129,150** (2026-12-07, `make source-count` on the
merge with main's 114,560, the binary's registry agreeing with 0 duplicates,
0 dropped and 0 never-runs, both floors re-recorded): plus **batch 74's
14,590 Socrata datasets** (`collectors/pivot/table/hp3b74_socrata_{1..5}.c`,
`docs/verified-sources-batch74.tsv`) — every dataset on 242 Socrata portals
that the registry did not already read, where batch 71 had taken at most 60 a
portal. Each was probed (100 rows in `:id` order, its own `count(*)`, the
newest `:created_at`), keyed `$record` when its sampled rows were all created
within 30 days (1,565) and `:id` otherwise, read 1,000 a page in `:id` order,
and the 2,790 over 20,000 rows cycle with `page_resume`. Engine reading at
three pages: 14,378 OK, 186 COLLISION (all `$record` rows collapsing
byte-identical records), 10 killed at the clock having stored records, and 16
that failed twice and are kept marked down under rule 1b (11 NYC datasets
answering 503, 5 unreachable from this container's egress). `MAX_SOURCES` went
131,072 → 524,288 before this batch: 128,048 rows would have left it 3,024
short of silently dropping registrations.


## From this branch, merged 2026-12-07: batch 70 passes three to six, batch 75, the counts (moved verbatim from CLAUDE.md)

**The registered count is 129,693** (2026-12-07, `make source-count` on the merge of main's batch 74 with this branch, both floors re-recorded from that build): main's 129,150 plus this branch's 543; the arithmetic and the measurement agree to the row. Main's batch 74 (Socrata) landed while this branch's PR waited, so this branch's parties, unions, airports, ports and exchanges beat is batch 75 now, the second renumbering of the same beat in one day. It includes the 13 commercial keyed rows of batch 70's sixth pass (below).

**This branch's count was 115,090** (2026-12-07, before the 13 rows of the sixth pass; `make source-count` on the merge of main's batches 72 and 73, its pivot repair and its sink retry with this branch, both floors re-recorded from that build). This branch's own batch 72 is batch 75 now (below). The batch-sink write path met itself in the merge: this branch had put batched writes on one process-wide mutex (2026-11-29), main had retried a BUSY batch with a growing pause (2026-12-01); `batch_flush()` keeps both, the mutex released while it pauses, plus this branch's stop on a whole-transaction rollback. `$record` is `jo_record_key_ex()` in `lib/jocore.h` for both engines, with this branch's `$record-A-B` exclusion carried into it.

**Main's count was 129,150** (2026-12-07, `make source-count` on the

**This branch's count was 115,085** (2026-12-07, `make source-count`, both
floors re-recorded): 115,077 plus **eight workbook rows** that read their
landing page first (below: "The fifth pass").

**The registered count was 115,077** (2026-12-06, `make source-count`, the
binary's registry agreeing with 0 duplicates, 0 dropped and 0 never-runs, both
floors re-recorded): 115,007 plus **70 rows of batch 70's fourth pass** (below:
"The fourth pass").

**The registered count was 115,007** (2026-12-06, `make source-count`, the
binary's registry agreeing with 0 duplicates, 0 dropped and 0 never-runs, both
floors re-recorded): 114,965 plus **42 rows of batch 70's third pass** (the
OSINTsaas import, below: "The third pass").

**The registered count was 114,965** (2026-12-06, `make source-count`, the
binary's registry agreeing with 0 duplicates, 0 dropped and 0 never-runs, both
floors re-recorded): 114,555 plus **batch 75's 410 feeds** of political
parties, labour unions, airports, ports and exchanges in 86 countries, each
declared on the organisation's own homepage and read by the engine (410 OK,
9,004 stored, 0 collapsed;
`native/collectors/OSINT_SOURCES_BATCH_75_PARTIES_UNIONS_TRANSPORT_EXCHANGES.md`).
One lesson from it: **a Wikidata official website can point at a domain that
now belongs to someone else, and no record count shows it.** Reading every row
whose feed title shares no word with the organisation's name found eleven:
an airport domain publishing Spanish "sustainability" posts, a law firm on a
defunct exchange's name, a heliport operator filed as a port. That check
costs no requests. It was authored as batch 72 and renumbered to 74 at merge time, because main's batches 72 (NHSBSA prescribing) and 73 (cameras) landed first, and to 75 on the next merge, because main's batch 74 (14,590 Socrata datasets) landed while this branch's PR waited.

**Main's count was 114,560** (2026-12-06, `make source-count`, both

each in `hptest` 78–78f (66–66f on main, renumbered at the merge because this branch's 66 is another test): **`index_capture`** turns the edition a landing page

**The third pass (2026-12-06), after the owner asked for the left-overs above to
be fixed where possible.** 42 rows, 32 of them read by the engine
(`docs/verified-sources-batch70.tsv`), each re-measured item annotated in place
in the two rejection files ("Third pass 2026-12-06: …"):

* **Engine: five tokens, a second key variable and an OAuth exchange**
  (`lib/hpengine.{c,h}`, `hptest` 71–75). `{qptr}` is the reverse-DNS name of an
  IP entity (in-addr.arpa or ip6.arpa); `{qpath}` is the entity as path segments
  with '/' kept and "." / ".." refused; `key_env2` names a second credential
  variable, so `{key1}`/`{key2}` are a client id and secret or an e-mail and
  password (without it one variable stored "first:second" is split at its first
  ':'); `{keybasic}` is base64 of that pair as basic credentials; and
  `token_url`/`token_body`/`token_path` POST the credential once a run and
  offer the returned access token as `{token}`, for a header only. A refused
  token request is rc=-1 and no data request; a transport failure says nothing
  was judged. `tools/lint_sources.py` skips `.token_url` in `dup-endpoint`
  (a token endpoint is not a source) and `core/keysapi.c` lists `key_env2` names.
* **What that made expressible**: `DNS_GOOGLE_PTR` (engine OK),
  `OPENCORPORATES_COMPANY_BY_NUMBER`, `ABR_ABN_DETAILS` (the engine already
  unwraps JSONP; `require_keys=Abn` keeps the blank record a bad GUID returns),
  `ACLED_EVENTS_BY_COUNTRY` (ACLED moved to an OAuth password grant; the engine
  reached the token endpoint and was refused a made-up account, HTTP 400),
  `TWILIO_LOOKUP_PHONE`. All four keyed rows are in
  `docs/unproven-sources-batch70.tsv`. **`OPENSKY_FLIGHT_HISTORY` could never
  have worked**: OpenSky accepts only OAuth2 client credentials now and refuses
  a `/flights/aircraft` interval over two days, and the row sent basic auth for
  2015–2033. It reads `OPENSKY_CLIENT_ID`/`OPENSKY_CLIENT_SECRET` (the names
  `flight_adsb.c` already uses) and asks for `{date-2d:@s}`..`{date:@s}` —
  **`{date:@s}` already rendered epoch seconds, so the OpenSky handler the first
  pass called inexpressible never was.** The QR readers were not either:
  `DOCUMENT_ANALYZER` already makes that call.
* **WordPress sweep of the 1,597 reference hosts**: 76 answered with a REST root
  and a post-shaped collection, 45 on hosts no registered row reads; 25
  collections registered (`hp3b70_refwp.c`). **A REST root can live on another
  host** (`caa.cz` → `caa.gov.cz`, `politicalmoneyline.com` → `info.cq.com`,
  `ke-la.com` → `kelacyber.com`), so the "already read" check must be run on the
  root's host too — it caught Constella's posts, already read through its feed.
  20 store exactly their X-WP-Total; the five Amnesty USA collections answered
  the probe and were served a Cloudflare challenge by the engine, and are
  registered down (`docs/down-sources.tsv`). Four hosts' collections are
  unrelated content and are recorded as takeover suspects.
* **The 1,179 API-worded links**: collected again with their URLs (2,179 on 489
  answering roots) and each fetched once. 37 served data, 248 were API
  documentation pages, and those were read for an OpenAPI or Swagger document
  (16 found). Registered (`hp3b70_refapi.c`): six official feeds the homepages
  link but do not declare, the U.S. House Clerk's `MemberData.xml` (441 seats,
  every field named), Open Archives' keyless record search, the TON account
  lookup and NewsData.io (keyed). ORIAS's register CSVs were not, because their
  document ids change each edition and the links carry no text to select by.
* **POST forms**: 229 collected, 57 search-shaped, 25 asked a real and an
  impossible word. One separates results: Website Informer, which answers the
  same search as a GET and is registered. Four homepages carry an injected
  "artist_search" form posting to another domain, recorded as takeover suspects.
* **The 239 "not a source" handler pages: the first reading asked every one
  about a generic word**, so a callsign register was asked "Smith" and a
  postcode page "Tokyo". 45 were asked again with an entity of the type each
  takes. KAKEN then showed a result list (registered, 694 grant pages over four
  pages); arXiv's author search did too and is covered by the registered arXiv
  API; the rest still show none. `tools/classify_search_candidates.py` had two
  defects, both fixed: it imported tools from another checkout's path, and it
  judged only the most common link prefix, so arXiv's `/search/` navigation hid
  its `/abs/` results.
* **Re-checked and still out**: the six taken-over reference domains (all still
  serve the same spam; the Anguilla regulator now lives at `fsc.org.ai`, which
  declares no feed), Proxycurl (shut down), UniCourt (the auth is documented, a
  current case-search endpoint is not), IMEI.info (its API page answers 401),
  nostr.watch (Payment Required), searchcode (POST-only, needs a repository).

**The fourth pass (2026-12-06), the three items the third left open.**
* **The 1,722 HTML pages were read one by one** (`docs/batch70-html-read-2026-12-06.tsv`,
  one row per candidate with its decision). Each page was asked for the feeds it
  declares, the data files it links and the API URLs written in it: 885 distinct
  candidates on paths the registry does not read, each fetched once. **70 rows
  ship** (`hp3b70_refhtml.c`, engine 70 of 70 OK, 1,028,157 stored, 0 collapsed):
  21 FortiGuard service feeds and Fortinet's firmware feed, the Czech Supreme
  Court's two feeds, nine Spanish tax-agency (AEAT) feeds, six INPS feeds, twelve
  ARCEP feeds, five RIPE NCC feeds, four NIST feeds, the 17TRACK carrier register,
  the Census API and GSA data catalogues, PACER's CM/ECF court directory, four
  WhoisXML API daily free samples read by date token, the OurAirports comment
  archive and the Tranco top-1M list. **Tranco is the expensive one**: 1,000,000
  rows in 202 s and about 2.2 GB of database, so it is weekly. Not kept: 23 NIST
  topic feeds (slices of the news feed already registered), nine ARCEP feeds whose
  every item is in another kept ARCEP feed, documentation and vendor samples, and
  two workbooks renamed every edition (IMF WEO, Turkey's SHGM operator list),
  registered in the fifth pass below.
* **The HTML pivots page where their site pages**: Ghostarchive, onion.live, the
  UCI ML repository and VirtualBox Trac read every result page (220, 92, 461 of
  461, 167 at the ceiling). The other HTML pivots were asked page 2 under each
  spelling their result page links, and none answers a different page.
* **The sanitizers**: `make asan-test` passes (0 failing). `make tsan` ran the
  whole suite (111 tests) with 0 failing and no ThreadSanitizer report. **The macOS job runs only on a pull request or a push to main**,
  and the workflow-dispatch API is refused to this integration (403).

**The fifth pass (2026-12-07), the three items the fourth left open.**
* **Two new tokens** (`lib/hpengine.c`). `{qbin}` is the first 6 to 8 digits of
  a numeric entity, and a row using it does not fire for fewer than 6 (`hptest`
  77–77c): `BINLIST_BIN_LOOKUP` sends the bank prefix, never a whole card
  number. `{qaddr}` is the entity host's first PUBLIC address, resolved once a
  run; a host resolving only to a private, loopback, link-local or metadata
  address does not fire (`hptest` 76–76e).
* **SSL Labs reads stored reports only.** `analyze?fromCache=on` still STARTS an
  assessment when no cached report exists; `getEndpointData?host=…&s={qaddr}&fromCache=on`
  never does, and answers "Endpoint not found" (stored as nothing) instead.
* **Eight workbook rows read their landing page first** (`index_url`, in
  `hp3b70_refhtml.c`): four sheets of the IMF WEO database and three of its
  historical vintages, found from `data.imf.org`'s dataset page, and the SHGM
  heliport register (86 heliports — the file the HTML read had called the
  operator list), found from `web.shgm.gov.tr`. `probe_hp_batch.py`'s xlsx
  check now honours `csv_no_header`.

**The sixth pass (2026-12-07): the commercial keyed APIs.** 13 rows in
`hp3b70_keyed.c`, each read off the publisher's OpenAPI document or API
reference and listed in `docs/unproven-sources-batch70.tsv`: PublicWWW's
source-code search, four Anymailfinder calls (reverse e-mail, verify, a
company's addresses, the address of a LinkedIn profile), PhoneValidator's
lookup, and seven BuiltWith calls (domain technologies, relationships, company
to URL, tags, redirects in and out, the free summary; the key goes in the
`Authorization: API` header, never the URL). Without a key each stores one
needs-credential notice and makes no request; each was also asked with a dummy
key, answered a refusal, and stored nothing but a fetch-failure record. Two
things came of that:
* **A row with no `array_path` stored BuiltWith's bad-key answer as a
  record**: `{"Errors":[{"Message":…,"Code":-2}]}` is an array of objects, so
  discovery took it as the record set and the error-document check never ran.
  When discovery's only candidate is the root's `error`/`errors`/`fault`
  member, there are no records now (`hptest` 80, which fails without the fix;
  80b is the control, records beside a partial-errors list kept).
* **`{qjson}`** puts the entity inside a quoted JSON string in a POST body,
  escaping `"`, `\` and control characters (`hptest` 79). `{Q}` inserts it raw,
  so an entity carrying a quote broke the body. The 21 JSON bodies that used
  `{Q}` (19 pivots) use `{qjson}` now; `{Q}` stays in URLs and in one form
  body. Measured through the engine before and after: the 19 answer exactly
  as before for an ordinary entity (11 with data, 8 gated or refused as
  before), and for an entity carrying a quote EUIPO, USAspending recipients
  and Grants.gov went from a failed request to 28, 2 and 37 records while
  NIH RePORTER went from a failure to an honest empty.

Not registered: portscanner.online (a call starts an active scan of a host we
name, and the flow is start, poll, fetch) and BuiltWith's x402 endpoints (paid
per request in a cryptocurrency micropayment, which no row can express).

**Renumbered 2026-12-09:** the parties, unions, airports, ports and exchanges beat called batch 75 above is batch 84 now (`JO84_*`, `hp3b84_*.c`, `docs/*-batch84.*`), because main merged its own batches 75 to 83 (CKAN datastore tables) first.
**Batch 81 closed batch 70's "not done" list** (2026-12-07,
`native/collectors/OSINT_SOURCES_BATCH_81_REFERENCE_COVERAGE.md`): 40 rows on
the OSINTsaas reference hosts, every one engine-measured with stored equal to
emitted. **The API-worded links were 2,037 once the per-host cap of 10 was
lifted, and they yielded 2 rows**: 737 are documentation of keyed products and
794 only matched an API word in a URL — on vendor sites an "API" link is a sales
page, and the body's own `api key` says so. **The 466 forms re-asked with a
register-suited word and as POSTs yielded 5**: of batch 70's 89 empty forms 75
are still empty for every word tried, and 48 POST forms carry session-bound
state; the two that paid were POST forms that redirect to a stateless GET
(Brønnøysund announcements by organisation number, Poland's court-judgment
portal and its stateless grid pager). **The WordPress sweep of 2,073 reference
hosts found 76 REST roots and shipped 33 collections**, after dropping 20
`posts` collections whose `/feed/` was already registered and 15 on taken-over
or injected domains. Paging went onto three batch-70 HTML pivots, and one of
them showed a shape worth knowing: **a mixed-result search page with no link
matching `href_must` ends an HTML walk silently** (VirtualBox's page 14 held
only tickets while pages 15–16 held changesets), so narrow the query to the
record type rather than the anchor.

Batch 81 was generated as 74 (73 was taken by `hp3b73_cameras.c`), renumbered to 75 when main merged its own batch 74 (14,590 Socrata datasets), and renumbered again to 81 when main merged batches 75–80 (CKAN datastore tables) while PR #112 waited: `docs/verified-sources-batch75.tsv` collided. The ninth and tenth renumberings this tree records.

**Renumbered again 2026-12-11:** that beat became batch 87 because main merged batches 84 to 86 (PR #106) first, then batch 88 the same day because main merged its own batch 87 (WFS layers, PR #128), then batch 89 (`JO89_*`, `hp3b89_*.c`, `docs/*-batch89.*`) because main merged its batch 88 (more WFS layers, PR #130).

## 2026-12-11: batch 70 re-tested live; the template probe

All 137 batch-70 rows re-run (`docs/batch70-resweep-2026-12-11.{md,tsv}`): 31
of 32 keyless pivots data (the 32nd is SEC, gated by design), 15 keyed pivots
not called (no key), 88 of 90 scheduled feeds stored; BLINKX (503, publishing
paused) and WN (transport failure) marked down. `pivot_sweep.py run
--impossible` + `template` is the new probe for answers a source gives for any
entity (see `docs/history/osintsaas-mechanics.md`, 2026-12-11); over batch 70
it found HACKERTARGET_REVERSE_IP's error line and OPENIBAN_VALIDATE's
`valid:false`, both now declared with `outcome_when`.

## 2026-12-20: batch 94, more parties and unions from batch 89's staging record

Batch 89 registered the freshest feeds of each beat up to a quota and recorded
the other 1,039 fresh ones in `docs/staging-sources-batch89.tsv`. Batch 92
fetched all of them again, kept those with an item in the last week, capped
each country, read every feed whose title shares no word with the
organisation's name, and ran the 206 that passed through the engine (206 OK,
5,155 stored). Review then read every feed's items and removed three more
lapsed domains whose feed title had shared an acronym or was a bare domain:
203 rows. The staging record stays a record: a row drawn from it is
measured again, never registered on the old reading. Detail:
`native/collectors/OSINT_SOURCES_BATCH_94_PARTIES_UNIONS_MORE.md`.

## 2026-12-23: batch 100, Japanese open-data rows from the pasted source audit

A multi-agent audit of the pasted health, disaster, environment, crime,
geospatial, transport, IoT, social, statistics, finance, security and
international source lists separated already-covered portals from real-data
gaps and ineligible sources (paid, restricted, classified, PDF-only, dead or
no machine-readable endpoint). Batch 100 registered 117 verified rows from the
eligible gaps: 14 `hp3b100_jpgeo` (keyless ODPT endpoints, WorldPop JPN, JAXA
CMR STAC, CDDIS CMR STAC, e-Stat dashboard indicators, XRAIN master levels and
GSI elevation/reverse-geocoder pivots), 11 `hp3b100_jpstats` (JCG accident
CSVs, JPX historical xlsx and NPA 2025 crime tables), and 92 `hp3b100_jpmlit`
(MLIT 2021 road traffic census city and prefecture tables). All 117 probes
passed, emit audits stored 502,254 distinct rows, and the registry floor moved
to 257,826 (257,808 static). Detail:
`native/collectors/OSINT_SOURCES_BATCH_100_JP_OPEN_DATA.md`.

## 2026-12-24: batch 101, Japanese disaster/water/radiation APIs and defect repairs

35 hpengine rows across `hp3b101_jpdisaster` (12: NIED K-NET/KiK-net CSRF
station API via the new session/form engine support, Hi-net AQUA monthly CMT
tables, J-SHIS point/mesh and reference APIs) and `hp3b101_jpwater` (23: MLIT
river station/catalogue JSON, MOE envraddb Cs-137 monthly CSVs for 10 media),
all probed 35/35 PASS and stored 11,014 records with 0 collisions. Added
`jma-tide-hourly` (JMA genbo/sokuho fixed-width hourly files, 75 stations) and
`eas-nhk-news-cat2`; repaired `edinet-filings` (body StatusCode 401/403),
`npa-missing-persons` (R07 publications path), `nhk-world-rss` (NHK World JSON
API, 1,578 items), `jartic-traffic` (live traffic-jam forecasts), and
`OPENSKY_STATES_ALL` (OAuth2). Registry floor 257,863 / static 257,845. Detail:
`native/collectors/OSINT_SOURCES_BATCH_101_JP_DISASTER_WATER.md`.

## 2026-12-24 follow-up: nine live collectors close the batch-101 gaps

Added hand-written collectors: `idwr-weekly-provisional` (1,340 rows),
`jma-tide-prediction` (2,868), `estat-medical-latest`/`estat-isa-latest`/
`estat-corrections-latest` (latest-date resolvers; medical 101, corrections 218,
ISA resolves 132 files and stored 108,910 rows before a 1,000 s audit timeout),
`mlit-river-water-quality` (CSRF/async water-quality download pivot, 12 rows
for test station), `nies-tenbou-gisplus` (140,872 rows, latest year per series,
all archive members), `nies-gio-ghg-inventory` (5,548 rows), and
`mhlw-ndb-open-data` (2,351-file catalogue across 12 rounds). All verify via
`audit_registry_emit` except the noted slow ISA full run; registry 257,872 /
static 257,854. Detail: `native/collectors/OSINT_SOURCES_BATCH_101_JP_DISASTER_WATER.md`.

## 2026-12-23: batch 102, Japanese entity-level corporate/legal/property/licensing/procurement sweep

554 rows across `hp3b102_jpcorp` (91), `hp3b102_jplegal2` (277), `hp3b102_jpprop`
(41), `hp3b102_jplic` (85) and `hp3b102_jpproc` (60), covering 492 distinct live
endpoints; 554/554 probe PASS and 554 OK in emit audit with 618,895 records
(the duplicate MIC political-funding index row was dropped at final lint).
On the branch before merge, registry 258,427 / static 258,409. Detail:
`native/collectors/OSINT_SOURCES_BATCH_102_JP_ENTITY_RECORDS.md`.

## 2027-01-01: batch 103, more parties, unions and airports from batch 89's staging record

Batch 103 fetched again the 834 staged feeds the registry still did not read
(775 answered with a feed). It kept feeds with an item since 2026-12-18 (two
weeks, because of the holiday lull) and at least 3 items, one row per host,
and read the item titles of all 252. Thirteen were left out, twelve of them
hosts now serving unrelated content and one a duplicate of a registered feed.
The engine emitted 235 of the 239 rows, and they stored 3,858 records (159
parties, 72 unions, 4 airports). The four engine failures (two 403s, one
transport failure, one body that did not parse) are recorded unmeasured in
`docs/rejected-sources-batch103.tsv`. Registry floor 294,699 (294,651 static).
Detail: `native/collectors/OSINT_SOURCES_BATCH_103_PARTIES_UNIONS_AIRPORTS.md`.
