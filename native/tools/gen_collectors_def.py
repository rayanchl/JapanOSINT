#!/usr/bin/env python3
"""Generate core/collectors.def — every collector key with a label and a PARENT group.

    python3 tools/gen_collectors_def.py docs/source-pages-revamp/collector-census-latest.tsv \
        > core/collectors.def

Input: the per-collector census (key, source count, top categories as
"cat:n;cat:n;…") — docs/source-pages-revamp/collector-census-latest.tsv, written
from GET /api/collectors. Output: one COLLECTOR(...) line per GROUP (keys
`grp_*`, parent NULL) and one per collector key (parent = a group key), so every
collector appears under a natural-language heading on the Collectors pages.

How a key is assigned, in order:
  1. an explicit override by key (OVERRIDES);
  2. the BEAT word of a generated table key (hp3b25_jpmedia -> "jpmedia") or the
     SUFFIX of a country-prefixed key (il_company-registry -> "company-registry")
     matched against KEYWORDS, longest keyword first;
  3. the majority CATEGORY of the collector's sources (CATEGORY_GROUP);
  4. otherwise grp_unassigned — emitted, visible, and the script exits non-zero
     naming the keys, because an unassigned collector is a hole in the map.

Labels: a hand label where one is known (LABELS), else the key humanised
("hp3b25_jpmedia" -> "jpmedia (batch 25)", "il_company-registry" ->
"Israel — company registry"). A label describes the beat; the per-collector
tallies beside it are the measurement.

A key listed twice in the census (or named like a group) is refused: the
lookup returns the first entry for a key, so a second line is unreachable.
`--check-def core/collectors.def` makes the same check on the file the build
compiles in (a merge can keep both sides of it); `--self-test` pins both.
"""
import re
import sys

GROUPS = [
    # key, label, label_ja, description
    ("grp_government",   "Government & public administration", "政府・行政",
     "National, regional and municipal administrations, portals, gazettes and public registers."),
    ("grp_legal",        "Law, courts, legislation & IP", "法務・司法・立法",
     "Courts, legislatures, legal gazettes, licensing and intellectual-property registers."),
    ("grp_corporate",    "Companies, finance & markets", "企業・金融・市場",
     "Company registries, financial regulators, exchanges, filings and economic indicators."),
    ("grp_procurement",  "Procurement, aid & public spending", "調達・援助・公的支出",
     "Tenders, contracts, development aid, payrolls, public finance and transparency portals."),
    ("grp_opendata",     "Open data portals & statistics", "オープンデータ・統計",
     "CKAN/Socrata/ODS portals, statistical offices and microdata catalogues."),
    ("grp_science",      "Science, research & academia", "科学・研究・学術",
     "Journals, repositories, preprints, scholarly indexes and research institutions."),
    ("grp_health",       "Health, food & agriculture", "保健・食品・農業",
     "Clinical registries, outbreak surveillance, drug and device registers, food safety, agriculture."),
    ("grp_environment",  "Environment, climate & hazards", "環境・気候・災害",
     "Weather, air, water, oceans, seismic and volcanic activity, wildfire, flood and disaster feeds."),
    ("grp_space",        "Space & satellites", "宇宙・衛星",
     "Spaceflight, orbital catalogues, astronomy and space weather."),
    ("grp_cyber",        "Cyber threat intelligence & hacking", "サイバー脅威情報",
     "Advisories, vulnerabilities, malware, leaks and breaches, paste sites, onion and deep-web indexes, software supply chain."),
    ("grp_telecom",      "Telecom, networks & signals", "通信・ネットワーク・信号",
     "Internet infrastructure, routing, DNS, spectrum, SIGINT-adjacent public feeds."),
    ("grp_infrastructure","Infrastructure, energy & utilities", "インフラ・エネルギー",
     "Power grids, outages, utilities, industrial control, built infrastructure."),
    ("grp_transport",    "Transport, aviation & maritime", "交通・航空・海事",
     "Rail, road, transit, vehicle registers, airspace and aviation, shipping and ports."),
    ("grp_media",        "News & media", "ニュース・メディア",
     "Wire services, newspapers, broadcasters, regional and trade press."),
    ("grp_social",       "Social, web & communities", "ソーシャル・ウェブ",
     "Social platforms, forums and boards, classifieds, marketplaces, people and profile lookups."),
    ("grp_geo",          "Geospatial & mapping", "地理空間・地図",
     "Geocoders, OSM and cadastral data, GIS servers, boundaries and place names."),
    ("grp_safety",       "Crime, policing, defense & conflict", "犯罪・警察・防衛・紛争",
     "Police, crime statistics, public safety, defense, geopolitics and human-rights monitoring."),
    ("grp_sanctions",    "Sanctions & compliance", "制裁・コンプライアンス",
     "Sanctions lists, designated persons, debarment and watchlists."),
    ("grp_culture",      "Culture, heritage, libraries & archives", "文化・遺産・図書館・アーカイブ",
     "Libraries, archives, museums, heritage registers, tourism, sport."),
    # 2026-10-24: schooling got its own heading. Italy's 2,725 state schools
    # (itgov_scuole) had landed under Culture through the education category
    # while batch 49's Japanese education associations sat under Science — the
    # same kind of body in two groups. The line: EDUCATION is schools, adult
    # education, school boards and education associations; universities,
    # grandes écoles and research institutes stay under Science with the
    # journals and repositories they publish into.
    ("grp_education",    "Education & schools", "教育・学校",
     "Primary, secondary and adult-education institutions, school boards, education ministries and associations."),
    ("grp_surveillance", "Cameras, sensors & exposure", "カメラ・センサー・露出",
     "Public webcams, telemetry, seismic and environmental sensor networks, internet-exposure scanners."),
    ("grp_osint",        "Investigation pivots & reference", "調査ピボット・参照",
     "Hand-written entity pivots, identifier bridges, web archives, standards and reference lookups."),
    ("grp_internal",     "Internal pods & tools", "内部ポッド・ツール",
     "Maintenance, enrichment, probe and test pods — not data sources."),
]
GROUP_KEYS = {g[0] for g in GROUPS}

