<!-- Dated history moved out of CLAUDE.md on 2026-11-16 (verbatim, unedited): the long "The registered count was ..." series and the merge decisions behind it. -->
<!-- CLAUDE.md holds the current rules; where this text contradicts it, CLAUDE.md wins. -->

**The registered count is MEASURED ON THIS MERGE** (2026-10-25, the fifth merge
of main into this branch): `make source-count` is the number, never the
arithmetic, and the removals on both sides are why. This merge took main's
2026-10-25 HTML reachability sweep, and resolving it per row is the lesson
worth more than the count — **main's sweep measured ten of this branch's rows
at a URL they no longer carry.** Of the 23 rows in conflict, 13 had been
re-pointed here and measured on the new endpoint (the ZA gazette 3 anchors for
a real entity and 0 for an impossible one, Municipal Money 39 facts of a
declared 39, the ECB workbook, four Stortinget exports, Eduskunta's
`avoindata` API, and the three bulk-file stand-ins), so main's 404 is a true
reading of a dead path and a false one about the row that replaced it. The
other 10 were byte-identical to what main measured dead in two passes with the
page, the bare path AND the site root each checked, which is stronger than
this file's own "one probe is one reading" — so those removals stand, four of
them overturning a decision taken here to keep a dead pivot "disclosing".
**Both sessions had measured the same fact** (this branch's own note says
PMDA's search "answers the form page to every POST constructible here" and the
Assemblée's "404s with no form"); they differed only on the policy, and the
tree's own precedent settles it, from the FAA case: "Three sources removed
rather than left registered and failing every run." The three stand-in rows
that replaced them survive, so no coverage is lost. **A sweep's verdict is
about the URL it sent, not about the row's name** — re-read a removal against
the row as it stands now.

**The count measured on 2026-11-14 is 85,767** (batches 58–63 landed after the text below was written; `make source-count` and `tools/registry-floor.txt` are authoritative, and the figures below are dated history).

**The registered count is 61,527** (2026-10-30, `make source-count`, both
floors re-recorded from that build): 57,905 plus **batch 57's 3,622 Japanese
rows** — eight beats in `collectors/pivot/table/hp3b57_*.c`, every one measured
through the engine (3,580 OK, 346,732 records emitted in one pass, and NOT ONE
`DROPS_EVERYTHING`). Full note: `native/collectors/OSINT_SOURCES_BATCH_57_JAPAN.md`.

The method is batch 42's and 46's at national scale — **ask the publisher's own
homepage what it declares** — seeded from Wikidata's P856 for 1,797
administrations and 5,186 institutions, with every class id resolved through
Wikidata's own search API rather than recalled, because a wrong QID returns an
empty result set that reads exactly like a class with no members. Four things
it cost, each a mistake this file already names, caught before it shipped:

* **An exclusion list built by regex missed 1,499 duplicates.** A scan of the
  tree's C found 89,119 URL literals and looked thorough;
  `batch_exclusions.py --bin` then reported 1,499 municipal rows already held
  by batch 50 and the `vsrc` government feeds, and printed why — *"id set:
  57905 from the binary's registry (regex scan of the tree finds 46142)"*. That
  beat went 2,069 → 570. **Pass `--bin`: an approximation of the registry is
  not the registry.**
* **The first cut repeated the batch-47 mistake with the answer already in
  hand.** The feed pass had put museums, hospitals, libraries and universities
  in ONE beat labelled `science`, and the WordPress sweep grouped by host
  suffix, so copying batch 45/54's `jpwporg → grp_legal` would have filed 697
  hospitals and museums under Legal. Every row was re-beated by the class the
  HARVEST measured for its host — and, where an institution's feed lives on
  blogspot or tumblr, by the Wikidata QID in the row's own id. 0 left
  unclassified. **A beat named after the tool that found it is not a
  classification.**
* **`science` and `organization` are not categories this tree resolves**, which
  is what `collectors-def-check` was reporting as `UNASSIGNED`. No `OVERRIDES`
  entry was needed in the end: once each beat carried the category it really is
  (`research`, `education`, `health`, `culture`, `infrastructure`, `police`),
  all eight keys were grouped automatically — 640 collectors, 0 unassigned.
* **A sweep's cost must be MEASURED, not extrapolated from one run.** The emit
  sweep was abandoned at 8 jobs after three runs took 35-66 s each and
  projected to five hours. A 341-row stratified sample then measured the real
  throughput, and the full 3,622 ran in **20 minutes at 20 jobs**: these rows
  are network-bound across ~2,500 distinct hosts, so concurrency buys almost
  linearly and a single run's duration predicts nothing. Same error family as
  reading a file's size as progress.

Two beats are MEASURED BUT NOT REGISTERED, in
`docs/staging-sources-batch57.jpwp{media,corp}.txt` (2,094 rows), held back for
one reason: they are the beats still grouped by host suffix rather than by a
measured publisher class, so registering them would re-introduce the second
correction above. They are a record, not a to-do list.

**The registered count is 57,905** (2026-10-28, the merge of the two
readings below). MEASURED on the merged tree with `make source-count`, and
only then cross-checked, which is the order this file accepts: 57,921 less
the twenty twin-group rows, plus one, plus batch 56's three = 57,905, and the
binary's own registry agrees at 57,905 with 0 duplicates, 0 dropped and 0
never-runs. Both floors re-recorded from that build. Neither side's number was
wrong and neither was the merge's: a count is a reading of one tree, so two
branches that each measured correctly still cannot be added together.

**The registered count is 57,924** (2026-10-27, `make source-count`, both
floors re-recorded from that build): 57,921 plus **batch 56's three rows**,
the rest of the New Zealand Charities Register beside its organisations —
every officer (589,506), every annual return (430,937) and the charity groups
(357), `collectors/pivot/table/hp3b56_nzcharities.c`. The organisations row
itself had read the same first 100 of 46,144 charities every run, its links
had all redirected to the search page, and the register's other 22 OData sets
were unread. **A DECLARED TOTAL CAN BE A STRING**: OData v2's verbose JSON
writes `d.__count: "46144"`, and both declared-total lists accepted numbers
only, so every row on such a service read "the upstream declares no total"
with the number in its envelope. `pw_odata_v2_count()` (lib/pagewalk.c) reads
it, digits only, for both lists; `hptest` 58–58c, 58 and 58c checked to fail
without it.

**The registered count is 57,901** (2026-10-25): 57,921 less the twenty rows
of the nineteen twin groups below — one read registered twice, nineteen times
over. MEASURED from that build: `make source-count` 57,901 and the binary's own
`--list-sources` 57,901 with 0 duplicates, 0 dropped and 0 never-runs, both
floors re-recorded at 57,901. The number was predicted by arithmetic and then
read, which is the only order this file accepts.

**Measured 2026-10-25 on the merged tree at 005e4ee8** (main's 57,923 plus the two IOC sea-level retirements rebased onto it, `sci-ocean-ioc-sealevel-tab` and `geo-ioc-sealevel-stations`): registry 57,921, `make source-count` 57,921, both floors re-recorded at 57,921 from that build, not by arithmetic.

**Main's count was 57,394** (2026-10-25): 57,393 plus `US_FCC_ENFORCEMENT`
back as a hand-written collector (`collectors/sources/fcc_enforcement.c`) on
the FCC Content API's server-side title search (`search_string`, a PREFIX
match: "Verizon" 401 documents, an impossible term none). 57,393 was 57,395
less two — `US_FCC_ENFORCEMENT` in its old form, a search whose query never
reached the server (rule 4d), and `gov-hk-legco-bills`, a second reading of
the LegCo bills feed (`docs/removed-sources-2026-10-25-legco.tsv`). 57,395 was
57,529 less **134 dead HTML rows** found by its reachability sweep — the page
and its bare path 404/410 while the site answers, or the domain gone — each
with its evidence in `docs/removed-sources-2026-10-25-html-dead.tsv` (the
sweep itself: `docs/html-reachability-2026-10.md`).

**The registered count is 58,055** (2026-10-23): 58,054 plus `cyb-levelblue`,
the successor of a press feed whose host now redirects to another company —
see rule 1's note on a feed that has stopped being a feed.

**The registered count was 58,054** (2026-10-23): 58,047 plus **batch 55's
seven rows**, the Austrian Parliament's whole materials index read as seven complete
slices (`collectors/pivot/table/hp3b55_atparl.c`,
`docs/verified-sources-batch55.tsv`, `docs/at-parlament-filter-api-2026-10-23.md`).
It closes open item B2's last line, and the answer to "one measured sort
parameter away" was **there is no sort parameter**, with the row shipping anyway.
Four things in it generalise:

* **Probe a CONTROL before believing a parameter works.** 26 sort spellings were
  sent in the query string and 14 "moved" the first page — which is what the
  2026-10-21 triage reported as "six appeared to work". Then `frobnicate=7` and
  `sortColumn=99999` moved it exactly the same way, and no reading was monotonic
  in the column it named. The cause: **this endpoint ignores its query string
  entirely** — the filter is a POST JSON body (`{"GP":["XXVII"]}` answers 76,457
  where `?GP=XXVII` answers the unfiltered 391,354) — so every sort spelling was
  discarded before the server looked at it. An unknown key in the BODY is
  silently ignored too, so the same control was needed on both sides.
* **A complete single-request read beats a sort.** `page` really pages (page
  19,568 returns the last 14 rows) and really drifts: page 1 and page 2 of ONE
  filtered query overlap by **8 of 20 rows**, and two reads of `page=1` return
  disjoint sets. But `showAll=true` plus a filter answers `pages: 1` with
  `rows == count`, byte-identical across two reads — so the row is a PARTITION
  and no ordering is involved, the ENA `limit=0` shape again.
* **Enumerate the dimension you slice on, then check the slices SUM to the
  whole.** `GP` is the legislative period; enumerating I..XXVIII gives 24
  non-empty codes summing to 389,139 against 391,354 — **2,215 rows no Roman
  numeral reaches**. Sampling 30 pages for the missing codes found `KN` (1,897)
  and `PN` (316) and **missed `BR` (2)**, which only a direct count found. A
  sample finds the common gaps, not the rare ones; the 27 codes then sum to
  391,354 exactly.
* **Three keys agreeing on the same wrong answer is not corroboration.**
  `WENTRY_ID` (the site's own web-item id), `HIS_URL` and `GP_CODE+ITYP+INR` all
  give 75,485 of XXVII's 76,457, which invites writing the 972 off as the
  upstream's own duplicates — and all 972 **differ**, in exactly one column,
  `NRBR`: a material that went through both chambers is served once per chamber
  under one web-item id. `GP_CODE+ITYP+INR+NRBR` is 76,457 of 76,457 and holds on
  every slice. Measured through the engine: **391,357 emitted, 391,357 stored,
  7 requests, 222 MB, zero notices.**

**The registered count was 58,047** (2026-10-23): main's 57,529 merged with this
branch's 58,045, MEASURED with `make source-count`. Third merge of main in a
day; what it cost and what each side won is in `docs/SOURCE_COUNT_LEDGER.md`.

**This branch's count was 58,045** (2026-10-22): main's 57,527 merged with this
branch's 58,055 on the **57,536** base they share, MEASURED with `make
source-count` rather than computed — and the arithmetic cross-checks it to the
row: 57,536 + this branch's 519, less main's 9 `&amp;` duplicates, less **1**
for `JO34_CKANRES_CKAN_PUBLISHING_SERVICE_GOV_UK`, which main removed and this
merge takes. That last row is the merge's one real decision: this branch had
flagged it as "could be made to work and should not be" and left it
registered, while main measured both ends — `ckan.publishing.service.gov.uk`
and `data.gov.uk` answer 59,371 and 59,370 datasets within the same hour, so
the first host IS the CKAN instance behind the second and exposes no drafts it
hides. **Keep the canonical public endpoint, not the backend**: `data.gov.uk`
is the name that survives an internal re-platform, and it is the row that was
re-pointed and measured. A flag is not a decision; main's is.

**This branch's count was 58,055** (2026-10-22): 58,052 plus the three rows
open item B2's long tail ends with, each a publisher's own bulk file standing in
for a search that is gone —
`JP_PMDA_NEW_DRUG_APPROVALS` (the annual drug-approval workbook, 95 of 95 over
four monthly sheets), `FR_AN_QUESTIONS_ECRITES` (19,165 of 19,165 written
questions out of one 50 MB ZIP) and `JP_KANPO_DAILY_CONTENTS` (the official
gazette's daily table of contents, 25 of 25 carrying 43 notice titles). The
three dead pivots they stand in for are KEPT, disclosing: PMDA's search answers
the form page to every POST constructible here, the Assemblée's search path
404s with no form on the homepage, and the gazette's search is behind a paid
member login that no `key_env` opens.

**The registered count was 58,052** (2026-10-22): 58,019 plus **batch 54's 32
rows** and `FR_AN_DEPUTY_STAFF`. Batch 54 exists because of a correction:
**batch 45's staging set was ALREADY REGISTERED** — 5,392 of its 5,643
endpoints are in the tree and 5,392 is batch 49's own row count, so batch 49
*is* that staging set, while the file was still headed "NOT generated, NOT
registered". Believing that header would have created 5,392 duplicate
endpoints; it is a record now, not a to-do list. (Batch 37's file claimed
"still unprobed" for a fortnight after it was probed — same trap, second
time.) Of the 251 genuinely absent, 203 are machinery the sweep rejects by
design, 1 is the Miyawaka casino takeover main already removed, and 48 were
real content rejected by **two over-broad alternatives in one regex, both
found by measuring**: `form` was unanchored so it matched in|form|ation,
silently dropping the whole `information` family including a 1,074-record
member-company register, and `^xo_` (written for a slider plugin) also matched
`xo_event`, an event calendar. Details:
`native/collectors/OSINT_SOURCES_BATCH_54_JPWPLEFTOVERS.md`.

**The registered count was 58,019** (2026-10-21): 58,016 plus three rows from
open item B2's re-pointing pass — the ECB workbook's LSIs sheet (2,175 banks
`HP_XLSX`'s one-sheet read would have dropped at the seam) and two Stortinget
exports the tree was not reading. Five more rows were re-pointed rather than
added. `docs/b2-repoint-emit-2026-10-21.tsv`.

**The registered count was 58,016** (2026-10-21): main's 57,536 merged with
this branch's 57,892 on the 57,415 base they share, MEASURED with `make
source-count` rather than computed. The arithmetic cross-checks it exactly and
is worth writing down, because a merge of two branches that both REMOVED rows
double-subtracts: 57,415 + this branch's 477 + main's 121 = 58,013, **+2** for
the two FAA rows restored below and **+1** because `FAA_NNUMBER_REGISTRY` was
subtracted by both sides. Both readings are kept below, each
labelled with the branch whose reading it is.

**The three `registry.faa.gov` rows: this branch removed them and main revived
two, so main is right and the removal is overturned.** This branch measured
five agents against that host, concluded it refuses any agent carrying a
parenthetical contact route, and removed all three rather than drop our contact
route — explicitly declining to present as a browser, which `httpclient.h` then
forbade. Main measured the SAME host and changed the rule instead, for an
explicit per-host list. Re-measured here on the merge, one request each:
the browser profile answers **200, 54,752 bytes, 52 data rows** carrying
N-number, serial, make/model and owner, where the engine agent answers 403;
the N-number detail page answers 200 with 66 field pairs. So the premise of
the removal ("recovering these rows would mean dropping our contact route")
was true and the CONCLUSION was not, because a third option existed that this
branch had ruled out on policy rather than on measurement. `FAA_REGISTRY` is
restored by reverse-applying its own removal, `US_FAA_AIRCRAFT_REGISTRY` comes
back in main's repaired form, and `FAA_NNUMBER_REGISTRY` stays removed for
main's reason, which is the stronger finding of the two: once the 403 lifted it
stored the page's NAVIGATION LINKS as aircraft. **A row that was failing
honestly can start answering wrongly the moment a fix lets it through — read
what it stores, not that it stores.**

**Main's count was 57,529** (2026-10-22): main's 57,527 (below)
plus this branch's two on the same 57,536 base — the four tuberculosis
windows and the Elia imbalance-price row, less the three OpenDataSoft rows
whose datasets no longer exist (the cycle-advance sweep and the ODS title
sweep, both under "Cadence policy" / `page_resume`, and in the ledger). None
of main's nine `&amp;` duplicates was a row this branch touched.

**Main's count was 57,527** (2026-10-22): 57,536 less nine rows that
duplicated another row once their URL's `&amp;` was decoded. **A literal
`&amp;` in a row URL is not always a bug to fix**: it sends `amp;type=…`,
which the server ignores, and 1,076 rows had one. Decoded and re-measured
(`docs/amp-decode-2026-10-22.tsv`), 714 store as much or more (16 of them
only once decoded), but 206 stored
LESS — a newspaper search whose real filter finds nothing, a Joomla row then
served the Atom it asked for against an RSS declaration, a CMS honouring a
small `displayCount` — and keep the `&amp;` with a marker on the row. Measure
both URLs before changing one. Ledger: `docs/SOURCE_COUNT_LEDGER.md`.

**AND WHAT A DECODE LEAVES BEHIND IS A TWIN NO DUPLICATE CHECK CAN SEE**
(2026-10-25, `docs/removed-sources-2026-10-25-twin-rows.tsv`). A
`?feed=rss2&amp;` decodes to `?feed=rss2&`, whose trailing ampersand still
distinguishes two rows to a STRING comparison — so `check_dup_endpoint`, which
groups on host + path + query textually, could not group them, and neither
could the limit-pair harvest, which requires every other parameter to match.
**19 groups, 38 rows, 19 redundant registrations**, each group inside a single
file: a generator emitting one source twice, which noticed the NAMES collided
and appended `_2` to the second id rather than concluding it had one source.
They were found by fingerprinting the READ rather than comparing names —
normalised URL + array_path + id_keys + title_keys + record_type + detail_url +
detail_key + mode + csv_delim + post_body + next_path — and 31 groups became 19
once two over-broad normalisations were corrected, a `page` that is a CONTENT
selector and a dropped fragment that is a SHEET selector. The corrections only
ever shrink the claim.

Three things the repair measured that the finding had assumed, and each one
mattered:

* **the ampersand does not "parse to nothing on the wire" — it is a 301** to
  the canonical URL on 16 of the 18 hosts, so the duplicate row cost a redirect
  hop as well as a duplicate request. The server canonicalises the character
  rather than ignoring it.
* **one pair was never the same read at all**, which is why each was measured
  instead of the family argued. `ordinefarmacistiviterbo.it` answers the plain
  spelling with 7 items and the `&` spelling with HTTP **200 and a THREE-BYTE
  body** — a UTF-8 BOM, nothing else — with no redirect. So that row fetched 3
  bytes and stored nothing on every run since it shipped: rule 1's invisible
  nothing, hidden behind a sibling reading the same site correctly. A
  per-family argument would have retired it for the wrong reason and written
  down the wrong fact.
* **and the population carrying the artifact was 24 rows across six files, not
  25 across seven.** `hp2_eu_dach`'s
  `data.bka.gv.at/.../Judikatur?Applikation=Justiz&` is the FIRST PART of a
  multi-part C string literal and does not end that URL at all; a grep for the
  bytes `&"` cannot see the concatenation and reports it as a trailing
  ampersand. **Concatenate a multi-part literal before reading its last
  character** — this is the same shape as every other miscount in this file,
  where the tool could not see its real input.

The six genuine singles keep theirs, and that is measured too: each answers
both spellings with the same status, the same byte count and the same record
count, so the artifact is harmless there as a reading rather than as the
finding's assumption. Changing a live row's URL to save nothing is how a
validated row becomes unvalidated.

Which half survives is a per-row judgement and the removal file makes it: the
suffixed `_2` id is the generator's second emission, so the base id is the one
with stored history and other rows' references. For the one group that is not
this artifact — three World Bank country rows, two generated and one curated —
the curated row survives, and nothing is lost because
`api.worldbank.org/v2/country` answers `{"pages":1,"total":296}` at that row's
own `per_page=300`: one page is the whole collection, measured through the
engine at 296 emitted / 296 stored. Rows a removal leaves behind in an OLD
database are what `tools/cleanup_stale_uids.py` is for; it reports by default
and deletes only rows whose replacement is proven to exist.

**Main's count was 57,536** (2026-10-21): main's 57,415 (below) plus
this branch's 121 on the same 56,955 base — batch 51's 136, less 29
takeovers, plus 15 browser-profile feeds, less one duplicate FAA row — merged
with no shared endpoint. On this branch alone the count was **57,076**.


**The registered count was 57,062** (2026-10-21): the 56,955 below, plus
**batch 51's 136** Hong Kong and Macao government feeds and China News Service
(`collectors/sources/cn_feeds_batch51.c`, read off the publishers' own RSS
directories), less **29 rows found taken over or injected by a sweep of every
feed in the tree** (42,593 URLs, 52 flagged, each read by hand —
`docs/removed-sources-2026-10-21-takeovers.tsv`). New tool:
`./bin/japanosint --discover-feeds <sites> [--jobs N]` (`core/feeddisc.c`)
asks each homepage which feeds it declares and verifies them through the
engine's own client, flagging `TAKEOVER_SUSPECT` on item titles.

**Main's count was 57,415** (2026-10-21): 57,409 plus the six batch-49 rows

**This branch's count was 57,892** (2026-10-21), on main's 57,415 merged
with this branch's 57,886, less the rows each side had already counted. The
57,423 was 57,403 plus batch 52's 19 rows and the four jpcorpwp rows that a TLS
chain fault had rejected, less the three `registry.faa.gov` rows — a removal this merge
OVERTURNS, see the browser-profile paragraph below —
and seven CKAN rows come back in this merge that main had removed on a reading
taken before this branch's UA_OVERRIDE entries existed (below). The 57,403 is
the sum of three
batches authored at the same time, two of which had to be renumbered at merge
time. On main's 48,346:

* **main's batch 49, 5,393 measured rows** — batch 45's staging set registered
  (`docs/verified-sources-batch49.tsv`);
* **main's batch 50, 3,247 government and institutional RSS/Atom feeds** for
  Japan, the US, the UK, France and China
  (`collectors/sources/{jp,us,uk,fr,cn,intl}_feeds_batch50.c`,
  `docs/verified-sources-batch50.tsv`, 3,237 OK on the emit sweep, 54,800
  emitted / 54,802 stored), less six `jp_feeds_batch43/44` feeds measured dead
  and 25 rows of batches 44/47/48 whose official domains now publish gambling
  spam (below). It was authored as batch 45 and renumbered TWICE, to 49 and
  then 50;
* **this branch's batch 46 (164 ArcGIS layers) and batch 53 (290)**, batch 53
  being the rest of batch 46's own probed pool
  (`docs/verified-sources-batch53.tsv`). It was generated as 49, renumbered to
  50 when main's PR #55 took 49, and to 51 when main's PR #58 renumbered its
  own 49 to 50 — so BOTH branches moved to the same free number, and the
  add/add on `verified-sources-batch50.tsv` is the collision this rule names,
  hit for the fifth time — and for the SIXTH on this merge, main having
  claimed 51 for `cn_feeds_batch51.c` and its own
  `verified-sources-batch51.tsv`, so the ArcGIS beat was renumbered again,
  to 53, BEFORE merging;
* then a net −5 from a day spent measuring rows rather than adding them: +1 KKJ
  prefecture that had been missing, +5 Setagaya layers recovered from a rename,
  −2 IDESCA San Carlos layers measured as withdrawn, −10 behind a closed
  WordPress REST API with nothing behind it, and −2 from the batch-34/35 emit
  audit: a `data.gov.uk` row that is a PROXY in front of the
  `ckan.publishing.service.gov.uk` row beside it (same 59,370, same `help`
  URL), and an FDSN event row on a node that serves dataselect and not event;
* and +2 for two backfill siblings measured into existence, `PLOS_CORPUS` and
  `ENERGINET_PRODCONSUM_SETTLEMENT_HISTORY`.

**And the UA word filter was found TWICE, independently, on 55 hosts with no
overlap**: this branch bisected six US municipal CKAN portals plus
planelogger.com, main bisected 48 French commune, small US city and Scottish
NHS hosts. Same word in the agent, same remedy, different hosts. Two
independent measurements make it a product people deploy rather than a few
local policies, so bisect the agent before writing off any 403/444/502 row.

**The registered count is 57,415** (2026-10-21): 57,409 plus the six batch-49 rows
the next-day retry pass restored (below). 57,409 was main's 56,955 (below) plus
this branch's 453 on the same base — the 491 rows the User-Agent header
recovered from bot walls, less 19 of them whose feed main's batch 50 reads
(merged first, so its rows stay) and one whose domain the takeover scan below
caught (`bnm.mg`, casino spam under Madagascar's standards bureau — the other
490 were clean), plus `PLOS_CORPUS`, less the 19 rows batches 34 and 35 lost to
their first measurement — then plus one, the ods147 pair that replaced a
misnamed row (the ELIA paragraph under "Cadence policy"). The ledger has both
sessions' days.

**The count was 56,955** (2026-10-21): main's 53,739, less six
`jp_feeds_batch43/44` feeds measured dead, less 25 rows of batches 44/47/48
whose official domains now publish gambling spam (below), plus **batch 50's
3,247 government and institutional RSS/Atom feeds** for Japan, the US, the UK,
France and China (`collectors/sources/{jp,us,uk,fr,cn,intl}_feeds_batch50.c`,
`docs/verified-sources-batch50.tsv`, 3,237 OK on the emit sweep, 54,800 emitted
/ 54,802 stored). Authored as batch 45 and renumbered twice at merge time — to 49, then 50 —
because main's 45, 47, 48 and 49 all landed first. Details: `docs/SOURCE_COUNT_LEDGER.md`.

* **An official domain is not forever, and no record count can see it lapse.**
  Wikidata's `P856` official website — and any register like it — lists the
  domain a body USED to hold. Scanning the ITEM TITLES of 2,729 autodiscovered
  feeds found 27 that serve Vietnamese/Indonesian betting, crypto-casino or
  pharma spam under a city's name (Hudson, Madison, South Houston, Yokohama's
  `kaikou.yokohama`…), and the same scan over main's batches 44/47/48 found 25
  more, including a hacked `pinelandtx.gov` and `ffc.gov.pk`. Every one passed
  probe AND emit with healthy numbers. Page titles are not enough — South
  Houston's homepage title was its own name while its feed was slot spam. Scan
  item titles for gambling vocabulary and for a script the source has no reason
  to publish in, then read the hits: "cialis" is inside "Commercialisti" and
  "casino" inside "Liceo Pascasino". Removals and their evidence:
  `docs/removed-sources-2026-10-20-takeovers.tsv`.
* **Ask the homepage for its feeds.** Probing `/rss/`, `/feed/` on Japanese
  government hosts found 27 feeds; reading each official homepage's own
  `<link rel="alternate" type="application/rss+xml">` found 961 — the batch-42
  lesson again, one level up.

**The registered count was 53,739** (2026-10-20): batch 49's 5,393 measured rows
(`docs/verified-sources-batch49.tsv`,
`native/collectors/OSINT_SOURCES_BATCH_49_JPWPFEDERATIONS.md`) on 48,346 — 5,393
on 2026-10-20 and six restored by the next-day retry pass.
**Batch 49 is batch 45's staging set registered** — the WordPress collections of
the member organisations of Japan's nationwide federations (medical and
pharmacist associations, JA, chambers of commerce, 法人会, co-ops, JC, the 士業
bodies, fire chiefs, welfare councils, public cultural facilities), found by
reading the federations' own link pages for hosts and asking each host for its
REST root; eleven beats named after the federation that listed the host.
5,405 rows were generated and the engine decided: 5,371 OK on the first pass,
28 given a second reading of which 16 recovered, 12 removed
(`docs/rejected-sources-batch49.emit.tsv`); 518,813 emitted / 518,827 stored
over one pass. **The next-day look at the 12 restored six** (749 / 749): three
were transient, two hosts are user-agent bot walls — and `newspromotion.jp`
resets the HTTP/2 stream for **any User-Agent containing the word
`collector`**, which `JO_USER_AGENT` does ("feed collector"), so what the
engine logged as a transport error was a refusal. A transport failure that
reproduces only with one header is a bot wall; `header1=User-Agent: Mozilla/5.0
(compatible; JapanOSINT/1.0)` is the remedy, URL-free because `lint-sources`
reads a URL inside a header as an endpoint. The six that stay out are a
disabled REST API (401 `rest_disabled`), a disabled route (404) and two
collections that hold nothing. Their declared interval is 21600 as data; the cadence that runs
is the system-wide policy (see "Cadence policy" below).

