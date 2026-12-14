/* core/cameraproxy.c — see cameraproxy.h. */
#include "cameraproxy.h"
#include "hostgate.h"          /* the SSRF floor every outbound fetch must clear */
#include "httpclient.h"        /* http_client_global_init() — the one curl init */
#include "urlredact.h"         /* log lines carry scheme://host/path only */
#include "layertab.h"          /* is the row a member of the `cameras` layer?   */
#include "camera_feed.h"       /* where a bridged row keeps its image           */
#include "../third_party/cJSON.h"
#include "../third_party/sqlite3.h"
#include <curl/curl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define CAM_SOURCE_ID       "camera-discovery"
#define CAM_PROXY_LAYER     "cameras"   /* bridged members served too */
#define CAM_PROXY_TIMEOUT_MS 5000
#define CAM_PROXY_MAX_BYTES  (5 * 1024 * 1024)
#define CAM_PROXY_TTL_SEC    30
/* The one body every upstream-side failure answers with (see the fetch). */
#define CAM_PROXY_GENERIC_ERR "camera upstream unavailable"
/* Entry count, not bytes, is what has to be bounded here: each entry can hold
 * up to CAM_PROXY_MAX_BYTES, and there are ~2k proxied cameras — an unbounded
 * uid-keyed map is a 10 GB ceiling. 16 entries × 5 MB is a hard 80 MB, and the
 * access pattern this serves (a handful of open feeds refreshing on a timer)
 * fits in it. */
#define CAM_PROXY_CACHE_MAX  16

/* ── tiny TTL cache ───────────────────────────────────────────────────────── */

typedef struct {
  char           uid[192];
  unsigned char *bytes;
  size_t         len;
  char           ct[64];
  time_t         ts;
} proxy_entry;

static pthread_mutex_t g_cache_lock = PTHREAD_MUTEX_INITIALIZER;
static proxy_entry     g_cache[CAM_PROXY_CACHE_MAX];

/* Returns a COPY of the cached bytes (caller frees) or NULL. */
static unsigned char *cache_get(const char *uid, size_t *len,
                                char *ct, size_t ct_cap) {
  unsigned char *out = NULL;
  time_t now = time(NULL);
  pthread_mutex_lock(&g_cache_lock);
  for (int i = 0; i < CAM_PROXY_CACHE_MAX; i++) {
    if (!g_cache[i].bytes || strcmp(g_cache[i].uid, uid) != 0) continue;
    if (now - g_cache[i].ts >= CAM_PROXY_TTL_SEC) break;   /* stale → refetch */
    out = malloc(g_cache[i].len);
    if (out) {
      memcpy(out, g_cache[i].bytes, g_cache[i].len);
      *len = g_cache[i].len;
      snprintf(ct, ct_cap, "%s", g_cache[i].ct);
    }
    break;
  }
  pthread_mutex_unlock(&g_cache_lock);
  return out;
}

/* Takes ownership of nothing — copies. Reuses this uid's slot if present, else
 * the empty or oldest one. */
static void cache_put(const char *uid, const unsigned char *bytes, size_t len,
                      const char *ct) {
  if (len == 0 || len > CAM_PROXY_MAX_BYTES) return;
  unsigned char *copy = malloc(len);
  if (!copy) return;
  memcpy(copy, bytes, len);

  pthread_mutex_lock(&g_cache_lock);
  int slot = -1, oldest = 0;
  for (int i = 0; i < CAM_PROXY_CACHE_MAX; i++) {
    if (g_cache[i].bytes && strcmp(g_cache[i].uid, uid) == 0) { slot = i; break; }
    if (!g_cache[i].bytes) { slot = i; break; }
    if (g_cache[i].ts < g_cache[oldest].ts) oldest = i;
  }
  if (slot < 0) slot = oldest;
  free(g_cache[slot].bytes);
  g_cache[slot].bytes = copy;
  g_cache[slot].len   = len;
  g_cache[slot].ts    = time(NULL);
  snprintf(g_cache[slot].uid, sizeof g_cache[slot].uid, "%s", uid);
  snprintf(g_cache[slot].ct,  sizeof g_cache[slot].ct,  "%s",
           (ct && *ct) ? ct : "image/jpeg");
  pthread_mutex_unlock(&g_cache_lock);
}

/* ── upstream fetch ───────────────────────────────────────────────────────── */

typedef struct { unsigned char *buf; size_t len, cap; int capped; } sink;

