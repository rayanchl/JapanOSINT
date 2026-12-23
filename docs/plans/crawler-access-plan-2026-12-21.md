# Crawler access plan: the most capable crawler that stays legal (2026-12-21)

Owner's ask (2026-12-21): plans for anti-bot, anti-paywall, anti-cookie-banner
handling — "the most intrusive legal crawler" — and a re-probe of every domain
not done or poorly done.

This plan has three tiers:

* **Tier 1:** honest browser behaviour. Build it.
* **Tier 2:** owner decisions, each with its legal risk stated.
* **Tier 3:** methods that fail the "legal" condition. They are not built.

The tiering is engineering judgement, not legal advice. The jurisdiction notes
at the end say where the risk sits.

## What is actually blocking us: measured, not guessed

The 5,276 rejection lines of batch 95 (`docs/rejected-sources-batch95.\*.tsv`)
were tallied by reason. The counts are keyword counts, so treat them as
orders of magnitude.

|Blocker|Rows|Tier|
|-|-|-|
|HTTP 403 to our agent|177|1: per-host agent bisection|
|Page renders only in JS (DSpace 7 Angular, SPAs)|\~400|1: find the JSON API behind the page|
|Stateful forms (ASP.NET `\_\_VIEWSTATE`, JSESSIONID, POST)|100s|1: form/session flow|
|DNS failures under load (WSL proxy)|251|done: probe retries EAI\_AGAIN (60224da8)|
|Timeouts|99|1: per-row timeout, off-peak, pacing|
|Cloudflare/Akamai/Imperva/DataDome challenge or wall|\~59|2|
|HTML search pages the probe cannot judge (FILTER\_UNCHECKED)|\~60|1: tool fix|
|CAPTCHA|5|3 (never solved; use the alternatives)|
|Paywall|1|1 for metadata; 3 for stripping|
|Cookie banner|3|1|

Defeating protections (challenges, CAPTCHAs, paywalls: about 65 rows) is a
small fraction of what we lose. Most of the loss (about 1,000+ rows) is the
crawler not yet behaving like an ordinary browser: sessions, forms, and the
JSON behind a rendered page.

## Tier 1: build it (honest browser behaviour)

1. **Per-host agent bisection for every 403.** Use the existing ladder in
`core/host\_agents.def`, cheapest first: engine agent → `HA\_NOCOLLECTOR` →
`HA\_CONTACT` → `HA\_COMPAT` → `HA\_BROWSER`. Record the measurement beside
each entry. One agent owns the file, so there are no edit races.
Target: the 177 hosts in the batch-95 rejected lists, plus older batches.
2. **Session cookie jar per run.** Many court, jail and offender portals set
`ASP.NET\_SessionId`, `JSESSIONID` or a load-balancer cookie on the first
GET and refuse the next request without it. The engine fetches statelessly
today. Add an `hp\_source` opt `session=1`: one cookie jar for the run (the
libcurl cookie engine, in memory, discarded at the end of the run). Add it to
`STR\_OPTS`/`INT\_OPTS` in `gen\_hp\_batch.py` and the probe in the same change.
3. **Form flow: `form\_prefetch`.** For WebForms portals, GET the form page, lift
`\_\_VIEWSTATE`, `\_\_EVENTVALIDATION` and `\_\_VIEWSTATEGENERATOR` (and any hidden
input named in the row), then POST the search with them. This is exactly the
request a browser sends when a person types a name and clicks Search.

   * It unlocks most US state sex-offender registries, county jail rosters and
clerk-of-court case searches. These are the thin slices: 70 / 89 / 450.
   * Measure each portal's terms first. Some state registries publish a bulk
download or answer a public-records request with the full file, and that
is better than pivots.
4. **Cookie banners.** A consent banner is UI and does not gate the data. For
the 3 sites where the banner gates content:

   * Send the cookie the site itself sets when a visitor clicks Accept or
Refuse (OneTrust `OptanonAlertBoxClosed`/`OptanonConsent`, IAB TCF
`euconsent-v2`, Didomi `didomi\_token`, Cookiebot `CookieConsent`).
   * Prefer the REFUSE value. We want the data, not tracking, and refusing is
the GDPR-clean choice.
   * Put them in a per-host table, `core/host\_cookies.def`, measured like
`host\_agents.def`.
5. **Find the JSON behind a rendered page (XHR discovery).** This is a TOOL,
not an engine change. `tools/xhr\_discover.py <url>` renders the page once in
headless Chromium (Playwright, in WSL) and lists every JSON/XHR request the
page made: URL, method, body and response shape. The row is then authored
on that API with the normal engine.

   * DSpace 7 is the measured case: 138+ rows failed "nojson", and DSpace 7 has
a public REST API (`/server/api/discover/search/objects`).
   * The engine stays curl, so there is no browser in the hot path.
