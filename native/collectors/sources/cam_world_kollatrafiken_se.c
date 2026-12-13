/* cam_world_kollatrafiken_se.c — Trafikverket road cameras via kollatrafiken.se
 * (Sweden).
 *
 * OSIRIS region 'sweden', road half (src/app/api/cctv/sweden.ts, MIT). The
 * Swedish Transport Administration's (Trafikverket) camera register is only
 * keyless through kollatrafiken.se, which republishes it per county:
 *   POST https://www.kollatrafiken.se/api/v1/counties   (empty body)
 *        -> {"error":false,"result":[{"id":"blekinge","name":"Blekinge län"},…]}
 *   POST https://www.kollatrafiken.se/api/v1/cameras    county=<id>
 *        -> [{id,name,url,lat,lng,wgs84,slug,detail,fullsize,sketch},…]
 * (both answer the site's own XHRs, X-Requested-With: XMLHttpRequest; a GET
 * answers 405 — measured 2026-12-09). `url` is Trafikverket's own still on
 * api.trafikinfo.trafikverket.se and `detail` the camera's page on
 * kollatrafiken.se.
 *
 * Every county is a tenant: one that does not answer is disclosed in-band
 * (camw_tenant_failed); the run fails only when the county list or every
 * county fails. OSIRIS dropped cameras outside a Sweden box and stills not on
 * Trafikverket's host; here every camera with a position is emitted (rule 2).
 * A camera listed under two counties is upserted twice onto ONE record (same
 * uid), which is the camera store's merge, not a duplicate.
 *
 * The CamStreamer half of OSIRIS's 'sweden' region is the CamStreamer
 * platform, already a source (cam_camstreamer.c, Japan); it belongs there as a
 * country, not here (rule 5).
 *
 * Each camera -> camera_upsert(..., "kollatrafiken_se"). */
#include "cam_world.inc"

#define KT_BASE     "https://www.kollatrafiken.se"
#define KT_COUNTIES KT_BASE "/api/v1/counties"
#define KT_CAMERAS  KT_BASE "/api/v1/cameras"
#define KT_ID       "cam-kollatrafiken-se"

static const char *const KT_HDRS[] = {
  "Accept: application/json",
  "Content-Type: application/x-www-form-urlencoded",
  "X-Requested-With: XMLHttpRequest", NULL };

static int county_ok(const char *id) {
  if (!id || !*id || strlen(id) > 40) return 0;
  for (const char *p = id; *p; p++)
    if (!((*p >= 'a' && *p <= 'z') || *p == '-')) return 0;
  return 1;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  cJSON *cl = feed_post_json(ctx->http, KT_COUNTIES, "", KT_HDRS, 30000);
  cJSON *list = cl ? cJSON_GetObjectItem(cl, "result") : NULL;
  if (!cJSON_IsArray(list) || cJSON_GetArraySize(list) == 0) {
    char st[96]; camw_last_status(st, sizeof st);
    fprintf(stderr, "[%s] county list failed: %s\n", KT_ID, st);
    cJSON_Delete(cl);
    return -1;
  }
  int n = 0, ok = 0, tried = 0; long nogeo = 0;
  cJSON *co;
  cJSON_ArrayForEach(co, list) {
    const char *cid = jo_sv(co, "id");
    const char *cname = jo_sv(co, "name");
    if (!county_ok(cid)) continue;
    tried++;
    char body[96];
    snprintf(body, sizeof body, "county=%s", cid);
    cJSON *cams = feed_post_json(ctx->http, KT_CAMERAS, body, KT_HDRS, 30000);
    if (!cJSON_IsArray(cams)) {
      char st[96]; camw_last_status(st, sizeof st);
      camw_tenant_failed(sink, KT_ID, cid, KT_CAMERAS, st);
      cJSON_Delete(cams);
      continue;
    }
    ok++;
    cJSON *c0;
    cJSON_ArrayForEach(c0, cams) {
      cJSON *la = cJSON_GetObjectItem(c0, "lat"), *lo = cJSON_GetObjectItem(c0, "lng");
      double lat = cJSON_IsNumber(la) ? la->valuedouble : NAN;
      double lon = cJSON_IsNumber(lo) ? lo->valuedouble : NAN;
      if (!camw_geo_ok(lat, lon)) { nogeo++; continue; }
      char idb[32]; idb[0] = 0;
      cJSON *idv = cJSON_GetObjectItem(c0, "id");
      if (cJSON_IsNumber(idv)) snprintf(idb, sizeof idb, "%.0f", idv->valuedouble);
      else if (cJSON_IsString(idv)) snprintf(idb, sizeof idb, "%s", idv->valuestring);
      const char *detail = jo_sv(c0, "detail");
      char page[512]; page[0] = 0;
      if (detail && detail[0] == '/') snprintf(page, sizeof page, "%s%s", KT_BASE, detail);
      const char *nm = jo_sv(c0, "name");
      char name[256];
      if (nm) snprintf(name, sizeof name, "%s", nm);
      else snprintf(name, sizeof name, "Trafikverket camera %s", idb);
      cam_kv more[3] = {
        { .k = "county", .sv = cname },
        { .k = "county_id", .sv = cid },
        { .k = "slug", .sv = jo_sv(c0, "slug") },
      };
      const char *still = jo_sv(c0, "url");
      camw_cam c = {
        .lat = lat, .lon = lon, .name = name, .camera_type = "traffic",
        .country = "SE", .url = page[0] ? page : still, .image_url = still,
        .operator_ = "Trafikverket", .region = "sweden", .camera_id = idb,
        .geo_provenance = "operator-published", .geo_precision = "exact",
        .more = more, .nmore = 3,
      };
      if (camw_upsert(ctx, sink, "kollatrafiken_se", &c) >= 0) n++;
    }
    cJSON_Delete(cams);
  }
  cJSON_Delete(cl);
  if (ok == 0) {
    fprintf(stderr, "[%s] every county failed (%d tried)\n", KT_ID, tried);
    return -1;
  }
  camw_skipped(sink, KT_ID, KT_CAMERAS, n, nogeo,
               "cameras listed without lat/lng");
  fprintf(stderr, "[%s] upserted %d cameras from %d/%d counties (%ld without position)\n",
          KT_ID, n, ok, tried, nogeo);
  return 0;
}

static const source_def cam_world_kollatrafiken_se_def = {
  .id = KT_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: Trafikverket road cameras via kollatrafiken (SE)",
  .layer = "cameras", .category = "infrastructure", .type = "api",
  .update_interval_sec = 1800, .run = run,
  .url = KT_CAMERAS,
  .description = "Every Swedish Transport Administration road camera, county "
                 "by county, as kollatrafiken.se republishes them: name, "
                 "position, Trafikverket still URL and camera page.",
  .free_tier = 1,
};
REGISTER_SOURCE(cam_world_kollatrafiken_se_def)
