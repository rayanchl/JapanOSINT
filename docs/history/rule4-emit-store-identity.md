<!-- Dated history moved out of CLAUDE.md on 2026-11-16 (verbatim, unedited): Rules 4, 4b and 4d: emitting, storing, identity keys, collisions, filters. -->
<!-- CLAUDE.md holds the current rules; where this text contradicts it, CLAUDE.md wins. -->

## 4. Fetching is not emitting — prove the second one

`probe_hp_batch.py` proves an endpoint answers and that its body parses. It says
nothing about whether the **engine** turns those records into `intel_items`, and
the gap between the two is not small. Batch 18 was fully probe-verified, and
when its 223 rows were first run through the actual binary, **59 of them fetched
real records and stored none** — `DATAPLANE_TELNET` fetched 36,166 and emitted
0, exit code 0, run reported successful. That is the same invisible nothing as
an `EMPTY_RESULTSET` source.

```sh
cd native && make batch-gates MANIFEST='../docs/candidate-sources-batch<N>.*.txt'   # exclusions, pagination, reachability, probe → .run/batch-gates/pass-ids.txt
python3 tools/audit_batch_emit.py ../docs/candidate-sources-batch<N>.*.txt --bin ./bin/japanosint --jobs 6
```

Run it before believing a batch. `DROPS_EVERYTHING` is the verdict that matters;
`diagnose_emit_keys.py` then separates the three causes, which want different
fixes (an engine bug, a per-row `title_keys`, or a row that is not a record
source at all).

### 4b. Emitting is not storing either

`records=N` counts `emit()` CALLS. The sink upserts on `remote_key`, so a source
whose records key onto each other reports a healthy N and stores one row — and
**every check in this file is blind to it**, because emit really was called.

Measured over a 1,197-source sweep: 46 hpengine rows losing 114,795 records per
pass. `ECDC_RESPIRATORY` emitted 12,648 and stored **31**.

**The same defect existed independently in all three record paths** —
`lib/jsonlist.c` (`us-openfda-device-pma-detail`: 109 emitted, 1 stored),
`lib/hpengine.c`, and `lib/geojson.c` (474 rows rescued across 45 geo sources,
454 of them from one). Fixing one left the others losing data, which is the
strongest argument in this repo for looking for the *other copies* of any bug
you fix. All three now carry a collision guard that flags records colliding
within one page/array and disambiguates them by CONTENT hash — so byte-identical
records still collapse (real dedupe) while records that merely share a key are
all kept. Nothing is invented, and nothing that differs is merged.

The trap that makes this easy to introduce: `id_keys` is a MANIFEST DECLARATION,
not the upstream's identity. Declaring a dimension (`id_keys=country_code` on a
weekly time series) as the record id silently discards the series. When you add
a row, check that its `id_keys` is unique per record, not per group:

```sh
./bin/japanosint --run <ID>          # the run line now states BOTH numbers
sqlite3 $JO_DB "select count(*) from intel_items where source_id='<ID>'"
```

**In `id_keys`, `+` COMPOSES and `,` CHOOSES.** `year+quarter+item` joins all
three into one key; `year,quarter,item` keys on `year` and never reads the
rest. They nest: `a+b,c` = "a+b, or else c". Use `+` whenever identity is a
tuple of dimensions, which is most statistical and regulatory tables.

Getting this backwards fails SILENTLY, and it is the most repeated mistake in
this file's history: 26 rows written in the 2026-09 fix pass used commas
meaning composites. They looked right because the in-page collision guard
content-hashes records that collide inside ONE page — the same key recurring
on a LATER page still collapsed at the sink. `FINRA_OTC_BLOCKS` emitted 2,000
and stored 476 (its distinct first-token values) until the commas became
pluses, then stored 2,000. A single-page `--run` cannot see this; only the
registry sweep can.

