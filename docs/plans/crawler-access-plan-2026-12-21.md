# Crawler access plan: the most capable crawler that stays legal (2026-12-21)

Owner's ask (2026-12-21): plans for anti-bot, anti-paywall, anti-cookie-banner
handling — "the most intrusive legal crawler" — and a re-probe of every domain
not done or poorly done.

This plan has three tiers:
- **Tier 1:** honest browser behaviour. Build it.
- **Tier 2:** owner decisions, each with its legal risk stated.
- **Tier 3:** methods that fail the "legal" condition. They are not built.

The tiering is engineering judgement, not legal advice. The jurisdiction notes
at the end say where the risk sits.

## What is actually blocking us: measured, not guessed

The 5,276 rejection lines of batch 94 (`docs/rejected-sources-batch94.*.tsv`)
were tallied by reason. The counts are keyword counts, so treat them as
orders of magnitude.

| Blocker | Rows | Tier |
|---|---|---|
| HTTP 403 to our agent | 177 | 1: per-host agent bisection |
| Page renders only in JS (DSpace 7 Angular, SPAs) | ~400 | 1: find the JSON API behind the page |
| Stateful forms (ASP.NET `__VIEWSTATE`, JSESSIONID, POST) | 100s | 1: form/session flow |
| DNS failures under load (WSL proxy) | 251 | done: probe retries EAI_AGAIN (60224da8) |
| Timeouts | 99 | 1: per-row timeout, off-peak, pacing |
| Cloudflare/Akamai/Imperva/DataDome challenge or wall | ~59 | 2 |
| HTML search pages the probe cannot judge (FILTER_UNCHECKED) | ~60 | 1: tool fix |
| CAPTCHA | 5 | 3 (never solved; use the alternatives) |
| Paywall | 1 | 1 for metadata; 3 for stripping |
| Cookie banner | 3 | 1 |

Defeating protections (challenges, CAPTCHAs, paywalls: about 65 rows) is a
small fraction of what we lose. Most of the loss (about 1,000+ rows) is the
crawler not yet behaving like an ordinary browser: sessions, forms, and the
JSON behind a rendered page.

## Tier 1: build it (honest browser behaviour)

1. **Per-host agent bisection for every 403.** Use the existing ladder in
   `core/host_agents.def`, cheapest first: engine agent → `HA_NOCOLLECTOR` →
   `HA_CONTACT` → `HA_COMPAT` → `HA_BROWSER`. Record the measurement beside
   each entry. One agent owns the file, so there are no edit races.
   Target: the 177 hosts in the batch-94 rejected lists, plus older batches.
2. **Session cookie jar per run.** Many court, jail and offender portals set
   `ASP.NET_SessionId`, `JSESSIONID` or a load-balancer cookie on the first
   GET and refuse the next request without it. The engine fetches statelessly
   today. Add an `hp_source` opt `session=1`: one cookie jar for the run (the
   libcurl cookie engine, in memory, discarded at the end of the run). Add it to
   `STR_OPTS`/`INT_OPTS` in `gen_hp_batch.py` and the probe in the same change.
3. **Form flow: `form_prefetch`.** For WebForms portals, GET the form page, lift
   `__VIEWSTATE`, `__EVENTVALIDATION` and `__VIEWSTATEGENERATOR` (and any hidden
   input named in the row), then POST the search with them. This is exactly the
   request a browser sends when a person types a name and clicks Search.
   - It unlocks most US state sex-offender registries, county jail rosters and
     clerk-of-court case searches. These are the thin slices: 70 / 89 / 450.
   - Measure each portal's terms first. Some state registries publish a bulk
     download or answer a public-records request with the full file, and that
     is better than pivots.
4. **Cookie banners.** A consent banner is UI and does not gate the data. For
   the 3 sites where the banner gates content:
   - Send the cookie the site itself sets when a visitor clicks Accept or
     Refuse (OneTrust `OptanonAlertBoxClosed`/`OptanonConsent`, IAB TCF
     `euconsent-v2`, Didomi `didomi_token`, Cookiebot `CookieConsent`).
   - Prefer the REFUSE value. We want the data, not tracking, and refusing is
     the GDPR-clean choice.
   - Put them in a per-host table, `core/host_cookies.def`, measured like
     `host_agents.def`.
