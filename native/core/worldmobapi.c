/* core/worldmobapi.c — see worldmobapi.h. */
#include "worldmobapi.h"
#include "httpclient.h"
#include "../third_party/cJSON.h"
#include "../third_party/sqlite3.h"
#include <ctype.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

/* ---- small in-process cache --------------------------------------------- */

#define WM_CACHE 512
typedef struct { char key[300]; char *val; int status; time_t exp; } wm_slot;
static wm_slot g_cache[WM_CACHE];
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;

static unsigned wm_hash(const char *s) {
  unsigned h = 2166136261u;
  for (; *s; s++) { h ^= (unsigned char)*s; h *= 16777619u; }
  return h;
}

static char *cache_get(const char *key, int *status) {
  char *out = NULL;
  pthread_mutex_lock(&g_mu);
  wm_slot *s = &g_cache[wm_hash(key) % WM_CACHE];
  if (s->val && !strcmp(s->key, key) && time(NULL) < s->exp) {
    out = strdup(s->val);
    *status = s->status;
  }
  pthread_mutex_unlock(&g_mu);
  return out;
}

static void cache_put(const char *key, const char *val, int status, int ttl_s) {
  pthread_mutex_lock(&g_mu);
  wm_slot *s = &g_cache[wm_hash(key) % WM_CACHE];
  free(s->val);
  snprintf(s->key, sizeof s->key, "%s", key);
  s->val = strdup(val);
  s->status = status;
  s->exp = time(NULL) + ttl_s;
  pthread_mutex_unlock(&g_mu);
}

/* ---- fetch helpers ------------------------------------------------------- */

/* GET url → parsed JSON on 2xx, else NULL; *st gets the status (0 = transport). */
static cJSON *get_json(const char *url, long *st) {
  http_client *hc = http_client_new();
  if (!hc) { *st = 0; return NULL; }
  const char *hdrs[] = { "Accept: application/json", NULL };
  http_response r = {0};
  int rc = http_request(hc, "GET", url, hdrs, NULL, 0, 8000, 1, &r);
  cJSON *j = NULL;
  *st = rc == 0 ? r.status : 0;
  if (rc == 0 && r.status >= 200 && r.status < 300 && r.body) j = cJSON_Parse(r.body);
  http_response_free(&r);
  http_client_free(hc);
  return j;
}

static char *get_text(const char *url, long *st) {
  http_client *hc = http_client_new();
  if (!hc) { *st = 0; return NULL; }
  const char *hdrs[] = { "Accept: text/html,application/xhtml+xml", "Accept-Language: en", NULL };
  http_response r = {0};
  int rc = http_request(hc, "GET", url, hdrs, NULL, 0, 10000, 1, &r);
  *st = rc == 0 ? r.status : 0;
  char *body = NULL;
  if (rc == 0 && r.body) { body = r.body; r.body = NULL; }
  http_response_free(&r);
  http_client_free(hc);
  return body;
}

static int jnum(const cJSON *o, const char *k, double *out) {
  const cJSON *v = o ? cJSON_GetObjectItem(o, k) : NULL;
  if (v && cJSON_IsNumber(v) && isfinite(v->valuedouble)) { *out = v->valuedouble; return 1; }
  if (v && cJSON_IsString(v) && v->valuestring[0]) {
    char *e; double d = strtod(v->valuestring, &e);
    if (*e == 0 && isfinite(d)) { *out = d; return 1; }
  }
  return 0;
}
static const char *jstr(const cJSON *o, const char *k) {
  const cJSON *v = o ? cJSON_GetObjectItem(o, k) : NULL;
  return (v && cJSON_IsString(v) && v->valuestring[0]) ? v->valuestring : NULL;
}
static void add_str(cJSON *o, const char *k, const char *v) {
  if (v && *v) cJSON_AddStringToObject(o, k, v); else cJSON_AddNullToObject(o, k);
}
static void add_num(cJSON *o, const char *k, int has, double v) {
  if (has) cJSON_AddNumberToObject(o, k, v); else cJSON_AddNullToObject(o, k);
}
static char *json_err(const char *msg, int code, int *status) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "error", msg);
  char *s = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  *status = code;
  return s;
}
static char *print_del(cJSON *o) { char *s = cJSON_PrintUnformatted(o); cJSON_Delete(o); return s; }

