# Pivot repair — the right sample, then the cause (2026-12-06)

The first pivot sweep (`docs/pivot-sweep-2026-12-04.md`) called every
on-demand entity pivot once under ASan + UBSan and found 1,309 of 2,231
answering nothing usable. Most of those were asked a WORD (`Toyota`) or a
NUMBER (`320193`) whatever they take. This round gave each the entity it
takes, repaired what still failed by cause, fixed the behavioural findings,
and swept all 2,231 again. One row per pivot, before and after:
`docs/pivot-repair-2026-12-06.tsv` (the sample each was asked, the basis it
was chosen by, the cause class of a failure).

## Result

Per-pivot best outcome, the same 2,231 pivots (`--list-pivots` of the
2026-12-04 tree; batch 70's 47 new pivots merged afterwards are not in
either column):

| class | 2026-12-04 | 2026-12-06 |
|---|---|---|
| `DATA` | 728 | **1,250** |
| `NO_DATA` | 633 | 339 |
| `FETCH_FAILED` | 459 | 256 |
| `SERVICE_ERROR` | 176 | 156 |
| `GATED` (key not set, not called) | 194 | 194 |
| `TIMEOUT` (120 s) | 18 | 15 |
| `NOT_ASKED` | 23 | 21 |
| `SANITIZER` (in-tree) | 0 | 0 |

**550 pivots that answered nothing usable now answer DATA** — 508 of them
asked their own verified sample (`label:sample`), 16 a sample from their
label's type, 26 the same value as before (an endpoint repair, the TLS
intermediates, or a source that was down two days ago). 28 pivots went the
other way: 7 are the gates of section 3 doing their job (the four breach
lookups, `RO_ANAF_VAT`, `CH_POSTAL` and the CWE pivot answered DATA on
2026-12-04 only for a value of the wrong type — `8.8.8.8` — and now refuse
it); 4 were asked a different, honest sample and found nothing for it
(`DARK_WEB_MONITOR`, `NEWS_AGGREGATOR`, `ADSBLOL_HEX` — the airframe is not
in the air — and `BE_KBO`); 17 are a 429, a 5xx, a timeout or this
container's egress on the day.

Run: `make sweep-san`, then `pivot_sweep.py run --shard 1/2` and `2/2` side by
side, 3 workers each, one call in flight per host, 1 s apart, `JO_PAGE_MAX=3`,
120 s per call; 27 pivots changed after the run started were re-run with
`--only` on a rebuilt binary. Sanitizers: no report with an in-tree first
frame; 45 calls carry the known vendored-SQLite UBSan note (`balance_nonroot`,
the `ubsan_vendored` flag).

## What was done, in order

### 1. The right sample for each pivot (labels)

The first sweep asked 1,864 unlabelled pivots the word `Toyota` and 254 the
number `320193`, whatever each one takes. Each pivot that answered nothing
usable (`NO_DATA`, `FETCH_FAILED`, `SERVICE_ERROR`, `TIMEOUT`, `NOT_ASKED`)
was read: its URL template, the parameter its entity token is bound to, its
description, and for hand-written collectors the code. What it takes is now a
LABEL in the mechanism PR #101 introduced — `core/route_types.c`'s hand
table — so routing reads the same fact the sweep does:

* **`core/route_labels.def`**, included into that table after its 143 rows
  (the canonical order is untouched): `RL("ID", "primary|accepted",
  "sample")`, one row per pivot.
