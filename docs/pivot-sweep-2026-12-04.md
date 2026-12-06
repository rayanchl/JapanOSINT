# Pivot sweep under ASan + UBSan — first run (2026-12-04)

Every on-demand entity pivot the registry holds, called once through
`--dispatch` with a sample entity, each call in its own sanitized process
against a scratch database. Tool: `native/tools/audit-harness/pivot_sweep.py`
(its header says what it enforces and what it does not). One row per call:
`docs/pivot-sweep-2026-12-04.tsv` (2,863 rows: 2,231 first-pass calls and 632
shape probes).

**This file lists findings for the owner. The memory-safety ones are fixed on
this branch; the behavioural ones are NOT — they are reported, with the call
that shows each.**

## What was run

| | |
|---|---|
| pivots (`--list-pivots`, i.e. `registry_is_entity_pivot()`) | 2,231 |
| labelled by their card (`entity_types` ≠ 0) | 150 |
| **unlabelled** | **2,081** |
| first-pass calls, one per (pivot, type) | 2,231 |
| shape-probe calls (second pass, below) | 632 |
| records the calls emitted | 61,324 |
| wall time of the calls, summed | 3 h 43 min (6 workers: ≈ 45 min) |
| brake | `JO_PAGE_MAX=3`, 90 s per call, one call in flight per upstream host, 1 s between starts on a host |

No pivot has more than one card type today, so "one call per (pivot, type)" is
one call per pivot. Sample entities: `Toyota` (1,864 unlabelled rows with no
shape gate — a word), `320193` (numeric gate or a `{qd}` token), `8.8.8.8`,
`AS15169`, `github.com`, `CVE-2021-44228`, `test@example.com`, `+14155550132`,
`Linus Torvalds`, and a parameter-specific value where the card's provenance
names one. No private individual.

## Outcomes (first pass)

| class | calls | meaning |
|---|---|---|
| `DATA` | 697 | the dispatcher's `success=1` |
| `NO_DATA` | 614 | asked, answered, nothing for this entity |
| `FETCH_FAILED` | 459 | the engine's own `collector-fetch-failure` disclosure |
| `GATED` | 194 | `needs_credential` — 116 name their variable (58 distinct), no request made |
| `SERVICE_ERROR` | 170 | the collector returned non-zero |
| `NOT_ASKED` | 79 | `no_data` having contacted no host |
| `TIMEOUT` | 18 | killed at 90 s |
| `SANITIZER` | 2 | (first run; 0 after the fix below) |

`FETCH_FAILED` and `SERVICE_ERROR` are mostly **this tool's sample or this
environment, not the source**, and must not be read as 629 dead pivots:

* 188 are HTTP 404 and 82 HTTP 400 — overwhelmingly a detail endpoint
  (`…/requests/{q}.json`, `/filer/{qd}`) asked for an id that does not exist.
  That is the cost of 2,081 unlabelled rows: the card does not say what the
  row takes, so the sweep asked a word.