# Explicit key -> group.
OVERRIDES = {
    "osint": "grp_osint", "intelligence": "grp_osint",
    # batch 70's third pass: mixed beats, filed with the OSINTsaas pivots.
    "hp3b70_recovered": "grp_osint", "hp3b70_refapi": "grp_osint", "hp3b70_refhtml": "grp_osint",
    # Round 3 (2026-10-18): the 951 SCHEDULED feeds that were labelled "osint"
    # — Google News editions, outlets, arXiv, think tanks, threat feeds — now
    # carry the collector of what they are. Pivots keep "osint".
    "gnews": "grp_media", "gnews_monitors": "grp_media", "world_outlets": "grp_media",
    "thinktanks": "grp_media", "trade_press": "grp_media", "ngo_rights": "grp_safety", "conflict_press": "grp_safety",
    "arxiv": "grp_science", "science_press": "grp_science", "finance_press": "grp_corporate",
    "osm": "grp_geo", "hp3b28_jpdb": "grp_science", "reddit": "grp_social",
    "hp3_inat": "grp_science",   # iNaturalist observations, moved off VJSON for a keyset cursor
    "jp_webmedia": "grp_media",   # batches 43/44: 400 Japanese web-media/blog RSS feeds, authored under "social"
    # batch 45: WordPress collections of hosts the registry already held, split by host type
    "hp3b45_jpwpmedia": "grp_media", "hp3b45_jpwpcorp": "grp_corporate", "hp3b45_jpwporg": "grp_legal",
    # Batch 54 — the content collections batch 49 left behind. `jpwporg` is
    # the one that NEEDS an entry: its dominant category is `organization`,
    # which no KEYWORD or CATEGORY_GROUP rule covers, so without this the
    # check reports it UNASSIGNED. The other two are listed beside it so the
    # grouping is stated rather than left to a substring match on the key.
    "hp3b54_jpwporg": "grp_legal", "hp3b54_jpwpmedia": "grp_government",   # 2026-12-02: see the R6-07 block below
    # Batch 69's residue: hosts whose publisher TYPE the site's own name does
    # not settle (temples and shrines, an ikebana school, foundations, a flower
    # market). Category `organization`, which no rule covers; filed beside the
    # cultural institutions the same sweep found, and labelled as a residue.
    "hp3b69_jpother": "grp_culture",
    "hp3b54_jpwpcorp": "grp_corporate",
    "hp3b45_jpwpculture": "grp_culture", "hp3b45_jpwpcyber": "grp_cyber", "hp3b45_jpwpscience": "grp_science",
    "hp3b45_jpwpenv": "grp_environment", "hp3b45_jpwpgov": "grp_government",
    # batch 49: federation-member sites (the staging set of batch 45), by federation
    "hp3b49_jpwpmedical": "grp_health", "hp3b49_jpwpagri": "grp_health", "hp3b49_jpwpcci": "grp_corporate",
    "hp3b49_jpwpcommerce": "grp_corporate", "hp3b49_jpwpcoop": "grp_corporate", "hp3b49_jpwpjc": "grp_social",
    "hp3b49_jpwpprof": "grp_legal", "hp3b49_jpwpfire": "grp_safety", "hp3b49_jpwpwelfare": "grp_health",
    "hp3b49_jpwpculture": "grp_culture", "hp3b49_jpwpedu": "grp_education",
    # 2026-10-24: the three giant beats split by BODY TYPE (hp3b47_frgov 9,619,
    # hp3b47_itgov 5,716 and hp3b48_news 3,992 rows, each one undifferentiated
    # collector). Every row of those tables names its collector explicitly;
    # the key is derived from the body's name (and Italy's IPA register
    # category), the press by the publisher's country. Rules and plan:
    # the split note in native/collectors/OSINT_SOURCES_BATCH_47_WORLDGOVFEEDS.md.
    "frgov_mairies": "grp_government", "frgov_social": "grp_government",
    "frgov_intercommunal": "grp_government", "frgov_services_citoyens": "grp_government",
    "frgov_etat": "grp_government", "frgov_securite": "grp_safety", "frgov_sante": "grp_health",
    "frgov_ordres": "grp_legal", "frgov_enseignement": "grp_science",
    "frgov_environnement": "grp_environment", "frgov_culture": "grp_culture",
    "itgov_scuole": "grp_education", "itgov_universita": "grp_science", "itgov_comuni": "grp_government",
    "itgov_territoriali": "grp_government", "itgov_ordini": "grp_legal", "itgov_sanita": "grp_health",
    "itgov_camere": "grp_corporate", "itgov_servizi_pubblici": "grp_infrastructure",
    "itgov_ambiente": "grp_environment", "itgov_cultura": "grp_culture", "itgov_altri": "grp_government",
    "news_northam": "grp_media", "news_latam": "grp_media", "news_europe_west": "grp_media",
    "news_europe_east": "grp_media", "news_mena": "grp_media", "news_africa": "grp_media",
    "news_asia_pacific": "grp_media",
    "_maint": "grp_internal", "_enrich": "grp_internal", "_test": "grp_internal", "_probe": "grp_internal",
    "_breach": "grp_cyber",
    "camera-discovery": "grp_surveillance", "us_cameras": "grp_surveillance",
    "hp3b29a_webcams": "grp_surveillance", "hp3b30_jpcam": "grp_surveillance",
    "hp3b31_survnet": "grp_surveillance", "hp3b31_survcam": "grp_surveillance",
    "hp3b31_survsensor": "grp_surveillance", "hp3b31_survtransport": "grp_transport",
    "hp3b34_fdsnstation": "grp_environment", "hp3b34_fdsnevent": "grp_environment",
    "hp3b32_jptelemetry": "grp_infrastructure",
    "hp_exposure_geo": "grp_surveillance",
    "geopolitics": "grp_safety", "hp3b19_humanrights": "grp_safety", "hp3b19_defence": "grp_safety",
    "sanctions": "grp_sanctions", "hp_sanctions_deep": "grp_sanctions",
    "transparency": "grp_procurement", "pa_payroll": "grp_procurement", "hp_procurement_aid": "grp_procurement",
    "finreg": "grp_corporate", "hp3b19_crypto": "grp_corporate", "hp_chain_finance": "grp_corporate",
    "hp3b19_landreg": "grp_corporate", "hp3b19_idbridge": "grp_osint",
    "hp3b22_deeparchive": "grp_osint", "hp3b20_standards": "grp_osint", "hp3b19_reference": "grp_osint",
    "hp3b24_jpbulk": "grp_osint", "hp_people_ident": "grp_social",
    "hp3b22_pastechat": "grp_social", "hp3b22_extortion": "grp_cyber", "hp3b22_onion": "grp_cyber",
    "hp3b23_jpcyber": "grp_cyber", "hp3b19_cyber": "grp_cyber", "hp_world_osint": "grp_cyber",
    "hp_world_supply": "grp_infrastructure",
    "hp3b25_jpdeep": "grp_cyber", "hp3b28_jpdeepweb": "grp_cyber", "hp3b33_supplychain": "grp_cyber",
    "hp3b35_strings": "grp_cyber", "hp3b34_ndjson": "grp_cyber", "hp_netintel_deep": "grp_cyber",
    "hp3_netintel": "grp_telecom", "hp3_netintel2": "grp_telecom", "hp3b19_iana": "grp_telecom",
    "hp3b19_sigint": "grp_telecom", "hp3_sigint": "grp_telecom", "hp3b19_telecom": "grp_telecom",
    "net_infra": "grp_telecom", "telecom": "grp_telecom",
    "hp3b29b_deepweb": "grp_legal",          # US state professional licensing registers
    "hp3b29b_govosint": "grp_government", 
    "hp3b28_jpforgotten": "grp_culture", "hp3b30_jplibrary": "grp_culture",
    "hp3b25_jparchive": "grp_culture", "hp3b32_jpsearch2": "grp_culture",
    "hp3b25_jpkeizai": "grp_media", "hp3b25_jpmedia": "grp_media", "hp3b25_jpmedia2": "grp_media",
    "hp3b32_jpfeeds": "grp_media",
    "hp3b23_jpsocial": "grp_social", "hp3b24_jpbbs": "grp_social",
    "hp3b30_jpscada": "grp_infrastructure", "hp3b25_jpinfra": "grp_infrastructure",
    "hp3b19_energyenv": "grp_infrastructure", "hp3_energy": "grp_infrastructure", 
    "energy": "grp_infrastructure",
    "hp3b25_jppolice": "grp_safety", "hp3b28_jppolice": "grp_safety", "hp30tokyo_tokyocrime": "grp_safety",
    "hp3b25_jpbizreg": "grp_corporate", "hp3b25_jpbiz2": "grp_corporate",
    "hp3b30_jpbank2": "grp_corporate", "hp3b28_jpbank": "grp_corporate", "hp3b25_jpfinance": "grp_corporate",
    "hp3b32_jpmarket": "grp_corporate", "hp3b40_cnmkt": "grp_corporate", "hp3b40_cnsar": "grp_corporate",
    "hp3b32_jpregister": "grp_corporate", "hp3b19_finance": "grp_corporate", "hp3_corp": "grp_corporate",
    "hp3b20_tradestat": "grp_corporate", "hp3b39_cn39": "grp_corporate", "hp3b39_tbl39": "grp_corporate",
    "hp3b28_jpcourt": "grp_legal", "hp3b19_legalip": "grp_legal", "hp_courts_legal": "grp_legal",
    "hp3b21_austrialaw": "grp_legal", "hp3b21_delaw": "grp_legal", "hp3b20_parliament": "grp_legal",
    "hp3b25_jpgeospatial": "grp_geo", "hp3b19_osm": "grp_geo", "hp3b32_jparcgis": "grp_geo",
    "hp3b40_jpgeo3": "grp_geo", "hp3_geo": "grp_environment", "hp3b21_envreg": "grp_environment",
    "hp3b19_fisheries": "grp_environment", "ocean_cryo": "grp_environment", "climate_air": "grp_environment",
    "hp3b21_vehiclereg": "grp_transport", "hp3b20_airspace": "grp_transport", "hp_maritime_air": "grp_transport",
    "hp3_maritime": "grp_transport", "hp3b19_transport": "grp_transport", "aviation": "grp_transport",
    "hp3b25_jpkaigo": "grp_health", "hp3b21_healthpay": "grp_health", "hp3b21_medreg": "grp_health",
    "hp3b21_providerreg": "grp_health", "hp3b21_foodhygiene": "grp_health", "hp3b19_health": "grp_health",
    "hp3b35_jpweko": "grp_science", "hp3b91_jpweko": "grp_science", "hp3b32_jprepo2": "grp_science",
    "hp3b25_jpacademic": "grp_science",
    "hp3b20_scholarly": "grp_science", "hp_research_ip": "grp_science", "hp3b19_science": "grp_science",
    "hp3_research": "grp_science", "space_sci": "grp_space",
    "hp3b31_intlbody": "grp_government", "hp3b19_intlorg": "grp_government", "hp3b31_assetreg": "grp_government",
    "hp3b23_jpregistry": "grp_government", "hp3b25_jpnatgov": "grp_government",
    "hp3b31_eutrans": "grp_government", "hp3b31_menacis": "grp_government",
    "hp3b40_cngov": "grp_government", "hp3b40_jpnat3": "grp_government", "hp3b32_jpmuni3": "grp_government",
    "hp3b36_usa": "grp_government", "hp3b36_uk": "grp_government", "hp3b36_france": "grp_government",
    "hp3b36_china": "grp_government", "hp3b36_africa": "grp_corporate", "hp3b38_africa": "grp_science",
    "hp3b38_usa": "grp_corporate", "hp3b38_uk": "grp_government", "hp3b38_france": "grp_government",
    "hp3b38_china": "grp_government", "hp3b39_jp39": "grp_infrastructure",
    "hp3b25_jprecovered": "grp_cyber", "hp3_threat": "grp_cyber", "threat-intel": "grp_cyber",
    "cyber_advisory": "grp_cyber", "security": "grp_cyber", "cyber": "grp_cyber",
    "hp3_society": "grp_government",
    "hp3b19_eurasia": "grp_government", "hp3b19_latam": "grp_government", "hp3b19_usstate": "grp_government",
    "hp3b19_mena": "grp_government", "hp3b19_apac": "grp_government", "hp3b19_africa": "grp_government",
    "hp3b19_northam": "grp_government",
    "us_civilian": "grp_geo", "de_civilian": "grp_geo", "gb_civilian": "grp_geo", "fr_civilian": "grp_geo",
    "jp_civilian": "grp_geo",             # OSM/Nominatim and relationship graphs
    "culture": "grp_culture", "tourism": "grp_culture", "fr_education": "grp_education",
    "marketplace": "grp_social", "classifieds": "grp_social", "social": "grp_social", "commercial": "grp_corporate",
    "agriculture": "grp_health", "food": "grp_health",
    "disaster": "grp_environment", "jp_river": "grp_environment", "earthobs": "grp_environment",
    "europe_env": "grp_environment",   # an environment beat whose rows are geo-tagged
    # batches 41/42 (2026-10-18): Japanese WordPress REST beats, by the kind of host
    "hp3b41_jpcorpwp": "grp_corporate", "hp3b42_jpcptcorp": "grp_corporate", "hp3b42_jppages": "grp_corporate",
    "hp3b42_jpusers": "grp_corporate", "hp3b41_jpbankwp": "grp_corporate", "hp3b42_jpcptbank": "grp_corporate",
    "hp3b41_jpuniwp": "grp_science", "hp3b42_jpcptuni": "grp_science",
    "hp3b41_jpmuniwp": "grp_government", "hp3b42_jpcptmuni": "grp_government",
    "satellite": "grp_space", "space": "grp_space",
    "crime": "grp_safety", "safety": "grp_safety", "defense": "grp_safety",
    "statistics": "grp_opendata", "economy": "grp_corporate", "industry": "grp_corporate", "finance": "grp_corporate",
    "legal": "grp_legal", "news": "grp_media", "maritime": "grp_transport", "transport": "grp_transport",
    "infrastructure": "grp_infrastructure", "geospatial": "grp_geo", "health": "grp_health",
    "academic": "grp_science", "science": "grp_science",
    # ---- 2026-11-14 classification audit (see docs note in the commit/report) ----
    # ArcGIS / WFS LAYER beats are one technology family and the group's own
    # description says "GIS servers"; five of them had landed in infrastructure,
    # environment, government or transport through the category FALLBACK (the
    # dominant category of a layer beat is 34-56%, i.e. a guess about 1,584-3,908
    # unrelated layers each). hp3b32_jparcgis was already here. State them all.
    "hp3b46_arcgislayers": "grp_geo", "hp3b53_arcgislayers": "grp_geo", "hp3b58_arcgis": "grp_geo",
    "hp3b58_arcgis2": "grp_geo", "hp3b58_arcgis3": "grp_geo", "hp3b59_jpgis": "grp_geo",
    "hp3b60_us": "grp_geo", "hp3b60_eu": "grp_geo", "hp3b61_us": "grp_geo", "hp3b61_jp": "grp_geo",
    "hp3b62_eu": "grp_geo", "hp3b63_euwfs": "grp_geo",
    "hp3b86_wfslatam": "grp_geo", "hp3b86_wfsnamerica": "grp_geo", "hp3b86_wfsasiapac": "grp_geo",
    "hp3b86_wfsafrica": "grp_geo", "hp3b86_wfsintl": "grp_geo", "hp3b86_wfseurope": "grp_geo",
    "hp3b87_wfslatam": "grp_geo", "hp3b87_wfsnamerica": "grp_geo", "hp3b87_wfsasiapac": "grp_geo",
    "hp3b87_wfsafrica": "grp_geo", "hp3b87_wfsintl": "grp_geo", "hp3b87_wfseurope": "grp_geo",
    "hp3b88_wfsafrica": "grp_geo", "hp3b88_wfsintl": "grp_geo", "hp3b88_wfseurope": "grp_geo",
    "hp3b88_wfslatam": "grp_geo", "hp3b88_wfsnamerica": "grp_geo", "hp3b88_wfsasiapac": "grp_geo",
    "hp3b90_wfsafrica": "grp_geo", "hp3b90_wfsintl": "grp_geo", "hp3b90_wfseurope": "grp_geo",
    "hp3b90_wfslatam": "grp_geo", "hp3b90_wfsnamerica": "grp_geo", "hp3b90_wfsasiapac": "grp_geo",
    "hp3b63_euods": "grp_opendata",
    # Batch 100: Japanese open catalogues, public-safety microdata and census tables.
    "hp3b100_jpgeo": "grp_opendata", "hp3b100_jpstats": "grp_safety",
    "hp3b100_jpmlit": "grp_transport",
    # Batch 101: Japanese disaster/earthquake APIs and water/radiation open data.
    "hp3b101_jpdisaster": "grp_environment", "hp3b101_jpwater": "grp_environment",
    # Batch 102: Japanese entity-level corporate, legal, property, licensing and procurement records.
    "hp3b102_jpcorp": "grp_corporate", "hp3b102_jplegal2": "grp_legal",
    "hp3b102_jpprop": "grp_geo", "hp3b102_jplic": "grp_legal",
    "hp3b102_jpproc": "grp_procurement",
    "hp3b116_ogcnl": "grp_geo",
    "hp3b116_ogcnordic": "grp_geo",
    "hp3b116_ogcnrw": "grp_geo",
    "hp3b116_ogces": "grp_geo",
    "hp3b116_ogcpt": "grp_geo",
    "hp3b116_ogcflanders": "grp_geo",
    "hp3b116_beparl": "grp_government",
    "hp3b116_nofoi": "grp_government",
    "hp3b116_chproc": "grp_procurement",
    "hp3b116_ukplan": "grp_infrastructure",
    "hp3b117_ckanopencanada": "grp_opendata",
    "hp3b117_ckanquebec": "grp_opendata",
    "hp3b117_ckanbc": "grp_opendata",
    "hp3b117_ckansearchca": "grp_government",
    "hp3b113_mydata": "grp_opendata",
    "hp3b113_sgdata": "grp_opendata",
    "hp3b113_sgreg": "grp_government",
    "hp3b113_wpsea": "grp_government",
    "hp3b110_cbnng": "grp_government",
    "hp3b110_sarbza": "grp_government",
    "hp3b110_feeds": "grp_government",
    "hp3b110_nada": "grp_opendata",
    "hp3b110_nadasearch": "grp_opendata",
    "hp3b110_wfsrcmrd": "grp_geo",
    "hp3b110_wfsicpac": "grp_geo",
    "hp3b110_wfsswalim": "grp_geo",
    "hp3b110_wfstanzania": "grp_geo",
    "hp3b110_agsgrid3": "grp_geo",
    "hp3b110_agswcape": "grp_geo",
    "hp3b111_wfslatam": "grp_geo",
    "hp3b111_arcgisbr": "grp_geo",
    "hp3b111_arcgisco": "grp_geo",
    "hp3b111_arcgisandes": "grp_geo",
    "hp3b111_procpiv": "grp_procurement",
    "hp3b111_procdo": "grp_procurement",
    "hp3b112_sansad": "grp_government",
    "hp3b112_nsefeeds": "grp_corporate",
    "hp3b112_saofficial": "grp_government",
    "hp3b119_budgetkey": "grp_corporate",
    "hp3b119_budgetkeyfeed": "grp_corporate",
    "hp3b119_oknesset": "grp_government",
    "hp3b119_oknessetpivot": "grp_government",
    "hp3b119_odsqatar": "grp_opendata",
    "hp3b119_odsbahrain": "grp_opendata",
    "hp3b119_odskapsarc": "grp_opendata",
    "hp3b119_ckankonya": "grp_opendata",
    "hp3b119_ckangaziantep": "grp_opendata",
    "hp3b118_sdmxestat": "grp_opendata",
    "hp3b118_sdmxoecd": "grp_opendata",
    "hp3b118_sdmxun": "grp_opendata",
    "hp3b118_unescouis": "grp_opendata",
    "hp3b118_unsdsdg": "grp_opendata",
    "hp3b118_wbwdi": "grp_opendata",
    "hp3b118_owid": "grp_opendata",
    "hp3b114_twtaipei": "grp_opendata",
    "hp3b114_twntpc": "grp_opendata",
    "hp3b114_pdhsdmx": "grp_opendata",
    "hp3b118_sdmxcb": "grp_corporate",
    "hp3b118_sdmximf": "grp_corporate",
    "hp3b114_auregs": "grp_corporate",
    "hp3b118_whogho": "grp_health",
    "hp3b118_parline": "grp_legal",
    "hp3b115_parl": "grp_legal",
    "hp3b115_skjustice": "grp_legal",
    "hp3b118_intlrecords": "grp_procurement",
    "hp3b115_proc": "grp_procurement",
    # Universities are Science by the group definition above (itgov_universita,
    # frgov_enseignement, hp3b41_jpuniwp, hp3b42_jpcptuni all are); hp3b57_jpedu is
    # 1,151 of 1,160 *.ac.jp university/college sites and had gone to Education
    # through its `education` category.
    "hp3b57_jpedu": "grp_science",
    # R6-07 collector-by-collector pass (2026-12-02): rows read by name and
    # category against the group each collector sat in. Each line is a collector
    # whose group contradicted what its rows are; counts are rows.
    #   hp3b68_webcams (86): webcams/river cameras, beside hp3b29a_webcams and
    #     hp3b30_jpcam, filed under Infrastructure by the `infrastructure` category.
    #   hp3b68_jpdisaster (4,199): ISUT/NIED flood-depth, damage and shelter data;
    #     Environment's description names "flood and disaster feeds". The word
    #     `disaster` in the key never matched a keyword (it has no `_` before it),
    #     so the category tie (safety 1,707 / environment 1,648) decided.
    #   hp3b22_pastechat (148, set above): 148 of 148 rows are Mastodon / Lemmy /
    #     PeerTube / Discourse / Nostr / Matrix directories (category social);
    #     none is a paste site.
    #   hp3b57_jpinfra (27): 16 community-radio broadcasters, 5 airports, 3 railways,
    #     3 tourism offices; the radio stations are the majority (media, as the
    #     community radio of hp3b69_jpmedia).
    #   hp3b54_jpwpmedia (15, set above): co-operatives, medical and land-surveyor
    #     associations, a zoo; "information/event" is the WordPress post type, not
    #     a publisher of media. Its label already says "public facilities & local bodies".
    #   korea_gov (41): 23 newspaper feeds, 16 KMA forecasts, 2 government; the
    #     precedent of seasia_gov / sasia_gov (mostly press).
    #   taiwan_gov (31): 21 Taiwan Stock Exchange / TPEx rows, 8 Legislative Yuan, 2 CWA.
    #   ua_legal (5): wanted-persons, stolen-vehicle, stolen-device, firearms and
    #     missing-persons registers of the Ministry of Internal Affairs (police).
    #   hp3b52_statsgov (2): ONS Algeria statistics releases + a Pakistani council's notices.
    #   bh_statistics, qa_statistics: one row each, air-quality / coastal environmental
    #     monitoring stations, not statistics offices.
    "hp3b68_webcams": "grp_surveillance", "hp3b68_jpdisaster": "grp_environment",
    # hp3b93_jpcam: operator-published Japanese cameras read from image walls and
    #   JavaScript-literal point files (batch 93), beside hp3b30_jpcam.
    "hp3b93_jpcam": "grp_surveillance",
    "hp3b93_camjpvendor": "grp_surveillance",
    "hp3b93_camjpvendor2": "grp_surveillance",
    "hp3b93_camjpimg": "grp_surveillance",
    "hp3b93_camjpops": "grp_surveillance",
    "hp3b93_camasia": "grp_surveillance",
    "hp3b93_camus": "grp_surveillance",
    "hp3b93_camfr": "grp_surveillance",
    "hp3b57_jpinfra": "grp_media", "korea_gov": "grp_media", "taiwan_gov": "grp_corporate",
    "ua_legal": "grp_safety", "hp3b52_statsgov": "grp_opendata",
    "bh_statistics": "grp_environment", "qa_statistics": "grp_environment",
    # CKAN / Socrata / OpenDataSoft PORTAL CATALOGUES filed under government because
    # their rows carry category `government`: the group description of Open data
    # portals names exactly these. Measured by name: ckanbulk 87/87 "every dataset",
    # socratacat 24/24, forgotten 51/51 "CKAN/Socrata dataset search", jpopendata
    # 155/155 CKAN organisations, jplocal 89/100, tokyo 88/90, portals 29/30.
    "hp3b34_ckanbulk": "grp_opendata", "hp3b34_socratacat": "grp_opendata", "hp3b29a_forgotten": "grp_opendata",
    "hp3b23_jpopendata": "grp_opendata", "hp3b23_jplocal": "grp_opendata", "hp30tokyo_tokyo": "grp_opendata",
    "hp3_portals": "grp_opendata", "hp3_gov": "grp_opendata",
    "hp3_infra": "grp_opendata",         # Statistics Norway / Netherlands / Finland databases, not infrastructure
    # GDPRhub decisions are data-protection DECISIONS (87 of 91, category legal 99%).
    "hp3b22_breachcat": "grp_legal",
    # Labour bureaus' notices, prefecture statistics pages, subsidy adoptions.
    "hp3b28_jpindustry": "grp_government",
    # FOI-request portals (Czech, German) and Wikimedia feeds; category government 75%.
    "hp3b19_media": "grp_government",
    # Regional "gov" beats whose sampled sources are mostly press (news 65% / 72%).
    "seasia_gov": "grp_media", "sasia_gov": "grp_media",
    # `international` is not a CATEGORY_GROUP key; without this line the collector
    # reached government only because 5 of 494 rows carry category `government`.
    "hp3b48_igo": "grp_government",
}

# Beat / suffix keyword -> group (longest match wins).
KEYWORDS = [
    ("company-registry", "grp_corporate"), ("professional-register", "grp_legal"), ("ip-registry", "grp_legal"),
    ("health-regulator", "grp_health"), ("public-finance", "grp_procurement"), ("travel-expenses", "grp_procurement"),
    ("anti-corruption", "grp_procurement"), ("gov-publications", "grp_government"), ("law-enforcement", "grp_safety"),
    ("foreign-affairs", "grp_government"), ("public-works", "grp_infrastructure"),
    ("procurement", "grp_procurement"), ("payroll", "grp_procurement"), ("payments", "grp_procurement"),
    ("customs", "grp_procurement"), ("tax", "grp_procurement"), ("aid", "grp_procurement"),
    ("opendata", "grp_opendata"), ("statistics", "grp_opendata"), ("microdata", "grp_opendata"), ("demographics", "grp_opendata"),
    ("research", "grp_science"), ("education", "grp_education"),
    ("health", "grp_health"),
    ("environment", "grp_environment"), ("hazard", "grp_environment"), ("disaster", "grp_environment"), ("hydrology", "grp_environment"),
    ("geodata", "grp_geo"), ("geography", "grp_geo"), ("geospatial", "grp_geo"),
    ("corporate", "grp_corporate"), ("finance", "grp_corporate"), ("markets", "grp_corporate"), ("business", "grp_corporate"),
    ("trade", "grp_corporate"), ("registry", "grp_corporate"), ("insolvency", "grp_corporate"), ("economy", "grp_corporate"),
    ("ip", "grp_legal"), ("legal", "grp_legal"), ("courts", "grp_legal"), ("legislative", "grp_legal"), ("parliament", "grp_legal"),
    ("sanctions", "grp_sanctions"), ("enforcement", "grp_safety"),
    ("transport", "grp_transport"), ("logistics", "grp_transport"),
    ("energy", "grp_infrastructure"), ("infrastructure", "grp_infrastructure"),
    ("news", "grp_media"), ("media", "grp_media"),
    ("government", "grp_government"), ("gov", "grp_government"), ("elections", "grp_government"), ("policy", "grp_government"),
    ("regulator", "grp_government"), ("regulatory", "grp_government"), ("permits", "grp_government"), ("property", "grp_government"),
    ("organizations", "grp_government"), ("projects", "grp_government"), ("labour", "grp_government"), ("gazette", "grp_government"),
    ("reference", "grp_osint"), ("people", "grp_social"),
    ("prefectural", "grp_government"), ("local", "grp_government"), ("state", "grp_government"),
]

