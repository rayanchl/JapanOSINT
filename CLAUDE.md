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
university libraries (`collectors/pivot/table/hp3b77_wfs*.c`,
`native/collectors/OSINT_SOURCES_BATCH_77_WFS_WORLD.md`, `tools/wfs_sweep.py`).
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
(`tools/wfs_sweep.py`, `docs/measured-page-bytes-batch77.tsv`). There is no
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
  files (`collectors/pivot/table/hp3b76_*.c`,
  `native/collectors/OSINT_SOURCES_BATCH_76_US_MEDICAID_DKAN.md`). 468 of 468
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
datasets modified in the last year (`collectors/pivot/table/hp3b75_*.c`,
`native/collectors/OSINT_SOURCES_BATCH_75_US_CMS_DKAN.md`,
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

**Main's count was 129,150** (2026-12-07, `make source-count` on the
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

**Main's count was 114,560** (2026-12-06, `make source-count`, both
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
each in `hptest` 68–68f (66–66f on main; renumbered in
the merge because this branch's Overpass tests already held 66): **`index_capture`** turns the edition a landing page
names into `{idx}`; **`snapshot`** makes a cycling row a mirror of one edition —
the position carries the cycle's start, and when the edition has been read
whole the source's rows not seen since then are deleted (`core/supersede.c`,
`source_ctx.supersede`, `test_supersede`), keeping any row a case, annotation,
alert, evidence or media row references; **`{qsql}`** escapes an entity for a
quoted SQL string. **A snapshot row holds one month, about 55 GB, and both
months coexist while the new one is read.** Not measured: a whole-month cycle
end to end (~902 requests over about nine runs), and what the embedding pod does
with 18 million new rows a month.


**Main's count was 114,555** (2026-12-06, `make source-count` on the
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

**Three leftovers of that pass were closed on 2026-12-05** (count unchanged):

* **A busy database no longer costs a batch.** `batch_flush()`
  (`core/intel.c`) tried `BEGIN IMMEDIATE` once and freed the batch on
  `SQLITE_BUSY`, which is where the 7 / 30 / 67 refused batches came from. The
  records are still in memory, so a busy BEGIN or COMMIT is retried with a
  growing pause (`JO_SINK_BUSY_RETRIES`, default 6; 0 is the old single
  attempt). `test_intel_busy_retry.c` has the old behaviour as its control and
  a bound on how long a held lock is waited out. Re-measured, 240 s each:
  40 workers 703 runs, 64 workers 722, **no batch lost at either** (5 retries
  at 64, all stored). WHAT held the write lock past 30 s was not identified;
  the retry makes it harmless, it does not explain it.
* **`$record` is one function, `jo_record_key()` (`lib/jocore.h`)**, read by
  hpengine and by the `VJSON_IDKEYS` shim, so the two VJSON Socrata rows carry
  it too: `eur-soc-cat-3gwy-ph5m` stores 331 of 333 and
  `lat-co-secop1-procesos` 9,745 of 10,000, each equal to the distinct-record
  count read directly the same day. A nested record and its flattened form
  give the same key (`test_record_key.c`). **The first engine reading of this
  change measured the OLD binary**: the shim did not include `jocore.h`, the
  build printed an implicit-declaration warning and did not link, and both
  rows "stored" their old numbers. Check the build's own output before
  believing a reading taken after it — this file's own rule, again.
* **Every Overpass mirror keeps a share of the budget**
  (`overpass_attempt_budget()`, 30 s reserved per mirror still behind; the
  first keeps its full 180 s). `national-parks` with default settings stored
  14 records on two of four runs; the other two, the one mirror that answers
  from this container returned a gateway error. The tiled walk is unchanged:
  it already rotates mirrors per tile.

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
  `MAX_SOURCES` (`registry.c`, now 524,288) silently dropped 2,392 rows at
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

## 1b. A source that stops working is kept and marked down

The repository owner's decision of 2026-11-29. A source we found by a real
probe, on a publisher's own endpoint, is NOT removed when it stops answering.
It stays registered and is marked down in two places:

* at run time by the machinery that already exists: the fetch-failure record
  names the cause (rule 1), `sources.status` reads offline, and after 12
  consecutive failures the scheduler quarantines the row and re-probes it once
  a week (`JO_SCHED_QUARANTINE_AFTER`, `JO_SCHED_QUARANTINE_PROBE_SEC`), so a
  source that comes back is picked up without anyone restoring it;
* in `docs/down-sources.tsv`, one line per row: the date, the last reading, the
  reason, and what would bring it back. Take the line out when the row stores
  records again.

Do not put "down" in a row's name, tags or description: those are shown to
users and go stale the day the source recovers.

Still removed, because keeping them would store wrong or duplicate data: a
second reading of something another row reads; a taken-over or injected
domain; a filter the upstream ignores (rule 4d); a row that only ever stored
navigation or placeholder content. Those go in a
`docs/removed-sources-<date>-<why>.tsv` as before.

This replaces the earlier practice ("removed rather than left registered and
failing every run"). The first rows kept under this rule are the 88 on
`dadosabertos.bndes.gov.br`, and on 2026-11-30 the 648 other batch-68 removals
that were unreachable rather than wrong came back the same way (forbidden
datastores, hosts without DNS, withdrawn resources, moved portals), each
restored from history exactly as it was validated. Left removed from that
file: 85 BigQuery-backed datastores that answer but cannot be paged stably,
and two duplicates. Older removal files have not been re-read under this rule.

## 2. Never discard data — a source that is called must be used exhaustively

**If we spend a request on a source, we use everything it gave back.** Every
record, every field, every page, and the detail endpoint behind each list hit.
Nothing is dropped at a seam between collector, sink, API and client.

A consumer that physically cannot take everything (an LLM prompt, a mobile list)
may bound its own *view* — but the full data must still be fetched, stored and
served, and the bounded view must state in-band how much it is showing out of
how much exists. Silent slicing is the violation.

If anything was left unused, it is reported as data (a
`collector-truncation-notice` record), not as a log line nobody reads.

Rule, examples of violations, and what the shared machinery guarantees:
`docs/SOURCE_EXHAUSTIVENESS.md`.

VJSON collectors page through `jsonlist_emit_paged()`, whose per-page decision
— a next link the server published, else a cursor paired with a page size the
URL declares, else a page number the URL carries when the upstream's own total
says more remains — is `jsonlist_next_page()` in `lib/jsonlist.c`. hpengine rows
declaring `page_walk=1` call that same function, so a row moved from VJSON onto
hpengine pages exactly as it did. Without that (or an explicit `next_path` /
`page_param` / `{page}`) an hp row makes ONE request.

Where the tree actually stands, as `make audit-sources` reports it:

* **strict set — 0 findings across 342 files** (2026-10-20; 308 on 2026-10-07,
  256 on 2026-09-27):
  `collectors/pivot/table/hp*_*.c` plus the generated deep-record tables
  `collectors/feed/generated/hp1[0-9]_*.c`. This is the part the Makefile
  gates on, and it is held clean. Run `make audit-sources`
  after adding a table: batch 18 introduced two `single-page` findings here (a
  paged endpoint declared without `page_param`) and they had to be fixed before
  the gate would pass again.
* **the rest of the tree — 0 findings** (1,744 files scanned, 2026-10-22; 1,678
  files on 2026-10-07; it first reached zero on 2026-08-24, from ~127 across
  ~74 files). **It had drifted to 50 findings across 27 files and nobody
  noticed**, which is the exact property this entry exists to protect — and
  TWO sessions found the same 50 on the same day, independently: 49 URLs handed
  to `pw_walk_max`, `od_walk_rows_max`, `od_ckan_walk` or `od_ods_catalog_walk`
  — walkers the scanner did not name — plus the `.url` copy of each in its
  `source_def`. See the note below. Every first-only, single-page, record-cap, loop-break,
  limit-one and dedupe-ring finding has been read and closed one of three ways:
  the discard was real and was fixed, the line carries an `exhaustive-ok`
  marker with a reason, or it was a scanner false positive and is marked as
  such. The recoveries were not small — IRS exempt-orgs went from 5,000 rows to
  278,014, ESMA from 1 to 1,377, Homebrew from 300 to 23,133, and twelve
  scheduled feeds were asking their upstream for `limit=1`.

  So "zero audit findings" is now true of the whole tree, not just the strict
  set — which makes any NEW finding a regression rather than a number in a
  backlog. Keep it that way: `make audit-sources` is cheap and takes seconds.

  **And it DID drift, for thirteen days, because the scanner stopped seeing
  what the tree had learned.** On 2026-10-20 it reported 50 findings across 27
  files, every one a false positive, in two shapes:

  * `pw_walk_max` and `od_walk_rows_max` — the explicit-page-ceiling variants
    added on **2026-10-12**, in the same pass that fixed those very portals —
    never reached `_WALKER_CALL`, whose `\bpw_walk\s*\(` cannot match
    `pw_walk_max(`. Nor did `od_ckan_walk` / `od_ods_catalog_walk`, whose
    bodies hand the caller's URL straight to the walker. 29 findings. This is
    the same shape as `gen_hp_batch.py`'s forgotten opt table: **a new piece
    reached the engine and the collectors without reaching the tool that
    checks them.** When you add a walker, add it there in the same change.
  * a `source_def`'s **`.url` is the human-facing portal**, as `source.h` says
    and as rule 3 above repeats — not the request, which a bespoke collector
    names in its own `#define`. Flagging it was a category error worth 20
    findings, several in files whose request line is handed to a walker a dozen
    lines below.

  Both are fixtures now (5 and 6 in `SELFTEST`), and the fixtures were checked
  against the OLD behaviour rather than only the new: restoring it fails
  exactly the five shapes they cover. The 50th finding was `int cap = 0` in
  `lib/htmlparse.c` — a row's GROWING allocated capacity, the opposite of a
  record cap — which now carries an `exhaustive-ok` marker on its own line.

* **A bound in a loop's own CONDITION was invisible until `loop-cap`.**
  `while (cJSON_GetArraySize(akas) < 24 && …)` is neither a `#define …MAX`
  (`record-cap`) nor a `break` (`loop-break`), so the tree read "zero" while
  the OFAC consolidated parser dropped a designated person's aliases past the
  24th, TDnet stopped at 100 disclosures a day and EDINET-x at 25 filings. The
  check exists now; all of those are fixed.

* **A SEVENTH shape the six checks cannot see: a record limit the row asks
  the UPSTREAM for.** Every one of the six looks for a bound written in C — a
  `#define`, a `break`, a loop condition, a `seen[]` ring, a first-element
  read, a single request. A limit spelled into a URL is none of them, so the
  tree read "0 findings" while `go-module-index` asked index.golang.org for a
  six-hour window with `&limit=200` and no paging, and stored **200 of the
  22,248 versions that window holds** — 22,048 Go module publications dropped
  per hourly run, at `rc=0`, `records=200`, `stored=200`. Both of rules 4 and
  4b's "the numbers look fine" traps at once. Measured 2026-10-05; that row is
  retired in favour of `GO_MODULE_INDEX`, which pages on
  `next_path=$last.Timestamp`.

  **And the worst instances of it are a PROBE's limit that shipped** (2026-10-20,
  `docs/probe-sized-pages-2026-10-20.md`). Found while measuring something else:
  `us-legistar-seattle-matters` carried `$top=2` and read **40 records over 60
  requests**. Asking how many rows share the shape found **39** — `$top=1`,
  `$top=2` (17 rows), `limit=3`, `count=3`, `per_page=5`, `size=2`, `rows=3` —
  and **every one is an `hp16_*` detail-hop row**, where a tiny limit is right
  in the authoring PROBE and was carried into the row verbatim. None of them is
  in the 2026-10-11 file, which covered only the 42 candidates whose URL is a
  complete literal, so this was unexamined rather than triaged.

  Two things generalise. **A generated row inherits its probe's assumptions**,
  and a probe is written to be cheap — the same mistake as a date frozen into a
  URL at authoring time (43 rows) and batch 36's generator keying every row on
  the record's first field. **And the right page size is set by the DETAIL
  BUDGET, not by the API's ceiling**: `hp_detail_admit()` spends 1,000 hops a
  run, so a page size raised to the maximum with `page_max` left at 20 stores
  20,000 records of which 1,000 are deepened and 19,000 are stamped
  `_detail_pending` — and never deepened again, because the budget is spent in
  page order so the same first thousand get the hops every run. Each row is set
  to page size x `page_max` ~ 1,000 instead, every record stored complete.
  Nominatim's `limit=5` on a single structured address stays (a ranked geocode:
  the limit IS the question) and so does `us-sf-311`'s `page_size=5`, whose host
  429s at page 20 even under a 1,200 ms gap.

  **42 of those candidates are now MEASURED** (2026-10-11,
  `docs/measured-url-limits-2026-10-11.tsv`): each upstream was asked the same
  question with a tenfold limit. **18 are truncating**, 5 are complete, 19 are
  unreachable from here. The first fix was the highest-leverage one:
  `od_udata_collect()` in `collectors/sources/od_shared.inc` made ONE request
  while the envelope published both `next_page` and the upstream's own `total`
  — so three national open-data catalogues stored 20 datasets each. It pages
  now, and discloses a ceiling or a `total` it did not reach:

      data.public.lu   20 -> 3,193 stored (= its declared total)
      dados.gov.pt     20 -> 20,933
      data.gov.rs      20 -> 3,527

  27,653 records from three rows that together stored 60. **All 18 are fixed as
  of 2026-10-12**, each re-measured after, and the readings are in that file.
  Eleven rows went through `lib/pagewalk.c` rather than growing a loop of their
  own, so the continuation rules, the repeat-page guards and the disclosure
  stay in one place. Ten are now COMPLETE (`stored == emitted`, no notice):
  EONET 50 → 7,208, EMSC moment tensors 50 → 48,729, IFRC GO 50 → 6,088,
  OpenAerialMap 50 → 21,437, the PeerTube index 100 → 1,785, Argentina's series
  100 → 271, ECCC hydrometric 500 → 3,366, and Statistics Netherlands' CPI
  table 20 → 159,120, which is exactly its own `$count`.
  Five are bounded and DISCLOSED,
  because their corpus is larger than anything wants: Spaceflight News 2,000 of
  36,457, ECCC SWOB 10,000 of 18,950, and the STAC catalogues.

  **`pw_walk_max()`** is the new piece: an explicit page ceiling for a source
  whose total the UPSTREAM itself publishes. The 20-page default is a brake on
  an unknown upstream and raising it globally would lift that brake for all
  2,727 of them; `JO_PAGE_MAX` still overrides in both directions, and the
  notice now names which ceiling bit.

  **Two of the 15 were not truncation bugs at all, and no record count could
  have shown it.** `dea-stac`'s default order is OLDEST FIRST, so `?limit=20`
  stored the twenty oldest Sentinel-2 scenes over Africa — acquired 2015-10-22
  — and re-stored those same twenty every six hours while 6,594,309 items
  accumulated behind them: 20 of 20 emitted, 20 of 20 stored, every gate green.
  All four STAC rows and both ECCC OGC rows now ask for newest-first
  (`sortby=-datetime`, `sortby=-DATETIME`, `sortby=-date_tm-value` — the SWOB
  key keeps its `-value` suffix or it is a 400). **When a row carries a limit,
  ask what the upstream's DEFAULT ORDER is before deciding the limit is the
  problem** — a bound over the newest records is a window, a bound over an
  arbitrary slice is a lie about what the source holds. And
  `od_stats_nl_cbs` read `/ODataApi/`, which answers `$skip` with HTTP 500 and
  the remedy in its own body: skip exists only on **`/ODataFeed/`**, which
  additionally needs `$format=json` or the 200 is Atom XML. Every CBS row that
  needs to page needs that path.

  **AND THE SAME SHAPE WAS STILL IN THE TREE FIVE MONTHS LATER, FOUND FROM A
  COLLISION COUNT** (2026-10-25). `geo-copernicus-odata-s2` declared no
  `$orderby`, and an OData archive's unordered default is near INSERTION order
  — so its twenty pages were an arbitrary slice of 2015 products, re-stored
  every hour while 40 million accumulated behind them. The only symptom was
  2,000 emitted / 1,703 stored, and that is the harmless half: an unordered
  walk that serves one record twice skips another, and **the skip leaves no
  trace**. So a collision count is worth reading as a question about ORDER, not
  only about identity.
  Three things the fix measured, one request each. The endpoint VALIDATES its
  query string (`frobnicate=7` is HTTP 400), which is what makes an accepted
  `$orderby` evidence rather than a guess — batch 55's control, in the
  direction that licenses trusting a parameter. `$top` is honoured to 1,000 and
  422s at 2,000, and `@odata.nextLink` had been paging the row all along, so
  the defect was never the paging. And ASCENDING is the half that matters:
  Sentinel-2 publishes 1,915 products an hour, new products land at the TAIL of
  an ascending walk where the walk has not been yet, and a three-page read of a
  two-hour window came back **2,737 distinct of 2,737**. Descending would have
  kept the drift. The window is `{ago:25200}` — seven hours, not the row's
  declared one — because **a row's declared interval is not the cadence that
  runs**: the system-wide policy above it defaults to six, so a window sized on
  3600 drops five hours of publications on an unmodified install. With
  `$count=true` the window states its own total, so an overflow discloses
  itself instead of looking like a quiet hour. Measured: 8,620 emitted, 8,620
  stored, 9 requests, no notices, records dated yesterday and today instead of
  2015.

  Two more generalisable findings from the pass:

  * **A dedupe keyed on a different field from the row's `remote_key` is a
    silent 4b failure.** `gc-swob-observations` deduped on `tc_id-value` while
    keying rows on `tc_id-value` OR `stn_nam-value`, so every station without a
    tc_id passed the dedupe and collapsed at the sink — 25 of 384, measured.
    Dedupe on the identity, not on a field near it.
  * **`lib/seenset.c` already exists**; do not hand-roll a second one. It grows,
    which is the property a fixed ring lacks, and it replaced an O(n²)
    scan-the-whole-array dedupe that was tolerable at 500 records and is not at
    10,000.

  And a bound can be honest and still be a bug: `html_table_parse` allocated
  `width + 1000` cells for EVERY row, so the 1,000,000-row `htmlparsetest`
  fixture asked for **16 GB** and `make` printed `*** Killed` — which reads
  like a flaky runner, not an allocation bug (see the "that job is just flaky"
  note below). Rows grow towards the bound as their cells arrive; peak RSS is
  now 350 MB.

  **Then the SHARED HELPERS, which are where the leverage is** (2026-10-12).
  Three of them took one page while the caller's URL hard-coded a tiny size,
  and because they are shared the same discard was multiplied by every portal
  behind them. Each is now one `pw_walk` call, and the callers' URLs carry the
  offset the engine advances (`od_shared.inc` — the engine never invents a
  parameter, so a caller that forgets `start=0`/`offset=0` gets one page AND a
  notice rather than a silent single read):

  * `od_ckan_collect()` — **11 CKAN portals**, every one asking
    `rows=20&sort=id asc`, so each stored the first twenty datasets by id
    forever while `result.count` sat in the same envelope. Measured and
    re-measured live: Zurich 20 → 942, energydata.info → 1,191, London → 1,306,
    South Australia → 1,929, Berlin → 2,627, Western Australia → 2,917,
    Ontario → 2,964, NSW → 17,192, Queensland → 188,880 emitted / 188,879
    stored, its own `result.count` exactly, across 945 pages. (München 503s and
    open.africa 403s behind bot walls, at `rows=20` as much as at 200 — checked,
    not assumed.)
  * `od_ods_catalog_collect()` — **7 OpenDataSoft catalogues** at
    `limit=20&order_by=dataset_id`. ODS caps `limit` at 100, so the default
    ceiling covers all seven: Vancouver 20 → 200, Brussels → 207, Namur → 295,
    Basel-Stadt → 364, Thurgau → 458, Rennes → 672, Toulouse → 845. Every one
    equals its own `total_count` exactly.
  * `canada-hydrometric-realtime` — the OBSERVATION-level twin of
    `gc-hydrometric` on the same collection, `limit=500` of 19,108,759 with no
    window at all. A one-hour window, paged: 500 → 7,821. The two are a
    deliberate pair (newest-per-station for the map, every observation for the
    series) and must be fixed together.

  **A declared page size is not evidence the server honours it.** `pw_walk`'s
  same-body guard — stop when the next page comes back byte for byte — used to
  run on the INFERRED-size walk only, on the reasoning that a URL stating its
  own size documents an author who knew the paging contract. The London
  Datastore disproves it: `?rows=200&start=0` declares both, and that server
  honours neither, answering every request with its whole 1,306-dataset
  catalogue. 1,306 ≥ 200 reads as a full page, so the walk would have advanced
  `start` to the ceiling, re-emitted the same records every time, and published
  the multiple in the notice **as fact** — the disclosure becoming the
  fabrication. The guard runs on every walk now; it can only ever stop a walk
  early, because two pages of genuinely different records cannot be
  byte-identical. `pagewalk_test.c` pins the shape, and its fixtures now stamp
  a page serial so a multi-page test models a server that actually pages (they
  were arrays of empty objects, hence byte-identical, hence silently testing
  the broken case).

  **An offset or page walk with no STABLE SORT silently skips records, and the
  only visible symptom is a collision.** Measured twice on 2026-10-12.
  OpenAerialMap reported 21,437 emitted / 21,291 stored, and 10 contiguous
  pages of 100 really do hold 6 repeated `_id`s — so the first reading of this
  was "the upstream's own duplicates, nothing to fix". That was a true
  observation and the wrong diagnosis: an index that reorders between requests
  serves one record twice and another NOT AT ALL, and the skip leaves no trace.
  `order_by=_id&sort=asc` takes the duplicates to 0 per 1,000 and the run to
  21,437 / 21,437. Velib was the same: 1,519 / 1,508, and a
  `where=stationcode="13022"` query proved the dataset holds exactly ONE record
  for the code that had supposedly appeared twice. **A collision that is really
  a skip is the worst shape in this file** — the visible half is harmless and
  the invisible half is lost data. So: whenever a row pages by `offset` or
  `page` against a live dataset, give it `order_by` on the row's own id, and
  treat a small collision count on such a walk as a skip until measured
  otherwise. The four ODS records rows and OpenAerialMap carry it now; the CKAN
  rows already had `sort=id asc` and the ODS catalogues `order_by=dataset_id`.

  **And a walk's FIRST page can sit on a different ordering from the rest, for
  the plainest reason there is: it did not ask.** A row declaring
  `page_param`/`page_size` makes request 1 with the URL AS WRITTEN and only
  then starts advancing the parameter — so if the URL does not bind it, page 1
  is "whatever you serve by default" while pages 2..N are offsets into
  something else. Measured 2026-10-22 on the four Lechner Hungary INSPIRE
  layers: GetFeature WITHOUT `startIndex` is not the same page as
  `startIndex=0`, and `HU_INSPIRE_CADASTRAL_PARCELS` served
  `CP.CadastralParcels.107` on BOTH page 1 and page 2 — the same feature on
  every one of four readings — reporting 1,774 emitted / 1,773 stored. One
  parcel of Hungary's cadastre served twice and one never served at all, every
  run, with a one-record collision as the only symptom. The full 18-page walk
  by hand: as shipped 1,773 distinct, with an explicit `startIndex=0` 1,774,
  with a declared `sortBy` and no `startIndex=0` 1,774. **Bind the offset in
  the row's own URL and declare the sort.**

  **AND WHERE THE UPSTREAM PUBLISHES A KEYSET CURSOR, THE ANSWER IS NOT A
  SORT AT ALL** (2026-10-25, `collectors/pivot/table/hp3_inat.c`). The three
  iNaturalist rows read COLLISION in the sweep — 375 of 4,000, 200 of 4,000,
  116 of 2,000 — and the cause was the drift this file names: page 1 read twice
  a second apart is byte-identical, and **page 1 against page 2 overlaps by 10
  of 200**, because that API takes on the order of 4,000 observations an hour
  and a descending order over a live head moves under the walk. No ordering
  fixes that: ascending would read the 2008 observations for ever, and
  descending is the point of the rows.

  iNaturalist publishes `id_below` for exactly this, and it measures clean: 200
  ids strictly descending, then `id_below` of that page's last id returning 200
  more whose maximum is one below it, **overlap 0** — with the control
  `frobnicate=7` returning the identical set, so the cursor is doing the work
  rather than any added parameter moving the answer. The rows read down it now:
  4,000 / 4,000, 4,000 / 4,000 and 2,000 / 2,000, with every record carrying
  its coordinates (`latlon_key = "location"`, 4,000 of 4,000 with a latitude).

  **`page_resume` is deliberately NOT used there**, and the reason generalises:
  a resumed keyset would march backwards through 385,217,394 observations and
  never return to the head, which is what the cycling rules already exclude for
  a row whose purpose is recency. Each run starts at the head again and walks
  twenty pages down from it. The remainder is disclosed from the envelope's own
  `total_results`.

  Three things it cost, each worth knowing:

  * **`next_path` accepted a STRING only, so a numeric cursor was invisible** —
    and an auto-increment row id is the commonest keyset cursor there is. The
    row declared `next_path = "results.$last.id"` and made ONE request, storing
    200 of a declared 385 million. This is the blindness `hptest`'s `T_NUM_ID`
    already pins for identifier FIELDS ("cJSON_IsString alone was blind to
    every one of them"), in the paging path, found the same way: by watching a
    walk that should have paged make one request. A number is accepted now
    **only with a `next_tmpl`**, because without one the value is used AS the
    next URL and a bare number is not one; an integral value prints as an
    integer, never `4.1e+08`. `hptest` 56–56d, including that control.
  * **A `.url` built from a `#define` reads to `lint_sources.py` as the bare
    host and path**, so three rows whose queries differ only by a filter looked
    like one duplicate of a bespoke collector on the same endpoint
    (`dup-endpoint`, 1 above baseline). Inlining the URLs fixed it. The lint is
    right to normalise, and a row's endpoint is worth spelling out where a
    human will read it anyway.
  * **A move must not quietly change a row's cost.** Raising the research-grade
    row to 200 a page doubled it to 205 MB and 143 s a run against an hourly
    cadence; it keeps the 100 it had, measured at 101 MB. Fixing the drift was
    the job, not re-sizing the row.

  **A sort parameter can be IGNORED, which is rule 4d wearing different
  clothes.** Two of the eleven NADA microdata catalogues — DataFirst South
  Africa and Armenia — return identical first rows for `sort_order=asc`, for
  `desc` and for a different `sort_by` entirely. Those rows had been declaring
  an ordering the server does not give for as long as they existed. Ask twice
  with opposite directions before believing a sort, and drop the parameters
  where it is ignored rather than leaving the row claiming it.

  **Asking twice is not enough where the ANSWER ITSELF drifts: send a control.**
  The Austrian Parliament's filter API (batch 55, 2026-10-23) made 14 of 26 sort
  spellings look like they worked — and `frobnicate=7` reordered the first page
  identically, because that endpoint ignores its query string entirely and its
  index has no stable ordering. A parameter no implementation could honour is
  one request, and it is the only thing that separates "this sort works" from
  "this answer moves".

  **AND A PARAMETER THAT VALIDATES IS NOT A PARAMETER THAT WORKS** (2026-10-24,
  `gov-dataeuropa-search`). An hour after using "a bad spelling answers 400, so
  this endpoint checks its query string" as the evidence that UK Parliament's
  `_sort` is real — where it held — data.europa.eu's search showed the other
  half. Its GET ignores `sort` outright; its POST form **type-checks the key and
  then discards the value**: `{"sort":"id"}` answers a 400 naming the schema
  ("input don't match type ARRAY"), which reads like proof the parameter is
  live, and `{"sort":["id+asc"]}`, `["id+desc"]` and the control
  `["frobnicate+asc"]` then all return the identical first three records. A 400
  tells you a SHAPE was rejected; only an unknown field inside a well-typed
  value tells you the ordering is honoured.

  **The cost of not asking is a record count that measures the drift, not the
  source.** That row paged on the portal's own 0-based `page`, verified in
  September as "page=0 and page=1 are 100 distinct ids" — one lucky draw. Page 0
  IS stable across two reads; **page 1 is not**. So the walk's length came to
  depend on whether a reshuffled page happened to come back byte-identical and
  trip the repeat guard, and three CONSECUTIVE runs of the unchanged row
  emitted **500, 200 and 100 records, storing 103, 102 and 101** — same binary,
  same URL, same minute. It reads one stable page now (`pw_walk_max(…, 1)`,
  100 of 100 stored, one request, two runs identical) and discloses the rest.

  Closing it found three things in shared code, each the "other copies" lesson:

  * **VJSON could not disclose a declared remainder at all.**
    `jsonlist_emit_paged`'s notice fires on OUR ceiling or a full last page with
    no cursor — and the commonest other ending, the repeat-page guard, `break`s
    out before either is set. So a row whose upstream said it held 9,079 and
    which read 100 said NOTHING. That is the same gap hpengine closed on
    2026-10-20, in the other engine. There is a third trigger now
    (`available > fetched`), with `more_pages_pending: false` because the walk
    held no next page, and `records_available_basis` beside it. **Measured
    quiet**: of 14 healthy rows sampled from the registry sweep, 13 file no
    notice and the 14th was already filing one for a page-3 HTTP 500.
  * **`lib/pagewalk.c` keeps a THIRD declared-total list** beside jsonlist's and
    hpengine's XML one, and it reached neither `result.count` (CKAN's and
    data.europa's envelope) nor `result.totalResults` (the Linked Data API's) —
    so its notice read `records_available: null` with the number in the body.
    Both spellings were added to both lists in one change.
  * **A remedy must not name a knob that cannot move**, which this file already
    says and pagewalk still did: "give this source an offset/page parameter" is
    wrong for a row that declares a one-page ceiling ON PURPOSE. A
    `page_max_declared == 1` walk now says so and points at the row's comment.

  **A CEILING CAN BE THE UPSTREAM'S, SERVED AS AN EMPTY SUCCESS — and then
  "raise page_max" is the wrong advice for 130 rows** (2026-10-24, Japan
  Search's `jps-cross` item API; the family note is in
  `collectors/pivot/table/hp3b30_jplibrary.c`). The sweep read 39 of those rows
  COLLISION, about a fifth of each row's 2,000 records, and neither half of the
  cause is a property of any row:

  * **`from + size <= 2000` is a hard bound.** `from=1999&size=1` answers
    normally; `from=2000&size=1`, `from=1995&size=10` and `from=1900&size=200`
    each answer HTTP **200 with `hit: 0` and an empty list**. So every row's
    `page_max = 4` at `size = 500` is the API's ceiling and not ours, and the
    engine CANNOT tell the difference — it stops before asking for the page
    that would have refused. hpengine's remedy no longer asserts the knob
    works: it says to request one record past the ceiling and read an empty
    success as the upstream's own window, with slicing the QUERY as the route
    to the rest.
  * **The index reorders between requests and no sort pins it.** Two readings
    of the same four pages disagreed — in one, `from=0` and `from=500` were
    disjoint; in another they shared **266 of 500**. Six sort spellings
    (`sort=id`, `-id`, `common.title`, `-common.lastUpdatedDate`, `sortBy=id`,
    `order=id`) each returned exactly what the controls `sort=frobnicate` and
    `frobnicate=7` returned. The 2,000 records hold 1,732 distinct ids and
    **1,732 distinct whole records**, so the surplus is byte-identical and
    nothing distinguishable is lost at the sink — but a record the shuffle kept
    out of all four pages was never fetched.

  So the rows are a 2,000-record sample of a larger collection, redrawn each
  run, and **`hit` had to be added to the declared-total lists** before any of
  them could say so: it is the whole match set in that API (5,409 beside a
  500-record page), singular, so it does not share bare `count`'s ambiguity. A
  row that read 2,000 of 5,409 in silence now files "2,000 of 5,409 — upstream
  declared this total" every run. **Do not re-key these rows**: `id` is the
  item id and is already right.

  **And DCAT titles are language maps, which `pick()` was built to skip.**
  `title: {"en": …, "fr": …}` is an object, so the title picker skipped it, and
  `description` is the same shape, so nothing further down the list resolved
  either: 100 of 100 records a day stored as "procurement &lt;slug&gt;", with the
  engine's own shape notice saying so and nobody reading it.
  `lang_map_pick()` reads one such object — `en`, else the first member — and
  the discriminator is deliberately narrow, because `pick()`'s whole reason for
  skipping objects is that `{"lat":…,"lon":…}` must not become a title: at
  least two members, every value a non-empty STRING, every key a bare language
  subtag (two or three lower-case letters, optional region), and `id` excluded
  by name because it is two letters. `tests/unit/test_jsonlist_title.c` pins all
  of that plus the additive guarantee, and the 14-row sample re-run after the
  change is identical row for row.

  **And read the body on a 200 before trusting it: `sortBy=id` is a BACKEND
  400** on inspire.lechnerkozpont.hu, reported inside an HTTP **200** as a PHP
  warning page naming `localhost:8085`. That host is a proxy in front of a
  local GeoServer, so every upstream error arrives as a successful fetch of an
  error page — the Archive-It shape in a new place. The feature id is not a
  sortable attribute there; the sort key has to be measured per layer, with its
  own uniqueness (`kod,area,perimeter` is 5,000 distinct triples over 5,000
  consecutive land-cover features, where `kod` alone is 20 values).

  **Two large portals got a hostgate gap rather than a lower ceiling — and the
  first gap was wrong.** `data.qld.gov.au` is a complete read of ~945 pages and
  `data.nsw.gov.au` ~86. At 250 ms the QLD walk got 76 pages in 47 s and page
  77 answered **HTTP 429**; `lib/pagewalk.c` stopped and filed a notice naming
  the status and pointing at `core/hostgate.c`, which is the only reason the
  pacing was identified as the problem rather than the ceiling. The budget is
  not a per-second rate — twelve requests at 250 ms all answered 200 — so at
  **1,500 ms** the complete read finishes in 72 minutes with no 429 and no
  notice: 188,880 emitted / 188,879 stored, its own `result.count` exactly.
  A public portal is the reason to pace, not the reason to truncate; and a gap
  is a measurement, not a guess you leave in.

  **Six more individual rows, then the rest TRIAGED** (2026-10-12). WHO GHO
  100 → 14,112 (`@odata.count`), openFDA enforcement 100 → 18,002
  (`meta.results.total`), the ArcGIS layer 100 → 900 (`returnCountOnly`), BC
  mineral tenure 500 → 42,234 (`numberMatched`), FediDB 40 → 4,320 (a
  `links.next` cursor nobody followed), and the two EMSC FDSN rows and IODA.
  Two of them had the capability named **in their own header and unused** —
  openFDA's note said `total` "supports skip/limit paging" two lines after "the
  URL is used EXACTLY as verified", and the ArcGIS row emitted
  `exceededTransferLimit` into its properties "so truncation is visible". **A
  capability a comment claims is not a capability anything uses.**

  BC's WFS is the same unstable-order hazard from the other side: it **refuses**
  `startIndex` without `sortBy` ("Cannot do natural order without a primary
  key"). A hard 400 is the better failure — it cannot be mistaken for success.

  And **an honest empty must not read as a dead source.** Windowing the EMSC
  rows surfaced it: FDSN answers an empty result set with HTTP **204 and no
  body**, so `feed_get_json` returns NULL where rule 1's honest empty belongs,
  and `fdsn_quakes` reported `rc=-1`. The Iceland AOI held zero events for the
  last day, so the narrow window would have marked a working source dead every
  quiet day. Check what an upstream does with an EMPTY result before narrowing
  a window.

  The remaining 89 candidates are triaged **with their reasons** in
  `docs/measured-url-limits-2026-10-11.tsv` — ranked/keyed searches where the
  limit is the question, recency windows whose count is generous against a
  measured interval, rows already paged on a stride, and one
  (`trickest_cve`) recorded as **unmeasurable from here** rather than fixed on
  inference. Do not re-litigate them; read the file.

  `tools/audit_url_limits.py` finds the shape, and is deliberately NOT in
  `make audit-sources`: **a URL limit is not automatically a discard and the
  script cannot tell.** A relevance-ranked search pivot asking for the top 15
  has no complete answer to truncate — that limit IS the question. A scheduled
  read of a collection that has an end stores `limit` of however many exist,
  forever, and that is the violation. They are identical in C. The narrow scope
  reported **103 sites across 78 files** when it was written; after this pass it
  reports 89, and every one of those 89 is either a shape the lint cannot see
  through (a row that now pages via `pw_walk`, whose `.url` and page-ceiling
  lines carry `exhaustive-ok` markers) or a triaged non-discard recorded in
  `docs/measured-url-limits-2026-10-11.tsv`. It still is not gated, for the
  reason above: the script cannot tell a question from a bound, so a number
  from it is the START of the work and never the result.

Deliberate exceptions carry an inline `/* exhaustive-ok: <reason> */` marker
(`grep -rn exhaustive-ok`). The marker must sit **on the flagged line itself** —
the scanner matches per line, so a marker in the comment block above the line it
explains is silently ignored and the finding stays. That is easy to get wrong,
because the explanation naturally wants to be a paragraph: put the paragraph
above and a one-line `/* exhaustive-ok: … */` on the line.

Two amendments from the deep-record batch:

* **The gated set is now two globs**, `collectors/pivot/table/hp*_*.c` plus the
  generated deep-record tables `collectors/feed/generated/hp1[0-9]_*.c` — 342
  files as of 2026-10-20 (290 on 2026-10-05, 262 when this was written),
  0 findings. `--strict` had to be made repeatable to say that honestly:
  it took a single glob, so passing two kept only the LAST one and the gate
  printed "0 findings" for a set it had never opened.
* **`loop-cap` is a sixth check, and it was not redundant.** A bound written in
  a loop's own CONDITION is neither a `#define …MAX` (`record-cap`) nor a
  `break` (`loop-break`), so nothing could see it. Added after the tree reached
  zero, it immediately found four live caps — all in the OFAC sanctions
  collectors: aliases and sanctions programs capped at 24, addresses at 12, and
  SDN "features" (date and place of birth, nationality, passport and
  national-ID numbers, crypto addresses) at 40. On a sanctions list those are
  the fields screening matches on, so each dropped entry is a false negative on
  a designated person, produced in silence. All four are gone.

  Its own first regex missed the very line it was written for: `\b` before the
  counter list cannot match `cJSON_GetArraySize`, because the underscore is a
  word character. Zero findings from a new check deserves one suspicious look.

* **And it still missed ten (audit of 2026-10-02).** `loop-cap` required a
  trailing `&&` and could not reach a `for` condition; `loop-break` wanted
  `n >=` and missed `if (n++ >= N) break`; `single-page` excused a row by its
  NEIGHBOUR's paging within ±16 lines. Ten live caps passed as "0 findings" —
  OpenCitations stored 50 of 72,181, bike-share GBFS 1,000 of 17,273, J-STAGE
  text search 10 of 9,309. The checks now cover those shapes, scope context to
  the row's own `{ .id = … }` block, and the script runs its own fixtures first
  and exits 2 if any check stops seeing its case.

**Detail hops: 359 rows, and what a generator that rewrites this tree must not
do.** `collectors/gen_detail_hop_upgrade.py` moves a row that has a PROVEN
per-record detail endpoint off VJSON onto hpengine, so the record behind each
list hit is fetched. It reads the `.c` files, never the manifest, for the reason
the batch-tooling section gives: the C is the maintained copy.

It cost 73 sources to learn three things, all the same mistake wearing different
hats — the script could not see something, and deleted it anyway:

* `^(V[A-Z]+)\(` cannot match an underscore, so `VJSON_KEYED`, `VJSON_IDKEYS`,
  `VJSON_PREP` and friends were invisible — and the "no registrations left,
  delete the file" step could not see them either, so files were removed with
  those rows still inside. 20 sources.
* It writes one table per (batch, collector) group of the CURRENT run, so
  running it twice with different row sets rewrote a group's file with only the
  second run's rows. 53 sources. **Regenerate from a clean checkout of the
  directory in ONE run**, never incrementally.
* Its argument splitter did not skip comments, and this tree comments INSIDE
  argument lists; 86 rows parsed as 15 arguments instead of 12 and were passed
  over. That one failed safe, but it failed.

So it now asserts that no id registered in the directory before the run — from
the vsrc macros AND from any hp table already there — is missing after it, and
exits non-zero naming them. The only reason any of this was caught is an id-set
diff against the base branch; `--list-ids | sort | comm` costs seconds and is
the check that actually works.

`VJSON_KEYED`'s IDFIELD and `VJSON_IDKEYS`'s IDKEYS carry over verbatim into
`.id_keys` — `_vjson_idkeys.inc` promises the same `+` composes semantics, and
`hptest` now pins it, because rule 4b's failure is silent. The 45 rows that
moved on that promise are in `docs/detail-hops-need-emit-check.tsv`, and they
were **MEASURED on 2026-10-06**: the promise held. The five 8-part composites
(`af-dportal-trans-*`) store 90,785–96,154 rows each — had `+` been read as
`,`, keying on `aid`, each would have collapsed to its few thousand distinct
activities. Across all 19 COLLISION verdicts the loss is 218,769 emitted
against 218,692 stored, 0.035%, which is the upstreams' own duplicates.

What the pass found instead is what reasoning about `id_keys` could never have
found: **nine rows that fetch nothing at all** — eight `il-knesset-*` whose
OData service 303s to an HTML maintenance page, and `us-courtlistener-*`
answering 429 — and one real defect that was not identity either.
`us-sf-311-open311-requests` lost 5 of 20 because SF's Open311 server
rate-limited both the page walk and the per-record detail hop; pacing
`mobile311.sfgov.org` at 1200 ms in `core/hostgate.c` took it from 20 records
across 5 pages to 90 across 19. **A collision verdict is a question, not a
diagnosis** — measure the upstream before touching a key.

**A SECOND HOP IS A CLAIM, AND SIXTEEN OF THEM WERE FALSE** (2026-10-25,
`docs/detail-self-hops-2026-10-25.tsv`). The open item on
`us-sf-311-open311-requests` was "measure a hostgate gap for the detail hops",
because the row's own notice reported them refused — and the prior question is
what the hop BRINGS BACK. Open311 GeoReport v2 defines ONE representation of a
service request, so `/requests/<id>.json` is its single-resource form and not a
deeper record: asked of four SF cases chosen to differ (open and closed, with
and without `media_url`, with and without `status_notes`), the list and detail
representations are the same 13 keys with identical values every time, and the
other Open311 server in the tree answers the same way on 12 keys. **A gap was
about to be measured to pace a hop that had nothing to fetch.**

**The cost is set by the per-host GAP, because the budget is TIME.**
`hp_detail_admit()` spends 1,000 hops OR 120 s, so at this host's 1,200 ms gate
120 s buys about 48 hops: 48 of 1,074 records were deepened, always the first 48
in page order because the budget is spent in that order, and the other 1,026
carried `_detail_pending` — a disclosure that there was more behind the record
when there was not. 48 of the run's 59 requests. The row is 4 requests now, and
the 1,200 ms gap STAYS because it was measured for the page walk.

**Then the other copies, and the scan cost nothing.** A hop that re-reads its
own url is visible without asking any server, so the question went to all 627
rows declaring a `detail_url`: **16 have a detail_url that IS their url.**
`make lint-sources` fails the shape now (`detail-self-hop`, with a
`detail-self-hop-ok: <reason>` marker for a row that means it, as
`page-offset-ok` has). Four things about it generalise:

* **"Your detail_url is your own endpoint" is NECESSARY for a worthless hop
  and not SUFFICIENT**, so each of the nine outside the Open311 family was
  measured, one request. Three verdicts: **SELF** (every record's
  `detail_key` equals the id already in the url — `us-ma-ocpf-report-list`
  asked for THIS LIST fifty times a run), **NO-KEY** (the key resolves on no
  record, which is not a free no-op: `hp_deepen()` spends the budget first and
  then stamps `_detail_error: list record carries no detail key`, so three
  rows disclosed a failed detail fetch 7, 9 and 53 times a run for a detail
  that does not exist), and **WRONG NAMESPACE**.
* **"It reaches another id" is not "it reaches another record."**
  `openalex-institution-detail` first measured as REACHES — 25 distinct key
  values, none the url's own — which reads like a legitimate hop. The 25
  records are the institution's `topics`, so `id` is a TOPIC id and the hop
  asked the INSTITUTIONS endpoint for it: `institutions/T10009` is HTTP 404.
  25 requests, 25 404s, 25 `_detail_error` stamps a run. The id has to belong
  to the endpoint's namespace, and only a request says whether it does.
* **The check's first predicate was OVER-BROAD and the tree said so at once:
  110 findings**, the first ones read being CKAN `package_search` beside
  `package_show?id={v}` — a correct hop in a defect bucket, which is the one
  thing this file's verdicts must not do (`POD`, `GATED`, `WINDOW_EMPTY`
  again). On a query URL the last `/`-segment is `package_search?rows=100`,
  whose `100` passed a "contains four digits" test for an identifier.
  Narrowed to identical query strings, the difference in the last PATH
  segment, and that segment digit-DENSE. Ten fixtures run before the check on
  every lint run, and **the over-broad version was re-applied to them: it gets
  3 of the 10 wrong**, so the set discriminates rather than merely passing.
