/* collectors/sources/cam_world.inc — the shared plumbing of the world camera
 * channels (the OSIRIS CCTV regions, ported from the stale Node clone's
 * server/src/world/cameras/; OSIRIS is MIT, see that tree's
 * OSIRIS-LICENSE.txt).
 *
 * Every cam_world_*.c builds one Feature per camera with cam_make_feature_cc()
 * and hands it to camera_upsert(), so the camera lands on the `cameras` layer
 * (camera_fc_json serves only the camera-discovery keyspace). Three things are
 * the same in all of them and live here so they cannot drift:
 *
 *   cw_str / cw_num      append one extra property to a cam_kv list;
 *   cw_upsert            build the Feature, attach the upstream's WHOLE record
 *                        under `upstream` (rule 2: every field of every record),
 *                        and upsert it;
 *   cw_tenant_failure    one tenant of a multi-tenant platform could not be
 *                        read: say so IN THE DATA, keyed per tenant so a
 *                        tenant that stays down carries one row that updates;
 *   cw_unplaced_notice   rows the upstream returned that cannot become a map
 *                        pin (no coordinate) are counted in-band, never only
 *                        in a log.
 *
 * Nothing here fetches and nothing invents a value: a property the upstream
 * did not give is absent or null. */
#ifndef JO_CAM_WORLD_INC
#define JO_CAM_WORLD_INC

#include "source.h"
#include "core/camera_store.h"
#include "lib/camfeature.h"
#include "third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CW_MAX_EXTRA 24

static inline void cw_str(cam_kv *a, int *n, const char *k, const char *v) {
  if (*n >= CW_MAX_EXTRA) return;
  memset(&a[*n], 0, sizeof a[*n]);
  a[*n].k = k;
  a[*n].sv = (v && *v) ? v : NULL;
  if (!a[*n].sv) a[*n].is_null = 1;
  (*n)++;
}

static inline void cw_num(cam_kv *a, int *n, const char *k, double v) {
  if (*n >= CW_MAX_EXTRA) return;
  memset(&a[*n], 0, sizeof a[*n]);
  a[*n].k = k;
  a[*n].is_num = 1;
  a[*n].nv = v;
  (*n)++;
}

static inline void cw_bool(cam_kv *a, int *n, const char *k, int v) {
  if (*n >= CW_MAX_EXTRA) return;
  memset(&a[*n], 0, sizeof a[*n]);
  a[*n].k = k;
  a[*n].is_bool = 1;
  a[*n].bv = v ? 1 : 0;
  (*n)++;
}

/* A JSON string member, or NULL. */
static inline const char *cw_js(const cJSON *o, const char *k) {
  const cJSON *v = o ? cJSON_GetObjectItemCaseSensitive(o, k) : NULL;
  return (v && cJSON_IsString(v) && v->valuestring) ? v->valuestring : NULL;
}

/* A JSON number member (or a numeric string, which several DOT feeds send),
 * into *out; 1 when there was one. */
static inline int cw_jn(const cJSON *o, const char *k, double *out) {
  const cJSON *v = o ? cJSON_GetObjectItemCaseSensitive(o, k) : NULL;
  if (!v) return 0;
  if (cJSON_IsNumber(v)) { *out = v->valuedouble; return 1; }
  if (cJSON_IsString(v) && v->valuestring && *v->valuestring) {
    char *end = NULL;
    double d = strtod(v->valuestring, &end);
    if (end && end != v->valuestring && *end == 0) { *out = d; return 1; }
  }
  return 0;
}

/* A usable map coordinate: finite, in range, and not the 0,0 placeholder. */
static inline int cw_ll_ok(double lat, double lon) {
  if (!(lat >= -90.0 && lat <= 90.0 && lon >= -180.0 && lon <= 180.0))
    return 0;
  return !(lat == 0.0 && lon == 0.0);
}

/* Build + upsert one camera. `upstream` (may be NULL) is the upstream's own
 * record, copied whole. `views` (may be NULL; ownership taken) is an array of
 * {id, image_url, stream_url, label} objects, one per direction a site
 * publishes, so core/camera_feed.c gives each view its own capture target.
 * Returns 1 when stored, 0 otherwise. */
