/* core/source_accepts.c — see source_accepts.h. Generated 2026-12-06 from
 * a read of each hand-written pivot's run() (where ctx->entity is bound, and
 * how it is checked); the comment above each row is that evidence.
 *
 * 2026-12-13: the 102 native pivots whose card mask was empty were measured
 * with --run (the impossible value first, then public values of each type).
 * The 7 that no hand-table row labelled are added here (CISA_KEV_GLOBAL,
 * ECOSYSTEMS_PACKAGE, ETHPLORER_ADDR, ETH_BLOCKSCOUT, EUROSTAT, IMF_DATA,
 * OFAC_CRYPTO). The 36 others already carried a hand-table label (some types
 * have no card bit, so the card column was empty); the hand table was
 * corrected where the measurement differed (core/route_labels.def).
 *
 * Pivots with no label in the hand table or here stay ABSENT: the gated,
 * refused, unanswered and entity-ignoring rows, PASSWORD_CHECKER (a password
 * is not a vocabulary type) and fixed pages that only filter their own links.
 * Sorted by id; the lookup is a binary search. */
#include "source_accepts.h"

#include <stdlib.h>
#include <string.h>

typedef struct { const char *id, *accepts; } acc_row;

static const acc_row ROWS[] = {
  /* collectors/sources/ipthreat_world2.c:19-24 `"https://api.abuseipdb.com/api/v2/check?ipAddress=%s&maxAgeInDays=90"` */
  { "ABUSEIPDB_CHECK", "domain_ip" },
  /* collectors/sources/academic_search.c:430-438 header "Entity = keyword/name"; entity → PubMed `&term=%s`, CrossRef `works?query=%s`, ORCID `search/?q=%s` (people), CiNii `all?q=%s` */
  { "ACADEMIC_SEARCH", "person,text" },
  /* collectors/sources/address_resolver.c:5,24-30 "ctx->entity = a location query"; `"https://nominatim.openstreetmap.org/search?q=%s&format=json&addressdetails=1&limit=5"` */
  { "ADDRESS_RESOLVER", "place" },
  /* av_adsbdb.c:6 `GET /v0/aircraft/{hex_or_registration}`; :67 `api.adsbdb.com/v0/%s/%s` */
  { "ADSBDB_AIRCRAFT", "aircraft" },
  /* av_adsbdb.c:236 `adsbdb_key_ok(q, 2, 4) / * ICAO(3) / IATA(2) operator * /`; /v0/airline/{icao_or_iata} (airline operator code) */
  { "ADSBDB_AIRLINE", "company" },
  /* av_adsbdb.c:15 `GET /v0/callsign/{callsign} (entity = callsign)` */
  { "ADSBDB_CALLSIGN", "aircraft" },
  /* collectors/sources/aviation_world.c:391-401 kind = is_hex6 ? "hex" : "callsign"/"registration" → `opendata.adsb.fi/api/v2/%s/%s` */
  { "ADSB_FI", "aircraft" },
  /* collectors/sources/global_adsb.c:133,139 `api.adsb.lol/v2/callsign/%s` then `/v2/registration/%s` */
  { "ADSB_GLOBAL", "aircraft" },
  /* collectors/sources/aviation_world2.c:102 `https://%s/v2/%s/%s` with kind hex|reg|callsign (l.20-30 classifier) */
  { "ADSB_LOL", "aircraft" },
  /* reg_africa2.c:3 "ctx->entity = company / owner name"; :47 `search.cac.gov.ng/home?searchTerm=%s`, :52 `brs.ecitizen.go.ke/search?name=%s`, generic `?q=%s` rows */
  { "AFRICA2_REGISTRY", "person,company,text" },
  /* collectors/feed/generated/world_reg_africa.c:3 "ctx->entity = company / person / beneficial-owner name"; e.g. l.44 `EnterpriseSearch.aspx?searchtext=%s` */
  { "AFRICA_REGISTRY", "person,company" },
  /* collectors/sources/aviation_world2.c:102 `https://%s/v2/%s/%s` with kind hex|reg|callsign */
  { "AIRPLANES_LIVE", "aircraft" },
  /* global_aleph.c:3 "(person / company / any name)"; :119 `aleph.occrp.org/api/2/entities?q=%s` */
  { "ALEPH_SEARCH", "person,company,text" },
  /* collectors/sources/finance_world2.c:2-3,23 "pivot on ctx->entity (a company name or ticker)"; `query?function=SYMBOL_SEARCH&keywords=%s` */
  { "ALPHAVANTAGE_SEARCH", "company" },
  /* collectors/sources/soc_webarchive.c:9,142-146 `if (!looks_like_domain(dom)) return 0;` → `wayback.archive-it.org/all/timemap/link/http://%s/` */
  { "ARCHIVE_IT_TIMEMAP", "domain_ip" },
  /* collectors/sources/osint_extras.c:136-139 `"https://archive.org/advancedsearch.php?q=%s&rows=20&output=json"` generic item search */
  { "ARCHIVE_ORG_SEARCH", "text" },
  /* academic_world.c:239 `export.arxiv.org/api/query?search_query=all:%s` (free-text all-fields search) */
  { "ARXIV", "text" },
  /* feed/generated/world_reg_asia.c:2-3 "ctx->entity = a company / party name"; templates e.g. :55 `dart.fss.or.kr/...?textCrpNm=%s`, :123 `showCheckCompanyName.do?companyName=%s`, :143 `opencorporates.com/companies?q=%s`, plus generic `?q=%s` portals */
  { "ASIA_REGISTRY", "company,text" },
  /* collectors/sources/asn_lookup.c:3,57 "ctx->entity = an IP/host" → `ip-api.com/json/%s?fields=as,asname,...` */
  { "ASN_LOOKUP", "domain_ip" },
  /* cyi_asrank_asn.c:27 `jo_parse_asn(ctx->entity)`; :32 `api.asrank.caida.org/v2/restful/asns/%lu` */
  { "ASRANK_ASN", "domain_ip" },
  /* collectors/sources/country_geo2.c:32-39 "entity must be a postal code" → `openplzapi.org/%s/Localities?postalCode=%s` */
  { "AT_POSTAL", "place" },
  /* collectors/sources/soc_package_search.c:377-383 `jo_looks_like_keyword(q)`; `"https://aur.archlinux.org/rpc/v5/search/%s"` (header :32 "AUR_PACKAGE_SEARCH (keyword)") */
  { "AUR_PACKAGE_SEARCH", "text" },
  /* collectors/sources/reg_au_abr.c:4,42 `abr.business.gov.au/json/MatchingNames.aspx?name=%s&guid=%s` (ABR business-name match) */
  { "AU_ABR", "company" },
  /* collectors/sources/sanctions_world.c:2-3,16,625,671 "ctx->entity = a person or company name"; bulk list scanned "for records whose name text contains ctx->entity (case-insensitive substring)" */
  { "AU_DFAT", "person,company" },
  /* collectors/sources/country_opendata.c:20,63 entity (keyword) → CKAN `%s/api/3/action/package_search?q=%s&rows=20` */
  { "AU_OPENDATA", "text" },
  /* procure_pivot.c:350-351 `cJSON_AddItemToObject(filters, "recipient_search_text", rs)` (USAspending award recipient name); :12 "awards won by a named recipient" */
  { "AWARD_SUPPLIER_SEARCH", "company" },
  /* collectors/sources/legal_records.c:88 `"%s bankruptcy"` → l.28 `courtlistener.com/api/rest/v4/search/?q=%s&type=o` */
  { "BANKRUPTCY_SEARCH", "text" },
  /* collectors/sources/reg_be_kbo.c:2-3,29-38 "entity = company / trader name"; `".../kbopub/zoeknaamfonetischform.html?searchWord=%s"` (phonetic name search) */
  { "BE_KBO", "company" },
  /* infra_world.c:582-584 `if (is_ip) iw_bgpview_ip ... else if (asn) iw_bgpview_asn ... else iw_bgpview_search`; :366 `search?query_term=%s` (free-text org query) */
  { "BGPVIEW", "company,domain_ip,text" },
  /* bgp_lookup.c:2-3 "Resolves an IP or ASN"; :66-67 ASN/digits check; :26 `stat.ripe.net/data/%s/data.json?resource=%s` */
  { "BGP_LOOKUP", "domain_ip" },
  /* collectors/sources/cyi_bgp_prefix_search.c:58,65 `if (!looks_like_ip_or_cidr(q)) return 0;` → `rest.bgp-api.net/api/v1/prefix/%s/search` (bare IP or CIDR) */
  { "BGP_PREFIX_SEARCH", "domain_ip" },
  /* collectors/sources/cyi_bgp_ranking_asn.c:27-31 `unsigned long asn = jo_parse_asn(ctx->entity); if (!asn) return 0;` -> POST `{"asn":"%lu"}` (ASN) */
  { "BGP_RANKING_ASN", "domain_ip" },
  /* osint_extras2.c:144 "entity must be 'lat,lon'"; :148 `reverse-geocode-client?latitude=%.6f&longitude=%.6f` */
  { "BIGDATACLOUD_REVERSE", "place" },
  /* collectors/sources/attacksurface_world.c:86-88 `"https://api.binaryedge.io/v2/query/ip/%s"` */
  { "BINARYEDGE_IP", "domain_ip" },
  /* collectors/sources/search_world.c:67 `api.bing.microsoft.com/v7.0/search?count=20&q=%s` */
  { "BING_WEB_SEARCH", "text" },
  /* collectors/sources/breach_index_svc.c:63,22-26 `run_email → emit_lookup(c, s, BT_EMAIL, ...)`; `breach_index_lookup(t, ctx->entity, 0, &out)` */
  { "BREACH_INDEX_EMAIL", "email" },
  /* collectors/sources/breach_index_svc.c:65 `run_phone → emit_lookup(c, s, BT_PHONE, "BREACH_INDEX_PHONE")` */
  { "BREACH_INDEX_PHONE", "phone" },
  /* collectors/sources/reg_br_cnpj.c:53-61 digits stripped, 14-digit CNPJ → `brasilapi.com.br/api/cnpj/v1/%s` */
  { "BR_CNPJ", "company" },
  /* reg2_br_cnpj.c:155 `if (!br_cnpj(ctx->entity, cnpj)) return 0` (exactly 14 digits); :158 `publica.cnpj.ws/cnpj/%s` */
  { "BR_CNPJ_WS", "company" },
  /* reg2_br_cnpj.c:64 `if (!br_cnpj(ctx->entity, cnpj)) return 0`; :67 `minhareceita.org/%s` (CNPJ) */
  { "BR_MINHARECEITA", "company" },
  /* collectors/sources/corp_financials.c:80-83 entity must be 4 digits ("entity not a ticker") → `api.buffett-code.com/api/v3/company?tickers=%s` */
  { "BUFFETT_CODE", "company" },
  /* collectors/sources/phone_intel.c:4,237-239 `phone_run(ctx, sink, "CARRIER_LOOKUP", …)`; `const char *phone = ctx->entity` → `validate?…&number=%s` */
  { "CARRIER_LOOKUP", "phone" },
  /* collectors/sources/country_opendata.c:20,63 entity (keyword) → CKAN `%s/api/3/action/package_search?q=%s&rows=20` */
  { "CA_OPENDATA", "text" },
  /* country_extras.c:121 `api.openparliament.ca/politicians/?q=%s` */
  { "CA_PARLIAMENT", "person,text" },
  /* collectors/sources/sanctions_world.c:2-3,16,613,671 "ctx->entity = a person or company name"; bulk list scanned "for records whose name text contains ctx->entity (case-insensitive substring)" */
  { "CA_SANCTIONS", "person,company" },
  /* collectors/sources/censys_search.c:2,341-365 "ctx->entity = ip / domain"; `if (strchr(entity,'@')) return 0;` looks_ipv4 → `/hosts/%s`, looks_domain → `dns.names: %s` (else raw string to hosts/search) */
  { "CENSYS_SEARCH", "domain_ip" },
  /* collectors/sources/ct_logs.c:117-119,30 `domain = ctx->entity; if (strchr(domain,'@')) return -1` → `crt.sh/?q=%25.%s` */
  { "CERTIFICATE_TRANSPARENCY", "domain_ip" },
  /* collectors/sources/domains_world.c:2,96 "entity = a domain name"; `api.certspotter.com/v1/issuances?domain=%s&include_subdomains=true` */
  { "CERTSPOTTER", "domain_ip" },
  /* collectors/feed/generated/world_reg_china.c:2 "entity pivot (company / person"; e.g. l.44 `qcc.com/web/search?key=%s`, l.77 `zxgk...?pName=%s` */
  { "CHINA_REGISTRY", "person,company" },
  /* collectors/sources/country_geo2.c:85 `api3.geo.admin.ch/rest/services/api/SearchServer?searchText=%s&type=locations` */
  { "CH_ADDRESS", "place" },
  /* collectors/sources/country_opendata2.c:19,63 entity (keyword) → CKAN `%s/api/3/action/package_search?q=%s&rows=20` */
  { "CH_OPENDATA", "text" },
  /* collectors/sources/country_geo2.c:32-39 "entity must be a postal code" → `openplzapi.org/%s/Localities?postalCode=%s` */
  { "CH_POSTAL", "place" },
  /* collectors/sources/sanctions_world.c:2-3,16,658,671 "ctx->entity = a person or company name"; bulk list scanned "for records whose name text contains ctx->entity (case-insensitive substring)" */
  { "CH_SECO", "person,company" },
  /* collectors/sources/people_finder.c:464-468 `"https://cir.nii.ac.jp/opensearch/all?q=%s&format=rss"` (free q=); comment :403-404 "KAKEN/CINII/RESEARCHMAP are researcher (person) pivots" */
  { "CINII", "person,text" },
  /* collectors/sources/domains_world.c:383-385,265 "CIRCL takes the raw domain in the path"; `www.circl.lu/pdns/query/%s` */
  { "CIRCL_PDNS", "domain_ip" },
  /* collectors/sources/vuln_world.c:184-186 filters the fixed KEV catalog on cveID/vendor/product/...; measured 2026-12-13 (--run): CVE-2021-44228 -> stored=2; zqxjv8kw3plm -> 0; re-measured 2026-12-21: "Microsoft" (a vendor) -> stored=459, "Exchange Server" (a product) -> stored=21, zqxjv8kw3plm -> 0 */
  { "CISA_KEV_GLOBAL", "cve,company,package" },
  /* feed/generated/world_reg_cis.c:5 "ctx->entity (a company name / person / EDRPOU / INN)"; :43 `rusprofile.ru/search?query=%s`, :51 `fssp.gov.ru/iss/ip/?is[fio]=%s` */
  { "CIS_REGISTRY", "person,company,text" },
  /* collectors/sources/misc_world.c:105 `codeberg.org/api/v1/repos/search?q=%s&limit=20` */
  { "CODEBERG_SEARCH", "text" },
  /* crypto_world2.c:52 `api.coingecko.com/api/v3/search?query=%s` (free-text coin/exchange search) */
  { "COINGECKO_SEARCH", "text" },
  /* collectors/sources/media_world.c:174-182,212 strips scheme, "entity not a domain, skipping"; `%s?url=%s&output=json` */
  { "COMMONCRAWL_CDX", "domain_ip" },
  /* collectors/sources/company_lookup.c:90 `api.opencorporates.com/v0.4/companies/search?q=%s` */
  { "COMPANY_LOOKUP", "company" },
  /* collectors/sources/people_finder.c:372-378 company_run -> ps_uk_companies `".../search/officers?q=%s"` (:249-250) and ps_opencorporates `"https://api.opencorporates.com/v0.4/officers/search?q=%s"` (:283-284) — both are OFFICER (person-name) searches despite the source name */
  { "COMPANY_SEARCH", "person" },
  /* collectors/sources/corp_registry.c:~70-74 `"https://etsuran2.mlit.go.jp/TAKKEN/takkenKensaku.do?gyousyaMei=%s"` (gyousyaMei = 業者名, business name); header :2-3 "Entity pivot (company name or 13-digit corporate number)" */
  { "CONSTRUCTION_LICENSE", "company" },
  /* procure_pivot.c:497 same usa_walk → `recipient_search_text` (:351) filtered by end date; recipient name */
  { "CONTRACT_EXPIRY_WATCH", "company" },
  /* collectors/sources/research_world2.c:185-189 `"https://api.core.ac.uk/v3/search/works?q=%s&limit=20"` */
  { "CORE_SEARCH", "text" },
  /* collectors/sources/us_world.c:137-139 `"https://www.courtlistener.com/api/rest/v4/search/?q=%s&type=o"` generic opinion search */
  { "COURTLISTENER", "text" },
  /* collectors/sources/sanc_courtlistener_opinions.c:38 `courtlistener.com/api/rest/v4/search/?q=%s&type=o` */
  { "COURTLISTENER_OPINIONS", "text" },
  /* collectors/sources/reg_courts.c:8,48 "a party / case name"; `austlii.edu.au/cgi-bin/sinosrch.cgi?query=%s` */
  { "COURT_AUSTLII", "person,company,text" },
  /* collectors/sources/reg_courts.c:8,34 "ctx->entity = a party / case name"; `bailii.org/cgi-bin/lucy_search_1.cgi?query=%s` */
  { "COURT_BAILII", "person,company,text" },
  /* collectors/sources/reg_courts.c:8,53 "a party / case name"; `curia.europa.eu/juris/liste.jsf?text=%s` */
  { "COURT_CJEU", "person,company,text" },
  /* collectors/sources/court_records.c:56,122 `courtlistener.com/api/rest/v4/search/?q=%s&type=o`, `dockets/?q=%s` */
  { "COURT_RECORDS", "text" },
  /* courts_world.c:2-3 "entity = a party / case name / legal keyword"; :53 `courtlistener.com/?q=%s`, :61 `legifrance ... query=%s` */
  { "COURT_WORLD", "person,company,text" },
  /* collectors/sources/packages_world.c:116 `crates.io/api/v1/crates?q=%s&per_page=20` */
  { "CRATES_IO", "text" },
  /* collectors/sources/credential_leak.c:55,80-83 entity wrapped as phrase `"\"%s\" (password OR api_key OR secret OR token)"` → `api.github.com/search/code?q=%s` (any string) */
  { "CREDENTIAL_LEAK_SEARCH", "text" },
  /* collectors/sources/attacksurface_world.c:102-104 `"https://api.criminalip.io/v1/asset/ip/report?ip=%s"` */
  { "CRIMINALIP_IP", "domain_ip" },
  /* collectors/sources/legal_records.c:95 → l.28 `search/?q=%s&type=o`; l.6 "court records / opinions mentioning the name" */
  { "CRIMINAL_RECORDS", "person,text" },
  /* academic_world.c:130 `api.crossref.org/works?query=%s&rows=15` */
  { "CROSSREF", "text" },
  /* collectors/sources/reg2_latam_tax.c:243-252 `nd = lt_digits(q,...); if (nd < 9 || nd > 12) return 0; / * cedula juridica / fisica * /` -> `"https://api.hacienda.go.cr/fe/ae?identificacion=%s"` (taxpayer id; also accepts personal cédula física) */
  { "CR_HACIENDA_TAXPAYER", "company" },
  /* reg_cz_ares.c:7 POST `{"obchodniJmeno":"<entity>"}` (business name); :94-104 8-digit IČO → `ekonomicke-subjekty/%s` */
  { "CZ_ARES", "company" },
  /* collectors/sources/soc_video_search.c:225-232 `jo_looks_like_keyword(q)` → `api.dailymotion.com/videos?search=%s` */
  { "DAILYMOTION_SEARCH", "text" },
  /* collectors/sources/dark_web_monitor.c:195,61,83 "Entity = search term or .onion URL"; `ahmia.fi/search/?q=%s`, `pastebin.com/search?q=%s` */
  { "DARK_WEB_MONITOR", "text" },
  /* maritime_world2.c:64 `api/v0/vessel_find?api-key=%s&name=%s`; :3 "a vessel name, IMO, or MMSI" */
  { "DATALASTIC_VESSEL", "vessel" },
  /* collectors/sources/data_extractor.c:6-7,178 "Entity = free text; pure-compute POSIX-regex extraction of emails/IPv4/urls/domains/..."; `const char *text = ctx->entity;` (local extraction, no network — not a search) */
  { "DATA_EXTRACTOR", "text" },
  /* collectors/sources/misc_world.c:62 `dblp.org/search/publ/api?q=%s&format=json&h=20` */
  { "DBLP_SEARCH", "text" },
  /* wikimedia_world.c:231 `lookup.dbpedia.org/api/search?query=%s` (full-text lookup) */
  { "DBPEDIA", "text" },
  /* collectors/sources/dehashed_search.c:29-55 detect_type (email '@', IP, phone digits, domain '.', name ' ') → l.106 `api.dehashed.com/search?query=%s:%s` */
  { "DEHASHED_SEARCH", "person,domain_ip,email,phone" },
  /* collectors/sources/country_opendata.c:20,63 entity (keyword) → CKAN `%s/api/3/action/package_search?q=%s&rows=20` */
  { "DE_GOVDATA", "text" },
  /* country_extras.c:21-23 digits extracted, "entity must be a German postal code"; :30 `Localities?postalCode=%s` */
  { "DE_POSTAL", "place" },
  /* collectors/sources/mar_digitraffic_ais_vessel_lookup.c:3,45-56 "ctx->entity = a 9-digit MMSI"; digits only -> `"https://meri.digitraffic.fi/api/ais/v1/vessels/%s", mmsi` */
  { "DIGITRAFFIC_AIS_VESSEL", "vessel" },
  /* collectors/sources/country_world3.c:2,16-23 "Denmark address search (keyless DAWA)"; `"https://api.dataforsyningen.dk/adresser?q=%s&per_side=10&struktur=mini&srid=4326"` */
  { "DK_ADDRESS", "place" },
  /* collectors/sources/reg_dk_cvr.c:2-3,77 "entity = company name, VAT number, or address"; `cvrapi.dk/api?search=%s&country=dk` */
  { "DK_CVR", "company,place" },
  /* soc_supplychain.c:339 `if (!looks_like_domain(dom)) return 0`; :352 `dnstwister.report/api/fuzz/%s` */
  { "DNSTWISTER_TYPOSQUAT", "domain_ip" },
  /* dns_records.c:3 "ctx->entity = a domain"; :53 `const char *domain = ctx->entity` */
  { "DNS_RECORDS", "domain_ip" },
  /* academic_world.c:853 `doaj.org/api/search/articles/%s?pageSize=25` (article search query in path) */
  { "DOAJ_ARTICLES", "text" },
  /* collectors/sources/packages_world.c:220 `hub.docker.com/v2/search/repositories/?query=%s` */
  { "DOCKERHUB", "text" },
  /* collectors/sources/document_analyzer.c:3,272-283 only `http://`/`https://` image URL (→ OCR/QR `read-qr-code/?fileurl=%s`) or local file path yield data; hashes emit nothing */
  { "DOCUMENT_ANALYZER", "domain_ip" },
  /* collectors/sources/cyi_doh_adguard.c:29,50 domain-shape check → `dns.adguard-dns.com/resolve?name=%s&type=A` */
  { "DOH_ADGUARD", "domain_ip" },
  /* dns_world.c:4 "ctx->entity = a hostname"; :135 "entity not a hostname, skipping"; :106 `%s?name=%s&type=%s` */
  { "DOH_RESOLVE", "domain_ip" },
  /* collectors/sources/domain_age.c:6,361-363 "ctx->entity = a domain"; `char *domain = extract_domain(input);` -> :101 `"https://rdap.org/domain/%s"` */
  { "DOMAIN_AGE", "domain_ip" },
  /* collectors/sources/domain_history.c:361-363 `domain = extract_domain(input)` → l.101 `rdap.org/domain/%s` */
  { "DOMAIN_HISTORY", "domain_ip" },
  /* collectors/sources/whois_lookup.c:5,24-28 "ctx->entity = a domain"; `"https://rdap.org/domain/%s", domain` */
  { "DOMAIN_WHOIS", "domain_ip" },
  /* collectors/sources/soc_supplychain.c:191-203 `packages/{ecosystem}/lookup?ecosystem=%s&name=%s` with the entity as the package name (whitespace refused); measured 2026-12-13 (--run): lodash -> stored=3; zqxjv8kw3plm -> 0 */
  { "ECOSYSTEMS_PACKAGE", "package" },
  /* collectors/sources/reg2_latam_tax.c:145-154 `if (lt_digits(q, ruc, ...) != 13) return 0; / * RUC is 13 digits * /` -> `...obtenerPorNumerosRuc?&ruc=%s` */
  { "EC_SRI_RUC", "company" },
  /* collectors/sources/reg_ee_ariregister.c:4-6,114-121 `"https://ariregister.rik.ee/est/api/autocomplete?q=%s"` "candidates for a company name or 8-digit registry code" */
  { "EE_ARIREGISTER", "company" },
  /* collectors/sources/geo_world2.c:104-105 "entity must be 'lat,lon'" → l.66 `open-elevation.com/api/v1/lookup?locations=%.6f,%.6f` */
  { "ELEVATION_LOOKUP", "place" },
  /* collectors/sources/contact_world.c:18-22 `"https://emailrep.io/%s"` (header :2 "email/phone enrichment"; EmailRep takes an email) */
  { "EMAILREP_LOOKUP", "email" },
  /* theharvester.c:7 "ctx->entity = a domain"; :179 `google.com/search?q=site:%s+OR+@%s`, :188 `crt.sh/?q=%%.%s` */
  { "EMAIL_HARVESTER", "domain_ip" },
  /* collectors/sources/mar_emodnet_depth_sample.c:32 `jo_parse_coord(ctx->entity, &lat, &lon)` → `depth_sample?geom=POINT(lon lat)` */
  { "EMODNET_DEPTH_SAMPLE", "place" },
  /* collectors/sources/corp_reviews.c:38 `en-hyouban.com/search/?word=%s`; header l.2-3 "On-demand company pivot (entity = company name)" */
  { "EN_LIGHTHOUSE", "company" },
  /* patents_world.c:140 `published-data/search?q=ti%%3D%s` (title keyword CQL) */
  { "EPO_OPS", "text" },
  /* collectors/sources/reg_es_borme.c:2,41 "entity = company / person / administrator name" → `boe.es/buscar/borme.php?...&dato[0]=%s` */
  { "ES_BORME", "person,company" },
  /* collectors/sources/crypto_world3.c:19-21 `api.ethplorer.io/getAddressInfo/%s?apiKey=freekey` (ETH address); measured 2026-12-13 (--run): 0xd8dA6BF26964aF9D7eEd9e03E53415D37aA96045 -> stored=1; zqxjv8kw3plm -> 0 */
  { "ETHPLORER_ADDR", "crypto" },
  /* collectors/sources/crypto_world.c:411-416 `eth.blockscout.com/api/v2/addresses/%s` (ETH address); measured 2026-12-13 (--run): 0xd8dA6BF26964aF9D7eEd9e03E53415D37aA96045 -> stored=1; zqxjv8kw3plm -> 0 */
  { "ETH_BLOCKSCOUT", "crypto" },
  /* collectors/feed/generated/world_reg_europe.c:2-3,169,194 "entity = company / person / court-party name"; per-registry templates e.g. `zefix.ch/en/search/entity/list?name=%s`, `kvk.nl/zoeken/?handelsnaam=%s`, anchors filtered on entity */
  { "EUROPE_REGISTRY", "person,company" },
  /* collectors/sources/econ_world.c:204-210 `.../statistics/1.0/data/%s?format=JSON`, entity = dataset code; measured 2026-12-13 (--run): tps00001 -> stored=581; zqxjv8kw3plm -> 0 */
  { "EUROSTAT", "identifier" },
  /* collectors/sources/sanctions_world.c:2-3,16,546,671 "ctx->entity = a person or company name"; bulk list scanned "for records whose name text contains ctx->entity (case-insensitive substring)" */
  { "EU_SANCTIONS", "person,company" },
  /* transparency_world.c:120 `search.do?action=search&searchType=simpleSearch&name=%s` (registered organisation name) */
  { "EU_TRANSPARENCY", "company" },
  /* collectors/sources/exif_extractor.c:117-123 `if (!url || strncmp(url, "http", 4) != 0) … "entity is not an image URL"`; GETs the entity URL directly */
  { "EXIF_EXTRACTOR", "domain_ip" },
  /* vehicles_world.c:181-182 `faa_nnumber_ok(q)` else "entity is not an N-number"; :191 `NNumberResult?NNumbertxt=%s` */
  { "FAA_REGISTRY", "aircraft" },
  /* collectors/sources/sanctions_world2.c:19-21 `"https://api.fbi.gov/@wanted?pageSize=20&title=%s"` (header :2-6 "wanted-person lookups ... title=<name>") */
  { "FBI_WANTED", "person" },
  /* collectors/sources/us_world.c:18-21 `"https://www.federalregister.gov/api/v1/documents.json?conditions[term]=%s"` */
  { "FEDERAL_REGISTER", "text" },
  /* collectors/sources/soc_news_media.c:231 `cloud.feedly.com/v3/search/feeds?query=%s`; l.19 "entity pivot: keyword or domain" */
  { "FEEDLY_FEED_SEARCH", "domain_ip,text" },
  /* collectors/sources/finance_world2.c:2-3,71 "pivot on ctx->entity (a company name or ticker)"; `finnhub.io/api/v1/search?q=%s` (symbol search) */
  { "FINNHUB_SEARCH", "company" },
  /* collectors/sources/country_opendata2.c:19,63 entity (keyword) → CKAN `%s/api/3/action/package_search?q=%s&rows=20` */
  { "FI_OPENDATA", "text" },
  /* reg_fi_prh.c:180 `opendata-ytj-api/v3/companies?name=%s` */
  { "FI_PRH", "company" },
  /* collectors/sources/flight_tracker.c:111-115 `is_icao24 = (len == 6) && isxdigit` → l.34 `opensky-network.org/api/states/all?icao24=%s` */
  { "FLIGHT_TRACKER", "aircraft" },
  /* collectors/sources/fr_world.c:20 `api-adresse.data.gouv.fr/search/?q=%s` (Base Adresse Nationale geocoder) */
  { "FR_ADDRESS_BAN", "place" },
  /* collectors/sources/fr_world.c:69 `.../datasets/annonces-commerciales/records?q=%s` (full-text over commercial-registry notices) */
  { "FR_BODACC", "company,text" },
  /* collectors/sources/fr_world.c:113 `data.gouv.fr/api/1/datasets/?q=%s` */
  { "FR_DATAGOUV", "text" },
  /* collectors/sources/reg_fr_recherche.c:4,128 "ctx->entity = company name (or SIREN)"; `recherche-entreprises.api.gouv.fr/search?q=%s` */
  { "FR_ENTREPRISES", "company" },
  /* collectors/sources/attacksurface_world.c:94-96 `"https://fullhunt.io/api/v1/domain/%s/details"` */
  { "FULLHUNT_DOMAIN", "domain_ip" },
  /* collectors/sources/corp_lifecycle.c:3,10,335-339 "keyed on a company/domain … insolvency notices matching the entity"; `thegazette.co.uk/insolvency/notice/data.feed?text=%s` */
  { "GAZETTE_INSOLVENCY", "company,text" },
  /* gazette_world.c:2-3 "entity = person / company / court-party name"; :51 `thegazette.co.uk/all-notices/notice/data.json?text=%s`, :64 `bodacc.fr/...?q=%s` */
  { "GAZETTE_WORLD", "person,company,text" },
  /* collectors/sources/biodiversity_world.c:85-90 `"https://api.gbif.org/v1/occurrence/search?q=%s&has_coordinate=true&limit=%d"` (header :3 "species name, scientific name, place or free text") */
  { "GBIF_OCCURRENCE", "text" },
  /* collectors/sources/gbizinfo.c:2-3,86-100 13-digit corporate number → `hojin/v1/hojin/%s`, else `hojin/v1/hojin?name=%s` */
  { "GBIZINFO", "company" },
  /* collectors/sources/gdelt_world.c:172-173 `"https://api.gdeltproject.org/api/v2/doc/doc?query=%s&mode=artlist"` */
  { "GDELT_DOC", "text" },
  /* collectors/sources/gdelt_world.c:150-151 `"https://api.gdeltproject.org/api/v2/geo/geo?query=%s&mode=pointdata&format=geojson"` (keyword query, returns locations) */
  { "GDELT_GEO", "text" },
  /* collectors/sources/media_world.c:93-95 `api.gdeltproject.org/api/v2/tv/tv?query=%s%20market%3A%22National%22` */
  { "GDELT_TV", "text" },
  /* mar_gebco_bathymetry.c:35 `if (!jo_parse_coord(ctx->entity, &qlat, &qlon)) return 0`; :39 `gebco2020?locations=%.6f,%.6f` */
  { "GEBCO_BATHYMETRY", "place" },
  /* collectors/sources/misc_world.c:173 `api.genderize.io/?name=%s` (personal name) */
  { "GENDERIZE", "person" },
  /* collectors/sources/geocoding.c:5,137,29 "ctx->entity = a location query"; `"https://nominatim.openstreetmap.org/search?q=%s&format=json&addressdetails=1&limit=5"` */
  { "GEOCODING", "place" },
  /* collectors/sources/global_geonames.c:2,102 "entity = place name"; `api.geonames.org/searchJSON?q=%s` */
  { "GEONAMES", "place" },
  /* collectors/sources/gov_money.c:224 `p-portal.go.jp/pps-web-biz/UAA01/OAA0101?keyword=%s` */
  { "GEPS_PROCUREMENT", "text" },
  /* collectors/sources/soc_forges.c:25,337-343 "(entity pivot: keyword)"; `jo_looks_like_keyword(q)` → `gitea.com/api/v1/repos/search?q=%s` */
  { "GITEA_REPO_SEARCH", "text" },
  /* collectors/sources/code_search.c:7 "Entity = keyword"; :44 `"https://api.github.com/search/code?q=%s"`, :95 `search/repositories?q=%s`, :144 `gitlab ... search=%s` */
  { "GITHUB_CODE_SEARCH", "text" },
  /* collectors/sources/osint_extras.c:86-90 `snprintf(q, ..., "author-email:%s", raw)` -> `"https://api.github.com/search/commits?q=%s"` */
  { "GITHUB_COMMITS_BY_EMAIL", "email" },
  /* code_world2.c:31 `api.github.com/search/repositories?q=%s` */
  { "GITHUB_REPO_SEARCH", "text" },
  /* collectors/sources/people_world.c:160,172 `api.github.com/users/%s` (username) + `api.github.com/search/users?q=%s` ("login/name/bio matches") */
  { "GITHUB_USER", "person,text" },
  /* code_world2.c:77 `gitlab.com/api/v4/projects?search=%s` */
  { "GITLAB_PROJECT_SEARCH", "text" },
  /* collectors/sources/bo_world.c:121 `api.gleif.org/api/v1/lei-records?filter[entity.legalName]=%s` */
  { "GLEIF_LEI", "company" },
  /* collectors/sources/bo_world.c:213 `lei-records?filter[entity.legalName]=%s` then `lei-records/%s/%s` parents */
  { "GLEIF_RELATIONS", "company" },
  /* collectors/sources/news_world2.c:2,76 `gnews.io/api/v4/search?q=%s` */
  { "GNEWS_SEARCH", "text" },
  /* collectors/sources/media_world.c:278 `googleapis.com/books/v1/volumes?q=%s` */
  { "GOOGLE_BOOKS", "text" },
  /* collectors/sources/people_research.c:24-27 `maps.googleapis.com/maps/api/place/textsearch/json?query=%s` (Places Text Search free-text query) */
  { "GOOGLE_PLACES", "place,text" },
  /* collectors/sources/soc_news_media.c:373 `gpodder.net/search.json?q=%s` */
  { "GPODDER_SEARCH", "text" },
  /* collectors/sources/people_world.c:370-387 `if (!strchr(q, '@')) ... "entity is not an email, skipping"`; md5(email) → `en.gravatar.com/%s.json` */
  { "GRAVATAR_GLOBAL", "email" },
  /* collectors/sources/netintel_world2.c:38-40 `"https://api.greynoise.io/v3/community/%s"` (GreyNoise community API takes an IP) */
  { "GREYNOISE_COMMUNITY", "domain_ip" },
  /* collectors/sources/reg_gr_gemi.c:2-3,27-35 "entity = company / person name or GEMI/AFM number"; `"https://publicity.businessportal.gr/company-search?query=%s"` */
  { "GR_GEMI", "person,company" },
  /* collectors/sources/soc_news_media.c:72 `content.guardianapis.com/search?q=%s` */
  { "GUARDIAN_CONTENT_SEARCH", "text" },
  /* collectors/sources/reg_gulf.c:3,51 "ctx->entity = company / trade name / registration number" → e.g. `searchbytradename.aspx?name=%s` */
  { "GULF_REGISTRY", "company" },
  /* collectors/sources/research_world2.c:80-82 `"https://hn.algolia.com/api/v1/search?query=%s&hitsPerPage=20"` */
  { "HACKERNEWS_SEARCH", "text" },
  /* collectors/sources/domains_world.c:2,317 "entity = a domain name"; `api.hackertarget.com/hostsearch/?q=%s` */
  { "HACKERTARGET", "domain_ip" },
  /* collectors/sources/aviation_world.c:282-297 hex or "registration or callsign" resolved to hex → `hexdb.io/api/v1/aircraft/%s` */
  { "HEXDB_AIRCRAFT", "aircraft" },
  /* collectors/sources/soc_package_search.c:310-330 `jo_looks_like_keyword(q)`; `"https://hex.pm/api/packages?search=%s&page=%d"` */
  { "HEXPM_PACKAGE_SEARCH", "text" },
  /* collectors/sources/reverse_whois.c:5-6 "ctx->entity = a registrant name / organization / email"; :84 `"https://viewdns.info/reversewhois/?q=%s"`; :131 `if (strchr(query, '@'))` email vs name/org search terms */
  { "HISTORICAL_WHOIS", "person,company,email" },
  /* collectors/sources/domain_world2.c:20-24 `"https://host.io/api/full/%s?token=%s"` (header :5 "host.io/api/full/<domain>") */
  { "HOST_IO_FULL", "domain_ip" },
  /* collectors/sources/reg_eu_more.c:179-184 `if (alldig && len == 11) ... subjekt?oib=%s` else `subjekt?tvrtka_naziv=%s` (company name or 11-digit OIB) */
  { "HR_SUDREG", "company" },
  /* infra_sensing.c:63 `api.hunter.io/v2/domain-search?domain=%s` */
  { "HUNTER_IO", "domain_ip" },
  /* collectors/sources/reg_eu_more.c:246 `https://www.e-cegjegyzek.hu/?cegnev=%s` (cegnev = company name) */
  { "HU_COMPANIES", "company" },
  /* collectors/sources/aid_world.c:160-167 "pivot on publisher organization, which is the field the entity (a company/agency name) actually maps to"; `package_search?fq=organization:%s` (slugified) */
  { "IATI_REGISTRY", "company" },
  /* collectors/sources/global_icij.c:2-3,21-28 "entity = person/company name"; `"https://offshoreleaks.icij.org/search?q=%s&e=Entities"` */
  { "ICIJ_OFFSHORE", "person,company" },
  /* reg_ie_cro.c:140 `services.cro.ie/cws/companies?company_name=%s` */
  { "IE_CRO", "company" },
  /* collectors/sources/country_opendata.c:20,63 entity (keyword) → CKAN `%s/api/3/action/package_search?q=%s&rows=20` */
  { "IE_OPENDATA", "text" },
  /* collectors/sources/reg_il_data.c:7-8,137 "free-text q=<entity> against the companies resource"; `datastore_search?resource_id=%s&q=%s` */
  { "IL_COMPANIES", "company,text" },
  /* collectors/sources/econ_world.c:133-138 `www.imf.org/external/datamapper/api/v1/%s`, entity = indicator code; measured 2026-12-13 (--run): NGDP_RPCH -> stored=229; zqxjv8kw3plm -> 0 */
  { "IMF_DATA", "identifier" },
  /* maritime_world.c:86 `gisis.imo.org/Public/SHIPS/Search.aspx?keywords=%s` (ship search) */
  { "IMO_GISIS", "vessel" },
  /* collectors/sources/biodiversity_world.c:139-144 `"https://api.inaturalist.org/v1/observations?q=%s&per_page=%d"` */
  { "INATURALIST", "text" },
  /* collectors/sources/corp_registry.c:~19-30 accepts only 13-digit 法人番号 or T+13 登録番号 (`if (dig && n == 13) ... else if (e[0]=='T' ... n == 14) ... else "entity not a 法人番号/登録番号"`) -> `".../1/num?id=%s&number=%s"` */
  { "INVOICE_REGISTRY", "company" },
  /* collectors/sources/reg_in_mca.c:2,102-121 "entity = company name"; `"https://api.data.gov.in/resource/%s?...&filters[company_name]=%s"` */
  { "IN_MCA", "company" },
  /* collectors/sources/ioc_lookup.c:70-77 "ip / domain / url → ThreatFox" `search_term` (hashes → l.55 hashlookup) */
  { "IOC_LOOKUP", "domain_ip" },
  /* infra_world.c:578 `if (!is_ip) ... entity not an IP`; ip-api.com/json/<ip> */
  { "IPAPI_GLOBAL", "domain_ip" },
  /* collectors/sources/domain_world2.c:101-105 `"https://ipinfo.io/%s?token=%s"` (IP lookup) */
  { "IPINFO_LOOKUP", "domain_ip" },
  /* collectors/sources/ipthreat_world2.c:63-67 `"https://ipqualityscore.com/api/json/ip/%s/%s", k, enc` (IP) */
  { "IPQUALITYSCORE_IP", "domain_ip" },
  /* collectors/sources/cyi_ipquery_ip.c:60,63 `if (!looks_like_ip(q)) return 0;` → `https://api.ipquery.io/%s` */
  { "IPQUERY_IP", "domain_ip" },
  /* ip_geolocation.c:3 "ctx->entity = an IP/host"; :45 ip-api.com/json/<entity> */
  { "IP_GEOLOCATION", "domain_ip" },
  /* cyi_ip_guide.c:25 looks_like_ip; :53 `ip.guide/%s` */
  { "IP_GUIDE", "domain_ip" },
  /* collectors/sources/ip_reputation.c:2,237-246 "ctx->entity = an IP"; `inet_pton(AF_INET/AF_INET6, ip, …)` else return 0 → `abuseipdb.com/api/v2/check?ipAddress=%s` */
  { "IP_REPUTATION", "domain_ip" },
  /* collectors/sources/cyi_irr_explorer_prefix.c:172-179 `if (!looks_like_ip_or_cidr(q)) return 0;` -> `"https://irrexplorer.nlnog.net/api/prefixes/prefix/%s"` */
  { "IRR_EXPLORER_PREFIX", "domain_ip" },
  /* collectors/sources/corp_markets_media.c:83-87 `"https://itp.ne.jp/keyword/?keyword=%s"` business-directory keyword search (desc :129 "Business ... directory by name/address/phone") */
  { "ITOWNPAGE", "company,text" },
  /* collectors/sources/soc_news_media.c:302 `itunes.apple.com/search?term=%s&entity=podcast` */
  { "ITUNES_PODCAST_SEARCH", "text" },
  /* collectors/sources/country_opendata.c:20,63 entity (keyword) → CKAN `%s/api/3/action/package_search?q=%s&rows=20` */
  { "IT_OPENDATA", "text" },
  /* collectors/sources/gov_money.c:26 `api.jgrants-portal.go.jp/exp/v1/public/subsidies?keyword=%s` */
  { "JGRANTS", "text" },
  /* collectors/sources/jp_corpus_lookup.c:8-21,577-591 local corpus full-text search `WHERE intel_items_fts MATCH @q` with `fts_query_expr(entity)` (comment: entity may be IP/email/URL/domain/word — any token) */
  { "JP_CORPUS_LOOKUP", "text" },
  /* collectors/sources/jp_world2.c:23-25 "entity must be a 7-digit postal code" → `zipcloud.ibsnet.co.jp/api/search?zipcode=%s` */
  { "JP_POSTAL", "place" },
  /* collectors/sources/people_finder.c:456-460 `"https://kaken.nii.ac.jp/opensearch/?qm=%s"` (qm = researcher-name param); comment :403-404 "KAKEN/CINII/RESEARCHMAP are researcher (person) pivots" */
  { "KAKEN", "person" },
  /* collectors/sources/reg_kr_dart.c:142-150 8-digit corp_code → `company.json?...&corp_code=%s`, else l.13 list filtered on corp_name */
  { "KR_DART", "company" },
  /* reg_latam2.c:3-4 "ctx->entity = a company / person / tax-id name"; :46 `busquedaDenominacion.xhtml?q=%s`, :69 `busqueda-de-personas-juridicas?q=%s`, :59 `Buscar?texto=%s` */
  { "LATAM2_REGISTRY", "person,company,text" },
  /* collectors/feed/generated/world_reg_latam.c:2-4 "ctx->entity = a person / company / tax-id / party name"; :41-101 templates e.g. `"https://brasil.io/dataset/socios-brasil/empresa/?search=%s"`, `"https://www.jusbrasil.com.br/busca?q=%s"`, `".../busquedaDenominacion.xhtml?q=%s"` (generic search params */
  { "LATAM_REGISTRY", "person,company,text" },
  /* collectors/sources/legal_records.c:82 → l.28 `courtlistener.com/api/rest/v4/search/?q=%s&type=o` */
  { "LEGAL_SEARCH", "text" },
  /* collectors/sources/corp_identifiers.c:36-43 `name = ctx->entity` → `api.gleif.org/api/v1/lei-records?filter[entity.legalName]=%s` */
  { "LEI_SEARCH", "company" },
  /* patents_world.c:232 `{"query":{"match":{"invention_title":"%s"}}}` (title keyword match) */
  { "LENS_PATENTS", "text" },
  /* collectors/sources/global_littlesis.c:2,82 "entity = person or org" → `littlesis.org/api/entities/search?q=%s` */
  { "LITTLESIS", "person,company" },
  /* collectors/sources/gov_money.c:238 `geps.go.jp/bizportal/searchKoukoku?keyword=%s` */
  { "LOCAL_TENDERS", "text" },
  /* collectors/sources/reg_eu_more.c:256 `rekvizitai.vz.lt/en/search/?q=%s` company listing search; header l.3 "ctx->entity = company name" */
  { "LT_REGISTRAI", "company" },
  /* collectors/sources/reg_eu_more.c:261 `...DisplayConsultDocumentsActionNotSecured.action?fileNumber=&companyName=%s` */
  { "LU_LBR", "company" },
  /* collectors/sources/virustotal.c:7 "ctx->entity = ip / url / hash / domain"; :87 `/api/v3/urls/%s`, :131 `/api/v3/domains/%s`, :163 `/api/v3/ip_addresses/%s` (also file hashes :195); :237 `if (strchr(e, '@')) return 0;` */
  { "MALWARE_ANALYSIS", "domain_ip" },
  /* collectors/sources/people_finder.c:484-488 `"https://www.e-mansion.co.jp/bbs/search/?word=%s"` forum keyword search; comment :405 "Place/residential sources (MANSION_COMMUNITY ...)" */
  { "MANSION_COMMUNITY", "place,text" },
  /* collectors/sources/mar_marine_regions_by_coord.c:3,43-47 `if (!jo_parse_coord(ctx->entity, &qlat, &qlon)) return 0;` → `getGazetteerRecordsByLatLong.json/%.6f/%.6f/` */
  { "MARINE_REGIONS_BY_COORD", "place" },
  /* collectors/sources/people_world.c:309 `mastodon.social/api/v2/search?q=%s&type=accounts` (account search by name/handle) */
  { "MASTODON_SEARCH", "person,text" },
  /* collectors/sources/soc_package_search.c:80-87 `jo_looks_like_keyword(q)`; `"https://search.maven.org/solrsearch/select?q=%s&rows=20&wt=json"` */
  { "MAVEN_CENTRAL_SEARCH", "text" },
  /* global_mediacloud.c:3 "(person / company / any term)"; :95 `api/search/story-list?q=%s` (news full-text) */
  { "MEDIACLOUD", "person,company,text" },
  /* collectors/sources/news_world2.c:2,102 `api.mediastack.com/v1/news?access_key=%s&keywords=%s` */
  { "MEDIASTACK_SEARCH", "text" },
  /* collectors/feed/generated/world_reg_mena.c:3 "Entity pivot (company / person / trade-name)"; e.g. l.53 `searchbytradename.aspx?name=%s` */
  { "MENA_REGISTRY", "person,company" },
  /* collectors/sources/mar_metno_ocean_forecast.c:3,46 "ctx->entity = \"lat,lon\""; `if (!jo_parse_coord(ctx->entity, &qlat, &qlon)) return 0;` */
  { "METNO_OCEAN_FORECAST", "place" },
  /* collectors/sources/corp_registry.c:~80-84 `"https://www.minpaku.mlit.go.jp/minpakuSearch/?keyword=%s"` generic keyword search */
  { "MINPAKU_REGISTRY", "text" },
  /* collectors/sources/osint_extras.c:175-177 `"https://musicbrainz.org/ws/2/artist?query=%s"` artist-name search (artist = person or group) */
  { "MUSICBRAINZ", "person,text" },
  /* collectors/sources/misc_world.c:139 `api.nationalize.io/?name=%s` (personal name) */
  { "NATIONALIZE", "person" },
  /* collectors/sources/news_world2.c:2,51 "pivot on ctx->entity (keyword)"; `newsapi.org/v2/everything?q=%s` */
  { "NEWSAPI_SEARCH", "text" },
  /* collectors/sources/news_aggregator.c:3-4,221,31,94 "ctx->entity = a keyword/entity"; GDELT `doc/doc?query=%s`, NewsAPI `everything?q=%s` */
  { "NEWS_AGGREGATOR", "text" },
  /* collectors/sources/news_archive.c:3-4,31,98 "ctx->entity = a keyword/entity"; `".../api/v2/doc/doc?query=%s"`, `"https://newsapi.org/v2/everything?q=%s"` */
  { "NEWS_ARCHIVE", "text" },
  /* collectors/sources/grants_world.c:102-116 entity JSON-escaped into POST body `{"criteria":{"text_search":{...,"search_field":"projecttitle","search_text":"%s"}}}` */
  { "NIH_REPORTER", "text" },
  /* country_extras.c:78 `api.pdok.nl/bzk/locatieserver/search/v3_1/free?q=%s` (PDOK address locator) */
  { "NL_ADDRESS", "place" },
  /* collectors/sources/reg_eu_more.c:91-96 `zoeken?kvkNummer=%s` (8 digits) else `zoeken?naam=%s` */
  { "NL_KVK", "company" },
  /* collectors/sources/country_opendata.c:20,63 entity (keyword) → CKAN `%s/api/3/action/package_search?q=%s&rows=20` */
  { "NL_OPENDATA", "text" },
  /* collectors/sources/mar_noaa_coops_water_level.c:91-94 NOAA station id or `jo_parse_coord(q, &qlat, &qlon)` → nearest station */
  { "NOAA_COOPS_WATER_LEVEL", "place" },
  /* geodata_world.c:261 `nominatim.openstreetmap.org/search?q=%s&format=json` (free-text geocode) */
  { "NOMINATIM_GLOBAL", "place" },
  /* collectors/sources/country_geo2.c:128 `ws.geonorge.no/adresser/v1/sok?sok=%s` (address search) */
  { "NO_ADDRESS", "place" },
  /* collectors/sources/reg_no_brreg.c:2,116 "entity = company name"; `data.brreg.no/enhetsregisteret/api/enheter?navn=%s` */
  { "NO_BRREG", "company" },
  /* collectors/sources/packages_world.c:3,43 "a package name or author"; `registry.npmjs.org/-/v1/search?text=%s` (free-text search) */
  { "NPM_REGISTRY", "text" },
  /* collectors/sources/corp_registry.c:~92-96 `"https://www.npo-homepage.go.jp/npoportal/search?keyword=%s"` NPO-corporation registry keyword search; header :2 "Entity pivot (company name ...)" */
  { "NPO_PORTAL", "company,text" },
  /* collectors/sources/grants_world.c:210 `api.nsf.gov/services/v1/awards.json?keyword=%s` */
  { "NSF_AWARDS", "text" },
  /* collectors/sources/soc_package_search.c:165-172 `jo_looks_like_keyword(q)`; `"https://azuresearch-usnc.nuget.org/query?q=%s&take=20"` */
  { "NUGET_PACKAGE_SEARCH", "text" },
  /* collectors/sources/contact_world.c:53-57 `"https://apilayer.net/api/validate?access_key=%s&number=%s"` */
  { "NUMVERIFY_PHONE", "phone" },
  /* collectors/sources/vuln_world.c:138-142 `cves/2.0?cveId=%s` for CVE ids, else `cves/2.0?keywordSearch=%s` */
  { "NVD_CVE", "text" },
  /* collectors/sources/weather_world.c:175 `ww_geocode(ctx, q, "nws", "US", ...)` → l.41 `geocoding-api.open-meteo.com/v1/search?name=%s` (place name) */
  { "NWS_US", "place" },
  /* collectors/sources/reg_nz_companies.c:3,112-125 "Entity pivot: company name or NZBN/company number"; `NZ_BASE "/companies/app/ui/pages/companies/search?q=%s&mode=standard"` */
  { "NZ_COMPANIES", "company" },
  /* collectors/sources/aid_world.c:204-205,250 fixed `api.hpc.tools/v2/public/plan` filtered by `aid_stristr(name, q) || aid_stristr(ctry, q)` (substring on plan name / country) */
  { "OCHA_FTS", "place,text" },
  /* collectors/sources/soc_video_search.c:294-299 `jo_looks_like_keyword(q)` → `lighthouse.odysee.tv/search?s=%s&size=20` */
  { "ODYSEE_SEARCH", "text" },
  /* collectors/sources/crypto_world.c:248-256 scans OFAC SDN.CSV for the entity as a whole crypto-address token; measured 2026-12-13 (--run): 0x098B716B8Aaf21512996dC57EB0615e2383E2f96 (Lazarus) -> stored=1; non-sanctioned address -> 0; zqxjv8kw3plm -> 0 */
  { "OFAC_CRYPTO", "crypto" },
  /* collectors/sources/sanctions_world.c:2-3,16,531,671 "ctx->entity = a person or company name"; bulk list scanned "for records whose name text contains ctx->entity (case-insensitive substring)" */
  { "OFAC_SDN", "person,company" },
  /* collectors/sources/attacksurface_world.c:78-80 `"https://www.onyphe.io/api/v2/summary/ip/%s"` */
  { "ONYPHE_SUMMARY", "domain_ip" },
  /* collectors/sources/global_openalex.c:6-9,180,184-190 `works?search=%s` for any entity; person-shaped (space, no digits/@) also `authors?search=%s` */
  { "OPENALEX", "person,text" },
  /* airquality_world.c:186 `v3/locations?limit=50&order_by=id&city=%s`; :216 v2 `measurements?...&city=%s` */
  { "OPENAQ_GLOBAL", "place" },
  /* geopremium_world.c:64 `api.opencagedata.com/geocode/v1/json?q=%s` (forward geocode) */
  { "OPENCAGE_GEOCODE", "place" },
  /* academic_world.c:976 `if (!ac_looks_like_doi(q)) ... entity is not a DOI, honest empty`; :993 `metadata/doi:%s` */
  { "OPENCITATIONS", "document" },
  /* corporate_world2.c:3 "ctx->entity (a company name)"; :26 `v0.4/companies/search?q=%s` */
  { "OPENCORPORATES", "company" },
  /* collectors/sources/opendata_ckan.c:180 `%s/api/3/action/package_search?q=%s&rows=%d` */
  { "OPENDATA_CKAN", "text" },
  /* opendata_socrata.c:111 `api/catalog/v1?q=%s&domains=%s&limit=5` (dataset catalog keyword search) */
  { "OPENDATA_SOCRATA", "text" },
  /* academic_world.c:489 `openlibrary.org/search.json?q=%s` */
  { "OPENLIBRARY", "text" },
  /* airquality_world.c:383 `if (!q || !aq_parse_latlon(q,...))` → not a coordinate, nothing emitted; :392 `air-quality?latitude=%.5f&longitude=%.5f` */
  { "OPENMETEO_AQ", "place" },
  /* collectors/sources/weather_world.c:82 `ww_geocode(ctx, q, "openmeteo", ...)` → l.41 `geocoding-api.open-meteo.com/v1/search?name=%s` */
  { "OPENMETEO_GLOBAL", "place" },
  /* collectors/sources/bo_world.c:321 `register.openownership.org/search.json?q=%s`; l.271 result `type` "entity / person" */
  { "OPENOWNERSHIP", "person,company" },
  /* collectors/sources/sanctions_world2.c:70-73 `"https://api.opensanctions.org/search/default?q=%s"` (header :3 "ctx->entity (a person or org name)") */
  { "OPENSANCTIONS", "person,company" },
  /* transparency_world.c:331 `api/?method=getOrgs&org=%s` */
  { "OPENSECRETS", "company" },
  /* collectors/sources/aviation_world2.c:120-122 `if (strcmp(kind, "hex") != 0) return 0;` → `states/all?icao24=%s` */
  { "OPENSKY_STATES", "aircraft" },
  /* osint_extras2.c:206 `api.openverse.org/v1/images/?q=%s` */
  { "OPENVERSE", "text" },
  /* collectors/sources/corp_reviews.c:26 `openwork.jp/company_list.php?keyword=%s` */
  { "OPENWORK", "company" },
  /* academic_world.c:606 `pub.orcid.org/v3.0/expanded-search/?q=%s`; :588 comment "researchers by name" */
  { "ORCID_SEARCH", "person,text" },
  /* collectors/sources/aviation_world.c:6-8,180-197 fixed airports.csv filtered by `oa_match(f, nf, q)` — "ICAO/IATA/GPS/local code, ident, or name matches the entity" (airport) */
  { "OURAIRPORTS", "place" },
  /* geodata_world.c:6-8 Overpass QL for elements whose name/name:en/int_name matches the entity; :166 `api/interpreter?data=%s` */
  { "OVERPASS_GLOBAL", "place" },
  /* collectors/sources/packages_world.c:186 `packagist.org/search.json?q=%s&per_page=20` */
  { "PACKAGIST", "text" },
  /* vehicles_world.c:120-127 comment "accepts a ship IMO or name"; `inspection-search?query=%s` */
  { "PARIS_MOU_PSC", "vessel" },
  /* collectors/sources/pastebin_monitor.c:6 "ctx->entity = an email/keyword"; :39 `"https://psbdmp.ws/api/v3/search/%s"`, :71 `"https://grep.app/api/search?q=%s"` */
  { "PASTE_SITE_SEARCH", "email,text" },
  /* patents_world.c:91 `{"_text_any":{"patent_title":"%s"}}` (title keyword) */
  { "PATENTSVIEW", "text" },
  /* collectors/sources/patent_search.c:30-40 `{"_text_any":{"patent_title": q}}` → `search.patentsview.org/api/v1/patent/?q=%s` (title keywords) */
  { "PATENT_SEARCH", "text" },
  /* pdf_analyzer.c:50 `const char *url = ctx->entity` (fetches a PDF URL; non-PDF → honest empty) */
  { "PDF_ANALYZER", "domain_ip" },
  /* collectors/sources/cyi_pdns_mnemonic.c:71-73,242 `looks_like_domain` → `api.mnemonic.no/pdns/v3/%s` */
  { "PDNS_MNEMONIC", "domain_ip" },
  /* infra_world.c:421 `peeringdb.com/api/net?name_search=%s` (network/org name search; :588 "name_search accepts free text") */
  { "PEERINGDB_GLOBAL", "company,text" },
  /* collectors/sources/pep_watchlist.c:35 `api.opensanctions.org/search/default?q=%s&topics=role.pep` (PEP = person) */
  { "PEP_CHECK", "person,text" },
  /* collectors/sources/people_finder.c:335-360 person_run `const char *name = ctx->entity;` fanned into github/wikipedia/duckduckgo/officer searches/PEP/watchlist/court records/KAKEN/CiNii/researchmap */
  { "PERSON_SEARCH", "person" },
  /* collectors/sources/reg2_latam_tax.c:76-83 `if (lt_digits(q, ruc, ...) != 11) return 0; / * RUC is 11 digits * /` -> `"https://api.apis.net.pe/v1/ruc?numero=%s"` */
  { "PE_RUC_LOOKUP", "company" },
  /* collectors/sources/phone_intel.c:4,162,233-235,59,133 "entity-pivot services on a phone number"; digits extracted → `apilayer.net/api/validate?access_key=%s&number=%s` */
  { "PHONE_LOOKUP", "phone" },
  /* collectors/sources/phone_intel.c:4,241-243 `phone_run(ctx, sink, "PHONE_REPUTATION", …)`; `const char *phone = ctx->entity` */
  { "PHONE_REPUTATION", "phone" },
  /* collectors/sources/osint_extras.c:213-215 `"https://photon.komoot.io/api?q=%s&limit=10"` OSM geocoder (header :9 "OSM geocode") */
  { "PHOTON_GEOCODE", "place" },
  /* collectors/sources/aviation_world2.c:179-181 `api.planespotters.net/pub/photos/%s/%s` seg = reg|hex */
  { "PLANESPOTTERS", "aircraft" },
  /* collectors/sources/reg_pl_krs.c:99-107 10-digit KRS number → `api-krs.ms.gov.pl/api/krs/OdpisAktualny/%s` */
  { "PL_KRS", "company" },
  /* collectors/sources/reg2_taxid_pivots.c:65-76 `tp_digits(...) != 10` → `wl-api.mf.gov.pl/api/search/nip/%s` (10-digit NIP tax id) */
  { "PL_VAT_WHITELIST", "company" },
  /* collectors/sources/procurement_ocds.c:3-4,44-96 "keyless text-search endpoint"; e.g. `...OCDS/Search?stages=tender&keyword=%s`, `releases?search=%s`, `releases?text=%s` */
  { "PROCUREMENT_OCDS", "text" },
  /* collectors/sources/nonprofit_world.c:101-109 `"https://projects.propublica.org/nonprofits/api/v2/search.json?q=%s"` nonprofit-organization search (header :5-8 "One intel_item per matched organization (name, EIN ...)") */
  { "PROPUBLICA_NONPROFIT", "company" },
  /* collectors/sources/reg_eu_more.c:241 `rcbe.justica.gov.pt/Home/Pesquisar?termo=%s` beneficial-ownership register; header l.3 "ctx->entity = company name" */
  { "PT_RCBE", "company" },
  /* academic_world.c:384 `esearch.fcgi?db=pubmed&retmode=json&retmax=15&term=%s` */
  { "PUBMED", "text" },
  /* collectors/sources/ipthreat_world2.c:105-109 `"https://pulsedive.com/api/info.php?indicator=%s"` (header :2-3 "an IP or indicator"; Pulsedive indicators = IP/domain/URL) */
  { "PULSEDIVE_INDICATOR", "domain_ip" },
  /* collectors/sources/global_radiobrowser.c:2-3,100-104 "ctx->entity = a station name (default) or a country name"; `looks_like_country(q) ? "bycountry" : "byname"` -> `".../json/stations/%s/%s"` (country = place; station name fits no type) */
  { "RADIO_BROWSER", "place" },
  /* cyi_rdap_asn.c:99 `jo_parse_asn(ctx->entity)`; :103 `rdap.db.ripe.net/autnum/%lu` */
  { "RDAP_ASN", "domain_ip" },
  /* dns_world.c:204-205 `if (!dw_is_ip(ip)) ... entity not an IP`; :213 `rdap.arin.net/registry/ip/%s` */
  { "RDAP_IP", "domain_ip" },
  /* collectors/sources/global_rdap.c:24,84 domain-shape check → `rdap.org/domain/%s` */
  { "RDAP_LOOKUP", "domain_ip" },
  /* collectors/sources/research_world2.c:131-134 `"https://api.pullpush.io/reddit/search/submission/?q=%s&size=20&sort=desc"` */
  { "REDDIT_PULLPUSH", "text" },
  /* collectors/sources/aid_world.c:331,93 header "ctx->entity = an organisation, project, or country name"; `reports?appname=%s&query[value]=%s` (ReliefWeb free-text query) */
  { "RELIEFWEB", "text" },
  /* collectors/sources/people_finder.c:473-477 `"https://researchmap.jp/researchers?q=%s"` researcher search; comment :403-404 "researcher (person) pivots" */
  { "RESEARCHMAP", "person" },
  /* reverse_dns.c:3 "ctx->entity = an IP"; :57 `const char *ip = ctx->entity` → getnameinfo PTR */
  { "REVERSE_DNS", "domain_ip" },
  /* collectors/sources/reverse_geocoding.c:5-6,137-140,29 "ctx->entity = a location query"; `nominatim.openstreetmap.org/search?q=%s&format=json&addressdetails=1` */
  { "REVERSE_GEOCODING", "place" },
  /* infra_world.c:591-594 IP → `network-info/data.json?resource=%s` (:483), ASN → `as-overview?resource=AS%ld`; else "entity not an IP/ASN" */
  { "RIPESTAT_GLOBAL", "domain_ip" },
  /* collectors/sources/cyi_ripe_whois_search.c:2,42-47 "ASN pivot (ctx->entity = \"AS3333\"/\"3333\")"; `jo_parse_asn(ctx->entity)` → `search.json?query-string=AS%lu` */
  { "RIPE_WHOIS_SEARCH", "domain_ip" },
  /* academic_world.c:708 `api.ror.org/organizations?query=%s`; :590 comment "institutions" (organisation name search) */
  { "ROR_ORGS", "company" },
  /* collectors/sources/reg2_taxid_pivots.c:180-181 `if (nd < 2 || nd > 10) return 0; / * CUI is 2..10 digits * /` (Romanian company tax id) */
  { "RO_ANAF_VAT", "company" },
  /* reg_ro.c:145-157 all-digit → `api.openapi.ro/api/companies/%s` (CUI) else `companies/find?name=%s` */
  { "RO_COMPANIES", "company" },
  /* collectors/sources/cyi_rpki_validity.c:57,125-126 `parse_asn_prefix(ctx->entity, ...)` -> `"https://rpki-validator.ripe.net/api/v1/validity/%lu/%s", asn, prefix` (ASN [+ prefix]) */
  { "RPKI_VALIDITY", "domain_ip" },
  /* collectors/sources/reg_eu_more.c:251 `pretraga2.apr.gov.rs/unifiedentitysearch?searchTerm=%s` business-register entity search */
  { "RS_APR", "company" },
  /* collectors/sources/packages_world.c:152 `rubygems.org/api/v1/search.json?query=%s` */
  { "RUBYGEMS", "text" },
  /* procure_pivot.c:144/151 `opportunities/v2/search?...&title=%s`; :9 "solicitations matching a keyword" */
  { "SAM_GOV_OPPORTUNITIES", "text" },
  /* sanctions_check.c:6 "ctx->entity = a person/company name"; :46 `opensanctions.org/search/default?q=%s`, :112 `search/peps?q=%s` */
  { "SANCTIONS_CHECK", "person,company" },
  /* collectors/sources/satellite_tracker.c:97-99 `sscanf(ctx->entity, "%lf , %lf", &lat, &lon)` observer coordinate → n2yo `above/%f/%f` */
  { "SATELLITE_TRACKER", "place" },
  /* collectors/sources/reg_sea2.c:2-3,72,80 "ctx->entity = a company / business name"; e.g. `ahu.go.id/pencarian/profil-pt?nama=%s`, `NameSearch.jsp?companyName=%s` */
  { "SEA2_REGISTRY", "company" },
  /* collectors/sources/osint_extras3.c:22 `api.stackexchange.com/2.3/search/advanced?...&q=%s&site=%s` */
  { "SECURITY_SE_SEARCH", "text" },
  /* collectors/sources/sec_edgar.c:6-11 "ctx->entity = a company name or numeric CIK"; :68 `"https://efts.sec.gov/LATEST/search-index?q=%s..."`, :120 `"https://data.sec.gov/submissions/CIK%s.json"` */
  { "SEC_EDGAR_SEARCH", "company" },
  /* osint_extras2.c:79 `efts.sec.gov/LATEST/search-index?q=%s` (EDGAR full-text search) */
  { "SEC_FULLTEXT", "text" },
  /* collectors/sources/sec_filing_diff.c:2,127-128 "ticker, CIK or company name"; `strcasecmp(tk, entity)` / `jo_stristr(ti, entity)` on company_tickers.json */
  { "SEC_RISK_FACTOR_DIFF", "company" },
  /* academic_world.c:219 `graph/v1/paper/search?query=%s` */
  { "SEMANTIC_SCHOLAR", "text" },
  /* collectors/sources/soc_video_search.c:57-63 `jo_looks_like_keyword(q)` → `sepiasearch.org/api/v1/search/videos?search=%s` */
  { "SEPIASEARCH_PEERTUBE", "text" },
  /* collectors/sources/search_world.c:43 `serpapi.com/search.json?engine=google&num=20&q=%s` */
  { "SERPAPI_SEARCH", "text" },
  /* collectors/sources/osint_extras3.c:22 `api.stackexchange.com/2.3/search/advanced?...&q=%s&site=%s` */
  { "SERVERFAULT_SEARCH", "text" },
  /* collectors/sources/reg_sg_data.c:2-10,87-95 ACRA register of business entities; `"https://data.gov.sg/api/action/datastore_search?resource_id=%s&q=%s&limit=20"` (matches UEN/entity name) */
  { "SG_ACRA", "company" },
  /* infra_world.c:574 `if (!is_ip) ... entity not an IP`; :117 `internetdb.shodan.io/%s` */
  { "SHODAN_INTERNETDB", "domain_ip" },
  /* shodan_search.c:304 `if (strchr(entity, '@')) return 0`; :308 `is_valid_ip(entity)` → internetdb, else :75 `dns/resolve?hostnames=%s` */
  { "SHODAN_SEARCH", "domain_ip" },
  /* collectors/sources/reg_sk_rpo.c:150 `api.statistics.sk/rpo/v1/search?fullName=%s` (legal-entity register) */
  { "SK_RPO", "company" },
  /* collectors/sources/reg2_sk_rpvs.c:8,191-198 "(pivot: company name)"; `PartneriVerejnehoSektora?$filter=contains(ObchodneMeno,'%s')` */
  { "SK_RPVS_PARTNERS", "company" },
  /* collectors/sources/reg2_sk_rpvs.c:14,324-333 "(pivot: person name)"; last token as surname → `KonecniUzivateliaVyhod?$filter=Priezvisko eq '<surname>'` */
  { "SK_RPVS_UBO", "person" },
  /* collectors/sources/social_search.c:216-245 `const char *at = strchr(e, '@');` email -> holehe/EmailRep/validator/HIBP; no '@' -> username stack only (username fits no type) */
  { "SOCIAL_EMAIL", "email" },
  /* soc_supplychain.c:86 `api/1/origin/search/%s/?limit=20` (keyword search over archived origin URLs) */
  { "SOFTWARE_HERITAGE_ORIGIN", "text" },
  /* collectors/sources/soc_forges.c:30,486-494 "(entity pivot: keyword)"; `sourcegraph.com/.api/search/stream?q=context:global+count:20+%s&…&t=literal` */
  { "SOURCEGRAPH_CODE_SEARCH", "text" },
  /* collectors/sources/ssl_analyzer.c:2-3,356-382 "ctx->entity = a hostname or hostname:port"; TLS handshake to hostname, `crt.sh/?q=%s&output=json` */
  { "SSL_ANALYZER", "domain_ip" },
  /* osint_extras2.c:241 `search/advanced?...&q=%s&site=stackoverflow` */
  { "STACKEXCHANGE_SEARCH", "text" },
  /* collectors/sources/cyi_stopforumspam_ip.c:50-53 `if (!looks_like_ip(q)) return 0;` → `api.stopforumspam.org/api?ip=%s` */
  { "STOPFORUMSPAM_IP", "domain_ip" },
  /* cyi_subdomain_center.c:59 `if (!looks_like_domain(q)) return 0`; :64 `api.subdomain.center/?domain=%s` */
  { "SUBDOMAIN_CENTER", "domain_ip" },
  /* collectors/sources/subdomain_osint.c:9 "ctx->entity = a domain"; :106 `"https://crt.sh/?q=%%.%s&output=json", domain` */
  { "SUBDOMAIN_FINDER", "domain_ip" },
  /* collectors/sources/geo_world2.c:104-105 "entity must be 'lat,lon'" → l.24 `api.sunrise-sunset.org/json?lat=%.6f&lng=%.6f` */
  { "SUN_TIMES", "place" },
  /* collectors/sources/osint_extras3.c:22 `api.stackexchange.com/2.3/search/advanced?...&q=%s&site=%s` */
  { "SUPERUSER_SEARCH", "text" },
  /* collectors/sources/av_swiss_geoadmin.c:80,165 `if (!av_latlon(ctx->entity, &lat, &lon, NULL)) return 0;` "Coordinate pivot (entity = \"lat,lon\")" */
  { "SWISS_AIR_OBSTACLE", "place" },
  /* collectors/sources/av_swiss_geoadmin.c:80,176 `av_latlon(ctx->entity, ...)` "Coordinate pivot (entity = \"lat,lon\")" */
  { "SWISS_DRONE_ZONE", "place" },
  /* collectors/sources/tech_stack.c:101-106 `url = ctx->entity` → `snprintf(full, ..., "https://%s", url)` (URL/host) */
  { "TECH_STACK_DETECTION", "domain_ip" },
  /* procure_pivot.c:240 `FT~\"%s\" AND publication-date>=...` (TED full-text query) */
  { "TED_EU_TENDERS", "text" },
  /* collectors/sources/corp_reviews.c:50 `jobtalk.jp/companies?keyword=%s` */
  { "TENSHOKU_KAIGI", "company" },
  /* collectors/sources/threat_feed.c:363-366,36-52 detect_ioc(ctx->entity): IOC_IP (4 octets), IOC_URL, IOC_DOMAIN, IOC_EMAIL ('@'); → OTX `indicators/%s/%s` (hashes also accepted, not in vocab) */
  { "THREAT_FEED_LOOKUP", "domain_ip,email" },
  /* collectors/sources/threat_intel.c:6-7 "ctx->entity = an IP or domain"; :76 `".../api/v1/indicators/%s/%s/general", itype, target`; :140 abuseipdb `ipAddress=%s` */
  { "THREAT_INTEL", "domain_ip" },
  /* vehicles_world.c:141 `psc_database.php?keyword=%s` (generic keyword on PSC ship-inspection DB; file header :3 "IMO/vessel name") */
  { "TOKYO_MOU_PSC", "vessel,text" },
  /* collectors/sources/tor_exit_check.c:108-110 `ip = ctx->entity; if (!is_valid_ip(ip)) return 0;` */
  { "TOR_EXIT_CHECK", "domain_ip" },
  /* collectors/sources/osint_extras.c:41-43 `"https://onionoo.torproject.org/details?search=%s"`; Onionoo search matches relay nickname/fingerprint/IP address (desc :293 "nickname, fingerprint, AS, country") */
  { "TOR_ONIONOO", "domain_ip" },
  /* trademark_search.c:4-5 "ctx->entity = a brand/mark"; :77 `cJSON_AddStringToObject(q, "brandName", mark)`, :115 `eSearchCLW/api/basic-search?text=%s` */
  { "TRADEMARK_SEARCH", "company,text" },
  /* collectors/sources/soc_video_search.c:135-140 `jo_looks_like_keyword(q)` → `api.tvmaze.com/search/shows?q=%s` */
  { "TVMAZE_SHOW_SEARCH", "text" },
  /* collectors/sources/reg2_tw_pcc.c:183 `pcc-api.openfun.app/api/searchbycompanyname?query=%s` */
  { "TW_PCC_COMPANY_TENDERS", "company" },
  /* reg_ua_prozorro.c:2-3 "entity = supplier / buyer / product keyword"; :117 POST body `{"text":"<entity>"}` */
  { "UA_PROZORRO", "company,text" },
  /* collectors/sources/corp_financials.c:22,45 fixed `resource.ufocatch.com/atom/edinetx` feed filtered by `strstr(title, ctx->entity)` (substring on EDINET filing titles, which name the filer) */
  { "UFOCATCH", "company,text" },
  /* collectors/sources/grants_world.c:288 `gtr.ukri.org/gtr/api/projects?q=%s&s=25` */
  { "UKRI_GRANTS", "text" },
  /* collectors/sources/nonprofit_world.c:194-208 `"https://api.charitycommission.gov.uk/register/api/searchCharityName/%s"` (charity name) */
  { "UK_CHARITIES", "company" },
  /* collectors/sources/reg_uk_companies.c:3,121 "entity = company name or number"; `api.company-information.service.gov.uk/search/companies?q=%s` */
  { "UK_COMPANIES", "company" },
  /* collectors/sources/country_opendata2.c:19,63 entity (keyword) → CKAN `%s/api/3/action/package_search?q=%s&rows=20` */
  { "UK_DATAGOV", "text" },
  /* transparency_world.c:219 "`query` matches donor / regulated entity"; :226 `api/search/Donations?query=%s` */
  { "UK_DONATIONS", "person,company" },
  /* collectors/sources/uk_world.c:111 `api.ratings.food.gov.uk/Establishments?name=%s` (food business establishment name) */
  { "UK_FSA_RATINGS", "company" },
  /* collectors/sources/sanctions_world.c:2-3,16,593,671 "ctx->entity = a person or company name"; bulk list scanned "for records whose name text contains ctx->entity (case-insensitive substring)" */
  { "UK_OFSI", "person,company" },
  /* collectors/sources/country_gov2.c:16,22 `members-api.parliament.uk/api/Members/Search?Name=%s&take=20` */
  { "UK_PARLIAMENT", "person" },
  /* collectors/sources/uk_world.c:18-24 "entity must be 'lat,lon'" → `data.police.uk/api/crimes-street/all-crime?lat=%.6f&lng=%.6f` */
  { "UK_POLICE_CRIME", "place" },
  /* collectors/sources/uk_world.c:74 `api.postcodes.io/postcodes/%s` (UK postcode) */
  { "UK_POSTCODES", "place" },
  /* feed/generated/world_reg_uk.c:2-3 "entity = person / company / charity name"; :40 `company-information.../search?q=%s`, :43 `search/officers?q=%s`, :66 `192.com/people/search/?name=%s` */
  { "UK_REGISTRY", "person,company,text" },
  /* collectors/sources/sanctions_world.c:2-3,16,576,671 "ctx->entity = a person or company name"; bulk list scanned "for records whose name text contains ctx->entity (case-insensitive substring)" */
  { "UN_SANCTIONS", "person,company" },
  /* collectors/sources/domains_world.c:2,181 "entity = a domain name"; `urlscan.io/api/v1/search/?q=domain:%s` */
  { "URLSCAN_SEARCH", "domain_ip" },
  /* collectors/sources/url_analyzer.c:37,51 `url = ctx->entity` → `urlscan.io/api/v1/search/?q=%s` */
  { "URL_ANALYZER", "domain_ip" },
  /* vehicles_world.c:267 `PSIXSearch.aspx?VesselName=%s` */
  { "USCG_PSIX", "vessel" },
  /* collectors/sources/fcc_enforcement.c:2-6,20-23 EDOCS documents "whose TITLE BEGINS WITH the entity ... titled after the same party"; `content.json?type=edoc&search_string=X` (title-prefix search) */
  { "US_FCC_ENFORCEMENT", "company,text" },
  /* collectors/sources/us_world.c:64-81 "Name entity: split on space → first/last; else treat as organization": `first_name=%s&last_name=%s` or `organization_name=%s*` */
  { "US_NPI_PROVIDER", "person,company" },
  /* collectors/sources/reg_us_states.c:2-3,52-110 "entity = business / company / registered-agent name"; e.g. `"https://bizfileonline.sos.ca.gov/search/business?searchText=%s"`, `"...NameSearch.aspx?entityName=%s"` */
  { "US_STATES_SOS", "company" },
  /* collectors/sources/corp_identifiers.c:149-162 country prefix + number → `vies/rest-api/ms/%s/vat/%s` (EU VAT number) */
  { "VAT_VALIDATOR", "company" },
  /* collectors/sources/corp_lifecycle.c:315-326 "owner/repo" → GitHub, else `cl_hostify(ctx->entity, host, ...)` → `rdap.org/domain/%s` + `status.%s/api/v2/summary.json` (host/URL; owner/repo also accepted) */
  { "VENDOR_VIABILITY", "domain_ip" },
  /* collectors/sources/vessel_tracker.c:6,155,86-95 "ctx->entity = an IMO / MMSI / vessel name"; 9-digit MMSI / 7-digit IMO isdigit checks */
  { "VESSEL_TRACKER", "vessel" },
  /* collectors/sources/malware_world.c:35-40 hex hash → files, `looks_ip(raw)` → ip_addresses, `strchr(raw,'.')` → domains; `virustotal.com/api/v3/%s/%s` (hashes also, not in vocab) */
  { "VIRUSTOTAL_LOOKUP", "domain_ip" },
  /* collectors/sources/reg2_taxid_pivots.c:289-292 `/ * MST is 10 or 13 digits * /` → `api.vietqr.io/v2/business/%s` */
  { "VN_TAXCODE_LOOKUP", "company" },
  /* airquality_world.c:270-274 lat,lon → `geo:%.6f;%.6f` else city name; :281 `api.waqi.info/feed/%s/` */
  { "WAQI_GLOBAL", "place" },
  /* collectors/sources/pep_watchlist.c:38 `api.opensanctions.org/search/default?q=%s` (OpenSanctions entity search over persons and organisations) */
  { "WATCHLIST_CHECK_NEW", "person,company,text" },
  /* collectors/sources/wayback_machine.c:6,107 "ctx->entity = a URL/domain" → `web.archive.org/cdx/search/cdx?url=%s` */
  { "WAYBACK_MACHINE", "domain_ip" },
  /* weather_service.c:3 "ctx->entity = location/coords"; :44 nominatim `search?q=%s`, :75 `wttr.in/%s?format=j1` */
  { "WEATHER_SERVICE", "place" },
  /* geopremium_world.c:23 `v3/convert-to-coordinates?words=%s` (3-word address) */
  { "WHAT3WORDS_CONVERT", "place" },
  /* collectors/sources/domain_world2.c:61-66 `".../v1.0/whois?apiKey=%s&whois=live&domainName=%s"` */
  { "WHOISFREAKS", "domain_ip" },
  /* collectors/sources/global_wikidata.c:2,25 "entity pivot (person/company/place/etc.)"; `w/api.php?action=wbsearchentities&search=%s` */
  { "WIKIDATA", "person,company,place,text" },
  /* osint_extras2.c:46 `api.php?action=wbsearchentities&search=%s` (label search over any item) */
  { "WIKIDATA_ENTITY_SEARCH", "text" },
  /* wikimedia_world.c:43 `wbsearchentities&search=%s&...&limit=1` (free-text → QID, then SPARQL) */
  { "WIKIDATA_SPARQL", "text" },
  /* geodata_world.c:357 `api.wikimapia.org/?function=place.search&q=%s` */
  { "WIKIMAPIA_GLOBAL", "place" },
  /* wikimedia_world.c:349-352 `if (parse_latlon(entity,...))` → `list=geosearch`; :366 else "full-text search over Commons File namespace" */
  { "WIKIMEDIA_COMMONS", "place,text" },
  /* collectors/sources/media_world.c:30-32 `en.wikinews.org/w/api.php?action=opensearch...&search=%s` */
  { "WIKINEWS", "text" },
  /* collectors/sources/research_world2.c:33-37 `"https://en.wikipedia.org/w/api.php?action=query&list=search...&srsearch=%s"` */
  { "WIKIPEDIA_SEARCH", "text" },
  /* collectors/sources/sanctions_world.c:2-3,16,499,671 "ctx->entity = a person or company name"; bulk list scanned "for records whose name text contains ctx->entity (case-insensitive substring)" */
  { "WORLDBANK_DEBARRED", "person,company" },
  /* collectors/sources/aid_world.c:291 `search.worldbank.org/api/v2/projects?format=json&qterm=%s` */
  { "WORLDBANK_PROJECTS", "text" },
  /* social_world2.c:26 `youtube/v3/search?part=snippet&type=video&maxResults=20&q=%s` */
  { "YOUTUBE_SEARCH", "text" },
  /* collectors/sources/reg_za_cipc.c:2,47 "entity = South African company / enterprise / court-party name" → `EnterpriseSearch.aspx?searchtext=%s` */
  { "ZA_CIPC", "company" },
  /* infra_sensing.c:28 `api.zoomeye.org/host/search?query=%s+country:JP` (host-search query string; IP/host/banner keywords) */
  { "ZOOMEYE", "domain_ip,text" },
  /* collectors/sources/geoeo_nasa_power.c:62 `parse_entity_ll(ctx->entity, &qlat, &qlon)` → `...&longitude=%.5f&latitude=%.5f` (lat,lon coordinates) */
  { "nasa-power-climate", "place" },
  /* collectors/sources/geoeo_elevation_points.c:139 `parse_entity_ll(ctx->entity, &lat, &lon)` ("no 'lat,lon' entity supplied") */
  { "opentopodata-elevation", "place" },
  /* collectors/sources/reg2_us_federal.c:187-191 `if (strchr(q,'@')||strchr(q,'/')) return 0; / * not a vendor name * /` → `&q=VENDOR_FULL_NAME%3A%22%s%22` */
  { "us-fpds-contracts", "company" },
  /* collectors/sources/geoeo_elevation_points.c:161 `parse_entity_ll(ctx->entity, &lat, &lon)` → `epqs.nationalmap.gov/v1/json?x=%.6f&y=%.6f` */
  { "usgs-epqs-elevation", "place" },
};
#define NROWS ((int)(sizeof ROWS / sizeof ROWS[0]))

static int cmp(const void *k, const void *e) {
  return strcmp((const char *)k, ((const acc_row *)e)->id);
}

const char *source_accepts_for(const char *id) {
  if (!id) return NULL;
  const acc_row *r = bsearch(id, ROWS, (size_t)NROWS, sizeof *ROWS, cmp);
  return r ? r->accepts : NULL;
}

int source_accepts_count(void) { return NROWS; }

const char *source_accepts_at(int i, const char **accepts) {
  if (i < 0 || i >= NROWS) return NULL;
  if (accepts) *accepts = ROWS[i].accepts;
  return ROWS[i].id;
}
