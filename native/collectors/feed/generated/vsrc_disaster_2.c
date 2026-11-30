/* Verified-live disaster sources (60), part 2.
 * Every endpoint in this file returned 2xx and parsed to at
 * least one record at generation time; see
 * docs/verified-sources-manifest.tsv for the recorded proof.
 * Scaffolded once by collectors/gen_verified_sources.py; HAND-MAINTAINED
 * since — this file, not the manifest, is the current copy. The
 * generator refuses to overwrite it without --force. */
#include "_verified_macros.inc"
#include "lib/pagewalk.h"

/* Composite-id paged emit for the rows below whose identity is a TUPLE of the
 * upstream's own dimension columns. jsonlist_emit_paged_keyed takes a single
 * field name, so this hand-rolls the same paged-emit-with-relabelled-id
 * pattern as vsrc_environment_3.c (geo-tidesandcurrents-currents): the listed
 * fields are joined into a lowercase "id" that the jsonlist id precedence then
 * picks up. Nothing is removed from the record and no value is invented. */
typedef struct {
  const char *path, *record_type, *lang, *tags_json;
  const char *k[6];              /* NULL-terminated list of field names */
} d2_composite_opts;

static int d2_emit_page_composite(const source_ctx *c, intel_sink *s,
                                  const char *id, cJSON *doc, void *ud,
                                  int *seen) {
  (void)c;
  d2_composite_opts *o = (d2_composite_opts *)ud;
  cJSON *arr = jsonlist_find_array(doc, o->path);
  if (arr) {
    cJSON *rec;
    cJSON_ArrayForEach(rec, arr) {
      if (!cJSON_IsObject(rec)) continue;
      char buf[320];
      size_t at = 0;
      int have = 0;
      buf[0] = '\0';
      for (int i = 0; i < 6 && o->k[i]; i++) {
        cJSON *v = cJSON_GetObjectItemCaseSensitive(rec, o->k[i]);
        char one[128];
        one[0] = '\0';
        if (cJSON_IsString(v) && v->valuestring) {
          snprintf(one, sizeof one, "%s", v->valuestring);
          have = 1;
        } else if (cJSON_IsNumber(v)) {
          snprintf(one, sizeof one, "%.17g", v->valuedouble);
          have = 1;
        }
        if (at < sizeof buf - 1)
          at += (size_t)snprintf(buf + at, sizeof buf - at, "%s%s",
                                 i ? "|" : "", one);
        if (at >= sizeof buf - 1) { at = sizeof buf - 1; break; }
      }
      if (!have) continue;
      cJSON_DeleteItemFromObjectCaseSensitive(rec, "id");
      cJSON_AddStringToObject(rec, "id", buf);
    }
  }
  return jsonlist_emit_ex(s, id, doc, o->path, o->record_type, o->lang,
                          o->tags_json, seen);
}

VCSV(geo_firms_modis_europe_24h, "geo-firms-modis-europe-24h", "NASA FIRMS MODIS (Terra/Aqua) active fire — Europe (24 h)", "NASA FIRMS MODIS(Terra/Aqua) 活動火災 — ヨーロッパ(24時間)",
  "disaster", "wildfire",
  "https://firms.modaps.eosdis.nasa.gov/data/active_fire/modis-c6.1/csv/MODIS_C6_1_Europe_24h.csv",
  "en", "[\"wildfire\",\"firms\",\"nasa\",\"hotspot\",\"europe\"]", 3600,
  "Keyless FIRMS near-real-time thermal anomaly detections over Europe with per-pixel coordinates and fire radiative power.");

VCSV(geo_firms_modis_global_24h, "geo-firms-modis-global-24h", "NASA FIRMS MODIS active fire — global (24 h)", "NASA FIRMS MODIS 活動火災 — 全球(24時間)",
  "disaster", "wildfire",
  "https://firms.modaps.eosdis.nasa.gov/data/active_fire/modis-c6.1/csv/MODIS_C6_1_Global_24h.csv",
  "en", "[\"wildfire\",\"firms\",\"nasa\",\"global\"]", 3600,
  "Global MODIS active fire detections for the last 24 hours.");

VCSV(geo_firms_modis_nafrica_24h, "geo-firms-modis-nafrica-24h", "NASA FIRMS MODIS (Terra/Aqua) active fire — Northern and Central Africa (24 h)", "NASA FIRMS MODIS(Terra/Aqua) 活動火災 — 北・中部アフリカ(24時間)",
  "disaster", "wildfire",
  "https://firms.modaps.eosdis.nasa.gov/data/active_fire/modis-c6.1/csv/MODIS_C6_1_Northern_and_Central_Africa_24h.csv",
  "en", "[\"wildfire\",\"firms\",\"nasa\",\"hotspot\",\"nafrica\"]", 3600,
  "Keyless FIRMS near-real-time thermal anomaly detections over Northern and Central Africa with per-pixel coordinates and fire radiative power.");

