# Batch 81 — the batch-70 reference-host coverage that was left undone

Batch 70 (the OSINTsaas import) ended with a list of what it had NOT done on
the 2,076 reference-catalogue rows: the ~1,200 API-worded links it collected
were never read, the 89 search forms that showed no result block were asked
only "data" and "bank", POST forms were never tried, no WordPress route sweep
was run over the reference hosts, and its HTML pivots read page 1 only. This
batch does each of the five, measured 2026-12-06/07. Batch number: 73 is taken
on main by `hp3b73_cameras.c`, so this was generated as 74; main then merged its own batch 74 (14,590 Socrata datasets), so it was renumbered to 75, then to 81 when main merged batches 75–80 at merge time.

**40 rows added** (registry 114,560 → 114,600 in this worktree), every one run
through the engine with `stored == emitted`:

| beat | file | rows | what |
| --- | --- | --- | --- |
| refforms | `collectors/pivot/table/hp3b81_refforms.c` | 5 pivots | Brønnøysund announcements by organisation number, Website Informer domain search, Poland's common-courts judgment search (its stateless grid pager walked), EasyDMARC and Sucuri SiteCheck domain readings |
| refapi | `collectors/pivot/table/hp3b81_refapi.c` | 2 scheduled | scans.io study catalogue (JSON), IATA press releases (RSS) |
| refwp | `collectors/pivot/table/hp3b81_refwp.c` | 33 scheduled | WordPress collections on 17 reference hosts: Colombia Compra Eficiente (8 custom types), SARS tenders awarded and bids received, Czech CAA news, Rigsarkivet news, Paris MoU downloads, PolitiFact fact-checks and promises, FactCheck SciCheck, LittleSis (4), Flashpoint (4), SOCRadar breach notices and reports, Crystal Intelligence, MalwarePatrol, Dow Jones press room, Plural Policy (Open States), CQ PoliticalMoneyLine, BIPA, VFSC |

Plus **paging on three batch-70 HTML pivots** (`hp3b70_refsearch.c`).

Evidence: `docs/verified-sources-batch81.tsv` (40 rows: probe, emitted,
stored) and `docs/rejected-sources-batch81.tsv` (4,991 rows, each with the
stage that stopped it). Manifests: `docs/candidate-sources-batch81.{refforms,refapi,refwp}.txt`.

## 1. The API-worded links: 2,037 read, 2 rows

The batch-70 list was not kept, so it was regenerated: all 913 reference hosts
whose root answered 200 were re-read and every link whose href or text carries
an API word was collected **without** the old 10-per-host cap — 2,037 links on
372 hosts (the old capped count was 1,179). Each was fetched once, paced per
host, and classified by what came back:

* 1,847 HTML pages: 737 documentation of an API that asks for a key
  (BuiltWith, SecurityTrails, Recorded Future, Crunchbase, DomainTools,
  apilayer…), 316 other pages mentioning an API with no keyless endpoint, 794
  pages that only matched an API word in their URL or link text;
* 121 links to social/platform sites, 63 refused (403/404/429/5xx/transport);
* **6 machine-readable answers**: scans.io's `/json` and IATA's RSS ship;
  newsdata.io's OpenAPI is keyed, searchcode.com's OpenAPI names paths that
  answer 404 to a GET, exif.tools' JSON is a catalogue of its own tools, and an
  importgenius Lambda returns an escaped string.

**The finding is the rate: 2 rows from 2,037 links.** On commercial OSINT
vendor sites an "API" link is almost always a sales or documentation page for a
keyed product; the cheap discriminator is the body's own words (`api key`,
`apikey`), which 737 of them carry.

## 2 and 3. Forms re-asked, GET and POST: 466 forms on 355 hosts, 5 rows

Every form on every reference root with a text field was asked up to six words
chosen from the host and the form's own field names (a company word for a
register, a domain and an IP for a network tool, a CVE for a security site, a
place, a year) and an impossible value, under the engine's headers, POST forms
with their hidden fields as served. Of the 89 forms batch 70 left at
`HTML_NO_RESULTS`, **75 still show no result block, 7 now show one, 3 are
walled, 2 did not answer and 2 no longer carry the form**. Of 173 POST forms,
48 carry a session-bound hidden field (CSRF token, Tapestry form data,
VIEWSTATE) that no static request reproduces, 54 are login/newsletter/contact
forms, 9 showed results.

