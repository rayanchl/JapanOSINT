/* Verified-live eastasia_data sources (60), part 1.
 * Every endpoint in this file returned 2xx and parsed to at
 * least one record at generation time; see
 * docs/verified-sources-manifest.tsv for the recorded proof.
 * Scaffolded once by collectors/gen_verified_sources.py; HAND-MAINTAINED
 * since — this file, not the manifest, is the current copy. The
 * generator refuses to overwrite it without --force. */
#include "_verified_macros.inc"

/* THE FIFTEEN DATA GO JP ROWS READ data.e-gov.go.jp DIRECTLY (2026-11-07).
 *
 * www.data.go.jp now 301s every /data/api/3/action/ request to
 * https://data.e-gov.go.jp/data/api/3/action/<action> and DROPS THE QUERY
 * STRING on the way, so each topic row was asking the whole catalogue with
 * no q=, no rows= and no sort — the default first 10 of 18,828 — and storing
 * it under "AED", "防災", … : rule 4d (a filter silently ignored) on a
 * scheduled row, every gate green. Measured the same minute, one request per
 * row, result.count via www. against the e-gov host:
 *
 *     q=           via www.data.go.jp    via data.e-gov.go.jp
 *     AED                18,828                 1,800
 *     バス               18,828                 1,438
 *     防災               18,828                 3,798
 *     地震               18,828                 2,205
 *     避難所             18,828                 1,606
 *     消防               18,828                 1,586
 *     土砂災害           18,828                   965
 *     医療               18,828                 6,102
 *     人口               18,828                 4,895
 *     公共施設           18,828                 4,775
 *     河川               18,828                 2,137
 *     道路               18,828                 3,285
 *     学校               18,828                 5,770
 *     観光               18,828                 3,258
 *
 * Controls on the e-gov host: q=zzqqxxnotaword answers 0 (the filter is
 * read), start=2 answers two different ids from start=0 (rows/start page),
 * and sort=id desc answers a different first id from id asc (the sort is
 * honoured). The count moving is the proof the query now arrives. The walk
 * is rows=100 x the 20-page ceiling = 2,000 a run, so AED, バス, 避難所,
 * 消防, 土砂災害 complete and the rest read their first 2,000 by id and
 * disclose the remainder (VJSON cannot declare page_resume).
 *
 * eas-datagojp-recent (current_package_list_with_resources?limit=100) lost
 * its limit= the same way: 10 records via www., 100 on the e-gov host. It is
 * a recency row (that action is newest-modified first), so it keeps its
 * order and walks limit/offset from the head. */
VJSON(eas_datagojp_recent, "eas-datagojp-recent", "DATA GO JP — most recently updated datasets with resources", "データカタログサイト DATA GO JP — 最近更新されたデータセット",
  "eastasia_data", "opendata",
  "https://data.e-gov.go.jp/data/api/3/action/current_package_list_with_resources?limit=100",
  "result",
  "ja", "[\"jpn\",\"opendata\",\"national\",\"catalog\"]", 21600,
  "Newest Japanese national open data records including their file resource URLs and formats.");

/* THE 14 eas-datagojp-topic-* ROWS BELOW STORED ONE RESULT UNDER 14 NAMES until
   2026-11-16 (tools/audit_scheduled_filter.py, FILTER_IGNORED): they asked
   www.data.go.jp, which 301s to data.e-gov.go.jp and DROPS THE QUERY STRING,
   so `q=AED`, `q=バス` and an impossible word each answered the same first 10
   of 18,829 datasets (200 / 66,140 bytes / 10 records, three times). Asked of
   data.e-gov.go.jp directly the search is honoured; measured through the
   engine the same day: aed 1,800, bus 1,439, evacuation-shelters 1,606,
   fire-service 1,592, landslide 967, and the other nine reach the 20-page
   ceiling at 2,000 with a truncation notice. Rule 4d on scheduled rows. */
VJSON(eas_datagojp_topic_aed, "eas-datagojp-topic-aed", "DATA GO JP — AED defibrillator locations datasets", "データカタログサイト DATA GO JP — 「AED」関連データセット",
  "eastasia_data", "opendata",
  "https://data.e-gov.go.jp/data/api/3/action/package_search?q=AED&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"national\",\"aed\"]", 86400,
  "Japanese national open data catalogue slice for AED defibrillator locations, spanning every ministry and agency.");