# Majority category -> group (fallback).
CATEGORY_GROUP = {
    "government": "grp_government", "local-gov": "grp_government", "gov": "grp_government", "politics": "grp_government",
    "labour": "grp_government", "labor": "grp_government", "policy": "grp_government", "regulator": "grp_government",
    "regulatory": "grp_government", "gazette": "grp_government", "permits": "grp_government", "spending": "grp_procurement",
    "transparency": "grp_procurement", "procurement": "grp_procurement", "aid": "grp_procurement", "payroll": "grp_procurement",
    "public-finance": "grp_procurement",
    "legal": "grp_legal", "courts": "grp_legal", "parliament": "grp_legal", "legislative": "grp_legal", "licensing": "grp_legal",
    "disciplinary": "grp_legal", "legal-record": "grp_legal", "dispute-resolution": "grp_legal",
    "corporate": "grp_corporate", "economy": "grp_corporate", "finance": "grp_corporate", "business": "grp_corporate",
    "company-registry": "grp_corporate", "commerce": "grp_corporate", "commercial": "grp_corporate", "industry": "grp_corporate",
    "disclosure": "grp_corporate", "markets": "grp_corporate", "trade": "grp_corporate", "registry": "grp_corporate",
    "open-data": "grp_opendata", "opendata": "grp_opendata", "statistics": "grp_opendata", "microdata": "grp_opendata", "demographics": "grp_opendata",
    "research": "grp_science", "literature": "grp_science", "genomics": "grp_science", "education": "grp_education",
    "health": "grp_health", "clinical": "grp_health", "outbreak": "grp_health", "agriculture": "grp_health", "food": "grp_health",
    "environment": "grp_environment", "weather": "grp_environment", "wildfire": "grp_environment", "seismic": "grp_environment",
    "ocean": "grp_environment", "hazard": "grp_environment", "disaster": "grp_environment", "hydrology": "grp_environment",
    "earthobs": "grp_environment", "wildlife": "grp_environment", "geo": "grp_geo", "geodata": "grp_geo",
    "geography": "grp_geo", "geospatial": "grp_geo",
    "space": "grp_space", "spaceweather": "grp_space", "astronomy": "grp_space", "spaceflight": "grp_space",
    "physics": "grp_space", "satellite": "grp_space",
    "cyber": "grp_cyber", "threat": "grp_cyber", "advisory": "grp_cyber", "vulnerability": "grp_cyber", "security": "grp_cyber",
    "malware": "grp_cyber", "ransomware": "grp_cyber", "breach": "grp_cyber", "internet": "grp_cyber",
    "telecom": "grp_telecom", "infrastructure": "grp_infrastructure", "outage": "grp_infrastructure",
    "utility": "grp_infrastructure", "energy": "grp_infrastructure", "energy-grid": "grp_infrastructure",
    "transport": "grp_transport", "transit": "grp_transport", "logistics": "grp_transport", "maritime": "grp_transport",
    "aviation": "grp_transport", "airspace": "grp_transport", "navwarning": "grp_transport", "shipping": "grp_transport",
    "news": "grp_media", "wire": "grp_media", "media": "grp_media",
    "social": "grp_social", "classifieds": "grp_social", "marketplace": "grp_social",
    "police": "grp_safety", "crime": "grp_safety", "safety": "grp_safety", "defense": "grp_safety", "defence": "grp_safety",
    "conflict": "grp_safety", "public-safety": "grp_safety", "law-enforcement": "grp_safety", "enforcement": "grp_safety",
    "sanctions": "grp_sanctions",
    "culture": "grp_culture", "heritage": "grp_culture", "library": "grp_culture", "archive": "grp_culture",
    "tourism": "grp_culture", "directory": "grp_culture",
    "surveillance": "grp_surveillance", "webcam": "grp_surveillance", "cameras": "grp_surveillance",
    "investigation": "grp_osint", "reference": "grp_osint", "osint": "grp_osint", "intelligence": "grp_osint",
    "maintenance": "grp_internal", "enrichment": "grp_internal", "test": "grp_internal",
    # 2026-12-09: the 38 categories (818 sources) still unmapped once every SOURCE
    # got a topic of its own (CATEGORY_TOPIC below), not only every collector.
    "organization": "grp_government", "repository": "grp_science", "preprint": "grp_science",
    "materials": "grp_science", "funding": "grp_science", "transient": "grp_space",
    "flood": "grp_environment", "airquality": "grp_environment", "geology": "grp_environment",
    "radiation": "grp_environment", "volcano": "grp_environment", "land": "grp_geo",
    "humanitarian": "grp_procurement", "charity": "grp_procurement", "civil-society": "grp_social",
    "society": "grp_social", "migration": "grp_government", "care": "grp_health",
    "childcare": "grp_health", "animal-health": "grp_health", "recall": "grp_health",
    "armscontrol": "grp_safety", "emergency": "grp_safety", "watchlist": "grp_sanctions",
    "dns": "grp_telecom", "network": "grp_telecom", "censorship": "grp_telecom",
    "exploitation": "grp_cyber", "phishing": "grp_cyber", "piracy": "grp_cyber",
    "road": "grp_transport", "construction": "grp_infrastructure", "accessibility": "grp_government",
    "events": "grp_culture", "ordinance": "grp_legal", "legacy-gov": "grp_government",
    "analysis": "grp_osint",
    # 2026-11-14: categories that real sources carry and no rule mapped (they were
    # reaching a group only through the next category in a collector's histogram).
    "international": "grp_government", "regional": "grp_government", "organizations": "grp_government",
    "science": "grp_science", "biodiversity": "grp_science",
    "routing": "grp_telecom", "aviation-safety": "grp_transport", "maritime-safety": "grp_transport",
    "professional-register": "grp_legal", "ip-registry": "grp_legal", "ip": "grp_legal",
    "insolvency": "grp_corporate", "commodities": "grp_corporate", "payments": "grp_procurement",
    "anti-corruption": "grp_procurement", "travel-expenses": "grp_procurement", "customs": "grp_procurement",
    "tax": "grp_procurement", "local-history": "grp_culture", "civilian": "grp_geo",
    "fraud-alert": "grp_safety", "consumer-safety": "grp_safety", "elections": "grp_government",
    "foreign-affairs": "grp_government", "gov-publications": "grp_government", "projects": "grp_government",
    "property": "grp_government", "public-works": "grp_infrastructure", "health-regulator": "grp_health",
    "people": "grp_social", "technology": "grp_media", "lifestyle": "grp_media",
}