Of the 37 form readings that found a result block, five became rows; the rest
are site-navigation or document-library prefixes, directories of people, a
metasearch, or endpoints already registered (Companies House, catalog.data.gov,
gov.uk search), each with its reason in the reject TSV.

* **A POST form can sit on a stateless GET.** Brønnøysund's form posts the
  number to `hent.jsp`, which redirects to `hent_nr.jsp?orgnr=` — 196
  announcements for 923609016, none for 999999999. Poland's judgment portal
  posts Tapestry form state and redirects to `/search/advanced/<phrase>/$N/…`,
  and its grid pager (`search.gridpager/N?t:ac=…`) is stateless too.
* **The Polish pager's order is not stable**: pages 10 and 11 repeat 2 and 4
  judgments already served, the sort segment in `t:ac` changes nothing, and the
  engine's walk stops after 11 pages (89 stored for "podatek"). The row says it
  is a relevance-ranked sample.
* The probe's `--check-filter` could not compare any of the five (an HTML page
  with no result link reads UNPARSEABLE to it; a one-record JSON answer is "too
  small"), so each was compared by hand and through the engine; none read
  `FILTER_IGNORED`.
* Rejected after an engine read: the Ubuntu keyserver index (229 records
  titled by key id, two anchors per key, user ids not on the record).

## 4. WordPress over the reference hosts: 2,073 hosts, 76 REST roots, 33 rows

`tools/wp_routes_sweep.py sweep` over every reference host (the hosts already
read by a registered source included): 76 hosts expose a REST root, 532
collections, 372 live. 33 ship. What did not, by stage:

* **20 `posts` collections are a second reading**: the host's `/feed/` is
  already registered and is the newest page of the same collection. On those
  hosts only custom post types were authored.
* 15 collections on **taken-over or injected domains**: anguillafsc.com and
  opengrey.eu (already recorded by batch 70), crimeflare.com (betting copy),
  visualgenome.org's FAQ (casino copy), imgrab.com, 0day.today, websta.me — and
  PolitiFact's `suggested_factcheck` queue, whose newest titles are pharma spam
  on a healthy host.
* 64 `pages` (static site pages), 34 user registers, 8 placeholders
  ("Hello world!", "Sample Venue"), 197 live collections on vendor-marketing
  sites or theme machinery, 160 empty or refused.

All 33 read `orderby=id&order=asc` (WordPress's default is newest first, which
drifts under a walk) and PolitiFact's 26,603 fact-checks cycle
(`page_resume`, 6,000 a run). Registry sweep: **35 scheduled rows, 22,378
emitted, 22,378 stored, 0 lost**.

## 5. Paging on the batch-70 HTML pivots

Each of the 12 was asked for the site's own pager. Three have one:

* `GHOSTARCHIVE_SEARCH`: `page` is **0-based** (the page links `page=1` for the
  second page) and the site serves at most 11 pages — `page=11` answers page 0
  again, which the engine's repeat check stops on: 220 of 220 for twitter.com.
* `ONION_LIVE_SEARCH`: 1-based; past the last page the site answers the last
  page again and the engine stops on the byte-identical repeat: 92 of 92.
* `VIRTUALBOX_TRAC_SEARCH`: 1-based, **and the row had to be narrowed to
  changesets** (`changeset=on`): mixed with tickets and wiki pages, page 14 of
  "usb" held no changeset link and the walk stopped there while pages 15 and 16
  held ten more — a silent stop that no record count shows. Now 200 at the
  20-page ceiling with the truncation notice.

The other nine publish no next link or page parameter on the result page.

## Not reached

* RePEc's search splits its results across two prefixes (`/p/`, `/a/`) that one
  `href_must` cannot take; no row.
* The keyed APIs behind the 737 documentation pages were not authored as
  `key_env` rows.
* Hosts whose root did not answer 200 (684 of 1,597) were not re-read for forms
  or API links.

## Proposed CLAUDE.md paragraph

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