VJSON(eas_datagojp_topic_bus, "eas-datagojp-topic-bus", "DATA GO JP — bus services datasets", "データカタログサイト DATA GO JP — 「バス」関連データセット",
  "eastasia_data", "opendata",
  "https://data.e-gov.go.jp/data/api/3/action/package_search?q=%E3%83%90%E3%82%B9&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"national\",\"bus\"]", 86400,
  "Japanese national open data catalogue slice for bus services, spanning every ministry and agency.");

VJSON(eas_datagojp_topic_disaster_prevention, "eas-datagojp-topic-disaster-prevention", "DATA GO JP — disaster prevention datasets", "データカタログサイト DATA GO JP — 「防災」関連データセット",
  "eastasia_data", "opendata",
  "https://data.e-gov.go.jp/data/api/3/action/package_search?q=%E9%98%B2%E7%81%BD&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"national\",\"disaster-prevention\"]", 64800,
  "Japanese national open data catalogue slice for disaster prevention, spanning every ministry and agency.");

VJSON(eas_datagojp_topic_earthquake, "eas-datagojp-topic-earthquake", "DATA GO JP — earthquakes datasets", "データカタログサイト DATA GO JP — 「地震」関連データセット",
  "eastasia_data", "opendata",
  "https://data.e-gov.go.jp/data/api/3/action/package_search?q=%E5%9C%B0%E9%9C%87&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"national\",\"earthquake\"]", 86400,
  "Japanese national open data catalogue slice for earthquakes, spanning every ministry and agency.");

VJSON(eas_datagojp_topic_evacuation_shelters, "eas-datagojp-topic-evacuation-shelters", "DATA GO JP — evacuation shelters datasets", "データカタログサイト DATA GO JP — 「避難所」関連データセット",
  "eastasia_data", "opendata",
  "https://data.e-gov.go.jp/data/api/3/action/package_search?q=%E9%81%BF%E9%9B%A3%E6%89%80&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"national\",\"evacuation-shelters\"]", 43200,
  "Japanese national open data catalogue slice for evacuation shelters, spanning every ministry and agency.");

VJSON(eas_datagojp_topic_fire_service, "eas-datagojp-topic-fire-service", "DATA GO JP — fire and rescue datasets", "データカタログサイト DATA GO JP — 「消防」関連データセット",
  "eastasia_data", "opendata",
  "https://data.e-gov.go.jp/data/api/3/action/package_search?q=%E6%B6%88%E9%98%B2&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"national\",\"fire-service\"]", 64800,
  "Japanese national open data catalogue slice for fire and rescue, spanning every ministry and agency.");

VJSON(eas_datagojp_topic_landslide, "eas-datagojp-topic-landslide", "DATA GO JP — landslide hazard datasets", "データカタログサイト DATA GO JP — 「土砂災害」関連データセット",
  "eastasia_data", "opendata",
  "https://data.e-gov.go.jp/data/api/3/action/package_search?q=%E5%9C%9F%E7%A0%82%E7%81%BD%E5%AE%B3&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"national\",\"landslide\"]", 43200,
  "Japanese national open data catalogue slice for landslide hazard, spanning every ministry and agency.");

VJSON(eas_datagojp_topic_medical, "eas-datagojp-topic-medical", "DATA GO JP — medical facilities datasets", "データカタログサイト DATA GO JP — 「医療」関連データセット",
  "eastasia_data", "opendata",
  "https://data.e-gov.go.jp/data/api/3/action/package_search?q=%E5%8C%BB%E7%99%82&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"national\",\"medical\"]", 43200,
  "Japanese national open data catalogue slice for medical facilities, spanning every ministry and agency.");

VJSON(eas_datagojp_topic_population, "eas-datagojp-topic-population", "DATA GO JP — population statistics datasets", "データカタログサイト DATA GO JP — 「人口」関連データセット",
  "eastasia_data", "opendata",
  "https://data.e-gov.go.jp/data/api/3/action/package_search?q=%E4%BA%BA%E5%8F%A3&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"national\",\"population\"]", 43200,
  "Japanese national open data catalogue slice for population statistics, spanning every ministry and agency.");