LABELS = {
    # The body-type split of batches 47/48 (2026-10-24). Each label names the
    # BODY TYPE the rows share; the register they came from is in the description.
    "frgov_mairies": ("France — mairies (municipal councils)", "フランス — 市町村役場",
                      "Town halls (mairies, mairies déléguées) from the service-public.fr local directory; municipal news feeds."),
    "frgov_social": ("France — municipal social action (CCAS) & care services", "フランス — 社会福祉・自立支援",
                     "CCAS/CIAS, departmental disability and autonomy houses (MDPH, MDA), elder-care information points, family and housing advice."),
    "frgov_intercommunal": ("France — intercommunalities (EPCI)", "フランス — 広域行政組合",
                            "Communautés de communes and d'agglomération, métropoles, syndicats."),
    "frgov_services_citoyens": ("France — citizen, youth & employment information services", "フランス — 市民・若者・雇用情報窓口",
                                "Missions locales, Info Jeunes, CIO/BIO, maisons de l'emploi, France services, France Rénov', GRETA."),
    "frgov_etat": ("France — state, regional & departmental administration", "フランス — 国・地域・県の行政機関",
                   "Prefectures, directions, departmental and regional councils, agencies and national bodies."),
    "frgov_securite": ("France — police, fire & rescue, access to justice", "フランス — 警察・消防・司法アクセス",
                       "Municipal police, SDIS fire and rescue, maritime rescue, victim-support and access-to-law offices, customs."),
    "frgov_sante": ("France — health & occupational-health services", "フランス — 保健・産業保健",
                    "Hospitals, SAMU, occupational-health services, cancer networks, health-insurance funds."),
    "frgov_ordres": ("France — professional orders & chambers", "フランス — 職業団体・会議所",
                     "Orders of physicians, lawyers, notaries and architects; chambers of trades and of commerce."),
    "frgov_enseignement": ("France — universities, grandes écoles & research", "フランス — 大学・グランゼコール・研究",
                           "Universities, écoles nationales, INSPE, CNRS and other research bodies."),
    "frgov_environnement": ("France — environment, nature & maritime affairs", "フランス — 環境・自然・海事",
                            "Hunting and fishing federations, regional nature parks, botanical conservatories, water agencies, maritime directorates, CAUE."),
    "frgov_culture": ("France — culture, heritage & French institutes abroad", "フランス — 文化・遺産・在外フランス文化機関",
                      "Instituts français, museums, national monuments, archives and libraries."),
    "itgov_scuole": ("Italy — schools (istituti comprensivi, licei, CPIA)", "イタリア — 学校",
                     "State schools from the IPA register: comprehensive and secondary institutes, licei, adult-education centres."),
    "itgov_universita": ("Italy — universities, conservatories & research institutes", "イタリア — 大学・音楽院・研究機関", None),
    "itgov_comuni": ("Italy — comuni (municipalities)", "イタリア — 市町村", None),
    "itgov_territoriali": ("Italy — unions of comuni, provinces, regions & local consortia", "イタリア — 広域自治体・県・州", None),
    "itgov_ordini": ("Italy — professional orders & colleges", "イタリア — 職業団体",
                     "Ordini and collegi of physicians, engineers, architects, accountants, nurses; notarial councils."),
    "itgov_sanita": ("Italy — health authorities, hospitals & care institutions", "イタリア — 保健機関・病院・福祉施設",
                     "ASL/ASP, hospital trusts, IRCCS, care homes and IPAB welfare institutions."),
    "itgov_camere": ("Italy — chambers of commerce", "イタリア — 商工会議所", None),
    "itgov_servizi_pubblici": ("Italy — public-service operators & utilities", "イタリア — 公共サービス事業者",
                               "IPA 'gestori di pubblici servizi' and public companies: water, waste, transport, energy and port operators."),
    "itgov_ambiente": ("Italy — parks, protected areas, land & water consortia", "イタリア — 公園・保護区・土地改良", None),
    "itgov_cultura": ("Italy — culture, sport & tourism bodies", "イタリア — 文化・スポーツ・観光", None),
    "itgov_altri": ("Italy — other public bodies (IPA)", "イタリア — その他の公的機関",
                    "Agencies, consortia, foundations and commissioner structures the body's name alone does not type."),
    "news_northam": ("Press — United States & Canada", "報道 — 米国・カナダ", None),
    "news_latam": ("Press — Latin America & Caribbean", "報道 — 中南米・カリブ", None),
    "news_europe_west": ("Press — Western, Northern & Southern Europe", "報道 — 西欧・北欧・南欧", None),
    "news_europe_east": ("Press — Eastern Europe, Russia, Caucasus & Central Asia", "報道 — 東欧・ロシア・コーカサス・中央アジア", None),
    "news_mena": ("Press — Middle East & North Africa", "報道 — 中東・北アフリカ", None),
    "news_africa": ("Press — Sub-Saharan Africa", "報道 — サブサハラ・アフリカ", None),
    "news_asia_pacific": ("Press — Asia & Pacific", "報道 — アジア・太平洋", None),
    "osint": ("Hand-written OSINT pivots", "手書きOSINTピボット",
              "Entity-pivot collectors written by hand in collectors/sources/ — asked about an entity, not scheduled."),
    "gnews": ("Google News editions", "Google ニュース 国別・トピック別",
              "Google News RSS by country and topic (gnews-top-*, gnews-<cc>-<topic>)."),
    "gnews_monitors": ("Google News keyword monitors", "Google ニュース キーワード監視",
                       "Google News searches for OSINT keywords (gnews-mon-*)."),
    "world_outlets": ("News outlets worldwide", "世界の報道機関", "National and regional newspapers, broadcasters and wires."),
    "thinktanks": ("Think tanks & policy analysis", "シンクタンク・政策分析", None),
    "trade_press": ("Specialist & trade press", "専門誌", "Maritime, aviation, space, energy, health and conflict-analysis publications."),
    "ngo_rights": ("NGOs, rights & press freedom", "NGO・人権・報道の自由", None),
    "conflict_press": ("Conflict, defence & investigative press", "紛争・防衛・調査報道", None),
    "arxiv": ("arXiv preprint feeds", "arXiv プレプリント", "One feed per arXiv category."),
    "science_press": ("Science & technology press", "科学・技術メディア", None),
    "finance_press": ("Markets & crypto press", "金融・暗号資産メディア", None),
    "osm": ("OpenStreetMap — taginfo & changesets", "OpenStreetMap タグ・変更セット", None),
    "reddit": ("Reddit regional & thematic multireddits", "Reddit 地域・テーマ別", "One feed per multireddit (reddit-group-*)."),
    "hp3b28_jpdb": ("Japan — CiNii Research (batch 28)", "日本 CiNii Research", None),
    "hp3_inat": ("iNaturalist — species observations", "iNaturalist 生物観測",
                 "Three recency feeds read down the API's own keyset cursor, so a "
                 "live head does not drift under the walk."),
    "hp3b55_atparl": ("Austria — Parliament materials (batch 55)", "オーストリア議会 資料",
                      "The Austrian Parliament's whole materials index, read as seven "
                      "complete legislative-period slices."),
    # hand-written family labels that had no human name
    "geopolitics": ("Geopolitics, defence & conflict", "地政学・防衛・紛争", None),
    "aviation": ("Aviation & airspace", "航空・空域", None),
    "energy": ("Energy & commodities", "エネルギー・資源", None),
    "economy": ("Economy & economic statistics", "経済・経済統計", None),
    "transparency": ("Transparency & political finance", "透明性・政治資金", None),
    "finance": ("Financial regulators & registers", "金融規制・登録", None),
    "finreg": ("Financial regulation", "金融規制", None),
    "industry": ("Industry & manufacturing", "産業・製造", None),
    "commercial": ("Commercial & press releases", "商業・プレスリリース", None),
    "geospatial": ("Geospatial data", "地理空間データ", None),
    "culture": ("Culture & heritage", "文化・遺産", None),
    "tourism": ("Tourism", "観光", None),
    "agriculture": ("Agriculture & wildlife", "農業・野生生物", None),
    "food": ("Food safety", "食品安全", None),
    "safety": ("Public safety", "公共安全", None),
    "crime": ("Crime", "犯罪", None),
    "defense": ("Defense", "防衛", None),
    "marketplace": ("Marketplaces", "マーケットプレイス", None),
    "classifieds": ("Classifieds", "クラシファイド広告", None),
    "intelligence": ("Intelligence & event data", "インテリジェンス・イベントデータ", None),
    "government": ("Government feeds", "政府・自治体フィード", "Scheduled feeds from national and municipal government sites."),
    "academic": ("Academic and research feeds", "学術・研究フィード", None),
    "science": ("Science feeds", "科学フィード", None),
    "europe_data": ("European open data", "欧州オープンデータ", None),
    "europe_news": ("European news", "欧州ニュース", None),
    "europe_env": ("European environment", "欧州環境", None),
    "europe_gov": ("European government", "欧州政府", None),
    "fr_opendata": ("France — open data", "フランス オープンデータ", None),
    "fr_prefectural": ("France — prefectures", "フランス 県", None),
    "de_opendata": ("Germany — open data", "ドイツ オープンデータ", None),
    "ch_opendata": ("Switzerland — open data", "スイス オープンデータ", None),
    "us_opendata": ("United States — open data", "米国 オープンデータ", None),
    "us_state": ("United States — states", "米国 州", None),
    "latam_data": ("Latin America — open data", "中南米 オープンデータ", None),
    "africa_gov": ("Africa — government", "アフリカ 政府", None),
    "oceania_data": ("Oceania — open data", "オセアニア オープンデータ", None),
    "jp_prefectural": ("Japan — prefectural portals", "日本 都道府県ポータル", None),
    "jp_local": ("Japan — municipalities", "日本 市区町村", None),
    "jp_river": ("Japan — rivers and flood", "日本 河川・洪水", None),
    "disaster": ("Disaster and hazard", "災害・ハザード", None),
    "environment": ("Environment", "環境", None),
    "earthobs": ("Earth observation", "地球観測", None),
    "space": ("Space", "宇宙", None), "satellite": ("Satellites", "衛星", None),
    "cyber": ("Cyber threat intelligence", "サイバー脅威情報", None),
    "security": ("Security advisories", "セキュリティ勧告", None),
    "infrastructure": ("Infrastructure", "インフラ", None), "transport": ("Transport", "交通", None),
    "maritime": ("Maritime", "海事", None), "telecom": ("Telecom and networks", "通信・ネットワーク", None),
    "statistics": ("Statistics", "統計", None), "health": ("Health", "保健・医療", None),
    "legal": ("Legal", "法務", None), "news": ("News", "ニュース", None),
    "sanctions": ("Sanctions lists", "制裁リスト", None), "social": ("Social platforms", "ソーシャル", None),
    "camera-discovery": ("Camera discovery", "カメラ探索", "The per-channel camera discovery fan-out (one source per channel)."),
    "_maint": ("Maintenance pods", "保守ポッド", "Internal pipeline pods — not data sources."),
    "_enrich": ("Enrichment pods", "エンリッチメントポッド", "Internal enrichment pods — not data sources."),
    "_test": ("Test fixtures", "テスト用", "Fixtures for the test suite — not data sources."),
    "_probe": ("Probe tools", "プローブ", "Operator probe tools — not data sources."),
    "_breach": ("Breach corpus", "漏洩コーパス", None),
    "hp_world_osint": ("World OSINT tools (passive)", "ワールドOSINTツール", None),
    "hp_world_supply": ("World supply-chain production sites (Wikidata)", "世界のサプライチェーン生産拠点", None),
    "hp3b25_jpmedia": ("Japan — media (batch 25)", "日本 メディア", None),
    "hp3b25_jpkeizai": ("Japan — business press (batch 25)", "日本 経済メディア", None),
    "hp3b30_jpscada": ("Japan — SCADA and infrastructure telemetry (batch 30)", "日本 SCADA・インフラ", None),
    "hp3b25_jppolice": ("Japan — prefectural police (batch 25)", "日本 都道府県警察", None),
    "hp3b28_jppolice": ("Japan — police notices (batch 28)", "日本 警察情報", None),
    "hp30tokyo_tokyocrime": ("Tokyo — crime and police", "東京 犯罪・警察", None),
    "hp3b30_jpbank2": ("Japan — banks (batch 30)", "日本 銀行", None),
    "hp3b23_jpmuni": ("Japan — municipalities (batch 23)", "日本 市区町村", None),
    "hp3b25_jpmuni2": ("Japan — municipalities (batch 25)", "日本 市区町村", None),
    "hp3b29a_webcams": ("Public webcams (batch 29)", "公開ウェブカメラ", None),
    "hp3b30_jpcam": ("Japan — webcams (batch 30)", "日本 ウェブカメラ", None),
    "hp3b33_supplychain": ("Software supply chain and package registries (batch 33)", "ソフトウェア・サプライチェーン", None),
    "hp3b22_pastechat": ("Fediverse, forum & relay directories — Mastodon, Lemmy, PeerTube, Discourse, Nostr, Matrix (batch 22)", "フェディバース・フォーラム・リレー一覧", None),
    "hp3b22_extortion": ("Extortion and ransomware leak sites (batch 22)", "恐喝・ランサムウェア", None),
    "hp3b22_deeparchive": ("Web archives (batch 22)", "ウェブアーカイブ", None),
    "hp3b35_jpweko": ("Japan — JAIRO Cloud repositories (batch 35)", "日本 機関リポジトリ", None),
    "hp3b91_jpweko": ("Japan — more JAIRO Cloud repositories, records search (batch 91)", "日本 機関リポジトリ（検索）", None),
    "hp3b30_jplibrary": ("Japan — libraries (batch 30)", "日本 図書館", None),
    # batches 41/42: WordPress REST feeds read from the hosts' own route tables
    "hp3b41_jpcorpwp": ("Japan — company websites, WordPress feeds (batch 41)", "日本 企業サイト WordPress", None),
    "hp3b41_jpuniwp": ("Japan — university websites, WordPress feeds (batch 41)", "日本 大学サイト WordPress", None),
    "hp3b41_jpbankwp": ("Japan — bank websites, WordPress feeds (batch 41)", "日本 銀行サイト WordPress", None),
    "hp3b41_jpmuniwp": ("Japan — municipal websites, WordPress feeds (batch 41)", "日本 自治体サイト WordPress", None),
    "hp3b42_jpcptcorp": ("Japan — company sites, WordPress custom post types (batch 42)", "日本 企業サイト カスタム投稿", None),
    "hp3b42_jppages": ("Japan — company sites, WordPress pages (batch 42)", "日本 企業サイト 固定ページ", None),
    "hp3b42_jpusers": ("Japan — company sites, WordPress authors (batch 42)", "日本 企業サイト 投稿者", None),
    "hp3b42_jpcptuni": ("Japan — university sites, WordPress custom post types (batch 42)", "日本 大学サイト カスタム投稿", None),
    "hp3b42_jpcptmuni": ("Japan — municipal sites, WordPress custom post types (batch 42)", "日本 自治体サイト カスタム投稿", None),
    "hp3b42_jpcptbank": ("Japan — bank sites, WordPress custom post types (batch 42)", "日本 銀行サイト カスタム投稿", None),
    "jp_webmedia": ("Japan — web media & blogs, RSS (batches 43/44)", "日本 ウェブメディア・ブログ RSS", "400 Japanese online magazines, tech and lifestyle blogs, tourism and business sites (jp-b43-*, jp-b44-*)."),
    # batch 45: hosts already live in the registry under another endpoint, asked for their WordPress REST root
    "hp3b45_jpwpmedia": ("Japan — online media & magazines, WordPress collections (batch 45)", "日本 ウェブメディア WordPress", None),
    "hp3b45_jpwpcorp": ("Japan — company sites, WordPress collections (batch 45)", "日本 企業サイト WordPress（45）", None),
    "hp3b45_jpwporg": ("Japan — associations & professional bodies, WordPress collections (batch 45)", "日本 団体・士業 WordPress", None),
    "hp3b54_jpwporg": ("Japan — associations & co-ops: the information and event collections batch 49 missed (batch 54)", "日本 団体 お知らせ・行事", None),
    "hp3b54_jpwpmedia": ("Japan — public facilities & local bodies: information and event collections (batch 54)", "日本 公共施設 お知らせ・行事", None),
    "hp3b54_jpwpcorp": ("Japan — corporate sites: information collections (batch 54)", "日本 企業サイト お知らせ", None),
    "hp3b45_jpwpculture": ("Japan — libraries & culture, WordPress collections (batch 45)", "日本 図書館・文化 WordPress", None),
    "hp3b45_jpwpcyber": ("Japan — security organisations, WordPress collections (batch 45)", "日本 セキュリティ団体 WordPress", None),
    "hp3b45_jpwpscience": ("Japan — research institutions, WordPress collections (batch 45)", "日本 研究機関 WordPress", None),
    "hp3b45_jpwpenv": ("Japan — hazard & geospatial sites, WordPress collections (batch 45)", "日本 防災・地理空間 WordPress", None),
    "hp3b45_jpwpgov": ("Japan — government sites, WordPress collections (batch 45)", "日本 政府サイト WordPress", None),
    # batch 49: member organisations of nationwide federations, asked for their WordPress REST root
    "hp3b49_jpwpmedical": ("Japan — medical, pharmacist, nursing & veterinary associations (batch 49)", "日本 医師会・薬剤師会・看護協会・獣医師会", None),
    "hp3b49_jpwpagri": ("Japan — JA cooperatives, NOSAI & agricultural committees (batch 49)", "日本 JA・NOSAI・農業委員会", None),
    "hp3b49_jpwpcci": ("Japan — chambers of commerce & industry (batch 49)", "日本 商工会議所", None),
    "hp3b49_jpwpcommerce": ("Japan — corporate-tax associations 法人会 (batch 49)", "日本 法人会", None),
    "hp3b49_jpwpcoop": ("Japan — consumer, fishery & labour co-operatives (batch 49)", "日本 生協・漁協・労金", None),
    "hp3b49_jpwpjc": ("Japan — Junior Chamber local organisations (batch 49)", "日本 青年会議所", None),
    "hp3b49_jpwpprof": ("Japan — professional bodies: tax, legal, labour, architects, realtors (batch 49)", "日本 士業団体", None),
    "hp3b49_jpwpfire": ("Japan — fire departments & fire-chief associations (batch 49)", "日本 消防本部・消防長会", None),
    "hp3b49_jpwpwelfare": ("Japan — social welfare councils (batch 49)", "日本 社会福祉協議会", None),
    "hp3b49_jpwpculture": ("Japan — public cultural facilities, zoos & aquariums (batch 49)", "日本 公立文化施設・動物園・水族館", None),
    "hp3b49_jpwpedu": ("Japan — junior-college & private-university associations (batch 49)", "日本 短大協会・私大協", None),
    # batch 95: public records and open information, one table per beat (group in OVERRIDES)
    "hp3b95_cacams": ("Canada — traffic, enforcement & border cameras operators publish (batch 95)", "カナダ 交通・取締・国境カメラ", None),
    "hp3b95_calegal": ("Canada — court & tribunal decisions, provincial public registers (batch 95)", "カナダ 裁判・審判所判断・州公的登録簿", None),
    "hp3b95_caopen": ("Canada — federal & provincial open information, Parliament (batch 95)", "カナダ 連邦・州の公開情報・議会", None),
    "hp3b95_cnlegal": ("China — regulator penalties, sanctions, blacklists & court notices (batch 95)", "中国 行政処罰・制裁・ブラックリスト・裁判所公告", None),
    "hp3b95_cnopen": ("China — government notices, policy documents & appointments (batch 95)", "中国 政府公告・政策文書・人事", None),
    "hp3b95_cnrecords": ("China — government disclosure directories (Guangdong gkmlpt), bankruptcy & credit records (batch 95)", "中国 政府情報公開目録（広東）・破産・信用記録", None),
    "hp3b95_eucams": ("Europe — traffic, webcam & enforcement camera registers (batch 95)", "欧州 交通・ウェブ・取締カメラ", None),
    "hp3b95_eueast": ("Nordics & Central/Eastern Europe — court decisions, case registers & gazettes (batch 95)", "北欧・中東欧 判決・事件登録・官報", None),
    "hp3b95_eulegal": ("EU, Germany, Austria, Switzerland, Netherlands, Ireland — decisions, gazettes & registers (batch 95)", "EU・独墺瑞蘭愛 判決・官報・登録簿", None),
    "hp3b95_euopen": ("Europe — EU agencies, parliaments, statistics, registers & geo (batch 95)", "欧州 EU機関・議会・統計・登録簿・地理", None),
    "hp3b95_eusouth": ("Southern Europe — gazettes, court decisions, procurement & appointments (batch 95)", "南欧 官報・判決・調達・任命", None),
    "hp3b95_filings": ("Corporate filings, exchange disclosures, central-bank data & crypto (batch 95)", "企業開示・取引所開示・中央銀行データ・暗号資産", None),
    "hp3b95_frlegal": ("France — courts, gazettes, sanctions & registers (batch 95)", "フランス 裁判所・官報・制裁・登録簿", None),
    "hp3b95_fropen": ("France — open data: risks, geo, water, research, culture & transport (batch 95)", "フランス オープンデータ（リスク・地理・水・研究・文化・交通）", None),
    "hp3b95_hazards": ("Hazards, alerts, air, radiation, recalls & disease feeds (batch 95)", "災害・警報・大気・放射線・リコール・感染症", None),
    "hp3b95_infra": ("Infrastructure — radio licences, grid & energy portals, geo services (batch 95)", "インフラ 無線局免許・電力網・エネルギー・地理", None),
    "hp3b95_intlwanted": ("International wanted notices, sanctions, debarment & PEP datasets (batch 95)", "国際手配・制裁・取引停止・PEP", None),
    "hp3b95_jplegal": ("Japan — court notices, police wanted & missing notices, MLIT negative information, political funding (batch 95)", "日本 裁判所公示・警察手配・行方不明・国交省ネガティブ情報・政治資金", None),
    "hp3b95_jpopen": ("Japan — labour bureaus, JMA, transit, coordinate pivots, municipal & academic feeds (batch 95)", "日本 労働局・気象庁・交通・座標・自治体・大学フィード", None),
    "hp3b95_jprecords": ("Japan — assembly minutes & video person search, municipal records (batch 95)", "日本 議会会議録・映像の人名検索・自治体記録", None),
    "hp3b95_netintel": ("Network intelligence — RDAP servers, RIR/NIR entities, routing, CT & IP ranges (batch 95)", "ネットワーク情報 RDAP・RIR・経路・CT・IP帯", None),
    "hp3b95_news": ("News — national, regional & local newsroom feeds (batch 95)", "ニュース 全国・地方紙フィード", None),
    "hp3b95_peoplesearch": ("People search — public profile and username lookups without login (batch 95)", "人物検索 公開プロフィール・ユーザー名", None),
    "hp3b95_research": ("Research — journals, theses, repositories, patents & grants (batch 95)", "研究 学術誌・学位論文・リポジトリ・特許・助成", None),
    "hp3b95_social": ("Social — fediverse, forums, wikis & public video channels (batch 95)", "ソーシャル フェディバース・フォーラム・ウィキ・動画", None),
    "hp3b95_transport": ("Transport — bike share, transit, aviation & maritime data (batch 95)", "交通 シェアサイクル・公共交通・航空・海事", None),
    "hp3b95_ukcams": ("UK — CCTV, traffic & safety camera registers (batch 95)", "英国 防犯・交通・安全カメラ", None),
    "hp3b95_ukcourts": ("UK — case law, tribunals, gazette notices & legal registers (batch 95)", "英国 判例・審判所・官報公告・法的登録簿", None),
    "hp3b95_ukopen": ("UK — Parliament, legislation, statistics & planning (batch 95)", "英国 議会・法令・統計・都市計画", None),
    "hp3b95_ukrecords": ("UK — food hygiene, police, wanted & missing, political finance, companies (batch 95)", "英国 食品衛生・警察・手配・政治資金・企業", None),
    "hp3b95_uscams": ("USA — wildfire, webcam & road cameras operators publish (batch 95)", "米国 山火事・ウェブ・道路カメラ", None),
    "hp3b95_uscourts": ("USA — court opinions, dockets & oral arguments (batch 95)", "米国 判決・訴訟記録・口頭弁論", None),
    "hp3b95_usfed": ("USA — federal agency search pivots and register feeds (batch 95)", "米国 連邦機関の検索・登録簿", None),
    "hp3b95_usjail": ("USA — jail rosters, bookings, inmate & probation records (batch 95)", "米国 拘置所名簿・逮捕記録・受刑者・保護観察", None),
    "hp3b95_uslocal": ("USA — state, county & city public records (batch 95)", "米国 州・郡・市の公的記録", None),
    "hp3b95_usrecords": ("USA — licences, discipline, Medicare enrolment, campaign finance, business & property records (batch 95)", "米国 免許・懲戒・メディケア・政治資金・企業・不動産記録", None),
    "hp3b95_ussexoff": ("USA — sex-offender and gun-offender registries (batch 95)", "米国 性犯罪者・銃犯罪者登録", None),
    "hp3b95_uswanted": ("USA — wanted & missing persons, exclusion lists, registers & DOJ prosecutions (batch 95)", "米国 指名手配・行方不明・除外リスト・司法省訴追", None),
    # collector keys batch 95 rows declare by subject (collector= in the manifest)
    "infra_energy_eu": ("Europe — electricity generation, prices & flows (Energy-Charts)", "欧州 発電・価格・電力潮流（Energy-Charts）", None),
    "infra_energy_fr": ("France — electricity & gas network data (ODRÉ, GRDF)", "フランス 電力・ガス網データ", None),
    "infra_energy_es": ("Spain — electricity grid & market data (REE)", "スペイン 電力網・市場データ", None),
    "infra_energy_gb": ("Great Britain — electricity system & network data (Elexon, network operators)", "英国 電力系統・配電網データ", None),
    "infra_energy_be": ("Belgium — electricity grid data (Elia, Fluvius)", "ベルギー 電力網データ", None),
    "infra_energy_ca": ("Canada — electricity market reports (IESO)", "カナダ 電力市場レポート", None),
    "infra_energy_dk": ("Denmark — energy data (Energinet)", "デンマーク エネルギーデータ", None),
    "infra_energy_us": ("USA — grid operator data (NYISO, CAISO)", "米国 系統運用者データ", None),
    "infra_energy_pl": ("Poland — power system data (PSE)", "ポーランド 電力系統データ", None),
    "infra_energy_no": ("Norway — water, energy and hydropower data (NVE)", "ノルウェー 水資源・エネルギー（NVE）", None),
    "infra_energy_ie": ("Ireland — electricity grid data (EirGrid)", "アイルランド 電力網データ", None),
    "infra_energy_de": ("Germany — energy installations register (Marktstammdatenregister)", "ドイツ エネルギー設備登録（MaStR）", None),
    "infra_gas_eu": ("Europe — gas transmission data (ENTSOG Transparency Platform)", "欧州 ガス輸送データ（ENTSOG）", None),
    "infra_geo_ch": ("Switzerland — federal infrastructure registers (geo.admin.ch)", "スイス 連邦インフラ登録（geo.admin.ch）", None),
    "infra_osm": ("OpenStreetMap infrastructure by place (Overpass)", "OpenStreetMap インフラ（Overpass）", None),
    "infra_space": ("Space object catalogues (GCAT)", "宇宙物体カタログ（GCAT）", None),
    "infra_telecom_jp": ("Japan — radio station licences (MIC)", "日本 無線局免許（総務省）", None),
    "infra_address_nl": ("Netherlands — addresses and buildings (Kadaster BAG)", "オランダ 住所・建物（BAG）", None),
    "infra_dams_us": ("USA — National Inventory of Dams", "米国 ダム台帳（NID）", None),
}
for _k, _g in {
    "hp3b95_cacams": "grp_surveillance", "hp3b95_eucams": "grp_surveillance",
    "hp3b95_ukcams": "grp_surveillance", "hp3b95_uscams": "grp_surveillance",
    "hp3b95_calegal": "grp_legal", "hp3b95_cnlegal": "grp_legal", "hp3b95_eueast": "grp_legal",
    "hp3b95_eulegal": "grp_legal", "hp3b95_eusouth": "grp_legal", "hp3b95_frlegal": "grp_legal",
    "hp3b95_jplegal": "grp_legal", "hp3b95_ukcourts": "grp_legal", "hp3b95_uscourts": "grp_legal",
    "hp3b95_caopen": "grp_government", "hp3b95_cnopen": "grp_government",
    "hp3b95_cnrecords": "grp_government", "hp3b95_euopen": "grp_government",
    "hp3b95_jpopen": "grp_government", "hp3b95_jprecords": "grp_government",
    "hp3b95_ukopen": "grp_government", "hp3b95_ukrecords": "grp_government",
    "hp3b95_usfed": "grp_government", "hp3b95_uslocal": "grp_government",
    "hp3b95_usrecords": "grp_government", "hp3b95_fropen": "grp_opendata",
    "hp3b95_filings": "grp_corporate", "hp3b95_hazards": "grp_environment",
    "hp3b95_infra": "grp_infrastructure", "hp3b95_intlwanted": "grp_sanctions",
    "hp3b95_netintel": "grp_telecom", "hp3b95_news": "grp_media",
    "hp3b95_peoplesearch": "grp_social", "hp3b95_social": "grp_social",
    "hp3b95_research": "grp_science", "hp3b95_transport": "grp_transport",
    "hp3b95_usjail": "grp_safety", "hp3b95_ussexoff": "grp_safety", "hp3b95_uswanted": "grp_safety",
    "infra_gas_eu": "grp_infrastructure", "infra_dams_us": "grp_infrastructure",
    "infra_geo_ch": "grp_geo", "infra_osm": "grp_geo", "infra_address_nl": "grp_geo",
    "infra_space": "grp_space", "infra_telecom_jp": "grp_telecom",
}.items():
    OVERRIDES[_k] = _g