* **FOURTEEN OF THE SIXTEEN ALSO CARRIED ONE ENTITY FROZEN INTO THE URL on a
  schedule** (the two exceptions are the SF and Brookline list rows), which is
  the openFDA shape this file records under rule 3, found by the same scan: the
  authoring probe's URL shipped as the row, re-reading one subject for ever and
  emitting that record's nested array (`historiskenavn`, `sideactivities`,
  `altlabel`, `topics`, `proceedingsandorder`). Eleven are pivots now —
  `{q}` in the path plus `interval = 0`, no collector relabel — and
  **declaring `id_keys` was the fix rather than polish**: none of them had one,
  and Web NDL Authorities is JSON-LD whose only top-level scalars are
  `@context`, `created`, `label`, `modified` and `uri`, so the no-`id_keys`
  fallback ends at the record's FIRST SCALAR — `@context`, identical on every
  record in the API. Every person that pivot was ever asked about would have
  collapsed onto one uid, silently. **A scheduled row reading ONE entity can
  never show that; a pivot shows it on the second question.** One of them paid
  rule 4d back for free: `reportList/16928` answers an EMPTY items array where
  a server ignoring its path parameter would have returned filer 15021's fifty
  reports.

Three not converted, and the reason is a decision rather than a measurement:
`no-brreg-underenhet-detail`, `br-cnpja-open-office` and `br-cnpjws-publica`
mine a nested array of their one frozen record, so a conversion has to settle
what the record should be AND whether a company register that answers for any
CNPJ belongs on a 24 h schedule at all. One of the nine,
`br-ibge-municipio-detalhe`, is converted on the row's own authoring evidence
and **not on a reading** — its host timed out twice from the measuring
container, which is written down rather than filed as a verdict.

`VJSON_PREP` is deliberately NOT converted: its extra argument is a C function
that reshapes each page before emit, and a declarative row cannot hold code.
VRSS and VGEO stay out too — hpengine has no RSS or FeatureCollection mode.

**AND THE LINT COULD NOT SEE A SELF-HOP THAT SELECTS THE RECORD BY A QUERY
PARAMETER, WHICH IS 13 MORE ROWS** (2026-11-11). `detail-self-hop` matches on
identical query strings and a difference in the last PATH segment, which is
the shape it was written for and is one of two. The other selects the record
with a FILTER: 13 rows read `data.gov.au`'s CKAN
`datastore_search?resource_id=R&limit=100` and declare
`detail_url = …?resource_id=R&filters={"_id":{v}}` — same host, same path, the
record picked out of the SAME resource by the row id already in hand. The
mechanism settles it without a sweep (CKAN's `filters` selects rows of the
resource being read), and it was measured anyway on three of them: the list
and detail representations are identical field for field.

It was found by applying this file's own rule — **when a fix lets a refused
row through, read what it STORES** — to the 403 recovery pass under rule 1
above, and the finding was not the one being looked for.

* The cost is a request per record. `au-asic-registered-auditors`'s own notice
  said `deepened 400 of 2000 records (1600 pending)`, so 420 requests a run of
  which 400 re-fetched records it held; it is 20 now. And the 1,600
  `_detail_pending` stamps said there was more behind each record when there
  was not — a FABRICATED disclosure, which is rule 1's subject wearing rule
  2's clothes, and precisely the "notice that fires when nothing was lost"
  this file says teaches a reader to ignore notices.
* **IT ALSO DECIDED THE RECORD'S IDENTITY, which is why this is not merely
  wasted traffic.** None of the 13 declared `id_keys`, so hpengine fell to
  `ID_FALLBACK`, whose `"id"` entry resolves through `hp_flat_get`'s
  last-dotted-segment match — and the merged detail envelope carries
  `detail.result.fields.0.id`, whose VALUE is the string `"_id"`. So all 400
  deepened records were keyed AND titled `"_id"`, a constant, and only the
  in-page content-hash guard kept their uids apart. **A detail body is merged
  under `detail.*` and then competes in the fallback lists on equal terms, so
  a detail response's SCHEMA BLOCK can supply a record's identity.**
* The other 1,600 records of the same run were titled `REGISTER_NAME` —
  "Registered Auditors", also a constant — because `hp_first_scalar()` skips
  `_`-prefixed keys as the engine's own annotations, so **CKAN's `_id` was
  invisible to the last-resort fallback too.** Two conventions, the datastore's
  row id and the engine's annotation marker, colliding on one character.
* Each row now declares `id_keys = "_id"` and a `title_keys` naming the
  register's own name column. Measured, all 13 serially: 2,000 of 2,000 on the
  ten that reach the page ceiling, and three COMPLETE — banned organisations
  15 of 15 in ONE request, liquidators 661, the government organisations
  register 1,381 — every uid distinct, zero records titled `_id`, and real
  names stored ("ABBOTT, BILL", "Australian Centre for Disease Control").
* **The register's own number would be more stable and is NOT used**, written
  down rather than guessed at: a re-upload renumbers `_id`, but no register
  number here is known to be unique per ROW, and the data says the doubt is
  real — 2,000 financial-adviser rows carry **946 distinct names** (one row per
  adviser x role x licence) and 2,000 SMSF-auditor rows carry **249**. Keying
  on `ADV_NUMBER` would have collapsed them. `_id` is no worse than the content
  hash it replaces on stability and strictly better on correctness.
* The `"detail-hop"` and `"deep-record"` TAGS went too. A tag is user-visible
  and searchable, so one claiming a hop that no longer exists is the same
  staleness this file keeps correcting in comments and remedies.

**The remaining 78 of those 91 rows are candidates, not a family** — the same
correction the 15 byte-identical parish feeds forced. 35 are d-portal `/q`
reads and 16 are `data.gov.ie`'s platform API, where the detail query may well
select something the list does not carry; each needs one request. And the
identity hazard is bounded by a bigger number than 13: **604 rows declare a
`detail_url` and 300 of them declare no `id_keys`** (617 and 313 before this
change), so any of those 300 whose detail body carries a key whose last dotted
segment is one of `ID_FALLBACK`'s names is keyed on whatever that envelope
happens to hold. Both counts are recorded here rather than acted on, because a
count is where this work starts and never where it ends — and the scan that
produces them costs no requests, since it imports `tools/lint_sources.py`'s own
row parser and reads only the C.

**`detail-self-hop` was deliberately NOT widened to the query-filter shape**,
and the reason is the one `feed-format-twin` and `gated-without-notice` record
from the other side: both of those ship UNBASELINED because their population
is zero, so any new finding is a regression. Widening the predicate here would
report 78 rows that nobody has measured, and the only ways to make the build
pass would be to baseline them — a number nobody reads — or to stamp 78
`detail-self-hop-ok` markers, which asserts a judgement that has not been
made. A gate must not put a row whose status is unknown in a defect bucket;
that is the same correction `POD`, `GATED` and `WINDOW_EMPTY` each forced. The
13 that WERE measured are fixed, and the check can be widened the day the
other 78 have a reading each.

```sh
cd native
make                 # full build (-Wall -Wextra); the tree is at 0 warnings, keep it there
make selftest        # boot self-test: DB integrity, schema objects, llm probe
make unit            # tests/unit/run.sh against a scratch DB
make hptest          # offline check of the engine's guarantees
make authtest        # JWT / tenant auth
make pagewalktest    # offline check of the paging + disclosure engine
make htmlparsetest   # the one anchor scanner
make rsstest         # a dead feed is a failed fetch, an empty feed is not
make lint-sources    # dup ids/endpoints, quarantine-empty, snprintf guards
make source-floor    # fails if a collector stopped registering (tools/source-floor.txt)
make registry-floor  # the same against the binary's registry (tools/registry-floor.txt)
make audit-sources   # scan every collector for discard patterns
tools/ci_concurrency_gate.sh ./bin/japanosint 1.0   # the event loop stays free under load
```

That is the native job in `.github/workflows/ci.yml`; CI also runs TSan and
ASan builds and the client's `vitest` and `vite build`. Run gates with `JO_DB`
pointing at a scratch file — several of them open the default DB otherwise.

**`make unit` is ONE PARTIAL LINK now, not 84 full ones** (2026-10-23). Every
test `#include`s the .c it tests, so the link line is every object except
`main.o` and that one — and at 1,860 objects that cost **35.688 s per test**,
about fifty minutes of pure linking a suite, which is what pushed the TSan job
through its 90-minute ceiling (the duration series is in `ci.yml`).
`tests/unit/run.sh` now `ld -r`s the 1,807 objects that NO test excludes into
one relocatable object once (1.2 s) and links each test against that plus the
53 objects some test does exclude: **2.674 s**, a 13x saving, for a binary
4 KB different from the old one. The whole suite runs end to end in **494 s**.

**An `ar` archive is the wrong tool here, and it passes the test while being
wrong** — worth knowing because it is the obvious thing to reach for and it
measured 0.274 s, another 10x. Archive members are pulled only to satisfy an
undefined symbol, and this tree's collectors self-register from constructors
that nothing references, so the archive link produced a **10.5 MB binary
against 128.3 MB** and the test ran against an EMPTY REGISTRY — `[db] seeded
sources from registry (0 new … 58,047 stale pruned)` — and still printed "all
passed", because the test it was checked with needs only *some* scheduled row.
A partial link keeps every section and every `.init_array` entry, so the
registry seeds the same rows it does without this. **A 130x speedup deserves
one suspicious look at what it stopped doing**; comparing the two binaries'
SIZES is what exposed it, before any assertion did.

It keeps the duplicate-symbol check `prune_orphans` exists for, verified rather
than assumed: `ld -r` over two objects defining one function reports "multiple
definition" and exits 1, exactly as the final link does — so a stale object
that redefines a symbol still fails the build, once instead of 84 times. And
run.sh now removes each test binary after running it: at 128 MB a test, the old
script left **~10 GB** in `$TMPDIR` until the suite ended.