VCSV(geo_firms_modis_nasia_24h, "geo-firms-modis-nasia-24h", "NASA FIRMS MODIS active fire — Europe (48 h)", "NASA FIRMS MODIS 活動火災 — 欧州(48時間)",
  "disaster", "wildfire",
  "https://firms.modaps.eosdis.nasa.gov/data/active_fire/modis-c6.1/csv/MODIS_C6_1_Europe_48h.csv",
  "en", "[\"wildfire\",\"firms\",\"nasa\",\"europe\"]", 7200,
  "48-hour MODIS window over Europe, giving persistence context for 24 h detections.");

VCSV(geo_firms_modis_russia_24h, "geo-firms-modis-russia-24h", "NASA FIRMS MODIS (Terra/Aqua) active fire — Russia and northern Asia (24 h)", "NASA FIRMS MODIS(Terra/Aqua) 活動火災 — ロシア・北アジア(24時間)",
  "disaster", "wildfire",
  "https://firms.modaps.eosdis.nasa.gov/data/active_fire/modis-c6.1/csv/MODIS_C6_1_Russia_Asia_24h.csv",
  "en", "[\"wildfire\",\"firms\",\"nasa\",\"hotspot\",\"russia\"]", 3600,
  "Keyless FIRMS near-real-time thermal anomaly detections over Russia and northern Asia with per-pixel coordinates and fire radiative power.");

VCSV(geo_firms_modis_safrica_24h, "geo-firms-modis-safrica-24h", "NASA FIRMS MODIS (Terra/Aqua) active fire — Southern Africa (24 h)", "NASA FIRMS MODIS(Terra/Aqua) 活動火災 — 南部アフリカ(24時間)",
  "disaster", "wildfire",
  "https://firms.modaps.eosdis.nasa.gov/data/active_fire/modis-c6.1/csv/MODIS_C6_1_Southern_Africa_24h.csv",
  "en", "[\"wildfire\",\"firms\",\"nasa\",\"hotspot\",\"safrica\"]", 3600,
  "Keyless FIRMS near-real-time thermal anomaly detections over Southern Africa with per-pixel coordinates and fire radiative power.");

VCSV(geo_firms_modis_samerica_24h, "geo-firms-modis-samerica-24h", "NASA FIRMS MODIS (Terra/Aqua) active fire — South America (24 h)", "NASA FIRMS MODIS(Terra/Aqua) 活動火災 — 南米(24時間)",
  "disaster", "wildfire",
  "https://firms.modaps.eosdis.nasa.gov/data/active_fire/modis-c6.1/csv/MODIS_C6_1_South_America_24h.csv",
  "en", "[\"wildfire\",\"firms\",\"nasa\",\"hotspot\",\"samerica\"]", 3600,
  "Keyless FIRMS near-real-time thermal anomaly detections over South America with per-pixel coordinates and fire radiative power.");

VCSV(geo_firms_modis_sasia_24h, "geo-firms-modis-sasia-24h", "NASA FIRMS MODIS (Terra/Aqua) active fire — South Asia (24 h)", "NASA FIRMS MODIS(Terra/Aqua) 活動火災 — 南アジア(24時間)",
  "disaster", "wildfire",
  "https://firms.modaps.eosdis.nasa.gov/data/active_fire/modis-c6.1/csv/MODIS_C6_1_South_Asia_24h.csv",
  "en", "[\"wildfire\",\"firms\",\"nasa\",\"hotspot\",\"sasia\"]", 3600,
  "Keyless FIRMS near-real-time thermal anomaly detections over South Asia with per-pixel coordinates and fire radiative power.");

VCSV(geo_firms_modis_seasia_24h, "geo-firms-modis-seasia-24h", "NASA FIRMS MODIS (Terra/Aqua) active fire — Southeast Asia (24 h)", "NASA FIRMS MODIS(Terra/Aqua) 活動火災 — 東南アジア(24時間)",
  "disaster", "wildfire",
  "https://firms.modaps.eosdis.nasa.gov/data/active_fire/modis-c6.1/csv/MODIS_C6_1_SouthEast_Asia_24h.csv",
  "en", "[\"wildfire\",\"firms\",\"nasa\",\"hotspot\",\"seasia\"]", 3600,
  "Keyless FIRMS near-real-time thermal anomaly detections over Southeast Asia with per-pixel coordinates and fire radiative power.");

VCSV(geo_firms_modis_usa_24h, "geo-firms-modis-usa-24h", "NASA FIRMS MODIS (Terra/Aqua) active fire — United States (contiguous) and Hawaii (24 h)", "NASA FIRMS MODIS(Terra/Aqua) 活動火災 — 米国本土・ハワイ(24時間)",
  "disaster", "wildfire",
  "https://firms.modaps.eosdis.nasa.gov/data/active_fire/modis-c6.1/csv/MODIS_C6_1_USA_contiguous_and_Hawaii_24h.csv",
  "en", "[\"wildfire\",\"firms\",\"nasa\",\"hotspot\",\"usa\"]", 3600,
  "Keyless FIRMS near-real-time thermal anomaly detections over United States (contiguous) and Hawaii with per-pixel coordinates and fire radiative power.");

