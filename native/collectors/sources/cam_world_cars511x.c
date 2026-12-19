/* cam_world_cars511x.c — every camera of the CARS program's "511x" sites
 * (rule 5: one platform, one source, a tenant table).
 *
 * Port of the OSIRIS world-CCTV regions minnesota, colorado and new-york
 * (stale clone server/src/world/cameras/regions/cars511x.js; OSIRIS is MIT,
 * see server/src/world/OSIRIS-LICENSE.txt).
 *
 * MnDOT's 511mn.org, CDOT's COtrip and NYSDOT's 511NY moved to the 511x app,
 * whose map reads every camera from one keyless GeoJSON per state:
 *     https://api-511x-<code>.carsprogram.org/cameras/map-features
 * Each feature is a SITE: properties {id,name,tooltip,public,route,location,
 * cameraOwner,lastUpdated,views[{name,type WMP|STILL_IMAGE,url,
 * videoPreviewUrl,imageTimestamp,broken}]}.
 *
 * Differences from OSIRIS, toward keeping data (rule 2): OSIRIS dropped
 * non-public sites, broken views, stale stills, NYC DOT's nyctmc.org views
 * ("does not answer our server") and four Ontario routes NY's file carries;
 * here every site with a position is emitted, every view listed with its own
 * flags (broken, image_timestamp). The live stream chosen for `stream_url`
 * is the first non-broken WMP view whose url is an https .m3u8. */
#include "cam_world_am.inc"
#include "lib/feedlib.h"

typedef struct { const char *code, *region, *operator_; } x_tenant;

static const x_tenant TENANTS[] = {
  { "mn",     "minnesota", "Minnesota DOT (511MN)" },
  { "co",     "colorado",  "Colorado DOT (COtrip)" },
  { "nysdot", "new-york",  "New York State DOT (511NY)" },
};
#define N_TENANTS ((int)(sizeof TENANTS / sizeof TENANTS[0]))

static const char *const SITE[] = {
  "https://511mn.org", "https://www.cotrip.org", "https://511ny.org" };

static int is_https(const char *u) { return u && strncmp(u, "https://", 8) == 0; }
static int ends_m3u8(const char *u) {
  const char *q = u ? strstr(u, ".m3u8") : NULL;
  return q && (q[5] == 0 || q[5] == '?');
}