**`JO_UNIT_MATCH=<substring>` runs ONE test** (2026-11-12), for iterating on a
new fixture: the suite is ~8 minutes natively and ~40 under TSan, and a fixture
is usually wrong three times before it is right. Nothing in CI reads it, so
`make unit` unset is still every test — and a filtered run ends with
`PARTIAL RUN: only tests matching '…'`, because a green partial run printing
the same last line as a green suite is the shape this file keeps correcting: a
tool reporting on a set it never opened.

**AND LINKING WAS NOT THE WHOLE BILL: THE JOB CAME IN AT 82.8 MIN, NOT THE ~45
THAT PREDICTED** (2026-10-24, CI run 554, all six jobs green). `ci.yml`'s own
note had set the test — "if a run still comes in over ~70 min, the ceiling is
the wrong lever a second time" — so the next thing was to find out where the
time goes rather than to raise it again. **A GitHub job log timestamps every
line, so `run.sh`'s own `--- test_x ---` markers ARE a profile**; nothing had to
be instrumented. The gaps say:

    compile 1,860 TSan objects + the one `ld -r`      3.1 min
    88 test slots, marker to first output (the LINK)  2.7 min, median 1.6 s
    test_alert_tenancy                               21.1 min
    test_source_category                             14.8 min
    test_service_vec                                  6.9 min
    test_sourceindexapi                               3.5 min
    the other 84 tests                               33.3 min, median 31.1 s

So the partial link worked exactly as measured, under TSan too — 2.7 min of
82.8, not worth another look. What remained was per-test EXECUTION, and inside
it ONE line repeats: `[db] seeded sources from registry`. **A seed that inserts
NOTHING costs 16 s under TSan** (30 s when it inserts all 58,055), because
`db_seed_sources()` is two prepared-statement steps per source and the
sanitiser instruments all 116,110 of them. test_alert_tenancy's 21 minutes is
82 of those lines; the median test's 31 s is mostly one.

Two changes, each measured:

* **`core/db.c` stamps a fingerprint of what the seed WOULD write** — a FNV-1a
  over the five values it writes (id, name, type, category, url) in registry
  order — into `_registry_seed`, beside the row count the table had when the
  last full pass finished, and skips the pass when both still match. A warm
  `db_open` goes **0.63 s → 0.07 s** natively; a fresh one is unchanged. The
  same shape as `_fts_meta`, which already keys the FTS rebuild on a
  fingerprint of the index it would rebuild.

  What it gives up is stated rather than hoped: a `name`/`type`/`category`/
  `url` edited BY HAND outside that function is no longer reverted on the next
  boot, and `JO_DB_RESEED=1` forces the full pass for exactly that. The row
  count is the half that catches drift on the database's side — a row inserted
  or deleted by anything else makes `count(*)` disagree and the next boot does
  the full pass, prune included. The count is stamped AFTER the prune, so an
  install holding a stale row for its history still reaches the fast path.
* **`tests/unit/run.sh` seeds ONE template database and copies the file** per
  test (`tests/unit/seed_template.c`, one `db_open` and nothing else), so no
  test derives it from scratch and each one's own `db_open` then matches the
  stamp. A failure to build the template is NOT fatal: every test creates its
  own database exactly as before, which is slow and correct.

Local suite **494 s → 455 s** (the saving is small here because a native seed
is only 0.75 s; the point is the 20-30x sanitiser multiplier), 86 tests, all
passing, with **129 of the 152 opens taking the fast path** and
test_alert_tenancy taking it 82 times out of 82. The 23 that still do a full
pass are tests that open a second database of their own.
`tests/unit/test_db_seed.c` pins the fingerprint field by field, the three ways
of not matching a stamp, the stale-row case and both readings of
`JO_DB_RESEED`.

**CI then measured it: the TSan job is ~40 min, from 82.8** — 36.0, 36.9 and
45.4 over the next three green runs (2026-10-24), and three readings rather
than one because this runner varies: `asan` on the same runs was 12.3, 10.2 and
14.4 min on work that did not change. **A single CI duration is a draw from a
distribution**, so quoting one is the same error as believing one probe. The
whole workflow got cheaper with it, because `build-and-test` runs the same
suite without the sanitiser: **34.7 min → ~10.5 min**. Both levers were found
by reading the job's own timestamps rather than by guessing, and the first (the
link) would have looked like the whole answer if the second had not been
measured against it.

**The next driver is already named, so nobody has to find it twice**:
`test_source_category` spends 765 s on a 15-nearest vote over 42,255 declared
sources and `test_service_vec` indexes all 58,055 source cards five times at
~65 s each. Those are O(registry) BY DESIGN, so making them cheap is a question
about what they should cover — not a build fix.

One trap met on the way, and it is the one `prune_orphans` exists for: linking
a single test by hand with `find obj -name '*.o'` picked up four stale
`hp3b4*_arcgislayers.o` objects whose `.c` files no longer exist, and the
binary **segfaulted in the registration constructors** after printing
`[hp] NOT REGISTERED … '(no id)'` for rows that read as garbage. Nothing was
wrong with the tree; the object list was. Build a one-off test binary through
run.sh's own pruning, not through a bare `find`.

**A macOS job the runner cancels at 15 minutes is the runner's, not the
PR's** (seen 2026-10-21 on `main`'s own run for PR #57 and on two PRs the
same day; the owner's rule of 2026-10-22): when the other five jobs are green,
the same cancellation shows on `main`'s own run and the native change was
macOS-green on a previous head of the PR, merge and say so in one comment on
the PR. Never an empty commit to re-trigger it; a real code change may.

**And treat "CI is red" as a question, not an answer.** `ci.yml` carried
`JO_DB: ${{ runner.temp }}/ci.db` as a JOB-LEVEL `env:` entry, where the
`runner` context does not exist yet. That is an unrecognised named-value, which
invalidates the whole FILE rather than the one job: GitHub created each run,
failed it immediately and scheduled ZERO jobs. **Every one of the first 74 runs
failed that way, from this file's first commit** — so for 74 runs "CI is red"
was never a test result, because nothing had ever been compiled or executed.
PR #28 moved it to a `$GITHUB_ENV` step and the runs after it are the first
real ones. A failing run with `total_count: 0` in its jobs list is this shape,
not a gate.

**And the inverse: "that job is just flaky" is also a question.** The `asan` job
failed on `test_export_stream`'s backpressure assertion about 40% of the time
for weeks, and runs #116 and #117 are the SAME SHA with opposite outcomes, which
is as flaky as a signal gets. It was not noise. `xs_pump` set `x->queued = 0`
before the bytes it had taken were counted into `x->unsent`, so between those
two statements the worker's gate (`queued + unsent >= XS_HIGH_WATER`) saw
neither, and a worker racing the first pump queued a SECOND full high-water mark
while the first was in flight: 1.5 MB held against a 1 MB mark, on the one code
path whose entire purpose is that the bound holds. An intermittent assertion
means the invariant is intermittently false. Reproduce it (`2 of 30` runs
locally without ASan) and instrument the quantity the assertion names — the peak
distribution was `38 x 1024 KB, 1 x 1280, 1 x 1536` and said what the bug was —
rather than widening the slack until the red goes away.

If `make unit` dies with `tests/unit/run.sh: No such file or directory` (exit
127) on a tree that came from a Windows checkout, the script has CRLF line
endings and the kernel is reading `#!/bin/bash\r` as the interpreter. The error
names a script that is sitting right there and is executable, so it reads as
"missing file". `.gitattributes` forces LF for `*.sh`/`*.py` on checkout, but it
cannot rewrite files that were checked out BEFORE it existed — and because git
normalises CRLF away on check-in, `git status` stays clean forever while the
working tree stays broken. Repair the tree, don't re-clone:

```sh
git ls-files -z '*.sh' '*.py' | xargs -0 sed -i 's/\r$//'   # content-identical to HEAD
```

`make source-count` (and the `source-floor` gate built on it) counts hp table
rows as well as `REGISTER_SOURCE`, and agrees with the binary. Both floors were
recorded at 18,170 on 2026-10-02, at 18,644 on 2026-10-05 and at 18,645 on
2026-10-06; they had been
left at 16,271 and 13,081, low
enough that batches 31 and 32 could both stop registering with CI green.
Re-record them when a batch lands (`make source-floor-record
registry-floor-record`).

## Source pages API (2026-10-12)

`core/sourceapi.c` serves the Sources, source detail and Collectors pages:
`GET /api/sources/search` (server-searched, paged, `meta.facets`),
`GET /api/sources/:id/detail` (the row as declared via `hp_describe_json`,
schedule, status, data shape, notices, runs, credentials, pacing, provenance),
`GET /api/sources/:id/summary` (small-model summary from measured facts only —
on any LLM failure it returns the status code AND the facts, never prose),
`GET /api/collectors`, `GET /api/collectors/:key`. Three things changed
underneath them that older notes in this file predate:

* **`sources.status` is now written** by `scheduler_run_source()` after every
  run (`sources_row_record`): online / degraded (ok, stored nothing) / offline
  / pending (never ran). Until then nothing wrote it after the seed, so every
  row read `pending` forever and `/api/status`'s online count was the seed.
* **An hpengine row's default collector is its table file's basename**
  (`hp3b25_jpmedia`), not `osint`. Every source has a collector; 593 keys
  (2026-10-20; 554 at round 4 on 2026-10-19); `core/collectors.def` labels and groups them (below).
  Round 4 also moved batches 43/44's 400 Japanese web-media RSS feeds off
  `social` (their macro's label) onto `jp_webmedia` under News & media.
  **There is no `osint` collector any more** (round 5, 2026-10-20). Round 3
  moved 968 scheduled feeds that had been authored under that label (Google
  News editions and keyword monitors, world outlets, arXiv, think tanks,
  threat feeds, Reddit multireddits) onto `gnews`, `gnews_monitors`,
  `world_outlets`, `conflict_press`, `trade_press`, `thinktanks`,
  `ngo_rights`, `arxiv`, `science_press`, `finance_press`, `reddit`, `cyber`;
  round 5 split the 492 hand-written entity pivots that remained by their
  CATEGORY: `DEFR`/`DEF` in `_source_macros.inc` label a pivot
  `"osint_" CAT` (string concatenation, so a file-level `#define CAT` works
  too) and every explicit `.collector = "osint"` row became
  `"osint_" <its category>` — `osint_government` 143, `osint_cyber` 120,
  `osint_investigation` 62, … The generator files `osint_<cat>` under the
  category's topical group (`CATEGORY_GROUP`), else under Investigation
  pivots, and labels it "OSINT pivots — <cat>". Safe because the pivot rule
  below never read the label; a scheduled row's `collector` must name its
  beat, not a macro's default.
* **The table name is the wrong collector for a REGISTER** (2026-10-24). Half
  the registry read as Government because three tables were one collector
  each: `hp3b47_frgov` 9,619 rows, `hp3b47_itgov` 5,716, `hp3b48_news` 3,992,
  every row `category = "government"` / `record_type = "government-notice"`
  (or `news`). The rows themselves said otherwise — 6,450 "Mairie - X", 1,163
  CCAS and care services, 2,725 Italian state schools and 821 professional
  orders filed as public administration, 1,096 US newspapers in one world
  bucket. Every row of the three tables now names its collector explicitly
  (`.collector`, the field the default fills) and the category of its body
  type, derived from the body's NAME by ordered regex rules in
  `tools/split_beats_by_body_type.py` (`plan` → `apply` → `manifest`): France
  by the type prefix the service-public.fr directory writes first, Italy by the
  name plus the IPA category in parentheses, the press by the `(CC)` country
  code into seven regions. 29 collectors replace 3 — `frgov_mairies` 6,450,
  `frgov_social` 1,163, `itgov_scuole` 2,725 (education, under Culture),
  `itgov_ordini` 821 (Legal), `news_europe_west` 1,251, `news_northam` 1,146 …
  — and a row no rule types goes to an honest residue (`itgov_altri`, 181),
  never a guessed type. Measured over the census: Government 29,746 → 24,222
  (51.7% → 42.1%), Culture 751 → 3,650, Legal 980 → 1,931, Health 2,542 →
  2,987, Infrastructure 633 → 1,096; 621 collectors, 0 unassigned; the id set
  is byte-identical to main's (57,529 both ways), no URL or key changed, so no
  emit measurement is invalidated. Both batch notes carry the per-collector
  table. **When a beat is a register of everything a country's public sector
  publishes, the file name is not a collector — read the names before
  shipping it as one.** The 118 singleton collectors are the hand-written
  one-family beats and stay: a collector is the beat a source was authored and
  probed in, and that provenance is what a singleton records.
* **"Entity pivot" is `registry_is_entity_pivot()`** in `registry.c`, the one
  rule both the dispatcher and `service_vec` use: interval 0, not a `_` pod,
  and (hpengine) an entity token in the URL/body OR `filter_query=1` (a bulk
  file filtered by the entity locally — 18 such rows, OFAC's sdn.csv among
  them, read as "never runs" until that counted). `collector=="osint"` is no
  longer part of the definition, and `registry.c`'s NEVER-RUNS check (the
  `make registry-floor` gate) is the complement of this same rule.

* **`fetch_log.bytes_fetched`** (2026-10-12) is the run's transfer size —
  every response body `http_client` received, retries included — and the run
  line ends ` bytes=N requests=M`. NULL = a row from before the column.
* `/api/status` rows carry `collector`, `collectorLabel`, `collectorGroup`,
  `collectorGroupLabel`, `engine`, `kind`; the iOS dashboard groups on
  `collector` under group headings (it grouped on `layer`, which ~1% of
  sources declare).
* **A new beat's group goes in `tools/gen_collectors_def.py`, NOT in
  `core/collectors.def`** — the def is GENERATED, so a hand-written line there
  is overwritten by the next `make collectors-def` and meanwhile
  `collectors-def-check` still fails, because the check regenerates from the
  census and never reads the file. Hit 2026-10-22 with batch 54: three def
  lines added by hand, the build clean, the def containing the key, and the
  check still reporting `UNASSIGNED: hp3b54_jpwporg`. Two of the three keys
  passed only because KEYWORDS matched the substrings "media" and "corp"; the
  third's dominant category is `organization`, which no KEYWORD or
  CATEGORY_GROUP rule covers. The fix is an `OVERRIDES` entry (and a label) in
  the script, then `make collectors-def` and a rebuild.

* **Collectors are grouped** (2026-10-17): `core/collectors.def` is GENERATED
  by `tools/gen_collectors_def.py` from the collector census and gives every
  collector key a `parent` among 23 `grp_*` groups (government, legal,
  corporate, procurement, open data, science, health, environment, space,
  cyber, telecom, infrastructure, transport, media, social, geo, safety,
  sanctions, culture, education, surveillance, OSINT pivots, internal).
  Education is the 23rd (2026-10-24): the `education` category had filed
  Italy's 2,725 state schools under Culture while batch 49's Japanese
  education associations sat under Science, the same kind of body in two
  groups. Schools, adult education and education associations are Education;
  universities, grandes écoles and research institutes stay under Science. **A new beat
  needs a line there**: a collector the def does not list shows under
  `grp_unassigned` on every page and `test_sourceapi.c` fails. **`make
  collectors-def`** (2026-10-20) takes the census from the binary itself
  (`./bin/japanosint --collector-census`, which agrees key-for-key and
  count-for-count with `GET /api/collectors`), writes it under
  `docs/source-pages-revamp/` and regenerates the def — rebuild afterwards,
  the def is compiled in; **`make collectors-def-check`** fails while any
  registered key has no line. The rules live in the script (OVERRIDES,
  KEYWORDS, CATEGORY_GROUP).