static int is_hex6(const char *s) {
  if (!s || strlen(s) != 6) return 0;
  for (int i = 0; i < 6; i++) if (!isxdigit((unsigned char)s[i])) return 0;
  return 1;
}

/* ---- /aviation/live ------------------------------------------------------- */

/* readsb record → live fix, or NULL when it carries no position. */
static cJSON *live_from_readsb(const cJSON *a, const char *source, double *seen_out) {
  double lat, lon;
  const cJSON *lp = cJSON_GetObjectItem(a, "lastPosition");
  if (!(jnum(a, "lat", &lat) || jnum(lp, "lat", &lat))) return NULL;
  if (!(jnum(a, "lon", &lon) || jnum(lp, "lon", &lon))) return NULL;
  const char *hex = jstr(a, "hex");
  if (!hex) return NULL;
  const cJSON *ab = cJSON_GetObjectItem(a, "alt_baro");
  int on_ground = ab && cJSON_IsString(ab) && !strcmp(ab->valuestring, "ground");
  double alt = 0, gs = 0, tr = 0, seen = 0;
  int ha = !on_ground && (jnum(a, "alt_baro", &alt) || jnum(a, "alt_geom", &alt));
  int hg = jnum(a, "gs", &gs);
  int ht = jnum(a, "track", &tr) || jnum(a, "true_heading", &tr);
  int hs = jnum(a, "seen_pos", &seen) || jnum(lp, "seen_pos", &seen) || jnum(a, "seen", &seen);
  char h[16]; size_t i = 0;
  if (*hex == '~') hex++;
  for (; hex[i] && i < sizeof h - 1; i++) h[i] = (char)tolower((unsigned char)hex[i]);
  h[i] = 0;
  char cs[16] = ""; const char *fl = jstr(a, "flight");
  if (fl) {
    while (*fl == ' ') fl++;
    snprintf(cs, sizeof cs, "%s", fl);
    for (size_t n = strlen(cs); n && cs[n - 1] == ' '; n--) cs[n - 1] = 0;
  }
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "hex", h);
  cJSON_AddNumberToObject(o, "lat", lat);
  cJSON_AddNumberToObject(o, "lon", lon);
  add_num(o, "alt_ft", ha, alt);
  add_num(o, "gs_kt", hg, gs);
  add_num(o, "track", ht, tr);
  add_str(o, "callsign", cs);
  cJSON_AddBoolToObject(o, "on_ground", on_ground);
  add_num(o, "seen_s", hs, round(seen * 10) / 10);
  cJSON_AddStringToObject(o, "source", source);
  *seen_out = hs ? seen : INFINITY;
  return o;
}

static char *aviation_live(const char *hex, int *status) {
  /* adsb.lol first, then adsb.fi (the stale chain's order). airplanes.live is
   * not asked: its /v2 API answers 403 "Missing or invalid API key" (measured
   * 2026-12-09) and keys are issued by arrangement. */
  static const struct { const char *src, *fmt; } CHAIN[] = {
    { "adsb.lol", "https://api.adsb.lol/v2/hex/%s" },
    { "adsb.fi",  "https://opendata.adsb.fi/api/v2/hex/%s" },
  };
  cJSON *best = NULL; double best_seen = INFINITY;
  int answered = 0;
  for (size_t i = 0; i < sizeof CHAIN / sizeof CHAIN[0]; i++) {
    char url[128]; long st;
    snprintf(url, sizeof url, CHAIN[i].fmt, hex);
    cJSON *b = get_json(url, &st);
    if (!b) continue;
    answered++;
    const cJSON *list = cJSON_GetObjectItem(b, "ac");
    if (!cJSON_IsArray(list)) list = cJSON_GetObjectItem(b, "aircraft");
    const cJSON *a = cJSON_IsArray(list) ? list->child : NULL;
    double seen;
    cJSON *fix = a ? live_from_readsb(a, CHAIN[i].src, &seen) : NULL;
    if (fix && (!best || seen < best_seen)) { cJSON_Delete(best); best = fix; best_seen = seen; }
    else cJSON_Delete(fix);
    cJSON_Delete(b);
    if (best && best_seen <= 60) break;   /* a current fix answers outright */
  }
  if (best) { *status = 200; return print_del(best); }
  if (!answered) return json_err("upstream lookup failed", 502, status);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "error", "no position");
  cJSON_AddStringToObject(o, "hex", hex);
  *status = 404;
  return print_del(o);
}