for _k in [k for k in LABELS if k.startswith("infra_energy_")]:
    OVERRIDES[_k] = "grp_infrastructure"


# 2026-11-14 classification audit: human labels for the hp-table collectors
# that fell back to humanise()'s "<beat> (batch N)" file-name form. Each label
# was written from a sample of the collector's own source names, not from the
# key. A label states the beat's CONTENT; the "(batch N)" suffix is kept only
# as provenance. Where a beat is a mixed bag the label says so ("assorted").
LABELS_AUDIT = {
    # ArcGIS REST / OGC WFS layer beats (batches 46-63)
    "hp3b46_arcgislayers": "ArcGIS layers — assorted city, county & agency servers (batch 46)",
    "hp3b53_arcgislayers": "ArcGIS layers — assorted city, county & agency servers (batch 53)",
    "hp3b58_arcgis": "ArcGIS layers — agency GIS servers: EEA air quality, FEMA, state agencies (batch 58)",
    "hp3b58_arcgis2": "ArcGIS layers — county & state GIS servers, set 2 (batch 58)",
    "hp3b58_arcgis3": "ArcGIS layers — state environment & natural-resources servers, set 3 (batch 58)",
    "hp3b59_jpgis": "Japan — municipal & prefectural ArcGIS layers (batch 59)",
    "hp3b60_us": "United States — city & county ArcGIS layers (batch 60)",
    "hp3b84_cmspd": "United States — CMS Provider Data Catalog datasets (batch 84)",
    "hp3b84_openpay": "United States — CMS Open Payments datasets (batch 84)",
    "hp3b84_hcgov": "United States — HealthCare.gov datasets (batch 84)",
    "hp3b85_medicaid": "United States — Medicaid and CHIP open data (data.medicaid.gov, batch 85)",
    "hp3b85_hcgov": "United States — HealthCare.gov datasets, older editions (batch 85)",
    "hp3b60_eu": "Europe — council & municipal ArcGIS layers (batch 60)",
    "hp3b61_us": "United States — municipal & county ArcGIS layers (batch 61)",
    "hp3b61_jp": "Japan — prefectural & city GIS ArcGIS layers (batch 61)",
    "hp3b62_eu": "Europe — municipal & regional ArcGIS layers (batch 62)",
    "hp3b63_euwfs": "Europe — OGC WFS layers from national and regional geoportals (batch 63)",
    "hp3b86_wfslatam": "Latin America — WFS layers from government GeoServers (batch 86)",
    "hp3b86_wfsnamerica": "North America — WFS layers from government and library GeoServers (batch 86)",
    "hp3b86_wfsasiapac": "Asia-Pacific — WFS layers from government GeoServers (batch 86)",
    "hp3b86_wfsafrica": "Africa — WFS layers from regional and national GeoServers (batch 86)",
    "hp3b86_wfsintl": "International bodies — WFS layers from open GeoServers (batch 86)",
    "hp3b86_wfseurope": "Europe — WFS layers from city, regional and agency GeoServers (batch 86)",
    "hp3b87_wfslatam": "Latin America — more WFS layers from government GeoServers (batch 87)",
    "hp3b87_wfsnamerica": "North America — more WFS layers from government and library GeoServers (batch 87)",
    "hp3b87_wfsasiapac": "Asia-Pacific — more WFS layers from government GeoServers (batch 87)",
    "hp3b87_wfsafrica": "Africa — more WFS layers from regional and national GeoServers (batch 87)",
    "hp3b87_wfsintl": "International bodies — more WFS layers from open GeoServers (batch 87)",
    "hp3b87_wfseurope": "Europe — more WFS layers from city, regional and agency GeoServers (batch 87)",
    "hp3b88_wfslatam": "Latin America — the rest of the measured WFS layers from government GeoServers (batch 88)",
    "hp3b88_wfsnamerica": "North America — the rest of the measured WFS layers from government and library GeoServers (batch 88)",
    "hp3b88_wfsasiapac": "Asia-Pacific — the rest of the measured WFS layers from government GeoServers (batch 88)",
    "hp3b88_wfsafrica": "Africa — the rest of the measured WFS layers from regional and national GeoServers (batch 88)",
    "hp3b88_wfsintl": "International bodies — the rest of the measured WFS layers from open GeoServers (batch 88)",
    "hp3b88_wfseurope": "Europe — the rest of the measured WFS layers from city, regional and agency GeoServers (batch 88)",
    "hp3b90_wfslatam": "Latin America — further WFS layers from government GeoServers (batch 90)",
    "hp3b90_wfsnamerica": "North America — further WFS layers from government and library GeoServers (batch 90)",
    "hp3b90_wfsasiapac": "Asia-Pacific — further WFS layers from government GeoServers (batch 90)",
    "hp3b90_wfsafrica": "Africa — further WFS layers from regional and national GeoServers (batch 90)",
    "hp3b90_wfsintl": "International bodies — further WFS layers from open GeoServers (batch 90)",
    "hp3b90_wfseurope": "Europe — further WFS layers from city, regional and agency GeoServers (batch 90)",
    "hp3b89_parties": "World — feeds political parties declare on their own homepages (batch 89)",
    "hp3b89_unions": "World — feeds labour unions declare on their own homepages (batch 89)",
    "hp3b89_airports": "World — feeds airports and airfields declare on their own homepages (batch 89)",
    "hp3b89_ports": "World — feeds ports and port authorities declare on their own homepages (batch 89)",
    "hp3b89_exchanges": "World — feeds stock and commodity exchanges declare on their own homepages (batch 89)",
    "hp3b94_parties": "World — more feeds political parties declare on their own homepages (batch 94)",
    "hp3b94_unions": "World — more feeds labour unions declare on their own homepages (batch 94)",
    "hp3b100_jpgeo": "Japan — open geospatial, transport, population, radar and indicator catalogues (batch 100)",
    "hp3b100_jpstats": "Japan — coast guard accidents, police traffic records and exchange statistics (batch 100)",
    "hp3b100_jpmlit": "Japan — MLIT 2021 road and street traffic census prefecture tables (batch 100)",
    "hp3b101_jpdisaster": "Japan — NIED K-NET stations, Hi-net AQUA CMT and J-SHIS mesh APIs (batch 101)",
    "hp3b101_jpwater": "Japan — MLIT river station registers and MOE environmental radiation measurements (batch 101)",
    "hp3b102_jpcorp": "Japan — corporate registries, filings, ownership and insolvency notices (batch 102)",
    "hp3b102_jplegal2": "Japan — courts, enforcement, sanctions, PEP and regulatory discipline (batch 102)",
    "hp3b102_jpprop": "Japan — property, land and public auction registers (batch 102)",
    "hp3b102_jplic": "Japan — license, permit and professional registers (batch 102)",
    "hp3b102_jpproc": "Japan — procurement awards, tenders and public contracts (batch 102)",
    "hp3b116_beparl": "Belgium — Flemish Parliament open data API: members, committees, meetings (batch 116)",
    "hp3b116_chproc": "Switzerland — simap.ch public procurement projects (batch 116)",
    "hp3b116_nofoi": "Norway — eInnsyn public records journal: search, newest entries, bodies (batch 116)",
    "hp3b116_ogces": "Spain — IDEE and IGN OGC API Features collections (batch 116)",
    "hp3b116_ogcflanders": "Flanders — Digitaal Vlaanderen OGC API Features collections (batch 116)",
    "hp3b116_ogcnl": "Netherlands — PDOK OGC API Features collections (batch 116)",
    "hp3b116_ogcnordic": "Norway — NGU geological survey OGC API Features collections (batch 116)",
    "hp3b116_ogcnrw": "North Rhine-Westphalia — Geobasis NRW OGC API Features collections (batch 116)",
    "hp3b116_ogcpt": "Portugal — DGT OGC API Features collections (batch 116)",
    "hp3b116_ukplan": "United Kingdom — PlanIt planning applications search and recent changes (batch 116)",
    "hp3b117_ckanopencanada": "Canada — Open Government Canada datastore tables (batch 117)",
    "hp3b117_ckanquebec": "Canada — Données Québec datastore tables (batch 117)",
    "hp3b117_ckanbc": "Canada — BC Data Catalogue datastore tables (batch 117)",
    "hp3b117_ckansearchca": "Canada — public registers searched by name: penalties, licences, contracts, disclosures (batch 117)",
    "hp3b113_mydata": "Malaysia — data.gov.my / OpenDOSM data catalogue tables (batch 113)",
    "hp3b113_sgdata": "Singapore — data.gov.sg agency datasets through datastore_search (batch 113)",
    "hp3b113_sgreg": "Singapore — register and regulator entity pivots (data.gov.sg q=, MAS) (batch 113)",
    "hp3b113_wpsea": "Southeast Asia — WordPress REST collections of government sites (batch 113)",
    "hp3b110_cbnng": "Nigeria — Central Bank of Nigeria web API collections (batch 110)",
    "hp3b110_sarbza": "South Africa — South African Reserve Bank web API (batch 110)",
    "hp3b110_feeds": "Africa — RSS/Atom feeds of official bodies (batch 110)",
    "hp3b110_nada": "Africa — NADA microdata catalogues (batch 110)",
    "hp3b110_nadasearch": "Africa — NADA microdata catalogue search, entity pivots (batch 110)",
    "hp3b110_wfsrcmrd": "Africa — RCMRD GeoNode WFS layers, East and Southern Africa (batch 110)",
    "hp3b110_wfsicpac": "Africa — ICPAC GeoNode WFS layers, IGAD region (batch 110)",
    "hp3b110_wfsswalim": "Somalia — FAO SWALIM WFS layers (batch 110)",
    "hp3b110_wfstanzania": "Tanzania — Resilience Academy WFS layers (batch 110)",
    "hp3b110_agsgrid3": "Africa — GRID3 ArcGIS feature layers: settlements, boundaries, facilities (batch 110)",
    "hp3b110_agswcape": "South Africa — Western Cape Government ArcGIS layers (batch 110)",
    "hp3b111_wfslatam": "Latin America — WFS layers from government GeoServers (batch 111)",
    "hp3b111_arcgisbr": "Brazil — ArcGIS REST layers from federal, state and municipal servers (batch 111)",
    "hp3b111_arcgisco": "Colombia — ArcGIS REST layers from national agencies and Bogotá (batch 111)",
    "hp3b111_arcgisandes": "Peru, Chile and Uruguay — ArcGIS REST layers from government servers (batch 111)",
    "hp3b111_procpiv": "Latin America — procurement, supplier, debtor and legislative record pivots (batch 111)",
    "hp3b111_procdo": "Dominican Republic — DGCP public procurement open data API (batch 111)",
    "hp3b112_sansad": "India — Parliament of India (Digital Sansad) public JSON API (batch 112)",
    "hp3b112_nsefeeds": "India — National Stock Exchange corporate-filing RSS feeds (batch 112)",
    "hp3b112_saofficial": "South Asia — Sri Lanka statistics microdata catalogue (NADA) and TRAI feed (batch 112)",
    "hp3b119_budgetkey": "Israel — Budget Key entity pivots: registers, contracts, tenders, supports, officers, donations (batch 119)",
    "hp3b119_budgetkeyfeed": "Israel — Budget Key registers and audit tables read whole (batch 119)",
    "hp3b119_oknesset": "Israel — Open Knesset tables: bills, laws, votes, lobbyists, committees (batch 119)",
    "hp3b119_oknessetpivot": "Israel — Open Knesset entity pivots: lobbyists, faction members (batch 119)",
    "hp3b119_odsqatar": "Qatar — Open Data Portal datasets (batch 119)",
    "hp3b119_odsbahrain": "Bahrain — Open Data Portal datasets (batch 119)",
    "hp3b119_odskapsarc": "Gulf — KAPSARC Data Portal datasets: Saudi, UAE and Oman publishers (batch 119)",
    "hp3b119_ckankonya": "Turkey — Konya metropolitan municipality CKAN datastore (batch 119)",
    "hp3b119_ckangaziantep": "Turkey — Gaziantep metropolitan municipality CKAN datastore (batch 119)",
    "hp3b118_intlrecords": "World — ICSID cases, World Bank documents search, OCDS data registry (batch 118)",
    "hp3b118_owid": "World — Our World in Data grapher chart datasets (batch 118)",
    "hp3b118_parline": "World — IPU Parline parliaments, chambers, elections (batch 118)",
    "hp3b118_sdmxcb": "World — European Central Bank SDMX dataflows (batch 118)",
    "hp3b118_sdmxestat": "World — Eurostat SDMX dataflows (batch 118)",
    "hp3b118_sdmximf": "World — IMF SDMX dataflows (batch 118)",
    "hp3b118_sdmxoecd": "World — OECD SDMX dataflows (batch 118)",
    "hp3b118_sdmxun": "World — UNICEF and FAO SDMX dataflows (batch 118)",
    "hp3b118_unescouis": "World — UNESCO UIS indicators (batch 118)",
    "hp3b118_unsdsdg": "World — UN SDG Global Database series (batch 118)",
    "hp3b118_wbwdi": "World — World Bank WDI series (batch 118)",
    "hp3b118_whogho": "World — WHO GHO OData indicators (batch 118)",
    "hp3b115_parl": "Estonia & Bulgaria — parliament, legislation search (batch 115)",
    "hp3b115_skjustice": "Slovakia — Ministry of Justice: decisions, hearings, judges, registers (batch 115)",
    "hp3b115_proc": "Slovakia & Estonia — contracts register, procurement notices (batch 115)",
    "hp3b114_auregs": "Australia — ASX listed-company pivots and directory, Federal Register of Legislation (batch 114)",
    "hp3b114_pdhsdmx": "Pacific — Pacific Data Hub .Stat SDMX dataflows (SPC) (batch 114)",
    "hp3b114_twntpc": "Taiwan — New Taipei City open-data tables (batch 114)",
    "hp3b114_twtaipei": "Taiwan — Taipei City open-data tables (batch 114)",
    "hp3b63_euods": "Europe — OpenDataSoft open-data datasets (batch 63)",
    "hp3b32_jparcgis": "Japan — local-government GIS: hydrants, permits, sensors (batch 32)",
    # government websites and feeds
    "hp3b63_cn": "China — government website notices (batch 63)",
    "hp3b59_cngov": "China — government portal homepage notices (batch 59)",
    "hp3b61_cn": "China — government portal homepage notices, second pass (batch 61)",
    "hp3b44_usgov": "United States — local governments: cities, counties, townships, tribes, districts (batch 44)",
    "hp3b44_ukgov": "United Kingdom — councils, parish & town councils (batch 44)",
    "hp3b47_wdgov": "Worldwide — government agencies and ministries, from Wikidata (batch 47)",
    "hp3b43_jprss": "Japan — municipal & prefectural RSS feeds (batch 43)",
    "hp3b57_jpmuni": "Japan — municipal & town websites (batch 57)",
    "hp3b57_jppref": "Japan — prefectural websites (batch 57)",
    "hp3b57_jppolice": "Japan — prefectural police websites (batch 57)",
    "hp3b57_jpinfra": "Japan — community radio, airports, railways & tourism offices (batch 57)",
    "hp3b68_webcams": "Webcams — river, road and municipal public cameras (batch 68)",
    "hp3b93_jpcam": "Japan — prefectural and expressway cameras read from image walls and point files (batch 93)",
    "hp3b93_camjpvendor": "Japan — prefectural river and road camera systems (batch 93)",
    "hp3b93_camjpvendor2": "Japan — prefectural camera and road-sensor lists read as object maps and page attributes (batch 93)",
    "hp3b93_camjpimg": "Japan — MLIT office and expressway camera pages (batch 93)",
    "hp3b93_camjpops": "Japan — operator cameras and official live-camera channels (batch 93)",
    "hp3b93_camasia": "Asia — operator-published traffic and river cameras (batch 93)",
    "hp3b93_camus": "United States — DOT and operator camera lists (batch 93)",
    "hp3b93_camfr": "France — road operator and departement cameras (batch 93)",
    "hp3b68_jpdisaster": "Japan — disaster data: flood depth, damage and shelters (ISUT / NIED) (batch 68)",
    "hp3b48_igo": "International organisations, associations & institutions (batch 48)",
    # Japan institutions
    "hp3b57_jpedu": "Japan — universities & colleges: WordPress and site feeds (batch 57)",
    "hp3b57_jpheal": "Japan — hospitals & clinics: WordPress and site feeds (batch 57)",
    "hp3b57_jpcult": "Japan — museums, galleries & cultural facilities (batch 57)",
    "hp3b69_jpculture": "Japan — museums, galleries, aquariums & halls, WordPress collections (batch 69)",
    "hp3b69_jplib": "Japan — public libraries, WordPress collections (batch 69)",
    "hp3b69_jpheal": "Japan — hospitals, clinics & care providers, WordPress collections (batch 69)",
    "hp3b69_jpgov": "Japan — towns & villages, WordPress collections (batch 69)",
    "hp3b69_jpacad": "Japan — universities & research institutes, WordPress collections (batch 69)",
    "hp3b69_jpschool": "Japan — schools & boards of education, WordPress collections (batch 69)",
    "hp3b69_jptourism": "Japan — tourism associations & visitor sites, WordPress collections (batch 69)",
    "hp3b69_jpcorp": "Japan — companies (airports, makers, regional firms), WordPress collections (batch 69)",
    "hp3b69_jpmedia": "Japan — community radio & local media, WordPress collections (batch 69)",
    "hp3b69_jpother": "Japan — other bodies named by host (publisher type not established), WordPress collections (batch 69)",
    "hp3b69_jpprefgov": "Japan — prefectures & designated cities: government, assembly and disaster feeds (batch 69)",
    "hp3b69_jpprefedu": "Japan — prefectural & city boards of education, feeds (batch 69)",
    "hp3b69_jpprefpolice": "Japan — prefectural police, feeds (batch 69)",
    "hp3b69_jpprefinfra": "Japan — waterworks, sewerage & public-enterprise bureaus, feeds (batch 69)",
    "hp3b69_jppreftransport": "Japan — municipal transport bureaus, feeds & WordPress collections (batch 69)",
    "hp3b69_jpprefhealth": "Japan — prefectural & municipal hospitals, feeds (batch 69)",
    "hp3b69_jpprefopendata": "Japan — prefectural open-data catalogues (batch 69)",
    "hp3b69_wwgovwp": "World — government bodies, WordPress collections on hosts already read (batch 69)",
    "hp3b69_wwgovfeeds": "World — government bodies, feeds declared on hosts already read (batch 69)",
    "hp3b69_wwcivicfeeds": "World — parliamentary monitors & civic organisations, feeds (batch 69)",
    "hp3b69_wwecofeeds": "World — central banks, exchanges & economic bodies, feeds (batch 69)",
    "hp3b69_wwenvfeeds": "World — environment, ocean & earth-observation bodies, feeds (batch 69)",
    "hp3b69_wwhealthfeeds": "World — health bodies, feeds (batch 69)",
    "hp3b69_wwacadfeeds": "World — universities & research repositories, feeds (batch 69)",
    "hp3b69_wwvulnfeeds": "World — vulnerability & threat-intelligence feeds, CIRCL Vulnerability-Lookup per source (batch 69)",
    "hp3b69_wwixpfeeds": "World — internet exchanges & network operators, feeds (batch 69)",
    "hp3b69_wwforumfeeds": "World — community forums & PeerTube instances, feeds (batch 69)",
    "hp3b69_wwtechfeeds": "World — software projects & standards bodies, feeds (batch 69)",
    "hp3b70_catalogue": "World — identifier lookups carried over from the OSINTsaas catalogue (batch 70)",
    "hp3b70_handlers": "World — lookup APIs carried over from the OSINTsaas service handlers (batch 70)",
    "hp3b70_reffeeds": "World — feeds declared by sites in the OSINTsaas reference catalogue (batch 70)",
    "hp3b70_keyed": "World — keyed lookup APIs carried over from OSINTsaas, unproven until a key is set (batch 70)",
    "hp3b70_unproven": "World — OSINTsaas endpoints that refused the authoring container, registered down (batch 70)",
    "hp3b70_refsearch": "World — search endpoints of sites in the OSINTsaas reference catalogue (batch 70)",
    "hp3b70_directories": "World — directory and register pages carried over from OSINTsaas, HTML (batch 70)",
    "hp3b70_reffeeds2": "World — feeds declared by OSINTsaas reference-row sites, second reading (batch 70)",
    "hp3b70_coords": "World — lookups by coordinate pair carried over from OSINTsaas (batch 70)",
    "hp3b70_recovered": "World — OSINTsaas lookups made expressible by the 2026-12-06 engine tokens (batch 70)",
    "hp3b70_refwp": "World — WordPress REST collections of OSINTsaas reference-row sites (batch 70)",
    "hp3b70_refapi": "World — feeds and APIs linked from OSINTsaas reference-row homepages (batch 70)",
    "hp3b70_refhtml": "World — feeds and data files found on the HTML pages OSINTsaas reference rows link to (batch 70)",
    "hp3b81_refforms": "World — search forms of OSINTsaas reference-row sites, re-asked with a register-suited word (Batch 81)",
    "hp3b81_refapi": "World — JSON and feed endpoints linked as APIs by OSINTsaas reference-row sites (Batch 81)",
    "hp3b81_refwp": "World — WordPress collections of OSINTsaas reference-row sites (Batch 81)",
    "hp3b57_jpsci": "Japan — research institutes & university laboratories (batch 57)",
    "hp3b23_jpopendata": "Japan — G-Spatial Information Center CKAN, by organisation (batch 23)",
    "hp3b23_jplocal": "Japan — prefectural open-data catalogues (CKAN) (batch 23)",
    "hp3b23_jpnational": "Japan — national bodies: NDL, PMDA, ministries (batch 23)",
    "hp3b23_jpcyber": "Japan — security & disclosure feeds: JPCERT, JPX, J-STAGE (batch 23)",
    "hp3b23_jpsocial": "Japan — social platforms: Mastodon, Zenn, note (batch 23)",
    "hp3b23_jpregistry": "Japan — book, tsunami & library registry lookups (batch 23)",
    "hp3b24_jpbbs": "Japan — bulletin boards (batch 24)",
    "hp3b24_jpbulk": "Japan — bulk dataset indexes: data.go.jp, J-STAGE (batch 24)",
    "hp3b25_jpnatgov": "Japan — national research bodies & programme reviews (batch 25)",
    "hp3b25_jppref": "Japan — prefectural press-release and assembly feeds (batch 25)",
    "hp3b25_jparchive": "Japan — archives & institutional repositories: Wayback, Aozora, JAIRO (batch 25)",
    "hp3b25_jpbizreg": "Japan — municipal business licences & procurement notices (batch 25)",
    "hp3b25_jpacademic": "Japan — academic institutional repositories (batch 25)",
    "hp3b25_jpfinance": "Japan — finance press & institution releases (batch 25)",
    "hp3b25_jpgeospatial": "Japan — G-Spatial Information Center: MOJ map XML & municipal sets (batch 25)",
    "hp3b25_jpmunireserve": "Japan — municipal update feeds, reserve set (batch 25)",
    "hp3b25_jpbiz2": "Japan — company IR feeds, bar & trade associations (batch 25)",
    "hp3b25_jpinfra": "Japan — transit, telecom & urban-development news (batch 25)",
    "hp3b25_jpdeep": "Japan — security research, blogs & attacker lists (batch 25)",
    "hp3b25_jpmedia2": "Japan — newspapers & publishers (batch 25)",
    "hp3b25_jpkaigo": "Japan — long-term care provider registers (batch 25)",
    "hp3b25_jprecovered": "Japan — recovered rows: advisories, AS numbers, insolvency notices (batch 25)",
    "hp3b28_jpindustry": "Japan — labour bureaus, statistics pages & subsidies (batch 28)",
    "hp3b28_jpcourt": "Japan — dispute-resolution, arbitration & recall cases (batch 28)",
    "hp3b28_jpgov": "Japan — ministry data & bulletins: Cabinet Office, PMDA (batch 28)",
    "hp3b28_jpforgotten": "Japan — digital archives & trade-association member searches (batch 28)",
    "hp3b28_jpdeepweb": "Japan — vulnerability & security-research feeds (batch 28)",
    "hp3b28_jpbank": "Japan — financial-industry associations & FSA responses (batch 28)",
    "hp3b30_jpprefcity2": "Japan — prefecture & city facility data and BODIK catalogues (batch 30)",
    "hp3b31_jpgov": "Japan — MLIT transactions & gBizINFO company records (batch 31)",
    "hp3b32_jprepo2": "Japan — university repositories, set 2 (batch 32)",
    "hp3b32_jpsearch2": "Japan — Japan Search digital-archive databases (batch 32)",
    "hp3b32_jpfeeds": "Japan — news & bookmark feeds (batch 32)",
    "hp3b32_jpmuni3": "Japan — municipal permits & parcel data (batch 32)",
    "hp3b32_jpregister": "Japan — Tokyo & Hokkaido registers: NPOs, trade, waste (batch 32)",
    "hp3b32_jpmarket": "Japan — FX & crypto market data (batch 32)",
    "hp3b32_jptelemetry": "Japan — road-closure, road-sensor & traffic-counter telemetry (batch 32)",
    "hp3b39_jp39": "Japan — power utilities' supply and demand actuals (batch 39)",
    "hp3b40_jpgeo3": "Japan — MLIT reports, lot-number points & market volumes (batch 40)",
    "hp3b40_jpnat3": "Japan — MHLW occupational-safety & MOFA overseas-safety data (batch 40)",
    "hp30tokyo_tokyo": "Tokyo — Metropolitan open-data catalogue & statistics (batch 30)",
    # worldwide / regional mixed beats (batches 19-40, hp2/hp tables)
    "hp3b19_eurasia": "Eurasia — statistical offices, banks & registers (batch 19)",
    "hp3b19_latam": "Latin America — geoservices, regulators & protected areas (batch 19)",
    "hp3b19_usstate": "United States — state agencies: environment, corporate filings, resources (batch 19)",
    "hp3b19_mena": "Middle East & North Africa — ports, crime statistics & municipal data (batch 19)",
    "hp3b19_apac": "Asia-Pacific — environment portals & city monitors (batch 19)",
    "hp3b19_africa": "Africa — registries, statistics & treasury data (batch 19)",
    "hp3b19_northam": "North America — FCC, EPA & NHTSA records (batch 19)",
    "hp3b19_cyber": "Cyber — national CERT advisories & routing data (batch 19)",
    "hp3b19_health": "Health — drug & provider databases (batch 19)",
    "hp3b19_finance": "Finance — business registers, exchanges & gazette notices (batch 19)",
    "hp3b19_energyenv": "Energy & environment — TRI, grid settlement & air quality (batch 19)",
    "hp3b19_science": "Science — ocean, seismic & geology observation records (batch 19)",
    "hp3b19_transport": "Transport — rail, flight plans & freight rates (batch 19)",
    "hp3b19_sigint": "Radio & signals — FCC authorities, VATSIM, amateur radio (batch 19)",
    "hp3b19_defence": "Defence & safety — NRC reports, defence-authority publications, export controls (batch 19)",
    "hp3b19_telecom": "Telecom — regulators' traffic data & internet-exchange members (batch 19)",
    "hp3b19_legalip": "Legal & IP — IETF IPR disclosures, land-registry linked data (batch 19)",
    "hp3b19_idbridge": "Identifier bridges — Wikidata ticker, ICAO & GRID bridges (batch 19)",
    "hp3b19_osm": "OpenStreetMap — Overpass, taginfo & HOT campaigns (batch 19)",
    "hp3b19_reference": "Reference — Wikidata classes: refineries, prisons, parties (batch 19)",
    "hp3b19_humanrights": "Human rights & humanitarian — UNHCR, FEWS NET (batch 19)",
    "hp3b19_media": "Transparency & freedom-of-information requests, Wikimedia feeds (batch 19)",
    "hp3b19_landreg": "Land & address registers — HM Land Registry, Geonorge (batch 19)",
    "hp3b19_crypto": "Crypto — on-chain records and sanctioned addresses (batch 19)",
    "hp3b19_intlorg": "International organisations — UNESCO, World Bank, UNHCR reference data (batch 19)",
    "hp3b19_fisheries": "Fisheries — FAO fishing areas, NOAA survey catch (batch 19)",
    "hp3b19_iana": "Internet registries — IANA and RIPE allocations (batch 19)",
    "hp3b20_airspace": "Aviation — FAA airport mapping & NASR pending cycles (batch 20)",
    "hp3b20_scholarly": "Scholarly — dblp, SciELO, PLOS corpora (batch 20)",
    "hp3b20_parliament": "UK Parliament — linked-data resources (batch 20)",
    "hp3b20_tradestat": "Trade statistics — HMRC & BIS reference data (batch 20)",
    "hp3b20_standards": "Standards — BIPM KCDB, RFC errata (batch 20)",
    "hp3b21_envreg": "Environment regulators — EPA SDWIS & PCS records (batch 21)",
    "hp3b21_vehiclereg": "Vehicle registers — RDW roadworthiness & recalls (batch 21)",
    "hp3b21_healthpay": "Health payments — CMS Open Payments (batch 21)",
    "hp3b21_providerreg": "Health providers — CMS provider data (batch 21)",
    "hp3b21_foodhygiene": "Food hygiene — FSA FHRS ratings (batch 21)",
    "hp3b21_medreg": "Medical devices — Health Canada MDALL (batch 21)",
    "hp3b71_nhsbsa": "England — NHSBSA open data read from each resource's CSV: contracts, commercial pipeline, secondary-care medicines (batch 71)",
    "hp3b72_nhsbsa_epd": "England — NHS prescribing: English Prescribing Data, newest month and monthly totals (batch 72)",
    "hp3b73_cameras": "World — traffic cameras found re-measuring the camera fleet (batch 73)",
    "hp3b74_socrata": "World — Socrata datasets of every portal not yet read (batch 74)",
    "hp3b75_ckan": "World — CKAN datastore tables of every portal already read (batch 75)",
    "hp3b76_ckan": "World — CKAN datastore tables of every portal already read (batch 76)",
    "hp3b77_ckan": "World — CKAN datastore tables of every portal already read (batch 77)",
    "hp3b78_ckan": "World — CKAN datastore tables of every portal already read (batch 78)",
    "hp3b79_ckan": "World — CKAN datastore tables of every portal already read (batch 79)",
    "hp3b80_ckan": "World — CKAN datastore tables of every portal already read (batch 80)",
    "hp3b82_ckan": "World — CKAN datastore tables of every portal already read (batch 82)",
    "hp3b83_ckan": "World — CKAN datastore tables of every portal already read (batch 83)",
    "hp3b92_ckan": "Japan — BODIK municipal CKAN datastore tables, one or more per publishing body (batch 92)",
    "hp3b21_austrialaw": "Austria — RIS legislation (batch 21)",
    "hp3b21_delaw": "Germany — Rechtsinformationsportal legislation (batch 21)",
    "hp3b22_breachcat": "Data-protection decisions (GDPRhub) & breach databases (batch 22)",
    "hp3b22_onion": "Tor & ransomware ecosystem statistics (batch 22)",
    "hp3b29a_forgotten": "CKAN & Socrata dataset-search pivots (batch 29)",
    "hp3b29b_govosint": "Government OSINT — CERT feeds, campaign-finance enforcement, FOI logs (batch 29)",
    "hp3b29b_deepweb": "US state licensing, discipline & contract registers (batch 29)",
    "hp3b31_usfed": "United States — federal records: DOE OSTI, FDIC, eCFR (batch 31)",
    "hp3b31_usstate": "United States — state business-entity searches (batch 31)",
    "hp3b31_eunat": "Europe — national parliaments & gazettes (batch 31)",
    "hp3b31_apacgov": "Asia-Pacific — ministry registers & open-data portals (batch 31)",
    "hp3b31_eutrans": "EU transparency — Council register, funded projects, EFTA cases (batch 31)",
    "hp3b31_ukie": "UK & Ireland — Parliament, GOV.UK & Oireachtas (batch 31)",
    "hp3b31_latamgov": "Latin America — declarations, procurement portals (batch 31)",
    "hp3b31_menacis": "MENA & CIS — legislative heralds, state registers, tenders (batch 31)",
    "hp3b31_afrgov": "Africa — legal information, debarment lists, municipal finance (batch 31)",
    "hp3b31_assetreg": "Asset registers — forest concessions, land deals, vehicle register (batch 31)",
    "hp3b31_intlbody": "International bodies — OECD, IAEA, World Bank (batch 31)",
    "hp3b31_survnet": "Internet telemetry — Cloudflare Radar, crt.sh, RIPE Atlas (batch 31)",
    "hp3b31_survcam": "Road cameras — transport agencies' public cameras (batch 31)",
    "hp3b31_survtransport": "Transit & AIS — Transitland and national AIS feeds (batch 31)",
    "hp3b31_survsensor": "Environmental sensors — GDACS, air-quality station inventories (batch 31)",
    "hp3b34_ckanbulk": "CKAN portals — every dataset with its resources (batch 34)",
    "hp3b34_socratacat": "Socrata portals — dataset catalogue search (batch 34)",
    "hp3b34_fdsnstation": "Seismic networks — FDSN station inventories (batch 34)",
    "hp3b34_fdsnevent": "Seismic catalogues — FDSN event services (batch 34)",
    "hp3b34_ndjson": "Software supply chain — Go module publish stream (batch 34)",
    "hp3b35_strings": "Software supply chain — complete package namespaces (batch 35)",
    "hp3b36_usa": "United States — Socrata portal inventories (batch 36)",
    "hp3b36_uk": "United Kingdom — Parliament datasets (batch 36)",
    "hp3b36_france": "France — OpenDataSoft catalogues & Sirene (batch 36)",
    "hp3b36_china": "Hong Kong — data.gov.hk & MTR open data (batch 36)",
    "hp3b36_africa": "Africa — World Bank country indicators (batch 36)",
    "hp3b37_us": "United States — city open-data portals (batch 37)",
    "hp3b37_eu": "Europe — national open-data portals & ECB rates (batch 37)",
    "hp3b37_jp": "Japan — e-Gov & BODIK CKAN portals (batch 37)",
    "hp3b37_row": "Rest of world — Socrata & CKAN open-data portals (batch 37)",
    "hp3b37_fr": "France — Réunion regional open data (batch 37)",
    "hp3b38_usa": "United States — Congress, Treasury & EIA statistics (batch 38)",
    "hp3b38_uk": "United Kingdom — GLEIF, OpenAlex & GBIF country slices (batch 38)",
    "hp3b38_france": "France — GLEIF, OpenAlex & GBIF country slices (batch 38)",
    "hp3b38_china": "Hong Kong — GLEIF, OpenAlex & GBIF country slices (batch 38)",
    "hp3b38_africa": "Africa — GLEIF, OpenAlex & GBIF country slices (batch 38)",
    "hp3b39_cn39": "China — exchange announcements & environmental monitoring (batch 39)",
    "hp3b39_tbl39": "Japan — ISMS certification, NIED catalogues & JPX archives (batch 39)",
    "hp3b40_cnmkt": "China — exchange & CSRC market data (batch 40)",
    "hp3b40_cnsar": "Hong Kong — licence registers & interbank rates (batch 40)",
    "hp3b40_cngov": "China — State Council policy library (batch 40)",
    "hp3b52_ansd": "Senegal — ANSD statistics (batch 52)",
    "hp3b52_hklegco": "Hong Kong — Legislative Council OData (batch 52)",
    "hp3b52_statsgov": "Statistics & council notices — Algeria, Pakistan (batch 52)",
    "hp3_portals": "Open-data portal catalogues — SF, Ireland, Hawaii (hp3)",
    "hp3_gov": "Open-data catalogues — GovData, data.gouv.fr, data.europa.eu (hp3)",
    "hp3_geo": "Hazard & land data — World Bank land, Copernicus EMS, GDACS (hp3)",
    "hp3_energy": "Hazard & commodity data — GDACS, World Bank metals (hp3)",
    "hp3_infra": "National statistics databases — Norway, Netherlands, Finland (hp3)",
    "hp3_maritime": "Maritime & coastal — NOAA CO-OPS tides, helipad maps (hp3)",
    "hp3_society": "Society indicators — World Bank, Wikidata office holders (hp3)",
    "hp3_corp": "Corporate reference — ECB rates, GLEIF (hp3)",
    "hp3_research": "Research — OpenAlex, OpenAIRE, ClinicalTrials.gov (hp3)",
    "hp3_threat": "Threat intelligence — MITRE ATT&CK, banlists (hp3)",
    "hp3_netintel": "Network intelligence — RIR records, PeeringDB, RIPEstat (hp3)",
    "hp3_netintel2": "Network intelligence — DNS & reverse-DNS lookups (hp3)",
    "hp3_sigint": "Signals & tracking — OpenSky, launches, repeater networks (hp3)",
    "hp3_worldbank_sanctions": "World Bank debarment list (hp3)",
    "hp_netintel_deep": "Network intelligence — PeeringDB, BGPView (hp)",
    "hp_people_ident": "People & identity lookups — Bluesky, GitHub (hp)",
    "hp_eu_deep": "EU — EUR-Lex, CJEU, Dutch court rulings (hp)",
    "hp_uk_deep": "United Kingdom — Companies House & Parliament interests (hp)",
    "hp_research_ip": "Research & IP — NIH RePORTER, OpenAlex, PatentsView (hp)",
    "hp_americas_deep": "Americas — ProPublica 990s, SAM.gov, state registers (hp)",
    "hp_apac_deep": "Asia-Pacific — company & legal-entity registers (hp)",
    "hp_nordic_baltic": "Nordic & Baltic — registers, procurement & official notices (hp)",
    "hp_chain_finance": "Blockchain explorers — Ethereum, Bitcoin (hp)",
    "hp_sanctions_deep": "Sanctions — OFAC raw lists, OpenSanctions statements (hp)",
    "hp_maritime_air": "Maritime & aviation — ADS-B, USCG vessels, airports (hp)",
    "hp_courts_legal": "US courts — CourtListener dockets & disclosures (hp)",
    "hp_exposure_geo": "Exposure & code search — Nominatim, grep.app, combolists (hp)",
    "hp_mena_africa_cis": "MENA, Africa & CIS — company registers & beneficial ownership (hp)",
    "hp_procurement_aid": "Procurement & aid — Kohesio, USAID, World Bank awards (hp)",
    "hp2_northam_us_reg": "United States — federal regulators: CMS, NTSB, SEC (hp2)",
    "hp2_northam_states": "United States — state lobbying & business registers (hp2)",
    "hp2_northam_ca_mx": "Canada & Mexico — recalls, open data, rulings (hp2)",
    "hp2_southam_andes": "Andean South America — gazettes, registers, open data (hp2)",
    "hp2_southam_brazil": "Brazil — campaign donations, sanctions, court cases (hp2)",
    "hp2_asia_south_sea": "South & South-East Asia — procurement portals (hp2)",
    "hp2_asia_east": "East Asia — licensed persons, entity registers, penalties (hp2)",
    "hp2_asia_central": "Central Asia & Caucasus — entity registers & procurement (hp2)",
    "hp2_eu_institutions": "EU institutions — state aid, air-safety list, EMA (hp2)",
    "hp2_eu_central": "Central Europe — procurement bulletins & commercial registers (hp2)",
    "hp2_eu_west": "Western Europe — asset freezes, BODACC, official publications (hp2)",
    "hp2_eu_south": "Southern Europe — subsidies, gazettes, public contracts (hp2)",
    "hp2_eu_dach": "DACH — case law, sanctions search, FINMA lists (hp2)",
    "hp2_world_critical": "Critical global data — WRI, supply-hub facilities, export lists (hp2)",
    # lower-case key fall-backs ("net infra", "threat intel", "space sci" ...)
    "threat-intel": "Threat intelligence feeds & research",
    "space_sci": "Space science",
    "climate_air": "Climate & air quality",
    "net_infra": "Network infrastructure (BGP, DNS, exchanges)",
    "ocean_cryo": "Oceans & cryosphere",
    "cyber_advisory": "Cyber advisories (CERTs)",
    # regional beats whose sources are mostly press are named for what they hold
    "seasia_gov": "South-East Asia — news outlets, central banks & agencies",
    "sasia_gov": "South Asia — news outlets, central banks & agencies",
}
LABELS.update({k: (v, None, None) for k, v in LABELS_AUDIT.items() if k not in LABELS})

