/* cam_world_edmonton.c — City of Edmonton traffic cameras (OSIRIS region
 * `edmonton`; stale clone server/src/world/cameras/regions/edmonton.js;
 * OSIRIS is MIT, see server/src/world/OSIRIS-LICENSE.txt).
 *
 *   POST https://edmontontrafficcam.com/Default.aspx/GetCameras  body {}
 *
 * An ASP.NET page method: {d:[{Code, PrimaryRoad, SecondaryRoad, Latitude,
 * Longitude, Status, StatusComment, MMSUrl, Forge, StreamCode, ...}]}. The
 * site's own player opens https://{MMSUrl}/{Forge}/public/hls/{StreamCode}.m3u8
 * — every part of that address is a field of the record, so the stream URL is
 * assembled from the record, not guessed. OSIRIS dropped offline cameras;
 * here they are emitted with Status/StatusComment as data. */
#include "cam_world_am.inc"
#include "lib/feedlib.h"

static const char *EDM_URL = "https://edmontontrafficcam.com/Default.aspx/GetCameras";

static int safe_tok(const char *s) {
  if (!s || !*s) return 0;
  for (; *s; s++)
    if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') ||
          (*s >= '0' && *s <= '9') || *s == '-' || *s == '_' || *s == '.'))
      return 0;
  return 1;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  static const char *const H[] = {
    "Content-Type: application/json; charset=utf-8", "Accept: application/json", NULL };
  feed_last_json_status_reset();
  cJSON *j = feed_post_json(ctx->http, EDM_URL, "{}", H, 60000);
  const cJSON *rows = j ? cJSON_GetObjectItemCaseSensitive(j, "d") : NULL;
  if (!cJSON_IsArray(rows)) {
    long st = j ? 200 : feed_last_json_status();
    char why[96];
    if (j) snprintf(why, sizeof why, "JSON without d[]");
    else feed_status_describe(st, why, sizeof why);
    cw_tenant_failure(sink, ctx->source_id, "edmonton", "edmontontrafficcam.com",
                      EDM_URL, st, why);
    cJSON_Delete(j);
    return -1;
  }
  int returned = 0, stored = 0, unplaced = 0;
  const cJSON *r;
  cJSON_ArrayForEach(r, rows) {
    returned++;
    double lat, lon, code, forge;
    if (!cw_jn(r, "Code", &code) || !cw_jn(r, "Latitude", &lat) ||
        !cw_jn(r, "Longitude", &lon) || !cw_ll_ok(lat, lon)) {
      unplaced++; continue;
    }
    const char *host = cw_js(r, "MMSUrl"), *sc = cw_js(r, "StreamCode");
    char stream[400] = "";
    if (safe_tok(host) && safe_tok(sc) && cw_jn(r, "Forge", &forge))
      snprintf(stream, sizeof stream, "https://%s/%.0f/public/hls/%s.m3u8",
               host, forge, sc);
    const char *p1 = cw_js(r, "PrimaryRoad"), *p2 = cw_js(r, "SecondaryRoad");
    char name[300];
    if (p1 && *p1 && p2 && *p2) snprintf(name, sizeof name, "%s & %s", p1, p2);
    else snprintf(name, sizeof name, "%s", (p1 && *p1) ? p1 : (p2 ? p2 : ""));
    char id[32];
    snprintf(id, sizeof id, "%.0f", code);
    char link[500];
    if (stream[0]) snprintf(link, sizeof link, "%s", stream);
    else snprintf(link, sizeof link, "https://edmontontrafficcam.com/#camera-%s", id);
    cam_kv ex[CW_MAX_EXTRA];
    int ne = 0;
    cw_str(ex, &ne, "url", link);               /* MUST be first */
    cw_str(ex, &ne, "stream_url", stream);
    if (stream[0]) cw_str(ex, &ne, "stream_type", "hls");
    cw_str(ex, &ne, "operator", "City of Edmonton");
    cw_str(ex, &ne, "status", cw_js(r, "Status"));
    cw_str(ex, &ne, "status_comment", cw_js(r, "StatusComment"));
    cw_str(ex, &ne, "region", "edmonton");
    cw_str(ex, &ne, "upstream_id", id);
    cw_str(ex, &ne, "geo_provenance", "operator-coordinates");
    cw_str(ex, &ne, "geo_precision", "exact");
    stored += cw_upsert(ctx, sink, lat, lon, name, "traffic", "world-edmonton",
                        "CA", ex, ne, r, NULL);
  }
  cJSON_Delete(j);
  cw_unplaced_notice(sink, ctx->source_id, "edmonton", returned, stored,
                     unplaced, "camera without Code or a usable position");
  fprintf(stderr, "[%s] %d stored of %d\n", ctx->source_id, stored, returned);
  return 0;
}

static const source_def cam_world_edmonton_def = {
  .id = "cam-world-edmonton", .collector = "camera-discovery",
  .name = "City of Edmonton traffic cameras",
  .update_interval_sec = 3600, .run = run,
  .kind = SOURCE_KIND_FEED,
  .category = "infrastructure", .type = "api",
  .url = "https://edmontontrafficcam.com/Default.aspx/GetCameras",
  .description = "Every camera the City of Edmonton's traffic-camera site "
                 "lists: roads, position, online status and its live HLS "
                 "stream.",
  .layer = "cameras", .free_tier = 1,
};
REGISTER_SOURCE(cam_world_edmonton_def)