VJSON(eas_datagojp_topic_public_facilities, "eas-datagojp-topic-public-facilities", "DATA GO JP — public facilities datasets", "データカタログサイト DATA GO JP — 「公共施設」関連データセット",
  "eastasia_data", "opendata",
  "https://data.e-gov.go.jp/data/api/3/action/package_search?q=%E5%85%AC%E5%85%B1%E6%96%BD%E8%A8%AD&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"national\",\"public-facilities\"]", 64800,
  "Japanese national open data catalogue slice for public facilities, spanning every ministry and agency.");

VJSON(eas_datagojp_topic_rivers, "eas-datagojp-topic-rivers", "DATA GO JP — rivers and waterways datasets", "データカタログサイト DATA GO JP — 「河川」関連データセット",
  "eastasia_data", "opendata",
  "https://data.e-gov.go.jp/data/api/3/action/package_search?q=%E6%B2%B3%E5%B7%9D&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"national\",\"rivers\"]", 64800,
  "Japanese national open data catalogue slice for rivers and waterways, spanning every ministry and agency.");

VJSON(eas_datagojp_topic_roads, "eas-datagojp-topic-roads", "DATA GO JP — roads datasets", "データカタログサイト DATA GO JP — 「道路」関連データセット",
  "eastasia_data", "opendata",
  "https://data.e-gov.go.jp/data/api/3/action/package_search?q=%E9%81%93%E8%B7%AF&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"national\",\"roads\"]", 43200,
  "Japanese national open data catalogue slice for roads, spanning every ministry and agency.");

VJSON(eas_datagojp_topic_schools, "eas-datagojp-topic-schools", "DATA GO JP — schools datasets", "データカタログサイト DATA GO JP — 「学校」関連データセット",
  "eastasia_data", "opendata",
  "https://data.e-gov.go.jp/data/api/3/action/package_search?q=%E5%AD%A6%E6%A0%A1&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"national\",\"schools\"]", 86400,
  "Japanese national open data catalogue slice for schools, spanning every ministry and agency.");

VJSON(eas_datagojp_topic_tourism, "eas-datagojp-topic-tourism", "DATA GO JP — tourism datasets", "データカタログサイト DATA GO JP — 「観光」関連データセット",
  "eastasia_data", "opendata",
  "https://data.e-gov.go.jp/data/api/3/action/package_search?q=%E8%A6%B3%E5%85%89&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"national\",\"tourism\"]", 64800,
  "Japanese national open data catalogue slice for tourism, spanning every ministry and agency.");

/* eas-estat-dashboard-*: both documents are one wrapper object
 * ({GET_META_*_INF:{RESULT, PARAMETER, METADATA_INF:{CLASS_INF:{CLASS_OBJ}}}})
 * with no scalar at its top, so "." emitted nothing, every run (2026-09-14).
 * The indicator rows are CLASS_OBJ itself, keyed on @code. The region table
 * nests each prefecture under its parent's CLASS; the hook lists the parent
 * (without CLASS) and every child (with the parent's @parentRegionCode) as
 * records, keyed on @regionCode. */
#include "_vjson_idkeys.inc"
static void estat_regions_prep(cJSON *doc) {
  cJSON *objs = jsonlist_find_array(doc, "GET_META_REGION_INF.METADATA_INF.CLASS_INF.CLASS_OBJ");
  if (!objs) return;
  cJSON *out = cJSON_CreateArray();
  if (!out) return;
  cJSON *p;
  cJSON_ArrayForEach(p, objs) {
    if (!cJSON_IsObject(p)) continue;
    cJSON *parent = cJSON_Duplicate(p, 1);
    if (!parent) break;
    cJSON *kids = cJSON_DetachItemFromObjectCaseSensitive(parent, "CLASS");
    cJSON *pcode = cJSON_GetObjectItemCaseSensitive(p, "@parentRegionCode");
    cJSON_AddItemToArray(out, parent);
    cJSON *k = cJSON_IsArray(kids) ? kids->child : kids;
    for (; k; k = cJSON_IsArray(kids) ? k->next : NULL) {
      if (!cJSON_IsObject(k)) continue;
      cJSON *child = cJSON_Duplicate(k, 1);
      if (!child) break;
      if (pcode && !cJSON_GetObjectItemCaseSensitive(child, "@parentRegionCode"))
        cJSON_AddItemToObject(child, "@parentRegionCode", cJSON_Duplicate(pcode, 1));
      cJSON_AddItemToArray(out, child);
    }
    cJSON_Delete(kids);
  }
  cJSON_AddItemToObject(doc, "records", out);
}

