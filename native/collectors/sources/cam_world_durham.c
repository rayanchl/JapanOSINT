/* cam_world_durham.c — Durham Region (Ontario) Traffic Watch cameras (OSIRIS
 * region `durham`; stale clone server/src/world/cameras/regions/durham.js;
 * OSIRIS is MIT, see server/src/world/OSIRIS-LICENSE.txt).
 *
 *   https://apps.durham.ca/Applications/Traffic/TrafficWatch/TrafficWatchData/jsonData.txt
 *
 * The Region's Traffic Watch map reads everything from this one file: Issues,
 * Entities (EntityType 3 = camera, 2 = message sign) and every point in ONE
 * Google-encoded polyline, CoordsEncoded, read in order — each issue's
 * Geometry[].NumPoints first, then one point per entity — exactly as the
 * map's GeometryDecoder (and OSIRIS's durhamCameras) does.
 *
 * Differences from OSIRIS (rule 2): OSIRIS kept the Region's own cameras only;
 * the file also carries Toronto's, the MTO's and York Region's, and those are
 * emitted too, with `Source` as the operator. Message signs (type 2) are not
 * cameras and are counted in the run line, not emitted onto the camera layer. */
#include "cam_world_am.inc"
#include "lib/feedlib.h"

static const char *DUR_URL =
  "https://apps.durham.ca/Applications/Traffic/TrafficWatch/TrafficWatchData/jsonData.txt";

/* Decode the next polyline value at *i; returns 0 at the end of the string. */
static int poly_next(const char *s, size_t len, size_t *i, long *out) {
  long result = 0;
  int shift = 0, b;
  if (*i >= len) return 0;
  do {
    if (*i >= len) return 0;
    b = (unsigned char)s[(*i)++] - 63;
    result |= (long)(b & 31) << shift;
    shift += 5;
  } while (b >= 32);
  *out = (result & 1) ? ~(result >> 1) : (result >> 1);
  return 1;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  feed_last_json_status_reset();
  cJSON *j = feed_get_json(ctx->http, DUR_URL, 120000);
  const cJSON *ents = j ? cJSON_GetObjectItemCaseSensitive(j, "Entities") : NULL;
  const char *enc = j ? cw_js(j, "CoordsEncoded") : NULL;
  if (!cJSON_IsArray(ents) || !enc) {
    long st = j ? 200 : feed_last_json_status();
    char why[96];
    if (j) snprintf(why, sizeof why, "JSON without Entities/CoordsEncoded");
    else feed_status_describe(st, why, sizeof why);
    cw_tenant_failure(sink, ctx->source_id, "durham", "apps.durham.ca", DUR_URL, st, why);
    cJSON_Delete(j);
    return -1;
  }
  /* skip the issue geometry points */
  long skip = 0;
  const cJSON *is;
  cJSON_ArrayForEach(is, cJSON_GetObjectItemCaseSensitive(j, "Issues")) {
    const cJSON *g;
    cJSON_ArrayForEach(g, cJSON_GetObjectItemCaseSensitive(is, "Geometry")) {
      double np;
      if (cw_jn(g, "NumPoints", &np) && np > 0) skip += (long)np;
    }
  }
  size_t len = strlen(enc), pos = 0;
  long la = 0, lo = 0;
  for (long k = 0; k < skip; k++) {
    long dla, dlo;
    if (!poly_next(enc, len, &pos, &dla) || !poly_next(enc, len, &pos, &dlo)) break;
    la += dla; lo += dlo;
  }
  int returned = 0, stored = 0, unplaced = 0, signs = 0;
  const cJSON *e;
  cJSON_ArrayForEach(e, ents) {
    long dla, dlo;
    int have = poly_next(enc, len, &pos, &dla) && poly_next(enc, len, &pos, &dlo);
    if (have) { la += dla; lo += dlo; }
    double et;
    if (!cw_jn(e, "EntityType", &et) || (int)et != 3) { signs++; continue; }
    returned++;
    double lat = la / 1e5, lon = lo / 1e5;
    const char *eid = cw_js(e, "EntityId");
    if (!have || !eid || !cw_ll_ok(lat, lon)) { unplaced++; continue; }
    const char *img = cw_js(e, "ImageUrl");
    char link[600];
    /* keyed on the entity id, not the still: entities can share one still */
    snprintf(link, sizeof link, "https://apps.durham.ca/Applications/Traffic/TrafficWatch/#%s", eid);
    cam_kv ex[CW_MAX_EXTRA];
    int ne = 0;
    cw_str(ex, &ne, "url", link);               /* MUST be first */
    cw_str(ex, &ne, "image_url", img);
    cw_str(ex, &ne, "snapshot_url", img);
    cw_str(ex, &ne, "operator", cw_js(e, "Source"));
    cw_str(ex, &ne, "listed_by", "Regional Municipality of Durham (Traffic Watch)");
    cw_str(ex, &ne, "region", "durham");
    cw_str(ex, &ne, "upstream_id", eid);
    cw_str(ex, &ne, "geo_provenance", "operator-encoded-polyline");
    cw_str(ex, &ne, "geo_precision", "exact");
    stored += cw_upsert(ctx, sink, lat, lon, cw_js(e, "Location"), "traffic",
                        "world-durham", "CA", ex, ne, e, NULL);
  }
  cJSON_Delete(j);
  cw_unplaced_notice(sink, ctx->source_id, "durham", returned, stored, unplaced,
                     "camera entity with no decodable point or no EntityId");
  fprintf(stderr, "[%s] %d stored of %d cameras (%d non-camera entities)\n",
          ctx->source_id, stored, returned, signs);
  return 0;
}

static const source_def cam_world_durham_def = {
  .id = "cam-world-durham", .collector = "camera-discovery",
  .name = "Durham Region Traffic Watch cameras",
  .update_interval_sec = 3600, .run = run,
  .kind = SOURCE_KIND_FEED,
  .category = "infrastructure", .type = "api",
  .url = "https://apps.durham.ca/Applications/Traffic/TrafficWatch/TrafficWatchData/jsonData.txt",
  .description = "Every camera on Durham Region's Traffic Watch map data file "
                 "(Durham's own plus the Toronto, MTO and York Region cameras "
                 "it carries): location, operator, still image and the "
                 "position decoded from the file's encoded polyline.",
  .layer = "cameras", .free_tier = 1,
};
REGISTER_SOURCE(cam_world_durham_def)
