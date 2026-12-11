# The OSINTsaas port, audited against what OSINTsaas found (2026-12-07)

**Sixty-eight hand-written files here came from OSINTsaas** (the header says
"port of OSINTsaas osint_tools/…", names a row of its `osint_dispatcher.c`, or
carries its name), plus the seven batch-70 hpengine tables. OSINTsaas has
since audited its own originals (its `AUDIT.md` §0c, §0d, §0g) and removed or
fixed many of them; nobody had asked whether the copies here carried the same
defects. One row each in `docs/osintsaas-port-audit-2026-12-07.tsv`: origin,
OSINTsaas's status now, four checks (fabrication / false success,
adaptation, a live `--dispatch` with a real entity before and after, a
duplicate of an existing row), verdict, action. **Verdicts, of 75:** 7
FIXED-FABRICATION, 10 FIXED-SILENT-FAILURE, 9 FUSED, 4 FOLDED-COPY, 1
DECLARED-LOCAL, 1 FIXED + NHTSA, 3 FIXED-SSRF-HARDENING, 9 OK, 9 OK-OVERLAP
(an aggregator one leg of which another row also reads), 4 OK-KEYED, 3
OK-UNVERIFIED (walled or proxied from here), 4 OK-RESIDUAL, 4 NOT-CHECKED,
7 OK-ENGINE (the batch-70 tables).

**The port carried OSINTsaas's defects more faithfully than its fixes.** Many
headers say "faithful port", and in several places that is literally what
went wrong:

* **The whale-monitor defect, in another file.** OSINTsaas removed
  `whale_monitor.c` because Etherscan V1 answers every address with a
  deprecation sentence and `atof()` turned it into `balance_eth: 0`. Our
  `whale_monitor.c` port had a status check — but `crypto_onchain.c`
  (DEFI_TRACKER, EXCHANGE_FLOW, ported from the same OSINTsaas file) ran
  `strtod()` on the same sentence. With a key set it stored a zero balance for
  every address. `crypto_tracker.c` turned a blockchain.info error object into
  "bitcoin balance 0.00000000 BTC". Both fixed: Etherscan V2, a balance only
  from status `1` and a wei digit string, BlockCypher for keyless ETH.
* **WHALE_ALERT answered a question nobody asked.** For anything that was not
  an address it stored the whole DeFiLlama protocol list and Bitcoin's
  network statistics — **9,197 records for "Toyota"**, every one attributed to
  the query (rule 4d). Kept registered (rule 1b), it is now CRYPTO_TRACKER
  plus EXCHANGE_FLOW for an address and nothing for anything else.
* **Keys read and never sent.** MALWARE_ANALYSIS read `VIRUSTOTAL_API_KEY`
  and sent no `x-apikey` (its header comment: "the C original explicitly
  ignores the key… we reproduce that exactly"); HASH_LOOKUP did the same and
  called MalwareBazaar without the Auth-Key abuse.ch requires;
  GITHUB_CODE_SEARCH read `GITHUB_TOKEN` and never sent it; THREAT_INTEL sent
  its AbuseIPDB key as a bare header LINE (`{"Key", key, …}`). Every one of
  those 401s was returned as 0 — "no verdict" for the EICAR test file.
* **The false clear, in quieter forms.** SANCTIONS_CHECK and OPENSANCTIONS
  called OpenSanctions without the key it has required since July and
  returned 0, which the dispatcher reports as `error=no_data`: the sanctions
  screen that reached no list, which OSINTsaas fixed in its original (§0g:
  CLEAR at confidence 85). PASSWORD_CHECKER, when Pwned Passwords did not
  answer, fell through to the strength score and could say "GOOD — Password
  appears secure". URL_ANALYZER wrote `is_malicious: false` and SAFE/LOW_RISK
  from a direct fetch when URLScan had not answered. DARK_WEB_MONITOR stored
  Ahmia's own onion address as a "dark web mention" of every query (Ahmia now
  serves its homepage to `/search/?q=`) — the exact defect of OSINTsaas §0g.3.
* **"Found" on a bot wall.** Inside SOCIAL_USERNAME the Maigret port took
  anything but a 404 as a profile (a 403, a 429), and social_intel took any
  page over 1,000 bytes as one; 41 of Maigret's 42 sites and all 14 of
  social_intel's are in the Sherlock table the same pass reads with a
  control-handle check. Each site is read once now, by that check. torvalds:
  104 records → 67.
