<!-- Dated history moved out of CLAUDE.md on 2026-11-16 (verbatim, unedited): Rule 1 (never fabricate data): fetch-failure disclosure, refusal shapes, registry health sweep. -->
<!-- CLAUDE.md holds the current rules; where this text contradicts it, CLAUDE.md wins. -->

# JapanOSINT — house rules

Read these before writing collector, pipeline or API code. Both rules are about
the same thing: what we display is exactly what we actually obtained.

## 1. Never fabricate data

Real fetch or honest empty. No fixture rows, no placeholder records, no
hardcoded registry/source names emitted as if they were findings, no seeded
values standing in for a failed fetch. A failure degrades to an explicit
`error` / `not_found` / "needs credential" note, never to invented content.

**That note did not exist until 2026-10-06.** The engine could not invent a
record, so the first half held — but a refused fetch stored NOTHING, which made
it identical in the database to a source that ran and found nothing:
`records=0 stored=0 rc=0`, the invisible nothing this rule names. Eight
`collector-shape-notice` kinds covered a body whose SHAPE surprised us; a body
we were REFUSED had none. `lib/hpengine.c` now stores one
**`collector-fetch-failure`** record per (source, entity) — upsert-keyed, so a
permanently dead source carries one row that updates rather than one per run —
naming the HTTP status, whether the body parsed, and the remedy (a `key_env`, a
per-host gap in `core/hostgate.c` for a 429, or re-reading an endpoint that has
moved). Found by measuring the 45 detail-hop rows: eight `il-knesset-*` rows
whose OData service 303s to an HTML maintenance page, and `us-courtlistener-*`
answering 429 — nine registered sources storing zero and saying nothing.

**A REFUSAL CAN WEAR A SUCCESS STATUS, and then the note points the wrong
way.** Archive-It answers `<title>Rate limit reached</title>` with HTTP **200**,
so the fetch-failure note read "the endpoint may have moved, started
redirecting to an HTML page, or changed shape" — sending a reader to hunt a
move that never happened, when the remedy is a per-host gap. A non-parsing 200
whose body says "rate limit" or "too many requests" is named as one now, with
the remedy pointing at `core/hostgate.c` AND telling the reader to measure the
budget first, because a gap set on one reading is a guess. No gap was added for
Archive-It for exactly that reason: it refuses single requests an hour apart,
so its budget cannot be measured from behind the limit. `hptest` 44 pins the
shape and 44b pins that an ordinary unparseable 200 is NOT reported as one —
"limit" is a legitimate parameter name and appears in half the URLs in this
tree, so only the refusal's own words count.

**A BOT WALL does the same thing and wants the opposite remedy**, which is why
it is named separately (2026-10-20). `catalogue.data.govt.nz` answers its CKAN
bulk endpoint with HTTP **200** and Imperva's `<title>Pardon Our
Interruption</title>`, so the note again said "the endpoint may have moved" —
the third reader sent hunting a move that never happened. Pacing cannot reach a
wall that refuses an automated client at any rate, so the remedy must not be a
hostgate gap either: it points at `core/httpclient.c`'s UA_OVERRIDE table, where
one WORD in the agent is the measured cause on every host so far. `hptest` 45,
and 45b pins that a body merely saying "access denied" is not reported as a wall
— permit decisions and FOI logs are full of the phrase.

**And the inverse mistake: AN UPSTREAM'S OWN "NOTHING MATCHED" IS NOT A
REFUSAL.** FDSN's `nodata` parameter names the status a service must use for an
empty result and every FDSN row here passes `nodata=404`, so those rows ASK to
be told "nothing" with a 404 — and the fetch-failure note read it back as "the
upstream refused the request", remedy "the endpoint has moved or retired". That
is this notice making the very confusion it exists to prevent, since its whole
job is to separate a refusal from a source that ran and found nothing.
`hp_status_is_declared_empty()` now reads a 204, or a 404 whose BODY carries the
service's own no-data wording, as the honest empty rule 1 asks for: rc=0, no
records, no notice, and the bytes and request count on the run line showing it
went and looked. A window row counts such a read as SERVED and advances, or it
would re-read one empty window for ever and never reach the records beyond it.

The discriminator is the body's words, never the status and never the row's own
URL, and both halves were measured on one beat. `ws.icgc.cat` is live
(`/fdsnws/event/1/version` → `1.2.4`), holds no events for any window including
a whole year, and answers the identical query with **204** when `nodata` is not
forced — empty, not broken. `eida.koeri.boun.edu.tr` answers the SAME 404 to the
same row with "The requested resource does not exist on this server", and its
`/fdsnws/event/1/version` is 404 while `dataselect/1/version` is 200: a node
that does not run the service at all. Keying on the status, or on the row having
asked for `nodata=404`, would have filed that dead service as a healthy empty —
the dangerous direction. `hptest` 46–46d, each checked against the old
behaviour.

It changes two things that read the run line. A dead source now reports
`records=1 stored=1`, so `audit_registry_emit.py` counts engine notices
separately from records and has a `FETCH_FAILED` verdict; and `hptest`'s
404/5xx assertions now pin zero RECORDS plus one disclosure, which is what they
always meant.

**AND FOR SIXTEEN DAYS IT WAS hpengine's DISCLOSURE AND NOBODY ELSE'S.** The
notice above is written by `lib/hpengine.c`, so the 44,017 hp table rows
disclosed a refused fetch and the **~7,350 VJSON/VGEO rows and ~1,250 bespoke
`REGISTER_SOURCE` collectors kept the old silence** — `records=0 stored=0`,
indistinguishable from a source that ran and found nothing, which is this rule's
whole subject. This is the lesson this file already records twice, hit a third
time: the uid-collision guard existed in three record paths and was repaired in
one, the page ceiling lived in three places with two knobs, and **when you fix
something, look for the other copies.**

Measured 2026-10-22 by the registry-wide sweep: of its first 3,612 rows, **288
came back `rc=-1` having emitted nothing and stored no notice** — 18 of 18
sampled were `vsrc` rows — against 34 that DID disclose, every one an `hp16_*`
row. About one row in twelve, failing in silence, and the sweep could only
report them `EMITS_NOTHING`: a verdict about a source that FETCHED and stored
none, a different defect wanting a different fix.

`core/scheduler.c` files it for every collector now (`sched_disclose_fetch_failure`),
because the scheduler is the ONE place that sees every run. Four things about it
are deliberate, each pinned by a fixture that fails without it
(`test_sched_runline` 3–3f, and the over-broad variants were checked too):

* **It states only what the run exposed** — the return code, hosts contacted
  and hosts that answered, bytes, requests, the thread's last transport-error
  class, and which hosts never answered. **There is no `http_status`**, because
  a bespoke collector never reported one, and naming a status nobody measured
  would be this notice inventing the cause — the mistake it has already made
  three times above (Archive-It, the Imperva wall, FDSN's `nodata=404`). The
  remedy says where to look, including that in this container a peer reset can
  be OUR egress.
* **An honest empty stays silent**, which is what makes it safe to ship: the
  first test is `run_status()`'s verdict — the same classifier `fetch_log` and
  the dashboards use, not a second one beside it (rule 4c). A failure notice on
  every quiet feed would be noise, and noise is the one thing these disclosures
  cannot afford.

  **AND THAT ALONE LEFT A THIRD OF THE SILENCE IN PLACE** (2026-10-23).
  `run_status()` returns "ok" whenever `hosts > 0 && hosts_ok == hosts`, under
  a comment reading "fetched fine, feed was empty". The sweep's
  `EMITS_NOTHING` column says that comment is wrong for **32 of its 80 rows**:
  `il-knesset-dates` returns rc=-1 after fetching **131,618 bytes** — the
  OData service's HTML maintenance page — and `geo-defra-ukair-stations` and
  `eco-511ny-events` do the same with 2,038 and 9,364 bytes. Every host
  answered, so the run read "ok", so nothing was disclosed, and the database
  again could not tell a refusal from an empty source. A refusal wearing a
  success status, one layer up from the Archive-It case hpengine already names.

  So there is a **second trigger**: the collector returned non-zero and left no
  record and no notice of its own. That is not a second status classifier —
  `run_status()` still decides red or green and `fetch_log` and the pages are
  untouched — it is a different question: not "is this source healthy" but
  "can the database tell what happened". The record distinguishes the two
  triggers, and for the new one it **names both readings instead of picking**:
  when every host answered, the run is either a refusal served as a success or
  a collector that returns non-zero on a quiet hour, and the remedy says to
  read the BODY and not the status (the byte count is on the run line and in
  the record). In the second case the finding is the return code itself — a
  source that published nothing should return 0. The ambiguity is affordable
  because the record is upsert-keyed on (source, entity), so a quiet feed with
  a sloppy return code carries ONE row that updates, and the class is 30 rows
  in 10,252 measured. `test_sched_runline` 3g pins the disclosure and **3h
  pins its control** — the same answering host with rc=0 stays silent — and
  the over-broad variant (disclose whenever a run stored nothing) was checked
  to fail 3c.
* **A row that disclosed anything itself gets nothing more**, which is also
  what keeps every hpengine row out of this path without naming one: the
  engine's own record goes through the same sink and counts into `records=`.
* **A maintenance pod is exempt** (`_` collector), or this would make the very
  confusion `audit_registry_emit.py`'s `POD` verdict exists to expose.

`audit_registry_emit.py` is the third copy and was fixed in the same change:
its `FETCH_FAILURE` pattern matched `[hp:…]` lines only, so a scheduler-filed
disclosure would still have read `EMITS_NOTHING`. Extending it exposed a
quieter defect in the same tool — a FETCH_FAILED row reads `emitted=1` (the
disclosure counts as a record on the run line) against `db=0` (the database
reading excludes `collector-fetch-failure` by design), so the difference was
tallied as a record **"lost to uid collision"**: a disclosure counted as a
discard. Invisible at 34 rows; it would have become the headline number once
every refused row in the fleet files one. Those rows are counted and named
separately now.

One consistency worth knowing rather than discovering: a disclosed dead source
reads `records_count = 1` on its sources row and the dashboards, because the
disclosure is not a `collector-*-notice` and `stored_data` does not subtract
it. That is exactly what the 44,017 hp rows have done since 2026-10-06, so the
new path matches them rather than inventing a second convention.

**A FEED URL THAT HAS STOPPED BEING A FEED IS A FOURTH SHAPE OF THE SAME
NOTHING** (2026-10-23, `lib/rss_atom.c`, `make rsstest`). That file already
argues the case for an empty BODY — "no RSS or Atom document is zero bytes
long, so this is an error" — and the next step in the same argument had not been
taken: a 2xx body that is not a feed AT ALL is not an empty feed either.
`https://www.fijitimes.com.fj/feed/` answers HTTP **200**, `text/html`, and
**128,800 bytes of the newspaper's homepage**; `nation-thailand` (107,639 B),
`daily-mirror-lk` (70,103 B) and `cyb-cybereason` (106,845 B) do the same. The
parser found no `<item>`, emitted 0 and returned 0, so each run read
`rc=0 records=0 stored=0` — byte for byte what a newspaper that published
nothing today looks like. Four national press feeds, dead, and nothing said so.

The rule is deliberately narrow, and `rsstest`'s own controls are what keep it
there: **it runs only when the parse found no items**, so it cannot change a run
that emitted anything, and a body carrying `<item` or `<entry` is a feed
whatever its root element is called, so the parser's own vocabulary decides
rather than a list of root names. The over-broad variant (fail whenever a feed
holds nothing) was checked and fails exactly the three honest-empty fixtures.

The discriminating case is worth knowing: `news24-za` returns **424 bytes of
valid RSS with today's `lastBuildDate` and zero items** — a feed that is being
built and is serving nothing. It stays silent, correctly: the body IS a feed,
and the finding there is the upstream's.

**AND THE DISCRIMINATOR FOR EVERY REMAINING SHAPE WAS ALREADY ON THE RUN LINE:
THE BYTE COUNT** (2026-10-25). The complete registry sweep read 631 rows
`EMITS_NOTHING`, all carrying one note — "no records reached intel_items" —
which is identical for a feed that published nothing today and for a row that
fetched 131,618 bytes of a maintenance page. `fetch_log.bytes_fetched` has been
on the run line since 2026-10-12 and the gate was discarding it. With it, the
467 rows that survived re-reading split **370 honest empties to 97 that
transferred a real body and found no records in it** — and only 8 of those 97
had disclosed anything. The 97 are a ranked list; the top of it was three
distinct defects, each a shape this rule had not yet recorded:

