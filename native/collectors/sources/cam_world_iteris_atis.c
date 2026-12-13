/* cam_world_iteris_atis.c — the camera layers Iteris ATIS 511 sites publish on
 * their keyless CDN (rule 5: one platform, one source, a tenant table).
 *
 * Port of the OSIRIS world-CCTV regions south-dakota, montana and
 * southcarolina (stale clone server/src/world/cameras/regions/iteris-atis.js,
 * southcarolina.js; OSIRIS is MIT, see server/src/world/OSIRIS-LICENSE.txt).
 *
 *   https://<code>.cdn.iteris-atis.com/geojson/icons/metadata/icons.<layer>.geojson
 *
 * Two shapes share the platform:
 *   - SD / MT: a feature is a SITE whose properties.cameras[] holds one view
 *     per direction ({id,name,description,image,updateTime}); the `rwis` layer
 *     is the road-weather stations, most with cameras.
 *   - SC: a feature is ONE camera ({id,name,description,route,image_url,
 *     https_url (HLS),active,problem_stream,jurisdiction}).
 *
 * Differences from OSIRIS, toward keeping data (rule 2): OSIRIS showed one view
 * per site and dropped sites whose newest picture was older than three hours,
 * Montana's `cameras` layer (its neighbours' and the national parks' cameras),
 * inactive/problem SC cameras and anything outside a state box. Here every
 * site is emitted with every view; staleness is carried as data (each view's
 * update_time, the site's newest_update), inactive flags too.
 *
 * Measured 2026-12-09: sc icons.rwis.geojson answers 403 AccessDenied (S3's
 * answer for an object that is not there), so SC reads its cameras layer only,
 * as OSIRIS did. */
#include "cam_world_am.inc"
#include "lib/feedlib.h"

typedef struct {
  const char *code, *region, *operator_, *layers[2];
} iteris_tenant;

static const iteris_tenant TENANTS[] = {
  { "sd", "south-dakota",  "South Dakota DOT (SD511)",  { "cameras", "rwis" } },
  { "mt", "montana",       "Montana DOT (511MT)",       { "cameras", "rwis" } },
  { "sc", "southcarolina", "South Carolina DOT (SC511)",{ "cameras", NULL } },
};
#define N_TENANTS ((int)(sizeof TENANTS / sizeof TENANTS[0]))

static const char *const SITE_PAGE[] = {     /* the state's own 511 map */
  "https://www.sd511.org/", "https://www.511mt.net/", "https://www.511sc.org/" };

static int ends_m3u8(const char *u) {
  const char *q = u ? strstr(u, ".m3u8") : NULL;
  return q && (q[5] == 0 || q[5] == '?');
}

static void idstr(const cJSON *o, const char *k, char *out, size_t n) {
  const cJSON *v = o ? cJSON_GetObjectItemCaseSensitive(o, k) : NULL;
  out[0] = 0;
  if (cJSON_IsString(v) && v->valuestring) snprintf(out, n, "%s", v->valuestring);
  else if (cJSON_IsNumber(v)) snprintf(out, n, "%.0f", v->valuedouble);
}