VCSV(geo_firms_viirs_alaska_24h, "geo-firms-viirs-alaska-24h", "NASA FIRMS VIIRS S-NPP active fire — Alaska (24 h)", "NASA FIRMS VIIRS S-NPP 活動火災 — アラスカ(24時間)",
  "disaster", "wildfire",
  "https://firms.modaps.eosdis.nasa.gov/data/active_fire/suomi-npp-viirs-c2/csv/SUOMI_VIIRS_C2_Alaska_24h.csv",
  "en", "[\"wildfire\",\"firms\",\"nasa\",\"hotspot\",\"alaska\"]", 3600,
  "Keyless FIRMS near-real-time thermal anomaly detections over Alaska with per-pixel coordinates and fire radiative power.");

VCSV(geo_firms_viirs_anz_24h, "geo-firms-viirs-anz-24h", "NASA FIRMS VIIRS S-NPP active fire — Australia and New Zealand (24 h)", "NASA FIRMS VIIRS S-NPP 活動火災 — オーストラリア・ニュージーランド(24時間)",
  "disaster", "wildfire",
  "https://firms.modaps.eosdis.nasa.gov/data/active_fire/suomi-npp-viirs-c2/csv/SUOMI_VIIRS_C2_Australia_NewZealand_24h.csv",
  "en", "[\"wildfire\",\"firms\",\"nasa\",\"hotspot\",\"anz\"]", 3600,
  "Keyless FIRMS near-real-time thermal anomaly detections over Australia and New Zealand with per-pixel coordinates and fire radiative power.");

VCSV(geo_firms_viirs_camerica_24h, "geo-firms-viirs-camerica-24h", "NASA FIRMS VIIRS S-NPP active fire — Central America (24 h)", "NASA FIRMS VIIRS S-NPP 活動火災 — 中米(24時間)",
  "disaster", "wildfire",
  "https://firms.modaps.eosdis.nasa.gov/data/active_fire/suomi-npp-viirs-c2/csv/SUOMI_VIIRS_C2_Central_America_24h.csv",
  "en", "[\"wildfire\",\"firms\",\"nasa\",\"hotspot\",\"camerica\"]", 3600,
  "Keyless FIRMS near-real-time thermal anomaly detections over Central America with per-pixel coordinates and fire radiative power.");

VCSV(geo_firms_viirs_canada_24h, "geo-firms-viirs-canada-24h", "NASA FIRMS VIIRS S-NPP active fire — Canada (24 h)", "NASA FIRMS VIIRS S-NPP 活動火災 — カナダ(24時間)",
  "disaster", "wildfire",
  "https://firms.modaps.eosdis.nasa.gov/data/active_fire/suomi-npp-viirs-c2/csv/SUOMI_VIIRS_C2_Canada_24h.csv",
  "en", "[\"wildfire\",\"firms\",\"nasa\",\"hotspot\",\"canada\"]", 3600,
  "Keyless FIRMS near-real-time thermal anomaly detections over Canada with per-pixel coordinates and fire radiative power.");

VCSV(geo_firms_viirs_europe_24h, "geo-firms-viirs-europe-24h", "NASA FIRMS VIIRS S-NPP active fire — Europe (24 h)", "NASA FIRMS VIIRS S-NPP 活動火災 — ヨーロッパ(24時間)",
  "disaster", "wildfire",
  "https://firms.modaps.eosdis.nasa.gov/data/active_fire/suomi-npp-viirs-c2/csv/SUOMI_VIIRS_C2_Europe_24h.csv",
  "en", "[\"wildfire\",\"firms\",\"nasa\",\"hotspot\",\"europe\"]", 3600,
  "Keyless FIRMS near-real-time thermal anomaly detections over Europe with per-pixel coordinates and fire radiative power.");

VCSV(geo_firms_viirs_nafrica_24h, "geo-firms-viirs-nafrica-24h", "NASA FIRMS VIIRS S-NPP active fire — Northern and Central Africa (24 h)", "NASA FIRMS VIIRS S-NPP 活動火災 — 北・中部アフリカ(24時間)",
  "disaster", "wildfire",
  "https://firms.modaps.eosdis.nasa.gov/data/active_fire/suomi-npp-viirs-c2/csv/SUOMI_VIIRS_C2_Northern_and_Central_Africa_24h.csv",
  "en", "[\"wildfire\",\"firms\",\"nasa\",\"hotspot\",\"nafrica\"]", 3600,
  "Keyless FIRMS near-real-time thermal anomaly detections over Northern and Central Africa with per-pixel coordinates and fire radiative power.");

VCSV(geo_firms_viirs_russia_24h, "geo-firms-viirs-russia-24h", "NASA FIRMS VIIRS S-NPP active fire — Russia and northern Asia (24 h)", "NASA FIRMS VIIRS S-NPP 活動火災 — ロシア・北アジア(24時間)",
  "disaster", "wildfire",
  "https://firms.modaps.eosdis.nasa.gov/data/active_fire/suomi-npp-viirs-c2/csv/SUOMI_VIIRS_C2_Russia_Asia_24h.csv",
  "en", "[\"wildfire\",\"firms\",\"nasa\",\"hotspot\",\"russia\"]", 3600,
  "Keyless FIRMS near-real-time thermal anomaly detections over Russia and northern Asia with per-pixel coordinates and fire radiative power.");