5. **Find the JSON behind a rendered page (XHR discovery).** This is a TOOL,
   not an engine change. `tools/xhr_discover.py <url>` renders the page once in
   headless Chromium (Playwright, in WSL) and lists every JSON/XHR request the
   page made: URL, method, body and response shape. The row is then authored
   on that API with the normal engine.
   - DSpace 7 is the measured case: 138+ rows failed "nojson", and DSpace 7 has
     a public REST API (`/server/api/discover/search/objects`).
   - The engine stays curl, so there is no browser in the hot path.
6. **An engine render mode (`HP_RENDER`) only where no API exists.** A
   sidecar (Chromium `--headless --dump-dom` behind a local socket, one page at
   a time, paced) returns the rendered DOM to the existing HTML mode.
   - Opt-in per row; measure the memory cost before shipping.
   - The PC already lost one live run to low memory (2026-12-14), so the
     sidecar needs a hard memory cap.
7. **Pacing and retries that look like a careful person, not a flood.**
   - Per-host gap (`jo_http.Pacer`, 1 s today).
   - Honour `Retry-After`.
   - Back off on 429/503.
   - Run big walks off-peak in the publisher's timezone.
   - The KKJ case (2026-12-19) showed that a 3 s gap turns "stopped answering
     after 30 requests" into 54 complete date ranges. Pacing is an access
     method, not a courtesy.
8. **Vantage points.** Geo-restricted public data is read from a legitimate
   in-country connection (this PC already reaches `.gov.cn` hosts that cloud
   runners cannot). That is not evasion: the publisher serves that region.
9. **Probe-tool gaps.**
   - FILTER_UNCHECKED on HTML search pages: let a row declare the no-match
     marker (`nomatch_text=`) so the probe can judge them.
   - Report `CHALLENGE`/`BOT_WALL` with the vendor named.
   - Retry DNS (done).
10. **Paywalled news and research, legal routes.**
    - Publisher RSS and headline/summary metadata (most news rows already).
    - Publishers' own free-key APIs (Guardian Open Platform, NYT, etc.).
    - Unpaywall / OpenAlex for open-access copies of papers.
    - The Wayback Machine availability/CDX API for archived public copies.
    - The owner's OWN subscriptions through `jo_needs_credential`, where the
      subscription terms allow automated reading.

## Tier 2: owner decisions, with the risk stated

- **Passing a non-interactive JS challenge (Cloudflare "Just a moment",
  Akamai sensor) in a real headless browser** (~59 rows).
  - Running the site's own JavaScript is what any browser does. But the
    challenge is the operator's explicit signal that it filters automated
    clients.
  - Lower risk: public-sector data that the law requires to be public (US
    registries, court notices), at a low rate, with an honest agent.
  - Higher risk: commercial sites whose terms forbid scraping.
  - Recommended first: ask the publisher for API/bulk access or an allow-list.
    Many state agencies answer a public-records request with the full dataset.
- **People-search sites (owner: in scope).** These are commercial sites whose
  terms usually forbid automated use. Reading their open search at a low rate
  is a breach-of-contract risk rather than a criminal one in the US and UK.
  - Storing EU/UK residents' personal data makes the operator a GDPR
    controller: it needs a lawful basis (a legitimate-interest assessment), a
    retention limit, and a way to honour erasure requests.
  - That is a product decision, not a crawler setting.
- **robots.txt.** It is not law in most places, with one exception: under the
  EU DSM Directive art. 4, a machine-readable opt-out (robots.txt is the usual
  one) removes the text-and-data-mining exception for copyrighted content.
  - Factual public records (court lists, registries) are a different case from
    copyrighted articles.
  - Recommended: honour robots.txt for EU news/content hosts; record it for
    the rest.

## Tier 3: not built, because these fail the "legal" condition

