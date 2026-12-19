/* cam_world_wsdot.c — WSDOT's travel-center camera list (the WSDOT half of
 * OSIRIS region `us-west`; stale clone server/src/world/cameras/regions/
 * wsdot.js; OSIRIS is MIT, see server/src/world/OSIRIS-LICENSE.txt).
 *
 *   https://data.wsdot.wa.gov/travelcenter/Cameras.json
 *
 * An Esri-JSON FeatureSet in Web Mercator (wkid 102100) — positions are
 * converted to WGS84 exactly as OSIRIS's fromWebMercator — with
 * {CameraID, CameraTitle, CompassDirection, ImageURL} per camera. The body is
 * Windows-1252; the parser reads it byte for byte.
 *
 * The other half of `us-west`, Caltrans' CCTV FeatureServer layer, is already
 * read by vsrc13_us_state_1.c (same endpoint), so it is not read again here.
 *
 * OSIRIS kept only images on images.wsdot.wa.gov inside a Washington box; the
 * file also lists neighbouring agencies' cameras (ODOT TripCheck, DriveBC,
 * ITD). All are emitted here, the image host carried as data. */
#include "cam_world_am.inc"
#include "lib/feedlib.h"
#include <math.h>

static const char *WSDOT_URL =
  "https://data.wsdot.wa.gov/travelcenter/Cameras.json";

static int run(const source_ctx *ctx, intel_sink *sink) {
  feed_last_json_status_reset();
  cJSON *j = feed_get_json(ctx->http, WSDOT_URL, 90000);
  const cJSON *feats = j ? cJSON_GetObjectItemCaseSensitive(j, "features") : NULL;
  if (!cJSON_IsArray(feats)) {
    long st = j ? 200 : feed_last_json_status();
    char why[96];
    if (j) snprintf(why, sizeof why, "JSON without features");
    else feed_status_describe(st, why, sizeof why);
    cw_tenant_failure(sink, ctx->source_id, "us-west", "data.wsdot.wa.gov",
                      WSDOT_URL, st, why);
    cJSON_Delete(j);
    return -1;
  }
  const double R = 6378137.0;
  int returned = 0, stored = 0, unplaced = 0;
  const cJSON *f;
  cJSON_ArrayForEach(f, feats) {
    returned++;
    const cJSON *a = cJSON_GetObjectItemCaseSensitive(f, "attributes");
    const cJSON *g = cJSON_GetObjectItemCaseSensitive(f, "geometry");
    double x, y, idn;
    if (!a || !cw_jn(g, "x", &x) || !cw_jn(g, "y", &y) ||
        !cw_jn(a, "CameraID", &idn)) { unplaced++; continue; }
    double lon = x / R * (180.0 / M_PI);
    double lat = (2.0 * atan(exp(y / R)) - M_PI / 2.0) * (180.0 / M_PI);
    if (!cw_ll_ok(lat, lon)) { unplaced++; continue; }
    char id[32];
    snprintf(id, sizeof id, "%.0f", idn);
    const char *img = cw_js(a, "ImageURL");
    char link[700];
    /* keyed on CameraID, not the still: two cameras can share one still */
    snprintf(link, sizeof link, "https://wsdot.com/travel/real-time/map/#camera-%s", id);
    cam_kv ex[CW_MAX_EXTRA];
    int ne = 0;
    cw_str(ex, &ne, "url", link);               /* MUST be first */
    cw_str(ex, &ne, "image_url", img);
    cw_str(ex, &ne, "snapshot_url", img);
    cw_str(ex, &ne, "operator", "Washington State DOT");
    cw_str(ex, &ne, "direction", cw_js(a, "CompassDirection"));
    cw_str(ex, &ne, "region", "us-west");
    cw_str(ex, &ne, "upstream_id", id);
    cw_str(ex, &ne, "geo_provenance", "operator-web-mercator");
    cw_str(ex, &ne, "geo_precision", "exact");
    stored += cw_upsert(ctx, sink, lat, lon, cw_js(a, "CameraTitle"),
                        "traffic", "world-wsdot", "US", ex, ne, f, NULL);
  }
  cJSON_Delete(j);
  cw_unplaced_notice(sink, ctx->source_id, "wsdot", returned, stored, unplaced,
                     "camera without CameraID or a usable x/y");
  fprintf(stderr, "[%s] %d stored of %d\n", ctx->source_id, stored, returned);
  return 0;
}

static const source_def cam_world_wsdot_def = {
  .id = "cam-world-wsdot", .collector = "camera-discovery",
  .name = "WSDOT traffic cameras",
  .update_interval_sec = 1800, .run = run,
  .kind = SOURCE_KIND_FEED,
  .category = "infrastructure", .type = "api",
  .url = "https://data.wsdot.wa.gov/travelcenter/Cameras.json",
  .description = "Every camera in WSDOT's travel-center camera list "
                 "(Washington State DOT plus the neighbouring agencies' "
                 "cameras it carries): title, compass direction, still image.",
  .layer = "cameras", .free_tier = 1,
};
REGISTER_SOURCE(cam_world_wsdot_def)