* **Eight types added** to the vocabulary (`core/route_types.h`): `tax_id`
  (an organisation's registration, tax or VAT number — CNPJ, KRS, IČO,
  org.nr, LEI, 法人番号; the analysis schema's own name), `vehicle` (the
  schema's name), `document` (DOI, ISBN, ISSN, arXiv, PMID), `package`,
  `security` (ISIN, ticker), `date`, `country`, and `identifier` (a source's
  OWN record id — a case, dataset, station, series or request number). None
  has a shape, so no query is typed as one and the menu does not change;
  what they buy is a pivot that is refusable for a shaped value it does not
  take, and a sample. Thirty-three parameter names were added to the derivation
  (`doi`, `isin`, `package`, `country_code`, `cuit`, `oib`, `ico`, …).
* **A SAMPLE per row**, only where a live call with it answered `DATA` on
  2026-12-06 (one call in flight per host, 1 s apart): an identifier from
  the publisher's own documentation or listing, a company's published
  registration number (Equinor's org.nr, Banco do Brasil's CNPJ, ČEZ's IČO,
  Toyota's LEI), a well-known package, a public place. Never a private
  individual. A row whose sample did not answer keeps its label and no
  sample. `test_route_types` checks every sample against its own label and
  its own hpengine gate.
* `--list-pivots` prints two new columns, `route_types` and `route_sample`;
  `pivot_sweep.py` asks a row's own sample first, then its label's type
  sample (`ROUTE_SAMPLE`), then what it did before.

### 2. Repairs, by cause, reading the actual answer

Each was read off what the upstream served on 2026-12-06 and re-run through
`--dispatch` after the change.

| cause | pivots | what | evidence |
|---|---|---|---|
| request written wrong | `JP25_JPDEEP_HE_BGP_AS`, `JP25_JPDEEP_POTAROO_AS_REPORT` | `AS{q}` → `AS{qd}` | the `HP_ASN` gate admits `AS2497`, which `AS{q}` made `ASAS2497` (404 / the one-anchor "impossible AS" page); 342 and 296 records for AS2497 after |
| request written wrong | `SCORECARD_PROJECT` | `{q}` → `{Q}` | the API routes on the slash of `owner/repo`; `ossf%2Fscorecard` 404, `ossf/scorecard` 200, 18 records |
| upstream's own "nothing matched" read as a refusal | 28 openFDA pivots (`api.fda.gov`) | `"no matches found"` joins FDSN's wording in `feed_status_body_is_declared_empty()` | every empty openFDA search answers 404 `{"error":{"code":"NOT_FOUND","message":"No matches found!"}}`; still a 404, still not a page (hptest 46b/46e stay refusals); hptest 46g |
| endpoint moved, same publisher | `UKRI_GTR_ORGS` | `/api/` → `/gtr/api/` + `Accept: application/vnd.rcuk.gtr.json-v7` | `/api/` answers 404 from the portal's router; q honoured (41,378 of 97,102); 75 records |
| endpoint changed | `US_CONSUMER_COMPLAINTS` | drop `format=json` | `format=json` now 404 `{"detail":"Not found."}`; without it 179,790 hits, 100 records |
| endpoint moved, named by the upstream | `DERIB_CASELAW_SEARCH` | `/v1/case-law` → `/v1/rechtsprechung` | the 410 body says "Use /v1/rechtsprechung … instead"; same hydra collection; 300 records (3 pages) |
| certificate chain incomplete | 7 hosts (`TJ_COMPANY_REGISTRY`, `BY_BELARUS_TENDERS`, `RS_APR_REGISTRY`, `PE_OSCE_DEBARRED`, `NG_NEITI_EXTRACTIVES`, `ET_ETHIOPIA_TRADE_REGISTRY`, `SA_MC_COMMERCIAL`) | six AIA intermediates in `native/data/tls/extra-intermediates.pem` | each verified with `openssl verify -show_chain` against the system store (`test_catrust`, 13 entries); all seven now complete the handshake: one stores records, four reach the host and answer nothing for the sample, one answers 403, one times out. Not added: two hosts on Let's Encrypt YR1/YE2, whose roots are not in the system store |
| sample was the source's own id, not a word | 13 hand-written `NOT_ASKED` pivots | labels + samples read off their code | 12 answer DATA with their sample (OPENCITATIONS 1,748 records for a DOI) |

**Marked down under rule 1b** (`docs/down-sources.tsv`), each read on
2026-12-04 by the sweep and again on 2026-12-06 with a real value:

| pivot | reading |
|---|---|
| `RIPE_BLOCKLIST` | RIPEstat: `data_call_status "unsupported"`, "This data call does not exist" |
| `OPENAQ_GLOBAL` | 410 "Version 1 and Version 2 API endpoints are retired" (v3 needs a key) |
| `EE_LAND_BOARD_CADASTRE` | 410 "no longer available … no forwarding address" for a real cadastral id |
| `KEYBASE_DISCOVER` | 404 for a real GitHub handle; `user/lookup.json` on the same host answers |
| `JPC_MYJVN_OVERVIEW_KEYWORD_PIVOT`, `…_EN` | 404 "Not Found" for every MyJVN method tried |
| `RANSOMLOOK_SEARCH` | 404 page for `/api/search/…` while `/api/groups` answers |

**Key-gated (194)**: not called. Their 118 variable names were checked
against `docs/ENVIRONMENT.md`: 41 were on no page, because hpengine reads a
row's `.key_env` at run time and the generator scanned `getenv("…")` calls
only. `gen_env_doc.py` now scans `.key_env = "NAME"` (453 → 505 variables);
34 of the 41 are documented. Still unseen by a text scan: `WORLDBANK_API_KEY`
(a positional initializer) and six etherscan-family keys passed to a helper.

### 3. Behavioural findings of 2026-12-04

Each with a test that fails on the old code and passes now.

| finding | fix | test |
|---|---|---|
| C: four `BREACH_INDEX_*` answer a miss with a `{"found":false}` RECORD (success, confidence 70), also with no index loaded; `_PHONE` does so for an IP, a CVE, coordinates, an MD5 | a value not of the service's type is not looked up; a miss is one `collector-status-notice` (status `no_data`) saying whether an index of that type exists at all; a hit is still a record, still without plaintext | `tests/unit/test_breach_index_svc.c` — 10 of 13 checks fail on the old collector |
| D: pivots that read the DIGITS of anything (`8.8.8.8` → CUI 8888, Swiss postcode 8888, CWE-8; coordinates → a Vietnamese tax code; a CVE id → an Egyptian phone number; an SSN inside a phone number) | `route_shape_foreign()` / `route_digits_exact()` in `core/route_types`; RO/PL/VN tax ids refuse a foreign shape, AT/CH postcodes exactly 4 digits and DE 5, CWE only CWE ids, the phone pivots phone characters only, `DATA_EXTRACTOR` no SSN or card inside a longer digit run | `tests/unit/test_digit_pivots.c` — counts requests on the run's own client with every proxy on a closed port; 13 checks fail before |
| B: seven ETH/BTC cards typed `place` from `param:address` | `address=` on a row gated to a wallet shape is not a place (card-labelled pivots 150 → 143) | `test_source_card` asserts it; fails before |
| C: `CLOUDFLARE_DNS_QUERY` mined the echoed `Question` | `array_path = "Answer"` on all five DoH rows (two were measured wrong; three won the tie by luck) | hptest 10c on the shipped rows (hptest now links `hp3_netintel2.c`) |
| C: `CALLOOK_FCC_CALLSIGN` stored `{"status":"INVALID"}` as a licence | `require_keys = "current.callsign"` | hptest 10d, both measured bodies |
| E: `SK_ORSR_EXTRACT` stored windows-1250 bytes | `.charset = "windows-1250"` (its own meta tag) | hptest 10e |
| E: `BLUESKY_ACTOR_SEARCH` cut a summary mid-character | `jo_snprintf_utf8()` in `lib/jocore.h` | `tests/unit/test_utf8_fmt.c`, with a control showing plain `snprintf` does not |

**The owner's five items, 2026-12-06** ("repair them if you can"), each in
its own commit with a test that fails on the old code:

| item | outcome | proof |
|---|---|---|
| `RIPE_WHOIS_SEARCH` read a bare number as an ASN | **fixed**: takes only an AS-shaped value (`AS3333`); `320193` is not asked | `test_digit_pivots` (the 320193 case made 2 requests before); live AS3333 → 2 records |
| `IT_CONSOB_WARNINGS` stored a link | **fixed**: hpengine labels an anchor whose visible text is a URL by its own `title` attribute; the row keeps only Liferay's result links (`assetEntryId=`) | hptest 10f; live: one record, "Pagina: COM_TOYOTA TSUSHO METALS LTD" |
| `NASA_CMR_GRANULES` | **fixed**: granules by the collection's `short_name` (the CMR refuses a keyword granule search across all collections with 400); label `identifier`, sample `MOD11A1` | hptest 10g; live 40 records |
| `US_NHTSA_INVESTIGATIONS` | **left**: the API has no recalls-by-make query — `recallsByVehicle` needs make, model and year (400 without a model). Answering for a make needs a second hop over `products/vehicle/models` with THREE fields per hop, which `detail_url`'s single `{v}` cannot express; re-pointing at the models list would store models, not recalls | — |
| `DEPSDEV_V3_PACKAGE`, `NBP_RATE_HISTORY` built two parameters from one value | **fixed**: hpengine `{qa}`/`{qb}`, the halves of a `system:name` entity (a row using them does not fire without a separator); deps.dev is `/systems/{qa}/packages/{qb}`. NBP's count is 255, the API's maximum (256 answers 400) | hptest 10h (3 checks); live `npm:react` 3,035 versions, `USD` 255 rates |
| the new types were not in the analysis schema | **fixed**: `document`, `package`, `security`, `date`, `country`, `identifier` added to the schema's entity enum, `entity_extraction.gbnf` and the prompt's type list (`tax_id`, `vehicle` were there). The phase-1 MENU is built from the query's shape, before the model runs, so it is unchanged; what the model's types reach is the reconcile step and dispatch. No few-shot example teaches the new types yet | `test_route_types` pins all 26 types in all three places (18 checks failed before) |

**Still left, with the reason:** `UZ_LEX_LEGISLATION`'s page declares no
charset and the stored bytes were not re-read; `KEYBASE_DISCOVER` could be
re-pointed at `user/lookup.json` (one service per call, so not the same
question); the 22 hosts that refuse the TLS handshake at OpenSSL's default
security level (the engine has no per-host mechanism, and adding one is a
policy decision — `tools/jo_tls.py` lowers it for tools only); finding F
(answers none of whose sampled records carry the entity) and G (timeouts)
are re-measured below, not changed.

### 4. The whole sweep again

Remaining, by cause (2,231 pivots; `GATED` and `DATA` excluded):

| class | pivots | what it means |
|---|---|---|
| `NO_DATA` | 339 | answered, nothing for the sample; 312 of them were `NO_DATA` before too — mostly HTML search pages and catalogues asked a word they hold nothing for, or a page rendered by JavaScript |
| HTTP 400/404/410 | 84 | an id-taking row still asked a word (its label has no verified sample), or an endpoint gone |
| refused 401/403/406/418/430 | 79 | not bisected here (`core/host_agents.def` is the place; each needs the agent ladder CLAUDE.md describes) |
| bot wall / JS challenge | 76 | a challenge no agent reaches (PL_VAT_WHITELIST: an Incapsula challenge) |
| local egress | 54 | a connection reset on this container's side — unmeasured, not a verdict |
| transport failure / slow | 43 | includes the TLS handshake refusals (no engine mechanism to lower the security level per host — left for the owner) |
| upstream 5xx | 24 | |
| `NOT_ASKED` | 21 | hand-written pivots that took none of their samples |
| 2xx, unreadable | 20 | an error or interstitial page at 200 |
| rate limited (429) | 19 | not measured further; no host gap added (CLAUDE.md requires a measurement first) |
| killed at 120 s | 8 (+7 `TIMEOUT`) | `TIMEOUT`: the regional fan-outs (`CHINA_REGISTRY`, `CIS_REGISTRY`), `SOCIAL_EMAIL`/`_USERNAME`, `SUBDOMAIN_FINDER`, `OPENDATA_CKAN`, and eight single-host rows — the same family as 2026-12-04 |
| TLS (chain, name, expiry) | 8 | two Let's Encrypt YR/YE hosts, hostname mismatches (`MX_DOF_*`, `AT_LOBBYING_REGISTER`), expired certificates |

**`--rejudge`**: the first sweep's 2,845 recorded answers and this sweep's
2,243 replayed through today's `osint_rejudge()`: **0 changed** each. That is
expected and is not evidence about the fixes: the replay re-decides the
dispatcher's verdict from the RECORDED records, and every fix here is in a
collector or the engine's fetch, which a replay does not re-run. The live
sweep is what measured them.

**Not measured**: the routing evaluation (`--route-eval`) — no embedding
server on this machine, so 0 of 63 queries reach the typed menu and the
measurement would say nothing; the new labels change no menu by
construction (no new type has a shape) but add pivots to the lists of the
types that do (person, company, username, address, coordinates, …). Leaks,
races, pages past three, the scheduled registry.