Owner's decision 2026-12-21: no paywall stripping and no posing as Googlebot
(or any other crawler's agent or referer).

- **CAPTCHA-solving services or models.** A CAPTCHA is an explicit human
  check, and bypassing it is an access-control circumvention.
  - In China this exact act has led to criminal prosecutions (破坏计算机信息系统 /
    非法获取计算机信息系统数据).
  - In France, keeping access obtained by defeating a protection is
    "maintien frauduleux" (Bluetouff, Cass. crim. 20 May 2015).
  - Alternatives: bulk files, records requests, official APIs.
- **Stripping paywalls** (removing overlays, spoofing a Googlebot referer or
  agent to receive the free copy, shared or leaked accounts).
  - This circumvents a technical measure that controls access to copyrighted
    work: DMCA §1201 in the US, and the EU InfoSoc art. 6 equivalents.
  - It is deceptive in the agent/referer case.
- **IP rotation or residential proxies to get around a block.** Continuing
  after a publisher has blocked you is the clearest "without authorization"
  case in US law (Craigslist v. 3Taps). The UK Computer Misuse Act and the
  French Code pénal art. 323-1 read the same way.
- **Browser-fingerprint spoofing aimed at defeating bot detection.** This is
  the same act as the previous item, at a different layer.
- **Anything leaked or breached.** Owner's rule, unchanged.

## Jurisdiction notes (where the risk actually is)

- **US.** After *Van Buren* (2021) and *hiQ v. LinkedIn*, reading pages anyone
  can open without logging in is generally not "without authorization" under
  the CFAA. What changes that is getting around a technical barrier or an
  explicit block. Terms of service are contract risk. State sex-offender data
  is public by statute, and some states restrict commercial re-use or require
  a disclaimer on re-publication: record each state's terms on its row.
- **UK.** Computer Misuse Act s.1: unauthorised access. Public pages are fine;
  defeating a barrier is not. UK GDPR applies to people data.
- **France / EU.** Code pénal 323-1 (fraudulent access *and* keeping access),
  the GDPR for every person record, and the sui generis database right
  (extracting a substantial part of a protected database). The open-data
  licences (Licence Ouverte, ODbL) grant re-use of what they cover.
- **Japan.** 不正アクセス禁止法 covers only defeating an identification code or
  access control. Copyright Act art. 30-4 allows data analysis. The 2019
  Librahack case is about load: pacing matters.
- **China.** This is the strictest. Crawler cases have been prosecuted when they
  bypassed anti-crawling measures or harmed a service, and PIPL covers personal
  information. Stay at Tier 1, paced, on official publication pages.
- **Canada.** Criminal Code s.342.1 (unauthorized use of a computer). PIPEDA
  covers commercial handling of personal data.

## Re-probe programme (the "not done or poorly done" domains)

| Area | Now | Action |
|---|---|---|
| US sex-offender registries | 70 rows | Tier 1 #3 (form flow) and #2 (sessions) per state portal; bulk files / records requests where offered; vendor platforms enumerated per tenant |
| US jail rosters / arrest logs | 89 | XHR discovery (#5): most vendor rosters are SPAs over a JSON API; enumerate tenants |
| US records (SOS business, licences, assessor) | 1,259 written, 4 probed | Run the probe (agent); form flow for WebForms SOS sites |
| US courts | 450 of 950 | Form flow for clerk portals; FILTER_UNCHECKED tool fix (#9) |
| DSpace 7 repositories | ~140 failed "nojson" | Re-author on `/server/api` (#5) |
| 177 hosts answering 403 | rejected | Agent bisection into `host_agents.def` (#1), then re-probe those rows |
| 251 NET_ERR (DNS) | rejected | Re-probe with the retrying probe (60224da8) |
| Europe legal ×3, Europe cameras, international wanted, people-search | not started on 2026-12-21 | Resumed discovery run |
| Older batches' rejected lists (`docs/rejected-sources-batch*.tsv`) | as recorded | The same re-probe after #1/#2/#3/#5 ship: a re-probe sweep per blocker class |

## Order of work

1. Finish batch-94 discovery (running), then generate, run the emit audit,
   add families, run the gates, and open the PR (the batch-94 plan).
2. Tier 1 #1 (agents), #9 (probe gaps) and the re-probe of the DNS and 403
   rows. These are cheap and need no engine change.
3. Tier 1 #5 (XHR discovery tool), then re-author DSpace 7 and the jail SPAs.
4. Tier 1 #2 and #3 (sessions, form flow): an engine change with hptest
   fixtures, then the US registries/courts/records sweep.
5. Tier 1 #4 (consent cookies) and #6 (render mode), only where #5 found no API.
6. Tier 2 decisions, by the owner, one at a time.
