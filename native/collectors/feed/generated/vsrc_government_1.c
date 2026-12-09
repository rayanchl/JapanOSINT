/* Verified-live government sources (60), part 1.
 * Every endpoint in this file returned 2xx and parsed to at
 * least one record at generation time; see
 * docs/verified-sources-manifest.tsv for the recorded proof.
 * Scaffolded once by collectors/gen_verified_sources.py; HAND-MAINTAINED
 * since — this file, not the manifest, is the current copy. The
 * generator refuses to overwrite it without --force. */
#include "_verified_macros.inc"
#include "lib/pagewalk.h"
/* VJSON_IDKEYS: the shim sink that keys a row on a named field
 * (gov-co-secop1 below — the uid precedence list finds nothing in a SECOP
 * record and falls back to the first scalar, which is the contracting
 * authority). The macro lives in its own include, not in
 * _verified_macros.inc, so a file using it has to pull it in. */
#include "_vjson_idkeys.inc"

VRSS(gov_afdb_news, "gov-afdb-news", "African Development Bank — News", "アフリカ開発銀行 ニュース",
  "world_gov_intergovernmental", "transparency",
  "https://www.afdb.org/en/news-and-events/rss",
  "en", "[\"africa\",\"afdb\",\"development\",\"finance\"]", 3600,
  "African Development Bank project approvals, country strategies and governance announcements.");

VJSON(gov_am_data, "gov-am-data", "Armenia Open Data", "アルメニア公開データ",
  "world_gov_data_portals", "transparency",
  "https://data.opendata.am/api/3/action/package_search?rows=50&sort=id%20asc",
  "result.results",
  "hy", "[\"armenia\",\"opendata\",\"caucasus\",\"catalogue\"]", 86400,
  "Newly published datasets on the Armenian open data portal.");

VJSON(gov_ar_datos_ckan, "gov-ar-datos-ckan", "datos.gob.ar — Argentine Open Data", "datos.gob.ar アルゼンチン公開データ",
  "world_gov_data_portals", "transparency",
  "https://datos.gob.ar/api/3/action/package_search?rows=50&sort=id%20asc",
  "result.results",
  "es", "[\"argentina\",\"opendata\",\"catalogue\",\"latam\"]", 86400,
  "Newly published datasets on the Argentine national open data portal.");

VJSON(gov_au_data_ckan, "gov-au-data-ckan", "data.gov.au — Australian Open Data", "data.gov.au オーストラリア公開データ",
  "world_gov_data_portals", "transparency",
  "https://data.gov.au/data/api/3/action/package_search?rows=50&sort=id%20asc",
  "result.results",
  "en", "[\"australia\",\"opendata\",\"catalogue\",\"pacific\"]", 86400,
  "Newly published datasets across Australian federal, state and territory government.");

VRSS(gov_bea_news, "gov-bea-news", "Bureau of Economic Analysis — Releases", "米国経済分析局 統計発表",
  "world_gov_agencies", "statistics",
  "https://apps.bea.gov/rss/rss.xml",
  "en", "[\"usa\",\"bea\",\"gdp\",\"statistics\"]", 86400,
  "GDP, personal income and trade statistics releases from the US Bureau of Economic Analysis.");

VJSON(gov_br_ibge_municipios, "gov-br-ibge-municipios", "IBGE — Municipality Registry", "IBGE ブラジル市町村台帳",
  "world_gov_agencies", "registry",
  "https://servicodados.ibge.gov.br/api/v1/localidades/municipios",
  "",
  "pt", "[\"brazil\",\"geography\",\"registry\",\"latam\"]", 604800,
  "All 5,571 Brazilian municipalities with IBGE codes, microregion and state — a geocoding backbone.");

VJSON(gov_br_ibge_noticias, "gov-br-ibge-noticias", "IBGE — Statistical News", "IBGE ブラジル統計ニュース",
  "world_gov_statistics", "statistics",
  "https://servicodados.ibge.gov.br/api/v3/noticias/?qtd=50",
  "items",
  "pt", "[\"brazil\",\"statistics\",\"ibge\",\"latam\"]", 21600,
  "Brazilian Institute of Geography and Statistics release announcements and data commentary.");

VRSS(gov_ca_news_en, "gov-ca-news-en", "Government of Canada — News (EN)", "カナダ政府 ニュース（英語）",
  "world_gov_agencies", "transparency",
  "https://api.io.canada.ca/io-server/gc/news/en/v2?sort=publishedDate&orderBy=desc&pick=50&format=atom",
  "en", "[\"canada\",\"government\",\"press\"]", 3600,
  "All Government of Canada news releases and statements across departments, in English.");