VCSV(geo_firms_viirs_safrica_24h, "geo-firms-viirs-safrica-24h", "NASA FIRMS VIIRS S-NPP active fire — Southern Africa (24 h)", "NASA FIRMS VIIRS S-NPP 活動火災 — 南部アフリカ(24時間)",
  "disaster", "wildfire",
  "https://firms.modaps.eosdis.nasa.gov/data/active_fire/suomi-npp-viirs-c2/csv/SUOMI_VIIRS_C2_Southern_Africa_24h.csv",
  "en", "[\"wildfire\",\"firms\",\"nasa\",\"hotspot\",\"safrica\"]", 3600,
  "Keyless FIRMS near-real-time thermal anomaly detections over Southern Africa with per-pixel coordinates and fire radiative power.");

VCSV(geo_firms_viirs_samerica_24h, "geo-firms-viirs-samerica-24h", "NASA FIRMS VIIRS S-NPP active fire — South America (24 h)", "NASA FIRMS VIIRS S-NPP 活動火災 — 南米(24時間)",
  "disaster", "wildfire",
  "https://firms.modaps.eosdis.nasa.gov/data/active_fire/suomi-npp-viirs-c2/csv/SUOMI_VIIRS_C2_South_America_24h.csv",
  "en", "[\"wildfire\",\"firms\",\"nasa\",\"hotspot\",\"samerica\"]", 3600,
  "Keyless FIRMS near-real-time thermal anomaly detections over South America with per-pixel coordinates and fire radiative power.");

VCSV(geo_firms_viirs_sasia_24h, "geo-firms-viirs-sasia-24h", "NASA FIRMS VIIRS S-NPP active fire — South Asia (24 h)", "NASA FIRMS VIIRS S-NPP 活動火災 — 南アジア(24時間)",
  "disaster", "wildfire",
  "https://firms.modaps.eosdis.nasa.gov/data/active_fire/suomi-npp-viirs-c2/csv/SUOMI_VIIRS_C2_South_Asia_24h.csv",
  "en", "[\"wildfire\",\"firms\",\"nasa\",\"hotspot\",\"sasia\"]", 3600,
  "Keyless FIRMS near-real-time thermal anomaly detections over South Asia with per-pixel coordinates and fire radiative power.");

VCSV(geo_firms_viirs_seasia_24h, "geo-firms-viirs-seasia-24h", "NASA FIRMS VIIRS S-NPP active fire — Southeast Asia (24 h)", "NASA FIRMS VIIRS S-NPP 活動火災 — 東南アジア(24時間)",
  "disaster", "wildfire",
  "https://firms.modaps.eosdis.nasa.gov/data/active_fire/suomi-npp-viirs-c2/csv/SUOMI_VIIRS_C2_SouthEast_Asia_24h.csv",
  "en", "[\"wildfire\",\"firms\",\"nasa\",\"hotspot\",\"seasia\"]", 3600,
  "Keyless FIRMS near-real-time thermal anomaly detections over Southeast Asia with per-pixel coordinates and fire radiative power.");

VCSV(geo_firms_viirs_usa_24h, "geo-firms-viirs-usa-24h", "NASA FIRMS VIIRS S-NPP active fire — United States (contiguous) and Hawaii (24 h)", "NASA FIRMS VIIRS S-NPP 活動火災 — 米国本土・ハワイ(24時間)",
  "disaster", "wildfire",
  "https://firms.modaps.eosdis.nasa.gov/data/active_fire/suomi-npp-viirs-c2/csv/SUOMI_VIIRS_C2_USA_contiguous_and_Hawaii_24h.csv",
  "en", "[\"wildfire\",\"firms\",\"nasa\",\"hotspot\",\"usa\"]", 3600,
  "Keyless FIRMS near-real-time thermal anomaly detections over United States (contiguous) and Hawaii with per-pixel coordinates and fire radiative power.");

VJSON(geo_fogos_pt_active, "geo-fogos-pt-active", "Fogos.pt — active Portuguese wildfires", "Fogos.pt — ポルトガル 活動中火災",
  "disaster", "wildfire",
  "https://api.fogos.pt/v2/incidents/active",
  "data",
  "en", "[\"portugal\",\"wildfire\",\"incident\"]", 900,
  "Live Portuguese wildfire incidents with resources committed and coordinates.");

VRSS(geo_gdacs_rss_24h, "geo-gdacs-rss-24h", "GDACS — global disaster alerts, 24 hours", "GDACS — 世界災害警報(24時間)",
  "disaster", "humanitarian",
  "https://www.gdacs.org/xml/rss_24h.xml",
  "en", "[\"gdacs\",\"disaster\",\"global\",\"alert\"]", 1800,
  "Global Disaster Alert and Coordination System events from the last day, with georss coordinates.");

