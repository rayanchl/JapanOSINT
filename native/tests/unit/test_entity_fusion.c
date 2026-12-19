/* tests/unit/test_entity_fusion.c — core/entity_fusion.c (the rules in
 * core/fusion_keys.def) and the fused layer view in core/dataapi.c.
 *
 *   - id match: an ICAO hex reported by flight-adsb and its unified-flights
 *     re-emit is ONE aircraft, drawn at the freshest fix, both members kept;
 *   - url match: two camera sources with the same still (a cache-buster
 *     apart) are one camera; proximity+name: two port registers' records of
 *     one named port 300 m apart are one port;
 *   - no false merge: the same name 5 km apart, two rows of ONE source that
 *     share a still, a chain through a third source, an airport ICAO code
 *     beside an aircraft hex, a same-source neighbour, an invalid IMO;
 *   - member preservation: every member's properties come back whole, and a
 *     disagreement is listed side by side in `conflicts`;
 *   - the served layer: /api/layers/unified-flights/geojson paging counts
 *     entities, ?fuse=0 serves the stored rows, the cameras layer serves the
 *     camera keyspace and a bridged hpengine camera table. */
#include "../../core/entity_fusion.c"
#include "../../core/dataapi.h"
#include "../../core/db.h"
#include "../../third_party/sqlite3.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail = 0;
static void ok(int c, const char *w) {
  printf("%s  %s\n", c ? "  ok  " : "FAIL  ", w);
  if (!c) g_fail++;
}

/* A served-shape Feature: properties carry uid/source_id/fetched_at like
 * dataapi.c row_to_feature. */
static cJSON *feat(const char *uid, const char *src, double lat, double lon,
                   const char *fetched, const char *props_json) {
  cJSON *f = cJSON_CreateObject();
  cJSON_AddStringToObject(f, "type", "Feature");
  cJSON *g = cJSON_AddObjectToObject(f, "geometry");
  cJSON_AddStringToObject(g, "type", "Point");
  cJSON *c = cJSON_AddArrayToObject(g, "coordinates");
  cJSON_AddItemToArray(c, cJSON_CreateNumber(lon));
  cJSON_AddItemToArray(c, cJSON_CreateNumber(lat));
  cJSON *p = cJSON_Parse(props_json);
  assert(p);
  cJSON_AddStringToObject(p, "uid", uid);
  cJSON_AddStringToObject(p, "source_id", src);
  cJSON_AddStringToObject(p, "fetched_at", fetched);
  cJSON_AddItemToObject(f, "properties", p);
  return f;
}

/* Group a set of Features the way dataapi.c does (src numbering by id). */
static int group_feats(const fusion_rule *r, cJSON **f, int n, int *gof,
                       unsigned char *bof) {
  fusion_row *rows = calloc((size_t)n, sizeof *rows);
  const char *srcs[16]; int ns = 0;
  for (int i = 0; i < n; i++) {
    cJSON *p = cJSON_GetObjectItem(f[i], "properties");
    const char *sid = cJSON_GetObjectItem(p, "source_id")->valuestring;
    int src = -1;
    for (int k = 0; k < ns; k++) if (!strcmp(srcs[k], sid)) src = k;
    if (src < 0) { srcs[ns] = sid; src = ns++; }
    cJSON *co = cJSON_GetObjectItem(cJSON_GetObjectItem(f[i], "geometry"), "coordinates");
    char *pj = cJSON_PrintUnformatted(p);
    cJSON *t = cJSON_GetObjectItem(p, "title");
    fusion_row_fill(&rows[i], r, src, sid, p, pj,
                    cJSON_IsString(t) ? t->valuestring : NULL, NULL,
                    cJSON_GetObjectItem(p, "fetched_at")->valuestring,
                    cJSON_GetArrayItem(co, 1)->valuedouble,
                    cJSON_GetArrayItem(co, 0)->valuedouble, 1);
    free(pj);
  }
  int g = fusion_group(r, rows, n, gof, bof);
  for (int i = 0; i < n; i++) fusion_row_clear(&rows[i]);
  free(rows);
  return g;
}

static void free_all(cJSON **f, int n) { for (int i = 0; i < n; i++) cJSON_Delete(f[i]); }

