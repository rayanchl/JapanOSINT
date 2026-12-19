/* cam_world_budapest_kozut.c — Budapest Közút junction cameras (Hungary).
 *
 * OSIRIS region 'budapest' (src/app/api/cctv/budapest.ts, MIT): the camera
 * register behind Budapest Közút's public road monitor (kozutfigyelo). Keyless
 * JSON over POST:
 *   POST https://kozutfigyelo-back.budapestkozut.hu/api/ikszr/list
 *        {"page":N,"limit":100,"objectType":"cameras","filter":""}
 *   -> {"data":{"docs":[{external_id, location_description, latitude,
 *       longitude, is_active, status, last_data, updated_at}],
 *       "total":281,"pages":3,…},"success":true}   (measured 2026-12-09)
 * One doc per camera with its own coordinates. The picture is served only as
 * base64 from POST /api/ikszr/cameraimage {"externalId":…} — there is no
 * still URL to publish, so the record carries the external id and that
 * endpoint (`image_api`), and the operator's public monitor as its page.
 *
 * Pages are walked until `pages` (the upstream's own count); OSIRIS capped the
 * walk at 10 pages and dropped inactive, stale and out-of-box cameras and all
 * but one per junction — here every camera is emitted with its is_active /
 * status / last_data (rule 2).
 *
 * Each camera -> camera_upsert(..., "budapest_kozut"). */
#include "cam_world.inc"

#define BP_LIST "https://kozutfigyelo-back.budapestkozut.hu/api/ikszr/list"
#define BP_ID   "cam-budapest-kozut"
#define BP_PAGE "https://kozutfigyelo.budapestkozut.hu/"
#define BP_IMG  "https://kozutfigyelo-back.budapestkozut.hu/api/ikszr/cameraimage"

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
  static const char *const hdrs[] = { "Content-Type: application/json",
                                      "Accept: application/json", NULL };
  int n = 0; long nogeo = 0, total = -1;
  int pages = 1;
  for (int page = 1; page <= pages; page++) {
    char body[128];
    snprintf(body, sizeof body,
             "{\"page\":%d,\"limit\":100,\"objectType\":\"cameras\",\"filter\":\"\"}",
             page);
    cJSON *doc = feed_post_json(ctx->http, BP_LIST, body, hdrs, 30000);
    cJSON *data = doc ? cJSON_GetObjectItem(doc, "data") : NULL;
    cJSON *docs = data ? cJSON_GetObjectItem(data, "docs") : NULL;
    if (!cJSON_IsArray(docs)) {
      char st[96]; camw_last_status(st, sizeof st);
      cJSON_Delete(doc);
      if (page == 1) {
        fprintf(stderr, "[%s] fetch failed or no list: %s\n", BP_ID, st);
        return -1;
      }
      jo_truncation_notice(sink, BP_ID, BP_LIST, n, total, st,
                           "re-run; page 1 answered");
      break;
    }
    cJSON *pg = cJSON_GetObjectItem(data, "pages");
    if (cJSON_IsNumber(pg) && pg->valuedouble >= 1 && pg->valuedouble < 100000)
      pages = (int)pg->valuedouble;
    cJSON *tt = cJSON_GetObjectItem(data, "total");
    if (cJSON_IsNumber(tt)) total = (long)tt->valuedouble;
    cJSON *r;
    cJSON_ArrayForEach(r, docs) {
      double lat = num_or_str(r, "latitude"), lon = num_or_str(r, "longitude");
      if (!camw_geo_ok(lat, lon)) { nogeo++; continue; }
      const char *xid = jo_sv(r, "external_id");
      const char *loc = jo_sv(r, "location_description");
      char name[320];
      if (loc) snprintf(name, sizeof name, "%s", loc);
      else snprintf(name, sizeof name, "Budapest camera %s", xid ? xid : "");
      cJSON *act = cJSON_GetObjectItem(r, "is_active");
      cam_kv more[7] = {
        { .k = "location_description", .sv = loc },
        { .k = "status", .sv = jo_sv(r, "status") },
        { .k = "last_data", .sv = jo_sv(r, "last_data") },
        { .k = "updated_at", .sv = jo_sv(r, "updated_at") },
        { .k = "image_api", .sv = BP_IMG },
        { .k = "page_url", .sv = BP_PAGE },
        { .k = "is_active", .is_bool = cJSON_IsBool(act), .bv = cJSON_IsTrue(act),
          .is_null = !cJSON_IsBool(act) },
      };
      camw_cam c = {
        .lat = lat, .lon = lon, .name = name, .camera_type = "traffic",
        .country = "HU",
        .operator_ = "Budapest Közút", .region = "budapest", .camera_id = xid,
        .geo_provenance = "operator-published", .geo_precision = "exact",
        .more = more, .nmore = 7,
      };
      if (camw_upsert(ctx, sink, "budapest_kozut", &c) >= 0) n++;
    }
    cJSON_Delete(doc);
  }
  camw_skipped(sink, BP_ID, BP_LIST, n, nogeo,
               "cameras the register lists without latitude/longitude");
  fprintf(stderr, "[%s] upserted %d cameras of %ld (%ld without position)\n",
          BP_ID, n, total, nogeo);
  return 0;
}

static const source_def cam_world_budapest_kozut_def = {
  .id = BP_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: Budapest Közút junction cameras (HU)",
  .layer = "cameras", .category = "infrastructure", .type = "api",
  .update_interval_sec = 1800, .run = run,
  .url = BP_LIST,
  .description = "Budapest Közút's junction cameras from the public road "
                 "monitor's register: location, position, active flag, status "
                 "and time of last data.",
  .free_tier = 1,
};
REGISTER_SOURCE(cam_world_budapest_kozut_def)
