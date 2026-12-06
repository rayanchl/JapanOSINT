<!-- Moved verbatim from CLAUDE.md on 2026-12-06; CLAUDE.md keeps the rule's opening statement and links here. -->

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

**Its SLOW column has since been read — 463 unique ids, a third of them simply
healthy — and 33 of its own 472 were never about the clock either** (rc=-25,
SIGXFSZ, median 108.7 s against a ~200 s kill line). Rule 1's note on the
2026-11-12 re-read has the distribution and the two kill lines.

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

**Every registered source is now proof-of-life verified.** Batch 14's 1,001
unverified `csrc14_*` candidates were probed and promoted (594 PASS →
`vsrc14_*`); batch 15 added 1,029 more (`vsrc15_*`, see
`docs/verified-sources-batch15.md`). Rejects are kept as data in
`docs/rejected-sources-batch{14,15}.tsv`. No `csrc14_*` file remains.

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
merge with main, the binary's registry agreeing, both floors re-recorded):
main's 110,611 plus the 648 batch-68 removals restored and marked down under
rule 1b, less three rows that duplicated an older row once they read the same
export (`docs/removed-sources-2026-11-29-duplicate.tsv`). The same pass removed
the default response ceiling (the per-source settings paragraph has the
detail) and moved 552 more OpenDataSoft rows of 10,000 to 1,000,000 records
onto `/exports/json`, each read whole through the engine; 51 that failed, ran
past ten minutes or died were put back on paging. **The records API caps
`offset + limit` at 10,000, so a paged row on a larger dataset never reads past
its first 10,000 whatever its order: the export is the complete read.** About
100 paged rows over a million records were not tried. The 154 restored Socrata
rows carry `page_param = "%24offset"`, the spelling their URLs use.


**The registered count was 110,611** (2026-11-30, `make source-count` on the
merge of main's 110,255 with this branch's 356 batch-69 rows, the binary's
registry agreeing with 0 duplicates, 0 dropped and 0 never-runs, both floors
re-recorded from that build).

**This branch's count was 110,524** (2026-11-29, `make source-count` on the
merge of main's 110,168 with this branch's 356 batch-69 rows, the binary's
registry agreeing with 0 duplicates, 0 dropped and 0 never-runs, both floors
re-recorded from that build). Main had moved twice while this branch waited on
CI (its audit rounds and a dead real-time source cleanup), so the count is
measured on the merged tree, not added.

**This branch's count was 110,551** (2026-11-29, `make source-count` on the merge
of main's 110,195 with this branch, both floors re-recorded): 356 more
batch-69 rows — 111 feeds and
WordPress collections of Japanese prefectures and designated cities, 187 feeds
declared on non-Japanese hosts the registry already read through an API or
HTML row, and 58 WordPress collections of 18 foreign government hosts. Batch
69 is 2,012 rows in all, every one engine-measured. One lesson: **a feed a
host declares can be a second reading of what its API row already stores** —
168 discovered feeds (Lemmy instances, status pages, `cve.circl.lu` beside
`vulnerability.circl.lu`) were dropped for that, and `--discover-feeds` cannot
see it, because it compares feed URLs and not collections. List what the
registry reads on the host first. Details in the batch note.

**Main's count was 110,255** (2026-11-29, `make source-count` on the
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

