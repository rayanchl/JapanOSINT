/* tests/unit/test_c2_links.c — collectors/sources/world_c2_links.c, the
 * OBSERVED malware links (URLhaus payload host -> ThreatFox C2).
 *
 * Offline: the parsers on abuse.ch's documented answers, then one link row
 * emitted through a capturing sink against a database whose ipgeo_cache
 * holds (a) both ends -> a LineString [host, C2], (b) only the C2 -> no
 * geometry and a geo_status saying which end is missing, (c) a domain host
 * -> never drawn. Every row carries both evidence record ids, the sample hash,
 * the family and first/last seen. The run without ABUSECH_AUTH_KEY files the
 * needs-credential notice and makes no request. */
#include "../../collectors/sources/world_c2_links.c"
#include <assert.h>
#include <math.h>

static int g_fail = 0;
static void ok(int c, const char *w) {
  printf("%s  %s\n", c ? "  ok  " : "FAIL  ", w);
  if (!c) g_fail++;
}

typedef struct { int n; char rt[8][64]; char geom[8][256]; char props[8][4096]; double lat[8]; int has_geo[8]; } cap_t;
static cap_t CAP;
static int cap_emit(intel_sink *s, const intel_item *it) {
  (void)s;
  if (CAP.n >= 8) return 0;
  int i = CAP.n++;
  snprintf(CAP.rt[i], sizeof CAP.rt[i], "%s", it->record_type ? it->record_type : "");
  snprintf(CAP.geom[i], sizeof CAP.geom[i], "%s", it->geometry_geojson ? it->geometry_geojson : "");
  snprintf(CAP.props[i], sizeof CAP.props[i], "%s", it->properties_json ? it->properties_json : "");
  CAP.lat[i] = it->lat; CAP.has_geo[i] = it->has_geo;
  return 1;
}

/* ThreatFox "Query an IOC by ID" and URLhaus "Query payload information",
 * as documented (https://threatfox.abuse.ch/api/, https://urlhaus-api.abuse.ch/). */
static const char *TF_DOC =
  "{\"query_status\":\"ok\",\"data\":{\"id\":\"41\",\"ioc\":\"203.0.113.9:443\","
  "\"threat_type\":\"botnet_cc\",\"ioc_type\":\"ip:port\",\"malware\":\"win.dridex\","
  "\"malware_printable\":\"Dridex\",\"confidence_level\":50,"
  "\"first_seen\":\"2020-12-08 13:36:27 UTC\",\"last_seen\":null,"
  "\"reference\":\"https://example.org/report\",\"reporter\":\"abuse_ch\","
  "\"malware_samples\":[{\"time_stamp\":\"2021-03-23 08:18:06 UTC\","
  "\"md5_hash\":\"5b7e82e051ade4b14d163eea2a17bf8b\","
  "\"sha256_hash\":\"b325c92fa540edeb89b95dbfd4400c1cb33599c66859a87aead820e568a2ebe7\","
  "\"malware_bazaar\":\"https://bazaar.abuse.ch/sample/b325/\"}]}}";
static const char *UH_DOC =
  "{\"query_status\":\"ok\",\"sha256_hash\":\"b325c92fa540edeb89b95dbfd4400c1cb33599c66859a87aead820e568a2ebe7\","
  "\"file_type\":\"exe\",\"signature\":\"Heodo\",\"firstseen\":\"2019-01-19 13:59:06\","
  "\"url_count\":\"2\",\"urls\":["
  "{\"url_id\":\"105243\",\"url\":\"http://198.51.100.7/bn/x.doc\",\"url_status\":\"offline\","
  "\"urlhaus_reference\":\"https://urlhaus.abuse.ch/url/105243/\",\"filename\":\"PAY.doc\","
  "\"firstseen\":\"2019-01-19\",\"lastseen\":\"2019-02-01\"},"
  "{\"url_id\":\"105214\",\"url\":\"http://demo.example.com/En/Q/\",\"url_status\":\"offline\","
  "\"urlhaus_reference\":\"https://urlhaus.abuse.ch/url/105214/\",\"filename\":null,"
  "\"firstseen\":\"2019-01-19\",\"lastseen\":null}]}";