**The registered count was 48,346** (2026-10-19; 48,343 plus the three
embedding maintenance pods of the infrastructure audit): main's 22,408 — its own

**The registered count was 48,346** (2026-10-19; 48,343 plus the three
embedding maintenance pods of the infrastructure audit): main's 22,408 — its own
`jp_feeds_batch41..44.c` beats, PR #48's paging cycle and PR #50's batch 45 of
619 WordPress collections — merged with PR #47's 47,178, less six news
feeds both sessions had added (main merged first, so its rows stay). **Batch numbers 43 and 44 now name two things**: main's
`collectors/sources/jp_feeds_batch4N.c` beats and PR #47's `hp3b4N_*`
tables with `JO4N_` ids — no file or id collides, but read the BEAT, as with
34 and 35. **And PR #47's batches 45 and 46 are 47 and 48**: main merged
its own batch 45 (PR #50, `hp3b45_jpwp*`, `verified-sources-batch45.tsv`) while
that branch waited on CI, a direct file collision, so the public-body beats
(`hp3b47_{itgov,frgov,wdgov}`, `JO47_`) and the press beats
(`hp3b48_{igo,news}`, `JO48_`) were renumbered at merge time — ids, tables,
manifests, TSVs, docs and collector keys — exactly as the batch-41 note below
predicts. The count ledger — every
batch from 37 to 48, main's 45 and batch 46 included, what seeded it, what it measured and what it taught — is
`docs/SOURCE_COUNT_LEDGER.md`; this file keeps the rules and the current number.
Both floors are re-recorded from `make source-count` after every merge, and
the number above is that reading rather than an addition — main reached
57,393/57,394 by its own removals on 2026-10-25 and the 57,536 this line once
stated was two merges stale, which is exactly why it is measured each time.



## Added on main, 2026-11-14 to 2026-11-29

<!-- Appended verbatim at the 2026-11-29 merge of origin/main: what main added or changed after the fork point 152a492b. Base-file positions in each marker. -->

<!-- main hunk (diff 352c1609,2064) -->
**The registered count is 110,255** (2026-11-29, `make source-count` on the
merge with main, the binary's registry agreeing, both floors re-recorded):
main's 110,168 (its floor files, and this build's reading) plus the 88
`dadosabertos.bndes.gov.br` rows restored and marked down under rule 1b, less
one duplicate (`JO63_EUODS_67C6DE3BA3` read a Strasbourg dataset that
`eur-ods-stras-prenom-nouveaux-nes` already reads from the same export;
`docs/removed-sources-2026-11-29-duplicate.tsv`). The same pass moved 203 more
partially-ordered OpenDataSoft rows (20,000 to 300,000 records) onto
`/exports/json`, each read whole through the engine; 72 others were tried and
put back on paging because their export is larger than the 64 MB response
ceiling, and the manifests of every export-converted row now match the C.
**An export over the body ceiling fails as `rc=-1 bytes=0` in ~20 s and the
fetch-failure note blames transport or egress; the `[http]` log line
("response exceeded … byte ceiling") is what names the cause.**

**The registered count was 110,172** (2026-11-29, `make source-count` on the
merge of main's gap cleanup and its batch 69, the binary's registry agreeing
with 0 duplicates, 0 dropped and 0 never-runs, both floors re-recorded from
that build): main's 110,195 less this branch's 23 (its net 21 and the two
merge-found twins below). The arithmetic and the measurement agree to the row.

**That merge was 152 conflicted files and 346 hunks, the same lesson as the 54
a week earlier at three times the size**: main had taken one squash of another
session's month (PR #88), and the two sessions had again repaired the same
things two ways. What was kept, one mechanism each:

* **The engine's refusal test is main's** (`hp_body_refusal_at`, called by all
  five mode drivers and on a refusing status; `jo_title_says_maintenance` /
  `jo_body_says_maintenance`; the Cloudflare 1005 ASN block). This branch's
  page-1 flags and its body-word maintenance test are gone. Grafted into it
  from this branch: the CHALLENGE distinction (`hp_body_is_challenge`,
  `cf_chl_opt`), the Imperva incident marker, and `refusal_wants_key`. **The
  phrase lists stay in `hp_body_is_ratelimit` / `hp_body_is_botwall`**, because
  `tools/jo_http.py` reads them out of the C — `make tools-selftest` failed the
  moment they were inlined, which is that check doing its job.
* **"Is this body an HTML page" is one function, `feed_body_is_html`
  (`lib/feedlib.h`)**; `jo_body_is_html` and `hp_body_is_html` delegate to it,
  because `jocore.h` includes `feedlib.h` and not the reverse. The declared-empty
  rule shared by every walker (`feed_status_body_is_declared_empty`) carries
  main's guard that a PAGE is never a no-data reply.
* **The declared-total list is this branch's single one** (`lib/pagewalk.c`);
  main's `summary.hits` joined it.
* **Rows main retired stay retired** (77 hunks: feed-format twins, double
  feeds, self-hops), whatever this branch had added to them. Where both sides
  repaired a row the better-measured reading is kept, per row: DHS reads each
  country whole at `perpage=5000` (this branch); the OpenAlex, d-portal, ESMA
  and data.gov.au detail hops are removed and the three FMCSA rows key on the
  publisher's own id rather than Socrata's `:id`, which churns on a dataset
  replace (main); this branch's sorts and bound first pages are kept on those
  same rows. Sixteen FPDS rows carried both sides' `id_keys` after the merge and
  keep main's measured contract-id tuple — **`-Woverride-init` is what said so**,
  so a merged table is rebuilt from clean before its warnings are believed.
* 83 credential gates had been converted to `jo_needs_credential` on both
  sides; the calls are equivalent and this branch's `jo_getenv` reads are kept
  so a workspace key still arrives.

**Main's own batch 69 landed in that squash**, so the DKAN batch this branch
had generated as 69 is batch 70 — the eighth renumbering this file records.

**Main's count was 110,195** (2026-11-29, measured on the merge of main's 110,378 with the gap cleanup): 183 rows fewer, rows that
could not be made to read reliably (list and reasons in
`docs/removed-sources-2026-11-23-batch68.tsv`). The same pass moved 841
OpenDataSoft rows that had no total order onto the dataset's `/exports/json` —
**where a collection fits in one response, a single-request read removes the
page seam and the key question together** — and added the `page-param-spelling`
lint.