VJSON_IDKEYS(eas_estat_dashboard_indicator, "eas-estat-dashboard-indicator", "Statistics Dashboard (e-Stat) — indicator metadata", "統計ダッシュボード — 指標メタ情報",
  "eastasia_data", "economy",
  "https://dashboard.e-stat.go.jp/api/1.0/Json/getIndicatorInfo?Lang=JP&IndicatorCode=0201010000000010000",
  "GET_META_INDICATOR_INF.METADATA_INF.CLASS_INF.CLASS_OBJ",
  "ja", "[\"jpn\",\"statistics\",\"economy\",\"population\"]", 86400,
  "Keyless e-Stat Statistics Dashboard metadata for a headline indicator: definition, source survey and available breakdowns.",
  "@code");

VJSON_PREP(eas_estat_dashboard_regions, "eas-estat-dashboard-regions", "Statistics Dashboard (e-Stat) — region code hierarchy", "統計ダッシュボード — 地域コード一覧",
  "eastasia_data", "economy",
  "https://dashboard.e-stat.go.jp/api/1.0/Json/getRegionInfo?Lang=JP&ParentRegionCode=00000",
  "records",
  "ja", "[\"jpn\",\"statistics\",\"reference\",\"prefecture\"]", 86400,
  "Prefecture and region code table used to join e-Stat statistical series to Japanese administrative areas.",
  "@regionCode", estat_regions_prep);

VJSON(eas_gkukan_aigid, "eas-gkukan-aigid", "G-kukan Information Centre — Association for Promotion of Infrastructure Geospatial Information Distribution datasets", "G空間情報センター — 一般社団法人 社会基盤情報流通推進協議会 公開データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?fq=organization:aigid&rows=50&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"catalog\"]", 86400,
  "Reference geospatial datasets curated by AIGID, the operator of the G-kukan centre.");

VJSON(eas_gkukan_aigid_mobility, "eas-gkukan-aigid-mobility", "G-kukan Information Centre — AIGID human mobility analysis team datasets", "G空間情報センター — AIGID 人流解析チーム 公開データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?fq=organization:aigid-team&rows=50&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"catalog\"]", 43200,
  "People-flow and mobility analysis datasets derived from mobile location data.");

VJSON(eas_gkukan_aist, "eas-gkukan-aist", "G-kukan Information Centre — National Institute of Advanced Industrial Science and Technology datasets", "G空間情報センター — 国立研究開発法人 産業技術総合研究所 公開データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?fq=organization:aist&rows=50&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"catalog\"]", 72000,
  "Geological, seismic and resource geodata published by AIST, including the Geological Survey of Japan.");

VJSON(eas_gkukan_cao_japan_trench, "eas-gkukan-cao-japan-trench", "G-kukan Information Centre — Cabinet Office — Japan and Chishima Trench earthquake study group datasets", "G空間情報センター — 内閣府 中央防災会議 日本海溝・千島海溝周辺海溝型地震専門調査会 公開データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?fq=organization:naikakufu-002&rows=50&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"catalog\"]", 72000,
  "Modelled shaking, tsunami inundation and damage layers for Japan Trench and Kuril Trench scenarios.");

VJSON(eas_gkukan_cao_tokai_nankai, "eas-gkukan-cao-tokai-nankai", "G-kukan Information Centre — Cabinet Office — Tokai / Tonankai / Nankai earthquake study group datasets", "G空間情報センター — 内閣府 中央防災会議 東海・東南海・南海地震専門調査会 公開データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?fq=organization:naikakufu-004&rows=50&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"catalog\"]", 57600,
  "Modelled shaking, tsunami and damage layers for the Tokai, Tonankai and Nankai megathrust scenarios.");

