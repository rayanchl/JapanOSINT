/* cam_world_arcgis.c — camera layers that operators publish as ArcGIS
 * FeatureServer layers (rule 5: one platform, one source, a tenant table).
 *
 * Port of OSIRIS world-CCTV region `seattle` (stale clone server/src/world/
 * cameras/regions/seattle.js; OSIRIS is MIT, see server/src/world/
 * OSIRIS-LICENSE.txt). The other OSIRIS ArcGIS camera regions (lexington,
 * king-county, lawrence, york-region, Caltrans CCTV in us-west) are already
 * read by hpengine rows on the very same layer (hp3b29a_webcams.c,
 * hp3b68_webcams.c, vsrc13_us_state_1.c), so they are not tenants here: a
 * second reading of one endpoint is a duplicate.
 *
 * Each tenant is read with ArcGIS paging (resultOffset/resultRecordCount at
 * the layer's own maxRecordCount, ordered by its object id) until a page
 * comes back short and exceededTransferLimit is not set; every attribute of
 * every feature goes into `upstream`.
 *
 * OSIRIS kept only Seattle cameras whose stream answered a probe and whose
 * STREAM_URL matched one host; here every feature with a point is emitted,
 * with OP_STATUS / CAN_PUBLISH / CEASED_USE carried as data. */
#include "cam_world_am.inc"
#include "lib/feedlib.h"

typedef struct {
  const char *layer_url;   /* .../FeatureServer/<n> (no scheme) */
  const char *region, *operator_, *cc, *oid;
  const char *k_id, *k_name, *k_image, *k_stream;
  int page;                /* the layer's maxRecordCount */
} ags_tenant;

static const ags_tenant TENANTS[] = {
  { "utility.arcgis.com/usrsvcs/servers/1084846a51394d5185705fa128b65a20/rest/services/secure/SDOT_TravelersCameras/FeatureServer/0",
    "seattle", "Seattle DOT", "US", "OBJECTID",
    "ASSET_ID", "CAMERA_NAME", "IMAGE_URL", "STREAM_URL", 2000 },
};
#define N_TENANTS ((int)(sizeof TENANTS / sizeof TENANTS[0]))

static int ends_m3u8(const char *u) {
  const char *q = u ? strstr(u, ".m3u8") : NULL;
  return q && (q[5] == 0 || q[5] == '?');
}

static int run_tenant(const source_ctx *ctx, intel_sink *sink,
                      const ags_tenant *t) {
  int returned = 0, stored = 0, unplaced = 0;
  for (int off = 0, guard = 0; guard < 1000; guard++) {
    if (ctx->cancel && *ctx->cancel) break;
    char url[900];
    snprintf(url, sizeof url,
             "https://%s/query?where=1%%3D1&outFields=*&outSR=4326&f=json"
             "&orderByFields=%s&resultOffset=%d&resultRecordCount=%d",
             t->layer_url, t->oid, off, t->page);
    feed_last_json_status_reset();
    cJSON *j = feed_get_json(ctx->http, url, 60000);
    const cJSON *feats = j ? cJSON_GetObjectItemCaseSensitive(j, "features") : NULL;
    if (!cJSON_IsArray(feats)) {
      long st = j ? 200 : feed_last_json_status();
      char why[160];
      const cJSON *err = j ? cJSON_GetObjectItemCaseSensitive(j, "error") : NULL;
      if (err) snprintf(why, sizeof why, "ArcGIS error: %s",
                        cw_js(err, "message") ? cw_js(err, "message") : "?");
      else if (j) snprintf(why, sizeof why, "JSON without features");
      else feed_status_describe(st, why, sizeof why);
      cw_tenant_failure(sink, ctx->source_id, t->region, t->region, url, st, why);
      cJSON_Delete(j);
      return off == 0 ? -1 : stored;
    }
    int got = 0;
    const cJSON *f;
    cJSON_ArrayForEach(f, feats) {
      got++; returned++;
      const cJSON *a = cJSON_GetObjectItemCaseSensitive(f, "attributes");
      const cJSON *g = cJSON_GetObjectItemCaseSensitive(f, "geometry");
      double lat, lon;
      if (!a || !cw_jn(g, "y", &lat) || !cw_jn(g, "x", &lon) ||
          !cw_ll_ok(lat, lon)) { unplaced++; continue; }
      char idb[64] = "";
      const char *id = cw_js(a, t->k_id);
      double idn;
      if (!id && cw_jn(a, t->oid, &idn)) { snprintf(idb, sizeof idb, "%.0f", idn); id = idb; }
      const char *img = cw_js(a, t->k_image);
      const char *stream = cw_js(a, t->k_stream);
      int hls = stream && strncmp(stream, "https://", 8) == 0 && ends_m3u8(stream);
      const char *link = hls ? stream : (img && *img ? img : NULL);
      char frag[400];
      if (!link) {      /* keep the uid unique without inventing a page */
        snprintf(frag, sizeof frag, "https://%s#%s", t->layer_url, id ? id : "");
        link = frag;
      }
      cam_kv ex[CW_MAX_EXTRA];
      int ne = 0;
      cw_str(ex, &ne, "url", link);             /* MUST be first */
      cw_str(ex, &ne, "image_url", img);
      cw_str(ex, &ne, "snapshot_url", img);
      cw_str(ex, &ne, "stream_url", hls ? stream : NULL);
      if (hls) cw_str(ex, &ne, "stream_type", "hls");
      cw_str(ex, &ne, "operator", t->operator_);
      cw_str(ex, &ne, "region", t->region);
      cw_str(ex, &ne, "platform", "arcgis-featureserver");
      cw_str(ex, &ne, "upstream_id", id);
      cw_str(ex, &ne, "geo_provenance", "operator-geometry");
      cw_str(ex, &ne, "geo_precision", "exact");
      stored += cw_upsert(ctx, sink, lat, lon, cw_js(a, t->k_name), "traffic",
                          "world-arcgis", t->cc, ex, ne, a, NULL);
    }
    int more = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j, "exceededTransferLimit"));
    cJSON_Delete(j);
    if (got == 0 || (got < t->page && !more)) break;
    off += got;
  }
  cw_unplaced_notice(sink, ctx->source_id, t->region, returned, stored,
                     unplaced, "feature without a usable point");
  fprintf(stderr, "[%s] %s: %d stored of %d\n", ctx->source_id, t->region,
          stored, returned);
  return stored;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  int ok = 0, total = 0;
  for (int i = 0; i < N_TENANTS; i++) {
    int n = run_tenant(ctx, sink, &TENANTS[i]);
    if (n >= 0) { ok++; total += n; }
  }
  fprintf(stderr, "[%s] %d of %d layers read, %d cameras\n", ctx->source_id,
          ok, N_TENANTS, total);
  return ok ? 0 : -1;
}

static const source_def cam_world_arcgis_def = {
  .id = "cam-world-arcgis", .collector = "camera-discovery",
  .name = "ArcGIS FeatureServer camera layers (Seattle SDOT)",
  .update_interval_sec = 3600, .run = run,
  .kind = SOURCE_KIND_FEED,
  .category = "infrastructure", .type = "api",
  .url = "https://utility.arcgis.com/usrsvcs/servers/1084846a51394d5185705fa128b65a20/rest/services/secure/SDOT_TravelersCameras/FeatureServer/0",
  .description = "Camera layers operators publish as keyless ArcGIS "
                 "FeatureServer layers, paged to the end: Seattle DOT's "
                 "travelers cameras (stream, still, status, publish flags).",
  .layer = "cameras", .free_tier = 1,
};
REGISTER_SOURCE(cam_world_arcgis_def)
