/* core/favicon.c — see favicon.h. */
#include "favicon.h"
#include "httpclient.h"
#include "../lib/htmlparse.h"
#include "../lib/pagewalk.h"     /* pw_resolve_url */
#include "../lib/joclock.h"

#include <ctype.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define FAV_TTL_ICON_MS  (24LL * 3600 * 1000)
#define FAV_TTL_NONE_MS  (6LL * 3600 * 1000)
#define FAV_TTL_FAIL_MS  (10LL * 60 * 1000)
#define FAV_TIMEOUT_MS   10000

typedef struct {
  char host[256];
  unsigned char *bytes;   /* NULL = no icon */
  size_t len;
  char ctype[24];
  long long expires_ms;
  long long used_ms;
} fav_entry;

static fav_entry g_cache[FAVICON_CACHE_MAX];
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;

int favicon_valid_host(const char *h) {
  if (!h || !*h) return 0;
  size_t n = strlen(h);
  if (n > 253) return 0;
  int dot = 0, alpha = 0;
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)h[i];
    if (c == '.') { if (i == 0 || h[i - 1] == '.') return 0; dot = 1; continue; }
    if (c == '-') continue;
    if (isalpha(c)) { alpha = 1; continue; }
    if (isdigit(c)) continue;
    return 0;                     /* ':' (port, IPv6), '@', '/', '%', … */
  }
  if (!dot || h[n - 1] == '.' || h[n - 1] == '-') return 0;
  /* the last label of a name is never all digits: that is an IPv4 literal */
  const char *last = strrchr(h, '.') + 1;
  int tld_alpha = 0;
  for (const char *p = last; *p; p++) if (isalpha((unsigned char)*p)) tld_alpha = 1;
  if (!alpha || !tld_alpha) return 0;
  if (!strcasecmp(h, "localhost") ||
      (n > 10 && !strcasecmp(h + n - 10, ".localhost"))) return 0;
  return 1;
}

const char *favicon_sniff(const unsigned char *b, size_t n) {
  if (!b) return NULL;
  if (n >= 4 && b[0] == 0 && b[1] == 0 && (b[2] == 1 || b[2] == 2) && b[3] == 0)
    return "image/x-icon";
  if (n >= 8 && !memcmp(b, "\x89PNG\r\n\x1a\n", 8)) return "image/png";
  if (n >= 6 && (!memcmp(b, "GIF87a", 6) || !memcmp(b, "GIF89a", 6))) return "image/gif";
  if (n >= 3 && b[0] == 0xFF && b[1] == 0xD8 && b[2] == 0xFF) return "image/jpeg";
  if (n >= 12 && !memcmp(b, "RIFF", 4) && !memcmp(b + 8, "WEBP", 4)) return "image/webp";
  return NULL;
}

int favicon_link_href(const char *html, char *out, size_t n) {
  if (out && n) out[0] = 0;
  if (!html || !out || n < 2) return 0;
  for (const char *p = html; (p = strchr(p, '<')) != NULL; p++) {
    if (strncasecmp(p, "<link", 5) != 0 ||
        !(p[5] == ' ' || p[5] == '\t' || p[5] == '\n' || p[5] == '\r')) continue;
    const char *end = strchr(p, '>');
    if (!end) return 0;
    size_t tl = (size_t)(end - p);
    if (tl > 2048) continue;
    char tag[2050];
    memcpy(tag, p, tl);
    tag[tl] = 0;
    char rel[128] = "";
    if (!html_attr(tag, "rel", rel, sizeof rel)) continue;
    /* "icon", "shortcut icon", "apple-touch-icon": any rel token naming one,
     * but not "mask-icon" (an SVG mask, which we do not serve). */
    int is_icon = 0;
    char *save = NULL;
    for (char *t = strtok_r(rel, " \t", &save); t; t = strtok_r(NULL, " \t", &save))
      if (!strcasecmp(t, "icon") || !strcasecmp(t, "apple-touch-icon")) is_icon = 1;
    if (!is_icon) continue;
    if (html_attr(tag, "href", out, n) && out[0]) return 1;
  }
  return 0;
}

/* One fetch of `url`; 1 and the icon when it is one, else 0. */
static int fetch_icon(http_client *h, const char *url, unsigned char **out,
                      size_t *len, char *ct, size_t ctn) {
  http_response r = {0};
  int rc = http_request_strict(h, "GET", url, NULL, NULL, 0, FAV_TIMEOUT_MS, 0, 1, &r);
  int ok = 0;
  if (rc == 0 && http_status_complete(&r) && r.body && r.body_len > 0 &&
      r.body_len <= FAVICON_MAX_BYTES) {
    const char *t = favicon_sniff((const unsigned char *)r.body, r.body_len);
    if (t) {
      *out = malloc(r.body_len);
      if (*out) {
        memcpy(*out, r.body, r.body_len);
        *len = r.body_len;
        snprintf(ct, ctn, "%s", t);
        ok = 1;
      }
    }
  }
  http_response_free(&r);
  return ok;
}