6. **An engine render mode (`HP\_RENDER`) only where no API exists.** A
sidecar (Chromium `--headless --dump-dom` behind a local socket, one page at
a time, paced) returns the rendered DOM to the existing HTML mode.

   * Opt-in per row; measure the memory cost before shipping.
   * The PC already lost one live run to low memory (2026-12-14), so the
sidecar needs a hard memory cap.
7. **Pacing and retries that look like a careful person, not a flood.**

   * Per-host gap (`jo\_http.Pacer`, 1 s today).
   * Honour `Retry-After`.
   * Back off on 429/503.
   * Run big walks off-peak in the publisher's timezone.
   * The KKJ case (2026-12-19) showed that a 3 s gap turns "stopped answering
after 30 requests" into 54 complete date ranges. Pacing is an access
method, not a courtesy.
8. **Vantage points.** Geo-restricted public data is read from a legitimate
in-country connection (this PC already reaches `.gov.cn` hosts that cloud
runners cannot). That is not evasion: the publisher serves that region.
9. **Probe-tool gaps.**

   * FILTER\_UNCHECKED on HTML search pages: let a row declare the no-match
marker (`nomatch\_text=`) so the probe can judge them.
   * Report `CHALLENGE`/`BOT\_WALL` with the vendor named.
   * Retry DNS (done).
10. **Paywalled news and research, legal routes.**

    * Publisher RSS and headline/summary metadata (most news rows already).
    * Publishers' own free-key APIs (Guardian Open Platform, NYT, etc.).
    * Unpaywall / OpenAlex for open-access copies of papers.
    * The Wayback Machine availability/CDX API for archived public copies.
    * The owner's OWN subscriptions through `jo\_needs\_credential`, where the
subscription terms allow automated reading.

## Tier 2: owner decisions, with the risk stated

* **Passing a non-interactive JS challenge (Cloudflare "Just a moment",
Akamai sensor) in a real headless browser** (\~59 rows).

  * Running the site's own JavaScript is what any browser does. But the
challenge is the operator's explicit signal that it filters automated
clients.
  * Lower risk: public-sector data that the law requires to be public (US
registries, court notices), at a low rate, with an honest agent.
  * Higher risk: commercial sites whose terms forbid scraping.
  * Recommended first: ask the publisher for API/bulk access or an allow-list.
Many state agencies answer a public-records request with the full dataset.
* **People-search sites (owner: in scope).** These are commercial sites whose
terms usually forbid automated use. Reading their open search at a low rate
is a breach-of-contract risk rather than a criminal one in the US and UK.

  * Storing EU/UK residents' personal data makes the operator a GDPR
controller: it needs a lawful basis (a legitimate-interest assessment), a
retention limit, and a way to honour erasure requests.
  * That is a product decision, not a crawler setting.
* **robots.txt.** It is not law in most places, with one exception, no legal concerns here.



## Tier 3: not built, because these fail the "legal" condition