VRSS(gov_ca_news_fr, "gov-ca-news-fr", "Government of Canada — News (FR)", "カナダ政府 ニュース（仏語）",
  "world_gov_agencies", "transparency",
  "https://api.io.canada.ca/io-server/gc/news/fr/v2?sort=publishedDate&orderBy=desc&pick=50&format=atom",
  "fr", "[\"canada\",\"government\",\"press\"]", 3600,
  "All Government of Canada news releases and statements across departments, in French.");

VJSON(gov_ca_open_ckan, "gov-ca-open-ckan", "Open Government Canada — Datasets", "カナダ政府 公開データ",
  "world_gov_agencies", "transparency",
  "https://open.canada.ca/data/en/api/3/action/package_search?rows=20&sort=id%20asc",
  "result.results",
  "en", "[\"canada\",\"opendata\",\"catalogue\"]", 86400,
  "Newly published datasets on the Government of Canada open data portal.");

VJSON(gov_ca_statcan_cubes, "gov-ca-statcan-cubes", "Statistics Canada — Data Cube Registry", "カナダ統計局 データキューブ一覧",
  "world_gov_statistics", "statistics",
  "https://www150.statcan.gc.ca/t1/wds/rest/getAllCubesListLite",
  "",
  "en", "[\"canada\",\"statistics\",\"statcan\",\"catalogue\"]", 604800,
  "Registry of all 8,000+ Statistics Canada data tables with release dates and dimensions.");

VRSS(gov_cbo_pubs, "gov-cbo-pubs", "Congressional Budget Office — Publications", "米国議会予算局 刊行物",
  "world_gov_agencies", "transparency",
  "https://www.cbo.gov/publications/all/rss.xml",
  "en", "[\"usa\",\"cbo\",\"fiscal\",\"analysis\"]", 86400,
  "Cost estimates, budget outlooks and analytic reports from the US Congressional Budget Office.");

VRSS(gov_cedefop_news, "gov-cedefop-news", "Cedefop — Vocational Training News", "欧州職業訓練開発センター ニュース",
  "world_gov_agencies", "statistics",
  "https://www.cedefop.europa.eu/en/rss.xml",
  "en", "[\"eu\",\"cedefop\",\"skills\",\"labour\"]", 86400,
  "Cedefop analyses of EU vocational education, skills forecasts and labour market data.");

VJSON(gov_cl_datos_ckan, "gov-cl-datos-ckan", "datos.gob.cl — Chilean Open Data", "datos.gob.cl チリ公開データ",
  "world_gov_data_portals", "transparency",
  "https://datos.gob.cl/api/3/action/package_search?rows=1000&sort=id%20asc",
  "result.results",
  "es", "[\"chile\",\"opendata\",\"catalogue\",\"latam\"]", 86400,
  "Newly published datasets on the Chilean national open data portal.");

/* 294 of 1,000 records a run collapsed (registry sweep). The record carries no
   field VJSON's uid precedence list knows, so it fell back to hashing (title,
   link, date) — and no TITLE key matches either, so the label is the record's
   FIRST SCALAR, which is `entidad`: the contracting authority. Every process
   DANE publishes shared one uid. Measured 2026-10-25 over ten pages (the shape
   the engine reads): 500 records, 485 distinct whole, and `id_del_proceso` is
   485 — equal to the distinct-whole count, so it IS the identity and the 15
   repeats are the upstream's own byte-identical duplicates. */
VJSON_IDKEYS(gov_co_secop1, "gov-co-secop1", "SECOP I — Colombian Procurement", "SECOP I コロンビア調達",
  "world_gov_agencies", "procurement",
  "https://www.datos.gov.co/resource/p6dx-8zbt.json?$limit=50&$order=:id",
  "",
  "es", "[\"colombia\",\"procurement\",\"contracts\",\"latam\"]", 3600,
  "Colombian SECOP I public contracting records with entity, value and contractor.",
  "id_del_proceso");

/* LEFT ON THE FALLBACK DELIBERATELY, measured 2026-10-25 — the sibling above
   needed a key and this one does not, from the same starting symptom. Over
   twenty pages: 1,000 records, 1,000 distinct whole, and the best field key is
   `numero_del_contrato` at 943; `codigo_entidad_en_secop+numero_del_contrato`
   and `numero_de_proceso+numero_del_contrato` are also 943. The engine's own
   reading is 999 of 1,000 stored. So declaring the "real" id would LOSE 57
   records a run where the content-hash fallback loses 2. Compare a proposed key
   against the row's CURRENT loss before changing it; a contract number is not
   unique in this register and the register does not publish anything that is. */
VJSON(gov_co_secop2, "gov-co-secop2", "SECOP II — Colombian Procurement", "SECOP II コロンビア調達",
  "world_gov_agencies", "procurement",
  "https://www.datos.gov.co/resource/rpmr-utcd.json?$limit=50&$order=:id",
  "",
  "es", "[\"colombia\",\"procurement\",\"contracts\",\"latam\"]", 3600,
  "Colombian SECOP II electronic contracting records including awards and modifications.");

