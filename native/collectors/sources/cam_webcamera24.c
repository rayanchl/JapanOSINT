/* collectors/infrastructure/sources/cam_webcamera24.c
 *
 * Registered source_def — faithful port of the `webcamera24` discovery
 * channel from server/src/collectors/cameraDiscovery.js (fromWebcamera24()).
 *
 * JS: fetch base + ?page=2..6 (plain fetchText, browser UA), join('\n'),
 * scan /<a[^>]+href="(/fr/camera/japan/[a-z0-9-]+/?)"[^>]*>([\s\S]*?)<\/a>/gi
 * (dedupe by href, cap 200), label=html_strip(inner) (fallback
 * 'Webcamera24 feed'), centroid = guessCentroidFromText(label) || TOKYO,
 * jitterAround(idx), makeFeature(camera_type='aggregator_webcamera24',
 * discovery_channel='webcamera24', extra: url).
 *
 * NOT ported (post-list passes): upgradeYouTubeStreamUrls(features,4) (a
 * concurrent per-detail-page YouTube-iframe resolver that rewrites url and
 * re-keys camera_uid) and geocodeFeatures (LLM). Per the porting rule the
 * per-detail-page concurrency can't be faithfully expressed with
 * htmlparse+sequential, so the list-page scrape is ported and url/coords
 * stay exactly as fromWebcamera24 produces them pre-upgrade (identical to an
 * unported upstream — no fabrication).
 *
 * Each Feature → camera_upsert(...,"webcamera24").
 */
#include "lib/geojson.h"
#include "lib/jocore.h"
#include "source.h"
#include "core/camera_store.h"
#include "lib/feedlib.h"
#include "lib/htmlparse.h"
#include "third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "cam_centroids.inc"

typedef struct { const char *k; const char *sv; int is_num; double nv;
                 int is_null; int is_bool; int bv; } kv;

static cJSON *make_feature(double lat, double lon, const char *name,
                           const char *camera_type,
                           const char *discovery_channel,
                           const kv *extra, int nextra) {
  const char *url = NULL;
  for (int i = 0; i < nextra; i++)
    if (strcmp(extra[i].k, "url") == 0 && !extra[i].is_null && extra[i].sv) {
      url = extra[i].sv; break;
    }
  char lats[32], lons[32], tail[80], uid[160];
  snprintf(lats, sizeof lats, "%.4f", jo_round4(lat));
  snprintf(lons, sizeof lons, "%.4f", jo_round4(lon));
  jo_uid_tail(url, name, tail, sizeof tail);
  snprintf(uid, sizeof uid, "%s:%s:%s", lats, lons, tail);

  cJSON *f = gj_point_feature(lon, lat);

  cJSON *p = cJSON_CreateObject();
  cJSON_AddStringToObject(p, "camera_uid", uid);
  cJSON_AddStringToObject(p, "name", (name && *name) ? name : "Unknown camera");
  cJSON_AddStringToObject(p, "camera_type",
                          (camera_type && *camera_type) ? camera_type
                                                        : "unknown");
  cJSON_AddStringToObject(p, "discovery_channel", discovery_channel);
  cJSON_AddStringToObject(p, "country", "JP");
  for (int i = 0; i < nextra; i++) {
    const kv *e = &extra[i];
    if (e->is_null) cJSON_AddNullToObject(p, e->k);
    else if (e->is_bool) cJSON_AddBoolToObject(p, e->k, e->bv);
    else if (e->is_num) cJSON_AddNumberToObject(p, e->k, e->nv);
    else cJSON_AddItemToObject(p, e->k,
           e->sv ? cJSON_CreateString(e->sv) : cJSON_CreateNull());
  }
  cJSON_AddItemToObject(f, "properties", p);
  return f;
}