VJSON(eas_gkukan_fuchu_city, "eas-gkukan-fuchu-city", "G-kukan Information Centre — Fuchu City, Tokyo datasets", "G空間情報センター — 東京都 府中市 公開データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?fq=organization:tokyo-132063&rows=50&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"catalog\"]", 72000,
  "Municipal geospatial datasets published by Fuchu City, Tokyo.");

VJSON(eas_gkukan_ichikawa_city, "eas-gkukan-ichikawa-city", "G-kukan Information Centre — Ichikawa City, Chiba datasets", "G空間情報センター — 千葉県 市川市 公開データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?fq=organization:chiba-122033&rows=50&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"catalog\"]", 72000,
  "Municipal geospatial datasets published by Ichikawa City, Chiba.");

VJSON(eas_gkukan_itami_city, "eas-gkukan-itami-city", "G-kukan Information Centre — Itami City, Hyogo datasets", "G空間情報センター — 兵庫県 伊丹市 公開データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?fq=organization:hyogo-itami&rows=50&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"catalog\"]", 57600,
  "Municipal geospatial datasets published by Itami City, Hyogo.");

VJSON(eas_gkukan_maff_farm_polygons, "eas-gkukan-maff-farm-polygons", "G-kukan Information Centre — MAFF farmland parcel polygons datasets", "G空間情報センター — 農林水産省 農地筆ポリゴン 公開データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?fq=organization:aigid-maff-tokei-porigon&rows=50&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"catalog\"]", 86400,
  "Nationwide farmland parcel polygon datasets used for agricultural land monitoring.");

VJSON(eas_gkukan_maff_statistics, "eas-gkukan-maff-statistics", "G-kukan Information Centre — MAFF Statistics Department datasets", "G空間情報センター — 農林水産省 大臣官房統計部 公開データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?fq=organization:mafftoukeibu&rows=50&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"catalog\"]", 86400,
  "Agricultural, forestry and fisheries statistics geodata from the MAFF Statistics Department.");

VJSON(eas_gkukan_mlit_real_estate, "eas-gkukan-mlit-real-estate", "G-kukan Information Centre — MLIT Real Estate and Construction Economy Bureau datasets", "G空間情報センター — 国土交通省 不動産・建設経済局 公開データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?fq=organization:fudosan&rows=50&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"catalog\"]", 57600,
  "Land price, transaction and construction-economy geodata published by MLIT.");

VJSON(eas_gkukan_moj_registry_maps, "eas-gkukan-moj-registry-maps", "G-kukan Information Centre — Ministry of Justice registry map conversions datasets", "G空間情報センター — 法務省登記所備付地図データ変換済 公開データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?fq=organization:aigid-moj-map&rows=50&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"catalog\"]", 43200,
  "Converted cadastral registry map (14-jo map) datasets released by the Ministry of Justice.");

VJSON(eas_gkukan_mojmap_01hokkaido, "eas-gkukan-mojmap-01hokkaido", "G-kukan Information Centre — MOJ cadastral registry maps, Hokkaido", "G空間情報センター — 法務省登記所備付地図 北海道",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?fq=organization:moj-01hokkaido&rows=50&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"cadastre\",\"land\",\"geospatial\"]", 86400,
  "Parcel-level cadastral registry map datasets for Hokkaido, released by the Ministry of Justice as open data.");

VJSON(eas_gkukan_mojmap_07fukushima, "eas-gkukan-mojmap-07fukushima", "G-kukan Information Centre — MOJ cadastral registry maps, Fukushima", "G空間情報センター — 法務省登記所備付地図 福島県",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?fq=organization:moj-07fukushima&rows=50&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"cadastre\",\"land\",\"geospatial\"]", 86400,
  "Parcel-level cadastral registry map datasets for Fukushima, released by the Ministry of Justice as open data.");

