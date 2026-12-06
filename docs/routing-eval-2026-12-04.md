# Search routing: what a query is offered, before and after type-first (2026-12-04)

`docs/routing-eval.tsv` is 63 labelled queries — 36 bare entities, 27
sentences — each naming the pivots that must ALL be on the phase-1 menu the
analysis model is shown. `japanosint --route-eval` scores it by calling
`osint_phase1_menu()`, the function the search itself calls; no LLM runs. The
number is "every expected pivot was offered", which is a ceiling on what any
model could then route to and says nothing about what a model chooses.

## What was measured, and on what

| menu | embedding model | bare (36) | sentence (27) | expected pivots offered (103) | mean menu |
| --- | --- | --- | --- | --- | --- |
| registry order (no embedding server) | — | 36 | 27 | 103 | 642 ids, no descriptions |
| similarity only — **before** | nomic-embed-text-v1.5 Q8 | **4** | 24 | 39 | 57 |
| type-first — **after** | nomic-embed-text-v1.5 Q8 | **35** | 25 | 99 | 58 |
| after, `JO_ROUTE_TYPED=0` | nomic-embed-text-v1.5 Q8 | 4 | 24 | 39 | 57 |

All at launch.sh's default 16,384-token context, from which the menu budget is
derived exactly as a search derives it (30,882–31,903 bytes with the few-shot
block retrieved; 10,167–10,219 without an embedding server).

**THE EMBEDDING MODEL IS NOT THE PRODUCTION ONE.** launch.sh names
`bge-m3-Q8_0.gguf`; these rows are `nomic-embed-text-v1.5.Q8_0.gguf` (768-d),
served through llama-cpp-python 0.3.38 with unit-normalised output and WITHOUT
its `search_query:` / `search_document:` prefixes, because the product sends
none by default (`JO_EMBED_QUERY_PREFIX` / `JO_EMBED_DOC_PREFIX` are empty).
BGE_PLACEHOLDER
The typed share does not come from the embedding at all — it is a table and a
shape test — so the AFTER bare column should move little between models; the
BEFORE column and the sentence column are the model's and may not.

The `JO_ROUTE_TYPED=0` row is the new binary with the typed share switched off.
It reproduces the BEFORE row miss for miss, which is what says the difference
between the two rows is the typed share and nothing else in the change.

## What the registry-order row does and does not say

Without an embedding server the menu is hand-written pivots first, then
registry order, cut at the budget — and at this budget that is ~640 bare ids,
which happens to include every pivot the set expects. So the fallback OFFERS
everything and describes nothing: 63 of 63 here is a statement about
inclusion, not about a menu a model can route well from. It is not typed, and
this measurement gives no reason to type it.

## Before: the misses (similarity only, nomic)