/* ---- /aviation/aircraft --------------------------------------------------- */

static char *aviation_aircraft(const char *hex, int *status) {
  char url[128]; long st1 = 0, st2 = 0;
  snprintf(url, sizeof url, "https://api.adsbdb.com/v0/aircraft/%s", hex);
  cJSON *b = get_json(url, &st1);
  const cJSON *ac = b ? cJSON_GetObjectItem(cJSON_GetObjectItem(b, "response"), "aircraft") : NULL;
  if (cJSON_IsObject(ac)) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "hex", hex);
    add_str(o, "registration", jstr(ac, "registration"));
    add_str(o, "type_code", jstr(ac, "icao_type"));
    add_str(o, "manufacturer", jstr(ac, "manufacturer"));
    add_str(o, "model", jstr(ac, "type"));
    add_str(o, "owner", jstr(ac, "registered_owner"));
    const char *c = jstr(ac, "registered_owner_country_iso_name");
    add_str(o, "country", c ? c : jstr(ac, "registered_owner_country_name"));
    const char *ph = jstr(ac, "url_photo");
    add_str(o, "photo_url", ph ? ph : jstr(ac, "url_photo_thumbnail"));
    cJSON_AddStringToObject(o, "source", "adsbdb");
    cJSON_Delete(b);
    *status = 200;
    return print_del(o);
  }
  cJSON_Delete(b);
  snprintf(url, sizeof url, "https://hexdb.io/api/v1/aircraft/%s", hex);
  cJSON *d = get_json(url, &st2);
  if (d && (jstr(d, "Registration") || jstr(d, "ICAOTypeCode") || jstr(d, "Type"))) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "hex", hex);
    add_str(o, "registration", jstr(d, "Registration"));
    add_str(o, "type_code", jstr(d, "ICAOTypeCode"));
    add_str(o, "manufacturer", jstr(d, "Manufacturer"));
    add_str(o, "model", jstr(d, "Type"));
    add_str(o, "owner", jstr(d, "RegisteredOwners"));
    cJSON_AddNullToObject(o, "country");     /* hexdb does not say */
    cJSON_AddNullToObject(o, "photo_url");
    cJSON_AddStringToObject(o, "source", "hexdb");
    cJSON_Delete(d);
    *status = 200;
    return print_del(o);
  }
  cJSON_Delete(d);
  /* adsbdb answers an unknown hex with 404 {"response":"unknown aircraft"};
   * a transport failure on both is not "not found". */
  if ((st1 == 0 || st1 >= 500) && (st2 == 0 || st2 >= 500))
    return json_err("upstream lookup failed", 502, status);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "error", "aircraft not found");
  cJSON_AddStringToObject(o, "hex", hex);
  *status = 404;
  return print_del(o);
}

/* ---- /aviation/route ------------------------------------------------------ */

static cJSON *airport_out(const cJSON *a) {
  double lat, lon;
  if (!a || !jnum(a, "latitude", &lat) || !jnum(a, "longitude", &lon)) return cJSON_CreateNull();
  cJSON *o = cJSON_CreateObject();
  add_str(o, "iata", jstr(a, "iata_code"));
  add_str(o, "icao", jstr(a, "icao_code"));
  add_str(o, "name", jstr(a, "name"));
  add_str(o, "city", jstr(a, "municipality"));
  add_str(o, "country", jstr(a, "country_iso_name"));
  cJSON_AddNumberToObject(o, "lat", lat);
  cJSON_AddNumberToObject(o, "lon", lon);
  return o;
}