**Main's count was 110,378** (2026-11-29, `make source-count`, the
binary's registry agreeing with 0 duplicates, 0 dropped and 0 never-runs, both
floors re-recorded): 108,722 plus **batch 69's 1,656 rows**, the Japanese
WordPress collections batch 57 measured and held back, re-beated by what each
PUBLISHER says it is (`native/collectors/OSINT_SOURCES_BATCH_69_JPWP_BY_PUBLISHER.md`,
`tools/classify_staged_hosts.py`). Every row engine-measured: 1,656 of 1,656
OK, 106,732 emitted / 106,948 stored in a three-page pass. Three things from it:

* **The beat batch 57 called "media" was museums and hospitals.** Read from
  each homepage's own title: 753 rows on museums and halls, 451 on hospitals
  and clinics, 129 on libraries, and 29 on actual local media. 382 rows whose
  host no evidence classifies stay staged rather than guessed.
* **A collection can pass every gate and hold only "Hello world!".** 24 hosts'
  `posts` collection is WordPress's default post: it answers, parses and stores
  one record. `tools/wp_title_scan.py` reads the newest titles of every REST
  root a manifest names; it also found one injected site
  (`japan-ukiyoe-museum.com`, slot-machine spam). Its vocabulary list has false
  positives — a band called SEX MACHINEGUNS — so a hit is read, not acted on.
