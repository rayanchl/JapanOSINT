/* cam_world_vegvesen_no.c — Statens vegvesen road cameras (Norway).
 *
 * OSIRIS region 'norway' (src/app/api/cctv/norway.ts, MIT): the Norwegian
 * Public Roads Administration's own DATEX 3.1 CCTV layer, served keyless by
 * its OGC WFS as GeoJSON — one feature per camera with its own point, the
 * camera id, place, viewing direction, road number, still-image URL and the
 * still-image availability status.
 *
 * Endpoint: https://ogckart-sn1.atlas.vegvesen.no/wfs (GetFeature,
 * typeNames=datex_3_1:CctvSimple_v2). Measured 2026-12-09: one request
 * answers numberMatched=925 / numberReturned=925. The collector still pages
 * (WFS 2.0 startIndex) until numberReturned reaches numberMatched, so a
 * server-side page cap later would not silently cut the set (rule 2).
 *
 * Differences from OSIRIS (rule 2): OSIRIS dropped cameras whose still was
 * not 'videoOrImagesAvailable', any outside a Norway box, and kept ONE camera
 * per site. Here every camera is emitted, with its availability status as a
 * property; two cameras at one site are two cameras (they look different
 * ways, and their CAMERA_IDs differ).
 *
 * Each camera -> camera_upsert(..., "vegvesen_no"). */
#include "cam_world.inc"

#define SVV_BASE "https://ogckart-sn1.atlas.vegvesen.no/wfs?service=wfs" \
  "&version=2.0.0&request=GetFeature&typeNames=datex_3_1:CctvSimple_v2" \
  "&outputFormat=application/json&srsName=EPSG:4326"
#define SVV_ID "cam-vegvesen-no"

/* "R13" -> "Rv 13", "F17" -> "Fv 17", anything else as published. */
static void road_label(const char *r, char *out, size_t cap) {
  out[0] = 0;
  if (!r || !*r) return;
  if ((r[0] == 'R' || r[0] == 'F') && r[1] >= '0' && r[1] <= '9') {
    const char *d = r + 1;
    while (*d >= '0' && *d <= '9') d++;
    if (!*d) { snprintf(out, cap, "%s %s", r[0] == 'R' ? "Rv" : "Fv", r + 1); return; }
  }
  snprintf(out, cap, "%s", r);
}

static int emit_page(const source_ctx *ctx, intel_sink *sink, cJSON *feats,
                     int *n, long *nogeo) {
  int seen = 0;
  cJSON *f;
  cJSON_ArrayForEach(f, feats) {
    seen++;
    cJSON *p = cJSON_GetObjectItem(f, "properties");
    cJSON *g = cJSON_GetObjectItem(f, "geometry");
    cJSON *co = g ? cJSON_GetObjectItem(g, "coordinates") : NULL;
    double lon = NAN, lat = NAN;
    if (cJSON_IsArray(co) && cJSON_GetArraySize(co) >= 2) {
      cJSON *a = cJSON_GetArrayItem(co, 0), *b = cJSON_GetArrayItem(co, 1);
      if (cJSON_IsNumber(a) && cJSON_IsNumber(b)) { lon = a->valuedouble; lat = b->valuedouble; }
    }
    if (!p || !camw_geo_ok(lat, lon)) { (*nogeo)++; continue; }
    const char *cid = jo_sv(p, "CAMERA_ID");
    const char *place = jo_sv(p, "DESCRIPTION");
    const char *towards = jo_sv(p, "ORIENTATION_DESCRIPTION");
    const char *road = jo_sv(p, "ROAD_NUMBER");
    char rl[48]; road_label(road, rl, sizeof rl);
    char name[320];
    if (place && towards && strcmp(place, towards) != 0)
      snprintf(name, sizeof name, "%s, towards %s", place, towards);
    else if (place) snprintf(name, sizeof name, "%s", place);
    else if (towards) snprintf(name, sizeof name, "%s", towards);
    else snprintf(name, sizeof name, "Road camera %s", cid ? cid : "");
    cam_kv more[8] = {
      { .k = "road_number", .sv = road },
      { .k = "road", .sv = rl[0] ? rl : NULL },
      { .k = "orientation", .sv = towards },
      { .k = "still_image_availability", .sv = jo_sv(p, "STATUS_STILL_IMAGE_AVAILABILITY") },
      { .k = "still_image_format", .sv = jo_sv(p, "STILL_IMAGE_FORMAT") },
      { .k = "weather_link", .sv = jo_sv(p, "STILL_IMAGE_URL_DESCRIPTION") },
      { .k = "record_id", .sv = jo_sv(p, "RECORD_ID") },
      { .k = "last_update_time", .sv = jo_sv(p, "LAST_UPDATE_TIME") },
    };
    const char *still = jo_sv(p, "STILL_IMAGE_URL");
    camw_cam c = {
      .lat = lat, .lon = lon, .name = name, .camera_type = "traffic",
      .country = "NO", .url = still, .image_url = still,
      .operator_ = "Statens vegvesen", .region = "norway", .camera_id = cid,
      .geo_provenance = "operator-published", .geo_precision = "exact",
      .more = more, .nmore = 8,
    };
    if (camw_upsert(ctx, sink, "vegvesen_no", &c) >= 0) (*n)++;
  }
  return seen;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  int n = 0; long nogeo = 0;
  long offset = 0, matched = -1;
  for (int page = 0; page < 1000; page++) {
    char url[512];
    if (offset == 0) snprintf(url, sizeof url, "%s", SVV_BASE);
    else snprintf(url, sizeof url, "%s&startIndex=%ld", SVV_BASE, offset);
    cJSON *doc = feed_get_json(ctx->http, url, 60000);
    cJSON *feats = doc ? cJSON_GetObjectItem(doc, "features") : NULL;
    if (!cJSON_IsArray(feats)) {
      char st[96]; camw_last_status(st, sizeof st);
      cJSON_Delete(doc);
      if (offset == 0) {
        fprintf(stderr, "[%s] fetch failed: %s\n", SVV_ID, st);
        return -1;
      }
      /* a later page failed: what was read stays, the rest is disclosed */
      jo_truncation_notice(sink, SVV_ID, SVV_BASE, n, matched, st,
                           "re-run; the WFS answered the first page");
      break;
    }
    cJSON *nm = cJSON_GetObjectItem(doc, "numberMatched");
    if (cJSON_IsNumber(nm)) matched = (long)nm->valuedouble;
    int got = emit_page(ctx, sink, feats, &n, &nogeo);
    cJSON_Delete(doc);
    offset += got;
    if (got == 0 || matched < 0 || offset >= matched) break;
  }
  camw_skipped(sink, SVV_ID, SVV_BASE, n, nogeo,
               "WFS features without a point geometry");
  fprintf(stderr, "[%s] upserted %d cameras of %ld matched (%ld without position)\n",
          SVV_ID, n, matched, nogeo);
  return 0;
}

static const source_def cam_world_vegvesen_no_def = {
  .id = SVV_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: Statens vegvesen road cameras (NO)",
  .layer = "cameras", .category = "infrastructure", .type = "api",
  .update_interval_sec = 1800, .run = run,
  .url = SVV_BASE,
  .description = "Every Norwegian Public Roads Administration road camera from "
                 "its DATEX CCTV WFS layer: camera id, place, viewing direction, "
                 "road number, still-image URL and availability status.",
  .free_tier = 1,
};
REGISTER_SOURCE(cam_world_vegvesen_no_def)