/* Scoped Socrata catalogue rows below carry `order=createdAt` (2026-11-07),
 * as their scoped siblings already do. Without it the catalogue answers in
 * relevance order, which promises nothing stable across an offset walk.
 * Measured on api.us.socrata.com: `order=createdAt` is NEWEST FIRST (NYC,
 * 3,032 datasets, first 2026-09-29; `createdAt ASC` answers 2011), the total
 * does not move, offset=3 continues the same order, and `order=frobnicate` is
 * HTTP 400 "not a supported sort". Newest-first means a dataset created during
 * the walk can repeat one record at a page seam, never skip one; the
 * 20-page ceiling is then the newest 2,000 (limit=100) or 1,000 (limit=50). */
VJSON(gov_co_socrata_catalog, "gov-co-socrata-catalog", "datos.gov.co — Colombian Dataset Catalogue", "datos.gov.co コロンビア データ目録",
  "world_gov_data_portals", "transparency",
  "https://api.us.socrata.com/api/catalog/v1?domains=www.datos.gov.co&limit=50&order=createdAt",
  "results",
  "es", "[\"colombia\",\"opendata\",\"catalogue\",\"latam\"]", 86400,
  "Catalogue of Colombian government open datasets, the discovery layer above SECOP and others.");

/* 2026-11-07: publishedFrom was frozen at 2026-07-01, a lower bound that grew forever. The search answers
 * newest first, 100 a page, with a links.next cursor the walk follows, and the host rate-limits at
 * 12 requests per 120 s (HTTP 429 "Rate limit of 12 exceeded", Retry-After 120, measured
 * 2026-11-07), so a walk over four months of releases at 100 a page runs into the limit
 * before it ends. A rolling 7 days ({date-7d}) is ~350 releases (100 covered 2026-11-06T12:18 to
 * 2026-11-08T10:14), about four requests: complete, and well inside the limit. */
VJSON(gov_contractsfinder_ocds, "gov-contractsfinder-ocds", "Contracts Finder — UK OCDS Feed", "英国契約検索 OCDSフィード",
  "world_gov_agencies", "procurement",
  "https://www.contractsfinder.service.gov.uk/Published/Notices/OCDS/Search?publishedFrom={date-7d}",
  "releases",
  "en", "[\"uk\",\"procurement\",\"contracts\",\"ocds\"]", 3600,
  "OCDS releases for below-threshold UK public contracts and awards from Contracts Finder.");

/* 2026-11-07: RecallDateStart was frozen at 2026-01-01 (a lower bound that grows through the year and then
 * goes stale). {date-1y} is a rolling year: 574 recalls, newest 2026-11-05, one complete root
 * array (measured 2026-11-07; 514 from 2026-01-01). */
VJSON(gov_cpsc_recalls, "gov-cpsc-recalls", "CPSC — Consumer Product Recalls", "米国CPSC 製品リコール",
  "world_gov_agencies", "regulator",
  "https://www.saferproducts.gov/RestWebServices/Recall?format=json&RecallDateStart={date-1y}",
  "",
  "en", "[\"usa\",\"cpsc\",\"recalls\",\"consumer\"]", 21600,
  "US Consumer Product Safety Commission recall records with hazard, remedy, importer and units.");

/* gov-dataeuropa-search is ONE REQUEST, deliberately, and the measurement that
 * forced it is the strongest reading in this file.
 *
 * The row used to carry `limit=50&page=0` under a 2026-09-07 note saying the
 * portal's own 0-based `page` gave the walk "something real to step", verified
 * that day as "page=0 and page=1 are 100 distinct ids". The registry sweep then
 * read it 100 emitted / 52 stored, and three CONSECUTIVE RUNS of the unchanged
 * row through the engine emitted 500, 200 and 100 records, storing 103, 102 and
 * 101. Nothing about the row or the binary changed between them.
 *
 * The cause is that this index has no stable ordering, and that was measured
 * from both ends (2026-10-24):
 *   - page=0 read twice is byte-identical, and page=1 read twice is NOT;
 *   - `sort` is ignored on the GET: `sort=id+asc`, `relevance+desc` and
 *     `title+asc` all return the identical first three records, and so does the
 *     control `frobnicate=7`;
 *   - the POST form of the same endpoint VALIDATES the key and still ignores
 *     the value, which is the sharper trap: `{"sort":"id"}` is a 400 naming the
 *     schema ("input don't match type ARRAY"), so a 400 on a bad spelling looks
 *     like proof the parameter is real — and `{"sort":["id+asc"]}`,
 *     `["id+desc"]` and the control `["frobnicate+asc"]` then all return the
 *     same first three records. A PARAMETER THAT VALIDATES IS NOT A PARAMETER
 *     THAT WORKS; only an unknown field inside a well-typed value separates
 *     them.
 * So the walk's own length was decided by whether a drifting index happened to
 * re-serve a page the repeat guard recognised. Its record count measured the
 * drift, not the portal.
 *
 * `pw_walk_max(..., 1)` reads the one page that IS stable and files the shared
 * disclosure naming the upstream's own `result.count` — 9,079 procurement
 * datasets against the 100 read. That is the honest shape for a
 * relevance-ranked search whose deeper pages cannot be walked without
 * re-reading and skipping, and it is the row's own name: a search, not a
 * register. `limit=100` is one request of 4.4 MB (the API caps `limit` at
 * somewhere between 1,000 and 2,000; 1,000 records is 58 MB, against the 64 MB
 * body ceiling, so the size is a cost choice and not a limit of the endpoint).
 *
 * Titles come out of DCAT language maps (`title: {"en": …, "fr": …}`), which
 * `pick()` in lib/jsonlist.c now reads — before that every record here was
 * stored as "procurement <slug>" and the engine's own shape notice said so. */