* **Uncommitted work is not work.** The first pass of this batch (and three
  code changes with it) lived only in the working tree and was lost when the
  session's container was replaced. In a cloud session, commit and push each
  step when it passes its gates.

The same pass closed four older items. `detail-self-hop` now also sees a hop
that FILTERS its own collection by a query parameter, excluding RPC-style
operation parameters (`act=`, `mode=`, `action=`); it was widened only once
every candidate had a reading — four hops that add nothing are removed (two
OpenAIRE hops asking with an id from the wrong namespace, CPSC by date, one
d-portal hop that merged sibling transactions) and 32 that add fields carry a
`detail-self-hop-ok:` marker with the measurement. The scheduler's
fetch-failure record now reads what `feed_get_text`/`feed_get_json` recorded
(`last_fetch`, `last_fetch_http_status`) and gives the WAIT remedy when the
refused body says maintenance, so all ~1,200 bespoke collectors get it without
being edited (`test_sched_runline` 3i–3k; the status is reset before each run
so one run's 503 cannot be attributed to the next). `af-pmg-briefings` and
`af-pmg-hansard` declare the `id` their uid already resolved to. And one test
was wrong rather than the code: `test_hostgate`'s parked-waiter case timed the
waiter from its own start, which fails on a loaded runner; it measures from
when the penalty lands.

**The registered count was 108,722** (2026-11-25, `make source-count`, the
binary's registry agreeing with 0 duplicates, 0 dropped and 0 never-runs, both
floors re-recorded from that build): the merge of main's 109,647 (batches 58 to
68) with this branch, which had retired 924 rows since the base the two share
(698 feed-format twins, 209 double feed reads, 17 ignored-filter and duplicate
rows), less ONE more the merge itself found. `feed-format-twin` — a check this
branch wrote and main had not yet got — reported `JO68_ASIA_KR_NRC_RE_KR_BB004`
the moment the trees met: `www.nrc.re.kr` beside `nrc.re.kr`, both rows storing
the same 129 records from the same 151,451 bytes
(`docs/removed-sources-2026-11-25-merge-twin.tsv`). **Two branches that each
pass their own gates can fail the other's on the merge; run every gate on the
merged tree, not on either parent.** Four bespoke collectors
(`flightradar_jp`, `odpt_bus`, `phone_scam_hotspots`, `real_estate`) had been
repaired on both sides; main's later rewrites are kept.