/* -1 = the fetch failed (nothing answered), 0 = no icon, 1 = icon. */
static int fetch_host(const char *host, unsigned char **out, size_t *len,
                      char *ct, size_t ctn) {
  http_client *h = http_client_new();
  if (!h) return -1;
  size_t prev = http_download_cap_set(FAVICON_MAX_BYTES + 1);
  char url[300];
  snprintf(url, sizeof url, "https://%s/favicon.ico", host);
  int got = fetch_icon(h, url, out, len, ct, ctn);
  int answered = http_client_host_count(h) > 0 &&
                 http_client_host_status(h, 0) > 0;
  if (!got) {
    snprintf(url, sizeof url, "https://%s/", host);
    http_response r = {0};
    /* The home page is read only for its <link rel=icon>: 2 MiB is ample for
     * a <head>, and this is not a source's response (rule 2 is untouched). */
    http_download_cap_set(FAVICON_PAGE_MAX_BYTES);
    int rc = http_request_strict(h, "GET", url, NULL, NULL, 0, FAV_TIMEOUT_MS, 0, 1, &r);
    http_download_cap_set(FAVICON_MAX_BYTES + 1);
    if (rc == 0 && r.status > 0) answered = 1;
    char href[1024];
    if (rc == 0 && http_status_complete(&r) && r.body &&
        favicon_link_href(r.body, href, sizeof href) &&
        strncasecmp(href, "data:", 5) != 0) {
      char *abs = pw_resolve_url(url, href, PW_RESOLVE_PATHS);
      if (abs && (!strncasecmp(abs, "https://", 8) || !strncasecmp(abs, "http://", 7)))
        got = fetch_icon(h, abs, out, len, ct, ctn);
      free(abs);
    }
    http_response_free(&r);
  }
  http_download_cap_set(prev);
  http_client_free(h);
  return got ? 1 : answered ? 0 : -1;
}

int favicon_get(const char *host_in, unsigned char **out, size_t *len,
                char *ctype, size_t ctype_n) {
  if (out) *out = NULL;
  if (len) *len = 0;
  if (ctype && ctype_n) ctype[0] = 0;
  if (!out || !len || !favicon_valid_host(host_in)) return 400;
  char host[256];
  size_t i = 0;
  for (; host_in[i] && i < sizeof host - 1; i++)
    host[i] = (char)tolower((unsigned char)host_in[i]);
  host[i] = 0;

  long long now = jo_wall_ms();
  pthread_mutex_lock(&g_mu);
  for (int k = 0; k < FAVICON_CACHE_MAX; k++) {
    fav_entry *e = &g_cache[k];
    if (!e->host[0] || strcmp(e->host, host) != 0) continue;
    if (e->expires_ms <= now) break;           /* stale: fetch again */
    e->used_ms = now;
    int st = 404;
    if (e->bytes && (*out = malloc(e->len))) {
      memcpy(*out, e->bytes, e->len);
      *len = e->len;
      if (ctype) snprintf(ctype, ctype_n, "%s", e->ctype);
      st = 200;
    }
    pthread_mutex_unlock(&g_mu);
    return st;
  }
  pthread_mutex_unlock(&g_mu);

  unsigned char *b = NULL; size_t bl = 0; char ct[24] = "";
  int got = fetch_host(host, &b, &bl, ct, sizeof ct);

  pthread_mutex_lock(&g_mu);
  /* the same host's slot, else an empty one, else the least recently used */
  fav_entry *slot = NULL;
  for (int k = 0; k < FAVICON_CACHE_MAX && !slot; k++)
    if (!strcmp(g_cache[k].host, host)) slot = &g_cache[k];
  for (int k = 0; k < FAVICON_CACHE_MAX && !slot; k++)
    if (!g_cache[k].host[0]) slot = &g_cache[k];
  if (!slot) {
    slot = &g_cache[0];
    for (int k = 1; k < FAVICON_CACHE_MAX; k++)
      if (g_cache[k].used_ms < slot->used_ms) slot = &g_cache[k];
  }
  free(slot->bytes);
  memset(slot, 0, sizeof *slot);
  snprintf(slot->host, sizeof slot->host, "%s", host);
  slot->used_ms = now;
  slot->expires_ms = now + (got > 0 ? FAV_TTL_ICON_MS
                          : got == 0 ? FAV_TTL_NONE_MS : FAV_TTL_FAIL_MS);
  if (got > 0 && (slot->bytes = malloc(bl))) {
    memcpy(slot->bytes, b, bl);
    slot->len = bl;
    snprintf(slot->ctype, sizeof slot->ctype, "%s", ct);
  }
  pthread_mutex_unlock(&g_mu);

  if (got > 0) {
    *out = b; *len = bl;
    if (ctype) snprintf(ctype, ctype_n, "%s", ct);
    return 200;
  }
  free(b);
  return 404;
}