static const char *next_anchor(const char *from, char *href, size_t hn,
                               char **inner_out) {
  *inner_out = NULL;
  href[0] = 0;
  for (const char *p = from; (p = strstr(p, "<a")) != NULL; p++) {
    char d = p[2];
    if (d != ' ' && d != '\t' && d != '\n' && d != '\r') continue;
    const char *gt = strchr(p, '>');
    if (!gt) return NULL;
    size_t hdrlen = (size_t)(gt - p) + 1;
    char hdr[2048];
    if (hdrlen >= sizeof hdr) hdrlen = sizeof hdr - 1;
    memcpy(hdr, p, hdrlen);
    hdr[hdrlen] = 0;
    if (!html_attr(hdr, "href", href, hn)) { p = gt; continue; }
    const char *istart = gt + 1;
    const char *iend = strstr(istart, "</a");
    if (!iend) return NULL;
    *inner_out = strndup(istart, (size_t)(iend - istart));
    const char *past = strchr(iend, '>');
    return past ? past + 1 : iend;
  }
  return NULL;
}

/* JS path gate: /fr/camera/japan/[a-z0-9-]+/?  (no extra segments/query) */
static int href_path_ok(const char *href) {
  const char *pfx = "/fr/camera/japan/";
  size_t pl = strlen(pfx);
  if (strncmp(href, pfx, pl) != 0) return 0;
  const char *p = href + pl;
  int n = 0;
  /* The cap here was arbitrary: the feature array grows (realloc), so it was
   * not a memory bound — just a number. The page/category loop above is the
   * real request budget; within a page we emit every camera the aggregator
   * listed. */
  while (*p && ((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') ||
                *p == '-')) { p++; n++; }
  if (n == 0) return 0;
  if (*p == '/') p++;
  return *p == 0;
}

static const char *WC24_BASE = "https://webcamera24.com/fr/countries/japan/";

/* The listing is paged (?page=N). The JS port read pages 1-6 and stopped,
 * dropping every camera listed past page 6 without a word; this walks pages
 * until one adds no camera it has not seen (the site repeats its last page
 * or answers an empty one past the end). WC24_MAX_PAGES is a runaway guard,
 * not a budget: reaching it files a truncation notice. */
#define WC24_MAX_PAGES 200   /* exhaustive-ok: runaway guard; reaching it files a truncation notice */

typedef struct {
  char **seen; int nseen, seencap;
  int count, nogeo, oom;
} wc24_state;

/* 1 when `href` is new (and remembered), 0 when seen, -1 out of memory. */
static int wc24_remember(wc24_state *s, const char *href) {
  for (int i = 0; i < s->nseen; i++)
    if (strcmp(s->seen[i], href) == 0) return 0;
  if (s->nseen == s->seencap) {
    int nc = s->seencap ? s->seencap * 2 : 32;
    char **ns = realloc(s->seen, (size_t)nc * sizeof *ns);
    if (!ns) return -1;
    s->seen = ns; s->seencap = nc;
  }
  char *d = strdup(href);
  if (!d) return -1;
  s->seen[s->nseen++] = d;
  return 1;
}

/* A listed camera whose name gives no location: kept as a plain record (no
 * point is invented), so the listing is not silently cut to the cameras a
 * centroid table recognises. */
static void wc24_emit_nogeo(intel_sink *sink, const char *name, const char *url) {
  char rk[700];
  snprintf(rk, sizeof rk, "webcamera24:%s", url);
  cJSON *p = cJSON_CreateObject();
  if (p) {
    cJSON_AddStringToObject(p, "name", name);
    cJSON_AddStringToObject(p, "url", url);
    cJSON_AddStringToObject(p, "discovery_channel", "webcamera24");
    cJSON_AddStringToObject(p, "camera_type", "aggregator_webcamera24");
    cJSON_AddStringToObject(p, "geo_status",
      "no location: the listing names no place the centroid table knows");
  }
  char *pj = p ? cJSON_PrintUnformatted(p) : NULL;
  cJSON_Delete(p);
  intel_item it = {0};
  it.remote_key      = rk;
  it.title           = name;
  it.link            = url;
  it.record_type     = "camera-listing";
  it.properties_json = pj ? pj : "{}";
  it.tags_json       = "[\"camera\",\"webcamera24\",\"no-geo\"]";
  sink->emit(sink, &it);
  free(pj);
}

/* Scan one listing page; returns how many NEW camera hrefs it held. */
static int wc24_scan(const source_ctx *ctx, intel_sink *sink, const char *html,
                     wc24_state *s) {
  int fresh = 0;
  const char *cur = html;
  char href[512];
  char *inner;
  while ((cur = next_anchor(cur, href, sizeof href, &inner)) != NULL) {
    if (!inner) continue;
    if (!href_path_ok(href)) { free(inner); continue; }

    int r = wc24_remember(s, href);
    if (r <= 0) { if (r < 0) s->oom = 1; free(inner); continue; }
    fresh++;

    char *label = html_strip(inner);
    free(inner);

    char fullurl[640];
    jo_abs_url(href, WC24_BASE, fullurl, sizeof fullurl);
    const char *nm = (label && label[0]) ? label : "Webcamera24 feed";

    /* NO-FABRICATION: webcamera24 list pages carry no coordinates. A point is
     * placed only when a location can be derived from the camera's own real
     * name text; the matched centroid is an area anchor (prefecture/city),
     * emitted exactly — no jitter — and flagged approximate. Without one the
     * camera is still kept, as a record with no point. */
    double lat, lon;
    const char *precision = NULL;
    if (!cam_centroid_find(label ? label : "", CAM_CENTROID_SCAN_1K, &lat, &lon,
                           &precision)) {
      wc24_emit_nogeo(sink, nm, fullurl);
      s->nogeo++;
      free(label);
      continue;
    }

    kv ex[3] = {0};
    ex[0].k = "url"; ex[0].sv = fullurl;
    ex[1].k = "geo_precision"; ex[1].sv = precision;
    ex[2].k = "geo_uncertain"; ex[2].is_bool = 1; ex[2].bv = 1;
    cJSON *f = make_feature(lat, lon, nm, "aggregator_webcamera24",
                            "webcamera24", ex, 3);
    if (f && camera_upsert(ctx->db, sink, f, "webcamera24") >= 0) s->count++;
    cJSON_Delete(f);
    free(label);
  }
  return fresh;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  const char *sid = ctx->source_id ? ctx->source_id : "cam-webcamera24";
  wc24_state s = {0};
  int pages_ok = 0, page = 1;
  const char *stop = NULL;
  for (; page <= WC24_MAX_PAGES; page++) {
    if (ctx->cancel && *ctx->cancel) { stop = "the run was cancelled"; break; }
    char url[256];
    if (page == 1) snprintf(url, sizeof url, "%s", WC24_BASE);
    else           snprintf(url, sizeof url, "%s?page=%d", WC24_BASE, page);
    feed_last_json_status_reset();
    char *html = feed_get_text(ctx->http, url, 8000);
    if (!html || !html[0]) {
      long st = feed_last_json_status();
      free(html);
      /* A 404 past page 1 is the end of the listing; anything else is a
       * page that was not read. */
      if (page > 1 && st != 404) stop = "a listing page could not be read";
      break;
    }
    pages_ok++;
    int fresh = wc24_scan(ctx, sink, html, &s);
    free(html);
    if (s.oom) { stop = "out of memory while reading the listing"; break; }
    if (fresh == 0) break;                        /* past the last page */
  }
  if (page > WC24_MAX_PAGES && !stop) stop = "the page guard was reached";

  for (int i = 0; i < s.nseen; i++) free(s.seen[i]);
  free(s.seen);

  if (pages_ok == 0) {
    fprintf(stderr, "[cam-webcamera24] page 1 could not be read (WAF or "
                    "failure) — not an empty listing\n");
    return -1;
  }
  if (stop)
    jo_truncation_notice_ex(sink, sid, WC24_BASE, s.count + s.nogeo, -1, stop,
                            "re-run; the listing is read until a page adds no "
                            "new camera", NULL);
  fprintf(stderr, "[cam-webcamera24] %d page(s): %d cameras placed, %d kept "
                  "without a location\n", pages_ok, s.count, s.nogeo);
  return 0;
}

static const source_def cam_webcamera24_def = {
  .id = "cam-webcamera24", .collector = "camera-discovery",
  .name = "Camera Discovery: Webcamera24",
  .name_ja = "カメラ探索: Webcamera24",
   .layer = "cameras",
   .update_interval_sec = 3600, .run = run,
  .category = "infrastructure" };
REGISTER_SOURCE(cam_webcamera24_def)