# ---------------------------------------------------------------------------
# 2026-11-16 row-level classification (tools/split_beats_by_theme.py).
#
# The GIS-layer beats (hp3b46/53/58/59/60/61/62/63/64: ~21,000 ArcGIS and WFS
# layers) used to be ONE collector per file, so a parcel layer, a hydrant layer
# and a flood-zone layer all read "Geospatial". Every row now names
# `<region>_gis_<theme>`; the THEME decides the group, so Transport, Safety,
# Environment, Education, Health and Infrastructure show the layers they hold.
# The keys are derived here from the same closed theme set the split tool uses,
# so a new batch that emits one needs no hand-written line.
GIS_THEMES = {
    # theme: (label, label_ja, group)
    "boundaries": ("boundaries & administrative areas", "境界・行政区域", "grp_geo"),
    "parcels_landuse": ("parcels, buildings, addresses & land use", "地籍・建物・住所・土地利用", "grp_geo"),
    "transport": ("roads, transit, parking & bridges", "道路・交通・駐車・橋梁", "grp_transport"),
    "utilities_infrastructure": ("utilities: water, sewer, hydrants, power & telecom", "水道・下水・消火栓・電力・通信", "grp_infrastructure"),
    "environment_hazards": ("environment, water bodies, habitats & hazards", "環境・水域・生物・ハザード", "grp_environment"),
    "safety_emergency": ("emergency, evacuation, fire, police & crashes", "避難・消防・警察・事故", "grp_safety"),
    "health_social": ("health, care & social services", "保健・福祉・医療", "grp_health"),
    "education": ("schools & education", "学校・教育", "grp_education"),
    "planning_zoning": ("planning, zoning & development", "都市計画・用途地域・開発", "grp_geo"),
    "elections_admin": ("elections, precincts & wards", "選挙・投票区", "grp_government"),
    "imagery_basemap": ("imagery, elevation & basemap references", "画像・標高・背景地図", "grp_geo"),
    "culture_recreation": ("parks, recreation, culture & heritage", "公園・文化・遺産", "grp_culture"),
    "economy_business": ("business, economy & agriculture", "事業所・経済・農業", "grp_corporate"),
    "other": ("other / unclassified by layer name", "その他・名称から分類不能", "grp_geo"),
}
GIS_REGIONS = {
    "us": ("United States", "米国"),
    "eu": ("Europe", "欧州"),
    "jp": ("Japan", "日本"),
    "world": ("World / publisher not attributable", "世界・提供者不明"),
}
for _r, (_rl, _rj) in GIS_REGIONS.items():
    for _t, (_tl, _tj, _g) in GIS_THEMES.items():
        _k = f"{_r}_gis_{_t}"
        OVERRIDES[_k] = _g
        LABELS[_k] = (f"{_rl} GIS — {_tl}", f"{_rj} GIS — {_tj}",
                      "ArcGIS/WFS layers whose own name says this (tools/split_beats_by_theme.py)."
                      if _t != "other" else
                      "Layers whose name, service name and category type nothing: the honest residue.")

