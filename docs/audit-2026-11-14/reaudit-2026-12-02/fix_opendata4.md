# fix_opendata4: the 585 open-data rows pass 3 could not place, re-run through the engine (2026-12-07)

Evidence: `opendata-unplaced-recheck.tsv` (id, group, host, verdict, reading, action). Local commits on `od-dead`, not pushed. Every row was run with `JO_DB=<scratch> ./bin/japanosint --run <ID>` (engine agent, `core/host_agents.def` unchanged), one host at a time (serial per host, 1.5 s pause, at most 5 hosts in parallel). `records=1 stored=1` was NOT read as success: that is the engine's `collector-fetch-failure` record, so each row's `status=` / `non-JSON` / transport line was read.

## Group A: 188 "not found in its listing"
| verdict | rows | note |
|---|---|---|
| WORKS | 85 | all podatki.gov.si (59 to 2000 records stored each); the listing just omits them; left alone |
| MOVED | 4 | re-pointed, measured below |
| DEAD | 99 | HTTP 404 (CKAN "Resource ... was not found", ODS record endpoint, Socrata `dataset.missing`) 96; Socrata 403 "must be logged in" 2; one Socrata URL that now 302s to hub.arcgis.com/legacy |

Dead rows were run twice through the engine, hours apart (and a direct read of a sample per platform: swiss, es.gov.br, ose.com.uy, toulouse, honolulu, encinitas, marin, montgomery, michigan), plus the pass-3 listing absence of 2026-12-06. All 99 were marked down in `docs/down-sources.tsv` (none deleted).
Re-pointed (all stored>0, same dataset, same columns):
- JO65_EUODS_197FEF79D3 data.ameli.fr: slug `sinistralite-par-region-carsat` -> `risques-professionnels-sinistralite-par-region-carsat-maj`; records=1848 stored=1848.
- JO65_EUODS_283CB1F036: `arrets-de-travail-...` -> `risques-professionnels-arrets-de-travail-par-secteur-dactivite-naf-1-et-naf-5-maj`; stored=33264.
- JO65_EUODS_4AC3805203: `incapacites-permanentes-...` -> `risques-professionnels-incapacites-permanentes-par-secteur-dactivite-naf-1-et-naf-5-maj`; stored=33264.
- JO67_CKANDS_4D346F8564 data.chhs.ca.gov "Facility Profile Attributes": package of the same title now has datastore resource f2e9a1b2-...; stored=2001 (2000 records + the truncation notice; the walk stops at the engine's 20-page bound, disclosed in-band).
MOVED search: for CKAN a `package_search` for the exact title, for ODS a catalogue search for the title. Candidates that were NOT the same dataset were rejected: spenergynetworks (found spd-* tables for SPM rows: a different licence area), opendata.wuerzburg.de (sozialmonitoring-schwerbehinderung vs drogenberatung). 61 CKAN rows found no package of that title; ODS and Socrata rows found none. A renamed dataset under a different title would be missed.

## Group B: 397 on hosts that refused or did not answer
| verdict | rows | hosts / exact reading |
|---|---|---|
| WORKS | 10 | data.virginia.gov 7, www.offenesdatenportal.de 2, dadosabertos.go.gov.br 1 (stored>0, nothing to change; they can now be tagged: re-run `od_publisher_categories.py retry-hosts`) |
| PRIVATE | 84 | www.offenesdatenportal.de 83 and data.virginia.gov 1: HTTP 403 `Authorization Error ... not authorized to read resource`; not a user-agent matter (identical for the engine agent and a Chrome agent). Marked down |
| DOMAIN_GONE | 77 | Pays Basque ODS hosts, data.biarritz.fr, opendata.rcrc.gov.sa: HTTP 404 page "This domain could not be found - Huwise" (the platform has no portal of that name). Marked down |
| NONJSON | 15 | zabal-agriculture.opendata-paysbasque.fr: HTTP 200 HTML single-page app. Marked down |
| UNREACHABLE | 165 | dadosabertos.bndes.gov.br 79, opendata.gov.je 86: `Recv failure: Connection reset by peer (SSL connect error)` at TLS connect, twice per run, again unreachable by a direct read. Marked down in the file's existing "unmeasured from here rather than dead" shape where not already listed |
| TRANSIENT | 31 | data.teo-paysdelaloire.fr: HTTP 429 `Too many requests on the domain`, call_limit 4000 per day, reset_time 2026-12-08T00:00:00Z. Not marked; re-run after the reset |
| AUTH401 | 8 | data.corangamite.vic.gov.au 7, ccharland.opendatasoft.com 1: HTTP 401, empty body. Not marked (a credential question, undecided) |
| BLOCKED | 4 | dadosabertos.go.gov.br: HTTP 200 "Acesso Negado" HTML on some pages/rows while another row of the host stores. Not marked (WAF, per-request) |
| REFUSED | 3 | ckan.publishing.service.gov.uk: HTTP 403 nginx page on datastore_search for both an engine-style and a Chrome agent, while `package_list` answers 200 to every agent tried. No `host_agents.def` change: no agent changes the answer, so no HA_COMPAT line was measured. Not marked (these ids/host are already largely in the down list) |

Hosts that answer now (rows store): data.virginia.gov (HA_NOCOLLECTOR already), www.offenesdatenportal.de (2 rows; the other 83 are private), dadosabertos.go.gov.br (partly).

## Down list
406 lines appended to `docs/down-sources.tsv` (99 A, 307 B); ids already listed were skipped (no duplicates). No row deleted, renamed or retagged; registered count unchanged.

## Could not decide
- teo 429: wait for the daily reset (2026-12-08T00:00Z) and re-run.
- 401 hosts and go.gov.br "Acesso Negado": a credential or WAF question, needs the owner or a different network.
- bndes / Jersey: the egress path resets TLS; a run from another environment would settle them (recorded as unmeasured, not dead).
- Dead A rows were read by body on a sample per platform, not every row's body by hand.

## teo-paysdelaloire re-read, 2026-12-08 (after the daily 429 reset at 00:00Z)

All 31 TRANSIENT rows on `data.teo-paysdelaloire.fr` were run through the engine one at a time on a scratch
database: all 31 answer (rc=0) and store records; verdict WORKS in `opendata-unplaced-recheck.tsv`. None is
marked down.

Two rows read the `/records` API, which stopped at 20 pages: `JO64_EUODS_42008CA09F` used 2,000 of
1,233,000 and `JO64_EUODS_44F306E86C` 2,000 of 70,028 (each disclosed by a `collector-truncation-notice`).
Both now read `/exports/json`, as the portal's other 29 rows do: 70,028 of 70,028 stored (92 s), and
1,233,000 of 1,233,000 (378 s, inside the scheduler's 900 s run window) once the row's `timeout_ms` was raised
from 40 s, which failed twice at the transport level before the export began, to the 300 s the portal's other
large exports use.

Metadata: the host's catalogue was fetched (pass 2, `od_publisher_categories.py fetch --table hp3b64_ods`, with
only this host's 2026-12-06 `blocked` mark cleared). 29 rows are placed by the publisher's own category under
the shipped pass-2 rules (environment 26, housing_planning 2, economy 1); 2 stay in `hp3b64_ods`
(`Territoires` is uninformative; one `Environnement` row's title does not confirm it). Only these 31 lines of
`opendata-publisher-categories.tsv` changed.

## BNDES re-read, 2026-12-08

`dadosabertos.bndes.gov.br` answers from the measuring container on 2026-12-08 (the TLS reset is gone). All
79 UNREACHABLE rows on that host were run through the engine one at a time on scratch databases: all 79
return rc=0 and store (43,644 records on the first pass). Verdict WORKS in `opendata-unplaced-recheck.tsv`;
their 79 lines were deleted from `docs/down-sources.tsv` (rule 1b).

14 of them stopped at the 20-page ceiling at 100 rows a page, each disclosed by a
`collector-truncation-notice`; the true totals (`datastore_search limit=0`) run from 1,904 to 3,836,397.
Those 14 now use the tree's large-CKAN shape (`limit=1000`, `page_size 1000`, `page_max 20`,
`page_resume 1`, `sort=_id asc`; the host was measured honouring both the limit and the sort). Re-run:
8 read in full in one run (1,904 to 11,653 records); 6 (24,031 to 3,836,397) read 20,000 a run and resume
at the stored offset, so the whole table is read over successive weekly runs, each slice disclosed.

`opendata.gov.je` (86 rows) still resets every TLS connect from here (TLS 1.2, 1.3 and HTTP/1.1 tried;
plain HTTP answers 503). They stay on the down list as unmeasured from here rather than dead.