static int emit_feature(const source_ctx *ctx, intel_sink *sink,
                        const iteris_tenant *t, int ti, const char *layer,
                        const cJSON *feat) {
  const cJSON *p = cJSON_GetObjectItemCaseSensitive(feat, "properties");
  const cJSON *g = cJSON_GetObjectItemCaseSensitive(feat, "geometry");
  const cJSON *co = cJSON_GetObjectItemCaseSensitive(g, "coordinates");
  const cJSON *jx = cJSON_GetArrayItem(co, 0), *jy = cJSON_GetArrayItem(co, 1);
  if (!p || !cJSON_IsNumber(jx) || !cJSON_IsNumber(jy) ||
      !cw_ll_ok(jy->valuedouble, jx->valuedouble)) return -1;
  double lat = jy->valuedouble, lon = jx->valuedouble;

  char fid[96];
  idstr(feat, "id", fid, sizeof fid);
  if (!fid[0]) idstr(p, "id", fid, sizeof fid);
  if (!fid[0]) return -1;

  cJSON *views = cJSON_CreateArray();
  char first_img[400] = "", first_stream[400] = "", label[300] = "";
  double newest = 0;
  int nv = 0;
  const cJSON *cams = cJSON_GetObjectItemCaseSensitive(p, "cameras");
  if (cJSON_IsArray(cams)) {
    const cJSON *v;
    cJSON_ArrayForEach(v, cams) {
      const char *img = cw_js(v, "image");
      char vid[64];
      idstr(v, "id", vid, sizeof vid);
      double ut = 0;
      int has_ut = cw_jn(v, "updateTime", &ut);
      cJSON *o = cJSON_CreateObject();
      cJSON_AddStringToObject(o, "id", vid[0] ? vid : "");
      const char *vn = cw_js(v, "name"), *vd = cw_js(v, "description");
      if (vn) cJSON_AddStringToObject(o, "label", vn);
      if (vd) cJSON_AddStringToObject(o, "description", vd);
      if (img) cJSON_AddStringToObject(o, "image_url", img);
      if (has_ut) cJSON_AddNumberToObject(o, "update_time", ut);
      cJSON_AddItemToArray(views, o);
      if (has_ut && ut > newest) newest = ut;
      /* the first view that shows the road, as OSIRIS picked it */
      if (img && !first_img[0]) {
        char both[400];
        snprintf(both, sizeof both, "%s %s", vn ? vn : "", vd ? vd : "");
        if (!strstr(both, "urface") && !strstr(both, "oadway") &&
            !strstr(both, "avement") && !strstr(both, "lluminator"))
          snprintf(first_img, sizeof first_img, "%s", img);
      }
      nv++;
    }
    if (!first_img[0] && nv) {
      const char *img = cw_js(cJSON_GetArrayItem(cams, 0), "image");  /* exhaustive-ok: fallback still for the pin; every view is kept in `views` */
      if (img) snprintf(first_img, sizeof first_img, "%s", img);
    }
    const char *sn = cw_js(p, "name"), *sd = cw_js(p, "description");
    if (sn && sd && *sd) snprintf(label, sizeof label, "%s, %s", sn, sd);
    else if (sn) snprintf(label, sizeof label, "%s", sn);
  } else {
    const char *img = cw_js(p, "image_url");
    const char *hls = cw_js(p, "https_url");
    if (img) snprintf(first_img, sizeof first_img, "%s", img);
    if (hls && ends_m3u8(hls)) snprintf(first_stream, sizeof first_stream, "%s", hls);
    const char *d = cw_js(p, "description"), *r = cw_js(p, "route");
    const char *nm = cw_js(p, "name");
    snprintf(label, sizeof label, "%s",
             (d && *d) ? d : (r && *r) ? r : (nm ? nm : ""));
    cJSON_Delete(views);
    views = NULL;
  }

  char uid_url[500];
  /* No per-camera page exists on these sites: the camera's own stream, else
   * its still, is the link; else the state's map with the upstream id as a
   * fragment the site ignores (it keeps the uid unique). */
  if (first_stream[0]) snprintf(uid_url, sizeof uid_url, "%s", first_stream);
  else if (first_img[0]) snprintf(uid_url, sizeof uid_url, "%s", first_img);
  else snprintf(uid_url, sizeof uid_url, "%s#%s-%s-%s", SITE_PAGE[ti], layer,
                t->code, fid);
  cam_kv ex[CW_MAX_EXTRA];
  int ne = 0;
  cw_str(ex, &ne, "url", uid_url);              /* MUST be first */
  cw_str(ex, &ne, "image_url", first_img);
  cw_str(ex, &ne, "snapshot_url", first_img);
  cw_str(ex, &ne, "stream_url", first_stream);
  if (first_stream[0]) cw_str(ex, &ne, "stream_type", "hls");
  cw_str(ex, &ne, "operator", t->operator_);
  cw_str(ex, &ne, "region", t->region);
  cw_str(ex, &ne, "platform", "iteris-atis");
  cw_str(ex, &ne, "platform_layer", layer);
  cw_str(ex, &ne, "upstream_id", fid);
  if (nv) cw_num(ex, &ne, "view_count", nv);
  if (newest > 0) cw_num(ex, &ne, "newest_update", newest);
  const cJSON *act = cJSON_GetObjectItemCaseSensitive(p, "active");
  if (act) cw_bool(ex, &ne, "active", !cJSON_IsFalse(act));
  const cJSON *prob = cJSON_GetObjectItemCaseSensitive(p, "problem_stream");
  if (prob) cw_bool(ex, &ne, "problem_stream", cJSON_IsTrue(prob));
  cw_str(ex, &ne, "jurisdiction", cw_js(p, "jurisdiction"));
  cw_str(ex, &ne, "geo_provenance", "operator-geometry");
  cw_str(ex, &ne, "geo_precision", "exact");
  return cw_upsert(ctx, sink, lat, lon, label,
                   strcmp(layer, "rwis") == 0 ? "road_weather" : "traffic",
                   "world-iteris-atis", "US", ex, ne, feat, views);
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  int ok = 0, total = 0, tried = 0;
  for (int i = 0; i < N_TENANTS; i++) {
    const iteris_tenant *t = &TENANTS[i];
    for (int L = 0; L < 2 && t->layers[L]; L++) {
      if (ctx->cancel && *ctx->cancel) break;
      tried++;
      char url[200], tenant[64];
      snprintf(url, sizeof url,
               "https://%s.cdn.iteris-atis.com/geojson/icons/metadata/icons.%s.geojson",
               t->code, t->layers[L]);
      snprintf(tenant, sizeof tenant, "%s/%s", t->code, t->layers[L]);
      feed_last_json_status_reset();
      cJSON *j = feed_get_json(ctx->http, url, 45000);
      const cJSON *feats = j ? cJSON_GetObjectItemCaseSensitive(j, "features") : NULL;
      if (!cJSON_IsArray(feats)) {
        long st = j ? 200 : feed_last_json_status();
        char why[96];
        if (j) snprintf(why, sizeof why, "JSON without a features array");
        else feed_status_describe(st, why, sizeof why);
        cw_tenant_failure(sink, ctx->source_id, t->region, tenant, url, st, why);
        cJSON_Delete(j);
        continue;
      }
      ok++;
      int returned = 0, stored = 0, unplaced = 0;
      const cJSON *f;
      cJSON_ArrayForEach(f, feats) {
        returned++;
        int r = emit_feature(ctx, sink, t, i, t->layers[L], f);
        if (r < 0) unplaced++; else stored += r;
      }
      cJSON_Delete(j);
      cw_unplaced_notice(sink, ctx->source_id, tenant, returned, stored,
                         unplaced, "feature without an id or a usable point");
      fprintf(stderr, "[%s] %s: %d stored of %d\n", ctx->source_id, tenant,
              stored, returned);
      total += stored;
    }
  }
  fprintf(stderr, "[%s] %d of %d layers read, %d cameras\n", ctx->source_id,
          ok, tried, total);
  return ok ? 0 : -1;
}

static const source_def cam_world_iteris_atis_def = {
  .id = "cam-world-iteris-atis", .collector = "camera-discovery",
  .name = "Iteris ATIS 511 cameras (SD, MT, SC)",
  .update_interval_sec = 1800, .run = run,
  .kind = SOURCE_KIND_FEED,
  .category = "infrastructure", .type = "api",
  .url = "https://sd.cdn.iteris-atis.com/geojson/icons/metadata/icons.cameras.geojson",
  .description = "Camera and road-weather-station camera layers that the "
                 "Iteris ATIS 511 sites of South Dakota (SD511), Montana "
                 "(511MT) and South Carolina (SC511) publish keyless on "
                 "<state>.cdn.iteris-atis.com: every site with every view's "
                 "latest still, SC's HLS streams, and each view's update time.",
  .layer = "cameras", .free_tier = 1,
};
REGISTER_SOURCE(cam_world_iteris_atis_def)