static size_t sink_write(char *ptr, size_t sz, size_t nm, void *ud) {
  sink *s = ud;
  size_t n = sz * nm;
  if (n == 0) return 0;
  if (s->len + n > CAM_PROXY_MAX_BYTES) { s->capped = 1; return 0; }
  if (s->len + n > s->cap) {
    size_t nc = s->cap ? s->cap : 65536;
    while (nc < s->len + n) nc *= 2;
    unsigned char *q = realloc(s->buf, nc);
    if (!q) return 0;
    s->buf = q; s->cap = nc;
  }
  memcpy(s->buf + s->len, ptr, n);
  s->len += n;
  return n;
}

static char *errj(const char *msg) {
  size_t n = strlen(msg) + 32;
  char *s = malloc(n);
  if (s) snprintf(s, n, "{\"error\":\"%s\"}", msg);
  return s;
}

static char *dupcol(sqlite3_stmt *s, int i) {
  const unsigned char *t = sqlite3_column_text(s, i);
  return t ? strdup((const char *)t) : NULL;
}

/* Prefer the camera's IMAGE url over its page url: for aggregators `url` is
 * HTML and can never be served as an image (== the Node route's comment). */
static char *upstream_url_of(const char *props_json) {
  if (!props_json) return NULL;
  cJSON *p = cJSON_Parse(props_json);
  if (!p) return NULL;
  static const char *KEYS[] = { "thumbnail_url", "snapshot_url", "image",
                                "url", NULL };
  char *out = NULL;
  for (int i = 0; KEYS[i] && !out; i++) {
    cJSON *v = cJSON_GetObjectItemCaseSensitive(p, KEYS[i]);
    if (v && cJSON_IsString(v) && v->valuestring[0])
      out = strdup(v->valuestring);
  }
  cJSON_Delete(p);
  return out;
}

/* Per-connection SSRF re-check, the same one httpclient.c installs on every
 * shared-client transfer. This handle is private — it exists because
 * http_response carries no Content-Type and this route must return the
 * upstream's, see the fetch below — and a private handle inherits none of
 * http_request()'s policy, so the callback is repeated rather than assumed.
 * With FOLLOWLOCATION on it is also the only thing that judges hops 2..5. */
#if LIBCURL_VERSION_NUM >= 0x075000            /* 7.80.0: CURLOPT_PREREQFUNCTION */
static int proxy_prereq(void *ud, char *primary_ip, char *local_ip,
                        int primary_port, int local_port) {
  (void)ud; (void)local_ip; (void)primary_port; (void)local_port;
  /* The CAMERA strength, not the floor: see hostgate.h's camera policy. */
  if (hostgate_camera_addr_check(primary_ip) != HG_URL_OK) {
    fprintf(stderr, "[camera-proxy] blocked connection to %s "
                    "(private/link-local)\n", primary_ip ? primary_ip : "?");
    return CURL_PREREQFUNC_ABORT;
  }
  return CURL_PREREQFUNC_OK;
}
#endif