/* The plain emit, through the walker so the disclosure is pagewalk's and not a
 * second copy of it (rule 4c). `seen` non-NULL says the caller discloses. */
typedef struct { const char *path, *record_type, *lang, *tags_json; } eudp_opts;

static int eudp_emit_page(const source_ctx *c, intel_sink *s, const char *id,
                          cJSON *doc, void *ud, int *seen) {
  (void)c;
  eudp_opts *o = (eudp_opts *)ud;
  return jsonlist_emit_ex(s, id, doc, o->path, o->record_type, o->lang,
                          o->tags_json, seen);
}

static int run_gov_dataeuropa_search(const source_ctx *c, intel_sink *s) {
  eudp_opts o = { "result.results", "procurement", "en",
                  "[\"eu\",\"opendata\",\"procurement\",\"catalogue\"]" };
  int n = pw_walk_max(c, s, "gov-dataeuropa-search",
                      "https://data.europa.eu/api/hub/search/search?q=procurement&limit=100",
                      pw_fetch_json, eudp_emit_page, &o,
                      1);   /* exhaustive-ok: the one page this index serves stably; the remainder is disclosed from result.count (measured 2026-10-24) */
  if (n < 0) { fprintf(stderr, "[gov-dataeuropa-search] fetch failed\n"); return -1; }
  return 0;
}
static const source_def gov_dataeuropa_search = {
  .id = "gov-dataeuropa-search", .collector = "government", .engine = "vjson",
  .name = "data.europa.eu — Dataset Search",
  .name_ja = "欧州オープンデータポータル 検索",
  .update_interval_sec = 86400, .run = run_gov_dataeuropa_search,
  .category = "procurement", .type = "api",
  .url = "https://data.europa.eu/api/hub/search/search?q=procurement&limit=100",
  .description = "Search across the official EU open data portal, here scoped "
    "to public procurement datasets. One stable page of the ranked result set; "
    "the portal's own count of matches is disclosed per run.",
  .layer = NULL, .free_tier = 1 };
REGISTER_SOURCE(gov_dataeuropa_search)

VJSON(gov_do_datos_ckan, "gov-do-datos-ckan", "Datos Abiertos República Dominicana", "ドミニカ共和国公開データ",
  "world_gov_data_portals", "transparency",
  "https://datos.gob.do/api/3/action/package_search?rows=50&sort=id%20asc",
  "result.results",
  "es", "[\"dominicanrepublic\",\"opendata\",\"catalogue\",\"latam\"]", 86400,
  "Newly published datasets on the Dominican Republic national open data portal.");

VRSS(gov_dod_news, "gov-dod-news", "US Department of Defense — Releases", "米国国防総省 発表",
  "world_gov_agencies", "regulator",
  "https://www.defense.gov/DesktopModules/ArticleCS/RSS.ashx?ContentType=1&Site=945&max=20",
  "en", "[\"usa\",\"dod\",\"defense\",\"military\"]", 3600,
  "Official US Department of Defense press releases and contract announcements.");

VRSS(gov_dol_releases, "gov-dol-releases", "US Department of Labor — News Releases", "米国労働省 報道発表",
  "world_gov_agencies", "regulator",
  "https://www.dol.gov/rss/releases.xml",
  "en", "[\"usa\",\"dol\",\"labor\",\"enforcement\"]", 3600,
  "US Department of Labor news, including wage-and-hour and safety enforcement actions.");

VRSS(gov_efsa_news, "gov-efsa-news", "EFSA — Food Safety Outputs", "欧州食品安全機関 発表",
  "world_gov_agencies", "regulator",
  "https://www.efsa.europa.eu/en/all/rss",
  "en", "[\"eu\",\"efsa\",\"foodsafety\",\"regulator\"]", 3600,
  "European Food Safety Authority scientific opinions, alerts and news.");