* 72 are a bot wall or rate-limit page (HTTP 200/403/429 interstitial).
* 55 carry the `local_egress` flag (connection reset on this side of the
  wire — this container's proxy tunnel): **unmeasured, not a verdict**.
* 53 are TLS: handshake refused before a certificate was judged (41), chain
  not completable (9), wrong hostname (3).

## Sanitizer findings

Seven memory-safety defects, all fixed on this branch, each re-run under ASan
after its fix (exit 0, no report). Line numbers are the pre-fix tree's.

| # | where | kind | provoked by | fix |
|---|---|---|---|---|
| 1 | `lib/jsonbig.h:88` `jo_json_quote_bigints` | heap-buffer-overflow, **WRITE** | sweep: `PL_NFZ_AGREEMENTS`, `PL_NFZ_PROVIDERS` (`Toyota`) | `6d32d47` |
| 2 | `collectors/sources/global_rdap.c:186` | heap-use-after-free | probe: `RDAP_LOOKUP` `github.com` | `74557e9` |
| 3 | `collectors/sources/mar_noaa_coops_water_level.c:182` | heap-use-after-free | probe: `NOAA_COOPS_WATER_LEVEL` `35.6812,139.7671` | `74557e9` |
| 4 | `collectors/sources/reg2_taxid_pivots.c:303` | heap-use-after-free | probe: `VN_TAXCODE_LOOKUP` `35.6812,139.7671` | `74557e9` |
| 5 | `collectors/sources/cyi_aws_ip_ranges.c:81` | heap-use-after-free | lint, then `--run aws-ip-ranges` | `7654186` |
| 6 | `collectors/sources/cyi_gcp_ip_ranges.c:70` | heap-use-after-free | lint, then `--run gcp-ip-ranges` | `7654186` |
| 7 | `collectors/sources/tsp_sota_summit.c:160` | heap-use-after-free | lint, then `--dispatch SOTA_SUMMIT G/LD-001` | `7654186` |

**1 is the serious one.** The function sizes its output in one pass and writes
it in a second, and the two disagreed about where a quoted literal ends, so
two lossy integers joined by `-` or `+` were counted once and written twice:
two bytes past the allocation per extra literal. It runs on every JSON-mode
hpengine body before anything has decided the body is JSON, so the input is
whatever an upstream sends. Reproduction:
`jo_json_quote_bigints("{\"range\":1234567890123456781-1234567890123456782}")`.
Pinned by `test_lib_audit` (bytes counted == bytes written, so the plain build
fails on it too).

**2–7 are one shape**: a `jo_sv()` string, which points INTO its cJSON tree,
printed in the closing log line one statement after `cJSON_Delete()` of that
tree. 5 and 6 are **scheduled** feeds — every run of each ended by reading
freed memory — and were outside the sweep; they were found by the
`use-after-delete` check written from 2–4 (`make lint-sources`, unbaselined:
six on the pre-fix tree, zero now) and reproduced under ASan before being
touched. None of the six was provoked by the FIRST pass: 2–4 are hand-written
pivots that refuse a word, and only made a request once the probe pass offered
them a domain or coordinates. That is the argument for the probe pass.

**Not fixed, reported:** UBSan `load of address … with insufficient space for
an object of type 'struct MemPage *'` at `third_party/sqlite3.c:79460`
(`balance_nonroot`, `(nNew>nOld ? apNew : apOld)[nOld-1]`), on 9 calls that
stored a few thousand rows. Vendored SQLite 3.49.2; the two arrays have
different declared sizes and GCC's object-size check takes the smaller for the
conditional. It is recoverable, every such call went on to answer, and the
tool carries it as the flag `ubsan_vendored` rather than as the line's class.
Not ours to patch; worth re-checking on the next SQLite bump.

## Behavioural findings (reported, not changed)

### A. 2,081 of 2,231 pivots have no entity type on their card

The card derives types from a shape gate, an entity token or a parameter
NAME, and says "unlabelled" otherwise — correctly refusing to guess. But the
population it cannot speak for is 93%, and it includes most of the
hand-written services a person reaches for: `IP_REPUTATION`, `RDAP_IP`,
`SHODAN_INTERNETDB`, `HASH_LOOKUP`, `REVERSE_DNS`, `JP_POSTAL`. Type-filtered
routing (`service_vec`'s `entity_types` filter) cannot offer any of them.

**79 of those refuse a word outright** (`NOT_ASKED`: no request, no notice, no
record), so they have a shape requirement that exists only in their C. The
probe pass offered each of them eight shapes (ip, domain, number, coords,
email, hash, phone, cve): **56 made a request for at least one, 23 for none**.
The per-pivot table at the end of this file is direct evidence for what each
card could declare. It is evidence about one sample per shape, not a
specification: `SOTA_SUMMIT` wants a summit reference and took none of them.

### B. Seven cards declare `place` for a blockchain address

`param:address` maps to `place` in `core/source_card.c`, so
`ETHERSCAN_ACCOUNT_BALANCE`, `BLOCKSTREAM_ADDRESS`, `BLOCKSTREAM_ADDRESS_TXS`,
`MEMPOOL_ADDRESS`, `MEMPOOL_ADDRESS_TXS`, `MEMPOOL_ADDRESS_UTXO` and
`BLOCKCHAIR_BTC_DASHBOARD` are indexed as taking a place while their own shape
gate (`eth` / `btc`) admits no place at all. A place-typed query is offered
them; they then skip. (`gate_conflict` in the table.)

### C. Success with nothing found

The dispatcher's rule is `rc >= 0 && records > 0`, and these emit a RECORD
whose content is "nothing":

* `BREACH_INDEX_EMAIL`, `BREACH_INDEX_USERNAME`, `BREACH_INDEX_PASSWORD`,
  `BREACH_INDEX_PHONE` — `{"found":false,"count":0,"breaches":[]}`,
  `success=1`, confidence 70, no host contacted. `BREACH_INDEX_PHONE` returns
  that same success for an IP address, a CVE id, coordinates and an MD5: it
  does not check that it was handed a phone number. A reader of the search
  result sees four breach services "succeeded" for the entity. Whether "not
  in the local index" should be a record or a notice is the owner's call; with
  no index loaded it is the OSINTsaas sanctions screen answering CLEAR without
  a list.
* `CALLOOK_FCC_CALLSIGN` — `{"status":"INVALID"}` for `Toyota`, stored as one
  `radio-licence` record, `success=1`.
* `CLOUDFLARE_DNS_QUERY` — no `array_path` declared, so the engine mined
  `Question` (the request echoed back) rather than `Answer`: the one record
  stored for `github.com` is `{"name":"github.com","type":1}` and the A
  records are discarded. The engine's own `collector-shape-notice` says so
  ("runner-up Answer"). Fix is one opt on the row.
* `IT_CONSOB_WARNINGS` — the title is a URL with the entity appended and the
  record carries nothing else (`link_only`).

### D. Pivots that take the DIGITS of anything

Found by the probe pass; each is a confident wrong attribution (rule 1/4d):

| asked | pivot | answered |
|---|---|---|
| `8.8.8.8` | `RO_ANAF_VAT` | the Romanian company with CUI **8888**, "APROPO EXIM SRL" |
| `8.8.8.8` | `CH_POSTAL` | Swiss postcode **8888**, Heiligkreuz (Mels) |
| `8.8.8.8` | `mitre-cwe-weakness-api` | **CWE-8** |
| `35.6812,139.7671` | `VN_TAXCODE_LOOKUP` | looked up tax code **3568121397671** |
| `CVE-2021-44228` | `CARRIER_LOOKUP` | phone **202144228**, country Egypt, `success=1` |
| `35.6812,139.7671` | `CARRIER_LOOKUP` | phone **3568121397671**, `success=1` |
| `+14155550132` | `DATA_EXTRACTOR` | a US phone **and an SSN "141555501"** |
| `320193` | `RIPE_WHOIS_SEARCH` | the as-block containing AS320193 |

`AT_POSTAL` and `DE_POSTAL` make a request for six of the eight shapes the
same way. None of these runs on a word, so the type-first router is what
decides whether they are ever reached with the wrong entity — and (A) says
the router has no type for them.

### E. Invalid UTF-8 stored

`SK_ORSR_EXTRACT` (title, a windows-1250 "SLOVENSKÁ" stored as raw bytes),
`UZ_LEX_LEGISLATION` (title) and `BLUESKY_ACTOR_SEARCH` (summary, a cut
mid-sequence) left text Python's sqlite3 cannot decode as UTF-8
(`db_unreadable`). The rows are there; any strict reader of the column fails
on them.

### F. Answers none of whose sampled records carry the entity (67)

The deterministic half of `core/relevance.c`, run offline by `rejudge
--lexical`. **A count, not `relevance-suspect`** — that verdict needs the
embedding half, and a lookup by id (`RIPESTAT_*` for `8.8.8.8`) legitimately
answers without repeating the id. The ones worth a `--check-filter` are those
asked a WORD that answered a whole collection: `METEIREANN_STATION_OBS`,
`GE_NBG_CURRENCIES`, `UZ_CBU_ARCHIVE`, `MEMPOOL_MINING_POOLS`,
`EARTHQUAKE_MONITOR`, `JPX_SHORT_SELLING`, `CA_PARLIAMENT`, `CUSTOMS_TRADE`,
`ES_AEMPS_CIMA_VMPP`, the WEKO/DSpace repositories. Full list below.

### G. Eighteen calls exceeded 90 s

With the page brake on. The regional fan-out registries (`CHINA_REGISTRY`,
`CIS_REGISTRY`, `MENA_REGISTRY`, `LATAM2_REGISTRY`), `SOCIAL_USERNAME`,
`SOCIAL_EMAIL`, `WHATSMYNAME`, `SUBDOMAIN_FINDER` and ten single-host rows.
Unmeasured rather than failed (five also carry `local_egress`); a search that
dispatches them waits at least that long.

## What this run does not show

One sample per pivot; pages past three; leaks; races; the scheduled registry
(110k rows — two of the seven defects above were there); and anything behind
a key: 194 pivots answered `needs_credential` and their fetch-and-parse code
did not run at all.

## Re-judging

`pivot_sweep.py rejudge` replayed all 2,845 recorded dispatcher answers
through `osint_rejudge()` offline: **0 changed** against the recorded verdict,
which is the expected result for a recording made by the same tree. The 18
timeouts have no answer to replay.

### Shape probes, per pivot

```
  BREACH_INDEX_PHONE                   ip=DATA number=DATA coords=DATA hash=DATA phone=DATA cve=DATA
  OPENMETEO_AQ                         coords=DATA
  SWISS_AIR_OBSTACLE                   coords=NO_DATA
  OPENSKY_STATES                       number=SERVICE_ERROR
  cve-program-record-api               cve=DATA
  mitre-cwe-weakness-api               ip=DATA number=SERVICE_ERROR coords=SERVICE_ERROR hash=SERVICE_ERROR phone=SERVICE_ERROR cve=SERVICE_ERROR
  VENDOR_VIABILITY                     ip=SERVICE_ERROR domain=DATA coords=SERVICE_ERROR email=NO_DATA
  AT_POSTAL                            ip=NO_DATA number=NO_DATA coords=NO_DATA hash=NO_DATA phone=NO_DATA cve=NO_DATA
  DE_POSTAL                            ip=NO_DATA number=NO_DATA coords=NO_DATA hash=NO_DATA phone=NO_DATA cve=NO_DATA
  CH_POSTAL                            ip=DATA number=NO_DATA coords=NO_DATA hash=NO_DATA phone=NO_DATA cve=NO_DATA
  SWISS_DRONE_ZONE                     coords=NO_DATA
  BLOCKCHAIR                           number=SERVICE_ERROR coords=SERVICE_ERROR
  DOH_ADGUARD                          domain=DATA
  BGP_PREFIX_SEARCH                    ip=NO_DATA
  IP_GUIDE                             ip=DATA
  IPQUERY_IP                           ip=DATA
  IRR_EXPLORER_PREFIX                  ip=DATA
  RPKI_VALIDITY                        number=NO_DATA
  RIPE_WHOIS_SEARCH                    number=DATA
  STOPFORUMSPAM_IP                     ip=DATA
  DATA_EXTRACTOR                       ip=DATA domain=DATA email=DATA hash=DATA phone=DATA
  DOH_RESOLVE                          ip=NO_DATA domain=DATA coords=NO_DATA
  RDAP_IP                              ip=DATA
  FLIGHT_TRACKER                       number=NO_DATA
  SUN_TIMES                            coords=DATA
  ELEVATION_LOOKUP                     coords=SERVICE_ERROR
  usgs-epqs-elevation                  coords=SERVICE_ERROR
  opentopodata-elevation               coords=DATA
  nasa-power-climate                   coords=DATA
  RDAP_LOOKUP                          domain=DATA
  HASH_LOOKUP                          hash=NO_DATA
  SHODAN_INTERNETDB                    ip=DATA
  IPAPI_GLOBAL                         ip=DATA
  RIPESTAT_GLOBAL                      ip=DATA number=NO_DATA
  IOC_LOOKUP                           hash=DATA
  GEBCO_BATHYMETRY                     coords=NO_DATA
  EMODNET_DEPTH_SAMPLE                 coords=NO_DATA
  METNO_OCEAN_FORECAST                 coords=NO_DATA
  MARINE_REGIONS_BY_COORD              coords=DATA
  NOAA_COOPS_WATER_LEVEL               coords=DATA
  BIGDATACLOUD_REVERSE                 coords=DATA
  COMMONCRAWL_CDX                      ip=SERVICE_ERROR domain=SERVICE_ERROR coords=SERVICE_ERROR email=SERVICE_ERROR
  GRAVATAR_GLOBAL                      email=NO_DATA
  CARRIER_LOOKUP                       coords=DATA phone=DATA cve=DATA
  PE_RUC_LOOKUP                        phone=SERVICE_ERROR
  CR_HACIENDA_TAXPAYER                 phone=NO_DATA cve=NO_DATA
  EC_SRI_RUC                           coords=NO_DATA
  RO_ANAF_VAT                          ip=DATA number=NO_DATA cve=NO_DATA
  VN_TAXCODE_LOOKUP                    coords=NO_DATA
  SHODAN_SEARCH                        ip=DATA
  ARCHIVE_IT_TIMEMAP                   domain=NO_DATA
  PSKREPORTER_CALLSIGN                 cve=NO_DATA
  TOR_EXIT_CHECK                       ip=DATA
  UK_POLICE_CRIME                      coords=NO_DATA
  EPSS_SCORES                          cve=DATA
  WIFI_LOOKUP                          coords=NO_DATA hash=NO_DATA
  none: OPENCITATIONS, ADSBDB_AIRLINE, DEFI_TRACKER, CRYPTO_TRACKER, EXCHANGE_FLOW, DOCUMENT_ANALYZER, EXIF_EXTRACTOR, IP_REPUTATION, JP_CORPUS_LOOKUP, JP_POSTAL, DIGITRAFFIC_AIS_VESSEL, PDF_ANALYZER, BR_MINHARECEITA, BR_CNPJ_WS, PL_VAT_WHITELIST, BR_CNPJ, PL_KRS, REVERSE_DNS, ECOSYSTEMS_REPO, SOTA_SUMMIT, VEHICLE_LOOKUP, FAA_REGISTRY, VESSEL_TRACKER
  sanitizer findings in the probe pass: none
```

### No sampled record carries the entity (67)

| pivot | asked | sampled of records |
|---|---|---|
| `PL_EZAMOWIENIA_BZP` | `Toyota` | 30 of 30 |
| `FR_GEORISQUES_ICPE` | `Toyota` | 32 of 300 |
| `RIS_JUD_BVWG` | `Toyota` | 32 of 150 |
| `RIS_JUD_LVWG` | `Toyota` | 31 of 31 |
| `RIS_BR_BGBLALT` | `Toyota` | 32 of 300 |
| `OSV_VULN_QUERY` | `CVE-2021-44228` | 32 of 150 |
| `RIPESTAT_WHOIS` | `8.8.8.8` | 16 of 16 |
| `PEERINGDB_IX_PRESENCE` | `AS15169` | 32 of 266 |
| `NCBI_PUBMED_SEARCH` | `Toyota` | 32 of 100 |
| `NCBI_NUCCORE_SEARCH` | `Toyota` | 32 of 100 |
| `KE_KARATINA_REPOSITORY` | `Toyota` | 5 of 5 |
| `KE_STRATHMORE_REPOSITORY` | `Toyota` | 32 of 50 |
| `GH_UGSPACE_REPOSITORY` | `Toyota` | 32 of 38 |
| `EUROPEPMC_REFERENCES` | `320193` | 11 of 11 |
| `DZ_TLEMCEN_REPOSITORY` | `Toyota` | 30 of 30 |
| `KE_KABARAK_REPOSITORY` | `Toyota` | 11 of 11 |
| `RIPESTAT_VISIBILITY` | `8.8.8.8` | 22 of 22 |
| `RIPESTAT_LOOKING_GLASS` | `8.8.8.8` | 23 of 23 |
| `AU_IBAR_REPOSITORY` | `Toyota` | 6 of 6 |
| `PALOALTO_PSIRT_CVE` | `CVE-2021-44228` | 23 of 23 |
| `CRANLOGS_TOP` | `320193` | 32 of 100 |
| `UBUNTU_CVE_DETAIL` | `CVE-2021-44228` | 8 of 8 |
| `METEIREANN_STATION_OBS` | `Toyota` | 12 of 12 |
| `GE_NBG_CURRENCIES` | `Toyota` | 32 of 42 |
| `UZ_CBU_ARCHIVE` | `Toyota` | 32 of 74 |
| `SK_RPO_ENTITY_HISTORY` | `320193` | 6 of 6 |
| `US_TREASURY_AUCTIONS` | `320193` | 32 of 250 |
| `OONI_COUNTRY_AGGREGATION` | `github.com` | 32 of 13510 |
| `WHO_IRIS_PUBLICATION_SEARCH` | `Toyota` | 32 of 300 |
| `ES_AEMPS_CIMA_VMPP` | `Toyota` | 32 of 600 |
| `RIPE_ANNOUNCED_PREFIXES` | `AS15169` | 32 of 1437 |
| `RIPE_ASN_NEIGHBOURS` | `AS15169` | 32 of 314 |
| `RIPE_BGP_UPDATES` | `8.8.8.8` | 32 of 219 |
| `MEMPOOL_MINING_POOLS` | `Toyota` | 32 of 160 |
| `UKTT_QUOTA_SEARCH` | `320193` | 15 of 15 |
| `ZENODO_COMMUNITY_SEARCH_PIVOT` | `Toyota` | 32 of 300 |
| `KB_NL_SRU_DDD_NEWSPAPERS_PIVOT` | `Toyota` | 32 of 150 |
| `KB_NL_SRU_ANP_PRESS_PIVOT` | `Toyota` | 10 of 10 |
| `CINII_RESEARCH_PROJECTS_SEARCH_PIVOT` | `Toyota` | 32 of 300 |
| `JPL_EGOV_DATA_SEARCH_PIVOT` | `Toyota` | 32 of 74 |
| `JP25_JPARCH_WEKO_GLIM_RE` | `Toyota` | 5 of 5 |
| `PUBDEV_SEARCH` | `Toyota` | 30 of 30 |
| `JO35_WEKO_TOYO` | `Toyota` | 6 of 6 |
| `JO35_WEKO_TOYO_BUNKO` | `Toyota` | 8 of 8 |
| `JO35_WEKO_ASAHIKAWA_MED` | `Toyota` | 10 of 10 |
| `JO35_WEKO_FUKUOKA_U` | `Toyota` | 8 of 8 |
| `SEC_COMPANY_FACTS` | `320193` | 32 of 341 |
| `IN_KANOON_SEARCH` | `Toyota` | 10 of 10 |
| `NZ_COMPANIES_SEARCH` | `Toyota` | 8 of 8 |
| `ECHR_HUDOC` | `Toyota` | 32 of 75 |
| `EU_TED_NOTICES` | `Toyota` | 32 of 300 |
| `LEAKCHECK_PUBLIC` | `Toyota` | 32 of 154 |
| `NIH_REPORTER` | `Toyota` | 20 of 20 |
| `JPX_SHORT_SELLING` | `Toyota` | 25 of 25 |
| `CA_PARLIAMENT` | `Toyota` | 20 of 20 |
| `CH_ADDRESS` | `Toyota` | 10 of 10 |
| `AU_OPENDATA` | `Toyota` | 20 of 20 |
| `EARTHQUAKE_MONITOR` | `Toyota` | 20 of 20 |
| `FR_BODACC` | `Toyota` | 20 of 20 |
| `CUSTOMS_TRADE` | `Toyota` | 30 of 30 |
| `OPENDATA_SOCRATA` | `Toyota` | 7 of 7 |
| `SUPERUSER_SEARCH` | `Toyota` | 9 of 9 |
| `TED_EU_TENDERS` | `Toyota` | 32 of 239 |
| `US_NPI_PROVIDER` | `Toyota` | 12 of 12 |
| `RIPESTAT_RIS_PEERINGS_PIVOT` | `320193` | 23 of 23 |
| `nasa-power-climate` | `35.6812,139.7671` | 32 of 62 |
| `MARINE_REGIONS_BY_COORD` | `35.6812,139.7671` | 25 of 25 |

### Timed out at 90 s (18)

`CHINA_REGISTRY`, `CIS_REGISTRY`, `MENA_REGISTRY`, `EU_SANCTIONS`, `NY_DOS_ALL_FILINGS_SEARCH`, `OPENPAY_GENERAL_2024`, `OPENPAY_GENERAL_2025`, `UA_DREAM_PROJECTS`, `WA_PDC_CONTRIBUTIONS`, `JO29B_NYC_CITY_RECORD_SEARCH`, `WHATSMYNAME`, `OPENDATA_CKAN`, `LATAM2_REGISTRY`, `CH_SECO`, `SOCIAL_USERNAME`, `SOCIAL_EMAIL`, `SUBDOMAIN_FINDER`, `WHALE_ALERT`

### Gate conflicts (7)

| pivot | card provenance | shape gate | outcome |
|---|---|---|---|
| `ETHERSCAN_ACCOUNT_BALANCE` | param:address | eth | GATED |
| `BLOCKSTREAM_ADDRESS_TXS` | param:address | btc | DATA |
| `BLOCKSTREAM_ADDRESS` | param:address | btc | FETCH_FAILED |
| `MEMPOOL_ADDRESS` | param:address | btc | DATA |
| `MEMPOOL_ADDRESS_TXS` | param:address | btc | DATA |
| `MEMPOOL_ADDRESS_UTXO` | param:address | btc | FETCH_FAILED |
| `BLOCKCHAIR_BTC_DASHBOARD` | param:address | btc | FETCH_FAILED |