* **EVERY FIELD OF A RECORD CAN BE NESTED, and then a VJSON row stores
  nothing.** Four rows read `laws.e-gov.go.jp/api/2/laws` and transferred 4.1,
  4.4, 4.5 and 2.0 MB a run — **14.9 MB** — for `rc=0 records=0 stored=0`. An
  e-Gov law record is `{law_info:{…}, revision_info:{…},
  current_revision_info:{…}}` with not one top-level scalar, and VJSON's uid
  and title precedence lists are single-level BY DESIGN: `pick()` looks up a
  bare name and deliberately skips a nested value so a later key in the list
  can still match. With every candidate nested there is nothing to key on and
  nothing to title. **No VJSON row can read such an API whatever its keys
  say**, so the fix is never per row: the four are replaced by one hpengine row
  (`EGOV_LAW_LIST_ALL`), where `id_keys`/`title_keys` take dotted paths —
  9,567 of 9,567, its own declared total exactly.

  **IT IS A FAMILY, AND THE SCAN FOR IT COST FIVE REQUESTS.** Two unrelated
  APIs in one hour made it worth looking for the other copies rather than
  waiting to meet them: of the 97 rows, five are VJSON rows with a literal
  endpoint, and **four of those turned out to be this shape** — ECHR's HUDOC
  (`{"columns": {…}}`, 232,481 documents), TDnet's mirror (`{"Tdnet": {…}}`),
  and both InterPro rows (`{"metadata": {…}}`). Eight rows across five APIs in
  one day. The CHECK is mechanical and worth running on any row that transfers
  a real body and stores nothing: resolve the record array, and ask whether the
  first record has a single top-level scalar. The two that were NOT this shape
  matter as much — `sci-usgs-astro-pds` carries a top-level `id`, and
  `geo-gfz-kp-nowcast` is parallel arrays and not records at all — because the
  symptom is identical and the remedies are not.

  **And one of them keys on BOTH shapes, because the shape depends on a
  parameter's VALUE.** TDnet's mirror returns items wrapped in `Tdnet` for no
  limit, `limit=3`, `300` and `500`, and **FLAT for `limit=100`** — same
  endpoint, same minute, measured twice at each value and stable every time. A
  row keyed on the wrapped path alone stores nothing the day somebody tunes the
  limit to 100. `Tdnet.id,id` reads the wrapped path and falls back to the flat
  one, which is what `,` CHOOSES is for.
* **"HONEST EMPTY, NEVER rc=-1" IS A CLAIM ABOUT THE UPSTREAM, AND IT CAN BE
  FALSE.** `denki_yoho.h` returned 0 when it parsed no observation, under a
  comment saying exactly that. There is no quiet hour for electricity demand:
  the CSV always carries the current hour, the rows run every 300 s, and the
  collector already retries yesterday. `kyushu-power` fetched 107,690 bytes of
  an HTML landing page every run — its dated CSV now 302s to
  `/td/power-usages01.html` after a site redesign — and said nothing. It
  returns -1 now, so `sched_disclose_fetch_failure` names the hosts, bytes and
  remedy. Two of the ten TSO rows were affected; the other eight are untouched.
* **AN ANCHOR CALENDAR DEFEATS THE LABEL MINIMUM, and that was the fourth
  record path without a disclosure.** The US NRC's event-notification year
  pages carry 205 and 245 real `<a href>` anchors, every one matching the row's
  `href_must` — and the listing is a calendar, so every visible label is the
  day of the month: "23", "22", "1". hpengine rejects a label under three
  characters, which must stay (it is what keeps pagination digits and "»" out
  of every HTML row), so a page whose links are ALL labelled that way read as a
  page with no records. The JSON path has had `label-keys-unmatched` for this
  shape all along; the HTML path has `anchors-unlabelled` now, naming how many
  anchors matched and telling the reader NOT to lower the minimum. `hptest`
  57/57b, with 57c/57d as the controls — and the first version of 57 proved
  nothing, because putting the anchors under an `<h3>October</h3>` let the
  context fallback borrow that heading as a label: **a fixture that does not
  reproduce the condition is not a test of it.**

Two gate lessons from the same pass, both the shape of the `POD` and `GATED`
corrections: a verdict must not put a source behaving correctly in a defect
bucket. **A row that DISCLOSED is not a row that stayed silent** — 8 of those
97 had filed a shape notice and the verdict read the same for both — and **a
gate that gives every row a fresh database reads a date-window row's window 1
of N**, which is how 47 healthy KKJ prefecture rows came back `EMITS_NOTHING`
(`WINDOW_EMPTY`, above).

Full audit of how each collector behaves today:
`native/collectors/SOURCE_REALITY_REPORT.md`.

**THE REGISTRY HAS NOW BEEN READ END TO END, AND THE READING IS THE POINT**
(2026-10-25, `docs/registry-health-sweep-2026-10-25.tsv`). Every scheduled row
run through the real binary against a fresh copy of a warm template database:
**55,834 rows — 49,375 OK, 4,761 FETCH_FAILED, 631 EMITS_NOTHING, 472 SLOW
(unmeasured, not failed), 461 COLLISION, 114 GATED, 19 POD, 1 SINK_MISMATCH.**
Four lessons from working it, each costing more than the number it corrected:

* **A GATE THAT RUNS EVERY ROW IN A FRESH DATABASE CANNOT SEE A CYCLE'S
  POSITION, so it reads window 1 of N and calls it dead.** All 47 KKJ
  prefecture rows came back `EMITS_NOTHING` — forty-seven healthy sources in a
  defect bucket — because a `window_days` row with no stored position starts at
  its declared `window_from`, and kkj.go.jp answers that first window with
  `<SearchHits>0</SearchHits>` in 144 bytes while holding 218 records in a
  window near today. `WINDOW_EMPTY` joins `POD` and `GATED` as the third
  correction of the same shape: a source behaving exactly as designed does not
  belong in a defect bucket, and the note says to re-read with a window near
  today before treating it as a finding. **The tidy-up that followed was
  measured and REFUSED**: Japan's FY2021 boundary really does hold (Aomori 0 in
  each of 2021-01..03, then 108, 68, 117 from April; the quarter empty for
  Hokkaido, Aichi, Osaka, Fukuoka and Okinawa), but **Tokyo has 1 record in
  it**, so moving `window_from` would discard a notice to save two runs on a
  fresh install. Six prefectures agreeing is not the seventh.
* **THE LARGEST FAILURE CLASS SAID NOTHING, BECAUSE THE GATE WAS MATCHING
  STDERR WHILE THE ANSWER SAT IN A ROW BESIDE IT.** All 4,761 FETCH_FAILED rows
  carried one fixed sentence — "the upstream refused the request or served a
  body that did not parse" — which is the verdict restating itself. The engine
  has written the cause as DATA since 2026-10-06 and, for every other
  collector, since 2026-10-22, the nine TLS causes among it. That is rule 4c
  against the engine the tool reports on. `fetch_failure_reason()` reads
  whichever fields are present rather than assuming a shape, because the two
  writers differ on purpose; a status of -1 is "nobody measured one" and is NOT
  printed as a status, for the reason this file records three times over.
* **MOST OF A COLLISION LIST IS STALE OR ALREADY ANSWERED, so re-measure
  before reading.** Of the 30 rows losing ≥250 records a run, 8 were fixed
  earlier the same week and the sweep simply predated the fix (UK Parliament
  10,000/10,001, JCG 19,370/19,370, VNDirect, SECOP, dataeuropa), and 12 more
  carried their own arithmetic in a comment saying "do not re-key this row".
  The single biggest number in the whole sweep, `gr-diavgeia-positions` at
  25,287 emitted / 233 stored, is a 1.6 MB file in which the upstream repeats
  233 position titles 25,188 times byte for byte. **A collision count ranks
  rows to look at; it is never a budget of what they cost.**
* **AND THE GUARD GIVES A FREE DISCRIMINATOR NOBODY WAS USING.** The in-page
  content-hash guard covers one page or array, so **a SINGLE-REQUEST row's
  surviving collisions are byte-identical by construction** and need no
  investigation at all. Validated rather than assumed: `geo-jrc-inform-scores`
  serves 46,461 rows carrying exactly **46,079 distinct whole records**, which
  is precisely what the engine stored. That took the list worth reading from
  419 rows to the handful that make more than one request.

**Every registered source is now proof-of-life verified.** Batch 14's 1,001
unverified `csrc14_*` candidates were probed and promoted (594 PASS →
`vsrc14_*`); batch 15 added 1,029 more (`vsrc15_*`, see
`docs/verified-sources-batch15.md`). Rejects are kept as data in
`docs/rejected-sources-batch{14,15}.tsv`. No `csrc14_*` file remains.



## Added on main, 2026-11-14 to 2026-11-29

<!-- Appended verbatim at the 2026-11-29 merge of origin/main: what main added or changed after the fork point 152a492b. Base-file positions in each marker. -->

<!-- main hunk (diff 47,50c47,84) -->
hostgate gap either: it points at the per-host agent table, where one WORD in
the agent is the measured cause on every host so far. `hptest` 45, and 45b pins
that a body merely saying "access denied" is not reported as a wall — permit
decisions and FOI logs are full of the phrase.

**That remedy named `core/httpclient.c`'s UA_OVERRIDE until 2026-11-05**, a
table that moved to `core/host_agents.def` on 2026-10-21 — so for a fortnight
it pointed a reader at a knob that is not there, which this file calls worse
than none. `hptest` 45 asserts the name that exists now.

**AND BOTH TESTS ABOVE WERE IN `hp_run_json` AND NOWHERE ELSE** (2026-11-05),
so the fixes this rule records as done on 2026-10-06 and 2026-10-20 reached one
of five mode drivers. An `HP_XML` row handed a challenge page found no records,
filed at most an `array-path-missing` notice whose remedy says RE-POINT THE
PATH, and returned 0 — the third reader sent hunting a move that never
happened, three paragraphs after this rule names that mistake twice.
`hp_body_refusal()` is the one word test now, called by JSON, XML, CSV, NDJSON
and HTML alike, and `hp_body_is_html()` carries `lib/rss_atom.c`'s "a 2xx body
that is not a feed AT ALL is not an empty feed either" into the three modes
whose data is not a page (HTML mode gets the words test only, since its data
IS one; NDJSON needs its own site because a web page reaches `hp_run_json` as
`[]`, which parses). **`Just a moment` is in the word list now** because that
is what Cloudflare serves today — measured on two parish-council hosts — while
the two spellings the list already carried are its older interstitial, so even
a JSON row behind current Cloudflare was getting the wrong remedy. A wall's
wording is a dated reading like everything else here. `hptest` 58–58g: five
assertions confirmed to fail against the old code, three controls, and one of
the controls earned its place — 58f caught the first `hp_body_is_html()`
reading a CSV cell containing `<html>` as a page, so the test now requires
markup at the START of the body.