static void cache(db_handle *db, const char *ip, double lat, double lon) {
  char sql[512];
  snprintf(sql, sizeof sql,
    "INSERT OR REPLACE INTO ipgeo_cache(ip,status,lat,lon,country_code,city,provider,fetched_at)"
    " VALUES('%s','success',%f,%f,'XX','Somewhere','ip-api.com','2026-12-09T00:00:00Z')", ip, lat, lon);
  assert(sqlite3_exec(db->h, sql, NULL, NULL, NULL) == SQLITE_OK);
}

int main(void) {
  setvbuf(stdout, NULL, _IONBF, 0);
  char h[256], ip[64], port[16];

  printf("-- parsers\n");
  ok(lnk_is_ipv4("1.2.3.4") && !lnk_is_ipv4("1.2.3") && !lnk_is_ipv4("256.1.1.1") &&
     !lnk_is_ipv4("a.b.c.d") && !lnk_is_ipv4(""), "IPv4 literal only");
  ok(lnk_url_host("http://198.51.100.7/bn/x.doc", h, sizeof h) && !strcmp(h, "198.51.100.7"), "host of an IP URL");
  ok(lnk_url_host("https://u:p@Demo.Example.com:8443/a", h, sizeof h) && !strcmp(h, "demo.example.com"),
     "userinfo/port stripped, lower-cased");
  ok(lnk_split_ipport("203.0.113.9:443", ip, sizeof ip, port, sizeof port) &&
     !strcmp(ip, "203.0.113.9") && !strcmp(port, "443"), "ip:port split");
  ok(!lnk_split_ipport("evil.example:443", ip, sizeof ip, port, sizeof port), "a domain C2 is not an address");
  ok(!strcmp(lnk_min("2020-12-08 13:36:27 UTC", "2019-01-19"), "2019-01-19") &&
     !strcmp(lnk_max("2020-12-08 13:36:27 UTC", "2019-02-01"), "2020-12-08 13:36:27 UTC") &&
     lnk_min(NULL, "") == NULL, "first/last seen by string order");
  cJSON *tf = cJSON_Parse(TF_DOC);
  const cJSON *io = lnk_tf_ioc_obj(tf);
  ok(io && !strcmp(jo_sv(io, "id"), "41"), "ThreatFox data object found");
  cJSON *bare = cJSON_Parse("{\"id\":\"41\",\"ioc\":\"x\",\"malware_samples\":[]}");
  ok(lnk_tf_ioc_obj(bare) == bare, "the bare documented shape is accepted too");
  cJSON *none = cJSON_Parse("{\"query_status\":\"no_result\",\"data\":\"Your search did not yield any results\"}");
  ok(lnk_tf_ioc_obj(none) == NULL, "no_result is not an IOC");
  cJSON_Delete(bare); cJSON_Delete(none);

  printf("-- one link row through the sink\n");
  db_handle db;
  assert(db_open(&db, NULL, NULL) == 0);
  assert(sqlite3_exec(db.h, "DELETE FROM ipgeo_cache", NULL, NULL, NULL) == SQLITE_OK);
  source_ctx ctx = {0};
  ctx.source_id = LNK_ID;
  ctx.db = &db;
  intel_sink sink = { .ctx = NULL, .emit = cap_emit };
  cJSON *uh = cJSON_Parse(UH_DOC);
  const cJSON *urls = cJSON_GetObjectItem(uh, "urls");
  const cJSON *ms0 = cJSON_GetArrayItem(cJSON_GetObjectItem(io, "malware_samples"), 0);
  lnk_t L = {0};
  L.ioc_id = "41"; L.c2_ip = "203.0.113.9"; L.c2_port = "443"; L.ioc = "203.0.113.9:443";
  L.family = "Dridex"; L.malware = "win.dridex";
  L.tf_first = "2020-12-08 13:36:27 UTC"; L.tf_last = NULL;
  L.sha256 = jo_sv(ms0, "sha256_hash"); L.sample_ts = jo_sv(ms0, "time_stamp");
  L.payload = uh;
  int drawn = 0;

  /* (b) only the C2 located */
  cache(&db, "203.0.113.9", 50.1, 8.6);
  memset(&CAP, 0, sizeof CAP);
  L.url = cJSON_GetArrayItem(urls, 0);
  ok(lnk_emit(&ctx, &sink, &L, &drawn) == 1 && CAP.n == 1, "one row per (IOC, sample, URL)");
  ok(!strcmp(CAP.rt[0], "malware-observed-link") && !CAP.has_geo[0] && CAP.geom[0][0] == 0,
     "an unlocated end: no geometry, never a half line");
  ok(strstr(CAP.props[0], "distribution host not located") != NULL, "geo_status names the missing end");
  ok(strstr(CAP.props[0], "\"from_ip\":\"198.51.100.7\"") && strstr(CAP.props[0], "\"to_ip\":\"203.0.113.9\""),
     "both addresses flat for the c2-ipgeo pod");

  /* (a) both ends located */
  cache(&db, "198.51.100.7", 40.7, -74.0);
  memset(&CAP, 0, sizeof CAP);
  ok(lnk_emit(&ctx, &sink, &L, &drawn) == 1 && drawn == 1, "drawn when both ends are placed");
  ok(!strcmp(CAP.geom[0], "{\"type\":\"LineString\",\"coordinates\":[[-74.000000,40.700000],[8.600000,50.100000]]}"),
     "LineString from the served-payload host to the C2");
  ok(fabs(CAP.lat[0] - 50.1) < 1e-9, "lat/lon of the row are the C2 end");
  cJSON *p = cJSON_Parse(CAP.props[0]);
  const cJSON *ev = cJSON_GetObjectItem(p, "evidence");
  ok(cJSON_GetArraySize(ev) == 2 &&
     !strcmp(jo_sv(cJSON_GetArrayItem(ev, 0), "source"), "ThreatFox") &&
     !strcmp(jo_sv(cJSON_GetArrayItem(ev, 0), "record"), "41") &&
     !strcmp(jo_sv(cJSON_GetArrayItem(ev, 1), "source"), "URLhaus") &&
     !strcmp(jo_sv(cJSON_GetArrayItem(ev, 1), "record"), "105243"),
     "both evidence record ids carried");
  ok(!strcmp(jo_sv(p, "first_seen"), "2019-01-19") && !strcmp(jo_sv(p, "last_seen"), "2020-12-08 13:36:27 UTC") &&
     !strcmp(jo_sv(p, "family"), "Dridex") && jo_sv(p, "sha256") && strlen(jo_sv(p, "sha256")) == 64,
     "first/last seen, family and sample hash");
  ok(cJSON_GetObjectItem(cJSON_GetObjectItem(p, "sample"), "urls") == NULL,
     "the payload's URL list is not repeated on every row");
  ok(cJSON_GetObjectItem(p, "ip_geo_from") && cJSON_GetObjectItem(p, "ip_geo_to"),
     "ip_geo blocks state the basis at both ends");
  cJSON_Delete(p);

  /* (c) a domain host */
  memset(&CAP, 0, sizeof CAP);
  L.url = cJSON_GetArrayItem(urls, 1);
  ok(lnk_emit(&ctx, &sink, &L, &drawn) == 1 && !CAP.has_geo[0] &&
     strstr(CAP.props[0], "domain name") && !strstr(CAP.props[0], "\"from_ip\""),
     "a domain host is stored, never located, never drawn");
  cJSON_Delete(uh);
  cJSON_Delete(tf);

  printf("-- gated run\n");
  unsetenv("ABUSECH_AUTH_KEY");
  unsetenv("ABUSE_CH_AUTH_KEY");
  memset(&CAP, 0, sizeof CAP);
  ok(run(&ctx, &sink) == 0 && CAP.n == 1 && !strcmp(CAP.rt[0], "collector-status-notice") &&
     strstr(CAP.props[0], "ABUSECH_AUTH_KEY"), "no key: one needs-credential notice, no request");

  db_close(&db);
  printf("%s\n", g_fail ? "FAILED" : "all passed");
  return g_fail ? 1 : 0;
}