**This branch's count was 109,624** (2026-11-29, `make source-count` on the
merge of main's batch 68, its Socrata repair and its audit fix pass, both
floors re-recorded from that build): main's 109,647 less this branch's same net
21, less **two twins only the MERGE could see**
(`docs/removed-sources-2026-11-27-twins.tsv`). Batches 64 and 65 on main had
registered the Cork graveyards and Zagreb councillors CKAN resources that batch
19 already reads; `dup-endpoint` compares URLs as text, main's curated rows
carried no sort and this branch — which had added `sort=_id asc` to them on
2026-11-07 — carried no batch 64, so each tree linted clean and the merged one
did not. The curated rows are kept. **A resource-id scan then found 21 more
pairs of the same shape already on main** (one CKAN `resource_id` read by a
curated row and by a batch 64–66 `ckands` row under a different limit or sort):
they are NOT removed in the merge, because a different query on one resource
can be a different read and each wants its own measurement.

**That merge was 54 conflicted files, because two sessions had audited the
same code the same fortnight and fixed the same defects two ways** — the 403 on
a foreign `X-Tenant-Id`, the private `iso_now` copies, the CP932 decode, the
per-run body ceiling, the key overlay's unchecked write, the SUUMO slugs, the
law.go.kr key, the collector-run gate, the off-loop routes. Each was resolved
by reading both and keeping ONE mechanism (`tenant_or_reply`,
`collector_run_gate`, `http_run_body_ceiling_set`, `jo_iso_now_ms`,
`LAW_GO_KR_OC`), never both side by side: two helpers for one rule is how the
next fix lands in one of them. Where the designs differed rather than
duplicated, both are kept and say which is which — the outbound floor is strict
BY DEFAULT with `http_request_service()` as the operator-endpoint exemption
(this branch, the owner's decision of 2026-11-12), and `http_request_strict()`
is main's always-strict call for a webhook or scraped image URL whatever the
floor is set to. A next link spelt `//host/p` is REFUSED (this branch's rule,
pinned by `pagewalktest`; main's copy resolved it). **And it was resolved
TWICE**: the first resolution sat uncommitted while the full suite ran, the
container was reclaimed while idle, and all 54 files were lost with it. **A
merge is committed and pushed as soon as it builds** — the suite then runs
against a commit, not against a working tree nothing else holds.

**Main's count was 109,647** (2026-11-24): 109,801 less 154 Socrata
rows on seven domains that no longer resolve in public DNS. The same pass found
that **all 8,282 Socrata rows of batches 66 and 67 failed on page 2**: the URL
spelt the offset `%24offset` and the row declared `page_param = "$offset"`, so
the engine appended a second offset instead of replacing the first and Socrata
answered 400. **`page_param` must be spelt exactly as the URL spells it**, and a
sweep braked at `JO_PAGE_MAX=2` reads such a row as OK because page 1 stores —
read the truncation notice, or run `audit_cycle_advance.py`.

**The registered count was 109,801** (2026-11-23, `make source-count`, both
floors re-recorded): batches 58–67 took it to 105,229, and batch 68 added 5,058
and removed 486 (`native/collectors/OSINT_SOURCES_BATCH_68_REPAIRS_JPDISASTER_ASIA.md`).
One lesson from it belongs here: **on an hpengine row with no `id_keys`, the
TITLE is the identity, so a title-key change is an identity change.** Giving
4,862 OpenDataSoft rows real titles collapsed records that share one (109 of
200 stored) until the rows were keyed on a tuple measured unique. Re-run a row
through the engine after a title pass, exactly as after a URL change.


**This branch's count was 105,208** (2026-11-14, `make source-count` on the
merge of main's batch 67 and its scheduling audit, both floors re-recorded from
that build): main's 105,229 less this branch's same net 21.

**It was 98,707 earlier that evening** (the merge of main's batch 66): main's
98,728 less the same net 21.

**It was 93,142 an hour earlier** (`make source-count` on the
merge of main's batch 65, both floors re-recorded from that build): main's
93,163 less this branch's net 21 (the 16 below and these five).

**This branch's count was 88,499** (2026-11-14, `make source-count`, both
floors re-recorded from that build): 88,504 less five rows that read strict
subsets of another row — three Sejm interpellation rows, a second reading of
BC's mineral-tenure layer and a twin Europe PMC search pivot, whose
`resultType=core` moved onto the row kept (the owner's decision,
`docs/removed-sources-2026-11-14-overlaps.tsv`).

**It was 88,504 earlier that day** (`make source-count` on the
second merge of main that day, both floors re-recorded from that build): main's
88,520 after batch 64, less this branch's same net 16. Main moved twice while
this branch's PR waited, and each time only the two floor files conflicted —
which is why they are re-measured and never hand-merged.

**It was 85,751 an hour earlier** (measured with `make
source-count` on the merge of main and both floors re-recorded from that
build): main's 85,767 — batches 59 to 63, which main's own commits record —
less this branch's net 16 since the merge base (12 twins and 5 dead rows
removed on 2026-11-11, then the round below: one fused, one dead, four added).
The arithmetic and the measurement agree to the row.

**This branch's count was 61,511** (2026-11-14, `make source-count`, both
floors re-recorded from that build): 61,510 less `gov-no-stortinget-saker`
(fused into `eur-stortinget-saker`, which now reads the current session and
cycles through every past one — the owner's decision "they are one source
after all") and `mercari-trending` (its endpoint 404s while the site answers;
`docs/removed-sources-2026-11-11-dead.tsv`), plus `gtfs-rt-jp` (the GTFS
Realtime collector, `lib/gtfsrt.c`) and the two layers New York DEC split its
remediation register into (`us-ny-dec-remediation-noaction`, `-closed`).
Round three of the audit: `docs/audit-round2-2026-11-09.md`.