static inline int cw_upsert(const source_ctx *ctx, intel_sink *sink, double lat,
                     double lon, const char *name, const char *camera_type,
                     const char *channel, const char *country,
                     const cam_kv *extra, int nextra, const cJSON *upstream,
                     cJSON *views) {
  cJSON *f = cam_make_feature_cc(lat, lon, name, camera_type, channel, country,
                                 extra, nextra);
  if (!f) { cJSON_Delete(views); return 0; }
  cJSON *p = cJSON_GetObjectItemCaseSensitive(f, "properties");
  if (p && views) cJSON_AddItemToObject(p, "views", views);
  else cJSON_Delete(views);
  if (p && upstream)
    cJSON_AddItemToObject(p, "upstream", cJSON_Duplicate(upstream, 1));
  /* Every caller passes geo_precision; one that forgets is marked unknown
   * rather than looking exact. */
  if (p && !cJSON_HasObjectItem(p, "geo_precision"))
    cJSON_AddStringToObject(p, "geo_precision", "unknown");
  int rc = camera_upsert(ctx->db, sink, f, channel);
  cJSON_Delete(f);
  return rc >= 0 ? 1 : 0;
}

/* One tenant of a platform could not be read. `status` is the HTTP status the
 * fetch met (0 = transport), `detail` the words for it. */
static inline void cw_tenant_failure(intel_sink *sink, const char *source_id,
                              const char *region, const char *tenant,
                              const char *url, long status,
                              const char *detail) {
  cJSON *p = cJSON_CreateObject();
  cJSON_AddStringToObject(p, "source_id", source_id);
  cJSON_AddStringToObject(p, "region", region ? region : "");
  cJSON_AddStringToObject(p, "tenant", tenant);
  cJSON_AddStringToObject(p, "url", url ? url : "");
  cJSON_AddNumberToObject(p, "http_status", (double)status);
  cJSON_AddStringToObject(p, "outcome", detail ? detail : "failed");
  char *pj = cJSON_PrintUnformatted(p);
  cJSON_Delete(p);
  char key[200], title[300];
  snprintf(key, sizeof key, "fetch-failure:%.150s", tenant);
  snprintf(title, sizeof title, "%s: tenant %s not read (%s)", source_id,
           tenant, detail ? detail : "failed");
  intel_item note = {0};
  note.remote_key      = key;
  note.title           = title;
  note.lang            = "en";
  note.record_type     = "collector-fetch-failure";
  note.properties_json = pj ? pj : "{}";
  note.tags_json       = "[\"camera\",\"fetch-failure\"]";
  sink->emit(sink, &note);
  free(pj);
  fprintf(stderr, "[%s] tenant %s: %s (HTTP %ld)\n", source_id, tenant,
          detail ? detail : "failed", status);
}

/* Rows returned but not placed on the map, per tenant, in-band. */
static inline void cw_unplaced_notice(intel_sink *sink, const char *source_id,
                               const char *tenant, int returned, int stored,
                               int unplaced, const char *why) {
  if (unplaced <= 0) return;
  cJSON *p = cJSON_CreateObject();
  cJSON_AddStringToObject(p, "source_id", source_id);
  cJSON_AddStringToObject(p, "tenant", tenant);
  cJSON_AddNumberToObject(p, "records_available", returned);
  cJSON_AddNumberToObject(p, "records_used", stored);
  cJSON_AddNumberToObject(p, "records_unplaced", unplaced);
  cJSON_AddStringToObject(p, "reason", why);
  char *pj = cJSON_PrintUnformatted(p);
  cJSON_Delete(p);
  char key[200], title[300];
  snprintf(key, sizeof key, "unplaced:%.150s", tenant);
  snprintf(title, sizeof title, "%s: %d of %d %s cameras have no position",
           source_id, unplaced, returned, tenant);
  intel_item note = {0};
  note.remote_key      = key;
  note.title           = title;
  note.lang            = "en";
  note.record_type     = "collector-truncation-notice";
  note.properties_json = pj ? pj : "{}";
  note.tags_json       = "[\"camera\",\"truncation-notice\"]";
  sink->emit(sink, &note);
  free(pj);
}

#endif