The generated `VJSON` fleet has the same question and a smaller answer:
`VJSON` keys on a fixed precedence list (`id`, `uid`, `guid`, `uuid`, `_id`,
`identifier`, `code`, `key`), and **`VJSON_KEYED(..., IDFIELD)`** overrides it
with ONE named top-level field. **`VJSON_IDKEYS(..., IDKEYS)`** takes a
COMPOSITE, with the same `+` semantics as hpengine's `id_keys`
(`collectors/sources/_vjson_idkeys.inc`, a shim sink that replaces the uid and
touches nothing else) — this paragraph used to say "there is no composite form:
hand-write a `run()`", which was true when it was written and has been false
since 2026-09-14. A stale capability claim costs a session the work of
hand-writing what a macro already does. The hand-written form is still there
for a row that needs more than an identity (`geo_tidesandcurrents_currents` at
the top of `collectors/feed/generated/vsrc_environment_3.c`: `pw_walk` +
`jsonlist_emit_ex`). Delete the `VJSON(...)` block you replace; leaving both
defines the source twice and breaks the build.

**And the precedence list finding NOTHING is the expensive case, because it
then keys on the record's first scalar.** Measured 2026-10-22 by the
registry-wide sweep: Catalonia's two climate atlases
(`eur-soc-cat-tqdx-tz5i`, `eur-soc-cat-9ehv-pmf5`) carry
`codi_municipi, nom_municipi, cap_municipi, variable, unitat, valor` and not one
name on the list, so every municipality's whole series collapsed onto the
municipality — 15,152 emitted / 4,615 stored and 3,788 / 1,265, **14,060
records a run**, rc=0 both times. The upstream was measured before the key was
touched, as a collision verdict requires: 947 municipalities (Catalonia's own
count) x 16 and x 4 variables = exactly the emitted counts, and
`codi_municipi+variable` is distinct on all of them. After:
15,152 / 15,152 and 3,788 / 3,788.

**The same sweep then found eleven more of it on one portal**, Colombia's
`datos.gov.co`, and ten are fixed for **16,545 more records a run** — 30,605
with Catalonia's two (`docs/OPEN_ITEMS_2026-10-20.md`, item E7). Three things
from that pass generalise:

* **The minimal key a search finds is not the record's identity.**
  `fechaobservacion` alone is distinct over 1,000 IDEAM weather observations and
  is the WRONG key: a station network records many stations at one instant, and
  the sample only looks unique because it is ordered by `:id`. The right key is
  `codigoestacion+codigosensor+fechaobservacion`, which is also 1,000 of 1,000.
* **A longer key is not automatically a better one.** The one row left unchanged
  is `lat-co-dispositivos-med`: its best reachable key is 961 of 1,000, no
  better than the 3.85% it already loses, and reaching 1,000 of 1,000 needs nine
  fields of which **539 of 1,000 rows are missing at least one** — a key that
  degrades for half the collection. INVIMA's device register does not expose its
  own record granularity, and writing that down is the result.
* **Measure the key over TWO pages, not one.** A key unique inside one page and
  repeating on the next is the exact shape rule 4b's comma-vs-plus note
  describes, and a single `--run` cannot see it.

**A THIRD portal family then taught the opposite lesson, from the same
symptom** (2026-10-22): 32 North American Socrata city rows reading COLLISION
for 24,536 records a run. Nineteen ship on the dataset's own documented row id
for **22,676 records a run** — 53,281 across the three families — and the three
findings that generalise are:

* **TWO PAGES CAN BE TOO FEW.** `id` is distinct on all 800 sampled Chicago
  energy-benchmarking records and collapses 4,500 of 8,000 in the engine,
  because the first 800 are all `data_year` 2019 and the dimension that breaks
  the key does not appear until page four. `id+data_year` stores 8,000 of 8,000.
  A sample that never reaches the breaking dimension reads exactly like a unique
  key.