* **A refusal read as "nothing there"** in twelve more: the geocoders, RDAP,
  GDELT, CourtListener (which answers this container with a 405 "Human
  Verification" page), the Tor exit list, ip-api, ThreatFox without its key.
  Each returns -1 now, so the dispatcher files it as not obtained.
* **Local checks presented as lookups.** VESSEL_TRACKER makes no request at
  all (OSINTsaas §3.3 says the same of its original); the phone pivots
  without NumVerify are an E.164 table, whose Japan entry made a well-formed
  Tokyo landline "invalid" and PHONE_REPUTATION call it high risk. They
  declare `jo_outcome: not_obtained` — the contract `core/result_judge.h`
  reads; **the dispatcher on this branch does not read it yet**, so they still
  count as successes until that lands.

**The memory bugs did not come across.** OSINTsaas's four use-after-frees
(§0g.2: `ip_reputation`, `phone_intel`, `ssl_analyzer`, `dns_intel`) come from
its `result_builder_add_item()` freeing the item's JSON; this ABI has no such
call, and the three ported files read before they free (`dns_intel` was not
ported). Checked by reading the three files and by `make sweep-san` over the
ported pivots, not assumed.

**Fused, each duplicate staying registered and running the one kept
implementation** (no row removed, both floors unchanged): SANCTIONS_CHECK,
WATCHLIST_CHECK_NEW, PEP_CHECK and OPENSANCTIONS → `jo_opensanctions_search()`;
IP_REPUTATION → ABUSEIPDB_CHECK + IPQUALITYSCORE_IP; THREAT_INTEL's AbuseIPDB
leg → ABUSEIPDB_CHECK; MALWARE_ANALYSIS and HASH_LOOKUP's VirusTotal half →
VIRUSTOTAL_LOOKUP; COMPANY_LOOKUP → OPENCORPORATES; LEGAL_SEARCH,
BANKRUPTCY_SEARCH, CRIMINAL_RECORDS → COURTLISTENER_OPINIONS; ETHERSCAN_BALANCE
→ DEFI_TRACKER; NHTSA_VIN → VEHICLE_LOOKUP's decode. Folded copy-paste pairs
of one port: ADDRESS_RESOLVER and REVERSE_GEOCODING → GEOCODING,
DOMAIN_HISTORY → DOMAIN_AGE, NEWS_ARCHIVE → NEWS_AGGREGATOR. Where the copy
kept a field the kept implementation dropped (AbuseIPDB's reports, the
OpenCorporates address, VirusTotal's attributes) the kept one now stores the
whole object, and where two copies read a key under two names both names
are accepted. **The repo's own precedent for this is `social_fuse.h`**; a
fold here keeps the registration, which that one did not.

**NHTSA by year, make and model** (VEHICLE_LOOKUP). NHTSA's recall and
complaint APIs take make, model and year as three parameters and do not
validate them: a misspelt model answers HTTP 200 with zero recalls. So "2020
Ford F-150" is chained — vPIC `GetModelsForMakeYear` must list the model for
that make (equal to `Make_Name`: vPIC's make search is a substring, "ford"
also returns AFFORDABLE ALUMINUM) before recalls and complaints are asked
with vPIC's spellings; a vehicle vPIC does not know is not asked about.
Measured: 2020 Ford F-150 → 1 vehicle + 11 recalls + 67 complaints; 2020 Land
Rover Discovery Sport → 22; 2020 Ford Zzqq → not asked. A hand-written
collector making requests in sequence is how this tree chains; hpengine has
detail hops, not chaining from parsed parts. The port's own defects went
with it: 21 of ~140 decode fields kept, the recall consequence read from
NHTSA's key misspelt (`Conequence`, so never stored), the model-year code
table mapping V to 1998.

**Two platform fixes on the way.** `core/httpclient.c`'s transport-error log
lines printed the full URL, query string included, where keyed rows carry
their key; they print what precedes the query now. The four pivots that fetch
the URL typed into a search (URL_ANALYZER, TECH_STACK_DETECTION, PDF_ANALYZER,
EXIF_EXTRACTOR) use `http_request_strict`.

**Found and not fixed.** `NHTSA_RECALLS_VEHICLE` and `NHTSA_COMPLAINTS`
(`hp3b19_northam.c`) freeze `model=f-150&modelYear=2020` in the URL, so they
answer "F-150, 2020" under whatever make was asked; VEHICLE_LOOKUP is the
working form, and re-pointing or removing them is a registry decision left
open. BscScan, PolygonScan and the other explorer rows in `crypto_world4.c`
still call V1 endpoints Etherscan has retired. PASTE_SITE_SEARCH and
COMPANY_SEARCH still return 0 when every upstream refused. SOCIAL_USERNAME
still stores 3 profiles for a handle that exists nowhere. Not checked live:
everything keyed (no keys here), CourtListener and URLScan (walled), the TLS
handshake of SSL_ANALYZER (this container's egress proxy re-signs it), and
the batch-70 tables, which were not re-swept. Tests: 24 new unit tests
pinning the fixes, each failing on the old code (most offline, by pointing
every proxy variable at a closed port).


## 2026-12-09: the three "found and not fixed" items, fixed

**NHTSA_RECALLS_VEHICLE / NHTSA_COMPLAINTS** take the queried vehicle. hpengine
cannot split "<year> <make> <model>" into three parameters, and NHTSA answers
a misspelt model with an empty 200, so both are hand-written defs in
`collectors/sources/vehicle_lookup.c` under the same ids (rows removed from
`hp3b19_northam.c`, count unchanged at 259,141), running VEHICLE_LOOKUP's
chain: year/make/model parse, vPIC GetModelsForMakeYear match, then the one
list each row is for; a VIN is decoded first, a bare make is not asked. Live:
2020 Ford F-150 → 11 recalls / 68 complaints; 2018 Toyota Camry → 8 / 765
(equal to api.nhtsa.gov asked directly); "2018 Toyota Camrry" → not asked;
"ford" → 0 requests (the old rows fetched Ford's 2020 F-150 for it, and an
empty 200 — "no recalls" — for "toyota").

**Explorer balance rows on Etherscan API V2.** BSCSCAN/POLYGONSCAN/ARBISCAN/
OPTIMISM/BASE/GNOSIS_BALANCE (`crypto_world4.c`). Measured: bscscan and
polygonscan 301 to the migration page; arbiscan, optimistic etherscan and
basescan HTTP 200 with the V1 deprecation notice (status "0"), which the old
parser returned as 0 — "nothing there"; api.gnosisscan.io no longer answers.
Now `api.etherscan.io/v2/api?chainid=…` (56, 137, 42161, 10, 8453, 100) with
`ETHERSCAN_API_KEY` — Etherscan's migration guide: one key "instead of the old
explorer key" — and a balance only through `jo_etherscan_wei_ok()`, shared
with crypto_onchain.c. The V1 notice, "Invalid API Key" and the paid-plan
refusal (BSC, OP, Base and Gnosis need a paid plan, per `/v2/chainlist`) are
-1. Keyless here: no key → needs-credential notice, 0 requests.

**SOCIAL_USERNAME, impossible handle.** Two live runs stored 2 profiles each
(the audit had counted 3), both from the Sherlock table: Facebook (every
/<handle> 302s to the login page; followed, the 200 login page lacks "not
found") and Telegram (`tgme_page_title`, the element only a real profile has,
was listed as the NOT-FOUND text). `judge_page()` + `page_is_wall()`: a
login or bot wall (Facebook/Instagram login, Cloudflare challenge,
DDoS-Guard, PerimeterX) is never a profile; new check type `found_text` for
Telegram. Live: impossible handle 2 → 0; torvalds 65 → 63 (−Facebook wall,
+Telegram, and Minds/Wikipedia lost to run-to-run control-probe variance on
untouched status_code rows). GitHub answered 403 from this container on both
runs.

Tests: `test_vehicle_lookup` (+4 checks that fail on the old rows),
`test_crypto_world4` (recorded V1/V2 bodies), `test_username_osint` (excerpts
of the recorded pages).

## 2026-12-11: all legs refused is -1 (PASTE_SITE_SEARCH, COMPANY_SEARCH, GDELT)

The audit's rule "a refused or failed upstream returns -1, not 0 records with
rc 0" had two fused collectors left that returned 0 whatever their legs met:

- **PASTE_SITE_SEARCH** (`pastebin_monitor.c`, `test_paste_site_refused`):
  psbdmp.ws does not resolve (proxy 502), grep.app answers 403 with a Vercel
  Security Checkpoint, the archive.org CDX does not connect — measured today,
  "no leaks found". Each leg now says whether its upstream ANSWERED (JSON of
  the right kind, or a declared empty); none answered and nothing emitted is
  -1. Live: `rc=-1 hosts=3 hosts_ok=0`, not_obtained.
- **COMPANY_SEARCH** (`people_finder.c`, `test_company_search_refused`): both
  registers are keyed. OpenCorporates' officer search has no keyless tier
  (401 "Invalid Api Token", measured) though the comment said it did;
  Companies House never had one. Unset keys file needs-credential notices and
  make no request (live: not_obtained / not_configured, `hosts=0`); a refusal
  is -1 (`ps_failed` → `jo_fail_rc`); an answered nothing stays empty. The
  shared `ps_*` helpers PERSON_SEARCH uses return -1 on a refused leg too
  (a 404 on a path entity stays 0), which its `jo_acc` total already expected;
  PERSON_SEARCH skips the two keyed legs silently without a key, so its
  outcome is decided by its keyless legs.
- **GDELT_GEO / GDELT_DOC** (`gdelt_world.c`, `test_gdelt_refused`), found by
  replaying the 12-06 sweep for hand-written pivots that answered nothing
  with no host answering: the GEO 2.0 endpoint answers 404 with an empty body
  for every query (twice today); "no points" for every entity. A NULL body is
  now `jo_fail_rc` (-1 on a query URL). GDELT_GEO is marked down.

The other hand-written pivots from that replay were re-run live: eleven
already return -1 or are judged not_obtained (credential notices, the
dispatcher's refused rule); ADSBDB_CALLSIGN, ASSET_DISCLOSURE,
BGP_PREFIX_SEARCH, EUROSTAT (404), RPKI_VALIDITY, TECH_STACK_DETECTION (400)
answer one host with a 4xx that may be an honest "no such entity" for the
sample asked; they were not changed (one leg each, not this pattern, and not
measured with an entity that exists).