**And the GATES were the fourth copy**, found by running one against the
change: 25 of 89 correctly-disclosing rows came back `SINK_MISMATCH` ("a
collector emitting under another id, or a bug") because their stderr matched no
pattern in `audit_registry_emit.py`. One phrase for all five drivers
(`unreadable body:`), one pattern in each tool, so a sixth driver cannot
reintroduce it. `audit_batch_emit.py`'s `non-XML body` turns out to match a
line the engine has never printed.

<!-- main hunk (diff 76a111,130) -->
**AND IT WENT THAT DANGEROUS WAY ANYWAY, because the phrase was looked for in
a WEB PAGE** (2026-11-05). `JO47_IT_AUSL_MO` reads an Italian health
authority's `/feed/`, which answers HTTP **404 with 604,031 bytes of a React
404 page** — and that bundle carries the WordPress block editor's translation
table, in which sits the string `"No matching blocks"`. So
`jo_strcasestr(body, "no matching")` matched an i18n KEY inside half a megabyte
of markup, and a dead feed was filed as a healthy empty: rc=0, no records, no
notice, with `bytes=604031` on the run line the whole time. The paragraph above
had named this exact failure as the one to avoid and then committed it four
lines later.
So the body must not be an HTML DOCUMENT: a service's declared-empty reply is
its own short message — FDSN's is about sixty bytes, koeri's one sentence — and
no FDSN, OGC or OData service answers "nothing matched" with a page. That is
the narrowest rule covering the measured cause, and it reuses `hp_body_is_html`
rather than guessing a size ceiling nobody has measured across services.
`hptest` 46e, confirmed to fail without it, and **46f is the control**: a
plain-text 404 saying "no data available" still reads as an honest empty, which
is the only thing that makes narrowing 46 safe. **A phrase test is a test of
the body's OWN words, so it needs to know what kind of body it is reading.**


<!-- main hunk (diff 204a259,297) -->
**THE TAIL OF THAT LIST HAS NOW BEEN WORKED, AND A THIRD OF IT WAS SIMPLY
HEALTHY** (2026-11-05, `docs/emits-nothing-tail-2026-11-05.tsv`). The 91 rows
left after the first eight fixes, re-read through the real binary: **31 OK, 32
FETCH_FAILED (all disclosing), 28 that fetched a body and stored nothing.** So
the eight-day-old sweep had measured the MOMENT for a third of them, which is
this file's "one probe is one reading" at the scale of a whole verdict column —
and the cheapest way to avoid acting on it is to re-read before changing a row,
not to re-reason about the note.

**THAT TAIL IS NOW CLOSED — zero `OPEN` rows, and TWO of its own notes were
wrong** (2026-11-07, the same TSV, re-measured per row). Both corrections are
the kind this file exists to catch, and both were found by opening the file
rather than the note:

* **`real-estate` is `collectors/sources/real_estate.c`, not `suumo.c`.** The
  2026-11-05 note named the wrong file, and the two are a different shape
  entirely — real_estate.c reads 13 SUUMO slug pages and suumo.c reads 47
  prefecture pages. A verdict attached to the wrong file is worse than no
  verdict: the next reader fixes a working collector.
* **`suumo` itself is HEALTHY and is the control that was nearly missed.** The
  2026-10-25 sweep reads it OK with **45 of 47 prefectures storing** — the same
  47-prefecture shape, the same loose `件` probe, and the same stale "only a
  total fetch failure is a real error" comment as `homes-co`. So the method
  works, `homes-co`'s zero is about that host's CloudFront WAF, and `suumo` is
  left alone. A pass like this needs a row it does not touch.

The largest apparent family in that tail dissolved the same way, and it is the
better lesson of the two. **15 UK parish-council `/feed/` rows whose bodies
were byte-identical at 33,245 bytes across 15 unrelated domains** read exactly
like one dead platform; three probed by hand gave two Cloudflare 403s and
`maltbytowncouncil.gov.uk` serving **24,793 bytes of real RSS**, and through
the engine **11 of the 15 store records today**. So NO agent-table entry was
added: a wall that lets eleven of fifteen through in the same minute is not
something an agent change reaches, and a gap or agent set on an unreproducible
reading is guessing. **An identical byte count across unrelated hosts groups
candidates; it does not make them a family** — the same correction the
`JO28_ADR_FINMAC` / `JP25_JPFIN_FINMAC_NEWS` pair forced in the same pass,
where a shared 7,249 bytes turned out to be two genuinely different paths.


<!-- main hunk (diff 246a340,947) -->

  **`kyushu-power` ITSELF IS WORKING, and that sentence was the stale thing**
  (re-measured 2026-11-05): its dated CSV answers HTTP 200 with 8,522 bytes of
  real `text/csv`, and the engine stores 8,640 MW at 19:40 JST as a
  `power-demand` record. The redirect was a reading of one day. The `-1`
  change above was right and stays; what is corrected is the claim about the
  row's state today. **Re-read a row before acting on a note about it** —
  this file's own "one probe is one reading", turned on this file.

  **AND THE CLAIM WAS IN A SHARED HELPER, TWICE OVER.** `lib/mlit_ksj.h` said
  in as many words "0 rows when no mirror responds is success (return 0)", and
  the .c implemented it, so SIX national registers — C02 ports, N02 stations,
  N05 rail history, N07 bus routes, P02 airports, P11 bus stops — each fetched
  two 404 pages and reported `rc=0 records=0`. All eleven GeoJSON URLs this
  tree holds under `/ksj/gml/data/` answer 404 with the same 20,594-byte page,
  so each row transferred 41,188 bytes a run; that identical byte count is
  what grouped them out of the 2026-10-25 sweep's unexplained rows. Measured
  after, all six: `rc=-1 records=1 stored=1 bytes=41188`. The directory above
  them answers 403 rather than 404, so the paths are withdrawn rather than the
  host gone — but the datalist page's download links are form-driven and
  `/ksj/api/1.0b/...getKSJURL.php` is itself 404, so the successor route is
  **unmeasured from this container** rather than re-pointed on a guess.
* **AND SEVEN MORE COLLECTORS HAD MADE THE SAME CALL CORRECTLY, AND THEN THE
  MACHINERY ARRIVED** (2026-11-05, `docs/emits-nothing-tail-2026-11-05.tsv`).
  Working the sweep's tail, seven bespoke rows turned out to carry a REASONED
  comment choosing an honest empty — written when a log line was the only place
  to put it, because `sched_disclose_fetch_failure` did not exist until
  2026-10-22. `flightradar-jp`'s 2026-07-31 note diagnoses the Cloudflare 302
  exactly and ends "the block is now visible in the log"; `cam-webcamtaxi` says
  "faithful => 0 cameras"; `nicter-stats` calls an empty "the correct result"
  two lines after naming where the figures moved to; and `wanted-persons` says
  an operator "could not tell an unreachable NPA index from no wanted persons
  published" — and then returns 0 anyway. Each returns -1 now, and every
  diagnosis in those notes re-measured as still true, so what changed is only
  where it is written down. **A correct decision can go stale when the thing it
  worked around gets built**, so a comment explaining why a shortfall is a log
  line is worth re-reading after any disclosure lands.

  Three of the seven are worth their own line. `reddit-jp-subs` carried
  `return n >= 0 ? 0 : -1`, which can never be -1, so five of Japan's busiest
  subreddits "all published nothing" every 30 minutes while reddit answered
  **403 with 189,908 bytes of its block page** to each — and the fix keys on
  the PARSE, not the record count, because a quiet sub still serves a listing
  with an empty `children`. That tautology is in **254 sites** across the tree
  (`return n >= 0 ? 0 : -1` 223, `rc` 23, others 8); it is only a defect where
  the counter cannot go negative AND zero records cannot be honest, and that
  second half is the author's measurement rather than something a scan can
  decide — so the population is written down here rather than swept.
  And `jma-ocean-temp` and `jartic-traffic` **cannot emit a record at all**:
  both fetch, discard the response, and emit `[]` by construction under a
  comment reading "live always []", with JARTIC doing it every 300 s — 288
  requests a day — against a 404. They are left disclosing rather than removed,
  because `core/layers.def`, `core/statusapi.c` and `unified_highway.c` name
  those ids, so a removal is a count decision with references.

  **`bird-flu-outbreaks` is the control, and it is NOT changed.** It reached
  the 令和8年 season page and found no cases, which in early November is simply
  true — Japan's HPAI season holds zero outbreaks for months — and that
  collector already returns -1 for an unreachable index or season page. A pass
  like this needs one row it leaves alone, or the rule it applies is untested.

  **AND THE WHOLE 254-SITE POPULATION WAS THEN NARROWED FOR FREE, BY JOINING
  THE SWEEP'S OWN VERDICT AND DURATION COLUMNS** (2026-11-07). The paragraph
  above says a scan cannot decide whether zero can be honest, which is true and
  is not the same as being unable to RANK them. The files carrying
  `>= 0 ? 0 : -1` declare 251 registered ids; of those the 2026-10-25 sweep read
  **51 `EMITS_NOTHING`**, and subtracting the 29 the tail had already worked
  leaves 35 — of which **28 ran in 0 seconds**, i.e. made no request at all,
  because they are the credential gates two bullets down. Seven went and
  looked, and three of those seven turned out healthy or already disclosing
  (`ooni-jp` stores 200, `k-net` already returns -1, `github-leaks-jp` stores
  78). So the actionable remainder of a 254-site population was **three rows**:
  `chan-5ch`, `geothermal-springs` and `mlit-landprice`, each fixed below. The
  **duration** column is the discriminator — a 0-second `EMITS_NOTHING` row did
  not fetch — which is the 2026-10-25 byte-count lesson one column over, and it
  cost no requests at all.

* **A FUSION COLLECTOR SWALLOWS ITS UPSTREAMS' FAILURES, SO IT IS THE ONE PLACE
  A FIXED UPSTREAM CANNOT BE HEARD** (2026-11-12, `lib/unified.c`,
  `make unit` → `test_unified`). Found in the SLOW re-read's own tail: nine
  bespoke rows spent 3.5 to 9.5 minutes each and stored nothing, seven of them
  in silence. Six are `unified-*` rows, which fuse several ALREADY-REGISTERED
  sources by running each one through an in-memory capture sink — and
  `unified.h` states the rule it was built to: *"Promise.allSettled parity: an
  upstream whose run() returns rc<0 contributes 0 features (rejected)."* A
  faithful port of the JS, and nobody had asked what it does when EVERY
  upstream rejects.

  `unified-airports` answers it, both upstreams refusing in as many words:

      [mlit-p02-airports] no mirror served a parseable P02 GeoJSON —
                          reporting a failed fetch, not an empty register
      [overpass] airport-infra no endpoint answered
      [unified-airports] emitted 0
      [sched] unified-airports run rc=0 records=0 135718ms stored=0
              bytes=41188 requests=6

  **The first of those two sentences is this file's own 2026-11-05
  `lib/mlit_ksj.h` repair talking, and its consumer threw it away** — 41,188
  bytes is that repair's own recorded byte count for the dead KSJ mirrors. So
  this is "look for the other copies" in a form that pass could not have seen:
  the other copies were not parallel implementations of a function but
  **CONSUMERS of the one it fixed.** Four of the six KSJ rows that repair
  covers are read by a fusion (`mlit-c02-ports`, `mlit-n02-stations`,
  `mlit-p02-airports`, `mlit-p11-bus-stops`), and every one of those fusions
  reported `rc=0`. **And the KSJ repair is not the only one that was being
  swallowed**: `unified-highway`'s second upstream is `jartic-traffic`, the row
  the bullet above says "cannot emit a record at all" and left disclosing — its
  404 is the fusion's whole 146 bytes. Two separate
  repairs, both landing on a row, both inaudible through their consumer, which
  is how a consumer-shaped copy differs from a parallel implementation: fixing
  the function does not fix it, and nothing in the function's own file points
  at it. Three of the four KSJ fusions disclose now; the fourth (`unified-buses`,
  which reads `mlit-p11-bus-stops`) still reports `rc=0` and is RIGHT to —
  another of its upstreams serves 56,996 records, which is the partial case
  below rather than a row left unfixed.

  **Only TOTAL failure returns -1, and the reason partial stays silent is a
  measurement rather than a preference**: all 22 upstream ids the nine fusions
  name are themselves REGISTERED sources — checked against the binary's own
  registry, 22 of 22 — so each discloses on its own schedule, and a second
  notice under the fusion's id would be the duplicate noise rule 1 says these
  disclosures cannot afford. Measured after: `rc=-1 records=1 stored=1` with
  `sched_disclose_fetch_failure` naming all five hosts (`nlftp.mlit.go.jp` and
  the four Overpass mirrors), `hosts_answered 0`, `bytes_fetched 41188`.

  **The live controls are worth more than the fixture, and the second one is
  the strong one.** `unified-flights` reads one upstream, it served, and the
  row is unchanged at **513 records, rc=0, silent**. `unified-buses` is the
  control that matters, because it is a fusion that PARTLY failed and must
  still stay silent: `mlit-p11-bus-stops` and one Overpass beat refused while
  `gtfs-jp` and the tiled Overpass beat served, and it stores **56,996
  records, rc=0, silent** — so the new -1 fires on total failure and not on
  the design's own case. The three outcomes are counted and printed per run
  (`2 served, 2 refused, 0 not registered`), which is also how a dangling
  upstream id would now show; that count is zero today and the zero was
  checked rather than assumed.

  **ALL TWELVE AFFECTED ROWS WERE THEN MEASURED, one per scratch database at a
  6 GB ceiling, and the readings corrected three things this bullet said when
  it was written hours earlier.** Six disclose where they were silent
  (`unified-port-infra` 41,188 B, `unified-trains` 41,188 B, `unified-subways`
  41,883 B, `unified-highway` 146 B, `shadowserver-jp` 0 B, `national-parks`
  0 B — each `rc=-1 records=1 stored=1` with a stored `collector-fetch-failure`
  naming its hosts), four are healthy and unchanged (`unified-flights` 513,
  `hazard-map-portal` 190, `gtfs-jp` 50,000, `unified-buses` 56,996), and two
  stay `rc=0` and silent for a reason worth its own paragraph below.

  **A GATED UPSTREAM COUNTS AS SERVED, so a fusion every live upstream of
  which refused can still read rc=0.** `unified-ais-ships` is the case: both
  Overpass beats answered "no endpoint answered" and `vessel-finder` was
  gated on `VESSELFINDER_API_KEY`, so the run printed `1 of 3 upstreams
  served` and returned 0 with nothing stored. That is CORRECT rather than a
  gap in the fix, and for the same reason partial failure stays silent: a gate
  calls `jo_needs_credential`, which upserts one `collector-needs-credential`
  row under the UPSTREAM's own id, so the state is disclosed on that row's own
  schedule and a second notice under the fusion's id would be the duplicate
  noise rule 1 excludes. It is written down because `1 of 3 served` reads like
  a success to anyone skimming the log, and the 1 fetched nothing.
  `wifi-networks` is the same shape at its limit — two gated upstreams and one
  whose publisher is RETIRED (Mozilla Location Service), so the row runs in
  **2 ms making 0 requests** and will store nothing until a key arrives, with
  all three upstreams either disclosing or honestly empty.

  **`shadowserver-jp` is the same shape without the helper**: ten datasets,
  each skipped on failure under a comment that is RIGHT about not fabricating
  ("An honest empty beats a fake row") and then returns `n >= 0 ? 0 : -1` —
  the tautology above — so an empty series and a body never received shared
  one return value. Measured: **0 bytes over 30 requests** for
  `rc=0 records=0`, now `rc=-1 records=1 stored=1`. What the 0 bytes MEAN is
  not claimed: `dashboard.shadowserver.org` is in this container's own proxy
  relay-failure list and curl gets `http=000` at 10.4 s here too, so the host
  is **unmeasured from this environment** rather than down — and the defect
  being fixed is the return value, which is wrong whoever is at fault.
  `wayback-jp` reads 0 bytes over 30 requests for the same local reason
  (`web.archive.org:443`, 18 entries in that list) and is **NOT changed**: it
  already returns -1 and stores its notices, which is the second control.

  **And the OTHER consumer of this exact pattern already had it right**, which
  is what makes the gap a gap rather than an unexplored idea: `core/dataapi.c`
  runs a registered source through the same kind of capture sink for
  `/api/data/<id>`, and it carries `meta_mark_run_failed()` and a note reading
  *"collector run failed; an empty result here is a FAILURE"*. Two consumers,
  one knew.

  **THE TWO ROWS THIS BULLET CALLED UNMEASURED ARE MEASURED NOW, AND ONE OF
  THEM IS SIMPLY HEALTHY.** They were named rather than guessed at —
  `hazard-map-portal` and `national-parks` had both returned `rc=0` at an
  identical **1,034 bytes over 4 requests**, and the reasoning was that Japan
  holds hundreds of `natural=volcano` nodes so zero is not plausibly an honest
  empty. Re-read the same day: **`hazard-map-portal` stores 190 records from
  ONE request** (53,172 bytes, rc=0), and `national-parks` gets **0 bytes from
  all four mirrors** and now discloses (`rc=-1 records=1 stored=1`) — which is
  `lib/overpass.c`'s own correct `fetched_ok ? 0 : -1` surfacing through
  `sched_disclose_fetch_failure`, not anything this change added. So the
  1,034-byte reading was the MOMENT for both of them, and the "identical byte
  count" that paired them was the parish-council mistake one bullet over: it
  groups candidates, it does not make them a family. **Re-read a row before
  acting on a note about it** — this file's own rule, turned on a note three
  hours old.

  What survives the correction is the general finding, which needed no
  request: **Overpass reports a runtime error or timeout in a `remark` field
  inside a parseable HTTP 200, and `remark` is read NOWHERE in this tree** —
  the Archive-It shape in a new place, with the publisher's own dedicated
  field for it. A mirror that times out mid-query therefore reads as an
  honest empty on any row that reaches one. No test for it was written,
  because writing the phrase list from memory of Overpass's format is exactly
  the mistake the JAIRO misspelling records ("A phrase list copied from the
  sibling test would have found nothing"), and the mirror that did answer here
  answered with DATA rather than a remark. It needs one mirror caught
  mid-timeout, and then it is a two-line change.

  **`gtfs-jp` and `unified-buses` were the third pair, and both are healthy
  and merely expensive.** They had passed the re-read's **file ceiling**
  having stored nothing (SIGXFSZ, `db=0`), which is the runaway-write case
  that verdict exists to catch, so they were re-read at a larger ceiling
  rather than diagnosed — the right order, and the answer was cost: `gtfs-jp`
  stores **50,000 stop features in 428 s over 543 requests and 84 MB**, with a
  `collector-truncation-notice` disclosing the rest, and `unified-buses`
  **56,996 in 1,069 s over 553 requests and 90 MB**. At ~18 minutes and 90 MB
  a run that is the most expensive row this pass touched, and it is correct;
  the halved `ulimit -f` block above is why both looked like defects.

* **A CREDENTIAL GATE THAT LOGS A LINE AND RETURNS 0 IS THE LAST WHOLLY SILENT
  CLASS, AND THE HELPER THAT FIXES IT HAD REACHED TWELVE OF NINETY-SEVEN**
  (2026-11-07, `docs/gated-without-notice-2026-11-07.tsv`).
  `collectors/sources/_credential_notice.inc` opens by naming its own
  population — *"Twelve credential-gated collectors each degraded to a bare
  `fprintf(stderr, "… gated …"); return 0;`"* — and it reached twelve.
  Measured: **83 sites across 72 files still carried that exact shape, and not
  one of those files called `jo_needs_credential`.** Fifth instance of this
  file's own "look for the other copies" (the uid guard in three record paths,
  the page ceiling in three places with two knobs, the refusal test in one of
  five mode drivers, hpengine's fetch-failure record without the scheduler's).

  They are silent for a one-line reason worth knowing: `run_status()`
  (`core/scheduler.c`) returns `"ok"` on its FIRST test, `if (rc >= 0)`, and
  `sched_disclose_fetch_failure` needs `run_st != "ok" || rc < 0`. A gate
  returns 0, so **both triggers are false** and nothing is filed. Of the 89
  source ids in those files, 37 appear in the 2026-10-25 sweep and **37 of 37
  read `EMITS_NOTHING`**, never `GATED` — and `audit_registry_emit.py`'s own
  comment says why that is the wrong bucket ("a source behaving exactly as
  designed does not belong in a defect bucket, and the remedy is not the
  same — one needs a key, the other needs title_keys/id_keys"); its `GATED`
  verdict keys on the notice being STORED, so these rows could not reach the
  bucket that exists for them. Measured after: **36 of 37 flipped to `GATED`**,
  and the 37th has a token in this environment and stores 78 records.

  Nothing new was built. The helper already prints the same stderr line, upserts
  ONE row on the constant `remote_key "collector-needs-credential"` however long
  a source stays unconfigured, carries no observation, and still returns 0 —
  because gated is a state, not a run failure, and -1 would open a
  `collector_anomaly` every tick and bury real breakages. `make lint-sources`
  has **`gated-without-notice`** now, unbaselined because the population is
  zero, and its zero was CHECKED: against the pre-change tree it reports 83 in
  72 files. Ten fixtures run before the check, and one of them earned its place
  — the first `return 0` test matched a `0` in a LATER statement, so a gate
  returning a value read as a finding.

  **Three things the conversion measured that reasoning had got wrong, and the
  claim only ever shrank:**

  * **Neither the log line nor the nearby `getenv` calls name the right env
    vars.** The log line abbreviates (`CENSYS_API_ID/SECRET` is two variables),
    and the calls in the lines above pick up a PREVIOUS gate's key
    (`econ_world.c`'s COMTRADE leaking into the FRED gate) and non-credential
    configuration (`HOUMUKYOKU_WATCHLIST`, `PSN_XBOX_WATCHLIST`). The gate's
    OWN condition, resolved back through the nearest preceding declaration, is
    the only thing that names what blocked — 79 of 83 resolved from it, and the
    four that did not are a helper call, a table field and one case that was not
    a gate at all.
  * **`airquality_world.c:226` was a FAILED FETCH wearing a gate's log line**,
    and the condition resolver found it independently: the condition is `!body`,
    on the KEYLESS v2 route, which is reached precisely BECAUSE there is no
    key. Naming the missing key as the cause is the mistake this rule records
    three times over. It returns -1 now.
  * **A grep said 85 sites and the lint said 83, and the lint was right.**
    `global_aleph.c` logged "gated" and then spent the guaranteed-401 request
    anyway (its `if (!body) return 0;` sat under a comment calling a non-200 an
    honest empty — the one reading its own paragraph above says it must not be);
    and `reg_ro.c` falls back to a real public scrape through
    `jo_emit_anchors`, which **already stores a `collector-fetch-error`
    record**, so it was never silent and is NOT changed.

  Deliberately not done: lowering the interval of gated rows that run every 30
  minutes. The operator's system-wide cadence policy already sits above every
  declared interval, and a row that later gets its key should run at the
  cadence its author measured.

* **A SITE IN MAINTENANCE SERVES ONE PAGE TO EVERY PATH, and that is a refusal
  wearing a success status that no status and no path can see** (2026-11-07).
  Measured on `www.finmac.or.jp`: `/news/` answers HTTP **200**,
  `/tokei-siryo/index_03/` answers **200**, and a path that cannot exist answers
  **404** — all three the same 7,249 bytes, md5 `d5b3d549`,
  `<title>メンテナンス中｜FINMAC</title>`. Two registered rows sat on those paths
  reading `rc=0 records=0` with no notice, and the identical byte count was the
  only hint that it was ONE host-level cause rather than two row bugs. The 404
  control is what makes it certain. rule 1 has met this before without naming
  it — `il-knesset-dates` returning "131,618 bytes of the OData service's HTML
  maintenance page" — and there it was only caught because the row returned
  non-zero.

  **Its remedy is the opposite of every other shape here: WAIT.** Not a gap,
  not an agent, not a re-point. A reader told "the endpoint may have moved"
  re-points a row whose publisher is back the next morning, and that is a
  validated row made unvalidated — so it is a third flag beside the rate
  limiter and the bot wall rather than folded into either.

  **The test reads the body's own `<title>` and not the body**, which is the
  narrowness that makes it trustworthy: "maintenance" is ordinary data in this
  tree — road maintenance, aircraft maintenance, maintenance of a register — so
  a substring test over a whole body would read a works register as a refusal,
  the mistake `hptest` 45b already blocks for "access denied". A page whose
  TITLE says it is under maintenance is making the statement ABOUT ITSELF.
  `hptest` 59–59e: two assertions confirmed to fail against the old code, and
  three controls — 59c is the one that matters (a page ABOUT maintenance with a
  data-shaped title stays silent), 59d pins that the phrase outside a `<title>`
  is data, and 59e pins that a rate limit still wins, because its remedy is
  actionable and "wait" is not.

  **And it went into hpengine first, which was wrong within the hour.** A
  second maintenance page turned up the same afternoon on an unrelated host —
  `gbank.gsj.jp` answering the 2020 hot-spring chemistry KML with 200 and
  **160 bytes** of `<title>メンテナンス中</title>` — and `geothermal-springs` is
  a BESPOKE collector that no engine test can reach. So
  `jo_title_says_maintenance()` lives in `lib/jocore.h` and `lib/hpengine.c`
  delegates to it: one definition, available to every collector. This file's own
  recurring lesson, met again sixty minutes after writing the engine-only copy.

* **AND THE FOUR ROWS IT EXPLAINS ARE KEPT, NOT RETIRED.** The plan for this
  pass was to retire `JP25_JPFIN_FINMAC_NEWS`, because `JO45_WP_FINMAC_NEWS`
  reads the same news better — 65 of a declared 65, with ids, dates, links and
  rendered bodies, measured today while the HTML page is down. The duplication
  is real and is written down. The retirement is not taken, because the measured
  cause of that row's zero is MAINTENANCE, and deciding a row's fate on a
  reading taken while its publisher is down is exactly the `kyushu-power`
  mistake this file corrected two days earlier. `JO28_ADR_FINMAC` is read by
  nothing else in the tree at all (`/tokei-siryo/` appears in no other row), and
  `JO30_BANK_FINMAC_NEWS_RSS` — whose description claims a working 10-item feed
  — answers **76 bytes** today. Three of four rows on one host, all explained by
  one page. **Re-read this family before acting on any of it.**

* **AND FIVE DAYS LATER THAT TEST MISSED THE LARGEST INSTANCE OF ITS OWN
  SHAPE, BECAUSE THE NOTICE HAD NO `<title>` AT ALL** (2026-11-12,
  `docs/slow-reread-2026-11-12.tsv`). Found while re-reading the 2026-10-25
  sweep's 472 `SLOW` rows at one honest ceiling: **164 of the 463 unique ids —
  35% of that whole verdict column — are ONE platform**, JAIRO Cloud / WEKO3
  institutional repositories on 164 distinct `*.repo.nii.ac.jp` subdomains, and
  all 164 answer **HTTP 503 with the same 690 bytes**, md5 `1c018096`, in a mean
  of **1.19 s** (max 2.4; the whole 164-row read cost 194.5 seconds). The body
  names the cause in two languages with a start date and no end — 現在システム
  メンテナンスのため…停止期間 2026年10月28日 (15:00-), "Repository is temporary
  unavaliable due to system maintenance" — and the engine's remedy for a 5xx
  read *"re-run; if the status persists the endpoint has moved or retired"*. It
  had persisted for fifteen days. **324 registered rows sit on that platform**
  (226 hosts, four table files; 170 scheduled, 154 entity pivots), so a reader
  following that remedy re-points or retires them all: rule 1's recurring
  mistake, the fifth sighting, and the one with the most rows behind it.

  `jo_title_says_maintenance()` could not see it. That body's entire `<head>`
  is one `<meta charset>` — there is no `<title>` element — so the test written
  five days earlier for exactly this shape returned 0 on its first line.
  `jo_body_says_maintenance()` is the second route into the same finding, and
  **it is read ONLY on a status that has already failed**, which is the whole
  safety argument: 59's narrowness exists because reading a 200's body would
  reclassify a HEALTHY row — a works register, "maintenance" being ordinary
  data here — as a refusal, and on a failed status nothing moves from success
  to failure. Only the remedy changes, between two answers that both begin
  "re-run". Two things still hold it narrow: the body must be an HTML DOCUMENT
  (so a 503 carrying a data payload is not read as a notice about itself), and
  the phrases are STATEMENTS about the service rather than the bare word. No
  size ceiling — rule 1 declined to guess one across services and that holds.
  `hp_body_is_html` moved to `lib/jocore.h` as `jo_body_is_html` in the same
  change, because three phrase tests now depend on knowing what kind of body
  they are reading and two copies of that rule would drift (rule 4c).

  **The publisher's own misspelling is why the phrase list had to be measured
  rather than written.** Their English sentence reads "temporary unavaliable",
  so `jo_title_says_maintenance`'s "temporarily unavailable" does not match
  this body at all; only `システムメンテナンス` and "due to system maintenance"
  do. A phrase list copied from the sibling test would have found nothing.

  **The flag is 2 rather than 1 so the record can say which route found it.**
  59's text reads "the body's own `<title>` says"; a record claiming that of a
  body with no title would be the disclosure inventing its own evidence, which
  is the defect rule 1 exists to prevent.

  **TWO CONTROLS, and the second is what makes "maintenance" rather than
  "retired" a measurement.** The OAI endpoint, the site root AND a path that
  cannot exist each answer 503 with that identical body while `www.nii.ac.jp`
  answers 200 — one page to every path, the FINMAC control repeated. And **six
  rows on this platform STORED RECORDS in the 2026-10-25 sweep**; three of the
  six, re-read today, answer the same 503. So the platform was serving three
  days before its window opened and is in maintenance now. Nothing was
  re-pointed, retired, paced or re-agented; the remedy says WAIT and now also
  says that a window can be a start date with no end, with the parent site as
  the check. `hptest` 61–61e: 61 and 61b confirmed to fail against the old
  code, 61c and 61e controls, and **61d is the one that matters** — on a 200
  the body is still not read, so 59d's line holds beside it.

  **AND THE SAME RECORD WAS REPORTING A PARSE NOBODY ATTEMPTED.** Reading the
  new disclosure on a real row showed `body_parsed: true` beside a cause
  quoting what the body says — because the field was `!st.unreadable` and
  `unreadable` is only ever set by a mode driver, which only sees a 2xx body.
  So every refused fetch in the tree claimed its body parsed, about bytes no
  parser had been handed. It is omitted now when the status was not a 2xx:
  `core/sourceapi.c` has modelled that third state since it was written
  (`-1 unknown`, served as JSON `null`) and the engine simply never produced
  it, and `audit_registry_emit.py` keys on `is False`, so an absent field
  cannot be read as a failed parse. The change removes a claim and adds none —
  `hptest` 62b is the control, a 200 that did not parse still says so, and 62
  was confirmed to fail against the old line. **A disclosure that states one
  thing it did not measure is worse than a quiet one, because this record
  exists to be believed.**

  **WHAT IT CANNOT REACH, measured rather than assumed.** The other caller of
  the title test is a BESPOKE collector (`collectors/sources/geothermal_springs.c`),
  and the body route cannot help it: `feed_get_text()` returns NULL on a
  non-2xx and keeps neither the status nor the body, so that collector's
  `if (!kml) return -1` is all it can ever know. Its own 200-with-a-title case
  still works. So this fix reaches every hpengine row — all 324 on this
  platform are hp table rows, checked — and a bespoke collector behind a
  maintenance 503 still cannot tell it from any other failure. That is the TEXT
  fetch path having no recorded status, which `core/scheduler.c`'s disclosure
  already says of itself ("this collector never reported one"), now with a
  concrete consequence rather than a count. Written down, not half-fixed: the
  slot and the describe function exist (`feed_last_json_status`,
  `feed_status_describe`), and setting them from the text path changes nothing
  observable until the call sites READ them, which is the real size of that
  piece.

  **And SLOW was a true reading, which is the methodological half.** The sweep
  ran on 2026-10-25, three days BEFORE the window opened, so it measured a
  working-but-slow platform; the 503 is a true reading of today; neither is the
  row's state in general. `SLOW` is a property of the TOOL — that sweep used
  three different kill lines (~200 s for 340 rows, ~90 s for 98, 120 s for 1,
  none for 33) and the column's `secs` are pinned at the ceiling, median 200.1,
  max 200.3, so nothing was known about those rows beyond "longer than the tool
  allowed". **A row that answers in 1.2 seconds inside a SLOW bucket is the
  duration column discriminating again** — the same free signal that split the
  254-site tautology population, one verdict over.

  **AND THE WHOLE COLUMN IS NOW READ: 463 rows, and `SLOW` TURNED OUT TO BE
  TWO KILL LINES WANTING OPPOSITE KNOBS** (2026-11-12, the same TSV). Every
  one of the 2026-10-25 sweep's unique `SLOW` ids re-run at ONE generous
  ceiling — 600 s, four per-host-serial streams plus the 164-row NII stream:
  **201 FETCH_FAILED (164 of them the platform above), 148 OK, 59
  SIZE_CAPPED, 27 SLOW, 19 COLLISION, 7 EMITS_NOTHING, 2 NO_RUN_LINE.** So
  **a third of the column was simply healthy** — 148 rows storing 3,279,991
  records, 135 of them taking longer than the old 90 s kill line and 61 longer
  than the 200 s one, which is a COST finding and not a defect — and only 27
  were ever about the clock.

  The other 59 were killed by a ceiling nobody was looking at. The tool caps a
  run's writes with `ulimit -f` (added the day one row filled a 14 GB scratch
  WAL in two minutes), so a capped run dies of **SIGXFSZ** — and `verdict_for`
  read that as `SLOW`, whose remedy everywhere in this tree, this file's own
  verdict list included, is to raise `--timeout`. `EPA_GHG_SUBPART_EMISSIONS`
  was filed SLOW having stored 212,992 rows **in 75.1 s against a 600 s
  clock**; the 59 had stored 5,605,531 rows between them, median 180 s, the
  fastest at 45.6 s. **A knob that cannot move the ceiling that stopped a run
  is worse than no remedy**, which is this file's own rule, and the verdict was
  pointing at it — the fifth instance of the `POD` / `GATED` / `WINDOW_EMPTY` /
  collision-notice correction, a tool's own limit filed as a property of the
  row. `SIZE_CAPPED` says which ceiling bit and that raising the clock changes
  nothing; it is NOT given to a SIGXFSZ kill that stored **nothing**, because
  that is the runaway write the ceiling exists to catch and it must stay in the
  FAILING `NO_RUN_LINE` bucket. That narrowing came from a fixture, not from
  reasoning: the first predicate was over-broad and its own test caught it.

  **And the ceiling was HALF the number its flag states, because `ulimit -f`
  counts BLOCKS and the shells disagree.** Measured on this image: `/bin/sh`
  (dash) allows **512 bytes** for `ulimit -f 1` — POSIX's block — and
  `/bin/bash` 1024. The tool computed `file_limit * 1024` under a comment
  reading "`ulimit -f` counts 1K blocks": true of bash, false of the `/bin/sh`
  it actually invokes, so `--file-limit 1024` imposed **512 MB here and 1 GB
  where /bin/sh is bash**. The unit was a property of the HOST wearing a
  flag's clothing. `tools/jo_ulimit.py` measures it once, with the same shell
  the auditors use and with no external command — the shell writes the bytes
  itself, is killed part-way, and the file it leaves behind IS the block — and
  both auditors import that one copy, for the reason `tools/jo_tls.py` is one
  copy (rule 4c). The run line now prints the measured block beside the MB.

  **The arithmetic was then confirmed by doubling it.** `PYPI_SIMPLE_INDEX`
  stores 209,263 rows at the old (halved) 512 MB, **425,929 at the corrected
  1 GB** and all **936,405 of 936,405 at 6 GB** in 431.0 s; Packagist 210,340,
  425,923 and all 474,509. A doubled ceiling doubled the rows to within 2%,
  which no duration limit can do — so the halved unit is the measured cause of
  the 59 caps rather than a plausible one. Both rows are healthy and merely
  expensive; `af-dportal-trans-tz` reads 367 rows against a 90 s kill line,
  96,055 at 512 MB and 99,895 of 100,000 at 6 GB, its 0.105% collapse matching
  the 0.035% this file already measured as that family's own upstream
  duplicates, so its 8-part composite key is right and is NOT changed.
  **Three ceilings, three numbers, one healthy row.**

  **The default stays 1,024 MB, and the reason is a second coupling worth
  knowing**: `--workdir` defaults to `/dev/shm`, which is RAM, so the scratch
  databases cost `--jobs x --file-limit` of MEMORY — at 6 jobs the corrected
  1 GB is already 6 GB of a 15 GB machine. The two flags are ONE decision and
  the help text says so now. The three rows above were measured at 6 GB on
  disk with `--jobs 1`.

  **And `audit_batch_emit.py` was the other copy, with NO ceiling at all** —
  the same binary, the same kind of rows, and the exposure is measured rather
  than supposed (`ua-police-stolen-phones` passes 1 GB in 107 s). It has
  `--file-limit` and `SIZE_CAPPED` now, the verdict being necessary there
  because that tool reads no database, so such a kill fell through to
  `NO_RUN_LINE` — which is FATAL and blames the batch for a limit the tool
  imposed. Fifth sighting of "when you fix something, look for the other
  copies", in the pair of tools that report on everything else.

  Eleven of the re-read's COLLISION verdicts are the notice arithmetic this
  file corrects two bullets up, recomputed from `stored` and `db_rows` rather
  than re-measured, because the fix landed after the streams started and the
  output carries both numbers.

  **AND A KILL LINE HIDES THE READING THAT WOULD HAVE RANKED THE ROW**
  (2026-11-12, `awc-obstacles`). Its gap — **68,605 emitted / 43,035 stored**,
  the largest in that column — had never been seen, because the 2026-10-22 and
  2026-10-25 sweeps both killed the row at their 200 s clock with 25,613 rows
  stored. A `SLOW` verdict costs more than the row's count: it withholds the
  arithmetic that would have put the row in a queue at all.

  Three things that cost more than the number:

  * **The row is one of FOUR quadtree bbox sweeps in `av_awc_bbox.c`, and its
    do-not-re-key note said "both bbox sweeps".** That note was written when
    there were two, two more were added, and the sentence stayed — so it
    under-claimed its own scope by half, and it enumerated the identities of
    two of the four. Three outside documents inherited the error, calling the
    family "the two `awc-*` rows" (2026-09-15) and "the three `awc-*` bbox
    rows" (2026-10-20) while four of them collide. **A note that scopes itself
    by COUNTING goes stale the moment the file grows**, so it lives in the
    header now with all four readings. Worse, the 2026-09-15 file filed two of
    them under *plausibly real loss* **eleven days after** the 2026-09-04 audit
    had verified them not-a-defect and commented them "so nobody 'fixes' it
    later" — and omitted the one row in the family that was genuinely wrong.
    That list was wrong in both directions at once.
  * **Three of the four key on the upstream's own identifier and are correct**
    (`icaoId`/`faaId`, `id`, `station|obsTime|rawOb`): a tile at the endpoint's
    cap is re-queried as four children covering the same ground, so the
    parent's records are emitted again and the gap is the refinement working.
    **`awc-obstacles` is the only CONSTRUCTED uid in the file**, because that
    feed serves six keys and no identifier — and it was a dimension. Measured
    on one tile the sweep really queries (401 records, HTTP 200): the feed
    publishes lat/lon to **three** decimals, so `lat,lon|type` is a ~111 m grid
    cell plus a type code, giving **393 distinct keys for 401 records**. Six
    groups differed in height, elev or name — two STACK/LGT-D at
    33.694,-94.419 of 77 ft and 69 ft are two stacks in one plant. Adding the
    published `height` gives 399, exactly that tile's count of distinct WHOLE
    records, so it reaches the ceiling THERE; the coordinate precision is NOT
    raised, because the feed does not publish more and a tighter format would
    invent a distinction.

    **And one tile was not enough to settle it — the new run line said so
    within one run of shipping.** With the height in the key the full sweep
    still reports **109 tiles holding same-key groups, 1,333 features flagged,
    the worst 84 in one page (28.5% of it)**, about 1.9% of the 68,605 emitted.
    So the first draft of this bullet said "`elev` would add nothing", which
    was true of the probed tile and an over-claim about the country: a
    transmission line of identical poles at one height inside a 111 m cell is
    exactly the shape that tile did not contain. **"TWO PAGES CAN BE TOO FEW"
    caught me having quoted it in my own plan**, which is the fourth sighting
    in this file. Whether those groups are byte-identical (correct dedupe, as
    both of the probed tile's survivors were) or merely share the key is
    UNMEASURED and written down rather than guessed — and the disclosure is
    what turned it from invisible into a number, on the first row it ran
    against. **Measured 2026-11-14 from one sweep's stored uids, for no
    extra requests** (the guard suffixes every member of a same-key group with
    `|c:<hash>`, so the database says which groups differed): 327 key groups,
    **182 byte-identical and 145 holding records that differ** (298 rows
    kept), and exactly ONE key stored both bare and suffixed — the seam double,
    one row in 43,033. So the answer was "both", and no key term is added on
    it.
  * **NO RECORD COUNT COULD HAVE SHOWN IT, and that is now fixed for the whole
    fleet.** `lib/geojson.c`'s in-page guard content-hashes differing same-key
    features WITHIN one FeatureCollection, so inside a tile nothing is lost and
    `stored` looks healthy — `test_awc_obstacle_uid.c` keeps an assertion that
    passes under the OLD key for exactly that reason. The cost is at the tile
    seam, the guard's scope being one response: a colliding pair split across a
    parent and its child stores bare in one and `|c:`-suffixed in the other,
    the same obstruction as two rows. **That is inflation, not a shortfall, so
    the emitted/stored arithmetic is blind to it in BOTH directions.** The
    guard had counted its flagged features since it was written and thrown the
    number away, while the content-hash fallback ten lines below it has had a
    run line all along; `geojson_emit_features` prints it now, so the next
    source in this shape says so on its own run line instead of needing a hand
    probe. `test_geojson.c` pins it with a clean page as the control, because a
    line that fires on healthy sources is the noise these disclosures cannot
    afford.

  **AND THE FIX RECOVERED NO RECORDS, WHICH IS THE RIGHT ANSWER AND HAS TO BE
  SAID PLAINLY.** Re-read through the binary after the change: **68,605
  emitted / 43,033 stored** against 68,605 / 43,035 before — two rows FEWER,
  not 25,570 more. That is what the arithmetic predicted before the probe was
  sent: a 250-request budget at depth 5 bounds the refinement surplus at about
  `400 x (1+4+16+41) ~ 24,800` against a measured 25,570, so refinement
  saturates the gap and there was never a pile of lost records behind it. What
  the key buys is identity, not volume: the uid no longer depends on which tile
  a record arrived in, so the same obstruction cannot store twice across a
  seam — which is why the honest number moved DOWN. **A 37% collision is not a
  37% loss, and on a row whose duplicates are manufactured by our own paging it
  may be no loss at all** — the same lesson `gr-diavgeia-positions` teaches
  from the upstream's side, here from ours. Had the commit claimed a recovery
  it would have been inventing one; this file's rule is that a collision count
  ranks rows to look at and is never a budget of what they cost.


<!-- main hunk (diff 279a981,985) -->
**Its SLOW column has since been read — 463 unique ids, a third of them simply
healthy — and 33 of its own 472 were never about the clock either** (rc=-25,
SIGXFSZ, median 108.7 s against a ~200 s kill line). Rule 1's note on the
2026-11-12 re-read has the distribution and the two kill lines.


<!-- main hunk (diff 321a1028,1578) -->
* **AND SOME OF THAT COLUMN WAS NEVER A COLLISION: THE VERDICT COUNTED A
  DISCLOSURE AS A LOST RECORD** (2026-11-12, `tools/audit_registry_emit.py
  --self-test`). `emitted` is the run line's `records=`, which counts every
  engine notice — rule 1 made that deliberate, so a dead source reports
  `records=1` and the run line cannot hide it — while the database read
  excludes notices by design. The test was `rows < emitted`, so it fired on ANY
  row that filed a truncation or shape notice, by exactly the notice count,
  with nothing lost. Measured on the SLOW re-read: of the first nine COLLISION
  verdicts, **five had `emitted == stored`** — the engine's own distinct-uid
  count saying nothing collapsed — and were in a defect bucket for having
  disclosed something. The old note read "**0 of 5929 emitted records
  collapsed**", zero offered as its own evidence.

  This is the arithmetic the same file already corrected for
  `collector-fetch-failure` (its `_NOTICE_SQL` comment: `emitted=1` against
  `db=0` "tallied as a record lost to uid collision"), left in place for a
  HEALTHY row whose notice is doing its job — so it is the "look for the other
  copies" lesson inside ONE function. And it is the `POD` / `GATED` /
  `WINDOW_EMPTY` correction a fourth time: a source behaving exactly as
  designed does not belong in a defect bucket, and here the bucket punished the
  disclosure rule 2 asks for. The two readings stay independent, which is the
  whole reason the database is read at all; only the notice rows come out of
  the side that excludes them. **It also means the sweep's own `COLLISION=461`
  is an upper bound** — re-read a collision count before ranking off it, which
  is the bullet above with one more reason behind it.

  The fix ships with the tool's first `--self-test` (four fixtures, no binary
  and no network, run from `make unit`), because nothing could have caught
  this: the wrong answer looks exactly like the right one unless the
  arithmetic is checked, and the two real readings in it were confirmed to come
  back COLLISION against the old line.

  **AND THE WHOLE COLUMN HAS NOW BEEN CLASSIFIED, FOR NO REQUESTS AT ALL**
  (2026-11-12, `docs/collision-column-2026-11-12.tsv`). The paragraph above
  called 461 an upper bound from a sample of nine; the number behind it is in
  that file. All 461 rows, 63,208 records:

  * **42 rows had `emitted == stored`** — the engine's own distinct-uid count
    saying nothing collapsed — and were in a defect bucket purely for having
    filed a notice. **Zero records.** That is the arithmetic above, measured
    across the column instead of sampled.
  * **53 rows / 45,218 records are EXPLAINED** by readings already on record:
    `gr-diavgeia-positions` alone is 25,054 of it (two fields, 233 position
    titles repeated 25,188 times byte for byte), the Japan Search family is
    ~3,850 across 12 rows whose 2,000 records hold 1,732 distinct ids AND
    1,732 distinct whole records, and the three correctly-keyed `awc-*` sweeps
    are the quadtree refinement.
  * **12 rows / 6,845 records are FIXED_SINCE** — repaired after the sweep ran,
    so the reading is stale (UKPARL's `uin`, Catalonia's two atlases,
    copernicus, secop1, dataeuropa, the iNaturalist keyset, TX TCEQ, the JCG
    CSV, and `awc-obstacles` itself).
  * **160 rows lose 1–2 records** and belong to no named family — 209 records
    in total, where an inclusive cursor, a sort tie and an upstream duplicate
    are indistinguishable without a probe.
  * **194 rows / 10,936 records are genuinely OPEN**, and only two of them lose
    more than a thousand: `sci-exoarchive-stellarhosts` 3,015 and
    `ifrc-go-appeal-document` 1,896.

  So "461 collision rows" was really **10,936 records across 194 rows**, with
  a third of the column's apparent loss belonging to one correct source. Two
  method notes worth more than the split: six rows first classified OPEN turned
  out to be answered already in files this repo had written (`AP19_TW_TWSE_AP11`
  measured at 26,789 distinct triples of 27,528, `lat-co-dispositivos-med`
  deliberately left alone, `geo-jrc-inform-scores` validated at 46,079 distinct
  whole records) — **check the tree before calling a row open**, which is the
  same staleness this bullet's own neighbours keep correcting. And one row was
  kept OPEN as a LEAD rather than fixed: `JO30_TOKYO_CRIME_BICYCLE_2024` is the
  occurrence-register shape the JCG and Gifu CSVs were repaired for, but it
  lives in `hp30tokyo_tokyocrime.c`, which the 85-row `occurrence_rows=1` pass
  never reached — checked, that file declares the flag nowhere. Whether zero
  can be honest there is the author's measurement, so it wants a read of the
  published file and not a flag set on inference.

  **AND TWO DAYS LATER THOSE 194 OPEN ROWS CAME TO 57, FOR ONE REQUEST**
  (2026-11-14, `docs/collision-column-resolved-2026-11-14.tsv`; the 11-12 file
  stands as the reading of its day). **57 rows / 1,758 records**, so the
  column's honest remainder went 461 / 63,208 → 194 / 10,936 → **57 / 1,758**,
  and not one row's numbers changed — only what is known about them. Three
  discriminators the first classification had, and did not apply:

  * **17 rows / 6,512 records were already answered in the file that declares
    them**, the top TWO being 45% of the whole open total:
    `sci-exoarchive-stellarhosts` measured against `select *` over all 136
    columns (47,903 rows → 44,929 distinct, "real dedupe, not a projection
    artefact", and that query unusable at 157 MB / 108 s against a 25 s
    timeout) and `ifrc-go-appeal-document`'s repeats measured byte-identical.
    This bullet's own last paragraph says **check the tree before calling a row
    open**, and the classifier committed that mistake four paragraphs after
    recording it: it read the sweep TSV plus a hand-written family list and
    never opened a collector.
  * **105 rows / 2,576 records cannot have lost a differing record at all**,
    because the in-page guard content-hashes same-key records inside one
    response, so what survives it there is byte-identical and collapsing it is
    correct dedupe. Verified in the source rather than from the note:
    `paged = (next_path || page_param || path_paged)` then
    `if (!paged && !page_walk) page_max = 1` (`lib/hpengine.c:5110`), and
    `hp_collision_map` is called from ALL FOUR mode drivers — json 2621, csv
    2843, xml 3462, recjar 3712 — so the guard is not JSON-only.
  * **15 rows were a stale reading, and measuring them was not optional.**
    Every `JP25_JPPOLICE_*` / `JO28_AOMORI_*` row already carries
    `occurrence_rows = 1`, and the sweep still reported the PRE-flag loss,
    byte-identical to the 2026-09-04 audit — which reads exactly like a flag
    that does not work, i.e. an engine defect across the 85 rows carrying it.
    Measured through the binary instead of reasoned about: Gifu 1630/1630,
    Shizuoka 2938/2938, Aomori 794/794. The flag works and the sweep's binary
    predated it. **A reading that implies a defect in shared machinery is the
    one to re-take first**, and three rows across both declaring files cost
    three runs.

  **THE DISCRIMINATOR IS THE EMIT BATCH, NOT THE REQUEST, and getting that
  wrong cost the largest remaining row.** The first draft of this pass keyed the
  second bullet on "one request" and so left `chiriin-place` — 749 records, 30%
  of what was then left — in OPEN as a ten-request row. It makes ten requests
  and **one emit**: `features` is created at `chiriin_place.c:35`, all ten
  queries append to it, and the single `geojson_emit_features` is at `:84`, so
  the guard spans all ten and a differing same-key feature from any two of them
  is kept. `classifieds` is the same shape at up to 60 requests with one emit
  (`:277`). The guard's scope is the array it is handed, which is what the
  `awc-obstacles` seam finding is about from the other side — so a row's request
  count says nothing until you know how many times it emits.

  **TWO OF MY OWN READINGS IN THIS PASS WERE WRONG, both caught by re-checking
  rather than by reasoning**, and they are the same mistake this file keeps
  recording about tools:

  * **A sample that looked in the wrong place.** Checking whether an EXPLAINED
    row carries its arithmetic in its own file, the window read the 30 lines
    ABOVE `.id` — and an `hp_source` row's comment sits INSIDE the block, below
    `.id`. It reported 4 of 7 rows missing a note when the real figure was 2.
    Widening the window then said 44 of 53, which is also wrong: ~40 of those
    are covered by a FILE-LEVEL family note (Japan Search at
    `hp3b30_jplibrary.c:43` and `hp3b32_jpsearch2.c:43`, the four `awc-*`
    sweeps at `av_awc_bbox.c:56`), which a per-row window cannot see and which
    is the RIGHT place for a note governing 130 rows. **The real gap is four
    rows, every one a generated `vsrc*` row** — where no file-level family note
    exists — and all four now carry their recorded arithmetic:
    `geo-jrc-inform-scores` (46,461 rows, 46,079 distinct whole records, the
    single-request argument validated rather than assumed),
    `lat-co-dispositivos-med` (left alone: the best field is 961 of 1,000 and
    1,000 needs nine fields of which 539 rows miss one),
    `nam-chicago-towed-vehicles` (140 collisions on the documented id against
    the fallback's 78 — measured, changed, REVERTED) and
    `nam-norfolk-streetlights-and-outages-reports` (168 against 155).
  * **A note that hardcoded a ceiling onto a row that did not hit one.**
    "emitted 8,000 = 20x400, the ceiling" was written onto
    `nam-delaware-...-organization-d`, which emitted **4,299**. Three of its
    siblings really are at 8,000; this one COMPLETED. The reach is computed
    from each row's own emitted count now, because that is the difference
    between a collapse over an arbitrary slice and a collapse over the whole
    collection — and a note attached to the wrong row is worse than none.

  What is left is **57 rows, and the duration column says they are key
  questions rather than ordering ones** (128 of the original 194 ran under 10 s;
  none at 200 s+, so no walk was slow enough to reshuffle under itself). They
  split **20 whose walk COMPLETED** — the real queue, a collapse over a whole
  collection — and **37 that stopped on a page ceiling**, where the collapse is
  over an arbitrary slice. Every one is multi-request AND multi-emit, so the
  collision is at a page seam the in-page guard cannot see, and settling one
  needs the distinctness arithmetic over TWO pages that every fix on record did
  BY HAND. **That instrument still does not exist**:
  `tools/feed_collision_check.py` does exactly the right counting (items,
  distinct keys, repeated keys, byte-identical surplus) for RSS only, and
  `tools/audit_idkeys.py` holds the two hard pieces — the C row parser and the
  `hp_flat_get` last-dotted-segment mirror, whose absence made its own first
  run 30 false positives out of 35 — while saying in its header that it "does
  not answer whether the field is UNIQUE", which is the entire collision
  question.

  **AND THE THREE THINGS THAT PASS DECLINED TO DO WERE THEN DONE, AND TWO OF
  THEM WERE REAL** (2026-11-14). Each had been written off for a defensible
  reason and each reason turned out to be weaker than it read:

  * **The sweep was NOT re-run wholesale — the 57 were, and the SECOND READING
    IS ITSELF THE DISCRIMINATOR.** Re-run through the binary at a 600 s clock
    and a 2 GB write ceiling: **7 came back OK with no code change** (12.3% of
    the queue transient, the fourth time a verdict column has gone stale here),
    2 fetch-failed, 48 still collided. Then the two readings were compared row
    by row, which costs nothing and is what this file's own rule asks for — "a
    key defect gives the same number twice and a reshuffle does not":
    **25 reproduced their loss exactly and 23 MOVED** (`LOC_BOOKS_LATEST`
    32→99, `sci-pmc-open-access` 61→106, `gov-za-pmg-bills` 93→108 against
    `sci-datacite-latest` 35→2, `eco-entsog-tariffs` 104→75). A moving number
    is drift under a live head, whose remedy is a stable sort or a keyset
    cursor and NOT a key. So the honest queue is **25 rows**, headed by
    `nam-delaware-...-organization-d` at 386 over a completed walk, and the
    rest at 160 or less. **A re-read is not just a staleness check: the pair of
    readings answers a question neither reading can.**

    **AND THAT SPLIT WAS TOO CONFIDENT IN BOTH HALVES, as working the rows
    showed** (the per-row outcome is the `resolution` column of
    `docs/collision-open57-reread-2026-11-14.tsv`). The two readings are
    TWENTY DAYS apart, so a number can also move because the DATASET changed;
    "a key defect gives the same number twice" is a rule about two runs in one
    hour. Of the 23 filed as drift, six turned out to be key defects with a
    moving symptom (`NLM_DAILYMED_DRUGNAMES` keyed 300 records on 2 values,
    OONI on 2, the idfm row on 36 of 216, three Socrata rows), four ignore
    every sort spelling against a bogus control (PMG x3, ROR), four are
    declared newest-first recency rows where an insertion at the head RE-SERVES
    a record across a boundary — a duplicate, not a skip, and the sink collapses
    it correctly — and only **two were what the label said**: BGS's unordered
    offset walk (`sortby=landslide_number`, honoured, a bogus value is HTTP
    400: 69 lost → **18,700 of 18,700**) and UK flood stations, whose `_sort`
    is ignored and whose whole register is one request (`_limit=10000`:
    **5,541 of 5,541**). And of the 25 "key questions", four are the upstream's
    own byte-identical features — `nam-delaware-…-organization-d`, the row that
    headed the queue at 386, read whole over twelve pages holds 3,917 distinct
    whole features, which is what the engine stores.
  * **`JO30_TOKYO_CRIME_BICYCLE_2024` WAS A REAL DEFECT, and it was 65 rows
    rather than one.** The LEAD said it needed a read of the published file, so
    the file was read. It is the NPA-standard crime layout byte for byte — 15
    all-categorical columns, no identifier — i.e. the shape
    `hp3b25_jppolice.c` reversed its position on for Gifu and Shizuoka on
    2026-10-24, in a file that pass never reached. 28,831 data rows, 28,779
    distinct whole, and **28,683 distinct under the row's own 10-part key**:
    of the 148 that collide on it, **96 differ in a later column and the
    in-page content-hash guard already keeps them**, which is exactly why the
    sweep reports 52 and not 148 — so a sweep's collision count is a reading of
    what SURVIVED the guard, not of what the key collapses. The remaining 52
    are byte-identical and only `occurrence_rows` can keep them; the largest
    group is **three bicycles taken from one parking area in 羽村市五ノ神３丁目 on
    2024-02-24 at 09:00, all locked, victim in their 50s.** The precursor
    family was read separately rather than inferred from the sibling
    (`zencho.files/R6.csv`, 11 columns, 5,490 rows, 5,470 distinct, 20
    byte-identical — the largest being **three 痴漢 reports in 八王子市大塚 on a
    Friday at 20:00 in May 2024**, a female teenager, on the road, suspect on
    foot: three reported sexual offences stored as one). `occurrence_rows = 1`
    is on all 56 `crime-incident` and 9 `precursor-incident` rows and on NONE
    of the 17 `crime-statistics` rows, which read 認知件数 — one row per
    市区町丁 carrying COUNTS, keyed on 市区町丁 alone, where an occurrence number
    would MANUFACTURE rows. The exclusion was checked rather than asserted: the
    `crime-statistics` set and the `CHOME` set are the same 17 rows. Measured
    after: **28,831 of 28,831 and 5,490 of 5,490.** Unlike `awc-obstacles`
    this one recovers real records, because the duplicates are the publisher's
    and not our paging's.
  * **The 11 `af-dportal-trans-*` keys needed no bigger ceiling to settle —
    just the upstream, once.** They were held as "SIZE_CAPPED, so no verdict",
    which confused a reading of the ROW with a reading of the KEY: the question
    is whether a candidate is unique in a body, and one body answers it.
    Botswana at the row's own `limit=5000`: 5,000 rows, 5,000 distinct whole
    records, and **`trans_id` alone is 492** — not an identity despite the
    name, the `uin`/`noe_id` lesson a third time — with `aid` 169 (the
    activity), `aid+trans_id` 1,737, and the 8-part composite 5,000, the
    ceiling. The 9-part two rows carry adds `trans_sector_group`, worth **0**
    extra distinct, so the 8-part is the identity and the narrower of the two
    that reach it.

    **AND THAT PROBE WAS ONE PAGE, WHICH THIS FILE SAYS CAN BE TOO FEW — so the
    full walk was read too, and it moves the claim.** Through the engine,
    `af-dportal-trans-bw` reads **100,000 records over 20 pages (776 requests,
    166 MB, 397 s) and stores 99,975 — 27 collapsing, 0.027%.** So the 8-part
    is exact within a page and not quite exact across the walk, which is the
    same order as the **0.035%** this family's upstream duplicates were already
    measured at across 19 COLLISION verdicts. The key is right and the
    remainder is the upstream's; what would have been wrong is quoting the
    single-page 5,000 of 5,000 as if it settled the walk.

    **AND THE QUESTION THAT SHOULD HAVE DECIDED IT WAS NOT ASKED UNTIL AFTER
    THE CHANGE SHIPPED.** The six repaired rows previously had NO `id_keys`, so
    every uid was a content hash — and this file records four Socrata rows
    where declaring the dataset's own documented id was measured, applied and
    **REVERTED** because the hash kept more. The rule is "compare the candidate
    key against the row's CURRENT loss", and the first pass compared it against
    nothing: it measured one page and copied a sibling. `af-dportal-trans-gh`
    then read **239 of 100,000 collapsing — ten times `bw`'s rate** — which is
    exactly what a key that is worse than the hash looks like.

    Measured properly, on that row's whole walk fetched page by page (20 pages,
    100,000 rows): **distinct WHOLE records 99,915 and distinct 8-part keys
    99,915 — identical.** So the hash and the key collapse the same 85 rows,
    those 85 are the upstream's own byte-identical duplicates, and the key
    costs nothing while buying a stable identity. The six rows KEEP it, and the
    verdict is now a measurement rather than a copy.

    **The 239 against the data's 85 is the second finding, and it is not about
    the key.** All 11 rows page by `offset` with NO order parameter declared, so
    the walk is unordered and drifts: the engine's twenty pages are a different
    draw from mine, re-serving rows across boundaries that the key then
    correctly collapses as the same transaction. That is this file's own
    newest-first/unordered-walk hazard, so **part of any collision count on
    these rows is our own paging and not the upstream's data** — and the remedy
    for THAT half is a sort, which is recorded here rather than applied,
    because whether d-portal honours one is unmeasured (it does: measured
    and applied the same evening, see the correction below). The six rows that declared NOTHING now carry it; the two
    9-part rows are deliberately NOT re-keyed, because they also reach the
    ceiling and re-keying would change every stored uid for nothing. **This
    recovers no records** — all six already stored 5,000 distinct through the
    content-hash fallback — and what it buys is that a transaction the
    publisher revises updates its row instead of arriving as a second one. The
    11 `af-dportal-act-*` siblings were checked in the same pass and are
    uniformly keyed `aid`, which is right for one row per activity.

    **AND EVERY NUMBER IN THE THREE PARAGRAPHS ABOVE WAS MEASURED ON THE WRONG
    COLLECTION, BECAUSE THESE ELEVEN ROWS NEVER FILTERED BY COUNTRY**
    (2026-11-14, found the same evening). They asked
    `from=act,trans&trans_country_code=BW`, and d-portal IGNORES that
    parameter: BW, GH and an impossible `ZZ` return the same first rows, with
    and without an order. So `af-dportal-trans-bw`, `-gh`, `-ke` … each stored
    **the same global transactions under eleven country names, 100,000 a run
    apiece**, every gate green — rule 4d on a SCHEDULED row, where
    `--check-filter` never looks because the filter value is a literal and not
    an entity token. "Botswana's 5,000 rows", the 492 `trans_id`s and
    "99,915 == 99,915 on gh" are all readings of that one global slice. The
    KEY conclusion survives, because it was a statement about the record shape
    and was re-measured on the filtered set (below); the country attribution of
    everything those rows ever stored does not.

    It was caught by a control nobody planned: giving the rows an order, the
    engine read Ghana at 191,177,171 bytes and Botswana at 191,164,430 — two
    "countries" within 13 KB of each other on a 191 MB read. **This file
    already says an identical byte count across unrelated rows groups
    candidates; across rows that are supposed to DIFFER BY A FILTER it is the
    filter being ignored.** Whether the earlier unordered runs showed the same
    coincidence was not checked — an unordered walk draws different pages per
    row, which would have hidden it, and may be why it lasted. The form that filters is the join,
    `from=act,trans,country&country_code=XX`: `select=count` answers 1,057,799
    for Botswana and 3,570,722 for Ghana, and the activity form answers 0 for
    an impossible `QQ` — which is also the control showing the 11
    `af-dportal-act-*` rows and the 12 bare `country_code=` rows DO filter.

    Three things changed on the eleven, each measured: the join; an order
    (`orderby=aid,trans_day,trans_value,trans_code` — d-portal honours several
    columns: asc, desc as `col-` and the default all differ, a bogus column
    returns the default, two reads agree, offset 0 and offset 8 are disjoint
    and continuous); and `page_resume`, since a country is in the millions.
    Through the engine, two runs against one database: **99,926 then 199,882
    distinct records, every one carrying `country_code: BW`**, the position
    advancing `offset=100000` → `offset=200000`, with 74 and 44 collapsing as
    the upstream's own byte-identical rows (43 of the first 15,000 are). The
    8-part key reaches the ceiling on the filtered set for both countries read
    (14,957 of 14,957; 15,000 of 15,000).

    **A scheduled row that carries a filter VALUE is a pivot frozen at
    authoring time, and it needs the pivot's check**: ask the same URL for a
    value that cannot exist. Nothing in the tree does that for scheduled rows
    yet, and country-, state- and agency-sliced families are exactly what a
    generator emits in bulk. That sweep is the named follow-up; it is not
    claimed done. Rows already stored under the wrong country in an OLD
    database are a cleanup decision for whoever holds one.

  **AND THE MISSING INSTRUMENT EXISTS NOW: `tools/audit_distinctness.py`**
  (2026-11-14, `docs/distinctness-2026-11-14.tsv`). Every fix in this bullet's
  history did the same arithmetic by hand — Catalonia, Colombia, TWSE, TX TCEQ,
  UK Parliament, `awc-obstacles`, d-portal — so it is a tool now, built by
  IMPORTING `tools/audit_idkeys.py`'s C row parser, `hp_flatten` mirror,
  `hp_flat_get` resolver and `+`/`,` semantics rather than copying them (rule
  4c; that tool's own first run was 30 false positives of 35 for want of the
  resolver). It adds a reader for the generated `VJSON`/`VGEO` macro rows, the
  three engines' uid precedence lists copied from the engines that own them, and
  `--try-key`, which measures a CANDIDATE instead of the declared key so an
  author can compare specs without editing a live row.

  **It reports TWO comparisons, and the second is the one that gets skipped.**
  Against the CEILING — the count of distinct WHOLE records, which no key can
  beat because two byte-identical records are one record — and against WHAT THE
  ROW DOES TODAY, because a row that declares nothing is keyed on its engine's
  FALLBACK, and a declared "real" id can be worse than that — as four Socrata
  rows and `gov-co-secop2` record. It is exactly the comparison the d-portal
  pass above skipped.

  **THE FIRST RUN'S HEADLINE WAS WRONG, AND IT STOOD IN THIS FILE FOR SIX
  HOURS**: "18 rows are content-hash-at-ceiling and lose nothing by count …
  that queue's key questions were mostly not key defects at all." The tool had
  ASSUMED the no-key fallback is a hash of the whole record. It is, in one
  engine of three, and each was then read out of the code that owns it:

  * **VGEO** (`lib/geojson.c`) — a native id, else the Feature `id`, else
    `hash(geometry, properties)`. Genuinely the whole feature.
  * **VJSON** (`lib/jsonlist.c`) — the top-level `K_ID` list, else
    **`hash(title, link, date)`**, where an unmatched title is the record's
    first scalar. Three fields, not the record.
  * **hpengine** — `ID_FALLBACK` through `hp_flat_get`, else **the record's
    first scalar**.

  So an unkeyed VJSON or hp row is keyed on a DIMENSION whenever its first
  scalar is one — an entity name, a year, a status — and only the in-page guard
  keeps its records apart, which is why its loss reads as a handful at the page
  seams. What exposed it was a control: `eur-ods-idfm-actualites-locales-idfm`
  was given a stable sort and STILL collapsed 6, on a dataset holding no
  byte-identical rows, which a whole-record hash cannot do. Re-run with each
  engine's real fallback, **18 of the queue's rows flipped to
  `NO_KEY_FALLBACK_IS_DIMENSION`** — `eur-soc-cat-qa4t-5ptr` keyed 3,000
  records on ONE value, `lat-co-simit` on 6, NY lobbying on 8. Both readings
  are kept side by side in `docs/distinctness-2026-11-14.tsv` (`verdict` and
  `verdict_v1_WRONG_MODEL`). **A tool that models the engine is a claim about
  the engine; read the fallback out of the code, per engine, before trusting a
  verdict that says "nothing to do".**

  * **Seven of NINE `FAA_AMD_PENDING_*` layers keyed on the AIRPORT**
    (`FAA_ID`) while each row is one record per ITEM: 115 distinct of 2,000 for
    aprons, 55 of 2,000 for taxiways, 9 of 163 for hotspots. The sweep had
    flagged only TWO of the nine, so six came out of a family scan rather than
    the queue. **The fix was already in the file**: `FAA_AMD_PENDING_BUILDING`
    has keyed on `OBJECTID` all along — the `UKPARL_LDA_EDMS` lesson again, one
    row of nine getting it right. `OBJECTID` reaches the ceiling on all seven,
    the layer publishes that spelling (`objectIdField`, confirmed per layer),
    and the semantic alternative was MEASURED and is worse
    (`FAA_ID+DESIGNATOR` is 418 of 2,000 on aprons, 1,035 of 2,000 on taxiways
    and resolves on NO hotspot record). `FAA_AMD_PENDING_BEACON` is the control
    and is NOT re-keyed: one beacon per airport, so its `FAA_ID` is 227 of 227.
  * **`JO29A_CAM_US_HI_HONOLULU` ran TWO identity schemes at once.** Its
    four-part composite resolved on 153 of 253 records — `cameraimageurl` and
    both coordinates are absent on 100 — so part of the row keyed on the
    composite and the rest fell through to a content hash. `description` is the
    only field on all 253 and is 244 distinct, so not an identity either. Keyed
    on Socrata's `:id` with `$select=*,:id`, the repair
    `TX_TCEQ_NOTICES_OF_ENFORCEMENT` already carries: 253 of 253, and the
    ceiling RISES from 249 to 253, because the four records that were
    byte-identical differ in `:id` — four real cameras the row was collapsing.

  Measured after, through the engine: aprons **4,734 of 4,734**, taxiways
  **20,000** plus its truncation notice, Honolulu **253 of 253**.

  **THE TOOL'S OWN FIRST VERDICT WORDING WAS WRONG, AND THE DATA CAUGHT IT.**
  It called the apron row "LOSES 1,885 a run" where the registry sweep had
  measured that row losing **3**. The in-page guard content-hashes same-key
  records that DIFFER inside one page, so they are stored, and the gap between a
  dimension key and the ceiling is NOT a record loss — it is inflation at the
  page seam, exactly what `awc-obstacles` records, with a record's uid depending
  on which page it arrived in. A verdict that sends a reader after records
  already in the database is worse than no verdict, so it is `KEY_IS_DIMENSION`
  now and says where the cost really falls. **The real recovery was 3 + 6 + 4
  records a run; what these fixes buy is identity, and claiming otherwise would
  have been this file's own disclosure-inventing-its-evidence mistake.**

  Two more things the build cost, both the same shape. Its `--self-test` (21
  fixtures, no binary and no network, wired into `make unit`) passed first
  time — so each piece was BROKEN to check the fixtures discriminate, and one
  did not: **a key resolving on NO record read as `KEY_IS_IDENTITY`**, because
  every record then falls to a content hash and the count equals the ceiling.
  That is the very defect `audit_idkeys.py` exists for, reported as perfect
  health. `KEY_UNMATCHED` exists now and the fixture asserts `key_unmatched`,
  which is what the resolver actually buys. And the differing-field report named
  `attributes` for every ArcGIS row until it was flattened — a top-level
  comparison on `{attributes:{…},geometry:{…}}` can name nothing a reader could
  put in an `id_keys`. **A new check passing its own fixtures proves nothing
  until the fixtures are shown to fail.**

  **AND THE 160 TINY ROWS I HAD CLOSED AS "DO NOT PROBE" WERE THEN READ IN ONE
  PASS, AND THE REASONING THAT CLOSED THEM WAS WRONG** (2026-11-14,
  `docs/distinctness-tiny-2026-11-14.tsv`). The argument two bullets up was
  that a row losing one or two records has, at worst, one or two byte-identical
  duplicates. The loss count is a reading of what SURVIVED the in-page guard,
  so it says nothing about the key underneath: **42 of the 159 distinct rows
  have a key that is not the record's identity**, and the pass found three
  things no collision count could have ranked at all.

  * **NINETEEN ROWS READ ONE PAGE OF A COLLECTION TWO HUNDRED PAGES LONG.** The
    nine `af-dhs-data-*` rows were in the TINY class for losing 1–2 of **100**
    records. The DHS Program API declares `RecordCount: 19342` for Ghana in the
    same envelope: the rows page by `perpage` + `page`, all lower case, which
    `lib/jsonlist.c`'s `PAGERS` did not know (it had `per_page`, `perPage`,
    `page_size`, `pageSize`), and `RecordCount` was on neither declared-total
    list, so nothing could say a remainder existed. Ten VJSON siblings
    (`dhs-data-*`) read OK at 100 of 100. **1,900 records of 333,097**, every
    gate green — the `count`/`start` lesson a second time, found because the
    tool refused to call one page a measurement (`ONE_PAGE_ONLY`) rather than
    by anything counting records. Fixed in the shared table and in both total
    lists in one change; `test_jsonlist_title.c` section 9 pins both halves,
    each confirmed to fail alone — and the first draft of the pager assertion
    passed WITHOUT the entry, because a URL that carries a page number advances
    on a known total, so the fixture passes `available = -1`.
    Paging then exposed the key: no name on either engine's fallback list
    matches a DHS record, so **838 of Morocco's 4,092 collapsed the moment the
    row paged**, and on the hp rows the uid came from the merged detail
    envelope (the 2026-11-11 CKAN finding again). `DataId` is 4,092 of 4,092,
    13,057 of 13,057 and 38,088 of 38,088 over three countries read WHOLE.
    Measured after: `dhs-data-ma` 100 → **4,092**, `dhs-data-bf` 100 →
    **15,742**, both complete at `perpage=1000`; the hp rows cycle
    (`page_resume`) at `page_max = 7`, because **the detail budget is a count
    OR A CLOCK and here the clock bites first** — at ten pages a run made 788
    hops in its 120 s and stamped 212 records `_detail_pending`, which a cycle
    never revisits. Mali (21,021) and Senegal (38,088) exceed one run's 20,000
    and disclose the rest against the declared total.
  * **A TAKEN-OVER DOMAIN**, above.
  * **Nineteen keys**, each measured and then confirmed in the engine: Hub'Eau
    stations on `code_station` (6,543 of 6,543), Colombia's COVID cases on
    `id_de_caso`, two Catalan/Lombard Socrata sets, the FRA railroad reference
    (`railroadcompanycode+rrcostartdate` — a code is reused by a later company,
    and NOT `:id`, since every row was created today), TfL lift disruptions
    (`icsCode` is the STATION: 18 distinct for 27 lifts), ONS code lists
    (`links` is an object and matched nothing), a French feed whose 50 items
    share ONE guid and ONE link, Cyprus's DCAT catalogue (no key, titled
    fallback 3,527 of 4,059), and **all 29 JPCERT phishing-URL months, where
    `id_keys = "URL,date"` CHOSE the URL** — the comma-for-plus mistake this
    file calls its most repeated, in a batch nobody had re-read.

  **"TWO PAGES CAN BE TOO FEW" BIT TWICE MORE IN THE SAME PASS, once on me.**
  Lombardy's `codsif` read 2,000 of 2,000 on two pages, was applied, and the
  engine collapsed 14 of 2,942: fourteen codes each name two wells at different
  coordinates and none is in the first 2,000 rows. `codsif+coordx+coordy` is
  2,942 of 2,942 over the whole set. The rule that holds is the one this pass
  ended up following for every later row: **a key is applied only after the
  ENGINE has run the whole collection on it**, and a tool reading is what
  chooses the candidate, never what certifies it.

  **THE TOOL HAD THREE MORE SILENT SKIPS, each the shape this file keeps
  correcting in tools.** It read `HP_JSON` only and dropped every other mode
  without a word (72 of the 160 were `HP_CSV` or `HP_XML`; both are read now,
  with fixtures shown to fail — a pipe-delimited body read as comma, a
  Shift_JIS file, a repeated XML child, a prefixed key token). It required the
  WORD `HP_JSON`, and that is enum 0, so every hp row declaring no `.mode` —
  the whole generated `hp16`/`hp17` fleet, the DHS rows among them — was
  invisible. And its macro splitter did not skip comments, so the nineteen rows
  went `NOT_READABLE` the hour a note was written into their argument lists:
  the `gen_detail_hop_upgrade.py` defect, re-made in a tool written the same
  day by the same hand. An id the tool cannot open is now a ROW in its output
  (`NOT_READABLE`), never a line on stderr — 31 remain (VRSS/RSSX, where
  `lib/rss_atom.c` already documents and guards PACER's guid-is-the-docket;
  `HP_XLSX`; `VCSV`; `VJSON_PREP`), which is a count of what is unmeasured and
  not of what is clean.

  **Left alone, with the reason in the TSV rather than here**: the 21 police
  and Tokyo crime rows (occurrence registers; no identity by design), four
  Wikidata SPARQL rows (an item repeats per value of a multi-valued property —
  the fix is the query's `GROUP BY`, not a key), `IRIS_IMS_CHANNELS` (a Channel
  record does not carry its STATION, the parent element, so no key reaches the
  ceiling: that missing code is the real gap), and the 16-row FPDS family,
  unkeyed and titled by the Atom entry title (59 of 60 on one sibling) — its
  5-part `awardID` composite is 60 of 60 and resolves only on AWARD entries,
  so it was not applied on sixty records.

  **AND `:id` IS NOT ALWAYS A STABLE KEY, which the 2026-10-22 Socrata passes
  did not ask.** A row id is minted when the ROW is created, and many
  publishers refresh by replacing the dataset wholesale — every row re-created,
  every `:id` new. Keyed on `:id`, such a source re-keys its whole dataset on
  each refresh: nothing updates and the table grows without bound, with no
  error anywhere. `:created_at` is one request (`$select=:id,:created_at`):
  Honolulu's cameras were created in 2015 and `:id` is right there; WA
  contractor insurance and the FRA railroad reference were created TODAY and
  got a measured semantic composite instead. Of the tree's 155 existing `:id`
  rows read on 2026-11-14, **40 serve a sample created within two days**
  (`docs/socrata-id-created-at-2026-11-14.tsv`).

  **OBSERVED A DAY LATER, where the paragraph above could only infer it**
  (2026-11-15, `tools/socrata_id_churn.py compare`,
  `docs/socrata-id-churn-2026-11-15.tsv`). The tool hashes each row's CONTENT
  with Socrata's system fields removed, so a row that is the same record can be
  asked whether it kept its id. WA contractor insurance: **500 of 500 rows
  unchanged in content, 0 kept their `:id`**, every row now created
  2026-11-15. Honolulu, the control: 249 of 249 kept theirs. So a wholesale
  replace mints a new id for every row, and a source keyed on `:id` there
  stores its whole dataset again on each refresh.
  **The third dataset says nothing, and its label was my over-claim**: NYC
  restaurant inspections kept 500 of 500 ids because it was NOT refreshed
  between the two readings (rows still created 2026-11-13). "Replaced daily"
  had been read off one `:created_at` sample; a single creation day shows that
  a dataset was replaced, not how often. Of the existing `:id` rows, 63 sit on
  datasets replaced within thirty days and each needs a measured semantic key
  (`audit_distinctness.py --try-key`, then the engine over the whole
  collection) — the named follow-up. No key was changed on this reading.