static db_handle db;
static void ins(const char *uid, const char *src, const char *rt, double lat,
                double lon, const char *fetched, const char *props) {
  sqlite3_stmt *s;
  assert(sqlite3_prepare_v2(db.h,
    "INSERT INTO intel_items(uid, source_id, record_type, lat, lon, fetched_at,"
    " properties) VALUES (?1,?2,?3,?4,?5,?6,?7)", -1, &s, NULL) == SQLITE_OK);
  sqlite3_bind_text(s, 1, uid, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(s, 2, src, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(s, 3, rt, -1, SQLITE_TRANSIENT);
  sqlite3_bind_double(s, 4, lat);
  sqlite3_bind_double(s, 5, lon);
  sqlite3_bind_text(s, 6, fetched, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(s, 7, props, -1, SQLITE_TRANSIENT);
  assert(sqlite3_step(s) == SQLITE_DONE);
  sqlite3_finalize(s);
}
static cJSON *served(const char *layer, int lim, int off, int fuse) {
  char *js = dataapi_layer_fc_ex(&db, layer, NULL, lim, off, fuse);
  assert(js);
  cJSON *j = cJSON_Parse(js);
  free(js);
  assert(j);
  return j;
}
static double metan(cJSON *fc, const char *k) {
  cJSON *v = cJSON_GetObjectItem(cJSON_GetObjectItem(fc, "_meta"), k);
  return cJSON_IsNumber(v) ? v->valuedouble : -1;
}

int main(void) {
  setvbuf(stdout, NULL, _IONBF, 0);

  printf("-- the table\n");
  ok(fusion_rule_for_layer("unified-flights") &&
     !strcmp(fusion_rule_for_layer("unified-flights")->data_type, "aircraft-position"),
     "unified-flights resolves to the aircraft-position rule through layers.def");
  ok(fusion_rule_for_layer("cameras") != NULL, "the cameras layer is an entity layer");
  ok(fusion_rule_for_layer("earthquakes") == NULL && fusion_rule_for_layer("gdelt") == NULL &&
     fusion_rule_for_layer("news-geotagged") == NULL,
     "event layers have no rule: served exactly as stored");
  for (int i = 0; i < fusion_rule_count(); i++) {
    const fusion_rule *r = fusion_rule_at(i);
    const char *p = r->id_classes; idclass c; int bad = 0, nc = 0;
    while (next_class(&p, &c)) {
      char probe[8] = "x";
      nc++;
      if (strcmp(c.pat, "any") && !pattern_norm(c.pat, probe, sizeof probe) &&
          !strstr("hex6 mmsi imo digits icao4 iata3 locode qid nsid reg ip", c.pat))
        bad = 1;
    }
    if (bad || (!nc && !r->url_keys[0] && r->prox_m <= 0)) {
      printf("        rule %s\n", r->data_type);
      ok(0, "every rule's patterns are known and it declares at least one key");
    }
    if (strcmp(r->motion, "moving") && strcmp(r->motion, "static"))
      ok(0, "motion is moving|static");
    if (!strcmp(r->motion, "moving") && r->prox_m > 0)
      ok(0, "a moving entity never matches on proximity");
  }

  printf("-- normalisers\n");
  {
    char *a = fusion_norm_url("HTTPS://Cams.Example.org/img/C1.jpg?t=1765300000&id=7");
    char *b = fusion_norm_url("http://cams.example.org/img/C1.jpg?id=7&_=99");
    ok(a && b && !strcmp(a, b), "a cache-buster and the scheme do not make two URLs");
    char *c = fusion_norm_url("https://cams.example.org/img/C1.jpg?id=8");
    ok(c && strcmp(a, c), "a different camera id in the query is a different URL");
    char *d = fusion_norm_url("javascript:alert(1)");
    ok(!d, "only http(s) is a URL key");
    free(a); free(b); free(c); free(d);
    char *n1 = fusion_norm_name("Port of Wakkanai"), *n2 = fusion_norm_name("port-of  WAKKANAI!");
    ok(n1 && n2 && !strcmp(n1, n2), "names compare without case, space or punctuation");
    char *n3 = fusion_norm_name("稚内港");
    ok(n3 && strlen(n3) == 9, "non-ASCII names are kept byte for byte");
    char *n4 = fusion_norm_name("A1");
    ok(!n4, "a name under three bytes is no name");
    free(n1); free(n2); free(n3);
    char v[32];
    strcpy(v, "9074729"); ok(pattern_norm("imo", v, sizeof v), "IMO 9074729 passes its check digit");
    strcpy(v, "9074728"); ok(!pattern_norm("imo", v, sizeof v), "a mistyped IMO fails its check digit");
    strcpy(v, "~a1b2c3"); ok(!pattern_norm("hex6", v, sizeof v), "a non-ICAO (~) address is no aircraft identity");
    strcpy(v, "RJTT");    ok(!pattern_norm("hex6", v, sizeof v), "an airport code is not an ICAO hex");
    strcpy(v, "123");     ok(!pattern_norm("nsid", v, sizeof v), "a bare number is not a namespaced id");
  }

  const fusion_rule *air = fusion_rule_for_data_type("aircraft-position");
  const fusion_rule *cam = fusion_rule_for_data_type("camera-feed");
  const fusion_rule *port = fusion_rule_for_data_type("port-facility");
  const fusion_rule *ship = fusion_rule_for_data_type("vessel-position");
  assert(air && cam && port && ship);

  printf("-- id match + member preservation (aircraft)\n");
  {
    cJSON *f[3] = {
      feat("flight-adsb|ADSB_LIVE_8744f6", "flight-adsb", 42.70, 141.69,
           "2026-12-08T06:25:23Z",
           "{\"icao24\":\"8744f6\",\"callsign\":\"ANA65\",\"altitude_ft\":200,\"last_contact\":1796711102}"),
      feat("unified-flights|ADSB_LIVE_8744f6", "unified-flights", 42.75, 141.70,
           "2026-12-08T06:26:33Z",
           "{\"icao24\":\"8744F6\",\"callsign\":\"ANA65\",\"altitude_ft\":300,\"last_contact\":1796711162,\"link\":\"https://globe.adsbexchange.com/?icao=8744f6\"}"),
      feat("world-aircraft|abc123", "world-aircraft", 35.0, 139.0,
           "2026-12-08T06:26:00Z", "{\"hex\":\"abc123\",\"callsign\":\"JAL1\"}"),
    };
    int gof[3]; unsigned char bof[3];
    int g = group_feats(air, f, 3, gof, bof);
    ok(g == 2 && gof[0] == 0 && gof[1] == 0 && gof[2] == 2,
       "the same ICAO hex (case aside) from two sources is one aircraft; another hex is another");
    ok(bof[0] == FUSION_BASIS_ID, "the basis is id");
    cJSON *m = fusion_merge(air, f, 2, bof[0]);
    cJSON *p = cJSON_GetObjectItem(m, "properties");
    ok(cJSON_GetObjectItem(p, "fused_count")->valueint == 2, "fused_count 2");
    cJSON *srcs = cJSON_GetObjectItem(p, "sources");
    ok(cJSON_GetArraySize(srcs) == 2 &&
       !strcmp(cJSON_GetArrayItem(srcs, 0)->valuestring, "flight-adsb") &&
       !strcmp(cJSON_GetArrayItem(srcs, 1)->valuestring, "unified-flights"),
       "sources lists both, in order");
    ok(!strcmp(cJSON_GetObjectItem(p, "fusion_basis")->valuestring, "id"), "fusion_basis id");
    cJSON *pf = cJSON_GetObjectItem(p, "position_from");
    ok(!strcmp(cJSON_GetObjectItem(pf, "uid")->valuestring, "unified-flights|ADSB_LIVE_8744f6") &&
       !strcmp(cJSON_GetObjectItem(pf, "rule")->valuestring, "freshest-fix"),
       "the point shown is the freshest fix (last_contact), and says so");
    cJSON *co = cJSON_GetObjectItem(cJSON_GetObjectItem(m, "geometry"), "coordinates");
    ok(cJSON_GetArrayItem(co, 1)->valuedouble == 42.75, "geometry is the freshest member's");
    cJSON *fk = cJSON_GetObjectItem(p, "fusion_keys");
    ok(cJSON_GetArraySize(fk) >= 1 && !strcmp(cJSON_GetArrayItem(fk, 0)->valuestring, "icao24=8744f6"),
       "fusion_keys names the shared value");
    cJSON *cf = cJSON_GetObjectItem(cJSON_GetObjectItem(p, "conflicts"), "altitude_ft");
    ok(cJSON_GetArraySize(cf) == 2 &&
       cJSON_GetObjectItem(cJSON_GetArrayItem(cf, 0), "value")->valueint == 200 &&
       cJSON_GetObjectItem(cJSON_GetArrayItem(cf, 1), "value")->valueint == 300,
       "a disagreement (altitude 200 vs 300) is kept side by side");
    ok(!cJSON_GetObjectItem(cJSON_GetObjectItem(p, "conflicts"), "callsign"),
       "an agreement is not a conflict");
    cJSON *mem = cJSON_GetObjectItem(p, "members");
    int whole = cJSON_GetArraySize(mem) == 2;
    for (int i = 0; whole && i < 2; i++) {
      cJSON *mp = cJSON_GetObjectItem(cJSON_GetArrayItem(mem, i), "properties");
      cJSON *orig = cJSON_GetObjectItem(f[i], "properties");
      whole = cJSON_Compare(mp, orig, 1);
    }
    ok(whole, "every member's properties come back whole (rule 2)");
    ok(cJSON_GetObjectItem(p, "link") != NULL, "the top level is the primary member's own record");
    cJSON_Delete(m);
    cJSON *one = fusion_merge(air, &f[2], 1, 0);
    ok(!cJSON_GetObjectItem(cJSON_GetObjectItem(one, "properties"), "fused_count"),
       "a lone record is served unchanged (no added keys)");
    cJSON_Delete(one);
    free_all(f, 3);
  }

  printf("-- no false merge across classes (airport ICAO vs aircraft hex)\n");
  {
    cJSON *f[2] = {
      feat("IMF|RJTT", "IMF_PORTWATCH_FR24_AIRPORTS", 35.55, 139.78, "2026-12-01T00:00:00Z",
           "{\"icao_code\":\"RJTT\",\"iata_code\":\"HND\"}"),
      feat("x|1", "flight-adsb", 35.55, 139.78, "2026-12-01T00:00:00Z",
           "{\"icao24\":\"8744f6\",\"icao_code\":null}"),
    };
    int gof[2]; unsigned char bof[2];
    ok(group_feats(air, f, 2, gof, bof) == 2, "an airport and an aircraft at one point stay two");
    free_all(f, 2);
  }

  printf("-- ships: IMO with a bad check digit is no key\n");
  {
    cJSON *f[2] = {
      feat("a|1", "maritime-ais", 35, 139, "2026-12-01T00:00:00Z", "{\"imo\":\"9074728\"}"),
      feat("b|1", "aisstream-world", 36, 140, "2026-12-01T00:00:00Z", "{\"imo\":9074728}"),
    };
    int gof[2]; unsigned char bof[2];
    ok(group_feats(ship, f, 2, gof, bof) == 2, "two ships sharing an invalid IMO stay two");
    free_all(f, 2);
  }

  printf("-- url match (cameras)\n");
  {
    cJSON *f[4] = {
      feat("camera-discovery|id-1", "cam-world-ibi511", 43.6, -116.2, "2026-12-09T00:00:00Z",
           "{\"name\":\"I-84 at Broadway\",\"image_url\":\"https://511.idaho.gov/map/Cctv/123?t=1765\"}"),
      feat("JO29A|123", "JO29A_CAM_511IDAHO_MAPICONS", 43.6001, -116.2001, "2026-12-09T00:00:00Z",
           "{\"title\":\"Broadway I-84\",\"imageUrl\":\"x\",\"image_url\":\"https://511.idaho.gov/map/Cctv/123\"}"),
      /* the same source lists two views at one still: ambiguous for it */
      feat("camera-discovery|id-2", "cam-world-wsdot", 47.0, -122.0, "2026-12-09T00:00:00Z",
           "{\"name\":\"SR 5 N\",\"image_url\":\"https://images.wsdot.wa.gov/sw/005vc00.jpg\"}"),
      feat("camera-discovery|id-3", "cam-world-wsdot", 47.0, -122.0, "2026-12-09T00:00:00Z",
           "{\"name\":\"SR 5 S\",\"image_url\":\"https://images.wsdot.wa.gov/sw/005vc00.jpg\"}"),
    };
    int gof[4]; unsigned char bof[4];
    int g = group_feats(cam, f, 4, gof, bof);
    ok(gof[1] == 0 && bof[0] == FUSION_BASIS_URL, "one still (a cache-buster apart) from two sources is one camera, basis url");
    ok(g == 3 && gof[2] == 2 && gof[3] == 3, "two rows of ONE source that share a still are not merged");
    cJSON *m = fusion_merge(cam, f, 2, bof[0]);
    cJSON *p = cJSON_GetObjectItem(m, "properties");
    ok(!strcmp(cJSON_GetObjectItem(p, "fusion_basis")->valuestring, "url") &&
       !strcmp(cJSON_GetObjectItem(cJSON_GetObjectItem(p, "position_from"), "rule")->valuestring, "first-stored"),
       "a static entity is drawn at its first-stored member, and says so");
    cJSON_Delete(m);
    free_all(f, 4);
  }

  printf("-- composite id (cameras): an IBI 511 camera id on its own platform\n");
  {
    cJSON *f[3] = {
      feat("camera-discovery|x", "cam-world-ibi511", 43.599537, -116.51544, "2026-12-09T00:00:00Z",
           "{\"name\":\"D3 I-84 37.9 Garrity 538\",\"platform_host\":\"511.idaho.gov\",\"upstream_id\":\"16\"}"),
      feat("JO29A|16", "JO29A_CAM_511IDAHO_MAPICONS", 43.5995, -116.5154, "2026-12-09T00:00:00Z",
           "{\"itemId\":\"16\",\"endpoint\":\"https://511.IDAHO.gov/map/mapIcons/Cameras\"}"),
      /* camera 16 of ANOTHER deployment is another camera */
      feat("JO29A|ga16", "JO29A_CAM_511GA_MAPICONS", 33.7, -84.4, "2026-12-09T00:00:00Z",
           "{\"itemId\":\"16\",\"endpoint\":\"https://511ga.org/map/mapIcons/Cameras\"}"),
    };
    int gof[3]; unsigned char bof[3];
    int g = group_feats(cam, f, 3, gof, bof);
    ok(g == 2 && gof[1] == 0 && gof[2] == 2 && bof[0] == FUSION_BASIS_ID,
       "host+id composes: Idaho camera 16 from ibi511 and from the map icons is one; Georgia 16 is not");
    cJSON *m = fusion_merge(cam, f, 2, bof[0]);
    cJSON *fk = cJSON_GetObjectItem(cJSON_GetObjectItem(m, "properties"), "fusion_keys");
    ok(cJSON_GetArraySize(fk) == 1 && !strcmp(cJSON_GetArrayItem(fk, 0)->valuestring, "ibi511=511.idaho.gov|16"),
       "the composite key is named in fusion_keys");
    cJSON_Delete(m);
    free_all(f, 3);
  }

  printf("-- host alias (cameras): AZ511 icons on az511.com, the list on az511.gov\n");
  {
    cJSON *f[3] = {
      feat("camera-discovery|az", "cam-world-ibi511", 33.45, -112.07, "2026-12-11T00:00:00Z",
           "{\"name\":\"I-10 at 7th St\",\"platform_host\":\"az511.gov\",\"upstream_id\":\"501\"}"),
      feat("JO29A|az501", "JO29A_CAM_AZ511_MAPICONS", 33.45001, -112.07001, "2026-12-11T00:00:00Z",
           "{\"itemId\":\"501\",\"endpoint\":\"https://az511.com/map/mapIcons/Cameras\"}"),
      /* NVRoads 501 is another deployment's camera, aliased or not */
      feat("JO29A|nv501", "JO29A_CAM_NVROADS_MAPICONS", 36.1, -115.1, "2026-12-11T00:00:00Z",
           "{\"itemId\":\"501\",\"endpoint\":\"https://nvroads.com/map/mapIcons/Cameras\"}"),
    };
    int gof[3]; unsigned char bof[3];
    int g = group_feats(cam, f, 3, gof, bof);
    ok(g == 2 && gof[1] == 0 && gof[2] == 2 && bof[0] == FUSION_BASIS_ID,
       "a declared host alias makes az511.com 501 the az511.gov camera 501; NVRoads 501 stays apart");
    free_all(f, 3);
  }

  printf("-- chain guard: src1:A ~ src2:B ~ src1:C does not make A and C one\n");
  {
    cJSON *f[3] = {
      feat("a", "s1", 10, 10, "2026-12-09T00:00:00Z", "{\"image_url\":\"https://c.example/a.jpg\"}"),
      feat("b", "s2", 10, 10, "2026-12-09T00:00:00Z",
           "{\"image_url\":\"https://c.example/a.jpg\",\"url\":\"https://c.example/c.html\"}"),
      feat("c", "s1", 10, 10, "2026-12-09T00:00:00Z", "{\"url\":\"https://c.example/c.html\"}"),
    };
    int gof[3]; unsigned char bof[3];
    int g = group_feats(cam, f, 3, gof, bof);
    ok(g == 2 && gof[1] == 0 && gof[2] == 2, "the second link is refused: s1 is already in the group");
    free_all(f, 3);
  }

  printf("-- proximity+name (ports)\n");
  {
    cJSON *f[5] = {
      feat("osm|1", "osm-transport-ports", 45.4178, 141.6807, "2026-12-09T00:00:00Z",
           "{\"name\":\"Port of Wakkanai\"}"),
      feat("mlit|1", "mlit-c02-ports", 45.4200, 141.6830, "2026-12-09T00:00:00Z",
           "{\"name\":\"port of wakkanai\"}"),
      /* same name, 5 km away: a different port */
      feat("mlit|2", "mlit-c02-ports", 45.4628, 141.6807, "2026-12-09T00:00:00Z",
           "{\"name\":\"Port of Wakkanai\"}"),
      /* near, other name */
      feat("osm|2", "osm-transport-ports", 45.4180, 141.6810, "2026-12-09T00:00:00Z",
           "{\"name\":\"Wakkanai Ferry Terminal\"}"),
      /* same source, same name, near the first: makes nothing ambiguous for
       * mlit (different source) but would be a same-source neighbour */
      feat("osm|3", "osm-transport-ports", 45.4100, 141.6807, "2026-12-09T00:00:00Z",
           "{\"name\":\"Otaru\"}"),
    };
    int gof[5]; unsigned char bof[5];
    int g = group_feats(port, f, 5, gof, bof);
    ok(gof[1] == 0 && (bof[0] & FUSION_BASIS_PROX), "one name, 300 m apart, two registers: one port (proximity+name)");
    ok(gof[2] == 2, "the same name 5 km away is a different port");
    ok(gof[3] == 3 && gof[4] == 4 && g == 4, "a near point with another name is another record");
    free_all(f, 5);
  }

  printf("-- proximity: a centroid is not a position\n");
  {
    cJSON *f[2] = {
      feat("a", "cam-tabi_cam", 35.6762, 139.6503, "2026-12-09T00:00:00Z",
           "{\"name\":\"Tokyo\",\"geo_precision\":\"prefecture\"}"),
      feat("b", "cam-webcamendirect_list", 35.6762, 139.6503, "2026-12-09T00:00:00Z",
           "{\"name\":\"Tokyo\",\"geo_uncertain\":1}"),
    };
    int gof[2]; unsigned char bof[2];
    ok(group_feats(cam, f, 2, gof, bof) == 2,
       "two webcams named Tokyo placed at the Tokyo centroid stay two (measured false merge, now refused)");
    free_all(f, 2);
    cJSON *g[2] = {
      feat("a", "cam-tabi_cam", 35.6768601, 139.7638947, "2026-12-09T00:00:00Z",
           "{\"name\":\"Tokyo\",\"geo_precision\":\"exact\",\"geo_provenance\":\"geocoded:nominatim\"}"),
      feat("b", "cam-webcamendirect_list", 35.6768601, 139.7638947, "2026-12-09T00:00:00Z",
           "{\"name\":\"Tokyo\",\"geo_precision\":\"exact\",\"geo_provenance\":\"geocoded:nominatim\"}"),
    };
    ok(group_feats(cam, g, 2, gof, bof) == 2,
       "a point geocoded from the name is not evidence: two 'Tokyo' rows at Nominatim's Tokyo point stay two");
    free_all(g, 2);
  }

  printf("-- proximity: a name one source uses twice nearby is ambiguous\n");
  {
    cJSON *f[3] = {
      feat("a", "osm-transport-ports", 35.0, 139.0, "2026-12-09T00:00:00Z", "{\"name\":\"Pier\"}"),
      feat("b", "osm-transport-ports", 35.0005, 139.0, "2026-12-09T00:00:00Z", "{\"name\":\"Pier\"}"),
      feat("c", "mlit-c02-ports", 35.0002, 139.0, "2026-12-09T00:00:00Z", "{\"name\":\"Pier\"}"),
    };
    int gof[3]; unsigned char bof[3];
    ok(group_feats(port, f, 3, gof, bof) == 3, "two same-name piers of one source: nothing matches either");
    free_all(f, 3);
  }

  printf("-- the served layer (scratch DB)\n");
  {
    setenv("JO_SINK_BATCH", "1", 1);
    assert(db_open(&db, NULL, NULL) == 0);
    char *e = NULL;
    assert(sqlite3_exec(db.h, "DELETE FROM intel_items", NULL, NULL, &e) == SQLITE_OK);
    /* 3 aircraft x (flight-adsb + its re-emit) + 1 lone FAA row = 7 rows, 4 entities */
    const char *hex[3] = { "8744f6", "851914", "86e7a2" };
    for (int i = 0; i < 3; i++) {
      char uid[96], pj[256];
      snprintf(pj, sizeof pj, "{\"icao24\":\"%s\",\"altitude_ft\":%d,\"last_contact\":%d}",
               hex[i], 1000 + i, 1796711100 + i);
      snprintf(uid, sizeof uid, "flight-adsb|ADSB_LIVE_%s", hex[i]);
      ins(uid, "flight-adsb", "flight-adsb", 35 + i, 139, "2026-12-08T06:25:00Z", pj);
    }
    ins("FAA|1", "flight-adsb", "runway", 40, -100, "2026-12-08T06:25:00Z", "{\"runway\":\"09L\"}");
    for (int i = 0; i < 3; i++) {
      char uid[96], pj[256];
      snprintf(pj, sizeof pj, "{\"icao24\":\"%s\",\"altitude_ft\":%d,\"last_contact\":%d}",
               hex[i], 1000 + i, 1796711160 + i);
      snprintf(uid, sizeof uid, "unified-flights|ADSB_LIVE_%s", hex[i]);
      ins(uid, "unified-flights", "unified-flights", 35.01 + i, 139, "2026-12-08T06:26:00Z", pj);
    }
    cJSON *fc = served("unified-flights", 0, 0, 1);
    cJSON *feats = cJSON_GetObjectItem(fc, "features");
    ok(cJSON_GetArraySize(feats) == 4 && metan(fc, "records_available") == 4 &&
       metan(fc, "records_raw") == 7,
       "7 stored rows serve as 4 entities; records_available counts entities, records_raw rows");
    cJSON *fz = cJSON_GetObjectItem(cJSON_GetObjectItem(fc, "_meta"), "fusion");
    ok(cJSON_IsTrue(cJSON_GetObjectItem(fz, "applied")) &&
       cJSON_GetObjectItem(fz, "fused_features")->valueint == 3 &&
       cJSON_GetObjectItem(fz, "rows_folded")->valueint == 3,
       "_meta.fusion states 3 fused features and 3 rows folded");
    int twos = 0;
    cJSON *f1;
    cJSON_ArrayForEach(f1, feats) {
      cJSON *fp = cJSON_GetObjectItem(f1, "properties");
      cJSON *fcnt = cJSON_GetObjectItem(fp, "fused_count");
      if (fcnt && fcnt->valueint == 2 &&
          cJSON_GetArraySize(cJSON_GetObjectItem(fp, "members")) == 2) twos++;
    }
    ok(twos == 3, "each aircraft carries both members");
    cJSON_Delete(fc);

    cJSON *p1 = served("unified-flights", 3, 0, 1);
    cJSON *p2 = served("unified-flights", 3, 3, 1);
    ok(cJSON_GetArraySize(cJSON_GetObjectItem(p1, "features")) == 1 &&
       cJSON_IsTrue(cJSON_GetObjectItem(cJSON_GetObjectItem(p1, "_meta"), "truncated")) &&
       metan(p1, "next_offset") == 1,
       "a page holds at most `limit` ROWS too: one 2-row aircraft, then the next would pass 3");
    ok(cJSON_GetArraySize(cJSON_GetObjectItem(p2, "features")) == 1 &&
       !cJSON_IsTrue(cJSON_GetObjectItem(cJSON_GetObjectItem(p2, "_meta"), "truncated")),
       "the last page is not truncated");
    cJSON_Delete(p1); cJSON_Delete(p2);
    {
      int off = 0, total = 0, pages = 0;
      for (;;) {
        cJSON *pg = served("unified-flights", 3, off, 1);
        total += cJSON_GetArraySize(cJSON_GetObjectItem(pg, "features"));
        pages++;
        int more = cJSON_IsTrue(cJSON_GetObjectItem(cJSON_GetObjectItem(pg, "_meta"), "truncated"));
        if (more) off = (int)metan(pg, "next_offset");
        cJSON_Delete(pg);
        if (!more || pages > 10) break;
      }
      ok(total == 4 && pages == 3, "walking next_offset serves every entity exactly once (4 in 3 pages)");
    }

    /* a row stored after the grouping was built: within the grace window it is
     * served on its own after the grouped features, and _meta says so */
    ins("unified-flights|ADSB_LIVE_aaaaaa", "unified-flights", "unified-flights", 50, 10,
        "2026-12-08T06:27:00Z", "{\"icao24\":\"8744f6\",\"last_contact\":1796711999}");
    cJSON *st = served("unified-flights", 0, 0, 1);
    cJSON *sfz = cJSON_GetObjectItem(cJSON_GetObjectItem(st, "_meta"), "fusion");
    ok(cJSON_IsTrue(cJSON_GetObjectItem(sfz, "stale")) &&
       cJSON_GetObjectItem(sfz, "rows_since_build")->valueint == 1 &&
       metan(st, "records_available") == 5 &&
       cJSON_GetArraySize(cJSON_GetObjectItem(st, "features")) == 5,
       "a row newer than the grouping is served (unfused, stated) instead of waiting for a rebuild");
    cJSON_Delete(st);
    setenv("JO_FUSION_GRACE_SEC", "0", 1);
    cJSON *rb = served("unified-flights", 0, 0, 1);
    ok(metan(rb, "records_available") == 4 && metan(rb, "records_raw") == 8 &&
       !cJSON_IsTrue(cJSON_GetObjectItem(cJSON_GetObjectItem(cJSON_GetObjectItem(rb, "_meta"), "fusion"), "stale")),
       "past the grace window the grouping is rebuilt and the new fix joins its aircraft");
    cJSON_Delete(rb);
    unsetenv("JO_FUSION_GRACE_SEC");

    cJSON *raw = served("unified-flights", 0, 0, 0);
    ok(cJSON_GetArraySize(cJSON_GetObjectItem(raw, "features")) == 8 &&
       metan(raw, "records_available") == 8,
       "?fuse=0 serves the 8 stored rows one by one");
    cJSON_Delete(raw);

    /* cameras: keyspace row from a transport source + a bridged hp row with
     * the same still + an unrelated cam */
    ins("camera-discovery|nzta-1", "nzta-traffic-cameras", "camera", -36.8, 174.7,
        "2026-12-09T00:00:00Z",
        "{\"camera_uid\":\"nzta-1\",\"name\":\"SH1 Harbour Bridge\",\"image_url\":\"https://www.trafficnz.info/camera/20.jpg\"}");
    ins("CAM_NZ_NZTA_CAMERAS|20", "CAM_NZ_NZTA_CAMERAS", "road-camera", -36.8001, 174.7001,
        "2026-12-09T00:00:00Z",
        "{\"name\":\"Harbour Bridge\",\"imageUrl\":\"https://www.trafficnz.info/camera/20.jpg\"}");
    ins("JO29A_CAM_511IDAHO_MAPICONS|9", "JO29A_CAM_511IDAHO_MAPICONS", "camera-location",
        43.6, -116.2, "2026-12-09T00:00:00Z", "{\"title\":\"US-95 Moscow\"}");
    ins("nzta-traffic-cameras|20", "nzta-traffic-cameras", "traffic-camera", -36.8, 174.7,
        "2026-12-09T00:00:00Z", "{\"id\":20}");
    cJSON *cf = served("cameras", 0, 0, 0);
    ok(metan(cf, "records_available") == 3,
       "the cameras layer serves the camera keyspace (a transport source's upsert) and the bridged hpengine tables, not the transport row");
    cJSON_Delete(cf);
    cJSON *cf2 = served("cameras", 0, 0, 1);
    ok(metan(cf2, "records_available") == 2 && metan(cf2, "records_raw") == 3,
       "the upserted NZTA camera and the hpengine row with its still are one camera (url via the feed resolver)");
    cJSON_Delete(cf2);
    ok(dataapi_layer_is_fused("cameras") && dataapi_layer_is_fused("unified-flights") &&
       !dataapi_layer_is_fused("earthquakes") && !dataapi_layer_is_fused("flight-adsb"),
       "/api/data/<id> goes through the fused builder only for entity layers");
    setenv("JO_FUSION", "0", 1);
    ok(!dataapi_layer_is_fused("cameras"), "JO_FUSION=0 turns it off");
    unsetenv("JO_FUSION");
    db_close(&db);
  }

  printf(g_fail ? "\n%d FAILED\n" : "\nall passed\n", g_fail);
  return g_fail ? 1 : 0;
}
