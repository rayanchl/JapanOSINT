/* cam_world_algo.c — Alabama DOT's ALGO Traffic cameras (OSIRIS region
 * `alabama`; stale clone server/src/world/cameras/regions/alabama.js; OSIRIS
 * is MIT, see server/src/world/OSIRIS-LICENSE.txt).
 *
 *   https://api.algotraffic.com/v4.0/Cameras
 *
 * a keyless JSON list (OSIRIS measured ~650 cameras): {id, accessLevel,
 * snapshotImageUrl, location{latitude, longitude, displayRouteDesignator,
 * displayCrossStreet, direction, city, county}, ...}. OSIRIS kept
 * accessLevel == "Public" only; here every camera with a position is emitted
 * and accessLevel is carried as data.
 *
 * MEASURED 2026-12-09 from the build host: HTTP 403 with an Imperva/Incapsula
 * "Request unsuccessful" page for all five agents of core/host_agents.def's
 * ladder (engine, NOCOLLECTOR, CONTACT, COMPAT, BROWSER) — a WAF refusal of
 * this vantage, not an agent the host prefers. Kept and listed in
 * docs/down-sources.tsv (rule 1b); the parse follows OSIRIS's field mapping
 * and has not yet run against a live body. */
#include "cam_world_am.inc"
#include "lib/feedlib.h"

static const char *ALGO_URL = "https://api.algotraffic.com/v4.0/Cameras";

static int run(const source_ctx *ctx, intel_sink *sink) {
  feed_last_json_status_reset();
  cJSON *j = feed_get_json(ctx->http, ALGO_URL, 60000);
  if (!cJSON_IsArray(j)) {
    long st = j ? 200 : feed_last_json_status();
    char why[96];
    if (j) snprintf(why, sizeof why, "JSON that is not a list of cameras");
    else feed_status_describe(st, why, sizeof why);
    cw_tenant_failure(sink, ctx->source_id, "alabama", "api.algotraffic.com",
                      ALGO_URL, st, why);
    cJSON_Delete(j);
    return -1;
  }
  int returned = 0, stored = 0, unplaced = 0;
  const cJSON *c;
  cJSON_ArrayForEach(c, j) {
    returned++;
    const cJSON *loc = cJSON_GetObjectItemCaseSensitive(c, "location");
    double idn, lat, lon;
    if (!cw_jn(c, "id", &idn) || !cw_jn(loc, "latitude", &lat) ||
        !cw_jn(loc, "longitude", &lon) || !cw_ll_ok(lat, lon)) {
      unplaced++; continue;
    }
    char id[32];
    snprintf(id, sizeof id, "%.0f", idn);
    const char *img = cw_js(c, "snapshotImageUrl");
    const char *route = cw_js(loc, "displayRouteDesignator");
    const char *cross = cw_js(loc, "displayCrossStreet");
    char name[300];
    if (route && cross && strcmp(cross, "Unknown") != 0)
      snprintf(name, sizeof name, "%s at %s", route, cross);
    else snprintf(name, sizeof name, "%s", route ? route : "");
    char link[600];
    if (img && strncmp(img, "http", 4) == 0) snprintf(link, sizeof link, "%s", img);
    else snprintf(link, sizeof link, "https://algotraffic.com/#camera-%s", id);
    cam_kv ex[CW_MAX_EXTRA];
    int ne = 0;
    cw_str(ex, &ne, "url", link);               /* MUST be first */
    cw_str(ex, &ne, "image_url", img);
    cw_str(ex, &ne, "snapshot_url", img);
    cw_str(ex, &ne, "operator", "Alabama DOT (ALGO Traffic)");
    cw_str(ex, &ne, "access_level", cw_js(c, "accessLevel"));
    cw_str(ex, &ne, "direction", cw_js(loc, "direction"));
    cw_str(ex, &ne, "city", cw_js(loc, "city"));
    cw_str(ex, &ne, "county", cw_js(loc, "county"));
    cw_str(ex, &ne, "region", "alabama");
    cw_str(ex, &ne, "upstream_id", id);
    cw_str(ex, &ne, "geo_provenance", "operator-coordinates");
    cw_str(ex, &ne, "geo_precision", "exact");
    stored += cw_upsert(ctx, sink, lat, lon, name, "traffic", "world-algo",
                        "US", ex, ne, c, NULL);
  }
  cJSON_Delete(j);
  cw_unplaced_notice(sink, ctx->source_id, "algo", returned, stored, unplaced,
                     "camera without id or a usable location");
  fprintf(stderr, "[%s] %d stored of %d\n", ctx->source_id, stored, returned);
  return 0;
}

static const source_def cam_world_algo_def = {
  .id = "cam-world-algo", .collector = "camera-discovery",
  .name = "Alabama DOT ALGO Traffic cameras",
  .update_interval_sec = 3600, .run = run,
  .kind = SOURCE_KIND_FEED,
  .category = "infrastructure", .type = "api",
  .url = "https://api.algotraffic.com/v4.0/Cameras",
  .description = "Every camera in ALDOT's ALGO Traffic camera API: route, "
                 "cross street, direction, city/county, access level, "
                 "position and snapshot image.",
  .layer = "cameras", .free_tier = 1,
};
REGISTER_SOURCE(cam_world_algo_def)