VRSS(gov_eige_news, "gov-eige-news", "European Institute for Gender Equality — News", "欧州ジェンダー平等研究所 ニュース",
  "world_gov_agencies", "statistics",
  "https://eige.europa.eu/rss.xml",
  "en", "[\"eu\",\"gender\",\"eige\"]", 86400,
  "EIGE research, indices and policy news on gender equality across the EU.");

VRSS(gov_era_news, "gov-era-news", "EU Agency for Railways — News", "欧州鉄道機関 ニュース",
  "world_gov_agencies", "regulator",
  "https://www.era.europa.eu/rss.xml",
  "en", "[\"eu\",\"rail\",\"safety\",\"regulator\"]", 86400,
  "European Union Agency for Railways safety certifications, standards and announcements.");

/* gov-es-datos-catalog: this is a JSON linked-data API
 * ({format:"linked-data-api", result:{items:[…], next:"…?_page=1"}}), but the
 * row was declared VCSV, so every run split the JSON text into "CSV lines" —
 * 261 fragments emitted, 189 stored, none a dataset (2026-09-15). As JSON: the
 * records are result.items, each keyed by its own catalogue URI `_about` (200
 * of 200 distinct; page 0 and page 1 share none). Two shaping steps, both from
 * values in the page: the upstream's `result.next` is lifted to the top level
 * the page walker reads, with the row's `_pageSize=200` re-appended (the link
 * drops it and would fall back to 10 a page); and `title`, a list of
 * {_value,_lang}, gets its Spanish value (else the first) copied to `name` so
 * the emitter can label the record. The title list itself is untouched. */
#include "_vjson_idkeys.inc"
static void datos_es_prep(cJSON *doc) {
  cJSON *r = cJSON_GetObjectItemCaseSensitive(doc, "result");
  const char *nx = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(r, "next"));
  if (nx && *nx && !cJSON_GetObjectItemCaseSensitive(doc, "next")) {
    size_t n = strlen(nx) + 24;
    char *u = malloc(n);
    if (u) {
      snprintf(u, n, "%s%s", nx, strstr(nx, "_pageSize=") ? "" : "&_pageSize=200");
      cJSON_AddStringToObject(doc, "next", u);
      free(u);
    }
  }
  cJSON *rec;
  cJSON_ArrayForEach(rec, cJSON_GetObjectItemCaseSensitive(r, "items")) {
    cJSON *t = cJSON_GetObjectItemCaseSensitive(rec, "title");
    if (!cJSON_IsArray(t) || cJSON_GetObjectItemCaseSensitive(rec, "name")) continue;
    const char *es = NULL, *any = NULL;
    cJSON *o;
    cJSON_ArrayForEach(o, t) {
      const char *v = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(o, "_value"));
      const char *l = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(o, "_lang"));
      if (!v || !*v) continue;
      if (!any) any = v;
      if (l && strcmp(l, "es") == 0) { es = v; break; }
    }
    if (es || any) cJSON_AddStringToObject(rec, "name", es ? es : any);
  }
}

VJSON_PREP(gov_es_datos_catalog, "gov-es-datos-catalog", "datos.gob.es — Spanish Open Data Catalogue", "datos.gob.es スペイン公開データ",
  "world_gov_data_portals", "transparency",
  "https://datos.gob.es/apidata/catalog/dataset?_pageSize=200&_page=0",
  "result.items",
  "es", "[\"spain\",\"opendata\",\"catalogue\"]", 86400,
  "Linked-data catalogue of datasets published by Spanish national, regional and local bodies.",
  "_about", datos_es_prep);

VRSS(gov_eucommission_press_de, "gov-eucommission-press-de", "European Commission — Press Corner (DE)", "欧州委員会 報道発表（独語）",
  "world_gov_eu_bodies", "regulator",
  "https://ec.europa.eu/commission/presscorner/api/rss?language=de",
  "de", "[\"eu\",\"commission\",\"press\"]", 3600,
  "European Commission press releases, statements and speeches in German.");

VRSS(gov_eucommission_press_es, "gov-eucommission-press-es", "European Commission — Press Corner (ES)", "欧州委員会 報道発表（西語）",
  "world_gov_eu_bodies", "regulator",
  "https://ec.europa.eu/commission/presscorner/api/rss?language=es",
  "es", "[\"eu\",\"commission\",\"press\"]", 3600,
  "European Commission press releases, statements and speeches in Spanish.");

VRSS(gov_eucommission_press_fr, "gov-eucommission-press-fr", "European Commission — Press Corner (FR)", "欧州委員会 報道発表（仏語）",
  "world_gov_eu_bodies", "regulator",
  "https://ec.europa.eu/commission/presscorner/api/rss?language=fr",
  "fr", "[\"eu\",\"commission\",\"press\"]", 3600,
  "European Commission press releases, statements and speeches in French.");

VRSS(gov_eucommission_press_it, "gov-eucommission-press-it", "European Commission — Press Corner (IT)", "欧州委員会 報道発表（伊語）",
  "world_gov_eu_bodies", "regulator",
  "https://ec.europa.eu/commission/presscorner/api/rss?language=it",
  "it", "[\"eu\",\"commission\",\"press\"]", 3600,
  "European Commission press releases, statements and speeches in Italian.");