VRSS(geo_gdacs_rss_7d, "geo-gdacs-rss-7d", "GDACS — global disaster alerts, 7 days", "GDACS — 世界災害警報(7日)",
  "disaster", "humanitarian",
  "https://www.gdacs.org/xml/rss_7d.xml",
  "en", "[\"gdacs\",\"disaster\",\"global\"]", 3600,
  "One week of GDACS multi-hazard alerts.");

VGEO(geo_gdacs_search_eq, "geo-gdacs-search-eq", "GDACS — filtered event search", "GDACS — 条件付きイベント検索",
  "disaster", "humanitarian",
  "https://www.gdacs.org/gdacsapi/api/events/geteventlist/SEARCH?eventlist=EQ&fromDate={date-40d}&toDate={date}",
  "en", "[\"gdacs\",\"disaster\",\"search\"]", 3600,
  "GDACS SEARCH endpoint with a working event-type and date filter, unlike the MAP endpoint.");

VGEO(geo_geonet_intensity_measured, "geo-geonet-intensity-measured", "GeoNet — measured shaking intensity", "GeoNet — 観測震度",
  "disaster", "seismic",
  "https://api.geonet.org.nz/intensity?type=measured",
  "en", "[\"earthquake\",\"intensity\",\"newzealand\"]", 900,
  "Instrumentally measured MMI per site for the latest NZ event.");

VGEO(geo_geonet_intensity_reported, "geo-geonet-intensity-reported", "GeoNet — reported shaking intensity", "GeoNet — 体感震度報告",
  "disaster", "seismic",
  "https://api.geonet.org.nz/intensity?type=reported",
  "en", "[\"earthquake\",\"intensity\",\"felt\"]", 900,
  "Public felt-intensity reports aggregated by location.");

VJSON(geo_geonet_news, "geo-geonet-news", "GeoNet news and event commentary", "GeoNet ニュース",
  "disaster", "seismic",
  "https://api.geonet.org.nz/news/geonet",
  "feed",
  "en", "[\"newzealand\",\"geonet\",\"news\"]", 3600,
  "GeoNet duty-officer commentary on NZ quakes and volcanoes.");

VGEO(geo_geonet_quake_all, "geo-geonet-quake-all", "GeoNet New Zealand — all earthquakes", "GeoNet ニュージーランド — 全地震",
  "disaster", "seismic",
  "https://api.geonet.org.nz/quake?MMI=0",
  "en", "[\"earthquake\",\"newzealand\",\"geonet\"]", 900,
  "Every GeoNet-located NZ earthquake regardless of felt intensity.");

VJSON(geo_hdx_hapi_locations, "geo-hdx-hapi-locations", "HDX HAPI — location reference", "HDX HAPI — 地域リファレンス",
  "disaster", "humanitarian",
  "https://hapi.humdata.org/api/v1/metadata/location?app_identifier=amFwYW5vc2ludDpqYXBhbm9zaW50QGV4YW1wbGUuY29t&limit=200",
  "data",
  "en", "[\"hdx\",\"hapi\",\"reference\"]", 86400,
  "Standardised country and admin location reference from the HDX API.");

/* geo-hdx-package-search / geo-hdx-recent-datasets: the CKAN package id is
 * already unique — the ORDER was not. With no sort given, Solr returns
 * `score desc` over an empty query, every document scores the same, and the
 * tie-break is arbitrary between requests, so an offset walk re-serves rows and
 * skips others. Live-verified 2026-09-07 against the live catalogue: pages
 * start=1000 and start=1100 share 36 of 100 package ids unsorted and 0 with
 * `sort=name asc` (`name` is CKAN's unique dataset slug, so it is a total
 * order). start=0 is stated explicitly so the walk advances on this source's
 * own declared parameters. Every duplicate served was also a dataset the walk
 * never saw, which is why this is a discard and not just a collision. */
VJSON(geo_hdx_package_search, "geo-hdx-package-search", "HDX — dataset search", "HDX — データセット検索",
  "disaster", "humanitarian",
  "https://data.humdata.org/api/3/action/package_search?rows=100&start=0&sort=name%20asc",
  "result.results",
  "en", "[\"hdx\",\"ocha\",\"datasets\"]", 86400,
  "Humanitarian Data Exchange CKAN dataset search.");

VJSON(geo_hdx_recent_datasets, "geo-hdx-recent-datasets", "HDX — datasets updated this week", "HDX — 今週更新データセット",
  "disaster", "humanitarian",
  "https://data.humdata.org/api/3/action/package_search?q=metadata_modified:%5BNOW-7DAYS%20TO%20NOW%5D&rows=100&start=0&sort=name%20asc",
  "result.results",
  "en", "[\"hdx\",\"ocha\",\"datasets\",\"recent\"]", 21600,
  "HDX datasets modified in the last seven days, a good crisis-activity proxy.");