# Body-type splits of the mixed government beats (hp3b44_usgov, hp3b47_wdgov,
# hp3b48_igo and the scheduled `government` feed collector).
BODY_COLLECTORS = {
    # key: (label, label_ja, description, group)
    "usgov_cities": ("United States — cities & towns (.gov)", "米国 — 市・町", "City and town sites from the .gov registry.", "grp_government"),
    "usgov_counties": ("United States — counties & parishes (.gov)", "米国 — 郡", None, "grp_government"),
    "usgov_special_districts": ("United States — special & school districts (.gov)", "米国 — 特別区・学区", None, "grp_government"),
    "usgov_states": ("United States — states, territories & interstate bodies (.gov)", "米国 — 州・準州・州際機関", None, "grp_government"),
    "usgov_federal": ("United States — federal bodies (.gov)", "米国 — 連邦機関", None, "grp_government"),
    "usgov_tribes": ("United States — tribal governments (.gov)", "米国 — 部族政府", None, "grp_government"),
    "usgov_elections": ("United States — election offices (.gov)", "米国 — 選挙管理", None, "grp_government"),
    "usgov_other": ("United States — other .gov (untyped)", "米国 — その他 .gov", None, "grp_government"),
    "wdgov_ministries": ("World — ministries & departments", "世界 — 省庁", None, "grp_government"),
    "wdgov_agencies": ("World — agencies & public bodies (residue)", "世界 — 機関・公的団体（その他）", "Government agencies the name alone does not type further.", "grp_government"),
    "wdgov_local_regional": ("World — local & regional governments", "世界 — 地方政府", None, "grp_government"),
    "wdgov_legislatures_courts": ("World — legislatures & courts", "世界 — 議会・裁判所", None, "grp_legal"),
    "wdgov_regulators_central_banks": ("World — regulators & central banks", "世界 — 規制当局・中央銀行", None, "grp_corporate"),
    "wdgov_universities_research": ("World — public research bodies, universities & statistics offices", "世界 — 研究機関・大学・統計局", None, "grp_science"),
    "wdgov_police_security": ("World — police, defence & security services", "世界 — 警察・防衛・治安", None, "grp_safety"),
    "wdgov_health_education": ("World — health, education, culture & social bodies", "世界 — 保健・教育・文化・社会", None, "grp_health"),
    "wdgov_economy_infrastructure": ("World — economy, agriculture, energy & transport bodies", "世界 — 経済・農業・エネルギー・交通", None, "grp_infrastructure"),
    "igo_intergovernmental": ("Intergovernmental organisations", "政府間国際機関", None, "grp_government"),
    "igo_associations": ("International associations, federations & networks", "国際団体・連盟・ネットワーク", None, "grp_social"),
    "igo_companies_blogs": ("Companies & studios (filed with IGOs by Wikidata class)", "企業・スタジオ", "Game studios, publishers and company blogs Wikidata classed as think tanks.", "grp_corporate"),
    # 2026-12-02: 16 of 16 sampled rows are game studios and small companies
    # (Survios, Nordcurrent, Coatsink, Giochi Preziosi...), the same kind as
    # igo_companies_blogs; category `international` is Wikidata's claim, not a subject.
    "igo_other": ("Other / unclassified (Wikidata think-tank class)", "その他・未分類", "Bodies the name alone does not type.", "grp_corporate"),
    "uk_gov_local": ("UK — councils & local authorities", "英国 — 地方自治体", None, "grp_government"),
    "uk_gov_departments": ("UK — government departments", "英国 — 省庁", None, "grp_government"),
    "uk_gov_regulators": ("UK — regulators & commissions", "英国 — 規制当局", None, "grp_government"),
    "uk_gov_agencies_bodies": ("UK — agencies & public bodies", "英国 — 機関・公的団体", None, "grp_government"),
    "uk_gov_inquiries_reviews": ("UK — inquiries, reviews & commissioners (mostly closed)", "英国 — 調査委員会・レビュー", None, "grp_government"),
    "uk_gov_justice_police": ("UK — police, courts & justice bodies", "英国 — 警察・司法", None, "grp_safety"),
    "uk_gov_health_social": ("UK — health & social-care bodies", "英国 — 保健・福祉", None, "grp_health"),
    "uk_gov_other": ("UK — other gov.uk bodies (residue)", "英国 — その他", "gov.uk organisations the name alone does not type.", "grp_government"),
    "jp_gov_cities": ("Japan — city news feeds", "日本 — 市区ニュース", None, "grp_government"),
    "jp_gov_prefectures": ("Japan — prefecture news feeds", "日本 — 都道府県ニュース", None, "grp_government"),
    "jp_gov_tokyo": ("Japan — Tokyo open data (metropolis, wards & cities)", "日本 — 東京都オープンデータ", None, "grp_government"),
    "cn_gov_hongkong": ("Hong Kong — government feeds", "香港 — 政府フィード", None, "grp_government"),
    "cn_gov_macao": ("Macao — government feeds", "マカオ — 政府フィード", None, "grp_government"),
    "cn_gov_other": ("China — other government feeds", "中国 — その他政府フィード", None, "grp_government"),
    "world_gov_eu_bodies": ("EU institutions", "EU機関", None, "grp_government"),
    "world_gov_intergovernmental": ("World — banks, UN & multilateral bodies", "世界 — 国際機関・開発銀行", None, "grp_government"),
    "world_gov_data_portals": ("World — government data portals & catalogues", "世界 — 政府データポータル", None, "grp_opendata"),
    "world_gov_statistics": ("World — statistics offices", "世界 — 統計局", None, "grp_opendata"),
    "world_gov_agencies": ("World — government agencies & portals (residue)", "世界 — 政府機関（その他）", None, "grp_government"),
    "us_gov_agencies": ("United States — federal agency feeds", "米国 — 連邦機関フィード", None, "grp_government"),
}
for _k, (_l, _j, _d, _g) in BODY_COLLECTORS.items():
    OVERRIDES[_k] = _g
    LABELS[_k] = (_l, _j, _d)