static char *aviation_route(const char *cs, int *status, int *ttl) {
  char url[128]; long st;
  snprintf(url, sizeof url, "https://api.adsbdb.com/v0/callsign/%s", cs);
  cJSON *b = get_json(url, &st);
  const cJSON *r = b ? cJSON_GetObjectItem(cJSON_GetObjectItem(b, "response"), "flightroute") : NULL;
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "callsign", cs);
  const cJSON *ro = r ? cJSON_GetObjectItem(r, "origin") : NULL;
  const cJSON *rd = r ? cJSON_GetObjectItem(r, "destination") : NULL;
  const char *oi = jstr(ro, "icao_code"), *di = jstr(rd, "icao_code");
  if (ro && rd && !(oi && di && !strcmp(oi, di))) {   /* same airport both ends = bad data */
    cJSON_AddItemToObject(o, "origin", airport_out(ro));
    cJSON_AddItemToObject(o, "destination", airport_out(rd));
    cJSON_AddStringToObject(o, "source", "adsbdb");
    *ttl = 1800;
  } else {
    cJSON_AddNullToObject(o, "origin");
    cJSON_AddNullToObject(o, "destination");
    cJSON_AddNullToObject(o, "source");
    *ttl = 120;
  }
  cJSON_Delete(b);
  if (!b && (st == 0 || st >= 500)) { cJSON_Delete(o); *ttl = 0; return json_err("upstream lookup failed", 502, status); }
  *status = 200;
  return print_del(o);
}

/* ---- /cameras/resolve ----------------------------------------------------- */

static int host_is(const char *url, const char *dom) {
  const char *p = strstr(url, "://");
  if (!p) return 0;
  p += 3;
  const char *e = p + strcspn(p, "/:?#");
  size_t hl = (size_t)(e - p), dl = strlen(dom);
  if (hl == dl && !strncasecmp(p, dom, dl)) return 1;
  return hl > dl && p[hl - dl - 1] == '.' && !strncasecmp(e - dl, dom, dl);
}

static int yt_id_ok(const char *s, size_t n) {
  if (n != 11) return 0;
  for (size_t i = 0; i < n; i++)
    if (!isalnum((unsigned char)s[i]) && s[i] != '_' && s[i] != '-') return 0;
  return 1;
}