VJSON(geo_hko_earthquake, "geo-hko-earthquake", "Hong Kong Observatory — quick earthquake messages", "香港天文台 — 地震速報",
  "disaster", "seismic",
  "https://data.weather.gov.hk/weatherAPI/opendata/earthquake.php?dataType=qem&lang=en",
  ".",
  "en", "[\"hongkong\",\"earthquake\"]", 1800,
  "HKO quick earthquake messages for regional events.");

VJSON(geo_hkobservatory_warnings, "geo-hkobservatory-warnings", "Hong Kong Observatory — warning summary", "香港天文台 — 警報概況",
  "disaster", "weather",
  "https://data.weather.gov.hk/weatherAPI/opendata/weather.php?dataType=warnsum&lang=en",
  ".",
  "en", "[\"hongkong\",\"warning\",\"typhoon\"]", 900,
  "Current Hong Kong warning signals including tropical cyclone signals.");

/* geo-hubeau-hydro-obs: an observation record carries no id at all, so rows
 * fell back to a hash of (title, link, date) and collapsed. Its real identity
 * is the measurement point, the quantity measured and the observation instant.
 * Live-verified 2026-09-07 on a 200-record page: 200 byte-distinct records,
 * but only 147 distinct on code_station|grandeur_hydro|date_obs because
 * SITE-level rows carry code_station = null and are identified by code_site
 * instead; adding code_site makes it 200 of 200. */
static int run_geo_hubeau_hydro_obs(const source_ctx *c, intel_sink *s) {
  d2_composite_opts o = { "data", "flood", "en",
    "[\"france\",\"hydrology\",\"realtime\"]",
    { "code_site", "code_station", "grandeur_hydro", "date_obs", NULL, NULL } };
  int n = pw_walk(c, s, "geo-hubeau-hydro-obs",
                  "https://hubeau.eaufrance.fr/api/v2/hydrometrie/observations_tr?size=200",
                  pw_fetch_json, d2_emit_page_composite, &o);
  if (n < 0) {
    fprintf(stderr, "[geo-hubeau-hydro-obs] fetch failed\n");
    return -1;
  }
  return 0;
}
static const source_def geo_hubeau_hydro_obs = {
  .id = "geo-hubeau-hydro-obs", .collector = "disaster",
  .name = "Hub'Eau France — real-time river observations",
  .name_ja = "Hub'Eau フランス — 河川リアルタイム観測",
  .update_interval_sec = 1800, .run = run_geo_hubeau_hydro_obs,
  .category = "flood", .type = "api",
  .url = "https://hubeau.eaufrance.fr/api/v2/hydrometrie/observations_tr?size=200",
  .description = "French real-time river stage and discharge observations.",
  .layer = NULL, .free_tier = 1 };
REGISTER_SOURCE(geo_hubeau_hydro_obs);

VJSON(geo_idmc_idus, "geo-idmc-idus", "IDMC IDU — internal displacement events", "IDMC IDU — 国内避難イベント",
  "disaster", "humanitarian",
  "https://helix-tools-api.idmcdb.org/external-api/idus/last-180-days/?client_id=IDMCWSHSOLO009",
  "",
  "en", "[\"displacement\",\"idmc\",\"idp\",\"global\"]", 21600,
  "Global internal displacement events with cause, figures and event coordinates.");

VJSON(geo_ifrc_go_appeals, "geo-ifrc-go-appeals", "IFRC GO — emergency appeals", "IFRC GO — 緊急アピール",
  "disaster", "humanitarian",
  "https://goadmin.ifrc.org/api/v2/appeal/?limit=100&format=json",
  "results",
  "en", "[\"ifrc\",\"redcross\",\"appeal\"]", 21600,
  "Red Cross emergency appeals with funding status by country.");

VJSON(geo_ifrc_go_emergencies, "geo-ifrc-go-emergencies", "IFRC GO — emergencies by start date", "IFRC GO — 発生日順の緊急事態",
  "disaster", "humanitarian",
  "https://goadmin.ifrc.org/api/v2/event/?limit=100&format=json&ordering=-disaster_start_date",
  "results",
  "en", "[\"ifrc\",\"redcross\",\"emergency\"]", 21600,
  "IFRC emergencies ordered by disaster start date, newest first.");

VJSON(geo_ifrc_go_events, "geo-ifrc-go-events", "IFRC GO — emergency events", "IFRC GO — 緊急事態",
  "disaster", "humanitarian",
  "https://goadmin.ifrc.org/api/v2/event/?limit=100&format=json",
  "results",
  "en", "[\"ifrc\",\"redcross\",\"emergency\"]", 21600,
  "IFRC-tracked emergencies with disaster type and affected countries.");

VJSON(geo_ifrc_go_situation, "geo-ifrc-go-situation", "IFRC GO — situation reports", "IFRC GO — 状況報告",
  "disaster", "humanitarian",
  "https://goadmin.ifrc.org/api/v2/situation_report/?limit=50&format=json",
  "results",
  "en", "[\"ifrc\",\"redcross\",\"sitrep\"]", 21600,
  "Situation report documents attached to IFRC emergencies.");