VRSS(gov_eucommission_press_nl, "gov-eucommission-press-nl", "European Commission — Press Corner (NL)", "欧州委員会 報道発表（蘭語）",
  "world_gov_eu_bodies", "regulator",
  "https://ec.europa.eu/commission/presscorner/api/rss?language=nl",
  "nl", "[\"eu\",\"commission\",\"press\"]", 3600,
  "European Commission press releases, statements and speeches in Dutch.");

VRSS(gov_eucommission_press_pl, "gov-eucommission-press-pl", "European Commission — Press Corner (PL)", "欧州委員会 報道発表（波語）",
  "world_gov_eu_bodies", "regulator",
  "https://ec.europa.eu/commission/presscorner/api/rss?language=pl",
  "pl", "[\"eu\",\"commission\",\"press\"]", 3600,
  "European Commission press releases, statements and speeches in Polish.");

VRSS(gov_eucommission_press_pt, "gov-eucommission-press-pt", "European Commission — Press Corner (PT)", "欧州委員会 報道発表（葡語）",
  "world_gov_eu_bodies", "regulator",
  "https://ec.europa.eu/commission/presscorner/api/rss?language=pt",
  "pt", "[\"eu\",\"commission\",\"press\"]", 3600,
  "European Commission press releases, statements and speeches in Portuguese.");

VJSON(gov_europarl_opendata_docs, "gov-europarl-opendata-docs", "European Parliament — Open Data Documents", "欧州議会 オープンデータ文書",
  "world_gov_eu_bodies", "parliament",
  "https://data.europarl.europa.eu/api/v2/documents?format=application%2Fld%2Bjson&limit=50",
  "data",
  "en", "[\"eu\",\"parliament\",\"documents\",\"linkeddata\"]", 3600,
  "Linked-data records for European Parliament tabled documents, reports and resolutions.");

VJSON(gov_europarl_opendata_meps, "gov-europarl-opendata-meps", "European Parliament — MEP Registry", "欧州議会 議員登録データ",
  "world_gov_eu_bodies", "parliament",
  "https://data.europarl.europa.eu/api/v2/meps?format=application%2Fld%2Bjson&limit=50",
  "data",
  "en", "[\"eu\",\"parliament\",\"members\",\"pep\"]", 86400,
  "Structured registry of Members of the European Parliament with country and political group.");

VRSS(gov_europarl_press_de, "gov-europarl-press-de", "European Parliament — Press Releases (DE)", "欧州議会 報道発表（独語）",
  "world_gov_eu_bodies", "parliament",
  "https://www.europarl.europa.eu/rss/doc/press-releases/de.xml",
  "de", "[\"eu\",\"parliament\",\"press\"]", 3600,
  "Official European Parliament press releases in German.");

VRSS(gov_europarl_press_en, "gov-europarl-press-en", "European Parliament — Press Releases (EN)", "欧州議会 報道発表（英語）",
  "world_gov_eu_bodies", "parliament",
  "https://www.europarl.europa.eu/rss/doc/press-releases/en.xml",
  "en", "[\"eu\",\"parliament\",\"press\"]", 3600,
  "Official European Parliament press releases in English.");

VRSS(gov_europarl_press_es, "gov-europarl-press-es", "European Parliament — Press Releases (ES)", "欧州議会 報道発表（西語）",
  "world_gov_eu_bodies", "parliament",
  "https://www.europarl.europa.eu/rss/doc/press-releases/es.xml",
  "es", "[\"eu\",\"parliament\",\"press\"]", 3600,
  "Official European Parliament press releases in Spanish.");

VRSS(gov_europarl_press_fr, "gov-europarl-press-fr", "European Parliament — Press Releases (FR)", "欧州議会 報道発表（仏語）",
  "world_gov_eu_bodies", "parliament",
  "https://www.europarl.europa.eu/rss/doc/press-releases/fr.xml",
  "fr", "[\"eu\",\"parliament\",\"press\"]", 3600,
  "Official European Parliament press releases in French.");

VJSON(gov_eurostat_gdp, "gov-eurostat-gdp", "Eurostat — GDP and Main Aggregates", "ユーロスタット GDP主要集計",
  "world_gov_eu_bodies", "statistics",
  "https://ec.europa.eu/eurostat/api/dissemination/statistics/1.0/data/nama_10_gdp?format=JSON&lang=en&lastTimePeriod=1",
  "extension.annotation",
  "en", "[\"eu\",\"eurostat\",\"gdp\",\"timeseries\"]", 86400,
  "JSON-stat cube of annual GDP and main national accounts aggregates for all EU and EFTA countries.");

