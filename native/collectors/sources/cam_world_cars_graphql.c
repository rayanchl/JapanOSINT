/* cam_world_cars_graphql.c — every camera of the CARS-program 511 sites that
 * serve their map from a keyless GraphQL API (rule 5: one platform, one source,
 * a tenant table).
 *
 * Port of the OSIRIS world-CCTV regions iowa, indiana, nebraska and kansas
 * (stale clone server/src/world/cameras/regions/iowa.js, indiana.js,
 * cars-graphql.js; OSIRIS is MIT, see server/src/world/OSIRIS-LICENSE.txt).
 *
 *   POST https://<host>/api/graphql
 *   mapFeaturesQuery(input:{north,south,east,west,zoom:16,
 *                           layerSlugs:["normalCameras"]})
 *
 * zoom 16 makes the server return cameras, not clusters; one query per state
 * answers every camera in the window. The window is the state's box padded by
 * a degree on every side so a camera near a border (KC Scout's, which straddle
 * the Kansas/Missouri line) is not cut off by our own rectangle.
 *
 * Differences from OSIRIS, all toward keeping data (rule 2): OSIRIS asked for
 * `views(limit: 1)`; this asks for every view (Iowa's RWIS sites carry up to
 * 8). Inactive cameras and cameras whose view is the "camera closed" icon are
 * emitted with their flags rather than dropped. OSIRIS synthesised Indiana's
 * HLS address from the poster file name; that address is not in the record,
 * so it is not invented here — only streams the record lists are used.
 *
 * The OSIRIS Ireland region (traffic.tii.ie, Transport Infrastructure
 * Ireland) runs this same API and is a tenant here (rule 5). */
#include "cam_world_am.inc"
#include "lib/feedlib.h"

typedef struct {
  const char *host, *region, *operator_, *cc;
  double n, s, e, w;
} gql_tenant;

static const gql_tenant TENANTS[] = {
  { "511ia.org",           "iowa",     "Iowa DOT",     "US", 44.6, 39.3, -89.1, -97.7 },
  { "511in.org",           "indiana",  "Indiana DOT",  "US", 42.9, 36.7, -83.6, -89.2 },
  { "new.511.nebraska.gov","nebraska", "Nebraska DOT", "US", 44.1, 38.9, -94.3, -105.1 },
  { "www.kandrive.gov",    "kansas",   "Kansas DOT",   "US", 41.1, 35.9, -93.5, -103.1 },
  { "traffic.tii.ie",      "ireland",  "Transport Infrastructure Ireland", "IE", 55.5, 51.3, -5.9, -10.7 },
};
#define N_TENANTS ((int)(sizeof TENANTS / sizeof TENANTS[0]))

static const char *QUERY =
  "query MapFeatures($input: MapFeaturesArgs!) { mapFeaturesQuery(input: $input) "
  "{ mapFeatures { title tooltip uri features { geometry } __typename "
  "... on Camera { active views { title category "
  "... on CameraView { url sources { type src } } } } } error { message } } }";

static int is_https(const char *u) { return u && strncmp(u, "https://", 8) == 0; }

static int ends_m3u8(const char *u) {
  const char *q = u ? strstr(u, ".m3u8") : NULL;
  return q && (q[5] == 0 || q[5] == '?');
}

