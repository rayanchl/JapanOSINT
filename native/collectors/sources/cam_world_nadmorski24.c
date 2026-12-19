/* cam_world_nadmorski24.c — nadmorski24.pl / TK Chopin coastal cameras (PL).
 *
 * OSIRIS region 'poland' (src/app/api/cctv/poland.ts, MIT) shipped these 70
 * cameras as a hand-copied list of ls.tkchopin.pl HLS playlists with
 * coordinates. Those coordinates are the operator's own: the camera index
 * nadmorski24.pl publishes, https://nadmorski24.pl/nasze-kamery, carries one
 * <a class="jsCameraItem" …> per camera with data-camera-name,
 * data-camera-lat / data-camera-long, data-category (1 beaches/piers,
 * 2 views, 3 towns, 4 roads — the page's own filter labels), data-city-token
 * (resolved through the page's own city <select>) and the camera page link,
 * plus a still. So this reads the index live instead of the list
 * (measured 2026-12-09: 70 cameras, one page, no paging).
 *
 * The stream is behind each camera's player, https://player.nadmorski24.pl/
 * _camera?id=<n> (the iframe the camera page embeds), which names the
 * ls.tkchopin.pl playlist; it is read per camera (rule 2: the detail behind
 * each hit). A player that does not answer leaves stream_url out and is
 * counted, the camera is still emitted with its page and still.
 *
 * Each camera -> camera_upsert(..., "nadmorski24"). */
#include "cam_world.inc"
#include "lib/htmlparse.h"

#define N24_ID   "cam-nadmorski24"
#define N24_BASE "https://nadmorski24.pl"
#define N24_URL  N24_BASE "/nasze-kamery"

static void n24_unescape(char *s) {
  char *w = s;
  for (const char *p = s; *p;) {
    if (*p == '&') {
      if (!strncmp(p, "&amp;", 5))  { *w++ = '&';  p += 5; continue; }
      if (!strncmp(p, "&quot;", 6)) { *w++ = '"';  p += 6; continue; }
      if (!strncmp(p, "&#39;", 5))  { *w++ = '\''; p += 5; continue; }
      if (!strncmp(p, "&#039;", 6)) { *w++ = '\''; p += 6; continue; }
    }
    *w++ = *p++;
  }
  *w = 0;
}

/* The city <option> whose data-city-token is `tok`, into out. */
static void n24_city(const char *html, const char *tok, char *out, size_t n) {
  out[0] = 0;
  if (!tok || !*tok) return;
  char pat[128];
  snprintf(pat, sizeof pat, "data-city-token=\"%s\">", tok);
  for (const char *p = html; (p = strstr(p, pat)) != NULL; p++) {
    /* the option, not a camera item (which carries no '>' right after) */
    const char *o = p;
    while (o > html && *o != '<') o--;
    if (strncmp(o, "<option", 7) != 0) continue;
    p += strlen(pat);
    size_t i = 0;
    while (p[i] && p[i] != '<' && i + 1 < n) { out[i] = p[i]; i++; }
    out[i] = 0;
    while (i > 0 && (out[i - 1] == ' ' || out[i - 1] == '\n' || out[i - 1] == '\r')) out[--i] = 0;
    n24_unescape(out);
    return;
  }
}

static const char *n24_category(const char *c) {
  if (!c) return NULL;
  if (!strcmp(c, "1")) return "Plaże / mola";
  if (!strcmp(c, "2")) return "Widoki";
  if (!strcmp(c, "3")) return "Miejscowości";
  if (!strcmp(c, "4")) return "Drogi";
  return NULL;
}

