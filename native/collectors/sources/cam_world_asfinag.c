/* cam_world_asfinag.c — ASFINAG motorway webcams (Austria). GATED.
 *
 * OSIRIS region 'europe' (the ASFINAG half; src/app/api/cctv/asfinag.ts,
 * MIT). ASFINAG's open-data-online (ODO) service lists its webcams at
 *   https://odo.asfinag.at/odo/rest/sec/resource/001/json/webcams?language=atDE
 * but answers 401 `WWW-Authenticate: Basic realm=ODOUT` to a keyless request
 * (measured 2026-12-09). OSIRIS sent Basic credentials lifted from ASFINAG's
 * own map widget; those are not ours to ship and are NOT in this tree. A
 * deployment with its own ODO account sets ASFINAG_ODO_USER and
 * ASFINAG_ODO_PASSWORD; unset, the run files a needs-credential notice
 * (jo_needs_credential) instead of a request that can only be refused.
 *
 * Fields per OSIRIS's mapping: wcs_id, wgs84_lat, wgs84_lon, url_campic,
 * position_txt, direction_txt. OSIRIS skipped the Hungarian road authority's
 * (Utinform) cameras the service also lists; they are emitted here with
 * their own operator prefix kept in camera_id (rule 2). Unverified beyond
 * the 401: no credential was available to read a real answer.
 *
 * Each camera -> camera_upsert(..., "asfinag"). */
#include "cam_world.inc"
#include "_credential_notice.inc"
#include "core/httpsrv.h"

#define AS_URL "https://odo.asfinag.at/odo/rest/sec/resource/001/json/webcams?language=atDE"
#define AS_ID  "cam-asfinag"

static double num_or_str(cJSON *o, const char *k) {
  cJSON *v = cJSON_GetObjectItem(o, k);
  if (cJSON_IsNumber(v)) return v->valuedouble;
  if (cJSON_IsString(v) && v->valuestring[0]) {
    char *end; double d = strtod(v->valuestring, &end);
    if (end != v->valuestring) return d;
  }
  return NAN;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  const char *user = jo_getenv("ASFINAG_ODO_USER");
  const char *pass = jo_getenv("ASFINAG_ODO_PASSWORD");
  if (!user || !*user || !pass || !*pass)
    return jo_needs_credential(sink, AS_ID, "ASFINAG ODO webcams",
             (const char *[]){ "ASFINAG_ODO_USER", "ASFINAG_ODO_PASSWORD", NULL },
             AS_URL,
             "an ASFINAG open-data-online (ODO) account, requested from ASFINAG");

  char up[512], b64[700], auth[760];
  snprintf(up, sizeof up, "%s:%s", user, pass);
  if (!hs_base64_encode((const unsigned char *)up, strlen(up), b64, sizeof b64)) {
    fprintf(stderr, "[%s] credential too long to encode\n", AS_ID);
    return -1;
  }
  snprintf(auth, sizeof auth, "Authorization: Basic %s", b64);
  const char *hdrs[] = { auth, "Accept: application/json",
                         "Accept-Language: en,en-US;q=0.9,de;q=0.8", NULL };
  cJSON *doc = feed_get_json_h(ctx->http, AS_URL, hdrs, 30000);
  memset(up, 0, sizeof up); memset(b64, 0, sizeof b64); memset(auth, 0, sizeof auth);
  if (!cJSON_IsArray(doc)) {
    char st[96];
    if (doc) snprintf(st, sizeof st, "an answer that is not a list");
    else camw_last_status(st, sizeof st);
    fprintf(stderr, "[%s] fetch failed: %s\n", AS_ID, st);
    cJSON_Delete(doc);
    return -1;
  }
  int n = 0; long nogeo = 0;
  cJSON *cam;
  cJSON_ArrayForEach(cam, doc) {
    double lat = num_or_str(cam, "wgs84_lat"), lon = num_or_str(cam, "wgs84_lon");
    if (!camw_geo_ok(lat, lon)) { nogeo++; continue; }
    const char *wid = jo_sv(cam, "wcs_id");
    const char *pos = jo_sv(cam, "position_txt"), *dir = jo_sv(cam, "direction_txt");
    char name[256];
    if (pos && *pos) snprintf(name, sizeof name, "%s", pos);
    else if (dir && *dir) snprintf(name, sizeof name, "%s", dir);
    else snprintf(name, sizeof name, "ASFINAG webcam %s", wid ? wid : "?");
    int utinform = wid && strncmp(wid, "Utinform", 8) == 0;
    cam_kv more[2] = {
      { .k = "position_txt", .sv = pos },
      { .k = "direction_txt", .sv = dir },
    };
    camw_cam c = {
      .lat = lat, .lon = lon, .name = name, .camera_type = "traffic",
      .country = utinform ? "HU" : "AT",
      .image_url = jo_sv(cam, "url_campic"),
      .operator_ = utinform ? "Utinform (listed by ASFINAG ODO)" : "ASFINAG",
      .region = "europe", .camera_id = wid,
      .geo_provenance = "operator-published", .geo_precision = "exact",
      .more = more, .nmore = 2,
    };
    if (camw_upsert(ctx, sink, "asfinag", &c) >= 0) n++;
  }
  camw_skipped(sink, AS_ID, "webcams", n, nogeo,
               "webcams the service lists without a WGS84 position");
  cJSON_Delete(doc);
  fprintf(stderr, "[%s] upserted %d cameras\n", AS_ID, n);
  return 0;
}

static const source_def cam_world_asfinag_def = {
  .id = AS_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: ASFINAG motorway webcams (Austria)",
  .layer = "cameras", .category = "infrastructure", .type = "api",
  .update_interval_sec = 3600, .run = run,
  .url = AS_URL,
  .description = "ASFINAG's motorway webcams from its open-data-online "
                 "service: per-camera WGS84 position, position and direction "
                 "text and the current picture URL. Needs an ODO account.",
  .free_tier = 0,
};
REGISTER_SOURCE(cam_world_asfinag_def)