Owner's decision 2026-12-21: no paywall stripping and no posing as Googlebot
(or any other crawler's agent or referer).

* **CAPTCHA-solving services or models.** CAPTCHA bypassing is tolerable.

  * No criminal charges
  * Alternatives: bulk files, records requests, official APIs.
* **Stripping paywalls** (removing overlays, spoofing a Googlebot referer or
agent to receive the free copy, shared or leaked accounts).

  * This circumvents a technical measure that controls access to copyrighted
work: DMCA §1201 in the US, and the EU InfoSoc art. 6 equivalents.
  * It is deceptive in the agent/referer case.
* **IP rotation or residential proxies to get around a block.** Continuing
after a publisher has blocked you is the clearest "without authorization"
case in US law (Craigslist v. 3Taps). The UK Computer Misuse Act and the
French Code pénal art. 323-1 read the same way.
* **Browser-fingerprint spoofing aimed at defeating bot detection.** This is also a legal technique acceptable.
* **Anything leaked or breached.** Owner's rule, unchanged.



## Re-probe programme (the "not done or poorly done" domains)

|Area|Now|Action|
|-|-|-|
|US sex-offender registries|70 rows|Tier 1 #3 (form flow) and #2 (sessions) per state portal; bulk files / records requests where offered; vendor platforms enumerated per tenant|
|US jail rosters / arrest logs|89|XHR discovery (#5): most vendor rosters are SPAs over a JSON API; enumerate tenants|
|US records (SOS business, licences, assessor)|1,259 written, 4 probed|Run the probe (agent); form flow for WebForms SOS sites|
|US courts|450 of 950|Form flow for clerk portals; FILTER\_UNCHECKED tool fix (#9)|
|DSpace 7 repositories|\~140 failed "nojson"|Re-author on `/server/api` (#5)|
|177 hosts answering 403|rejected|Agent bisection into `host\_agents.def` (#1), then re-probe those rows|
|251 NET\_ERR (DNS)|rejected|Re-probe with the retrying probe (60224da8)|
|Europe legal ×3, Europe cameras, international wanted, people-search|not started on 2026-12-21|Resumed discovery run|
|Older batches' rejected lists (`docs/rejected-sources-batch\*.tsv`)|as recorded|The same re-probe after #1/#2/#3/#5 ship: a re-probe sweep per blocker class|

## Order of work

1. Finish batch-95 discovery (running), then generate, run the emit audit,
add families, run the gates, and open the PR (the batch-95 plan).
2. Tier 1 #1 (agents), #9 (probe gaps) and the re-probe of the DNS and 403
rows. These are cheap and need no engine change.
3. Tier 1 #5 (XHR discovery tool), then re-author DSpace 7 and the jail SPAs.
4. Tier 1 #2 and #3 (sessions, form flow): an engine change with hptest
fixtures, then the US registries/courts/records sweep.
5. Tier 1 #4 (consent cookies) and #6 (render mode), only where #5 found no API.
6. Tier 2 decisions, by the owner, one at a time.


## Where each item is implemented (status 2026-12-21)

Every item goes into the code path that already does that job, not a second
one: the engine's requests all go through `core/httpclient.c`, called from
`lib/hpengine.c`; the probe (`tools/probe_hp_batch.py`) makes the engine's
request through `tools/jo_http.py`; a new row field is declared in
`lib/hpengine.h` and listed in `tools/gen_hp_batch.py` (`STR_OPTS`/`INT_OPTS`)
in the same change.

| # | Item | Files | Branch | Status |
|-|-|-|-|-|
| 1 | Per-host agents | `core/host_agents.def` (read by `core/httpclient.c` and `tools/jo_http.py`) | `batch94-public-records` | 52 hosts added (9f0ef796); each re-probed row is run through the engine before it ships |
| 2 | Session cookies (`session=1`) | `lib/hpengine.{h,c}` (row field, per-run jar), `core/httpclient.c` (libcurl cookie engine on the run's handle), `tools/jo_http.py` + `tools/probe_hp_batch.py` (same jar), `tools/gen_hp_batch.py` | `crawler-sessions-forms` | in progress |
| 3 | Form flow (GET the form, lift `__VIEWSTATE`/hidden fields, POST them) | `lib/hpengine.{h,c}` (pre-request step, tokens in `post_body`), probe parity, `tests/hpengine_test.c` fixtures | `crawler-sessions-forms` | in progress |
| 4 | Consent cookies (the site's own "refuse" value) | new `core/host_cookies.def`, modelled on `host_agents.def`, read by `core/httpclient.c` and `tools/jo_http.py` | `crawler-sessions-forms` | in progress |
| 5 | Find the JSON behind a rendered page | new `tools/xhr_discover.py` (Playwright in WSL; a tool, no browser in the engine) | `xhr-discover` | in progress; DSpace 7 and jail/court SPAs measured |
| 6 | Render mode (`HP_RENDER`) | `lib/hpengine.c` new mode + a local headless sidecar | none | deferred: only where #5 finds no API, decided on its measurements |
| 7 | Pacing, `Retry-After`, 429/503 back-off | `core/httpclient.c:646` (already honours `Retry-After`, backs off 429/503), `page_delay_ms` row field (KKJ, 2026-12-19), `jo_http.Pacer` in tools | main | already built; nothing to add |
| 8 | In-country vantage point | operational (this PC for `.gov.cn`) | — | in use |
| 9 | "Nothing matched" marker (`empty_when`): an upstream's own no-results page is an honest empty, so HTML search pivots can pass `--check-filter` | `lib/hpengine.{h,c}` (the one empty/notice decision point, all mode drivers), `tools/probe_hp_batch.py` (`_judge`, `filter_is_honoured`), `tools/gen_hp_batch.py`, hptest fixtures | `empty-when` | in progress |
| 9b | DNS retry (`EAI_AGAIN`) in the probe | `tools/probe_hp_batch.py` | `batch94-public-records` | done (60224da8) |
| 10 | Paywalled content, legal routes | rows, not code: Wayback (`hp3b22_deeparchive.c`, `sources/wayback_machine.c`), Unpaywall (`hp3_research.c`), Guardian (`sources/soc_news_media.c`) | main | already registered |

Each branch passes every gate on its own (`make`, `hptest`, `unit`,
`lint-sources`, `audit-sources`, `collectors-def-check`, `source-floor`,
`registry-floor`, `tools-selftest`) and goes to main as its own PR. The
re-probe sweeps (US registries/courts/records, DSpace 7, jail rosters) run
after #2, #3, #5 and #9 are merged, so the rows they produce use fields that
exist on main.