static int emit_site(const source_ctx *ctx, intel_sink *sink,
                     const x_tenant *t, int ti, const cJSON *f) {
  const cJSON *p = cJSON_GetObjectItemCaseSensitive(f, "properties");
  const cJSON *g = cJSON_GetObjectItemCaseSensitive(f, "geometry");
  const cJSON *co = cJSON_GetObjectItemCaseSensitive(g, "coordinates");
  const cJSON *jx = cJSON_GetArrayItem(co, 0), *jy = cJSON_GetArrayItem(co, 1);
  double idn;
  if (!p || !cw_jn(p, "id", &idn) || !cJSON_IsNumber(jx) || !cJSON_IsNumber(jy)
      || !cw_ll_ok(jy->valuedouble, jx->valuedouble)) return -1;
  double lat = jy->valuedouble, lon = jx->valuedouble;
  char id[32];
  snprintf(id, sizeof id, "%.0f", idn);

  cJSON *views = cJSON_CreateArray();
  char still[600] = "", stream[600] = "", any_still[600] = "";
  int nv = 0;
  const cJSON *v;
  cJSON_ArrayForEach(v, cJSON_GetObjectItemCaseSensitive(p, "views")) {
    const char *vt = cw_js(v, "type");
    const char *vu = cw_js(v, "url");
    const char *pv = cw_js(v, "videoPreviewUrl");
    int broken = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(v, "broken"));
    int live = vt && strcmp(vt, "WMP") == 0 && is_https(vu) && ends_m3u8(vu);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "id", nv);
    const char *vn = cw_js(v, "name");
    if (vn) cJSON_AddStringToObject(o, "label", vn);
    if (vt) cJSON_AddStringToObject(o, "view_type", vt);
    if (live) {
      cJSON_AddStringToObject(o, "stream_url", vu);
      if (is_https(pv)) cJSON_AddStringToObject(o, "image_url", pv);
    } else if (is_https(vu)) {
      cJSON_AddStringToObject(o, "image_url", vu);
    }
    double ts;
    if (cw_jn(v, "imageTimestamp", &ts)) cJSON_AddNumberToObject(o, "image_timestamp", ts);
    cJSON_AddBoolToObject(o, "broken", broken);
    cJSON_AddItemToArray(views, o);
    if (!broken && live && !stream[0]) {
      snprintf(stream, sizeof stream, "%s", vu);
      if (is_https(pv)) snprintf(still, sizeof still, "%s", pv);
    }
    if (!broken && !live && is_https(vu) && !any_still[0])
      snprintf(any_still, sizeof any_still, "%s", vu);
    nv++;
  }
  if (!still[0] && any_still[0]) snprintf(still, sizeof still, "%s", any_still);

  /* No per-camera page is published. The link is the state's map with the
   * upstream id as a fragment the site ignores: keyed on the id, not on the
   * stream or still, because two records can share one stream (a stream-keyed
   * link collapsed them onto one uid). The stream and still stay below. */
  char page[700];
  snprintf(page, sizeof page, "%s/#camera-%s", SITE[ti], id);
  const cJSON *loc = cJSON_GetObjectItemCaseSensitive(p, "location");
  cam_kv ex[CW_MAX_EXTRA];
  int ne = 0;
  cw_str(ex, &ne, "url", page);                 /* MUST be first */
  cw_str(ex, &ne, "image_url", still);
  cw_str(ex, &ne, "snapshot_url", still);
  cw_str(ex, &ne, "stream_url", stream);
  if (stream[0]) cw_str(ex, &ne, "stream_type", "hls");
  cw_str(ex, &ne, "operator", t->operator_);
  cw_str(ex, &ne, "camera_owner", cw_js(p, "cameraOwner"));
  cw_str(ex, &ne, "route", cw_js(p, "route"));
  cw_str(ex, &ne, "city_reference", cw_js(loc, "cityReference"));
  cw_str(ex, &ne, "region", t->region);
  cw_str(ex, &ne, "platform", "cars-511x");
  cw_str(ex, &ne, "upstream_id", id);
  cw_num(ex, &ne, "view_count", nv);
  const cJSON *pub = cJSON_GetObjectItemCaseSensitive(p, "public");
  if (pub) cw_bool(ex, &ne, "public", !cJSON_IsFalse(pub));
  cw_str(ex, &ne, "geo_provenance", "operator-geometry");
  cw_str(ex, &ne, "geo_precision", "exact");
  return cw_upsert(ctx, sink, lat, lon, cw_js(p, "name"), "traffic",
                   "world-cars-511x", "US", ex, ne, f, views);
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  int ok = 0, total = 0;
  for (int i = 0; i < N_TENANTS; i++) {
    if (ctx->cancel && *ctx->cancel) break;
    const x_tenant *t = &TENANTS[i];
    char url[200];
    snprintf(url, sizeof url,
             "https://api-511x-%s.carsprogram.org/cameras/map-features", t->code);
    feed_last_json_status_reset();
    cJSON *j = feed_get_json(ctx->http, url, 90000);
    const cJSON *feats = j ? cJSON_GetObjectItemCaseSensitive(j, "features") : NULL;
    if (!cJSON_IsArray(feats)) {
      long st = j ? 200 : feed_last_json_status();
      char why[96];
      if (j) snprintf(why, sizeof why, "JSON without a features array");
      else feed_status_describe(st, why, sizeof why);
      cw_tenant_failure(sink, ctx->source_id, t->region, t->code, url, st, why);
      cJSON_Delete(j);
      continue;
    }
    ok++;
    int returned = 0, stored = 0, unplaced = 0;
    const cJSON *f;
    cJSON_ArrayForEach(f, feats) {
      returned++;
      int r = emit_site(ctx, sink, t, i, f);
      if (r < 0) unplaced++; else stored += r;
    }
    cJSON_Delete(j);
    cw_unplaced_notice(sink, ctx->source_id, t->code, returned, stored,
                       unplaced, "site without an id or a usable point");
    fprintf(stderr, "[%s] %s: %d stored of %d\n", ctx->source_id, t->code,
            stored, returned);
    total += stored;
  }
  fprintf(stderr, "[%s] %d of %d tenants read, %d cameras\n", ctx->source_id,
          ok, N_TENANTS, total);
  return ok ? 0 : -1;
}

static const source_def cam_world_cars511x_def = {
  .id = "cam-world-cars511x", .collector = "camera-discovery",
  .name = "CARS 511x traffic cameras (MN, CO, NY)",
  .update_interval_sec = 1800, .run = run,
  .kind = SOURCE_KIND_FEED,
  .category = "infrastructure", .type = "api",
  .url = "https://api-511x-mn.carsprogram.org/cameras/map-features",
  .description = "Every camera site the CARS program's 511x apps for "
                 "Minnesota (511MN), Colorado (COtrip) and New York (511NY) "
                 "publish in their keyless cameras/map-features GeoJSON, with "
                 "every view: live HLS streams, preview and still images, "
                 "broken flags and image timestamps.",
  .layer = "cameras", .free_tier = 1,
};
REGISTER_SOURCE(cam_world_cars511x_def)