* **Per-source operator settings** (2026-10-20): `core/source_settings.c`,
  `GET`/`PUT /api/sources/:id/settings`, and a Settings section on the source
  page. The key set is **CLOSED** — a table in the .c file declares each key's
  type, bounds, default and help text, a `PUT` of anything else is refused by
  name, and the bound is re-checked on every READ because a row can arrive
  from an older build or a hand-edited database. A free key/value store hung
  off every source would be a configuration surface nobody can audit: a typo
  would read as a setting that is silently ignored.

  **`enabled` is separate from the value on purpose**: switching a knob off
  keeps the number an operator tuned, so a re-enable does not start from a
  guess, and a disabled row resolves exactly as an absent one. The payload
  carries `effective` — what the code will actually use — because the toggle
  and the number do not say that between them, and `can_write` from the route
  that enforces the gate, so the page states who may change a thing instead of
  offering a form and then refusing it with 403. Reads are plain-auth; writes
  are operator-gated and audited (`source.setting.put`).

  **THERE IS NO RESPONSE-SIZE LIMIT AT ALL since 2026-12-02** (the owner's
  decision: "remove all limitation of response size"). The history: a 64 MB
  default in `core/httpclient.c` that failed closed on every dataset whose
  complete answer is one large export; then (2026-11-30) no default, with
  `$JO_HTTP_MAX_BODY`, a per-source `http_body_ceiling_bytes` setting and a
  per-call `http_request_max()` as opt-in limits. All of it is removed: the
  env var, the setting key (a stored row under that name is an unknown key and
  is ignored), `http_request_max`, `feed_get_text_max`,
  `source_ctx.body_ceiling`, the `body_ceiling_hit` field and the fixed caps in
  the GeoNames and IRVE collectors. What is given up: libcurl inflates before
  we see a byte, so one upstream can make one worker hold as much as it sends;
  the only bounds left are the request timeout and the machine's memory. NOT
  touched, because they are not responses from a source: the inbound API body
  limit (`JO_MAX_BODY_BYTES`), uploads, the camera proxy and ffmpeg frame
  sizes, and the ZIP/XLSX inflate ceilings that also guard uploaded files
  (`JO_ZIP_MAX_OUT`, `JO_XLSX_MAX_BYTES`, `JO_XLSX_MAX_CELLS`). The settings
  page now holds `interval_sec` alone.

  `tests/unit/test_source_settings.c` pins the unknown key, the out-of-range
  write AND read, disabled-is-not-unset, and a setting for a source nobody
  registers (with a key of the test's own, `SRCSET_TEST_KEYS`); the client's `sourcePages.test.jsx` pins that the page states the
  server's bounds rather than its own, reads a disabled knob as the default,
  and disables the controls for a non-operator.

Plan, audit and as-built notes: `docs/source-pages-revamp/`.

## Cadence policy (2026-10-20)

Every source still declares its own `update_interval_sec` — that is the
measured value it was authored with — but ONE policy sits above all of them:
`core/cadence.{c,h}`. It is the operator's, system-wide, and lives in the
database (`app_settings`, keys `sched.global_interval_sec`,
`sched.min_interval_sec`, `sched.max_interval_sec`), so it survives restarts
and is edited from the Sources page (`GET`/`PUT /api/sources/cadence`, PUT
gated like `/api/sources/:id/schedule`: platform operator). Three shapes:

* **global** — every scheduled row runs at one interval;
* **clamped** — a floor and/or a ceiling the declared values are held inside;
* **declared** — zeros saved, each row as authored.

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
`JO_SCHED_MAX_INTERVAL_SEC` bootstrap an EMPTY database only; a stored policy
always wins. The scheduler reads `cadence_apply(declared)` at every site that
used the declared value (due time, boot ramp, backoff base, cancellation
window, search-only and quarantine holds), and re-plans on a change without a
restart: a row whose next due time is further away than its new interval is
pulled in to now + interval. Entity pivots (interval 0) are never touched.

**It composes with the adaptive interval in ONE order** (the two met in a
merge on 2026-10-20, each written without knowing the other existed):
`sched_row_interval()` in `core/scheduler.c` is
`cadence_apply(sched_state_base(...))` — the row's own measurement inside,
the operator's policy outside. A feed whose items say "hourly" runs hourly
under no policy, six-hourly under an operator floor of six hours, and at the
global cadence when one is set; a person's floor outranks a measurement, a
global outranks both, and the measurement is still taken and stored so the
page can say "measured hourly, held at 6 h by policy". Every site the
scheduler reads a row's interval goes through that one function; the source
pages show `declaredInterval`, `measuredInterval`, `policyInterval` and
`effectiveInterval` side by side; `test_sched_backoff.c` pins the order.

**And ONE source can be set by hand, from its own page** (2026-10-21,
`core/source_interval.{c,h}`; `GET`/`PUT`/`DELETE /api/sources/:id/interval`,
PUT and DELETE platform-operator like the policy). An enabled per-source
interval outranks both the measurement and the system-wide policy — specific
beats general: a floor of six hours is a statement about the fleet, "this one
source every hour" is a statement about that source made by the same operator,
later and more precisely, and it would be useless if the floor silently held
it. So `sched_row_interval()` is now: the override when one is enabled, else
`cadence_apply(sched_state_base(...))`. It cannot create a schedule (a pivot is
refused, as the measurement cannot create one either), it is stored in
`source_interval_override` and cached because the scheduler asks for every row
every tick, disabling keeps the number, clearing deletes the row, and a change
re-plans the running scheduler exactly as a policy change does. The source
page's Frequency card shows declared, measured, policy and "set for this
source" side by side and names which one decided (`schedule.cadenceBasis`);
`/api/status` rows carry `overrideInterval`. **It is edited from the page's
Settings section as the key `interval_sec`** (2026-10-22): `core/source_settings.c`
lists it beside the body ceiling, but as a FACADE — reads, writes and the JSON
for that key delegate to `source_interval.{c,h}`, so there is one row, one
cache and one generation, not a copy in `source_settings`. Its "default" in
the JSON is per source (what runs without an override), the key is absent for
an entity pivot, and the same `PUT /api/sources/:id/settings` the body ceiling
uses writes it (audited `source.setting.put`). `tests/unit/test_source_interval.c`
pins the refusals, the precedence under a global policy, disable, persistence
and clear.

**WHEN a row is next due is ONE function too: `sched_next_due()`**
(2026-11-14, audit and report in `docs/source-scheduling-audit-2026-11-14.md`).
The dispatcher, the boot plan and the source pages all read it, and
`./bin/japanosint --schedule` prints the result for every source as TSV — the
interval that runs, what decided it, health and next due. What the audit found
by reading the dispatcher rather than the interval arithmetic, each fixed and
pinned in `test_sched_backoff.c` / `test_sched_pool.c`:

* **A maintenance pod is exempt from the cadence policy.** The policy is about
  collection; under the compiled global 6 h the WAL checkpoint, the embedding
  backfill and anomaly triage ran once at boot and then every six hours.
* **The plan is corrected from a run's OUTCOME** (`sched_publish`). The next
  run used to be fixed at dispatch from the state before the run, so every
  change landed a cycle late: a released quarantine waited 7 more days, a
  recovered source its last backoff.
* **A row the queue has no room for STAYS DUE.** It used to lose the cycle —
  and with 83,511 scheduled rows against a 2,048 queue, the same rows lost
  every cycle. The heartbeat's `deferred=N` is the standing backlog.
* **A restart does not re-fetch the fleet**: a source whose last run is less
  than one interval old keeps its own time.
* **A health hold survives a cadence edit**, and a healthy row's stored
  interval is not a floor (6 h → 1 h used to run once and then wait 6 h).

Two numbers it measured that are decisions rather than defects: at a mean run
of 6.2 s (uniform sample of 400) the default 8 workers lap the fleet in about
18 h, so **the 6 h policy needs `JO_SCHED_WORKERS=24`** (27 on the 90,907
scheduled rows main held by the time this merged). **The default is 40 since
2026-11-16** (the owner's decision, "Fixed default of 40"; ceiling 128). Two
sessions measured the pool that week and agree on what bounds it: one on the
full registry over 180 s boots (8 / 24 / 48 workers: 1.38 / 2.09 / 2.50 runs/s,
no refused write at any of them; the 6 h policy needs ~4.5, which no setting
reached from the measuring container) — a reading that alone suggested 24 and
shipped on main as 24 for nine days — and one against a single database for
240 s a setting (8 / 32 / 40 workers: 250 / 483 / 479 runs, no lock error). 40
is the owner's choice knowing both. The dispatcher also walks the registry on a
stride (`sched_walk_index`) so one host's rows do not fill the queue together,
and a wall-clock step shifts the whole plan (`sched_clock_step`); and the
policy held the 22 real-time feeds (`wolfx-eew` 10 s, `jma-tsunami` 60 s) at
six hours until the two rules below ended it.

**TWO REALTIME RULES, ONE INSIDE THE OTHER, AND THEY DO DIFFERENT JOBS** (both
the owner's decisions of 2026-11-14, taken in two sessions and merged on
2026-11-29). *Which rows the cadence policy does not govern* is the wider one,
this branch's: a transport source, or any source declaring under an hour
(`cadence_exempt_reason()`, the paragraph after next). *Which rows get the
front of the queue under a backlog* is the narrower one, main's: a row
declaring under 300 s (`CAD_REALTIME_SEC`, `cadence_is_realtime()`), because
64 reserved slots can serve 22 feeds and cannot serve 3,149. Every row of the
narrow class is in the wide one, so no row is exempt by one rule and held by
the other.

**A REAL-TIME FEED GETS THE FRONT OF THE QUEUE** (`CAD_REALTIME_SEC` in
`core/cadence.h`): a row that DECLARES an interval under 300 s runs as
declared under any policy — global, floor or ceiling — because an earthquake
early warning read every six hours is not a slower feed, it is a useless one.
To slow one down, set its own interval from its page. Two things in the
dispatcher make the interval real under a backlog, which is the normal state
at 96,472 scheduled rows: the last `SCHED_RT_RESERVE` (64) slots of the queue
are theirs alone, and a healthy real-time row's key sits below every priority
band — a failing one keeps its band, so backoff is not bypassed. Measured on a
live boot at 8 workers with the queue pinned full and 17,187 rows deferred:
`wolfx-eew` ran 21 times in 240 s, the 60 s feeds 4 times, `odpt-train`
(30 s) 8 times. Run one by one the same day, 16 of the 22 store records;
`odpt-train` needs its ODPT key and says so, and `certstream-jp`, `odpt-bus`,
`flightradar-jp`, `airplanes-live-mil` and `nerv-feed` returned nothing or
were refused from the measuring container — one reading each, nothing changed
on it.

**Realtime rows run outside the policy** (2026-11-14, the owner's decision:
"let all transport or live-needing sources be real time"). A transport source
(category `transport`) or any source declaring an interval under an hour runs
at its OWN cadence — declared, or measured for an adaptive row — the same way
a `_` maintenance pod always has. One rule, `cadence_exempt_reason()` in
`core/cadence.c`, applied in ONE place — `source_interval_default()`, through
`cadence_apply_for()` — which `sched_row_interval()`, `sched_next_due()` and
every source page already read (`policy`/`cadenceBasis` say `realtime` or
`pod`); the cost estimate counts the same rows as `exempt_rows`. The two
sessions met on this in a merge: main exempted pods inside that function, this
branch exempted pods and realtime rows beside it, and the merge keeps main's
one composition with the wider rule in it. An operator's per-source interval still outranks it. Why
the boundary is an hour, measured: 1,024 rows declare under an hour and only
ONE of them between 30 and 60 minutes, while 2,006 of the 2,239 transport rows
declare LONGER than six hours (static timetables), so for those "real time"
means as declared and they run less often than the policy would make them. The
cost: about +122,000 runs a day on ~345,000. It is what makes the departures
board's GTFS-RT delays live, since the board ignores a delay older than 30
minutes. `test_sched_backoff.c` pins both halves and the 3,599 / 3,600 s edge.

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

What a choice costs is in the response, measured over the registry, not
guessed: `estimate.runs_per_day_declared` against
`estimate.runs_per_day_effective`. Measured 2026-10-20 on 19,954 scheduled
rows: 240,318 runs/day as declared; a global 1 h would be 479,000, 6 h 80,000,
daily 20,000. The 25 rows under 5 min (webcams, grid telemetry, Tor exits)
alone make 42,000 of today's runs, which is what a global cadence trades away.
Every source's pages show `declaredInterval`, `policyInterval` and `policy`
(`/api/sources/:id/detail` → `sched`, `/api/status` rows → `policyInterval`).
`tests/unit/test_cadence.c` pins the rules, the persistence and the refusals.


## Where things live

```
native/source.h                    the ONE data-acquisition ABI (source_def + intel_sink)
native/lib/hpengine.{c,h}          declarative deep-record collector engine
native/collectors/sources/*.c      hand-written collectors, one file per family
native/collectors/feed/generated/  generated scheduled feed collectors (vsrc*)
native/collectors/pivot/table/*.c  hpengine tables (hp*, hp2*, hp3*) — the strict set
native/collectors/pod/*.c          enrichment/maintenance pods
native/core/                       db, http, intel sink, dispatcher, pipeline, HTTP API
native/data/tls/                   the intermediates our upstreams omit (core/catrust.c)
native/tools/                      lint_sources.py, gen_hp_batch.py, probe_hp_batch.py
docs/                              plans, pipeline notes, and the two house rules above
```

The Makefile globs `collectors/` RECURSIVELY, so a collector registers from any
depth. Do not flatten it back.

## 3. A registered source must actually be reachable

`lib/hpengine.c` (hp_run) reaches a row in exactly two ways:

* it references an entity token (`{q}`, `{qd}`, `{qh}`, …) in its URL or POST
  body, so it is dispatchable as an entity pivot; or
* it declares `interval > 0`, so the scheduler picks it up.

A row with **neither** — a static URL and no interval — is registered, appears
in `/api/status`, and never executes. It emits nothing, forever, which is the
same silent-nothing as an `EMPTY_RESULTSET` source and just as invisible. This
is easy to introduce by accident because `hp_source.interval` defaults to 0 and
0 means "on-demand pivot", which is right for a `{q}` row and wrong for a bulk
file. 763 rows across batches 18 and 19 were in that state before it was
checked for.

```sh
python3 native/tools/audit_batch_reachable.py docs/candidate-sources-batch*.txt
```

**NO LONGER TRUE AS WRITTEN — read the next paragraph before acting on this
one.** The dispatcher stopped asking about the collector label when the `osint`
collector was removed (round 5, 2026-10-20): `is_entity_pivot()` in
`core/osint_dispatch.c` is now a one-line delegation to
`registry_is_entity_pivot()`, so there is ONE rule, it DOES test for an entity
token, and the label plays no part beyond being non-empty and not starting with
`_`. `registry.c` says why in its own comment — "the collector NAME is no
longer part of either rule: hpengine rows take their table's name as collector
(2026-10-12), so `collector != "osint"` would call 1,864 live pivots dead."
**So converting a scheduled row into a pivot needs `interval = 0` and a `{q`
token, and NOT a relabel.** This text cost a session a wrong plan on
2026-10-25 (it budgeted a collector relabel for `us-sf-311-open311-request-detail`
that the code does not require), which is the whole reason the history below is
kept rather than deleted: the FAILURE it records is still real and still the
best warning in this file about a repair that lands and does nothing. What has
changed is only the mechanism.

**The DISPATCHER did not test for an entity token, and a wrong `collector`
label silently retired 16 live pivots.** `is_entity_pivot()`
(`core/osint_dispatch.c`) asked `collector == "osint" && update_interval_sec == 0`
— a proxy for "takes an entity", and it cannot do better, because
`source_def.url` is the human-facing portal, not the URL template, so nothing
at that layer can see `{q}`. The proxy holds only because every hand-written
osint service is labelled that way. A row authored as a pivot under a FAMILY
label satisfies neither reach path: not the scheduler (interval 0) and not the
dispatcher (collector ≠ "osint"). Found 2026-10-12: the nine openFDA identifier
pivots (`us_health`), CVE Program and MITRE CWE lookup (`cyber`), two elevation
lookups and NASA POWER (`geospatial`/`environment`), Diavgeia by issuing body
and MLIT Kawabou detail. `core/service_vec.c` asks the same question, so they
were out of the service-vector index too.

The openFDA nine are the lesson: `hp18_us_openfda_ids.c`'s header documents
converting them from scheduled feeds that re-fetched one 2009 device clearance
twice a day into lookups answering for any identifier. **That repair landed and
did nothing**, because dropping the interval to 0 while keeping the feed-era
label removed them from the only path left that could run them.

Two things now hold it:

* `registry.c` prints `[registry] NEVER-RUNS id '…'` for any source with
  interval 0 that `registry_is_entity_pivot()` does not accept — the rule
  is `source_never_runs()` now, not the collector label this bullet first
  described (the `osint` label was removed in round 5) — beside the DUPLICATE and OVERFLOW reports it already makes for the same
  reason, and **`make registry-floor` fails on a non-zero count**. The `_`
  exemption is the convention `source.h` documents; `PORT_SCANNER` is
  deliberately `_probe` because it opens raw sockets, and keeping it out of the
  LLM's schema enum is a security decision, not an oversight.
* `osint_lookup()` resolves a UNIQUE case-fold match after an exact miss.
  `osint_canon()` uppercases and `registry_get()` is a strcmp hash, so a
  lower-case id — 9,941 of 18,884 — could never be found by name at all, and
  `osint_resolve_near()` could not rescue it either: a pure case difference
  costs one edit per letter, 22 for `cve-program-record-api`, against a ceiling
  of 2. An AMBIGUOUS fold is refused rather than guessed, because `RELIEFWEB`
  (an osint pivot) and `reliefweb` (a scheduled feed) are two different sources.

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
| `make lint-sources` / `feed-format-twin` | two rows reading ONE feed under two format spellings (`?type=rss` beside `&type=atom`, `/feed/` beside `/feed/atom/`). 693 groups / 1,391 rows when it was written, retired to zero, so it is UNBASELINED and any new one fails. It exists apart from `dup-endpoint` because that check could not see this for two independent reasons: it groups host+path+QUERY textually, and it only reports an endpoint shared by 2+ FILES while every group sat inside one file. A publisher that really serves different content under two spellings says so with a `feed-format-twin-ok:` marker |
| `tools/audit_idkeys.py` | rule 4b's quietest shape: an `id_keys` naming a field the upstream does not send, which the engine answers by content-hashing every uid — so the row stores its records and a REVISED record lands as a new row instead of an update. One request per row, no database: one page, the first record flattened as `hp_json_flat` flattens it, each token resolved as **`hp_flat_get`** resolves it — exact flat key, else any key whose LAST dotted segment matches case-insensitively. Mirroring that fallback is the whole job: without it the check indicts most of the ArcGIS and GeoJSON fleet (its first version reported 35 rows and 30 were its own fault). It does NOT answer whether the key is UNIQUE — a key that exists and is a dimension loses records just as silently, and that is the registry sweep's COLLISION verdict. Rows come from the C, HP_JSON only, entity/date-token URLs skipped; `--all` drops the `page_resume` restriction |
| `tools/audit_page_ceiling.py` | which scheduled rows stop at the PAGE CEILING, and how many pages their own upstream says they need. Probes SHALLOW (`--probe-pages`, default 3) and then does arithmetic, because the engine's truncation notice already carries the only number that settles it: a `records_available` whose basis is "upstream declared this total". `CEILING_DECLARED` is measured (pages_needed = total / page_size, the page size derived from the probe when the row declares none); `CEILING_UNKNOWN` means the upstream publishes no total and only a full walk can size it, which is a decision to take deliberately, not a finding. Reads `collector-fetch-failure` too, so a 429 is `FETCH_FAILED` and not "this source returns nothing" |
| `tools/audit_cycle_advance.py` | which `page_resume` rows can never advance. Runs every cycling row through the real binary under **`JO_PAGE_MAX=2`** (which brakes a declared `page_max` too since 2026-10-22: `jo_page_max_for`, hptest 40f) and reads the truncation notice back: `STUCK` (page 2 refused with a 4xx that is the endpoint's — re-point the paging), `CUT` (transport/5xx/429/wall — re-run, then a hostgate gap), `ADVANCES`, `COMPLETES`, `FETCH_FAILED`, `NEEDS_ENTITY`, `SLOW`. The engine has disclosed the stuck shape per run since 2026-10-18; this is the first thing that READS the disclosures across the registry. `--from-tables collectors` takes the ids from the C, `--ids-file` for a re-run |
| `tools/audit_page_param.py` | rows whose URL already binds their own `page_param`. The engine used to APPEND (`…&pagina=1&pagina=2`) and a server binding the first occurrence then served page 1 for the whole walk — N pages emitted, one stored, `rc=0`. Fixed in `hp_url_set_param` and pinned by `hptest` "9f-bis"; the lint stays because 103 of 1,431 paged rows are that shape and their paging depends on the replacement being right |
| `tools/audit_page_two.py` | whether page TWO actually returns something different from page 1 — the one question no record count asks. Page 1 is the row's URL as written; page 2 is that URL with the row's own parameter advanced the way `hp_url_set_param` advances it. `SAME_AS_PAGE1` is THE finding (an upstream that takes a page parameter and ignores it answers every page with page 1: N pages emitted, one stored, `rc=0`), `REFUSED` carries a remedy classification, and `PAGE1_IS_ALL` is the benign majority. **`LOCAL_EGRESS` is a verdict about THIS ENVIRONMENT and never about a source** — see the note below on what the first run did to itself. Full run: `docs/page-two-2026-10-20.tsv` |
| `tools/discover_search_endpoints.py` | where a stale SEARCH path went, asked of the HOST rather than guessed: its own search form with the field names a pivot must send, its API/developer links, its declared sitemaps. Batch 42's and 46's lesson one level over. **Read, never gated, and a candidate is not a fix** — of the eight it found for B2's 44 rows that answered 200 with a plausible page, SIX ignore the query parameter (`docs/b2-path-stale-triage-2026-10-21.md`). Everything it finds goes through `--check-filter` first |
| `tools/audit_batch_emit.py` | rule 4 below: runs each MANIFEST row through the real binary and reads back `emitted N of M`. `--timeout S` moves the kill line; a run that hits it is **`SLOW`**, carrying its partial counts — unmeasured, not failed. **`--file-limit MB` is the OTHER kill line** (2026-11-12): it caps a run's writes through `tools/jo_ulimit.py`'s measured block size, a run that hits it is **`SIZE_CAPPED`**, and the verdict is necessary rather than cosmetic — this tool reads no database, so such a kill used to fall through to the FATAL `NO_RUN_LINE` and blame the batch for a limit the tool imposed. Each run gets a scratch DB from a warm template (it used to write the developer's live DB), and it exits non-zero on UNREGISTERED, UNPARSEABLE, NO_RUN_LINE or when nothing was measured |
| `tools/audit_registry_emit.py` | rule 4 **and** 4b for the whole REGISTRY, manifest or not — `--list-sources` is the source list, so nothing registered can hide. Measures emitted *and* stored, per run, against a fresh copy of a warm template DB. `--scheduled`/`--match`/`--only`/`--ids-file`, `--jobs`, `--timeout`, TSV out, `--resume`. A MAINTENANCE POD is reported `POD` and not run (2026-10-22): a collector whose name begins with `_` writes its own tables and nothing to `intel_items` by design, so the first registry-wide sweep reported eight of them — the embedding backfill, the translator, the camera stills lane, the vector indexers — as EMITS_NOTHING, which is this tool making the very confusion that verdict exists to expose. **`GATED`** is the same correction for a key-gated row (2026-10-23): it stores one `collector-status-notice` naming the env var it needs — rule 1's gated note — and until the database read mirrored the ENGINE's definition of a notice (`collector-%-notice` plus `collector-fetch-failure`, not a copied list of three kinds) the run line counted that row as a notice while this tool counted it as a RECORD, and the verdict was `SINK_MISMATCH`: "a collector emitting under another id, or a bug", about two rows behaving exactly as designed |
| `tools/audit-harness/pivot_sweep.py` | the ENTITY PIVOTS, which the scheduler never runs and the registry sweep therefore never executes: each row of `--list-pivots` called once through `--dispatch` under ASan + UBSan (`make sweep-san`), in its own process, against a fresh copy of a warm template DB, one call in flight per upstream host. JSONL out: the dispatcher's verdict and the numbers it was decided from, what the scratch DB holds, every sanitizer report by first in-tree frame. `rejudge` replays a recorded sweep through `osint_rejudge()` with no network and prints what changed; `run --probe-shapes` offers every unlabelled pivot that refused its sample eight entity shapes. Makes real requests and is not in `make unit`; its `--self-test` is in `make tools-selftest`. See "Pivot sweep under sanitizers" below |
| `make lint-sources` / `use-after-delete` | a `jo_sv()` string — a pointer INTO its cJSON tree — used after `cJSON_Delete()` of that tree. UNBASELINED: six when written (2026-12-04), all in a closing log line, two of them in SCHEDULED feeds that read freed memory at the end of every run; zero now. A narrow reader (one child-node hop, one alias, six lines, stops where control leaves), not an analyser |
| `tools/diagnose_emit_keys.py` | why a row emitted nothing, and which `title_keys`/`id_keys` fix it |
| `tools/cleanup_stale_uids.py` | the rows identity fixes left in an OLD database: a plain-key row whose qualified siblings now hold the same record (the keyqual collectors and FRA), and wayback_jp's captures from before digest+timestamp+URL. Reports by default. `--delete` removes, in one transaction, only rows whose replacement is proven to exist and that nothing references. `--self-test` runs it on a scratch DB (also from `make unit`) |
| `tools/dkan_sweep.py` | the DKAN method as a tool (batch 75): `probe` reads a portal's `/api/1/metastore/schemas/dataset/items` and asks each dataset's datastore once (declared count, columns, `record_number`); `manifest` writes the beats and a rejected TSV, keys every row on `record_number` under a validated ascending sort, and with `--page-bytes <probe TSV>` sizes each row's page to stay under 2.5 MB — a wide page is cut short under concurrency on these hosts and the cut is cached. Four CMS portals are built in (data.medicaid.gov is batch 76). `--stale-before <date>` gives a dataset last modified before it a 30-day interval; on a portal marked `app_stores` it rejects development, test and staging copies of application tables by name (`NON_PRODUCTION`) |
| `tools/wfs_sweep.py` | the WFS method as a tool (batch 77): `caps` sends each endpoint of a roots TSV one GetCapabilities; `probe` reads five features of each chosen type as GeoJSON and asks for features 3 and 4 by `startIndex` (then under `sortBy`), so a type that refuses an offset is known before a row is written; `manifest` writes the beats and a rejected TSV, sizes a page so its response stays near 32 MB (from the engine's own bytes per feature with `--page-bytes`, else the sample) with no bound on a run, places point layers (`lon_key`/`lat_key`), and with `--engine-refused` drops servers the engine could not read. `--self-test` is in `make tools-selftest` |
| `tools/wp_routes_sweep.py` | the WordPress method as a tool: `sweep` asks each host for its REST root (the homepage's `Link rel="https://api.w.org/"`, else `/wp-json`), its post types and one page of each collection, writing routes.tsv/probe.tsv; `manifest` turns probe.tsv into host-type beats and a rejected TSV. Hosts are normalised (`www.` dropped, one row per REST root) because `funq.jp` and `www.funq.jp` reached the same site and only `batch_exclusions.py` noticed |
| `./bin/japanosint --host-agents` | the per-host User-Agent table (`core/host_agents.def`) as the engine resolved it: host, agent kind, the agent string, and the extra headers an `HA_BROWSER` host gets. The probe reads the same `.def`, so what it prints is what both send |
| `./bin/japanosint --discover-feeds <sites> [--jobs N]` | RSS/Atom autodiscovery in C (`core/feeddisc.c`, `test_feeddisc`): reads each homepage's own `<link rel="alternate">` declarations (relative hrefs resolve against the URL asked for, so a homepage redirecting to a squatter's domain yields nothing), skips WordPress comment feeds, decodes `&amp;`, then fetches every feed through the engine's HTTP client — same agent, per-host overrides and pacing — and prints a TSV verdict per feed: `PASS`, `TAKEOVER_SUSPECT` (gambling/pharma phrases or an unexpected script in the item titles — a question for a human, not a verdict), `REGISTERED` (any source's portal or hp row URL), or the failure. No database |
| `tools/gen_hp_batch.py` | manifest → C, one table per beat, `--prefix`/`--batch` so batches never collide — but the batch NUMBER is yours to keep unique: main shipped a batch 32 while a branch was open with its own, both created `docs/verified-sources-batch32.tsv`, and renumbering the branch to 33 after the fact meant touching the manifest, both TSVs, the table, its array name and two batch citations that had landed in `lib/hpengine.h` and `core/hostgate.c`. Rejects duplicate opts, non-integer int opts, and an opt whose value **swallowed the next one** through a stray `\;`. **Its opt table is a THIRD place a new engine field has to be added**, and it is the one that gets forgotten: `page_resume` reached the engine and 533 rows of C without reaching here, so batch 46 — the first batch to need it — had every such row rejected as an unknown opt. `page_walk` had been missed the same way before it. When you add an `hp_source` field, add it to `STR_OPTS`/`INT_OPTS` in the same change |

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
**`SIZE_CAPPED`** (hit `--file-limit`; also unmeasured, and raising `--timeout`
cannot move it — the two kill lines want opposite knobs, see rule 1's note on
the 2026-11-12 SLOW re-read), `NEEDS_ENTITY`, `SINK_MISMATCH`.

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

### 4c. Two tools reading one manifest must read it the same way

`OSM_API_CHANGESETS_BLACKSEA` carried `interval=86400\;pagination_ok=…;interval=86400`.
`gen_hp_batch.py` resolved the duplicated key last-wins and generated correct C;
`audit_batch_reachable.py` resolved it first-wins, and reported a row that runs
daily as one that can never run (house rule 3). Seven tools read these
manifests and each brought its own parser.

There is now exactly one: **`native/tools/manifest.py`**. It does not resolve a
duplicate at all — it reports it, and every reader refuses to guess
(`gen_hp_batch.py` rejects the row, the auditors call it UNVERIFIABLE). It also
hands back the lines that LOOK like rows and are not, because "skipped" and
"checked and clean" used to be the same output.

Two more of the same family turned up in batch 33, both in
`tools/probe_hp_batch.py`, and both made it report a source DEAD that the
engine measurably handles — which matters more than the reverse, because the
probe is the tool that decides whether a row ships:

* its anchor regex was `href\s*=\s*["\']([^"\'#]+)["\']`, and that class stops
  at the `#` and then demands the closing quote right there, so an href
  carrying a fragment matched NOTHING. Every anchor in a PEP 503 simple index
  ends `...tar.gz#sha256=<64 hex>`, so `pypi.org/simple/requests/` scored 0
  anchors on a page holding 244 and came back UNPARSEABLE. hpengine reads the
  whole attribute and keeps them.
* its declared-`array_path` resolver walked dict keys only, so it understood
  neither `.` (the root) nor a path that crosses an array, and four live rows
  came back `PATH_UNRESOLVED`. `_resolve_array_path()` now mirrors `hp_path`
  and `hp_path_multi`.
* **and a THIRD of the same family, at the transport layer**: Python's
  `ssl.create_default_context()` refuses handshakes the ENGINE completes.
  `yamaguchi-opendata.jp`, which carries 24 registered CKAN rows, answers
  `TLSV1_ALERT_INSUFFICIENT_SECURITY` to the default context and **HTTP 200 at
  `DEFAULT@SECLEVEL=1` with verification still on**, while the engine stores
  102 records from it across 3 requests. So the host is alive and only the tool
  could not see it. **`tools/jo_tls.py` is now THE context** for this
  directory, for rule 4c's reason — two copies of a thing diverge — and it
  ASSERTS that verification and hostname checking stay on, because lowering a
  cipher security level is a different act from skipping verification and must
  not become it.

  The historical cost of that strictness was then measured rather than assumed:
  eight batch-reject files name a TLS refusal, 51 candidates between them, and
  all 51 were re-asked (`docs/tls-rejects-revisited-2026-10-20.tsv`). **21
  alive, 30 still failing — and the cost to the registry is ZERO**: 20 of the
  21 are the `kkj.go.jp` corpus this session re-registered properly anyway, the
  21st serves five posts titled "Sample post5" from a demo WordPress install,
  and the 30 fail certificate verification for the engine too (measured on
  six: IODA x3, Dataverse UCLA, NADA Nepal, NI MARENA, each `rc=-1` with a
  fetch-failure record). Worth both numbers: the defect was real and was
  mislabelling 20 live registered rows as dead, and it had cost no source its
  place.

  **And that "30 still failing" was wrong about 24 of them, because it read one
  MESSAGE as one cause** (2026-10-21,
  `docs/tls-intermediates-2026-10-21.md`). `unable to get local issuer
  certificate` does not say the certificate is untrustworthy; it says no client
  here could find the certificate that SIGNED it. A public CA signs a leaf with
  an intermediate and the server is supposed to send that intermediate too —
  nine hosts send only the leaf, and neither OpenSSL nor libcurl will go and
  fetch the missing link, which is why a browser accepts the same page. The
  link is public and the leaf itself names it, in its AIA `CA Issuers`
  extension. Seven distinct intermediates, each verified against the SYSTEM
  root store before it was kept, now live in
  **`native/data/tls/extra-intermediates.pem`** with their provenance, loaded by the
  engine (`core/catrust.c`, through `CURLOPT_SSL_CTX_FUNCTION`) and by the
  tools (`tools/jo_tls.py`). Measured through `http_request()` itself: **nine
  of nine hosts go from `rc=1 status=0` to HTTP 200**, and the 24 candidates on
  them re-probe 24 of 24 PASS.

  **It cannot widen trust, and that is structural rather than promised.** Every
  entry is an intermediate — signed by another CA, never self-signed — and
  OpenSSL accepts a chain only when it ends at a self-signed certificate that
  was already trusted (`X509_V_FLAG_PARTIAL_CHAIN` is not set). So an entry can
  COMPLETE a chain and never ANCHOR one. `tests/unit/test_catrust.c` fails the
  build on a self-signed, expired or unchainable entry, checks the
  self-signed discriminator against 50 real roots so it cannot pass vacuously,
  and all three refusals were confirmed by hand rather than assumed.

  So: **read the TLS error, not the word "TLS".** "No local issuer",
  "expired", "hostname mismatch" and "self-signed in chain" are four findings
  with four remedies, and only one is about a certificate we should not trust.
  Of the original thirty, 24 were a missing intermediate, 2 re-point to another
  name (`www.ip.kyusan-u.ac.jp` → `www.kyusan-u.ac.jp`; `matrix.kde.org`
  delegates to `kde.modular.im`), 1 was this container's own egress, 1 was the
  already-refuted Yamaguchi 409, and **2 are genuinely unreachable** — an SNI
  mismatch at `dataverse.openscholar.org` and `nesstar.statssa.gov.za`, which
  only not checking the hostname would reach.

  **BUT CHECK WHOSE CERTIFICATE YOU ARE LOOKING AT FIRST, BECAUSE IN A PROXIED
  CONTAINER IT IS NEVER THE UPSTREAM'S** (2026-10-25). The AIA method above —
  read the leaf's `CA Issuers` extension, fetch the missing intermediate,
  verify it against the system root store — assumes the leaf on the wire is the
  publisher's. Here it is not. Measured with `openssl s_client` against six
  hosts including three that work perfectly (`github.com`, `laws.e-gov.go.jp`,
  `catalogue.dataspace.copernicus.eu`): **every one presents a certificate
  issued by `O = Anthropic, CN = Egress Gateway SDS Issuing CA (production)`**,
  and the proxy's CA is in the trust bundle (14 Anthropic entries of 148 in
  `/root/.ccr/ca-bundle.crt`, which is also why its own status reports
  `bundleCoversEveryHost: true`). TLS terminates at the egress gateway for
  every host, so the upstream's real chain is not observable from this
  container at all.
  So a `no_local_issuer` reading taken HERE is about the chain the gateway
  presented, never about the publisher's own, and following D1's remedy from
  such a reading would add intermediates that have nothing to do with the
  cause — a confident wrong fix, in the one area of this tree where a wrong
  certificate is worst. It does not retract D1: those seven intermediates were
  each verified against the system root store and took nine hosts from
  `rc=1 status=0` to HTTP 200, which is a measurement. It bounds it. The seven
  rows the complete sweep's re-read reported as `no_local_issuer` — five
  `sci-gwosc-*` on one host, plus `apdrc.soest.hawaii.edu` and
  `nhgeodata.unh.edu` — are therefore **unmeasured from here**, not diagnosed.
  Before trusting any TLS cause, run one `openssl s_client` against a host you
  know works and read the issuer.

  **THE ENGINE NOW TELLS THEM APART, which was open item D1-bis** (2026-10-23).
  The disclosure used to read "the request failed at the transport level",
  which is the paragraph above's own lesson un-learned at the one place a
  reader meets it: 24 of 30 hosts were a fixable missing intermediate and
  nothing in the record said so. `http_last_tls_cause()`
  (`core/httpclient.{c,h}`) names nine causes — `no_local_issuer`, `expired`,
  `not_yet_valid`, `hostname_mismatch`, `self_signed`, `revoked`,
  `unrecognized_name`, `handshake`, `other` — and both fetch-failure records
  (hpengine's and `core/scheduler.c`'s, since rule 1's "look for the other
  copies" applies here too) carry `tls_cause`, `tls_detail` and a cause-specific
  `remedy`. Three things about it are deliberate:

  * **the discriminator is OpenSSL's own verify result**
    (`CURLINFO_SSL_VERIFYRESULT`, an `X509_V_ERR_*` code), not the message
    text, because a reworded or translated libcurl string would silently
    reclassify every host. The text is read ONLY where there is no verify
    result — a hostname mismatch arrives that way on some backends — and
    `test_http_tls_cause.c` pins that the verify result wins when the two
    disagree;
  * **a handshake refused before any certificate was judged is not a trust
    finding** and must not be reported as one, so `CURLE_SSL_CONNECT_ERROR`
    with nothing to go on is `handshake`, whose remedy points at
    `tools/jo_tls.py`'s cipher security level rather than at a certificate;
  * **`unrecognized_name` is named apart from `handshake` although libcurl
    reports both as CURLE 35**, because the remedies are opposite. Measured
    2026-10-23: the two "genuinely unreachable" hosts above both answer
    `tlsv1 unrecognized name` — OpenSSL alert 112, the server saying it does
    not serve that hostname at all — and no cipher or trust change reaches
    that. A remedy that names a knob which cannot move is worse than none.

  The `[http]` log line now carries libcurl's own sentence
  (`CURLOPT_ERRORBUFFER`) beside the class, because `curl_easy_strerror` gives
  "SSL peer certificate … was not OK" where the buffer gives "unable to get
  local issuer certificate". The nine causes' labels and remedies were checked
  against the real messages on the wire the same day (badssl.com's expired,
  wrong-host, self-signed and untrusted-root hosts, plus the two SNI hosts).

* **OVERTURNED — kept as the record of a removal that did not stand** (see the browser-profile paragraph under rule 1: `FAA_REGISTRY` and `US_FAA_AIRCRAFT_REGISTRY` are registered again, on an `HA_BROWSER` line). **`registry.faa.gov` is gone, and the measurement is why.** Three rows read
  it — `US_FAA_AIRCRAFT_REGISTRY`, `FAA_NNUMBER_REGISTRY` and `FAA_REGISTRY`
  (a bespoke collector in `collectors/sources/vehicles_world.c`) — and all
  three are removed as of 2026-10-21. One request per agent that day: the
  engine's `JO_USER_AGENT` 403, the same agent with `feed collector` stripped
  403, `curl/8.5.0` 403, **`JapanOSINT/1.0` alone 200**, no User-Agent at all
  200. So it is neither a one-word token filter nor a block on identifying
  ourselves: it refuses an agent that carries a parenthetical contact route.
  **Main's own remedy for a 403 was then tried here and refused too**: the
  `Mozilla/5.0 (compatible; JapanOSINT/1.0; +…)` header that recovered 491
  wall-blocked rows answers **403** on both faa.gov paths (measured
  2026-10-21), so this removal does not rest on one agent having been tried.
  Recovering those rows would mean dropping our contact route for that host,
  which is the one thing `core/httpclient.c`'s UA_OVERRIDE table is not for —
  and that table's own comment had already declined to list the host for a
  weaker version of the same reason. Three sources removed rather than left
  registered and failing every run.

Unifying the parser immediately found three live defects of the same family, where a
stray `\;` escaped the separator and the following opt was swallowed into the
previous VALUE — shipped into committed C as
`.date_keys = "exchangedate;pagination_ok=start/end are a DATE range…"`, a
`.detail_key` that names no field, and a User-Agent header with 130 characters
of prose glued to it. `gen_hp_batch.py` now rejects that shape by name.

Engine subtleties worth knowing before writing a row:

* `page_start`'s unset value is 0, which is also a legitimate first page. Set
  **`page_zero_based=1`** for a 0-based API — otherwise the engine coerces the
  start to 1 and silently never fetches page 1.
* **`page_size` makes `page_param` an OFFSET.** Declare it only for offset
  parameters. On a page-NUMBER API (`page`, `pageNo`, `PAGENO`) it requests
  pages 1, 1+N, 1+2N … and drops N−1 of every N pages with the run green.
  83 shipped rows were in that state until 2026-10-05; `AP19_CN_SZSE_LISTED`
  stored ~160 of 2,904 listings. Put the page size in the URL instead.
  `make lint-sources` now fails the shape (`page-size-on-page-number`), and
  on the merge with main it caught 97 more that batch 36 had shipped the
  same day: every World Bank (`per_page`) and Socrata `views.json` (`limit`)
  row. `US_SOCRATA_CAMBRIDGEMA` stored 100 datasets and reported "emitted 100
  of 100 available"; without `page_size` it stores 446. An
  API whose `page` really is a record offset (MapRoulette) says so with a
  `page-offset-ok: <measurement>` marker in the row. And check where a
  page-number API STARTS: a 0-based one (Spring, DSpace) needs
  `page_zero_based=1`, or the walk goes page 0 → page 2.
* **A file re-published under a new name each edition** (monthly attachment
  ids) is not a static `url`: declare **`index_url`** (the landing page) and
  **`index_href_must`** (a substring of the right link). The engine follows it
  every run, and the generator and probe accept both. Batch 32's Niigata
  register 404'd three days after shipping without it.
* **Never freeze a date into a URL.** `{date}`, `{date-7d}`, `{date-1m:%Y%m}`,
  `{date:@ms}`, main's `{date:%Y%m%d:-2}` and `{ago:N}` (lib/datetok.c — one implementation for hp rows AND the VJSON
  fleet's `vsrc_url_dates`) render in UTC+**`tz_minutes`** (540 Japan, 480
  China). **`date_back=N`** steps the date back when the first page is a 4xx
  or empty (weekends, holidays, not yet published), in units of
  **`date_step`** (d/w/m/y — `y` for EPA's TRI reporting year). 43 rows had a
  window frozen at authoring and re-fetched the same past week forever. A
  dated file whose ROWS carry no date (SHFE's daily kx, SZSE margin) re-keys
  every day onto yesterday's uids: **`date_field=<name>`** stamps each record
  with the rendered date (after any step back) so `id_keys` can include it.
* **JSONP is unwrapped automatically** (`cb(…)`, `null(…)`, `(…)`, `)]}'`).
* **A page that lives in a POST body or a URL path** is `{page}` / `{offset}` /
  `{offset1}` / `{offset_end}` / `{size}`, re-expanded every page in the url
  AND the body (EPA Envirofacts: `rows/{offset}:{offset_end}`). A body with a
  literal `"page":1` reads page 1 forever: four pivots did, 40 records each.
* A failure on the page AFTER a short page (fewer than `page_size` records) is
  the upstream's end of data, not a truncation; later pages get 5 retries.
* **`page_delay_ms=N`** paces a walk (a pause before every page after the
  first) for a firewall that answers a burst with 403: the Palace Museum's
  blocked us after 31 of 9,300 pages.
* **A register published as an HTML table** is `mode=html` +
  **`table_must=<caption or header text>`** (`table_index`,
  `table_skip_rows`): every row becomes a record keyed by its header cells
  (lib/htmlparse.c `html_table_parse` + hp_run_table; colspan/rowspan,
  entities, nested tables handled; the row's first link is `link`). Before it,
  html mode read anchors only, and ~20 tabular registers were rejected.
* **A bare root array must be DECLARED: `array_path=.`** is the document
  itself. With no `array_path` the engine picks the densest array of OBJECTS,
  which is not the root as soon as a root record carries a longer nested array
  of its own. hex.pm returns 100 packages per page, each with its own
  `releases` list, so on a 60-page walk the engine mined `[33].releases` (133)
  over the root (100) on 34 of the 60 pages: 9,643 records emitted where the
  pages hold 6,000, keyed on a field the release entries do not carry, 2,881
  collapsing at the sink. It is disclosed — a `collector-shape-notice` naming
  the array mined and the runner-up — but a notice is a row in the database,
  not a build error, so a row nobody reads after its first run keeps doing it.
  Six rows in batch 33 were that shape. `hptest` pins both halves, the hijack
  and the fix.
* **An array of bare JSON STRINGS is a record set** — `title_keys=value`,
  `id_keys=value`. `hp_json_flat()` maps a string WITH CONTENT to
  `{"value": "<the string>"}`; the `empty` counter is for a NULL, a number or
  an EMPTY string (the trailing newline of a CSV), which is what the comment
  beside it is about. Four live sources — the Microsoft Container Registry
  catalogue, NuGet's flat version list, and the complete Packagist and pub.dev
  name lists — were written off in `docs/rejected-sources-batch34.tsv` on that
  comment read as a capability claim, and all four store exactly what they
  emit (3,851 / 86 / 464,521 / 91,388). **A capability claim read off a comment
  is not a measurement**, and the measurement is one `--run` away.
* **`mode=ndjson`** (`HP_NDJSON`) for one complete JSON value per line, no
  enclosing array and no commas — the shape `index.golang.org/index` and
  `index.crates.io` publish. Declared `json` the body dies at line 2 and the
  row emits nothing forever; declared `csv` every line is one unqueryable
  cell, which is the mistake `IANA_LANGUAGE_SUBTAGS` made. It works by
  rewriting the lines into ONE array and handing that to the JSON path, so
  every key list, the collision guard, detail hops, caps, paging and the
  disclosure notices apply unchanged. A line that is not valid JSON is a LOST
  RECORD, counted into `malformed`, reported in the run line and disclosed as
  a truncation notice. Note the parse is `require_null_terminated`: plain
  `cJSON_Parse` accepts `{"a":1} oops` and copying that line's text into the
  array then poisons the whole array, taking every good line down with the
  one bad one.
* **A CONTAINER'S OTHER MEMBERS ARE RECORDS TOO: `xlsx_sheet_all = 1` and
  `zip_all_entries = 1`** (2026-10-22). One fetch buys the whole container and
  the engine was reading one thing out of it — the same shape twice, found while
  closing open item B2's long tail:
  * PMDA publishes its annual drug approvals as ONE WORKBOOK WITH ONE SHEET PER
    MONTH, and a new sheet appears every month, so a row pinned to a sheet name
    goes stale in weeks and a row pinned to index 0 reads May for ever. Neither
    failure shows in a record count. `xlsx_sheet_all` reads every sheet, each
    with its OWN header row — which matters because the two sheets of one
    workbook can have different geometry, as the ECB's do.
    `JP_PMDA_NEW_DRUG_APPROVALS` stores 95 of 95, the sum of its four sheets'
    data rows exactly.
  * The Assemblée nationale publishes its written questions as 19,165 JSON
    documents inside one 50 MB ZIP, so `zip_first_entry` was 19,164 records
    dropped — **and the engine's own `zip-extra-entries` notice had been saying
    so for as long as the row existed**, offering remedies ("a named-entry read,
    or one row per member") that do not reach 19,165 members. A notice nobody
    acts on is not a disclosure. `zip_all_entries` (HP_JSON / HP_NDJSON only,
    because concatenating CSV members would read the second header as a record)
    reads every member, one inflate at a time: `FR_AN_QUESTIONS_ECRITES` stores
    19,165 of 19,165 in one request. `lib/zipread.c`'s named and indexed lookups
    are ONE central-directory walk, not two.

  Both file a notice naming a member they could not read, and the records of
  every member land in ONE page so the collision guard sees the whole container.
  The row's `id_keys` must be unique across the whole container, not within one
  sheet or member. `hptest` 50–50e and 51–51c.

  **And looking for them found the old path lying.** HP_XLSX's single-sheet
  failure set `out = -1` under a comment calling it an honest failure, and
  `out = st.emitted` three lines below overwrites every mode driver's return —
  deliberately, so a later page's failure cannot erase the earlier pages' count.
  So a workbook that would not convert AT ALL reported `rc=0 records=0`. The
  run's own `hard_error` flag is what survives a mode driver's return value;
  `hptest` 50e fails under the old line.
* **`row_header_path` keys a JSON TABLE by name** (2026-10-21). Eduskunta's
  `avoindata` API and the Austrian Parliament's filter API both answer with an
  array of ARRAYS and put the column names in a sibling array, and the engine
  flattened such a record POSITIONALLY — so a row would key on positions whose
  meaning the upstream can change silently. It is the `csv_no_header` shape in
  JSON clothing. Name the sibling (`row_header_path = "columnNames"`) and the
  cells are named; a cell past the header's end keeps its positional name rather
  than being dropped. `hptest` 49–49f.
* **`next_path` takes a `$last` segment** — the final element of an array —
  for an upstream whose cursor is the last record's own field rather than
  anything in an envelope. The Go module index publishes no next link at all
  and pages by `since=<the Timestamp of the last record it gave you>`, and no
  numeric index can name that element because the array's length is not known
  when the row is written.
* **`{ago:<seconds>}`** expands to RFC 3339 UTC of (now - seconds), the one
  token not derived from the entity. It is for an upstream whose only ordering
  is "everything at or after this instant", with no reverse order and no
  `latest`: the Go index is append-only from 2019-04-10, so a row without the
  anchor walks forward from 2019 on every run, emits 40,000 records an hour
  and never reaches today. `since={ago:7200}` makes the same row the live
  publish tail. **Check this when a feed's URL has no entity token and its
  interval is short** — a source that emits plenty and tells you nothing new
  is as invisible as one that emits nothing.
* An **INCLUSIVE cursor** repeats one record per page boundary (the Go index
  hands back page N's last record as page N+1's first), and the sink collapses
  it as the byte-identical duplicate it is. Do not widen `id_keys` to "fix" a
  `stored` that is a handful short of `emitted` on a cursor-paged feed —
  measure the upstream first.
* **A later page that fails is disclosed, not a quiet end** (2026-10-06,
  `hp_later_page_cut`). After a SHORT page any failure is the end of data.
  Otherwise transport errors, 3xx/304, 401/403/407, 408, 429, 5xx and an
  unreadable 200 always mean the walk was cut short, and other 4xx do when the
  upstream showed more (its total, a next link, a full previous page). A cut
  walk files a truncation notice naming `failed_page`, `failed_page_status` and
  `failed_page_url`; VJSON, geojson and `pw_walk` name the same three. A
  row-declared conditional header goes on page 1 only.
* **A detail hop carries the row's headers** (token, UA, Accept), minus the
  POST body's content type. It used to carry none, so a header-authenticated
  row stored `_detail_error` on every record (PY_AIP: 500 without, 200 with).
* **A detail hop that answers HTML** is `detail_html_kv=1`: the record page's
  label/value cells merge under `detail.` — every cell with a non-empty
  `data-label` (the accessible responsive-table pattern; an EMPTY data-label
  is the visible label column and is skipped), and a `<th>` paired with the
  `<td>` after it. A repeated label is indexed (`Expiration Date.1`), never
  overwritten; a page with no such cells is `_detail_error` on the record.
  Opt-in, because navigation tables are cells too. Without it an HTML detail
  body is "not JSON; nothing merged", which is why the FAA owner search
  stored a summary row and no registration. `hptest` 41 pins it.
* **XML records keep every field**: repeated children are indexed (`name`,
  `name.1`, `author.1.name`), text beside children is `<key>.#text`, and
  whatever the depth (32) / field (`HP_MAX_PROPS`) bounds keep out is counted
  into `_fields_dropped`. **An HTML link takes its strongest label** (own text
  > image alt > borrowed text, a label that contains another is kept), the
  others the page gave it land in `other_labels.N`.
* A row that declares no paging does ONE request. **`page_walk=1`** (HP_JSON
  only) walks it the way a VJSON collector is walked instead — the server's own
  next link, else the cursor its declared page size pairs with, advanced while
  pages come back full — through `jsonlist_next_page()` in `lib/jsonlist.c`,
  the one copy of that decision. The 322 batch-16/17 rows moved onto hpengine for
  their detail hops (`collectors/gen_detail_hop_upgrade.py`) carry it so they
  did not trade their later pages for the second hop.
* **`page_walk` moves only a cursor whose page-size sibling it KNOWS**
  (`PAGERS` in `lib/jsonlist.c`: `rows`/`start`, `limit`/`offset`,
  `per_page`/`page` …). `count`/`start` — the GOV.UK Search API's pair, also
  J-STAGE's and CiNii's, with WFS 2.0's `startIndex` as the alternate — was
  not in it until 2026-10-20, so six GOV.UK rows declaring `page_walk=1` AND
  `page_resume=1` read ONE page of three records a run, and cycled nothing,
  because a one-page walk "completes". The ceiling audit had said so
  (`pages_read 1` against `pages_needed 44,885` for the employment-tribunal
  row) and it read as a row waiting for its cycle. Measured after:
  `uk-govuk-search-cma-cases` resumes at `start=60`, then `start=120`; the
  six are at `count=100` with an ascending sort now. **A walk that reads
  exactly one page of a declared size deserves one look at that table.**
* **And `jl_declared_size()` used to consult a SECOND list that
  `jsonlist_next_page()` never walked — so "the engine knows this size" and
  "the engine can move this size" were two different facts that read as one.**
  `PAGERS[]` pairs a size spelling with a cursor and is the only list the walk
  iterates; an `EXTRA[]` list held the spellings "that have no cursor sibling
  this walk can move, because 'the page came back exactly full' is evidence of
  more data whether or not we know how to ask for it". A row whose size sat
  there made ONE request per run, forever, and disclosed the full page as
  truncation — honest, and the data past page 1 never fetched.
  `resultRecordCount`/`resultOffset` (ArcGIS REST) and
  `maxFeatures`/`startIndex` (WFS 1.x) are PAGERS families as of 2026-10-25,
  measured one URL per host first (`resultOffset=0` against `=2`, bodies then
  feature ids: disjoint on 47 hosts, overlapping on 4, ignored on 4, refused on
  5 — `docs/arcgis-resultoffset-probe-2026-10-24.tsv`), and EXTRA is empty and
  gone. **The lesson is not the two entries, it is how badly the population was
  mis-read before it was counted.** 659 scheduled rows declare one of those
  sizes, and the first pass concluded all 659 therefore read one page. They do
  not: 351 are hpengine rows that declare `page_param=resultOffset` themselves,
  300 are VGEO rows walked by `geojson_emit_paged()` — which is not
  `jsonlist_emit_paged()` and already advances `resultOffset` on ArcGIS's own
  `exceededTransferLimit` — and **three** rows reached the table. Those three
  were each reading a single page: two VJSON rows asking for
  `resultRecordCount=1` of 6,072 and of 29,208 records, and the one
  `page_walk=1` row asking for 2. So **read the row's own opts and its
  CONSTRUCT before concluding anything from its URL**: a size parameter says
  what the row asked the server for, never which engine will walk it.
  `tools/audit_url_limits.py` tells its reader to discount `--generated`
  because "the `vsrc*` fleet pages through `jsonlist_emit_paged()` at the macro
  level"; that is true for a size in PAGERS, was false for one in EXTRA, and is
  false for a VGEO row either way. **"The macro pages for it" is a claim about
  the PARAMETER and the CONSTRUCT, not about the macro.**
  Full re-derivation, both of its own defects included:
  `docs/jsonlist-nonadvanceable-page-size-2026-10-24.tsv`.
* **An offset walk needs a stable sort, and the sort field is the layer's to
  declare — across 639 ArcGIS layers the object id has TWELVE spellings.**
  `OBJECTID` 323, `ObjectId` 67, `FID` 49, `objectid` 35, `ESRI_OID` 7, `OID`
  6, `OBJECTID_1` 4, `fid` 2, plus `OBJECTID_12_13`, `OBJECTID_12`, `ObjectID`
  and `RowID`. A batch writing `orderByFields=OBJECTID` would have been wrong
  on 35% of them, and a wrong field name is an ArcGIS ERROR — it turns a row
  that reads one page into a row that reads nothing, which is worse than the
  bug being fixed. The layer publishes the answer (`<layer>?f=json` →
  `objectIdField`, `advancedQueryCapabilities.supportsPagination` /
  `supportsOrderBy`, and `maxRecordCount`, above which ArcGIS clamps silently
  so every page comes back short and a walk reads a short page as the end of
  the data). 110 layers publish no `objectIdField` key at all and **all of them
  declare one by TYPE** (a field whose `type` is `esriFieldTypeOID`), so the
  count of unsortable layers is zero — asking the second question is the
  difference between 110 "cannot be fixed" and 110 fixable.
  **And prophylaxis is not a repair.** 122 rows page by offset with no order
  clause; one row per host, four requests each, object ids compared, measured
  **ALREADY_STABLE on all 15 hosts that have a seam** (unsorted overlap 0 of
  50) with the sort accepted and honoured everywhere and **0 records
  recovered**. Adding the clause is still what this file asks for and it is
  free, but it must not be reported as data recovered. One honest limit on that
  reading: those requests completed in 10 s, and a collision on an unordered
  index grows with walk DURATION (below, rule 4b), so a fast probe is the fast
  case and cannot clear a walk that takes minutes.
* **The page ceiling is one number with one knob: `jo_page_max()`, 20, under
  `$JO_PAGE_MAX`** (`lib/pagewalk.c`). It was three, with two numbers and two
  knobs, one of which did not exist — `pagewalk.c` 20/`$JO_PAGE_MAX`,
  `jsonlist.c` 20/`$JO_JSONLIST_PAGE_MAX`, and `hpengine.c` **10 with no
  variable at all**. So `JO_PAGE_MAX=50` raised the generated fleet, silently
  did nothing for `page_walk` rows, and could not move a row that declares its
  own paging at any value. That third group is the largest: 1,919 scheduled rows
  declare `page_param`/`next_path`/`{page}` with no per-row `page_max`, and
  stopped at ten pages on a constant none of them mentions.
  `JSTAGE_CORPUS_BULK` went from 1,000 records to 2,000 on the unification, and
  its own notice had been saying `declared_max_items: 20000` the whole time.
  The legacy variable still works, so an operator who set it is honoured rather
  than ignored. Twenty-two comments in 14 collector files cite measurements made
  under "the default 10-page ceiling": those are dated records, not claims about
  today.

  **`$JO_PAGE_MAX` is the operator's brake and reaches a row that declares its
  own ceiling — in both directions** (fixed 2026-10-22; it is one function,
  `jo_page_max_for(declared)` in `lib/pagewalk.c`, called by `pagewalk.c` and
  `hpengine.c` alike). It did not until that day: `hpengine.c` read
  `s->page_max > 0 ? s->page_max : jo_page_max(NULL)`, so the variable decided
  only what a row WITHOUT a ceiling got, while `hpengine.h`'s own comment said
  `page_max` was "raised or lowered for the whole tree by `$JO_PAGE_MAX`" and
  `pagewalk.c`'s `pw_page_max` implemented exactly that for its rows — **a
  capability two headers claimed and one of the two engines did not have**, the
  unification of the three ceilings having missed the DOWNWARD direction.
  It cost a whole run once (an attempt to shrink
  `JO34_FDSNEVT_SERVICE_SCEDC_CALTECH_EDU`'s declared 200 pages to 5 read
  **80 pages** before the clock stopped it, 2026-10-21) and, worse, it silently
  defeated `tools/audit_page_ceiling.py`, whose entire shallow-probe design is
  to bound a run by setting this variable: all 669 rows that cycle declare a
  `page_max`, so a probe whose flag said 3 pages would have walked up to 200
  per row. That is why the 114 SLOW verdicts of 2026-10-12 are SLOW. `hptest`
  40f pins the brake, the resume position it leaves behind, and the unset case.
* **The ceiling is now MEASURED across every paged scheduled row**
  (2026-10-12, `docs/measured-page-ceilings-2026-10-12.tsv`): 2,137 rows,
  3-page probe. 1,111 COMPLETE, 534 `CEILING_UNKNOWN` (the upstream publishes
  no total, so only a full walk can size them), 282 `CEILING_DECLARED`, 114
  SLOW, 89 `FETCH_FAILED`, 7 EMPTY. **149 declare a total needing more than 20
  pages**, and they split on cost, which is the whole decision:
  * **60 rows need ≤200 pages** — a per-row `page_max` completes them at a
    sane request count. Done, with the measurement in each comment: 634,915
    declared records against 148,840 the 20-page default reached, so **486,075
    recovered**. `BGS_LANDSLIDE_INDEX` 2,000 → 18,698 (its whole total);
    `CMS_NURSING_HOME_PROVIDER_INFO` → 14,690.
  * **89 rows need more than 200**, up to 55,971 pages for a 5.6-million-item
    STAC catalogue, and 1.93 BILLION declared records between them. Raising
    `page_max` there is not exhaustiveness, it is tens of thousands of requests
    per run against one host. **81 of them now read their collection over a
    CYCLE** — see `page_resume` below; the other eight are named there.
* **`page_resume = 1` reads a collection over a CYCLE**, one ceiling's worth a
  run, instead of re-reading its first pages forever. The walk starts where the
  last run stopped and stores where this one stopped; when it reaches the end
  the position is CLEARED and the next run starts over. This is what
  `collectors/sources/wayback_jp.c` has always done by hand (mhlw's 2,064-page
  index over ~207 daily runs); it is now a field, so 81 rows got it without 81
  hand-written collectors.

  The position is a URL — the one the engine would have requested next — so
  `page_param`, `next_path` and `page_walk` all resume from one stored string.
  A URL is NOT enough on its own for `page_param`: the next page is computed as
  `page_start + (page+1)*step` from the ROW's url, so a run resumed at
  `offset=4` with `page_start` still 0 asks for `offset=2` next and walks
  BACKWARDS over ground it covered, every page full and the run green. The
  engine reads the number back out of the stored URL for that reason.

  Persistence is NOT in the engine: `lib/` holds no database code (hptest links
  `lib/hpengine.c` with no sqlite3 at all), so the position crosses the ABI as
  `source_ctx`'s `resume_in` / `resume_out`, and `core/scheduler.c` keeps it in
  `source_sched_state.resume_token`. That also makes the mechanism available to
  every collector rather than to one engine.

  Measured live, three mechanisms, two runs each against one database:
  `BGS_ONSHORE_BOREHOLE_INDEX` (next_path) 300 → 600 distinct rows,
  `IA_COLLECTION_ARCHIVETEAM` (page_param) 1,000 → 2,000,
  `gleif-lei-filter-lapsed` (page_walk) 20 → 40. `hptest` 40–40e pins the
  cycle, the clearing, the backwards-walk trap, and all three refusals.

  **It is refused, with a line on stderr, for an ENTITY run** ("what do we have
  on X" must answer from the start of X's results, not page 37 of the last
  entity asked about — the scheduler also passes no position on a pivot run),
  for a `{date…}`/`{ago…}` row (a stored URL would pin one day forever; those
  rows already walk forward by date), for a `{page}`/`{offset}` token in the
  path or body (the position is not readable back out of the URL), and for a
  stored position whose HOST is not the row's own — a reading position moves us
  through a collection, never to another server.

  **Two things a cycle does not fix, and what each got instead (2026-10-20).**
  Five ELIA grid rows ran every 900–3,600 s over millions of quarter-hourly
  points, where a cycle would blind them to the current grid for days: four
  now carry a **date window** sized on their MEASURED publication lag
  (`where=datetime>=now(days=-5)` for wind, whose newest record was 41 hours
  old when read; 48 hours for asset loading, published ~14 hours behind in
  ~6,000-record days; three days for recent generation and for the system
  imbalance) with `order_by=datetime desc`, 100 a page and a `page_max` that
  holds the window. Engine readings the same day: asset loading 7,003 / 7,003
  in its 48 hours, recent generation 2,115 / 2,115 in its three days; the wind
  and imbalance windows were validated by direct reads (2,068,300 total and
  212 in-window records respectively) because opendata.elia.be refused the
  engine's two attempts from the measuring environment, as it refused nine
  requests in ten all day — a reading of that path, not of the rows. One of
  the five was not truncated at all: **`ods045` ENDED
  in May 2024** (newest record 2024-05-21, total unchanged between audits) and
  the row had re-read its first 150 points of 2019 every 15 minutes for 17
  months — it reads the successor `ods134` now, 212 records in its three-day
  window, measured. The fifth, `ods147`, was not the dataset its row said it
  was (2026-10-21): the row called it a renewable intraday forecast; its own
  metadata — the first answer the host gave in two days — titles it "System
  imbalance forecast next quarter hour (near real-time)", one record a
  MINUTE since 2023-10-06 (1,437 in the last day, 1,576,655 in all), time
  field `predictiontimeutc`, which is why `datetime` was "Unknown field".
  It is now the deliberate pair `ELIA_SI_FORECAST_NEXT_QH` (the last six
  hours newest first, every 15 minutes: 359 of 359 stored across four pages)
  and `ELIA_SI_FORECAST_NEXT_QH_HISTORY`, the whole series — and because the
  records endpoint caps `offset` at 10,000, an offset walk could never reach
  past the first 10,000 of 1.58 million, so the history row is a **keyset
  cursor**: `order_by=predictiontimeutc asc` with
  `next_path=results.$last.predictiontimeutc` spent through a `next_tmpl`
  whose `where=predictiontimeutc>date'{v}'` asks for everything strictly
  after the last record (the Go-module-index shape), 100 pages an hour under
  `page_resume=1`. Measured: 10,000 of 10,000 in 77 s, 2023-10-06T12:57 to
  2023-10-13T11:36, the resume URL stored; the second run resumed from that
  URL and stored the next 10,000 (to 2023-10-20T10:32) — 20,000 distinct
  rows over two runs against one database, no overlap, 72 s each. About a
  week per cycle against 1,440 new records a day. **And the same question
  asked of every ODS row the next day** (2026-10-22,
  `docs/measured-ods-titles-2026-10-22.tsv`: 237 datasets, 118 titles read,
  124 unanswered through this path, 3 gone and removed) caught the row
  re-pointed two days earlier: `ELIA_SYSTEM_IMBALANCE` had been moved onto
  ods134, whose own title is "Imbalance prices per quarter-hour"; the
  one-minute successor of ods045 is ods126 ("Current system imbalance
  (Historical data as of 22/05/2024)", 1,271,520 minutes, a day behind),
  and ods134 is `ELIA_IMBALANCE_PRICES_QH` now. A repair made from a
  dataset's FIELDS is still a guess about its subject; the title is one
  request. The
  `/exports/csv` route (the whole dataset as one ~210 MB stream, read to three
  rows) is the other complete read; the cursor was chosen because a cut walk
  resumes where it stopped and a cut export starts over. **A row's name is a
  claim about its dataset too — read the metadata endpoint once**, and
  **before windowing a row, read its newest record: a frozen series looks
  exactly like a truncated one from the count alone.** The two GOV.UK report
  searches (MAIB, RAIB) were not a window problem but the `count`/`start`
  pager above: at `count=100` each reads its whole register in 12 / 7 pages.
  And `PLOS_RECENT` — 417,719 records against a 20-page ceiling —
  deliberately does NOT cycle: its name, tags and `publication_date desc` sort
  all say recency is the point, and a cycle would cost it exactly that.
  `PLOS_CORPUS` is the second row that note asked for: the same query with
  `publication_date asc,id asc` and `page_resume`, 418,125 articles over a
  daily cycle (2,000 a run, resuming at `start=2000`, then `start=4000` —
  measured).

  **A descending sort and a cycle do not compose, and the fix is the sort.**
  New items land at the HEAD of a newest-first collection, so every page
  boundary shifts under a walk that is halfway down and a seam can re-read or
  skip records — the drift `wayback_jp.c` documents. Ascending puts new items at
  the TAIL, where a forward walk has not been yet, so a resumed run asks for the
  pages it meant to. **22 rows were re-sorted on 2026-10-18**, each verified
  against its own upstream first: 17 Internet Archive collections
  (`sort[]=publicdate+asc` — same 5,430,347 total, oldest first), four FR BODACC
  gazettes (`order_by=dateparution asc` — same 6,641,689 total, from
  2008-01-02), and `CZ_CRO_PUBLIC_OFFICIALS`, which already sorted on `id`, the
  most stable key there is, and only needed `order=ASC`. Measured after: 2,000 /
  400 / 40 distinct rows over two runs each, no overlap.

  `UK_EC_DONATIONS` kept `order=desc`: ascending leads with records whose
  `AcceptedDate` is null, so that sort is not a stable ordering, and a drifting
  head is the documented trade rather than a silent one. A row that does NOT
  cycle keeps `desc` deliberately — reading the newest pages is then the
  question being asked.

  **The 534 `CEILING_UNKNOWN` rows: 452 of them now cycle too** (2026-10-18).
  No arithmetic can size them, which is exactly why a cycle fits — the walk does
  not need to know how big the collection is, only where it stopped. Three
  measured properties make it safe to apply without probing each one:
  * a row that COMPLETES inside its ceiling stores no position, so cycling is a
    genuine no-op for it. `JPN_EGOV_DATA_ORG_ORG_0100`: 13 records on both runs,
    token `(none)`. `hptest` 40b-ii pins the same thing offline;
  * a row that does not complete reads a further slice instead of the same first
    pages — strictly more of the collection;
  * every stop is still disclosed, now naming the slice.

  Four exclusions, each a case where a cycle costs something: **cadence under
  six hours** (44 rows — the row exists to be fresh), **recency in its own
  identity** (29 — its id or record_type says `recent`/`latest`/`newest`/
  `daily`), **a declared descending sort** (8 — the fix is an ascending sort
  verified per host, which was done for the 22 above and is not extended to
  hundreds of unverified hosts), and **a `{page}` token** (1 — the engine
  refuses it). **A 24-row sample was run twice each against one database and
  every row behaved correctly**: 15 cycling mid-collection
  (`TX_TCEQ_VIOLATION_CITATIONS` 20,000 → 40,000, `FAA_ARCGIS_OBSTACLES`
  10,000 → 20,000, `FMCSA_MOTUS_AUTHORITY_HISTORY` 19,997 → 39,997), 2 finishing
  the collection and clearing (`MD_LOBBYIST_CAMPAIGN_CONTRIBUTIONS`
  20,000 → 20,387; `au-asic-smsf-auditors` 2,000 → 2,400), and 7 no-ops that
  complete inside their ceiling and store nothing (`WA_CRIME_NIBRS` 3,471 both
  runs, `UK_HYDROLOGY_STATIONS` 9,537, `CA_CALGEM_FACILITY_TANKS` 15,732).

  **One row in that sample was not a cycle at all, and it found a false
  disclosure.** `ENA_PATHOGEN_SARSCOV2_RUNS` read 1,000 of millions on both
  runs with no position stored, which reads like "completes in its ceiling" —
  and a round 1,000 against a `limit=1000` is worth one suspicious look.
  ebi.ac.uk answers **HTTP 400 to `offset=1000`**: page 2 is refused, so the
  position is cleared (bookmarking a page that is refused would retry that one
  page forever) and the cycle can never advance. The notice then said
  `next_run_resumes_at: "the start — this run completed the cycle"`, which is
  exactly the kind of tidy falsehood these notices exist to prevent. It now
  distinguishes the three outcomes, and a failed page says the position was NOT
  advanced and the row re-reads the same slice until its paging is re-pointed
  (`hptest` 40b-iii).

  **All 530 cycling rows have now been asked that question** (2026-10-19,
  `docs/cycle-health-2026-10-19.tsv`, `tools/audit_cycle_health.py`): **318
  CYCLING, 190 COMPLETE, 12 STUCK, 6 FETCH_FAILED, 4 SLOW**. The 190 are the
  measured no-op that makes `page_resume` safe to apply broadly, now counted
  rather than sampled.

  **Read the STATUS, not the verdict.** Of the 12 STUCK, exactly ONE is stuck
  for a reason that is a property of its endpoint: `BC_MINERAL_TENURE`
  answering 400 with *"Cannot do natural order without a primary key, please
  add it or specify a manual sort over existing attributes"*. GeoServer refuses
  `startIndex` on a feature type with no primary key, so that row read **50 of
  42,234** for ever — the ascending-sort rule above, enforced by the server
  rather than by us. `sortBy=TENURE_NUMBER_ID` fixes it: 1,000 records a run
  over 20 pages, position advancing 1000 → 2000. **It was NOT applied to the
  16 other sortBy-less WFS `startIndex` rows in the tree** — they were measured
  too, and 12 of the 13 reachable ones serve page 2 fine, because GeoServer
  objects only where the type has no primary key. A blanket fix would have been
  a change made on reasoning.

  **Those 12 findings were RE-MEASURED on 2026-10-20 with the sweep paced one
  row at a time per host, and SEVENTEEN of the 22 non-healthy verdicts changed**
  (`docs/cycle-health-recheck-2026-10-20.tsv`). Six of the twelve STUCK rows
  were the sweep's own load and now read CYCLING — both FAA rows,
  `us-sf-311-open311-requests`, and two of the five `au-asic`. `audit_cycle_health.py`
  serialises per host now: `core/hostgate.c` paces requests inside ONE process
  and cannot pace twelve that each think they are alone, and a cycling row
  makes ~20 requests to one host. **A verdict that changes with `--jobs` is not
  a measurement** — the same reasoning as `audit_page_ceiling.py`'s scratch-database
  slot pool, one layer up. Only the findings needed re-reading, because load
  makes a page FAIL and so can only manufacture a false STUCK or FETCH_FAILED,
  never a false CYCLING or COMPLETE.

  **The `au-asic` family is the honest remainder.** Five rows share
  data.gov.au; host-paced, two cycle, two read FETCH_FAILED (403 on page 1) and
  one is still STUCK (403 on page 2). So those 403s are NOT purely concurrency
  — which is what the by-hand test suggested when data.gov.au served 8 rapid
  serial and then 12 concurrent requests, all 200. The difference between that
  test and these runs is the CLIENT, since the engine sends its own headers.
  That is the next thing to measure on that host, and it is written down rather
  than papered over with a hostgate entry.

  The other 11 were 429/403/500, one reading each, **and several were load the
  sweep itself created**: 12 jobs in parallel while a 6-job batch-46 emit audit
  hit `services6.arcgis.com`, where both failing FAA rows live.
  `us-sf-311-open311-requests` is already paced at 1,200 ms in
  `core/hostgate.c` and still 429'd at page 20 under that load, which says the
  same thing. The five `au-asic` 403s were re-tested by hand and are **not
  reproducible** — data.gov.au served 8 rapid serial requests and then 12
  concurrent ones, all 200 — so no pacing entry was added. A tool that adds a
  gap on an unreproducible reading is guessing.

  **A THIRD sweep manufactured its own findings, in a shape the second one's
  fix could not have caught** (2026-10-20, `docs/page-two-2026-10-20.tsv`).
  `tools/audit_page_two.py` asked page 2 of all 5,854 paged scheduled rows and
  reported **781 `PAGE1_FAILED`**. 569 of those are `Connection refused`, every
  one in the last 15% of the run and spread across wholly unrelated hosts — a
  Japanese university's WordPress, the EIB, NHTSA — and both of the two
  re-tested by hand answered HTTP 200 immediately afterwards. A socket that was
  never opened says nothing about the server at the other end.

  **And the second shape was one I first called correctly and then got wrong.**
  About a hundred more read `Connection reset by peer`, which LOOKS like the
  upstream's own refusal, so the first reading was that a reset belongs to the
  row. One command settled it the other way: `curl` reports HTTP 000 for the
  same hosts and the agent proxy names the cause itself —
  **`ws_closed_mid_exchange`**, "the tunnel to the egress proxy closed before
  the exchange completed", visible under
  `curl -sS "$HTTPS_PROXY/__agentproxy/status"`. The hosts are not denied by
  policy; each answers 200 on its own. **So in this container a peer reset can
  be OURS**, and a sweep that attributes it to the upstream writes down dead
  sources that are alive. Both errors are retried with a back-off and reported
  as `LOCAL_EGRESS` when they persist, worded so nobody can read one as a
  finding; a row that only ever comes back `LOCAL_EGRESS` is **unmeasured from
  here**, which is a thing to write down rather than a verdict to act on.

  **And that sweep's RECORD COUNTER was the array hijack this file already
  records for the engine, in a tool that never got the engine's fix.** It took
  the longest list ANYWHERE in the body, so an ArcGIS polygon's coordinate RING
  was counted as records: `EAD_PROTECTED_AREAS` holds 21 features — its own
  `returnCountOnly` says 21, with no `exceededTransferLimit` — and was counted
  as **3,748**. Its docstring excused this as "a floor, only ever compared with
  ITSELF", and both halves were false: the short-page rule compares the count
  with the page SIZE the URL asked for, and THAT comparison is what separates a
  benign `PAGE1_IS_ALL` from a `REFUSED` or `SAME_AS_PAGE1` finding, so
  over-counting turns a complete collection into a finding. It resolves the
  declared envelope first now, then the longest array of OBJECTS, like
  `hp_path`.

  The other half of the same bug FABRICATED. A body truncated at the tool's
  400 KB read cap will not parse, and the fallback `s.count("},") + 1` did not
  decline — it answered **1,232** for a CKAN page holding 48 packages whose own
  `result.count` says 48. The cap is 8 MB now and an uncountable body returns
  **-1 for UNKNOWN**, which every comparison guards on, rather than a number
  nobody can tell from a measurement. Verified after: 21, 48 and 300 where the
  tool had said 3,748, 1,232 and 1,232. **A count a tool cannot make is not a
  count it may estimate** — that is rule 1 applied to the gates themselves.

  A by-catch of the same pass: `CR_SANCARLOS_PREDIOS` had been documented dead
  since round 8 (2026-09-21) because GetCapabilities listed no `predio*` layer,
  "so the parcels were withdrawn, not renamed". That followed from **searching
  for the name we expected**. The server's 40 types include
  `geonode:Catastro_sc` — the same cadastre under its other Spanish name,
  99,222 features carrying `Propietario`. Re-pointed (plus WFS 2.0.0 for
  `count`/`startIndex`, plus `sortBy=id` for the same GeoServer refusal):
  measured **20,000 records a run** over two runs with no overlap, position
  advancing 20000 → 40000.

  **That row's real problem was not its paging flag: ENA honours NO offset at
  all**, and `{"message":"Unsupported param offset"}` is what the 400 says
  (measured 2026-10-19). There is no second page to ask for, so nothing in the
  paging section above could ever have reached the other 7,555,500 records.
  What that endpoint does honour is a DATE predicate, which is the next bullet.

* **`window_days = N` reads a collection whose only slicing axis is a DATE.**
  `page_resume` needs the upstream to page; some do not. With `window_days` the
  row carries `{wstart}` / `{wend}` tokens instead (rendering like `{date}`,
  `{wstart:%Y%m%d}` through strftime) and reads one window per run, the
  position stored through the same `resume_in`/`resume_out` as `w=<ISO date>`.
  ENA's `first_public>=A AND first_public<=B` with `limit=0` returns a window
  COMPLETE: 15,710 and 20,232 records stored on two consecutive runs, matching
  the endpoint's own `/count` for those two weeks exactly.

  **The walk goes FORWARD, from `window_from` toward today**, and that is the
  design rather than a preference — a backward walk would not see a record
  published this morning until it had finished the history, the same mistake as
  cycling a newest-first collection. Walking forward the cycle CATCHES UP and
  then pins to the trailing window, so one row is both the backfill and the live
  feed. A window that was NOT SERVED does not advance (skipping it drops its
  records permanently; re-reading one we have is cheap), which is the opposite
  of a failed PAGE clearing its position — a page can be reached again from the
  start of the same collection, a skipped window cannot.

  **A date predicate is only exhaustive where every record is dated, and that is
  the author's measurement, not something the engine can check.** ENA's
  influenza SAMPLE collection holds 61,537 records of which only 60,213 answer
  `first_public>=1990-01-01` and 0 answer `first_public<1990-01-01` — 1,324 carry
  no publication date, and no `window_days` would ever find them. That row reads
  its collection whole instead (`limit=0`, one request, 61,537 stored). **Ask the
  upstream for its own count both with and without the predicate before
  windowing a row.** `hptest` 41–41g pin the rest.

  533 rows cycle on pages, 50 on a date window. One shape to keep in mind:
  `interval = 2592000` is monthly, so a 500-page collection on that cadence
  takes about two years to come round — better than never, and the notice says
  where it is.

  **Sizing a window is a DAILY measurement, and a weekly one says the wrong
  thing in both directions.** The 47 KKJ prefecture rows are the case
  (2026-10-20). Weekly counts across eight whole prefecture-years put the peak
  week at 2.48x to 4.24x the average week, which suggested sizing every row so
  a 4.3x week fits. Measuring the three worst weeks day by day refuted it
  twice:
  * **Tokyo's peak is a SEASON, not a spike** — 978, 1,055 and 979 in three
    consecutive weeks, about 143 a weekday and nothing at weekends. So its
    rolling maxima are max3d 643, **max4d 806**, max5d 1,055: four days fit a
    1,000-record read and five do not, and the weekly ratio had been
    conservative by a third. Calibrating the burst factor on that one measured
    number (3.26) rather than on the weekly ratio took the whole set from 5,509
    windows to 4,142. Verified live at the measured peak: 806 of 806, complete.
  * **Toyama publishes in BULK** — single days of 1,449 and 1,161 notices,
    which is why its max3d and max7d are the SAME number. A record cap is per
    READ, so no window width can take such a day whole, and a narrow window
    there loses the same records at seven times the requests. **Check whether
    an overflow is a day before narrowing a window**; the notice's own
    arithmetic assumes an even spread and says so.

  A window size does not have to be perfect, and that is what makes this
  shippable on an estimate: **a window whose own count exceeds one read
  discloses itself.** The reason used to say "read its window in full" from one
  condition only — that the row was behind — so an under-sized window's
  overflow read as a tidy deferral. A deferred record comes back on a later
  run and an overflowed one never does.

  And **on a window row the upstream's count is the size of the SLICE**, not of
  the collection: `records_available_basis` said "upstream declared this total"
  there, inviting Toyama's 1,458 to be read as its 30,512. `hptest` 41h pins
  both halves.
* **`filter_query = 1` on a row the SERVER already filters discards the
  upstream's own matches.** It means "keep only records mentioning the entity",
  which is right for a bulk file filtered locally (OFAC's sdn.csv) and wrong
  the moment the URL carries `{q}` and the endpoint honours it. Measured
  2026-10-21: `US_DATA_GOV_CKAN` re-pointed at data.gov's search kept **1 of
  the 8** records the page returned, because only one dataset's link TEXT
  repeats the word. Worse on a gazette, where a notice is titled for the
  instrument and not the company — "Competition Act: approved merger —
  Barloworld SA (Pty) Ltd and Leatoy (Pty) Ltd" is a real hit for an entity
  its own slug never names, and `ZA_GOVERNMENT_GAZETTE` had carried the flag
  since it was written. Check which side filters before declaring it.

* **A row with no `.url` was dropped at REGISTRATION in silence**, and
  `index_url` is the trap: such a row still needs a `.url` (the engine replaces
  it each run with the link `index_href_must` finds). `hp_register()` skipped
  it with a bare `continue`, so two rows of one batch compiled, sat in their
  table, registered nothing and said nothing — the only symptom was `make
  registry-floor` counting one fewer source than the day before, which reads
  like somebody else's removal. It names the file, the row's index and the
  missing field now; `hptest` 48 and 48b pin that the unusable row stays out
  AND that its complete neighbour still registers, so one bad row cannot take
  a table down.

* **Run `make lint-sources` before believing a re-point is a NEW source.**
  Open item B2's triage named `data.stortinget.no/eksport/saker` as the
  replacement for a 404'd pivot; `dup-endpoint` answered at once, because
  `eur-stortinget-saker` has read exactly that URL every six hours all along
  (197 records, rc=0, measured). That would have been the `data.gov.uk` PROXY
  row again: two rows, one upstream, no new data. Asking the inverse question
  — which of a publisher's exports the tree does NOT read — found three live
  Stortinget endpoints missing, and all three are registered now.

* **An anchor COUNT is not the data, any more than a record count is.** The
  same triage recorded "288 anchors, the actual list of supervised entities"
  for the ECB page. They are site navigation (`/about/working-at-the-ecb` 23,
  `/press/other-publications` 10); the list is really a workbook renamed every
  month, over FOUR sheets (SIs 844, LSIs 2,175, Appendix 39, Changes 11), which
  is the `index_url`/`index_href_must` case and — because `HP_XLSX` reads one
  sheet — a deliberate PAIR of rows rather than 2,175 banks lost at a seam.
  Copernicus EMS was the same error: 38 anchors, all of them chrome, and the
  one feed the page declares is two news items rather than the activation
  register.

* **A spreadsheet laid out for HUMANS needs `csv_no_header = 1`, and a record
  count cannot see that it does not.** The ECB's supervised-entity workbook
  took four readings to parse (2026-10-21): the first run reported 831 records
  and `rc=0` with every field named `col6` and the workbook's TITLE BLOCK
  stored as supervised banks. Three things had to be measured, none of them
  guessable: the header is not row 1 (sheet row **12** on one sheet, **8** on
  the other) and `csv_skip_lines` counts PHYSICAL lines, so the header's own
  quoted `\r\n` — the cell reads "LEI / MFI code for branches" — makes it span
  two of them; **the two sheets of ONE workbook have different geometry** (LEI
  `col2` / name `col11` on `SIs`, `col1` / `col9` on `LSIs`), and declaring one
  sheet's positions on the other emitted 2,166 records titled by their LEI plus
  two shape notices saying 0 of 2,166 carried the declared keys; and the header
  must not be read as a header at all, because its names live in MERGED cells,
  so depending on which row the skip landed on the parser alternated between
  positional `colN` names and a field literally named `""`. `csv_no_header = 1`
  makes it deterministic. The cost is a row pinned to column POSITIONS, which a
  re-laid-out workbook would change without changing the record count — so the
  row says so.

* **A JSON TABLE needs `row_header_path`, or its row keys are POSITIONS.**
  Some APIs answer an array of ARRAYS with the column names in a sibling array
  — Finland's Eduskunta (`rowData` + `columnNames`) and the Austrian Parliament
  (`rows` + `header`, whose entries are objects carrying a `label`). The engine
  flattened such a record positionally (`.0`, `.1`, …), so a row's
  `title_keys`/`id_keys` would be positions whose meaning the upstream can
  change without anything here noticing — the hazard this file already records
  for batch 46's generator and for the ECB workbook, where two sheets of ONE
  file have different geometry. `row_header_path` names where the header is; a
  cell past its end keeps its positional name rather than being dropped, and a
  row that declares no header path behaves byte for byte as before. It is
  registered in `gen_hp_batch.py`'s `STR_OPTS` in the same change, which is the
  third place this file keeps saying gets forgotten. `hptest` 49–49f, six of
  the eight confirmed to fail without it and the two that pass being the
  controls for the additive guarantee.

  **Finland ships on it and Austria deliberately does not**, and the difference
  is one measurement. `FI_EDUSKUNTA_RECORDS` stores 1 of 1 for a real surname
  and an honest empty for an impossible one, its record carrying `personId`,
  `lastname`, `firstname` and `minister` by name. The Austrian filter API has
  **no stable ordering**: two identical requests for its unpaged first page
  returned different rows (`5,7,9,314,512`, then `1,3,4,8,2`) while `page=2`
  was stable across two reads, and of ten parameter spellings probed six
  appeared to "move" the answer with most moving it to the same place — which
  is what an unstable index looks like, not six working parameters. Its
  `showAll` is a PRESENCE and not a value (`showAll=false` behaves like `true`:
  4 pages of 100,000 at 58 MB, against 19,565 pages of 20 with the parameter
  omitted) and its `pageSize` is ignored. A 19,565-page cycle over a head that
  reshuffles is exactly the skip-with-a-collision-as-its-only-symptom shape
  this file calls the worst it records, so the row keeps failing honestly until
  a sort parameter is MEASURED.
  (`hptest` 40b-iii). Any other row in this shape says so on its next run —
  and **the sweep that reads those disclosures across the registry now
  exists** (2026-10-22, `tools/audit_cycle_advance.py`,
  `docs/measured-cycle-advance-2026-10-22.tsv`): every one of the 669
  `page_resume` rows run through the binary under `JO_PAGE_MAX=2` — the
  operator's brake, which reaches a declared ceiling too, so a run is page
  1 plus the attempt at page 2 (`jo_page_max_for`, hptest 40f) — and its
  notice read back. 600 advance, 20 complete inside two pages, 43 were
  refused page 1 from the measuring environment (39 of them on a second
  pass; ODS hosts and a few others reset this path), **2 answered 429 to
  page 2** and **4 could never advance**:
  * `BC_MINERAL_TENURE` — GeoServer refuses `startIndex` without `sortBy`,
    the very hazard noted above for BC's WFS, in a row that never got the
    sort. `sortBy=TENURE_NUMBER_ID`: startIndex 0/50/100 answer disjoint
    ascending pages, 150 of 150 across three pages in the engine, resumes.
  * the three **ENA Portal API** rows — `offset` answers HTTP 400
    "Unsupported param offset", full stop; no cycle can exist. The API's
    complete read is **`limit=0`**: ONE request, the whole result set.
    `ENA_PATHOGEN_INFLUENZA_SAMPLES` reads 61,625 of 61,625 (= its count,
    19 MB, 82 s in the engine). `ENA_PATHOGEN_SARSCOV2_RUNS` is 7.5 million
    runs (~2 GB), so it is a 30-day `first_public` window at `limit=0`
    (6,362 of 6,362 in the engine; 0 runs in the last week, 47,270 in a
    year — the trade is stated in the row). And `ENA_PATHOGEN_MTB_RUNS`
    found a third shape: **one `limit=0` read of 360,690 runs came back
    HTTP 200 with 331,580 rows — 8% short in EVERY date half**, a silent
    cut of an accession-ordered stream, not a tail. Split on `first_public`
    the same day, every block answers exactly its count (76,189 / 95,032 /
    85,283 / 57,476 / 46,710, summing to 360,690), so it is FIVE
    single-request TSV rows now: four static history blocks weekly and the
    live 90-day tail daily (10,255 of 10,255 in the engine), the 2025-on
    block ending at `{date-90d}` where the tail begins. **A 200 with fewer
    rows than the count endpoint is a cut; a window that equals its count
    is complete** — measure both before trusting a bulk read.
  * `ENERGINET_CAPACITY_MUNICIPALITY` and `TRONSCAN_TOP_ACCOUNTS` — 429 on
    page 2, so per-host gaps in `core/hostgate.c` (1,000 / 1,500 ms; both
    read three pages and resume now, Tronscan's 78 requests with its detail
    hops in 116 s). **Which found that the table's live-entry count was a
    hand-maintained `7` while it held nine** — the same `1`-for-two trap
    its own comment recorded in September — so the two new gaps were
    compiled in and never consulted; the count is sizeof arithmetic now.

  **That sweep is done: 669 cycling rows measured, SEVEN stalled, and all
  seven are fixed** (2026-10-22, `docs/measured-cycle-stalls-2026-10-22.tsv`;
  `tools/audit_page_ceiling.py` gained the `CYCLE_STALLED` verdict — a notice
  carrying `failed_page` on a `page_resume` row — and `WALK_CUT` for the same
  failed page on a row that does not cycle). 467 `CEILING_UNKNOWN`, 136
  `CEILING_DECLARED`, 15 COMPLETE, 43 `FETCH_FAILED`, 1 SLOW. **Read the
  FETCH_FAILED against the path, not the row**: the agent proxy's own
  `recentRelayFailures` listed tunnel closures for five of those hosts while
  the sweep ran.

  The seven say something the stall count does not: **a refused page 2 is
  rarely a page-2 problem.** Each needed a different fix, and five of them were
  wrong in a way no ceiling arithmetic could reach.
  * **ENA ×3** — `www.ebi.ac.uk` does not refuse `offset=1000`, it refuses
    `offset` at all: `offset=1` answers the same 400
    `{"message":"Unsupported param offset"}`. The note above was written from
    one boundary reading and generalised wrongly. **Both branches found this
    and wrote different rows**, and the merge keeps the one that reads the
    archive: a rolling 30-day `first_public` window is the live deposit tail
    and says so — its own author recorded that the 7,556,500 runs already in
    the archive are NOT backfilled by it, and that date tokens cannot express
    the backfill because they step back on failure rather than iterate. That
    is what `window_days` is: the two SARS-CoV-2 and MTB rows walk
    `first_public` FORWARD from 2020-01-01 and 2010-01-01 in 7- and 90-day
    slices, catch up, and then pin to the trailing window, so one row is both
    the backfill and the live feed. Measured both ways and kept as data:
    15,710 and 20,232 stored for two consecutive weeks (equal to ENA's own
    `/count` for those weeks), against 6,362 / 3,436 / 289 for a 30-day tail.
    The influenza row is NOT windowed in either reading, and that half is this
    file's own rule rather than a preference: 1,324 of its 61,537 samples
    carry no `first_public` at all, so a date predicate could never reach them
    — it reads whole at `limit=0`, 61,537 of 61,537. Main's `timeout_ms` is
    kept on all three: the SARS-CoV-2 query measured **38.6 s cold** against
    the engine's 20 s `HP_HTTP_TIMEOUT`, so the first fixed run timed out at
    `bytes=0` and filed a fetch-failure for a query that works. And main's
    `first_public` in the influenza row's FIELD list is kept too, for a reason
    worth generalising: a field absent from the list is absent from the stored
    record, so `date_keys` had nothing to order on.
  * **`BC_MINERAL_TENURE`** — the WFS refuses `startIndex` without `sortBy`
    ("Cannot do natural order without a primary key", the hazard this file
    already records from the other side). With `sortBy=TENURE_NUMBER_ID` and
    `count=10000`: 50 records → **42,327**, its own `numberMatched`.
  * **`ENERGINET_CAPACITY_MUNICIPALITY`** and **`TRONSCAN_TOP_ACCOUNTS`** both
    answered 429 and wanted OPPOSITE fixes. Energinet limits by request
    FREQUENCY, not size — 429 at `limit=1000` and `limit=10000`, then
    `limit=50000` served in full — so it stopped paging and reads its whole
    12,771-record dataset in one request. TronScan's cost is per RECORD (a
    detail hop per listed account, so a page of 50 is 51 requests in a burst):
    measured 2 of 10 requests 429 at the global 150 ms gap and 0 of 10 at
    1,000 ms, so it got that gap in `core/hostgate.c` and KEPT its cycle,
    because the per-run detail budget of 1,000 reaches all 10,000 accounts only
    if the slice moves.
  * **`SI_GURS_CADASTRAL_MUN`** was not broken: the 404 was transient and a
    re-read stores 2,698 / 2,698. One probe is one reading, in this direction
    too.

  **Two of the seven had no `id_keys` at all** (BC's GeoJSON features, and
  Energinet, which was keying on `Month` — a dimension every municipality in
  that month shares). A stalled cycle hides a key defect behind it, because a
  row that only ever reads one page never shows the collision.

  **Two sessions ran this sweep on the same day and merged the same evening**
  (PR #68 first, with `audit_page_ceiling.py`'s `CYCLE_STALLED`; then this
  branch's `audit_cycle_advance.py`, above). Where their fixes differed, the
  better-measured one stands: BC reads 10,000 a page in five pages (theirs),
  Energinet reads its 12,771 rows in one request (theirs), Tronscan's gap is
  the 1,000 ms measured ten-for-ten (theirs); the ENA influenza samples read
  the WHOLE set at `limit=0` (61,625 = the count, ours) and the tuberculosis
  runs read whole as five windows (ours), because a 30-day slice of a
  collection the API hands over complete in one request is a discard; the
  SARS-CoV-2 row is a 30-day window in both, at `limit=0` with their cold
  timeout. And `$JO_PAGE_MAX` now brakes a declared `page_max` (theirs,
  `jo_page_max_for`, hptest 40f), which is what this branch's
  `JO_PAGE_MAX_CAP` existed for — so that knob is gone and
  `audit_cycle_advance.py` sets `JO_PAGE_MAX=2`.

  **ADVANCING IS NOT ADVANCING CORRECTLY, and 273 cycling rows cannot say
  which they do** (2026-10-22, `docs/measured-seam-risk-2026-10-22.tsv`). Both
  sweeps above ask whether page 2 can be fetched. Neither asks the other half:
  a resumed walk only lands where it meant to if the collection's ORDER is
  stable between runs. If the upstream reorders, a record moves out of the
  slice the next run will read into the slice the last run already read, and it
  is never stored — the skip this file calls its worst shape, whose visible
  half is a small collision and whose invisible half is the loss. That is a
  property of the row's URL, so it is readable without a request: of the 665
  rows that cycle, **273 page by offset or page number with NO order parameter
  at all** (ArcGIS 50, WordPress REST 28, CKAN 25, Socrata 13, ODS 9, WFS 3,
  145 other), 166 name an order with no direction, 52 are keyset cursors (safe
  by construction) and 173 sort ascending already.

  **The first version of that count said 388, and 115 of them were false.**
  The pattern matched `order`/`sort` after `?` or `&` and so could not see
  Socrata's `&$order=`, OData's `&%24orderby=` or ArcGIS's `&orderByFields=` —
  a third of the finding was rows that already sort. A new check's big number
  deserves the same suspicious look this file gives a new check's zero.

  **WordPress REST is the family measured end to end** (28 of those 273,
  `docs/measured-wordpress-cycle-totals-2026-10-22.tsv`). Its default order is
  `orderby=date&order=desc` — verified live, newest first — so every new post
  pushes the whole collection down one place under a cycling walk. But a risk
  ranking does not say which rows HAVE a seam, and `X-WP-Total` does: **8 of
  the 28 hold more than one run reads** (kyoiku-press 77,291 posts, lnews
  71,028, yakuji 58,422, japanmetal 57,496, ANCOM 5,705, ANM 3,831, AEK 3,138,
  sorabatake 2,521) and 15 complete inside one run, where the cycle is a
  genuine no-op and the descending order costs nothing. The 8 carry
  `orderby=id&order=asc` now (accepted on every host, measured, ids ascending
  — and note the dates are NOT monotonic with id, which is its own reason to
  key the order on the id). Two runs against one database on sorabatake:
  1,000 then 1,000, **2,000 distinct rows, zero overlap at the seam**. Four
  rows answer no `X-WP-Total` at all and are recorded as unmeasured.
  Recency is the trade: three of the 8 hosts have a registered RSS row that
  covers it, so reading their archive forward is exactly the row's job; for the
  other five the pair this wants (the `PLOS_RECENT`/`PLOS_CORPUS` shape) is
  named in the row as a follow-up rather than implied. The other six families
  are ranked and NOT fixed — ArcGIS needs each layer's own `objectIdField`,
  which is one metadata read per row.

  **The families behind those 273 are now measured one by one, and 99 rows
  carry a stable sort** (2026-10-24,
  `docs/measured-seam-families-2026-10-24.md`, per-layer readings in
  `docs/measured-arcgis-oid-2026-10-24.tsv`). One verdict per API family, each
  from a live probe, because a family's answer covers dozens of rows where a
  per-row guess covers none:
  * **ArcGIS, 47 of 50** — `orderByFields=<the layer's own objectIdField> ASC`.
    The field is NOT assumable: across the 50 it is `OBJECTID` forty times but
    also `ObjectId`, `objectid`, `FID` and `oid_permit`, so the probe reads
    each layer's metadata first and then checks that offsets 0 and 1 answer
    different records. `IMF_PORTWATCH_AIRPORTS`, two runs: 4,000 distinct.
  * **CKAN `datastore_search`, 21** — `sort=_id asc`, the datastore's own
    sequential row id. **Socrata, 13** — `$order=:id`, and DESC answering a
    different set is what proves the parameter is honoured rather than
    ignored. **IETF datatracker, 14** — `order_by=id`, the Django primary key.
    **CKAN bulk list, 3** — re-pointed to `package_search?sort=id+asc`, each
    now storing its portal's declared count exactly (823, 797, 250).
    **One WFS**, Slovenia's 580,322 house numbers, on its own EID.
  * **Three things the re-points taught.** A URL changed after validation is
    unvalidated AND ITS SIBLINGS MOVE WITH IT: the CKAN re-point stored ONE
    record on all three rows until `array_path` went `result` →
    `result.results` and `page_param` `offset` → `start`. A notice nobody
    reads is still true: the Hong Kong row's `title_keys = "author"` matched
    nothing — present on every package, null on every one — so every dataset
    was titled from the fallback list while the shape notice asked for this
    exact repair. And the applier reads each URL out of the C, because the
    risk TSV truncates its url column and the match failed on the one row
    longer than 200 characters.

  **54 rows were measured and deliberately NOT changed**, which is the part of
  this pass worth keeping. **UK Parliament's Linked Data API degrades the
  RECORD when sorted**: `bills.json?_sort=identifier` answers page 0 as bare
  URI strings where the unsorted page answers full bill objects — a sort there
  would have turned 14 rows' records into hyperlinks. GBIF exposes no sort at
  all; FPDS's ATOM feed has none either, so stability there means deciding
  whether the row is a recency feed, not adding a parameter. OpenDataSoft's 9
  are 7-of-9 unreachable from this environment and need a per-dataset field.
  SA Treasury's `order=` is parsed (a malformed spec returns zero rows) but the
  host stopped answering before HONOURED could be established — one undecided
  reading is not grounds to change seven rows. Hungary's INSPIRE WFS accepts
  `sortBy=name` and that name has TIES, so it is not a total order.
  `environment.data.gov.uk`'s flood-monitoring `_sort` is accepted and
  IGNORED (`notation` and `-notation` answer the same records), and the
  `asset-management` row among those 8 is the same Linked Data API as
  Parliament's: **read what it stores before sorting it.** `api.uktradeinfo.com`
  REFUSES OData's own `$orderby` with HTTP 403 ("use only the allowed
  operations"), and `repository.overheid.nl`'s SRU ignores `sortKeys` in both
  directions while drawing no diagnostic for a bogus key at all.

  **And an unrecognised parameter is not always ignored — on some APIs it
  FILTERS.** The Gazette dropped `sort=publication-date` silently, but
  `sort-by=id` took its own declared total from **9,321,677 notices to
  4,882,776** and returned nothing: the parameter was read as a search term,
  not a sort. So when a sort goes onto a row, compare the upstream's own total
  before and after — a total that moves means the parameter was not read as a
  sort, and the row is now about a different collection.

  **The long tail is measured too, and 19 more rows carry a sort** (2026-10-24,
  `docs/measured-seam-tail-2026-10-24.tsv`). The 62 single-host rows no family
  covers were each sent their own URL with a BOGUS sort value under nine
  candidate parameter names: 29 parse such a parameter, 28 answer the baseline
  byte for byte, 5 were unreachable. **The error body is the part worth
  reading** — DERIB, USAspending and Misskey each hand over their whole allowed
  set in it, and the OData services answer "could not find a property named …
  on type …", which doubles as a schema check. Applied, each verified accepted,
  honoured, total-preserving and disjoint over two runs against one database:
  twelve OData rows on `$orderby=<the entity's own key>`, GOV.UK Search on
  `order=public_timestamp` (the same ascending order the six rows in
  `hp16_us_legal_1.c` carry), AODN on `sortBy=_id`, Miyazaki's CKAN group page
  on `sort=metadata_created asc`, ACT's Socrata catalogue on `order=createdAt`,
  Misskey on `sort=+firstRetrievedAt` (its enum's only append-at-tail order; a
  page is its own 30), DERIB on `sort=legislationIdentifier` and USAspending on
  `sort=name&order=asc` (209 of 209, its declared total). Twelve are measured
  and NOT changed: GLEIF ×3 (`page[number]=51` is refused, so they are bounded
  at 10,000 whatever the order — France declares 193,375 — and a stable sort
  would only freeze which 10,000; the fix is a narrower filter per request), UK
  Land Registry's PPI (`_sort` answers nothing in 35 s and an internal-error
  page at 95 s, against a sub-second unsorted page), TronScan (only the
  volatile `balance` is accepted, and that ranking is the row's subject), the
  two Mastodon directories (`order` is `active|new`), ENTSOG (parsed, not
  honoured), the two PNCP rows, and the two WordPress.org registries, whose
  `request[browse]` offers rankings and a descending recency and no ascending
  key. Three lessons:

  * **Ask for the row's own `id_keys` and you check the row as well as the
    order.** `$orderby=_RecordID` on WHO's FluNet answered "Could not find a
    property named '_RecordID' on type 'FLUMART.VIW_FNT'" — the field that row
    had keyed every record on since it shipped. The engine was already saying
    so: the run files a `shape:id-keys-unmatched` notice and content-hashes
    each uid, so a week WHO later revises is stored as a NEW row instead of
    updating the one it corrects. Identity measured on 1,000 mid-collection
    records: `ISO2+ISOYW` is 795 distinct of 1,000, `ISO2+ISOYW+ORIGIN_SOURCE`
    is 1,000, and the row carries that now (2,000 + 2,000 = 4,000 distinct over
    two runs). **That sweep is now done: 538 rows, 5 real hits**
    (`docs/measured-idkeys-2026-10-24.tsv`) — every cycling JSON row that
    declares an `id_keys`, one page each, the first record flattened as
    `hp_json_flat` flattens it and each key token looked up as `hp_flat_get`
    looks it up. 494 OK, 21 unmeasured (hosts that reset this path), 15
    unparsed (POST-only rows a GET probe cannot ask), 3 with no record array.
    The five: four Municipal Money v2 cubes keyed on
    `municipality.demarcation_code`, which no cube publishes (the engine had
    been saying `matched 0 of 100 record(s)` on every run), now on each cube's
    own dimension tuple, measured 1,000 distinct of 1,000 facts; and
    `SI_GURS_HOUSE_NUMBERS` on `properties.HS_MID`, which that layer does not
    publish, now on `properties.EID_HISNA_STEVILKA` — the EID the feature's
    own `id` is built from and the field the row already sorts on.
    **And the first run of that sweep said 35, of which 30 were the checker's
    fault**: `hp_flat_get()` falls back from an exact flat-key miss to any key
    whose LAST dotted segment matches (case-insensitively, skipping a leading
    `@`), so `iata_code` resolves against an ArcGIS record's
    `attributes.iata_code` — `IMF_PORTWATCH_AIRPORTS` stores uids `RFN`,
    `YOA`, `MVA` and files no notice. A checker that does not mirror that rule
    indicts most of the ArcGIS and GeoJSON fleet. What the fallback cannot
    save is a key token that itself contains a dot: it compares the whole
    token against one segment, which is why the Municipal Money rows were real.
    **The sweep asks whether a field EXISTS, not whether it is unique**, and
    two rows it passed were wrong the other way: `ZA_MUNIMONEY_AUDIT_OPINIONS`
    keyed on `demarcation.code` (one row per municipality per YEAR) and
    `ZA_MUNIMONEY_OFFICIALS` on the municipality (one official per ROLE), both
    measured composites now. A minimal-distinct-key search over one page would
    have dropped `demarcation.code` entirely, because a Municipal Money page
    covers one municipality — **the key is the cube's dimensions, not the
    smallest tuple that separates one page**.
  * **Prefer a key whose ties are impossible over one whose ties reshuffle.**
    MSRC takes `releaseDate` or `id`, not both (the composite is refused).
    Hundreds of advisories share a release date and the order inside a tie is
    undefined, so a tie block can reorder under a resumed walk and lose a
    record for good; a guid order is total, and an advisory inserted
    mid-collection is simply read next cycle.
  * **A measurement is not a code change.** The applier appended `&sort=…` to
    the one row whose URL had no query string, so Misskey asked for
    `/instances&sort=…`: one record, 135 bytes, `rc=0`, and only the two-run
    engine reading caught it. A sweep of every URL literal for a `&` before any
    `?` found nine more, all correct — five JMA `#fragment` portal links, an
    open-meteo docs link, and two N2YO calls whose API really does document
    `&apiKey=` appended to the path.

  **And it found a rule-4d defect in 40 rows: a Socrata domain's own
  `/api/catalog/v1` is not scoped to that domain** (2026-10-24,
  `docs/measured-socrata-scope-2026-10-24.tsv`). This is the batch-34 finding
  in 39 rows that shipped after it plus one that predates it, and the ACT row's
  probe gave it away by answering in Spanish. Measured both ways on all 40:
  unscoped each answers `resultSetSize` 10000 and 39 of 40 answer another
  portal's dataset FIRST (Dallas, for 38); scoped each answers its own
  catalogue — Honolulu 453, ACT 784, NYC 3,022, Maryland 3,606. Every record
  they stored was attributed to the domain in the row's name whoever owned it,
  with every gate green. All 40 carry `domains=`, `search_context=` and
  `order=createdAt` now (the order, and the reason, that the cross-portal rows
  in `vsrc14_us_state_3.c` already carry); the cross-portal rows on
  `api.us.socrata.com` are deliberately unscoped and were left alone, because
  they claim no domain. Two things to know about that set: **eight of the 40
  hold more datasets than one run reads** and, being VJSON rows, they cannot
  declare `page_resume` — they read the oldest-created 2,000 and file a
  truncation notice, and moving them onto hpengine for a cycle is the named
  follow-up; and **`chronicdata.cdc.gov` is now an alias of `data.cdc.gov`**
  (same 1,478 ids at offset 0 and 1000, identical `/api/views/metadata/v1`), so
  the five chronicdata rows collect what the data.cdc.gov rows collect. They
  are recorded rather than removed: identical data, duplicate requests, and the
  removal is a registry-count decision for the repository owner.

  **And the 44 unresolved verdicts of the first sweep were re-run**
  (`docs/measured-cycle-retry-2026-10-22.tsv`), because "re-run each
  FETCH_FAILED once" is this file's own rule and inferring 44 rows from five
  proxy log lines is not a measurement. 12 recovered on the second reading (one
  of them, `ELIA_GENERATION_BY_FUEL_HIST`, only when run ALONE — its failure
  was the sweep's own concurrency), 7 are the upstream speaking (4 × 503, a
  429, a 403 and a 401 that wants a credential), and **22 fail for plain `curl`
  from this container exactly as they fail for the engine** — connection reset,
  empty reply, an untrusted certificate — so they are a reading of this path,
  not of the rows, and nothing is retired on them. Three flap: they answered
  `curl` 200 once and 000 minutes later, which is why the first reading's
  "answered curl but failed in the engine" theory was dropped rather than
  built on. **A second probe of a host that just answered is the cheapest way
  to find out whether you measured the host or the moment.**

  533 rows cycled when this was written; 669 do on 2026-10-22, and the sweep
  above is how to know they still can. One shape to keep in mind: `interval = 2592000` is
  monthly, so a 500-page collection on that cadence takes about two years to
  come round — better than never, and the notice says where it is.
* **A deep-paging cap is the upstream's, and it is disclosed by name.** GLEIF
  refuses `page[number]=51` with HTTP 400 — 50 pages × 200 = 10,000 records —
  so `GLEIF_LEI_HK` reaches 10,000 of 13,419 and the rest needs a narrower
  filter per request. The notice says exactly that, including
  `failed_page_url`. Leaving `page_max` ABOVE the cap is deliberate there: the
  notice then names GLEIF's refusal rather than our own ceiling, for the price
  of one 400 a run.

  **A THIRD SPELLING: HTTP 408, AND A 408 THAT RETURNS IN 0.4 s IS NOT A
  TIMEOUT** (2026-10-25, `EBI_INTERPRO_PROTEINS_REVIEWED`). Walking
  `www.ebi.ac.uk/interpro/api/protein/reviewed/` down the API's OWN published
  `next` cursors: pages 1 to 10 each serve 500 rows in about 0.7 s, and page 11
  answers **408 in 0.4 s** — repeatably, for that cursor and every later
  attempt. So the cap is 5,000 records of the 573,015 it declares, wearing the
  status of the one thing it is not; the three spellings now on record are
  GLEIF's 400, the empty HTTP 200 of Japan Search and HUDOC, and this.

  **And `page_resume` on a capped cursor is WORSE than no cycle at all**, which
  is the half worth remembering. The engine correctly does not advance the
  position when a page fails — so run 1 stored the REFUSED cursor as its
  position, and run 2 resumed from it, read one record and cleared. The row
  would have ground over the same 5,000 for ever, and the 292-second first run
  was retries against the 408 rather than slow pages. Before giving a
  cursor-paged row a cycle, walk the cursor by hand to the ceiling: if the
  position it would store is refused, the row wants `page_max` plus the
  disclosure, not `page_resume`.
* **`page_size` on a bracketed page-number parameter hid from the lint that
  exists for it.** `_PAGENUM_NAME` in `tools/lint_sources.py` anchored the name
  list with `$`, so JSON:API's `page[number]` — written percent-encoded in a
  URL as `page%5Bnumber%5D` — matched nothing, and **63 rows shipped three days
  after that check was added** with page_size on a page NUMBER. Every one asked
  for page 201 (GLEIF) or 501 (US Treasury Fiscal Data) as its SECOND request,
  got HTTP 400, and stored one page: `GLEIF_LEI_HK` 200 of 13,419,
  `US_TREAS_MTS_TABLE_2` 500 of 2,070. Removing `page_size` (the size is
  already in the URL as `page[size]`) took those two to 10,000 and 2,070. The
  pattern now carries the bracketed and encoded spellings, and reintroducing
  one `page_size` fails the gate by name.
* **`more_pages_pending` is not the test for "data remains".** It reports
  whether the walk still held a next-page URL when it stopped, and it is FALSE
  at the ceiling. The authoritative signal is the upstream's own total —
  `records_available` with `records_available_basis: "upstream declared this
  total"` — exceeding `records_used`. `JPN_EGOV_DATA_ORG_ORG_0300` files 300 of
  a declared 325 with `more_pages_pending: false`, so a checker keyed on the
  flag calls it complete while 25 declared records are dropped every run.
  `tools/audit_page_ceiling.py` keys on the totals for that reason.

  **And until 2026-10-20 that authoritative signal could not fire for two
  whole classes of row.** The trigger was `page_walk && declared_total >
  available`, so a row making ONE request against an upstream that said it
  held fifty times more disclosed NOTHING; and `hp_run_json` was the only
  place a declared total was ever read, so no XML row in the tree could state
  a remainder whatever its upstream published — 27,258 scheduled XML rows with
  no paging mechanism at all. Both are fixed; `hp_xml_declared_total()` reads
  only the text BEFORE the first record, because a name like `TotalCount` can
  occur as a field OF a record and reading one record's field as the
  collection's size makes the disclosure itself a fabrication.

  Finding that first record needs the record loop's own rule that **a tag name
  is only that name when the next character ends it**: KKJ wraps
  `<SearchResult>` records in a `<SearchResults>` envelope and puts the count
  inside it, so a plain `strstr` for `"<SearchResult"` stops at the WRAPPER and
  the searchable span is the four lines above it. `hptest` 42, 42b and 42c.

* **Probe every offset spelling before concluding a row can page — or that it
  cannot.** 48 KKJ rows declared `page_param = "Start"` and walked 20 pages
  that each re-emitted page 1. `Start`, `Offset`, `Skip`, `From`, `Page`,
  `PageNo`, `Index`, `StartIndex`, `Start_Index`, `First`, `Begin` and
  `Position` were each sent with a real value and each returned the same first
  page, so the row's shape was decided by twelve requests rather than by a
  guess in either direction. **A remedy that names a knob which cannot move is
  worse than none**: "raise max_items/page_max" is right for a walk stopped at
  a ceiling and useless for a row that never walked, and a row with no paging
  is now told to ask the endpoint what it honours and to slice the QUERY where
  no offset works.

  A corollary worth the one request it costs: **count the members of a set
  that looks complete.** These rows covered 46 of Japan's 47 prefectures —
  三重県 was simply absent, and LG_Code=24 answers 5,468 notices.
* `next_path` accepts a `key=value` segment: write **`links.rel=next.href`**,
  not `links.1.href`. Indexing a hypermedia link array positionally breaks when
  a server reorders it, and the failure mode is the engine refetching page 1
  until the page ceiling — every later page lost, with the run still looking
  successful.
* **A KEY MAY CONTAIN A DOT, and a dotted-path resolver that always splits
  cannot see one.** `lib/jsonlist.c`'s `dotted()` split every path
  unconditionally, so `"@odata.nextLink"` — which sat in its next-link list,
  under a comment naming OData as a supported dialect — was looked up as
  `doc["@odata"]["nextLink"]`, which no OData server has ever published. Every
  OData v4 row in the tree stopped at page 1, with the capability claimed in a
  comment two lines above the code that could not deliver it; the same split
  hid `odata.count`, so no OData row could state its remainder either. Both
  resolvers now fall back to the literal key **after** the split fails, and
  only for a path that had a dot to split, which makes it strictly additive:
  every path that resolved before resolves to the same node. Both OData
  spellings of the total are in the declared-total list. Measured on LegCo
  Hong Kong, whose `$inlinecount=allpages` answers `odata.count: 551619`
  beside 200 rows.

  **And `hp_path` in `lib/hpengine.c` is the OTHER COPY**, fixed in the same
  change rather than left to be found later — it resolves the path a ROW
  declares, so `next_path = "@odata.nextLink"` would have split identically.
  This file already records the uid-collision guard existing in three record
  paths and being repaired in one; look for the other copies.

  `hptest` 47, 47b and 47c, all three confirmed to fail under the old
  behaviour — and 47's FIRST version passed under both, because `$top`/`$skip`
  let the cursor inference reach page 2 without the link at all. It names a
  URL with no size parameter now, so the published link is the only route
  there.
* A "CSV" feed is often not comma-separated. DataPlane.org publishes
  `ASN | AS name | ip | lastseen | category`; declare **`csv_delim=pipe`** (or
  `tab`, or `semi` — named, because the manifest is itself pipe-delimited) or
  the whole line lands as one unqueryable cell. **`csv_comment=#`** strips a
  banner before the parse, which matters because URLhaus keeps its column names
  in a `#` line and header parsing would otherwise name every column after a
  comment.
* **A generated row's `id_keys` is a guess until it is measured.** Batch 36's
  generator keyed every openFDA row on the record's FIRST field — an identity
  on four endpoints and a dimension on the rest (`status`, `third_party_flag`,
  `update_type`, whole arrays). The in-page collision guard content-hashes
  such rows, so `stored` matched `emitted` and nothing looked wrong; the cost
  is that every uid is a content hash, so a recall whose status changes is a
  NEW row instead of an update. A key naming a bare ARRAY
  (`establishment_type`) matches no flattened field at all — name the element
  (`establishment_type.0`). The same batch's World Bank `country/all` rows
  read 200 of 17,490 country-years, one request per run: the seventh discard
  shape, a limit asked of the upstream (`tools/audit_url_limits.py`).
* Titles: the engine will key a record on its first non-empty scalar rather than
  drop it, so a row without `title_keys` still emits — but it emits titled
  `<record_type> <whatever came first>`. Declare `title_keys`/`id_keys` for
  anything whose fields are not named `name`/`title`/`id`.
* **`{date:FORMAT}` / `{date:FORMAT:±N}`** in any templated URL is today's UTC
  date shifted N days, through strftime (`{date:%d-%m-%Y:-2}`). For an
  upstream that answers one day at a time; without it a row pinned its authoring
  day and fetched that one day forever while reporting success.
* **`array_path = "a+b+c"`** (HP_JSON) emits several sibling arrays of one
  response — SIDOF's morning, evening and extraordinary editions. An absent one
  is not an error; none at all is the declared-path-missing case.
* A walk whose URL carries no page number (or `page=0`) asks for page 1 next and
  compares it with the first page: identical means 1-based, continue at 2;
  different means 0-based and page 1 was new data. It used to jump to 2, so
  every 0-based API lost its second page (Diavgeia, 99 of 100 records).
  Paged JSON rows stop on repeated RECORDS, not a repeated body, so an ignored
  cursor plus a changing envelope (a timestamp) no longer re-emits 20 pages.
* CSV: the unterminated-quote repair fires only on a real malformation — a long
  cell whose closing quote is followed by the delimiter or a line end is a cell
  (`csv_parse_wellformed()` skips the repair entirely, for xlsx-written text).
  Blanks before an opening quote are padding in every mode: abuse.ch writes
  `"a", "b"`, and comma mode used to keep the quotes and split tags on commas.
* **A record's `body` is text, never its JSON** — and the sink no longer
  trusts that it is. `socrata-sf-business-registrations` passed each
  licence's JSON as `body` while stamping the same "DataSF open data" /
  "San Francisco, CA" values on every record, and `core/simhash.c`
  fingerprinted all 368,735 as near-duplicates: one false cluster, and a band
  bucket each insert had to scan (23 records a second, until the body became
  the business's name, owner, address and industry; then 28 min for all of
  them, in 26,883 real clusters). 205 hand-written collectors pass the JSON
  as `body` (309 sites, 2026-10-25), so the sink now indexes and fingerprints
  a JSON body by its VALUES, the way it indexes `properties`
  (`fts_segment_body()`, core/fts_schema.c, in all five places a body is
  segmented); the stored body is unchanged. Measured on two of them, the
  JSON body alone made no false cluster — IRS exempt orgs' largest cluster
  is 267 chapters of "PTA NEW YORK CONGRESS" before and after, and New
  Zealand charities is 100 records in 100 clusters — so what the change buys
  is keys out of search and fingerprints; a collector that stamps constant
  values on every record still needs a real text body of its own.
* Use `jo_strcasestr`/`jo_memmem` (`lib/jocore.h`), never `strcasestr`/`memmem`:
  glibc declares them only under `_GNU_SOURCE`, which this tree never defines,
  so on Linux CI they were implicitly declared with a truncated return.

Every source self-registers with `REGISTER_SOURCE` (or `HP_REGISTER_TABLE`) and
is both schedulable (`update_interval_sec > 0`) and dispatchable as an
entity pivot. There is no separate "service" type. Dispatch resolves a
misspelled id to the nearest ENTITY PIVOT only, and runs it under the resolved
id; it used to run under the misspelling and log the failure against the
healthy source.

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

## Pivot repair: the right sample, then the cause (2026-12-06)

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

## Embedding pipeline and tenancy (audit of 2026-10-02)

`embedding-backfill` (core/embed_pod.c) embeds new and changed rows into
`intel_vec_v2`; `/api/intel/semantic` queries it on a worker thread, never the
event loop. What it guarantees now, each pinned by `tests/unit/test_embed_pod.c`:

* Re-fetched rows whose text did not change are marked seen, and the delta walk
  resumes from a saved keyset — it used to rescan the same first 2,000 uids
  every tick and stop embedding new rows for good. `JO_EMBED_MAX_PER_RUN`
  counts rows SENT; `JO_EMBED_MAX_WALK` bounds rows looked at.
* A batch the server refuses is retried row by row; a row that fails alone goes
  to `intel_vec_failed` and is skipped until its text changes. Coverage reports
  `failed_count` and a sample. Text is cleaned to valid UTF-8 before sending.
* The model is identified from `/v1/models` and stored only with the first
  successful write; a failed detection skips the tick. A same-dimension model
  swap is refused by the pod AND by queries (503), and `service_vec` uses the
  same identity rule.
* A row's date is `published_at` only when it is ISO, else `fetched_at` — epoch
  and dd/mm/yyyy dates used to make rows ineligible and uncounted.
* Distance is L2. llama-server returns unit vectors, so the ranking equals
  cosine (d² = 2 − 2cos).

**One vector library, several indexes (2026-10-12).** `lib/vecindex.{c,h}` is
the only implementation of model identity, dimension probe, incremental upsert
by (key, text hash), KNN with metadata filters, coverage and RRF fusion; every
index below is built on it and listed under `vectorIndexes` in `/api/status`.
**Never `ALTER … RENAME` a vec0 table** (its shadow tables do not follow), and
never put two models' vectors in one index — image vectors have their own.

| index | holds | read by |
| --- | --- | --- |
| `intel_vec_v2` | items; `tenant_id` partition, `source_id`/`ts`/`record_type` filter INSIDE the search (the old `intel_vec` is migrated by copy, not re-embedded) | `/api/intel/semantic` (+filters), `sort=hybrid`, `/items/:uid/similar`, `/cases/:id/related`, Nearby `q`, `/timeline?q=`, the corpus lookup, prompt record ranking, stories/novelty, semantic alerts |
| `service_vec` | every registered source's card (kind pivot/scheduled/pod, aliases from `core/service_aliases.c`), incremental | phase-1 routing (pivots only; type-first since 2026-12-04, below) and per-round routing, `/api/sources/semantic`, `service_vec_route_sources`, canonical category votes, layer review, `batch_exclusions.py --semantic` |
| `entity_vec` | entity name + romaji, partitioned by type | merge candidates for the LLM judge (nothing auto-merges), `/api/entities/search?mode=hybrid` |
| `fewshot_vec`, `anomaly_vec` | the analysis examples (`grammars/fewshot_analysis.jsonl`), past anomalies | per-query few-shot selection, triage memory |

`embed_hook_register()` (core/embed_pod.h) runs after each committed batch
with the vectors in hand — stories (`story_id`, separate from simhash's
`cluster_id`), `novelty`, and natural-language alert rules are evaluated
there, never by an embed call on the ingest path. **Every similarity threshold
lives in ONE registry, `core/thresholds.{c,h}`** (2026-10-21), and is read
through `threshold_get("<key>")` — never a module-local `getenv()` or a bare
constant at the comparison. Resolution per key: a runtime override in
`settings_thresholds` > its env var (the same names as before; an unparsable or
out-of-range value is ignored, as it always was) > the module's compiled
constant, which stays in its header as the documented default. The DB layer is
cached in memory (loaded by `threshold_migrate()` from `db_open`, refreshed on
every write), so a hot path never touches SQLite. Eleven keys:
`entity_vec_cos_floor` 0.80, `story_tau` 0.85, `alert_sem_threshold` 0.82 (a
rule's own `threshold` still wins), `relevance_sim_min` 0.40,
`suggest_min_cos` 0.50, `resolve_emb_min_cos` 0.60, `resolve_emb_margin` 0.10,
`camera_dup_cosine_min` 0.97, `repair_sem_cos_floor` 0.70 and
`corpus_vec_max_distance` √2 (an L2 distance — lower is stricter) and
`route_min_cos` 0.55 (which scheduled sources a question with no entity is
routed to — every one at or above it, no count cap). Operators
move them live, without a restart, through `GET /api/admin/thresholds` (value,
`source` db|env|default, default, min, max, env) and
`PUT /api/admin/thresholds/:key` `{value}` | `{reset:true}` — platform-operator
gate, a value outside [min,max] is a 400 not a clamp, every change an
audit-chain row (`threshold.set` / `threshold.reset`, old and new value) — from
Admin › Thresholds in the web client and Admin › Similarity thresholds on iOS.
**A new similarity cut-off gets a row in that table**, not its own getenv.
**THEY HAVE NOW BEEN MEASURED ON THE PRODUCTION MODEL** (2026-10-23 — this
paragraph said "none has been measured" until then, and the values had been
chosen from typical multilingual-e5 scores and tested against a stub). A real
server was stood up for it: llama.cpp built from source and
`multilingual-e5-large-q8_0.gguf`, the file this tree's own notes name as the
production model, answering `/v1/embeddings` with 1024-d unit vectors and
WITHOUT the e5 `query:`/`passage:` prefixes, because `core/service_vec.c`
measured those worse here and defaults them off. Full readings:
`docs/measured-thresholds-2026-10-23.{md,tsv}`. Three results:

* **`story_tau = 0.85` is right, and now measured.** 200 positive pairs (two
  items sharing a simhash `cluster_id`) against 200 negatives (different
  cluster AND different source) separate COMPLETELY: positives 0.9395 at the
  10th percentile and 1.0 at the median, negatives topping out at 0.8372. Best
  F1 cut-off 0.8372 at F1 = 1.000, and the value in force achieves precision
  1.000 and recall 1.000 with headroom on both sides.
* **The UNRELATED band on this model starts at 0.69, and SIX of the eleven
  cut-offs are below it.** 300 question ↔ unrelated-record pairs across 30
  sources score **0.6874 to 0.8448** (median 0.7641) — so `relevance_sim_min`
  0.40, `suggest_min_cos` 0.50, `route_min_cos` 0.55 and `resolve_emb_min_cos`
  0.60 admit **100%** of unrelated pairs, `repair_sem_cos_floor` 0.70 admits
  99.3%, and `corpus_vec_max_distance`'s L2 ceiling of √2 admits 100% (the
  observed unrelated L2 range is 0.5572–0.7906, so √2 is twice the maximum).
  `route_min_cos` was re-measured in its OWN space — a question against a
  source CARD, not a record — and the minimum of 300 such pairs is 0.7261
  against a cut-off of 0.55, so a question with no entity routes to every
  scheduled source. `entity_vec_cos_floor` 0.80 admits 14% and
  `alert_sem_threshold` 0.82 admits 2%: those two are real filters.
* **What that does NOT license.** It says a cosine cut-off on this model must be
  **above ~0.85** before it rejects anything, because that is where the
  unrelated band ends (0.8448) and the known-same band begins (0.9395). It does
  not say what each value should be: that needs positives — pairs a human marked
  "these two SHOULD match" — which exist nowhere in this tree, and the tool
  reads them from a `--labels` file exactly so nobody invents them. **Nothing
  was changed.** `docs/threshold-labels.jsonl` is the next step and it is human
  work.

  **The tool for that human work is `tools/threshold_label.py`** (2026-11-16,
  the owner's decision: a labelling page, not a guessed value). `candidates`
  draws pairs for the seven pair-judgeable keys from a REAL, populated
  database (questions from `search_run_owners`/`search_history`, records,
  entities, semantic alert rules, and source cards from
  `--dump-source-cards`); with `--embed-url` they are spread over the whole
  score range so the verdicts land around the boundary, without it
  word-overlap pairs are mixed with random ones. A pool the database does not
  have yields NO pairs and says so — a never-searched database offers no
  question-based pairs rather than invented questions. `serve` is a page on
  127.0.0.1 that shows one pair at a time, hides the score so it cannot anchor
  the verdict, and appends `{"key","a","b","same","note"}` lines to the labels
  file `measure_thresholds.py --labels` reads; a resumed session skips what is
  already labelled. Its `--self-test` is in `make tools-selftest`.

Running the harness for real also found three defects in it, the worst being
that **its negative set was EMPTY on a real database**: `pairs_story` read a
prefix `order by cluster_id` and then required two different sources, and on a
412,521-row database holding 31 sources every row in that prefix came from ONE
source — `n_neg = 0`, "ONE CLASS ONLY", after a full embedding run. A sample
taken off the head of a collection is not a sample of the collection, which is
the same error this tree recorded the same day for a record key measured on an
800-row sample. It samples per source now. Also: `in_force` was blank on every
key because nothing resolved the DEFAULT MACRO out of `core/thresholds.c`, so
the two columns that judge the value we ship could not be computed at all; and
only **six of the eleven defaults are in a header** — the other five are in
`core/thresholds.c` itself — which this paragraph used to assert the other way
round.

**The harness itself** (2026-10-22,
`tools/measure_thresholds.py`): it reads the eleven keys out of
`core/thresholds.c` rather than copying the table, asks a real server on the
same `/v1/embeddings` contract `core/llm.c` uses, and reports each key's
positive/negative score distributions, the best-F1 cut-off, and the precision
and recall the value IN FORCE achieves. It refuses to run without a real
server and says why — a stub is what produced the numbers it exists to
replace. Three keys have a label that is not circular (`story_tau` from
simhash `cluster_id`, since `story_id` was assigned BY `story_tau`;
`entity_vec_cos_floor` from `norm_key`; `camera_dup_cosine_min` from
`sha256`); the other eight judge a query against a record, no stored human
verdict exists, and they read UNLABELLED with a distribution only. No label
file is shipped on purpose: invented verdicts fed to the tool would turn the
guess into a "measurement". `resolve_emb_margin` is a GAP between a best match
and a runner-up, so it cannot be measured from pairs at all and says so.
`--self-test` runs from `make unit` and pins the one error that inverts a
reading silently — that an L2 distance is swept the opposite way to a cosine.
Without `JO_EMBED_URL` every feature falls back to its pre-embedding
behaviour byte for byte; that is pinned per feature in `tests/unit/`.

Tenancy: OSINT records are one shared corpus (tenant `legacy`, uid
`source|key`). A search run is not: its summary row is written under the tenant
that started it, `/api/intel/items`, `/search` and `/items/:uid` read "this
tenant + the shared corpus", and `/api/search/results` plus the SSE stream
answer the owner tenant (or the run's `stream_key`) only.

Workspace = tenant, and **everything a workspace authors is readable by all of
its members** (decided 2026-10-05): OSINT runs and their syntheses
(`GET /api/search/runs`), saved searches, search history, case notes. Reads
carry `user_id` + `mine` and `meta.scope`; `?mine=1` narrows a list (and its
`total`) to the caller. Edits, deletes and clearing history stay with the
author. Nothing crosses workspaces — `test_search_runs_workspace.c` and
`test_saved_search_workspace.c` pin both halves. A case VIEWER reads only;
content writes are analyst+ or the case's lead or a contributor
(`test_case_roles.c`). The case list and the case detail both carry the
caller's `my_case_role`, so clients gate on that same rule.

Search history holds every COMMITTED search (2026-10-09): the clients
`POST /api/search-history` on submit / opening a result / a committed URL's
results — never per keystroke, since `/api/entities/search` serves a
search-as-you-type box — and `searchapi.c` records an OSINT run at start.
The same search by the same person within `SS_HISTORY_MERGE_SEC` refreshes one
row instead of copying it. Do not record from the search routes themselves. List routes answer
`page:{limit,offset,count,total,has_more}`, `total` measured under the same
filters as the rows.

CORS is an explicit allow-list or nothing: `JO_CORS_ORIGINS` (comma-separated
exact `scheme://host[:port]`) is echoed with `Vary: Origin` and preflights are
answered before auth; unset, no CORS header is sent at all. It used to be a
hard-coded `*` on every reply — a cross-origin deployment of the web client
(`VITE_API_HOST`) must now set the variable. Local dev goes through the Vite
proxy and needs nothing.

## Search routing: type first, then check what the model said (2026-12-04)

The phase-1 menu was the 60 pivots nearest the RAW QUERY, and the model's
entities went from its JSON straight to `add_task`. Both are right for a
sentence and wrong for what a search box mostly receives — a bare entity,
whose similarity to a paragraph of English is noise. Four changes, one
measurement, all in `core/pipeline.c` + `core/route_types.{c,h}`:

* **A routing evaluation set exists**: `docs/routing-eval.tsv`, 63 labelled
  queries (36 bare entities, 27 sentences) naming the pivots that must ALL be
  on the menu. `japanosint --route-eval docs/routing-eval.tsv [ctx_tokens]`
  scores it by calling `osint_phase1_menu()` — the function the search calls —
  with no LLM. **A change to routing is measured with it before and after**;
  full readings in `docs/routing-eval-2026-12-04.md`.
* **The menu is type-first.** The query's SHAPE (whole query, then tokens)
  names entity types; pivots LABELLED for a type take two thirds of the menu
  (one third when the type is a GUESS — one to four plain words with no
  function word are taken as a name), interleaved with the similarity ranking
  so a budget cut keeps both. When the query IS the entity the typed part is
  in a fixed order, canonical pivot first; inside a sentence, by similarity.
  Measured on bge-m3 Q8 (the production model, served by llama-cpp-python
  rather than launch.sh's llama-server, unit vectors, no prefixes): bare
  entities with every expected pivot offered went **9 → 35 of 36**, sentences
  24 → 25 of 27, expected pivots offered 52 → 99 of 103; on
  nomic-embed-text-v1.5, 4 → 35, 24 → 25, 39 → 99. `JO_ROUTE_TYPED=0`
  restores the old menu and reproduces the old numbers.
* **The 9-type card mask could not carry this** and is untouched: it folds
  domain/IP/ASN/URL into one bit and labels 150 of 2,231 pivots, none of them
  hand-written. Labels come, in order of authority, from hpengine's own
  `want` gate (`hp_want_matches`, the test `hp_run` applies), the parameter
  name the entity token is bound to, and a hand table of 143 hand-written
  pivots in `core/route_types.c`, each row restating that pivot's own
  description. **297 of 2,231 pivots are labelled; the other 1,934 are never
  offered by type and never refused by type.** A new hand-written pivot that
  takes a shaped entity gets a row there.
* **Deterministic checks sit between the model and dispatch**
  (`reconcile_entities`): an entity whose value does not occur in the query
  (case, whitespace and `-()` ignored) is dropped as invented; the same value
  twice is folded; a query that is one shaped entity is that entity — also
  when the analysis produced none, so a bare IP with the model down still gets
  its pivots; an authoritative shape (email, ip, cve, asn, subnet, mac,
  coordinates) sets the type, domain/url only swap; a labelled pivot is not
  dispatched for a shaped type it does not take, and an entity left with
  nothing gets up to four pivots its type is primary for. Names, companies
  and free words are left entirely to the model.
* **A follow-up round's entity must be grounded**: it has to occur in the
  results text that round was shown, or in the query, under the same
  normalisation — otherwise it is not dispatched and not written to the
  entity graph as `pivot_discovered`.

**Every one of those corrections is a stage NOTICE on the run record**
(`entity_not_in_query`, `entity_duplicate_folded`, `entities_folded_to_query`,
`entity_taken_from_query_shape`, `entity_type_set_by_shape`,
`pivot_refused_for_entity_type`, `pivots_assigned_by_entity_type`,
`chained_entity_not_in_results`) — never silent, and not `degraded`. Rule 2 is
about data; a value the query does not contain is the model's guess, and a
pivot run on it attributes someone else's records to this search (4d).

Found on the way: the few-shot examples route to `PORT_SCANNER` and `PRTIMES`,
which are registered but are not entity pivots, and teach `PASSWORD_CHECKER`
for an email though it takes a password. Not changed here.

NOT covered: the menu and the checks have not been run against a live
analysis model (none on the machine) — the checks are pinned on fixed model
output in `test_route_reconcile.c`; the per-round menus are still similarity
only; a chained entity is grounded but its pivot is not label-checked; the
registry-order fallback is not typed (it lists ~640 bare ids at a 16k context
and already offers 63 of 63); an aircraft registration, a bare IMO number and
a 法人番号 have no shape; a Japanese sentence written without spaces is one
token and is guessed to be a name; the hand table was read off descriptions,
not off each collector's code. Tests: `test_route_types.c`,
`test_route_reconcile.c`, `test_service_vec.c` (typed menu).

## Infrastructure audit (W1a–W2a, merged 2026-10-12)

The `claude/audit-fixes-and-embeddings` work, integrated into main with its two
failing tests repaired. What it guarantees, and the knobs it adds:

* **Auth off the loop.** The JWKS is refreshed on its own thread, never fetched
  inside a request; break-glass tokens verify and every use is audited.
* **The audit log is a hash chain** (`audit_events`); verification reports
  unchained rows. Collector runs started through the API are gated by role and
  a per-user budget.
* **Outbound politeness / SSRF** (`core/hostgate.c`): per-host capacity and
  `Retry-After`; the camera proxy refuses LAN, metadata and link-local
  targets, always — there is no LAN opt-in (`JO_CAMERA_ALLOW_LAN` was removed
  2026-10-20; tests use `hostgate_camera_test_allow_lan()`).
  **ffmpeg's own sockets are boxed too** (2026-10-22, `core/netjail.{c,h}`):
  every network run of ffmpeg/ffprobe goes through a per-child forward proxy
  (http/https/hls) or a pinned relay (rtsp/rtsps) that resolves each name once,
  judges every answer under the camera policy and connects to what it judged —
  so a live playlist's later segments and a re-resolved name are judged, not
  just the first URL. On Linux the child also runs in its own network
  namespace (a user namespace when not root) whose only listener is that
  proxy, so an RTSP redirect or a `tcp://` segment has no route at all. Where
  namespaces are unavailable it degrades to proxy-only, and
  `GET /api/admin/ffmpeg/capabilities` → `network_sandbox` says which.
  rtmp/tcp/udp network inputs have no boxed path and are refused.
  `test_netjail.c` decodes a real HLS frame through the box when ffmpeg is
  installed (CI installs it), as root and as an unprivileged user.
  **Every outbound fetch refuses private addresses BY DEFAULT** (2026-11-12,
  the owner's decision "block by default"): loopback, RFC1918, CGNAT,
  unique-local, link-local and metadata, on the URL, every redirect and the
  resolved address. `JO_HTTP_BLOCK_PRIVATE=0` restores the old floor (metadata
  and link-local only). The operator's own service endpoints — the LLM,
  embedding and vision servers, the IdP's JWKS — are exempt by an explicit
  per-call flag, `http_request_service()`, never by a host list (a list built
  from those URLs would also admit a collector URL naming the same
  `127.0.0.1:8080`). A unit test talking to a 127.0.0.1 stub sets
  `JO_HTTP_BLOCK_PRIVATE=0` before its first request; `test_llm_queue` does not,
  on purpose, so it proves the exemption end to end. **The operator's egress
  proxy is not a target either** (2026-11-14): behind a forward proxy the peer
  libcurl connects to is the PROXY, and this tree's own cloud container runs
  one on `127.0.0.1` — the first strict build refused every fetch the engine
  made, in under a second, while `JO_HTTP_BLOCK_PRIVATE=0` stored 429 records
  for the same run. A peer that is exactly an endpoint named in the proxy
  variables libcurl reads (`https_proxy`, `http_proxy`, `all_proxy`) is
  allowed, matched on address AND port, so another port on the same loopback
  address is still refused (`test_http_egress_proxy.c`). **A security default
  must be measured through the real egress before it ships**: every unit test
  passed, because no unit test runs behind a proxy.
* **Workspace keys are used for that workspace's pivots** (2026-11-12, the
  owner's decision): a pivot dispatched for a workspace
  (`osint_dispatch_tenant()`) resolves the hp row's `key_env` from that
  workspace's saved key (`keysapi_tenant_secret()`) before the environment, and
  a scrub sink redacts the key from every record the run emits or stores —
  `core/intel.c` only redacts environment values. Scheduled runs keep the
  environment. **The records such a run fetches are that workspace's**
  (2026-11-14, the owner's decision): stored under its tenant and a
  workspace-qualified uid (`<source>|ws:<tenant>|<key>`), because the upsert
  never rewrites `tenant_id` — under the plain uid a record the shared corpus
  already held would stay shared. A run with no workspace key stores in the
  shared corpus as before. `test_tenant_pivot_key.c` pins it end to end.
  **Hand-written collectors see workspace keys too** (2026-11-16): a
  collector names its credential only when it reads it, so the dispatcher
  installs a thread-local resolver for the run (`jo_env_resolver_set`,
  `lib/joenv.c`) and decides privacy and scrubbing LAZILY — from the first emit
  after a workspace key was handed out, the rows are the workspace's (tenant +
  `ws:` uid) and every value handed out is redacted. **So a collector reads a
  credential through `jo_getenv()` or `jo_env()`, never `getenv()`** — 177
  such reads across 123 collector files and `lib/threatintel.c` were moved
  when this landed, because a direct `getenv` is a workspace key that silently
  never arrives. Only a known-credential name resolves
  (`keysapi_tenant_secret` checks the list on READ, not only on save), so a
  stray `tenant_secrets` row named `JO_HTTP_BLOCK_PRIVATE` cannot reach a
  collector's configuration; both halves are pinned, and each fails the test
  when removed.
* **The platform audit chain is readable**: `GET /api/audit[/verify]?scope=platform`
  reads the rows written under the reserved `platform` tenant (break-glass,
  cadence/threshold edits, collector runs, raw evidence reads), for a platform
  operator only (`opgate_check`, the `/api/admin/thresholds` gate) and 403
  otherwise; an unknown scope is a 400, never the workspace's chain
  (`tenantapi_audit_chain()`, `test_audit_chain.c`).
* **LLM queue**: bounded lanes (`JO_LLM_QUEUE_MAX`, default 64 waiting; a job
  waits at most `JO_LLM_QUEUE_WAIT_FACTOR` × its timeout, default 4), no retry
  after a timeout, queue time reported apart from model time;
  `JO_EMBED_QUERY_URL` (default `JO_EMBED_URL`) serves query-time embeds on
  their own slot, and both servers' `/v1/models` must agree. Triage and
  translation inputs are FENCED as untrusted text; a run's synthesis row is
  neither translated nor mined for entities. An LLM outage is NOT charged to
  the items it was asked about (only an answer the model gave is).
* **Scheduler**: `JO_SCHED_WORKERS` defaults to **40** (ceiling 128; was 8 and
  32, the owner's decision of 2026-11-16) — the fleet needs ~38 busy workers to
  hold the 6 h policy (~529,000 runs a day at a 6.2 s mean run), and the old
  ceiling SILENTLY clamped a request for 40 to 32 (`busy=32/32`); every
  scheduler knob now says on stderr when its value is clamped. Measured
  against one database, 240 s each, boot ramp off: 8 workers 250 runs (median
  run 1.8 s), 32 483 (3.8 s), 40 479 (5.2 s); no `EMIT-FAILED` and no
  "database is locked" at any of them, so SQLite is not the limit. **In this
  container throughput plateaus at ~2 runs/s between 32 and 40** — extra
  workers only lengthened each run, which is this container's egress, not the
  database — so whether 40 delivers the ~6 runs/s the 6 h lap needs is a
  property of the deployment's network and is unmeasured from here. Read the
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
  a maintenance lane (`JO_SCHED_MAINT_WORKERS`, 2) that collectors and pods
  never share, real cancellation; `log-retention` prunes fetch_log, anomalies,
  repairs and alert deliveries/events in `JO_RETAIN_BATCH` (5,000) batches.
* **Alerts**: shared-corpus rows meet every tenant's rules, and alert_events is
  UNIQUE(rule_id, item_uid) — one event per (rule, item), even under racing
  double-fires.
* **Breach**: an audited reveal that carries a reason (iOS sends it), paged
  search off the loop, a keyed lookup hash, and a corpus root of
  `$JO_BREACH_DIR`, else `$JO_REPO_ROOT/data/breach`, else the repo the binary
  was built from — never a path written into the source.
* **Detail hops** (hpengine): one admission point, `hp_detail_admit()`, spends a
  per-run budget of a count (default 1,000, was 25) and a clock
  (`JO_HP_DETAIL_SEC`); every record it did not reach carries
  `_detail_pending`, and the run files a `detail-truncation` notice with the
  counts. Every mode deepens, not only JSON.

**The client address behind a reverse proxy is `JO_TRUSTED_PROXIES`**
(2026-11-24, `core/clientip.{c,h}`): every per-IP limit and audit row used the
socket's peer, which behind nginx is the proxy for every request — one shared
break-glass and isochrone bucket. `X-Forwarded-For` is believed ONLY from a
peer in that list (addresses or CIDR blocks), read from the RIGHT so an
address the client wrote itself is never taken; unset, the peer is the client
as before. `httpd.c`'s `req_client_ip()` is the one reader — **a new per-IP
limit calls it, never `mg_print_ip` on `c->rem`**. `test_clientip.c`.

**`test_source_category` has a TSan job of its own** (2026-11-24): it grew
from 765 s to 2,076 s under the sanitiser as the registry went from 58,055 to
105,208, half of a 73-minute job, and runs near the 90-minute ceiling had been
cancelled. `tests/unit/run.sh` takes `JO_UNIT_SKIP=<regex>` beside
`JO_UNIT_ONLY` for the split.

The concurrency gate (`tools/ci_concurrency_gate.sh`) keeps three `/api/status`
LOOPS running for `LOAD_SEC` (12 s) rather than three single requests: a build
now takes ~0.25 s, which left the old gate passing or failing on timing. CI
runs it with a 0.5 s health limit.