char *camera_proxy_fetch(db_handle *db, const char *camera_uid,
                         unsigned char **out_bytes, size_t *out_len,
                         char *ct, size_t ct_cap, int *status) {
  if (status) *status = 400;
  if (!camera_uid || !*camera_uid || !out_bytes || !out_len || !ct)
    return errj("camera_uid query param required");
  if (!db || !db->h) { if (status) *status = 502; return errj("db unavailable"); }

  /* Served from cache before anything else, including the DB read. */
  size_t clen = 0;
  unsigned char *cached = cache_get(camera_uid, &clen, ct, ct_cap);
  if (cached) {
    *out_bytes = cached; *out_len = clen;
    if (status) *status = 200;
    return NULL;
  }

  /* Accept either the full intel_items uid or a bare camera_uid, same as the
   * stills module. */
  char *cam = NULL;
  if (strchr(camera_uid, '|')) {
    cam = strdup(camera_uid);
  } else {
    size_t n = strlen(CAM_SOURCE_ID) + 1 + strlen(camera_uid) + 1;
    cam = malloc(n);
    if (cam) snprintf(cam, n, "%s|%s", CAM_SOURCE_ID, camera_uid);
  }
  if (!cam) { if (status) *status = 502; return errj("out of memory"); }

  sqlite3_stmt *s = NULL;
  char *props = NULL;
  int bridged = 0;
  char sid[192] = "";
  if (sqlite3_prepare_v2(db->h,
        /* Camera records only (API-17): the uid used to be accepted for ANY
         * intel item, which made this an open fetcher for every image URL a
         * feed ever reported. record_type is how the store models a camera
         * (camera_store.c writes 'camera'; camera_refframe.c reads the pair
         * below). Anything else answers the same 404 as an unknown uid.
         *
         * PLUS the rows the `cameras` LAYER serves (2026-12-11). layers.def
         * bridges hpengine camera tables (511 map icons, TripCheck, …) onto
         * that layer as stored, under their own record_type, so the map drew
         * them and this route refused them. Membership is the engine's own
         * resolver (layertab_layer_for_source), the same one /api/layers and
         * the layer's geojson use — a closed, evidence-bound list, not "any
         * row with an image". Everything after this point (hostgate, the
         * pinned protocols, the per-hop address check) is unchanged. */
        "SELECT properties, record_type, source_id FROM intel_items "
        "WHERE uid=?1", -1, &s, NULL)
      == SQLITE_OK) {
    sqlite3_bind_text(s, 1, cam, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(s) == SQLITE_ROW) {
      const char *rt = (const char *)sqlite3_column_text(s, 1);
      const char *si = (const char *)sqlite3_column_text(s, 2);
      int is_cam = rt && (!strcmp(rt, "camera") || !strcmp(rt, "camera-discovery"));
      const char *lid = (!is_cam && si) ? layertab_layer_for_source(si) : NULL;
      bridged = lid && !strcmp(lid, CAM_PROXY_LAYER);
      if (is_cam || bridged) {
        props = dupcol(s, 0);
        snprintf(sid, sizeof sid, "%s", si ? si : "");
      }
    }
    sqlite3_finalize(s);
  }
  free(cam);
  if (!props) { if (status) *status = 404; return errj("camera not found"); }

  /* A camera-store row keeps its image under camera_store's names; a bridged
   * row keeps its UPSTREAM's (attributes.ImageURL, views.0.url, …), which is
   * what core/camera_feed.c resolves — its best-ranked target, the record's
   * own still before any page url. */
  char *url = bridged ? NULL : upstream_url_of(props);
  if (bridged) {
    camera_feed_target t[CAM_FEED_MAX_TARGETS];
    int nt = camera_feed_resolve(props, sid, t, CAM_FEED_MAX_TARGETS);
    if (nt > CAM_FEED_MAX_TARGETS) nt = CAM_FEED_MAX_TARGETS;
    int best = -1;
    for (int i = 0; i < nt; i++)
      if (best < 0 || t[i].rank < t[best].rank) best = i;
    if (best >= 0 && t[best].url) url = strdup(t[best].url);
    camera_feed_free(t, nt);
  }
  free(props);
  if (!url) return errj("camera has no url");
  /* The uid → URL indirection narrows WHO chooses the URL, not WHAT it may
   * point at: the caller supplies an id, but the value behind that id was
   * written into intel_items.properties by shodan_api / insecam_scrape, which
   * report whatever their upstream said, and it is then followed through up to
   * five redirects. A scheme test alone let `http://169.254.169.254/latest/
   * meta-data/` through as a "camera", and this route hands the response body
   * back to the caller — so this path gets the same three defences
   * http_request() has, rather than a scheme check on its own:
   *   1. hostgate_url_check() (scheme) + hostgate_camera_url_check() before
   *      dialling,
   *   2. the protocol set pinned on the initial request AND the redirect chain,
   *   3. proxy_prereq() re-checking the peer address on every hop.
   * CAMERA strength: loopback and RFC1918 are always refused (no opt-in).
   * The floor used to apply here, and since any
   * signed-in user picks the uid, one poisoned record made this route an
   * internal-network fetcher.
   *
   * Every failure below answers with ONE generic body. The route used to echo
   * "upstream 401", "upstream returned no bytes", the hostgate reason… which
   * told the caller whether an internal port was open and what it answered.
   * The detail goes to the server log instead. */
  { int gk = hostgate_url_check(url);
    if (gk == HG_URL_OK) gk = hostgate_camera_url_check(url, 0);
    if (gk != HG_URL_OK) {
      char lu[URL_REDACT_MAX];
      fprintf(stderr, "[camera-proxy] refused %s: %s\n",
              url_redact(url, lu, sizeof lu), hostgate_url_reason(gk));
      free(url);
      /* 502, not 400: the caller's request was well-formed — it is the
       * upstream this row points at that we refuse to dial. */
      if (status) *status = 502;
      return errj(CAM_PROXY_GENERIC_ERR);
    } }

  http_client_global_init();
  CURL *e = curl_easy_init();
  if (!e) { free(url); if (status) *status = 502; return errj("curl init failed"); }

  sink sk; memset(&sk, 0, sizeof sk);
  struct curl_slist *hl = NULL;
  hl = curl_slist_append(hl, "Accept: image/*");
  curl_easy_setopt(e, CURLOPT_URL, url);
  curl_easy_setopt(e, CURLOPT_WRITEFUNCTION, sink_write);
  curl_easy_setopt(e, CURLOPT_WRITEDATA, &sk);
  curl_easy_setopt(e, CURLOPT_FOLLOWLOCATION, 1L);
  curl_easy_setopt(e, CURLOPT_MAXREDIRS, 5L);
  /* The redirect chain is the half hostgate_url_check() above cannot see: it
   * judged the first URL only. Same clamps do_once() sets. */
#if LIBCURL_VERSION_NUM >= 0x075500            /* 7.85.0 */
  curl_easy_setopt(e, CURLOPT_PROTOCOLS_STR, "http,https");
  curl_easy_setopt(e, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
#else
  curl_easy_setopt(e, CURLOPT_PROTOCOLS,
                   (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
  curl_easy_setopt(e, CURLOPT_REDIR_PROTOCOLS,
                   (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
#endif
#if LIBCURL_VERSION_NUM >= 0x075000
  curl_easy_setopt(e, CURLOPT_PREREQFUNCTION, proxy_prereq);
  curl_easy_setopt(e, CURLOPT_PREREQDATA, (void *)0);
#else
  /* No per-connection hook on this libcurl, so nothing would judge the
   * address of a redirect's target: a camera URL could 302 into the LAN or
   * the metadata service. Refuse to follow at all; the first hop was checked. */
  curl_easy_setopt(e, CURLOPT_FOLLOWLOCATION, 0L);
#endif
  curl_easy_setopt(e, CURLOPT_TIMEOUT_MS, (long)CAM_PROXY_TIMEOUT_MS);
  curl_easy_setopt(e, CURLOPT_CONNECTTIMEOUT_MS, 3000L);
  curl_easy_setopt(e, CURLOPT_USERAGENT, "JapanOsintApp/1.0 (camera-proxy)");
  curl_easy_setopt(e, CURLOPT_NOSIGNAL, 1L);
  if (hl) curl_easy_setopt(e, CURLOPT_HTTPHEADER, hl);

  CURLcode rc = curl_easy_perform(e);
  long code = 0;
  char upstream_ct[64] = {0};
  curl_easy_getinfo(e, CURLINFO_RESPONSE_CODE, &code);
  { char *cti = NULL;
    if (curl_easy_getinfo(e, CURLINFO_CONTENT_TYPE, &cti) == CURLE_OK && cti) {
      /* strip ";charset=…" */
      size_t n = strcspn(cti, ";");
      if (n >= sizeof upstream_ct) n = sizeof upstream_ct - 1;
      memcpy(upstream_ct, cti, n);
      upstream_ct[n] = 0;
      while (n && (upstream_ct[n-1] == ' ' || upstream_ct[n-1] == '\t'))
        upstream_ct[--n] = 0;
    } }
  if (hl) curl_slist_free_all(hl);
  curl_easy_cleanup(e);

  /* An MJPEG camera streams forever; hitting the cap is how that transfer
   * ends, so `capped` with bytes in hand is a SUCCESS, not a failure — the
   * partial buffer still starts with a complete JPEG the client can draw. */
  int aborted_at_cap = (rc == CURLE_WRITE_ERROR && sk.capped && sk.len > 0);
  const char *why = NULL;
  char m[64];
  if (rc != CURLE_OK && !aborted_at_cap) why = curl_easy_strerror(rc);
  else if (code < 200 || code >= 300) {
    snprintf(m, sizeof m, "upstream status %ld", code);
    why = m;
  }
  else if (sk.len == 0) why = "upstream returned no bytes";
  else if (strncasecmp(upstream_ct, "image/", 6) != 0)
    why = "upstream did not return an image";
  /* SVG is an active document (script, external references) and this route
   * would serve it from the API's own origin; a camera frame is a raster.
   * Refused with its own status — the refusal says nothing about the
   * upstream the caller did not already choose (API-17). */
  if (!why && strncasecmp(upstream_ct, "image/svg", 9) == 0) {
    char lu[URL_REDACT_MAX];
    fprintf(stderr, "[camera-proxy] %s: refused image/svg+xml\n",
            url_redact(url, lu, sizeof lu));
    free(url);
    free(sk.buf);
    if (status) *status = 415;
    return errj("unsupported media type");
  }
  if (why) {
    char lu[URL_REDACT_MAX];
    fprintf(stderr, "[camera-proxy] %s: %s\n", url_redact(url, lu, sizeof lu), why);
    free(url);
    free(sk.buf);
    if (status) *status = 502;
    return errj(CAM_PROXY_GENERIC_ERR);
  }
  free(url);

  snprintf(ct, ct_cap, "%s", upstream_ct);
  cache_put(camera_uid, sk.buf, sk.len, upstream_ct);
  *out_bytes = sk.buf;
  *out_len   = sk.len;
  if (status) *status = 200;
  return NULL;
}