VRSS(gov_fda_press, "gov-fda-press", "FDA — Press Announcements", "米国FDA 報道発表",
  "world_gov_agencies", "regulator",
  "https://www.fda.gov/about-fda/contact-fda/stay-informed/rss-feeds/press-releases/rss.xml",
  "en", "[\"usa\",\"fda\",\"medicines\",\"regulator\"]", 3600,
  "US Food and Drug Administration press announcements including approvals and enforcement.");

VJSON(gov_federalregister_agencies, "gov-federalregister-agencies", "US Federal Register — Agency Registry", "米国連邦官報 発行機関一覧",
  "world_gov_agencies", "registry",
  "https://www.federalregister.gov/api/v1/agencies.json",
  "",
  "en", "[\"usa\",\"registry\",\"agencies\"]", 86400,
  "Canonical list of 472 US federal agencies and sub-agencies that publish in the Federal Register.");

/* gov-federalregister-docs: the API publishes its own continuation,
 * `next_page_url` carrying a `search_after_cursor` (2026-09-15), but the plain
 * VJSON walker does not read that key and instead advanced `page=N` under
 * order=newest — whose many same-date documents have no total order across
 * separate offset queries. VJSON_PREP walks with lib/pagewalk.c, which follows
 * `next_page_url`, so each page continues from the last document received.
 * That alone still stored 1,834 of 2,000: the records carry no `id`, so the
 * emitter fell back to a title/link/date hash, and recurring titles ("Sunshine
 * Act Meetings", "Agency Information Collection Activities…") collide ACROSS
 * pages, where the in-page guard cannot see them. Measured 2026-09-15: 20
 * pages, 2,000 records, 2,000 distinct `document_number` — the Register's own
 * citation id — so the uid is keyed on it. */
VJSON_PREP(gov_federalregister_docs, "gov-federalregister-docs", "US Federal Register — Newest Documents", "米国連邦官報 最新文書",
  "world_gov_agencies", "gazette",
  "https://www.federalregister.gov/api/v1/documents.json?per_page=100&order=newest",
  "results",
  "en", "[\"usa\",\"gazette\",\"regulation\",\"rulemaking\"]", 3600,
  "Every rule, proposed rule and notice published in the US Federal Register, newest first, with agency and docket metadata.",
  "document_number", NULL);

VJSON(gov_federalregister_pi, "gov-federalregister-pi", "US Federal Register — Public Inspection", "米国連邦官報 事前公開文書",
  "world_gov_agencies", "gazette",
  "https://www.federalregister.gov/api/v1/public-inspection-documents/current.json",
  "results",
  "en", "[\"usa\",\"gazette\",\"regulation\",\"earlywarning\"]", 3600,
  "Documents filed for public inspection before formal Federal Register publication — the earliest sight of new US rules.");

VJSON(gov_findatender_ocds, "gov-findatender-ocds", "Find a Tender — UK OCDS Feed", "英国政府調達 OCDSフィード",
  "world_gov_agencies", "procurement",
  "https://www.find-tender.service.gov.uk/api/1.0/ocdsReleasePackages",
  "releases",
  "en", "[\"uk\",\"procurement\",\"tenders\",\"ocds\"]", 3600,
  "Open Contracting Data Standard releases for high-value UK public procurement notices.");

/* gov-fr-boamp-ods: `sort=dateparution` alone is not a total order — a single
 * publication day holds thousands of notices — so the rows=50 offset walk
 * re-served some and skipped others: 1,000 walked, 974 distinct recordid,
 * every repeat byte-identical (2026-09-15). ODS v1 takes ONE sort parameter
 * but a comma list inside it; `dateparution,idweb` keeps newest-first and
 * breaks the ties on the notice's own id: 1,000 walked, 1,000 distinct. */
VJSON(gov_fr_boamp_ods, "gov-fr-boamp-ods", "BOAMP — French Public Tender Notices", "BOAMP フランス公共調達公告",
  "world_gov_agencies", "procurement",
  "https://boamp-datadila.opendatasoft.com/api/records/1.0/search/?dataset=boamp&rows=50&sort=dateparution,idweb",
  "records",
  "fr", "[\"france\",\"procurement\",\"tenders\"]", 3600,
  "French Bulletin officiel des annonces de marchés publics: tender notices and awards.");

VJSON(gov_fr_datagouv_datasets, "gov-fr-datagouv-datasets", "data.gouv.fr — French Open Datasets", "フランス公開データ データセット",
  "world_gov_agencies", "transparency",
  "https://www.data.gouv.fr/api/1/datasets/?page_size=50",
  "data",
  "fr", "[\"france\",\"opendata\",\"catalogue\"]", 86400,
  "Newly published datasets on the French national open data platform.");