static int run_tenant(const source_ctx *ctx, intel_sink *sink,
                      const gql_tenant *t) {
  cJSON *body = cJSON_CreateObject();
  cJSON_AddStringToObject(body, "query", QUERY);
  cJSON *vars = cJSON_AddObjectToObject(body, "variables");
  cJSON *in = cJSON_AddObjectToObject(vars, "input");
  cJSON_AddNumberToObject(in, "north", t->n);
  cJSON_AddNumberToObject(in, "south", t->s);
  cJSON_AddNumberToObject(in, "east", t->e);
  cJSON_AddNumberToObject(in, "west", t->w);
  cJSON_AddNumberToObject(in, "zoom", 16);
  cJSON *slugs = cJSON_AddArrayToObject(in, "layerSlugs");
  cJSON_AddItemToArray(slugs, cJSON_CreateString("normalCameras"));
  cJSON_AddNullToObject(in, "nonClusterableUris");
  char *bj = cJSON_PrintUnformatted(body);
  cJSON_Delete(body);

  char url[200];
  snprintf(url, sizeof url, "https://%s/api/graphql", t->host);
  static const char *const H[] = {
    "Content-Type: application/json", "Accept: application/json", NULL };
  feed_last_json_status_reset();
  cJSON *j = feed_post_json(ctx->http, url, bj ? bj : "{}", H, 60000);
  free(bj);
  if (!j) {
    long st = feed_last_json_status();
    char why[96];
    feed_status_describe(st, why, sizeof why);
    cw_tenant_failure(sink, ctx->source_id, t->region, t->host, url, st, why);
    return -1;
  }
  const cJSON *mfq = cJSON_GetObjectItemCaseSensitive(
      cJSON_GetObjectItemCaseSensitive(j, "data"), "mapFeaturesQuery");
  const cJSON *feats = cJSON_GetObjectItemCaseSensitive(mfq, "mapFeatures");
  if (!cJSON_IsArray(feats)) {
    const cJSON *err = cJSON_GetObjectItemCaseSensitive(mfq, "error");
    const char *msg = cw_js(err, "message");
    cw_tenant_failure(sink, ctx->source_id, t->region, t->host, url, 200,
                      msg ? msg : "HTTP 200 without data.mapFeaturesQuery.mapFeatures");
    cJSON_Delete(j);
    return -1;
  }
  int returned = 0, stored = 0, unplaced = 0;
  const cJSON *f;
  cJSON_ArrayForEach(f, feats) {
    const char *tn = cw_js(f, "__typename");
    if (!tn || strcmp(tn, "Camera") != 0) continue;   /* layer is cameras only */
    returned++;
    const char *uri = cw_js(f, "uri");
    const char *cid = (uri && strncmp(uri, "camera/", 7) == 0) ? uri + 7 : uri;
    const cJSON *fs = cJSON_GetObjectItemCaseSensitive(f, "features");
    const cJSON *g = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetArrayItem(fs, 0), "geometry");  /* exhaustive-ok: the camera's position; the whole features[] is kept in `upstream` */
    const cJSON *co = cJSON_GetObjectItemCaseSensitive(g, "coordinates");
    const cJSON *jx = cJSON_GetArrayItem(co, 0), *jy = cJSON_GetArrayItem(co, 1);
    if (!cid || !cJSON_IsNumber(jx) || !cJSON_IsNumber(jy) ||
        !cw_ll_ok(jy->valuedouble, jx->valuedouble)) { unplaced++; continue; }
    double lat = jy->valuedouble, lon = jx->valuedouble;

    cJSON *views = cJSON_CreateArray();
    char first_img[700] = "", first_stream[700] = "";
    const cJSON *v;
    int vi = 0;
    cJSON_ArrayForEach(v, cJSON_GetObjectItemCaseSensitive(f, "views")) {
      const char *vu = cw_js(v, "url");
      const char *vt = cw_js(v, "title");
      char img[700] = "";
      if (is_https(vu)) {
        snprintf(img, sizeof img, "%s", vu);
        char *q = strchr(img, '?');        /* a cache-buster, not identity */
        if (q) *q = 0;
      }
      const char *hls = NULL;
      const cJSON *s;
      cJSON_ArrayForEach(s, cJSON_GetObjectItemCaseSensitive(v, "sources")) {
        const char *src = cw_js(s, "src");
        if (is_https(src) && ends_m3u8(src)) { hls = src; break; }
      }
      cJSON *o = cJSON_CreateObject();
      cJSON_AddNumberToObject(o, "id", vi);
      if (vt) cJSON_AddStringToObject(o, "label", vt);
      const char *cat = cw_js(v, "category");
      if (cat) cJSON_AddStringToObject(o, "category", cat);
      if (img[0]) cJSON_AddStringToObject(o, "image_url", img);
      if (hls) cJSON_AddStringToObject(o, "stream_url", hls);
      cJSON_AddItemToArray(views, o);
      if (!first_img[0] && img[0]) snprintf(first_img, sizeof first_img, "%s", img);
      if (!first_stream[0] && hls) snprintf(first_stream, sizeof first_stream, "%s", hls);
      vi++;
    }
    const cJSON *jact = cJSON_GetObjectItemCaseSensitive(f, "active");

    char page[300];
    snprintf(page, sizeof page, "https://%s/@%.5f,%.5f,14?show=camera%%2F%s",
             t->host, lat, lon, cid);
    cam_kv ex[CW_MAX_EXTRA];
    int ne = 0;
    cw_str(ex, &ne, "url", page);                 /* MUST be first */
    cw_str(ex, &ne, "image_url", first_img);
    cw_str(ex, &ne, "snapshot_url", first_img);
    cw_str(ex, &ne, "stream_url", first_stream);
    if (first_stream[0]) cw_str(ex, &ne, "stream_type", "hls");
    cw_str(ex, &ne, "operator", t->operator_);
    cw_str(ex, &ne, "region", t->region);
    cw_str(ex, &ne, "platform", "cars-graphql");
    cw_str(ex, &ne, "platform_host", t->host);
    cw_str(ex, &ne, "upstream_id", cid);
    cw_num(ex, &ne, "view_count", vi);
    cw_bool(ex, &ne, "active", !cJSON_IsFalse(jact));
    cw_str(ex, &ne, "geo_provenance", "operator-geometry");
    cw_str(ex, &ne, "geo_precision", "exact");
    const char *title = cw_js(f, "title");
    stored += cw_upsert(ctx, sink, lat, lon, title, "traffic",
                        "world-cars-graphql", t->cc, ex, ne, f, views);
  }
  cJSON_Delete(j);
  cw_unplaced_notice(sink, ctx->source_id, t->host, returned, stored, unplaced,
                     "camera feature without an id or a usable point");
  fprintf(stderr, "[%s] %s: %d stored of %d cameras\n", ctx->source_id,
          t->host, stored, returned);
  return stored;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  int ok = 0, total = 0;
  for (int i = 0; i < N_TENANTS; i++) {
    if (ctx->cancel && *ctx->cancel) break;
    int n = run_tenant(ctx, sink, &TENANTS[i]);
    if (n >= 0) { ok++; total += n; }
  }
  fprintf(stderr, "[%s] %d of %d tenants read, %d cameras\n", ctx->source_id,
          ok, N_TENANTS, total);
  return ok ? 0 : -1;
}

static const source_def cam_world_cars_graphql_def = {
  .id = "cam-world-cars-graphql", .collector = "camera-discovery",
  .name = "CARS 511 GraphQL traffic cameras (IA, IN, NE, KS, Ireland)",
  .update_interval_sec = 1800, .run = run,
  .kind = SOURCE_KIND_FEED,
  .category = "infrastructure", .type = "api",
  .url = "https://511ia.org/api/graphql",
  .description = "Every camera the CARS-program 511 sites of Iowa, Indiana, "
                 "Nebraska and Kansas (KanDrive, incl. KC Scout) and of "
                 "Transport Infrastructure Ireland (traffic.tii.ie) publish "
                 "through their keyless map GraphQL API (mapFeaturesQuery, "
                 "normalCameras layer, one statewide query each), with every "
                 "view's still and any HLS stream the record lists.",
  .layer = "cameras", .free_tier = 1,
};
REGISTER_SOURCE(cam_world_cars_graphql_def)