VJSON(geo_imgw_warnings_hydro, "geo-imgw-warnings-hydro", "IMGW Poland — hydrological warnings", "ポーランドIMGW — 水文警報",
  "disaster", "flood",
  "https://danepubliczne.imgw.pl/api/data/warningshydro",
  "",
  "en", "[\"poland\",\"imgw\",\"warning\"]", 900,
  "Polish flood warnings by catchment/administrative area.");

VJSON(geo_imgw_warnings_meteo, "geo-imgw-warnings-meteo", "IMGW Poland — meteorological warnings", "ポーランドIMGW — 気象警報",
  "disaster", "weather",
  "https://danepubliczne.imgw.pl/api/data/warningsmeteo",
  "",
  "en", "[\"poland\",\"imgw\",\"warning\"]", 900,
  "Polish severe weather warnings by administrative area.");

VGEO(geo_ingv_events, "geo-ingv-events", "INGV Italy — recent earthquakes", "INGV イタリア — 最近の地震",
  "disaster", "seismic",
  "https://webservices.ingv.it/fdsnws/event/1/query?format=geojson&limit=200&orderby=time",
  "en", "[\"earthquake\",\"italy\",\"ingv\"]", 900,
  "Italian national seismic network event solutions.");

VGEO(geo_ingv_events_30d, "geo-ingv-events-30d", "INGV Italy — M2+ last 30 days", "INGV イタリア — M2以上・過去30日",
  "disaster", "seismic",
  "https://webservices.ingv.it/fdsnws/event/1/query?format=geojson&starttime={date-30d}&endtime={date+1d}&minmag=2&limit=500",
  "en", "[\"earthquake\",\"italy\",\"ingv\"]", 3600,
  "Thirty days of Italian seismicity including swarm sequences.");

VJSON(geo_ipma_fire_risk, "geo-ipma-fire-risk", "IPMA Portugal — daily fire risk", "ポルトガルIPMA — 日別火災危険度",
  "disaster", "wildfire",
  "https://api.ipma.pt/open-data/forecast/meteorology/rcm/rcm-d0.json",
  ".",
  "en", "[\"portugal\",\"fire\",\"risk\"]", 21600,
  "Municipality-level rural fire danger rating; geometry is the municipality code.");

VJSON(geo_ipma_seismic_azores, "geo-ipma-seismic-azores", "IPMA Portugal — Azores seismicity", "ポルトガルIPMA — アゾレス諸島の地震",
  "disaster", "seismic",
  "https://api.ipma.pt/open-data/observation/seismic/7.json",
  "data",
  "en", "[\"portugal\",\"azores\",\"earthquake\"]", 1800,
  "Azores archipelago seismicity, a very active volcanic-tectonic zone.");

VJSON(geo_ipma_seismic_mainland, "geo-ipma-seismic-mainland", "IPMA Portugal — mainland seismicity", "ポルトガルIPMA — 本土の地震",
  "disaster", "seismic",
  "https://api.ipma.pt/open-data/observation/seismic/3.json",
  "data",
  "en", "[\"portugal\",\"earthquake\",\"ipma\"]", 1800,
  "Earthquakes located by IPMA in the mainland Portugal region.");

VJSON(geo_ipma_warnings, "geo-ipma-warnings", "IPMA Portugal — weather warnings", "ポルトガルIPMA — 気象警報",
  "disaster", "weather",
  "https://api.ipma.pt/open-data/forecast/warnings/warnings_www.json",
  "",
  "en", "[\"portugal\",\"ipma\",\"warning\"]", 900,
  "Portuguese warnings by district; areas are administrative districts.");

VGEO(geo_italy_ingv_last100, "geo-italy-ingv-last100", "INGV Italy — August 2026 catalogue window", "INGV イタリア — 2026年8月カタログ",
  "disaster", "seismic",
  "https://webservices.ingv.it/fdsnws/event/1/query?starttime={date-30d}&format=geojson&limit=200",
  "en", "[\"earthquake\",\"italy\",\"ingv\"]", 3600,
  "INGV FDSN window query over the current month.");

VJSON(geo_jma_nowcast_targettimes, "geo-jma-nowcast-targettimes", "JMA nowcast tile timestamps", "気象庁 ナウキャスト タイル時刻",
  "disaster", "weather",
  "https://www.jma.go.jp/bosai/jmatile/data/nowc/targetTimes_N1.json",
  "",
  "ja", "[\"japan\",\"jma\",\"radar\",\"nowcast\"]", 900,
  "Valid times for JMA high-resolution precipitation nowcast tiles.");

VJSON(geo_jma_rain_targettimes, "geo-jma-rain-targettimes", "JMA rainfall analysis tile timestamps", "気象庁 解析雨量 タイル時刻",
  "disaster", "weather",
  "https://www.jma.go.jp/bosai/jmatile/data/rasrf/targetTimes.json",
  "",
  "ja", "[\"japan\",\"jma\",\"radar\",\"rainfall\"]", 900,
  "Valid times for JMA radar/raingauge analysed rainfall tiles.");

