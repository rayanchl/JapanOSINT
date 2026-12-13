/* cam_world_koeln.c — Stadt Köln traffic cameras (Germany).
 *
 * OSIRIS region 'koeln' (src/app/api/cctv/koeln.ts, MIT): the KML the city's
 * koeln.de traffic-camera map reads. One <Placemark> per camera: its name,
 * its own <coordinates>, and a description whose <img> is the live still
 * (assets.koeln.de/stadtinfo/verkehr/webcams/live/verkehrscam-<n>.jpg) and
 * whose link is the city's traffic-camera page.
 *
 * Endpoint: https://www.koeln.de/apps/verkehrscams/kml.php (keyless; measured
 * 2026-12-09: 24 placemarks).
 *
 * Differences from OSIRIS (rule 2): OSIRIS dropped placemarks outside a Köln
 * box and any whose still did not match its pattern; here every placemark
 * with a point is emitted, and the image is taken as published (the
 * `?no_cache=` stamp is stripped, it is a cache-buster frozen at fetch time).
 *
 * Each camera -> camera_upsert(..., "koeln"). */
#include "cam_world.inc"
#include "lib/htmlparse.h"

#define KOELN_URL "https://www.koeln.de/apps/verkehrscams/kml.php"
#define KOELN_ID  "cam-koeln"

/* Copy the text between `open` and `close` inside [s, e) into a fresh string. */
static char *between(const char *s, const char *e, const char *open,
                     const char *close) {
  const char *a = strstr(s, open);
  if (!a || a >= e) return NULL;
  a += strlen(open);
  const char *b = strstr(a, close);
  if (!b || b > e) return NULL;
  return strndup(a, (size_t)(b - a));
}

/* The value of attribute `attr="..."` after `from`, inside [from, e). */
static char *attr_after(const char *from, const char *e, const char *attr) {
  const char *a = strstr(from, attr);
  if (!a || a >= e) return NULL;
  a += strlen(attr);
  const char *b = strchr(a, '"');
  if (!b || b > e) return NULL;
  return strndup(a, (size_t)(b - a));
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  char *kml = feed_get_text(ctx->http, KOELN_URL, 30000);
  if (!kml || !strstr(kml, "<Placemark")) {
    char st[96]; camw_last_status(st, sizeof st);
    fprintf(stderr, "[%s] fetch failed or not a KML: %s\n", KOELN_ID, st);
    free(kml);
    return -1;
  }
  int n = 0; long nogeo = 0;
  const char *cur = kml;
  while ((cur = strstr(cur, "<Placemark")) != NULL) {
    const char *end = strstr(cur, "</Placemark>");
    if (!end) break;
    char *pid = attr_after(cur, end, "id=\"");
    char *nm = between(cur, end, "<name><![CDATA[", "]]>");
    if (!nm) nm = between(cur, end, "<name>", "</name>");
    char *coords = between(cur, end, "<coordinates>", "</coordinates>");
    const char *img_at = strstr(cur, "<img");
    char *img = (img_at && img_at < end) ? attr_after(img_at, end, "src=\"") : NULL;
    const char *a_at = strstr(cur, "<a href=\"");
    char *page = (a_at && a_at < end) ? attr_after(a_at, end, "href=\"") : NULL;
    if (img) { char *q = strstr(img, "?no_cache="); if (q) *q = 0; }
    double lon = NAN, lat = NAN;
    if (coords) {
      char *p = coords, *ep;
      lon = strtod(p, &ep);
      if (ep != p && *ep == ',') { p = ep + 1; lat = strtod(p, &ep); if (ep == p) lat = NAN; }
      else lon = NAN;
    }
    /* the camera number from the still's own file name, verkehrscam-<n>.jpg */
    char camno[16]; camno[0] = 0;
    if (img) {
      const char *k = strstr(img, "verkehrscam-");
      if (k) { k += 12; size_t i = 0;
        while (k[i] >= '0' && k[i] <= '9' && i + 1 < sizeof camno) { camno[i] = k[i]; i++; }
        camno[i] = 0; }
    }
    if (!camw_geo_ok(lat, lon)) nogeo++;
    else {
      char *name = nm ? html_strip(nm) : NULL;
      cam_kv more[2] = { { .k = "placemark_id", .sv = pid }, { .k = "page_url", .sv = page } };
      camw_cam c = {
        .lat = lat, .lon = lon, .name = (name && *name) ? name : "Köln traffic camera",
        .camera_type = "traffic", .country = "DE",
        .url = img, .image_url = img,
        .operator_ = "Stadt Köln", .region = "koeln",
        .camera_id = camno[0] ? camno : pid,
        .geo_provenance = "operator-published", .geo_precision = "exact",
        .more = more, .nmore = 2,
      };
      if (camw_upsert(ctx, sink, "koeln", &c) >= 0) n++;
      free(name);
    }
    free(pid); free(nm); free(coords); free(img); free(page);
    cur = end + 12;
  }
  camw_skipped(sink, KOELN_ID, KOELN_URL, n, nogeo,
               "placemarks without a parseable point");
  free(kml);
  fprintf(stderr, "[%s] upserted %d cameras (%ld without position)\n", KOELN_ID,
          n, nogeo);
  return 0;
}

static const source_def cam_world_koeln_def = {
  .id = KOELN_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: Stadt Köln traffic cameras (DE)",
  .layer = "cameras", .category = "infrastructure", .type = "api",
  .update_interval_sec = 3600, .run = run,
  .url = KOELN_URL,
  .description = "The City of Cologne's traffic cameras from the koeln.de "
                 "traffic-camera map KML: name, position and live still URL.",
  .free_tier = 1,
};
REGISTER_SOURCE(cam_world_koeln_def)