/* The ls.tkchopin.pl playlist named by the camera's player page. */
static int n24_stream(http_client *http, const char *id, char *out, size_t n) {
  char url[160];
  out[0] = 0;
  snprintf(url, sizeof url, "https://player.nadmorski24.pl/_camera?id=%s", id);
  char *body = feed_get_text(http, url, 20000);
  if (!body) return 0;
  const char *p = strstr(body, "https://ls.tkchopin.pl/");
  if (p) {
    size_t i = 0;
    while (p[i] && p[i] != '"' && p[i] != '\'' && p[i] != ' ' && p[i] != '\n' &&
           i + 1 < n) { out[i] = p[i]; i++; }
    out[i] = 0;
  }
  free(body);
  return 1;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  char *html = feed_get_text(ctx->http, N24_URL, 30000);
  if (!html || !strstr(html, "jsCameraItem")) {
    char st[96]; camw_last_status(st, sizeof st);
    fprintf(stderr, "[%s] index fetch failed or carried no camera items: %s\n",
            N24_ID, st);
    free(html);
    return -1;
  }
  int n = 0, items = 0, noplayer = 0;
  long nogeo = 0;
  const char *cur = html;
  const char *hit;
  while ((hit = strstr(cur, "class=\"jsCameraItem")) != NULL) {
    cur = hit + 1;
    const char *a = hit;
    while (a > html && strncmp(a, "<a", 2) != 0) a--;
    const char *e = strchr(hit, '>');
    if (!e || e - a > 4000) continue;
    items++;
    char tag[4096];
    snprintf(tag, sizeof tag, "%.*s", (int)(e - a + 1), a);
    char name[256], lat[48], lon[48], link[512], cat[8], tok[64];
    html_attr(tag, "data-camera-name", name, sizeof name);
    html_attr(tag, "data-camera-lat", lat, sizeof lat);
    html_attr(tag, "data-camera-long", lon, sizeof lon);
    html_attr(tag, "data-camera-link", link, sizeof link);
    html_attr(tag, "data-category", cat, sizeof cat);
    html_attr(tag, "data-city-token", tok, sizeof tok);
    n24_unescape(name);
    double la = lat[0] ? strtod(lat, NULL) : NAN;
    double lo = lon[0] ? strtod(lon, NULL) : NAN;
    if (!camw_geo_ok(la, lo)) { nogeo++; continue; }

    /* the still: the first <img src> inside this item */
    char img[512]; img[0] = 0;
    const char *next = strstr(e, "class=\"jsCameraItem");
    const char *im = strstr(e, "<img");
    if (im && (!next || im < next)) {
      char src[400];
      if (html_attr(im, "src", src, sizeof src) && src[0]) {
        if (src[0] == '/') snprintf(img, sizeof img, "%s%s", N24_BASE, src);
        else snprintf(img, sizeof img, "%s", src);
      }
    }
    /* camera number: /kamery/<n>-… */
    char id[16]; id[0] = 0;
    const char *k = strstr(link, "/kamery/");
    if (k) {
      k += 8;
      size_t i = 0;
      while (k[i] >= '0' && k[i] <= '9' && i + 1 < sizeof id) { id[i] = k[i]; i++; }
      id[i] = 0;
    }
    char page[600], stream[512], city[128];
    stream[0] = 0;
    if (link[0] == '/') snprintf(page, sizeof page, "%s%s", N24_BASE, link);
    else snprintf(page, sizeof page, "%s", link);
    if (id[0] && !n24_stream(ctx->http, id, stream, sizeof stream)) noplayer++;
    n24_city(html, tok, city, sizeof city);

    cam_kv more[3];
    int m = 0;
    memset(more, 0, sizeof more);
    if (city[0]) { more[m].k = "city"; more[m].sv = city; m++; }
    if (cat[0])  { more[m].k = "category_id"; more[m].sv = cat; m++; }
    const char *cn = n24_category(cat);
    if (cn)      { more[m].k = "category"; more[m].sv = cn; m++; }
    camw_cam c = {
      .lat = la, .lon = lo, .name = name[0] ? name : NULL, .camera_type = "webcam",
      .country = "PL", .url = page, .image_url = img[0] ? img : NULL,
      .stream_url = stream[0] ? stream : NULL,
      .operator_ = "nadmorski24.pl / TK Chopin", .region = "poland",
      .camera_id = id[0] ? id : NULL,
      .geo_provenance = "operator-published", .geo_precision = "exact",
      .more = more, .nmore = m,
    };
    if (camw_upsert(ctx, sink, "nadmorski24", &c) >= 0) n++;
  }
  camw_skipped(sink, N24_ID, N24_URL, n, nogeo,
               "camera items the index lists without data-camera-lat/long");
  if (noplayer > 0) {
    cJSON *x = cJSON_CreateObject();
    if (x) cJSON_AddNumberToObject(x, "players_unanswered", noplayer);
    jo_truncation_notice_ex(sink, N24_ID, "player.nadmorski24.pl", n, -1,
      "the per-camera player page did not answer, so these cameras were "
      "emitted without their stream_url", "re-run", x);
  }
  free(html);
  fprintf(stderr, "[%s] upserted %d of %d items (%ld without position, %d "
          "players unanswered)\n", N24_ID, n, items, nogeo, noplayer);
  return 0;
}

static const source_def cam_world_nadmorski24_def = {
  .id = N24_ID, .collector = "camera-discovery",
  .name = "Camera Discovery: nadmorski24.pl coastal cameras (PL)",
  .layer = "cameras", .category = "infrastructure", .type = "scraped",
  /* one index page plus one player page per camera (~70): every 6 hours. */
  .update_interval_sec = 21600, .run = run,
  .url = N24_URL,
  .description = "The Pomeranian coast and Vistula camera network of "
                 "nadmorski24.pl / TK Chopin: per-camera coordinates, town, "
                 "category, still image and live HLS stream.",
  .free_tier = 1,
};
REGISTER_SOURCE(cam_world_nadmorski24_def)