VJSON(geo_jma_warning_list, "geo-jma-warning-list", "JMA warning map data", "気象庁 警報・注意報マップデータ",
  "disaster", "weather",
  "https://www.jma.go.jp/bosai/warning/data/warning/map.json",
  "",
  "ja", "[\"japan\",\"jma\",\"warning\"]", 900,
  "Per-prefecture JMA warning state; geometry is the JMA area code, not a point.");

VRSS(geo_jma_xml_eqvol_l, "geo-jma-xml-eqvol-l", "JMA XML — earthquake and volcano (long-term)", "気象庁防災情報XML — 地震火山(長期)",
  "disaster", "seismic",
  "https://www.data.jma.go.jp/developer/xml/feed/eqvol_l.xml",
  "ja", "[\"japan\",\"jma\",\"earthquake\",\"volcano\"]", 900,
  "JMA's authoritative machine-readable feed for Japanese quake and volcano bulletins.");

VRSS(geo_jma_xml_extra_l, "geo-jma-xml-extra-l", "JMA XML — extra bulletins (long-term)", "気象庁防災情報XML — 随時(長期)",
  "disaster", "weather",
  "https://www.data.jma.go.jp/developer/xml/feed/extra_l.xml",
  "ja", "[\"japan\",\"jma\",\"warning\"]", 900,
  "JMA irregular-issue bulletins: warnings, advisories, special reports.");

VRSS(geo_jma_xml_other, "geo-jma-xml-other", "JMA XML — other bulletins", "気象庁防災情報XML — その他",
  "disaster", "weather",
  "https://www.data.jma.go.jp/developer/xml/feed/other.xml",
  "ja", "[\"japan\",\"jma\"]", 1800,
  "JMA miscellaneous bulletin feed.");

VRSS(geo_jma_xml_regular, "geo-jma-xml-regular", "JMA XML — regular bulletins", "気象庁防災情報XML — 定時",
  "disaster", "weather",
  "https://www.data.jma.go.jp/developer/xml/feed/regular.xml",
  "ja", "[\"japan\",\"jma\",\"forecast\"]", 900,
  "JMA scheduled bulletin feed (forecasts, observations).");

/* NOT A COLLISION DEFECT, AND IT WAS VALIDATED RATHER THAN ARGUED. The registry
   sweep reads this row COLLISION, and it is a SINGLE-REQUEST row: the in-page
   collision guard content-hashes records that collide within one response, so
   whatever survives it inside ONE response is byte-identical and collapsing it
   is real dedupe. That argument holds by construction for every single-request
   row, so it was checked against the data here instead of taken on trust —
   INFORM serves 46,461 rows carrying exactly 46,079 DISTINCT WHOLE RECORDS,
   which is precisely what the engine stored. Do not re-key. */
VJSON(geo_jrc_inform_scores, "geo-jrc-inform-scores", "JRC INFORM — country risk index scores", "JRC INFORM — 国別リスク指数",
  "disaster", "humanitarian",
  "https://drmkc.jrc.ec.europa.eu/inform-index/API/InformAPI/countries/Scores/?WorkflowId=468",
  "",
  "en", "[\"inform\",\"risk\",\"jrc\",\"index\"]", 86400,
  "INFORM composite risk, hazard and vulnerability scores per country.");

VRSS(geo_jtwc_rss, "geo-jtwc-rss", "JTWC — tropical cyclone warnings", "JTWC — 熱帯低気圧警報",
  "disaster", "weather",
  "https://www.metoc.navy.mil/jtwc/rss/jtwc.rss?tropics",
  "en", "[\"typhoon\",\"jtwc\",\"pacific\"]", 1800,
  "Joint Typhoon Warning Center product feed for the Pacific and Indian Oceans.");

/* ArcGIS rows in this file: `orderByFields=<the layer's own objectIdField>
 * ASC` (2026-11-07). These walk on `resultOffset` (geojson_emit_paged's
 * mechanism 1, on the server's own exceededTransferLimit) with no order
 * clause, and ArcGIS promises no stable order without one. The field was READ
 * per layer from `<layer>?f=json` (objectIdField, else the esriFieldTypeOID
 * field — spellings here include OBJECTID, objectid, FID, OBJECTID_1, ObjectId,
 * oid, RowID), every layer declares supportsOrderBy, and the sorted query was
 * asked once (resultRecordCount=3 at offsets 0 and 3): HTTP 200, no error
 * body, pages disjoint. This is STABILISING, not a recovery — no record was
 * measured lost without it. */
VGEO(geo_la_active_hurricanes, "geo-la-active-hurricanes", "Active hurricanes and cyclones (Esri Living Atlas)", "活動中のハリケーン・低気圧",
  "disaster", "weather",
  "https://services9.arcgis.com/RHVPKKiFTONKtxq3/arcgis/rest/services/Active_Hurricanes_v1/FeatureServer/0/query?where=1%3D1&outFields=*&f=geojson&resultRecordCount=500&orderByFields=OBJECTID%20ASC",
  "en", "[\"hurricane\",\"cyclone\",\"global\"]", 1800,
  "Current global tropical cyclone positions from NHC/JTWC feeds.");