VJSON(eas_gkukan_mojmap_11saitama, "eas-gkukan-mojmap-11saitama", "G-kukan Information Centre — MOJ cadastral registry maps, Saitama", "G空間情報センター — 法務省登記所備付地図 埼玉県",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?fq=organization:moj-11saitama&rows=50&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"cadastre\",\"land\",\"geospatial\"]", 86400,
  "Parcel-level cadastral registry map datasets for Saitama, released by the Ministry of Justice as open data.");

VJSON(eas_gkukan_mojmap_12chiba, "eas-gkukan-mojmap-12chiba", "G-kukan Information Centre — MOJ cadastral registry maps, Chiba", "G空間情報センター — 法務省登記所備付地図 千葉県",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?fq=organization:moj-12chiba&rows=50&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"cadastre\",\"land\",\"geospatial\"]", 86400,
  "Parcel-level cadastral registry map datasets for Chiba, released by the Ministry of Justice as open data.");

VJSON(eas_gkukan_mojmap_13tokyo, "eas-gkukan-mojmap-13tokyo", "G-kukan Information Centre — MOJ cadastral registry maps, Tokyo", "G空間情報センター — 法務省登記所備付地図 東京都",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?fq=organization:moj-13tokyo&rows=50&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"cadastre\",\"land\",\"geospatial\"]", 86400,
  "Parcel-level cadastral registry map datasets for Tokyo, released by the Ministry of Justice as open data.");

VJSON(eas_gkukan_mojmap_14kanagawa, "eas-gkukan-mojmap-14kanagawa", "G-kukan Information Centre — MOJ cadastral registry maps, Kanagawa", "G空間情報センター — 法務省登記所備付地図 神奈川県",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?fq=organization:moj-14kanagawa&rows=50&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"cadastre\",\"land\",\"geospatial\"]", 86400,
  "Parcel-level cadastral registry map datasets for Kanagawa, released by the Ministry of Justice as open data.");

VJSON(eas_gkukan_mojmap_20nagano, "eas-gkukan-mojmap-20nagano", "G-kukan Information Centre — MOJ cadastral registry maps, Nagano", "G空間情報センター — 法務省登記所備付地図 長野県",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?fq=organization:moj-20nagano&rows=50&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"cadastre\",\"land\",\"geospatial\"]", 86400,
  "Parcel-level cadastral registry map datasets for Nagano, released by the Ministry of Justice as open data.");

VJSON(eas_gkukan_mojmap_23aichi, "eas-gkukan-mojmap-23aichi", "G-kukan Information Centre — MOJ cadastral registry maps, Aichi", "G空間情報センター — 法務省登記所備付地図 愛知県",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?fq=organization:moj-23aichi&rows=50&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"cadastre\",\"land\",\"geospatial\"]", 86400,
  "Parcel-level cadastral registry map datasets for Aichi, released by the Ministry of Justice as open data.");

VJSON(eas_gkukan_mojmap_27osaka, "eas-gkukan-mojmap-27osaka", "G-kukan Information Centre — MOJ cadastral registry maps, Osaka", "G空間情報センター — 法務省登記所備付地図 大阪府",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?fq=organization:moj-27osaka&rows=50&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"cadastre\",\"land\",\"geospatial\"]", 86400,
  "Parcel-level cadastral registry map datasets for Osaka, released by the Ministry of Justice as open data.");

VJSON(eas_gkukan_mojmap_28hyogo, "eas-gkukan-mojmap-28hyogo", "G-kukan Information Centre — MOJ cadastral registry maps, Hyogo", "G空間情報センター — 法務省登記所備付地図 兵庫県",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?fq=organization:moj-28hyogo&rows=50&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"cadastre\",\"land\",\"geospatial\"]", 86400,
  "Parcel-level cadastral registry map datasets for Hyogo, released by the Ministry of Justice as open data.");

VJSON(eas_gkukan_mojmap_40fukuoka, "eas-gkukan-mojmap-40fukuoka", "G-kukan Information Centre — MOJ cadastral registry maps, Fukuoka", "G空間情報センター — 法務省登記所備付地図 福岡県",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?fq=organization:moj-40fukuoka&rows=50&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"cadastre\",\"land\",\"geospatial\"]", 86400,
  "Parcel-level cadastral registry map datasets for Fukuoka, released by the Ministry of Justice as open data.");

