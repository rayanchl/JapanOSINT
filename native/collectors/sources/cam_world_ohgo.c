/* cam_world_ohgo.c — Ohio DOT's OHGO camera sites (OSIRIS region `ohio`;
 * stale clone server/src/world/cameras/regions/ohio.js; OSIRIS is MIT, see
 * server/src/world/OSIRIS-LICENSE.txt).
 *
 *   https://api.ohgo.com/roadmarkers/cameras?pointData=<json bbox>
 *
 * is the keyless endpoint the ohgo.com map reads (the documented
 * publicapi.ohgo.com/api/v1/cameras, read by hp3b31_survcam.c, wants a key).
 * One window over Ohio padded a degree each side returns every site; each
 * site has Cameras[] views {Direction, SmallURL, LargeURL}. Every site with a
 * position is emitted with every view (OSIRIS kept one image and dropped
 * sites whose image was not on itscameras.dot.state.oh.us). */
#include "cam_world_am.inc"
#include "lib/feedlib.h"

/* {"lowLongitude":-86,"highLongitude":-79.3,"lowLatitude":37.2,
 *  "highLatitude":43.4,"routeDirection":"","routeName":""} */
static const char *OHGO_URL =
  "https://api.ohgo.com/roadmarkers/cameras?pointData="
  "%7B%22lowLongitude%22%3A-86%2C%22highLongitude%22%3A-79.3%2C"
  "%22lowLatitude%22%3A37.2%2C%22highLatitude%22%3A43.4%2C"
  "%22routeDirection%22%3A%22%22%2C%22routeName%22%3A%22%22%7D";

static int run(const source_ctx *ctx, intel_sink *sink) {
  feed_last_json_status_reset();
  cJSON *j = feed_get_json(ctx->http, OHGO_URL, 90000);
  if (!cJSON_IsArray(j)) {
    long st = j ? 200 : feed_last_json_status();
    char why[96];
    if (j) snprintf(why, sizeof why, "JSON that is not a list of sites");
    else feed_status_describe(st, why, sizeof why);
    cw_tenant_failure(sink, ctx->source_id, "ohio", "api.ohgo.com", OHGO_URL, st, why);
    cJSON_Delete(j);
    return -1;
  }
  int returned = 0, stored = 0, unplaced = 0;
  const cJSON *s;
  cJSON_ArrayForEach(s, j) {
    returned++;
    const char *id = cw_js(s, "Id");
    double lat, lon;
    if (!id || !cw_jn(s, "Latitude", &lat) || !cw_jn(s, "Longitude", &lon) ||
        !cw_ll_ok(lat, lon)) { unplaced++; continue; }
    cJSON *views = cJSON_CreateArray();
    char first[600] = "";
    int nv = 0;
    const cJSON *c;
    cJSON_ArrayForEach(c, cJSON_GetObjectItemCaseSensitive(s, "Cameras")) {
      const char *lg = cw_js(c, "LargeURL");
      const char *sm = cw_js(c, "SmallURL");
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", nv);
      const char *dir = cw_js(c, "Direction");
      if (dir) cJSON_AddStringToObject(o, "label", dir);
      if (lg) cJSON_AddStringToObject(o, "image_url", lg);
      if (sm) cJSON_AddStringToObject(o, "thumbnail_url", sm);
      cJSON_AddItemToArray(views, o);
      if (!first[0] && lg) snprintf(first, sizeof first, "%s", lg);
      nv++;
    }
    char link[700];
    if (first[0]) snprintf(link, sizeof link, "%s", first);
    else snprintf(link, sizeof link, "https://ohgo.com/#camera-%s", id);
    cam_kv ex[CW_MAX_EXTRA];
    int ne = 0;
    cw_str(ex, &ne, "url", link);               /* MUST be first */
    cw_str(ex, &ne, "image_url", first);
    cw_str(ex, &ne, "snapshot_url", first);
    cw_str(ex, &ne, "operator", "Ohio DOT (OHGO)");
    cw_str(ex, &ne, "provider", cw_js(s, "Provider"));
    cw_str(ex, &ne, "region", "ohio");
    cw_str(ex, &ne, "upstream_id", id);
    cw_num(ex, &ne, "view_count", nv);
    cw_str(ex, &ne, "geo_provenance", "operator-coordinates");
    cw_str(ex, &ne, "geo_precision", "exact");
    stored += cw_upsert(ctx, sink, lat, lon, cw_js(s, "Location"), "traffic",
                        "world-ohgo", "US", ex, ne, s, views);
  }
  cJSON_Delete(j);
  cw_unplaced_notice(sink, ctx->source_id, "ohgo", returned, stored, unplaced,
                     "site without an Id or a usable position");
  fprintf(stderr, "[%s] %d stored of %d\n", ctx->source_id, stored, returned);
  return 0;
}

static const source_def cam_world_ohgo_def = {
  .id = "cam-world-ohgo", .collector = "camera-discovery",
  .name = "Ohio DOT OHGO traffic cameras",
  .update_interval_sec = 1800, .run = run,
  .kind = SOURCE_KIND_FEED,
  .category = "infrastructure", .type = "api",
  .url = "https://api.ohgo.com/roadmarkers/cameras",
  .description = "Every camera site on Ohio DOT's OHGO map (keyless "
                 "roadmarkers endpoint, one statewide window): position, "
                 "location text and each direction's large and small still.",
  .layer = "cameras", .free_tier = 1,
};
REGISTER_SOURCE(cam_world_ohgo_def)