VJSON(gov_fr_datagouv_orgs, "gov-fr-datagouv-orgs", "data.gouv.fr — Publishing Organisations", "フランス公開データ 公開機関",
  "world_gov_agencies", "registry",
  "https://www.data.gouv.fr/api/1/organizations/?page_size=50",
  "data",
  "fr", "[\"france\",\"opendata\",\"organisations\"]", 604800,
  "Registry of French public bodies publishing open data, with sector and activity.");

VRSS(gov_fra_news, "gov-fra-news", "EU Fundamental Rights Agency — News", "EU基本権機関 ニュース",
  "world_gov_agencies", "transparency",
  "https://fra.europa.eu/en/rss.xml",
  "en", "[\"eu\",\"humanrights\",\"fra\"]", 3600,
  "Reports and news from the EU Agency for Fundamental Rights.");

VJSON(gov_govdata_de, "gov-govdata-de", "GovData — German Open Data Portal", "GovData ドイツ公開データ",
  "world_gov_data_portals", "transparency",
  "https://www.govdata.de/ckan/api/3/action/package_search?rows=50&sort=id%20asc",
  "result.results",
  "de", "[\"germany\",\"opendata\",\"catalogue\"]", 86400,
  "Newly published datasets across German federal, state and municipal open data portals.");

VRSS(gov_govinfo_budget, "gov-govinfo-budget", "GovInfo — US Budget Documents", "米国連邦予算文書",
  "world_gov_agencies", "statistics",
  "https://www.govinfo.gov/rss/budget.xml",
  "en", "[\"usa\",\"budget\",\"fiscal\"]", 86400,
  "Budget of the United States Government documents and appendices.");

VRSS(gov_govinfo_dcpd, "gov-govinfo-dcpd", "GovInfo — Presidential Documents", "米国大統領文書集",
  "world_gov_agencies", "gazette",
  "https://www.govinfo.gov/rss/dcpd.xml",
  "en", "[\"usa\",\"president\",\"executive\",\"proclamations\"]", 86400,
  "Compilation of Presidential Documents: executive orders, proclamations, remarks and memoranda.");

VRSS(gov_govinfo_fr, "gov-govinfo-fr", "GovInfo — Federal Register Issues", "米国連邦官報 発行号",
  "world_gov_agencies", "gazette",
  "https://www.govinfo.gov/rss/fr.xml",
  "en", "[\"usa\",\"gazette\",\"regulation\"]", 3600,
  "Daily Federal Register issues as released on GovInfo.");

VRSS(gov_govinfo_gaoreports, "gov-govinfo-gaoreports", "GovInfo — GAO Reports", "米国会計検査院 報告書",
  "world_gov_agencies", "transparency",
  "https://www.govinfo.gov/rss/gaoreports.xml",
  "en", "[\"usa\",\"audit\",\"oversight\",\"gao\"]", 86400,
  "Government Accountability Office audit and oversight reports as published on GovInfo.");

VRSS(gov_govuk_all_atom, "gov-govuk-all-atom", "GOV.UK — All Content", "GOV.UK 全コンテンツ",
  "uk_gov_other", "transparency",
  "https://www.gov.uk/search/all.atom",
  "en", "[\"uk\",\"govuk\",\"firehose\"]", 3600,
  "Combined firehose of newly published GOV.UK content of every document type.");

VRSS(gov_govuk_drug_alerts, "gov-govuk-drug-alerts", "MHRA — Drug and Device Alerts", "MHRA 医薬品・医療機器警報",
  "uk_gov_other", "regulator",
  "https://www.gov.uk/drug-device-alerts.atom",
  "en", "[\"uk\",\"mhra\",\"recalls\",\"medicines\"]", 3600,
  "UK medicines and medical device safety alerts, recalls and field safety notices.");

VRSS(gov_govuk_guidance_atom, "gov-govuk-guidance-atom", "GOV.UK — Guidance and Regulation", "GOV.UK 指針・規制",
  "uk_gov_regulators", "regulator",
  "https://www.gov.uk/search/guidance-and-regulation.atom",
  "en", "[\"uk\",\"govuk\",\"guidance\",\"regulation\"]", 3600,
  "New UK government guidance and regulatory documents across all departments.");

VRSS(gov_govuk_org_borderforce, "gov-govuk-org-borderforce", "UK Border Force — Announcements", "英国国境警備隊 発表",
  "uk_gov_justice_police", "regulator",
  "https://www.gov.uk/government/organisations/border-force.atom",
  "en", "[\"uk\",\"border\",\"customs\",\"seizures\"]", 3600,
  "UK Border Force seizures, interdictions and operational announcements.");

VRSS(gov_govuk_org_caa, "gov-govuk-org-caa", "UK Civil Aviation Authority", "英国民間航空局",
  "uk_gov_regulators", "regulator",
  "https://www.gov.uk/government/organisations/civil-aviation-authority.atom",
  "en", "[\"uk\",\"aviation\",\"caa\",\"regulator\"]", 3600,
  "UK Civil Aviation Authority licensing, airspace and consumer enforcement announcements.");