VJSON(eas_gkukan_mojmap_43kumamoto, "eas-gkukan-mojmap-43kumamoto", "G-kukan Information Centre — MOJ cadastral registry maps, Kumamoto", "G空間情報センター — 法務省登記所備付地図 熊本県",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?fq=organization:moj-43kumamoto&rows=50&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"cadastre\",\"land\",\"geospatial\"]", 86400,
  "Parcel-level cadastral registry map datasets for Kumamoto, released by the Ministry of Justice as open data.");

VJSON(eas_gkukan_mojmap_46kagoshima, "eas-gkukan-mojmap-46kagoshima", "G-kukan Information Centre — MOJ cadastral registry maps, Kagoshima", "G空間情報センター — 法務省登記所備付地図 鹿児島県",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?fq=organization:moj-46kagoshima&rows=50&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"cadastre\",\"land\",\"geospatial\"]", 86400,
  "Parcel-level cadastral registry map datasets for Kagoshima, released by the Ministry of Justice as open data.");

VJSON(eas_gkukan_otawara_city, "eas-gkukan-otawara-city", "G-kukan Information Centre — Otawara City, Tochigi datasets", "G空間情報センター — 栃木県 大田原市 公開データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?fq=organization:tochigi-092100&rows=50&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"catalog\"]", 86400,
  "Municipal geospatial datasets published by Otawara City, Tochigi.");

VJSON(eas_gkukan_sano_city, "eas-gkukan-sano-city", "G-kukan Information Centre — Sano City, Tochigi datasets", "G空間情報センター — 栃木県 佐野市 公開データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?fq=organization:tochigi-092045&rows=50&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"catalog\"]", 57600,
  "Municipal geospatial datasets published by Sano City, Tochigi.");

VJSON(eas_gkukan_setagaya_ward, "eas-gkukan-setagaya-ward", "G-kukan Information Centre — Setagaya Ward, Tokyo datasets", "G空間情報センター — 東京都 世田谷区 公開データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?fq=organization:tokyo-setagaya&rows=50&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"catalog\"]", 43200,
  "Ward-level geospatial datasets published by Setagaya, Tokyo.");

VJSON(eas_gkukan_shizuoka_pref, "eas-gkukan-shizuoka-pref", "G-kukan Information Centre — Shizuoka Prefecture datasets", "G空間情報センター — 静岡県 公開データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?fq=organization:shizuokapref&rows=50&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"catalog\"]", 43200,
  "Shizuoka Prefecture geospatial datasets including point clouds, hazard layers and base maps.");

VJSON(eas_gkukan_topic_aed, "eas-gkukan-topic-aed", "G-kukan Information Centre — AED defibrillator locations geodata", "G空間情報センター — 「AED」関連データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?q=AED&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"aed\"]", 86400,
  "Geospatial datasets about AED defibrillator locations from every publisher on the Japanese national geospatial data centre.");

VJSON(eas_gkukan_topic_bousai, "eas-gkukan-topic-bousai", "G-kukan Information Centre — disaster prevention geodata", "G空間情報センター — 「防災」関連データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?q=%E9%98%B2%E7%81%BD&rows=20&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"disaster\"]", 43200,
  "Disaster-prevention geospatial datasets across all publishers on the national geospatial centre.");

VJSON(eas_gkukan_topic_bus, "eas-gkukan-topic-bus", "G-kukan Information Centre — bus services geodata", "G空間情報センター — 「バス」関連データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?q=%E3%83%90%E3%82%B9&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"bus\"]", 86400,
  "Geospatial datasets about bus services from every publisher on the Japanese national geospatial data centre.");

VJSON(eas_gkukan_topic_earthquake, "eas-gkukan-topic-earthquake", "G-kukan Information Centre — earthquake geodata", "G空間情報センター — 「地震」関連データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?q=%E5%9C%B0%E9%9C%87&rows=20&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"earthquake\"]", 43200,
  "Earthquake-related geospatial datasets across all publishers on the national geospatial centre.");

