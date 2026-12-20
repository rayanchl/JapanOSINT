/* cam_world_beaufort.c — Beaufort County, SC traffic cameras (OSIRIS region
 * `beaufort`; stale clone server/src/world/cameras/regions/beaufort.js;
 * OSIRIS is MIT, see server/src/world/OSIRIS-LICENSE.txt).
 *
 *   https://apps.beaufortcountysc.gov/traffic-cameras/js/getCamerasJSON.php
 *
 * {cameras:[{cameraID, cameraName, cameraDesc, imageURL ("jpeg01.jpg"), Lat,
 * Lon, display, meta}]}. imageURL is a bare file name; the county's camera
 * page loads it from its image bucket, https://s3.us-east-1.wasabisys.com/itms/
 * (the base OSIRIS read off that page), so the still is that base + the file
 * name the record gives. OSIRIS dropped display != 1 and stale stills; here
 * every camera with a position is emitted, `display` carried as data. */
#include "cam_world_am.inc"
#include "lib/feedlib.h"

static const char *BFT_URL =
  "https://apps.beaufortcountysc.gov/traffic-cameras/js/getCamerasJSON.php";
static const char *BFT_IMG = "https://s3.us-east-1.wasabisys.com/itms/";

static int safe_file(const char *s) {
  if (!s || !*s) return 0;
  for (; *s; s++)
    if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') ||
          (*s >= '0' && *s <= '9') || *s == '-' || *s == '_' || *s == '.'))
      return 0;
  return 1;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  feed_last_json_status_reset();
  cJSON *j = feed_get_json(ctx->http, BFT_URL, 60000);
  const cJSON *rows = j ? cJSON_GetObjectItemCaseSensitive(j, "cameras") : NULL;
  if (!cJSON_IsArray(rows)) {
    long st = j ? 200 : feed_last_json_status();
    char why[96];
    if (j) snprintf(why, sizeof why, "JSON without cameras[]");
    else feed_status_describe(st, why, sizeof why);
    cw_tenant_failure(sink, ctx->source_id, "beaufort",
                      "apps.beaufortcountysc.gov", BFT_URL, st, why);
    cJSON_Delete(j);
    return -1;
  }
  int returned = 0, stored = 0, unplaced = 0;
  const cJSON *r;
  cJSON_ArrayForEach(r, rows) {
    returned++;
    const char *id = cw_js(r, "cameraID");
    double lat, lon;
    if (!id || !cw_jn(r, "Lat", &lat) || !cw_jn(r, "Lon", &lon) ||
        !cw_ll_ok(lat, lon)) { unplaced++; continue; }
    const char *file = cw_js(r, "imageURL");
    char img[300] = "";
    if (safe_file(file)) snprintf(img, sizeof img, "%s%s", BFT_IMG, file);
    char link[400];
    if (img[0]) snprintf(link, sizeof link, "%s", img);
    else snprintf(link, sizeof link, "https://apps.beaufortcountysc.gov/traffic-cameras/#camera-%s", id);
    const char *name = cw_js(r, "cameraDesc");
    if (!name || !*name) name = cw_js(r, "cameraName");
    cam_kv ex[CW_MAX_EXTRA];
    int ne = 0;
    cw_str(ex, &ne, "url", link);               /* MUST be first */
    cw_str(ex, &ne, "image_url", img);
    cw_str(ex, &ne, "snapshot_url", img);
    cw_str(ex, &ne, "operator", "Beaufort County, SC");
    cw_str(ex, &ne, "display", cw_js(r, "display"));
    cw_str(ex, &ne, "region", "beaufort");
    cw_str(ex, &ne, "upstream_id", id);
    cw_str(ex, &ne, "geo_provenance", "operator-coordinates");
    cw_str(ex, &ne, "geo_precision", "exact");
    stored += cw_upsert(ctx, sink, lat, lon, name, "traffic", "world-beaufort",
                        "US", ex, ne, r, NULL);
  }
  cJSON_Delete(j);
  cw_unplaced_notice(sink, ctx->source_id, "beaufort", returned, stored,
                     unplaced, "camera without cameraID or a usable Lat/Lon");
  fprintf(stderr, "[%s] %d stored of %d\n", ctx->source_id, stored, returned);
  return 0;
}

static const source_def cam_world_beaufort_def = {
  .id = "cam-world-beaufort", .collector = "camera-discovery",
  .name = "Beaufort County SC traffic cameras",
  .update_interval_sec = 3600, .run = run,
  .kind = SOURCE_KIND_FEED,
  .category = "infrastructure", .type = "api",
  .url = "https://apps.beaufortcountysc.gov/traffic-cameras/js/getCamerasJSON.php",
  .description = "Every camera Beaufort County, South Carolina lists on its "
                 "traffic-camera page: description, position, display flag "
                 "and the current still.",
  .layer = "cameras", .free_tier = 1,
};
REGISTER_SOURCE(cam_world_beaufort_def)