# 2026-12-02 row-level subject split of the 12 dataset-per-row open-data portal
# tables (tools/split_beats_by_theme.py od-plan; 8,667 of 23,247 rows placed by
# dataset title, the rest stay in the portal collector). Key: `<table>_<subject>`;
# the SUBJECT decides the group, the portal only the label. The subject set and its
# groups come from the splitter so the two cannot drift.
sys.path.insert(0, __import__("os").path.dirname(__import__("os").path.abspath(__file__)))
from split_beats_by_theme import OD_SUBJECTS as _OD_SUBJECTS, OD_BASES as _OD_TABLES
OD_SUBJECT_LABELS = {
    "transport": ("transport", "交通"),
    "health": ("health, food & agriculture", "保健・食品・農業"),
    "environment": ("environment & climate", "環境・気候"),
    "energy_utilities": ("energy & utilities", "エネルギー・公共設備"),
    "safety": ("safety, police & justice", "安全・警察・司法"),
    "education": ("education", "教育"),
    "culture": ("culture, sport & tourism", "文化・スポーツ・観光"),
    "economy": ("economy & business", "経済・事業"),
    "budget": ("budgets, spending & contracts", "予算・支出・契約"),
    "government": ("government, elections & councils", "行政・選挙・議会"),
    "geo": ("geography & boundaries", "地理・境界"),
    "telecom": ("telecom & connectivity", "通信"),
    "population": ("population & demographics", "人口・統計"),
    "housing_planning": ("housing, planning & property", "住宅・都市計画・不動産"),
}
OD_PORTAL_LABELS = {
    "euods": "OpenDataSoft (Europe, b63)", "ods": "OpenDataSoft", "ckands": "CKAN datastore",
    "socrata": "Socrata", "ckanhost": "CKAN host catalogues",
}
for _t in _OD_TABLES:
    _kind = _t.split("_", 1)[1]
    _batch = _t[4:6]
    _pl = OD_PORTAL_LABELS[_kind] + ("" if _kind == "euods" else f" (b{_batch})")
    for _s, _g in _OD_SUBJECTS.items():
        _k = f"{_t}_{_s}"
        OVERRIDES[_k] = _g
        LABELS[_k] = (f"{_pl}: {OD_SUBJECT_LABELS[_s][0]} datasets", f"{_pl}: {OD_SUBJECT_LABELS[_s][1]}データセット",
                      "Datasets of an open-data portal typed by title keywords "
                      "(tools/split_beats_by_theme.py od-plan, precision measured on a labelled sample) "
                      "or by the publisher's own category (tools/od_publisher_categories.py) or tags (tools/od_publisher_tags.py, tools/od_pass4.py) or description (tools/od_pass4.py).")

COUNTRY = {
    "ae": "UAE", "ar": "Argentina", "au": "Australia", "be": "Belgium", "bf": "Burkina Faso", "bh": "Bahrain",
    "bj": "Benin", "bn": "Brunei", "bo": "Bolivia", "br": "Brazil", "bt": "Bhutan", "bw": "Botswana",
    "cd": "DR Congo", "ch": "Switzerland", "ci": "Côte d'Ivoire", "cm": "Cameroon", "co": "Colombia",
    "de": "Germany", "dk": "Denmark", "dz": "Algeria", "ee": "Estonia", "eg": "Egypt", "es": "Spain",
    "et": "Ethiopia", "eu": "EU", "fi": "Finland", "fr": "France", "gb": "UK", "gh": "Ghana", "gr": "Greece",
    "hr": "Croatia", "hu": "Hungary", "id": "Indonesia", "ie": "Ireland", "il": "Israel", "in": "India",
    "int": "International", "it": "Italy", "jp": "Japan", "ke": "Kenya", "kh": "Cambodia", "kr": "Korea",
    "lk": "Sri Lanka", "lv": "Latvia", "ma": "Morocco", "mg": "Madagascar", "ml": "Mali", "mm": "Myanmar",
    "mu": "Mauritius", "mv": "Maldives", "mx": "Mexico", "my": "Malaysia", "na": "Namibia", "ng": "Nigeria",
    "nl": "Netherlands", "no": "Norway", "np": "Nepal", "pa": "Panama", "ph": "Philippines", "pk": "Pakistan",
    "pl": "Poland", "qa": "Qatar", "ro": "Romania", "rw": "Rwanda", "sg": "Singapore", "si": "Slovenia",
    "sk": "Slovakia", "sl": "Sierra Leone", "sn": "Senegal", "th": "Thailand", "tn": "Tunisia", "tr": "Turkey",
    "tw": "Taiwan", "tz": "Tanzania", "ua": "Ukraine", "ug": "Uganda", "uk": "UK", "us": "United States",
    "vn": "Vietnam", "za": "South Africa", "zm": "Zambia", "mena": "Middle East & North Africa",
    "latam": "Latin America", "seasia": "South-East Asia", "sasia": "South Asia", "eastasia": "East Asia",
    "africa": "Africa", "europe": "Europe", "oceania": "Oceania", "namerica": "North America", "korea": "Korea",
    "taiwan": "Taiwan", "canada": "Canada",
}


def beat_of(key):
    """hp3b25_jpmedia -> 'jpmedia'; hp_uk_deep -> 'uk_deep'; il_company-registry -> 'company-registry'."""
    if key.startswith("hp"):
        parts = key.split("_", 1)
        return parts[1] if len(parts) > 1 else key
    parts = key.split("_", 1)
    return parts[1] if len(parts) > 1 else key


def assign(key, cats):
    if key in OVERRIDES:
        return OVERRIDES[key]
    # osint_<category>: the hand-written entity pivots, split by their category
    # (round 5, 2026-10-20). The category decides the topical group; a category
    # the map does not know stays under the pivots group rather than unassigned.
    if key.startswith("osint_"):
        return CATEGORY_GROUP.get(key[len("osint_"):], "grp_osint")
    beat = beat_of(key)
    for kw, grp in sorted(KEYWORDS, key=lambda kv: -len(kv[0])):
        if kw == beat or beat.endswith("_" + kw) or beat.endswith("-" + kw) or beat.startswith(kw + "_"):
            return grp
    for cat, _n in cats:
        if cat in CATEGORY_GROUP:
            return CATEGORY_GROUP[cat]
    return "grp_unassigned"


def humanise(key):
    if key in LABELS:
        return LABELS[key][0]
    if key.startswith("osint_"):
        return f"OSINT pivots — {key[len('osint_'):].replace('-', ' ').replace('_', ' ')}"
    if key.startswith("hp") and "_" in key:
        pfx, beat = key.split("_", 1)
        batch = pfx.replace("hp3b", "").replace("hp3", "").replace("hp2", "").replace("hp", "")
        batch = "".join(ch for ch in batch if ch.isdigit())
        return f"{beat} (batch {batch})" if batch else f"{beat} ({pfx} table)"
    if "_" in key:
        cc, rest = key.split("_", 1)
        if cc in COUNTRY:
            return f"{COUNTRY[cc]} — {rest.replace('-', ' ').replace('_', ' ')}"
    return key.replace("_", " ").replace("-", " ")


def cstr(s):
    if s is None:
        return "NULL"
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


DEF_KEY_RE = re.compile(r'^COLLECTOR\(\s*"((?:[^"\\]|\\.)*)"', re.M)


def duplicate_def_keys(text):
    """Keys a collectors.def text defines more than once, in file order.

    collector_meta_get() returns the FIRST entry for a key, so a second one is
    unreachable: `hp3b71_nhsbsa` sat in the file twice after a merge kept both
    sides (2026-12-11), tests/unit/test_small_modules.c failed on it, and
    collectors-def-check passed because it only ever looked at what the
    generator WOULD write, never at the file the build compiles in."""
    seen, dups = set(), []
    for m in DEF_KEY_RE.finditer(text):
        k = m.group(1)
        if k in seen and k not in dups:
            dups.append(k)
        seen.add(k)
    return dups


def duplicate_census_keys(rows):
    """Census keys listed twice, or colliding with a group key: either would
    make the generator itself write a duplicate COLLECTOR line."""
    groups = {g[0] for g in GROUPS} | {"grp_unassigned"}
    seen, dups = set(), []
    for key, _n, _cats in rows:
        if (key in seen or key in groups) and key not in dups:
            dups.append(key)
        seen.add(key)
    return dups


def check_def(path):
    dups = duplicate_def_keys(open(path, encoding="utf-8").read())
    if dups:
        print(f"DUPLICATE KEY in {path}: " + " ".join(dups), file=sys.stderr)
        print("  the lookup returns the first entry, so the second is unreachable; "
              "regenerate with `make collectors-def`", file=sys.stderr)
        return 1
    print(f"{path}: no key is defined twice", file=sys.stderr)
    return 0


def self_test():
    one = 'COLLECTOR("grp_a", "A", NULL,\n          "d", NULL)\nCOLLECTOR("k1", "x", NULL, NULL, "grp_a")\n'
    assert duplicate_def_keys(one) == []
    assert duplicate_def_keys(one + 'COLLECTOR("k1", "y", NULL, NULL, "grp_a")  /* 3 src */\n') == ["k1"]
    # a key named only inside a label or a CATEGORY_TOPIC line is not a definition
    assert duplicate_def_keys(one + 'COLLECTOR("k2", "see k1", NULL, "COLLECTOR(\\"k1\\"", "grp_a")\n'
                              'CATEGORY_TOPIC("k1", "grp_a")\n') == []
    assert duplicate_census_keys([("a", 1, []), ("b", 1, [])]) == []
    assert duplicate_census_keys([("a", 1, []), ("b", 1, []), ("a", 2, [])]) == ["a"]
    assert duplicate_census_keys([("grp_health", 1, [])]) == ["grp_health"]
    print("gen_collectors_def self-test: ok")
    return 0


def main():
    if len(sys.argv) >= 2 and sys.argv[1] == "--self-test":
        sys.exit(self_test())
    if len(sys.argv) >= 3 and sys.argv[1] == "--check-def":
        sys.exit(check_def(sys.argv[2]))
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    rows = []
    for line in open(sys.argv[1], encoding="utf-8"):
        line = line.rstrip("\n")
        if not line or line.startswith("#") or line.startswith("key\t"):
            continue
        key, n, cats = (line.split("\t") + ["", ""])[:3]
        parsed = []
        for part in cats.split(";"):
            if ":" in part:
                c, cnt = part.rsplit(":", 1)
                parsed.append((c, int(cnt)))
        rows.append((key, int(n or 0), parsed))
    dup_keys = duplicate_census_keys(rows)
    if dup_keys:
        print("DUPLICATE KEY in the census (or a collector named like a group): "
              + " ".join(dup_keys), file=sys.stderr)
        sys.exit(1)

    out = []
    out.append("/* core/collectors.def — display metadata and GROUPING for collector keys.")
    out.append(" *")
    out.append(" * GENERATED by tools/gen_collectors_def.py from the collector census")
    out.append(" * (docs/source-pages-revamp/collector-census-latest.tsv); edit the rules there, or")
    out.append(" * this file directly for a one-off label — the generator refuses nothing and")
    out.append(" * a hand edit survives until the next regeneration, so prefer the rules.")
    out.append(" *")
    out.append(" * `source_def.collector` is a MACHINE KEY: the beat a source was authored and")
    out.append(" * probed in (hpengine rows default to their table's file name). Every key the")
    out.append(" * registry carries is listed here with a PARENT: one of the `grp_*` GROUP")
    out.append(" * entries below (parent NULL). A group is a natural-language heading the")
    out.append(" * Collectors pages and the iOS dashboard nest collectors under; a collector")
    out.append(" * the server meets that is NOT listed here is shown under `grp_unassigned`,")
    out.append(" * visibly, and tests/unit/test_sourceapi.c fails while any exists.")
    out.append(" *")
    out.append(" *   COLLECTOR(key, label, label_ja, description, parent)")
    out.append(" */")
    out.append("")
    out.append("/* ── groups ──────────────────────────────────────────────────────────── */")
    for k, l, lj, d in GROUPS:
        out.append(f"COLLECTOR({cstr(k)}, {cstr(l)}, {cstr(lj)},\n          {cstr(d)}, NULL)")
    out.append('COLLECTOR("grp_unassigned", "Unassigned — add to core/collectors.def", "未分類",\n'
               '          "Collectors the registry carries that collectors.def does not list yet. Should be empty.", NULL)')
    out.append("")
    out.append("/* ── collectors (parent = group) ─────────────────────────────────────── */")
    unassigned = []
    by_group = {}
    for key, n, cats in sorted(rows, key=lambda r: (-r[1], r[0])):
        grp = assign(key, cats)
        if grp == "grp_unassigned":
            unassigned.append(key)
        by_group.setdefault(grp, []).append((key, n, cats))
    for grp in [g[0] for g in GROUPS] + ["grp_unassigned"]:
        members = by_group.get(grp, [])
        if not members:
            continue
        label = next((g[1] for g in GROUPS if g[0] == grp), "Unassigned")
        out.append(f"/* {label}: {len(members)} collector(s), {sum(m[1] for m in members)} sources */")
        for key, n, cats in members:
            lab, lj, desc = LABELS.get(key, (humanise(key), None, None))
            if key.startswith("hp") and key not in LABELS:
                print(f"WARNING: hp key {key} has no human label ({lab!r})", file=sys.stderr)
            if key.startswith("osint_") and key not in LABELS:
                lj = f"OSINTピボット — {key[len('osint_'):]}"
                desc = f"Hand-written entity pivots whose category is {key[len('osint_'):]} (collectors/sources/, DEFR/DEF rows)."
            top = ", ".join(f"{c} {cnt}" for c, cnt in cats[:3])
            comment = f"  /* {n} src; {top} */" if top else f"  /* {n} src */"
            out.append(f"COLLECTOR({cstr(key)}, {cstr(lab)}, {cstr(lj)}, {cstr(desc)}, {cstr(grp)}){comment}")
        out.append("")
    # Every category a SOURCE may carry -> its topic (a grp_* group). A collector's
    # group is its majority category; a source's topic is its OWN category, so a
    # university repository filed in a mixed table still reads as Science.
    out.append("/* ── category -> topic (per source; collectortab.c source_topic_of) ── */")
    out.append("#ifdef CATEGORY_TOPIC")
    for c in sorted(CATEGORY_GROUP):
        out.append(f"CATEGORY_TOPIC({cstr(c)}, {cstr(CATEGORY_GROUP[c])})")
    out.append("#endif")
    sys.stdout.write("\n".join(out).rstrip("\n") + "\n")
    print(f"# {len(rows)} collectors, {len(GROUPS)} groups, {len(unassigned)} unassigned", file=sys.stderr)
    if unassigned:
        print("UNASSIGNED: " + " ".join(unassigned), file=sys.stderr)
        sys.exit(1)


if __name__ == "__main__":
    main()