/* First 11-char id after `pat` in html, into out[12]. */
static int find_id_after(const char *html, const char *pat, char *out) {
  for (const char *p = strstr(html, pat); p; p = strstr(p + 1, pat)) {
    const char *s = p + strlen(pat);
    size_t n = strspn(s, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-");
    if (yt_id_ok(s, n)) { memcpy(out, s, 11); out[11] = 0; return 1; }
  }
  return 0;
}

static const char *ci_find(const char *h, const char *n) {
  size_t nl = strlen(n);
  for (; *h; h++) if (!strncasecmp(h, n, nl)) return h;
  return NULL;
}

/* The <link rel="canonical" ...> tag's watch?v= id, attribute order either way. */
static int canonical_video(const char *html, char *out) {
  for (const char *p = ci_find(html, "<link"); p; p = ci_find(p + 5, "<link")) {
    const char *e = strchr(p, '>');
    if (!e) return 0;
    size_t tl = (size_t)(e - p);
    char tag[1024];
    if (tl >= sizeof tag) continue;
    memcpy(tag, p, tl); tag[tl] = 0;
    if (!ci_find(tag, "rel=\"canonical\"") && !ci_find(tag, "rel='canonical'")) continue;
    const char *v = strstr(tag, "?v=");
    if (!v) v = strstr(tag, "&v=");
    if (!v) return 0;
    v += 3;
    size_t n = strspn(v, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-");
    if (!yt_id_ok(v, n)) return 0;
    memcpy(out, v, 11); out[11] = 0;
    return 1;
  }
  return 0;
}

/* The page to fetch, or 0 when the URL is not resolvable (YouTube channel
 * live page, /embed/live_stream?channel=UC…, or a SkylineWebcams page). */
static int resolvable_page(const char *url, char *page, size_t cap, int *skyline) {
  *skyline = 0;
  if (strncasecmp(url, "https://", 8) && strncasecmp(url, "http://", 7)) return 0;
  if (host_is(url, "skylinewebcams.com")) { *skyline = 1; snprintf(page, cap, "%s", url); return 1; }
  if (!host_is(url, "youtube.com") && !host_is(url, "youtube-nocookie.com")) return 0;
  const char *path = strstr(url, "://") + 3;
  path += strcspn(path, "/");
  const char *ch = strstr(path, "channel=UC");
  if (!strncmp(path, "/embed/live_stream", 18) && ch) {
    ch += 8;
    size_t n = strspn(ch, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-");
    if (n != 24) return 0;
    snprintf(page, cap, "https://www.youtube.com/channel/%.*s/live", (int)n, ch);
    return 1;
  }
  size_t pl = strcspn(path, "?#");
  if (pl >= 6 && !strncmp(path + pl - 5, "/live", 5) && pl > 5) {   /* /@x/live, /channel/UC…/live */
    snprintf(page, cap, "%s", url);
    return 1;
  }
  return 0;
}

static char *camera_resolve(const char *url, int *status, int *ttl) {
  char page[512]; int sky;
  if (!resolvable_page(url, page, sizeof page, &sky)) {
    *ttl = 0;
    *status = 400;
    return strdup("{\"embeddable\":false,\"kind\":\"unknown\",\"reason\":\"not_resolvable\"}");
  }
  long st;
  char *html = get_text(page, &st);
  cJSON *o = cJSON_CreateObject();
  char id[12] = "";
  if (st == 404 || st == 410) { cJSON_AddFalseToObject(o, "embeddable"); cJSON_AddStringToObject(o, "kind", "missing"); *ttl = 600; }
  else if (!html || st < 200 || st >= 300) { cJSON_AddFalseToObject(o, "embeddable"); cJSON_AddStringToObject(o, "kind", "unreachable"); *ttl = 30; }
  else {
    int found = sky
      ? (find_id_after(html, "videoId:'", id) || find_id_after(html, "videoId: '", id) ||
         find_id_after(html, "videoId:\"", id) || find_id_after(html, "\"videoId\":\"", id) ||
         find_id_after(html, "youtube.com/embed/", id) || find_id_after(html, "youtube-nocookie.com/embed/", id))
      /* a channel live page names its broadcast in the canonical link; off air
       * the canonical is the channel and no id is taken (never an old upload) */
      : canonical_video(html, id);
    if (found) {
      char emb[128];
      snprintf(emb, sizeof emb, "https://www.youtube-nocookie.com/embed/%s?autoplay=1&mute=1&playsinline=1", id);
      cJSON_AddTrueToObject(o, "embeddable");
      cJSON_AddStringToObject(o, "kind", "youtube");
      cJSON_AddStringToObject(o, "videoId", id);
      cJSON_AddStringToObject(o, "embedUrl", emb);
    } else {
      cJSON_AddFalseToObject(o, "embeddable");
      const char *kind = "offline";
      if (sky) kind = ci_find(html, "<strong>OFFLINE</strong>") ? "offline"
                    : ci_find(html, ".m3u8") ? "hls" : "unknown";
      cJSON_AddStringToObject(o, "kind", kind);
    }
    *ttl = 600;
  }
  free(html);
  *status = 200;
  return print_del(o);
}

/* ---- dispatch -------------------------------------------------------------- */

char *worldmob_lookup(const char *what, const char *arg, int *status) {
  char a[300];
  *status = 400;
  if (!what || !arg) return json_err("bad request", 400, status);
  if (!strcmp(what, "live") || !strcmp(what, "aircraft")) {
    size_t i = 0;
    for (; arg[i] && i < 7; i++) a[i] = (char)tolower((unsigned char)arg[i]);
    a[i] = 0;
    if (!is_hex6(a)) return json_err("six-digit hex required", 400, status);
  } else if (!strcmp(what, "route")) {
    size_t o = 0;
    for (const char *p = arg; *p && o < 9; p++) if (!isspace((unsigned char)*p)) a[o++] = (char)toupper((unsigned char)*p);
    a[o] = 0;
    int ok = o >= 2 && o <= 8;
    for (size_t i = 0; ok && i < o; i++) if (!isalnum((unsigned char)a[i])) ok = 0;
    if (!ok) return json_err("callsign required", 400, status);
  } else if (!strcmp(what, "resolve")) {
    if (strlen(arg) >= 280) return json_err("url too long", 400, status);
    snprintf(a, sizeof a, "%s", arg);
  } else return json_err("unknown route", 404, status);

  char key[300];
  snprintf(key, sizeof key, "%s|%.280s", what, a);
  char *hit = cache_get(key, status);
  if (hit) return hit;

  char *out = NULL; int ttl = 0;
  if (!strcmp(what, "live")) { out = aviation_live(a, status); ttl = *status == 200 || *status == 404 ? 5 : 0; }
  else if (!strcmp(what, "aircraft")) { out = aviation_aircraft(a, status); ttl = *status == 200 ? 21600 : *status == 404 ? 600 : 0; }
  else if (!strcmp(what, "route")) out = aviation_route(a, status, &ttl);
  else out = camera_resolve(a, status, &ttl);
  if (out && ttl > 0) cache_put(key, out, *status, ttl);
  return out;
}

char *worldmob_camera_details(db_handle *db, const char *ids_csv, int *status) {
  if (!ids_csv || !*ids_csv) return json_err("ids is required", 400, status);
  char *dup = strdup(ids_csv);
  if (!dup) return json_err("out of memory", 500, status);
  int n = 0;
  for (char *p = dup; *p; p++) if (*p == ',') n++;
  if (n + 1 > 200) { free(dup); return json_err("at most 200 ids", 400, status); }

  sqlite3_stmt *s = NULL;
  if (sqlite3_prepare_v2(db->h,
      "SELECT uid, source_id, title, summary, link, lat, lon, published_at, fetched_at, properties"
      "  FROM intel_items WHERE uid IN (?1, 'camera-discovery|' || ?1)"
      "   AND record_type IN ('camera','camera-discovery') LIMIT 1", -1, &s, NULL) != SQLITE_OK) {
    free(dup);
    return json_err("camera details failed", 500, status);
  }
  cJSON *cams = cJSON_CreateObject();
  char *save = NULL;
  for (char *tok = strtok_r(dup, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) {
    while (isspace((unsigned char)*tok)) tok++;
    size_t L = strlen(tok);
    while (L && isspace((unsigned char)tok[L - 1])) tok[--L] = 0;
    if (!L || cJSON_GetObjectItem(cams, tok)) continue;
    sqlite3_reset(s);
    sqlite3_bind_text(s, 1, tok, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(s) != SQLITE_ROW) continue;            /* unknown ids are left out */
    const char *pj = (const char *)sqlite3_column_text(s, 9);
    cJSON *p = pj ? cJSON_Parse(pj) : NULL;
    if (!cJSON_IsObject(p)) { cJSON_Delete(p); p = cJSON_CreateObject(); }
    static const char *const COLS[] = { "uid", "source_id", "title", "summary", "link" };
    for (int c = 0; c < 5; c++) {
      cJSON_DeleteItemFromObject(p, COLS[c]);
      const char *v = (const char *)sqlite3_column_text(s, c);
      add_str(p, COLS[c], v);
    }
    cJSON_DeleteItemFromObject(p, "lat");
    cJSON_DeleteItemFromObject(p, "lon");
    add_num(p, "lat", sqlite3_column_type(s, 5) != SQLITE_NULL, sqlite3_column_double(s, 5));
    add_num(p, "lon", sqlite3_column_type(s, 6) != SQLITE_NULL, sqlite3_column_double(s, 6));
    cJSON_DeleteItemFromObject(p, "published_at");
    add_str(p, "published_at", (const char *)sqlite3_column_text(s, 7));
    cJSON_DeleteItemFromObject(p, "fetched_at");
    add_str(p, "fetched_at", (const char *)sqlite3_column_text(s, 8));
    cJSON_AddItemToObject(cams, tok, p);
  }
  sqlite3_finalize(s);
  free(dup);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddItemToObject(o, "cameras", cams);
  *status = 200;
  return print_del(o);
}
