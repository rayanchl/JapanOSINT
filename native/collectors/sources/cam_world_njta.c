/* cam_world_njta.c — New Jersey Turnpike Authority cameras (NJ Turnpike and
 * Garden State Parkway; OSIRIS region `new-jersey`; stale clone
 * server/src/world/cameras/regions/new-jersey.js; OSIRIS is MIT, see
 * server/src/world/OSIRIS-LICENSE.txt).
 *
 *   https://www.njta.gov/travel-resources/camera-list/
 *
 * The page carries its whole camera list in the map block's
 * data-block-config attribute as HTML-escaped JSON: initialData.cameras is an
 * object keyed by road (turnpike, parkway) whose values are arrays of
 * {id, type, lat, lng, video_url (HLS on wink.njta.com), relative_text,
 * mile_marker}. OSIRIS kept entries whose playlist answered a probe; here
 * every camera with a position is emitted.
 *
 * MEASURED 2026-12-09 from the build host: HTTP 403, a Cloudflare "Sorry, you
 * have been blocked" page, for all five agents of core/host_agents.def's
 * ladder — a WAF refusal of this vantage. Kept and listed in
 * docs/down-sources.tsv (rule 1b); the parse follows OSIRIS's field mapping
 * and has not yet run against a live body. */
#include "cam_world_am.inc"
#include "lib/feedlib.h"

static const char *NJTA_URL = "https://www.njta.gov/travel-resources/camera-list/";

/* Unescape the few entities the attribute uses, in place. */
static void unescape(char *s) {
  static const struct { const char *e; char c; } M[] = {
    {"&quot;", '"'}, {"&#039;", '\''}, {"&#39;", '\''}, {"&apos;", '\''},
    {"&nbsp;", ' '}, {"&lt;", '<'}, {"&gt;", '>'}, {"&amp;", '&'} };
  char *w = s;
  for (char *r = s; *r;) {
    int hit = 0;
    if (*r == '&')
      for (size_t i = 0; i < sizeof M / sizeof M[0]; i++) {
        size_t l = strlen(M[i].e);
        if (strncmp(r, M[i].e, l) == 0) { *w++ = M[i].c; r += l; hit = 1; break; }
      }
    if (!hit) *w++ = *r++;
  }
  *w = 0;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  feed_last_json_status_reset();
  char *html = feed_get_text(ctx->http, NJTA_URL, 60000);
  if (!html) {
    long st = feed_last_json_status();
    char why[96];
    feed_status_describe(st, why, sizeof why);
    cw_tenant_failure(sink, ctx->source_id, "new-jersey", "www.njta.gov",
                      NJTA_URL, st, why);
    return -1;
  }
  const char *a = strstr(html, "data-block-config=\"");
  const char *e = a ? strchr(a + 19, '"') : NULL;
  cJSON *cfg = NULL;
  if (a && e) {
    char *attr = strndup(a + 19, (size_t)(e - (a + 19)));
    if (attr) { unescape(attr); cfg = cJSON_Parse(attr); free(attr); }
  }
  free(html);
  const cJSON *init = cfg ? cJSON_GetObjectItemCaseSensitive(cfg, "initialData") : NULL;
  const cJSON *roads = init ? cJSON_GetObjectItemCaseSensitive(init, "cameras") : NULL;
  if (!roads) {
    cw_tenant_failure(sink, ctx->source_id, "new-jersey", "www.njta.gov",
                      NJTA_URL, 200, "page without data-block-config initialData.cameras");
    cJSON_Delete(cfg);
    return -1;
  }
  int returned = 0, stored = 0, unplaced = 0;
  const cJSON *road;
  cJSON_ArrayForEach(road, roads) {
    const char *rname = road->string ? road->string : "";
    const cJSON *c;
    cJSON_ArrayForEach(c, road) {
      returned++;
      double lat, lon, idn;
      char id[64] = "";
      const char *ids = cw_js(c, "id");
      if (ids) snprintf(id, sizeof id, "%s", ids);
      else if (cw_jn(c, "id", &idn)) snprintf(id, sizeof id, "%.0f", idn);
      if (!id[0] || !cw_jn(c, "lat", &lat) || !cw_jn(c, "lng", &lon) ||
          !cw_ll_ok(lat, lon)) { unplaced++; continue; }
      const char *vu = cw_js(c, "video_url");
      const char *txt = cw_js(c, "relative_text");
      char link[600];
      if (vu && strncmp(vu, "https://", 8) == 0) snprintf(link, sizeof link, "%s", vu);
      else snprintf(link, sizeof link, "%s#camera-%s", NJTA_URL, id);
      char name[300];
      snprintf(name, sizeof name, "%s%s%s",
               strcmp(rname, "parkway") == 0 ? "Garden State Parkway"
               : strcmp(rname, "turnpike") == 0 ? "NJ Turnpike" : rname,
               txt && *txt ? ": " : "", txt ? txt : "");
      cam_kv ex[CW_MAX_EXTRA];
      int ne = 0;
      cw_str(ex, &ne, "url", link);             /* MUST be first */
      cw_str(ex, &ne, "stream_url", vu);
      if (vu) cw_str(ex, &ne, "stream_type", "hls");
      cw_str(ex, &ne, "operator", "New Jersey Turnpike Authority");
      cw_str(ex, &ne, "road", rname);
      cw_str(ex, &ne, "region", "new-jersey");
      cw_str(ex, &ne, "upstream_id", id);
      cw_str(ex, &ne, "geo_provenance", "operator-coordinates");
      cw_str(ex, &ne, "geo_precision", "exact");
      stored += cw_upsert(ctx, sink, lat, lon, name, "traffic", "world-njta",
                          "US", ex, ne, c, NULL);
    }
  }
  cJSON_Delete(cfg);
  cw_unplaced_notice(sink, ctx->source_id, "njta", returned, stored, unplaced,
                     "camera without id or a usable position");
  fprintf(stderr, "[%s] %d stored of %d\n", ctx->source_id, stored, returned);
  return 0;
}

static const source_def cam_world_njta_def = {
  .id = "cam-world-njta", .collector = "camera-discovery",
  .name = "NJ Turnpike Authority cameras",
  .update_interval_sec = 21600, .run = run,
  .kind = SOURCE_KIND_FEED,
  .category = "infrastructure", .type = "scraped",
  .url = "https://www.njta.gov/travel-resources/camera-list/",
  .description = "Every NJ Turnpike and Garden State Parkway camera listed "
                 "in the map data of the NJ Turnpike Authority's camera page: "
                 "position, mile marker, location text and live HLS stream.",
  .layer = "cameras", .free_tier = 1,
};
REGISTER_SOURCE(cam_world_njta_def)
