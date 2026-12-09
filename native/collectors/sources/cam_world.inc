/* collectors/sources/cam_world.inc — the shared shape of the world camera
 * channels (the OSIRIS world-CCTV regions, ported as one .c per PLATFORM).
 *
 * Every camera a cam_world_*.c reads reaches the `cameras` layer the same way
 * cam_curated_jp.c does: a Feature built by cam_make_feature_cc() (the ONE
 * camera-Feature constructor, lib/camfeature.h) handed to camera_upsert(), so
 * it lands in the camera keyspace that camera_fc_json() serves.
 *
 * This file only removes the copy-paste the channels would otherwise share:
 *
 *   camw_upsert()        one camera -> one Feature -> camera_upsert(). The
 *                        `url` extra goes FIRST (camera_upsert reads it as the
 *                        link; cam_make_feature_cc keys the uid tail off it),
 *                        then the keys core/camera_feed.h recognises
 *                        (image_url, stream_url), then operator / region /
 *                        camera_id and the unified provenance vocabulary
 *                        (geo_provenance / geo_precision / geo_uncertain).
 *   camw_tenant_failed() rule 5's in-band disclosure for a platform source
 *                        with a tenant table: one tenant that did not answer
 *                        is stated AS DATA (a collector-truncation-notice
 *                        naming the tenant, the endpoint and what it met),
 *                        never only in a log. TOTAL failure is the caller's
 *                        `return -1` (rule 1), which the scheduler files as a
 *                        collector-fetch-failure.
 *   camw_skipped()       the same notice for records the upstream returned
 *                        that could not be placed on a map (no coordinate),
 *                        so a camera that is not drawn is still counted.
 *
 * Nothing here fetches, guesses or defaults: a NULL field is emitted as JSON
 * null or left out, never filled in. */
#ifndef JO_CAM_WORLD_INC
#define JO_CAM_WORLD_INC

#include "source.h"
#include "core/camera_store.h"
#include "lib/camfeature.h"
#include "lib/feedlib.h"
#include "lib/jocore.h"
#include "third_party/cJSON.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  double      lat, lon;
  const char *name;
  const char *camera_type;    /* "traffic", "river_monitor", "webcam", …     */
  const char *country;        /* ISO 3166-1 alpha-2 as the operator says it  */
  const char *url;            /* the camera's own page, else its still       */
  const char *image_url;      /* still image                                 */
  const char *stream_url;     /* live stream (HLS, MJPEG, embed)             */
  const char *operator_;      /* who publishes the camera                    */
  const char *region;         /* OSIRIS region key                           */
  const char *camera_id;      /* the upstream's own camera id                */
  const char *geo_provenance; /* e.g. "operator-published"                   */
  const char *geo_precision;  /* e.g. "exact", "city"                        */
  int         geo_uncertain;  /* 1 = the point is not the camera's own GPS   */
  const cam_kv *more;         /* any further upstream fields, in order       */
  int         nmore;
} camw_cam;

/* Is (lat, lon) a usable WGS84 point? 0,0 is "no position", not the Gulf of
 * Guinea: no camera in any of these feeds sits there. */
static inline int camw_geo_ok(double lat, double lon) {
  return isfinite(lat) && isfinite(lon) && lat >= -90 && lat <= 90 &&
         lon >= -180 && lon <= 180 && !(lat == 0 && lon == 0);
}

#define CAMW_MAX_EXTRA 48

/* Build and upsert one camera. Returns camera_upsert()'s result (1 new,
 * 0 updated, <0 skipped/error). */
static inline int camw_upsert(const source_ctx *ctx, intel_sink *sink,
                              const char *channel, const camw_cam *c) {
  if (!camw_geo_ok(c->lat, c->lon)) return -1;
  cam_kv ex[CAMW_MAX_EXTRA];
  int e = 0;
  memset(ex, 0, sizeof ex);
#define CAMW_S(key, val) do { if ((val) && *(val) && e < CAMW_MAX_EXTRA) { \
    ex[e].k = (key); ex[e].sv = (val); e++; } } while (0)
  /* `url` first: the link, and the uid tail. A camera with no page of its
   * own is linked to its still (or its stream). */
  const char *link = (c->url && *c->url) ? c->url
                   : (c->image_url && *c->image_url) ? c->image_url
                   : c->stream_url;
  CAMW_S("url", link);
  CAMW_S("image_url", c->image_url);
  CAMW_S("stream_url", c->stream_url);
  CAMW_S("operator", c->operator_);
  CAMW_S("region", c->region);
  CAMW_S("camera_id", c->camera_id);
  CAMW_S("geo_provenance", c->geo_provenance);
  CAMW_S("geo_precision", c->geo_precision);
#undef CAMW_S
  if (c->geo_uncertain && e < CAMW_MAX_EXTRA) {
    ex[e].k = "geo_uncertain"; ex[e].is_bool = 1; ex[e].bv = 1; e++;
  }
  for (int i = 0; i < c->nmore && e < CAMW_MAX_EXTRA; i++) ex[e++] = c->more[i];
  cJSON *f = cam_make_feature_cc(c->lat, c->lon, c->name, c->camera_type,
                                 channel, c->country, ex, e);
  if (!f) return -1;
  int rc = camera_upsert(ctx->db, sink, f, channel);
  cJSON_Delete(f);
  return rc;
}

/* One tenant of a platform source did not answer: say so in the data. */
static inline void camw_tenant_failed(intel_sink *sink, const char *source_id,
                                      const char *tenant, const char *endpoint,
                                      const char *why) {
  cJSON *x = cJSON_CreateObject();
  if (x) {
    cJSON_AddStringToObject(x, "tenant", tenant ? tenant : "");
    if (endpoint) cJSON_AddStringToObject(x, "endpoint", endpoint);
    cJSON_AddStringToObject(x, "outcome", why ? why : "fetch failed");
  }
  char reason[256];
  snprintf(reason, sizeof reason,
           "tenant %s did not answer this run (%s); its cameras are absent "
           "from this run, not gone", tenant ? tenant : "?",
           why ? why : "fetch failed");
  jo_truncation_notice_ex(sink, source_id, tenant, 0, -1, reason,
                          "re-run; if it persists, bisect the agent in "
                          "core/host_agents.def and list the tenant in "
                          "docs/down-sources.tsv", x);
  fprintf(stderr, "[%s] tenant %s failed: %s\n", source_id,
          tenant ? tenant : "?", why ? why : "fetch failed");
}

/* Records the upstream returned that this run could not draw. */
static inline void camw_skipped(intel_sink *sink, const char *source_id,
                                const char *scope, long used, long skipped,
                                const char *why) {
  if (skipped <= 0) return;
  cJSON *x = cJSON_CreateObject();
  if (x) cJSON_AddNumberToObject(x, "records_not_drawn", (double)skipped);
  jo_truncation_notice_ex(sink, source_id, scope, used, used + skipped,
                          why ? why : "records without a usable position",
                          "nothing to change in the collector: the upstream "
                          "publishes no coordinate for these records", x);
}

/* The status words for the most recent feed_* call, for camw_tenant_failed. */
static inline void camw_last_status(char *out, size_t cap) {
  feed_status_describe(feed_last_json_status(), out, cap);
}

#endif