**The registered count was 110,378** (2026-11-29, `make source-count`, the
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

**Browser profile for hosts that refuse every honest agent** (2026-10-21, the
repository owner's decision, reversing the earlier "never impersonate a
browser" rule FOR LISTED HOSTS ONLY): `HA_BROWSER` entries in
`core/host_agents.def` (below). `http_request()` gives a request to such a host a browser User-Agent plus
`Accept-Language` and `Sec-Fetch-*` (replacing any `User-Agent` the caller set)
and keeps the caller's `Accept` — NOAA answers an HTML `Accept` with a 202
challenge, and `www.bls.gov` needs the `Sec-Fetch-*` headers, not just the
agent. Every other host still identifies itself. Admit a host only after
bisecting it: engine agent, the agent without "collector", a bare
`JapanOSINT/1.0`, the `Mozilla/5.0 (compatible; JapanOSINT/1.0; …)` prefix —
and give the host the cheapest agent that passes. Listing `registry.faa.gov` revived `FAA_REGISTRY` (31 fields:
owner, address, Mode S) and `US_FAA_AIRCRAFT_REGISTRY`, which was asking for
`Nametxt=` (the form) where `nametxt=…&sort_option=1` returns results: 1,729
aircraft for one operator over 36 pages, keyed `N-Number+Serial Number` because
an N-number can hold a reservation row and an aircraft row. Since 2026-10-21
each hit also fetches its own N-number page (`detail_html_kv`, below), so a
record carries the full registration (37 fields for an aircraft: owner and
address, Mode S octal and hex, engine, airworthiness, certificate dates; a
reservation's own fields for a reserved number). Measured: one operator's
aircraft, 37 of 37 fields; SOUTHWEST AIRLINES, 743 pages fetched in the
120 s detail budget and 986 marked `_detail_pending` with the notice saying so. A third FAA row,
`FAA_NNUMBER_REGISTRY`, read the same page as anchors — once the 403 lifted it
stored the site's navigation links as aircraft, a confident wrong answer — and
is removed as a duplicate of `FAA_REGISTRY`. **When a fix lets a refused row
through, read what it stores**: a 403 notice is honest, a page of nav links is
not. And `sec-reliefweb-headlines` was never an agent problem: its URL 301s to
plain `http://`, where a firewall answers a zero-byte 202; the curl CLI hid it.

**One per-host User-Agent table: `core/host_agents.def`** (2026-10-21). It was
three mechanisms with three precedences — `UA_OVERRIDE` and `BROWSER_HOSTS` in
`core/httpclient.c`, and 471 per-row `.headers` User-Agents on 320 hosts
(batches 44–48), where the row's header beat `UA_OVERRIDE` and `BROWSER_HOSTS`
beat both. Now one line per host names one agent kind (`HA_NOCOLLECTOR`,
`HA_CONTACT`, `HA_RCORP`, `HA_COMPAT`, `HA_BROWSER`), and for a listed host the
table's agent goes on the wire whatever a row set; an unlisted host keeps a
row's own header, else `JO_USER_AGENT`. 403 hosts when it was built (420 on 2026-11-07 — read the file, not this number). `./bin/japanosint
--host-agents` prints it (host, kind, agent, extra headers), and
`tools/probe_hp_batch.py` reads the same file, so the probe sends what the
engine sends. Measured before the move: no other source fetches from the 320
compat hosts, so the wire did not change, and the emit sweep of all 586 rows on
listed hosts read 562 OK; the rest failed under every agent tried, including
the old one (down hosts, 403 walls, two browser-profile hosts refusing this
environment that day). The move dropped `midjourneyvideo.net`: a gambling site
on a city's lapsed domain, whose row had already been removed as a takeover,
was still in `UA_OVERRIDE`. `tests/unit/test_host_agents.c` pins the
resolution.

**SEC is the one host family that refuses us for having NO contact mailbox**
(2026-10-24, `HA_SEC` in that table). Bisected against
`www.sec.gov/files/company_tickers.json` and `data.sec.gov/api/xbrl/frames/…`:
the engine's own agent — product, version, repository URL — is **403 on both**
("undeclared automated tool"), and every agent carrying an `@` address answers
200. So it is not a token the filter dislikes (INE's "collector", HDX's
"OSINT") but the absence of an address someone answers, which SEC's
automated-access policy asks every client to declare. That agent had been in
NINE places — a `#define` in `collectors/sources/sec_edgar.c`, another in
`sec_filing_diff.c`, and a `.headers` User-Agent on each of seven rows — and
the two collectors announced **`contact@example.com`**, which passes the filter
and is not a contact route. One line per host now (the repository owner's
address, their decision of 2026-10-24), and **`$SEC_CONTACT_UA` replaces it**
for a deployment that is not this one. That variable used to be read inside
`sec_filing_diff.c`, where the per-host table would then have overruled it —
an operator knob a later change silently defeated, exactly the shape
`$JO_PAGE_MAX` was in until 2026-10-22 — so it resolves in ONE function,
`host_agent_ua()`, which the dump, the override accessor, the request builder
and `probe_hp_batch.py` all read. Measured after, all nine SEC sources store:
`SEC_EDGAR_FRAMES` 2,679, `SEC_EDGAR_CIK_DIRECTORY_PIVOT` 2,270,
`SEC_EDGAR_SEARCH` 1,260, `SEC_COMPANY_FACTS` 338, the four EDGAR listings
320/53/37/32/31, `SEC_RISK_FACTOR_DIFF` 1 — and unchanged with the variable
set. **A 403 that every honest agent draws is not always a token: ask whether
the host wants a contact address.**

**Two sessions measured SEC on the same day and agree**, which is worth more
than either reading alone. The agent kept is the one that passed all THREE
hosts (`"JapanOSINT/1.0 research (<the owner's address>)"`, main's); the second
reading adds that `OSINTsaas/1.0 (contact@example.com)` and a bare `JapanOSINT
<address>` also pass, so what the filter wants is an `@` address — and main's
`HA_CONTACT` row (200 / 403 / 200 across companyfacts, the Archives
daily-index and the efts search) shows it is enforced per PATH, not per host.
Main's pass also found six more rows announcing `contact@japanosint.local` or
`osint@example.org`, addresses nobody reads, beside the seven that carried the
real one. One entry per host covers all of them.

**And LegCo is not unreachable — its HTTPS is, from this container.** Its three
OData feeds are now `collectors/pivot/table/hp3_legco.c`, read whole with
per-feed page sizes and timeouts measured against a slow server (bills 6,884 in
69 pages a day; votes 542,997 on an `id gt` keyset at 1,000 a page; speeches
551,619 by `$skip` 500 at a time over a ~9-day cycle), and the fourth row — a
second reading of the bills feed at 25 a page — is gone. What this branch
measured is the SCHEME: `https://app.legco.gov.hk` and
`https://www.legco.gov.hk` both end in a TLS `unknown CA` alert under the
session CA bundle AND the system bundle, while `http://www.legco.gov.hk/` 307s
to that same unreachable https; the agent proxy reports
`bundleCoversEveryHost: true` and no relay failure for the host, so that is a
reading of this path rather than of LegCo. **Those URLs are on plain `http`
deliberately: "upgrading" the scheme on inference takes every LegCo row dark.**
Re-take the reading from an environment with ordinary egress before changing
them. `api.data.gov.hk` does answer over https from here, if those endpoints
ever stop.

**Control the TLS reading against a host you know works — and against the
publisher's own chain** (2026-10-25, the correction the PR #51 session relayed,
narrowed by running it). TLS in these containers terminates at the egress
gateway, which presents its own `O = Anthropic` certificate, so a
`no_local_issuer` seen in-container can be about the gateway rather than the
publisher. But it is not about the gateway for EVERY host either: measured the
same minute, `openssl s_client` (which does not use the proxy) verifies
github.com, api.gleif.org AND app.legco.gov.hk — `CN = *.legco.gov.hk`,
`Verify return code: 0 (ok)` — while `curl` through the proxy answers 200 for
gleif, 400 for github's bare root and **000 for LegCo**. So the honest
statement is the narrow one: this path mishandles THAT host, the publisher's
chain is fine, and neither the gateway nor LegCo is at fault on its own. Open
item D6 in `docs/OPEN_ITEMS_2026-10-20.md` bounds the 2026-10-21
AIA/intermediates work the same way. **Two controls, not one: a host known to
work through the proxy, and the publisher read directly.**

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
  `header1=User-Agent: Mozilla/5.0 (compatible\; JapanOSINT/1.0\; +https://github.com/rayanchl/JapanOSINT)`:
  the same identified client with the browser-compatible prefix the walls
  key on, nothing hidden. They are back in their beats (86 UK, 328 FR, 58 IT,
  8 Wikidata, 4 IGO, 7 press) with the agent their hosts were proven under —
  first as a header on each row, since 2026-10-21 as an `HA_COMPAT` line in
  `core/host_agents.def`; the four that refused twice stay out. Try that
  agent before calling a 403 dead.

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
