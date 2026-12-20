/* cam_world_puertorico.c — Puerto Rico highway cameras (Autoridad de
 * Carreteras y Transportación ITS; OSIRIS region `puerto-rico`; stale clone
 * server/src/world/cameras/regions/puertorico.js; OSIRIS is MIT, see
 * server/src/world/OSIRIS-LICENSE.txt).
 *
 *   POST https://its.act.pr.gov/en/Default.aspx/GetCctv   body {}
 *
 * An ASP.NET page method: {d:{Success, Cctv:[{Id, Name, LocationEn,
 * LocationEs, Latitude, Longitude, ImageUrl ("/images/cameras/<f>.jpg")}]}}.
 * The still is that path on its.act.pr.gov. OSIRIS dropped cameras whose
 * picture had not changed for an hour; here every camera with a position is
 * emitted. */
#include "cam_world_am.inc"
#include "lib/feedlib.h"

static const char *PR_URL = "https://its.act.pr.gov/en/Default.aspx/GetCctv";

static int run(const source_ctx *ctx, intel_sink *sink) {
  static const char *const H[] = {
    "Content-Type: application/json; charset=utf-8", "Accept: application/json", NULL };
  feed_last_json_status_reset();
  cJSON *j = feed_post_json(ctx->http, PR_URL, "{}", H, 60000);
  const cJSON *d = j ? cJSON_GetObjectItemCaseSensitive(j, "d") : NULL;
  const cJSON *rows = d ? cJSON_GetObjectItemCaseSensitive(d, "Cctv") : NULL;
  if (!cJSON_IsArray(rows)) {
    long st = j ? 200 : feed_last_json_status();
    char why[96];
    if (j) snprintf(why, sizeof why, "JSON without d.Cctv[]");
    else feed_status_describe(st, why, sizeof why);
    cw_tenant_failure(sink, ctx->source_id, "puerto-rico", "its.act.pr.gov",
                      PR_URL, st, why);
    cJSON_Delete(j);
    return -1;
  }
  int returned = 0, stored = 0, unplaced = 0;
  const cJSON *c;
  cJSON_ArrayForEach(c, rows) {
    returned++;
    double idn, lat, lon;
    if (!cw_jn(c, "Id", &idn) || !cw_jn(c, "Latitude", &lat) ||
        !cw_jn(c, "Longitude", &lon) || !cw_ll_ok(lat, lon)) {
      unplaced++; continue;
    }
    char id[32];
    snprintf(id, sizeof id, "%.0f", idn);
    const char *path = cw_js(c, "ImageUrl");
    char img[400] = "";
    if (path && *path == '/' && !strstr(path, ".."))
      snprintf(img, sizeof img, "https://its.act.pr.gov%s", path);
    char link[500];
    if (img[0]) snprintf(link, sizeof link, "%s", img);
    else snprintf(link, sizeof link, "https://its.act.pr.gov/en/Default.aspx#cctv-%s", id);
    const char *name = cw_js(c, "LocationEn");
    if (!name || !*name) name = cw_js(c, "Name");
    cam_kv ex[CW_MAX_EXTRA];
    int ne = 0;
    cw_str(ex, &ne, "url", link);               /* MUST be first */
    cw_str(ex, &ne, "image_url", img);
    cw_str(ex, &ne, "snapshot_url", img);
    cw_str(ex, &ne, "operator", "Autoridad de Carreteras y Transportacion (ACT)");
    cw_str(ex, &ne, "device_name", cw_js(c, "Name"));
    cw_str(ex, &ne, "location_es", cw_js(c, "LocationEs"));
    cw_str(ex, &ne, "region", "puerto-rico");
    cw_str(ex, &ne, "upstream_id", id);
    cw_str(ex, &ne, "geo_provenance", "operator-coordinates");
    cw_str(ex, &ne, "geo_precision", "exact");
    stored += cw_upsert(ctx, sink, lat, lon, name, "traffic",
                        "world-puertorico", "PR", ex, ne, c, NULL);
  }
  cJSON_Delete(j);
  cw_unplaced_notice(sink, ctx->source_id, "act-pr", returned, stored,
                     unplaced, "camera without Id or a usable position");
  fprintf(stderr, "[%s] %d stored of %d\n", ctx->source_id, stored, returned);
  return 0;
}

static const source_def cam_world_puertorico_def = {
  .id = "cam-world-puertorico", .collector = "camera-discovery",
  .name = "Puerto Rico ACT highway cameras",
  .update_interval_sec = 1800, .run = run,
  .kind = SOURCE_KIND_FEED,
  .category = "infrastructure", .type = "api",
  .url = "https://its.act.pr.gov/en/Default.aspx/GetCctv",
  .description = "Every camera the Puerto Rico highway authority's ITS map "
                 "lists (PR-18, PR-22, PR-26, PR-52, San Juan): device name, "
                 "English and Spanish location, position and current still.",
  .layer = "cameras", .free_tier = 1,
};
REGISTER_SOURCE(cam_world_puertorico_def)
