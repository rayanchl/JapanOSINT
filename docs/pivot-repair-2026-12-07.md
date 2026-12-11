# Pivot repair, second round — 2026-12-07

Follows `docs/pivot-repair-2026-12-06.md`. That round left, of 2,231 pivots,
84 answering HTTP 400/404/410, 155 refused (401/403/406 or a bot wall), 19
rate-limited, and 1,360 with no entity type. This round worked each class by
reading the row and the upstream's actual answer, changed rows only where a
reading showed the request was wrong, and confirmed every change and every
sample through `--dispatch`. Per pivot: `docs/pivot-repair-2026-12-07.tsv`
(before = the 2026-12-06 sweep, after = this round's sweep).

## Result

The touched subset — the 84 HTTP 400/404/410 pivots, every pivot given a
label or sample here, and the two GLEIF rows repaired for the same defect —
109 pivots, swept with `tools/audit-harness/pivot_sweep.py run --only …`
(plain build, not the sanitizer build; 4 workers, one call in flight per host,
120 s per call, `--page-max 3`):

| class | 2026-12-06 | 2026-12-07 |
|---|---|---|
| `DATA` | 16 | **50** |
| `FETCH_FAILED` | 82 | 51 |
| `SERVICE_ERROR` | 6 | 6 |
| `TIMEOUT` (120 s) | 0 | 2 |
| not in the 12-06 sweep (batch 70) | 5 | — |

**35 pivots that answered nothing usable now answer DATA**: 27 of the 84
HTTP 400/404 pivots (3 of them repaired on 2026-12-06 after that sweep ran —
`DEPSDEV_V3_PACKAGE`, `NASA_CMR_GRANULES`, `NBP_RATE_HISTORY` — and 1,
`KE_MACHAKOS_REPOSITORY`, a transient), 2 refused by a 406 (`Accept` header),
2 refused by the User-Agent. One went the other way: `CIRCL_CVE_SEARCH`
stored 53 records on `--dispatch` and was refused an hour later in the sweep
(the circl hosts answered 429 to several calls that hour; one reading each).
Two time out at the sweep's 120 s and answer DATA under `--dispatch` with a
longer limit: `PL_SEJM_ELI_MONITOR_POLSKI` (1,112 records, ~150 s) and
`TFL_STOPPOINTS_BY_MODE` (1,748 records, a 16 MB answer).

## 1. HTTP 400/404 — the request was wrong more often than the sample

Each was read (URL template, the bound parameter, description) and its
upstream asked by hand before a sample was chosen. Nine rows had a request no
sample could have satisfied:

| pivot | defect | evidence |
|---|---|---|
| `DEPSDEV_ADVISORY`, `OSV_VULN_QUERY` | `{qU}` upper-cased a GHSA id, whose suffix is lower case and matched case-sensitively | `GHSA-JFH8-C2JP-5V3Q` 404, `GHSA-jfh8-c2jp-5v3q` 200 on both hosts; now `{q}` |
| `DEPSDEV_ADVISORY`, `OSV_VULN_QUERY` | a single object without `array_path = "."`: the densest inner array (`aliases`, `affected`) would be mined as the records | `array_path = "."`, `id_keys` and `title_keys` declared; one record each |
| `DOCKERHUB_REPO_TAGS` | `{ql}` percent-encodes the slash of `library/nginx` | `library%2Fnginx` 400, `library/nginx` 1,437 tags; now `{qa}/{qb}` |
| `VULNLOOKUP_SEARCH_PRODUCT` | `/api/search/<vendor>/<product>` is two segments; `{q}` encoded the slash | now `{qa}/{qb}`; `apache/log4j` 164 records |
| `RIKSBANK_SERIES_OBS` | `Observations/{q}/{qd}/{qd}` filled both DATES with the digits of the series id, which has none — the row could never fire | now series + `{date:%Y-%m-%d:-365}`; SECBREPOEFF 249 observations |
| `UNCOMTRADE_ARMS_AMMO_EXP`, `_IMP` | `want = HP_NUMERIC` requires 4 digits; an M49 reporter code has 3 (842 = USA; `0842` is refused 400) | `want = HP_ANY` (`{qd}` still refuses a value with no digit); 157 and 82 records, `partnerCode` distinct on all 157 |
| `GLEIF_DIRECT_PARENT`, `_ULTIMATE_PARENT` | no `array_path`: each lookup stored an `eventGroups` legal-address-change EVENT of the parent, untitled | `array_path = "."`; the parent record now. The same defect, not yet failing, fixed on `GLEIF_LEI_RECORD` and `GLEIF_MANAGING_LOU` |

The other 18 answered DATA once given a real sample from the publisher's own
listing (a PSA OpenSTAT node, FDSN stations, Maven coordinates, a Riksbank
series, a RIPE Atlas anchor id from the anchor list, a DREAM company id from
the company list, an OSM bot account, WikiLeaks' published donation address
for mempool — the Satoshi address answers "Too many unspent transaction
outputs (>500)", a CEPALSTAT indicator of four digits, a tide date inside the
prediction table's own 2026–2029 range, …).

**Not recovered, with the reading** (`after_cause` in the TSV): AFIP padrón
(`/sr-padron/v2/` 404 for any CUIT — retired path); data.gv.at CKAN (404 —
the portal is now a different API, `/api/hub/search/search?q=`, not
re-pointed: its record shape is unmeasured); compras.dados.gov.br (301 off
the API); datos.gob.mx (308 then 404); PY DNCP (404); data.gov.sg and
data.gov.tw search paths (404, routes gone); Prozorro (405, now POST); EPA
ECHO (`get_facilities` answers only a QueryID — a two-step query no row
expresses); Treasury judgment fund (404 for the dataset); Nordpool (now
401 — wants a credential; one reading this round, so not marked down);
JODI annual CSVs (11.6 MB each, the engine is still reading at 200 s);
Kawabou obs, OCPF and DCC detail (no public id found that answers);
`HEXDB_REG_LOOKUP` (answers plain text `4008B4`, which no mode reads; no JSON
form found).

`HEXDB_CALLSIGN_ROUTE` is deliberately NOT repaired: its endpoint answers
plain text, and the JSON form of the same question is already
`HEXDB_ROUTE_CALLSIGN` — re-pointing it made `lint-sources`' `dup-endpoint`
fail, which is that check doing its job. It is a removal for the owner.

## 2. Refused 401/403/406/bot wall — the agent ladder per host

118 refusing hosts (the 153 refused pivots less `api.github.com` — the
unauthenticated 60-an-hour budget, not an agent — and the hand-written
pivots whose URL is internal) were asked their own row URL under five rungs
(engine agent, without "collector", bare `JapanOSINT/1.0`, the compat
prefix, the browser profile), curl through the proxy, 1.5 s apart:

| reading of the engine-agent rung | hosts |
|---|---|
| 403, every rung | 33 |
| 403 Cloudflare challenge (`cf_chl_opt`), every rung | 31 (+1 at 999) |
| 403 Cloudflare block page, every rung | 5 |
| 200 Imperva/Incapsula interstitial, every rung | 4 |
| 3xx, every rung (a moved or login path, not a refusal) | 19 |
| 200 to curl, every rung — the engine reads a bot-wall interstitial in the body | 14 |
| 401 (a credential), 000 (transport), 404, 406, 430 | 3, 2, 1, 1, 1 |
| a lower rung answers differently | 4 |

Of the four: **two recovered twice under curl and twice through the engine**
and have a `core/host_agents.def` line — `dfpi.ca.gov` `HA_NOCOLLECTOR`
(engine agent 301, 162 bytes, both readings; 130,611 bytes and one record for
"Toyota" through `--dispatch`, twice) and `www.viaggiatreno.it` `HA_CONTACT`
(engine 403; 20 stations for ROMA, twice). `e-licitatie.ro` refused the
engine agent once and answered it the second time — flapping, no line.
`kad.arbitr.ru` (browser only, one reading), `wl-api.mf.gov.pl` (a 400, not a
recovery) and CourtListener (401: its API wants a token) got none.

Two refusals were not about the agent at all but the **Accept header**:
`fedlex.data.admin.ch`'s SPARQL endpoint answers `Accept: application/json`
with 406 and `application/sparql-results+json` with 200, and
`sidofqa.segob.gob.mx` answers 406 to the same header and the JSON to `*/*`.
Each row now declares its header; `CH_FEDLEX_ACTS_BY_DATE` 236 acts for
2024-01, `MX_DOF_NOTA` one notice for 5806445.

## 3. Rate limited — no gap clears it

Six hosts behind the 19 were asked 6 serial requests at gaps of 0.5, 2 and
5 s (engine agent, 10 s between series):

| host | 0.5 s | 2 s | 5 s |
|---|---|---|---|
| api.core.ac.uk | 5/6 429 | 4/6 429 | 2/6 429 |
| api.semanticscholar.org | 6/6 429 | 3/6 429 | 2/6 429 |
| www.wikidata.org | 6/6 429 | 6/6 429 | 3/6 429 |
| ja.wikinews.org | 6/6 429 | 6/6 429 | 4/6 429 |
| export.arxiv.org, pcc.g0v.ronny.tw | 301 (http→https), not 429 | | |

None reaches zero at 5 s, and Wikimedia's 429s at 5 s match its documented
per-client budget shared with every other process on this egress address, so
**no `core/hostgate.c` gap was added**: a gap that does not clear the limit
in the measurement is a guess. The remaining 429 pivots are key-budgeted
(`DEMO_KEY`, the shared Semantic Scholar pool, Google Books) or internal.

## 4. Labels

29 unlabelled pivots got a label and 19 labelled ones a verified sample
(`core/route_labels.def`, 48 rows changed). Unlabelled pivots 1,362 → 1,333;
rows carrying a verified sample 519 → 565. Shaped types first: 6 `cve`
(CIRCL, NVD history, Ubuntu ×2, Arch, Palo Alto), `asn` (IHR hegemony),
`domain|ip` (mnemonic passive DNS), `url` (Software Heritage ×2), `crypto`,
`document` (DOI ×2), `package`, the SEC CIK rows and ORCID records as
`identifier`. Every sample answered DATA through `--dispatch` on 2026-12-07,
except `VULNLOOKUP_VULN`, which is labelled `cve` with no sample of its own
(429 on both readings; the sweep's type sample answered DATA). Samples are
public: ORCID's own test record (Josiah Carberry), ARRL's club station W1AW,
an OSM bot account, WikiLeaks' published address.

## Not measured

The sanitizer build was not used for this re-run (only the plain binary was
built in this worktree); the 1,333 still-unlabelled pivots; the 14 hosts
whose bodies are bot walls to the engine and 200 to curl (no body comparison
was made); Wikimedia's per-client budget from an address no one else shares;
`--route-eval` (no embedding server here).

## Proposed CLAUDE.md paragraph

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