* **THE CONTENT-HASH FALLBACK CAN BEAT A "REAL" ID.** Four of the 32 were
  changed, measured, and REVERTED because the id made it worse:
  `nam-chicago-crimes-recent` (`case_number` 6 collisions against the
  fallback's 2 — CPD files several offences under one case),
  `nam-chicago-towed-vehicles` (140 against 78),
  `nam-norfolk-streetlights-and-outages-reports` (168 against 155) and
  `nam-providenceri-providence-tree-dataset` (52 against 4). Where a record has
  no stable identity, VJSON's fallback hash of (title, link, date) separates
  rows that a weak id merges. **Compare the proposed key against the row's
  CURRENT loss and keep the fallback when it wins** — the opposite of what
  Catalonia and Colombia needed, reached from an identical starting symptom.
  Nine of the 32 keep their fallback for that reason, each with its arithmetic
  in `docs/OPEN_ITEMS_2026-10-20.md`.
* **A minimal-key search offered `shape_len` (a geometry LENGTH),
  `offense_date` (a timestamp) and `link` (a URL)** as unique keys on three of
  these datasets. Same rule as the IDEAM timestamps, three more times.

**TWO SIBLING ROWS ON ONE PORTAL, ONE NEEDING A KEY AND ONE NEEDING TO KEEP
THE FALLBACK** (2026-10-25, Colombia's SECOP I and II on `datos.gov.co`). Both
read COLLISION, and the reading that decided each is the row's CURRENT loss
rather than how good the candidate key looks:

* **`gov-co-secop1` lost 294 of 1,000 a run.** No field on a SECOP record is in
  VJSON's uid precedence list, so it fell back to hashing (title, link, date) —
  and no TITLE key matches either, so the label is the record's FIRST SCALAR,
  which is `entidad`: the contracting authority. Every procurement DANE
  publishes shared one uid. Measured over twenty pages, 1,000 records: 979
  distinct whole records and `id_del_proceso` is **979**, equal to it, so it is
  the identity and the 21 repeats are the upstream's own bytes. Keyed:
  **707 → 981 stored** (979 records plus two notices).
* **`gov-co-secop2` lost 2 of 1,000 and KEEPS the fallback.** Same portal, same
  shape, opposite answer: 1,000 records, 1,000 distinct whole, and the best
  field key is `numero_del_contrato` at **943** —
  `codigo_entidad_en_secop+numero_del_contrato` and
  `numero_de_proceso+numero_del_contrato` are also 943. Declaring the "real" id
  would lose 57 records a run where the content hash loses 2. **A contract
  number is not unique in that register and the register publishes nothing that
  is**, which is the result, and the row says so.

Two process notes from doing it, both of which nearly cost a wrong change.
`numero_del_contrato` is 250 of 250 over 250 records and 943 of 1,000 over a
thousand — **"two pages can be too few" is not a special case, it is the normal
case**. And the engine run that "proved" the first fix stored 705, two fewer
than before: there was a COMPILE ERROR in the file, so the binary was the
previous one. `VJSON_IDKEYS` lives in its own include
(`collectors/sources/_vjson_idkeys.inc`), not in `_verified_macros.inc`, and a
file using it has to pull it in — the error names a column in the macro's
argument list, which reads like a bad argument count rather than a missing
definition. **Check the build's own exit before believing a measurement taken
after it.**

**A FIELD CALLED "UNIQUE IDENTIFYING NUMBER" IS UNIQUE WITHIN A SESSION**
(2026-10-24, `collectors/pivot/table/hp3b20_parliament.c`). UK Parliament's
linked-data API gives every question a `uin`, which is what Hansard calls it
and what the row keyed on — and it RESTARTS each parliamentary session, so it
identifies a question within a session and not a record. The upstream proves it
on its own filter endpoint in one request: `commonsoralquestions.json?uin=901763`
answers `totalResults: 8`, eight different questions tabled between 2024-02-27
and 2026-10-22; `uin=HL1000` answers 11 Lords written questions. `_about` — the
resource URI the envelope gives every record — is distinct in each of those
answers and over a 10,000-record walk. **Ask the upstream for ONE value of the
key you are about to trust**; a name is not a measurement, and a dimension that
is genuinely unique per session looks unique in every sample taken from one.

Three things about it generalise past Westminster:

* **The fix already existed, in the same file, for one of seven rows.**
  `UKPARL_LDA_EDMS` carried `id_keys = "_about"` under the comment "edmNumber
  restarts every session" — written a month earlier, applied to that row, and
  not to its six siblings, four of which key on `uin`. This file's "look for
  the other copies" lesson at its smallest scale: the other copies were
  twenty lines away.
* **The symptom's SIZE depends on the page order, so it is not a measure of
  the defect.** The sweep read 1,018 of 10,000 collapsing under the upstream's
  default (newest-first) order; the ascending walk the cycle needs makes it
  **1,910**, because sorting by date groups each session's reused numbers
  together. A collision count is a signal that the key is wrong, never a
  budget of what it costs.
* **Three of the four rows read OK, and were just as broken.** Their first
  twenty pages are one chronological slice where a session's numbers do not
  repeat, so `stored == emitted` on run 1 of a cycle whose later runs would
  collapse. A `page_resume` row's key must be unique over the WHOLE
  collection; measuring run 1 cannot see that.

Measured after: 10,000 of 10,000 on all four, and 20,000 distinct over two
consecutive runs of the oral-questions row against one database with the
position advancing `_page=20` → `_page=40`.

**AND THE SAME LESSON AGAIN A DAY LATER, WITH ITS ANSWER TEN LINES AWAY**
(2026-10-25). `TX_TCEQ_NOTICES_OF_ENFORCEMENT` keyed on `noe_id`, and a NOTICE
of enforcement covers several investigations — so it identifies a notice and
not a record, exactly as a `uin` identifies a question within a session. The
upstream proves it in one request: noe_id 459,430,322,011,133.00 carries two
rows differing in `invstn_no` (920618 against 1120136) and in the docket's own
date suffix — two real investigations under one notice, not a repeat. Over the
whole 20,000-row read: 20,000 distinct WHOLE records against 19,595 distinct
noe_id, and the best composite the columns admit (`noe_id+invstn_no`) is still
three short. The fix is `:id`, Socrata's own row identifier, 20,000 of 20,000
distinct — **which the sibling `TX_TCEQ_VIOLATION_CITATIONS` ten lines below in
the same file had keyed on all along**, the `_about` case repeating at the same
tiny scale. It needs `$select=*,:id`: Socrata does not serve `:id` unless it is
asked for. Measured after: 20,000 emitted, 20,001 stored, the +1 being the
notice that discloses the 9,092 the cycle still owes.

**The opposite verdict on the same symptom, measured the same hour.**
`PUBDEV_ALL_PACKAGES` loses ~655 of 93,353 a run and its key is RIGHT:
`/api/package-names` declares exactly the 93,353 the row emits, and a registry
namespace cannot repeat a name. The cause is this file's newest-first hazard —
page 1 carries packages published today and page 900 carries 2019 — so each
package published during the four-minute walk is inserted at the HEAD and
shifts one record across every page boundary still below it; seven
publications with ~93 boundaries left each is the 655. No sort exists to pin
it, established with controls: four sort spellings AND `frobnicate=7` AND
`sort=notacolumn` each return a page byte-identical to the plain one, so the
endpoint discards its query string entirely. Re-keying would turn one
package's two sightings into two packages. **So a collision rate says nothing
about which of the two findings you have** — one key was a dimension and one
was correct, and only the upstream's own count told them apart.

**AND THE DECLARED TOTAL WAS ONE LEVEL DOWN IN THE ENVELOPE.** All seven rows
said "the upstream declares no total", which was true of what the ENGINE could
see: `lib/jsonlist.c`'s shared list carried `totalResults` at the document root
and `result.count`, not the Linked Data API's `result.totalResults`. Added
there rather than in a row, for the reason `response.numFound` is there — it is
the API family's envelope — and the rows now disclose their real remainder:
71,323 Commons oral questions, 649,660 Commons written, 107,034 Lords written,
604,935 answers, 45,235 early day motions. It also exposed a page ceiling that
had been invisible for exactly the reason this file names: **`_pageSize` is
IGNORED on the `edms` endpoint alone** (it echoes `itemsPerPage: 100` for every
value from 100 to 1,000, where `commonsoralquestions` honours 1,000), so the
row asked for 500, got 100, and twenty pages came to **2,000 — ceiling x page
size, never an upstream's own total** — against the 45,235 it now names. At 453
pages that is over the 200-page cost ceiling, so it keeps its cycle with
`page_max = 200`: 20,000 records a run and three runs to the whole series,
measured at 200 requests and 8.3 MB.

The two divisions rows are the **control** and keep `uin`: their collections
read whole (5,553 and 2,089, each equal to its own declared total) with every
uin distinct, so a division number IS a record identity. The sort parameter was
confirmed the way batch 55's was — `_sort=notacolumn` and `frobnicate=7` are
both HTTP 400, so this endpoint validates its query string and an accepted
`_sort` is being honoured rather than ignored.

If the second number is smaller than the first, the row's identity is wrong.

**The run line says it without being asked.** `core/intel.c` counts the DISTINCT
uids a run upserts and `core/scheduler.c` prints it, so the two numbers arrive
together and the defect is legible without a second command:

```
[sched] ANTARES_LOCI run rc=0 records=1001 7388ms stored=1001
[sched] WHO_XMART_WHSA_FACT run rc=0 records=10001 7935ms stored=2 \
        UID-COLLISION: 9999 of 10001 emitted records collapsed onto a uid already written this run
```

`stored` is DISTINCT-UID, not rows-inserted, and the difference matters: a
scheduled source re-fetching an unchanged feed inserts nothing and updates
everything, so rows-inserted would report total loss on every ordinary re-run.
A metric that cries wolf on every re-run is one nobody reads when a real
discard happens. Distinct-uid is stable across re-runs and moves only when a
run's own records collapse onto each other. It also lands in
`fetch_log.stored` (NULL = not measured, negative = a floor), so the history is
comparable and not just whatever run a human happened to watch.

The `stored=` field is appended AFTER the duration deliberately — eight parsers
in `tests/audit/` and `tools/` match `records=(-?\d+) (\d+)ms` as one unit.
Two later fields follow it the same way. `notices=N` counts the
collector-*-notice records, and UID-COLLISION is judged against stored MINUS
notice uids (a notice used to hide one collision). `failed=N EMIT-FAILED: …`
counts emits the sink refused (SQLITE_BUSY, a failed COMMIT): before it, a
lock held by the WAL checkpoint pod lost records with nothing on the run line.
`stored=` itself still equals the DB's distinct-uid count.

**A UID-COLLISION of exactly one page size on a `page_walk` row is the walk
colliding with itself, not a key defect.** A walk whose URL carries no page
number fetches it bare and then asks for `page=1`, because which base the API
uses is not knowable from the URL (the probe under `page_walk` above); a
1-based server answers page 1 with the page already read, the repeat guard
recognises it and the walk goes on — but BOTH pages were emitted, so one page
size's worth of records collapse onto uids this run already wrote.
`us-sf-311-open311-requests` reported 107 collapsed across 39 pages and
**exactly 100 across 16** (measured 2026-10-24), and binding `&page=1` into the
URL took it to 14. So subtract one page size before reading a collision on such
a row, or bind the first page and remove the artifact — and do NOT widen
`id_keys` to chase it, which is the same mistake the inclusive-cursor note
makes one mechanism over.

**That shape needs THREE conditions together, and the fix is in the probe, not
in rows.** A full first page (a short page ends the walk, so no probe is ever
issued — `us-austin-apd-crime-arcgis` reads 297 of a declared 1,000 and is
therefore immune, which also means RAISING a page size below a collection's
true size can turn a safe row into an exposed one); no page number bound in the
URL; and a delay between the two requests long enough for the collection to
move, which on an hpengine row means a detail hop, because `hp_emit_record`
spends the detail budget per record INSIDE the page loop. Measured on the
registry: of 351 hp rows declaring `resultRecordCount`/`maxFeatures` with a
page cursor, only THREE also declare a `detail_url` — `CA_CALGEM_WELLS` and the
two `IMF_PORTWATCH_*` rows, all at `page_size=1000`, so the false collapse
would have been 1,000 records rather than 100. Their retained `fetch_log` shows
it never fired: every recorded run has `stored` at or just above
`records_fetched` (the surplus is notice uids). `log-retention` prunes that
table, so absence there is not proof of never — but it is the only evidence
available and it points one way.
The remedy is `jsonlist_page_fps()`: the probe's verdict is settled by record
IDENTITY — each record's own content hash, as a SET — because a reorder cannot
move a set, while the ordered 8-record `jsonlist_page_fp()` keeps its original
and correct job of asking "has the server re-served the page we just read".
And the re-served page is NOT skipped wholesale: a record that arrived between
the two requests is on that response and on nothing read so far, so dropping
the page would discard it. The probe emits the complement. `hptest` 28c (pure
reorder), 28d (a new record at the head of the re-served page) and 31e (the
same in `jsonlist_emit_paged`, because a shared decision needs both copies
fixed) pin all three halves.

**What is left after that subtraction is told apart by the run's DURATION, not
by the count.** The same row read 98 distinct of 100 in 26 s and 66 of 100 over
164 s: an index with no stable order reshuffles under a slower walk, so a key
defect gives the same number twice and a reshuffle does not. The `secs` column
in `audit_registry_emit.py`'s output therefore separates "the upstream
reordered under us" from "this row's identity is wrong" with no sort probe at
all — and it is the reason a fast probe cannot certify a slow walk. When the
answer is the reshuffle, check that a sort is actually available before
declaring it fixed: **a 200 is not evidence a sort landed.**
`mobile311.sfgov.org` accepts `sort`, `order` and `order_by`, answers 200 to
each, and honours none.

Sweep the whole registry for both failures, not just a batch:

```sh
python3 native/tools/audit_registry_emit.py --bin ./bin/japanosint \
        --scheduled --jobs 6 --timeout 220 --out sweep.tsv
```

It runs each source against a fresh copy of a warm template DB and reads the
stored count back out of that database as well as off the run line — two
independent readings, because a checker that believes one self-report is how
260 silent sources got through in the first place. Verdicts: `OK`,
`EMITS_NOTHING`, `COLLISION`, `SLOW` (hit `--timeout`; unmeasured, not failed),
`NEEDS_ENTITY`, `SINK_MISMATCH`.

### 4d. Answering is not answering THE QUESTION

Every gate above counts records. None of them asks whether the records are about
the thing you asked for. Three APIs in batch 21 accept a filter, **silently
ignore it, and return the whole unfiltered collection with HTTP 200**:

* EPA Envirofacts, given a column that does not exist
  (`tri_reporting_form/facility_name`) → 10,000 unrelated records
* the German BMJ portal, on `court` / `documentNumber` / `dateFrom`
* Health Canada MDALL, on an unvalidated query → the entire 21 MB table

probe PASS. emit OK. `stored == emitted`. Every gate green — and the row is an
ENTITY PIVOT, so an analyst asking "what do we have on X" gets thousands of
records about everything else, attributed to X. **That is worse than a source
that returns nothing: it is a confident wrong answer**, and no amount of record
counting can see it.

The check is one extra request: ask the same endpoint about an entity that
cannot exist. A working filter returns nothing, or something much smaller. A
filter being ignored returns the same collection it just returned for the real
entity.

```sh
python3 native/tools/probe_hp_batch.py docs/candidate-sources-batch<N>.*.txt --check-filter
```

Opt-in because it doubles the request count for pivot rows. Run it at least once
per batch, and treat `FILTER_IGNORED` as fatal — the row must be dropped or
re-pointed at a parameter the upstream actually honours.



## Added on main, 2026-11-14 to 2026-11-29

<!-- Appended verbatim at the 2026-11-29 merge of origin/main: what main added or changed after the fork point 152a492b. Base-file positions in each marker. -->

<!-- main hunk (diff 3038c5030,5032) -->
**`SIZE_CAPPED`** (hit `--file-limit`; also unmeasured, and raising `--timeout`
cannot move it — the two kill lines want opposite knobs, see rule 1's note on
the 2026-11-12 SLOW re-read), `NEEDS_ENTITY`, `SINK_MISMATCH`.

<!-- main hunk (diff 3069a5064,5101) -->
**SCHEDULED ROWS HAVE THE SAME CHECK NOW: `tools/audit_scheduled_filter.py`**
(2026-11-16, `docs/scheduled-filter-2026-11-16.tsv`). `--check-filter` only
asks rows with an entity token; a filter VALUE frozen into a scheduled URL was
checked by nothing, which is how eleven d-portal rows stored one global slice
under eleven country names. The tool groups scheduled rows whose URLs differ in
ONE query parameter (family of 3+), and asks one member for its real value, a
sibling's and an impossible one. 2,224 families; 407 measured in ~1,460
requests: **393 honoured, 8 ignored (38 rows), 78 unmeasured.** It does not
cover path-slug families, bespoke collectors, VRSS/VCSV or POST rows, and says
so as rows (`NOT_RUN`), not as silence. Three shapes it found:

* **A REDIRECT THAT DROPS THE QUERY STRING.** `www.data.go.jp` 301s to
  `data.e-gov.go.jp` with a `Location` that carries the path and nothing after
  it. Fourteen `eas-datagojp-topic-*` rows therefore each stored the same first
  10 of 18,829 datasets under their own topic (200 / 66,140 bytes / 10 records
  for `AED`, `バス` and an impossible word). Asked of the target host they read
  967 to 2,000 each. **And a note in the tree had blamed the API**:
  `JPOD_DATAGOJP_INDEX`'s description said `package_search` "ignores rows,
  start and every filter alike", and the per-organisation and free-text forms
  were "rejected outright" on that reading. The API was fine; the hop ate the
  parameters. That row is removed — through the redirect it was the read
  `JP25_JPNATGOV_EGOV_CKAN_LIST` already makes, hidden from `dup-endpoint` by
  the host name. **When every parameter is ignored, look at the redirect chain
  before concluding anything about the endpoint.**
* **The `&amp;` population again, in a batch the October pass predates.** Six
  municipal feed families sent a literal `&amp;type=` / `&amp;dirId=`, so every
  value drew the default feed. Eight rows are decoded (each its own feed, 1 to
  123 records, engine-measured); twelve are removed because their decoded URL
  is ALREADY registered by batch 43 — batch 57 had re-found the same feeds and
  the `&amp;` was the only thing keeping `dup-endpoint` from saying so.
* Three ArchDaily "editions" redirect to one global feed; two removed.

Two things the tool cost. Its first impossible value, `zzqq9`, returned 100
records on about twenty CKAN searches (the search splits at the digit), so an
ambiguous result is retried once with a letters-only value. And "same count,
bytes within 1%" flagged 16 pairs of FULL pages holding different records as
identical; the verdict needs matching record hashes now. Both are fixtures.



## Correction from this branch, 2026-11-30 (moved verbatim from CLAUDE.md at the 2026-12-07 merge)

* **CORRECTION, 2026-11-30: THE BULLET BELOW HAS THE RUN LINE BACKWARDS, and
  the "fix" it records hid collisions.** `records=` is `cs.n`, and `count_emit`
  (`core/scheduler.c`) has sent every `collector-*-notice` to `cs->notices`
  since 2026-10-12 — so `records=` EXCLUDES notices and only `stored=` includes
  them. Measured: `uk-govuk-search-cma-cases` at `JO_PAGE_MAX=2` prints
  `records=200 stored=201 notices=1` with 200 real rows in the database. The
  test `rows + notices < emitted` therefore forgave one real collapsed record
  per notice, and two of that change's own "healthy" fixtures were collisions.
  The only disclosure counted into `records=` is `collector-fetch-failure`, so
  the test is `rows + fetch_failure_rows < emitted` now, with 13 fixtures (9
  fail against the old logic). The five rows the bullet calls false positives
  had `emitted == stored` with a notice among the stored uids, i.e. one record
  each really had collapsed. The column split that follows it (42 rows
  "purely for having filed a notice") is unreliable for the same reason and
  has NOT been recomputed.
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

**Socrata `:id` on replaced datasets, the whole tree (2026-12-07,
`docs/socrata-id-replaced-2026-12-07.{md,tsv}`).** Every scheduled row keyed on
`:id` was asked `min/max(:created_at)` and `count(*)`: 10,928 rows, 9,410 with
rows older than thirty days, **1,227 whose every row was created in the last
thirty days**, 291 unmeasured. 1,173 of the 1,227 are younger than the day the
tree first read them, so the replace is observed. 201 are keyed on a publisher
field that reaches the dataset's distinct-record ceiling over the whole dataset
with no row missing it (24 older rows read by hand, the rest by a single
identifier-named column), 1,024 on `$record`, 2 unchanged. A surrogate-named
column (`id`, `record_id`, ...) that reaches the ceiling was not taken on 72
rows: whether it survives a replace is unmeasured. **A row keyed on a
publisher field must not select `:id`**: the in-page guard hashes the whole
record, so `:id` keeps byte-identical rows apart under a suffix that re-mints
with it (412 stored for a 411-record ceiling until `$select=*,:id` became `*`).
Engine: 1,202 of 1,225 changed rows store exactly the distinct-record count of
what they read; the other 23 are a dataset moving between two readings (6) or
NYC's portal answering 503 (17).

**Platform row ids on replaced datasets, batches 74-80 (2026-12-09,
`docs/id-rekey-replaced-2026-12-09.{md,tsv}`).** The same question for the
batches generated after it. Socrata (batch 74, 13,025 `:id` rows): 24 datasets
were replaced on 2026-12-07/08, after the batch's own reading; 3 keyed on a
publisher field, 21 on `$record`; 29 unmeasured. **CKAN `_id` is a different
case**: a datapusher/xloader reload numbers the table from 1 again, so `_id`
churns only where the publisher deletes and re-inserts through the datastore
API and the sequence continues. Of 22,022 rows read (changed in thirty days),
134 hold only `_id`s above the first load and 12 have lost more than half of
the ids ever minted; a two-reading snapshot saw four WPRDC rows re-mint 20 of
20 content-identical rows within two hours. Those 146: 37 on a publisher
field, 109 on `$record`. Engine: 170 of 170 changed rows store exactly the
distinct count of what they read. Found and not changed: a `1..N` reload that
inserts or re-sorts rows moves records between `_id`s (9 of 826 measured, 8 on
`data.gov.lv`) — no growth, but one record overwrites another.

**CKAN `_id` reuse, the nine tables (2026-12-11,
`docs/ckan-id-reuse-2026-12-11.tsv`).** The nine `1..N` tables the 2026-12-09
pass saw move records between `_id`s (8 on `data.gov.lv`, 1 Navarra air
quality) were read whole. Only the two weather-warning tables have a publisher
key that reaches the distinct-record ceiling with no row missing it:
`WEATHER_WARNING_EV_ID+NOV_ID` (warning x municipality, 25 of 25) and
`WEATHER_WARNING_EV_ID` (1 of 1). The other seven are on `$record`: their best
key without a date or most of the record stops short (house register documents
19,746 of 19,779; cadastre objects 136,736 of 136,768; building-company
classifications reach 9,350 only with the `Datums_no` date; Navarra's only
reaching column is the measurement timestamp). `$record` skips `_`-fields, so
`_id` does not enter the hash. Engine, one run at a time on a fresh database:
9 of 9 store exactly the distinct count of what the run reads (4,524 of 4,893
for the repairs table, whose upstream repeats 369 records byte for byte).
`audit_distinctness.py` reports a `$record` row as KEY_UNMATCHED (it falls back
to a content hash, which is the same thing).

**Pivot repair, second round (2026-12-07,
`docs/pivot-repair-2026-12-07.{md,tsv}`).** Of the 84 pivots the 2026-12-06
sweep left at HTTP 400/404, **nine had a request no sample could satisfy**:
`{qU}` upper-cased a GHSA id whose suffix is lower case (deps.dev and OSV
match ids case-sensitively), `{ql}`/`{q}` percent-encoded the slash of a
two-segment path (Docker Hub, CIRCL vendor/product — now `{qa}/{qb}`), a
Riksbank template filled two DATES with the digits of a series id, a numeric
gate demanded four digits of a three-digit M49 reporter code, and two GLEIF
parent lookups without `array_path = "."` stored an address-change EVENT of
the parent instead of the parent (fixed on all four GLEIF single-record rows).
**Read the row before choosing a sample: a 400/404 on an id-taking pivot is
as often the template as the id.** Two refusals were the `Accept` header, not
the agent (Fedlex SPARQL and the DOF API answer `application/json` with 406).
The agent ladder over 118 refusing hosts recovered two (`dfpi.ca.gov`
`HA_NOCOLLECTOR`, `www.viaggiatreno.it` `HA_CONTACT`, each twice through the
engine); 33 refused every rung with a plain 403 and 32 with a Cloudflare
challenge. Serial probes at 0.5/2/5 s cleared no 429 host, so no gap was
added. Measured on the 109 pivots touched: `DATA` 16 → 50; 29 pivots
labelled (unlabelled 1,362 → 1,333) and 46 more verified samples.