```
bare	8.8.8.8	not on the menu: IP_GEOLOCATION|IP_REPUTATION|ASN_LOOKUP|REVERSE_DNS
bare	1.1.1.1	not on the menu: IP_GEOLOCATION|SHODAN_SEARCH|TOR_EXIT_CHECK
bare	185.220.101.1	not on the menu: IP_REPUTATION|THREAT_INTEL|GREYNOISE_COMMUNITY
bare	2001:4860:4860::8888	not on the menu: IP_GEOLOCATION|REVERSE_DNS
bare	example.org	not on the menu: DOMAIN_WHOIS|DNS_RECORDS
bare	github.com	not on the menu: DOMAIN_WHOIS|DNS_RECORDS|SUBDOMAIN_FINDER|CERTIFICATE_TRANSPARENCY
bare	toyota.co.jp	not on the menu: DOMAIN_WHOIS|SSL_ANALYZER|DOMAIN_AGE
bare	https://example.com/login	not on the menu: URL_ANALYZER|WAYBACK_MACHINE
bare	https://www.mofa.go.jp/press/release.pdf	not on the menu: WAYBACK_MACHINE
bare	john.doe@example.com	not on the menu: SOCIAL_EMAIL|BREACH_INDEX_EMAIL
bare	tanaka@example.co.jp	not on the menu: SOCIAL_EMAIL|EMAILREP_LOOKUP
bare	+81312345678	not on the menu: CARRIER_LOOKUP
bare	+1 415 555 0132	not on the menu: PHONE_LOOKUP
bare	03-1234-5678	not on the menu: PHONE_LOOKUP|PHONE_REPUTATION
bare	AS15169	not on the menu: BGP_LOOKUP
bare	AS2497	not on the menu: BGPVIEW|RIPE_WHOIS_SEARCH
bare	192.0.2.0/24	not on the menu: IRR_EXPLORER_PREFIX
bare	d41d8cd98f00b204e9800998ecf8427e	not on the menu: HASH_LOOKUP|MALWARE_ANALYSIS
bare	e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855	not on the menu: HASH_LOOKUP|IOC_LOOKUP|HYBRIDANALYSIS_HASH
bare	00:1A:2B:3C:4D:5E	not on the menu: MAC_VENDOR_LOOKUP|WIFI_LOOKUP
bare	35.6812, 139.7671	not on the menu: REVERSE_GEOCODING|BIGDATACLOUD_REVERSE
bare	0x742d35Cc6634C0532925a3b844Bc454e4438f44e	not on the menu: CRYPTO_TRACKER|ETHERSCAN_BALANCE
bare	1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa	not on the menu: CRYPTO_TRACKER
bare	John Smith	not on the menu: SANCTIONS_CHECK
bare	Taro Yamada	not on the menu: PERSON_SEARCH
bare	田中太郎	not on the menu: PERSON_SEARCH
bare	Acme Corporation	not on the menu: COMPANY_LOOKUP
bare	Toyota Motor Corporation	not on the menu: COMPANY_SEARCH|LEI_SEARCH
bare	トヨタ自動車	not on the menu: GBIZINFO
bare	torvalds	not on the menu: SOCIAL_USERNAME|GITHUB_USER
bare	john_doe99	not on the menu: SOCIAL_USERNAME|WHATSMYNAME
bare	JA8089	not on the menu: FLIGHT_TRACKER|ADSBDB_AIRCRAFT
sentence	who operates AS2497	not on the menu: RDAP_ASN
sentence	news about SoftBank	not on the menu: NEWS_AGGREGATOR
sentence	papers by Shinya Yamanaka	not on the menu: ACADEMIC_SEARCH
```

Every bare IP, domain, URL, email, hash, MAC and wallet address lost its
canonical pivots; the four bare entities that kept theirs were two CVE ids, a
coordinate pair and `IMO 9074729`, each of which contains or resembles a word a
card uses.

## After: the misses (type-first, nomic)

```
bare	JA8089	not on the menu: FLIGHT_TRACKER|ADSBDB_AIRCRAFT
sentence	news about SoftBank	not on the menu: NEWS_AGGREGATOR
sentence	papers by Shinya Yamanaka	not on the menu: ACADEMIC_SEARCH
```

* `JA8089` is an aircraft registration. It has no shape this code recognises
  (six alphanumerics are also a word, a ticker and a postcode), so it is typed
  as a guessed username and its two pivots are not offered. Not covered.
* The two sentences name no shaped entity and were missed before as well:
  the keyword and vector arms rank other news and paper sources above the
  generic pivot. Type-first does not, and was not meant to, help them.
* `who operates AS2497` is the sentence that moved (RDAP_ASN is now offered,
  because `AS2497` has a shape).

## Limits of this measurement

* A regression set written with the change, by its author. 63 queries.
* One run per row; the menu is deterministic given the index, so there is no
  variance to report, and no claim is made beyond the queries listed.
* It measures the MENU. The deterministic checks after the model
  (`reconcile_entities`, phase-2 grounding) are pinned by unit tests on fixed
  model output — `tests/unit/test_route_reconcile.c` — and have NOT been run
  against a live analysis model here: no LLM was available on the machine.
