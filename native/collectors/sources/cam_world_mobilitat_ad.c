/* cam_world_mobilitat_ad.c — Mobilitat road cameras (Andorra).
 *
 * OSIRIS region 'andorra' (src/app/api/cctv/andorra.ts, MIT): the camera list
 * the Govern d'Andorra's Mobilitat app reads — keyless JSON
 * {"success":true,"result":[{id,title,lat,lng,url_gif,category_id,…}]}, one
 * object per camera with its own coordinates and an animated-GIF loop of its
 * recent frames on imgs.mobilitat.ad.
 *
 * Endpoint: https://app.mobilitat.ad/api/v1/cameras (measured 2026-12-09:
 * 200, application/json).
 *
 * Differences from OSIRIS (rule 2): OSIRIS dropped cameras outside an Andorra
 * box and, after reading each GIF's date, those whose loop was not current.
 * Here every camera with a position is emitted; the loop URL is kept as
 * published (its `?t=` is the app's cache-buster and is stripped).
 *
 * Each camera -> camera_upsert(..., "mobilitat_ad"). */
#include "cam_world.inc"

#define AD_URL "https://app.mobilitat.ad/api/v1/cameras"
#define AD_ID  "cam-mobilitat-ad"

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
  cJSON *doc = feed_get_json(ctx->http, AD_URL, 30000);
  cJSON *rows = doc ? cJSON_GetObjectItem(doc, "result") : NULL;
  if (!cJSON_IsArray(rows)) {
    char st[96]; camw_last_status(st, sizeof st);
    fprintf(stderr, "[%s] fetch failed or no result list: %s\n", AD_ID, st);
    cJSON_Delete(doc);
    return -1;
  }
  int n = 0; long nogeo = 0;
  cJSON *r;
  cJSON_ArrayForEach(r, rows) {
    double lat = num_or_str(r, "lat"), lon = num_or_str(r, "lng");
    if (!camw_geo_ok(lat, lon)) { nogeo++; continue; }
    char idb[24]; idb[0] = 0;
    cJSON *idv = cJSON_GetObjectItem(r, "id");
    if (cJSON_IsNumber(idv)) snprintf(idb, sizeof idb, "%.0f", idv->valuedouble);
    char gif[512]; gif[0] = 0;
    const char *g = jo_sv(r, "url_gif");
    if (g) {
      snprintf(gif, sizeof gif, "%s", g);
      char *q = strstr(gif, "?t=");
      if (q) *q = 0;
    }
    char catb[24]; catb[0] = 0;
    cJSON *cat = cJSON_GetObjectItem(r, "category_id");
    if (cJSON_IsNumber(cat)) snprintf(catb, sizeof catb, "%.0f", cat->valuedouble);
    const char *title = jo_sv(r, "title");
    char name[256];
    if (title) snprintf(name, sizeof name, "%s", title);
    else snprintf(name, sizeof name, "Andorra camera %s", idb);
    cam_kv more[2] = {
      { .k = "category_id", .sv = catb[0] ? catb : NULL },
      { .k = "image_format", .sv = gif[0] ? "animated-gif" : NULL },
    };
    camw_cam c = {
      .lat = lat, .lon = lon, .name = name, .camera_type = "traffic",
      .country = "AD", .url = gif[0] ? gif : NULL,
      .image_url = gif[0] ? gif : NULL,
      .operator_ = "Mobilitat, Govern d'Andorra", .region = "andorra",
      .camera_id = idb,
      .geo_provenance = "operator-published", .geo_precision = "exact",
      .more = more, .nmore = 2,
    };
    if (camw_upsert(ctx, sink, "mobilitat_ad", &c) >= 0) n++;
  }
  camw_skipped(sink, AD_ID, AD_URL, n, nogeo,
               "cameras the list gives without lat/lng");
  cJSON_Delete(doc);
  fprintf(stderr, "[%s] upserted %d cameras (%ld without position)\n", AD_ID, n,
          nogeo);
  return 0;
}

static const source_def cam_world_mobilitat_ad_def = {
  .id = AD_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: Mobilitat road cameras (AD)",
  .layer = "cameras", .category = "infrastructure", .type = "api",
  .update_interval_sec = 1800, .run = run,
  .url = AD_URL,
  .description = "Andorra's road cameras from the Govern d'Andorra Mobilitat "
                 "app: title with road and kilometre point, position and the "
                 "animated loop of recent frames.",
  .free_tier = 1,
};
REGISTER_SOURCE(cam_world_mobilitat_ad_def)