VJSON(eas_gkukan_topic_evacuation_shelters, "eas-gkukan-topic-evacuation-shelters", "G-kukan Information Centre — evacuation shelters geodata", "G空間情報センター — 「避難所」関連データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?q=%E9%81%BF%E9%9B%A3%E6%89%80&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"evacuation-shelters\"]", 43200,
  "Geospatial datasets about evacuation shelters from every publisher on the Japanese national geospatial data centre.");

VJSON(eas_gkukan_topic_fire_service, "eas-gkukan-topic-fire-service", "G-kukan Information Centre — fire and rescue geodata", "G空間情報センター — 「消防」関連データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?q=%E6%B6%88%E9%98%B2&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"fire-service\"]", 64800,
  "Geospatial datasets about fire and rescue from every publisher on the Japanese national geospatial data centre.");

VJSON(eas_gkukan_topic_landslide, "eas-gkukan-topic-landslide", "G-kukan Information Centre — landslide hazard geodata", "G空間情報センター — 「土砂災害」関連データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?q=%E5%9C%9F%E7%A0%82%E7%81%BD%E5%AE%B3&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"landslide\"]", 43200,
  "Geospatial datasets about landslide hazard from every publisher on the Japanese national geospatial data centre.");

VJSON(eas_gkukan_topic_medical, "eas-gkukan-topic-medical", "G-kukan Information Centre — medical facilities geodata", "G空間情報センター — 「医療」関連データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?q=%E5%8C%BB%E7%99%82&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"medical\"]", 43200,
  "Geospatial datasets about medical facilities from every publisher on the Japanese national geospatial data centre.");

VJSON(eas_gkukan_topic_population, "eas-gkukan-topic-population", "G-kukan Information Centre — population statistics geodata", "G空間情報センター — 「人口」関連データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?q=%E4%BA%BA%E5%8F%A3&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"population\"]", 43200,
  "Geospatial datasets about population statistics from every publisher on the Japanese national geospatial data centre.");

VJSON(eas_gkukan_topic_public_facilities, "eas-gkukan-topic-public-facilities", "G-kukan Information Centre — public facilities geodata", "G空間情報センター — 「公共施設」関連データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?q=%E5%85%AC%E5%85%B1%E6%96%BD%E8%A8%AD&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"public-facilities\"]", 64800,
  "Geospatial datasets about public facilities from every publisher on the Japanese national geospatial data centre.");

VJSON(eas_gkukan_topic_rivers, "eas-gkukan-topic-rivers", "G-kukan Information Centre — rivers and waterways geodata", "G空間情報センター — 「河川」関連データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?q=%E6%B2%B3%E5%B7%9D&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"rivers\"]", 64800,
  "Geospatial datasets about rivers and waterways from every publisher on the Japanese national geospatial data centre.");

VJSON(eas_gkukan_topic_roads, "eas-gkukan-topic-roads", "G-kukan Information Centre — roads geodata", "G空間情報センター — 「道路」関連データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?q=%E9%81%93%E8%B7%AF&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"roads\"]", 43200,
  "Geospatial datasets about roads from every publisher on the Japanese national geospatial data centre.");

VJSON(eas_gkukan_topic_schools, "eas-gkukan-topic-schools", "G-kukan Information Centre — schools geodata", "G空間情報センター — 「学校」関連データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?q=%E5%AD%A6%E6%A0%A1&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"schools\"]", 86400,
  "Geospatial datasets about schools from every publisher on the Japanese national geospatial data centre.");

VJSON(eas_gkukan_topic_tourism, "eas-gkukan-topic-tourism", "G-kukan Information Centre — tourism geodata", "G空間情報センター — 「観光」関連データセット",
  "eastasia_data", "opendata",
  "https://www.geospatial.jp/ckan/api/3/action/package_search?q=%E8%A6%B3%E5%85%89&rows=100&sort=id%20asc",
  "result.results",
  "ja", "[\"jpn\",\"opendata\",\"geospatial\",\"tourism\"]", 64800,
  "Geospatial datasets about tourism from every publisher on the Japanese national geospatial data centre.");