**The registered count was 61,510** (2026-11-11, `make source-count`, both
floors re-recorded from that build): 61,527 less 12 twin registrations
(`docs/removed-sources-2026-11-11-twins.tsv` — six UK Parliament endpoints
read twice, five rows on `chronicdata.cdc.gov`, which is an alias of
`data.cdc.gov`, and one jishin.go.jp feed) and 5 dead rows
(`docs/removed-sources-2026-11-11-dead.tsv`), each the owner's decision with
its evidence recorded. Round two of the audit and what it measured:
`docs/audit-round2-2026-11-09.md`.

**This branch's count was 60,603** (2026-11-24, before the merge with main, `make source-count`, the
binary's registry agreeing, both floors re-recorded) — the same number as the
day before by coincidence: `unpaywall-doi` left (a scheduled row frozen on one
DOI, the authoring probe of the `UNPAYWALL_DOI` lookup) and
`IRIS_IMS_CHANNEL_EPOCHS` arrived. What that pass did, each engine-confirmed:

* **A personal address is out of the repository: `$JO_CONTACT_MAILTO`.**
  Eleven OpenAlex/Crossref URLs carried one as `mailto=` and three Unpaywall
  URLs as `email=`. `http_optional_key_url()` (`core/httpclient.c`) appends
  `mailto=` on the wire for `api.openalex.org` and `api.crossref.org` only when
  the variable is set — never in a logged URL, never twice, never for another
  host (`test_http_optional_key.c`). Unpaywall REQUIRES an address, so
  `UNPAYWALL_DOI` is `email={key}` under `key_env = JO_CONTACT_MAILTO` and is
  gated, saying so, when it is unset. Two collectors announcing
  `mailto:osint@example.org` — an address nobody reads — no longer do. **A
  contact address is the deployment's to state, like a key; one committed in a
  row is sent by every clone.** (`core/host_agents.def`'s SEC entry is the
  owner's own decision of 2026-10-24 and is unchanged.)
* **`csv_parse`, `csv_parse_d` and `csv_parse_dc` kept a UTF-8 BOM on the first
  column's name**, while `csv_parse_x` had stripped it since 2026-09-19 under a
  comment saying "every caller and every mode sees the same text". 33 call
  sites, the whole VCSV fleet among them: the Fed enforcement file's first
  column was stored as `\xEF\xBB\xBF` + `Effective Date`, so a key naming it
  resolved on no row. One helper for all three (`test_csv.c`). The "other
  copies" lesson, in the parser that states the rule.
* **`VCSV_IDKEYS`** (`_vjson_idkeys.inc`) gives a CSV row a key. Two things
  about the shim that the first attempt got wrong: it REPLACES the uid, so the
  in-page guard's `|c:` suffix does not survive it and **a shimmed key must
  reach the ceiling on its own** (a four-column key on the Fed file stored
  2,858 of 2,900; all nine columns store 2,898, the two short being
  byte-identical rows); and a header name containing a comma cannot be
  declared at all, because a key list splits on it — which is why the FSA
  unregistered-dealer workbook stays unkeyed, with the reason in the row.
* **Three rows stored the wrong thing with every gate green.**
  `WD_SEMICONDUCTOR_FABS` asked for a class whose label is "software company";
  `gov-ch-fedlex-sparql` shipped its probe, `SELECT * {?s ?p ?o} LIMIT 20`,
  and stored the triple store's own system triples as Swiss law; and
  `WORLD_NEWS_RSS` dropped 249 of 878 served items at a 40-per-feed bound.
  Each is fixed against a measurement (55 fabs; the 500 newest `jolux:Act`;
  979 items from 26 feeds). **A row's NAME is a claim about its query — read
  one stored title.** And on the Fedlex store, `ORDER BY` an aggregate alias
  (`MAX(?d) AS ?date`) silently mis-orders: group on the plain variable.
* **A path-valued detail key keeps its slashes** (`hp_deepen`, `hptest`
  2a-path): GOV.UK's search returns `link` as `/cma-cases/…` and the hop
  encoded it to `content%2Fcma-cases%2F…`, a 404 on every record of eight
  rows. 25 other hops that could never merge anything are removed, each with
  its reason in the row; `uk-tfl-line-stoppoints` needed `array_path = "."`.
* `JO32_REG_HOKKAIDO_INDUSTRIAL_WASTE_TRANSPORT` follows its landing page now
  (`index_url`): the workbook is re-attached under a new path each edition, and
  the row had answered 404. 5,571 stored.
* **Still open:** Overpass `remark` — every mirror was unreachable from this
  container on a second day (2026-11-24), so it is still unmeasured.

**The registered count was 60,603** (2026-11-23, `make source-count`, the
binary's registry agreeing, both floors re-recorded): 60,619 less sixteen rows,
every one a second reading of something the tree already reads — fourteen from
the scheduled-filter sweep (rule 4d), `JPOD_DATAGOJP_INDEX`, and
`cyb-wa-breaches-pi`, which read the first 2,000 rows of a dataset
`WA_DATA_BREACH_PERSONAL_INFO` reads whole. Evidence:
`docs/removed-sources-2026-11-16-ignored-filter.tsv`. The same pass closed the
fourteen items left open on 2026-11-15; what each came to:

* **Detail hops, measured** (`docs/detail-hop-measured-2026-11-16.tsv`,
  `docs/detail-hop-unkeyed-2026-11-16.tsv`): one list record against its own
  hop for the 78 query-filter candidates and the 286 detail rows with no
  `id_keys`. **84 hops returned no field the list record lacks** and are
  removed, with the key each uid already resolved to declared first so no uid
  moves; 33 candidates DO add fields and stay. Five rows took their uid from
  the merged detail body and four keyed on a title or first scalar (NHTSA
  manufacturers: 17 distinct of 100); eight are keyed on the measured list-side
  identifier. Left recorded, not fixed: eight `uk-govuk-search-*` hops that 404
  because `link` starts with `/` and the engine percent-encodes it, four
  ProZorro hops asking the tender endpoint for a child id, sixteen NO_KEY rows.
* **Socrata `:id` on replaced datasets, measured over whole datasets**
  (`docs/socrata-semantic-keys-2026-11-16.tsv`, 53 of 63 read whole): 33 have a
  key reaching the distinct-whole-record ceiling, 31 do not. **Eighteen are
  re-keyed** — publisher identifiers, whole dataset, no row missing a field,
  each then run whole in the engine. Not applied: keys that reach only by
  including an amount, a timestamp or most of the record, and anything measured
  on a 150k sample. **A name that looks like the id is not one, five more
  times**: FRA `reportkey` 12,052 of 14,210, TX well `api` 118,874 of 149,976,
  WA breach `id` 1,689 of 7,595.
* **FPDS (16 feeds)** key on the contract-id tuple, `,` choosing between an
  award and an IDV: 200 of 200 on all sixteen. **It took three spellings, and
  both failures were silent in a different way.** The engine keeps the feed's
  `ns1:` prefix in every flattened segment and matches a dotted token exactly,
  so the measured spelling matched 0 of 200 — and
  `tools/audit_distinctness.py` cannot see that, because its XML reader
  resolves prefixes away (noted in the tool). Then the prefixed spelling was 553
  bytes and **`hp_pick_s` copies a key list into a 512-byte buffer**, cutting it
  mid-token with no error. Registration now prints `KEY LIST TOO LONG`; the
  registry holds none.
* **Wikidata**: three rows return one row per ITEM now (`GROUP BY ?item`;
  496, 6,721 and 15,457, each the upstream's own distinct count) where two had
  been cut by a LIMIT counted in rows. `WD_SEMICONDUCTOR_FABS` is NOT changed
  and is wrong in a way no count shows: its class `Q1058914` is labelled
  "software company". The right class is unmeasured.
* `LOC_BOOKS_LATEST` reads `sb=timestamp_desc` (the default order's first
  dates were 1976, 1917, 1974); `br-tcu-inabilitados` and
  `eur-soc-cat-jsgs-5iiu` have keys measured over their whole datasets; Mali
  and Senegal DHS read whole at `perpage=5000` (21,021 and 38,088).
* **The text fetch path records its status** (`feed_last_json_status()` after
  `feed_get_text`, and `feed_last_failed_body()` for a refused body), so a
  bespoke collector can tell a maintenance 503 from a moved endpoint;
  `geothermal_springs.c` is the first reader. `$OPENALEX_API_KEY`, when set,
  is appended on the wire for `api.openalex.org` only.
  `cleanup_stale_uids.py --delete-misattributed` removes d-portal rows whose
  own record does not name the source's country; it only reports by default.
* **Still open, and why**: Overpass `remark` (every mirror timed out from this
  container on 2026-11-16, so the wording is still unmeasured);
  `IRIS_IMS_CHANNELS` (a Channel does not carry its Station; `format=text` has
  the codes and loses the sensor fields — recorded in the row);
  three datasets with no identity at four fields or fewer; and the VRSS/VCSV
  rows whose engine takes no key (six PACER feeds whose guid is the docket, two
  Tokyo facility files, the Fed enforcement CSV).

**The registered count was 60,619** (2026-11-14, `make source-count`, the
binary's registry agreeing, both floors re-recorded): 60,620 less ONE row, a
feed on a lapsed official domain. `www.portesessonne.fr` belonged to an
agglomeration that no longer exists and now serves roller-shutter repair spam
("Depannage Volet Roulant Corbeil Essonnes", 78 items); the row's own generated
NAME already ended "- Depannage Volet Roulant", so the takeover predates batch
47's probe and passed probe and emit with healthy numbers for four weeks.
Evidence: `docs/removed-sources-2026-11-14-takeover.tsv`. It was found by a
tool printing one record's fields while looking for something else, which is
this file's "read what it stores" again — **and the title scan that caught 52
of these in October looks for gambling and pharma vocabulary, so a takeover
selling home repairs in the source's own language passes it.**

**The registered count was 60,620** (2026-11-05, `make source-count`; the
binary's registry agrees at 60,620 with 0 duplicates, 0 dropped and 0
never-runs, both floors re-recorded from that build): 60,829 less **209 more
rows that read a feed the tree already read**, found by asking the SAME
question with the format normalisation widened. Evidence per row:
`docs/removed-sources-2026-11-05-double-feeds.tsv`. Four shapes:

* **145 feed-path variants** — `rss.xml` beside `atom.xml`, `/feed/` beside
  `/rss`, `index.rss`;
* **50 `www`** — `keiwa-c.ac.jp/wp-json/...` beside
  `www.keiwa-c.ac.jp/wp-json/...`, the `funq.jp` case the WordPress sweep's
  note already records;
* **8 WordPress `?feed=rss2`**;
* **6 BYTE-IDENTICAL URLs.** Four are CKAN pairs (`JO29A_FGT_*_CKAN` beside
  `JO34_CKANRES_*`) sharing url, `array_path` AND `id_keys`, differing only in
  `record_type` — measured on Houston, **both store 100 records from 803,495
  bytes over 2 requests**; the JO34 rows carry `page_resume`, `timeout_ms` and
  `title_keys`, so they are the keepers and the batch number decided nothing.
  `JO28_IT_SHIEN_GRANTDECISION` reads its sibling's page with NO `id_keys`, so
  every uid was a content hash. `CA_MRAS_SEARCH` duplicates
  `CA_BUSINESS_REGISTRIES`.

**AND THE EXACT-URL SCAN'S OTHER FIVE GROUPS ARE DELIBERATE, which is why the
whole read is fingerprinted rather than the URL.** Batch 55's seven Austrian
Parliament GP slices, gBizINFO's six sections of one company record,
USAspending's awards against subawards, the three cvrapi.dk readings and the
ECB workbook's SIs/LSIs sheets all share a URL and differ in the POST body,
the sheet or the record type. Eleven groups share a URL; six are duplicates.

**WHAT THE MEASUREMENT CHANGED, and the reason to take it rather than trust the
normaliser:** of 208 candidate groups, 195 agreed on a non-zero stored count,
7 stored zero both ways, and **6 did not agree and are NOT retired** — the
normaliser had collapsed `/rss.xml` onto `/feed/` for rows whose own names say
"site page index (sitemap RSS)". `jvcea.or.jp`, `kabu.com` and `sse.or.jp`
each read a SITEMAP RSS (50 records) beside a news feed (10); `isa.org.jm` is
9 against 50 and `ithome.com.tw` 10 against 30. Each carries a
`feed-format-twin-ok:` marker with its reading. **A normalisation is a
hypothesis about two URLs; only the records settle it.**

BYTES was tried as the discriminator and is the WRONG one here: RSS and Atom
serialise the same items at different sizes (157,209 against 153,170 for the
same 20 records), so it rejected 144 of 208 genuine pairs. Stored count plus a
sampled title comparison is what settles it — nine groups across all four
shapes read into one database gave **204 rows for 100 distinct titles**.

And one row was deliberately left wrong, because it could not be measured:
`CA_BUSINESS_REGISTRIES` keys on `Juri_ID,Company_Number`, and a jurisdiction
id with a COMMA (which CHOOSES) would collapse every company a query returns
in one jurisdiction. `searchapi.mrasservice.ca` answers a transport failure
with 0 bytes from this container, twice, so whether `Juri_ID` repeats across
one answer is **unmeasured from here** and the key is untouched with the
suspicion written into the row. A collision is a question to measure, not a key
to rewrite on inference.

**The registered count was 60,829** (2026-11-05, `make source-count`, both
floors re-recorded from that build, and the binary's own registry agrees at
60,829 with 0 duplicates, 0 dropped and 0 never-runs): 61,527 less **698 rows
that read ONE FEED under a second format spelling**.

Joomla serves one feed as `?format=feed&type=rss` and `&type=atom`; WordPress
serves one as `/feed/`, `/feed/atom/` and `/feed/rss2/`. `core/intel.c` keys
every row as `uid = "<source_id>|<remote_key>"`, so two rows on one feed do not
dedupe — every item is stored once per row and the request is spent twice. The
generator emitted both, noticed the ids collided, appended `_2`, and did not
conclude it had one source: main's own `2c14ad9 retire 19 twin groups` at
thirty-five times the scale. **693 groups, 1,391 rows**, every one run through
the real binary (1,319 OK, 65 FETCH_FAILED, 7 EMITS_NOTHING) — and in **689 of
the 693 every member stored the identical record count**. Twelve groups read
into one database held **228 rows for 107 distinct titles**, several from
byte-identical responses, with the same post's uid differing only by its
source_id prefix. Per row:
`docs/removed-sources-2026-11-05-feed-format-twins.tsv`.

Three things from it generalise:

* **The four groups whose members DIFFERED were each re-read, and three were
  transient.** The fourth is why this is decided per row and not per family: on
  `mairie-saint-christophe-des-bardes.com` the `type=rss` spelling answers **0
  bytes, twice**, while `type=atom` stores 20 — so the ATOM row is the keeper
  there, against the rule that keeps the base id everywhere else (658 groups
  keep the base, 34 store nothing today and keep one row disclosing).
  The `ordinefarmacistiviterbo.it` lesson, one family over.
* **`dup-endpoint` could not see any of this, for two independent reasons**,
  either alone sufficient: it groups host+path+QUERY textually, so `type=rss`
  and `type=atom` are two endpoints to it, and it only reports an endpoint
  shared by 2+ FILES while all 693 groups sit inside ONE file. Its count did
  not move by one when 698 rows left. `make lint-sources` has
  **`feed-format-twin`** now, unbaselined because the population is zero — and
  its zero was CHECKED rather than trusted: against the pre-retirement tree it
  reports 10 groups in `hp3b44_ukgov.c` alone, and the first version reported 8
  there because skipping a row that asked for no format dropped the `/feed/` +
  `/feed/atom/` shape. A row that really serves different content under two
  spellings says so with a `feed-format-twin-ok:` marker.
* **The by-catch repaid the 2026-10-22 decision to KEEP the `&amp;`.**
  `JO47_IT_CPIPI_MS_2` was the one row in the tree genuinely receiving Atom
  against `array_path = channel.item`, storing nothing. 71 rows look like that
  shape and **70 are correct by accident**: their `&amp;` sends
  `amp;type=atom`, which the server ignores, so they really receive RSS.
  Retiring the twin fixes the one real case.

**The registered count was 61,527** (2026-10-30, `make source-count`, both
