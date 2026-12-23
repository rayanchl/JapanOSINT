/* tests/hpengine_test.c — offline test driver for lib/hpengine.c.
 *
 *   make hptest && ./bin/hpengine_test
 *
 * The engine's whole job is: build a URL from an entity, fetch it, and turn the
 * response into intel_items without inventing anything. This driver replaces the
 * HTTP layer with a fixture table so all of that is checked deterministically
 * with no network — which is also the only way to check it in a sandbox whose
 * egress is policy-blocked.
 *
 * It links the real lib/hpengine.c and the real collectors/sources/hp_uk_deep.c
 * table, so the ABI, the registration macro and one live row's URL construction
 * are covered too. */
#include "../lib/hpengine.h"
#include "../lib/jsonlist.h"
#include "../lib/pagewalk.h"   /* jo_page_max — 18d derives the ceiling, not a literal */
#include "../lib/datetok.h"    /* the window tests name their dates, not literals */
#include "../lib/feedlib.h"
#include "../lib/csv.h"
#include "../core/httpclient.h"
#include "../third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>
#if defined(__APPLE__)
#include <malloc/malloc.h>
#elif defined(__GLIBC__)
#include <malloc.h>
#endif

/* Bytes the allocator holds for this process, or -1 where it cannot be read.
 * Used ONLY by the leak test (30): a per-page leak of an inflated ZIP entry is
 * megabytes per run, which no other observable in this harness shows. Under a
 * sanitizer the figure includes its quarantine of FREED blocks, so the test
 * reads -1 there and is skipped (the sanitizer's own leak check covers it). */
#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#define HPT_ASAN 1
#endif
#endif
#if defined(__SANITIZE_ADDRESS__)
#define HPT_ASAN 1
#endif
static long heap_in_use(void) {
#if defined(HPT_ASAN)
  return -1;
#elif defined(__APPLE__)
  malloc_statistics_t st;
  malloc_zone_statistics(NULL, &st);
  return (long)st.size_in_use;
#elif defined(__GLIBC__) && defined(__GLIBC_PREREQ)
#if __GLIBC_PREREQ(2, 33)
  struct mallinfo2 mi = mallinfo2();
  return (long)mi.uordblks;
#else
  return -1;
#endif
#else
  return -1;
#endif
}

/* ── stub registry (the real one lives in registry.c) ────────────────────── */
static const source_def *g_defs[2048];
static int g_ndefs = 0;
void registry_add(const source_def *d) { if (g_ndefs < 2048) g_defs[g_ndefs++] = d; }
static const source_def *find_def(const char *id) {
  for (int i = 0; i < g_ndefs; i++) if (!strcmp(g_defs[i]->id, id)) return g_defs[i];
  return NULL;
}

/* ── stub HTTP: fixtures keyed by URL substring ──────────────────────────── */
/* `len` is 0 for a text body (strlen) and the byte count for a binary one —
 * a ZIP holds NULs, which strdup would cut at the first. */
typedef struct { const char *match, *body; long status; size_t len; const char *set_cookie; } fixture;
static fixture g_fx[16];
static int g_nfx = 0;
static char g_last_url[2048];
static char g_last_body[2048];
static char g_last_hdrs[1024];
static int  g_ncalls = 0;
/* The headers of EACH call, in order — a later page's request must be checked
 * on its own, and g_last_hdrs only ever holds the final one. */
static char g_call_hdrs[16][512];
/* SESSIONS (hpengine.h `session`, `form_url`). core/httpclient.c is not
 * linked, so a session client is this stub: ONE cookie, which a fixture with
 * `set_cookie` sets and every later request through the same client carries
 * (recorded per call in g_call_cookie). A request on no client (ctx.http is
 * NULL here) carries none — exactly what a non-session run's requests share. */
struct http_client { char cookie[128]; };
static char g_call_cookie[16][128];
static int  g_sess_new, g_sess_free, g_sess_absorb;
http_client *http_client_new_session(void) { g_sess_new++; return calloc(1, sizeof(http_client)); }
void http_client_free(http_client *c) { if (c) g_sess_free++; free(c); }
void http_client_absorb(http_client *dst, const http_client *src) { (void)dst; if (src) g_sess_absorb++; }
/* A fixture status that answers 304 Not Modified (no body) unless the request
 * carries `Cache-Control: no-cache`, and then 200 with the fixture's body: a
 * cache on the path answering for a page it never fetched, and the one retry
 * that asks it to go back to the origin. */
#define FX_304_UNLESS_NOCACHE 1304
/* A fixture status that makes http_request RETURN NON-ZERO — a transport
 * failure, where there is no HTTP status at all. The engine reads that as
 * fst = -1, and it is the only way to reach the TLS branch of the
 * fetch-failure record (test 53). */
#define FX_TRANSPORT_FAIL     1999
/* A fixture status that answers 206 as a BYTE-RANGE SLICE (range_slice = 1:
 * what httpclient.c sets when the request sent Range: or the response carried
 * Content-Range). A plain 206 fixture is a paging server's whole page. */
#define FX_206_SLICE          1206
/* What http_last_tls_cause() reports. The real one is thread-local state in
 * core/httpclient.c, which this harness does not link. */
static int g_fx_tls = HTTP_TLS_NONE;
/* Milliseconds every stub request takes — for the detail TIME budget, which
 * nothing else in this harness can exercise. 0 everywhere else. */
static int  g_fx_delay_ms = 0;

static void fx_reset(void) { g_nfx = 0; g_ncalls = 0; g_last_url[0] = 0;
                             g_last_body[0] = 0; g_last_hdrs[0] = 0;
                             g_fx_tls = HTTP_TLS_NONE;
                             memset(g_call_hdrs, 0, sizeof g_call_hdrs);
                             memset(g_call_cookie, 0, sizeof g_call_cookie); }
static void fx_add(const char *match, long status, const char *body) {
  if (g_nfx < 16) g_fx[g_nfx++] = (fixture){ match, body, status, 0, NULL };
}
static void fx_add_cookie(const char *match, long status, const char *body, const char *cookie) {
  if (g_nfx < 16) g_fx[g_nfx++] = (fixture){ match, body, status, 0, cookie };
}
static void fx_add_bin(const char *match, long status, const char *body, size_t len) {
  if (g_nfx < 16) g_fx[g_nfx++] = (fixture){ match, body, status, len, NULL };
}

int http_request(http_client *c, const char *method, const char *url,
                 const char *const *headers, const char *body, size_t body_len,
                 int timeout_ms, int retries, http_response *out) {
  (void)method; (void)timeout_ms; (void)retries;
  g_ncalls++;
  if (g_ncalls <= 16)
    snprintf(g_call_cookie[g_ncalls - 1], sizeof g_call_cookie[0], "%s", c ? c->cookie : "");
  if (g_fx_delay_ms > 0) {
    struct timespec d = { g_fx_delay_ms / 1000, (long)(g_fx_delay_ms % 1000) * 1000000L };
    nanosleep(&d, NULL);
  }
  snprintf(g_last_url, sizeof g_last_url, "%s", url);
  snprintf(g_last_body, sizeof g_last_body, "%.*s", (int)body_len, body ? body : "");
  g_last_hdrs[0] = 0;
  for (int i = 0; headers && headers[i]; i++) {
    strncat(g_last_hdrs, headers[i], sizeof g_last_hdrs - strlen(g_last_hdrs) - 2);
    strncat(g_last_hdrs, "\n", sizeof g_last_hdrs - strlen(g_last_hdrs) - 1);
  }
  if (g_ncalls <= 16)
    snprintf(g_call_hdrs[g_ncalls - 1], sizeof g_call_hdrs[0], "%s", g_last_hdrs);
  out->status = 404; out->body = NULL; out->body_len = 0; out->range_slice = 0;
  for (int i = 0; i < g_nfx; i++) {
    /* "BODY:<s>" matches the POST body instead of the url (body paging). */
    int hit = !strncmp(g_fx[i].match, "BODY:", 5)
              ? strstr(g_last_body, g_fx[i].match + 5) != NULL
              : strstr(url, g_fx[i].match) != NULL;
    if (hit) {
      out->status = g_fx[i].status;
      if (c && g_fx[i].set_cookie)
        snprintf(c->cookie, sizeof c->cookie, "%s", g_fx[i].set_cookie);
      /* No status, no body: the exchange never completed. */
      if (out->status == FX_TRANSPORT_FAIL) {
        out->status = 0; out->body = NULL; out->body_len = 0; return 1;
      }
      if (out->status == FX_304_UNLESS_NOCACHE) {
        if (!strstr(g_last_hdrs, "Cache-Control: no-cache")) { out->status = 304; return 0; }
        out->status = 200;
      }
      if (out->status == FX_206_SLICE) { out->status = 206; out->range_slice = 1; }
      if (g_fx[i].body && g_fx[i].len) {
        out->body = malloc(g_fx[i].len + 1);
        if (out->body) {
          memcpy(out->body, g_fx[i].body, g_fx[i].len);
          out->body[g_fx[i].len] = 0;
          out->body_len = g_fx[i].len;
        }
        return 0;
      }
      out->body = g_fx[i].body ? strdup(g_fx[i].body) : NULL;
      out->body_len = out->body ? strlen(out->body) : 0;
      return 0;
    }
  }
  return 0;                     /* completed exchange, 404 */
}
void http_response_free(http_response *r) { if (r) { free(r->body); r->body = NULL; } }
/* The TLS-cause accessors (open item D1-bis). core/httpclient.c is not linked
 * here, so the cause is whatever a test set — and the LABEL and REMEDY are the
 * real strings' SHAPE rather than their text, because what this harness can
 * check is that the engine puts them in the record and keys them on the cause,
 * not what a sentence in another file says. test_http_tls_cause.c owns the
 * classifier and the wording. */
int http_last_tls_cause(void) { return g_fx_tls; }
static const char *g_fx_eff_host = "";
const char *http_last_effective_host(void) { return g_fx_eff_host; }
/* A host-level credential refusal (SEC_CONTACT): whatever a test set. */
static const char *g_fx_cred = NULL;
const char *http_credential_refusal(void) { return g_fx_cred; }
void http_credential_refusal_reset(void) {}
int http_last_body_over(void) { return 0; }
const char *http_tls_cause_label(int cause) {
  return cause == HTTP_TLS_NONE ? "" : "STUB-LABEL";
}
const char *http_tls_cause_remedy(int cause) {
  return cause == HTTP_TLS_NONE ? "" : "STUB-REMEDY";
}
/* The slug is a fixed vocabulary the records are queried on, so the stub keeps
 * the real one's values (test_http_tls_cause.c pins the real function). */
const char *http_tls_cause_name(int cause) {
  switch (cause) {
    case HTTP_TLS_NO_LOCAL_ISSUER:   return "no_local_issuer";
    case HTTP_TLS_EXPIRED:           return "expired";
    case HTTP_TLS_NOT_YET_VALID:     return "not_yet_valid";
    case HTTP_TLS_HOSTNAME_MISMATCH: return "hostname_mismatch";
    case HTTP_TLS_SELF_SIGNED:       return "self_signed";
    case HTTP_TLS_REVOKED:           return "revoked";
    case HTTP_TLS_UNRECOGNIZED_NAME: return "unrecognized_name";
    case HTTP_TLS_HANDSHAKE:         return "handshake";
    case HTTP_TLS_NONE:              return "none";
    default:                         return "other";
  }
}
/* lib/jsonlist.c is linked for jsonlist_next_page(), the paging decision the
 * page_walk rows share with every VJSON collector (and lib/pagewalk.c because
 * jsonlist.c calls into it). The operator URL override and the feed key hash
 * are not exercised here, so they are stubbed; the VJSON fetcher reads the same
 * fixture table, so jsonlist_emit_paged() — the VJSON walk itself — is testable
 * here too (test 31). Every fetch in this test goes through http_request(). */
static long g_feed_status;
cJSON *feed_get_json(http_client *h, const char *url, int t) {
  http_response r = {0};
  http_request(h, "GET", url, NULL, NULL, 0, t, 0, &r);
  cJSON *doc = (r.status == 200 && r.body) ? cJSON_Parse(r.body) : NULL;
  g_feed_status = (r.status == 200 && r.body && !doc) ? FEED_ST_UNPARSED : r.status;
  http_response_free(&r);
  return doc;
}
/* lib/jsonlist.c and lib/pagewalk.c ask feedlib what a failed fetch met; this
 * stub's feed_get_json above records it the same way. */
long feed_last_json_status(void) { return g_feed_status; }
void feed_last_json_status_reset(void) { g_feed_status = FEED_ST_UNKNOWN; }
void feed_status_describe(long st, char *out, size_t cap) {
  if (st == FEED_ST_TRANSPORT)      snprintf(out, cap, "a transport failure");
  else if (st == FEED_ST_UNPARSED)  snprintf(out, cap, "an HTTP 2xx whose body was not JSON");
  else if (st > 0)                  snprintf(out, cap, "HTTP %ld", st);
  else                              snprintf(out, cap, "an unrecorded failure");
}
const char *url_override_apply(const char *url) { return url; }
void feed_hash_key(char *out21, const char *const *parts, int n) {
  (void)parts; (void)n; if (out21) out21[0] = 0;
}

/* ── capturing sink ──────────────────────────────────────────────────────── */
#define MAXCAP 64
typedef struct { char title[256], key[256], props[8192], link[512], rtype[64];
                 int has_geo; double lat, lon; } cap;
static cap g_cap[MAXCAP];
static int g_ncap = 0;
/* The WHOLE properties_json of each captured row — `props` above is bounded,
 * and a record carrying thousands of fields puts its `_fields_dropped` stamp
 * past the bound (test 36). */
static char *g_full[MAXCAP];
/* The item's geometry column, whole (test 67). */
static char *g_geomcap[MAXCAP];

/* A cancel the watchdog would set mid-run: after this many records (0 = never). */
static volatile int g_cancel_flag;
static int g_cancel_after;
static int cap_emit(struct intel_sink *s, const intel_item *it) {
  (void)s;
  if (g_ncap >= MAXCAP) return -1;
  if (g_cancel_after && g_ncap + 1 >= g_cancel_after) g_cancel_flag = 1;
  free(g_full[g_ncap]);
  g_full[g_ncap] = strdup(it->properties_json ? it->properties_json : "");
  free(g_geomcap[g_ncap]);
  g_geomcap[g_ncap] = it->geometry_geojson ? strdup(it->geometry_geojson) : NULL;
  cap *c = &g_cap[g_ncap++];
  snprintf(c->title, sizeof c->title, "%s", it->title ? it->title : "");
  snprintf(c->key,   sizeof c->key,   "%s", it->remote_key ? it->remote_key : "");
  snprintf(c->props, sizeof c->props, "%s", it->properties_json ? it->properties_json : "");
  snprintf(c->link,  sizeof c->link,  "%s", it->link ? it->link : "");
  snprintf(c->rtype, sizeof c->rtype, "%s", it->record_type ? it->record_type : "");
  c->has_geo = it->has_geo; c->lat = it->lat; c->lon = it->lon;
  return 1;
}

static int g_fail = 0;
static void ok(int cond, const char *what) {
  printf("%s  %s\n", cond ? "  ok  " : "FAIL  ", what);
  if (!cond) g_fail++;
}

static int run_source(const char *id, const char *entity) {
  g_ncap = 0;
  const source_def *d = find_def(id);
  if (!d) { printf("FAIL  no such source %s\n", id); g_fail++; return -99; }
  intel_sink sink = { .ctx = NULL, .emit = cap_emit };
  source_ctx ctx = { .source_id = id, .entity = entity };
  return d->run(&ctx, &sink);
}

/* The reading position a run stored (source.h's resume_out). `g_res_set` tells
 * "stored nothing" apart from "was never asked", which is the difference
 * between a completed cycle and a row that does not cycle at all. */
static char g_res_out[1024];
static int  g_res_set;
static void res_capture(const struct source_ctx *ctx, const char *token) {
  (void)ctx;
  g_res_set = 1;
  snprintf(g_res_out, sizeof g_res_out, "%s", token ? token : "");
}
static int g_sup_calls;
static long long g_sup_start;
static long long sup_capture(const struct source_ctx *ctx, long long cycle_start) {
  (void)ctx;
  g_sup_calls++;
  g_sup_start = cycle_start;
  return 7;
}
static int run_source_resume(const char *id, const char *entity,
                             const char *resume_in) {
  g_ncap = 0;
  g_res_set = 0;
  g_res_out[0] = 0;
  g_sup_calls = 0;
  g_sup_start = 0;
  const source_def *d = find_def(id);
  if (!d) { printf("FAIL  no such source %s\n", id); g_fail++; return -99; }
  intel_sink sink = { .ctx = NULL, .emit = cap_emit };
  source_ctx ctx = { .source_id = id, .entity = entity,
                     .resume_in = resume_in, .resume_out = res_capture,
                     .supersede = sup_capture };
  g_cancel_flag = 0;
  if (g_cancel_after) ctx.cancel = &g_cancel_flag;
  return d->run(&ctx, &sink);
}

/* ── the table under test ────────────────────────────────────────────────── */
static const hp_source T[] = {
  /* One "lon,lat" field (CALIL's geocode), and the lat,lon order for the
   * other declaration. */
  { .id = "T_GEO_PAIR", .name = "paired coords", .url = "https://x.test/geo?q={q}",
    .array_path = "libs", .title_keys = "formal", .id_keys = "libid",
    .lonlat_key = "geocode", .record_type = "t-lib", .free_tier = 1, .description = "d" },
  { .id = "T_GEO_AUTO", .name = "undeclared coords", .url = "https://x.test/geoauto?q={q}",
    .array_path = "r", .title_keys = "name", .id_keys = "id",
    .record_type = "t-auto", .free_tier = 1, .description = "d" },
  { .id = "T_GEO_PAIR2", .name = "paired coords lat first", .url = "https://x.test/geo2?q={q}",
    .array_path = "libs", .title_keys = "formal", .id_keys = "libid",
    .latlon_key = "pos", .record_type = "t-lib", .free_tier = 1, .description = "d" },

  { .id = "T_JSON", .name = "json list", .url = "https://x.test/s?q={q}&d={qd}",
    .array_path = "results", .title_keys = "legalName", .id_keys = "orgno",
    .record_type = "t-company", .link_tmpl = "https://x.test/c/{v}", .link_keys = "orgno",
    .free_tier = 1, .description = "d" },

  { .id = "T_DEEP", .name = "json list + detail", .url = "https://x.test/list?q={q}",
    .array_path = "items", .title_keys = "name", .id_keys = "num",
    .detail_url = "https://x.test/detail/{v}", .detail_key = "num", .detail_max = 2,
    .record_type = "t-deep", .free_tier = 1, .description = "d" },

  { .id = "T_DEEP_PATH", .name = "detail value is a site-relative path",
    .url = "https://x.test/plist?q={q}", .array_path = "items",
    .title_keys = "name", .id_keys = "link",
    .detail_url = "https://x.test/api/content{v}", .detail_key = "link",
    .record_type = "t-deep", .free_tier = 1, .description = "d" },

  { .id = "T_AUTO", .name = "auto array discovery", .url = "https://x.test/auto?q={q}",
    .record_type = "t-auto", .free_tier = 1, .description = "d" },

  { .id = "T_CSV", .name = "headerless csv", .url = "https://x.test/f.csv",
    .mode = HP_CSV, .csv_no_header = 1, .filter_query = 1,
    .title_keys = "col1", .id_keys = "col0", .record_type = "t-csv",
    .free_tier = 1, .description = "d" },

  { .id = "T_HTML", .name = "html anchors", .url = "https://x.test/h?q={q}",
    .mode = HP_HTML, .href_must = "/rec/", .base = "https://x.test",
    .record_type = "t-html", .free_tier = 1, .description = "d" },

  /* An anchor CALENDAR: every link matches href_must and every label is a day
   * number, which the 3-character minimum rejects. Test 57. */
  { .id = "T_HTML_CAL", .name = "html day-number calendar",
    .url = "https://x.test/cal.html", .interval = 3600,
    .mode = HP_HTML, .href_must = "/day/", .base = "https://x.test",
    .record_type = "t-cal", .free_tier = 1, .description = "d" },

  /* empty_when: the upstream's own "nothing matched" text, one row per mode
   * driver that can come back empty (test 101). */
  { .id = "T_EW_HTML", .name = "ew html", .url = "https://x.test/ewh?q={q}",
    .mode = HP_HTML, .href_must = "/rec/", .base = "https://x.test",
    .empty_when = "No results found, \xe8\xa9\xb2\xe5\xbd\x93\xe3\x81\x99\xe3\x82\x8b"
                  "\xe3\x83\x87\xe3\x83\xbc\xe3\x82\xbf\xe3\x81\xaf\xe3\x81\x82"
                  "\xe3\x82\x8a\xe3\x81\xbe\xe3\x81\x9b\xe3\x82\x93",
    .record_type = "t-html", .free_tier = 1, .description = "d" },
  { .id = "T_EW_JSON", .name = "ew json", .url = "https://x.test/ewj?q={q}",
    .array_path = "results", .title_keys = "name", .id_keys = "id",
    .empty_when = "No results found,No matching companies",
    .record_type = "t-ew", .free_tier = 1, .description = "d" },
  { .id = "T_EW_XML", .name = "ew xml", .url = "https://x.test/ewx?q={q}",
    .mode = HP_XML, .array_path = "target", .title_keys = "name", .id_keys = "ref",
    .empty_when = "No results found",
    .record_type = "t-xml", .free_tier = 1, .description = "d" },
  { .id = "T_EW_CSV", .name = "ew csv", .url = "https://x.test/ewc.csv?q={q}",
    .mode = HP_CSV, .title_keys = "name", .id_keys = "id",
    .empty_when = "No results found",
    .record_type = "t-csv", .free_tier = 1, .description = "d" },

  /* The data URL is PUBLISHED on an index page, not fixed (hpengine.h
   * index_url). Kawasaki city stamps its licence CSVs with the month and
   * offers no stable path, so a baked-in URL works until the next refresh and
   * then 404s — nine rows were dead that way, and one had been renamed rather
   * than re-dated, which no date arithmetic would have caught. The declared
   * .url stays as the endpoint of record; index_url overrides it at run time. */
  { .id = "T_INDEX", .name = "data url found on an index page",
    .url = "https://x.test/data/old202401.csv",
    .index_url = "https://x.test/portal.html", .index_href_must = "riyoujo",
    .mode = HP_CSV, .csv_no_header = 1, .interval = 3600,
    .title_keys = "col1", .id_keys = "col0",
    .record_type = "t-index", .free_tier = 1, .description = "d" },

  { .id = "T_INDEX_MISS", .name = "index page holds no matching link",
    .url = "https://x.test/data/old202401.csv",
    .index_url = "https://x.test/portal.html", .index_href_must = "nosuchfile",
    .mode = HP_CSV, .csv_no_header = 1, .interval = 3600,
    .record_type = "t-index-miss", .free_tier = 1, .description = "d" },

  { .id = "T_KEYED", .name = "key gated", .url = "https://x.test/k?q={q}",
    .key_env = "HP_TEST_KEY", .headers = { "Authorization: Basic {keyb64}", NULL },
    .record_type = "t-keyed", .free_tier = 1, .description = "d" },

  { .id = "T_DOMAIN_ONLY", .name = "domain gated", .url = "https://x.test/d?h={qh}",
    .want = HP_DOMAIN, .record_type = "t-dom", .free_tier = 1, .description = "d" },

  { .id = "T_POST", .name = "post body", .url = "https://x.test/p",
    .post_body = "{\"q\":\"{Q}\"}", .array_path = "hits",
    .record_type = "t-post", .free_tier = 1, .description = "d" },

  /* 64. A coordinate entity split into two parameters. */
  { .id = "T_LATLON", .name = "coordinate pair", .url = "https://x.test/near?lat={qlat}&lon={qlon}&r=5",
    .array_path = "hits", .record_type = "t-latlon", .free_tier = 1, .description = "d" },
  /* 65. A cursor spent in the BODY of the next POST (OSV's page_token). */
  { .id = "T_BODY_CURSOR", .name = "body cursor", .url = "https://x.test/bq",
    .post_body = "{\"pkg\":\"{Q}\"}", .array_path = "vulns", .id_keys = "id",
    .next_path = "next_page_token",
    .next_body = "{\"pkg\":\"{Q}\",\"page_token\":\"{v}\"}", .page_max = 5,
    .record_type = "t-bodycur", .free_tier = 1, .description = "d" },
  /* 78. A snapshot of one EDITION: the edition is read off an index page
   * (index_capture), the walk cycles, and a completed cycle supersedes. */
  { .id = "T_SNAP", .name = "snapshot of the newest edition",
    .index_url = "https://x.test/edidx", .index_href_must = "/ed_", .index_capture = "/ed_",
    .url = "https://x.test/sn?ed={idx}&all=1",
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .page_param = "offset", .page_size = 2, .page_max = 2, .page_resume = 1,
    .snapshot = 1, .interval = 3600,
    .record_type = "t-snap", .free_tier = 1, .description = "d" },
  /* 66f. An entity inside a quoted SQL string. */
  { .id = "T_ERRARR", .name = "error array, no path", .url = "https://x.test/errarr?q={q}",
    .id_keys = "Domain", .record_type = "t-errarr", .interval = 0 },
  { .id = "T_QJSON", .name = "json literal", .url = "https://x.test/qjson",
    .post_body = "{\"email\":\"{qjson}\"}", .array_path = "rows", .id_keys = "id",
    .record_type = "t-qjson", .interval = 0 },
  { .id = "T_QSQL", .name = "sql literal", .url = "https://x.test/sql?w='{qsql}'",
    .array_path = "rows", .id_keys = "id", .record_type = "t-qsql",
    .free_tier = 1, .description = "d" },
  /* 65c. The control: the same row without next_body. */
  { .id = "T_BODY_CURSOR_OFF", .name = "body cursor, undeclared", .url = "https://x.test/bq",
    .post_body = "{\"pkg\":\"{Q}\"}", .array_path = "vulns", .id_keys = "id",
    .record_type = "t-bodycur", .free_tier = 1, .description = "d" },

  /* 71. {qptr}: the reverse-DNS name of an IP entity (a PTR question). */
  { .id = "T_PTR", .name = "ptr", .url = "https://x.test/dns?name={qptr}&type=PTR",
    .array_path = "Answer", .id_keys = "data", .record_type = "t-ptr",
    .free_tier = 1, .description = "d" },
  /* 77. {qbin}: an issuer lookup sends the card prefix, never the number. */
  { .id = "T_QBIN", .name = "qbin", .url = "https://x.test/bin/{qbin}",
    .array_path = ".", .require_keys = "scheme", .record_type = "t-qbin",
    .free_tier = 1, .description = "d" },
  /* 76. {qaddr}: a public address the host entity resolves to. */
  { .id = "T_QADDR", .name = "qaddr",
    .url = "https://x.test/ep?host={qh}&s={qaddr}&fromCache=on",
    .array_path = ".", .id_keys = "ipAddress", .require_keys = "ipAddress",
    .record_type = "t-qaddr", .free_tier = 1, .description = "d" },
  /* 72. OAuth: a key "id:secret" exchanged for a bearer token once a run. */
  { .id = "T_OAUTH", .name = "oauth", .url = "https://x.test/api?q={q}",
    .key_env = "HP_TEST_OAUTH", .token_url = "https://auth.test/token",
    .token_body = "grant_type=client_credentials&client_id={key1}&client_secret={key2}",
    .headers = { "Authorization: Bearer {token}", NULL },
    .array_path = "hits", .id_keys = "id", .record_type = "t-oauth",
    .free_tier = 1, .description = "d" },
  /* 75. key_env2: the two halves of a credential in two variables. */
  { .id = "T_OAUTH2", .name = "oauth two vars", .url = "https://x.test/api?q={q}",
    .key_env = "HP_TEST_CID", .key_env2 = "HP_TEST_CSEC",
    .token_url = "https://auth.test/token",
    .token_body = "client_id={key1}&client_secret={key2}",
    .headers = { "Authorization: Bearer {token}", "X-Basic: {keybasic}", NULL },
    .array_path = "hits", .id_keys = "id", .record_type = "t-oauth2",
    .free_tier = 1, .description = "d" },
  /* 74. {qpath}: a record named by two path segments. */
  { .id = "T_QPATH", .name = "path", .url = "https://x.test/companies/{qpath}",
    .array_path = ".", .record_type = "t-qpath", .free_tier = 1, .description = "d" },
  /* 73. {keybasic}: a basic-auth pair stored whole, base64'd as given. */
  { .id = "T_KEYBASIC", .name = "basic pair", .url = "https://x.test/kb?q={q}",
    .key_env = "HP_TEST_PAIR", .headers = { "Authorization: Basic {keybasic}", NULL },
    .array_path = "hits", .record_type = "t-kb", .free_tier = 1, .description = "d" },

  { .id = "T_ICAO", .name = "icao24 gated", .url = "https://x.test/i?h={ql}",
    .want = HP_ICAO24, .array_path = "ac", .title_keys = "r", .id_keys = "hex",
    .record_type = "t-icao", .free_tier = 1, .description = "d" },

  { .id = "T_PAGE_NEXT", .name = "next-link pagination", .url = "https://x.test/pn?q={q}",
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .next_path = "next", .record_type = "t-page", .free_tier = 1, .description = "d" },

  { .id = "T_PAGE_PARAM", .name = "offset pagination", .url = "https://x.test/po?q={q}",
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .page_param = "offset", .page_size = 2,
    .record_type = "t-page", .free_tier = 1, .description = "d" },
  /* A collection read over a CYCLE: the same offset walk, bounded to two pages
   * a run, storing where it stopped (test 40). */
  { .id = "T_RESUME", .name = "cycled offset pagination",
    .url = "https://x.test/rz?all=1",
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .page_param = "offset", .page_size = 2, .page_max = 2, .page_resume = 1,
    .interval = 3600,
    .record_type = "t-page", .free_tier = 1, .description = "d" },
  /* Same row with a date token: a stored URL would pin one day, so the engine
   * must refuse to cycle it (test 40c). */
  { .id = "T_RESUME_DATED", .name = "cycled walk with a date token",
    .url = "https://x.test/rd?day={date:%Y-%m-%d}",
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .page_param = "offset", .page_size = 2, .page_max = 2, .page_resume = 1,
    .interval = 3600,
    .record_type = "t-page", .free_tier = 1, .description = "d" },
  /* A collection whose only slicing axis is a DATE: the upstream honours no
   * offset at all, so the cycle walks date windows forward instead of pages
   * (test 41). window_from is far enough back that the walk starts there and
   * is nowhere near caught up, whatever day the suite runs on. */
  { .id = "T_WINDOW", .name = "date-window cycle",
    .url = "https://x.test/wz?from={wstart}&to={wend}",
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .interval = 86400, .window_days = 7, .window_from = "2020-01-01",
    .record_type = "t-page", .free_tier = 1, .description = "d" },
  /* A window row with a strftime format on the tokens, and no window_from, so
   * it is a live tail with no backfill (tests 41c, 41d). */
  { .id = "T_WINDOW_TAIL", .name = "date-window live tail",
    .url = "https://x.test/wt?d={wstart:%Y%m%d}-{wend:%Y%m%d}",
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .interval = 86400, .window_days = 3,
    .record_type = "t-page", .free_tier = 1, .description = "d" },
  /* window_days with no {wstart}/{wend} token anywhere: nothing to slice, so
   * the engine must refuse rather than read one window and look complete
   * (test 41e). It declares page_resume too, which window_days would own if
   * the window were active — here it must not be. */
  { .id = "T_WINDOW_NOTOK", .name = "window_days with no window token",
    .url = "https://x.test/rz?all=1",
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .page_param = "offset", .page_size = 2, .page_max = 2, .page_resume = 1,
    .interval = 86400, .window_days = 7, .window_from = "2020-01-01",
    .record_type = "t-page", .free_tier = 1, .description = "d" },
  /* The same walk with a row-declared conditional header: it belongs to the
   * first request only (test 9f-sexies). */
  { .id = "T_PAGE_COND", .name = "offset pagination, conditional first request",
    .url = "https://x.test/pc?q={q}",
    .headers = { "If-None-Match: \"v1\"" },
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .page_param = "offset", .page_size = 2,
    .record_type = "t-page", .free_tier = 1, .description = "d" },

  /* A hypermedia API whose link array is NOT ordered with `next` first. Selecting
   * it positionally is what breaks when a server reorders its links. */
  { .id = "T_PAGE_REL", .name = "next selected by rel", .url = "https://x.test/pr?q={q}",
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .next_path = "links.rel=next.href",
    .record_type = "t-page", .free_tier = 1, .description = "d" },

  /* XML: the shape the primary sanctions lists actually ship in. `target` is
   * the record; each carries leaf fields and one nested block. */
  { .id = "T_XML", .name = "xml records", .url = "https://x.test/x?q={q}",
    .mode = HP_XML, .array_path = "target",
    .title_keys = "name", .id_keys = "ref",
    .record_type = "t-xml", .free_tier = 1, .description = "d" },

  /* XML with no array_path: the engine must find the repeated element itself. */
  { .id = "T_XML_AUTO", .name = "xml autodetect", .url = "https://x.test/xa?q={q}",
    .mode = HP_XML, .title_keys = "name",
    .record_type = "t-xml", .free_tier = 1, .description = "d" },

  /* A row whose URL ALREADY binds its page parameter — the shape of every API
   * that requires the parameter on the first request (PNCP answers 400 without
   * `pagina`). The engine used to APPEND, producing `…&pagina=1&pagina=2`, and
   * a server that reads the first occurrence then served page 1 for the whole
   * walk: N pages emitted, one page stored, run rc=0. 103 rows in the tree are
   * this shape. */
  { .id = "T_PAGE_INURL", .name = "page param already in the url",
    .url = "https://x.test/piu?q={q}&pagina=1",
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .page_param = "pagina", .page_start = 1,
    .record_type = "t-page", .free_tier = 1, .description = "d" },

  /* A 0-based page-numbered API. Without page_zero_based the engine coerces the
   * unset page_start to 1 and computes the first extra page as 2, skipping 1. */
  { .id = "T_PAGE_ZERO", .name = "zero-based paging", .url = "https://x.test/pz?q={q}",
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .page_param = "page", .page_zero_based = 1,
    .record_type = "t-page", .free_tier = 1, .description = "d" },

  /* ArcGIS-shaped offset walk: the parameter is `resultOffset` (capital O) and
   * the URL binds resultOffset=0 on the first request. The engine used to
   * coerce page_start to 1 for any parameter without a lowercase "offset", so
   * it asked for 0, then step+1, 2·step+1 — one record lost per page boundary. */
  { .id = "T_PAGE_RESULTOFFSET", .name = "resultOffset walk",
    .url = "https://x.test/ro?q={q}&resultOffset=0",
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .page_param = "resultOffset", .page_size = 2,
    .record_type = "t-page", .free_tier = 1, .description = "d" },

  /* A 1-based offset API (OpenSearch `startIndex=1`): the walk must continue
   * from the URL's own 1, i.e. 1, 3, 5 — reading the URL is right both ways. */
  { .id = "T_PAGE_STARTINDEX1", .name = "1-based startIndex walk",
    .url = "https://x.test/si?q={q}&startIndex=1",
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .page_param = "startIndex", .page_size = 2,
    .record_type = "t-page", .free_tier = 1, .description = "d" },

  { .id = "T_CAPPED", .name = "declared cap", .url = "https://x.test/cap?q={q}",
    .array_path = "items", .title_keys = "name", .id_keys = "id", .max_items = 2,
    .record_type = "t-cap", .free_tier = 1, .description = "d" },

  { .id = "T_DEEP_ALL", .name = "deepen every record", .url = "https://x.test/da?q={q}",
    .array_path = "items", .title_keys = "name", .id_keys = "num",
    .detail_url = "https://x.test/d2/{v}", .detail_key = "num",
    .record_type = "t-deepall", .free_tier = 1, .description = "d" },

  /* The rows below declare NO paging of their own and opt into page_walk:
   * walk on the upstream's own evidence, by the decision every VJSON collector
   * makes (jsonlist_next_page). A row moved from VJSON onto this engine to walk
   * its detail hop must not lose its later pages. */
  { .id = "T_PAGE_AUTO", .name = "undeclared paging, server next link",
    .url = "https://x.test/pa?q={q}", .array_path = "items",
    .title_keys = "name", .id_keys = "id",
    .page_walk = 1,
    .record_type = "t-auto-page", .free_tier = 1, .description = "d" },

  { .id = "T_PAGE_CURSOR", .name = "undeclared paging, declared page size",
    .url = "https://x.test/pc?limit=2&offset=0", .array_path = "items",
    .title_keys = "name", .id_keys = "id", .interval = 3600,
    .page_walk = 1,
    .record_type = "t-auto-cursor", .free_tier = 1, .description = "d" },

  { .id = "T_PAGE_SHORT", .name = "undeclared paging, short first page",
    .url = "https://x.test/ps?limit=5", .array_path = "items",
    .title_keys = "name", .id_keys = "id", .interval = 3600,
    .page_walk = 1,
    .record_type = "t-auto-short", .free_tier = 1, .description = "d" },

  /* A full page, no next link, and a page size the walk does not recognise at
   * all (`pageLen`): the walk stops without guessing a cursor — and says so
   * in-band, because the body ALSO declares a total bigger than what arrived,
   * which is the upstream's own evidence that more exists.
   *
   * This used to be spelled `maxFeatures=2`, as an example of a size the walk
   * recognises and cannot move. That class is empty since 2026-10-25:
   * `maxFeatures`/`startIndex` and `resultRecordCount`/`resultOffset` are
   * PAGERS families now, so every size jl_declared_size() recognises has a
   * cursor the walk can advance (T_PAGE_ARCGIS below pins that). An
   * unrecognised spelling is the remaining way to reach this path, which is
   * why the fixture names one — and the declared total is what makes the
   * disclosure fire, since a full page of an unknown size is not by itself
   * evidence of anything. */
  { .id = "T_PAGE_STUCK", .name = "full page, nothing to advance",
    .url = "https://x.test/pk?pageLen=2", .array_path = "items",
    .title_keys = "name", .id_keys = "id", .interval = 3600, .page_walk = 1,
    .record_type = "t-auto-stuck", .free_tier = 1, .description = "d" },

  /* ArcGIS REST: `resultRecordCount` is the page size and `resultOffset` the
   * cursor that goes with it — a PAGERS family since 2026-10-25. Before that
   * the pair sat on jl_declared_size()'s EXTRA list, so a row declaring one
   * made a single request forever and disclosed the full page as truncation.
   * The URL names no offset, so the walk writes the family's first one
   * itself. */
  { .id = "T_PAGE_ARCGIS", .name = "arcgis resultRecordCount/resultOffset",
    .url = "https://x.test/pq?resultRecordCount=2", .array_path = "items",
    .title_keys = "name", .id_keys = "id", .interval = 3600, .page_walk = 1,
    .record_type = "t-auto-arcgis", .free_tier = 1, .description = "d" },

  /* WFS 1.x: `maxFeatures` with `startIndex` (WFS 2.0's spelling for the same
   * cursor), the other half of the same change. This row carries the cursor
   * already, which is the shape the eight BfS radiation rows were given. */
  { .id = "T_PAGE_WFS", .name = "wfs maxFeatures/startIndex",
    .url = "https://x.test/pw?maxFeatures=2&startIndex=0", .array_path = "items",
    .title_keys = "name", .id_keys = "id", .interval = 3600, .page_walk = 1,
    .record_type = "t-auto-wfs", .free_tier = 1, .description = "d" },

  /* `rp` is flexigrid's page size (taginfo), paired with a `page` cursor. */
  { .id = "T_PAGE_PROVEN", .name = "page size proven by the response",
    .url = "https://x.test/pp?page=1&rp=3", .array_path = "items",
    .title_keys = "name", .id_keys = "id", .interval = 3600,
    .page_walk = 1,
    .record_type = "t-proven", .free_tier = 1, .description = "d" },

  /* Same shape, but nothing in the URL is a page size and the upstream
   * declares no total, so there is no evidence of more and no page 2. */
  { .id = "T_PAGE_NOPROOF", .name = "no provable page size",
    .url = "https://x.test/np?page=1&order_by=name", .array_path = "items",
    .title_keys = "name", .id_keys = "id", .interval = 3600,
    .page_walk = 1,
    .record_type = "t-noproof", .free_tier = 1, .description = "d" },

  /* `?page=1` with no page size anywhere — ROR's and bio.tools' shape. Only the
   * upstream's declared total can say whether more remains. */
  { .id = "T_PAGE_TOTAL", .name = "cursor advanced on the declared total",
    .url = "https://x.test/pt?page=1", .array_path = "items",
    .title_keys = "name", .id_keys = "id", .interval = 3600,
    .page_walk = 1,
    .record_type = "t-total-page", .free_tier = 1, .description = "d" },

  /* OData spells both envelope fields as ONE key containing a dot, so a
   * dotted-path resolver that splits unconditionally could never find them —
   * `@odata.nextLink` sat in jsonlist.c's next-link list, named in its comment
   * as the OData spelling, matching nothing. Both resolvers now fall back to
   * the literal key AFTER the split fails, so nothing that resolved before
   * resolves differently. T_ODATA_DECL is the hp_path copy of the same fix:
   * the row names the dotted key itself, in next_path. */
  { .id = "T_ODATA", .name = "OData envelope: dotted KEYS, not dotted paths",
    .url = "https://x.test/od?select=all", .array_path = "value",
    .title_keys = "name", .id_keys = "id", .interval = 3600,
    .page_walk = 1,
    .record_type = "t-odata", .free_tier = 1, .description = "d" },

  { .id = "T_ODATA_DECL", .name = "a row DECLARING a dotted key as next_path",
    .url = "https://x.test/odd?select=all", .array_path = "value",
    .title_keys = "name", .id_keys = "id", .interval = 3600,
    .next_path = "@odata.nextLink",
    .record_type = "t-odata-decl", .free_tier = 1, .description = "d" },

  /* 58. OData v2 VERBOSE JSON: `{"d":{"results":[…],"__count":"46144"}}`.
   * The total is a STRING, so no declared-total key could match it. */
  { .id = "T_ODATA2", .name = "OData v2 verbose: d.__count is a string",
    .url = "https://x.test/od2?$inlinecount=allpages", .array_path = "d.results",
    .title_keys = "name", .id_keys = "id", .interval = 3600,
    .page_walk = 1,
    .record_type = "t-odata2", .free_tier = 1, .description = "d" },

  { .id = "T_PAGE_SET", .name = "page_param replaces, never appends",
    .url = "https://x.test/pset?page=1&per=2", .array_path = "items",
    .title_keys = "name", .id_keys = "id", .page_param = "page", .interval = 3600,
    .record_type = "t-page-set", .free_tier = 1, .description = "d" },

  { .id = "T_TOTAL", .name = "upstream declares its own total",
    .url = "https://x.test/tot?q={q}", .array_path = "items",
    .title_keys = "name", .id_keys = "id", .max_items = 2,
    .record_type = "t-total", .free_tier = 1, .description = "d" },

  /* Composite record identity. 45 rows converted from VJSON_KEYED /
   * VJSON_IDKEYS carry their macro's id field over verbatim into .id_keys, and
   * _vjson_idkeys.inc promises that field means the same thing here ("`+`
   * composes, as in hpengine id_keys"). Nothing tested that promise. Getting it
   * wrong is silent — the records collapse onto one uid at the sink and the run
   * still reports success — which is why it is pinned here rather than trusted. */
  /* One day at a time: the date is in the URL, and the records live in three
   * sibling arrays of one response (SIDOF's morning / evening / extraordinary
   * editions). */
  { .id = "T_DATE_UNION", .name = "date token + array union",
    .url = "https://x.test/du/{date:%Y-%m-%d:-2}", .array_path = "Morning+Evening+Extra",
    .title_keys = "name", .id_keys = "id", .interval = 86400,
    .record_type = "t-date", .free_tier = 1, .description = "d" },

  { .id = "T_IDKEYS", .name = "composite id_keys", .url = "https://x.test/ik",
    .array_path = "rows", .title_keys = "name", .id_keys = "code+date",
    .interval = 3600, .record_type = "t-idk", .free_tier = 1, .description = "d" },

  /* The d-portal transaction rows key on an 8-part composite, because `aid`
   * alone is the ACTIVITY and would collapse every transaction under it. A
   * real ledger row leaves some dimensions null (no sector group, no ref), so
   * the realistic case is a long composite with holes in it. */
  /* A bare root array whose records each carry a LONGER nested array. The pair
   * below differ only in array_path, and that is the whole point: discovery
   * picks the densest array of objects, so the auto row mines the nested one
   * and the "." row takes the root. hex.pm's package list is this exact shape
   * and cost 3,643 phantom records before the root was declared. */
  { .id = "T_ROOTARR_AUTO", .name = "bare root array, discovery",
    .url = "https://x.test/rootarr", .title_keys = "name", .id_keys = "name",
    .interval = 3600, .record_type = "t-root", .free_tier = 1, .description = "d" },

  { .id = "T_ROOTARR_DOT", .name = "bare root array, declared",
    .url = "https://x.test/rootarr", .array_path = ".",
    .title_keys = "name", .id_keys = "name",
    .interval = 3600, .record_type = "t-root", .free_tier = 1, .description = "d" },

  /* NDJSON. The body is the shape index.golang.org and index.crates.io
   * publish: one complete JSON object per line, no array, no commas. Declared
   * HP_JSON it would die at line 2 and emit nothing forever. */
  { .id = "T_NDJSON", .name = "ndjson feed",
    .url = "https://x.test/ndjson", .mode = HP_NDJSON, .array_path = ".",
    .title_keys = "Path", .id_keys = "Path+Version",
    .interval = 3600, .record_type = "t-nd", .free_tier = 1, .description = "d" },

  /* A cursor that is the LAST RECORD's own field, not an envelope's: the Go
   * module index publishes no next link and pages by `since=<Timestamp of the
   * last record>`. `$last` is the only way to name it, because the array's
   * length is not known when the row is written. */
  { .id = "T_NDJSON_LASTCURSOR", .name = "ndjson paged by last record's field",
    .url = "https://x.test/ndpage", .mode = HP_NDJSON, .array_path = ".",
    .title_keys = "Path", .id_keys = "Path+Version",
    .next_path = "$last.Timestamp",
    .next_tmpl = "https://x.test/ndpage?since={v}",
    .page_max = 4,
    .interval = 3600, .record_type = "t-nd", .free_tier = 1, .description = "d" },

  /* {ago:N} — a `since` cursor relative to now. The fixture matches on the
   * YEAR only, because the rest of the timestamp is whatever the clock says
   * when the test runs; what is being pinned is that the token expands to a
   * real RFC 3339 instant in the URL rather than being left verbatim. */
  /* Rule 1's second half: a refused fetch must be DISCLOSED, not silent. */
  { .id = "T_REFUSED", .name = "upstream refuses the request",
    .url = "https://x.test/refused", .array_path = ".", .title_keys = "name",
    .interval = 3600, .record_type = "t-ref", .free_tier = 1, .description = "d" },

  { .id = "T_UNPARSED", .name = "200 whose body is not JSON",
    .url = "https://x.test/htmlbody", .array_path = ".", .title_keys = "name",
    .interval = 3600, .record_type = "t-ref", .free_tier = 1, .description = "d" },

  { .id = "T_AGO", .name = "relative since cursor",
    .url = "https://x.test/ago?since={ago:3600}", .mode = HP_NDJSON,
    .array_path = ".", .title_keys = "Path", .id_keys = "Path",
    .interval = 3600, .record_type = "t-ago", .free_tier = 1, .description = "d" },

  /* {epoch-1d}/{epoch}: an epoch-seconds window rolled at run time (IODA's
   * from=/until=, frozen at authoring until 2026-12-11). */
  { .id = "T_EPOCH", .name = "epoch window",
    .url = "https://x.test/epoch?from={epoch-1d}&until={epoch}&ms={epoch-6h:ms}",
    .array_path = ".", .title_keys = "name", .id_keys = "name",
    .interval = 3600, .record_type = "t-epoch", .free_tier = 1, .description = "d" },

  { .id = "T_IDKEYS_WIDE", .name = "wide composite with absent parts",
    .url = "https://x.test/wide", .array_path = "rows", .title_keys = "title",
    .id_keys = "aid+trans_id+trans_ref+trans_day+trans_value+trans_code+trans_sector+trans_country",
    .interval = 3600, .record_type = "t-wide", .free_tier = 1, .description = "d" },

  { .id = "T_ERR", .name = "upstream error", .url = "https://x.test/err?q={q}",
    .record_type = "t-err", .free_tier = 1, .description = "d" },

  /* A headerless CSV that declares NO title_keys/id_keys — the DataPlane shape.
   * Columns parse as col0..colN, which match no fallback list, so before the
   * first-scalar rescue every record was dropped and the run reported
   * "emitted 0 of 36166". */
  /* .interval is not decoration: a static URL with no interval references no
   * entity token and is never scheduled, so hp_run returns 0 without fetching
   * (rule 3). A bulk file row must declare a cadence to exist at all. */
  /* A NUMERIC keyset cursor: `next_path` resolves to a JSON number and the row
   * states how to spend it. The pair is the point — the same row without a
   * next_tmpl must NOT page, because a bare number is not a URL. */
  { .id = "T_NUMCUR", .name = "numeric cursor with a template",
    .url = "https://x.test/obs?per_page=2",
    .array_path = "results", .next_path = "results.$last.id",
    .next_tmpl = "https://x.test/obs?per_page=2&id_below={v}",
    .id_keys = "id", .title_keys = "name", .interval = 3600, .page_max = 3,
    .record_type = "t-numcur", .free_tier = 1, .description = "d" },
  { .id = "T_NUMCUR_NOTMPL", .name = "numeric cursor, no template",
    .url = "https://x.test/obs?per_page=2",
    .array_path = "results", .next_path = "results.$last.id",
    .id_keys = "id", .title_keys = "name", .interval = 3600, .page_max = 3,
    .record_type = "t-numcur", .free_tier = 1, .description = "d" },

  /* LIB-03: an upstream-supplied URL on another host is followed without the
   * row's credentials; a relative next link is resolved against the page. */
  { .id = "T_XHOST", .name = "next link to another host",
    .url = "https://x.test/xh?per_page=2", .interval = 3600,
    .headers = { "Authorization: Bearer SECRET", NULL },
    .array_path = "items", .next_path = "next", .id_keys = "id", .title_keys = "name",
    .page_max = 3, .record_type = "t-xhost", .free_tier = 1, .description = "d" },
  { .id = "T_RELNEXT", .name = "relative next link",
    .url = "https://x.test/rel/list?p=1", .interval = 3600,
    .headers = { "Authorization: Bearer SECRET", NULL },
    .array_path = "items", .next_path = "next", .id_keys = "id", .title_keys = "name",
    .page_max = 3, .record_type = "t-relnext", .free_tier = 1, .description = "d" },
  { .id = "T_WHOLEDET", .name = "whole-URL detail hop on another host",
    .url = "https://x.test/wd", .interval = 3600,
    .headers = { "Authorization: Bearer SECRET", NULL },
    .array_path = "items", .id_keys = "id", .title_keys = "name",
    .detail_url = "{v}", .detail_key = "u", .detail_max = 2,
    .record_type = "t-wholedet", .free_tier = 1, .description = "d" },
  /* LIB-08: ids beyond 2^53 are distinct records. */
  { .id = "T_BIGID", .name = "int64 ids", .url = "https://x.test/big", .interval = 3600,
    .array_path = "items", .id_keys = "id", .title_keys = "name",
    .record_type = "t-bigid", .free_tier = 1, .description = "d" },

  /* 64: a record-jar row (RFC-style "%%"-separated key: value stanzas). */
  { .id = "T_RECJAR", .name = "record jar", .url = "https://x.test/jar.txt", .interval = 3600,
    .mode = HP_RECJAR, .id_keys = "Id", .title_keys = "Name",
    .record_type = "t-recjar", .free_tier = 1, .description = "d" },
  /* `$record`: a register with no identifier on a platform that mints a new
   * row id for every row on each refresh (Socrata's `:id`). */
  { .id = "T_RECKEY", .name = "record-hash key", .url = "https://x.test/rk", .interval = 3600,
    .array_path = ".", .id_keys = "$record", .title_keys = "name",
    .record_type = "t-reckey", .free_tier = 1, .description = "d" },
  /* `$record` + occurrence_rows, PAGED: a CKAN datastore table that hides _id
   * and holds rows identical in every field, read a page at a time. */
  { .id = "T_RECKEY_OCC", .name = "record-hash key, repeats are rows, paged",
    .url = "https://x.test/rko?x=1", .interval = 3600,
    .array_path = ".", .id_keys = "$record", .title_keys = "name", .occurrence_rows = 1,
    .page_param = "offset", .page_size = 2,
    .record_type = "t-reckey", .free_tier = 1, .description = "d" },
  { .id = "T_RECKEY_OFF", .name = "same body keyed on the row id", .url = "https://x.test/rk",
    .interval = 3600, .array_path = ".", .id_keys = ":id", .title_keys = "name",
    .record_type = "t-reckey", .free_tier = 1, .description = "d" },

  /* 66: rows for the incremental array reader (hp_run_json_stream). */
  { .id = "T_S_ROOT", .name = "stream: root array", .url = "https://x.test/s_root", .interval = 3600,
    .array_path = ".", .id_keys = "meta.id+code", .title_keys = "name",
    .record_type = "t-s", .free_tier = 1, .description = "d" },
  { .id = "T_S_KEYED", .name = "stream: keyed array", .url = "https://x.test/s_keyed", .interval = 3600,
    .array_path = "results", .id_keys = "meta.id", .title_keys = "name",
    .record_type = "t-s", .free_tier = 1, .description = "d" },
  { .id = "T_S_KEYED_LAST", .name = "stream: cursor from the last record",
    .url = "https://x.test/s_keyedl", .interval = 3600,
    .array_path = "results", .id_keys = "meta.id", .title_keys = "name",
    .next_path = "results.$last.meta.next", .page_param = "offset", .page_size = 2,
    .record_type = "t-s", .free_tier = 1, .description = "d" },
  { .id = "T_S_OCC", .name = "stream: occurrence rows", .url = "https://x.test/s_occ", .interval = 3600,
    .array_path = ".", .title_keys = "name", .occurrence_rows = 1,
    .record_type = "t-s", .free_tier = 1, .description = "d" },
  { .id = "T_S_PAGED", .name = "stream: offset paging", .url = "https://x.test/s_paged?q={q}",
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .page_param = "offset", .page_size = 2,
    .record_type = "t-s", .free_tier = 1, .description = "d" },
  { .id = "T_S_HEADER", .name = "stream: header path", .url = "https://x.test/s_hdr", .interval = 3600,
    .array_path = "rows", .row_header_path = "cols", .id_keys = "a", .title_keys = "b",
    .record_type = "t-s", .free_tier = 1, .description = "d" },

  /* `comma` is the obvious spelling of the default and nothing accepted it:
   * the engine took the first character of an unrecognised value, so 87 rows
   * split their files on the letter **c**. Both fixture bodies below contain
   * no ASCII c and no k, so either mistake leaves the whole line in one
   * field — which is what makes these two tests able to see it. */
  { .id = "T_DELIM_COMMA", .name = "csv_delim=comma", .url = "https://x.test/d.csv",
    .mode = HP_CSV, .csv_delim = "comma", .interval = 3600,
    .record_type = "t-delim", .free_tier = 1, .description = "d" },
  { .id = "T_DELIM_BAD", .name = "csv_delim names nothing", .url = "https://x.test/d.csv",
    .mode = HP_CSV, .csv_delim = "kamma", .interval = 3600,
    .record_type = "t-delim", .free_tier = 1, .description = "d" },

  /* An OCCURRENCE REGISTER: categorical columns, no incident identifier, so
   * two byte-identical rows are two different events (hpengine.h
   * occurrence_rows). The pair exists so the control is the same fixture with
   * the flag off — the whole claim is that the flag, and nothing else, decides
   * whether identical rows are kept. */
  { .id = "T_OCCUR", .name = "occurrence register", .url = "https://x.test/occ.csv",
    .mode = HP_CSV, .interval = 3600, .occurrence_rows = 1,
    .record_type = "t-occ", .free_tier = 1, .description = "d" },
  { .id = "T_OCCUR_OFF", .name = "same file, flag off", .url = "https://x.test/occ.csv",
    .mode = HP_CSV, .interval = 3600,
    .record_type = "t-occ", .free_tier = 1, .description = "d" },

  { .id = "T_CSV_BARE", .name = "headerless csv, no keys declared",
    .url = "https://x.test/bare.csv", .mode = HP_CSV, .csv_no_header = 1,
    .interval = 3600,
    .record_type = "t-bare", .free_tier = 1, .description = "d" },

  /* Conventional key names holding JSON NUMBERS (SEC's cik, RIPEstat's number,
   * BrandMeister's id). cJSON_IsString alone was blind to every one of them. */
  { .id = "T_RECID", .name = "record identity", .url = "https://x.test/rid?q={q}",
    .array_path = "items", .record_type = "t-recid", .title_keys = "name",
    .id_keys = "$record-oid", .free_tier = 1, .description = "d" },
  { .id = "T_NUM_ID", .name = "numeric identifier", .url = "https://x.test/n?q={q}",
    .array_path = "items", .record_type = "t-num",
    .free_tier = 1, .description = "d" },

  /* Genuinely empty records must STILL be dropped — the rescue widens what
   * counts as content, it does not remove the noise floor. */
  { .id = "T_EMPTY_REC", .name = "no content at all", .url = "https://x.test/e?q={q}",
    .array_path = "items", .record_type = "t-empty",
    .free_tier = 1, .description = "d" },

  /* A row that DECLARES where its records live. Batch 20 found ArcGIS
   * answering an over-quota query with HTTP 200 and {"error":{"code":429}}:
   * `results` did not resolve, so the engine fell through to "root IS the
   * record" and filed a finding titled `<record_type> 429`. */
  /* An Overpass row: `elements` resolves to an EMPTY array both for a query
   * that matched nothing and for one that timed out — the second carries the
   * cause in a root `remark` (test 66). */
  { .id = "T_OVERPASS", .name = "overpass", .url = "https://x.test/op/interpreter?data=x",
    .array_path = "elements", .title_keys = "tags.name", .id_keys = "id",
    .record_type = "t-overpass", .interval = 3600, .free_tier = 1, .description = "d" },

  /* GeoJSON features and an Esri-JSON layer: a shape is stored whole (test 67). */
  { .id = "T_GEO", .name = "geo features", .url = "https://x.test/geo/features",
    .array_path = "features", .title_keys = "properties.name", .id_keys = "id",
    .record_type = "t-geo", .interval = 3600, .free_tier = 1, .description = "d" },
  { .id = "T_GEO_PT", .name = "geo points", .url = "https://x.test/geo/points",
    .array_path = "features", .title_keys = "properties.name", .id_keys = "id",
    .lon_key = "geometry.coordinates.0", .lat_key = "geometry.coordinates.1",
    .record_type = "t-geopt", .interval = 3600, .free_tier = 1, .description = "d" },
  { .id = "T_ESRI", .name = "esri layer", .url = "https://x.test/geo/esri",
    .array_path = "features", .title_keys = "attributes.name", .id_keys = "attributes.OBJECTID",
    .record_type = "t-esri", .interval = 3600, .free_tier = 1, .description = "d" },

  { .id = "T_ERRDOC", .name = "declared shape", .url = "https://x.test/ed?q={q}",
    .array_path = "results", .title_keys = "name", .id_keys = "id",
    .record_type = "t-errdoc", .free_tier = 1, .description = "d" },

  /* SDMX structural metadata: the identity is in ATTRIBUTES (id=, agencyID=),
   * not in child elements. hp_xml_flatten walked child ELEMENTS only, so the
   * whole ILO/OECD/ABS/Istat/ECB/Eurostat/IMF family parsed into records with
   * a human-readable name and nothing to key it on. */
  { .id = "T_XML_ATTR", .name = "xml attributes", .url = "https://x.test/xat?q={q}",
    .mode = HP_XML, .array_path = "Codelist",
    .title_keys = "Name", .id_keys = "id",
    .record_type = "t-xmlattr", .free_tier = 1, .description = "d" },

  /* The same thing against the real bytes, namespace prefixes and all — the
   * fixture below is a trimmed copy of what data-api.ecb.europa.eu actually
   * returns for /service/codelist/ECB/CL_FREQ. */
  { .id = "T_SDMX", .name = "sdmx codelist", .url = "https://x.test/sdmx?q={q}",
    .mode = HP_XML, .array_path = "str:Code",
    .title_keys = "com:Name", .id_keys = "id",
    .record_type = "t-sdmx", .free_tier = 1, .description = "d" },
  /* array_path CROSSING an array — the JMA district-forecast shape: a
   * top-level array of blocks, each with timeSeries[], each with areas[]. */
  { .id = "T_THRUARR", .name = "path through arrays",
    .url = "https://x.test/thru?q={q}",
    .mode = HP_JSON, .array_path = "timeSeries.areas",
    .title_keys = "area.name", .id_keys = "area.code",
    .record_type = "t-thru", .free_tier = 1, .description = "d" },
  /* OAI-PMH: pages by an opaque cursor, not a URL. */
  { .id = "T_OAI", .name = "oai resumption", .url = "https://x.test/oai?verb=ListRecords",
    .mode = HP_XML, .array_path = "record",
    .title_keys = "dc:title", .id_keys = "identifier",
    .next_path = "resumptionToken",
    .next_tmpl = "https://x.test/oai?verb=ListRecords&resumptionToken={v}",
    .record_type = "t-oai", .free_tier = 1, .description = "d" },
  /* a .jp host serving Shift_JIS with no charset header */
  { .id = "T_SJIS", .name = "shift-jis body",
    .url = "https://example.co.jp/s?q={q}",
    .mode = HP_JSON, .array_path = "items",
    .title_keys = "name", .id_keys = "id",
    .record_type = "t-sjis", .free_tier = 1, .description = "d" },
  /* the same body from a NON-jp host must be left alone */
  { .id = "T_NOTJP", .name = "latin-1 body, not jp",
    .url = "https://example.com/s?q={q}",
    .mode = HP_JSON, .array_path = "items",
    .title_keys = "name", .id_keys = "id",
    .record_type = "t-notjp", .free_tier = 1, .description = "d" },

  /* ── schema-drift notices (tests 18a–18d) ──
   * A row that declares where its records / title / identity live, so that a
   * response which no longer matches the declaration can be told apart from
   * one that does. */
  { .id = "T_SHAPE_DECL", .name = "declared shape, drifting upstream",
    .url = "https://x.test/shape?q={q}",
    .mode = HP_JSON, .array_path = "results",
    .title_keys = "legalName", .id_keys = "orgno",
    .record_type = "t-shape", .free_tier = 1, .description = "d" },
  /* A composite TITLE longer than 63 bytes: kept whole, never hashed. */
  { .id = "T_LONG_TITLE", .name = "long composite title",
    .url = "https://x.test/lt?q={q}",
    .mode = HP_JSON, .array_path = "rows",
    .title_keys = "a+b", .id_keys = "id",
    .record_type = "t-longtitle", .free_tier = 1, .description = "d" },
  /* No array_path: the densest-array guess, on a document that offers a choice. */
  { .id = "T_SHAPE_AUTO", .name = "undeclared shape, several arrays",
    .url = "https://x.test/shauto?q={q}",
    .mode = HP_JSON, .record_type = "t-shauto", .free_tier = 1, .description = "d" },
  /* A short page ceiling on DISTINCT pages, so the ceiling disclosure is
   * tested on a walk that really was cut short (test 10b). */
  { .id = "T_PAGE_CEIL", .name = "page ceiling", .url = "https://x.test/pc?q={q}",
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .page_param = "offset", .page_size = 1, .page_max = 3,
    .record_type = "t-page", .free_tier = 1, .description = "d" },

  /* ── batch 25's four manifest gaps (tests 20–23) ── */
  /* A fixed-width text table: three title lines, a ruler, the header, a
   * ruler, then whitespace-aligned rows — JPNIC's as-numbers.txt. */
  { .id = "T_CSV_WS", .name = "whitespace table", .url = "https://x.test/as.txt",
    .mode = HP_CSV, .csv_delim = "ws", .csv_skip_lines = 3, .interval = 3600,
    .title_keys = "ASname", .id_keys = "ASN",
    .record_type = "t-ws", .free_tier = 1, .description = "d" },
  /* 2ch's subject.txt: `<dat><>title (n)`, a two-character literal separator. */
  { .id = "T_CSV_LIT", .name = "literal multi-char delimiter", .url = "https://x.test/subject.txt",
    .mode = HP_CSV, .csv_delim = "lit:<>", .csv_no_header = 1, .interval = 3600,
    .title_keys = "col1", .id_keys = "col0",
    .record_type = "t-lit", .free_tier = 1, .description = "d" },
  /* A title line above a header whose cells contain quoted line breaks. */
  { .id = "T_CSV_SKIP", .name = "title line above the header", .url = "https://x.test/skip.csv",
    .mode = HP_CSV, .csv_skip_lines = 1, .interval = 3600,
    .title_keys = "name", .id_keys = "code",
    .record_type = "t-skip", .free_tier = 1, .description = "d" },
  /* ── tests 67-68: a JavaScript-literal body, and a page whose records are
   * its images (docs/rejected-sources-batch30.jpcam.tsv: UNPARSEABLE_JSON5 and
   * IMG_ONLY) ── */
  /* 75: a link template's {v} in the path keeps the value's `/`; in a query
   * it stays fully encoded (hp_urlenc_path, 2026-12-19). */
  { .id = "T_LINKPATH", .name = "path value after a host", .url = "https://x.test/lp.json",
    .array_path = "items", .id_keys = "id", .title_keys = "name", .interval = 3600,
    .link_keys = "path", .link_tmpl = "https://static.x.test/{v}",
    .record_type = "t-linkpath", .free_tier = 1, .description = "d" },
  { .id = "T_LINKDIG", .name = "still named by the record's number", .url = "https://x.test/ld.json",
    .array_path = "items", .id_keys = "id", .title_keys = "name", .interval = 3600,
    .link_keys = "id", .link_tmpl = "https://x.test/camData/now_{v}.jpg", .link_digits = 3,
    .link_prop = "image_url",
    .record_type = "t-linkdig", .free_tier = 1, .description = "d" },
  { .id = "T_TFOLLOW", .name = "one list over many tables", .url = "https://x.test/tf.html",
    .mode = HP_HTML, .table_must = "Claim No.", .table_follow = 1,
    .require_keys = "Claim No.", .id_keys = "Claim No.", .title_keys = "Claimant",
    .interval = 3600, .record_type = "t-tfollow", .free_tier = 1, .description = "d" },
  { .id = "T_TFOLLOW_OFF", .name = "the same page, one table", .url = "https://x.test/tf.html",
    .mode = HP_HTML, .table_must = "Claim No.",
    .id_keys = "Claim No.", .title_keys = "Claimant",
    .interval = 3600, .record_type = "t-tfollow-off", .free_tier = 1, .description = "d" },
  { .id = "T_TGRID", .name = "a report-layout grid", .url = "https://x.test/grid.html",
    .mode = HP_HTML, .table_must = "Case No", .table_follow = 1,
    .table_header_must = "Case No", .table_span_left = 1, .table_fill_down = "Time",
    .require_keys = "Case No+Hearing", .id_keys = "Case No", .title_keys = "Case No",
    .interval = 3600, .record_type = "t-tgrid", .free_tier = 1, .description = "d" },
  { .id = "T_LINKQ", .name = "query value", .url = "https://x.test/lq.json",
    .array_path = "items", .id_keys = "id", .title_keys = "name", .interval = 3600,
    .link_keys = "path", .link_tmpl = "https://x.test/view?f={v}",
    .record_type = "t-linkq", .free_tier = 1, .description = "d" },
  { .id = "T_JSON5", .name = "javascript literal", .url = "https://x.test/point.json5",
    .json_lenient = 1, .array_path = ".", .title_keys = "name", .id_keys = "point_id",
    .lat_key = "lat", .lon_key = "lng", .interval = 3600,
    .link_keys = "point_id", .link_tmpl = "https://x.test/snapshot/{v}.jpg",
    .link_prop = "snapshot_url",
    .record_type = "t-json5", .free_tier = 1, .description = "d" },
  { .id = "T_JSON5_OFF", .name = "the same body, not declared lenient", .url = "https://x.test/strict.json5",
    .array_path = ".", .title_keys = "name", .id_keys = "point_id", .interval = 3600,
    .record_type = "t-json5-off", .free_tier = 1, .description = "d" },
  { .id = "T_IMG", .name = "image wall", .url = "https://x.test/cam/list/wall.aspx",
    .mode = HP_HTML, .img_must = "/cameraImage/", .img_id_basename = 1, .interval = 3600,
    .record_type = "t-img", .free_tier = 1, .description = "d" },
  { .id = "T_IMG_URL", .name = "image wall keyed on the url", .url = "https://x.test/traffic/camera.html",
    .mode = HP_HTML, .img_must = "cdn-pic.x.test/l/", .interval = 3600,
    .record_type = "t-imgurl", .free_tier = 1, .description = "d" },
  /* Every relative-reference form, resolved against the page URL. */
  { .id = "T_HTML_REL", .name = "relative hrefs", .url = "https://x.test/a/b/list.htm?q={q}",
    .mode = HP_HTML, .record_type = "t-rel", .free_tier = 1, .description = "d" },
  /* ...against the page's own <base href> when it declares one... */
  { .id = "T_HTML_BASETAG", .name = "base href tag", .url = "https://x.test/bt?q={q}",
    .mode = HP_HTML, .record_type = "t-bt", .free_tier = 1, .description = "d" },
  /* ...and the row's `base` overrides both. */
  { .id = "T_HTML_OVERRIDE", .name = "base override", .url = "https://x.test/bt?q={q}",
    .mode = HP_HTML, .base = "https://ov.test/x/",
    .record_type = "t-ov", .free_tier = 1, .description = "d" },
  /* Path-segment paging: the page number lives in the path. */
  { .id = "T_PAGE_PATH", .name = "path paging", .url = "https://x.test/tosan/p/{page}?q={q}",
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .record_type = "t-ppath", .free_tier = 1, .description = "d" },
  { .id = "T_PAGE_PATH0", .name = "path paging, 0-based", .url = "https://x.test/pz0/p/{page}?q={q}",
    .array_path = "items", .title_keys = "name", .id_keys = "id", .page_zero_based = 1,
    .record_type = "t-ppath0", .free_tier = 1, .description = "d" },
  /* The uid collision guard on the two non-JSON record paths. The shape is
   * JPCERT's phishurl-list: a header, a URL that is the only key, and a
   * re-confirmed URL appearing as a second row with a different date. */
  { .id = "T_CSV_COLL", .name = "csv sharing id_keys", .url = "https://x.test/coll.csv",
    .mode = HP_CSV, .interval = 3600, .title_keys = "URL", .id_keys = "URL",
    .record_type = "t-csvcoll", .free_tier = 1, .description = "d" },
  /* XML text decoding: NCRs to UTF-8, CDATA unwrapped, attributes decoded.
   * 14 NDL feeds write every title as `&#x6b74;…` and IPA/NICT/MHLW wrap
   * theirs in CDATA; both shapes stored unreadable titles with every gate
   * green, because stored == emitted says nothing about the bytes. */
  { .id = "T_XML_TEXT", .name = "xml text decoding", .url = "https://x.test/xt?q={q}",
    .mode = HP_XML, .array_path = "item", .title_keys = "title", .id_keys = "guid,link",
    .record_type = "t-xmltext", .free_tier = 1, .description = "d" },
  { .id = "T_XML_COLL", .name = "xml sharing id_keys", .url = "https://x.test/coll.xml",
    .mode = HP_XML, .array_path = "hit", .interval = 3600,
    .title_keys = "url", .id_keys = "url",
    .record_type = "t-xmlcoll", .free_tier = 1, .description = "d" },
  /* A dotted XML array_path, the way every other array_path in the engine is
   * written and the way the probe resolves it. */
  { .id = "T_XML_DOTTED", .name = "xml dotted path", .url = "https://x.test/rss.xml",
    .mode = HP_XML, .array_path = "channel.item", .interval = 3600,
    .title_keys = "title", .id_keys = "link",
    .record_type = "t-xmldot", .free_tier = 1, .description = "d" },
  /* Date tokens, rendered in JST. */
  { .id = "T_DATE", .name = "date tokens", .interval = 3600, .tz_minutes = 540,
    .url = "https://x.test/dt?d={date:%Y%m%d}&y={date-1d}&w={date-1w:%Y%m%d}",
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .record_type = "t-date", .free_tier = 1, .description = "d" },
  /* A daily file: today's is not published yet, so step back. */
  { .id = "T_DATE_BACK", .name = "date_back", .interval = 3600, .date_back = 3,
    .url = "https://x.test/db/{date:%Y%m%d}.json",
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .record_type = "t-dateback", .free_tier = 1, .description = "d" },
  { .id = "T_JSONP", .name = "jsonp", .interval = 3600, .url = "https://x.test/jp",
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .record_type = "t-jsonp", .free_tier = 1, .description = "d" },
  /* The page lives in the POST body. */
  { .id = "T_BODY_PAGE", .name = "body paging", .interval = 3600, .url = "https://x.test/bp",
    .post_body = "{\"pageNum\":{page},\"size\":2}", .page_max = 6,
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .record_type = "t-bodypage", .free_tier = 1, .description = "d" },
  /* An annual dataset whose newest year is not loaded yet: step a YEAR back. */
  { .id = "T_DATE_YEAR", .name = "date_step=y", .interval = 3600,
    .date_back = 2, .date_step = "y",
    .url = "https://x.test/ry/{date:%Y}/rows", .array_path = "items",
    .title_keys = "name", .id_keys = "id",
    .record_type = "t-dateyear", .free_tier = 1, .description = "d" },
  /* A dated file whose rows carry no date: date_field stamps it in. */
  { .id = "T_DATE_FIELD", .name = "date_field", .interval = 3600, .date_back = 2,
    .date_field = "trade_date",
    .url = "https://x.test/kx{date:%Y%m%d}.json", .array_path = "rows",
    .title_keys = "contract", .id_keys = "trade_date+contract",
    .record_type = "t-datefield", .free_tier = 1, .description = "d" },
  /* A register published as an HTML table. */
  { .id = "T_TABLE", .name = "html table", .interval = 3600, .mode = HP_HTML,
    .url = "https://x.test/reg/list.html", .table_must = "登録", .table_skip_rows = 1,
    .title_keys = "名称", .id_keys = "番号",
    .record_type = "t-table", .free_tier = 1, .description = "d" },
  /* EPA Envirofacts: an inclusive record range in the path. */
  { .id = "T_OFFSET_PATH", .name = "offset path", .interval = 3600,
    .url = "https://x.test/efs/rows/{offset}:{offset_end}/JSON", .page_size = 2, .page_max = 6,
    .title_keys = "name", .id_keys = "id",
    .record_type = "t-offpath", .free_tier = 1, .description = "d" },
  /* A keyset walk on a NUMERIC id (test 39). */
  { .id = "T_NEXT_NUM", .name = "numeric keyset cursor", .url = "https://x.test/nn?o=id",
    .array_path = "items", .title_keys = "name", .id_keys = "id", .interval = 3600,
    .next_path = "items.$last.id", .next_tmpl = "https://x.test/nn?after={v}", .page_max = 5,
    .record_type = "t-nextnum", .free_tier = 1, .description = "d" },
  /* An HTML listing that links each item from an icon AND a headline (test 37). */
  { .id = "T_HTML_GIFU", .name = "icon + headline anchors", .url = "https://x.test/gifu",
    .mode = HP_HTML, .href_must = "/articles/-/", .base = "https://x.test", .interval = 3600,
    .record_type = "t-gifu", .free_tier = 1, .description = "d" },
  /* hp_xml_flatten's bounds and repeats (test 36). */
  { .id = "T_XML_FLAT", .name = "xml flatten bounds", .url = "https://x.test/xf.xml",
    .mode = HP_XML, .array_path = "rec", .interval = 3600,
    .title_keys = "title", .id_keys = "id",
    .record_type = "t-xmlflat", .free_tier = 1, .description = "d" },
  { .id = "T_XML_ROWS", .name = "xml attribute-only records", .url = "https://x.test/rows.xml",
    .mode = HP_XML, .array_path = "row", .interval = 3600,
    .title_keys = "@name", .id_keys = "@id",
    .record_type = "t-xmlrow", .free_tier = 1, .description = "d" },
  { .id = "T_XML_STR", .name = "xml text-only records", .url = "https://x.test/str.xml",
    .mode = HP_XML, .array_path = "string", .interval = 3600,
    .record_type = "t-xmlstr", .free_tier = 1, .description = "d" },
  /* althingi.is's shape: non-ASCII element and attribute names, and a child
   * element literally named <html> in every record (test 58h). The record
   * element is `þingmaður`, spelled in UTF-8 bytes. */
  { .id = "T_XML_ICE", .name = "xml non-ascii names", .url = "https://x.test/ice.xml",
    .mode = HP_XML, .array_path = "\xc3\xbeingma\xc3\xb0ur", .interval = 3600,
    .title_keys = "nafn", .id_keys = "@id",
    .record_type = "t-xmlice", .free_tier = 1, .description = "d" },
  { .id = "T_XML_ICE_AUTO", .name = "xml non-ascii autodetect", .url = "https://x.test/icea.xml",
    .mode = HP_XML, .interval = 3600, .title_keys = "nafn", .id_keys = "@id",
    .record_type = "t-xmlicea", .free_tier = 1, .description = "d" },
  /* A page-NUMBER row whose page size lives in its URL, because `page_size`
   * on a page number would make the parameter an offset (test 43). The engine
   * could not see that size at all, so "was the previous page short?" was
   * unanswerable on the second request — the one where it matters. */
  { .id = "T_URLSIZE", .name = "page size declared in the URL",
    .url = "https://x.test/us?per_page=100",
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .page_param = "page", .interval = 3600,
    .record_type = "t-urlsize", .free_tier = 1, .description = "d" },
  /* The same shape with a size page 1 FILLS, so a repeat really is an ignored
   * parameter — the loud case the quiet one must not have cost (test 43c). */
  { .id = "T_URLSIZE_FULL", .name = "page size in the URL, page 1 full",
    .url = "https://x.test/uf?per_page=2",
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .page_param = "page", .interval = 3600,
    .record_type = "t-urlsizef", .free_tier = 1, .description = "d" },
  /* An XML row that declares NO paging, against an upstream that states its
   * own total in the envelope wrapping the records (test 42). Japan's KKJ
   * procurement API is the live case: `<SearchHits>50530</SearchHits>` beside
   * 1,000 results, and no offset parameter of any name honoured. */
  { .id = "T_XML_TOTAL", .name = "xml declared total, one request",
    .url = "https://x.test/kkj?Count=2",
    .mode = HP_XML, .array_path = "SearchResult", .interval = 86400,
    .title_keys = "ProjectName", .id_keys = "Key",
    .record_type = "t-xmltotal", .free_tier = 1, .description = "d" },
  /* The same upstream read in DATE SLICES (hpengine.h slice_from, test 42s):
   * an entity pivot whose Count stops at the cap and whose date filter
   * partitions the corpus. */
  { .id = "T_SLICE", .name = "xml entity pivot read in date slices",
    .url = "https://x.test/sl?Query={q}&Count=2&CFT_Issue_Date={wstart}/{wend}",
    .slice_from = "2026-01-01",
    .mode = HP_XML, .array_path = "SearchResult",
    .title_keys = "ProjectName", .id_keys = "Key",
    .record_type = "t-slice", .free_tier = 1, .description = "d" },

  /* ── engine fixes of 2026-10-02 (tests 27-33) ── */
  /* A page-numbered page_walk row whose URL states a page size and NO page.
   * Spring Data (`size`+`page`) is 0-based; flexigrid-style `per_page` APIs
   * are 1-based; the URL cannot say which. */
  { .id = "T_PW_ZERO", .name = "page_walk, 0-based page numbers", .url = "https://x.test/wz?size=2",
    .array_path = "items", .title_keys = "name", .id_keys = "id", .interval = 3600,
    .page_walk = 1, .record_type = "t-pwz", .free_tier = 1, .description = "d" },
  { .id = "T_PW_ONE", .name = "page_walk, 1-based page numbers", .url = "https://x.test/wo?per_page=2",
    .array_path = "items", .title_keys = "name", .id_keys = "id", .interval = 3600,
    .page_walk = 1, .record_type = "t-pwo", .free_tier = 1, .description = "d" },
  /* The same 1-based API, whose collection MOVES between the two requests of
   * the page-1 probe — the shape a row with a detail hop always reads, since
   * every hop of page 1 lands between them (tests 28c/28d). */
  { .id = "T_PW_SHUFFLE", .name = "page_walk, 1-based, collection reorders under the probe",
    .url = "https://x.test/wsh?per_page=2",
    .array_path = "items", .title_keys = "name", .id_keys = "id", .interval = 3600,
    .page_walk = 1, .record_type = "t-pwsh", .free_tier = 1, .description = "d" },
  /* An offset the server ignores, under an envelope that changes per request. */
  { .id = "T_PW_VOLATILE", .name = "page_walk, ignored cursor, volatile envelope",
    .url = "https://x.test/wv?limit=2", .array_path = "items",
    .title_keys = "name", .id_keys = "id", .interval = 3600,
    .page_walk = 1, .record_type = "t-pwv", .free_tier = 1, .description = "d" },
  /* page_walk + filter_query: a filtered-out record was still fetched. */
  { .id = "T_PW_FILTER", .name = "page_walk with filter_query", .url = "https://x.test/wf?q={q}",
    .array_path = "items", .title_keys = "name", .id_keys = "id", .filter_query = 1,
    .page_walk = 1, .record_type = "t-pwf", .free_tier = 1, .description = "d" },
  /* A record deep enough to trip the flatten depth guard, then XML/CSV rows. */
  { .id = "T_DEEPREC", .name = "record past the depth guard", .url = "https://x.test/dr",
    .array_path = "items", .title_keys = "name", .id_keys = "id", .interval = 3600,
    .record_type = "t-deeprec", .free_tier = 1, .description = "d" },
  /* A composite title longer than 64 bytes. */
  { .id = "T_TCOMP", .name = "long composite title", .url = "https://x.test/tc",
    .array_path = "features", .title_keys = "attributes.title+attributes.summary",
    .id_keys = "attributes.oid", .interval = 3600,
    .record_type = "t-tcomp", .free_tier = 1, .description = "d" },
  /* A ZIP-served CSV. */
  { .id = "T_ZIPCSV", .name = "zip-served csv", .url = "https://x.test/z.zip",
    .mode = HP_CSV, .title_keys = "name", .id_keys = "id", .interval = 3600,
    .record_type = "t-zip", .free_tier = 1, .description = "d" },
  /* An XML row with a detail hop and a budget of one. */
  { .id = "T_XML_DEEP", .name = "xml with a detail hop", .url = "https://x.test/xd",
    .mode = HP_XML, .array_path = "item", .title_keys = "name", .id_keys = "ref",
    .detail_url = "https://x.test/xdd/{v}", .detail_key = "ref", .detail_max = 1,
    .interval = 3600, .record_type = "t-xmldeep", .free_tier = 1, .description = "d" },
  /* A POSTed search authenticated by header, with a detail hop: gBizINFO's
   * shape (X-hojinInfo-api-token). The hop must carry the token. */
  /* A GET row that DECLARES a Content-Type, with a detail hop: PY_AIP's shape
   * (its /detalle answers HTTP 500 without application/json). Kept on the hop. */
  { .id = "T_DEEP_CTYPE", .name = "detail hop keeps a declared Content-Type",
    .url = "https://x.test/clist?q={q}",
    .headers = { "Content-Type: application/json", NULL },
    .array_path = "items", .title_keys = "name", .id_keys = "num",
    .detail_url = "https://x.test/cdetail/{v}", .detail_key = "num", .detail_max = 1,
    .record_type = "t-deepctype", .free_tier = 1, .description = "d" },
  { .id = "T_DEEP_HDR_POST", .name = "POSTed detail hop with the row's headers",
    .url = "https://x.test/hlist", .post_body = "{\"q\":\"{Q}\"}",
    .headers = { "X-Api-Token: tok-123", "User-Agent: jo-test/1 (ops@x.test)", NULL },
    .array_path = "items", .title_keys = "name", .id_keys = "num",
    .detail_url = "https://x.test/hdetail/{v}", .detail_key = "num", .detail_max = 1,
    .record_type = "t-deephdr-post", .free_tier = 1, .description = "d" },
  /* A header-authenticated row with a detail hop (the UK_CQC_PROVIDERS shape). */
  { .id = "T_DEEP_HDR", .name = "header auth + detail", .url = "https://x.test/hl",
    .key_env = "HP_TEST_DKEY", .headers = { "Ocp-Apim-Subscription-Key: {key}", NULL },
    .array_path = "items", .title_keys = "name", .id_keys = "num",
    .detail_url = "https://x.test/hd/{v}", .detail_key = "num",
    .interval = 3600, .record_type = "t-deephdr", .free_tier = 1, .description = "d" },
  /* require_keys (37g): a placeholder row with only the table date filled. */
  { .id = "T_REQKEYS", .name = "require_keys", .url = "https://x.test/rq",
    .array_path = ".", .require_keys = "code", .id_keys = "code", .title_keys = "name",
    .interval = 3600, .record_type = "t-reqkeys", .free_tier = 1, .description = "d" },
  /* total_path (37i): CKAN states the table size at result.total. */
  { .id = "T_TOTALPATH", .name = "total_path", .url = "https://x.test/tp?resource_id=r&limit=32000",
    .array_path = "result.records", .total_path = "result.total", .id_keys = "_id",
    .title_keys = "name", .interval = 3600, .record_type = "t-totalpath", .free_tier = 1,
    .description = "d" },
  /* A one-request row whose URL asks for Count=2 (37j, KKJ's shape). */
  { .id = "T_PAGEFULL", .name = "page full", .url = "https://x.test/pf?Query=x&Count=2",
    .array_path = "items", .id_keys = "id", .title_keys = "name",
    .interval = 3600, .record_type = "t-pagefull", .free_tier = 1, .description = "d" },
  /* outcome_when (37h): the row declares what a record IS. */
  { .id = "T_OUTCOME", .name = "outcome_when", .url = "https://x.test/oc",
    .array_path = "items", .id_keys = "id", .title_keys = "name",
    .outcome_when = "found=false:empty,meta.status=ERR:not_obtained",
    .interval = 3600, .record_type = "t-outcome", .free_tier = 1, .description = "d" },
  /* A detail hop on a row that declares NO id_keys (37f). */
  { .id = "T_DEEP_NOID", .name = "detail hop, no id_keys", .url = "https://x.test/hn",
    .array_path = "items", .detail_url = "https://x.test/hnd/{v}", .detail_key = "num",
    .interval = 3600, .record_type = "t-deepnoid", .free_tier = 1, .description = "d" },
  /* A CSV row whose detail hop is keyed on a column. */
  { .id = "T_CSV_DEEP", .name = "csv with a detail hop", .url = "https://x.test/cd.csv",
    .mode = HP_CSV, .title_keys = "name", .id_keys = "id",
    .detail_url = "https://x.test/cdd/{v}", .detail_key = "id",
    .interval = 3600, .record_type = "t-csvdeep", .free_tier = 1, .description = "d" },
  /* A CSV whose column IS the detail URL (GBFS systems.csv's Auto-Discovery URL). */
  { .id = "T_CSV_WHOLE", .name = "csv column is the detail url", .url = "https://x.test/cw.csv",
    .mode = HP_CSV, .title_keys = "name", .id_keys = "id",
    .detail_url = "{v}", .detail_key = "disc",
    .interval = 3600, .record_type = "t-csvwhole", .free_tier = 1, .description = "d" },
  /* HTML anchors deepen on their resolved url. */
  { .id = "T_HTML_DEEP", .name = "html anchors with a detail hop", .url = "https://x.test/hdp",
    .mode = HP_HTML, .href_must = "/hrec/", .base = "https://x.test",
    .detail_url = "{v}", .detail_key = "url",
    .interval = 3600, .record_type = "t-htmldeep", .free_tier = 1, .description = "d" },
  /* A detail hop that answers an HTML record page (the FAA N-number shape). */
  { .id = "T_DEEP_HTMLKV", .name = "html label/value detail", .url = "https://x.test/kvl",
    .array_path = "items", .title_keys = "name", .id_keys = "num",
    .detail_url = "https://x.test/kvd/{v}", .detail_key = "num", .detail_html_kv = 1,
    .interval = 3600, .record_type = "t-htmlkv", .free_tier = 1, .description = "d" },
  /* No declared detail_max: the default count and the clock bound it. */
  { .id = "T_DEEP_TIME", .name = "detail time budget", .url = "https://x.test/tl",
    .array_path = "items", .title_keys = "name", .id_keys = "num",
    .detail_url = "https://x.test/td/{v}", .detail_key = "num",
    .interval = 3600, .record_type = "t-deeptime", .free_tier = 1, .description = "d" },
  /* The detail budget ROTATES across runs (test 70): two hops a run over a
   * list of five, a scheduled row with no entity token. */
  { .id = "T_DEEP_ROT", .name = "rotating detail budget", .url = "https://x.test/rlist",
    .array_path = "items", .title_keys = "name", .id_keys = "num",
    .detail_url = "https://x.test/rdet/{v}", .detail_key = "num", .detail_max = 2,
    .interval = 3600, .record_type = "t-rot", .free_tier = 1, .description = "d" },
  /* The same over a page_param walk that cycles (page_resume): the position
   * belongs to the page cycle, and the hops do not rotate. */
  { .id = "T_DEEP_ROT_PR", .name = "detail budget on a page cycle",
    .url = "https://x.test/rpr?x=1", .array_path = "items", .title_keys = "name",
    .id_keys = "num", .page_param = "page", .page_max = 1, .page_resume = 1,
    .detail_url = "https://x.test/rdet/{v}", .detail_key = "num", .detail_max = 1,
    .interval = 3600, .record_type = "t-rotpr", .free_tier = 1, .description = "d" },
};
HP_REGISTER_TABLE(T)

/* Review 2026-12-13 (engine3): key redaction, refusal envelopes, detail error
 * documents, {Q} by context, XML protocol errors, sizes a full answer is
 * measured against, and null/"" kept by the flatten. */
static const hp_source TR[] = {
  { .id = "TR_KEYED", .name = "keyed url", .url = "https://x.test/rk?q={q}&api_key={key}",
    .key_env = "HP_TEST_RKEY", .array_path = "items", .title_keys = "name", .id_keys = "id",
    .detail_url = "https://x.test/rkd/{v}?k={key}", .detail_key = "id",
    .record_type = "t-rk", .free_tier = 1, .description = "d" },
  { .id = "TR_ROOT", .name = "root is the record", .url = "https://x.test/rr?q={q}",
    .record_type = "t-rr", .free_tier = 1, .description = "d" },
  { .id = "TR_DEEPERR", .name = "detail answers an error document", .url = "https://x.test/de?q={q}",
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .detail_url = "https://x.test/ded/{v}", .detail_key = "id", .detail_path = "record",
    .record_type = "t-de", .free_tier = 1, .description = "d" },
  { .id = "TR_QBODY", .name = "{Q} in a JSON body", .url = "https://x.test/qb",
    .post_body = "{\"q\":\"{Q}\"}", .array_path = "items", .title_keys = "name",
    .id_keys = "id", .record_type = "t-qb", .free_tier = 1, .description = "d" },
  { .id = "TR_QPATH", .name = "{Q} in a URL path", .url = "https://x.test/qp/{Q}/meta",
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .record_type = "t-qp", .free_tier = 1, .description = "d" },
  { .id = "TR_XML", .name = "OAI-PMH list", .url = "https://x.test/oai?q={q}",
    .mode = HP_XML, .array_path = "record", .title_keys = "title", .id_keys = "identifier",
    .record_type = "t-oai", .free_tier = 1, .description = "d" },
  { .id = "TR_HPP", .name = "hitsPerPage one request", .url = "https://x.test/hpp?q={q}&hitsPerPage=3",
    .array_path = "hits", .title_keys = "name", .id_keys = "id",
    .record_type = "t-hpp", .free_tier = 1, .description = "d" },
  { .id = "TR_NOMI", .name = "nominatim capped", .url = "https://nominatim.openstreetmap.org/search?q={q}&format=jsonv2&limit=50",
    .array_path = "", .title_keys = "name", .id_keys = "place_id",
    .record_type = "t-nomi", .free_tier = 1, .description = "d" },
  { .id = "TR_QTR", .name = "current quarter", .url = "https://x.test/di/{date:%Y}/QTR{quarter}/index.json",
    .array_path = "directory.item", .title_keys = "name", .id_keys = "name", .interval = 86400,
    .record_type = "t-qtr", .free_tier = 1, .description = "d" },
  /* A scheduled list row with page-NUMBER paging and a next link of its own:
   * a derived pivot onto package_search must page by start/size instead. */
  { .id = "TR_DRVPG", .name = "derived pivot paging", .url = "https://x.test/api/3/action/package_list?page=1",
    .array_path = "result", .page_param = "page", .next_path = "next",
    .interval = 86400, .record_type = "t-drv", .free_tier = 1, .description = "d" },
};
HP_REGISTER_TABLE(TR)

/* A row with an id and NO `.url` cannot be fetched, so hp_register refuses it
 * — and until 2026-10-21 it refused it in silence, which is how two rows of
 * one batch shipped registering nothing at all. Pinned here from both sides:
 * the url-less row must stay OUT (nothing should "fix" this by registering a
 * row the engine cannot run), and the complete row BESIDE it must still come
 * in, because one unusable row must not take its table down with it. The
 * stderr line itself was confirmed by hand on a build with .url removed. */
static const hp_source TNOURL[] = {
  { .id = "T_NO_URL_AT_ALL", .name = "a row with no url", .url = NULL,
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .interval = 3600, .record_type = "t-nourl", .free_tier = 1, .description = "d" },
  { .id = "T_URL_PRESENT", .name = "its complete neighbour",
    .url = "https://x.test/present",
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .interval = 3600, .record_type = "t-nourl", .free_tier = 1, .description = "d" },
};
HP_REGISTER_TABLE(TNOURL)

/* A JSON "table": records that are ARRAYS, with the column names in a sibling
 * array. Two national parliaments publish exactly this (Finland's Eduskunta
 * and the Austrian Parliament), and without row_header_path the engine names
 * such a record's cells POSITIONALLY — so a row would key on positions whose
 * meaning the upstream can change silently. */
static const hp_source TTBL[] = {
  { .id = "T_JTBL", .name = "json table with a header array",
    .url = "https://x.test/tbl",
    .array_path = "rowData", .row_header_path = "columnNames",
    .title_keys = "lastname", .id_keys = "personId",
    .interval = 3600, .record_type = "t-table", .free_tier = 1, .description = "d" },
  /* The same response with NO header path declared: the control. */
  { .id = "T_JTBL_NOHDR", .name = "json table without a declared header",
    .url = "https://x.test/tbl",
    .array_path = "rowData",
    .interval = 3600, .record_type = "t-table", .free_tier = 1, .description = "d" },
  /* Austria's shape: the header entries are OBJECTS naming the column. */
  { .id = "T_JTBL_OBJHDR", .name = "json table whose header entries are objects",
    .url = "https://x.test/tbl2",
    .array_path = "rows", .row_header_path = "header",
    .title_keys = "ITYP", .id_keys = "GP_CODE",
    .interval = 3600, .record_type = "t-table", .free_tier = 1, .description = "d" },
  /* A header that is not an array at all: the row must still emit, under
   * positional names, rather than lose the page. */
  { .id = "T_JTBL_BADHDR", .name = "json table whose header path is not an array",
    .url = "https://x.test/tbl3",
    .array_path = "rowData", .row_header_path = "columnNames",
    .interval = 3600, .record_type = "t-table", .free_tier = 1, .description = "d" },
};
HP_REGISTER_TABLE(TTBL)

/* ── a workbook whose sheets ARE the collection (fixtures 50–50e) ──────────
 * PMDA publishes its annual drug approvals as one workbook with one sheet per
 * month, and a new sheet appears every month. A row reading one sheet of it
 * drops the rest at a seam, which is rule 2; a row pinned to a sheet NAME goes
 * stale in weeks and a row pinned to index 0 reads the first month for ever. */
static const hp_source TXLS[] = {
  /* The default: one sheet, the way every xlsx row behaved before. */
  { .id = "T_XLS_ONE", .name = "workbook, first sheet only",
    .url = "https://x.test/wb.xlsx", .mode = HP_XLSX,
    .title_keys = "name", .id_keys = "code",
    .interval = 3600, .record_type = "t-xls", .free_tier = 1, .description = "d" },
  /* Every sheet. */
  { .id = "T_XLS_ALL", .name = "workbook, every sheet",
    .url = "https://x.test/wb.xlsx", .mode = HP_XLSX, .xlsx_sheet_all = 1,
    .title_keys = "name", .id_keys = "code",
    .interval = 3600, .record_type = "t-xls", .free_tier = 1, .description = "d" },
  /* xlsx_sheet_all OVERRIDES a declared sheet name rather than combining with
   * it — including a name the workbook does not have, which the single-sheet
   * path fails the whole run on. */
  { .id = "T_XLS_ALL_NAMED", .name = "workbook, every sheet, name also declared",
    .url = "https://x.test/wb.xlsx", .mode = HP_XLSX, .xlsx_sheet_all = 1,
    .xlsx_sheet = "no-such-sheet",
    .title_keys = "name", .id_keys = "code",
    .interval = 3600, .record_type = "t-xls", .free_tier = 1, .description = "d" },
};
HP_REGISTER_TABLE(TXLS)

/* ── an archive whose MEMBERS are the collection (fixtures 51–51c) ────────
 * The Assemblée nationale publishes its 19,165 written questions as one JSON
 * document each inside a single ZIP, so the first-entry read is 19,164 records
 * dropped at a seam. */
static const hp_source TZIPALL[] = {
  /* The default: the first member only, with the extra-entries notice. */
  { .id = "T_ZIPALL_ONE", .name = "zip of json records, first member only",
    .url = "https://x.test/za.zip", .array_path = "rec",
    .title_keys = "name", .id_keys = "id",
    .interval = 3600, .record_type = "t-zipall", .free_tier = 1, .description = "d" },
  /* zip_all_entries declared on a mode it does not serve. */
  { .id = "T_ZIPALL_CSV", .name = "zip of json records, declared csv",
    .url = "https://x.test/za.zip", .mode = HP_CSV, .zip_all_entries = 1,
    .title_keys = "name", .id_keys = "id",
    .interval = 3600, .record_type = "t-zipall", .free_tier = 1, .description = "d" },
  /* Every member. */
  { .id = "T_ZIPALL", .name = "zip of json records, every member",
    .url = "https://x.test/za.zip", .zip_all_entries = 1, .array_path = "rec",
    .title_keys = "name", .id_keys = "id",
    .interval = 3600, .record_type = "t-zipall", .free_tier = 1, .description = "d" },
};
HP_REGISTER_TABLE(TZIPALL)

/* SESSIONS AND FORMS (hpengine.h `session`, `form_url`, `form_fields`). */
static const hp_source TSESS[] = {
  { .id = "TS_FORM", .name = "webforms search", .url = "https://x.test/ssearch",
    .form_url = "https://x.test/sform",
    .post_body = "__VIEWSTATE={form:__VIEWSTATE}&__EVENTVALIDATION={form:__EVENTVALIDATION}&q={q}",
    .headers = { "X-Token: {form:__RequestVerificationToken}", NULL },
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .record_type = "t-sform", .free_tier = 1, .description = "d" },
  { .id = "TS_FORMFF", .name = "webforms {form} by form_fields", .url = "https://x.test/ssearch",
    .form_url = "https://x.test/sform", .form_fields = "__EVENTVALIDATION, __VIEWSTATE",
    .post_body = "{form}&q={q}",
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .record_type = "t-sform", .free_tier = 1, .description = "d" },
  { .id = "TS_FORMHID", .name = "webforms {form} every hidden", .url = "https://x.test/ssearch",
    .form_url = "https://x.test/sform", .post_body = "{form}&q={q}",
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .record_type = "t-sform", .free_tier = 1, .description = "d" },
  { .id = "TS_SESS", .name = "session list + detail", .url = "https://x.test/sa?q={q}",
    .session = 1, .array_path = "items", .title_keys = "name", .id_keys = "id",
    .detail_url = "https://x.test/sd/{v}", .detail_key = "id",
    .record_type = "t-sess", .free_tier = 1, .description = "d" },
  { .id = "TS_PLAIN", .name = "same endpoint, no session", .url = "https://x.test/sa?q={q}",
    .array_path = "items", .title_keys = "name", .id_keys = "id",
    .detail_url = "https://x.test/sd/{v}", .detail_key = "id",
    .record_type = "t-sess", .free_tier = 1, .description = "d" },
};
HP_REGISTER_TABLE(TSESS)
/* Tests 72-74 (2026-12-19): three record shapes the engine could not read,
 * each measured on a live upstream and rejected as ENGINE_GAP in batch 93 (first numbered 89)
 * (docs/rejected-sources-batch93.camjpvendor.tsv / .osintcn.tsv).
 *   72 object_map   records are the MEMBERS of an object (Ibaraki, Toyama)
 *   73 json_attr    the JSON is HTML-escaped in an attribute (Hyogo)
 *   74 string_path  the records are a STRING holding JSON (HKEX) or an HTML
 *                   fragment (MOFCOM / SAMR jpaas data.html)
 * The TM_LIVE_* rows carry the real URLs: with $HPT_LIVE_DIR pointing at
 * bodies saved from them with curl, 72L/73L/74L read those bodies through the
 * same stub (no network) and report what the engine made of them. */
static const hp_source TMAP[] = {
  { .id = "TM_OBJMAP", .name = "object map at the root", .url = "https://x.test/itv.json",
    .object_map = 1, .array_path = ".", .title_keys = "an", .id_keys = "_key",
    .lat_key = "lat", .lon_key = "lng",
    .interval = 600, .record_type = "t-objmap", .free_tier = 1, .description = "d" },
  { .id = "TM_OBJMAP_NOPATH", .name = "object map, no array_path (= the root)",
    .url = "https://x.test/itv.json", .object_map = 1, .title_keys = "an", .id_keys = "_key",
    .interval = 600, .record_type = "t-objmap", .free_tier = 1, .description = "d" },
  { .id = "TM_OBJMAP_NESTED", .name = "object map under an envelope", .url = "https://x.test/omn",
    .object_map = 1, .array_path = "data.cams", .title_keys = "name", .id_keys = "_key",
    .link_keys = "_key", .link_tmpl = "https://x.test/kl/camimg/{v}.jpg", .link_prop = "snapshot_url",
    .interval = 600, .record_type = "t-objmapn", .free_tier = 1, .description = "d" },
  { .id = "TM_OBJMAP_OFF", .name = "the same map without object_map", .url = "https://x.test/itv.json",
    .array_path = ".", .title_keys = "an", .id_keys = "_key",
    .interval = 600, .record_type = "t-objmapoff", .free_tier = 1, .description = "d" },
  { .id = "TM_ATTR", .name = "json in an html attribute", .url = "https://x.test/hyogo/",
    .json_attr = "data-river-cameras", .array_path = ".", .title_keys = "camera_name",
    .id_keys = "id", .lat_key = "latitude", .lon_key = "longitude",
    .interval = 600, .record_type = "t-attr", .free_tier = 1, .description = "d" },
  { .id = "TM_STRJSON", .name = "json inside a json string", .url = "https://x.test/tss.do?rowRange=2",
    .string_path = "result", .array_path = "result", .title_keys = "TITLE", .id_keys = "NEWS_ID",
    .total_path = "recordCnt",
    .interval = 600, .record_type = "t-strjson", .free_tier = 1, .description = "d" },
  { .id = "TM_STRJSON_OFF", .name = "the same without string_path", .url = "https://x.test/tss.do?rowRange=2",
    .array_path = "result", .title_keys = "TITLE", .id_keys = "NEWS_ID",
    .interval = 600, .record_type = "t-strjsonoff", .free_tier = 1, .description = "d" },
  { .id = "TM_STRHTML", .name = "html anchors inside a json string",
    .url = "https://x.test/api-gateway/jpaas-publish-server/front/page/build/unit?pageId=a",
    .mode = HP_HTML, .string_path = "data.html", .href_must = "/art/",
    .interval = 600, .record_type = "t-strhtml", .free_tier = 1, .description = "d" },
  { .id = "TM_STRTABLE", .name = "an html table inside a json string",
    .url = "https://x.test/api-gateway/jpaas-publish-server/front/page/build/unit?pageId=t",
    .mode = HP_HTML, .string_path = "data.html", .table_must = "<th>", .title_keys = "名称",
    .id_keys = "名称", .interval = 600, .record_type = "t-strtable", .free_tier = 1, .description = "d" },

  /* The live upstreams (bodies saved 2026-12-19; see the note above). */
  { .id = "TM_LIVE_FMC18", .name = "Family Court list, the 18 Dec shifted layout",
    .url = "https://e-services.judiciary.hk/dcl/view.jsp?lang=en&date=18122026&court=FMC",
    .mode = HP_HTML, .table_must = "Representation", .table_skip_rows = 1,
    .table_span_left = 1, .table_fill_down = "Court+Judge(s)+Time",
    .id_keys = "Suit / Application No.+Court+Time", .title_keys = "Suit / Application No.",
    .interval = 600, .record_type = "t-live", .free_tier = 1, .description = "d" },
  { .id = "TM_LIVE_KTMAG", .name = "Kwun Tong Magistrates' grid",
    .url = "https://e-services.judiciary.hk/dcl/view.jsp?lang=en&date=23122026&court=KTMAG",
    .mode = HP_HTML, .table_must = "Case No", .table_follow = 1,
    .table_header_must = "Case No", .table_span_left = 1, .table_fill_down = "Time 時間",
    .require_keys = "Case No 案件編號+Hearing 聆訊", .id_keys = "Case No 案件編號",
    .title_keys = "Case No 案件編號",
    .interval = 600, .record_type = "t-live", .free_tier = 1, .description = "d" },
  { .id = "TM_LIVE_IBARAKI", .name = "Ibaraki river cameras",
    .url = "http://www.kasen.pref.ibaraki.jp/pc/ajax/itv.json",
    .object_map = 1, .array_path = ".", .title_keys = "an", .id_keys = "_key",
    .lat_key = "lat", .lon_key = "lng",
    .interval = 600, .record_type = "t-live", .free_tier = 1, .description = "d" },
  { .id = "TM_LIVE_TOYAMA_CAM", .name = "Toyama road cameras",
    .url = "https://www.toyama-douro.toyama.toyama.jp/json/camera_master.json",
    .object_map = 1, .array_path = ".", .title_keys = "name", .id_keys = "_key",
    .lat_key = "lat", .lon_key = "lng",
    .interval = 600, .record_type = "t-live", .free_tier = 1, .description = "d" },
  { .id = "TM_LIVE_TOYAMA_SNOW", .name = "Toyama snow gauges",
    .url = "https://www.toyama-douro.toyama.toyama.jp/json/snow_master.json",
    .object_map = 1, .array_path = ".", .title_keys = "name", .id_keys = "_key",
    .lat_key = "lat", .lon_key = "lng",
    .interval = 600, .record_type = "t-live", .free_tier = 1, .description = "d" },
  { .id = "TM_LIVE_TOYAMA_FREEZE", .name = "Toyama freeze sensors",
    .url = "https://www.toyama-douro.toyama.toyama.jp/json/freeze_master.json",
    .object_map = 1, .array_path = ".", .title_keys = "name", .id_keys = "_key",
    .lat_key = "lat", .lon_key = "lng",
    .interval = 600, .record_type = "t-live", .free_tier = 1, .description = "d" },
  { .id = "TM_LIVE_HYOGO_RIVER", .name = "Hyogo river cameras", .url = "https://hyogo.kasenkanshi.info/",
    .json_attr = "data-river-cameras", .array_path = ".", .title_keys = "camera_name",
    .id_keys = "id", .lat_key = "latitude", .lon_key = "longitude",
    .interval = 600, .record_type = "t-live", .free_tier = 1, .description = "d" },
  { .id = "TM_LIVE_HYOGO_DAM", .name = "Hyogo dam cameras", .url = "https://hyogo.kasenkanshi.info/",
    .json_attr = "data-dam-cameras", .array_path = ".", .title_keys = "camera_name",
    .id_keys = "id", .lat_key = "latitude", .lon_key = "longitude",
    .interval = 600, .record_type = "t-live", .free_tier = 1, .description = "d" },
  { .id = "TM_LIVE_HKEX", .name = "HKEX title search",
    .url = "https://www1.hkexnews.hk/search/titleSearchServlet.do?sortDir=0&sortByOptions=DateTime"
           "&category=0&market=SEHK&stockId=-1&documentType=-1&fromDate=20261216&toDate=20261218"
           "&title=&searchType=0&t1code=-2&t2Gcode=-2&t2code=-2&rowRange=100&lang=E",
    .string_path = "result", .array_path = "result", .title_keys = "TITLE", .id_keys = "NEWS_ID",
    .total_path = "recordCnt",
    .interval = 600, .record_type = "t-live", .free_tier = 1, .description = "d" },
  { .id = "TM_LIVE_MOFCOM", .name = "MOFCOM announcements (jpaas data.html)",
    .url = "https://www.mofcom.gov.cn/api-gateway/jpaas-publish-server/front/page/build/unit"
           "?parseType=bulidstatic&webId=8f43c7ad3afc411fb56f281724b73708"
           "&tplSetId=52551ea0e2c14bca8c84792f7aa37ead&pageType=column"
           "&tagId=%E5%88%86%E9%A1%B5%E5%88%97%E8%A1%A8&editType=null"
           "&pageId=e17b35bcd44d43908368d7e92c7bef00",
    .mode = HP_HTML, .string_path = "data.html", .href_must = "/art/",
    .interval = 600, .record_type = "t-live", .free_tier = 1, .description = "d" },
  { .id = "TM_LIVE_SAMR", .name = "SAMR consumer-goods recalls (jpaas data.html)",
    .url = "https://www.samrdprc.org.cn/api-gateway/jpaas-publish-server/front/page/build/unit"
           "?parseType=bulidstatic&webId=VCswhVy4jx8aJOSwL9vnk&tplSetId=EUiBCTIffX3miw82HR5TP"
           "&pageType=column&tagId=%E5%88%86%E9%A1%B5%E5%88%97%E8%A1%A8&editType=null"
           "&pageId=WECv6bGROQomXvG1juqWU",
    .mode = HP_HTML, .string_path = "data.html", .href_must = "/art/",
    .interval = 600, .record_type = "t-live", .free_tier = 1, .description = "d" },
};
HP_REGISTER_TABLE(TMAP)

/* A sink that COUNTS, for the live bodies (the capture above holds 64): data
 * records, their distinct remote keys (rule 4 — emitted must be storable),
 * and the notices beside them. */
static int g_lc_n, g_lc_notices, g_lc_geo, g_lc_cap;
static char **g_lc_keys;
static char g_lc_first[512], g_lc_notice_types[256];
static int lc_emit(struct intel_sink *s, const intel_item *it) {
  (void)s;
  const char *rt = it->record_type ? it->record_type : "";
  if (!strncmp(rt, "collector-", 10)) {
    g_lc_notices++;
    size_t w = strlen(g_lc_notice_types);
    snprintf(g_lc_notice_types + w, sizeof g_lc_notice_types - w, "%s%s", w ? "," : "", rt);
    return 1;
  }
  if (g_lc_n == g_lc_cap) {
    g_lc_cap = g_lc_cap ? g_lc_cap * 2 : 256;
    g_lc_keys = realloc(g_lc_keys, (size_t)g_lc_cap * sizeof *g_lc_keys);
  }
  g_lc_keys[g_lc_n++] = strdup(it->remote_key ? it->remote_key : "");
  if (it->has_geo) g_lc_geo++;
  if (g_lc_n == 1)
    snprintf(g_lc_first, sizeof g_lc_first, "%s | %s | %s", it->remote_key ? it->remote_key : "",
             it->title ? it->title : "", it->link ? it->link : "");
  return 1;
}
static int lc_strcmp(const void *a, const void *b) {
  return strcmp(*(char *const *)a, *(char *const *)b);
}
/* -> records emitted; *distinct = distinct remote keys among them. */
static int run_source_count(const char *id, int *distinct) {
  for (int i = 0; i < g_lc_n; i++) free(g_lc_keys[i]);
  g_lc_n = g_lc_notices = g_lc_geo = 0;
  g_lc_first[0] = g_lc_notice_types[0] = 0;
  const source_def *d = find_def(id);
  if (!d) { printf("FAIL  no such source %s\n", id); g_fail++; return -1; }
  intel_sink sink = { .ctx = NULL, .emit = lc_emit };
  source_ctx ctx = { .source_id = id, .entity = NULL };
  d->run(&ctx, &sink);
  qsort(g_lc_keys, (size_t)g_lc_n, sizeof *g_lc_keys, lc_strcmp);
  int dn = 0;
  for (int i = 0; i < g_lc_n; i++) if (!i || strcmp(g_lc_keys[i], g_lc_keys[i - 1])) dn++;
  *distinct = dn;
  return g_lc_n;
}
/* A saved live body, whole (binary-safe), or NULL. Caller frees. */
static char *live_body(const char *name, size_t *len) {
  const char *dir = getenv("HPT_LIVE_DIR");
  if (!dir || !*dir) return NULL;
  char path[1024];
  snprintf(path, sizeof path, "%s/%s", dir, name);
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  char *b = n > 0 ? malloc((size_t)n + 1) : NULL;
  if (b && fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); b = NULL; }
  fclose(f);
  if (b) { b[n] = 0; *len = (size_t)n; }
  return b;
}
/* Run one live row over its saved body; print and check what came out. A
 * missing body is a skip, said so — the offline cases above are the gate. */
static void live_case(const char *tag, const char *id, const char *file, const char *match) {
  size_t len = 0;
  char *b = live_body(file, &len);
  if (!b) { printf("  skip  %s: %s (no $HPT_LIVE_DIR/%s)\n", tag, id, file); return; }
  fx_reset();
  fx_add_bin(match, 200, b, len);
  int distinct = 0;
  int n = run_source_count(id, &distinct);
  printf("        %s: %s body=%zu bytes -> records=%d distinct_keys=%d geo=%d notices=%d [%s]\n"
         "          first: %s\n", tag, id, len, n, distinct, g_lc_geo, g_lc_notices,
         g_lc_notice_types, g_lc_first);
  char what[160];
  snprintf(what, sizeof what, "%s: %s reads the live body, every record a distinct key", tag, id);
  ok(n > 0 && distinct == n && !strstr(g_lc_notice_types, "fetch-failure"), what);
  free(b);
}

/* A ZIP of `n` STORED entries (no compression, so the test needs no zlib and
 * the payload bytes appear in the archive verbatim), with a central directory
 * and end record. CRCs are 0: nothing in the engine checks them. Caller frees;
 * *len receives the size. */
static void put16(unsigned char *p, unsigned v) { p[0] = v & 0xff; p[1] = (v >> 8) & 0xff; }
static void put32(unsigned char *p, unsigned long v) {
  p[0] = v & 0xff; p[1] = (v >> 8) & 0xff; p[2] = (v >> 16) & 0xff; p[3] = (v >> 24) & 0xff;
}
static char *mk_zip(const char *const *names, const char *const *datas,
                    const size_t *lens, int n, size_t *len) {
  size_t cap = 22;
  for (int i = 0; i < n; i++) cap += 30 + 46 + 2 * strlen(names[i]) + lens[i];
  unsigned char *z = calloc(1, cap), *w = z;
  unsigned long offs[8];
  for (int i = 0; i < n && i < 8; i++) {
    size_t nl = strlen(names[i]);
    offs[i] = (unsigned long)(w - z);
    put32(w, 0x04034b50UL); put16(w + 4, 20); put16(w + 8, 0);
    put32(w + 18, (unsigned long)lens[i]); put32(w + 22, (unsigned long)lens[i]);
    put16(w + 26, (unsigned)nl); put16(w + 28, 0);
    memcpy(w + 30, names[i], nl); memcpy(w + 30 + nl, datas[i], lens[i]);
    w += 30 + nl + lens[i];
  }
  unsigned long cd = (unsigned long)(w - z);
  for (int i = 0; i < n && i < 8; i++) {
    size_t nl = strlen(names[i]);
    put32(w, 0x02014b50UL); put16(w + 4, 20); put16(w + 6, 20); put16(w + 10, 0);
    put32(w + 20, (unsigned long)lens[i]); put32(w + 24, (unsigned long)lens[i]);
    put16(w + 28, (unsigned)nl); put32(w + 42, offs[i]);
    memcpy(w + 46, names[i], nl);
    w += 46 + nl;
  }
  unsigned long cdsz = (unsigned long)(w - z) - cd;
  put32(w, 0x06054b50UL); put16(w + 8, (unsigned)n); put16(w + 10, (unsigned)n);
  put32(w + 12, cdsz); put32(w + 16, cd);
  w += 22;
  *len = (size_t)(w - z);
  return (char *)z;
}

/* A minimal .xlsx: `nsheets` worksheets named "m1".."mN", each holding a header
 * row (name,code) and two data rows, built with mk_zip above so the test needs
 * no fixture file and no Python. Cells are inline strings, so there is no
 * sharedStrings member to keep in step.
 *
 * `drop` (1-based, 0 for none) declares a sheet in xl/workbook.xml and then
 * does NOT write its zip member, which is a workbook that converts every sheet
 * but one — the shape the disclosure exists for. Caller frees. */
static char *mk_xlsx(int nsheets, int drop, size_t *len) {
  static char wbx[1024], rels[1024], sh[8][512];
  const char *names[8]; const char *datas[8]; size_t lens[8];
  size_t w = 0;
  w = (size_t)snprintf(wbx, sizeof wbx,
      "<?xml version=\"1.0\"?><workbook xmlns=\"http://schemas.openxmlformats.org"
      "/spreadsheetml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org"
      "/officeDocument/2006/relationships\"><sheets>");
  for (int i = 1; i <= nsheets; i++)
    w += (size_t)snprintf(wbx + w, sizeof wbx - w,
        "<sheet name=\"m%d\" sheetId=\"%d\" r:id=\"rId%d\"/>", i, i, i);
  snprintf(wbx + w, sizeof wbx - w, "</sheets></workbook>");

  w = (size_t)snprintf(rels, sizeof rels,
      "<?xml version=\"1.0\"?><Relationships xmlns=\"http://schemas.openxmlformats"
      ".org/package/2006/relationships\">");
  for (int i = 1; i <= nsheets; i++)
    w += (size_t)snprintf(rels + w, sizeof rels - w,
        "<Relationship Id=\"rId%d\" Type=\"http://schemas.openxmlformats.org"
        "/officeDocument/2006/relationships/worksheet\" "
        "Target=\"worksheets/sheet%d.xml\"/>", i, i);
  snprintf(rels + w, sizeof rels - w, "</Relationships>");

  int n = 0;
  names[n] = "xl/workbook.xml";            datas[n] = wbx;  lens[n] = strlen(wbx);  n++;
  names[n] = "xl/_rels/workbook.xml.rels"; datas[n] = rels; lens[n] = strlen(rels); n++;
  static char path[8][40];
  for (int i = 1; i <= nsheets && n < 8; i++) {
    if (i == drop) continue;
    snprintf(sh[i - 1], sizeof sh[0],
        "<?xml version=\"1.0\"?><worksheet xmlns=\"http://schemas.openxmlformats"
        ".org/spreadsheetml/2006/main\"><sheetData>"
        "<row r=\"1\"><c r=\"A1\" t=\"inlineStr\"><is><t>name</t></is></c>"
                     "<c r=\"B1\" t=\"inlineStr\"><is><t>code</t></is></c></row>"
        "<row r=\"2\"><c r=\"A2\" t=\"inlineStr\"><is><t>row %d-1</t></is></c>"
                     "<c r=\"B2\" t=\"inlineStr\"><is><t>m%d-1</t></is></c></row>"
        "<row r=\"3\"><c r=\"A3\" t=\"inlineStr\"><is><t>row %d-2</t></is></c>"
                     "<c r=\"B3\" t=\"inlineStr\"><is><t>m%d-2</t></is></c></row>"
        "</sheetData></worksheet>", i, i, i, i);
    snprintf(path[i - 1], sizeof path[0], "xl/worksheets/sheet%d.xml", i);
    names[n] = path[i - 1]; datas[n] = sh[i - 1]; lens[n] = strlen(sh[i - 1]); n++;
  }
  return mk_zip(names, datas, lens, n, len);
}

/* Number of captured rows of a given record_type, and the first of them. */
static int cap_count(const char *rtype, const cap **first) {
  int n = 0;
  if (first) *first = NULL;
  for (int i = 0; i < g_ncap; i++)
    if (!strcmp(g_cap[i].rtype, rtype)) { if (first && !*first) *first = &g_cap[i]; n++; }
  return n;
}
#define NOTICE "collector-shape-notice"

/* Did the run capture a record whose id_keys value was `id`? The engine keys a
 * record's uid as "<source>|<id>", so the key's tail is the identity — which is
 * what distinguishes "this run read records 5-8" from "it read 1-4 again". */
static int g_cap_ids_has(const char *id) {
  size_t n = strlen(id);
  for (int i = 0; i < g_ncap; i++) {
    const char *k = g_cap[i].key, *bar = strrchr(k, '|');
    const char *tail = bar ? bar + 1 : k;
    if (strlen(tail) == n && !strcmp(tail, id)) return 1;
  }
  return 0;
}

static const char *hp_ws_resolver(void *ctx, const char *name) {
  (void)ctx; return !strcmp(name, "HP_TEST_KEY") ? "wskey" : NULL;
}

/* ── tree vs stream: the same body through both readers ───────────────────── */
static char *snap_caps(void) {
  size_t cap = 1024, n = 0;
  char *o = malloc(cap);
  o[0] = 0;
  char hdr[64];
  snprintf(hdr, sizeof hdr, "n=%d\n", g_ncap);
  for (int i = -1; i < g_ncap; i++) {
    const char *parts[4];
    if (i < 0) { parts[0] = hdr; parts[1] = parts[2] = parts[3] = ""; }
    else { parts[0] = g_cap[i].key; parts[1] = g_cap[i].title; parts[2] = g_cap[i].rtype;
           parts[3] = g_full[i] ? g_full[i] : ""; }
    for (int k = 0; k < 4; k++) {
      size_t l = strlen(parts[k]) + 2;
      while (n + l + 1 > cap) { cap *= 2; o = realloc(o, cap); }
      memcpy(o + n, parts[k], l - 2); n += l - 2;
      o[n++] = k == 3 ? '\n' : '\t'; o[n] = 0;
    }
  }
  return o;
}
/* Run `id` against the fixtures already added, once forced onto the tree and
 * once forced onto the stream. Returns 1 when the two captures are
 * byte-identical; *streamed is how many pages the stream run read as a stream
 * (the tree run must read none). */
static int both_readers(const char *id, const char *entity, long *streamed, int *ncap_out) {
  setenv("JO_HP_STREAM_MIN_BYTES", "2000000000", 1);
  long s0 = hp_json_streamed_pages();
  run_source(id, entity);
  char *a = snap_caps();
  int tree_streamed = (int)(hp_json_streamed_pages() - s0);
  int nc = g_ncap;
  setenv("JO_HP_STREAM_MIN_BYTES", "0", 1);
  s0 = hp_json_streamed_pages();
  run_source(id, entity);
  char *b = snap_caps();
  *streamed = hp_json_streamed_pages() - s0;
  unsetenv("JO_HP_STREAM_MIN_BYTES");
  int same = !strcmp(a, b) && tree_streamed == 0 && nc == g_ncap;
  if (!same) {
    fprintf(stderr, "---- tree ----\n%.3000s\n---- stream ----\n%.3000s\n", a, b);
  }
  if (ncap_out) *ncap_out = g_ncap;
  if (getenv("HPT_DEBUG")) { fprintf(stderr, "[both] %s same=%d nc=%d streamed=%ld\n", id, same, g_ncap, *streamed); if (getenv("HPT_DEBUG")[0]=='2') for (int i=0;i<g_ncap;i++) fprintf(stderr, "   %s | %s | %.200s\n", g_cap[i].rtype, g_cap[i].key, g_cap[i].props); }
  free(a); free(b);
  return same;
}
/* A record body of ~`pad` bytes of awkward text: braces, brackets, escaped
 * quotes, a backslash at the end of a string, multibyte. */
static void s_rec(char *o, size_t cap, int i, int dupid) {
  snprintf(o, cap,
    "{\"name\":\"rec %d {x} [y] \\\" \\\\ \xe6\x97\xa5\xe6\x9c\xac\",\"code\":\"c%d\","
    "\"meta\":{\"id\":%d,\"tags\":[\"a\",\"b]\"],\"deep\":{\"k\":[1,2,{\"z\":null}]}},"
    "\"big\":1234567890123456789,\"empty\":\"\",\"flag\":true}",
    i, i, dupid >= 0 ? dupid : i);
}

int main(void) {
  printf("hpengine test\n");

  /* 1. token expansion + JSON list + link template + every field flattened */
  fx_reset();
  fx_add("/s?q=", 200,
    "{\"results\":[{\"legalName\":\"Acme AS\",\"orgno\":\"912345678\","
    "\"address\":{\"city\":\"Oslo\",\"zip\":\"0150\"},"
    "\"nace\":[\"62.010\",\"70.100\"]}]}");
  int rc = run_source("T_JSON", "Acme AS 912345678");
  ok(rc == 0 && g_ncap == 1, "T_JSON emitted one record");
  ok(strstr(g_last_url, "q=Acme%20AS%20912345678") != NULL, "{q} url-encoded");
  ok(strstr(g_last_url, "d=912345678") != NULL, "{qd} digits-only expansion");
  ok(!strcmp(g_cap[0].title, "Acme AS"), "title from title_keys");
  ok(strstr(g_cap[0].key, "T_JSON|912345678") != NULL, "remote_key = id|record id");
  ok(strstr(g_cap[0].props, "\"address.city\":\"Oslo\"") != NULL, "nested object flattened");
  ok(strstr(g_cap[0].props, "\"nace.0\":\"62.010\"") != NULL, "array flattened by index");
  ok(strstr(g_cap[0].props, "\"real_fetch\":true") != NULL, "provenance stamped");
  ok(strstr(g_cap[0].props, "\"endpoint\":\"https://x.test/s?q=") != NULL, "endpoint recorded");
  ok(!strcmp(g_cap[0].link, "https://x.test/c/912345678"), "link_tmpl {v} substitution");
  ok(!strcmp(g_cap[0].rtype, "t-company"), "record_type stamped");

  /* 2. second hop merges the detail document under detail.* */
  fx_reset();
  fx_add("/list?q=", 200, "{\"items\":[{\"name\":\"A\",\"num\":\"1\"},{\"name\":\"B\",\"num\":\"2\"}]}");
  fx_add("/detail/1", 200, "{\"role\":\"chair\",\"person\":{\"name\":\"Nils\"}}");
  fx_add("/detail/2", 200, "{\"role\":\"ceo\",\"person\":{\"name\":\"Ida\"}}");
  rc = run_source("T_DEEP", "acme");
  ok(rc == 0 && g_ncap == 2, "T_DEEP emitted two records");
  ok(strstr(g_cap[0].props, "\"detail.person.name\":\"Nils\"") != NULL, "detail hop merged (1)");
  ok(strstr(g_cap[1].props, "\"detail.role\":\"ceo\"") != NULL, "detail hop merged (2)");
  ok(g_ncalls == 3, "one list call + one detail call per record");

  /* 2a-path. A detail value that is a site-relative path keeps its slashes
   * (GOV.UK's `link`); each segment is still encoded. Fails against the old
   * line, which asked for /api/content%2Fcma-cases%2Fa%20b and merged nothing.
   * The control is every other detail test here: a value with no leading
   * slash is encoded whole, as before. */
  fx_reset();
  fx_add("/plist", 200, "{\"items\":[{\"name\":\"A\",\"link\":\"/cma-cases/a b\"}]}");
  fx_add("/api/content/cma-cases/a%20b", 200, "{\"role\":\"case\"}");
  rc = run_source("T_DEEP_PATH", "acme");
  ok(rc == 0 && g_ncap == 1 && g_ncalls == 2 &&
     strstr(g_cap[0].props, "\"detail.role\":\"case\"") != NULL &&
     !strstr(g_cap[0].props, "_detail_error"),
     "2a-path: a path-valued detail key keeps its slashes");

  /* 2b. the detail hop is sent with the row's own headers. It used to be sent
   * with none, so a row that authenticates by header got 401/403 on every hop
   * and stored _detail_error on every record. The POST body's content type is
   * NOT carried: the hop is a body-less GET. */
  fx_reset();
  fx_add("/hlist", 200, "{\"items\":[{\"name\":\"A\",\"num\":\"7\"}]}");
  fx_add("/hdetail/7", 200, "{\"role\":\"chair\"}");
  rc = run_source("T_DEEP_HDR_POST", "acme");
  ok(rc == 0 && g_ncap == 1 && g_ncalls == 2 &&
     strstr(g_cap[0].props, "\"detail.role\":\"chair\"") != NULL &&
     !strstr(g_cap[0].props, "_detail_error"),
     "2b: the detail hop is fetched and merged");
  ok(strstr(g_call_hdrs[1], "X-Api-Token: tok-123") != NULL &&
     strstr(g_call_hdrs[1], "User-Agent: jo-test/1") != NULL,
     "2b: the detail hop carries the row's token and User-Agent");
  ok(!strstr(g_call_hdrs[1], "Content-Type:") && strstr(g_call_hdrs[0], "Content-Type: application/json"),
     "2b: the POST's content type rides on the list call only, not the GET hop");

  /* 2c. a Content-Type the ROW declares stays on the hop (PY_AIP: 500 without) */
  fx_reset();
  fx_add("/clist?q=", 200, "{\"items\":[{\"name\":\"A\",\"num\":\"9\"}]}");
  fx_add("/cdetail/9", 200, "{\"role\":\"x\"}");
  rc = run_source("T_DEEP_CTYPE", "acme");
  ok(rc == 0 && g_ncalls == 2 && strstr(g_call_hdrs[1], "Content-Type: application/json") != NULL,
     "2c: a row-declared Content-Type is sent on the detail hop too");

  /* 3. array auto-discovery when no array_path is declared */
  fx_reset();
  fx_add("/auto?q=", 200,
    "{\"meta\":{\"n\":2},\"payload\":{\"rows\":[{\"name\":\"R1\",\"id\":\"a\"},"
    "{\"name\":\"R2\",\"id\":\"b\"}]}}");
  rc = run_source("T_AUTO", "x");
  ok(rc == 0 && g_ncap == 2, "T_AUTO found the record array unaided");

  /* 4. headerless CSV -> col0..colN, filtered to the query */
  fx_reset();
  fx_add("/f.csv", 200, "1001,\"ACME TRADING LTD\",-0- \n1002,\"OTHER CORP\",-0- \n");
  rc = run_source("T_CSV", "ACME");
  ok(rc == 0 && g_ncap == 1, "T_CSV filter_query kept only the matching row");
  ok(strstr(g_cap[0].props, "\"col1\":\"ACME TRADING LTD\"") != NULL, "positional columns");

  /* 5. HTML mode extracts real anchors and honours href_must */
  fx_reset();
  fx_add("/h?q=", 200,
    "<html><a href=\"/nav/home\">Home page</a>"
    "<a href=\"/rec/77\">ACME TRADING LTD</a>"
    "<a href=\"/rec/77\">ACME TRADING LTD</a></html>");
  rc = run_source("T_HTML", "ACME");
  ok(rc == 0 && g_ncap == 1, "T_HTML kept one anchor (href filter + dedupe)");
  ok(!strcmp(g_cap[0].link, "https://x.test/rec/77"), "relative href resolved against base");

  /* 6. credential gating: no key -> no request, not an error, and the empty is
   * DISCLOSED rather than silent.
   *
   * This used to assert g_ncap == 0. A bare zero is exactly the invisible
   * nothing CLAUDE.md rule 1 names: fetch_log status='ok' records=0, the run
   * line green, and no way for a consumer to tell "gated, never asked" from
   * "asked and the upstream had nothing". The twelve hand-written collectors
   * were fixed by _credential_notice.inc (audit #29); the engine's own gate is
   * the same defect in the other copy of the code, so it now emits that one
   * shape too. What must stay true is that the row is an ACCOUNTING record and
   * not a finding — constant remote_key, no observation in it — and that no
   * request is made, which is what the rest of this case pins. */
  fx_reset();
  unsetenv("HP_TEST_KEY");
  fx_add("/k?q=", 200, "{\"a\":[{\"name\":\"n\"}]}");
  rc = run_source("T_KEYED", "acme");
  ok(rc == 0 && g_ncalls == 0, "missing credential = no call, not an error");
  ok(g_ncap == 1, "missing credential is disclosed as one record, not silence");
  ok(g_ncap == 1 && strstr(g_cap[0].props, "\"status\":\"needs_credential\"") != NULL,
     "and that record is the status notice, carrying no observation");
  setenv("HP_TEST_KEY", "secret", 1);
  rc = run_source("T_KEYED", "acme");
  ok(g_ncalls == 1, "credential present = request made");
  ok(strstr(g_last_hdrs, "Authorization: Basic c2VjcmV0Og==") != NULL,
     "{keyb64} = base64(\"key:\") basic auth");

  /* 6b. the data URL is published on an index page, not fixed.
   *
   * Two things have to hold, and the second is the one that matters. The row
   * must fetch the link the index ACTUALLY carries today (a relative href,
   * resolved against the index URL) — and when no link matches, it must fail
   * honestly rather than fall back to the stale URL baked into .url. A
   * fallback would re-fetch last year's file and report success, which is the
   * exact silent staleness this opt exists to end. */
  fx_reset();
  fx_add("/portal.html", 200,
    "<html><ul>"
    "<li><a href=\"/data/02biyoujo202608.csv\">美容所</a></li>"
    "<li><a href=\"/data/01riyoujo202608.csv\">理容所</a></li>"
    "</ul></html>");
  fx_add("/data/01riyoujo202608.csv", 200, "A001,Shop One\nA002,Shop Two\n");
  fx_add("/data/old202401.csv", 200, "STALE,should never be fetched\n");
  rc = run_source("T_INDEX", NULL);
  ok(rc == 0 && g_ncap == 2, "T_INDEX read the CSV the index links to");
  ok(strstr(g_last_url, "01riyoujo202608.csv") != NULL,
     "the resolved href was fetched, not the declared .url");
  ok(strstr(g_last_url, "old202401") == NULL, "the stale declared url was not used");
  ok(g_ncalls == 2, "one index fetch + one data fetch");
  ok(g_ncap == 2 && !strcmp(g_cap[0].title, "Shop One"), "records come from the linked file");

  fx_reset();
  fx_add("/portal.html", 200, "<html><a href=\"/data/02biyoujo202608.csv\">x</a></html>");
  fx_add("/data/old202401.csv", 200, "STALE,should never be fetched\n");
  rc = run_source("T_INDEX_MISS", NULL);
  ok(rc == -1 && g_ncap == 0, "no matching href = honest failure, no records");
  ok(g_ncalls == 1, "and NO fallback fetch of the stale declared url");

  /* 7. entity-shape gate */
  fx_reset();
  fx_add("/d?h=", 200, "{\"x\":[{\"name\":\"n\"}]}");
  rc = run_source("T_DOMAIN_ONLY", "John Smith");
  ok(rc == 0 && g_ncalls == 0, "HP_DOMAIN row skips a person name without fetching");
  rc = run_source("T_DOMAIN_ONLY", "https://acme.example/x");
  ok(g_ncalls == 1 && strstr(g_last_url, "h=acme.example") != NULL,
     "{qh} reduces a URL to its host");

  /* 8. POST with a body template */
  fx_reset();
  fx_add("/p", 200, "{\"hits\":[{\"name\":\"P\",\"id\":\"7\"}]}");
  rc = run_source("T_POST", "acme corp");
  ok(rc == 0 && g_ncap == 1, "T_POST emitted");
  ok(!strcmp(g_last_body, "{\"q\":\"acme corp\"}"), "{Q} raw in POST body");

  /* 9. failure semantics: 404 = honest empty (rc 0), 5xx = errored (rc -1).
   *
   * These two used to assert `g_ncap == 0` — nothing emitted at all. That was
   * the right contract when the only thing the engine could emit was a record,
   * and it is the wrong one now: rule 1 says a failure "degrades to an explicit
   * error / NOT_FOUND / needs-credential note, never to invented content", and
   * `not_found` is named in the rule. So the contract being pinned here is what
   * it always meant — no record was INVENTED — and it is now stated as such:
   * zero records of the row's own record_type, one collector-fetch-failure
   * disclosure. Counting by type rather than by total is also what keeps these
   * two from breaking every time a new notice is added. */
  fx_reset();                        /* entity has digits so {qd} resolves and
                                      * the request is really made -> real 404 */
  rc = run_source("T_JSON", "ghost 999888");
  int nf_rec = 0, nf_note = 0;
  for (int i = 0; i < g_ncap; i++) {
    if (!strcmp(g_cap[i].rtype, "collector-fetch-failure")) nf_note++;
    else nf_rec++;
  }
  ok(rc == 0 && nf_rec == 0 && g_ncalls == 1,
     "404 is an honest empty, not an error — and no record is invented");
  ok(nf_note == 1,
     "and the 404 is DISCLOSED as a not-found, not stored as silence");
  fx_reset();
  rc = run_source("T_JSON", "no digits here");
  ok(rc == 0 && g_ncalls == 0, "a template token the entity cannot fill = skip, no call");
  fx_reset();
  fx_add("/err?q=", 503, "upstream down");
  rc = run_source("T_ERR", "x");
  int e5_rec = 0, e5_note = 0;
  for (int i = 0; i < g_ncap; i++) {
    if (!strcmp(g_cap[i].rtype, "collector-fetch-failure")) e5_note++;
    else e5_rec++;
  }
  ok(rc == -1 && e5_rec == 0, "5xx surfaces as an errored source");
  ok(e5_note == 1, "and the 5xx is disclosed as data as well as in rc");
  fx_reset();
  rc = run_source("T_JSON", "");
  ok(rc == 0 && g_ncalls == 0, "no entity = no work (on-demand pivot)");

  /* 9b. ICAO24 gate: a Mode-S address is 6 hex chars, not a 32/40/64 hash */
  fx_reset();
  fx_add("/i?h=", 200, "{\"ac\":[{\"hex\":\"4ca1fd\",\"r\":\"EI-ABC\"}]}");
  rc = run_source("T_ICAO", "4ca1fd");
  ok(rc == 0 && g_ncap == 1 && g_ncalls == 1, "HP_ICAO24 accepts a 6-hex Mode-S address");
  rc = run_source("T_ICAO", "Acme Airways");
  ok(g_ncalls == 1, "HP_ICAO24 rejects a name without fetching");

  /* 9c. EXHAUSTIVE USE: no implicit cap — every record in the response is used */
  fx_reset();
  fx_add("/s?q=", 200,
    "{\"results\":[{\"legalName\":\"A\",\"orgno\":\"1\"},{\"legalName\":\"B\",\"orgno\":\"2\"},"
    "{\"legalName\":\"C\",\"orgno\":\"3\"},{\"legalName\":\"D\",\"orgno\":\"4\"},"
    "{\"legalName\":\"E\",\"orgno\":\"5\"},{\"legalName\":\"F\",\"orgno\":\"6\"},"
    "{\"legalName\":\"G\",\"orgno\":\"7\"},{\"legalName\":\"H\",\"orgno\":\"8\"},"
    "{\"legalName\":\"I\",\"orgno\":\"9\"},{\"legalName\":\"J\",\"orgno\":\"10\"},"
    "{\"legalName\":\"K\",\"orgno\":\"11\"},{\"legalName\":\"L\",\"orgno\":\"12\"},"
    "{\"legalName\":\"M\",\"orgno\":\"13\"},{\"legalName\":\"N\",\"orgno\":\"14\"},"
    "{\"legalName\":\"O\",\"orgno\":\"15\"},{\"legalName\":\"P\",\"orgno\":\"16\"},"
    "{\"legalName\":\"Q\",\"orgno\":\"17\"},{\"legalName\":\"R\",\"orgno\":\"18\"},"
    "{\"legalName\":\"S\",\"orgno\":\"19\"},{\"legalName\":\"T\",\"orgno\":\"20\"},"
    "{\"legalName\":\"U\",\"orgno\":\"21\"},{\"legalName\":\"V\",\"orgno\":\"22\"},"
    "{\"legalName\":\"W\",\"orgno\":\"23\"},{\"legalName\":\"X\",\"orgno\":\"24\"},"
    "{\"legalName\":\"Y\",\"orgno\":\"25\"},{\"legalName\":\"Z\",\"orgno\":\"26\"},"
    "{\"legalName\":\"AA\",\"orgno\":\"27\"},{\"legalName\":\"AB\",\"orgno\":\"28\"}]}");
  rc = run_source("T_JSON", "many 1234");
  ok(rc == 0 && g_ncap == 28, "no declared cap = all 28 records used (was 25)");

  /* 9d. a declared cap is honoured AND disclosed as a truncation notice */
  fx_reset();
  fx_add("/cap?q=", 200,
    "{\"items\":[{\"name\":\"A\",\"id\":\"1\"},{\"name\":\"B\",\"id\":\"2\"},"
    "{\"name\":\"C\",\"id\":\"3\"},{\"name\":\"D\",\"id\":\"4\"}]}");
  rc = run_source("T_CAPPED", "x");
  ok(rc == 0 && g_ncap == 3, "declared cap emits 2 records + 1 truncation notice");
  ok(!strcmp(g_cap[2].rtype, "collector-truncation-notice"),
     "the shortfall is disclosed as a record, not just a log line");
  ok(strstr(g_cap[2].props, "\"records_available\":4") != NULL &&
     strstr(g_cap[2].props, "\"records_used\":2") != NULL,
     "notice states records_used vs records_available");
  ok(strstr(g_cap[2].props, "\"remedy\"") != NULL,
     "notice names the remedy (raise the cap) rather than just complaining");

  /* 9e. next-link pagination walks to the end */
  fx_reset();
  fx_add("/pn?q=", 200,
    "{\"items\":[{\"name\":\"p1a\",\"id\":\"1\"},{\"name\":\"p1b\",\"id\":\"2\"}],"
    "\"next\":\"https://x.test/pn2\"}");
  fx_add("/pn2", 200,
    "{\"items\":[{\"name\":\"p2a\",\"id\":\"3\"}],\"next\":null}");
  rc = run_source("T_PAGE_NEXT", "x");
  ok(rc == 0 && g_ncap == 3 && g_ncalls == 2,
     "next_path pagination reads page 2 instead of discarding it");

  /* 9e-206. HTTP 206 Partial Content to a request that sent no Range is the
   *   server's own paging signal, and its body is the whole page. Measured
   *   2026-12-22 on hubeau.eaufrance.fr: every page of a multi-page result
   *   answers 206 (the LAST page too), with a "next" URL in the body and no
   *   Content-Range; a one-page result answers 200. The engine accepted only
   *   200, so six batch-95 Hub'Eau rows read nothing. */
  {
    fx_reset();
    fx_add("/pn?q=", 206,
      "{\"items\":[{\"name\":\"p1a\",\"id\":\"1\"},{\"name\":\"p1b\",\"id\":\"2\"}],"
      "\"next\":\"https://x.test/pn2\"}");
    fx_add("/pn2", 206,
      "{\"items\":[{\"name\":\"p2a\",\"id\":\"3\"}],\"next\":null}");
    rc = run_source("T_PAGE_NEXT", "x");
    ok(rc == 0 && g_ncap == 3 && g_ncalls == 2 && cap_count("t-page", NULL) == 3,
       "9e-206a: a 206 JSON page (no Range sent) is read, and its next link is walked");

    /* Rule 1: the status does not make the body a feed. A 206 whose body is
     * not the feed fails exactly as the same body on a 200 does. */
    static const char *const NOTFEED =
      "<!DOCTYPE html><html><head><title>Maintenance</title></head>"
      "<body><p>Service temporarily unavailable</p></body></html>";
    fx_reset();
    fx_add("/pn?q=", 200, NOTFEED);
    int rc200 = run_source("T_PAGE_NEXT", "x");
    int n200 = g_ncap, f200 = cap_count("collector-fetch-failure", NULL);
    fx_reset();
    fx_add("/pn?q=", 206, NOTFEED);
    int rc206 = run_source("T_PAGE_NEXT", "x");
    if (!(rc206 == rc200 && g_ncap == n200 && f200 == 1 &&
          cap_count("collector-fetch-failure", NULL) == 1 && cap_count("t-page", NULL) == 0))
      printf("      200: rc=%d ncap=%d fail=%d  206: rc=%d ncap=%d fail=%d\n",
             rc200, n200, f200, rc206, g_ncap, cap_count("collector-fetch-failure", NULL));
    ok(rc206 == rc200 && g_ncap == n200 && f200 == 1 &&
       cap_count("collector-fetch-failure", NULL) == 1 && cap_count("t-page", NULL) == 0,
       "9e-206b: a 206 whose body is not the feed is a failed fetch, as on a 200 (rule 1)");

    /* A 206 that IS a byte-range slice (Range sent / Content-Range back) is a
     * piece of a document, never read as the answer, and not a silent empty. */
    fx_reset();
    fx_add("/pn?q=", FX_206_SLICE,
      "{\"items\":[{\"name\":\"p1a\",\"id\":\"1\"}],\"next\":null}");
    rc = run_source("T_PAGE_NEXT", "x");
    ok(cap_count("t-page", NULL) == 0 && cap_count("collector-fetch-failure", NULL) == 1,
       "9e-206c: a byte-range 206 slice is not read as the answer, and the run says so");
  }

  /* 9d-bis. XML records reach the sink with their fields intact.
   * Before HP_XML existed, hp_run's switch fell through to hp_run_json, cJSON
   * refused the body, and the row emitted nothing while still registering — so
   * the UK, EU and Swiss consolidated sanctions lists, which are published as
   * XML and only as XML, were unreachable. */
  fx_reset();
  fx_add("/x?q=", 200,
    "<?xml version=\"1.0\"?><list>"
    "<target><ref>7001</ref><name>ACME &amp; CO</name>"
    "<addr><country>CH</country><city>Zug</city></addr></target>"
    "<target><ref>7002</ref><name>BETA LTD</name>"
    "<addr><country>GB</country><city>London</city></addr></target>"
    "</list>");
  rc = run_source("T_XML", "x");
  ok(rc == 0 && g_ncap == 2, "XML mode emits one record per repeated element");
  ok(g_ncap >= 1 && strstr(g_cap[0].title, "ACME & CO") != NULL,
     "XML entities are decoded in the emitted title");
  ok(g_ncap >= 1 && strstr(g_cap[0].props, "\"addr.country\"") != NULL,
     "nested XML elements flatten to dotted keys like JSON does");

  /* 9d-ter. with no array_path the most-repeated element is the record. */
  fx_reset();
  fx_add("/xa?q=", 200,
    "<feed><entry><name>one</name></entry><entry><name>two</name></entry>"
    "<entry><name>three</name></entry></feed>");
  rc = run_source("T_XML_AUTO", "x");
  ok(rc == 0 && g_ncap == 3, "XML record element is auto-detected when unset");

  /* 9d-quater. XML TEXT is decoded: numeric character references to UTF-8,
   * CDATA unwrapped, attributes decoded, undecodable references left literal.
   * Item 7 has no <title>; its @label attribute proves attribute decoding.
   * Item 2's description carries HTML inside CDATA — `<p>` twice per item
   * would out-count `<item>` in auto-detect if CDATA payload were tallied. */
  fx_reset();
  fx_add("/xt?q=", 200,
    "<?xml version=\"1.0\"?><rdf:RDF><channel><title>&#x6b74;</title></channel>"
    "<item><guid>1</guid><title>&#x6b74;&#21490; &#x1F600;</title></item>"
    "<item><guid>2</guid><title>&amp;&lt;&gt;&quot;&apos;</title>"
    "<description><![CDATA[<p>a</p><p>b</p><br></description>]]></description></item>"
    "<item><guid>3</guid><title>\n  <![CDATA[IPA &amp; raw]]>\n</title></item>"
    "<item><guid>4</guid><title>pre <![CDATA[a<b]]> mid &amp; <![CDATA[c]]> post</title></item>"
    "<item><guid>5</guid><title>&#0; &#xD800; &#x110000; &bogus; &#zz; &#12</title></item>"
    "<item><guid>6</guid><title>Plain \xe6\x9d\xb1\xe4\xba\xac title</title></item>"
    "<item label=\"&#x6771;&amp;T\"><guid>7</guid><link>https://x.test/7</link></item>"
    "</rdf:RDF>");
  rc = run_source("T_XML_TEXT", "x");
  ok(rc == 0 && g_ncap == 7, "XML text fixture emits all seven items");
  ok(g_ncap >= 1 && !strcmp(g_cap[0].title, "\xe6\xad\xb4\xe5\x8f\xb2 \xf0\x9f\x98\x80"),
     "hex + decimal NCRs decode to UTF-8 (kanji and a 4-byte emoji)");
  ok(g_ncap >= 2 && !strcmp(g_cap[1].title, "&<>\"'"),
     "the five predefined entities decode");
  ok(g_ncap >= 2 && strstr(g_cap[1].props, "\"description\":\"<p>a</p><p>b</p><br></description>\"") != NULL,
     "markup inside CDATA is text, not child elements, and does not end the element");
  ok(g_ncap >= 3 && !strcmp(g_cap[2].title, "IPA &amp; raw"),
     "a CDATA-only title is unwrapped, payload verbatim, padding trimmed");
  ok(g_ncap >= 4 && !strcmp(g_cap[3].title, "pre a<b mid & c post"),
     "several CDATA sections mixed with entity-bearing text");
  ok(g_ncap >= 5 && !strcmp(g_cap[4].title, "&#0; &#xD800; &#x110000; &bogus; &#zz; &#12"),
     "NUL, surrogate, out-of-range, unknown and malformed references stay literal");
  ok(g_ncap >= 6 && !strcmp(g_cap[5].title, "Plain \xe6\x9d\xb1\xe4\xba\xac title"),
     "text with no reference is byte-identical");
  ok(g_ncap >= 7 && strstr(g_cap[6].props, "\"@label\":\"\xe6\x9d\xb1&T\"") != NULL,
     "attribute values get the same decoding");
  ok(g_ncap >= 1 && strstr(g_cap[0].key, "T_XML_TEXT|1") != NULL,
     "id_keys=guid,link keys on guid first");
  {
    char buf[64];
    snprintf(buf, sizeof buf, "%s", "x&#x0;y");
    hp_xml_decode(buf);
    ok(!strcmp(buf, "x&#x0;y"), "hp_xml_decode never writes a NUL");
    snprintf(buf, sizeof buf, "%s", "<![CDATA[unterminated");
    hp_xml_decode(buf);
    ok(!strcmp(buf, "unterminated"), "an unterminated CDATA keeps its payload");
  }

  /* 9e-bis. the next link is found by rel, not by position.
   * `self` is deliberately first here. A positional `links.0.href` would follow
   * it, refetch page 1 and keep doing so until the page ceiling — losing every
   * later page while still looking like a successful run. */
  fx_reset();
  fx_add("/pr?q=", 200,
    "{\"items\":[{\"name\":\"r1\",\"id\":\"1\"}],"
    "\"links\":[{\"rel\":\"self\",\"href\":\"https://x.test/pr?q=x\"},"
    "{\"rel\":\"next\",\"href\":\"https://x.test/pr2\"}]}");
  fx_add("/pr2", 200,
    "{\"items\":[{\"name\":\"r2\",\"id\":\"2\"}],"
    "\"links\":[{\"rel\":\"self\",\"href\":\"https://x.test/pr2\"}]}");
  rc = run_source("T_PAGE_REL", "x");
  ok(rc == 0 && g_ncap == 2 && g_ncalls == 2,
     "next_path selects the link by rel, not by array position");

  /* 9e-ter. a 0-based page-numbered API fetches page 1, not page 2.
   * page_start's unset value is 0, which used to be coerced to 1 for any
   * non-offset param — so the first extra page came out as 2 and page 1 was
   * silently never fetched. */
  fx_reset();
  fx_add("page=1", 200, "{\"items\":[{\"name\":\"z2\",\"id\":\"2\"}]}");
  fx_add("page=2", 200, "{\"items\":[]}");
  fx_add("/pz?q=", 200, "{\"items\":[{\"name\":\"z1\",\"id\":\"1\"}]}");
  rc = run_source("T_PAGE_ZERO", "x");
  /* base page (0) + page 1 + the empty page 2 that stops the walk. Two records
   * means page 1 was actually read; the pre-fix engine jumped straight to 2 and
   * emitted only the base page's single record. */
  ok(rc == 0 && g_ncap == 2 && g_ncalls == 3,
     "page_zero_based fetches page 1 rather than skipping to page 2");

  /* 9f. offset pagination stops when a page comes back empty */
  fx_reset();
  fx_add("offset=2", 200, "{\"items\":[{\"name\":\"q3\",\"id\":\"3\"}]}");
  fx_add("offset=4", 200, "{\"items\":[]}");
  fx_add("/po?q=", 200,
    "{\"items\":[{\"name\":\"q1\",\"id\":\"1\"},{\"name\":\"q2\",\"id\":\"2\"}]}");
  rc = run_source("T_PAGE_PARAM", "x");
  ok(rc == 0 && g_ncap == 3, "offset pagination collects every page");
  ok(strstr(g_last_url, "offset=4") != NULL, "walk ends on the first empty page");

  /* 9f-ter. an offset parameter not spelled "offset" starts at the URL's own
   * value. The pre-fix engine coerced page_start to 1 and asked for
   * resultOffset=3 — which no fixture below answers except the base page, so
   * the walk re-read page 1, stopped on the repeat, and stored 2 of 3 records. */
  fx_reset();
  fx_add("resultOffset=2", 200, "{\"items\":[{\"name\":\"o3\",\"id\":\"3\"}]}");
  fx_add("resultOffset=4", 200, "{\"items\":[]}");
  fx_add("/ro?q=", 200,
    "{\"items\":[{\"name\":\"o1\",\"id\":\"1\"},{\"name\":\"o2\",\"id\":\"2\"}]}");
  rc = run_source("T_PAGE_RESULTOFFSET", "x");
  ok(rc == 0 && g_ncap == 3, "resultOffset=0 walk advances to 2, not 3");
  ok(strstr(g_last_url, "resultOffset=4") != NULL,
     "resultOffset walk ends on the first empty page");

  /* 9f-quater. …and a 1-based offset keeps its 1: startIndex 1, 3, 5. */
  fx_reset();
  fx_add("startIndex=3", 200, "{\"items\":[{\"name\":\"s3\",\"id\":\"3\"}]}");
  fx_add("startIndex=5", 200, "{\"items\":[]}");
  fx_add("/si?q=", 200,
    "{\"items\":[{\"name\":\"s1\",\"id\":\"1\"},{\"name\":\"s2\",\"id\":\"2\"}]}");
  rc = run_source("T_PAGE_STARTINDEX1", "x");
  ok(rc == 0 && g_ncap == 3, "startIndex=1 walk advances to 3");
  ok(strstr(g_last_url, "startIndex=5") != NULL,
     "startIndex walk ends on the first empty page");

  /* 9f-quinquies. a later page refused with 429 is a walk cut short, and says
   * so. The pre-fix engine broke out of the loop in silence: two records, no
   * notice, rc=0 — indistinguishable from a complete two-record collection. */
  fx_reset();
  fx_add("offset=2", 429, "{\"error\":\"rate limited\"}");
  fx_add("/po?q=", 200,
    "{\"items\":[{\"name\":\"q1\",\"id\":\"1\"},{\"name\":\"q2\",\"id\":\"2\"}]}");
  rc = run_source("T_PAGE_PARAM", "x");
  {
    int notice = 0;
    for (int i = 0; i < g_ncap; i++)
      if (!strcmp(g_cap[i].rtype, "collector-truncation-notice")) notice = 1;
    ok(rc == 0 && notice, "a 429 on a later page emits a truncation notice");
  }
  /* …and so does a 403: a WAF refusing a burst, not the end of the data. */
  fx_reset();
  fx_add("offset=2", 403, "<html>Forbidden</html>");
  fx_add("/po?q=", 200,
    "{\"items\":[{\"name\":\"q1\",\"id\":\"1\"},{\"name\":\"q2\",\"id\":\"2\"}]}");
  rc = run_source("T_PAGE_PARAM", "x");
  {
    int notice = 0;
    for (int i = 0; i < g_ncap; i++)
      if (!strcmp(g_cap[i].rtype, "collector-truncation-notice")) notice = 1;
    ok(rc == 0 && notice, "a 403 on a later page emits a truncation notice");
  }
  /* A 404 after a SHORT page is the end: no notice. (After a FULL page it is
   * the deep-paging-limit signature and files one — hp_later_page_cut.) */
  fx_reset();
  fx_add("offset=2", 404, "not found");
  fx_add("/po?q=", 200,
    "{\"items\":[{\"name\":\"q1\",\"id\":\"1\"}]}");
  rc = run_source("T_PAGE_PARAM", "x");
  {
    int notice = 0;
    for (int i = 0; i < g_ncap; i++)
      if (!strcmp(g_cap[i].rtype, "collector-truncation-notice")) notice = 1;
    ok(rc == 0 && !notice && g_ncap == 1,
       "a 404 on a later page ends the walk without a notice");
  }

  /* 9f-sexies. A later page that does not deliver records: end of data, or a
   * walk cut short? (hp_later_page_cut). JO32_ARC_MLIT_SCHOOL stopped at
   * 36,000 of 56,807 on a 304 with rc=0 and no notice — every status other
   * than 429/5xx used to end a walk in silence. */
  {
#define TRUNC "collector-truncation-notice"
    const char *full2 = "{\"items\":[{\"name\":\"q1\",\"id\":\"1\"},{\"name\":\"q2\",\"id\":\"2\"}]}";
    const cap *tn = NULL;

    /* (a) a 304 the no-cache retry cannot clear: disclosed, with the page,
     *     the status and the URL, and pages_read counts the pages that
     *     delivered — not the request that failed. */
    fx_reset();
    fx_add("offset=2", 304, NULL);
    fx_add("/po?q=", 200, full2);
    rc = run_source("T_PAGE_PARAM", "x");
    ok(rc == 0 && cap_count("t-page", NULL) == 2 && cap_count(TRUNC, &tn) == 1,
       "9f-sexies: a 304 on a later page files a truncation notice");
    ok(tn && strstr(tn->props, "\"failed_page_status\":304") &&
             strstr(tn->props, "\"failed_page\":2") &&
             strstr(tn->props, "\"pages_read\":1") &&
             strstr(tn->props, "\"records_used\":2") &&
             strstr(tn->props, "\"failed_page_url\":\"https://x.test/po?q=x&offset=2\"") &&
             strstr(tn->props, "304 Not Modified") &&
             strstr(tn->title, "page 2 answered 304"),
       "9f-sexies: the notice states the failing page, its status, its URL and the pages read");
    ok(g_ncalls == 3 && strstr(g_call_hdrs[2], "Cache-Control: no-cache") &&
       !strstr(g_call_hdrs[1], "Cache-Control"),
       "9f-sexies: a 304 to an unconditional request is retried once with no-cache");

    /* (b) …and when the retry reaches the origin, the walk simply continues. */
    fx_reset();
    fx_add("offset=4", 200, "{\"items\":[]}");
    fx_add("offset=2", FX_304_UNLESS_NOCACHE, "{\"items\":[{\"name\":\"q3\",\"id\":\"3\"}]}");
    fx_add("/po?q=", 200, full2);
    rc = run_source("T_PAGE_PARAM", "x");
    ok(rc == 0 && cap_count("t-page", NULL) == 3 && cap_count(TRUNC, NULL) == 0,
       "9f-sexies: a 304 cleared by the no-cache retry loses nothing and files nothing");

    /* (c) a row-declared conditional header goes on the FIRST request only. */
    fx_reset();
    fx_add("offset=4", 200, "{\"items\":[]}");
    fx_add("offset=2", 200, "{\"items\":[{\"name\":\"c3\",\"id\":\"3\"}]}");
    fx_add("/pc?q=", 200, full2);
    rc = run_source("T_PAGE_COND", "x");
    ok(rc == 0 && cap_count("t-page", NULL) == 3 && g_ncalls == 3 &&
       strstr(g_call_hdrs[0], "If-None-Match: \"v1\"") &&
       !strstr(g_call_hdrs[1], "If-None-Match") && !strstr(g_call_hdrs[2], "If-None-Match"),
       "9f-sexies: a conditional header reaches page 1 and never a later page");

    /* (d) a 403 after a full page: refused, not finished. */
    fx_reset();
    fx_add("offset=2", 403, "forbidden");
    fx_add("/po?q=", 200, full2);
    rc = run_source("T_PAGE_PARAM", "x");
    ok(rc == 0 && cap_count("t-page", NULL) == 2 && cap_count(TRUNC, &tn) == 1 &&
       tn && strstr(tn->props, "\"failed_page_status\":403"),
       "9f-sexies: a 403 on a later page files a truncation notice");

    /* (e) a 404 after a FULL page of the declared size: the deep-paging
     *     signature, disclosed — but a 404 after a SHORT page is the end
     *     (18d below) and stays silent. */
    fx_reset();
    fx_add("offset=4", 404, NULL);
    fx_add("offset=2", 200, "{\"items\":[{\"name\":\"q3\",\"id\":\"3\"},{\"name\":\"q4\",\"id\":\"4\"}]}");
    fx_add("/po?q=", 200, full2);
    rc = run_source("T_PAGE_PARAM", "x");
    ok(rc == 0 && cap_count("t-page", NULL) == 4 && cap_count(TRUNC, &tn) == 1 &&
       tn && strstr(tn->props, "\"failed_page_status\":404") &&
       strstr(tn->props, "\"failed_page\":3") && strstr(tn->props, "\"pages_read\":2") &&
       strstr(tn->props, "deep-paging limit"),
       "9f-sexies: a 404 after a full page is a walk cut short, and says why it may be");
    fx_reset();
    fx_add("offset=4", 404, NULL);
    fx_add("offset=2", 200, "{\"items\":[{\"name\":\"q3\",\"id\":\"3\"}]}");
    fx_add("/po?q=", 200, full2);
    rc = run_source("T_PAGE_PARAM", "x");
    ok(rc == 0 && cap_count("t-page", NULL) == 3 && cap_count(TRUNC, NULL) == 0,
       "9f-sexies: a 404 after a short page is the end of the data, silently");
    /* …and so is a 500 after a short page (EPA Envirofacts answers a range
     *    past its last row that way). */
    fx_reset();
    fx_add("offset=4", 500, "boom");
    fx_add("offset=2", 200, "{\"items\":[{\"name\":\"q3\",\"id\":\"3\"}]}");
    fx_add("/po?q=", 200, full2);
    rc = run_source("T_PAGE_PARAM", "x");
    ok(rc == 0 && cap_count("t-page", NULL) == 3 && cap_count(TRUNC, NULL) == 0,
       "9f-sexies: a 500 after a short page is the end of the data, silently");

    /* (f) a later page that answers 200 with a body that is not JSON (a WAF
     *     or error page): disclosed, and records_used still counts the
     *     earlier pages — the early return used to rewrite it to 0. */
    fx_reset();
    fx_add("offset=2", 200, "<html><body>Access denied</body></html>");
    fx_add("/po?q=", 200, full2);
    rc = run_source("T_PAGE_PARAM", "x");
    ok(rc == 0 && cap_count("t-page", NULL) == 2 && cap_count(TRUNC, &tn) == 1 &&
       tn && strstr(tn->props, "\"failed_page_unreadable\":true") &&
       strstr(tn->props, "\"records_used\":2"),
       "9f-sexies: an unreadable 200 on a later page files a notice and keeps the count");

    /* (g) a 304 on the FIRST request of a row that sent no condition is not
     *     an honest empty: the source was never actually checked. */
    fx_reset();
    fx_add("/po?q=", 304, NULL);
    rc = run_source("T_PAGE_PARAM", "x");
    ok(rc == -1 && cap_count("t-page", NULL) == 0 && g_ncalls == 2,
       "9f-sexies: an unrequested 304 on page 1 is retried, then reported as an error");
#undef TRUNC
  }

  /* 9f-bis. a row whose URL already binds its page parameter.
   *
   * The engine appended, so page 2 was requested as `…&pagina=1&pagina=2`.
   * Servers that bind the FIRST occurrence (Spring, JAX-RS) then answer with
   * page 1 again, forever: the walk emits N pages of the same records, the
   * sink stores one page, and the run exits 0. BR_PNCP_CONTRATOS lost 4,499
   * of 5,000 records that way with every gate in this repo green.
   *
   * The fixtures below are keyed on the WHOLE pagina= assignment, so a URL
   * carrying two of them matches the page-1 fixture and this test fails the
   * way the defect failed — a duplicated parameter cannot pass silently. */
  fx_reset();
  fx_add("pagina=2", 200, "{\"items\":[{\"name\":\"b2\",\"id\":\"2\"}]}");
  fx_add("pagina=3", 200, "{\"items\":[]}");
  fx_add("pagina=1", 200, "{\"items\":[{\"name\":\"b1\",\"id\":\"1\"}]}");
  rc = run_source("T_PAGE_INURL", "x");
  ok(rc == 0 && g_ncap == 2 && g_ncalls == 3,
     "9f-bis: a page param already in the url is REPLACED, not appended");
  ok(strstr(g_last_url, "pagina=3") != NULL &&
     strstr(g_last_url, "pagina=1") == NULL,
     "9f-bis: the last request carries exactly one pagina=, and it is the last page");

  /* 9g. the second hop now deepens EVERY record, not the first three */
  fx_reset();
  fx_add("/da?q=", 200,
    "{\"items\":[{\"name\":\"A\",\"num\":\"1\"},{\"name\":\"B\",\"num\":\"2\"},"
    "{\"name\":\"C\",\"num\":\"3\"},{\"name\":\"D\",\"num\":\"4\"},"
    "{\"name\":\"E\",\"num\":\"5\"}]}");
  fx_add("/d2/", 200, "{\"role\":\"member\"}");
  rc = run_source("T_DEEP_ALL", "x");
  ok(rc == 0 && g_ncap == 5 && g_ncalls == 6, "every list record gets its detail hop");
  int deep_all = 1;
  for (int i = 0; i < 5; i++)
    if (!strstr(g_cap[i].props, "\"detail.role\":\"member\"")) deep_all = 0;
  ok(deep_all, "all five records carry their detail block");

  /* 9h. a row that declares NO paging still follows a next link the server
   * published. This is the regression that mattered: moving a verified source
   * onto this engine to wire its detail hop must not cost it its later pages. */
  fx_reset();
  fx_add("/pa?q=", 200,
    "{\"items\":[{\"name\":\"a1\",\"id\":\"1\"}],"
    "\"links\":{\"next\":\"https://x.test/pa-2\"}}");
  fx_add("/pa-2", 200, "{\"items\":[{\"name\":\"a2\",\"id\":\"2\"}],\"links\":{\"next\":null}}");
  rc = run_source("T_PAGE_AUTO", "x");
  ok(rc == 0 && g_ncap == 2 && g_ncalls == 2,
     "undeclared paging follows links.next instead of dropping page 2");

  /* 9i. and advances the URL's own offset by its own declared page size while
   * pages come back exactly that full. */
  fx_reset();
  fx_add("offset=2", 200, "{\"items\":[{\"name\":\"c3\",\"id\":\"3\"}]}");
  fx_add("/pc?limit=2", 200,
    "{\"items\":[{\"name\":\"c1\",\"id\":\"1\"},{\"name\":\"c2\",\"id\":\"2\"}]}");
  rc = run_source("T_PAGE_CURSOR", "");
  ok(rc == 0 && g_ncap == 3 && g_ncalls == 2,
     "undeclared paging advances limit/offset while pages come back full");
  ok(strstr(g_last_url, "offset=2") != NULL, "cursor advanced by the declared page size");

  /* 9i2. a full page with nothing the walk can advance is not followed with a
   * guessed parameter; the shortfall is stated as a truncation-notice record. */
  fx_reset();
  fx_add("/pk?pageLen=2", 200,
    "{\"items\":[{\"name\":\"k1\",\"id\":\"1\"},{\"name\":\"k2\",\"id\":\"2\"}],"
    "\"totalResultCount\":10}");
  rc = run_source("T_PAGE_STUCK", "");
  ok(rc == 0 && g_ncalls == 1 && g_ncap == 3,
     "full page, size spelling unknown: one request, no guessed cursor");
  ok(g_ncap == 3 && strcmp(g_cap[2].rtype, "collector-truncation-notice") == 0 &&
     strstr(g_cap[2].props, "came back full") != NULL,
     "…and the full last page is disclosed in-band");

  /* 9i3. resultRecordCount/resultOffset is a PAGERS family: the walk writes
   * the offset the URL does not carry and advances it by the declared size,
   * instead of reading page 1 forever. Measured on the two VJSON rows this
   * reached — one asking for 1 record of 6,072 every three hours, the other 1
   * of 29,208 a day. */
  fx_reset();
  fx_add("resultOffset=2", 200, "{\"items\":[{\"name\":\"q3\",\"id\":\"3\"}]}");
  fx_add("/pq?resultRecordCount=2", 200,
    "{\"items\":[{\"name\":\"q1\",\"id\":\"1\"},{\"name\":\"q2\",\"id\":\"2\"}]}");
  rc = run_source("T_PAGE_ARCGIS", "");
  ok(rc == 0 && g_ncalls == 2 && g_ncap == 3,
     "resultRecordCount advances resultOffset instead of stopping at page 1");
  ok(strstr(g_last_url, "resultOffset=2") != NULL &&
     strstr(g_last_url, "resultRecordCount=2") != NULL,
     "…by the declared page size, leaving the size alone");

  /* 9i4. the WFS half, with the cursor already in the URL — the shape the BfS
   * rows carry. `startIndex=0` must advance to 2, not be left at 0 and not be
   * read as "a cursor is present so there is nothing to seed". */
  fx_reset();
  fx_add("startIndex=2", 200, "{\"items\":[{\"name\":\"w3\",\"id\":\"3\"}]}");
  fx_add("/pw?maxFeatures=2&startIndex=0", 200,
    "{\"items\":[{\"name\":\"w1\",\"id\":\"1\"},{\"name\":\"w2\",\"id\":\"2\"}]}");
  rc = run_source("T_PAGE_WFS", "");
  ok(rc == 0 && g_ncalls == 2 && g_ncap == 3,
     "maxFeatures advances startIndex from the 0 the URL declares");
  ok(strstr(g_last_url, "startIndex=2") != NULL,
     "…to exactly one page on, not back to the start");

  /* 9j. a SHORT first page is the upstream saying it is finished. Following it
   * would be inventing a page that was never offered. */
  fx_reset();
  fx_add("/ps?limit=5", 200, "{\"items\":[{\"name\":\"s1\",\"id\":\"1\"}]}");
  rc = run_source("T_PAGE_SHORT", "");
  ok(rc == 0 && g_ncap == 1 && g_ncalls == 1,
     "a short page stops the walk — no guessed second request");

  /* 9j2. `rp=3` is the page size and `page` its cursor: 3 back, page 2 is
   * asked for, and its 1 record is a short page that ends the walk. */
  fx_reset();
  fx_add("page=2", 200, "{\"items\":[{\"name\":\"r4\",\"id\":\"4\"}]}");
  fx_add("/pp?page=1&rp=3", 200,
    "{\"items\":[{\"name\":\"r1\",\"id\":\"1\"},{\"name\":\"r2\",\"id\":\"2\"},"
    "{\"name\":\"r3\",\"id\":\"3\"}]}");
  rc = run_source("T_PAGE_PROVEN", "");
  ok(rc == 0 && g_ncap == 4 && g_ncalls == 2,
     "a flexigrid rp/page walk advances while pages come back full");
  ok(strstr(g_last_url, "page=2") != NULL && strstr(g_last_url, "rp=3") != NULL,
     "the cursor advanced and the proven page size was left alone");

  /* 9j3. no page size and no declared total: no evidence of a page 2. */
  fx_reset();
  fx_add("/np?page=1", 200,
    "{\"items\":[{\"name\":\"n1\",\"id\":\"1\"},{\"name\":\"n2\",\"id\":\"2\"}]}");
  rc = run_source("T_PAGE_NOPROOF", "");
  ok(rc == 0 && g_ncap == 2 && g_ncalls == 1,
     "no page size and no total = one request, not a guessed page 2");

  /* 9j4. `?page=1` with no page size at all (ROR's shape): the upstream
   * declares 3 and hands over 2, so it has said itself that more remains. */
  fx_reset();
  fx_add("page=2", 200,
    "{\"number_of_results\":3,\"items\":[{\"name\":\"t3\",\"id\":\"3\"}]}");
  fx_add("/pt?page=1", 200,
    "{\"number_of_results\":3,\"items\":[{\"name\":\"t1\",\"id\":\"1\"},"
    "{\"name\":\"t2\",\"id\":\"2\"}]}");
  rc = run_source("T_PAGE_TOTAL", "");
  ok(rc == 0 && g_ncap == 3 && g_ncalls == 2,
     "a declared total moves a page cursor the URL gives no page size for");
  ok(strstr(g_last_url, "page=2") != NULL, "page cursor advanced to 2");

  /* 9j5. and once the declared total is reached the walk stops — the upstream
   * has handed over everything it said it had. */
  fx_reset();
  fx_add("/pt?page=1", 200,
    "{\"number_of_results\":2,\"items\":[{\"name\":\"u1\",\"id\":\"1\"},"
    "{\"name\":\"u2\",\"id\":\"2\"}]}");
  rc = run_source("T_PAGE_TOTAL", "");
  ok(rc == 0 && g_ncap == 2 && g_ncalls == 1,
     "walk stops when the declared total has been delivered");

  /* 9k. page_param SETS its parameter. Appending built page=1&page=2&page=3 and
   * left the winner to the server. */
  fx_reset();
  fx_add("page=2", 200, "{\"items\":[{\"name\":\"g2\",\"id\":\"2\"}]}");
  fx_add("page=3", 200, "{\"items\":[]}");
  fx_add("/pset?page=1", 200, "{\"items\":[{\"name\":\"g1\",\"id\":\"1\"}]}");
  rc = run_source("T_PAGE_SET", "");
  ok(rc == 0 && g_ncap == 2, "page_param walk collects both pages");
  ok(strstr(g_last_url, "page=3") != NULL && strstr(g_last_url, "page=1") == NULL,
     "page_param replaced the existing page= rather than appending a second one");

  /* 9l. when the upstream declares a total, the shortfall notice reports THAT,
   * not just the records we happened to count. */
  fx_reset();
  fx_add("/tot?q=", 200,
    "{\"total_count\":97,\"items\":[{\"name\":\"t1\",\"id\":\"1\"},"
    "{\"name\":\"t2\",\"id\":\"2\"},{\"name\":\"t3\",\"id\":\"3\"}]}");
  rc = run_source("T_TOTAL", "x");
  ok(rc == 0 && g_ncap == 3, "capped row emits 2 records + 1 notice");
  ok(strstr(g_cap[2].props, "\"records_available\":97") != NULL,
     "notice reports the upstream's declared total, not the page it saw");
  ok(strstr(g_cap[2].props, "upstream declared this total") != NULL,
     "notice states where that total came from");

  /* 10. a real shipped row: Companies House PSC (from hp_uk_deep.c) */
  fx_reset();
  setenv("COMPANIES_HOUSE_API_KEY", "chkey", 1);
  fx_add("/persons-with-significant-control", 200,
    "{\"items\":[{\"name\":\"J SMITH\",\"notified_on\":\"2019-04-01\","
    "\"natures_of_control\":[\"ownership-of-shares-75-to-100-percent\"]}]}");
  rc = run_source("UK_CH_PSC", "00445790");
  /* The row declares start_index paging, and this fixture answers every page
   * with the SAME bytes — i.e. it models a server that ignores start_index.
   * That used to run to the 10-page ceiling, re-emit the one record ten times
   * and file a truncation notice claiming pages were pending; since test 18d
   * the walk stops on the first repeated page and discloses THAT instead: one
   * record plus one page-param-ignored shape notice, two requests. */
  ok(rc == 0 && g_ncap == 2 && g_ncalls == 2,
     "UK_CH_PSC paginated, and stopped on the first repeated page");
  ok(!strcmp(g_cap[1].rtype, "collector-shape-notice") &&
     strstr(g_cap[1].key, "page-param-ignored") != NULL,
     "an ignored start_index is disclosed as a record");
  ok(strstr(g_last_url, "/company/00445790/persons-with-significant-control") != NULL,
     "UK_CH_PSC built the documented CH path");
  ok(strstr(g_cap[0].props, "natures_of_control.0") != NULL,
     "PSC control bands preserved in properties");

  /* 10c. A DoH answer is the Answer section, not the echoed Question
   *      (2026-12-06). Cloudflare's and Google's JSON DNS answers carry two
   *      arrays of one element each for a single A record — "Question" (the
   *      request echoed back) first, then "Answer" — and with no array_path
   *      the engine mined the first: the pivot sweep stored
   *      {"name":"github.com","type":1} for github.com and DISCARDED the
   *      address (rule 2), with its own shape notice naming "Answer" as the
   *      runner-up. Shipped rows from hp3_netintel2.c, the measured body. */
  static const char *const doh_rows[] = { "CLOUDFLARE_DNS_QUERY", "GOOGLE_DNS_QUERY", NULL };
  for (int k = 0; doh_rows[k]; k++) {
    fx_reset();
    fx_add("name=github.com", 200,
      "{\"Status\":0,\"TC\":false,\"RD\":true,\"RA\":true,\"AD\":false,"
      "\"CD\":false,\"Question\":[{\"name\":\"github.com\",\"type\":1}],"
      "\"Answer\":[{\"name\":\"github.com\",\"type\":1,\"TTL\":19,"
      "\"data\":\"140.82.113.3\"}]}");
    rc = run_source(doh_rows[k], "github.com");
    int got_addr = 0, shape = 0;
    for (int i = 0; i < g_ncap; i++) {
      if (strstr(g_cap[i].props, "140.82.113.3")) got_addr = 1;
      if (!strcmp(g_cap[i].rtype, "collector-shape-notice")) shape = 1;
    }
    char what[160];
    snprintf(what, sizeof what, "10c: %s stores the Answer (the address), "
             "not the echoed Question, and needs no shape guess", doh_rows[k]);
    ok(rc == 0 && got_addr && !shape, what);
  }

  /* 10d. callook.info's answer for a callsign that is not licensed is
   *      {"status":"INVALID"} at HTTP 200, and with nothing requiring a
   *      licence field the engine stored it as one radio-licence record,
   *      success=1 (pivot sweep 2026-12-04, finding C, for "Toyota"). The
   *      measured bodies, on the shipped row. */
  fx_reset();
  fx_add("callook.info/TOYOTA/json", 200, "{\n    \"status\": \"INVALID\"\n}");
  rc = run_source("CALLOOK_FCC_CALLSIGN", "Toyota");
  { int recs = 0;
    for (int i = 0; i < g_ncap; i++)
      if (strncmp(g_cap[i].rtype, "collector-", 10)) recs++;
    ok(rc == 0 && recs == 0, "10d: callook's INVALID answer is not a licence record"); }
  fx_reset();
  fx_add("callook.info/W1AW/json", 200,
    "{\"status\":\"VALID\",\"type\":\"CLUB\",\"current\":{\"callsign\":\"W1AW\","
    "\"operClass\":\"\"},\"name\":\"ARRL HQ OPERATORS CLUB\"}");
  rc = run_source("CALLOOK_FCC_CALLSIGN", "W1AW");
  { int recs = 0;
    for (int i = 0; i < g_ncap; i++)
      if (strncmp(g_cap[i].rtype, "collector-", 10)) recs++;
    ok(rc == 0 && recs == 1, "10d: …and a VALID licence still is one"); }

  /* 10e. ORSR serves windows-1250 (its own meta tag says so; no charset in
   *      the Content-Type header) and the row declared none, so a title like
   *      "SLOVENSKÁ" was stored as raw cp1250 bytes — invalid UTF-8 a strict
   *      reader of the column fails on (pivot sweep 2026-12-04, finding E).
   *      The shipped row from hp2_eu_central.c; 0xC1 is cp1250 'Á'. */
  fx_reset();
  fx_add("orsr.sk/hladaj_subjekt.asp", 200,
    "<html><head><meta http-equiv=\"Content-Type\" content=\"text/html; "
    "charset=windows-1250\"></head><body><a href=\"vypis.asp?ID=1&SID=2&P=0\">"
    "SLOVENSK\xC1 SPORITE\xA4\xD2" "A, a.s.</a></body></html>");
  rc = run_source("SK_ORSR_EXTRACT", "SLOVENSK");
  { int found = 0, valid = 1;
    for (int i = 0; i < g_ncap; i++) {
      if (!strncmp(g_cap[i].rtype, "collector-", 10)) continue;
      if (strstr(g_cap[i].title, "SLOVENSK\xC3\x81")) found = 1;   /* Á in UTF-8 */
      if (!csv_is_utf8(g_cap[i].title, strlen(g_cap[i].title))) valid = 0;
    }
    ok(rc == 0 && found && valid,
       "10e: SK_ORSR_EXTRACT transcodes windows-1250 before storing a title"); }

  /* 10f. AN ANCHOR WHOSE VISIBLE TEXT IS A URL is not labelled by it
   *      (2026-12-06). CONSOB's Liferay search renders each hit as
   *      <a title="Pagina: NAME"><span>https://…port...</span><h2>NAME</h2></a>,
   *      and IT_CONSOB_WARNINGS stored "https://www.consob.it/…port...COM_TOYOTA
   *      TSUSHO METALS LTD" as the title — read by the first pivot sweep as a
   *      link and nothing else (finding C). The anchor's own title attribute
   *      names it; an ordinary text anchor keeps its text. */
  fx_reset();
  fx_add("/h?q=", 200,
    "<html><body><a href=\"/rec/1\" title=\"Pagina: ACME METALS LTD\">"
    "<span>https://x.test/rec/1?p_p_id=very_long_portlet...</span>"
    "<h2>ACME METALS LTD</h2></a>"
    "<a href=\"/rec/2\" title=\"ignored tooltip\">Plain Record Title</a></body></html>");
  rc = run_source("T_HTML", "x");
  { int url_title = 0, named = 0, plain = 0;
    for (int i = 0; i < g_ncap; i++) {
      if (!strncmp(g_cap[i].title, "http", 4)) url_title = 1;
      if (strstr(g_cap[i].title, "ACME METALS LTD")) named = 1;
      if (!strcmp(g_cap[i].title, "Plain Record Title")) plain = 1;
    }
    ok(rc == 0 && named && !url_title,
       "10f: an anchor whose text is a URL takes its title attribute as the label");
    ok(plain, "10f: …and a text anchor keeps its own text"); }

  /* 10g. NASA_CMR_GRANULES asked the CMR for granules by free keyword, which
   *      it refuses across all collections ("The CMR does not allow querying
   *      across granules in all collections…", HTTP 400 — pivot sweep
   *      2026-12-04/06). Granules are asked by the collection's short name. */
  fx_reset();
  fx_add("granules.json?short_name=MOD11A1", 200,
    "{\"feed\":{\"entry\":[{\"id\":\"G1\",\"title\":\"MOD11A1.A2000055.h12v10\","
    "\"time_start\":\"2000-02-24T00:00:00.000Z\"}]}}");
  fx_add("granules.json?keyword=", 400,
    "{\"errors\":[\"The CMR does not allow querying across granules in all collections.\"]}");
  rc = run_source("NASA_CMR_GRANULES", "MOD11A1");
  { int recs = 0;
    for (int i = 0; i < g_ncap; i++) if (strncmp(g_cap[i].rtype, "collector-", 10)) recs++;
    ok(rc == 0 && recs == 1, "10g: NASA_CMR_GRANULES asks for a collection's granules by short name"); }

  /* 10h. TWO PARAMETERS FROM ONE ENTITY (2026-12-06). DEPSDEV_V3_PACKAGE
   *      was /systems/{ql}/packages/{q} — the whole entity as the system AND
   *      as the package; NBP_RATE_HISTORY /rates/a/{ql}/last/{qd} — the
   *      currency code and a count from the same string. {qa}/{qb} split a
   *      "system:name" entity; NBP's count is the API's own maximum. Both
   *      shipped rows (hptest links hp3b19_cyber.c and hp3b19_finance.c). */
  fx_reset();
  fx_add("/v3/systems/npm/packages/%40types%2Fnode", 200,
    "{\"packageKey\":{\"system\":\"NPM\",\"name\":\"@types/node\"},\"versions\":["
    "{\"versionKey\":{\"version\":\"20.0.0\"}},{\"versionKey\":{\"version\":\"20.1.0\"}}]}");
  rc = run_source("DEPSDEV_V3_PACKAGE", "npm:@types/node");
  { int recs = 0;
    for (int i = 0; i < g_ncap; i++) if (strncmp(g_cap[i].rtype, "collector-", 10)) recs++;
    ok(rc == 0 && recs == 2 && strstr(g_last_url, "/systems/npm/packages/%40types%2Fnode"),
       "10h: DEPSDEV_V3_PACKAGE puts the system and the name in their own places"); }
  fx_reset();
  rc = run_source("DEPSDEV_V3_PACKAGE", "react");
  ok(g_ncalls == 0, "10h: …and a bare name, with no system, is not asked");
  fx_reset();
  fx_add("/rates/a/usd/last/255", 200,
    "{\"table\":\"A\",\"currency\":\"dolar ameryka\u0144ski\",\"code\":\"USD\",\"rates\":["
    "{\"no\":\"233/A/NBP/2025\",\"effectiveDate\":\"2025-11-28\",\"mid\":3.6577}]}");
  rc = run_source("NBP_RATE_HISTORY", "USD");
  { int recs = 0;
    for (int i = 0; i < g_ncap; i++) if (strncmp(g_cap[i].rtype, "collector-", 10)) recs++;
    ok(rc == 0 && recs == 1, "10h: NBP_RATE_HISTORY asks a currency code for the API's maximum of 255"); }

  /* 10b. the page CEILING, on pages that differ: three distinct pages against
   *      page_max=3 is a walk cut short, and that is disclosed as a truncation
   *      notice — 3 records plus the notice, and no shape notice, because the
   *      page parameter was honoured. */
  fx_reset();
  fx_add("offset=2", 200, "{\"items\":[{\"name\":\"C\",\"id\":\"3\"}]}");
  fx_add("offset=1", 200, "{\"items\":[{\"name\":\"B\",\"id\":\"2\"}]}");
  fx_add("/pc?q=",   200, "{\"items\":[{\"name\":\"A\",\"id\":\"1\"}]}");
  rc = run_source("T_PAGE_CEIL", "x");
  ok(rc == 0 && g_ncap == 4 && g_ncalls == 3, "T_PAGE_CEIL read 3 distinct pages to the ceiling");
  ok(!strcmp(g_cap[3].rtype, "collector-truncation-notice"),
     "page-ceiling stop is disclosed as a record");
  ok(strstr(g_cap[3].props, "\"pages_read\":3") != NULL,
     "the truncation notice states how many pages were read");
  const source_def *psc = find_def("UK_CH_PSC");
  ok(psc && psc->update_interval_sec == 0 && psc->layer == NULL,
     "shipped rows are on-demand pivots and never map layers");

  /* 11. a record is dropped only when it carries NO content — not merely when
   *     its fields are named unconventionally. */

  /* 11a. headerless CSV with nothing declared: col0..colN match no fallback */
  fx_reset();
  fx_add("/bare.csv", 200, "1.2.3.4,ssh,2026-08-01\n5.6.7.8,telnet,2026-08-02\n");
  rc = run_source("T_CSV_BARE", "");
  ok(rc == 0 && g_ncap == 2, "headerless CSV with no declared keys still emits");
  ok(strstr(g_cap[0].key, "1.2.3.4") != NULL,
     "headerless CSV record is keyed on its first column");
  ok(strstr(g_cap[0].props, "\"col1\":\"ssh\"") != NULL,
     "every column is preserved, not just the keying one");

  /* 11b. a conventional key holding a number */
  fx_reset();
  fx_add("/n?q=", 200, "{\"items\":[{\"cik\":320193,\"form\":\"10-K\"}]}");
  rc = run_source("T_NUM_ID", "x");
  ok(rc == 0 && g_ncap == 1, "a numeric identifier is an identifier");
  ok(strstr(g_cap[0].key, "320193") != NULL,
     "the numeric id is keyed as its decimal text, not dropped");

  /* 11c. the noise floor still holds */
  fx_reset();
  fx_add("/e?q=", 200, "{\"items\":[{\"a\":\"\",\"b\":null,\"c\":{},\"d\":[]}]}");
  rc = run_source("T_EMPTY_REC", "x");
  ok(rc == 0 && g_ncap == 0, "a record with no content at all is still dropped");

  /* 11d. ...and an empty slot is not reported as a shortfall. A trailing
   *      newline made every such CSV say "emitted 197 of 198" forever; 87 rows
   *      of batch 19 carried that phantom -1. Two real records plus one empty
   *      slot must emit 2 and disclose nothing — a truncation notice here would
   *      be a false alarm, and false alarms are why real ones get ignored. */
  fx_reset();
  fx_add("/e?q=", 200,
    "{\"items\":[{\"name\":\"A\"},{\"a\":\"\",\"b\":null},{\"name\":\"B\"}]}");
  rc = run_source("T_EMPTY_REC", "x");
  ok(rc == 0 && g_ncap == 2, "the empty slot is skipped, both real records emit");
  int notice = 0;
  for (int i = 0; i < g_ncap; i++)
    if (!strcmp(g_cap[i].rtype, "collector-truncation-notice")) notice = 1;
  ok(!notice, "an empty slot raises no truncation notice");

  /* 12. the uid collision guard.
   *
   *     remote_key is the sink's upsert key, so two records that produce the
   *     same string store as ONE row while the run line still reports both.
   *     `name` is a title fallback but not an id fallback, so these records are
   *     keyed on their title — and three sharing a title collapsed onto one.
   *     Measured across a 1,197-source sweep: 46 rows losing 114,795 records a
   *     pass, invisible to `records=N` because emit() really was called. */
  fx_reset();
  fx_add("/e?q=", 200,
    "{\"items\":[{\"name\":\"Widget\",\"lot\":\"1\"},"
    "{\"name\":\"Widget\",\"lot\":\"2\"},{\"name\":\"Other\"}]}");
  rc = run_source("T_EMPTY_REC", "x");
  ok(rc == 0 && g_ncap == 3, "three title-keyed records all emit");
  ok(strcmp(g_cap[0].key, g_cap[1].key) != 0,
     "records sharing a title get distinct remote_keys");
  ok(strstr(g_cap[2].key, "Other") != NULL &&
     strstr(g_cap[2].key, "|") != NULL &&
     !strchr(strstr(g_cap[2].key, "Other"), '|'),
     "a record whose title was already unique keeps its old key unchanged");

  /* 12b. a shared ID is covered too, because the id is usually OURS: `id_keys`
   *      is a manifest declaration and a wrong one is an ordinary mistake.
   *      ECDC_RESPIRATORY declared id_keys=country_code on a weekly time
   *      series, so 12,648 observations keyed onto 438 rows. Records sharing an
   *      id but DIFFERING must both survive. */
  fx_reset();
  fx_add("/e?q=", 200,
    "{\"items\":[{\"id\":\"X\",\"v\":\"1\"},{\"id\":\"X\",\"v\":\"2\"}]}");
  rc = run_source("T_EMPTY_REC", "x");
  ok(rc == 0 && g_ncap == 2, "both id-carrying records emit");
  ok(strcmp(g_cap[0].key, g_cap[1].key) != 0,
     "same id + different content = two records behind a bad id declaration");

  /* 12d. THE SHAPE THE FIRST VERSION OF THE GUARD COULD NOT SEE.
   *
   *      A row declaring neither `id_keys` nor `title_keys`, whose fields match
   *      neither fallback list either, is keyed by hp_emit_record() on its
   *      FIRST NON-EMPTY SCALAR. The collision map originally computed only
   *      `rkey ? rkey : title` and skipped the record when both were NULL — so
   *      this one shape was unguarded, and every record whose first scalar was
   *      a dimension constant collapsed onto one uid.
   *
   *      Measured over the full registry: 1,818 hp rows are in this shape.
   *      WHO_XMART_NCD_MORTALITY emitted 10,001 and stored 2. `indicator` is in
   *      neither TITLE_FALLBACK nor ID_FALLBACK, so it reproduces exactly. */
  fx_reset();
  fx_add("/e?q=", 200,
    "{\"items\":[{\"indicator\":\"NCD\",\"country\":\"FR\",\"v\":1},"
    "{\"indicator\":\"NCD\",\"country\":\"DE\",\"v\":2},"
    "{\"indicator\":\"NCD\",\"country\":\"IT\",\"v\":3}]}");
  rc = run_source("T_EMPTY_REC", "x");
  ok(rc == 0 && g_ncap == 3, "first-scalar-keyed records all emit");
  ok(strcmp(g_cap[0].key, g_cap[1].key) != 0 &&
     strcmp(g_cap[1].key, g_cap[2].key) != 0 &&
     strcmp(g_cap[0].key, g_cap[2].key) != 0,
     "a row declaring NEITHER key is still guarded — the map mirrors the emitter");

  /* 12c. ...but the disambiguator is a CONTENT hash, so genuinely identical
   *      records still collapse. That is real deduplication, and it is what
   *      stops 12b from fabricating a distinction the data does not contain. */
  fx_reset();
  fx_add("/e?q=", 200,
    "{\"items\":[{\"id\":\"X\",\"v\":\"1\"},{\"id\":\"X\",\"v\":\"1\"}]}");
  rc = run_source("T_EMPTY_REC", "x");
  ok(rc == 0 && g_ncap == 2, "both byte-identical records are emitted");
  ok(!strcmp(g_cap[0].key, g_cap[1].key),
     "byte-identical records still key onto one row — real dedupe survives");

  /* 13. an HTTP 200 whose BODY is an error report is not a finding.
   *
   *     Observed live in batch 20: ArcGIS answers an over-quota query with
   *     status 200 and {"error":{"code":429,"message":"..."}}. `results` did
   *     not resolve, hp_find_array() found no array of objects, and the
   *     root-record fallback flattened the envelope — `code` matched
   *     ID_FALLBACK through the last-segment rule, so a number lifted out of
   *     an error message was stored and served as a finding titled
   *     `airway-record 429`. tools/probe_hp_batch.py rejects that shape; the
   *     engine did not. Nothing may be stored, and the run must report what
   *     the equivalent HTTP status would have reported. */
  fx_reset();
  fx_add("/ed?q=", 200, "{\"error\":{\"code\":429,\"message\":\"quota exceeded\"}}");
  rc = run_source("T_ERRDOC", "x");
  ok(g_ncap == 1 && cap_count("collector-fetch-failure", NULL) == 1,
     "an HTTP-200 error document stores no finding — only the one fetch-failure notice quoting it");
  ok(rc == 0, "a 4xx/429-class error code is an honest empty, like an HTTP 404");

  fx_reset();
  fx_add("/ed?q=", 200, "{\"error\":{\"code\":500,\"message\":\"boom\"}}");
  rc = run_source("T_ERRDOC", "x");
  ok(rc == -1 && g_ncap == 1 && cap_count("collector-fetch-failure", NULL) == 1,
     "a 5xx-class error document errors like an HTTP 500, and files the notice");

  /* No code at all: unclassifiable, so it is reported as an error rather than
   * as a successful empty run — "found nothing" and "was never checked" must
   * not look the same. */
  fx_reset();
  fx_add("/ed?q=", 200, "{\"error\":\"rate limited\"}");
  rc = run_source("T_ERRDOC", "x");
  ok(rc == -1 && g_ncap == 1 && cap_count("collector-fetch-failure", NULL) == 1,
     "an error document with no code is an errored run, not an empty one, and is disclosed");

  /* The same envelope reaching a row that declares NO array_path — the
   * root-record fallback is exactly the path that fabricated the record.
   *
   * These are the REAL bytes: services.arcgis.com answered a bad query with
   * exactly this, under HTTP 200, on 2026-08-24. `details` is why the
   * densest-array heuristic did not save us either — it is an array of
   * STRINGS, so hp_find_array() (which requires objects) skips it and the
   * root-record path takes over. */
  fx_reset();
  fx_add("/auto?q=", 200,
    "{\"error\":{\"code\":400,\"message\":\"Cannot perform query. Invalid query "
    "parameters.\",\"details\":[\"'Invalid field: BOGUS_FIELD' parameter is invalid\"]}}");
  rc = run_source("T_AUTO", "x");
  ok(g_ncap == 1 && cap_count("collector-fetch-failure", NULL) == 1 && cap_count("t-auto", NULL) == 0,
     "the root-record fallback no longer files an error envelope as a finding (only the notice)");

  /* A declared array_path that does not resolve: the response is not the shape
   * the row expects, and guessing at it is what produced the garbage record. */
  fx_reset();
  fx_add("/ed?q=", 200, "{\"payload\":{\"name\":\"Widget\",\"id\":\"1\"}}");
  rc = run_source("T_ERRDOC", "x");
  /* No record — and since test 18a, the refusal to guess is itself disclosed
   * as one `collector-shape-notice` (array-path-missing), which is not a
   * record of the row's type. */
  ok(rc == 0 && g_ncap == 1 && !strcmp(g_cap[0].rtype, "collector-shape-notice"),
     "a declared array_path that does not resolve emits nothing rather than guessing");

  /* ...but a row that declares NO array_path never told us where its records
   * live, so the single-object response is still the record. This is the case
   * the narrowing must not break. */
  fx_reset();
  fx_add("/auto?q=", 200, "{\"name\":\"Solo Record\",\"id\":\"s1\"}");
  rc = run_source("T_AUTO", "x");
  ok(rc == 0 && g_ncap == 1 && !strcmp(g_cap[0].title, "Solo Record"),
     "root IS the record still works for a row with no array_path");

  /* ...and an `error` member sitting ALONGSIDE real records must not delete
   * them. Plenty of APIs ship a permanently-present error slot; the check only
   * runs once the response has been found to carry no records at all. */
  fx_reset();
  fx_add("/ed?q=", 200,
    "{\"error\":{\"code\":0,\"message\":\"\"},\"results\":[{\"name\":\"A\",\"id\":\"1\"}]}");
  rc = run_source("T_ERRDOC", "x");
  ok(rc == 0 && g_ncap == 1 && !strcmp(g_cap[0].title, "A"),
     "an error member alongside real records does not suppress them");

  /* 14. XML ATTRIBUTES are records too.
   *
   *     hp_xml_flatten walked child ELEMENTS only, so every attribute was
   *     dropped. In SDMX structural metadata the identity is the attribute —
   *     <Codelist id="CL_FREQ" agencyID="ILO"> — which made the whole
   *     ILO/OECD/ABS/Istat/ECB/Eurostat/IMF family unusable and cost two live
   *     WITS endpoints their place in batch 20. Attributes now flatten into
   *     the same dotted keyspace under an `@` last segment, which cannot
   *     collide with a child element of the same name. */
  fx_reset();
  fx_add("/xat?q=", 200,
    "<?xml version=\"1.0\"?><Structures><Codelists>"
    "<Codelist id=\"CL_FREQ\" agencyID=\"ILO\" version=\"1.0\">"
    "<Name xml:lang=\"en\">Frequency</Name><Ref id=\"R1\" agencyID=\"X\"/></Codelist>"
    "<Codelist id=\"CL_AREA\" agencyID=\"ILO\" version=\"1.0\">"
    "<Name xml:lang=\"en\">Reference area</Name></Codelist>"
    "</Codelists></Structures>");
  rc = run_source("T_XML_ATTR", "x");
  ok(rc == 0 && g_ncap == 2, "XML attribute records emit (the `<Codelists>` wrapper is not one)");
  ok(g_ncap >= 1 && strstr(g_cap[0].key, "CL_FREQ") != NULL,
     "id_keys=id resolves to the @id ATTRIBUTE, so the record is keyed on its identity");
  ok(g_ncap >= 1 && !strcmp(g_cap[0].title, "Frequency"),
     "an element-valued title still wins over the attributes beside it");
  ok(g_ncap >= 1 && strstr(g_cap[0].props, "\"@agencyID\":\"ILO\"") != NULL,
     "record-element attributes flatten as @name");
  ok(g_ncap >= 1 && strstr(g_cap[0].props, "\"Name.@xml:lang\":\"en\"") != NULL,
     "child-element attributes flatten as <path>.@name");
  ok(g_ncap >= 1 && strstr(g_cap[0].props, "\"Ref.@id\":\"R1\"") != NULL,
     "a self-closing child is attribute payload, not an empty element");
  ok(g_ncap >= 2 && strstr(g_cap[1].key, "CL_AREA") != NULL,
     "the second record keys on its own @id, not the first one's");

  /* An attribute must never shadow a child element of the same name: `@id` and
   * `id` are different keys, and an exact-key request resolves to the one it
   * named. */
  fx_reset();
  fx_add("/xat?q=", 200,
    "<Codelists><Codelist id=\"ATTR\"><id>ELEM</id><Name>N1</Name></Codelist>"
    "<Codelist id=\"ATTR2\"><id>ELEM2</id><Name>N2</Name></Codelist></Codelists>");
  rc = run_source("T_XML_ATTR", "x");
  ok(rc == 0 && g_ncap == 2, "attribute + same-named element both survive");
  ok(g_ncap >= 1 && strstr(g_cap[0].props, "\"@id\":\"ATTR\"") != NULL &&
                    strstr(g_cap[0].props, "\"id\":\"ELEM\"") != NULL,
     "@id and id are distinct keys — neither overwrites the other");
  ok(g_ncap >= 1 && strstr(g_cap[0].key, "ELEM") != NULL,
     "id_keys=id prefers the exact key `id` over the @id attribute");

  /* 14b. the same fix against the REAL bytes. This is a trimmed copy of what
   *      https://data-api.ecb.europa.eu/service/codelist/ECB/CL_FREQ returned
   *      on 2026-08-24 — namespace-prefixed element names, a `urn` attribute
   *      and an `xml:lang` on the name. Before attributes were flattened,
   *      every one of these records carried a label and no identity, which is
   *      what made the SDMX structural family unusable. */
  fx_reset();
  fx_add("/sdmx?q=", 200,
    "<?xml version='1.0' encoding='UTF-8'?><mes:Structure "
    "xmlns:mes=\"http://www.sdmx.org/resources/sdmxml/schemas/v2_1/message\" "
    "xmlns:str=\"http://www.sdmx.org/resources/sdmxml/schemas/v2_1/structure\" "
    "xmlns:com=\"http://www.sdmx.org/resources/sdmxml/schemas/v2_1/common\">"
    "<mes:Structures><str:Codelists>"
    "<str:Codelist urn=\"urn:sdmx:org.sdmx.infomodel.codelist.Codelist=ECB:CL_FREQ(1.0)\" "
    "isExternalReference=\"false\" agencyID=\"ECB\" id=\"CL_FREQ\" isFinal=\"false\" version=\"1.0\">"
    "<com:Name xml:lang=\"en\">Frequency code list</com:Name>"
    "<str:Code urn=\"urn:sdmx:org.sdmx.infomodel.codelist.Code=ECB:CL_FREQ(1.0).A\" id=\"A\">"
    "<com:Name xml:lang=\"en\">Annual</com:Name></str:Code>"
    "<str:Code urn=\"urn:sdmx:org.sdmx.infomodel.codelist.Code=ECB:CL_FREQ(1.0).D\" id=\"D\">"
    "<com:Name xml:lang=\"en\">Daily</com:Name></str:Code>"
    "</str:Codelist></str:Codelists></mes:Structures></mes:Structure>");
  rc = run_source("T_SDMX", "x");
  ok(rc == 0 && g_ncap == 2, "a real SDMX codelist yields one record per <str:Code>");
  ok(g_ncap >= 2 && strstr(g_cap[0].key, "|A") != NULL &&
                    strstr(g_cap[1].key, "|D") != NULL,
     "each SDMX code is keyed on its own id= attribute");
  ok(g_ncap >= 1 && !strcmp(g_cap[0].title, "Annual"),
     "the SDMX label still comes from <com:Name>");
  ok(g_ncap >= 1 && strstr(g_cap[0].props, "urn:sdmx:org.sdmx.infomodel.codelist.Code") != NULL,
     "the urn attribute is kept, not discarded");

  /* 16. array_path THROUGH an array.
   *
   *     hp_path() walks with cJSON_GetObjectItem, which returns NULL on an
   *     array, so `timeSeries.areas` on a top-level array of blocks resolved
   *     to nothing and the row emitted nothing. The only expressible
   *     alternative was a positional index, which reaches one block and
   *     silently discards the rest — the discard house rule 2 forbids. This
   *     is the JMA district forecast, and it cost 56 verified offices.
   *
   *     The descending walk must take EVERY node at the path: 2 blocks x
   *     2 timeSeries x 2 areas = 8 records, not 2 and not 4. */
  fx_reset();
  fx_add("/thru?q=", 200,
    "[{\"reportDatetime\":\"T1\",\"timeSeries\":["
       "{\"areas\":[{\"area\":{\"name\":\"A1\",\"code\":\"1\"},\"v\":\"a\"},"
                   "{\"area\":{\"name\":\"A2\",\"code\":\"2\"},\"v\":\"b\"}]},"
       "{\"areas\":[{\"area\":{\"name\":\"A3\",\"code\":\"3\"},\"v\":\"c\"},"
                   "{\"area\":{\"name\":\"A4\",\"code\":\"4\"},\"v\":\"d\"}]}]},"
     "{\"reportDatetime\":\"T2\",\"timeSeries\":["
       "{\"areas\":[{\"area\":{\"name\":\"B1\",\"code\":\"5\"},\"v\":\"e\"},"
                   "{\"area\":{\"name\":\"B2\",\"code\":\"6\"},\"v\":\"f\"}]},"
       "{\"areas\":[{\"area\":{\"name\":\"B3\",\"code\":\"7\"},\"v\":\"g\"},"
                   "{\"area\":{\"name\":\"B4\",\"code\":\"8\"},\"v\":\"h\"}]}]}]");
  rc = run_source("T_THRUARR", "x");
  ok(rc == 0 && g_ncap == 8,
     "array_path descends through arrays and takes every node, not the first block");
  ok(g_ncap == 8 && !strcmp(g_cap[0].title, "A1") && !strcmp(g_cap[7].title, "B4"),
     "the first and last record of the LAST block both survive the descent");

  /* ...and the narrowing this must not break: a declared array_path that
   * genuinely is not in the document still emits nothing rather than letting
   * the descending walk mine something else. */
  fx_reset();
  fx_add("/thru?q=", 200, "[{\"reportDatetime\":\"T1\",\"other\":[{\"x\":1}]}]");
  rc = run_source("T_THRUARR", "x");
  ok(rc == 0 && g_ncap == 1 && !strcmp(g_cap[0].rtype, "collector-shape-notice"),
     "a genuinely absent array_path still emits nothing after the descending walk");

  /* 17. Shift_JIS on a .jp host.
   *
   *     lib/feedlib.c transcodes these; hpengine never did, so every hp row on
   *     a legacy .jp host stored mojibake. The 2ch-family boards are all
   *     Shift_JIS and could not be registered because of it.
   *
   *     "\x93\xfa\x96\x7b" is Shift_JIS for 日本. Under the bug the title is
   *     those raw bytes; fixed, it is the UTF-8 encoding e6 97 a5 e6 9c ac. */
  fx_reset();
  fx_add("/s?q=", 200,
    "{\"items\":[{\"name\":\"\x93\xfa\x96\x7b\",\"id\":\"1\"}]}");
  rc = run_source("T_SJIS", "x");
  ok(rc == 0 && g_ncap == 1 && !strcmp(g_cap[0].title, "\xe6\x97\xa5\xe6\x9c\xac"),
     "a Shift_JIS body from a .jp host is transcoded to UTF-8 before the parse");

  /* ...and the gate that makes it safe: Latin-1 is also invalid UTF-8, and
   *    "\xfc\x72" in "Zürich" is valid Shift_JIS, so a blanket transcode turns
   *    European feeds into kanji. Same bytes, non-jp host, left alone. */
  fx_reset();
  fx_add("/s?q=", 200, "{\"items\":[{\"name\":\"Z\xfcrich\",\"id\":\"1\"}]}");
  rc = run_source("T_NOTJP", "x");
  ok(rc == 0 && g_ncap == 1 && strstr(g_cap[0].title, "\xfc") != NULL,
     "the same bytes from a non-jp host are NOT transcoded");

  /* ...and the NEC extension rows. glibc's "SHIFT_JIS" is strict JIS X 0208
   *    and rejects 0x81A1 (■), which fails the transcode CLOSED and stores the
   *    whole document as mojibake — one decorative character in one thread
   *    title was enough to lose an entire board. "\x81\xa1" is ■ in CP932;
   *    correct output is UTF-8 e2 96 a0. This is the difference between the
   *    two 2ch-family boards behaving identically and only one of them
   *    working. */
  fx_reset();
  fx_add("/s?q=", 200,
    "{\"items\":[{\"name\":\"\x81\xa1\x93\xfa\x96\x7b\",\"id\":\"1\"}]}");
  rc = run_source("T_SJIS", "x");
  ok(rc == 0 && g_ncap == 1 && !strcmp(g_cap[0].title, "\xe2\x96\xa0\xe6\x97\xa5\xe6\x9c\xac"),
     "an NEC-extension character decodes instead of failing the whole body closed");

  /* ...and a .jp host serving perfectly good UTF-8 is untouched, which is the
   *    overwhelmingly common case and the one a regression would be silent in. */
  fx_reset();
  fx_add("/s?q=", 200, "{\"items\":[{\"name\":\"\xe6\x97\xa5\xe6\x9c\xac\",\"id\":\"1\"}]}");
  rc = run_source("T_SJIS", "x");
  ok(rc == 0 && g_ncap == 1 && !strcmp(g_cap[0].title, "\xe6\x97\xa5\xe6\x9c\xac"),
     "a .jp host already serving UTF-8 passes through unchanged");

  /* 18. Schema drift is reported as DATA — one `collector-shape-notice` per
   *     run per condition, in addition to the records, never instead of them,
   *     and never when the condition did not occur. */
  const cap *nt = NULL;

  /* 18a. a declared array_path that resolves to a non-array. */
  fx_reset();
  fx_add("/shape?q=", 200,
    "{\"results\":\"moved\",\"data\":[{\"legalName\":\"Acme\",\"orgno\":\"1\"}]}");
  rc = run_source("T_SHAPE_DECL", "x");
  ok(rc == 0 && cap_count("t-shape", NULL) == 0,
     "18a: a declared array_path that resolves to a string still emits no record");
  ok(cap_count(NOTICE, &nt) == 1 && nt && strstr(nt->key, "shape:array-path-missing:") != NULL,
     "18a: exactly one array-path-missing notice, keyed on condition + day");
  ok(nt && strstr(nt->title, "\"results\" resolved to a string on 1 of 1 page(s)") != NULL,
     "18a: the notice states what the path resolved to and on how many pages");
  ok(nt && strstr(nt->props, "\"declared_array_path\":\"results\"") != NULL &&
           strstr(nt->props, "\"records_emitted\":0") != NULL,
     "18a: the numbers are in the properties too");

  /* 18a-ter. a composite title over 63 bytes is stored as text, not as the
   * 16-digit FNV hash an over-long KEY becomes. 12 CJK characters each side
   * = 72 bytes + the separator. */
  fx_reset();
  fx_add("/lt?q=", 200, "{\"rows\":[{\"id\":\"1\",\"a\":\"\xe4\xb8\xad\xe4\xbf\xa1\xe8\xaf\x81\xe5\x88\xb8\xe8\x82\xa1\xe4\xbb\xbd\xe6\x9c\x89\xe9\x99\x90\xe5\x85\xac\xe5\x8f\xb8\xe4\xb8\x8a\xe6\xb5\xb7\",\"b\":\"\xe5\x88\x86\xe5\x85\xac\xe5\x8f\xb8\xe8\xb4\xb5\xe5\xb7\x9e\xe8\x8c\x85\xe5\x8f\xb0\xe9\x85\x92\xe4\xb8\x9a\xe9\x9b\x86\xe5\x9b\xa2\"}]}");
  rc = run_source("T_LONG_TITLE", "x");
  ok(rc == 0 && g_ncap >= 1 && strlen(g_cap[0].title) > 63 && strchr(g_cap[0].title, '|') != NULL,
     "18a-ter: a 73-byte composite title is stored whole, not hashed");

  /* 18a-bis. a LATER page whose path is null is the end of data, not drift:
   * Eastmoney answers past the last page with {"result":null,"code":9201}. */
  fx_reset();
  fx_add("offset=2", 200, "{\"items\":null,\"code\":9201}");
  fx_add("/po?q=", 200,
    "{\"items\":[{\"name\":\"e1\",\"id\":\"1\"},{\"name\":\"e2\",\"id\":\"2\"}]}");
  rc = run_source("T_PAGE_PARAM", "x");
  ok(rc == 0 && cap_count("t-page", NULL) == 2 && cap_count(NOTICE, NULL) == 0,
     "18a-bis: a null path on a later page ends the walk without a shape notice");
  /* ...but null on the FIRST page is still drift. */
  fx_reset();
  fx_add("/po?q=", 200, "{\"items\":null,\"code\":9201}");
  rc = run_source("T_PAGE_PARAM", "x");
  ok(cap_count(NOTICE, &nt) == 1 && nt && strstr(nt->key, "shape:array-path-missing:") != NULL,
     "18a-bis: a null path on page 1 is still an array-path-missing notice");

  /* ...and the control: the declared shape, intact, produces records and NO notice. */
  fx_reset();
  fx_add("/shape?q=", 200,
    "{\"results\":[{\"legalName\":\"Acme\",\"orgno\":\"1\"},{\"legalName\":\"Bee\",\"orgno\":\"2\"}]}");
  rc = run_source("T_SHAPE_DECL", "x");
  ok(rc == 0 && cap_count("t-shape", NULL) == 2 && cap_count(NOTICE, NULL) == 0,
     "18: a response matching every declaration emits records and no notice");

  /* ...and JO_SHAPE_NOTICES=0 silences the notice without touching the records. */
  fx_reset();
  fx_add("/shape?q=", 200, "{\"results\":\"moved\"}");
  setenv("JO_SHAPE_NOTICES", "0", 1);
  rc = run_source("T_SHAPE_DECL", "x");
  unsetenv("JO_SHAPE_NOTICES");
  ok(rc == 0 && g_ncap == 0, "18: JO_SHAPE_NOTICES=0 silences the notice");

  /* 18b. no array_path, and the document offers more than one array of
   *      objects: the densest-array guess is disclosed with its runner-up. */
  fx_reset();
  fx_add("/shauto?q=", 200,
    "{\"main\":[{\"name\":\"A\",\"id\":\"1\"},{\"name\":\"B\",\"id\":\"2\"}],"
    "\"related\":[{\"name\":\"R\",\"id\":\"9\"}]}");
  rc = run_source("T_SHAPE_AUTO", "x");
  ok(rc == 0 && cap_count("t-shauto", NULL) == 2,
     "18b: the densest array is still mined — the records are not withheld");
  ok(cap_count(NOTICE, &nt) == 1 && nt && strstr(nt->key, "shape:densest-array-fallback:") != NULL,
     "18b: one densest-array-fallback notice");
  ok(nt && strstr(nt->props, "\"mined_array_path\":\"main\"") != NULL &&
           strstr(nt->props, "\"candidate_arrays\":2") != NULL &&
           strstr(nt->props, "\"runner_up_path\":\"related\"") != NULL &&
           strstr(nt->props, "\"runner_up_size\":1") != NULL,
     "18b: the notice names the array mined, the candidate count and the runner-up");
  /* ...one candidate is not a guess: no notice. */
  fx_reset();
  fx_add("/shauto?q=", 200, "{\"meta\":{\"n\":1},\"main\":[{\"name\":\"A\",\"id\":\"1\"}]}");
  rc = run_source("T_SHAPE_AUTO", "x");
  ok(rc == 0 && cap_count("t-shauto", NULL) == 1 && cap_count(NOTICE, NULL) == 0,
     "18b: a document with a single array of objects produces no notice");

  /* 18c. title_keys / id_keys declared, and NO record on the page carries
   *      them: the records are still emitted (fallback list), and each dead
   *      declaration gets one notice stating 0 of N. */
  fx_reset();
  fx_add("/shape?q=", 200,
    "{\"results\":[{\"name\":\"Acme\",\"id\":\"1\"},{\"name\":\"Bee\",\"id\":\"2\"},"
    "{\"name\":\"Cee\",\"id\":\"3\"}]}");
  rc = run_source("T_SHAPE_DECL", "x");
  ok(rc == 0 && cap_count("t-shape", NULL) == 3 && !strcmp(g_cap[0].title, "Acme"),
     "18c: records whose declared keys are gone are still emitted under the fallback list");
  ok(cap_count(NOTICE, NULL) == 2, "18c: one notice per dead declaration (title_keys, id_keys)");
  int seen_t = 0, seen_i = 0;
  for (int i = 0; i < g_ncap; i++) {
    if (strcmp(g_cap[i].rtype, NOTICE)) continue;
    if (strstr(g_cap[i].key, "shape:title-keys-unmatched:") &&
        strstr(g_cap[i].title, "title_keys \"legalName\" matched 0 of 3 record(s) on 1 of 1 page(s)"))
      seen_t = 1;
    if (strstr(g_cap[i].key, "shape:id-keys-unmatched:") &&
        strstr(g_cap[i].title, "id_keys \"orgno\" matched 0 of 3 record(s)"))
      seen_i = 1;
  }
  ok(seen_t && seen_i, "18c: both notices state the declared keys and 0 of N");
  /* ...a page where ONE record carries the key is a partial match, not drift. */
  fx_reset();
  fx_add("/shape?q=", 200,
    "{\"results\":[{\"legalName\":\"Acme\",\"orgno\":\"1\"},{\"name\":\"Bee\",\"id\":\"2\"}]}");
  rc = run_source("T_SHAPE_DECL", "x");
  ok(rc == 0 && cap_count("t-shape", NULL) == 2 && cap_count(NOTICE, NULL) == 0,
     "18c: declared keys matching at least one record on the page produce no notice");

  /* 18d. the page parameter is ignored: page 2 comes back byte-identical to
   *      page 1. The walk stops there (every further page is the same bytes)
   *      and says how many pages it did not request. T_PAGE_PARAM has
   *      page_size=2, so page 1's two full records used to trigger a walk to
   *      the ceiling, re-emitting the same two records that many times.
   *
   *      The ceiling is read from jo_page_max() rather than written here. It
   *      was 10 — a private constant in hpengine.c with no environment knob,
   *      where the rest of the tree used 20 — and this assertion pinned that
   *      10, so unifying the three ceilings failed a test that was checking a
   *      number rather than the disclosure. Derived, it holds either way. */
  fx_reset();
  fx_add("/po?q=", 200, "{\"items\":[{\"name\":\"P1\",\"id\":\"1\"},{\"name\":\"P2\",\"id\":\"2\"}]}");
  rc = run_source("T_PAGE_PARAM", "x");
  ok(rc == 0 && g_ncalls == 2,
     "18d: the walk stops on the first repeated page instead of running to the ceiling");
  ok(cap_count("t-page", NULL) == 2,
     "18d: the repeated page's records are not re-emitted");
  ok(cap_count(NOTICE, &nt) == 1 && nt && strstr(nt->key, "shape:page-param-ignored:") != NULL,
     "18d: one page-param-ignored notice");
  { char want_skip[48], want_ceil[48];
    snprintf(want_skip, sizeof want_skip, "\"pages_skipped\":%d",
             jo_page_max(NULL) - 2);
    snprintf(want_ceil, sizeof want_ceil, "\"page_ceiling\":%d",
             jo_page_max(NULL));
    ok(nt && strstr(nt->title, "page 2 was byte-identical to page 1") != NULL &&
             strstr(nt->props, want_skip) != NULL &&
             strstr(nt->props, want_ceil) != NULL &&
             strstr(nt->props, "\"page_param\":\"offset\"") != NULL,
       "18d: the notice states the repeated page, the pages skipped and the ceiling"); }
  /* ...and a walk whose pages differ is untouched: no notice. */
  fx_reset();
  fx_add("offset=4", 404, NULL);      /* the upstream's end of the collection */
  fx_add("offset=2", 200, "{\"items\":[{\"name\":\"P3\",\"id\":\"3\"}]}");
  fx_add("/po?q=", 200, "{\"items\":[{\"name\":\"P1\",\"id\":\"1\"},{\"name\":\"P2\",\"id\":\"2\"}]}");
  rc = run_source("T_PAGE_PARAM", "x");
  ok(rc == 0 && cap_count("t-page", NULL) == 3 && cap_count(NOTICE, NULL) == 0,
     "18d: a walk whose pages differ emits every page and no notice");

  /* 19. OAI-PMH pages by an opaque resumptionToken, which is NOT a URL.
   *
   *     next_path alone assumes the upstream hands back an absolute URL, and a
   *     bare token used as one simply fails — so every OAI-PMH row read its
   *     first page and stopped. That is 100 records of a repository holding
   *     69,738, silently, which is exactly what house rule 2 forbids.
   *     next_tmpl builds the continuation request from the token.
   *
   *     Compounding it, the XML path never resolved next_path at all (only
   *     hp_run_json did), so an XML row that declared one paged not at all
   *     regardless of what the upstream returned. */
  fx_reset();
  fx_add("resumptionToken=tok1", 200,
    "<?xml version=\"1.0\"?><OAI-PMH><ListRecords>"
    "<record><identifier>b1</identifier><dc:title>B1</dc:title></record>"
    "<record><identifier>b2</identifier><dc:title>B2</dc:title></record>"
    "<resumptionToken/></ListRecords></OAI-PMH>");
  fx_add("verb=ListRecords", 200,
    "<?xml version=\"1.0\"?><OAI-PMH><ListRecords>"
    "<record><identifier>a1</identifier><dc:title>A1</dc:title></record>"
    "<record><identifier>a2</identifier><dc:title>A2</dc:title></record>"
    "<resumptionToken>tok1</resumptionToken></ListRecords></OAI-PMH>");
  rc = run_source("T_OAI", "x");
  ok(rc == 0 && g_ncap == 4,
     "an OAI resumptionToken is followed, so page 2 is read instead of discarded");
  ok(g_ncap == 4 && !strcmp(g_cap[3].title, "B2"),
     "the second page's records are the ones the cursor pointed at");
  ok(strstr(g_last_url, "resumptionToken=tok1") != NULL,
     "the continuation URL is built from next_tmpl, not from the bare token");
  /* ...and an EMPTY <resumptionToken/> is the protocol saying "last page".
   *    Treating it as a cursor would refetch page 1 up to the page ceiling. */
  ok(g_ncalls == 2, "an empty resumptionToken ends the walk instead of looping");

  /* 20. Text tables that are not CSV. */
  fx_reset();
  fx_add("/as.txt", 200,
    "                      AS number list (2026/08/29)\n"
    "                *: not assigned\n"
    "                   second title line\n"
    "-------------------------------------------\n"
    "ASN          ASname        contact\n"
    "-------------------------------------------\n"
    "2497      IIJ          JP00006327\n"
    "2498*\n"
    "2500      WIDE-BB      JM002JP\n");
  rc = run_source("T_CSV_WS", NULL);
  ok(rc == 0 && cap_count("t-ws", NULL) == 3,
     "20a: csv_delim=ws + csv_skip_lines: three data rows, no title/ruler/header junk");
  ok(g_ncap >= 1 && strstr(g_cap[0].props, "\"ASname\":\"IIJ\"") != NULL &&
     strstr(g_cap[0].props, "\"contact\":\"JP00006327\"") != NULL,
     "20a: a run of blanks is one separator and the header names the columns");
  ok(g_ncap >= 2 && !strcmp(g_cap[1].title, "t-ws 2498*") &&
     strstr(g_cap[1].props, "\"ASname\"") == NULL,
     "20a: a short row keeps what it has and invents nothing for the missing cells");
  ok(g_ncap >= 3 && strstr(g_cap[2].props, "\"ASname\":\"WIDE-BB\"") != NULL,
     "20a: leading alignment blanks are not a cell");
  fx_reset();
  fx_add("/subject.txt", 200,
    "1756400000.dat<>Thread one (12)\n1756400001.dat<>Thread <two> (3)\n");
  rc = run_source("T_CSV_LIT", NULL);
  ok(rc == 0 && cap_count("t-lit", NULL) == 2 && !strcmp(g_cap[0].title, "Thread one (12)") &&
     !strcmp(g_cap[1].title, "Thread <two> (3)"),
     "20b: csv_delim=lit:<> splits on the literal token and only on it");
  ok(g_ncap >= 1 && strstr(g_cap[0].props, "\"col0\":\"1756400000.dat\"") != NULL,
     "20b: the id column is the dat name");
  fx_reset();
  fx_add("/skip.csv", 200,
    "School code list,,,updated:,2026/5/20\n"
    "code,\"set\nkind\",name\n"
    "1,\"a\nb\",Alpha\n"
    "2,c,Beta\n");
  rc = run_source("T_CSV_SKIP", NULL);
  ok(rc == 0 && cap_count("t-skip", NULL) == 2,
     "20c: csv_skip_lines=1 drops the title line and reads the real header");
  ok(g_ncap >= 2 && !strcmp(g_cap[0].title, "Alpha") && !strcmp(g_cap[1].title, "Beta") &&
     strstr(g_cap[0].key, "T_CSV_SKIP|1") != NULL,
     "20c: records are titled and keyed by the header names, not col0..colN");
  ok(g_ncap >= 1 && strstr(g_cap[0].props, "\"set\\nkind\":\"a\\nb\"") != NULL,
     "20c: quoted line breaks in the header and the data survive the skip");
  { int junk = 0; for (int i = 0; i < g_ncap; i++) if (strstr(g_cap[i].title, "School code")) junk = 1;
    ok(!junk, "20c: the title line is not emitted as a record"); }

  /* 21. Relative href resolution in HTML mode. */
  fx_reset();
  fx_add("/a/b/list.htm", 200,
    "<html><body>"
    "<a href=\"../profile/x.htm\">Profile X</a>"
    "<a href=\"./meisai/y.htm\">Meisai Y</a>"
    "<a href=\"y.htm\">Bare Y</a>"
    "<a href=\"//other.test/z\">Other Z</a>"
    "<a href=\"?q=1\">Query one</a>"
    "<a href=\"#frag\">Fragment</a>"
    "<a href=\"/root.htm\">Root</a>"
    "<a href=\"https://abs.test/p\">Absolute</a>"
    "</body></html>");
  rc = run_source("T_HTML_REL", "acme");
  ok(rc == 0 && cap_count("t-rel", NULL) == 8, "21a: every anchor form yields a record");
  ok(g_ncap >= 8 && !strcmp(g_cap[0].link, "https://x.test/a/profile/x.htm"),
     "21a: ../ climbs one directory");
  ok(g_ncap >= 8 && !strcmp(g_cap[1].link, "https://x.test/a/b/meisai/y.htm"),
     "21a: ./ is the page's directory");
  ok(g_ncap >= 8 && !strcmp(g_cap[2].link, "https://x.test/a/b/y.htm"),
     "21a: a bare name is relative to the page's directory");
  ok(g_ncap >= 8 && !strcmp(g_cap[3].link, "https://other.test/z"),
     "21a: //host is scheme-relative");
  ok(g_ncap >= 8 && !strcmp(g_cap[4].link, "https://x.test/a/b/list.htm?q=1"),
     "21a: ?query keeps the page path");
  ok(g_ncap >= 8 && !strcmp(g_cap[5].link, "https://x.test/a/b/list.htm?q=acme#frag"),
     "21a: #frag keeps the page URL");
  ok(g_ncap >= 8 && !strcmp(g_cap[6].link, "https://x.test/root.htm"),
     "21a: /root is root-relative");
  ok(g_ncap >= 8 && !strcmp(g_cap[7].link, "https://abs.test/p"),
     "21a: an absolute href is untouched");
  fx_reset();
  fx_add("/bt?q=", 200,
    "<html><head><BASE HREF=\"https://cdn.test/dir/sub.htm\"></head><body>"
    "<a href=\"y.htm\">Bare Y</a><a href=\"../up.htm\">Up one</a></body></html>");
  rc = run_source("T_HTML_BASETAG", "x");
  ok(rc == 0 && cap_count("t-bt", NULL) == 2 &&
     !strcmp(g_cap[0].link, "https://cdn.test/dir/y.htm") &&
     !strcmp(g_cap[1].link, "https://cdn.test/up.htm"),
     "21b: the page's own <base href> is honoured over the fetched URL");
  rc = run_source("T_HTML_OVERRIDE", "x");
  ok(rc == 0 && cap_count("t-ov", NULL) == 2 &&
     !strcmp(g_cap[0].link, "https://ov.test/x/y.htm") &&
     !strcmp(g_cap[1].link, "https://ov.test/up.htm"),
     "21c: the row's base= overrides both the page URL and its <base href>");

  /* 22. Path-segment pagination through a {page} token. */
  fx_reset();
  fx_add("/p/3?", 404, NULL);
  fx_add("/p/2?", 200, "{\"items\":[{\"name\":\"C\",\"id\":\"3\"}]}");
  fx_add("/p/1?", 200, "{\"items\":[{\"name\":\"A\",\"id\":\"1\"},{\"name\":\"B\",\"id\":\"2\"}]}");
  rc = run_source("T_PAGE_PATH", "x");
  ok(rc == 0 && cap_count("t-ppath", NULL) == 3,
     "22a: {page} walks /p/1, /p/2 and takes every record");
  ok(g_ncalls == 3 && strstr(g_last_url, "/tosan/p/3?q=x") != NULL,
     "22a: the walk ends at the first page the upstream does not serve");
  ok(g_ncap >= 3 && strstr(g_cap[2].props, "\"_page\":2") != NULL,
     "22a: records carry the page they came from");
  fx_reset();
  fx_add("/pz0/p/1?", 404, NULL);
  fx_add("/pz0/p/0?", 200, "{\"items\":[{\"name\":\"Z\",\"id\":\"0\"}]}");
  rc = run_source("T_PAGE_PATH0", "x");
  ok(rc == 0 && cap_count("t-ppath0", NULL) == 1 && g_ncalls == 2 &&
     strstr(g_last_url, "/pz0/p/1?") != NULL,
     "22b: page_zero_based=1 starts a {page} walk at /p/0");

  /* 23. OAI-PMH continuation is test 19 above: next_path=resumptionToken with
   *     next_tmpl carrying {v}. Nothing new to add — the manifest already
   *     expresses it, which is what batch 25's KURENAI row now declares. */

  /* 24. The uid collision guard on the CSV and XML paths.
   *
   *     hp_collision_map() was called from hp_run_json only. JPCERT's monthly
   *     phishing-URL CSVs list a re-confirmed URL as a legitimate second row,
   *     the file has no row id, so the two rows keyed onto one uid and the sink
   *     kept one: 202401 emitted 5,772, stored 5,646. Same defect, second and
   *     third copy — CLAUDE.md §4b. One implementation now serves all three. */
  fx_reset();
  fx_add("/coll.csv", 200,
    "date,URL,description\n"
    "2024-01-05,http://phish.example/a,bank A\n"
    "2024-01-19,http://phish.example/a,bank A\n"
    "2024-01-07,http://phish.example/b,bank B\n");
  rc = run_source("T_CSV_COLL", NULL);
  ok(rc == 0 && cap_count("t-csvcoll", NULL) == 3, "24a: csv — all three rows emit");
  ok(g_ncap == 3 && strcmp(g_cap[0].key, g_cap[1].key) != 0,
     "24a: csv rows sharing id_keys but differing get distinct remote_keys");
  ok(g_ncap == 3 && !strcmp(g_cap[2].key, "T_CSV_COLL|http://phish.example/b"),
     "24a: the csv row whose key was already unique keeps its old key unchanged");

  fx_reset();
  fx_add("/coll.csv", 200,
    "date,URL,description\n"
    "2024-01-05,http://phish.example/a,bank A\n"
    "2024-01-05,http://phish.example/a,bank A\n");
  rc = run_source("T_CSV_COLL", NULL);
  ok(rc == 0 && g_ncap == 2 && !strcmp(g_cap[0].key, g_cap[1].key),
     "24b: byte-identical csv rows share one key (real dedupe, not fabricated distinction)");

  /* 24c. No collisions: the uids are exactly what the pre-change derivation
   *      produced, `<source id>|<id_keys value>`. A changed uid on an unchanged
   *      record would re-insert every stored row. */
  fx_reset();
  fx_add("/coll.csv", 200,
    "date,URL,description\n"
    "2024-01-05,http://phish.example/a,bank A\n"
    "2024-01-07,http://phish.example/b,bank B\n");
  rc = run_source("T_CSV_COLL", NULL);
  ok(rc == 0 && g_ncap == 2 &&
     !strcmp(g_cap[0].key, "T_CSV_COLL|http://phish.example/a") &&
     !strcmp(g_cap[1].key, "T_CSV_COLL|http://phish.example/b"),
     "24c: a csv with no collisions keeps byte-identical uids to before the guard");
  fx_reset();
  fx_add("/f.csv", 200, "1001,\"ACME TRADING LTD\",-0- \n1002,\"OTHER CORP\",-0- \n");
  rc = run_source("T_CSV", "ACME");
  ok(rc == 0 && g_ncap == 1 && !strcmp(g_cap[0].key, "T_CSV|1001"),
     "24c: headerless csv keys are unchanged too");

  /* 24d. XML equivalent. */
  fx_reset();
  fx_add("/coll.xml", 200,
    "<?xml version=\"1.0\"?><hits>"
    "<hit><url>http://phish.example/a</url><date>2024-01-05</date></hit>"
    "<hit><url>http://phish.example/a</url><date>2024-01-19</date></hit>"
    "<hit><url>http://phish.example/b</url><date>2024-01-07</date></hit>"
    "</hits>");
  rc = run_source("T_XML_COLL", NULL);
  ok(rc == 0 && g_ncap == 3 && strcmp(g_cap[0].key, g_cap[1].key) != 0,
     "24d: xml records sharing id_keys but differing get distinct remote_keys");
  ok(g_ncap == 3 && !strcmp(g_cap[2].key, "T_XML_COLL|http://phish.example/b"),
     "24d: the unique xml record keeps its old key unchanged");
  fx_reset();
  fx_add("/coll.xml", 200,
    "<?xml version=\"1.0\"?><hits>"
    "<hit><url>http://phish.example/a</url><date>2024-01-05</date></hit>"
    "<hit><url>http://phish.example/a</url><date>2024-01-05</date></hit>"
    "</hits>");
  rc = run_source("T_XML_COLL", NULL);
  ok(rc == 0 && g_ncap == 2 && !strcmp(g_cap[0].key, g_cap[1].key),
     "24e: byte-identical xml records share one key");
  /* 24f. `array_path=channel.item` on an RSS row: the XML path is an element
   *     name, so the literal "channel.item" repeats zero times. 30 batch-30
   *     rows (bank and ward RSS feeds) probed PASS and emitted nothing. */
  fx_reset();
  fx_add("/rss.xml", 200,
    "<?xml version=\"1.0\"?><rss><channel><title>Bank</title>"
    "<item><title>Notice A</title><link>http://b.example/a</link></item>"
    "<item><title>Notice B</title><link>http://b.example/b</link></item>"
    "</channel></rss>");
  rc = run_source("T_XML_DOTTED", NULL);
  ok(rc == 0 && g_ncap == 2 && !strcmp(g_cap[1].title, "Notice B"),
     "24f: a dotted xml array_path falls back to its last segment as the element name");

  /* 25. Card-style anchors: the label sits in nested children behind a
   *     leading <img>, or only in the image's alt. The parser's own text
   *     glues line breaks and keeps blank runs, so these failed `text_len < 3`
   *     and the records vanished. Anchors with direct text are unchanged. */
  fx_reset();
  fx_add("/h?q=", 200,
    "<html>"
    "<a href=\"/rec/88\"><img src=\"x.png\"><b>\nA\n</b><i>\nB\n</i></a>"
    "<a href=\"/rec/89\"><img src=\"y.png\" alt=\"Alt Label\"></a>"
    "<a href=\"/rec/90\"><img src=\"z.png\"></a>"
    "<a href=\"/rec/91\">Plain  text</a>"
    "</html>");
  rc = run_source("T_HTML", "x");
  ok(rc == 0 && g_ncap == 3, "25: card anchors with nested text or alt emit; a bare image does not");
  ok(g_ncap >= 1 && !strcmp(g_cap[0].title, "A B"),
     "25a: text the parser glued to \"AB\" is re-read as descendant text, collapsed");
  ok(g_ncap >= 2 && !strcmp(g_cap[1].title, "Alt Label"),
     "25b: an image-only anchor falls back to the img alt");
  ok(g_ncap >= 3 && !strcmp(g_cap[2].title, "Plain  text"),
     "25c: an anchor with direct text keeps exactly the text it had");

  /* 25d-g. Camera-index layouts (batch 30, 2026-09-21): the anchor is an
   *     image or a map pin with no text and no alt; its name is an attribute
   *     of the anchor, or the text beside it — after it, in the next table
   *     cell, or before it. Each used to be dropped. An image anchor with NO
   *     neighbouring text is still dropped (rec/94), and a neighbour's text
   *     is never borrowed across another anchor (rec/95 does not take
   *     rec/96's label). */
  fx_reset();
  fx_add("/h?q=", 200,
    "<html><ul>"
    "<li><a href=\"/rec/c1\" title=\"Kamo Bridge\"><img src=\"1.jpg\"></a></li>"
    "<li><a href=\"/rec/c2\"><img src=\"2.jpg\"></a> Sakura Weir<br></li>"
    "</ul><table>"
    "<tr><td><a href=\"/rec/c3\"><img src=\"3.jpg\"></a></td><td>Route 8 Tunnel</td></tr>"
    "<tr><td>Harbour East</td><td><a href=\"/rec/c4\"><img src=\"4.jpg\"></a></td></tr>"
    "<tr><td><a href=\"/rec/c94\"><img src=\"5.jpg\"></a></td></tr>"
    "<tr><td><a href=\"/rec/c95\"><img src=\"6.jpg\"></a><a href=\"/rec/c96\">Named</a></td></tr>"
    "</table></html>");
  rc = run_source("T_HTML", "x");
  ok(rc == 0 && g_ncap == 5, "25d: attribute and sibling-labelled image anchors emit; a bare one does not");
  ok(g_ncap >= 1 && !strcmp(g_cap[0].title, "Kamo Bridge"),
     "25d: the anchor's own title attribute labels it");
  ok(g_ncap >= 2 && !strcmp(g_cap[1].title, "Sakura Weir"),
     "25e: text following </a> labels an image anchor");
  ok(g_ncap >= 3 && !strcmp(g_cap[2].title, "Route 8 Tunnel"),
     "25f: the next table cell labels an icon cell");
  ok(g_ncap >= 4 && !strcmp(g_cap[3].title, "Harbour East"),
     "25g: text preceding <a> in the same row labels it");
  ok(g_ncap >= 5 && !strcmp(g_cap[4].title, "Named"),
     "25g: a bare anchor followed by another anchor borrows nothing");

  /* 25h-i. Hokkaido keeps the camera name as data-title on the anchor's
   *     PARENT div (the anchor holds empty spans); Hamada writes its hrefs
   *     with a leading space inside the quotes. */
  fx_reset();
  fx_add("/h?q=", 200,
    "<html>"
    "<div class=\"cam\" data-title=\"Ishikari Weir\"><a href=\"/rec/c7\"><span></span></a></div>"
    "<div><a href=\" ./rec/c8 \"><img src=\"8.jpg\"></a> Trim Me</div>"
    "</html>");
  rc = run_source("T_HTML", "x");
  ok(rc == 0 && g_ncap == 2, "25h: parent-labelled and space-padded anchors both emit");
  ok(g_ncap >= 1 && !strcmp(g_cap[0].title, "Ishikari Weir"),
     "25h: data-title on the anchor's parent labels a first-child anchor");
  ok(g_ncap >= 2 && !strcmp(g_cap[1].link, "https://x.test/rec/c8") &&
     !strcmp(g_cap[1].title, "Trim Me"),
     "25i: whitespace inside the href quotes is stripped before resolution");

  /* 26. A single field carrying both coordinates. CALIL's library directory
   *     has `geocode: "139.69,35.68"` (lon first); lat_key/lon_key each name a
   *     whole field, so 7,606 geocoded branches landed without a position. */
  fx_reset();
  fx_add("/geo?q=", 200,
    "{\"libs\":[{\"libid\":\"1\",\"formal\":\"Central Lib\",\"geocode\":\"139.6917,35.6895\"},"
    "{\"libid\":\"2\",\"formal\":\"No Geo\",\"geocode\":\"\"},"
    "{\"libid\":\"3\",\"formal\":\"Spaced\",\"geocode\":\"135.5 34.7\"}]}");
  rc = run_source("T_GEO_PAIR", "x");
  ok(rc == 0 && g_ncap == 3, "26: all three records emit regardless of geocode");
  ok(g_ncap >= 1 && g_cap[0].has_geo && fabs(g_cap[0].lat - 35.6895) < 1e-6 &&
     fabs(g_cap[0].lon - 139.6917) < 1e-6, "26a: lonlat_key splits \"lon,lat\" into lon then lat");
  ok(g_ncap >= 2 && !g_cap[1].has_geo, "26b: an empty pair field carries no position");
  ok(g_ncap >= 3 && g_cap[2].has_geo && fabs(g_cap[2].lat - 34.7) < 1e-6,
     "26c: a space-separated pair is accepted too");
  fx_reset();
  fx_add("/geo2?q=", 200,
    "{\"libs\":[{\"libid\":\"9\",\"formal\":\"Lat First\",\"pos\":\"35.0,139.0\"}]}");
  rc = run_source("T_GEO_PAIR2", "x");
  ok(rc == 0 && g_ncap == 1 && g_cap[0].has_geo && fabs(g_cap[0].lat - 35.0) < 1e-6 &&
     fabs(g_cap[0].lon - 139.0) < 1e-6, "26d: latlon_key reads lat then lon");
  /* 26e. A row that names NO coordinate key still places a record by the
   *      sibling lat/lon pair it carries (hp_auto_geo, layer-coverage audit
   *      2026-12-09); a projected easting/northing, (0,0) or text is refused. */
  fx_reset();
  fx_add("/geoauto?q=", 200,
    "{\"r\":[{\"id\":\"1\",\"name\":\"ODS\",\"geo_point_2d\":{\"lat\":48.85,\"lon\":2.35}},"
    "{\"id\":\"2\",\"name\":\"AGS\",\"attributes\":{\"Latitude\":\"45.09\",\"Longitude\":\"-93.2\"}},"
    "{\"id\":\"3\",\"name\":\"Projected\",\"lat\":584527.5,\"lon\":938567.5},"
    "{\"id\":\"4\",\"name\":\"Null island\",\"lat\":0,\"lon\":0},"
    "{\"id\":\"5\",\"name\":\"Text\",\"lat\":\"35 N\",\"lon\":\"139 E\"}]}");
  rc = run_source("T_GEO_AUTO", "x");
  ok(rc == 0 && g_ncap == 5, "26e: every record emits");
  ok(g_ncap >= 2 && g_cap[0].has_geo && fabs(g_cap[0].lat - 48.85) < 1e-6 &&
     fabs(g_cap[0].lon - 2.35) < 1e-6 && g_cap[1].has_geo && fabs(g_cap[1].lon + 93.2) < 1e-6,
     "26e: an undeclared sibling lat/lon pair places the record");
  ok(g_ncap >= 5 && !g_cap[2].has_geo && !g_cap[3].has_geo && !g_cap[4].has_geo,
     "26f: out-of-range, (0,0) and non-numeric pairs are refused");


  /* composite id_keys: two records sharing `code` must NOT collapse — the
   * tuple (code, date) is the identity, which is what most registers are. */
  fx_reset();
  fx_add("/ik", 200,
    "{\"rows\":[{\"name\":\"a\",\"code\":\"X1\",\"date\":\"2026-01\"},"
    "{\"name\":\"b\",\"code\":\"X1\",\"date\":\"2026-02\"}]}");
  rc = run_source("T_IDKEYS", "");
  ok(rc == 0 && g_ncap == 2, "composite id_keys emits both records");
  ok(strcmp(g_cap[0].key, g_cap[1].key) != 0,
     "`code+date` composes a distinct uid per record (a shared `code` must not collapse them)");
  ok(strstr(g_cap[0].key, "X1") != NULL && strstr(g_cap[0].key, "2026-01") != NULL,
     "both parts of the composite reach the uid");

  /* 30. {date…} tokens, checked against gmtime_r rather than the engine's own
   *     arithmetic, so the two must agree. */
  {
    char d0[16], d1[16], w1[16], u[64];
    time_t now = time(NULL) + 540 * 60, y = now - 86400, w = now - 7 * 86400;
    struct tm tm;
    gmtime_r(&now, &tm); strftime(d0, sizeof d0, "%Y%m%d", &tm);
    gmtime_r(&y, &tm);   strftime(d1, sizeof d1, "%Y-%m-%d", &tm);
    gmtime_r(&w, &tm);   strftime(w1, sizeof w1, "%Y%m%d", &tm);
    fx_reset();
    fx_add("/dt?", 200, "{\"items\":[{\"name\":\"a\",\"id\":\"1\"}]}");
    rc = run_source("T_DATE", "");
    snprintf(u, sizeof u, "d=%s&y=%s&w=%s", d0, d1, w1);
    ok(rc == 0 && g_ncap == 1 && strstr(g_last_url, u) != NULL,
       "30: {date:%Y%m%d}, {date-1d} and {date-1w:...} render in UTC+tz_minutes");

    /* date_back: today's file 404s, yesterday's exists. */
    time_t t0 = time(NULL), t1 = t0 - 86400, t2 = t0 - 2 * 86400;
    char p0[48], p1[48], p2[48];  /* fx_add keeps the pointer: same scope as the runs */
    gmtime_r(&t1, &tm); strftime(p1, sizeof p1, "/db/%Y%m%d.json", &tm);
    gmtime_r(&t2, &tm); strftime(p2, sizeof p2, "/db/%Y%m%d.json", &tm);
    fx_reset();
    fx_add(p1, 200, "{\"items\":[{\"name\":\"y\",\"id\":\"1\"},{\"name\":\"z\",\"id\":\"2\"}]}");
    rc = run_source("T_DATE_BACK", "");
    ok(rc == 0 && g_ncap == 2 && g_ncalls == 2 && strstr(g_last_url, p1) != NULL,
       "30: date_back steps a 404 first page back one day and reads that file");
    /* ...and an EMPTY first page counts as no data too. */
    fx_reset();
    gmtime_r(&t0, &tm); strftime(p0, sizeof p0, "/db/%Y%m%d.json", &tm);
    fx_add(p0, 200, "{\"items\":[]}");
    fx_add(p1, 200, "{\"items\":[]}");
    fx_add(p2, 200, "{\"items\":[{\"name\":\"x\",\"id\":\"9\"}]}");
    rc = run_source("T_DATE_BACK", "");
    ok(rc == 0 && g_ncap == 1 && g_ncalls == 3 && cap_count(NOTICE, NULL) == 0,
       "30: an empty first page steps back too, and leaves no shape notice behind");
    /* ...bounded: nothing within date_back is an honest empty, not a loop —
     * and, since main's rule-1 note, a disclosed one: the run stores the one
     * collector-fetch-failure record and no data. */
    fx_reset();
    rc = run_source("T_DATE_BACK", "");
    ok(g_ncalls == 4 && cap_count("t-dateback", NULL) == 0 &&
       cap_count("collector-fetch-failure", NULL) == 1 && g_ncap == 1,
       "30: date_back=3 stops after 4 requests and files one fetch-failure note");
  }

  /* 30b. date_step=y: this year empty, last year loaded. */
  {
    char ly[32]; time_t n0 = time(NULL); struct tm tmy; gmtime_r(&n0, &tmy);
    snprintf(ly, sizeof ly, "/ry/%d/rows", tmy.tm_year + 1900 - 1);
    fx_reset();
    fx_add(ly, 200, "{\"items\":[{\"name\":\"ly\",\"id\":\"1\"}]}");
    rc = run_source("T_DATE_YEAR", "");
    ok(rc == 0 && g_ncap == 1 && g_ncalls == 2 && strstr(g_last_url, ly) != NULL,
       "30b: date_step=y steps {date:%Y} back a whole year");
  }

  /* 30c. date_field: today's file is missing, yesterday's rows carry no
   *      date; the stamp must be YESTERDAY's (the file actually read) and
   *      reach the uid. */
  {
    char yk[48], ys[16]; time_t y0 = time(NULL) - 86400; struct tm tmf; gmtime_r(&y0, &tmf);
    strftime(yk, sizeof yk, "/kx%Y%m%d.json", &tmf);
    strftime(ys, sizeof ys, "%Y%m%d", &tmf);
    fx_reset();
    fx_add(yk, 200, "{\"rows\":[{\"contract\":\"cu2611\",\"close\":\"1\"},{\"contract\":\"al2611\",\"close\":\"2\"}]}");
    rc = run_source("T_DATE_FIELD", "");
    ok(rc == 0 && g_ncap == 2 && strstr(g_cap[0].key, ys) != NULL && strstr(g_cap[0].key, "cu2611") != NULL &&
       strstr(g_cap[0].props, ys) != NULL,
       "30c: date_field stamps the stepped-back file date into the record and its uid");
  }

  /* 35. HTML table mode: a banner row skipped, duplicate and empty header
   *     names made unique, a repeated header and an empty row dropped, the
   *     row's first link resolved against the page. */
  fx_reset();
  fx_add("/reg/list.html", 200,
    "<table><tr><td>nav</td></tr></table>"
    "<table><tr><td colspan=4>登録業者一覧 (2026-10-06)</td></tr>"
    "<tr><th>番号</th><th>名称</th><th>名称</th><th></th><th>名称</th></tr>"
    "<tr><td>1</td><td><a href=\"detail?id=1\">甲社</a></td><td>こう</td><td>x</td><td>三</td></tr>"
    "<tr><th>番号</th><th>名称</th><th>名称</th><th></th><th>名称</th></tr>"
    "<tr><td></td><td></td><td></td><td></td></tr>"
    "<tr><td>2</td><td>乙社</td><td>おつ</td><td>y</td></tr></table>");
  rc = run_source("T_TABLE", "");
  {
    const cap *c0 = NULL;
    int n = cap_count("t-table", &c0);
    ok(rc == 0 && n == 2 && c0 && !strcmp(c0->title, "甲社") &&
       strstr(c0->props, "\"名称_2\":\"こう\"") && strstr(c0->props, "\"col3\":\"x\"") &&
       strstr(c0->props, "\"名称_3\":\"三\"") &&
       strstr(c0->props, "https://x.test/reg/detail?id=1"),
       "35: table rows become records: header names made unique, link resolved, repeats and blanks dropped");
  }

  /* 31. JSONP and its cousins unwrap; plain JSON is untouched (every other test). */
  {
    static const char *wraps[] = {
      "cb({\"items\":[{\"name\":\"a\",\"id\":\"1\"}]});",
      "null({\"items\":[{\"name\":\"a\",\"id\":\"1\"}]})",
      "({\"items\":[{\"name\":\"a\",\"id\":\"1\"}]})",
      "/**/ jQuery1_2.cb ( {\"items\":[{\"name\":\"a\",\"id\":\"1\"}]} ) ;\n",
      ")]}'\n{\"items\":[{\"name\":\"a\",\"id\":\"1\"}]}",
      "typhoon_jsons_list_default(({\"items\":[{\"name\":\"a\",\"id\":\"1\"}]}))",
      NULL };
    int good = 0;
    for (int i = 0; wraps[i]; i++) {
      fx_reset();
      fx_add("/jp", 200, wraps[i]);
      rc = run_source("T_JSONP", "");
      if (rc == 0 && g_ncap == 1 && !strcmp(g_cap[0].title, "a")) good++;
      else printf("        jsonp form %d failed (ncap=%d)\n", i, g_ncap);
    }
    ok(good == 6, "31: cb(...), null(...), (...), /**/cb(...);, )]}' and cb((...)) all unwrap");
  }

  /* 32. paging inside a POST body: {page} re-expanded for every page. */
  fx_reset();
  fx_add("BODY:\"pageNum\":1,", 200, "{\"items\":[{\"name\":\"p1a\",\"id\":\"1\"},{\"name\":\"p1b\",\"id\":\"2\"}]}");
  fx_add("BODY:\"pageNum\":2,", 200, "{\"items\":[{\"name\":\"p2a\",\"id\":\"3\"},{\"name\":\"p2b\",\"id\":\"4\"}]}");
  fx_add("BODY:\"pageNum\":3,", 200, "{\"items\":[]}");
  rc = run_source("T_BODY_PAGE", "");
  ok(rc == 0 && g_ncap == 4 && g_ncalls == 3 && strstr(g_last_body, "\"pageNum\":3,") != NULL,
     "32: a POST-body {page} walks 1, 2, 3 and stops on the empty page");

  /* 33. EPA-style inclusive record range in the path. */
  fx_reset();
  fx_add("rows/0:1/", 200, "[{\"name\":\"r0\",\"id\":\"0\"},{\"name\":\"r1\",\"id\":\"1\"}]");
  fx_add("rows/2:3/", 200, "[{\"name\":\"r2\",\"id\":\"2\"},{\"name\":\"r3\",\"id\":\"3\"}]");
  fx_add("rows/4:5/", 200, "[]");
  rc = run_source("T_OFFSET_PATH", "");
  ok(rc == 0 && g_ncap == 4 && strstr(g_last_url, "rows/4:5/JSON") != NULL,
     "33: rows/{offset}:{offset_end} walks 0:1, 2:3, 4:5");

  /* 34. a SHORT page followed by an error is the end of data, not a
   *     truncation (Envirofacts: a range starting past the last row is 500). */
  fx_reset();
  fx_add("rows/0:1/", 200, "[{\"name\":\"r0\",\"id\":\"0\"},{\"name\":\"r1\",\"id\":\"1\"}]");
  fx_add("rows/2:3/", 200, "[{\"name\":\"r2\",\"id\":\"2\"}]");
  fx_add("rows/4:5/", 500, "{\"error\":\"out of range\"}");
  rc = run_source("T_OFFSET_PATH", "");
  {
    int notice = 0;
    for (int i = 0; i < g_ncap; i++)
      if (!strcmp(g_cap[i].rtype, "collector-truncation-notice")) notice = 1;
    ok(rc == 0 && cap_count("t-offpath", NULL) == 3 && !notice,
       "34: a 500 after a short page ends the walk without a truncation notice");
  }
  /* ...but after a FULL page it is still a walk cut short. */
  fx_reset();
  fx_add("rows/0:1/", 200, "[{\"name\":\"r0\",\"id\":\"0\"},{\"name\":\"r1\",\"id\":\"1\"}]");
  fx_add("rows/2:3/", 500, "{\"error\":\"boom\"}");
  rc = run_source("T_OFFSET_PATH", "");
  {
    int notice = 0;
    for (int i = 0; i < g_ncap; i++)
      if (!strcmp(g_cap[i].rtype, "collector-truncation-notice")) notice = 1;
    ok(rc == 0 && notice, "34: a 500 after a full page is still a truncation");
  }
  /* {date:FMT:-2} renders two days before today (UTC), and `a+b+c` emits the
   * records of every sibling array that is present — the absent one is not an
   * error. */
  {
    char want[32];
    time_t t2 = time(NULL) - 2 * 86400;
    struct tm g2;
    gmtime_r(&t2, &g2);
    strftime(want, sizeof want, "/du/%Y-%m-%d", &g2);
    fx_reset();
    fx_add("/du/", 200,
      "{\"Morning\":[{\"id\":\"m1\",\"name\":\"a\"},{\"id\":\"m2\",\"name\":\"b\"}],"
      "\"Evening\":[{\"id\":\"e1\",\"name\":\"c\"}]}");
    rc = run_source("T_DATE_UNION", "");
    ok(strstr(g_last_url, want) != NULL, "{date:%Y-%m-%d:-2} renders the date two days back");
    ok(strstr(g_last_url, "{date") == NULL, "no date token left in the requested url");
    ok(rc == 0 && g_ncap == 3, "array_path a+b+c emits every present array (2 + 1), the absent one is no error");
  }

  /* 27. page_walk on a 0-based page-numbered API whose URL states a size and
   *     no page (Spring Data; Diavgeia). The walk used to follow the implicit
   *     page 0 with page 2 — page 1 was never requested and its records were
   *     lost on every run, with nothing disclosed. It now asks for page 1, which
   *     on a 0-based API is new data. */
  fx_reset();
  fx_add("wz?size=2&page=1", 200, "{\"items\":[{\"name\":\"r2\",\"id\":\"2\"},{\"name\":\"r3\",\"id\":\"3\"}]}");
  fx_add("wz?size=2&page=2", 200, "{\"items\":[{\"name\":\"r4\",\"id\":\"4\"},{\"name\":\"r5\",\"id\":\"5\"}]}");
  fx_add("wz?size=2&page=3", 200, "{\"items\":[]}");
  fx_add("wz?size=2", 200, "{\"items\":[{\"name\":\"r0\",\"id\":\"0\"},{\"name\":\"r1\",\"id\":\"1\"}]}");
  rc = run_source("T_PW_ZERO", "");
  ok(rc == 0 && cap_count("t-pwz", NULL) == 6 && g_ncap == 6,
     "27: a 0-based page walk reads pages 0, 1, 2 — page 1 is no longer skipped");
  ok(g_ncalls == 4 && strstr(g_last_url, "page=3") != NULL,
     "27: four requests (implicit 0, 1, 2, then the empty 3)");

  /* 28. the same walk on a 1-based API: the page-1 request returns the page
   *     already read. That repeat is recognised as the probe it is, emits
   *     nothing, is not counted as a page, and the walk continues at page 2. */
  fx_reset();
  fx_add("wo?per_page=2&page=1", 200, "{\"items\":[{\"name\":\"a1\",\"id\":\"1\"},{\"name\":\"a2\",\"id\":\"2\"}]}");
  fx_add("wo?per_page=2&page=2", 200, "{\"items\":[{\"name\":\"a3\",\"id\":\"3\"},{\"name\":\"a4\",\"id\":\"4\"}]}");
  fx_add("wo?per_page=2&page=3", 200, "{\"items\":[{\"name\":\"a5\",\"id\":\"5\"}]}");
  fx_add("wo?per_page=2", 200, "{\"items\":[{\"name\":\"a1\",\"id\":\"1\"},{\"name\":\"a2\",\"id\":\"2\"}]}");
  rc = run_source("T_PW_ONE", "");
  ok(rc == 0 && cap_count("t-pwo", NULL) == 5 && g_ncap == 5,
     "28: a 1-based page walk emits a1..a5 once each, and no notice");
  ok(g_ncalls == 4 && strstr(g_last_url, "page=3") != NULL,
     "28: the page-1 probe costs one request; the walk continues at 2 and 3");
  {
    const cap *c3 = NULL;
    for (int i = 0; i < g_ncap; i++) if (!strcmp(g_cap[i].title, "a3")) c3 = &g_cap[i];
    ok(c3 && strstr(c3->props, "\"_page\":2") != NULL,
       "28: the probe is not counted as a page (page=2's records are page 2)");
  }

  /* 28c. THE SAME 1-BASED WALK, WHOSE COLLECTION MOVED BETWEEN THE PROBE'S TWO
   *      REQUESTS. The probe's verdict used to rest on jsonlist_page_fp(), an
   *      ORDER-SENSITIVE hash of the first EIGHT records of a page, compared
   *      with the page before. In this engine those two requests are not
   *      adjacent: hp_emit_record spends the detail budget per record inside
   *      the page loop, so a row with a detail_url puts every hop of page 1
   *      between the bare request and the page=1 probe. Measured on
   *      us-sf-311-open311-requests (2026-10-24): ~70 s apart, 58 hops at that
   *      host's 1200 ms gap. A collection with no ORDER BY reorders in 70 s,
   *      the hash misses, the probe is read as new data, and the whole of page
   *      1 is emitted a SECOND time — exactly one page_size of collapse on a
   *      39-page run and the same 100 on a run cut at page 16, a constant
   *      independent of pages read. Nothing is lost (the duplicate collapses
   *      onto its own uid) but it is indistinguishable, in a sweep, from the
   *      rule 4b loss those numbers are read for.
   *
   *      The question does not need the hash: jsonlist_page_one_retry() already
   *      answers "is this request the probe?" from the URL alone. Here the
   *      server hands back page 1's two records in the opposite order. */
  fx_reset();
  fx_add("wsh?per_page=2&page=1", 200,
    "{\"items\":[{\"name\":\"a2\",\"id\":\"2\"},{\"name\":\"a1\",\"id\":\"1\"}]}");
  fx_add("wsh?per_page=2&page=2", 200,
    "{\"items\":[{\"name\":\"a3\",\"id\":\"3\"},{\"name\":\"a4\",\"id\":\"4\"}]}");
  fx_add("wsh?per_page=2&page=3", 200,
    "{\"items\":[{\"name\":\"a5\",\"id\":\"5\"}]}");
  fx_add("wsh?per_page=2", 200,
    "{\"items\":[{\"name\":\"a1\",\"id\":\"1\"},{\"name\":\"a2\",\"id\":\"2\"}]}");
  rc = run_source("T_PW_SHUFFLE", "");
  ok(rc == 0 && cap_count("t-pwsh", NULL) == 5,
     "28c: a REORDERED page-1 probe is still the probe — five records, none emitted twice");
  ok(g_ncalls == 4 && strstr(g_last_url, "page=3") != NULL,
     "28c: and the walk still continues at 2 and 3");

  /* 28d. The other half, and the reason the fix is not "skip the probe's page":
   *      a record that ARRIVED between the two requests is on the probe's
   *      response and on nothing we have read. Dropping the page would discard
   *      it — rule 2 — so the page is emitted MINUS the records the previous
   *      page already carried. a9 arrives, a1 repeats, a2 is pushed onto page
   *      2 by the arrival and is read there. */
  fx_reset();
  fx_add("wsh?per_page=2&page=1", 200,
    "{\"items\":[{\"name\":\"a9\",\"id\":\"9\"},{\"name\":\"a1\",\"id\":\"1\"}]}");
  fx_add("wsh?per_page=2&page=2", 200,
    "{\"items\":[{\"name\":\"a3\",\"id\":\"3\"},{\"name\":\"a4\",\"id\":\"4\"}]}");
  fx_add("wsh?per_page=2&page=3", 200,
    "{\"items\":[{\"name\":\"a5\",\"id\":\"5\"}]}");
  fx_add("wsh?per_page=2", 200,
    "{\"items\":[{\"name\":\"a1\",\"id\":\"1\"},{\"name\":\"a2\",\"id\":\"2\"}]}");
  rc = run_source("T_PW_SHUFFLE", "");
  ok(rc == 0 && g_cap_ids_has("9"),
     "28d: a record that arrived between the probe's two requests is NOT discarded");
  {
    int n1 = 0;
    for (int i = 0; i < g_ncap; i++) {
      const char *bar = strrchr(g_cap[i].key, '|');
      if (bar && !strcmp(bar + 1, "1")) n1++;
    }
    ok(n1 == 1 && cap_count("t-pwsh", NULL) == 6,
       "28d: and the record the probe repeated is emitted exactly once");
  }

  /* 29. page_walk, the server ignores the cursor and stamps every response
   *     with a fresh `took`. The body hash never matched, so the same two
   *     records were re-emitted for 20 pages and a page-ceiling truncation
   *     notice claimed pages were pending. The records repeat; the walk stops
   *     before re-emitting them and says the cursor was ignored. */
  fx_reset();
  fx_add("wv?limit=2&offset=2", 200,
    "{\"took\":2,\"items\":[{\"name\":\"v1\",\"id\":\"1\"},{\"name\":\"v2\",\"id\":\"2\"}]}");
  fx_add("wv?limit=2", 200,
    "{\"took\":1,\"items\":[{\"name\":\"v1\",\"id\":\"1\"},{\"name\":\"v2\",\"id\":\"2\"}]}");
  rc = run_source("T_PW_VOLATILE", "");
  {
    const cap *nt = NULL;
    ok(rc == 0 && g_ncalls == 2 && cap_count("t-pwv", NULL) == 2,
       "29: an ignored cursor under a changing envelope stops after one repeat, nothing re-emitted");
    ok(cap_count("collector-truncation-notice", NULL) == 0,
       "29: and files no page-ceiling truncation notice");
    ok(cap_count(NOTICE, &nt) == 1 && nt && strstr(nt->key, "page-param-ignored") &&
       strstr(nt->title, "repeated the records of page 1") != NULL,
       "29: the repeat is disclosed as page-param-ignored, by its records");
  }

  /* 29b. page_walk + filter_query: the upstream declares 3, hands over 3, and
   *     the filter keeps 1. Comparing the declared total with what was EMITTED
   *     filed a truncation notice on a walk that had read everything. */
  fx_reset();
  fx_add("/wf?q=", 200,
    "{\"total\":3,\"items\":[{\"name\":\"acme corp\",\"id\":\"1\"},"
    "{\"name\":\"foo\",\"id\":\"2\"},{\"name\":\"bar\",\"id\":\"3\"}]}");
  rc = run_source("T_PW_FILTER", "acme");
  ok(rc == 0 && cap_count("t-pwf", NULL) == 1 && g_ncalls == 1 &&
     cap_count("collector-truncation-notice", NULL) == 0,
     "29b: filtered-out records were fetched — no false truncation notice");

  /* 30. A ZIP-served CSV. (a) one entry whose bytes contain "PK\3\4": the old
   *     signature scan read that as a second entry; the archive's own count
   *     says one. (b) two entries: disclosed. (c) the inflated entry is freed
   *     — it leaked once per page, up to 256 MB each. */
  {
    static const char csv1[] = "id,name\n1,alpha PK\x03\x04 beta\n2,gamma\n";
    const char *nm[2] = { "a.csv", "b.csv" };
    const char *dt[2] = { csv1, "id,name\n9,other\n" };
    size_t ln[2] = { sizeof csv1 - 1, strlen("id,name\n9,other\n") };
    size_t zl = 0;
    char *z1 = mk_zip(nm, dt, ln, 1, &zl);
    fx_reset();
    fx_add_bin("/z.zip", 200, z1, zl);
    rc = run_source("T_ZIPCSV", "");
    ok(rc == 0 && cap_count("t-zip", NULL) == 2 && cap_count(NOTICE, NULL) == 0,
       "30a: a one-entry ZIP whose data contains PK\\3\\4 reads 2 records and files no zip-extra notice");
    free(z1);
    size_t zl2 = 0;
    char *z2 = mk_zip(nm, dt, ln, 2, &zl2);
    fx_reset();
    fx_add_bin("/z.zip", 200, z2, zl2);
    rc = run_source("T_ZIPCSV", "");
    const cap *nt = NULL;
    ok(rc == 0 && cap_count("t-zip", NULL) == 2 && cap_count(NOTICE, &nt) == 1 && nt &&
       strstr(nt->key, "zip-extra-entries") != NULL,
       "30b: a two-entry ZIP reads the first and discloses the second");
    free(z2);

    /* (c) 2 MB entry, ten runs. Leaking it would hold 20 MB. */
    size_t big = 2u << 20;
    char *bd = malloc(big + 64);
    int hl = snprintf(bd, 64, "id,name\n1,");
    memset(bd + hl, 'x', big - (size_t)hl - 1);
    bd[big - 1] = '\n';
    const char *bn[1] = { "big.csv" };
    const char *bdt[1] = { bd };
    size_t bl[1] = { big };
    size_t zl3 = 0;
    char *z3 = mk_zip(bn, bdt, bl, 1, &zl3);
    free(bd);
    fx_reset();
    fx_add_bin("/z.zip", 200, z3, zl3);
    run_source("T_ZIPCSV", "");                 /* warm-up */
    long h0 = heap_in_use();
    for (int i = 0; i < 10; i++) run_source("T_ZIPCSV", "");
    long h1 = heap_in_use();
    if (h0 >= 0 && h1 >= 0)
      ok(h1 - h0 < (long)(4u << 20),
         "30c: ten runs of a 2 MB ZIP entry do not grow the heap (the entry is freed)");
    else
      printf("  skip  30c: heap statistics unavailable on this platform\n");
    free(z3);
  }

  /* 31. The VJSON walk itself (jsonlist_emit_paged), both bases. */
  {
    intel_sink vs = { .ctx = NULL, .emit = cap_emit };
    fx_reset();
    g_ncap = 0;
    fx_add("vz?size=2&page=1", 200, "{\"items\":[{\"name\":\"r2\",\"id\":\"2\"},{\"name\":\"r3\",\"id\":\"3\"}]}");
    fx_add("vz?size=2&page=2", 200, "{\"items\":[{\"name\":\"r4\",\"id\":\"4\"}]}");
    fx_add("vz?size=2", 200, "{\"items\":[{\"name\":\"r0\",\"id\":\"0\"},{\"name\":\"r1\",\"id\":\"1\"}]}");
    int n = jsonlist_emit_paged(&vs, "VJ_ZERO", NULL, "https://x.test/vz?size=2", 1000,
                                "items", "t-vj", "en", "[]");
    ok(n == 5 && g_ncalls == 3,
       "31a: VJSON 0-based walk reads implicit 0, then 1 and 2 (5 records, 3 requests)");
    fx_reset();
    g_ncap = 0;
    fx_add("vo?per_page=2&page=1", 200, "{\"items\":[{\"name\":\"a1\",\"id\":\"1\"},{\"name\":\"a2\",\"id\":\"2\"}]}");
    fx_add("vo?per_page=2&page=2", 200, "{\"items\":[{\"name\":\"a3\",\"id\":\"3\"}]}");
    fx_add("vo?per_page=2", 200, "{\"items\":[{\"name\":\"a1\",\"id\":\"1\"},{\"name\":\"a2\",\"id\":\"2\"}]}");
    n = jsonlist_emit_paged(&vs, "VJ_ONE", NULL, "https://x.test/vo?per_page=2", 1000,
                            "items", "t-vj", "en", "[]");
    ok(n == 3 && g_ncap == 3 && g_ncalls == 3,
       "31b: VJSON 1-based walk: the page-1 probe repeats page 1, nothing re-emitted, page 2 read");
    /* 31e. The same walk, the same reshuffle as 28c. This path has no detail
     *      hops to delay the probe, but a slow host does the same thing, and
     *      it is the same decision in the same function — the defect was
     *      found in hpengine and fixed in both, per this tree's rule about
     *      looking for the other copies of a bug. */
    fx_reset();
    g_ncap = 0;
    fx_add("vs?per_page=2&page=1", 200,
      "{\"items\":[{\"name\":\"b2\",\"id\":\"2\"},{\"name\":\"b1\",\"id\":\"1\"}]}");
    fx_add("vs?per_page=2&page=2", 200, "{\"items\":[{\"name\":\"b3\",\"id\":\"3\"}]}");
    fx_add("vs?per_page=2", 200,
      "{\"items\":[{\"name\":\"b1\",\"id\":\"1\"},{\"name\":\"b2\",\"id\":\"2\"}]}");
    n = jsonlist_emit_paged(&vs, "VJ_SHUF", NULL, "https://x.test/vs?per_page=2", 1000,
                            "items", "t-vj", "en", "[]");
    ok(n == 3 && g_ncap == 3 && g_ncalls == 3,
       "31e: the VJSON probe survives a reorder — b1/b2 emitted once each, b3 read");
    char *nx = jsonlist_page_one_retry("https://x.test/a?size=2&page=1",
                                       "https://x.test/a?size=2&page=2");
    ok(nx == NULL, "31c: a repeat that is not the page-1 probe is not retried");
    free(nx);

    /* 31d. A later VJSON page that fails is disclosed with its page, status
     *      and URL. It used to be filed as "the page ceiling stopped the walk"
     *      — a ceiling that a 2-page walk never reached. */
    fx_reset();
    g_ncap = 0;
    fx_add("vf?offset=2&limit=2", 304, NULL);
    fx_add("vf?offset=0&limit=2", 200, "{\"items\":[{\"name\":\"f1\",\"id\":\"1\"},{\"name\":\"f2\",\"id\":\"2\"}]}");
    n = jsonlist_emit_paged(&vs, "VJ_FAIL", NULL, "https://x.test/vf?offset=0&limit=2", 1000,
                            "items", "t-vj", "en", "[]");
    {
      const cap *tn = NULL;
      int nn = cap_count("collector-truncation-notice", &tn);
      ok(n == 2 && nn == 1 && tn &&
         strstr(tn->props, "\"failed_page\":2") &&
         strstr(tn->props, "\"failed_page_status\":304") &&
         strstr(tn->props, "\"failed_page_url\":\"https://x.test/vf?offset=2&limit=2\"") &&
         strstr(tn->props, "page 2 answered HTTP 304") &&
         !strstr(tn->props, "page ceiling stopped"),
         "31d: a failed later VJSON page names the page, the status and the URL");
    }
  }

  /* 32. Flatten accounting is per RECORD on every path. A JSON record past the
   *     depth guard set the thread's counters; the XML, headerless-CSV and
   *     HTML paths never reset them, so their next records were stamped
   *     `_fields_dropped` they never had. */
  {
    static const char deep[] =
      "{\"items\":[{\"id\":\"1\",\"name\":\"deep\",\"a\":{\"b\":{\"c\":{\"d\":{\"e\":"
      "{\"f\":{\"g\":{\"h\":{\"i\":{\"j\":{\"k\":1}}}}}}}}}}}]}";
    fx_reset();
    fx_add("/dr", 200, deep);
    rc = run_source("T_DEEPREC", "");
    /* Since 2026-12-06 nothing is dropped below the recursion bound (32), so
     * this eleven-deep record flattens whole and is not stamped; the cases
     * below still pin that no record inherits another's counters. */
    ok(rc == 0 && g_ncap >= 1 && strstr(g_full[0], "\"a.b.c.d.e.f.g.h.i.j.k\":1") &&
       !strstr(g_cap[0].props, "_fields_dropped"),
       "32: an eleven-deep JSON record is flattened whole, not stamped");
    fx_reset();
    fx_add("/x?q=", 200,
      "<list><target><ref>A1</ref><name>Alpha</name></target>"
      "<target><ref>B2</ref><name>Beta</name></target></list>");
    rc = run_source("T_XML", "x");
    int stale = 0;
    for (int i = 0; i < g_ncap; i++) if (strstr(g_cap[i].props, "_fields_dropped")) stale++;
    ok(rc == 0 && g_ncap == 2 && !stale, "32a: the XML records after it are not stamped");
    fx_reset(); fx_add("/dr", 200, deep); run_source("T_DEEPREC", "");
    fx_reset();
    fx_add("/bare.csv", 200, "10.0.0.1,telnet\n10.0.0.2,ssh\n");
    rc = run_source("T_CSV_BARE", "");
    stale = 0;
    for (int i = 0; i < g_ncap; i++) if (strstr(g_cap[i].props, "_fields_dropped")) stale++;
    ok(rc == 0 && g_ncap == 2 && !stale, "32b: nor are headerless CSV records");
    fx_reset(); fx_add("/dr", 200, deep); run_source("T_DEEPREC", "");
    fx_reset();
    fx_add("/h?q=", 200, "<html><a href=\"/rec/9\">Ninth record</a></html>");
    rc = run_source("T_HTML", "x");
    stale = 0;
    for (int i = 0; i < g_ncap; i++) if (strstr(g_cap[i].props, "_fields_dropped")) stale++;
    ok(rc == 0 && g_ncap == 1 && !stale, "32c: nor are HTML anchors");
  }

  /* 33. A composite title longer than 64 bytes is SHOWN, not hashed. */
  fx_reset();
  fx_add("/tc", 200,
    "{\"features\":[{\"attributes\":{\"oid\":7,"
    "\"title\":\"\xE5\xB7\x9D\xE5\xB4\x8E\xE5\xB8\x82\xE4\xB8\xAD\xE5\x8E\x9F\xE5\x8C\xBA road occupancy permits\","
    "\"summary\":\"FY2026 Q3 list of occupancy permits for poles and buried plant\"}}]}");
  rc = run_source("T_TCOMP", "");
  ok(rc == 0 && g_ncap == 1 &&
     !strcmp(g_cap[0].title, "\xE5\xB7\x9D\xE5\xB4\x8E\xE5\xB8\x82\xE4\xB8\xAD\xE5\x8E\x9F\xE5\x8C\xBA"
                             " road occupancy permits|FY2026 Q3 list of occupancy permits for poles and buried plant"),
     "33: a composite title over 64 bytes is the joined text, not a hex hash");
  ok(g_ncap == 1 && !strcmp(g_cap[0].key, "T_TCOMP|7"), "33: and the uid is still the declared id");

  /* 34. An icon anchor whose caption PRECEDES it in its own paragraph. The
   *     scan after </a> did not stop at </p>, so each PDF was labelled with
   *     the NEXT paragraph's caption. Paragraph and division boundaries now
   *     stop both scans; the following text, finding none, yields to the
   *     caption before the icon. */
  fx_reset();
  fx_add("/h?q=", 200,
    "<html><div class=\"list\">"
    "<p>Minutes 2026-01 <a href=\"/rec/m1\"><img src=\"pdf.gif\"></a></p>"
    "<p>Minutes 2026-02 <a href=\"/rec/m2\"><img src=\"pdf.gif\"></a></p>"
    "</div><div><a href=\"/rec/m3\"><img src=\"pdf.gif\"></a> Caption After</div></html>");
  rc = run_source("T_HTML", "x");
  ok(rc == 0 && g_ncap == 3 && !strcmp(g_cap[0].title, "Minutes 2026-01") &&
     !strcmp(g_cap[1].title, "Minutes 2026-02"),
     "34: a caption before its icon in the same <p> labels it, not the next one");
  ok(g_ncap == 3 && !strcmp(g_cap[2].title, "Caption After"),
     "34: a caption after the icon is still read when nothing precedes it");
  /* 34b. The two live layouts the boundary set was measured against
   *     (2026-10-03): the name on the line UNDER the icon in a table cell
   *     (Kumamoto R57), and one name split over two lines (Yodogawa). A <br>
   *     boundary dropped the first and halved the second; preferring the
   *     preceding text gave each Kumamoto camera its left neighbour's name. */
  fx_reset();
  fx_add("/h?q=", 200,
    "<html><table><tr>"
    "<td><a href=\"/rec/k1\"><img src=\"1.jpg\" /></a><br />\n Udo Nagahama</td>"
    "<td>&nbsp;</td>"
    "<td><a href=\"/rec/k2\"><img src=\"2.jpg\" /></a><br />\n Ichinokawa</td>"
    "</tr></table><ul>"
    "<li><a href=\"/rec/y1\"><img src=\"3.jpg\" alt=\"\"></a>"
    " <span class=\"ttl\">18.2k<br>Arashiyama</span></li>"
    "</ul></html>");
  rc = run_source("T_HTML", "x");
  ok(rc == 0 && g_ncap == 3 && !strncmp(g_cap[0].title, "Udo Nagahama", 12) &&
     !strncmp(g_cap[1].title, "Ichinokawa", 10),
     "34b: a name under the icon (<br>) labels its own camera, not the next or previous one");
  ok(g_ncap == 3 && strstr(g_cap[2].title, "18.2k") && strstr(g_cap[2].title, "Arashiyama"),
     "34b: a two-line caption is read whole (a <br> is not a boundary)");
  /* 34c. Division layouts: a card whose icon and title sit in sibling divs
   *     (niigata-cci.or.jp, mbsd.jp) keeps the title that follows; a name in
   *     the div BEFORE the icon's div is found; and a caption-before-icon list
   *     written with divs is not labelled one item off. */
  fx_reset();
  fx_add("/h?q=", 200,
    "<html><ul>"
    "<li><div class=\"img\"><a href=\"/rec/d1\"><img src=\"1.png\" alt=\"\"></a></div>"
    "<div class=\"txt\"><h3>Card Title One</h3><p class=\"gaiyo\">summary text</p></div></li>"
    "<li><div class=\"name\">Kamo Bridge</div><div class=\"icon\"><a href=\"/rec/d2\"><img src=\"2.png\"></a></div></li>"
    "</ul>"
    "<div>Report 2026-01 <a href=\"/rec/d3\"><img src=\"p.gif\"></a></div>"
    "<div>Report 2026-02 <a href=\"/rec/d4\"><img src=\"p.gif\"></a></div>"
    "</html>");
  rc = run_source("T_HTML", "x");
  ok(rc == 0 && g_ncap == 4 && !strcmp(g_cap[0].title, "Card Title One"),
     "34c: a card's title in the sibling div labels its icon (and stops at the summary <p>)");
  ok(g_ncap == 4 && !strcmp(g_cap[1].title, "Kamo Bridge"),
     "34c: a name in the div before the icon's div labels it");
  ok(g_ncap == 4 && !strcmp(g_cap[2].title, "Report 2026-01") &&
     !strcmp(g_cap[3].title, "Report 2026-02"),
     "34c: a caption-before-icon list in divs labels each item with its own caption");
  /* 34d. A spacer `&nbsp;` between the icon and its caption is layout, not
   *     the caption (jsite.mhlw.go.jp/tokyo-roudoukyoku): counting it as text
   *     stopped the scan at the next <div> with a label of "&nbsp; &nbsp;". */
  fx_reset();
  fx_add("/h?q=", 200,
    "<html><a href=\"/rec/n1\"><img src=\"1.jpg\"></a><br />\n &nbsp;\n"
    "<h4>&nbsp;</h4><div><h4>Spacer Caption</h4></div></html>");
  rc = run_source("T_HTML", "x");
  ok(rc == 0 && g_ncap == 1 && strstr(g_cap[0].title, "Spacer Caption") != NULL,
     "34d: a no-break-space spacer does not end the label before the caption");

  /* 35. XML rows spend the detail budget per record, as JSON rows do. */
  fx_reset();
  fx_add("/xdd/", 200, "{\"role\":\"member\"}");
  fx_add("/xd", 200,
    "<r><item><ref>A1</ref><name>a</name></item><item><ref>B2</ref><name>b</name></item>"
    "<item><ref>C3</ref><name>c</name></item></r>");
  rc = run_source("T_XML_DEEP", "");
  {
    int pend = 0;
    for (int i = 0; i < g_ncap; i++)
      if (!strcmp(g_cap[i].rtype, "t-xmldeep") &&
          strstr(g_cap[i].props, "\"_detail_pending\":true")) pend++;
    const cap *dn = NULL;
    int recs = cap_count("t-xmldeep", NULL);
    int notes = cap_count("collector-truncation-notice", &dn);
    ok(rc == 0 && recs == 3 && g_ncalls == 2 && pend == 2,
       "35: detail_max=1 on an XML row makes ONE detail request; the rest are marked pending");
    /* 35b. The shortfall is a truncation notice, not just a per-record flag. */
    ok(notes == 1 && dn && strstr(dn->key, "T_XML_DEEP|detail-truncation:") &&
       strstr(dn->props, "\"detail_fetched\":1") &&
       strstr(dn->props, "\"detail_pending\":2") &&
       strstr(dn->props, "\"detail_budget_hit\":\"count\""),
       "35b: un-deepened records are counted into ONE collector-truncation-notice (1 fetched, 2 pending)");
  }
  /* 35c. A budget that reaches every record files no notice at all. */
  fx_reset();
  fx_add("/list?q=", 200, "{\"items\":[{\"name\":\"A\",\"num\":\"1\"},{\"name\":\"B\",\"num\":\"2\"}]}");
  fx_add("/detail/", 200, "{\"role\":\"x\"}");
  rc = run_source("T_DEEP", "acme");
  ok(rc == 0 && g_ncap == 2 && cap_count("collector-truncation-notice", NULL) == 0,
     "35c: every record deepened -> no detail notice (a notice is never invented)");

  /* 36. The detail hop carries the row's headers, {key} expanded. It passed
   * NULL, so a header-authenticated row lost every hop to a 401. */
  setenv("HP_TEST_DKEY", "s3cret", 1);
  fx_reset();
  fx_add("/hd/", 200, "{\"role\":\"registered\"}");
  fx_add("/hl", 200, "{\"items\":[{\"name\":\"P\",\"num\":\"9\"}]}");
  rc = run_source("T_DEEP_HDR", "");
  ok(rc == 0 && g_ncalls == 2 && strstr(g_last_url, "/hd/9") != NULL &&
     strstr(g_last_hdrs, "Ocp-Apim-Subscription-Key: s3cret") != NULL,
     "36: the detail GET sends the row's own header with {key} expanded");
  ok(strstr(g_last_hdrs, "Content-Type") == NULL,
     "36: and no Content-Type on a bodiless GET");
  ok(g_ncap == 1 && strstr(g_cap[0].props, "\"detail.role\":\"registered\"") != NULL,
     "36: so the authenticated detail merges");
  unsetenv("HP_TEST_DKEY");

  /* 37. CSV records deepen (they were stamped pending and never hopped). */
  fx_reset();
  fx_add("/cdd/r2", 200, "{\"owner\":\"Bo\"}");
  fx_add("/cdd/r1", 200, "{\"owner\":\"Al\"}");
  fx_add("/cd.csv", 200, "id,name\nr1,one\nr2,two\n");
  rc = run_source("T_CSV_DEEP", "");
  ok(rc == 0 && cap_count("t-csvdeep", NULL) == 2 && g_ncalls == 3,
     "37: a CSV row with detail_url makes one hop per record");
  ok(strstr(g_cap[0].props, "\"detail.owner\":\"Al\"") != NULL &&
     strstr(g_cap[1].props, "\"detail.owner\":\"Bo\"") != NULL &&
     !strstr(g_cap[0].props, "_detail_pending"),
     "37: the detail merges keyed on the CSV column; nothing is stamped pending");

  /* 37b. A column holding the whole detail URL is used as-is, not encoded. */
  fx_reset();
  fx_add("/gbfs/a.json", 200, "{\"ttl\":60}");
  fx_add("/cw.csv", 200, "id,name,disc\ns1,one,https://x.test/gbfs/a.json\n");
  rc = run_source("T_CSV_WHOLE", "");
  ok(rc == 0 && !strcmp(g_last_url, "https://x.test/gbfs/a.json") &&
     g_ncap >= 1 && strstr(g_cap[0].props, "\"detail.ttl\":60") != NULL,
     "37b: detail_url \"{v}\" with an absolute URL fetches that URL verbatim");

  /* 37c. HTML anchors deepen on their resolved url; a non-JSON detail body is
   * stamped as such rather than read as an empty detail. */
  fx_reset();
  fx_add("/hrec/2", 200, "<html>not json</html>");
  fx_add("/hrec/1", 200, "{\"kind\":\"profile\"}");
  fx_add("/hdp", 200, "<a href=\"/hrec/1\">Record one</a><a href=\"/hrec/2\">Record two</a>");
  rc = run_source("T_HTML_DEEP", "");
  ok(rc == 0 && cap_count("t-htmldeep", NULL) == 2 && g_ncalls == 3,
     "37c: an HTML row with detail_url hops once per anchor");
  ok(strstr(g_cap[0].props, "\"detail.kind\":\"profile\"") != NULL &&
     strstr(g_cap[1].props, "detail body is not JSON") != NULL,
     "37c: JSON merges; an HTML detail body is stamped, not passed off as empty");

  /* 37e. Two leading UTF-8 BOMs (a theme and a plugin each emitting one):
   * cJSON skips one, so the body read as non-JSON every run. */
  fx_reset();
  fx_add("/hl", 200, "\xEF\xBB\xBF\xEF\xBB\xBF{\"items\":[{\"name\":\"P\",\"num\":\"9\"}]}");
  fx_add("/hd/", 200, "{\"role\":\"registered\"}");
  setenv("HP_TEST_DKEY", "s3cret", 1);
  rc = run_source("T_DEEP_HDR", "");
  unsetenv("HP_TEST_DKEY");
  ok(rc == 0 && g_ncap == 1,
     "37e: a body behind two BOMs parses and its record is emitted");

  /* 37f. Identity comes from the LIST record, before the hop. The detail
   * carries an `id` the list record lacks; hp_flat_get's last-segment match
   * used to key the record on detail.id when the hop ran and on its title when
   * the budget ran out — two uids for one record across runs. */
  fx_reset();
  fx_add("/hnd/", 200, "{\"id\":\"D1\",\"role\":\"registered\"}");
  fx_add("/hn", 200, "{\"items\":[{\"name\":\"P\",\"num\":\"9\"}]}");
  rc = run_source("T_DEEP_NOID", "");
  ok(rc == 0 && g_ncap == 1 && strstr(g_cap[0].props, "\"detail.id\":\"D1\"") &&
     !strstr(g_cap[0].key, "D1") && strstr(g_cap[0].key, "|P"),
     "37f: a deepened record keeps the uid its list record gives it, not detail.id");

  /* 37g. require_keys: TWSE serves one all-blank row (only its table date
   * filled) while a quarter is unpublished — a placeholder, not a record. */
  fx_reset();
  fx_add("/rq", 200, "[{\"date\":\"1151112\",\"code\":\"\",\"name\":\"\"},"
                     "{\"date\":\"1151112\",\"code\":\"2330\",\"name\":\"TSMC\"}]");
  rc = run_source("T_REQKEYS", "");
  ok(rc == 0 && g_ncap == 1 && strstr(g_cap[0].key, "2330"),
     "37g: a row missing a require_keys field is a placeholder, not stored");
  fx_reset();
  fx_add("/rq", 200, "[{\"date\":\"1151112\",\"code\":\"\"}]");
  rc = run_source("T_REQKEYS", "");
  ok(rc == 0 && g_ncap == 0, "37g: a file holding only the placeholder stores nothing and is not an error");

  /* 37h. outcome_when (2026-12-07; unstamped 2026-12-12): a record the
   * upstream uses to say "nothing" or "error" is KEPT, whole and unmarked —
   * a collector does not judge itself. The dispatcher hands the row's spec
   * to the judge (core/result_judge.c rj_declared). Pinned here: the engine
   * stores all four records with no "jo_outcome", and hp_outcome_when_match
   * reads the spec as written (a number, a bool and a nested path). */
  fx_reset();
  fx_add("/oc", 200, "{\"items\":[{\"id\":\"1\",\"found\":false},"
                     "{\"id\":\"2\",\"name\":\"Real\",\"found\":true},"
                     "{\"id\":\"3\",\"name\":\"X\",\"meta\":{\"status\":\"ERR\"}},"
                     "{\"id\":\"4\",\"name\":\"Y\",\"meta\":{\"status\":\"ERROR\"}}]}");
  rc = run_source("T_OUTCOME", "");
  {
    int marked = 0;
    for (int i = 0; i < g_ncap; i++) if (strstr(g_cap[i].props, "jo_outcome")) marked++;
    ok(rc == 0 && g_ncap == 4 && marked == 0,
       "37h: outcome_when keeps all four records and stamps none of them");
    const hp_source *oc = hp_spec_get("T_OUTCOME");
    cJSON *r1 = cJSON_Parse("{\"id\":\"1\",\"found\":false}");
    cJSON *r2 = cJSON_Parse("{\"id\":\"2\",\"name\":\"Real\",\"found\":true}");
    cJSON *r3 = cJSON_Parse("{\"id\":\"3\",\"meta.status\":\"ERR\"}");
    cJSON *r4 = cJSON_Parse("{\"id\":\"4\",\"meta.status\":\"ERROR\"}");
    const char *o1 = oc ? hp_outcome_when_match(oc->outcome_when, r1) : NULL;
    const char *o3 = oc ? hp_outcome_when_match(oc->outcome_when, r3) : NULL;
    ok(oc && o1 && !strcmp(o1, "empty") && o3 && !strcmp(o3, "not_obtained") &&
       !hp_outcome_when_match(oc->outcome_when, r2) &&
       !hp_outcome_when_match(oc->outcome_when, r4),
       "37h: the spec matches found:false empty and meta.status=ERR not_obtained, "
       "leaves ERROR and found:true alone");
    cJSON_Delete(r1); cJSON_Delete(r2); cJSON_Delete(r3); cJSON_Delete(r4);
  }
  /* the row it was written for: IIJ IHR's empty answer (pivot sweeps
   * 2026-12-04 / 12-06, origin AS 320193) */
  fx_reset();
  fx_add("hegemony/prefixes", 200, "{\"count\":0,\"next\":null,\"previous\":null,\"results\":[]}");
  rc = run_source("IHR_HEGEMONY_PREFIXES", "320193");
  {
    const hp_source *ihr = hp_spec_get("IHR_HEGEMONY_PREFIXES");
    cJSON *rec = g_ncap == 1 ? cJSON_Parse(g_cap[0].props) : NULL;
    const char *o = (ihr && rec) ? hp_outcome_when_match(ihr->outcome_when, rec) : NULL;
    ok(rc == 0 && g_ncap == 1 && !strstr(g_cap[0].props, "jo_outcome") && o && !strcmp(o, "empty"),
       "37h: IHR's {count:0, results:[]} is stored unmarked and its row's spec reads it empty");
    cJSON_Delete(rec);
  }
  fx_reset();
  fx_add("hegemony/prefixes", 200, "{\"count\":1,\"next\":null,\"results\":"
         "[{\"prefix\":\"203.0.113.0/24\",\"asn\":2497,\"hege\":0.9}]}");
  rc = run_source("IHR_HEGEMONY_PREFIXES", "320193");
  {
    const hp_source *ihr = hp_spec_get("IHR_HEGEMONY_PREFIXES");
    cJSON *rec = g_ncap >= 1 ? cJSON_Parse(g_cap[0].props) : NULL;
    ok(rc == 0 && g_ncap >= 1 && ihr && rec && !hp_outcome_when_match(ihr->outcome_when, rec),
       "37h: an IHR answer with prefixes matches no declaration");
    cJSON_Delete(rec);
  }
  /* 37i. total_path: CKAN's datastore_search states the table size at
   * result.total, which the shared reader does not know. 228 rows read one
   * limit=32000 request; a table past that was cut in silence. */
  fx_reset();
  fx_add("/tp", 200, "{\"success\":true,\"result\":{\"total\":40000,\"records\":["
                     "{\"_id\":1,\"name\":\"a\"},{\"_id\":2,\"name\":\"b\"}]}}");
  rc = run_source("T_TOTALPATH", "");
  {
    int recs = 0, notice = 0;
    for (int i = 0; i < g_ncap; i++) {
      if (!strcmp(g_cap[i].rtype, "collector-truncation-notice")) {
        notice++;
        ok(strstr(g_cap[i].props, "40000") != NULL, "37i: the notice states the upstream's 40000");
      } else recs++;
    }
    ok(rc == 0 && recs == 2 && notice == 1,
       "37i: result.total above the records fetched files a truncation notice");
  }
  fx_reset();
  fx_add("/tp", 200, "{\"success\":true,\"result\":{\"total\":2,\"records\":["
                     "{\"_id\":1,\"name\":\"a\"},{\"_id\":2,\"name\":\"b\"}]}}");
  rc = run_source("T_TOTALPATH", "");
  ok(rc == 0 && g_ncap == 2, "37i: result.total equal to what was fetched: no notice");

  /* 37j. A one-request row whose answer is exactly its URL's size parameter,
   * with no stated total (KKJ caps Count at 1,000 and honours no offset). */
  fx_reset();
  fx_add("/pf", 200, "{\"items\":[{\"id\":\"1\",\"name\":\"a\"},{\"id\":\"2\",\"name\":\"b\"}]}");
  rc = run_source("T_PAGEFULL", "");
  {
    int notice = 0;
    for (int i = 0; i < g_ncap; i++)
      if (!strcmp(g_cap[i].rtype, "collector-truncation-notice")) {
        notice++;
        ok(strstr(g_cap[i].title, "exactly the 2") != NULL, "37j: the notice says the page came back exactly full");
      }
    ok(rc == 0 && g_ncap == 3 && notice == 1,
       "37j: a reply exactly as full as Count= with no total is disclosed");
  }
  fx_reset();
  fx_add("/pf", 200, "{\"items\":[{\"id\":\"1\",\"name\":\"a\"}]}");
  rc = run_source("T_PAGEFULL", "");
  ok(rc == 0 && g_ncap == 1, "37j: a reply short of Count= is whole: no notice");

  char ow_why[160];
  ok(hp_outcome_when_check("count=0:empty", ow_why, sizeof ow_why) &&
     !hp_outcome_when_check("count=0:none", ow_why, sizeof ow_why),
     "37h: hp_outcome_when_check accepts the three outcomes only");

  /* 37d. Records that point at the SAME detail record share one hop: the
   * second merges the first's fields from this run's cache and spends no
   * request and no budget (DHS: thousands of data points per indicator). */
  fx_reset();
  fx_add("/cdd/r2", 200, "{\"owner\":\"Bo\"}");
  fx_add("/cdd/r1", 200, "{\"owner\":\"Al\"}");
  fx_add("/cd.csv", 200, "id,name\nr1,one\nr1,again\nr2,two\n");
  rc = run_source("T_CSV_DEEP", "");
  ok(rc == 0 && cap_count("t-csvdeep", NULL) == 3 && g_ncalls == 3,
     "37d: two records naming one detail make ONE hop between them (1 list + 2 hops)");
  ok(g_ncap == 3 && strstr(g_cap[0].props, "\"detail.owner\":\"Al\"") &&
     strstr(g_cap[1].props, "\"detail.owner\":\"Al\"") &&
     strstr(g_cap[1].props, "\"detail_url\"") &&
     strstr(g_cap[2].props, "\"detail.owner\":\"Bo\"") &&
     !strstr(g_cap[1].props, "_detail_pending"),
     "37d: the cached record carries the same merged fields, nothing stamped pending");

  /* 38. The TIME budget: 3 records, 600 ms per request, a 1 s clock armed at
   * the first hop. Hops 1 and 2 start inside it, the third does not. */
  setenv("JO_HP_DETAIL_SEC", "1", 1);
  fx_reset();
  fx_add("/td/", 200, "{\"ok\":1}");
  fx_add("/tl", 200, "{\"items\":[{\"name\":\"a\",\"num\":\"1\"},"
         "{\"name\":\"b\",\"num\":\"2\"},{\"name\":\"c\",\"num\":\"3\"}]}");
  g_fx_delay_ms = 600;
  rc = run_source("T_DEEP_TIME", "");
  g_fx_delay_ms = 0;
  unsetenv("JO_HP_DETAIL_SEC");
  {
    const cap *tn = NULL;
    int notes = cap_count("collector-truncation-notice", &tn);
    ok(rc == 0 && cap_count("t-deeptime", NULL) == 3 && g_ncalls == 3,
       "38: the clock stops the hops (list + 2 detail requests, not 3)");
    ok(notes == 1 && tn && strstr(tn->props, "\"detail_budget_hit\":\"time\"") &&
       strstr(tn->props, "\"detail_pending\":1"),
       "38: and the notice says the TIME budget bit, with 1 pending");
  }

  /* Two transactions of the SAME activity, differing only in later parts of the
   * composite, and with two dimensions absent on each. They must not collapse:
   * `aid` is shared, so anything that keys on the first present part alone
   * stores one row and reports two. */
  fx_reset();
  fx_add("/wide", 200,
    "{\"rows\":[{\"title\":\"t1\",\"aid\":\"XM-DAC-1\",\"trans_id\":\"a\","
    "\"trans_day\":\"2026-01-04\",\"trans_value\":100,\"trans_code\":\"D\","
    "\"trans_country\":\"GH\"},"
    "{\"title\":\"t2\",\"aid\":\"XM-DAC-1\",\"trans_id\":\"b\","
    "\"trans_day\":\"2026-02-09\",\"trans_value\":250,\"trans_code\":\"D\","
    "\"trans_country\":\"GH\"}]}");
  rc = run_source("T_IDKEYS_WIDE", "");
  ok(rc == 0 && g_ncap == 2, "wide composite emits both transactions of one activity");
  ok(strcmp(g_cap[0].key, g_cap[1].key) != 0,
     "a shared `aid` does not collapse them — later composite parts separate the rows");
  ok(strstr(g_cap[0].key, "XM-DAC-1") != NULL && strstr(g_cap[0].key, "2026-01-04") != NULL,
     "absent parts do not truncate the key: parts after the holes still reach it");

  /* `array_path = "."` is the document root. Two packages at the root, one of
   * them carrying three releases, so the nested array (3) outnumbers the root
   * (2) and discovery prefers it. That is the hex.pm shape: on a 60-page walk
   * the engine mined `[33].releases` on 34 pages and emitted 9,643 records
   * where the pages held 6,000 (measured 2026-10-04). Both halves are pinned
   * — the hijack, so the reason the "." exists stays legible, and the fix. */
  fx_reset();
  fx_add("/rootarr", 200,
    "[{\"name\":\"alpha\",\"releases\":[{\"version\":\"1\"},{\"version\":\"2\"},"
    "{\"version\":\"3\"}]},"
    "{\"name\":\"beta\",\"releases\":[{\"version\":\"9\"}]}]");
  rc = run_source("T_ROOTARR_AUTO", "");
  int rootarr_recs = 0, rootarr_named = 0, rootarr_notice = 0;
  for (int i = 0; i < g_ncap; i++) {
    if (!strcmp(g_cap[i].rtype, "t-root")) {
      rootarr_recs++;
      if (strstr(g_cap[i].key, "alpha") || strstr(g_cap[i].key, "beta"))
        rootarr_named++;
    } else if (strstr(g_cap[i].key, "shape:densest-array-fallback")) {
      rootarr_notice++;
    }
  }
  ok(rc == 0 && rootarr_recs == 3 && rootarr_named == 0,
     "without array_path, discovery mines the longer NESTED array (3 releases, not 2 packages)");
  ok(rootarr_notice == 1,
     "and says so: the densest-array fallback is stamped as a shape notice, not silent");
  fx_reset();
  fx_add("/rootarr", 200,
    "[{\"name\":\"alpha\",\"releases\":[{\"version\":\"1\"},{\"version\":\"2\"},"
    "{\"version\":\"3\"}]},"
    "{\"name\":\"beta\",\"releases\":[{\"version\":\"9\"}]}]");
  rc = run_source("T_ROOTARR_DOT", "");
  ok(rc == 0 && g_ncap == 2,
     "array_path=\".\" takes the ROOT array — one record per package");
  ok(g_ncap == 2 && strstr(g_cap[0].key, "alpha") != NULL &&
     strstr(g_cap[1].key, "beta") != NULL,
     "and the root records key on their own fields, so id_keys resolves");

  /* NDJSON: three record lines, one blank line, one line that is not JSON and
   * one bare scalar. The three records must emit, the blank must not count at
   * all, and the unreadable line must be DISCLOSED rather than skipped —
   * silently dropping it is what would make a half-broken feed look whole. */
  fx_reset();
  fx_add("/ndjson", 200,
    "{\"Path\":\"golang.org/x/text\",\"Version\":\"v0.3.0\"}\n"
    "\n"
    "{\"Path\":\"golang.org/x/text\",\"Version\":\"v0.4.0\"}\n"
    "{\"Path\":\"github.com/a/b\",\"Version\":\"v1.0.0\"} oops not json\n"
    "42\n"
    "{\"Path\":\"github.com/a/b\",\"Version\":\"v1.0.0\"}\n");
  rc = run_source("T_NDJSON", "");
  int nd_recs = 0, nd_note = 0;
  for (int i = 0; i < g_ncap; i++) {
    if (!strcmp(g_cap[i].rtype, "t-nd")) nd_recs++;
    else if (strstr(g_cap[i].key, "truncation:")) nd_note++;
  }
  ok(rc == 0 && nd_recs == 3,
     "ndjson emits one record per JSON line (a blank line is not a record)");
  ok(g_ncap >= 3 && strstr(g_cap[0].key, "golang.org/x/text") != NULL &&
     strstr(g_cap[0].key, "v0.3.0") != NULL,
     "and the composite id_keys resolves against the per-line objects");
  ok(nd_recs == 3 && strcmp(g_cap[0].key, g_cap[1].key) != 0,
     "two versions of one module do not collapse onto each other");
  ok(nd_note == 1,
     "an unreadable line is disclosed as a truncation notice, not skipped");

  /* `$last` cursor. Page 1 ends at ts2; the engine must ask for since=ts2 and
   * then stop when the page it gets back holds nothing new. */
  fx_reset();
  /* Fixtures match by strstr in insertion order, so the specific cursors must
   * be registered BEFORE the bare path — "/ndpage" is a substring of every
   * one of these URLs and would otherwise answer all three pages with page 1,
   * which is what the engine's own repeated-page detector then reports. */
  fx_add("/ndpage?since=ts3", 200, "\n");
  fx_add("/ndpage?since=ts2", 200,
    "{\"Path\":\"m/three\",\"Version\":\"v1\",\"Timestamp\":\"ts3\"}\n");
  fx_add("/ndpage", 200,
    "{\"Path\":\"m/one\",\"Version\":\"v1\",\"Timestamp\":\"ts1\"}\n"
    "{\"Path\":\"m/two\",\"Version\":\"v1\",\"Timestamp\":\"ts2\"}\n");
  rc = run_source("T_NDJSON_LASTCURSOR", "");
  int ndp = 0;
  for (int i = 0; i < g_ncap; i++) if (!strcmp(g_cap[i].rtype, "t-nd")) ndp++;
  ok(rc == 0 && ndp == 3,
     "$last.Timestamp walks the feed: page 1's last record supplies page 2's cursor");

  /* {ago:N}. The URL must carry a real instant, not the literal token — an
   * unknown token is left verbatim by design, so "left verbatim" is exactly
   * the failure this pins. */
  fx_reset();
  fx_add("/ago?since=20", 200, "{\"Path\":\"m/ago\"}\n");
  rc = run_source("T_AGO", "");
  ok(rc == 0 && strstr(g_last_url, "{ago:") == NULL,
     "{ago:N} is expanded, not passed through as a literal token");
  ok(strstr(g_last_url, "since=20") != NULL && strstr(g_last_url, "Z") != NULL,
     "and expands to an RFC 3339 UTC instant");

  /* {epoch…}: the URL carries two real epoch instants exactly one day apart,
   * from the run's one `now`, and a milliseconds instant six hours back. */
  fx_reset();
  fx_add("/epoch?from=", 200, "[{\"name\":\"e1\"}]");
  rc = run_source("T_EPOCH", "");
  {
    long long from = -1, until = -1, ms = -1;
    const char *f = strstr(g_last_url, "from="), *u = strstr(g_last_url, "until="),
               *m = strstr(g_last_url, "ms=");
    if (f) from = atoll(f + 5);
    if (u) until = atoll(u + 6);
    if (m) ms = atoll(m + 3);
    long long now = (long long)time(NULL);
    ok(rc == 0 && strstr(g_last_url, "{epoch") == NULL,
       "{epoch…} is expanded, not passed through as a literal token");
    ok(until > 1700000000LL && until <= now && now - until < 600 && until - from == 86400,
       "{epoch-1d}&{epoch}: epoch seconds, now and exactly one day before");
    ok(ms == (until - 21600) * 1000LL, "{epoch-6h:ms}: milliseconds, six hours back, same now");
    int ne = 0;
    for (int i = 0; i < g_ncap; i++) if (!strcmp(g_cap[i].rtype, "t-epoch")) ne++;
    ok(ne == 1, "and the row fetches and emits");
  }

  /* A refused fetch and an unparseable body both stored NOTHING before this —
   * identical in the database to a source that ran and found nothing. Measured
   * on nine live rows: eight il-knesset-* 303ing to an HTML maintenance page
   * and us-courtlistener answering 429. */
  fx_reset();
  fx_add("/refused", 429, "slow down");
  rc = run_source("T_REFUSED", "");
  int ff = 0, ff429 = 0;
  for (int i = 0; i < g_ncap; i++)
    if (!strcmp(g_cap[i].rtype, "collector-fetch-failure")) {
      ff++;
      if (strstr(g_cap[i].props, "\"http_status\":429")) ff429++;
      if (strstr(g_cap[i].props, "hostgate")) ff429++;   /* the 429 remedy */
    }
  ok(rc == 0 && ff == 1,
     "a refused fetch stores one collector-fetch-failure record, not silence");
  ok(ff429 == 2,
     "and it names the status and the remedy for it (per-host gap)");

  fx_reset();
  fx_add("/htmlbody", 200, "<!DOCTYPE html><html>maintenance</html>");
  rc = run_source("T_UNPARSED", "");
  int up = 0, up200 = 0;
  for (int i = 0; i < g_ncap; i++)
    if (!strcmp(g_cap[i].rtype, "collector-fetch-failure")) {
      up++;
      if (strstr(g_cap[i].props, "\"http_status\":200") &&
          strstr(g_cap[i].props, "\"body_parsed\":false")) up200++;
    }
  ok(rc == 0 && up == 1 && up200 == 1,
     "a 200 that does not parse is disclosed too, as 200 with body_parsed false");

  /* And it must NOT fire when the run worked: a notice on every healthy run is
   * how a notice stops being read. */
  fx_reset();
  fx_add("/rootarr", 200, "[{\"name\":\"alpha\"}]");
  rc = run_source("T_ROOTARR_DOT", "");
  int none = 0;
  for (int i = 0; i < g_ncap; i++)
    if (!strcmp(g_cap[i].rtype, "collector-fetch-failure")) none++;
  ok(rc == 0 && none == 0,
     "and a run that stored records files no fetch-failure notice");
  /* 36. hp_xml_flatten drops nothing without saying so.
   *
   *     It returned at depth 4 and at 400 fields with no stamp, dropped any
   *     value of 4 KB or more, dropped every REPEATED child (its key already
   *     existed — the second <dc:subject>, the second <author> and all its
   *     fields), and dropped an element's own text when it also had children.
   *     Self-closing records were skipped uncounted, and a text-only record
   *     flattened to nothing. */
  {
    /* (a) depth 7 is kept whole, and the record is not stamped. */
    fx_reset();
    fx_add("/xf.xml", 200,
      "<list><rec><id>D7</id><title>deep</title>"
      "<a><b><c><d><e><f><g>leaf</g></f></e></d></c></b></a></rec></list>");
    rc = run_source("T_XML_FLAT", "");
    ok(rc == 0 && g_ncap == 1 && strstr(g_full[0], "\"a.b.c.d.e.f.g\":\"leaf\"") &&
       !strstr(g_full[0], "_fields_dropped"),
       "36a: a field seven elements deep is flattened, not dropped");

    /* (b) past the recursion guard: stamped, with the count of elements kept out. */
    {
      char *x = malloc(4096);
      size_t w = 0;
      w += (size_t)snprintf(x + w, 4096 - w, "<list><rec><id>D40</id><title>deeper</title>");
      for (int i = 0; i < 40; i++) w += (size_t)snprintf(x + w, 4096 - w, "<n%d>", i);
      w += (size_t)snprintf(x + w, 4096 - w, "v");
      for (int i = 39; i >= 0; i--) w += (size_t)snprintf(x + w, 4096 - w, "</n%d>", i);
      snprintf(x + w, 4096 - w, "</rec></list>");
      fx_reset();
      fx_add("/xf.xml", 200, x);
      rc = run_source("T_XML_FLAT", "");
      /* depth 0 is n0, so n0..n32 are walked and n33..n39 (7 elements) are
       * stored whole as markup — they used to be dropped and counted. */
      ok(rc == 0 && g_ncap == 1 &&
         strstr(g_full[0], "n31.n32.#xml\":\"<n33><n34><n35><n36><n37><n38><n39>v</n39>") &&
         !strstr(g_full[0], "_fields_dropped"),
         "36b: past the recursion bound the subtree's markup is stored whole, nothing dropped");
      free(x);
    }

    /* (c) 500 fields are all kept; 2,100 keep 2,048 and stamp the other 52. */
    for (int pass = 0; pass < 2; pass++) {
      int nf = pass ? 2098 : 498;            /* + id + title */
      size_t cap = (size_t)nf * 40 + 256;
      char *x = malloc(cap);
      size_t w = 0;
      w += (size_t)snprintf(x + w, cap - w, "<list><rec><id>W</id><title>wide</title>");
      for (int i = 0; i < nf; i++) w += (size_t)snprintf(x + w, cap - w, "<f%d>v%d</f%d>", i, i, i);
      /* The old bound was tested on ENTRY to each nested element, so a flat
       * run of leaves passed it and the first CONTAINER after field 400 —
       * with everything in it — was what vanished. */
      if (!pass) w += (size_t)snprintf(x + w, cap - w, "<z><y>tail</y></z>");
      snprintf(x + w, cap - w, "</rec></list>");
      fx_reset();
      fx_add("/xf.xml", 200, x);
      rc = run_source("T_XML_FLAT", "");
      if (!pass)
        ok(rc == 0 && g_ncap == 1 && strstr(g_full[0], "\"f497\":\"v497\"") &&
           strstr(g_full[0], "\"z.y\":\"tail\"") && !strstr(g_full[0], "_fields_dropped"),
           "36c: 500 fields and a container after them are all flattened (the old bound was 400, unstamped)");
      else
        ok(rc == 0 && g_ncap == 1 && strstr(g_full[0], "\"f2045\":\"v2045\"") &&
           strstr(g_full[0], "\"f2097\":\"v2097\"") && !strstr(g_full[0], "_fields_dropped"),
           "36c: 2,100 fields are all kept (the bound was 2,048 until 2026-12-06)");
      free(x);
    }

    /* (d) repeats are indexed, not dropped; the first keeps the plain key. */
    fx_reset();
    fx_add("/xf.xml", 200,
      "<list><rec><id>R1</id><title>repeats</title>"
      "<subject>alpha</subject><subject>beta</subject><subject>gamma</subject>"
      "<author id=\"a1\"><name>Xu</name></author>"
      "<author id=\"a2\"><name>Yamada</name><aff>Kyoto</aff></author></rec></list>");
    rc = run_source("T_XML_FLAT", "");
    ok(rc == 0 && g_ncap == 1 &&
       strstr(g_full[0], "\"subject\":\"alpha\"") && strstr(g_full[0], "\"subject.1\":\"beta\"") &&
       strstr(g_full[0], "\"subject.2\":\"gamma\"") &&
       strstr(g_full[0], "\"author.name\":\"Xu\"") && strstr(g_full[0], "\"author.@id\":\"a1\"") &&
       strstr(g_full[0], "\"author.1.name\":\"Yamada\"") &&
       strstr(g_full[0], "\"author.1.aff\":\"Kyoto\"") && strstr(g_full[0], "\"author.1.@id\":\"a2\"") &&
       !strstr(g_full[0], "_fields_dropped"),
       "36d: a repeated child is indexed (name.1, name.2) and none of its fields is lost");

    /* (e) a value of 4 KB or more is kept whole. */
    {
      char *x = malloc(6000);
      size_t w = (size_t)snprintf(x, 6000, "<list><rec><id>L1</id><title>long</title><abstract>");
      for (int i = 0; i < 5000; i++) x[w++] = (char)('a' + i % 26);
      snprintf(x + w, 6000 - w, "</abstract></rec></list>");
      fx_reset();
      fx_add("/xf.xml", 200, x);
      rc = run_source("T_XML_FLAT", "");
      const char *ab = strstr(g_full[0] ? g_full[0] : "", "\"abstract\":\"");
      const char *q = ab ? strchr(ab + 12, '"') : NULL;
      ok(rc == 0 && g_ncap == 1 && ab && q && q - (ab + 12) == 5000,
         "36e: a 5,000-byte value is flattened whole (it was dropped at 4,096)");
      free(x);
    }

    /* (f) an element's own text beside its children is kept as <key>.#text. */
    fx_reset();
    fx_add("/xf.xml", 200,
      "<list><rec><id>M1</id><title>mixed</title>"
      "<desc>Hello <b>world</b> again</desc></rec></list>");
    rc = run_source("T_XML_FLAT", "");
    ok(rc == 0 && g_ncap == 1 && strstr(g_full[0], "\"desc.#text\":\"Hello again\"") &&
       strstr(g_full[0], "\"desc.b\":\"world\""),
       "36f: mixed content keeps the element's own text and its child's");

    /* (g) a self-closing record is a record when it carries attributes, an
     *     empty slot (counted) when it carries none. */
    fx_reset();
    fx_add("/rows.xml", 200,
      "<rows><row id=\"1\" name=\"one\"/><row id=\"2\" name=\"two\"/><row/></rows>");
    rc = run_source("T_XML_ROWS", "");
    ok(rc == 0 && cap_count("t-xmlrow", NULL) == 2 &&
       !strcmp(g_cap[0].title, "one") && !strcmp(g_cap[1].title, "two"),
       "36g: attribute-only self-closing records are emitted, not skipped");

    /* (h) a record element that holds only text is a record. */
    fx_reset();
    fx_add("/str.xml", 200,
      "<ArrayOfString><string>alpha</string><string>beta</string></ArrayOfString>");
    rc = run_source("T_XML_STR", "");
    ok(rc == 0 && cap_count("t-xmlstr", NULL) == 2 &&
       strstr(g_full[0], "\"#text\":\"alpha\"") && strstr(g_full[1], "\"#text\":\"beta\""),
       "36h: a text-only record element is emitted with its text as #text");
  }

  /* 37. The strongest label for a link wins, not its first anchor's.
   *     Gifu Shimbun's list (JP25_JPMEDIA_GIFU_LIST) links every article from
   *     an icon (an <img alt="">) and then from its headline. The icon came
   *     first, borrowed the text BEFORE it — the previous card's timestamp —
   *     and the headline was discarded as a duplicate: `/articles/-/409812`
   *     was titled "9月26日 10:00", not "岐阜新聞・中学3年模試". */
  fx_reset();
  fx_add("/gifu", 200,
    "<div class=\"card\"><a href=\"/articles/-/774427\" class=\"icon\">"
    "<div class=\"c-icon\"><img src=\"data:image/gif;base64,R0\" alt=\"\"></div></a>"
    "<div class=\"body\"><a href=\"/articles/-/774427\" class=\"ttl\">大学の理系人材ニーズ高まる</a>"
    "<div class=\"meta\"><time>9月26日 10:00</time></div></div></div>"
    "<div class=\"card\"><a href=\"/articles/-/409812\" class=\"icon\">"
    "<div class=\"c-icon\"><img src=\"data:image/gif;base64,R0\" alt=\"\"></div></a>"
    "<div class=\"body\"><a href=\"/articles/-/409812\" class=\"ttl\">岐阜新聞・中学3年模試</a>"
    "</div></div>"
    "<div class=\"card\"><a href=\"/articles/-/1\"><img src=\"x.jpg\" alt=\"写真：一面\"></a>"
    "<a href=\"/articles/-/1\">一面の見出し</a></div>"
    "<div class=\"card\"><a href=\"/articles/-/2\"><img src=\"y.jpg\" alt=\"写真のみ\"></a></div>");
  rc = run_source("T_HTML_GIFU", "");
  ok(rc == 0 && cap_count("t-gifu", NULL) == 4,
     "37: every linked article is one record — none lost, none doubled");
  ok(g_ncap >= 4 && !strcmp(g_cap[0].title, "大学の理系人材ニーズ高まる") &&
     !strcmp(g_cap[1].title, "岐阜新聞・中学3年模試"),
     "37: the headline beats an icon's borrowed caption (was the previous card's date)");
  ok(g_ncap >= 4 && !strcmp(g_cap[2].title, "一面の見出し") &&
     strstr(g_cap[2].props, "\"other_labels.0\":\"写真：一面\""),
     "37: link text beats an image's alt text, and the alt is kept as an other label");
  ok(g_ncap >= 4 && !strstr(g_cap[1].props, "9月26日") && !strstr(g_cap[1].props, "other_labels"),
     "37: the borrowed caption that lost is not attached to the record");
  ok(g_ncap >= 4 && !strcmp(g_cap[3].title, "写真のみ"),
     "37: an image-only link keeps its alt text — a weak label is still a record");
  ok(g_ncap >= 4 && !strcmp(g_cap[1].link, "https://x.test/articles/-/409812"),
     "37: records keep first-appearance order and their resolved link");

  /* 38. hp_describe_json says what a row DECLARES, in words a client can show:
   * the mode and entity shape as names, the entity tokens the URL carries,
   * the kind (pivot: takes an entity, no interval), the paging strategy, and
   * whether a detail hop exists. An id this engine does not run is NULL, not
   * an empty object — a client must be able to tell "not hpengine" from
   * "hpengine with nothing declared". */
  {
    char *d = hp_describe_json("T_JSON");
    ok(d != NULL, "38: describe returns JSON for a registered row");
    ok(d && strstr(d, "\"mode\":\"json\""), "38: mode as a word");
    ok(d && strstr(d, "\"want\":\"any\""), "38: want as a word");
    ok(d && strstr(d, "\"kind\":\"pivot\""), "38: interval 0 + entity token = pivot");
    ok(d && strstr(d, "\"entity_tokens\":[\"{q}\",\"{qd}\"]"), "38: entity tokens listed once each");
    ok(d && strstr(d, "\"strategy\":\"single_request\""), "38: no paging declared = single_request");
    ok(d && strstr(d, "\"url\":\"https://x.test/s?q={q}&d={qd}\""), "38: url template verbatim");
    ok(d && strstr(d, "\"engine\":\"hpengine\""), "38: engine named");
    free(d);
    char *dd = hp_describe_json("T_DEEP");
    ok(dd && strstr(dd, "\"detail_hop\":{\"declared\":true"), "38: detail hop declared");
    free(dd);
    ok(hp_describe_json("NOT_A_ROW") == NULL, "38: unknown id is NULL, not {}");
    ok(hp_source_uses_entity("T_JSON") == 1 && hp_source_uses_entity("nope") == 0,
       "38: uses_entity is 1 for a {q} row and 0 for an unknown id");
    /* A cycling row has to describe itself as one: page_max is the size of a
     * SLICE there, not of what the row reads, and a client shown only the
     * number would describe a 5-million-item catalogue as 20 pages. */
    char *dr = hp_describe_json("T_RESUME");
    ok(dr && strstr(dr, "\"page_resume\":1") &&
       strstr(dr, "reads the collection over a cycle"),
       "38: a page_resume row says it reads over a cycle, not just page_max");
    free(dr);
    char *dn = hp_describe_json("T_PAGE_PARAM");
    ok(dn && !strstr(dn, "page_resume"),
       "38: and a row that does not cycle says nothing about it");
    free(dn);
  }

  /* 40. A collection larger than one run's page budget is read over a CYCLE.
   *     T_RESUME walks an offset parameter two pages a run over four pages of
   *     two records. Three runs should read 4, then 4, then find the end —
   *     and the third must CLEAR the position so the fourth starts over. */
  fx_reset();
  fx_add("offset=6", 200, "{\"items\":[{\"name\":\"g\",\"id\":\"7\"},{\"name\":\"h\",\"id\":\"8\"}]}");
  fx_add("offset=4", 200, "{\"items\":[{\"name\":\"e\",\"id\":\"5\"},{\"name\":\"f\",\"id\":\"6\"}]}");
  fx_add("offset=2", 200, "{\"items\":[{\"name\":\"c\",\"id\":\"3\"},{\"name\":\"d\",\"id\":\"4\"}]}");
  fx_add("/rz?all=1", 200, "{\"items\":[{\"name\":\"a\",\"id\":\"1\"},{\"name\":\"b\",\"id\":\"2\"}]}");
  rc = run_source_resume("T_RESUME", NULL, NULL);
  ok(rc == 0 && cap_count("t-page", NULL) == 4,
     "40: a cycling row reads its ceiling's worth on the first run");
  ok(g_res_set && strstr(g_res_out, "offset=4") != NULL,
     "40: and stores the page it did not reach");
  { const cap *nt = NULL;
    ok(cap_count("collector-truncation-notice", &nt) == 1 && nt &&
       strstr(nt->props, "\"reads_over_a_cycle\":true") != NULL &&
       strstr(nt->props, "\"resumed_this_run\":false") != NULL &&
       strstr(nt->props, "offset=4") != NULL,
       "40: the notice says it cycles, that this run did not resume, and where "
       "the next one starts");
    ok(nt && strstr(nt->title, "the next run continues the cycle") != NULL,
       "40: and the TITLE says so, not just the properties — \"used 4 of 4\" "
       "read alone is a ceiling nobody passes"); }

  /* 40-cancel. The watchdog's cancel (the scheduler's run window, 900 s by
   *   default) stops a walk mid-page. The run must store the page it was cut
   *   on, not clear the position: a collection too big for one window
   *   (JO40_CNMKT_CSRC_LICENSING_RESULTS, 43,170 records at 20 a page) would
   *   otherwise restart at page 1 every run and never reach its oldest
   *   records. The cut page is re-read, not skipped: the records after the cut
   *   on it were never emitted. */
  char keep40[1024];                     /* 40b continues from test 40's position */
  snprintf(keep40, sizeof keep40, "%s", g_res_out);
  g_cancel_after = 3;                    /* the first record of page 2 */
  rc = run_source_resume("T_RESUME", NULL, NULL);
  ok(rc == 0 && cap_count("t-page", NULL) == 3 && g_res_set &&
     strstr(g_res_out, "offset=2") != NULL,
     "40-cancel: a run cancelled on page 2 stores page 2, not an empty position");
  g_cancel_after = 0;
  { char cut[1024];
    snprintf(cut, sizeof cut, "%s", g_res_out);
    rc = run_source_resume("T_RESUME", NULL, cut);
    ok(rc == 0 && g_cap_ids_has("3") && g_cap_ids_has("4") && !g_cap_ids_has("1"),
       "40-cancel: the next run re-reads the cut page and goes on, not back to page 1"); }
  snprintf(g_res_out, sizeof g_res_out, "%s", keep40);

  /* 40b. The second run continues where the first stopped — and must not walk
   *      BACKWARDS, which is what resuming by URL alone does when the next
   *      page is computed from page_start rather than from the page fetched. */
  char saved[1024];
  snprintf(saved, sizeof saved, "%s", g_res_out);
  rc = run_source_resume("T_RESUME", NULL, saved);
  ok(rc == 0 && cap_count("t-page", NULL) == 4,
     "40b: the next run reads the next slice");
  ok(g_cap_ids_has("5") && g_cap_ids_has("8") &&
     !g_cap_ids_has("1") && !g_cap_ids_has("3"),
     "40b: records 5-8, not 1-4 again and not 3-6 going backwards");
  ok(g_res_set && strstr(g_res_out, "offset=8") != NULL,
     "40b: and stores the page after the slice it read — it stopped at its own "
     "ceiling, and cannot know the collection ends there without asking");

  /* 40b-ii. The run that ASKS finds the end: an empty page is the upstream
   *         saying so, and the position is CLEARED, which is what makes this a
   *         cycle rather than a walk that parks at the end forever. */
  /* Re-registered in specificity order: the matcher takes the FIRST fixture
   * whose string appears in the URL, and "/rz?all=1" appears in every one of
   * them — so the catch-all has to come last or it answers for offset=8 with
   * page 1's body. */
  fx_reset();
  fx_add("offset=8", 200, "{\"items\":[]}");
  fx_add("offset=6", 200, "{\"items\":[{\"name\":\"g\",\"id\":\"7\"},{\"name\":\"h\",\"id\":\"8\"}]}");
  fx_add("offset=4", 200, "{\"items\":[{\"name\":\"e\",\"id\":\"5\"},{\"name\":\"f\",\"id\":\"6\"}]}");
  fx_add("offset=2", 200, "{\"items\":[{\"name\":\"c\",\"id\":\"3\"},{\"name\":\"d\",\"id\":\"4\"}]}");
  fx_add("/rz?all=1", 200, "{\"items\":[{\"name\":\"a\",\"id\":\"1\"},{\"name\":\"b\",\"id\":\"2\"}]}");
  snprintf(saved, sizeof saved, "%s", g_res_out);
  rc = run_source_resume("T_RESUME", NULL, saved);
  ok(rc == 0 && cap_count("t-page", NULL) == 0 && g_res_set && g_res_out[0] == 0,
     "40b-ii: the run that reaches the end stores nothing, so the next starts "
     "the cycle over");

  /* 40b-iii. A page that FAILS also clears the position — bookmarking a page
   *          that answered 400 would retry that one page forever — but the
   *          notice must not then claim the cycle completed. ENA answers 400 to
   *          `offset=1000`, so that row reads 1,000 of millions every run; a
   *          disclosure that reported a tidy completion for it would be false. */
  fx_reset();
  fx_add("offset=2", 400, NULL);
  fx_add("/rz?all=1", 200, "{\"items\":[{\"name\":\"a\",\"id\":\"1\"},{\"name\":\"b\",\"id\":\"2\"}]}");
  rc = run_source_resume("T_RESUME", NULL, NULL);
  { const cap *nt = NULL;
    ok(rc == 0 && g_res_set && g_res_out[0] == 0,
       "40b-iii: a failed page clears the position rather than bookmarking a "
       "page that is refused");
    ok(cap_count("collector-truncation-notice", &nt) == 1 && nt &&
       strstr(nt->props, "\"failed_page_status\":400") != NULL &&
       strstr(nt->props, "NOT advanced") != NULL &&
       strstr(nt->props, "completed the cycle") == NULL,
       "40b-iii: and the notice says the position was not advanced, NOT that "
       "the cycle completed"); }

  /* 40c. A row whose URL carries a date token must not cycle: the stored URL
   *      would pin one day forever. Refused, and nothing is stored. */
  fx_reset();
  fx_add("/rd?day=", 200, "{\"items\":[{\"name\":\"a\",\"id\":\"1\"},{\"name\":\"b\",\"id\":\"2\"}]}");
  rc = run_source_resume("T_RESUME_DATED", NULL, NULL);
  ok(rc == 0 && !g_res_set,
     "40c: a {date…} row is refused the cycle and stores no position");

  /* 40d. A stored position on a DIFFERENT host is dropped, not followed: a
   *      reading position moves us through a collection, never to another
   *      server. */
  fx_reset();
  fx_add("offset=2", 200, "{\"items\":[{\"name\":\"c\",\"id\":\"3\"},{\"name\":\"d\",\"id\":\"4\"}]}");
  fx_add("/rz?all=1", 200, "{\"items\":[{\"name\":\"a\",\"id\":\"1\"},{\"name\":\"b\",\"id\":\"2\"}]}");
  rc = run_source_resume("T_RESUME", NULL, "https://evil.test/rz?all=1&offset=4");
  ok(rc == 0 && g_cap_ids_has("1"),
     "40d: a position on another host is dropped and the run starts from the "
     "row's own URL");
  ok(strstr(g_last_url, "evil.test") == NULL,
     "40d: and that host is never requested");

  /* 40e. An ENTITY run ignores the position entirely: "what do we have on X"
   *      answers from the start of X's results, not from page 37. */
  rc = run_source_resume("T_RESUME", "somebody", saved);
  ok(rc == 0 && g_cap_ids_has("1") && !g_res_set,
     "40e: an entity run neither resumes nor stores a position");

  /* ── 41. A COLLECTION SLICED BY DATE, not by pages (window_days).
   *
   * page_resume needs the upstream to page. EBI's ENA portal API does not: it
   * answers {"message":"Unsupported param offset"} with HTTP 400 to any
   * offset, so ENA_PATHOGEN_SARSCOV2_RUNS read 1,000 records of 7,556,500 and
   * then — a failed page storing no position, correctly — read the same 1,000
   * on every run for ever at rc=0. What that endpoint does honour is a date
   * predicate, so the slice is a date window and the cycle walks it forward. */
  fx_reset();
  fx_add("/wz?from=", 200,
         "{\"items\":[{\"name\":\"a\",\"id\":\"1\"},{\"name\":\"b\",\"id\":\"2\"}]}");
  rc = run_source_resume("T_WINDOW", NULL, NULL);
  ok(rc == 0 && strstr(g_last_url, "from=2020-01-01") != NULL &&
     strstr(g_last_url, "to=2020-01-07") != NULL,
     "41: a window row with no stored position starts at window_from, one "
     "window_days wide");
  ok(g_res_set && strcmp(g_res_out, "w=2020-01-08") == 0,
     "41: and stores the NEXT window's start, not a URL");
  /* The shortfall none of the six truncation triggers can see: the walk ended
   * cleanly, every page was served, and what was not read is the rest of the
   * collection OUTSIDE the window. Without this a row reading 0.08% of its
   * upstream files nothing at all and looks finished. */
  { const cap *nt = NULL;
    ok(cap_count("collector-truncation-notice", &nt) == 1 && nt &&
       strstr(nt->props, "\"cycle_axis\":\"date window\"") != NULL &&
       strstr(nt->props, "\"window_start\":\"2020-01-01\"") != NULL &&
       strstr(nt->props, "\"window_end\":\"2020-01-07\"") != NULL &&
       strstr(nt->props, "\"next_run_window_start\":\"2020-01-08\"") != NULL &&
       strstr(nt->props, "\"window_caught_up\":false") != NULL,
       "41: and discloses the window it read and the one coming next"); }

  /* 41b. The walk goes FORWARD. A backward walk from today would not see a
   *      record published this morning until it had finished the history — a
   *      year of daily runs for ENA — which is the same mistake as cycling a
   *      newest-first collection. */
  snprintf(saved, sizeof saved, "%s", g_res_out);
  rc = run_source_resume("T_WINDOW", NULL, saved);
  ok(rc == 0 && strstr(g_last_url, "from=2020-01-08") != NULL &&
     strstr(g_last_url, "to=2020-01-14") != NULL &&
     g_res_set && strcmp(g_res_out, "w=2020-01-15") == 0,
     "41b: the next run reads the window AFTER the one stored, moving forward");

  /* 41b-ii. An EMPTY window still advances. A window that holds no records is
   *         a fact about those dates, not a failure, and re-reading it would
   *         stall the cycle on the first quiet week of the history. */
  fx_reset();
  fx_add("/wz?from=", 200, "{\"items\":[]}");
  rc = run_source_resume("T_WINDOW", NULL, "w=2020-02-05");
  ok(rc == 0 && g_res_set && strcmp(g_res_out, "w=2020-02-12") == 0,
     "41b-ii: an empty window advances the cycle rather than stalling it");

  /* 41b-iv. A window that was NOT SERVED does not advance. Advancing past a
   *          window we were refused would drop its records permanently —
   *          nothing ever comes back for them — whereas re-reading a window we
   *          already have is cheap and self-healing. This is the opposite
   *          choice from a failed PAGE, which clears its position, and the
   *          difference is that a page can be reached again from the start of
   *          the same collection while a skipped window cannot. */
  fx_reset();
  fx_add("/wz?from=", 500, NULL);
  rc = run_source_resume("T_WINDOW", NULL, "w=2020-03-04");
  ok(g_res_set && strcmp(g_res_out, "w=2020-03-04") == 0,
     "41b-iv: a window that was not served is re-read, not skipped");

  /* 41c. The tokens render through strftime, so an upstream wanting 20200101
   *      gets it; and with no window_from the row is a live tail that starts
   *      at the trailing window. */
  fx_reset();
  fx_add("/wt?d=", 200,
         "{\"items\":[{\"name\":\"a\",\"id\":\"1\"}]}");
  rc = run_source_resume("T_WINDOW_TAIL", NULL, NULL);
  {
    char lo[16], hi[16], want[64];
    long today = datetok_day_of(0, 0);
    datetok_iso_from_day(today - 2, lo, sizeof lo);   /* window_days = 3 */
    datetok_iso_from_day(today, hi, sizeof hi);
    snprintf(want, sizeof want, "d=%.4s%.2s%.2s-%.4s%.2s%.2s",
             lo, lo + 5, lo + 8, hi, hi + 5, hi + 8);
    ok(rc == 0 && strstr(g_last_url, want) != NULL,
       "41c: {wstart:%Y%m%d}/{wend:%Y%m%d} render through strftime, and a row "
       "with no window_from starts at the trailing window");
  }

  /* 41d. A CAUGHT-UP row pins itself to the trailing window: the stored
   *      position stops advancing and every later run reads the live tail.
   *      That is what makes one row both the backfill and the live feed, and
   *      it is why the walk goes forward. A stored position in the FUTURE is
   *      clamped to the tail rather than followed. */
  {
    char tok[32], lo[16];
    long today = datetok_day_of(0, 0);
    datetok_iso_from_day(today + 400, lo, sizeof lo);
    snprintf(tok, sizeof tok, "w=%s", lo);
    fx_reset();
    fx_add("/wt?d=", 200, "{\"items\":[{\"name\":\"a\",\"id\":\"1\"}]}");
    rc = run_source_resume("T_WINDOW_TAIL", NULL, tok);
    /* What it READS is the trailing window; what it STORES is today (41d-iii
     * below says why that is not the tail's own start, as it used to be). */
    char tail[16], hi[16], want[32], wurl[64];
    datetok_iso_from_day(today - 2, tail, sizeof tail);
    datetok_iso_from_day(today, hi, sizeof hi);
    snprintf(wurl, sizeof wurl, "d=%.4s%.2s%.2s-%.4s%.2s%.2s",
             tail, tail + 5, tail + 8, hi, hi + 5, hi + 8);
    snprintf(want, sizeof want, "w=%s", hi);
    ok(rc == 0 && strstr(g_last_url, wurl) != NULL &&
       g_res_set && strcmp(g_res_out, want) == 0,
       "41d: a caught-up row pins to the trailing window and stays there");

    /* 41d-iii. THE NEXT DAY's first run reads the window ending TODAY. The
     *          stored position used to be clamped to the run's own tail, which
     *          is a day behind by the next morning — and on a row with a
     *          window_from (so the floor does not lift it) that run re-read
     *          yesterday's window: a daily row never saw the current day.
     *          A caught-up run now stores its own TODAY; fed yesterday's such
     *          token, this run must land on today's tail. */
    char d6[16], d1[16], d7[16];
    datetok_iso_from_day(today - 6, d6, sizeof d6);   /* T_WINDOW: 7 days */
    datetok_iso_from_day(today - 1, d1, sizeof d1);
    datetok_iso_from_day(today - 7, d7, sizeof d7);
    snprintf(tok, sizeof tok, "w=%s", d6);            /* at the tail */
    fx_reset();
    fx_add("/wz?from=", 200, "{\"items\":[{\"name\":\"a\",\"id\":\"1\"}]}");
    rc = run_source_resume("T_WINDOW", NULL, tok);
    ok(rc == 0 && g_res_set && strcmp(g_res_out, want) == 0,
       "41d-iii: a caught-up run stores TODAY, not its own tail's start");
    snprintf(tok, sizeof tok, "w=%s", d1);            /* yesterday's "today" */
    snprintf(wurl, sizeof wurl, "from=%s&to=%s", d6, hi);
    fx_reset();
    fx_add("/wz?from=", 200, "{\"items\":[{\"name\":\"a\",\"id\":\"1\"}]}");
    rc = run_source_resume("T_WINDOW", NULL, tok);
    ok(rc == 0 && strstr(g_last_url, wurl) != NULL &&
       g_res_set && strcmp(g_res_out, want) == 0,
       "41d-iii: a caught-up row reads the window ending TODAY on the next day");

    /* 41d-iv. A position stored BEFORE that fix (yesterday's tail start) is
     *         still followed, not skipped: one lagging read, then caught up. */
    snprintf(tok, sizeof tok, "w=%s", d7);
    snprintf(wurl, sizeof wurl, "from=%s&to=%s", d7, d1);
    fx_reset();
    fx_add("/wz?from=", 200, "{\"items\":[{\"name\":\"a\",\"id\":\"1\"}]}");
    rc = run_source_resume("T_WINDOW", NULL, tok);
    ok(rc == 0 && strstr(g_last_url, wurl) != NULL &&
       g_res_set && strcmp(g_res_out, want) == 0,
       "41d-iv: a pre-fix stored tail is read once more, then stores today");

    /* 41d-v. NOT SERVED at the tail: the position does not move. */
    snprintf(tok, sizeof tok, "w=%s", d6);
    fx_reset();
    fx_add("/wz?from=", 500, NULL);
    rc = run_source_resume("T_WINDOW", NULL, tok);
    ok(g_res_set && strcmp(g_res_out, tok) == 0,
       "41d-v: an unserved trailing window is not advanced");
  }

  /* 41d-ii. A token the engine does not recognise is treated as ABSENT — the
   *         contract source.h documents — so a row moved from page_resume to
   *         window_days reads its old stored URL as "no position" and starts
   *         the window cycle at window_from rather than somewhere arbitrary. */
  fx_reset();
  fx_add("/wz?from=", 200,
         "{\"items\":[{\"name\":\"a\",\"id\":\"1\"}]}");
  rc = run_source_resume("T_WINDOW", NULL, "https://x.test/rz?all=1&offset=4");
  ok(rc == 0 && strstr(g_last_url, "from=2020-01-01") != NULL,
     "41d-ii: a page-resume URL left over on a window row is ignored, not "
     "parsed as a date");

  /* 41e. window_days with no {wstart}/{wend} token is REFUSED. Reading one
   *      window of a collection and looking complete is the invisible nothing
   *      this engine's disclosures exist to prevent — and the row must fall
   *      back to the paging it declares, not to nothing. */
  fx_reset();
  fx_add("offset=2", 200,
         "{\"items\":[{\"name\":\"c\",\"id\":\"3\"},{\"name\":\"d\",\"id\":\"4\"}]}");
  fx_add("/rz?all=1", 200,
         "{\"items\":[{\"name\":\"a\",\"id\":\"1\"},{\"name\":\"b\",\"id\":\"2\"}]}");
  rc = run_source_resume("T_WINDOW_NOTOK", NULL, NULL);
  ok(rc == 0 && g_cap_ids_has("1") && g_cap_ids_has("3") &&
     g_res_set && strstr(g_res_out, "offset=4") != NULL,
     "41e: window_days with no window token is ignored and page_resume still "
     "owns the position");

  /* 41f. An ENTITY run ignores the window, for the same reason it ignores a
   *      page position: "what do we have on X" must answer from the start of
   *      X's results. */
  fx_reset();
  fx_add("/wz?from=", 200, "{\"items\":[{\"name\":\"a\",\"id\":\"1\"}]}");
  rc = run_source_resume("T_WINDOW", "somebody", "w=2020-05-06");
  ok(rc == 0 && !g_res_set,
     "41f: an entity run neither reads nor stores a window position");

  /* 41g. The row DESCRIBES its window, so a source page does not report a
   *      cycling row as having no cycle at all. */
  {
    char *dw = hp_describe_json("T_WINDOW");
    ok(dw && strstr(dw, "\"window_days\":7") != NULL &&
       strstr(dw, "\"window_from\":\"2020-01-01\"") != NULL &&
       strstr(dw, "window_resume_note") != NULL,
       "41g: hp_describe_json reports the window cycle");
    free(dw);
  }

  /* 41h. A WINDOW THAT WAS TOO WIDE must not report itself as read in full.
   *      The window notice's reason said "read its window in full" from one
   *      condition only — that the row was behind — so an under-sized window
   *      whose overflow the upstream counted would have been reported as a
   *      tidy deferral. The difference matters because a DEFERRED record comes
   *      back on a later run and an OVERFLOWED one never does, and this is
   *      what lets a window size ship on a measured estimate: set too wide, it
   *      says so in the data instead of losing records quietly. */
  fx_reset();
  fx_add("/wz?from=", 200,
         "{\"total\":1200,\"items\":[{\"name\":\"a\",\"id\":\"1\"},"
         "{\"name\":\"b\",\"id\":\"2\"}]}");
  rc = run_source_resume("T_WINDOW", NULL, NULL);
  { const cap *nt = NULL;
    ok(rc == 0 && cap_count("collector-truncation-notice", &nt) == 1 && nt &&
       strstr(nt->props, "\"records_available\":1200") != NULL &&
       strstr(nt->props, "the window is too wide") != NULL &&
       strstr(nt->props, "read its window in full") == NULL &&
       strstr(nt->props, "narrow window_days") != NULL,
       "41h: a window whose own count exceeds one read says it is too wide, "
       "not that it completed");
    /* Still a cycle: the next window is the one after this, because stalling
     * on an over-wide window would lose the rest of the collection too. */
    ok(g_res_set && strcmp(g_res_out, "w=2020-01-08") == 0,
       "41h-ii: and the cycle still advances past it"); }

  /* 42s. DATE SLICING. The whole span declares 3 against a cap of 2, so it is
   *      halved; each half fits and is read once: every record, no offset.
   *      Then the same walk against a host that stops answering after the
   *      first count: it must stop, return a failure, and name both unread
   *      halves in-band, not spend a timeout on every range left. */
  { long fl = datetok_day_from_iso("2026-01-01");
    long last = datetok_day_of(time(NULL), 0) + 366, mid = fl + (last - fl) / 2;
    char d0[16], dm[16], dm1[16], dl[16];
    datetok_iso_from_day(fl, d0, sizeof d0);  datetok_iso_from_day(mid, dm, sizeof dm);
    datetok_iso_from_day(mid + 1, dm1, sizeof dm1); datetok_iso_from_day(last, dl, sizeof dl);
    char cw[80], cn[80], co[80], rn[80], ro[80];
    snprintf(cw, sizeof cw, "Count=1&CFT_Issue_Date=%s/%s", d0, dl);
    snprintf(cn, sizeof cn, "Count=1&CFT_Issue_Date=%s/%s", dm1, dl);
    snprintf(co, sizeof co, "Count=1&CFT_Issue_Date=%s/%s", d0, dm);
    snprintf(rn, sizeof rn, "Count=2&CFT_Issue_Date=%s/%s", dm1, dl);
    snprintf(ro, sizeof ro, "Count=2&CFT_Issue_Date=%s/%s", d0, dm);
#define SL_ENV(h, recs) "<Results><SearchResults><SearchHits>" h "</SearchHits>" recs \
                        "</SearchResults></Results>"
#define SL_REC(k) "<SearchResult><Key>" k "</Key><ProjectName>p" k "</ProjectName></SearchResult>"
    fx_reset();
    fx_add(cw, 200, SL_ENV("3", SL_REC("1")));
    fx_add(cn, 200, SL_ENV("2", SL_REC("2")));
    fx_add(co, 200, SL_ENV("1", SL_REC("1")));
    fx_add(rn, 200, SL_ENV("2", SL_REC("2") SL_REC("3")));
    fx_add(ro, 200, SL_ENV("1", SL_REC("1")));
    rc = run_source("T_SLICE", "x");
    ok(rc == 0 && cap_count("t-slice", NULL) == 3 &&
       cap_count("collector-truncation-notice", NULL) == 0,
       "42s: a span over the cap is halved and every slice read: 3 of 3, no notice");
    fx_reset();
    fx_add(cw, 200, SL_ENV("3", SL_REC("1")));
    fx_add("x.test/sl", FX_TRANSPORT_FAIL, NULL);
    rc = run_source("T_SLICE", "x");
    { const cap *nt = NULL;
      ok(rc < 0 && cap_count("t-slice", NULL) == 0 &&
         cap_count("collector-truncation-notice", &nt) == 1 && nt &&
         strstr(nt->props, dm1) && strstr(nt->props, d0) &&
         strstr(nt->props, "\"records_available\":3") &&
         strstr(nt->props, "stopped answering"),
         "42s-ii: a host that stops answering ends the walk, fails the run, "
         "and names the unread ranges"); }
    /* 42s-iii. Every range over the cap, down to single days: each day is read
     *      as the upstream serves it and files its OWN notice. Keyed on the
     *      entity alone, the second day's notice overwrote the first's.
     *      Cancelled after three days so the capture buffer holds the run. */
    fx_reset();
    fx_add("Count=1&", 200, SL_ENV("3", SL_REC("1")));
    fx_add("Count=2&", 200, SL_ENV("3", SL_REC("1")));
    g_cancel_after = 7;
    rc = run_source_resume("T_SLICE", "x", NULL);
    g_cancel_after = 0;
    { int nn = 0, distinct = 1, sliced = 1;
      for (int i = 0; i < g_ncap; i++) {
        if (strcmp(g_cap[i].rtype, "collector-truncation-notice")) continue;
        if (!strstr(g_cap[i].props, "date_slice")) continue;
        nn++;
        for (int j = i + 1; j < g_ncap; j++)
          if (!strcmp(g_cap[j].rtype, "collector-truncation-notice") &&
              !strcmp(g_cap[i].key, g_cap[j].key)) distinct = 0;
        if (!strstr(g_cap[i].key, "x [")) sliced = 0;
      }
      ok(nn >= 2 && distinct && sliced,
         "42s-iii: each single day over the cap files its own notice, keyed by its date range"); }
#undef SL_ENV
#undef SL_REC
  }

  /* 42. AN XML ROW'S DECLARED TOTAL. hp_run_json has read one since the
   *     truncation notice needed a remainder to state; the XML path never did,
   *     so no XML row in the tree could disclose one. And the trigger itself
   *     required page_walk, so a row making ONE request against an upstream
   *     that says it holds 50x more filed nothing at all — the quiet half of
   *     the KKJ defect, which would have survived removing its dead paging. */
  fx_reset();
  fx_add("/kkj?Count=2", 200,
         "<?xml version=\"1.0\" encoding=\"utf-8\" ?>\n<Results>\n<Version>1.0</Version>\n"
         "<SearchResults>\n<SearchHits>50530</SearchHits>\n"
         "<SearchResult><ResultId>1</ResultId><Key>k1</Key>"
         "<ProjectName>one</ProjectName></SearchResult>\n"
         "<SearchResult><ResultId>2</ResultId><Key>k2</Key>"
         "<ProjectName>two</ProjectName></SearchResult>\n"
         "</SearchResults>\n</Results>\n");
  rc = run_source("T_XML_TOTAL", NULL);
  { const cap *nt = NULL;
    /* 50530, not 2: the upstream's own count is the honest size of what was
     * not used, and the records we counted are only a floor on it. */
    ok(rc == 0 && cap_count("collector-truncation-notice", &nt) == 1 && nt &&
       strstr(nt->props, "\"records_used\":2") != NULL &&
       strstr(nt->props, "\"records_available\":50530") != NULL &&
       strstr(nt->props, "\"records_available_basis\":\"upstream declared this "
                         "total\"") != NULL,
       "42: an XML envelope's own total is read, and a one-request row "
       "discloses the remainder");
    /* The remedy must not name a knob that cannot move. There is no ceiling to
     * raise on a row that never walked, and KKJ is the proof that adding a
     * page parameter is not automatically an option either. */
    ok(nt && strstr(nt->props, "makes ONE request") != NULL &&
       strstr(nt->props, "declares no paging") != NULL &&
       strstr(nt->props, "page_max") == NULL,
       "42b: and its remedy says to slice the query, not to raise a ceiling");
  }

  /* 42c. THE SAME NAME INSIDE A RECORD IS NOT THE COLLECTION'S SIZE. Only the
   *      text before the first record is searched, and `<SearchResult` must not
   *      match the `<SearchResults>` wrapper on the way — that prefix is how
   *      the first attempt at this read nothing at all. Here the wrapper
   *      carries no count and a record carries a `<TotalCount>`: reading it
   *      would make the disclosure itself a fabrication. */
  fx_reset();
  fx_add("/kkj?Count=2", 200,
         "<Results>\n<SearchResults>\n"
         "<SearchResult><Key>k1</Key><ProjectName>one</ProjectName>"
         "<TotalCount>99999</TotalCount></SearchResult>\n"
         "<SearchResult><Key>k2</Key><ProjectName>two</ProjectName>"
         "<TotalCount>99999</TotalCount></SearchResult>\n"
         "</SearchResults>\n</Results>\n");
  rc = run_source("T_XML_TOTAL", NULL);
  /* Since 2026-12-12 a reply exactly as full as Count=2 with no stated total
   * files the page-full notice (37j); what matters here is that it is THAT
   * notice, not one claiming the record's 99999. */
  { const cap *nt = NULL;
    ok(rc == 0 && cap_count("collector-truncation-notice", &nt) == 1 && nt &&
       strstr(nt->props, "99999") == NULL && strstr(nt->title, "exactly the 2") != NULL &&
       g_cap_ids_has("k1") && g_cap_ids_has("k2"),
       "42c: a count-shaped field inside a record is not read as the "
       "collection's total"); }

  /* 42d-42g. THE TOTALS AN ELEMENT SEARCH FOR `<name>` COULD NOT REACH
   *      (audit 2026-11-07): a namespace-prefixed element (SRU's
   *      `<srw:numberOfRecords>`), an attribute after the records (OAI-PMH's
   *      `completeListSize`), and an attribute on the root (WFS 2.0's
   *      `numberMatched`) — plus the WFS 1.1 attribute that must NOT be read,
   *      because `numberOfFeatures` is the size of THIS response. */
  fx_reset();
  fx_add("/kkj?Count=2", 200,
         "<srw:searchRetrieveResponse xmlns:srw=\"s\"><srw:numberOfRecords>812"
         "</srw:numberOfRecords><srw:records>"
         "<SearchResult><Key>k1</Key><ProjectName>one</ProjectName></SearchResult>"
         "<SearchResult><Key>k2</Key><ProjectName>two</ProjectName></SearchResult>"
         "</srw:records></srw:searchRetrieveResponse>");
  rc = run_source("T_XML_TOTAL", NULL);
  { const cap *nt = NULL;
    ok(rc == 0 && cap_count("collector-truncation-notice", &nt) == 1 && nt &&
       strstr(nt->props, "\"records_available\":812") != NULL,
       "42d: a namespace-prefixed SRU total is read"); }
  fx_reset();
  fx_add("/kkj?Count=2", 200,
         "<OAI-PMH><ListRecords>"
         "<SearchResult><Key>k1</Key><ProjectName>one</ProjectName></SearchResult>"
         "<SearchResult><Key>k2</Key><ProjectName>two</ProjectName></SearchResult>"
         "<resumptionToken completeListSize=\"62484\" cursor=\"0\">t</resumptionToken>"
         "</ListRecords></OAI-PMH>");
  rc = run_source("T_XML_TOTAL", NULL);
  { const cap *nt = NULL;
    ok(rc == 0 && cap_count("collector-truncation-notice", &nt) == 1 && nt &&
       strstr(nt->props, "\"records_available\":62484") != NULL,
       "42e: OAI-PMH's completeListSize, after the records, is read"); }
  fx_reset();
  fx_add("/kkj?Count=2", 200,
         "<wfs:FeatureCollection numberMatched=\"5000\" numberReturned=\"2\">"
         "<SearchResult><Key>k1</Key><ProjectName>one</ProjectName></SearchResult>"
         "<SearchResult><Key>k2</Key><ProjectName>two</ProjectName></SearchResult>"
         "</wfs:FeatureCollection>");
  rc = run_source("T_XML_TOTAL", NULL);
  { const cap *nt = NULL;
    ok(rc == 0 && cap_count("collector-truncation-notice", &nt) == 1 && nt &&
       strstr(nt->props, "\"records_available\":5000") != NULL,
       "42f: a WFS 2.0 numberMatched attribute is read"); }
  fx_reset();
  fx_add("/kkj?Count=2", 200,
         "<wfs:FeatureCollection numberOfFeatures=\"9999\">"
         "<SearchResult><Key>k1</Key><ProjectName>one</ProjectName></SearchResult>"
         "<SearchResult><Key>k2</Key><ProjectName>two</ProjectName></SearchResult>"
         "</wfs:FeatureCollection>");
  rc = run_source("T_XML_TOTAL", NULL);
  { const cap *nt = NULL;   /* the page-full notice (37j), never 9999 */
    ok(rc == 0 && cap_count("collector-truncation-notice", &nt) == 1 && nt &&
       strstr(nt->props, "9999") == NULL && strstr(nt->title, "exactly the 2") != NULL,
       "42g: WFS 1.1's numberOfFeatures (this response's size) is NOT a total"); }

  /* 43. A REPEAT AFTER A SHORT PAGE IS NOT EVIDENCE OF AN IGNORED PARAMETER.
   *     Two identical bodies fit two readings — the parameter was ignored, or
   *     the collection ended where the short page said it did — and nothing in
   *     the bodies tells them apart. The notice asserted the first and gave a
   *     count of pages "skipped" that was only what the ceiling would have
   *     allowed. Measured on corp.casy.co.jp: 30 pages against `per_page=100`,
   *     the same 30 again for `page=2` instead of the 400 the WordPress REST
   *     API normally gives, and the site's own `x-wp-totalpages` header says 1.
   *
   *     It could not be told apart before this because the page size was in
   *     the URL, which the engine did not read, so `prev_short` was 0 on the
   *     second request of every such row. */
  fx_reset();
  fx_add("/us?per_page=100", 200,
         "{\"items\":[{\"name\":\"a\",\"id\":\"1\"},{\"name\":\"b\",\"id\":\"2\"}]}");
  rc = run_source("T_URLSIZE", NULL);
  { const cap *nt = NULL;
    ok(rc == 0 && cap_count("collector-shape-notice", &nt) == 1 && nt &&
       strstr(nt->props, "\"previous_page_was_short\":true") != NULL &&
       strstr(nt->props, "probably nothing") != NULL,
       "43: a byte-identical page after a SHORT page is reported as the end of "
       "the feed, not as an ignored page parameter");
    ok(nt && strstr(nt->props, "re-point page_param") == NULL,
       "43b: and it does not tell anyone to re-point a working parameter"); }

  /* 43c. A FULL page 1 that repeats is still the real finding — the fix must
   *      not have bought the quiet case by losing the loud one. Two full pages
   *      of genuinely different records cannot be byte-identical. */
  fx_reset();
  fx_add("/us?per_page=100", 200,
         "{\"items\":[{\"name\":\"a\",\"id\":\"1\"},{\"name\":\"b\",\"id\":\"2\"}]}");
  fx_reset();
  fx_add("/uf?per_page=2", 200,
         "{\"items\":[{\"name\":\"a\",\"id\":\"1\"},{\"name\":\"b\",\"id\":\"2\"}]}");
  rc = run_source("T_URLSIZE_FULL", NULL);
  { const cap *nt = NULL;
    ok(rc == 0 && cap_count("collector-shape-notice", &nt) == 1 && nt &&
       strstr(nt->props, "\"previous_page_was_short\":false") != NULL &&
       strstr(nt->props, "re-point page_param") != NULL,
       "43c: a full page that repeats is still reported as an ignored page "
       "parameter"); }

  /* 57. ANCHORS MATCHED href_must AND EVERY LABEL WAS TOO SHORT TO TITLE A
   *      RECORD. The 3-character minimum is deliberate — it keeps pagination
   *      digits and "»" out of every HTML row — but a page whose links are ALL
   *      labelled that way was read as a page with no records and said
   *      nothing: `rc=0 records=0 stored=0`, the invisible nothing. Measured
   *      on the US NRC's event-notification year pages, which are a calendar
   *      of day numbers: 205 real anchors, every one matching the row's
   *      href_must, every label one or two characters, 130,950 bytes fetched
   *      and nothing stored or disclosed. The JSON path has had
   *      `label-keys-unmatched` for this shape all along. */
  fx_reset();
  /* No borrowable text anywhere: the context fallback must fail too, or the
   * anchors are rescued and there is nothing to disclose. That is what 57c
   * and 57d exist to show from the other side. */
  fx_add("/cal.html", 200,
         "<ul><li><a href=\"/day/20261023en\">23</a></li>"
         "<li><a href=\"/day/20261022en\">22</a></li>"
         "<li><a href=\"/day/20261021en\">1</a></li></ul>");
  rc = run_source("T_HTML_CAL", NULL);
  { const cap *nt = NULL;
    ok(rc == 0 && cap_count("collector-shape-notice", &nt) == 1 && nt &&
       strstr(nt->props, "\"anchors_matched_href_must\":3") != NULL &&
       strstr(nt->props, "\"anchors_with_a_usable_label\":0") != NULL,
       "57: anchors that matched href_must and carried no usable label are "
       "disclosed, naming how many");
    ok(nt && strstr(nt->props, "Do NOT lower the 3-character minimum") != NULL,
       "57b: and the remedy says not to lower the minimum that keeps "
       "pagination digits out of every other HTML row"); }

  /* 57c. THE CONTROL: the same page with real labels emits records and files
   *      NOTHING. A notice that fires when records were stored would teach a
   *      reader to ignore notices, which is the one thing these disclosures
   *      cannot afford. */
  fx_reset();
  fx_add("/cal.html", 200,
         "<h3>October</h3><p>"
         "<a href=\"/day/20261023en\">23 October 2026</a> | "
         "<a href=\"/day/20261022en\">22 October 2026</a></p>");
  rc = run_source("T_HTML_CAL", NULL);
  ok(rc == 0 && cap_count("t-cal", NULL) == 2 &&
     cap_count("collector-shape-notice", NULL) == 0,
     "57c: labelled anchors on the same page emit records and file no notice");

  /* 57d. And a page where SOME anchors are short stays silent, because the row
   *      did emit: an icon beside a headline is the ordinary case, not a
   *      finding. */
  fx_reset();
  fx_add("/cal.html", 200,
         "<h3>October</h3><p>"
         "<a href=\"/day/20261023en\">23</a> "
         "<a href=\"/day/20261022en\">22 October 2026</a></p>");
  rc = run_source("T_HTML_CAL", NULL);
  ok(rc == 0 && cap_count("collector-shape-notice", NULL) == 0,
     "57d: a page that emitted anything files no unlabelled-anchor notice");

  /* ── 59. A BOT WALL SERVED AS HTTP 403 ──────────────────────────────────
   *
   * The wall vocabulary ran only where a 200 failed to parse, so a 403 whose
   * body is a JS challenge was reported as "the upstream refused this client"
   * with the remedy "check whether the row needs a credential (key_env) or a
   * User-Agent it is not sending". Measured 2026-11-05 across the 738 rows the
   * complete registry sweep read as HTTP 403: of their 555 hosts, the agent
   * ladder recovered almost none, and 54 of 60 refusing hosts sampled were
   * Cloudflare, 52 of them this challenge. So the old remedy named a knob that
   * cannot move — the mistake this engine has now made four times (Archive-It,
   * the Imperva wall, FDSN's nodata=404, and here).
   *
   * The fixture body is the real one's distinguishing content: the challenge
   * script path and its options variable. */
  fx_reset();
  fx_add("/us?per_page=100", 403,
         "<!DOCTYPE html><html lang=\"en-US\"><head><title>Just a moment..."
         "</title></head><body><div id=\"challenge-error-title\"></div>"
         "<script src=\"/cdn-cgi/challenge-platform/h/g/orchestrate/chl_page/v1\">"
         "</script><script>window._cf_chl_opt={cvId:\"3\"};</script>"
         "</body></html>");
  rc = run_source("T_URLSIZE", NULL);
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "BOT-WALL interstitial") != NULL &&
       strstr(nt->props, "CHALLENGE wall") != NULL &&
       strstr(nt->props, "do NOT bisect the User-Agent") != NULL &&
       strstr(nt->props, "a User-Agent it is not sending") == NULL &&
       strstr(nt->props, "\"http_status\":403") != NULL,
       "59: a bot wall served as 403 is named as one, and the remedy no longer "
       "sends the reader to bisect an agent that cannot work");
    (void)rc; }

  /* 59b. THE CONTROL, and the one that keeps the old behaviour honest: an
   *      ordinary 403 with nothing wall-shaped in it must STILL get the
   *      credential/agent remedy, because for those hosts it is the right one
   *      — 491 rows were recovered that way on 2026-10-20. */
  fx_reset();
  fx_add("/us?per_page=100", 403, "{\"error\":\"forbidden: api key required\"}");
  rc = run_source("T_URLSIZE", NULL);
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "a User-Agent it is not sending") != NULL &&
       strstr(nt->props, "CHALLENGE wall") == NULL &&
       strstr(nt->props, "BOT-WALL") == NULL,
       "59b: a plain 403 keeps the credential/agent remedy — the wall test must "
       "not swallow the case the agent ladder really fixes");
    (void)rc; }

  /* 59c. THE FALSE POSITIVE THAT NARROWED THE DETECTOR, and the control that
   *      matters most here. Cloudflare injects its challenge SCRIPT into
   *      ordinary error pages as well, so `cdn-cgi/challenge-platform` is not
   *      a challenge marker: measured 2026-11-05 it is in 46 of 50 hosts that
   *      refused every agent AND in 1 of the 6 an agent recovered.
   *      www.salemcountynj.gov is that one — a plain 1,901-byte "403
   *      Forbidden" carrying the tag, whose feed the agent minus the word
   *      "collector" fetches 200 twice over. Keying on it would have told the
   *      reader not to try the one thing that works, so this body must keep
   *      the credential/agent remedy. */
  fx_reset();
  fx_add("/us?per_page=100", 403,
         "<!DOCTYPE html><html style=\"height:100%\"><head><title> 403 Forbidden"
         "</title></head><body><script src=\"/cdn-cgi/challenge-platform/h/b/"
         "scripts/jsd/main.js\"></script></body></html>");
  rc = run_source("T_URLSIZE", NULL);
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "CHALLENGE wall") == NULL &&
       strstr(nt->props, "a User-Agent it is not sending") != NULL,
       "59c: an ordinary Cloudflare 403 that merely carries the injected "
       "challenge script is NOT called a challenge — the agent ladder fixes it");
    (void)rc; }

  /* 59d. The STALE-VOCABULARY half, a second defect in its own right: the
   *      markers this engine already carried measured 0 of 50 on those hosts,
   *      so the wall went unnamed even on the 200 path it did cover. */
  fx_reset();
  fx_add("/us?per_page=100", 200,
         "<!DOCTYPE html><html><head><title>Just a moment...</title></head>"
         "<body><script>window._cf_chl_opt={cvId:\"3\"};</script></body></html>");
  rc = run_source("T_URLSIZE", NULL);
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "BOT-WALL interstitial") != NULL &&
       strstr(nt->props, "the endpoint may have moved") == NULL,
       "59d: the current-generation challenge marker is detected on a "
       "non-parsing 200 too, not just the previous generation's");
    (void)rc; }

  /* 59e. THE SAME CHALLENGE AT 200 GETS THE SAME REMEDY AS AT 403. The
   *      remedy used to depend on the STATUS: at 403 "do NOT bisect the
   *      User-Agent", at 200 "bisect the User-Agent" — for one Cloudflare
   *      body, which no agent reaches either way (audit 2026-11-07). */
  fx_reset();
  fx_add("/us?per_page=100", 200,
         "<!DOCTYPE html><html><head><title>Just a moment...</title></head>"
         "<body><script>window._cf_chl_opt={cvId:\"3\"};</script></body></html>");
  rc = run_source("T_URLSIZE", NULL);
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "do NOT bisect the User-Agent") != NULL &&
       strstr(nt->props, "Bisect the User-Agent") == NULL,
       "59e: a challenge served as 200 gets the no-agent remedy, as at 403");
    (void)rc; }

  /* 59f. A RATE-LIMIT BODY ON A 403 was detected and then thrown away: both
   *      readers of the flag were gated on a 200, so "API rate limit exceeded"
   *      got "check the credential or the User-Agent". */
  fx_reset();
  fx_add("/us?per_page=100", 403, "{\"message\":\"API rate limit exceeded\"}");
  rc = run_source("T_URLSIZE", NULL);
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "rate limited") != NULL &&
       strstr(nt->props, "a User-Agent it is not sending") == NULL,
       "59f: a 403 whose body says rate limit is named as a rate limit");
    (void)rc; }

  /* 59g. A WALL IN A MODE THAT NEVER CONSULTED THE VOCABULARY. Only the JSON
   *      driver asked whether a 200 body was a wall, so an XML row served a
   *      bot wall emitted nothing, filed nothing and returned rc=0 — the
   *      invisible nothing rule 1 is about. */
  fx_reset();
  fx_add("/x?q=", 200,
         "<!DOCTYPE html><html><head><noscript><title>Pardon Our Interruption"
         "</title></noscript></head><body>bot</body></html>");
  rc = run_source("T_XML", "x");
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "BOT-WALL interstitial") != NULL,
       "59g: an XML row served a 200 bot wall files a fetch-failure naming it");
    (void)rc; }

  /* 59h. ITS CONTROL: an XML row whose 200 body is an honest empty document
   *      still files nothing. */
  fx_reset();
  fx_add("/x?q=", 200, "<?xml version=\"1.0\"?><list></list>");
  rc = run_source("T_XML", "x");
  ok(cap_count("collector-fetch-failure", NULL) == 0,
     "59h: an empty XML document is not promoted to a wall");
  (void)rc;

  /* 44. A RATE-LIMIT PAGE SERVED AS HTTP 200 is a refusal wearing a success
   *     status, and no status check can see it. Archive-It does exactly that
   *     — `<title>Rate limit reached</title>` with a 200 — so the
   *     fetch-failure notice said "the endpoint may have moved" and sent the
   *     reader looking for a move that never happened, when the remedy is a
   *     per-host gap. Reproducible an hour apart, which is why it is named. */
  fx_reset();
  fx_add("/us?per_page=100", 200,
         "<html><head><title>Rate limit reached</title></head><body>"
         "You've reached the limit for the number of requests that can be "
         "made in a short period of time.</body></html>");
  rc = run_source("T_URLSIZE", NULL);
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "RATE-LIMIT page instead of the data") != NULL &&
       strstr(nt->props, "core/hostgate.c") != NULL &&
       strstr(nt->props, "the endpoint may have moved") == NULL,
       "44: a rate-limit page served as 200 is named as one, and the remedy "
       "is pacing rather than a hunt for a moved endpoint");
    (void)rc; }

  /* 44b. And an ordinary unparseable 200 still reads as one — the detector
   *      must not claim a rate limit for every HTML body. A page that merely
   *      contains the word "limit" is not a rate-limit page. */
  fx_reset();
  fx_add("/us?per_page=100", 200,
         "<html><body>Download limit: 50 rows per export.</body></html>");
  rc = run_source("T_URLSIZE", NULL);
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "RATE-LIMIT") == NULL &&
       strstr(nt->props, "the endpoint may have moved") != NULL,
       "44b: an unparseable 200 that is not a rate-limit page is not reported "
       "as one");
    (void)rc; }

  /* 45. A BOT WALL SERVED AS HTTP 200 — the same shape as 44 and a DIFFERENT
   *     remedy, which is the whole reason it is a separate flag.
   *     catalogue.data.govt.nz answers its CKAN bulk endpoint with 200 and
   *     Imperva's "Pardon Our Interruption" (measured 2026-10-20, 6,183
   *     bytes), so the notice said "the endpoint may have moved" — the third
   *     reader sent hunting a move that never happened. Pacing cannot reach a
   *     wall that refuses an automated client at any rate, so the remedy must
   *     NOT be a hostgate gap either. */
  fx_reset();
  fx_add("/us?per_page=100", 200,
         "<!DOCTYPE html><html><head><noscript><title>Pardon Our Interruption"
         "</title></noscript></head><body>As you were browsing something about "
         "your browser made us think you were a bot.</body></html>");
  rc = run_source("T_URLSIZE", NULL);
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "BOT-WALL interstitial") != NULL &&
       strstr(nt->props, "core/host_agents.def") != NULL &&
       strstr(nt->props, "UA_OVERRIDE") == NULL &&   /* the table moved 2026-10-21 */
       strstr(nt->props, "the endpoint may have moved") == NULL &&
       strstr(nt->props, "RATE-LIMIT") == NULL,
       "45: a bot wall served as 200 is named as one, and the remedy is the "
       "User-Agent rather than pacing or a moved endpoint");
    (void)rc; }

  /* 45b. And the detector does not fire on a DATA body that happens to carry
   *      refusal-shaped words. "access denied" is deliberately not in the word
   *      list: permit decisions and FOI logs are full of it. */
  fx_reset();
  fx_add("/us?per_page=100", 200,
         "<html><body>Request 2024-117: ACCESS DENIED in part; see schedule 2."
         "</body></html>");
  rc = run_source("T_URLSIZE", NULL);
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "BOT-WALL") == NULL &&
       strstr(nt->props, "the endpoint may have moved") != NULL,
       "45b: an unparseable 200 whose text merely says 'access denied' is not "
       "reported as a bot wall");
    (void)rc; }

  /* 45c. SRC-04, shape 1: A COOKIE WALL SERVED AS 200 WHERE A FEED WAS
   *      EXPECTED. archives.meurthe-et-moselle.fr answers rss.xml with 229
   *      bytes of text/html (measured 2026-11-24): a script that redirects to a
   *      token URL and a <noscript> saying the site "requires JS enabled and
   *      cookies". The XML driver read it, found no <target>, and the run was
   *      rc=0 records=0 with nothing filed — an empty source. Now the root being
   *      an HTML document is enough to call it a page served instead of the
   *      feed, and the wall's own words name it. */
  fx_reset();
  fx_add("/x?", 200,
         "<html lang=\"en\"><head></head><body><script>window.location.href="
         "'/redirect_RP4RLU2Y/rss.xml';</script><noscript>This website requires "
         "JS enabled and cookies</noscript></body></html>");
  rc = run_source("T_XML", "acme");
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt && g_ncap == 1 &&
       strstr(nt->props, "BOT-WALL interstitial") != NULL &&
       strstr(nt->props, "\"body_parsed\":false") != NULL &&
       strstr(nt->props, "the endpoint may have moved") == NULL,
       "45c: a cookie wall served as 200 where an XML feed was expected files "
       "ONE fetch-failure notice and is named a bot wall from its own words");
    (void)rc; }

  /* 45d. Any other HTML page where a feed was expected is a failed fetch too,
   *      reported as unparseable (not as a wall it never claimed to be). */
  fx_reset();
  fx_add("/x?", 200, "\xEF\xBB\xBF  <!DOCTYPE html><html><body>Down for maintenance"
                     "</body></html>");
  rc = run_source("T_XML", "acme");
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt && g_ncap == 1 &&
       strstr(nt->props, "BOT-WALL") == NULL && strstr(nt->props, "RATE-LIMIT") == NULL &&
       strstr(nt->props, "did not parse in this row's declared mode") != NULL,
       "45d: a maintenance page in place of an XML feed is a failed fetch, "
       "behind a BOM and whitespace too, and is not called a wall");
    (void)rc; }
  fx_reset();
  fx_add("x.test/f.csv", 200, "<html><body>Please enable cookies</body></html>");
  rc = run_source("T_CSV", "ACME");
  ok(cap_count("collector-fetch-failure", NULL) == 1 && g_ncap == 1,
     "45d: and an HTML page in place of a CSV is a failed fetch, not rows of markup");

  /* 45e. The control: a feed that merely EMBEDS html, and a feed with zero
   *      items, are not refusals. Only the document ROOT is tested. */
  fx_reset();
  fx_add("/x?", 200,
         "<?xml version=\"1.0\"?><root><target><ref>r1</ref><name>&lt;html&gt;"
         "<b>bold</b></name></target></root>");
  rc = run_source("T_XML", "acme");
  ok(rc == 0 && cap_count("t-xml", NULL) == 1 && cap_count("collector-fetch-failure", NULL) == 0,
     "45e: an XML feed that carries html in a field is read normally");
  fx_reset();
  fx_add("/x?", 200, "<?xml version=\"1.0\"?><root></root>");
  rc = run_source("T_XML", "acme");
  ok(cap_count("collector-fetch-failure", NULL) == 0,
     "45e: a well-formed feed with no items is not a fetch failure");

  /* 45f. SRC-04, shape 2: AN ARCGIS ERROR ENVELOPE SERVED AS 200. A removed
   *      FeatureServer layer answers {"error":{"code":499,"message":"Item does
   *      not exist or is inaccessible."}} with HTTP 200. The engine logged it,
   *      decided a 4xx code reads as the honest empty a 404 does — and a 404
   *      files a notice while this filed nothing (rc=0 records=0). The notice is
   *      now filed with the upstream's own code and message, quoted. */
  fx_reset();
  fx_add("/us?per_page=100", 200,
         "{\"error\":{\"code\":499,\"message\":\"Item does not exist or is "
         "inaccessible.\",\"details\":[]}}");
  rc = run_source("T_URLSIZE", NULL);
  { const cap *nt = NULL;
    ok(rc == 0 && cap_count("collector-fetch-failure", &nt) == 1 && nt && g_ncap == 1 &&
       strstr(nt->props, "\"upstream_error_code\":499") != NULL &&
       strstr(nt->props, "Item does not exist or is inaccessible.") != NULL &&
       strstr(nt->props, "ERROR DOCUMENT") != NULL &&
       strstr(nt->props, "the endpoint may have moved") == NULL &&
       strstr(nt->title, "error document (code 499)") != NULL,
       "45f: a 200 carrying an error envelope with a 4xx code files ONE notice "
       "quoting the code and the message (rc stays 0: a 4xx is not a hard error)");
    (void)rc; }
  fx_reset();
  fx_add("/us?per_page=100", 200,
         "{\"error\":{\"code\":500,\"message\":\"Unexpected error\"}}");
  rc = run_source("T_URLSIZE", NULL);
  ok(rc == -1 && cap_count("collector-fetch-failure", NULL) == 1,
     "45f: a 5xx error envelope stays a hard error (rc -1) and is disclosed");
  fx_reset();
  fx_add("/us?per_page=100", 200,
         "{\"error\":{\"code\":404,\"message\":\"No matching records\"}}");
  rc = run_source("T_URLSIZE", NULL);
  ok(rc == 0 && cap_count("collector-fetch-failure", NULL) == 0,
     "45g: an error envelope that says 'no matching' in the upstream's own "
     "words is the honest empty, not a failure");
  fx_reset();
  fx_add("/us?per_page=100", 200,
         "{\"error\":null,\"items\":[{\"id\":1,\"name\":\"a\"}]}");
  rc = run_source("T_URLSIZE", NULL);
  ok(rc == 0 && cap_count("t-urlsize", NULL) == 1 && cap_count("collector-fetch-failure", NULL) == 0,
     "45g: `error: null` beside records is a success and is read as one");

  /* 46. THE UPSTREAM'S OWN NO-DATA ANSWER IS AN HONEST EMPTY, not a refusal.
   *     FDSN's `nodata` parameter names the status a service must use for an
   *     empty result and every FDSN row here passes `nodata=404`, so those rows
   *     ASK to be told "nothing" with a 404 — and the fetch-failure notice then
   *     read it back as "the upstream refused the request", remedy "the
   *     endpoint has moved or retired". ws.icgc.cat is the measured case: its
   *     event service answers `1.2.4` at /version, holds no events for any
   *     window, and answers the identical query with HTTP 204 when `nodata` is
   *     not forced. Filing that as a FAILURE is this notice making exactly the
   *     confusion it exists to prevent. */
  fx_reset();
  fx_add("/us?per_page=100", 404,
         "Error 404: Not Found\n\nno matching events found\n\nUsage details "
         "are available from /fdsnws/event/1/\n");
  rc = run_source("T_URLSIZE", NULL);
  ok(rc == 0 && cap_count("collector-fetch-failure", NULL) == 0,
     "46: a 404 carrying the upstream's own no-data wording files NO "
     "fetch-failure record — it is the honest empty rule 1 asks for");

  /* 46b. And the loud half, which matters more: a 404 that means the service
   *      is NOT THERE must still be a failure. eida.koeri.boun.edu.tr answers
   *      the same 404 to the same nodata=404 row with "The requested resource
   *      does not exist on this server" — a node that does not run the event
   *      service at all. Keying on the status, or on the row having asked for
   *      nodata=404, would file that dead service as a healthy empty, which is
   *      the dangerous direction. */
  fx_reset();
  fx_add("/us?per_page=100", 404,
         "Error 404: Not Found\n\nThe requested resource does not exist on "
         "this server.\n");
  rc = run_source("T_URLSIZE", NULL);
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "the upstream refused the request") != NULL,
       "46b: a 404 that says the resource does not exist is still a refusal");
    (void)rc; }

  /* 46c. HTTP 204 needs no wording at all — no content is what it means. */
  fx_reset();
  fx_add("/us?per_page=100", 204, "");
  rc = run_source("T_URLSIZE", NULL);
  ok(rc == 0 && cap_count("collector-fetch-failure", NULL) == 0,
     "46c: a 204 with no body is an honest empty, not a refused fetch");

  /* 46e. AND THE PHRASE MUST BE THE BODY'S OWN MESSAGE, NOT A STRING BURIED IN
   *      A WEB PAGE — 46b's dangerous direction, reached anyway (2026-11-05).
   *      `JO47_IT_AUSL_MO` reads an Italian health authority's `/feed/`, which
   *      answers HTTP 404 with 604,031 bytes of a React 404 page whose bundle
   *      carries the WordPress block editor's translation table — and in it the
   *      string "No matching blocks". So a dead feed was filed as a healthy
   *      empty: rc=0, no records, no notice, with `bytes=604031` on the run
   *      line the whole time. A service's declared-empty reply is its own short
   *      message; none answers with a page. */
  fx_reset();
  fx_add("/us?per_page=100", 404,
         "<!DOCTYPE html><html lang=\"it\"><head><title>Pagina non trovata"
         "</title><script>var t={\"No matching blocks\":\"Nessun blocco "
         "corrispondente\"};</script></head><body>404</body></html>");
  rc = run_source("T_URLSIZE", NULL);
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "the upstream refused the request") != NULL,
       "46e: a 404 HTML page that merely contains 'no matching' is a refusal, "
       "not the upstream's own no-data answer");
    (void)rc; }

  /* 46f. THE CONTROL for 46e: the real FDSN wording is plain text and must
   *      still read as an honest empty. Narrowing 46e by excluding HTML is only
   *      safe if it leaves this case exactly as 46 found it. */
  fx_reset();
  fx_add("/us?per_page=100", 404, "Error 404: Not Found\n\nno data available\n");
  rc = run_source("T_URLSIZE", NULL);
  ok(rc == 0 && cap_count("collector-fetch-failure", NULL) == 0,
     "46f: a plain-text 404 saying 'no data available' is still an honest empty");

  /* 46g. openFDA's own "nothing matched" (2026-12-06). Every api.fda.gov
   *      search that matches nothing answers HTTP 404 with
   *        {"error":{"code":"NOT_FOUND","message":"No matches found!"}}
   *      — measured for drug/label?search=Toyota and drug/shortages?search=
   *      amoxicillin — and the pivot sweep filed 20+ openFDA pivots as
   *      FETCH_FAILED "the endpoint has moved or retired" on that answer. It
   *      is the service's own short no-data message, not a page; 46b and 46e
   *      stay refusals. */
  fx_reset();
  fx_add("/us?per_page=100", 404,
         "{\n  \"error\": {\n    \"code\": \"NOT_FOUND\",\n    "
         "\"message\": \"No matches found!\"\n  }\n}");
  rc = run_source("T_URLSIZE", NULL);
  ok(rc == 0 && cap_count("collector-fetch-failure", NULL) == 0,
     "46g: openFDA's 404 'No matches found!' is an honest empty, not a refusal");

  /* 46d. A WINDOW ROW MUST ADVANCE over a declared empty. The window was read
   *      and held nothing; not advancing would re-read that one empty window
   *      for ever and never reach the records beyond it — the exact opposite of
   *      the refusal case the no-advance rule exists for. */
  fx_reset();
  fx_add("/wz?from=", 404, "Error 404: Not Found\n\nno matching events found\n");
  rc = run_source_resume("T_WINDOW", NULL, "w=2020-02-05");
  ok(rc == 0 && g_res_set && strcmp(g_res_out, "w=2020-02-12") == 0,
     "46d: a window whose upstream declares it EMPTY advances to the next "
     "window rather than stalling on it");

  /* 47. AN ODATA ENVELOPE'S KEYS CONTAIN A DOT, and dotted() used to split
   *     every path unconditionally — so `@odata.nextLink` was looked up as
   *     doc["@odata"]["nextLink"], which no OData server publishes. The key
   *     had been in the next-link list, with the comment above it naming
   *     OData as supported, since that list was written. */
  fx_reset();
  fx_add("/od2?page=2", 200,
    "{\"odata.count\":3,\"value\":[{\"name\":\"o3\",\"id\":\"3\"}]}");
  fx_add("/od?select=all", 200,
    "{\"odata.count\":3,"
    "\"@odata.nextLink\":\"https://x.test/od2?page=2\","
    "\"value\":[{\"name\":\"o1\",\"id\":\"1\"},{\"name\":\"o2\",\"id\":\"2\"}]}");
  rc = run_source("T_ODATA", NULL);
  ok(rc == 0 && g_ncalls == 2 && g_ncap >= 3,
     "47: the server's own @odata.nextLink is followed — a key whose NAME "
     "contains a dot resolves after the dotted split fails");

  /* 47b. and `odata.count` reaches the declared-total read, so a row that
   *      stops short of what the upstream says it holds discloses the real
   *      remainder instead of inferring one from the page it got. */
  fx_reset();
  fx_add("/od?select=all", 200,
    "{\"odata.count\":551619,"
    "\"value\":[{\"name\":\"p1\",\"id\":\"1\"},{\"name\":\"p2\",\"id\":\"2\"}]}");
  rc = run_source("T_ODATA", NULL);
  { const cap *nt = NULL;
    ok(rc == 0 && cap_count("collector-truncation-notice", &nt) == 1 && nt &&
       strstr(nt->props, "\"records_available\":551619") != NULL &&
       strstr(nt->props, "\"records_available_basis\":\"upstream declared this "
                         "total\"") != NULL,
       "47b: odata.count is read as the upstream's declared total"); }

  /* 47c. THE OTHER COPY: hp_path, which resolves a path the ROW declares. A
   *      row whose upstream is OData names `@odata.nextLink` in next_path, and
   *      splitting that is the identical defect one file over. Fixed in the
   *      same change rather than left for a later session to find — CLAUDE.md
   *      records the uid-collision guard existing in three record paths and
   *      being repaired in one. */
  fx_reset();
  fx_add("/odd2?page=2", 200, "{\"value\":[{\"name\":\"q3\",\"id\":\"3\"}]}");
  fx_add("/odd?select=all", 200,
    "{\"@odata.nextLink\":\"https://x.test/odd2?page=2\","
    "\"value\":[{\"name\":\"q1\",\"id\":\"1\"},{\"name\":\"q2\",\"id\":\"2\"}]}");
  rc = run_source("T_ODATA_DECL", NULL);
  ok(rc == 0 && g_ncalls == 2 && g_ncap >= 3,
     "47c: a row that DECLARES a dotted key as next_path resolves it too");

  /* 58. OData v2 "verbose" JSON states its total as `d.__count` and as a
   *     STRING. The declared-total lists accepted numbers only, so a row on
   *     the NZ Charities Register (46,144 organisations, 589,390 officers,
   *     430,815 annual returns) could never say how much it was holding back
   *     — "the upstream declares no total" with the number in the envelope. */
  fx_reset();
  fx_add("/od2?$inlinecount=allpages", 200,
    "{\"d\":{\"results\":[{\"name\":\"c1\",\"id\":\"1\"},"
    "{\"name\":\"c2\",\"id\":\"2\"}],\"__count\":\"46144\"}}");
  rc = run_source("T_ODATA2", NULL);
  { const cap *nt = NULL;
    ok(rc == 0 && cap_count("collector-truncation-notice", &nt) == 1 && nt &&
       strstr(nt->props, "\"records_available\":46144") != NULL &&
       strstr(nt->props, "\"records_available_basis\":\"upstream declared this "
                         "total\"") != NULL,
       "58: OData v2's string d.__count is read as the upstream's declared total"); }

  /* 58b. THE CONTROL: a count that is not entirely digits is not a total. The
   *      same two records, a short page, and nothing else to go on — so the
   *      walk ends quietly instead of reporting a number nobody published. */
  fx_reset();
  fx_add("/od2?$inlinecount=allpages", 200,
    "{\"d\":{\"results\":[{\"name\":\"c1\",\"id\":\"1\"},"
    "{\"name\":\"c2\",\"id\":\"2\"}],\"__count\":\"46k\"}}");
  rc = run_source("T_ODATA2", NULL);
  ok(rc == 0 && cap_count("collector-truncation-notice", NULL) == 0 &&
     cap_count("t-odata2", NULL) == 2,
     "58b: a d.__count that is not all digits is ignored, not half-read");

  /* 58c. The one reader both lists call (lib/pagewalk.c), case by case. */
  { cJSON *a = cJSON_Parse("{\"d\":{\"__count\":\"46144\"}}");
    cJSON *b = cJSON_Parse("{\"d\":{\"__count\":\"12a\"}}");
    cJSON *c = cJSON_Parse("{\"d\":{\"__count\":\"\"}}");
    cJSON *d = cJSON_Parse("{\"d\":{\"__count\":7}}");
    cJSON *e = cJSON_Parse("{\"d\":[{\"id\":1}]}");
    cJSON *f = cJSON_Parse("{\"d\":{\"__count\":\"-5\"}}");
    ok(pw_odata_v2_count(a) == 46144 && pw_odata_v2_count(b) == -1 &&
       pw_odata_v2_count(c) == -1 && pw_odata_v2_count(d) == 7 &&
       pw_odata_v2_count(e) == -1 && pw_odata_v2_count(f) == -1 &&
       jo_declared_total(a, JO_TOTAL_TRUST_BARE_COUNT, NULL, 0) == 46144 &&
       jo_declared_total(b, JO_TOTAL_TRUST_BARE_COUNT, NULL, 0) == -1,
       "58c: digits only; a number is kept, a sign, a letter or an empty string is not");
    cJSON_Delete(a); cJSON_Delete(b); cJSON_Delete(c);
    cJSON_Delete(d); cJSON_Delete(e); cJSON_Delete(f); }

  /* 48. A row the engine cannot fetch is refused at REGISTRATION, and says so.
   *     `hp_register()` skipped a row with no `.url` with a bare `continue`:
   *     the row compiled, sat in its table, registered nothing and reported
   *     nothing, and the only symptom was the registry floor counting one
   *     fewer source than the day before. Two rows of open item B2's
   *     re-pointing pass shipped exactly that way (an `index_url` row still
   *     needs a `.url` — the engine replaces it per run). Both halves matter:
   *     the unusable row stays out, and its complete neighbour still gets in. */
  ok(find_def("T_NO_URL_AT_ALL") == NULL,
     "48: a row with no url is NOT registered");
  ok(find_def("T_URL_PRESENT") != NULL,
     "48b: the complete row beside it still registers");

  /* 49. A JSON TABLE — records that are arrays, with the column names in a
   *     sibling array. Finland's Eduskunta and the Austrian Parliament both
   *     publish this and nothing else in the engine could key it: without a
   *     declared header the cells are named by POSITION, so a row's keys would
   *     be positions whose meaning the upstream can change silently. */
  fx_reset();
  fx_add("/tbl", 200,
    "{\"columnNames\":[\"personId\",\"lastname\",\"party\"],"
    "\"rowData\":[[\"1\",\"Marin\",\"SDP\"],[\"2\",\"Orpo\",\"KOK\"]]}");
  rc = run_source("T_JTBL", NULL);
  ok(rc == 0 && g_ncap == 2 &&
     strstr(g_cap[0].props, "\"lastname\":\"Marin\"") != NULL &&
     strstr(g_cap[0].props, "\"party\":\"SDP\"") != NULL,
     "49: an array record is named by the header the row points at");
  ok(g_ncap == 2 && !strcmp(g_cap[0].title, "Marin"),
     "49b: title_keys resolves against the header's names");
  ok(g_ncap == 2 && strstr(g_cap[0].key, "|1") != NULL,
     "49b-ii: id_keys too, so the uid is the upstream's own key");

  /* 49c. The control: the SAME response with no header path declared keeps the
   *      positional names, so this change is strictly additive. */
  fx_reset();
  fx_add("/tbl", 200,
    "{\"columnNames\":[\"personId\",\"lastname\",\"party\"],"
    "\"rowData\":[[\"1\",\"Marin\",\"SDP\"]]}");
  rc = run_source("T_JTBL_NOHDR", NULL);
  ok(rc == 0 && g_ncap == 1 &&
     strstr(g_cap[0].props, "\"lastname\"") == NULL &&
     strstr(g_cap[0].props, "\".1\":\"Marin\"") != NULL,
     "49c: with no declared header the cells keep their positional names");

  /* 49d. Austria names its columns as OBJECTS: {"label":...}. */
  fx_reset();
  fx_add("/tbl2", 200,
    "{\"header\":[{\"label\":\"GP_CODE\",\"feld_name\":\"GP\"},"
    "{\"label\":\"ITYP\",\"feld_name\":\"ITYP\"}],"
    "\"rows\":[[\"XXII\",\"VER\"]]}");
  rc = run_source("T_JTBL_OBJHDR", NULL);
  ok(rc == 0 && g_ncap == 1 &&
     strstr(g_cap[0].props, "\"GP_CODE\":\"XXII\"") != NULL &&
     strstr(g_cap[0].props, "\"ITYP\":\"VER\"") != NULL,
     "49d: a header entry that is an object is read by its label");

  /* 49e. A row longer than its header keeps the surplus cell under its
   *      positional name. Dropping it would be a discard (house rule 2). */
  fx_reset();
  fx_add("/tbl", 200,
    "{\"columnNames\":[\"personId\"],"
    "\"rowData\":[[\"1\",\"extra\"]]}");
  rc = run_source("T_JTBL", NULL);
  /* This fixture has no `lastname`, which the row declares as its title key,
   * so the engine ALSO files a shape notice saying so — correct behaviour, and
   * the reason this asserts on the record rather than on the capture count. */
  { const cap *c = NULL;
    ok(rc == 0 && cap_count("t-table", &c) == 1 && c &&
       strstr(c->props, "\"personId\":\"1\"") != NULL &&
       strstr(c->props, "\"col1\":\"extra\"") != NULL,
       "49e: a cell past the header's end is kept, not dropped");
    ok(cap_count("collector-shape-notice", NULL) == 1,
       "49e-ii: and the missing declared title key is disclosed, not silent"); }

  /* 49f. A header path that resolves to something that is not an array must
   *      not lose the page: the records emit under positional names. */
  fx_reset();
  fx_add("/tbl3", 200, "{\"columnNames\":\"oops\",\"rowData\":[[\"1\",\"x\"]]}");
  rc = run_source("T_JTBL_BADHDR", NULL);
  ok(rc == 0 && g_ncap == 1,
     "49f: a header path that is not an array still emits, positionally");

  /* ── 50. A workbook's OTHER SHEETS are records too ───────────────────────
   * One fetch buys the whole workbook, so reading one of its three sheets
   * discards two at a seam. PMDA's annual approval workbook adds a sheet every
   * month, which is why a name and an index are both wrong there. */
  { size_t zl = 0;
    char *wb = mk_xlsx(3, 0, &zl);

    /* 50. The default is unchanged: the first sheet, two records. */
    fx_reset();
    fx_add_bin("/wb.xlsx", 200, wb, zl);
    rc = run_source("T_XLS_ONE", "");
    ok(rc == 0 && cap_count("t-xls", NULL) == 2 && cap_count(NOTICE, NULL) == 0,
       "50: without xlsx_sheet_all a workbook still reads its first sheet only");

    /* 50b. Every sheet, each with its own header: 3 x 2 records, no notice. */
    fx_reset();
    fx_add_bin("/wb.xlsx", 200, wb, zl);
    rc = run_source("T_XLS_ALL", "");
    ok(rc == 0 && cap_count("t-xls", NULL) == 6 && cap_count(NOTICE, NULL) == 0,
       "50b: xlsx_sheet_all reads all three sheets (6 records, no header row among them)");

    /* 50b-ii. The header of sheet 2 and 3 was consumed as a header, not stored
     *         as a record — the ECB mistake in miniature. Every id is a real
     *         code and none of them is the literal "code". */
    { int hdr = 0;
      for (int i = 0; i < g_ncap; i++)
        if (strstr(g_cap[i].props, "\"code\":\"code\"")) hdr++;
      ok(hdr == 0, "50b-ii: no sheet's header row was stored as a record"); }

    /* 50c. xlsx_sheet_all overrides a declared sheet name. The same name on
     *      the single-sheet path fails the whole run, so this pins that the
     *      override is deliberate rather than an accident of ordering. */
    fx_reset();
    fx_add_bin("/wb.xlsx", 200, wb, zl);
    rc = run_source("T_XLS_ALL_NAMED", "");
    ok(rc == 0 && cap_count("t-xls", NULL) == 6,
       "50c: xlsx_sheet_all overrides xlsx_sheet rather than combining with it");
    free(wb);
  }

  /* 50d. A sheet the workbook declares and the zip does not carry: the other
   *      sheets' records still emit AND the loss is disclosed by name. A month
   *      of approvals missing must not be a silent four-of-six. */
  { size_t zl = 0;
    char *wb = mk_xlsx(3, 2, &zl);
    fx_reset();
    fx_add_bin("/wb.xlsx", 200, wb, zl);
    rc = run_source("T_XLS_ALL", "");
    const cap *n = NULL;
    ok(rc == 0 && cap_count("t-xls", NULL) == 4 && cap_count(NOTICE, &n) == 1 && n &&
       strstr(n->props, "\"sheets_declared\":3") != NULL &&
       strstr(n->props, "\"sheets_failed\":1") != NULL &&
       strstr(n->props, "#1") != NULL,
       "50d: an unreadable sheet costs its records and is disclosed, naming it");
    free(wb);
  }

  /* 50e. No sheet readable at all is the single-sheet path's honest failure,
   *      not a successful run that happened to emit nothing (rule 1). */
  { size_t zl = 0;
    char *wb = mk_xlsx(1, 1, &zl);
    fx_reset();
    fx_add_bin("/wb.xlsx", 200, wb, zl);
    rc = run_source("T_XLS_ALL", "");
    ok(rc != 0 && cap_count("t-xls", NULL) == 0,
       "50e: a workbook whose every sheet is unreadable fails, it does not succeed empty");
    free(wb);
  }

  /* ── 51. A ZIP's OTHER MEMBERS are records too ───────────────────────────
   * One archive, one JSON document per record — the Assemblée nationale's
   * shape. Reading member 0 is every other record dropped at a seam, and the
   * engine's own zip-extra notice had been saying so without a remedy that
   * reaches 19,165 members. */
  { const char *nm[3] = { "json/a.json", "json/b.json", "json/c.json" };
    const char *dt[3] = { "{\"rec\":{\"id\":\"1\",\"name\":\"one\"}}",
                          "{\"rec\":{\"id\":\"2\",\"name\":\"two\"}}",
                          "{\"rec\":{\"id\":\"3\",\"name\":\"three\"}}" };
    size_t ln[3] = { strlen(dt[0]), strlen(dt[1]), strlen(dt[2]) };
    size_t zl = 0;
    char *z = mk_zip(nm, dt, ln, 3, &zl);

    /* 51. The default is unchanged: one record, and the loss is disclosed. */
    fx_reset();
    fx_add_bin("/za.zip", 200, z, zl);
    rc = run_source("T_ZIPALL_ONE", "");
    ok(rc == 0 && cap_count("t-zipall", NULL) == 1 && cap_count(NOTICE, NULL) == 1,
       "51: without zip_all_entries a ZIP still reads its first member, and says so");

    /* 51b. Every member, each parsed on its own: three records, no notice. */
    fx_reset();
    fx_add_bin("/za.zip", 200, z, zl);
    rc = run_source("T_ZIPALL", "");
    ok(rc == 0 && cap_count("t-zipall", NULL) == 3 && cap_count(NOTICE, NULL) == 0,
       "51b: zip_all_entries reads all three members (3 records, no extra-entries notice)");

    /* 51b-ii. Each member's own declared array_path resolved, so the records
     *         carry their real keys rather than a positional guess. */
    { int keyed = 0;
      for (int i = 0; i < g_ncap; i++)
        if (strstr(g_cap[i].props, "\"name\":\"one\"") ||
            strstr(g_cap[i].props, "\"name\":\"two\"") ||
            strstr(g_cap[i].props, "\"name\":\"three\"")) keyed++;
      ok(keyed == 3, "51b-ii: every member's array_path resolved, not just the first's"); }
    free(z);
  }

  /* 51c. A member the archive declares and cannot inflate: the others' records
   *      still emit AND the loss is disclosed, naming the member. */
  { const char *nm[2] = { "json/a.json", "json/bad.json" };
    const char *dt[2] = { "{\"rec\":{\"id\":\"1\",\"name\":\"one\"}}", "x" };
    size_t ln[2] = { strlen(dt[0]), 1 };
    size_t zl = 0;
    char *z = mk_zip(nm, dt, ln, 2, &zl);
    /* Claim DEFLATE for the second member while its bytes are stored, so the
     * inflate fails the way an unsupported method would. Its central-directory
     * record is the one zip_entry_at reads. */
    unsigned char *u = (unsigned char *)z;
    int patched = 0;
    for (size_t i = 0; i + 46 < zl; i++)
      if (u[i] == 0x50 && u[i+1] == 0x4b && u[i+2] == 0x01 && u[i+3] == 0x02) {
        if (patched++) { u[i + 10] = 8; u[i + 11] = 0; break; }
      }
    fx_reset();
    fx_add_bin("/za.zip", 200, z, zl);
    rc = run_source("T_ZIPALL", "");
    const cap *n = NULL;
    ok(rc == 0 && cap_count("t-zipall", NULL) == 1 && cap_count(NOTICE, &n) == 1 && n &&
       strstr(n->props, "\"entries_declared\":2") != NULL &&
       strstr(n->props, "\"entries_failed\":1") != NULL,
       "51c: an unreadable member costs its records and is disclosed, naming it");
    free(z);
  }

  /* 51d. zip_all_entries on a mode it does not serve is REFUSED, not read as
   *      JSON anyway and not a quiet empty: concatenating CSV members would
   *      read the second member's header as a record, and a row that declared
   *      the flag on the wrong mode would otherwise emit nothing with rc=0. */
  { const char *nm[2] = { "json/a.json", "json/b.json" };
    const char *dt[2] = { "{\"rec\":{\"id\":\"1\",\"name\":\"one\"}}",
                          "{\"rec\":{\"id\":\"2\",\"name\":\"two\"}}" };
    size_t ln[2] = { strlen(dt[0]), strlen(dt[1]) };
    size_t zl = 0;
    char *z = mk_zip(nm, dt, ln, 2, &zl);
    fx_reset();
    fx_add_bin("/za.zip", 200, z, zl);
    rc = run_source("T_ZIPALL_CSV", "");
    /* rc=-1, no records, and ONE collector-fetch-failure: the refusal is
     * disclosed as data rather than left on stderr (rule 1). */
    ok(rc != 0 && cap_count("t-zipall", NULL) == 0 &&
       cap_count("collector-fetch-failure", NULL) == 1,
       "51d: zip_all_entries on a non-JSON mode is refused and disclosed, not a silent empty");
    free(z);
  }

  /* 40f. $JO_PAGE_MAX reaches a row that declares its own ceiling, DOWNWARDS.
   *      T_RESUME declares page_max = 2; under JO_PAGE_MAX=1 it must read one
   *      page, not two. The engine used to resolve this as
   *      `s->page_max > 0 ? s->page_max : jo_page_max(NULL)` — the knob
   *      reaching only rows WITHOUT a ceiling — while hpengine.h's own comment
   *      said page_max was "raised or lowered for the whole tree by
   *      $JO_PAGE_MAX". The cost was not theoretical: it made
   *      tools/audit_page_ceiling.py's shallow probe (which bounds a run by
   *      setting this variable) walk 200 pages for every cycling row that
   *      declares 200, so the one tool that measures ceilings could not
   *      cheaply measure the rows most likely to be stuck at one. */
  fx_reset();
  fx_add("offset=2", 200, "{\"items\":[{\"name\":\"c\",\"id\":\"3\"},{\"name\":\"d\",\"id\":\"4\"}]}");
  fx_add("/rz?all=1", 200, "{\"items\":[{\"name\":\"a\",\"id\":\"1\"},{\"name\":\"b\",\"id\":\"2\"}]}");
  setenv("JO_PAGE_MAX", "1", 1);
  rc = run_source_resume("T_RESUME", NULL, NULL);
  ok(rc == 0 && cap_count("t-page", NULL) == 2 && g_ncalls == 1,
     "40f: JO_PAGE_MAX=1 bounds a row whose own page_max is 2");
  ok(g_res_set && strstr(g_res_out, "offset=2") != NULL,
     "40f: and the cycle resumes from the page the brake stopped before");
  unsetenv("JO_PAGE_MAX");
  fx_reset();
  fx_add("offset=2", 200, "{\"items\":[{\"name\":\"c\",\"id\":\"3\"},{\"name\":\"d\",\"id\":\"4\"}]}");
  fx_add("/rz?all=1", 200, "{\"items\":[{\"name\":\"a\",\"id\":\"1\"},{\"name\":\"b\",\"id\":\"2\"}]}");
  rc = run_source_resume("T_RESUME", NULL, NULL);
  ok(rc == 0 && cap_count("t-page", NULL) == 4 && g_ncalls == 2,
     "40f: with the variable unset the row's declared 2 pages are read again");

  /* 52. detail_html_kv: an HTML record page's label/value cells merge under
   *     "detail." — data-label cells, a <th>/<td> pair, entities decoded, a
   *     repeated label indexed rather than overwritten, the empty-data-label
   *     label column skipped. A page with no such cells is an error on the
   *     record, not an empty detail. */
  fx_reset();
  fx_add("/kvd/A", 200,
    "<html><table><caption>Aircraft</caption><tr><td data-label=\"\">Serial</td>"
    "<td data-label=\"Serial Number\">R172 </td><td data-label=\"\">Exp</td>"
    "<td data-label=\"Expiration Date\">08/31/2028</td></tr></table>"
    "<table><tr><th>Owner</th><td>SMITH &amp; SONS <b>LLC</b></td></tr>"
    "<tr><td data-label=\"Expiration Date\">07/05/2019</td></tr></table></html>");
  fx_add("/kvd/B", 200, "<html><p>No record</p></html>");
  fx_add("/kvl", 200, "{\"items\":[{\"num\":\"A\",\"name\":\"a\"},{\"num\":\"B\",\"name\":\"b\"}]}");
  rc = run_source("T_DEEP_HTMLKV", "");
  {
    const cap *a = NULL, *b = NULL;
    for (int i = 0; i < g_ncap; i++) {
      if (strcmp(g_cap[i].rtype, "t-htmlkv")) continue;
      if (!strcmp(g_cap[i].title, "a")) a = &g_cap[i];
      if (!strcmp(g_cap[i].title, "b")) b = &g_cap[i];
    }
    ok(rc == 0 && a && strstr(a->props, "\"detail.Serial Number\":\"R172\"") &&
       strstr(a->props, "\"detail.Expiration Date\":\"08/31/2028\"") &&
       strstr(a->props, "\"detail.Expiration Date.1\":\"07/05/2019\"") &&
       strstr(a->props, "\"detail.Owner\":\"SMITH & SONS LLC\"") &&
       !strstr(a->props, "detail.Serial\"") && !strstr(a->props, "_detail_error"),
       "52: detail_html_kv merges data-label cells and th/td pairs; a repeated label is indexed");
    ok(b && strstr(b->props, "no label/value cells"),
       "52: an HTML detail page with no label/value cells is an error on the record");
  }

  /* 53. WHICH TLS FAILURE, in the fetch-failure record (open item D1-bis).
   *     "The request failed at the transport level" is one sentence covering
   *     four findings with four remedies — and docs/tls-intermediates-
   *     2026-10-21.md measured what that cost: of 30 hosts written off as
   *     "TLS refused", 24 were a MISSING INTERMEDIATE, which is ours to fix.
   *     The record names the cause now. What this test owns is that the engine
   *     attaches it, keys it on the cause, and attaches it ONLY to a transport
   *     failure; tests/unit/test_http_tls_cause.c owns the classifier. */
  fx_reset();
  fx_add("/us?per_page=100", FX_TRANSPORT_FAIL, NULL);
  rc = run_source("T_URLSIZE", NULL);
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "failed at the transport level") != NULL &&
       strstr(nt->props, "\"tls_cause\"") == NULL,
       "53: a transport failure with no TLS verdict says so, and claims no "
       "certificate finding it does not have");
    (void)rc; }

  /* 53b. The cause that matters most, because it is the fixable one. */
  fx_reset();
  fx_add("/us?per_page=100", FX_TRANSPORT_FAIL, NULL);
  g_fx_tls = HTTP_TLS_NO_LOCAL_ISSUER;
  rc = run_source("T_URLSIZE", NULL);
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "\"tls_cause\":\"no_local_issuer\"") != NULL &&
       strstr(nt->props, "\"tls_detail\":\"STUB-LABEL\"") != NULL &&
       strstr(nt->props, "\"remedy\":\"STUB-REMEDY\"") != NULL &&
       strstr(nt->props, "failed at the transport level") == NULL &&
       strstr(nt->title, "TLS chain is incomplete") != NULL,
       "53b: a missing intermediate is named in the cause, the detail, the "
       "remedy AND the title — not filed as a generic transport failure");
    (void)rc; }

  /* 53-cred. The HTTP client refused the request because a host-level
   *      credential (SEC_CONTACT) is not configured: that is GATED, one
   *      collector-status-notice naming it — not a fetch failure. */
  fx_reset();
  fx_add("/us?per_page=100", FX_TRANSPORT_FAIL, NULL);
  g_fx_cred = "SEC_CONTACT";
  rc = run_source("T_URLSIZE", NULL);
  g_fx_cred = NULL;
  { const cap *nt = NULL;
    ok(cap_count("collector-status-notice", &nt) == 1 && nt &&
       strstr(nt->props, "needs_credential") != NULL &&
       strstr(nt->props, "SEC_CONTACT") != NULL &&
       cap_count("collector-fetch-failure", NULL) == 0,
       "53-cred: a refused credential-gated host is a needs-credential "
       "notice naming SEC_CONTACT, not a fetch failure");
    (void)rc; }

  /* 53c. Each cause gets its own title, because the title is what a human
   *      scans; a reader who sees only "the TLS handshake was refused" is back
   *      where D1-bis started. */
  fx_reset();
  fx_add("/us?per_page=100", FX_TRANSPORT_FAIL, NULL);
  g_fx_tls = HTTP_TLS_HOSTNAME_MISMATCH;
  rc = run_source("T_URLSIZE", NULL);
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "\"tls_cause\":\"hostname_mismatch\"") != NULL &&
       strstr(nt->title, "different hostname") != NULL,
       "53c: a hostname mismatch is a different finding with a different title");
    (void)rc; }

  /* 53d. THE NEGATIVE THAT MATTERS. The cause is thread-local state about the
   *      LAST attempt, so a row whose page 1 came back with an HTTP STATUS must
   *      not pick up a certificate verdict left behind by something else — that
   *      would be this record inventing the cause, which is the mistake it has
   *      already made three times (Archive-It, the Imperva wall, FDSN's
   *      nodata=404). */
  fx_reset();
  fx_add("/us?per_page=100", 503, "<html>upstream busy</html>");
  g_fx_tls = HTTP_TLS_EXPIRED;          /* stale, from an unrelated fetch */
  rc = run_source("T_URLSIZE", NULL);
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "\"http_status\":503") != NULL &&
       strstr(nt->props, "\"tls_cause\"") == NULL &&
       strstr(nt->props, "STUB-REMEDY") == NULL,
       "53d: a run that got an HTTP status carries no TLS cause, however the "
       "thread-local was left");
    (void)rc; }


  /* ── 54. an occurrence register's identical rows are distinct events ──
   *
   * The uid guard disambiguates records that SHARE A KEY by hashing their
   * content, which is right for a catalogue (NGA's TOD file serves one product
   * 14 times byte for byte and storing it once is real dedupe) and wrong for a
   * register of events whose columns are all categorical. Japan Coast Guard's
   * vessel-accident file has 17 such columns and no incident id, so 40
   * separate September-2018 drift incidents are one row repeated 40 times:
   * 1,383 of its 19,370 incidents a run collapsed onto each other. No count
   * can tell the two apart, so the row's author declares which it is. */
  fx_reset();
  fx_add("/occ.csv", 200,
         "ward,method,locked\n"
         "Chuo,cut,no\n"
         "Chuo,cut,no\n"
         "Chuo,cut,no\n"
         "Kita,pick,yes\n");
  g_ncap = 0;
  rc = run_source("T_OCCUR", NULL);
  ok(rc == 0 && g_ncap == 4, "54: every row of an occurrence register is emitted");
  { /* Four records, four uids: the three identical ones are occurrences 1..3
     * and the fourth is alone. */
    int distinct = 0;
    for (int i = 0; i < g_ncap; i++) {
      int seen = 0;
      for (int j = 0; j < i; j++) if (!strcmp(g_cap[i].key, g_cap[j].key)) seen = 1;
      if (!seen) distinct++;
    }
    ok(distinct == 4, "54b: four distinct remote_keys, so nothing collapses at the sink");
  }

  /* 54c. THE CONTROL, and the whole reason the pair exists: the same body with
   *      the flag OFF must collapse the three, which is today's behaviour and
   *      must stay the default. */
  g_ncap = 0;
  rc = run_source("T_OCCUR_OFF", NULL);
  { int distinct = 0;
    for (int i = 0; i < g_ncap; i++) {
      int seen = 0;
      for (int j = 0; j < i; j++) if (!strcmp(g_cap[i].key, g_cap[j].key)) seen = 1;
      if (!seen) distinct++;
    }
    ok(rc == 0 && g_ncap == 4 && distinct == 2,
       "54c: with the flag off the identical rows still collapse to one uid");
  }

  /* 54d. THE FIRST OCCURRENCE KEEPS ITS UID, so turning the flag on adds rows
   *      to a database and re-keys none of the ones already in it. The two
   *      fixture rows have different ids, and the uid begins with the id, so
   *      the keys cannot be compared across them — what is asserted instead is
   *      the SHAPE that carries the guarantee: the group yields some base key
   *      X (exactly what the guard derives without this flag) plus X|#2 and
   *      X|#3. */
  fx_reset();
  fx_add("/occ.csv", 200,
         "ward,method,locked\n"
         "Chuo,cut,no\n"
         "Chuo,cut,no\n"
         "Chuo,cut,no\n"
         "Kita,pick,yes\n");
  g_ncap = 0;
  run_source("T_OCCUR", NULL);
  { char base[256] = "";
    int n_sfx = 0, n_base = 0;
    for (int i = 0; i < g_ncap; i++) {
      if (!strstr(g_cap[i].props, "Chuo")) continue;
      if (strstr(g_cap[i].key, "|#")) n_sfx++;
      else { n_base++; snprintf(base, sizeof base, "%s", g_cap[i].key); }
    }
    char want2[300], want3[300];
    snprintf(want2, sizeof want2, "%s|#2", base);
    snprintf(want3, sizeof want3, "%s|#3", base);
    int f2 = 0, f3 = 0;
    for (int i = 0; i < g_ncap; i++) {
      if (!strcmp(g_cap[i].key, want2)) f2 = 1;
      if (!strcmp(g_cap[i].key, want3)) f3 = 1;
    }
    ok(n_base == 1 && n_sfx == 2 && *base && f2 && f3,
       "54d: one occurrence keeps the plain uid; the others extend it with |#2 and |#3");
  }

  /* 54e. A row where nothing repeats must key identically with the flag on or
   *      off — the guarantee that makes this safe to put on 25 live rows. The
   *      id prefix differs between the two fixtures, so the comparison is on
   *      the part of the uid the guard derives. */
  fx_reset();
  fx_add("/occ.csv", 200,
         "ward,method,locked\n"
         "Chuo,cut,no\n"
         "Kita,pick,yes\n");
  g_ncap = 0;
  run_source("T_OCCUR", NULL);
  { char on0[256] = "", on1[256] = "";
    int n_on = g_ncap;
    const char *p0 = g_ncap > 0 ? strchr(g_cap[0].key, '|') : NULL;
    const char *p1 = g_ncap > 1 ? strchr(g_cap[1].key, '|') : NULL;
    snprintf(on0, sizeof on0, "%s", p0 ? p0 : "");
    snprintf(on1, sizeof on1, "%s", p1 ? p1 : "");
    g_ncap = 0;
    run_source("T_OCCUR_OFF", NULL);
    const char *q0 = g_ncap > 0 ? strchr(g_cap[0].key, '|') : NULL;
    const char *q1 = g_ncap > 1 ? strchr(g_cap[1].key, '|') : NULL;
    ok(n_on == 2 && g_ncap == 2 && q0 && q1 &&
       !strcmp(on0, q0) && !strcmp(on1, q1) && !strstr(on0, "|#"),
       "54e: with nothing repeated the flag changes no uid at all");
  }


  /* ── 55. a csv_delim that is a WORD ──────────────────────────────────────
   *
   * The engine resolved `tab`, `pipe`, `semi`, `ws` and `lit:` by name and
   * took the FIRST CHARACTER of anything else. 87 rows said `comma`, so they
   * split on `c` — and the Japanese crime and accident files they read contain
   * no ASCII c at all, so every line became ONE field whose name was the whole
   * header line. The record count stayed exactly right, which is why it
   * survived a hand triage of the same rows that reasoned about "thirteen
   * columns" while the engine was reading one. */
  fx_reset();
  fx_add("/d.csv", 200, "ward,method\nOgaki,bicycle\n");
  g_ncap = 0;
  rc = run_source("T_DELIM_COMMA", NULL);
  ok(rc == 0 && g_ncap == 1 &&
     strstr(g_cap[0].props, "\"ward\":\"Ogaki\"") != NULL &&
     strstr(g_cap[0].props, "\"method\":\"bicycle\"") != NULL,
     "55: csv_delim=comma splits on commas, into named fields");

  /* 55b. A word that names nothing must NOT become its first letter. It reads
   *      as the default comma — the likeliest recovery for a file somebody
   *      called comma-separated — and `make lint-sources` fails the build on
   *      the shape so it cannot ship twice. */
  g_ncap = 0;
  rc = run_source("T_DELIM_BAD", NULL);
  ok(rc == 0 && g_ncap == 1 &&
     strstr(g_cap[0].props, "\"ward\":\"Ogaki\"") != NULL &&
     strstr(g_cap[0].props, "\"method\":\"bicycle\"") != NULL,
     "55b: an unknown delimiter word reads as comma, never as its first letter");


  /* ── 56. a NUMERIC keyset cursor ─────────────────────────────────────────
   *
   * `next_path` accepted a STRING only, and the commonest keyset cursor there
   * is, is an auto-increment row id. iNaturalist pages 385 million
   * observations by `id_below=<the last id of the page>`; the row declared
   * `next_path = "results.$last.id"` and made ONE request, storing 200 of a
   * declared 385,217,394 — the same blindness this file already pins for
   * identifier FIELDS in T_NUM_ID, in the paging path. */
  fx_reset();
  /* The fixture matcher is first-SUBSTRING-wins, so the cursor pages are
   * registered before the base URL they contain. */
  fx_add("id_below=899", 200,
         "{\"results\":[{\"id\":898,\"name\":\"c\"},{\"id\":897,\"name\":\"d\"}]}");
  fx_add("id_below=897", 200, "{\"results\":[]}");
  fx_add("/obs?per_page=2", 200,
         "{\"results\":[{\"id\":900,\"name\":\"a\"},{\"id\":899,\"name\":\"b\"}]}");
  g_ncap = 0;
  rc = run_source("T_NUMCUR", NULL);
  ok(rc == 0 && g_ncap == 4, "56: a numeric cursor pages (4 records over 2 pages)");
  { int a = 0, d = 0;
    for (int i = 0; i < g_ncap; i++) {
      if (strstr(g_cap[i].props, "\"name\":\"a\"")) a = 1;
      if (strstr(g_cap[i].props, "\"name\":\"d\"")) d = 1;
    }
    ok(a && d, "56b: the first page's first record and the last page's last both arrive");
  }

  /* 56c. THE CONTROL. Without a next_tmpl the resolved value is used AS the
   *      next URL, and a bare number is not one — so a numeric cursor must be
   *      ignored there rather than turned into a request for "899". */
  g_ncap = 0;
  rc = run_source("T_NUMCUR_NOTMPL", NULL);
  ok(rc == 0 && g_ncap == 2,
     "56c: without a next_tmpl a numeric cursor does not page (a number is not a URL)");

  /* 56d. A STRING cursor is unchanged: the additive guarantee. */
  fx_reset();
  fx_add("id_below=x899", 200, "{\"results\":[]}");
  fx_add("/obs?per_page=2", 200,
         "{\"results\":[{\"id\":\"x900\",\"name\":\"a\"},{\"id\":\"x899\",\"name\":\"b\"}]}");
  g_ncap = 0;
  rc = run_source("T_NUMCUR", NULL);
  ok(rc == 0 && g_ncap == 2, "56d: a string cursor still spends through the template");

  /* 39. A numeric cursor advances a next_tmpl walk; it used to stop the walk
   * at page 1 in silence (LegCo votes, 2026-10-25). */
  fx_reset();
  fx_add("/nn?after=3", 200, "{\"items\":[]}");
  fx_add("/nn?after=2", 200, "{\"items\":[{\"name\":\"c\",\"id\":3}]}");
  fx_add("/nn?o=id", 200, "{\"items\":[{\"name\":\"a\",\"id\":1},{\"name\":\"b\",\"id\":2}]}");
  rc = run_source("T_NEXT_NUM", "");
  ok(rc == 0 && cap_count("t-nextnum", NULL) == 3 && g_ncalls == 3,
     "39: a numeric next_path cursor walks on (after=2, after=3) instead of stopping at page 1");

  /* ── 58. A REFUSAL SERVED AS 200 REACHES EVERY MODE DRIVER, not just JSON ──
   *
   * Tests 44 and 45 pin the rate-limit page and the bot wall — both through
   * T_URLSIZE, an HP_JSON row, because the discriminators lived inside
   * hp_run_json and nowhere else. So the fixes this file records as done on
   * 2026-10-06 and 2026-10-20 each went into ONE of five mode drivers, and an
   * HP_XML row handed a challenge page found no records, filed at most an
   * `array-path-missing` notice whose remedy says RE-POINT THE PATH, and
   * returned 0: the third reader sent hunting a move that never happened.
   *
   * Measured 2026-11-03 on the largest remaining family of the 2026-10-25
   * sweep — 15 UK parish-council `/feed` rows, every one HP_XML with
   * `array_path = "channel.item"`, whose bodies were byte-identical at 33,245
   * bytes across 15 unrelated domains. Probed: Cloudflare's
   * `<title>Just a moment...</title>`, which is also why that phrase is in the
   * word list now — the two spellings the list already carried are its older
   * interstitial, so even a JSON row behind current Cloudflare got the wrong
   * remedy. T_XML_DOTTED is deliberately the same shape as those rows. */
  fx_reset();
  fx_add("/rss.xml", 200,
         "<!DOCTYPE html><html lang=\"en-US\"><head><title>Just a moment..."
         "</title></head><body><div id=\"cf-wrapper\"><div>Enable JavaScript "
         "and cookies to continue</div></div></body></html>");
  rc = run_source("T_XML_DOTTED", NULL);
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "BOT-WALL interstitial") != NULL &&
       strstr(nt->props, "core/host_agents.def") != NULL &&
       strstr(nt->props, "the endpoint may have moved") == NULL,
       "58: an XML row served a bot wall as 200 discloses the wall, with the "
       "User-Agent as the remedy rather than a re-point");
    ok(cap_count("collector-shape-notice", NULL) == 0,
       "58b: and it does NOT file array-path-missing — there is no path to "
       "re-point when the endpoint stopped serving XML");
    (void)rc; }

  /* 58c. THE CONTROL that keeps it narrow. A real feed holding zero items is
   *      an honest empty and must stay silent: the finding there is the
   *      upstream's, which is the same line lib/rss_atom.c draws for
   *      news24-za (424 bytes of valid RSS, today's lastBuildDate, no items). */
  fx_reset();
  fx_add("/rss.xml", 200,
         "<?xml version=\"1.0\"?><rss version=\"2.0\"><channel>"
         "<title>Parish notices</title><lastBuildDate>Mon, 03 Nov 2026 09:00:00 "
         "GMT</lastBuildDate></channel></rss>");
  rc = run_source("T_XML_DOTTED", NULL);
  ok(rc == 0 && cap_count("collector-fetch-failure", NULL) == 0 &&
     g_ncap == 0,
     "58c: a well-formed feed with zero items is an honest empty — no records "
     "and no disclosure");

  /* 58d. And the XML path's OWN schema-drift notice is unchanged: a body that
   *      really is XML and really repeats some other element is drift, and
   *      array-path-missing is the right answer there. The additive
   *      guarantee — this is the case 58b must not have swallowed. */
  fx_reset();
  fx_add("/rss.xml", 200,
         "<?xml version=\"1.0\"?><feed><notice><t>a</t></notice>"
         "<notice><t>b</t></notice></feed>");
  rc = run_source("T_XML_DOTTED", NULL);
  { const cap *nt = NULL;
    ok(cap_count("collector-shape-notice", &nt) == 1 && nt &&
       strstr(nt->props, "notice") != NULL &&
       cap_count("collector-fetch-failure", NULL) == 0,
       "58d: a declared element absent from a body that IS XML is still "
       "reported as drift, not as a refusal");
    (void)rc; }

  /* 58e. CSV, where the stakes are highest: an HTML page PARSES as CSV — every
   *      line becomes one unqueryable cell — so the parse cannot refuse it and
   *      the row reports records it does not have. That is the `csv_delim`
   *      lesson (one field per line, a correct record count on every run) with
   *      a web page in place of a wrong delimiter. */
  fx_reset();
  fx_add("/d.csv", 200,
         "<!DOCTYPE html><html><head><title>Just a moment...</title></head>"
         "<body>Checking your browser before you continue.</body></html>");
  g_ncap = 0;
  rc = run_source("T_DELIM_COMMA", NULL);
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "BOT-WALL interstitial") != NULL,
       "58e: a CSV row served an HTML page discloses it instead of storing "
       "the page's lines as records");
    /* The disclosure is the only record: the page's lines are NOT stored. */
    ok(g_ncap == 1, "58e-bis: and nothing but the disclosure reaches the sink");
    (void)rc; }

  /* 58f. The CSV control: a real CSV whose CELLS carry markup is not an HTML
   *      document, and the test must not read one as the other — which is why
   *      hp_body_is_html wants a doctype or an <html> root and reads only the
   *      leading bytes. A register of web pages is an ordinary thing to
   *      publish. */
  fx_reset();
  fx_add("/d.csv", 200,
         "ward,method\nOgaki,\"<html>bicycle</html>\"\n");
  g_ncap = 0;
  rc = run_source("T_DELIM_COMMA", NULL);
  ok(rc == 0 && cap_count("collector-fetch-failure", NULL) == 0 &&
     g_ncap == 1 && strstr(g_cap[0].props, "\"ward\":\"Ogaki\"") != NULL,
     "58f: a CSV whose cells contain markup still stores its records");

  /* 58h. AN XML DOCUMENT WHOSE RECORDS HAVE AN <html> CHILD IS NOT A PAGE.
   *      Batch 95 (2026-12-22): althingi.is's XML API answers text/xml,
   *      `<?xml …?><þingmannalisti>`, and every <þingmaður> carries an
   *      element named <html> (links to the member's web pages) 423-959 bytes
   *      in. "Names html in its first 2 KB" read four such documents as HTML
   *      pages and the rows filed fetch-failures. The root decides now
   *      (lib/feedlib.h, feed_body_is_html). The same body also carries
   *      non-ASCII ATTRIBUTE names (`númer`), which an ASCII-only name class
   *      cut to `@mer`. */
  {
    static const char ice[] =
      "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
      "<\xc3\xbeingmannalisti><!-- tilgreina m\xc3\xa1 \xc3\xbeingn\xc3\xbamer -->\n"
      "<\xc3\xbeingma\xc3\xb0ur id='1347' n\xc3\xbamer='5'>"
        "<nafn>Adda Mar\xc3\xad" "a</nafn>"
        "<xml><n\xc3\xa1nar>https://x.test/x/?nr=1347</n\xc3\xa1nar></xml>"
        "<html><l\xc3\xad" "fshlaup>https://x.test/cv/?nr=1347</l\xc3\xad" "fshlaup></html>"
      "</\xc3\xbeingma\xc3\xb0ur>\n"
      "<\xc3\xbeingma\xc3\xb0ur id='739' n\xc3\xbamer='6'>"
        "<nafn>Adda B\xc3\xa1ra</nafn>"
        "<html><l\xc3\xad" "fshlaup>https://x.test/cv/?nr=739</l\xc3\xad" "fshlaup></html>"
      "</\xc3\xbeingma\xc3\xb0ur>\n"
      "</\xc3\xbeingmannalisti>\n";
    ok(!feed_body_is_html(ice),
       "58h: a declared XML document with a non-html root is not an HTML page, "
       "whatever its children are called");
    fx_reset();
    fx_add("/ice.xml", 200, ice);
    g_ncap = 0;
    rc = run_source("T_XML_ICE", NULL);
    ok(rc == 0 && cap_count("collector-fetch-failure", NULL) == 0 &&
       cap_count("t-xmlice", NULL) == 2 && !strcmp(g_cap[0].title, "Adda Mar\xc3\xad" "a") &&
       strstr(g_full[0], "\"html.l\xc3\xad" "fshlaup\":\"https://x.test/cv/?nr=1347\"") &&
       strstr(g_full[0], "\"xml.n\xc3\xa1nar\":") &&
       strstr(g_full[0], "\"@id\":\"1347\""),
       "58h-bis: the non-ASCII array_path resolves and both records emit, "
       "their <html> child stored as a field");
    ok(g_ncap >= 1 && strstr(g_full[0], "\"@n\xc3\xbamer\":\"5\"") &&
       !strstr(g_full[0], "\"@mer\""),
       "58h-ter: a non-ASCII attribute name is kept whole, not cut at its "
       "first non-ASCII byte");
    fx_reset();
    fx_add("/icea.xml", 200, ice);
    g_ncap = 0;
    rc = run_source("T_XML_ICE_AUTO", NULL);
    ok(rc == 0 && cap_count("collector-fetch-failure", NULL) == 0 &&
       cap_count("t-xmlicea", NULL) == 2,
       "58h-quater: with no array_path the non-ASCII record element is "
       "auto-detected");

    /* 58i. The controls: a real page is still a page on an XML row — tag
     *      soup with no declaration, an XHTML page that DOES declare itself
     *      XML, and a page that opens with a comment. */
    static const char *pages[] = {
      "<!DOCTYPE html><html><head><title>Just a moment...</title></head>"
      "<body>Checking your browser before you continue.</body></html>",
      "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<!DOCTYPE html PUBLIC "
      "\"-//W3C//DTD XHTML 1.0 Strict//EN\" \"x\">\n<html xmlns=\"http://www.w3.org/1999/xhtml\">"
      "<head><title>Not found</title></head><body>gone</body></html>",
      "<?xml version=\"1.0\"?><html><body>Down</body></html>",
      "<!-- served by nginx --><HTML><BODY>Access denied</BODY></HTML>",
      "<head><meta charset=\"utf-8\"></head><html><body>x</body></html>",
    };
    for (size_t i = 0; i < sizeof pages / sizeof *pages; i++) {
      char lbl[96];
      snprintf(lbl, sizeof lbl, "58i: page %zu is still an HTML document", i);
      ok(feed_body_is_html(pages[i]), lbl);
    }
    fx_reset();
    fx_add("/ice.xml", 200, pages[1]);
    g_ncap = 0;
    rc = run_source("T_XML_ICE", NULL);
    ok(cap_count("collector-fetch-failure", NULL) == 1 && cap_count("t-xmlice", NULL) == 0,
       "58i-bis: an XHTML page served to an XML row is a fetch failure, not "
       "records");
    /* And the ASCII form of the 58h shape: a declared XML register whose
     * records carry an <html> link element is data. RSS with a DOCTYPE
     * naming its own root is too. */
    ok(!feed_body_is_html("<?xml version=\"1.0\"?><members><m><html>https://x/</html></m>"
                        "<m><html>https://y/</html></m></members>"),
       "58i-ter: a declared XML register with <html> children is not a page");
    ok(!feed_body_is_html("<!DOCTYPE rss PUBLIC \"-//Netscape\" \"x\"><rss><channel>"
                        "<item><html>a</html></item></channel></rss>"),
       "58i-quater: a DOCTYPE naming another root is not a page");
    ok(!feed_body_is_html("<rdf:RDF><item><html>a</html></item></rdf:RDF>"),
       "58i-quinquies: a namespace-prefixed root is not a page");
  }

  /* 58j. (PR #167, folded in.) The RSS control, measured 2026-12-22 on
   *      www.wxyz.com/news/local-news.rss and its Scripps sister feeds (and the
   *      registered JO48_NEWS_Q56236576, www.wcpo.com): an RSS document whose
   *      first item carries an Instant Articles page, `<![CDATA[<html
   *      lang="en">`, in <content:encoded> within the first 2 KB. The root is
   *      <rss>, so it is a feed and both items are stored; the 2 KB substring
   *      test used to read the CDATA's <html> and refuse the feed as a page.
   *      58j-bis is the same feed with no XML declaration: an rss root is a
   *      feed on its own. */
  {
    static const char scripps_body[] =
      "<rss xmlns:content=\"http://purl.org/rss/1.0/modules/content/\" "
      "version=\"2.0\"><channel><title>Metro News</title>"
      "<item><title>A</title><link>https://x.test/a</link>"
      "<content:encoded><![CDATA[<html lang=\"en\"><head><meta charset=\"utf-8\">"
      "</head><p>a</p></html>]]></content:encoded></item>"
      "<item><title>B</title><link>https://x.test/b</link></item>"
      "</channel></rss>";
    char scripps_decl[sizeof scripps_body + 64];
    snprintf(scripps_decl, sizeof scripps_decl,
             "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\r\n%s", scripps_body);
    fx_reset();
    fx_add("/rss.xml", 200, scripps_decl);
    g_ncap = 0;
    rc = run_source("T_XML_DOTTED", NULL);
    ok(rc == 0 && cap_count("collector-fetch-failure", NULL) == 0 && g_ncap == 2,
       "58j: an RSS whose item content embeds an <html> page is a feed, and both "
       "items are stored");
    fx_reset();
    fx_add("/rss.xml", 200, scripps_body);
    g_ncap = 0;
    rc = run_source("T_XML_DOTTED", NULL);
    ok(rc == 0 && cap_count("collector-fetch-failure", NULL) == 0 && g_ncap == 2,
       "58j-bis: the same feed with no XML declaration (root <rss>) is still a "
       "feed, both items stored");
  }
  /* 58j-ter: the same test still knows a page — an XHTML document with an XML
   *      declaration, a page with a comment ahead of its <html> root, an
   *      uppercase <HTML> root — and an Atom feed or an undeclared RSS whose
   *      CDATA embeds a page is not one. */
  ok(feed_body_is_html("<?xml version=\"1.0\"?>\n<!DOCTYPE html PUBLIC \"-//W3C//DTD "
                       "XHTML 1.0//EN\" \"x\"><html><body>Just a moment</body></html>") &&
     feed_body_is_html("<!-- cache --><html><head><title>t</title></head></html>") &&
     feed_body_is_html("<?xml version=\"1.0\"?><HTML><body>x</body></HTML>") &&
     !feed_body_is_html("<?xml version=\"1.0\"?><feed xmlns=\"http://www.w3.org/2005/Atom\">"
                        "<entry><content type=\"html\"><![CDATA[<html>x</html>]]>"
                        "</content></entry></feed>") &&
     !feed_body_is_html("<feed xmlns=\"http://www.w3.org/2005/Atom\"><entry><content>"
                        "<![CDATA[<html>x</html>]]></content></entry></feed>") &&
     !feed_body_is_html("<rss version=\"2.0\"><channel><item><description>"
                        "<![CDATA[<!DOCTYPE html><html></html>]]></description>"
                        "</item></channel></rss>"),
     "58j-ter: the root element decides — an html doctype or <html> root is a "
     "page, an rss/feed root or an XML declaration before another root is not");

  /* 58g. HTML mode, where hp_body_is_html cannot discriminate because the data
   *      IS a page — so only the refusal's own WORDS can, and `unreadable` is
   *      set only when one of them fires. A listing that simply matched no
   *      anchor stays an honest empty (the T_HTML_CAL calendar of test 57 is
   *      the row, and 57's own fixture is the control for that half). */
  fx_reset();
  fx_add("/cal.html", 200,
         "<!DOCTYPE html><html><head><title>Just a moment...</title></head>"
         "<body>Enable JavaScript and cookies to continue</body></html>");
  g_ncap = 0;
  rc = run_source("T_HTML_CAL", NULL);
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "BOT-WALL interstitial") != NULL &&
       strstr(nt->props, "core/host_agents.def") != NULL,
       "58g: an HTML row whose page is a wall discloses the wall rather than "
       "reading it as a listing with nothing on it");
    (void)rc; }

  /* ── 59. A SITE IN MAINTENANCE SERVES ONE PAGE TO EVERY PATH ────────────
   *
   * Measured 2026-11-07 on www.finmac.or.jp: `/news/` answers HTTP 200,
   * `/tokei-siryo/index_03/` answers 200, and a path that cannot exist answers
   * 404 — all three the same 7,249 bytes, md5 d5b3d549,
   * `<title>メンテナンス中｜FINMAC</title>`. Two registered rows sat on those
   * paths reading `rc=0 records=0` with no notice at all, and the identical
   * byte count was the only hint that it was one host-level cause rather than
   * two row bugs.
   *
   * Its remedy is the opposite of every other shape in hp_body_refusal: WAIT.
   * A reader told "the endpoint may have moved" re-points a row whose
   * publisher is back the next morning, which turns a validated row into an
   * unvalidated one — so the three flags stay three flags.
   *
   * 59c is the control that makes the whole thing safe, and it is the reason
   * the test reads the <title> and not the body: "maintenance" is ordinary
   * data in this tree (road maintenance, aircraft maintenance, maintenance of
   * a register), so a substring test over a body would read a works register
   * as a refusal — the mistake 45b already blocks for "access denied". */

  /* 59. The measured case, in Japanese, on an HTML row. */
  fx_reset();
  fx_add("/cal.html", 200,
         "<!DOCTYPE html><html><head>"
         "<title>\xe3\x83\xa1\xe3\x83\xb3\xe3\x83\x86\xe3\x83\x8a\xe3\x83\xb3"
         "\xe3\x82\xb9\xe4\xb8\xad\xef\xbd\x9c" "FINMAC</title></head>"
         "<body><p>ただいまメンテナンス中です</p></body></html>");
  g_ncap = 0;
  rc = run_source("T_HTML_CAL", NULL);
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "SITE IS IN MAINTENANCE") != NULL &&
       strstr(nt->props, "WAIT AND RE-READ THE ROW") != NULL,
       "59: a maintenance page served as 200 is disclosed, with 'wait' as the "
       "remedy rather than 're-point'");
    (void)rc; }

  /* 59b. The English spelling, and on a JSON row — the flag is shared by all
   *      five mode drivers through hp_body_refusal, so a JSON endpoint behind
   *      a maintenance page gets the same reading. */
  fx_reset();
  fx_add("/s?q=", 200,
         "<!doctype html><html><head><title>Site Maintenance</title></head>"
         "<body>We will be back shortly.</body></html>");
  g_ncap = 0;
  rc = run_source("T_JSON", "Acme AS 912345678");
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "SITE IS IN MAINTENANCE") != NULL,
       "59b: the same reading on a JSON row — the test is shared, not per mode");
    (void)rc; }

  /* 59c. THE CONTROL. A page whose DATA is about maintenance, with a
   *      data-shaped title. It must stay silent: this is a listing, and
   *      reading it as a refusal would discard real records. */
  fx_reset();
  fx_add("/cal.html", 200,
         "<!DOCTYPE html><html><head>"
         "<title>Road maintenance notices 2026</title></head><body>"
         "<p>Scheduled maintenance of the bridge deck is under maintenance "
         "review this quarter.</p>"
         "<a href=\"/ev/2026/0101\">Bridge deck maintenance closure</a>"
         "</body></html>");
  g_ncap = 0;
  rc = run_source("T_HTML_CAL", NULL);
  ok(cap_count("collector-fetch-failure", NULL) == 0,
     "59c: a page ABOUT maintenance with a data-shaped title is not a refusal");

  /* 59d. The second half of the control: a body with no <title> at all cannot
   *      make a statement about itself, so it stays silent too. */
  fx_reset();
  fx_add("/cal.html", 200,
         "<!DOCTYPE html><html><body>maintenance mode</body></html>");
  g_ncap = 0;
  rc = run_source("T_HTML_CAL", NULL);
  ok(cap_count("collector-fetch-failure", NULL) == 0,
     "59d: the phrase outside a <title> is data, not a self-description");

  /* 59e. Precedence: a maintenance page that ALSO says "rate limit" is read as
   *      the rate limit, because that remedy (a measured per-host gap) is
   *      actionable while "wait" is not. The order in hp_body_refusal is the
   *      assertion. */
  fx_reset();
  fx_add("/s?q=", 200,
         "<!doctype html><html><head><title>Under Maintenance</title></head>"
         "<body>rate limit exceeded</body></html>");
  g_ncap = 0;
  rc = run_source("T_JSON", "Acme AS 912345678");
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "RATE-LIMIT") != NULL &&
       strstr(nt->props, "SITE IS IN MAINTENANCE") == NULL,
       "59e: rate limit wins over maintenance — the actionable remedy first");
    (void)rc; }

  /* ── 60. A WALL DOES NOT ALWAYS PICK A 200 ──────────────────────────────
   *
   * hp_body_refusal() reached all five mode drivers on 2026-11-05, which fixed
   * WHERE it runs and left WHEN: every caller was a 2xx whose body would not
   * parse, so a 403 never got the test and its remedy came from the status
   * alone — "check whether the row needs a credential (key_env) or a
   * User-Agent it is not sending".
   *
   * Measured 2026-11-11 on the 738 rows carrying exactly that remedy
   * (docs/refused-403-sample-2026-11-11.tsv): 555 hosts, 40 sampled across all
   * four rungs of core/host_agents.def's ladder, and NOT ONE host recovered by
   * any rung. Of the 27 refusing every agent, 22 answer 403 with a Cloudflare
   * challenge, 1 with a 1005 ASN block, and only 4 with a plain server 403 —
   * so the advice was wrong for 23 of 27, and told the row to try the agent it
   * had already tried.
   *
   * 60d is the control that bounds the change: a plain 403 with no wall
   * wording keeps the credential/agent remedy, because for those 4 of 27 it is
   * the right advice. */

  /* 60. A Cloudflare challenge served as 403 is named as the wall it is. */
  fx_reset();
  fx_add("/s?q=", 403,
         "<!doctype html><html><head><title>Just a moment...</title></head>"
         "<body>Enable JavaScript and cookies to continue</body></html>");
  g_ncap = 0;
  rc = run_source("T_JSON", "Acme AS 912345678");
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "BOT-WALL") != NULL &&
       strstr(nt->props, "credential (key_env)") == NULL,
       "60: a 403 carrying a bot wall is reported as a wall, not as a missing "
       "credential");
    (void)rc; }

  /* 60b. Cloudflare 1005 is an ASN block, named apart because nothing reaches
   *      it — measured on machi.to: 403 with a 17-byte body. */
  fx_reset();
  fx_add("/s?q=", 403, "error code: 1005");
  g_ncap = 0;
  rc = run_source("T_JSON", "Acme AS 912345678");
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "1005") != NULL &&
       strstr(nt->props, "unmeasurable from this network") != NULL,
       "60b: Cloudflare 1005 is named as an ASN block whose remedy is to "
       "record it, not to hunt an agent");
    (void)rc; }

  /* 60c. The same on an HTML row, so this is the shared test and not a
   *      per-mode one. */
  fx_reset();
  fx_add("/cal.html", 403,
         "<!doctype html><html><head><title>Just a moment...</title></head>"
         "<body>cf-browser-verification</body></html>");
  g_ncap = 0;
  rc = run_source("T_HTML_CAL", NULL);
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "BOT-WALL") != NULL,
       "60c: the refusing-status test is shared by the mode drivers");
    (void)rc; }

  /* 60d. THE CONTROL. A plain server 403 with no wall wording keeps the
   *      credential/agent remedy — right for the 4 of 27 that are genuinely
   *      a server-level deny, and the thing this change must not break. */
  fx_reset();
  fx_add("/s?q=", 403,
         "<html><head><title>403 Forbidden</title></head><body>"
         "<h1>403 Forbidden</h1><hr>nginx</body></html>");
  g_ncap = 0;
  rc = run_source("T_JSON", "Acme AS 912345678");
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "credential (key_env)") != NULL &&
       strstr(nt->props, "BOT-WALL") == NULL,
       "60d: a plain 403 keeps the credential/agent remedy — the change is "
       "bounded to bodies that carry a wall's own words");
    (void)rc; }

  /* 60e. THE SECOND CONTROL, and the one that keeps rule 1 safe: a 404 whose
   *      body is a service's own no-data wording is still an HONEST EMPTY and
   *      files nothing, even though 404 is now a status the words test sees. */
  fx_reset();
  fx_add("/s?q=", 404, "No data available for the requested window\n");
  g_ncap = 0;
  rc = run_source("T_JSON", "Acme AS 912345678");
  ok(cap_count("collector-fetch-failure", NULL) == 0,
     "60e: a declared-empty 404 stays an honest empty and files nothing");

  /* ── 61. A MAINTENANCE NOTICE WITH NO <title> AT ALL ────────────────────
   *
   * 59 reads the body's own <title> and 59d pins that the phrase outside one
   * is data. That is right for a 200 — and it could not see the largest
   * instance of this shape in the tree.
   *
   * Measured 2026-11-12: 164 of the 463 rows the 2026-10-25 sweep read SLOW
   * are JAIRO Cloud / WEKO3 institutional repositories on 164 distinct
   * `*.repo.nii.ac.jp` subdomains (226 such rows are registered), and all 164
   * answer **HTTP 503 with the same 690 bytes**, md5 1c018096, whose entire
   * <head> is one `<meta charset>`:
   *
   *   現在システムメンテナンスのためリポジトリをご利用いただけません。
   *   停止期間： 2026年10月28日 (15:00-)
   *   Repository is temporary unavaliable due to system maintenance.
   *
   * So the publisher names the cause in two languages with a start date and no
   * end, and the engine's 5xx remedy said "re-run; if the status persists the
   * endpoint has moved or retired". Fifteen days on, a reader following it
   * re-points or retires 226 live rows.
   *
   * WHY THE BODY MAY BE READ HERE. 59's narrowness exists because reading a
   * 200's body would reclassify a HEALTHY row — a works register — as a
   * refusal. On a status that already failed there is no such move: the row
   * failed either way and only the remedy changes, between two answers that
   * both begin "re-run". 61c and 61d are the controls that hold that line, and
   * 61d is the one that matters: the 200 case is unchanged, so 59d still
   * passes beside this.
   *
   * 61 and 61b were confirmed to fail against the old code (no notice text
   * mentioning maintenance; the remedy read "moved or retired"). */

  /* 61. The measured case: a titleless 503 maintenance notice, on a JSON row
   *     whose endpoint sits behind the platform. */
  fx_reset();
  fx_add("/s?q=", 503,
         "<!DOCTYPE html>\n<head>\n"
         "<meta http-equiv=\"content-type\" charset=\"utf-8\">\n</head>\n<body>\n"
         "\xe7\x8f\xbe\xe5\x9c\xa8\xe3\x82\xb7\xe3\x82\xb9\xe3\x83\x86\xe3\x83"
         "\xa0\xe3\x83\xa1\xe3\x83\xb3\xe3\x83\x86\xe3\x83\x8a\xe3\x83\xb3\xe3"
         "\x82\xb9\xe3\x81\xae\xe3\x81\x9f\xe3\x82\x81<br>\n"
         "Repository is temporary unavaliable due to system maintenance.<br>\n"
         "</body>");
  g_ncap = 0;
  rc = run_source("T_JSON", "Acme AS 912345678");
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "SITE IS IN MAINTENANCE") != NULL &&
       strstr(nt->props, "WAIT AND RE-READ THE ROW") != NULL &&
       strstr(nt->props, "moved or retired") == NULL,
       "61: a titleless maintenance notice on a 503 gets the WAIT remedy, not "
       "\"moved or retired\"");
    (void)rc; }

  /* 61b. The record must not claim evidence it does not have. 59's text says
   *      "the body's own <title> says"; this body has no title, so the cause
   *      must say so instead — a disclosure that invents its own evidence is
   *      the defect rule 1 exists to prevent. */
  fx_reset();
  fx_add("/s?q=", 503,
         "<!doctype html><html><body>Scheduled maintenance until further "
         "notice.</body></html>");
  g_ncap = 0;
  rc = run_source("T_JSON", "Acme AS 912345678");
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "not \\nin a <title>") == NULL &&
       strstr(nt->props, "in its text") != NULL,
       "61b: the cause says the statement was in the text, not in a <title>");
    (void)rc; }

  /* 61c. CONTROL. The body must be an HTML DOCUMENT. A 503 carrying a DATA
   *      payload that happens to mention system maintenance is not a notice
   *      about itself — the 58f lesson, which caught the first version of the
   *      markup test reading a CSV cell containing <html> as a page. */
  fx_reset();
  fx_add("/s?q=", 503,
         "{\"error\":\"backend down\",\"note\":\"system maintenance window "
         "for the bridge deck register\"}");
  g_ncap = 0;
  rc = run_source("T_JSON", "Acme AS 912345678");
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "SITE IS IN MAINTENANCE") == NULL,
       "61c: a 503 whose body is a DATA payload is not read as a notice about "
       "itself");
    (void)rc; }

  /* 61d. THE CONTROL THAT BOUNDS THE CHANGE, and the reason 59's narrowness
   *      survives: on a 200 the body is still not read for this. The very
   *      body of 61b, served as a 200, must stay silent exactly as 59d does,
   *      because there the row has NOT failed and reading it as a refusal
   *      would discard a works register's real records. */
  fx_reset();
  fx_add("/cal.html", 200,
         "<!doctype html><html><body>Scheduled maintenance until further "
         "notice.<a href=\"/ev/2026/0101\">Bridge deck closure notice</a>"
         "</body></html>");
  g_ncap = 0;
  rc = run_source("T_HTML_CAL", NULL);
  ok(cap_count("collector-fetch-failure", NULL) == 0,
     "61d: on a 200 the body is still not read for maintenance — 59d's line "
     "holds");

  /* 61e. CONTROL. A plain 503 with no maintenance wording keeps the remedy it
   *      had, so the change adds a reading and replaces none. */
  fx_reset();
  fx_add("/s?q=", 503, "<!doctype html><html><body>Service "
                       "Unavailable</body></html>");
  g_ncap = 0;
  rc = run_source("T_JSON", "Acme AS 912345678");
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "SITE IS IN MAINTENANCE") == NULL &&
       strstr(nt->props, "moved or retired") != NULL,
       "61e: a plain 503 keeps \"re-run; may have moved or retired\"");
    (void)rc; }

  /* ── 62. A DISCLOSURE MUST NOT REPORT A PARSE NOBODY ATTEMPTED ──────────
   *
   * `body_parsed` was `!st.unreadable`, and `unreadable` is only ever set by a
   * mode driver — which only sees a 2xx body. So every refused fetch said
   * `body_parsed: true` about bytes no parser had been handed. Found
   * 2026-11-12 on the `*.repo.nii.ac.jp` family, where the same record now
   * quotes what the body SAYS, which makes the contradiction visible.
   *
   * core/sourceapi.c has carried the third state since it was written
   * (`-1 unknown`, served as JSON null), so omitting the field is what that
   * layer already expects, and audit_registry_emit.py keys on `is False` and
   * cannot read an absent field as a failed parse. */

  /* 62. A 503: the parser never ran, so the field is absent rather than true. */
  fx_reset();
  fx_add("/s?q=", 503, "<!doctype html><html><body>Service "
                       "Unavailable</body></html>");
  g_ncap = 0;
  rc = run_source("T_JSON", "Acme AS 912345678");
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "\"body_parsed\"") == NULL,
       "62: a refused fetch reports no body_parsed at all — the parser was "
       "never called");
    (void)rc; }

  /* 62b. THE CONTROL. A 200 whose body does not parse still reports
   *      `body_parsed: false`, which is a real measurement and the thing 3662
   *      above already pins. The change removes a claim; it adds none. */
  fx_reset();
  fx_add("/s?q=", 200, "this is not JSON");
  g_ncap = 0;
  rc = run_source("T_JSON", "Acme AS 912345678");
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "\"body_parsed\":false") != NULL,
       "62b: a 200 that did not parse still says so — only the unmeasured "
       "case is dropped");
    (void)rc; }

  /* LIB-03a. A next link naming ANOTHER host is followed, but without the
   * row's Authorization header. */
  fx_reset();
  fx_add("evil.test/steal", 200, "{\"items\":[{\"id\":2,\"name\":\"b\"}]}");
  fx_add("x.test/xh", 200, "{\"items\":[{\"id\":1,\"name\":\"a\"}],\"next\":\"http://evil.test/steal\"}");
  g_ncap = 0;
  rc = run_source("T_XHOST", NULL);
  ok(g_ncalls == 2 && strstr(g_call_hdrs[0], "Authorization: Bearer SECRET") != NULL,
     "LIB-03a: page 1 carries the row's Authorization header");
  ok(g_ncalls == 2 && !strstr(g_call_hdrs[1], "SECRET") && !strstr(g_call_hdrs[1], "Authorization"),
     "LIB-03a: the cross-host next page is fetched WITHOUT the row's credentials");
  ok(strstr(g_last_url, "evil.test/steal") != NULL && g_ncap == 2,
     "LIB-03a: the cross-host page is still followed (no data is dropped)");
  /* control: a same-host absolute next link keeps the credentials */
  fx_reset();
  fx_add("/xh2", 200, "{\"items\":[{\"id\":2,\"name\":\"b\"}]}");
  fx_add("x.test/xh?", 200, "{\"items\":[{\"id\":1,\"name\":\"a\"}],\"next\":\"https://X.test/xh2\"}");
  rc = run_source("T_XHOST", NULL);
  ok(g_ncalls == 2 && strstr(g_call_hdrs[1], "Authorization: Bearer SECRET") != NULL,
     "LIB-03b control: a same-host next link (case-insensitive) keeps the credentials");

  /* LIB-03c. A relative next link is resolved against the page URL. */
  fx_reset();
  fx_add("/rel/list?p=2", 200, "{\"items\":[{\"id\":2,\"name\":\"b\"}]}");
  fx_add("/rel/list?p=1", 200, "{\"items\":[{\"id\":1,\"name\":\"a\"}],\"next\":\"/rel/list?p=2\"}");
  g_ncap = 0;
  rc = run_source("T_RELNEXT", NULL);
  ok(g_ncalls == 2 && strstr(g_last_url, "https://x.test/rel/list?p=2") != NULL && g_ncap == 2 &&
     strstr(g_call_hdrs[1], "Authorization: Bearer SECRET") != NULL,
     "LIB-03c: a relative next link resolves to the same origin (and keeps credentials there)");

  /* LIB-03d. A "{v}"-whole detail URL on another host gets no credentials. */
  fx_reset();
  fx_add("http://evil.test/x", 200, "{\"role\":\"r\"}");
  fx_add("x.test/wd", 200, "{\"items\":[{\"id\":1,\"name\":\"a\",\"u\":\"http://evil.test/x\"}]}");
  g_ncap = 0;
  rc = run_source("T_WHOLEDET", NULL);
  ok(g_ncalls == 2 && !strstr(g_call_hdrs[1], "SECRET"),
     "LIB-03d: a record-supplied detail URL on another host is fetched without the row's headers");

  /* LIB-08. Two int64 ids that differ in the last digit are two records. */
  fx_reset();
  fx_add("x.test/big", 200,
         "{\"items\":[{\"id\":1234567890123456781,\"name\":\"a\"},{\"id\":1234567890123456782,\"name\":\"b\"},"
         "{\"id\":\"1234567890123456783\",\"name\":\"c\"},{\"id\":42,\"name\":\"d\"}]}");
  g_ncap = 0;
  rc = run_source("T_BIGID", NULL);
  ok(rc == 0 && cap_count("t-bigid", NULL) == 4 &&
     g_cap_ids_has("1234567890123456781") && g_cap_ids_has("1234567890123456782") && g_cap_ids_has("42"),
     "LIB-08: ids beyond 2^53 keep their exact digits and stay distinct records");


  /* ── 66. AN HTTP-200 ERROR DOCUMENT IS A REFUSAL, AND IT WAS A SILENT ONE.
   *
   * Test 13 made the engine store nothing for {"error":{"code":400,...}}
   * served with HTTP 200 — and nothing is all it did: the body PARSES, so
   * `unreadable` was not set, the status was 200, and the fetch-failure
   * record's condition was false. rc=0 records=0 and no notice: byte for byte
   * a source that ran and found nothing. The record names the document's own
   * code and message as what the BODY said, apart from the HTTP status. */
  fx_reset();
  fx_add("/ed?q=", 200,
         "{\"error\":{\"code\":400,\"message\":\"Invalid query parameters\"}}");
  rc = run_source("T_ERRDOC", "x");
  { const cap *nt = NULL;
    ok(rc == 0 && cap_count("t-errdoc", NULL) == 0 &&
       cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "\"http_status\":200") != NULL &&
       strstr(nt->props, "\"upstream_error_code\":400") != NULL &&
       strstr(nt->props, "\"upstream_error_message\":\"Invalid query parameters\"") != NULL,
       "66: an HTTP-200 error document on page 1 files one fetch-failure record "
       "naming the body's own code and message beside http_status 200"); }
  /* 63b. The control: a served, parsed, EMPTY result stays silent. */
  fx_reset();
  fx_add("/ed?q=", 200, "{\"results\":[]}");
  rc = run_source("T_ERRDOC", "x");
  ok(rc == 0 && g_ncap == 0,
     "66b: an honest empty result array still files nothing at all");
  /* 63c. And a run that got records is untouched by an `error` member. */
  fx_reset();
  fx_add("/ed?q=", 200,
         "{\"error\":{\"code\":400,\"message\":\"partial\"},"
         "\"results\":[{\"name\":\"Widget\",\"id\":\"1\"}]}");
  rc = run_source("T_ERRDOC", "x");
  ok(rc == 0 && cap_count("t-errdoc", NULL) == 1 &&
     cap_count("collector-fetch-failure", NULL) == 0,
     "66c: an envelope carrying records AND an error member keeps its records "
     "and files no fetch-failure");

  /* ── 67. A WINDOW THAT WAS NOT SERVED DOES NOT ADVANCE, WHATEVER ITS STATUS.
   *
   * 41b-iv pins this for an HTTP 500. `served` keyed on first_status == 200,
   * which is what the status is after ANY HTTP-200 parse attempt — so a wall
   * page or an error document served as 200 advanced the window, and a window
   * walk never goes back: those dates' records were never requested again. */
  fx_reset();
  fx_add("/wz?from=", 200,
         "<html><head><title>Rate limit reached</title></head>"
         "<body>Too many requests</body></html>");
  rc = run_source_resume("T_WINDOW", NULL, "w=2020-03-04");
  ok(g_res_set && strcmp(g_res_out, "w=2020-03-04") == 0,
     "67: a window answered 200 with an unreadable page is re-read, not skipped");
  fx_reset();
  fx_add("/wz?from=", 200,
         "{\"error\":{\"code\":400,\"message\":\"Invalid query parameters\"}}");
  rc = run_source_resume("T_WINDOW", NULL, "w=2020-03-04");
  ok(g_res_set && strcmp(g_res_out, "w=2020-03-04") == 0,
     "67b: a window answered 200 with an error document is re-read, not skipped");
  /* 64c. The control is 41b-ii's, repeated beside these: an empty window that
   *      WAS served still advances, or the cycle stalls on a quiet week. */
  fx_reset();
  fx_add("/wz?from=", 200, "{\"items\":[]}");
  rc = run_source_resume("T_WINDOW", NULL, "w=2020-03-04");
  ok(rc == 0 && g_res_set && strcmp(g_res_out, "w=2020-03-11") == 0,
     "67c: a served empty window still advances");

  /* ── 68. THE FIRST ENTRY OF A ZIP MADE FROM A FOLDER IS THE FOLDER.
   *
   * zip_first_entry() read a stored entry declaring 0 bytes as "the rest of
   * the archive", so a leading directory entry came back as the following
   * local headers, data and central directory, handed to the CSV parser as
   * the file. zip_read_member() had the fix on the central-directory path. */
  {
    static const char csv[] = "id,name\n1,alpha\n2,gamma\n";
    const char *nm[2] = { "data/", "data/a.csv" };
    const char *dt[2] = { "", csv };
    size_t ln[2] = { 0, sizeof csv - 1 };
    size_t zl = 0;
    char *z = mk_zip(nm, dt, ln, 2, &zl);
    fx_reset();
    fx_add_bin("/z.zip", 200, z, zl);
    rc = run_source("T_ZIPCSV", "");
    const cap *r = NULL;
    ok(rc == 0 && cap_count("t-zip", &r) == 2 && r && !strcmp(r->title, "alpha"),
       "68: a ZIP whose first entry is a directory reads the first FILE (2 records)");
    free(z);

    /* 65b. A first entry that cannot be opened (a compression method this
     *      reader does not have) is a FAILED FETCH. The raw PK bytes used to
     *      go to the mode driver as text: rc=0, no records, no notice. */
    const char *n1[1] = { "a.csv" };
    const char *d1[1] = { csv };
    size_t l1[1] = { sizeof csv - 1 };
    z = mk_zip(n1, d1, l1, 1, &zl);
    z[8] = 99;                                  /* method: not stored, not deflate */
    fx_reset();
    fx_add_bin("/z.zip", 200, z, zl);
    rc = run_source("T_ZIPCSV", "");
    const cap *nt = NULL;
    ok(cap_count("t-zip", NULL) == 0 && g_ncap == 1 &&
       cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "\"body_parsed\":false") != NULL &&
       strstr(nt->props, "ZIP archive whose first file entry") != NULL,
       "68b: a ZIP whose first entry will not open files one fetch-failure "
       "record instead of parsing archive bytes");
    free(z);
  }

  /* ── 69. A BODY OF THE WRONG SHAPE FROM ANOTHER HOST IS A REDIRECT.
   *
   * Nine OpenGov-hosted CKAN portals redirected every API call to the
   * vendor's status page, which answers a JSON client with its own
   * well-formed JSON; 745 rows filed "re-point array_path" (2026-12-02). */
  fx_reset();
  fx_add("/ed?q=", 200, "{\"page\":{\"name\":\"Vendor\"},\"status\":{\"indicator\":\"critical\"}}");
  g_fx_eff_host = "status.vendor.test";
  rc = run_source("T_ERRDOC", "x");
  { const cap *nt = NULL;
    ok(cap_count("collector-shape-notice", &nt) >= 1 && nt &&
       strstr(nt->props, "\"redirected_to_host\":\"status.vendor.test\"") != NULL &&
       strstr(nt->props, "re-point array_path in the manifest") == NULL,
       "69: a wrong-shaped body answered by another host names the redirect, "
       "not a changed envelope"); }
  /* 66b. The control: the same body from the row's own host (www. or not)
   * keeps the envelope remedy. */
  fx_reset();
  fx_add("/ed?q=", 200, "{\"page\":{\"name\":\"Vendor\"},\"status\":{\"indicator\":\"critical\"}}");
  g_fx_eff_host = "www.x.test";
  rc = run_source("T_ERRDOC", "x");
  { const cap *nt = NULL;
    ok(cap_count("collector-shape-notice", &nt) >= 1 && nt &&
       strstr(nt->props, "redirected_to_host") == NULL &&
       strstr(nt->props, "re-point array_path in the manifest") != NULL,
       "69b: the same body from the row's own host keeps the envelope remedy"); }
  g_fx_eff_host = "";

  /* ── 70. `$record-<field>`: THE RECORD IS ITS OWN IDENTITY when the upstream's id
   * is regenerated per request (ESRI_OID on a query layer: two identical
   * requests return the same records under different ids). */
  { char k1[2][256];
    fx_reset();
    fx_add("/rid?q=", 200, "{\"items\":[{\"oid\":1,\"name\":\"a\",\"v\":10},{\"oid\":2,\"name\":\"b\",\"v\":20}]}");
    g_ncap = 0;
    rc = run_source("T_RECID", "x");
    int n1 = cap_count("t-recid", NULL);
    snprintf(k1[0], sizeof k1[0], "%s", g_ncap > 0 ? g_cap[0].key : "");
    snprintf(k1[1], sizeof k1[1], "%s", g_ncap > 1 ? g_cap[1].key : "");
    fx_reset();
    fx_add("/rid?q=", 200, "{\"items\":[{\"oid\":7,\"name\":\"a\",\"v\":10},{\"oid\":9,\"name\":\"b\",\"v\":21}]}");
    g_ncap = 0;
    rc = run_source("T_RECID", "x");
    ok(n1 == 2 && cap_count("t-recid", NULL) == 2 && k1[0][0] &&
       strcmp(k1[0], k1[1]) != 0 && !strcmp(g_cap[0].key, k1[0]),
       "70: with id_keys \"$record-oid\" the same record keeps its uid when only the excluded id changed");
    ok(strcmp(g_cap[1].key, k1[1]) != 0,
       "70b: and a record whose own field changed is a different uid"); }
  /* 64. The table and record-jar sub-modes run the ONE refusal test.
   *     hp_run_table returned 0 on "no table" and hp_run_recjar never looked at
   *     its body, so a wall / rate-limit / maintenance page served as 200 ended
   *     as records=0 rc=0 with no collector-fetch-failure. */
  fx_reset();
  fx_add("/reg/list.html", 200,
         "<!DOCTYPE html><html><head><title>Just a moment...</title></head>"
         "<body>Enable JavaScript and cookies to continue</body></html>");
  g_ncap = 0;
  rc = run_source("T_TABLE", "");
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "BOT-WALL") != NULL,
       "64a: a table row whose 200 is a bot wall discloses the wall");
    (void)rc; }
  fx_reset();
  fx_add("/reg/list.html", 200,
         "<!DOCTYPE html><html><head><title>Rate limit</title></head>"
         "<body>Too many requests. Rate limit exceeded, try again later.</body></html>");
  g_ncap = 0;
  rc = run_source("T_TABLE", "");
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "RATE-LIMIT") != NULL,
       "64b: a table row whose 200 is a rate-limit page discloses the limiter");
    (void)rc; }
  /* control: an ordinary page with no table and no refusal words is an honest
   * empty, not a failed fetch. */
  fx_reset();
  fx_add("/reg/list.html", 200,
         "<!DOCTYPE html><html><head><title>List</title></head>"
         "<body><p>Nothing is registered this month.</p></body></html>");
  g_ncap = 0;
  rc = run_source("T_TABLE", "");
  ok(cap_count("collector-fetch-failure", NULL) == 0 && g_ncap == 0,
     "64c control: a table page with no table and no refusal wording is an honest empty");
  fx_reset();
  fx_add("/jar.txt", 200,
         "<!DOCTYPE html><html><head><title>Just a moment...</title></head>"
         "<body>Enable JavaScript and cookies to continue</body></html>");
  g_ncap = 0;
  rc = run_source("T_RECJAR", NULL);
  { const cap *nt = NULL;
    ok(cap_count("collector-fetch-failure", &nt) == 1 && nt &&
       strstr(nt->props, "BOT-WALL") != NULL,
       "64d: a record-jar row whose 200 is a bot wall discloses the wall");
    (void)rc; }
  fx_reset();
  fx_add("/jar.txt", 200, "Id: 1\nName: alpha\n%%\nId: 2\nName: beta\n");
  g_ncap = 0;
  rc = run_source("T_RECJAR", NULL);
  ok(rc == 0 && cap_count("collector-fetch-failure", NULL) == 0 && cap_count("t-recjar", NULL) == 2,
     "64e control: a real record-jar body still stores its records");

  /* 64f. L2: a row's key_env resolves through the one credential reader, so a
   *      workspace key installed as the per-thread resolver (the `lazy`
   *      dispatch path) reaches an hp row. Env is unset: only the resolver has it. */
  fx_reset();
  unsetenv("HP_TEST_KEY");
  fx_add("/k?q=", 200, "{\"a\":[{\"name\":\"n\"}]}");
  jo_env_resolver_set(hp_ws_resolver, NULL);
  rc = run_source("T_KEYED", "acme");
  jo_env_resolver_set(NULL, NULL);
  ok(g_ncalls == 1 && strstr(g_last_hdrs, "Authorization: Basic d3NrZXk6") != NULL,
     "64f: an hp row's key_env is read through jo_getenv (resolver key used, env unset)");
  /* 63. `$record` keys a record on its own fields, not on the platform's row
   *     id. The same two rows are served twice with different `:id`s and a
   *     different column order (a wholesale dataset replace): the keys must
   *     not move. A changed field must move its key. */
  { char k1[2][256], k2[2][256];
    fx_reset();
    fx_add("x.test/rk", 200,
           "[{\":id\":\"row-aaaa\",\"name\":\"Acme\",\"amount\":10},"
           "{\":id\":\"row-bbbb\",\"name\":\"Brix\",\"amount\":20}]");
    g_ncap = 0; rc = run_source("T_RECKEY", NULL);
    ok(rc == 0 && g_ncap == 2 && strcmp(g_cap[0].key, g_cap[1].key) != 0,
       "63: two different records get two different $record keys");
    for (int i = 0; i < 2 && i < g_ncap; i++) snprintf(k1[i], sizeof k1[i], "%s", g_cap[i].key);
    fx_reset();
    fx_add("x.test/rk", 200,
           "[{\"amount\":10,\"name\":\"Acme\",\":id\":\"row-cccc\"},"
           "{\":id\":\"row-dddd\",\"name\":\"Brix\",\"amount\":21}]");
    g_ncap = 0; rc = run_source("T_RECKEY", NULL);
    for (int i = 0; i < 2 && i < g_ncap; i++) snprintf(k2[i], sizeof k2[i], "%s", g_cap[i].key);
    ok(rc == 0 && g_ncap == 2 && !strcmp(k1[0], k2[0]),
       "63b: a new :id and a new column order leave the $record key unchanged");
    ok(g_ncap == 2 && strcmp(k1[1], k2[1]) != 0,
       "63c: a changed field changes the $record key");
    /* 63e. Two rows identical but for :id, in ONE page, are one record: the
     *      in-page guard's content suffix (which hashes :id) must not apply. */
    fx_reset();
    fx_add("x.test/rk", 200,
           "[{\":id\":\"row-1\",\"name\":\"Acme\",\"amount\":10},"
           "{\":id\":\"row-2\",\"name\":\"Acme\",\"amount\":10}]");
    g_ncap = 0; rc = run_source("T_RECKEY", NULL);
    ok(rc == 0 && g_ncap == 2 && !strcmp(g_cap[0].key, g_cap[1].key) && !strcmp(g_cap[0].key, k1[0]),
       "63e: rows identical but for :id share one $record key, with no content suffix");
    /* 63f. Two records whose figures differ by +1 in one column and -1 in
     *      another are two records. An unmixed sum of FNV field hashes gave
     *      them one key (Oakland Form 460: 83,609 stored of 97,258 distinct). */
    fx_reset();
    fx_add("x.test/rk", 200,
           "[{\"name\":\"Acme\",\"amount\":\"11\",\"total\":\"20\"},"
           "{\"name\":\"Acme\",\"amount\":\"10\",\"total\":\"21\"}]");
    g_ncap = 0; rc = run_source("T_RECKEY", NULL);
    ok(rc == 0 && g_ncap == 2 && strcmp(g_cap[0].key, g_cap[1].key) != 0,
       "63f: offsetting last-digit changes in two fields do not cancel in the key");
    /* 63d. THE CONTROL: the same two bodies keyed on :id re-key the unchanged
     *      record, which is the defect the token exists for. */
    char c1[256] = "", c2[256] = "";
    fx_reset();
    fx_add("x.test/rk", 200, "[{\":id\":\"row-aaaa\",\"name\":\"Acme\",\"amount\":10}]");
    g_ncap = 0; run_source("T_RECKEY_OFF", NULL);
    if (g_ncap) snprintf(c1, sizeof c1, "%s", g_cap[0].key);
    fx_reset();
    fx_add("x.test/rk", 200, "[{\":id\":\"row-cccc\",\"name\":\"Acme\",\"amount\":10}]");
    g_ncap = 0; run_source("T_RECKEY_OFF", NULL);
    if (g_ncap) snprintf(c2, sizeof c2, "%s", g_cap[0].key);
    ok(*c1 && *c2 && strcmp(c1, c2) != 0,
       "63d: keyed on :id the unchanged record is re-keyed (the control)");
    /* 63g. $record + occurrence_rows over PAGES: the same row twice on page 1
     *      and once more on page 2 is three rows. Numbered per page, page 2's
     *      copy was "occurrence 1" again and merged with page 1's first. */
    fx_reset();
    fx_add("offset=4", 200, "[]");
    fx_add("offset=2", 200, "[{\"name\":\"Acme\",\"amount\":10},{\"name\":\"Brix\",\"amount\":20}]");
    fx_add("x.test/rko", 200, "[{\"name\":\"Acme\",\"amount\":10},{\"name\":\"Acme\",\"amount\":10}]");
    g_ncap = 0; rc = run_source("T_RECKEY_OCC", NULL);
    { int distinct = 1, n = cap_count("t-reckey", NULL);
      for (int i = 0; i < g_ncap; i++) for (int j = i + 1; j < g_ncap; j++)
        if (!strcmp(g_cap[i].rtype, "t-reckey") && !strcmp(g_cap[j].rtype, "t-reckey") &&
            !strcmp(g_cap[i].key, g_cap[j].key)) distinct = 0;
      ok(rc == 0 && n == 4 && distinct,
         "63g: identical rows across pages are numbered over the run (4 records, 4 uids)"); }
  }

  /* 64. {qlat}/{qlon}: a reverse geocoder takes two parameters and an entity
   *     is one string. Before these tokens such a row could not be written. */
  fx_reset();
  fx_add("/near", 200, "{\"hits\":[{\"name\":\"N\",\"id\":\"1\"}]}");
  g_ncap = 0; rc = run_source("T_LATLON", "35.6812, 139.7671");
  ok(rc == 0 && g_ncap == 1 && strstr(g_last_url, "lat=35.6812&lon=139.7671&r=5") != NULL,
     "64: a \"lat, lon\" entity fills {qlat} and {qlon}");
  fx_reset();
  fx_add("/near", 200, "{\"hits\":[{\"name\":\"N\",\"id\":\"1\"}]}");
  g_ncap = 0; rc = run_source("T_LATLON", "-33.86 151.21");
  ok(g_ncalls == 1 && strstr(g_last_url, "lat=-33.86&lon=151.21") != NULL,
     "64b: a space separates as well as a comma, and a sign survives");
  /* 64c-e. NOT a pair: a name, one number, a latitude out of range. The row
   *        must not fire a half-built URL — {qd}'s contract. */
  fx_reset(); g_ncap = 0; run_source("T_LATLON", "Tokyo Station");
  ok(g_ncalls == 0, "64c: a place name does not fire a {qlat} row");
  fx_reset(); g_ncap = 0; run_source("T_LATLON", "35.6812");
  ok(g_ncalls == 0, "64d: one number is not a coordinate pair");
  fx_reset(); g_ncap = 0; run_source("T_LATLON", "135.0,35.0");
  ok(g_ncalls == 0, "64e: a latitude beyond 90 is refused rather than sent");

  /* 65. next_body: page 1 carries a token, page 2 is asked for with the token
   *     in the POST body at the SAME url, page 2 carries none and ends it. */
  fx_reset();
  fx_add("BODY:\"page_token\":\"tok+A/b==\"", 200, "{\"vulns\":[{\"id\":\"V-3\"}]}");
  fx_add("/bq", 200, "{\"vulns\":[{\"id\":\"V-1\"},{\"id\":\"V-2\"}],\"next_page_token\":\"tok+A/b==\"}");
  g_ncap = 0; rc = run_source("T_BODY_CURSOR", "pkg:npm/x");
  ok(rc == 0 && g_ncap == 3 && g_ncalls == 2,
     "65: a body cursor is followed — 3 records over 2 requests");
  ok(!strcmp(g_last_body, "{\"pkg\":\"pkg:npm/x\",\"page_token\":\"tok+A/b==\"}"),
     "65b: the token goes into the body as sent, not URL-encoded, and the entity stays");
  /* 65c. THE CONTROL: without next_body the same upstream is read to page 1. */
  fx_reset();
  fx_add("BODY:\"page_token\":\"tok+A/b==\"", 200, "{\"vulns\":[{\"id\":\"V-3\"}]}");
  fx_add("/bq", 200, "{\"vulns\":[{\"id\":\"V-1\"},{\"id\":\"V-2\"}],\"next_page_token\":\"tok+A/b==\"}");
  g_ncap = 0; rc = run_source("T_BODY_CURSOR_OFF", "pkg:npm/x");
  ok(g_ncap == 2 && g_ncalls == 1, "65c: without next_body the walk stops at page 1 (the control)");
  /* 66. THE INCREMENTAL ARRAY READER. A body over JO_HP_STREAM_MIN_BYTES whose
   *     records are the root array, or one top-level key's array, is read one
   *     record at a time instead of as one tree (hp_run_json_stream). The
   *     contract is that nothing downstream can tell: the same body is run
   *     through the tree (threshold above the body) and through the stream
   *     (threshold 0) and every captured row — key, title, type and the whole
   *     properties_json — must be byte-identical, and the fallback shapes must
   *     NOT stream. `streamed` is hp_json_streamed_pages()'s delta. */
  { char body[16384], rec[512];
    long streamed = 0; int nc = 0;

    /* 66a. root array, nested objects, dotted+composed id keys, a >2^53 integer */
    { size_t n = 0;
      n += snprintf(body + n, sizeof body - n, "[");
      for (int i = 0; i < 20; i++) { s_rec(rec, sizeof rec, i, -1);
        n += snprintf(body + n, sizeof body - n, "%s%s", i ? ", \n " : "", rec); }
      snprintf(body + n, sizeof body - n, " ]");
      fx_reset(); fx_add("x.test/s_root", 200, body);
      ok(both_readers("T_S_ROOT", NULL, &streamed, &nc) && nc == 20 && streamed == 1,
         "66a: a root array streams, and emits exactly what the tree emits"); }

    /* 66b. keyed array: members BEFORE and AFTER it, including a decoy key whose
     *      value holds the array's own name, and a total after the records. */
    { size_t n = 0;
      n += snprintf(body + n, sizeof body - n,
        "{\"note\":\"results [ ] {\",\"count\":20,\"meta\":{\"results\":[1,2]},\"results\":[");
      for (int i = 0; i < 20; i++) { s_rec(rec, sizeof rec, i, -1);
        n += snprintf(body + n, sizeof body - n, "%s%s", i ? "," : "", rec); }
      snprintf(body + n, sizeof body - n, "],\"total_count\":97,\"next\":null}");
      fx_reset(); fx_add("x.test/s_keyed", 200, body);
      int same = both_readers("T_S_KEYED", NULL, &streamed, &nc);
      ok(same && nc == 21 && streamed == 1,
         "66b: a keyed array streams (decoy keys, members before and after)");
      /* 66b-ii. THE TOTAL AFTER THE ARRAY is still read: the 21st row is the
       *         truncation notice declaring 97, in the stream run as in the tree. */
      const cap *tn = NULL;
      ok(cap_count("collector-truncation-notice", &tn) == 1 && tn &&
         strstr(tn->props, "\"records_available\":97") != NULL,
         "66b-ii: a total_count that FOLLOWS the array is read by the stream (notice says 97)"); }

    /* 66c. $record keys + the in-page duplicate guard (two records sharing an id) */
    { size_t n = 0;
      n += snprintf(body + n, sizeof body - n, "[");
      for (int i = 0; i < 12; i++) { s_rec(rec, sizeof rec, i, i % 3);   /* ids 0,1,2 x4 */
        n += snprintf(body + n, sizeof body - n, "%s%s", i ? "," : "", rec); }
      snprintf(body + n, sizeof body - n, "]");
      fx_reset(); fx_add("x.test/s_root", 200, body);
      int same = both_readers("T_S_ROOT", NULL, &streamed, &nc);
      int distinct = 1;
      for (int i = 0; i < g_ncap; i++) for (int j = i + 1; j < g_ncap; j++)
        if (!strcmp(g_cap[i].key, g_cap[j].key)) distinct = 0;
      ok(same && nc == 12 && streamed == 1 && distinct,
         "66c: colliding ids are guarded identically by the stream (12 records, 12 distinct uids)");
      fx_reset();
      fx_add("x.test/rk", 200,
             "[{\":id\":\"row-aaaa\",\"name\":\"Acme\",\"amount\":10},"
             "{\":id\":\"row-bbbb\",\"name\":\"Brix\",\"amount\":20},"
             "{\":id\":\"row-cccc\",\"name\":\"Acme\",\"amount\":10}]");
      ok(both_readers("T_RECKEY", NULL, &streamed, &nc) && nc == 3 && streamed == 1,
         "66c-ii: $record keys are identical through the stream"); }

    /* 66d. occurrence_rows: a register of repeated events */
    fx_reset();
    fx_add("x.test/s_occ", 200,
           "[{\"name\":\"ev\",\"k\":1},{\"name\":\"ev\",\"k\":1},{\"name\":\"ev\",\"k\":1},"
           "{\"name\":\"other\",\"k\":2},{\"name\":\"ev\",\"k\":1}]");
    ok(both_readers("T_S_OCC", NULL, &streamed, &nc) && nc == 5 && streamed == 1,
       "66d: occurrence_rows numbers repeats identically through the stream");

    /* 66e. refusals and non-arrays served 200 are NOT streamed: they reach the
     *      tree path, which reads and discloses them (refusal detection). */
    fx_reset();
    fx_add("x.test/s_root", 200,
           "<html><head><title>Too many requests</title></head><body>rate limit "
           "exceeded, slow down</body></html>");
    { int same = both_readers("T_S_ROOT", NULL, &streamed, &nc);
      ok(same && streamed == 0 && cap_count("collector-fetch-failure", NULL) == 1 && cap_count("t-s", NULL) == 0,
         "66e: an HTML refusal body is not streamed and is disclosed as a fetch failure, no record");
      fx_reset();
      fx_add("x.test/s_root", 200, "[{\"name\":\"a\"}");
      same = both_readers("T_S_ROOT", NULL, &streamed, &nc);
      ok(same && streamed == 0 && cap_count("collector-fetch-failure", NULL) == 1 &&
         cap_count("t-s", NULL) == 0,
         "66f: a body truncated mid-array is not streamed and is disclosed as a fetch failure (no prefix filed as complete)");
      fx_reset();
      fx_add("x.test/s_keyed", 200, "{\"error\":\"quota exceeded\",\"code\":429}");
      same = both_readers("T_S_KEYED", NULL, &streamed, &nc);
      ok(same && streamed == 0, "66g: an {\"error\"} body on a keyed row is not streamed");
      fx_reset();
      fx_add("x.test/s_keyed", 200, "{\"results\":[{\"name\":\"a\",\"meta\":{\"id\":1}},"
                                     "{\"name\":\"b\",\"meta\":{\"id\":2}} {\"name\":\"c\"}]}");
      same = both_readers("T_S_KEYED", NULL, &streamed, &nc);
      ok(same && streamed == 0, "66h: a missing separator is not streamed (the tree rejects it)");
      fx_reset();
      fx_add("x.test/s_keyed", 200, "{\"results\":[{\"name\":\"a\",\"meta\":{\"id\":1}},"
                                     "{\"name\":\"b\",\"meta\":{\"id\":}]}");
      same = both_readers("T_S_KEYED", NULL, &streamed, &nc);
      ok(same && streamed == 0, "66i: a record cJSON refuses is not streamed (whole body falls back)");
      fx_reset();
      fx_add("x.test/s_keyed", 200, "{\"other\":[{\"name\":\"a\"}]}");
      same = both_readers("T_S_KEYED", NULL, &streamed, &nc);
      ok(same && streamed == 0, "66j: the declared key absent is not streamed (array-path notice path)");
    }

    /* 66k. empty array and a single record still stream (below the n<2 guard) */
    fx_reset(); fx_add("x.test/s_root", 200, "[]");
    ok(both_readers("T_S_ROOT", NULL, &streamed, &nc) && nc == 0 && streamed == 1,
       "66k: an empty array streams and emits nothing");
    fx_reset(); fx_add("x.test/s_root", 200, "[{\"name\":\"only\",\"code\":\"z\",\"meta\":{\"id\":9}}]");
    ok(both_readers("T_S_ROOT", NULL, &streamed, &nc) && nc == 1 && streamed == 1,
       "66k-ii: a one-record array streams");

    /* 66l. shapes that must keep the tree */
    fx_reset();
    fx_add("x.test/s_keyedl", 200,
           "{\"results\":[{\"name\":\"a\",\"meta\":{\"id\":1,\"next\":\"n1\"}},"
           "{\"name\":\"b\",\"meta\":{\"id\":2,\"next\":\"n2\"}}]}");
    ok(both_readers("T_S_KEYED_LAST", NULL, &streamed, &nc) && streamed == 0,
       "66l: a next_path into the array ($last) keeps the tree");
    fx_reset();
    fx_add("x.test/s_hdr", 200,
           "{\"cols\":[\"a\",\"b\"],\"rows\":[[\"1\",\"one\"],[\"2\",\"two\"]]}");
    ok(both_readers("T_S_HEADER", NULL, &streamed, &nc) && nc == 2 && streamed == 0,
       "66m: row_header_path keeps the tree");
    fx_reset();
    fx_add("/auto?q=", 200,
           "{\"meta\":{\"n\":2},\"payload\":{\"rows\":[{\"name\":\"R1\",\"id\":\"a\"},"
           "{\"name\":\"R2\",\"id\":\"b\"}]}}");
    ok(both_readers("T_AUTO", "x", &streamed, &nc) && nc == 2 && streamed == 0,
       "66n: no declared array_path (densest-array mining) keeps the tree");

    /* 66o. a PAGED row: three pages, then the same page served again (the
     *      cursor-ignored guard reads the first eight records of the stream). */
    fx_reset();
    fx_add("offset=6", 200, "{\"items\":[],\"total\":5}");
    fx_add("offset=4", 200, "{\"items\":[{\"name\":\"p5\",\"id\":\"5\"}],\"total\":5}");
    fx_add("offset=2", 200, "{\"items\":[{\"name\":\"p3\",\"id\":\"3\"},{\"name\":\"p4\",\"id\":\"4\"}],\"total\":5}");
    fx_add("/s_paged?q=", 200, "{\"items\":[{\"name\":\"p1\",\"id\":\"1\"},{\"name\":\"p2\",\"id\":\"2\"}],\"total\":5}");
    { int same = both_readers("T_S_PAGED", "x", &streamed, &nc);
      ok(same && cap_count("t-s", NULL) == 5 && streamed == 4, "66o: a paged walk streams every page and emits 5 of 5"); }
    fx_reset();
    fx_add("offset=2", 200, "{\"took\":7,\"items\":[{\"name\":\"p1\",\"id\":\"1\"},{\"name\":\"p2\",\"id\":\"2\"}],\"total\":9}");
    fx_add("/s_paged?q=", 200, "{\"items\":[{\"name\":\"p1\",\"id\":\"1\"},{\"name\":\"p2\",\"id\":\"2\"}],\"total\":9}");
    { int same = both_readers("T_S_PAGED", "x", &streamed, &nc);
      ok(same && streamed == 2, "66p: a page served again is stopped by the repeat guard on the stream path too"); }

    /* 66q. the default threshold: a small body does not stream */
    fx_reset(); fx_add("x.test/s_root", 200, "[{\"name\":\"a\",\"code\":\"1\",\"meta\":{\"id\":1}}]");
    { long s0 = hp_json_streamed_pages();
      unsetenv("JO_HP_STREAM_MIN_BYTES");
      run_source("T_S_ROOT", NULL);
      ok(g_ncap == 1 && hp_json_streamed_pages() == s0, "66q: a body under the default 1 MiB threshold is read as a tree"); }
  }

  /* 71. {qptr} reverses an IPv4 address's octets under in-addr.arpa, and an
   *     IPv6 address's nibbles under ip6.arpa; a name does not fire. */
  fx_reset();
  fx_add("/dns", 200, "{\"Answer\":[{\"data\":\"dns.google.\"}]}");
  g_ncap = 0; rc = run_source("T_PTR", "8.8.4.1");
  ok(rc == 0 && g_ncap == 1 && strstr(g_last_url, "name=1.4.8.8.in-addr.arpa&type=PTR"),
     "71: an IPv4 entity becomes its reversed in-addr.arpa name");
  fx_reset();
  fx_add("/dns", 200, "{\"Answer\":[{\"data\":\"x.\"}]}");
  run_source("T_PTR", "2001:db8::1");
  ok(strstr(g_last_url, "name=1.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.0.8.b.d.0.1.0.0.2.ip6.arpa") != NULL,
     "71b: an IPv6 entity becomes its 32 reversed nibbles under ip6.arpa");
  fx_reset(); run_source("T_PTR", "example.com");
  ok(g_ncalls == 0, "71c: a host name does not fire a {qptr} row");

  /* 72. The token request carries both halves of the key, and the data
   *     request carries the token it returned — two calls, in that order. */
  fx_reset();
  setenv("HP_TEST_OAUTH", "cid:se:cret", 1);
  fx_add("auth.test/token", 200, "{\"access_token\":\"TOK123\",\"expires_in\":1800}");
  fx_add("x.test/api", 200, "{\"hits\":[{\"id\":\"1\"}]}");
  g_ncap = 0; rc = run_source("T_OAUTH", "acme");
  ok(rc == 0 && g_ncalls == 2 && g_ncap == 1, "72: one token request, then the data request");
  ok(strstr(g_call_hdrs[1], "Authorization: Bearer TOK123") != NULL,
     "72b: the data request carries the exchanged token");
  ok(strstr(g_call_hdrs[0], "application/x-www-form-urlencoded") != NULL,
     "72c: a body not starting with '{' is sent as a form");
  /* 72e. A refused token request makes no data request and fails the run. */
  fx_reset();
  fx_add("auth.test/token", 401, "{\"error\":\"invalid_client\"}");
  fx_add("x.test/api", 200, "{\"hits\":[{\"id\":\"1\"}]}");
  g_ncap = 0; rc = run_source("T_OAUTH", "acme");
  ok(rc == -1 && g_ncalls == 1 && g_ncap == 0,
     "72e: a refused token is rc=-1 and no data request");
  ok(strstr(g_last_body, "client_id=cid&client_secret=se%3Acret") != NULL,
     "72d: the key splits at the FIRST ':', the secret keeps its own (encoded)");
  /* 72f. A key with no ':' cannot fill {key1}/{key2}: no request at all. */
  fx_reset();
  setenv("HP_TEST_OAUTH", "onlyonevalue", 1);
  g_ncap = 0; rc = run_source("T_OAUTH", "acme");
  ok(rc == -1 && g_ncalls == 0, "72f: a key that is not \"first:second\" makes no request");
  unsetenv("HP_TEST_OAUTH");

  /* 73. {keybasic} = base64 of the key as stored ("AC1:tok" → QUMxOnRvaw==),
   *     where {keyb64} would add a second ':' (the control). */
  fx_reset();
  setenv("HP_TEST_PAIR", "AC1:tok", 1);
  fx_add("x.test/kb", 200, "{\"hits\":[{\"id\":\"1\"}]}");
  run_source("T_KEYBASIC", "acme");
  ok(strstr(g_last_hdrs, "Authorization: Basic QUMxOnRvaw==") != NULL,
     "73: {keybasic} sends the stored pair as given");
  unsetenv("HP_TEST_PAIR");

  /* 74. {qpath} keeps the '/' between segments and encodes the rest; a ".."
   *     segment cannot walk out of the row's path. */
  fx_reset();
  fx_add("/companies/", 200, "{\"name\":\"A\",\"id\":\"1\"}");
  run_source("T_QPATH", "gb/00102 498");
  ok(strstr(g_last_url, "/companies/gb/00102%20498") != NULL,
     "74: {qpath} keeps the '/' and encodes inside a segment");
  fx_reset(); run_source("T_QPATH", "gb/../admin");
  ok(g_ncalls == 0, "74b: a \"..\" segment does not fire");
  fx_reset(); run_source("T_QPATH", "/etc");
  ok(g_ncalls == 0, "74c: a leading '/' does not fire");

  /* 75. key_env2: gated until BOTH variables are set; then {key1}/{key2} are
   *     the two variables (a ':' in the first is not a split) and {keybasic}
   *     is base64("<key1>:<key2>"). */
  fx_reset();
  setenv("HP_TEST_CID", "id:x", 1); unsetenv("HP_TEST_CSEC");
  g_ncap = 0; rc = run_source("T_OAUTH2", "acme");
  ok(rc == 0 && g_ncalls == 0 && g_ncap == 1 &&
     strstr(g_cap[0].props, "HP_TEST_CSEC") != NULL,
     "75: with the second variable unset the row is gated and names it");
  fx_reset();
  setenv("HP_TEST_CSEC", "s3", 1);
  fx_add("auth.test/token", 401, "{}");
  run_source("T_OAUTH2", "acme");
  ok(strstr(g_last_body, "client_id=id%3Ax&client_secret=s3") != NULL,
     "75b: {key1}/{key2} are the two variables, the first not split at its ':'");
  fx_reset();
  fx_add("auth.test/token", 200, "{\"access_token\":\"T2\"}");
  fx_add("x.test/api", 200, "{\"hits\":[{\"id\":\"1\"}]}");
  run_source("T_OAUTH2", "acme");
  ok(strstr(g_call_hdrs[1], "X-Basic: aWQ6eDpzMw==") != NULL,
     "75c: {keybasic} is base64(\"<key1>:<key2>\")");

  /* 76. {qaddr}: a literal public address resolves to itself with no network
   *     (getaddrinfo is numeric for an address), and the record is read. */
  fx_reset();
  fx_add("/ep", 200, "{\"ipAddress\":\"8.8.4.1\",\"grade\":\"A\"}");
  g_ncap = 0; rc = run_source("T_QADDR", "8.8.4.1");
  ok(rc == 0 && g_ncap == 1 && strstr(g_last_url, "host=8.8.4.1&s=8.8.4.1&fromCache=on"),
     "76: {qaddr} carries the host's public address");
  /* 76b. A loopback, private or link-local address is never handed out. */
  fx_reset(); run_source("T_QADDR", "127.0.0.1");
  ok(g_ncalls == 0, "76b: a loopback address does not fire a {qaddr} row");
  fx_reset(); run_source("T_QADDR", "10.1.2.3");
  ok(g_ncalls == 0, "76c: an RFC1918 address does not fire a {qaddr} row");
  fx_reset(); run_source("T_QADDR", "169.254.169.254");
  ok(g_ncalls == 0, "76d: the metadata address does not fire a {qaddr} row");
  /* 76e. The upstream's "not found" object has no ipAddress: no record. */
  fx_reset();
  fx_add("/ep", 200, "{\"errors\":[{\"message\":\"Endpoint not found\"}]}");
  g_ncap = 0; rc = run_source("T_QADDR", "8.8.4.1");
  ok(g_ncalls == 1 && g_ncap == 0, "76e: an endpoint with no stored report stores nothing");

  /* 77. {qbin} sends at most 8 digits of a full card number, 6 of a 6-digit
   *     prefix, and nothing at all for fewer than 6. */
  fx_reset();
  fx_add("/bin/", 200, "{\"scheme\":\"visa\"}");
  g_ncap = 0; rc = run_source("T_QBIN", "4571 7360 1234 5678");
  ok(rc == 0 && g_ncap == 1 && strstr(g_last_url, "/bin/45717360") &&
     !strstr(g_last_url, "1234"), "77: a full card number sends only its first 8 digits");
  fx_reset();
  fx_add("/bin/", 200, "{\"scheme\":\"visa\"}");
  run_source("T_QBIN", "457173");
  ok(strstr(g_last_url, "/bin/457173") != NULL, "77b: a 6-digit prefix is sent as given");
  fx_reset(); run_source("T_QBIN", "45717");
  ok(g_ncalls == 0, "77c: fewer than 6 digits does not fire a {qbin} row");
  unsetenv("HP_TEST_CID"); unsetenv("HP_TEST_CSEC");
  /* 78. index_capture: the newest edition named by the index page becomes
  /* 66. OVERPASS REPORTS A FAILED QUERY INSIDE A PARSEABLE HTTP 200.
   *
   *     The REAL bytes, measured 2026-11-29 on maps.mail.ru's mirror: a query
   *     forced to time out answers 200 with an empty `elements` and the cause
   *     in `remark`. `elements` resolves, to nothing, so the error-document
   *     check never ran and the row read rc=0 — an honest empty for a query
   *     the mirror never finished. */
  fx_reset();
  fx_add("/op/interpreter", 200,
    "{\"version\":0.6,\"generator\":\"Overpass API 0.7.62.4 2390de5a\","
    "\"osm3s\":{\"timestamp_osm_base\":\"2026-11-29T21:34:43Z\"},\"elements\":[],"
    "\"remark\":\"runtime error: Query timed out in \\\"query\\\" at line 1 after 2 seconds.\"}");
  g_ncap = 0;
  rc = run_source("T_OVERPASS", NULL);
  ok(rc == -1 && cap_count("t-overpass", NULL) == 0,
     "66: an Overpass timeout inside a 200 is an errored run, not an honest empty");
  /* 66b: the out-of-memory wording, also measured, same prefix. */
  fx_reset();
  fx_add("/op/interpreter", 200,
    "{\"version\":0.6,\"elements\":[],\"remark\":\"runtime error: Query ran out of memory "
    "in \\\"query\\\" at line 1. It would need at least 32 MB of RAM to continue.\"}");
  rc = run_source("T_OVERPASS", NULL);
  ok(rc == -1, "66b: the out-of-memory remark is read the same way");
  /* 66c control: the SAME envelope with no remark — a query that matched
   * nothing — stays an honest empty. This is what makes 66 safe. */
  fx_reset();
  fx_add("/op/interpreter", 200,
    "{\"version\":0.6,\"generator\":\"Overpass API 0.7.62.4 2390de5a\",\"elements\":[]}");
  rc = run_source("T_OVERPASS", NULL);
  ok(rc == 0 && cap_count("t-overpass", NULL) == 0 && cap_count("collector-fetch-failure", NULL) == 0,
     "66c control: an empty result with no remark is still an honest empty");
  /* 66d control: a remark that is NOT a runtime error is a note, not a failure. */
  fx_reset();
  fx_add("/op/interpreter", 200,
    "{\"version\":0.6,\"elements\":[],\"remark\":\"served from a replica 3 minutes behind\"}");
  rc = run_source("T_OVERPASS", NULL);
  ok(rc == 0, "66d control: a remark with other wording does not fail the run");
  /* 66e control: records beside a runtime-error remark are kept — that shape
   * is unmeasured, and a guess must not drop data. */
  fx_reset();
  fx_add("/op/interpreter", 200,
    "{\"elements\":[{\"type\":\"node\",\"id\":7,\"tags\":{\"name\":\"A\"}}],"
    "\"remark\":\"runtime error: Query timed out in \\\"print\\\" at line 1 after 26 seconds.\"}");
  g_ncap = 0;
  rc = run_source("T_OVERPASS", NULL);
  ok(rc == 0 && cap_count("t-overpass", NULL) == 1,
     "66e control: elements handed over beside a remark are stored");

  /* 67. A SHAPE IS STORED WHOLE.
   *
   *     The flatten cut every array at 256 elements, so a polygon ring kept
   *     its first 256 vertices (stamped `_array_truncated`), and a polygon of
   *     several rings spent the whole 2,048-field budget on coordinates and
   *     dropped the properties that came after it. Measured on NatureScot's
   *     SSSI layer: `geometry.coordinates.0.0.0.0 … .255.1` and nothing more.
   *     The geometry now goes whole to the item's geometry column. */
  {
    /* one ring of n vertices on a circle round (lon0, lat0); the LAST vertex
     * is written with a marker value so its presence is checkable by text */
    #define RING(buf, n, lon0, lat0, scale, lastx) do { \
      char *w_ = (buf); w_ += sprintf(w_, "["); \
      for (int i_ = 0; i_ < (n); i_++) { \
        double a_ = 6.283185307179586 * i_ / (n); \
        if (i_ == (n) - 1) w_ += sprintf(w_, "%s[%s,%.6f]", i_ ? "," : "", (lastx), (lat0)); \
        else w_ += sprintf(w_, "%s[%.6f,%.6f]", i_ ? "," : "", \
                           (lon0) + (scale) * cos(a_), (lat0) + (scale) * sin(a_)); \
      } \
      sprintf(w_, "]"); } while (0)
    static char ring[64000], body[400000];
    const cap *c = NULL;

    /* 67: 1,000 vertices in one ring. */
    RING(ring, 1000, 139.0, 35.0, 0.5, "139.123457");
    snprintf(body, sizeof body,
      "{\"type\":\"FeatureCollection\",\"features\":[{\"type\":\"Feature\",\"id\":\"f.1\","
      "\"geometry\":{\"type\":\"Polygon\",\"coordinates\":[%s]},"
      "\"properties\":{\"name\":\"Big\",\"after\":\"kept\"}}]}", ring);
    fx_reset(); fx_add("/geo/features", 200, body);
    g_ncap = 0;
    rc = run_source("T_GEO", NULL);
    int n64 = cap_count("t-geo", &c);
    int gi = c ? (int)(c - g_cap) : 0;
    const char *gg = (n64 == 1) ? g_geomcap[gi] : NULL;
    int commas = 0;
    for (const char *q = gg; q && *q; q++) if (*q == ',') commas++;
    ok(rc == 0 && n64 == 1 && gg && strstr(gg, "\"Polygon\"") && strstr(gg, "139.123457") &&
       commas == 1000 + 999 + 1,
       "67: a 1,000-vertex ring reaches the geometry column whole");
    ok(n64 == 1 && !strstr(g_full[gi], "_array_truncated") && !strstr(g_full[gi], "_fields_dropped") &&
       strstr(g_full[gi], "\"properties.after\":\"kept\"") && !strstr(g_full[gi], "geometry.coordinates"),
       "67b: the record is not stamped truncated, keeps its properties, and does "
       "not carry the coordinates a second time");
    ok(n64 == 1 && c->has_geo && c->lat > 34.4 && c->lat < 35.6 && c->lon > 138.4 && c->lon < 139.6,
       "67c: a row declaring no lat/lon is placed at the shape's representative point");

    /* 67d: twelve rings of 200 vertices — under 256 a ring, so nothing was
     * "truncated", and the 4,800 numbers used to exhaust the field budget
     * before `properties` was reached. */
    {
      char *w = body;
      w += sprintf(w, "{\"features\":[{\"type\":\"Feature\",\"id\":\"f.2\",\"geometry\":"
                      "{\"type\":\"MultiPolygon\",\"coordinates\":[");
      for (int r = 0; r < 12; r++) {
        RING(ring, 200, 10.0 + r, 50.0, 0.2, "10.5");
        w += sprintf(w, "%s[%s]", r ? "," : "", ring);
      }
      sprintf(w, "]},\"properties\":{\"name\":\"Many rings\",\"after\":\"kept\"}}]}");
    }
    fx_reset(); fx_add("/geo/features", 200, body);
    g_ncap = 0;
    rc = run_source("T_GEO", NULL);
    n64 = cap_count("t-geo", &c); gi = c ? (int)(c - g_cap) : 0;
    ok(rc == 0 && n64 == 1 && !strcmp(c->title, "Many rings") &&
       strstr(g_full[gi], "\"properties.after\":\"kept\"") && !strstr(g_full[gi], "_fields_dropped") &&
       g_geomcap[gi] && strstr(g_geomcap[gi], "\"MultiPolygon\""),
       "67d: a many-ring polygon no longer spends the field budget on coordinates");

    /* 67e control: a SMALL polygon is flattened exactly as before (and is in
     * the column too), so a record that was complete keeps its properties. */
    fx_reset();
    fx_add("/geo/features", 200,
      "{\"features\":[{\"type\":\"Feature\",\"id\":\"f.3\",\"geometry\":{\"type\":\"Polygon\","
      "\"coordinates\":[[[1,2],[3,2],[3,4],[1,4],[1,2]]]},\"properties\":{\"name\":\"Small\"}}]}");
    g_ncap = 0;
    rc = run_source("T_GEO", NULL);
    n64 = cap_count("t-geo", &c); gi = c ? (int)(c - g_cap) : 0;
    ok(rc == 0 && n64 == 1 && strstr(g_full[gi], "\"geometry.coordinates.0.4.1\":2") &&
       strstr(g_full[gi], "\"geometry.coordinates.0.2.0\":3") &&
       g_geomcap[gi] && !strcmp(g_geomcap[gi],
         "{\"type\":\"Polygon\",\"coordinates\":[[[1,2],[3,2],[3,4],[1,4],[1,2]]]}"),
       "67e control: a small polygon keeps its flattened coordinates unchanged");

    /* 67f control: a point row's DECLARED lat/lon keys still decide. */
    fx_reset();
    fx_add("/geo/points", 200,
      "{\"features\":[{\"type\":\"Feature\",\"id\":\"p.1\",\"geometry\":{\"type\":\"Point\","
      "\"coordinates\":[139.75,35.5]},\"properties\":{\"name\":\"Pt\"}}]}");
    g_ncap = 0;
    rc = run_source("T_GEO_PT", NULL);
    n64 = cap_count("t-geopt", &c); gi = c ? (int)(c - g_cap) : 0;
    ok(rc == 0 && n64 == 1 && c->has_geo && c->lat == 35.5 && c->lon == 139.75 &&
       strstr(g_full[gi], "\"geometry.coordinates.0\":139.75"),
       "67f control: declared lat_key/lon_key still place a point, from the same flat keys");

    /* 67g: a PROJECTED CRS served as GeoJSON (metres) is not a position on
     * Earth: it stays out of the geometry column and off the map, and its
     * coordinates are kept whole in the properties instead of cut. */
    RING(ring, 1000, 500000.0, 4000000.0, 900.0, "500123.456");
    snprintf(body, sizeof body,
      "{\"features\":[{\"type\":\"Feature\",\"id\":\"f.4\",\"geometry\":{\"type\":\"Polygon\","
      "\"coordinates\":[%s]},\"properties\":{\"name\":\"Projected\"}}]}", ring);
    fx_reset(); fx_add("/geo/features", 200, body);
    g_ncap = 0;
    rc = run_source("T_GEO", NULL);
    n64 = cap_count("t-geo", &c); gi = c ? (int)(c - g_cap) : 0;
    ok(rc == 0 && n64 == 1 && !c->has_geo && !g_geomcap[gi] &&
       strstr(g_full[gi], "\"geometry.coordinates\":\"[[[") && strstr(g_full[gi], "500123.456") &&
       !strstr(g_full[gi], "_array_truncated"),
       "67g: a projected shape is not pinned, and is kept whole in the properties");

    /* 67h: Esri JSON has no GeoJSON `type`; its 1,000-vertex path is kept
     * whole under its own key. */
    RING(ring, 1000, 2.0, 48.0, 0.3, "2.987654");
    snprintf(body, sizeof body,
      "{\"features\":[{\"attributes\":{\"OBJECTID\":9,\"name\":\"Line\"},"
      "\"geometry\":{\"paths\":[%s]}}]}", ring);
    fx_reset(); fx_add("/geo/esri", 200, body);
    g_ncap = 0;
    rc = run_source("T_ESRI", NULL);
    n64 = cap_count("t-esri", &c); gi = c ? (int)(c - g_cap) : 0;
    ok(rc == 0 && n64 == 1 && strstr(g_full[gi], "\"geometry.paths\":\"[[[") &&
       strstr(g_full[gi], "2.987654") && !strstr(g_full[gi], "_array_truncated") && !g_geomcap[gi],
       "67h: an Esri path of 1,000 vertices is kept whole in the properties");

    /* 67i: two features sharing an id and differing ONLY in a vertex past the
     * old cut are two records — the content hash must see the whole shape. */
    {
      static char ring2[64000];
      RING(ring,  1000, 139.0, 35.0, 0.5, "139.111111");
      RING(ring2, 1000, 139.0, 35.0, 0.5, "139.222222");
      snprintf(body, sizeof body,
        "{\"features\":["
        "{\"type\":\"Feature\",\"id\":\"same\",\"geometry\":{\"type\":\"Polygon\",\"coordinates\":[%s]},"
        "\"properties\":{\"name\":\"Twin\"}},"
        "{\"type\":\"Feature\",\"id\":\"same\",\"geometry\":{\"type\":\"Polygon\",\"coordinates\":[%s]},"
        "\"properties\":{\"name\":\"Twin\"}}]}", ring, ring2);
    }
    fx_reset(); fx_add("/geo/features", 200, body);
    g_ncap = 0;
    rc = run_source("T_GEO", NULL);
    n64 = cap_count("t-geo", &c); gi = c ? (int)(c - g_cap) : 0;
    ok(rc == 0 && n64 == 2 && strcmp(g_cap[gi].key, g_cap[gi + 1].key) != 0,
       "67i: same-id features differing only past vertex 256 keep distinct uids");

    /* 67j: an array of 300 STRINGS is not a coordinate array. It was cut at
     * 256 and stamped until 2026-12-06; every element is kept now. */
    {
      char *w = body;
      w += sprintf(w, "{\"features\":[{\"type\":\"Feature\",\"id\":\"f.5\",\"properties\":{\"name\":\"Tags\",\"tags\":[");
      for (int i = 0; i < 300; i++) w += sprintf(w, "%s\"t%d\"", i ? "," : "", i);
      sprintf(w, "]}}]}");
    }
    fx_reset(); fx_add("/geo/features", 200, body);
    g_ncap = 0;
    rc = run_source("T_GEO", NULL);
    n64 = cap_count("t-geo", &c); gi = c ? (int)(c - g_cap) : 0;
    ok(rc == 0 && n64 == 1 && !strstr(g_full[gi], "_array_truncated") &&
       strstr(g_full[gi], "\"properties.tags.255\":\"t255\"") &&
       strstr(g_full[gi], "\"properties.tags.299\":\"t299\""),
       "67j: a long array of strings is flattened whole, not cut at 256");

    /* 67k: 3,000 named fields — the 2,048-field bound is gone. */
    {
      char *w = body;
      w += sprintf(w, "{\"features\":[{\"type\":\"Feature\",\"id\":\"f.6\",\"properties\":{\"name\":\"Wide\"");
      for (int i = 0; i < 3000; i++) w += sprintf(w, ",\"k%d\":%d", i, i);
      sprintf(w, ",\"after\":\"kept\"}}]}");
    }
    fx_reset(); fx_add("/geo/features", 200, body);
    g_ncap = 0;
    rc = run_source("T_GEO", NULL);
    n64 = cap_count("t-geo", &c); gi = c ? (int)(c - g_cap) : 0;
    ok(rc == 0 && n64 == 1 && strstr(g_full[gi], "\"properties.k2999\":2999") &&
       strstr(g_full[gi], "\"properties.after\":\"kept\"") && !strstr(g_full[gi], "_fields_dropped"),
       "67k: a record of 3,000 fields keeps every one, and the field after them");

    /* 67l: forty levels of nesting. Past the recursion bound the subtree is
     * stored as its JSON text, so the leaf at the bottom is still there. */
    {
      char *w = body;
      w += sprintf(w, "{\"features\":[{\"type\":\"Feature\",\"id\":\"f.7\",\"properties\":{\"name\":\"Deep\",\"d\":");
      for (int i = 0; i < 40; i++) w += sprintf(w, "{\"n%d\":", i);
      w += sprintf(w, "\"bottom\"");
      for (int i = 0; i < 40; i++) *w++ = '}';
      sprintf(w, "}}]}");
    }
    fx_reset(); fx_add("/geo/features", 200, body);
    g_ncap = 0;
    rc = run_source("T_GEO", NULL);
    n64 = cap_count("t-geo", &c); gi = c ? (int)(c - g_cap) : 0;
    ok(rc == 0 && n64 == 1 && strstr(g_full[gi], "bottom") && !strstr(g_full[gi], "_fields_dropped"),
       "67l: a forty-deep subtree is stored whole as text past the recursion bound");

    /* 67m: a key longer than the 512-byte stack buffer is built on the heap,
     * never cut. */
    {
      char *w = body;
      w += sprintf(w, "{\"features\":[{\"type\":\"Feature\",\"id\":\"f.8\",\"properties\":{\"name\":\"LongKey\",\"");
      for (int i = 0; i < 700; i++) *w++ = (char)('a' + i % 26);
      sprintf(w, "Z\":\"end\"}}]}");
    }
    fx_reset(); fx_add("/geo/features", 200, body);
    g_ncap = 0;
    rc = run_source("T_GEO", NULL);
    n64 = cap_count("t-geo", &c); gi = c ? (int)(c - g_cap) : 0;
    ok(rc == 0 && n64 == 1 && strstr(g_full[gi], "Z\":\"end\""),
       "67m: a 700-byte key is kept whole");

    /* 67n: the same whole geometry through the STREAMING reader
     *      (hp_run_json_stream, bodies of JO_HP_STREAM_MIN_BYTES or more). Its
     *      emit pass freed each record before emitting it, while
     *      hp_geom_capture() still pointed into it: a use-after-free that
     *      segfaulted 119 of 564 batch-87 WFS rows. Forced here with a
     *      threshold of 0; two features, so the second parse can reuse the
     *      first record's memory. Run under ASan (CI) it is a report. */
    RING(ring, 1000, 139.0, 35.0, 0.5, "139.123457");
    snprintf(body, sizeof body,
      "{\"type\":\"FeatureCollection\",\"features\":["
      "{\"type\":\"Feature\",\"id\":\"s.1\",\"geometry\":{\"type\":\"Polygon\",\"coordinates\":[%s]},"
      "\"properties\":{\"name\":\"StreamA\"}},"
      "{\"type\":\"Feature\",\"id\":\"s.2\",\"geometry\":{\"type\":\"Polygon\",\"coordinates\":[%s]},"
      "\"properties\":{\"name\":\"StreamB\"}}]}", ring, ring);
    setenv("JO_HP_STREAM_MIN_BYTES", "0", 1);
    {
      long s0 = hp_json_streamed_pages();
      fx_reset(); fx_add("/geo/features", 200, body);
      g_ncap = 0;
      rc = run_source("T_GEO", NULL);
      int streamed = (int)(hp_json_streamed_pages() - s0);
      int good = 0;
      for (int i = 0; i < g_ncap; i++) {
        int cm = 0;
        for (const char *q = g_geomcap[i]; q && *q; q++) if (*q == ',') cm++;
        if (g_geomcap[i] && strstr(g_geomcap[i], "\"Polygon\"") && strstr(g_geomcap[i], "139.123457") &&
            cm == 1000 + 999 + 1) good++;
      }
      ok(rc == 0 && streamed == 1 && cap_count("t-geo", NULL) == 2 && good == 2,
         "67n: a streamed page carries each record's whole geometry (no use-after-free)");
    }
    unsetenv("JO_HP_STREAM_MIN_BYTES");
    #undef RING
  }

  /* 68. index_capture: the newest edition named by the index page becomes
   *     {idx}; a snapshot row stores "s=<cycle start> <url>" and does not
   *     supersede a cycle it has not finished. */
  const char *IDX = "<a href=\"/files/ed_202506.csv\">June</a><a href=\"/files/ed_202505.csv\">May</a>";
  const char *P1 = "{\"items\":[{\"name\":\"a\",\"id\":\"1\"},{\"name\":\"b\",\"id\":\"2\"}]}";
  const char *P2 = "{\"items\":[{\"name\":\"c\",\"id\":\"3\"},{\"name\":\"d\",\"id\":\"4\"}]}";
  fx_reset();
  fx_add("offset=4", 200, "{\"items\":[]}");
  fx_add("offset=2", 200, P2);
  fx_add("/edidx", 200, IDX);
  fx_add("sn?ed=202506&all=1", 200, P1);
  rc = run_source_resume("T_SNAP", NULL, NULL);
  ok(rc == 0 && cap_count("t-snap", NULL) == 4 && strstr(g_last_url, "ed=202506"),
     "78: the edition the index names first is the one read");
  ok(g_res_set && !strncmp(g_res_out, "s=", 2) && strstr(g_res_out, " https://x.test/sn?ed=202506") &&
     strstr(g_res_out, "offset=4") && g_sup_calls == 0,
     "78: the position carries the cycle start, and an unfinished cycle supersedes nothing");
  /* 78b. The run that finds the end supersedes, with the cycle start it was
   *      handed, and clears the position. */
  rc = run_source_resume("T_SNAP", NULL, "s=12345 https://x.test/sn?ed=202506&all=1&offset=2");
  ok(rc == 0 && g_sup_calls == 1 && g_sup_start == 12345 && g_res_set && g_res_out[0] == 0,
     "78b: a completed cycle supersedes everything not seen since it began");
  /* 78c. A position for another edition is dropped: the new edition starts at
   *      its first page with a new cycle start. */
  rc = run_source_resume("T_SNAP", NULL, "s=12345 https://x.test/sn?ed=202505&all=1&offset=2");
  ok(rc == 0 && g_cap_ids_has("1") && g_sup_calls == 0 &&
     !strncmp(g_res_out, "s=", 2) && strtoll(g_res_out + 2, NULL, 10) > 12345,
     "78c: a stored position of another edition starts a new cycle");
  /* 78d. A transient failure keeps the failed page as the position; nothing
   *      is superseded, because the edition was not read whole. */
  fx_reset();
  fx_add("offset=2", 503, NULL);
  fx_add("/edidx", 200, IDX);
  fx_add("sn?ed=202506&all=1", 200, P1);
  rc = run_source_resume("T_SNAP", NULL, "s=99 https://x.test/sn?ed=202506&all=1");
  ok(g_sup_calls == 0 && g_res_set && !strncmp(g_res_out, "s=99 ", 5) && strstr(g_res_out, "offset=2"),
     "78d: a 503 keeps the page that failed, with the same cycle start");
  /* 78e. THE CONTROL: a 400 is not transient and clears, as for any cycle. */
  fx_reset();
  fx_add("offset=2", 400, NULL);
  fx_add("/edidx", 200, IDX);
  fx_add("sn?ed=202506&all=1", 200, P1);
  rc = run_source_resume("T_SNAP", NULL, "s=99 https://x.test/sn?ed=202506&all=1");
  ok(g_sup_calls == 0 && g_res_set && g_res_out[0] == 0,
     "68e: a 400 clears the position and supersedes nothing (the control)");
  /* 68e-iv. A byte-identical page after a full one (the page parameter
   *      ignored) is not the end of the edition either. */
  fx_reset();
  fx_add("offset=4", 200, P2);
  fx_add("offset=2", 200, P2);
  fx_add("/edidx", 200, IDX);
  fx_add("sn?ed=202506&all=1", 200, P1);
  rc = run_source_resume("T_SNAP", NULL, "s=12345 https://x.test/sn?ed=202506&all=1&offset=2");
  ok(rc == 0 && g_sup_calls == 0,
     "68e-iv: a repeated page after a full one supersedes nothing");
  /* 68e-ii. No index match: the row fails rather than reading a stale URL. */
  fx_reset();
  fx_add("/edidx", 200, "<a href=\"/other.csv\">x</a>");
  rc = run_source_resume("T_SNAP", NULL, NULL);
  ok(rc < 0 && g_ncalls == 1 && g_sup_calls == 0, "78e-ii: no edition on the index page is a failure");
  /* 78f. {qsql}: a quote and a backslash are escaped before URL encoding. */
  fx_reset();
  fx_add("w='O%5C%27Br%5C%5Cien'", 200, "{\"rows\":[{\"id\":\"1\"}]}");
  g_ncap = 0; rc = run_source("T_QSQL", "O'Br\\ien");
  ok(rc == 0 && g_ncap == 1, "78f: {qsql} escapes a quote and a backslash for a SQL literal");

  /* 79. {qjson}: a quote, a backslash and a control character are escaped so
   * the POST body stays one valid JSON string; {Q} inserted the raw entity. */
  fx_reset();
  fx_add("/qjson", 200, "{\"rows\":[{\"id\":\"1\"}]}");
  g_ncap = 0; rc = run_source("T_QJSON", "a\"b\\c\td");
  ok(rc == 0 && g_ncap == 1 && !strcmp(g_last_body, "{\"email\":\"a\\\"b\\\\c\\u0009d\"}"),
     "79: {qjson} escapes a quote, a backslash and a control character for a JSON string");
  { cJSON *j = cJSON_Parse(g_last_body);
    ok(j && !strcmp(cJSON_GetObjectItem(j, "email")->valuestring, "a\"b\\c\td"),
       "79b: the body parses and the string round-trips to the entity");
    cJSON_Delete(j); }

  /* 80. A row with no array_path whose only array is the root's `Errors`
   * member stores nothing: BuiltWith's bad-key answer, measured. */
  fx_reset();
  fx_add("/errarr", 200, "{\"Errors\":[{\"Message\":\"You need to login\",\"Code\":-2}]}");
  g_ncap = 0; rc = run_source("T_ERRARR", "acme");
  ok(cap_count("t-errarr", NULL) == 0 && cap_count("collector-fetch-failure", NULL) == 1, "80: an Errors array is not mined as records when no array_path is declared");
  /* 80b. The control: an envelope with records AND an errors list keeps the
   * records (two candidates, so the guess is not overridden). */
  fx_reset();
  fx_add("/errarr", 200, "{\"Companies\":[{\"Domain\":\"a.com\"},{\"Domain\":\"b.com\"}],"
                         "\"errors\":[{\"message\":\"one lookup failed\"}]}");
  g_ncap = 0; rc = run_source("T_ERRARR", "acme");
  ok(rc == 0 && cap_count("t-errarr", NULL) == 2 && cap_count("collector-fetch-failure", NULL) == 0, "80b: records beside a partial-errors list are kept");

  /* 69. TELEGRAM_CHANNEL_PREVIEW (2026-12-11): a name that is not a public
   * channel lands on t.me's "Contact @x" page. Its anchors, as served on
   * 2026-12-09 for qzx7vkw2pmj9tfr4lhyd (scratch recording), were stored as a
   * 2-record answer for ANY word: a telegram.org Download link carrying a
   * per-request token and `tg://resolve`. The row keeps links into t.me only.
   * The control: a channel page's own link and a post link are kept, its
   * telegram.org chrome is not. */
  fx_reset();
  fx_add("t.me/s/qzx7vkw2pmj9tfr4lhyd", 200,
    "<html><head><title>Telegram: Contact @qzx7vkw2pmj9tfr4lhyd</title></head><body>"
    "<a class=\"tgme_head_brand\" href=\"//telegram.org/\">Telegram</a>"
    "<a class=\"tgme_head_dl_button\" href=\"//telegram.org/dl?tme=f336824752a1b3bcfc_14241881667215372802\">Download</a>"
    "<a class=\"tgme_action_button_new\" href=\"tg://resolve?domain=qzx7vkw2pmj9tfr4lhyd\">Send Message</a>"
    "<a href=\"tg://resolve?domain=qzx7vkw2pmj9tfr4lhyd\">@qzx7vkw2pmj9tfr4lhyd</a>"
    "</body></html>");
  rc = run_source("TELEGRAM_CHANNEL_PREVIEW", "qzx7vkw2pmj9tfr4lhyd");
  ok(rc == 0 && g_ncap == 0,
     "69: Telegram's Contact page for a non-channel stores nothing (was Download + @name)");
  fx_reset();
  fx_add("t.me/s/durov", 200,
    "<html><body><a href=\"//telegram.org/faq\">About</a>"
    "<a href=\"//telegram.org/dl?tme=760312e8d5667d9c07_1\">Download Telegram</a>"
    "<a href=\"https://t.me/durov\">@durov</a>"
    "<a class=\"tgme_widget_message_date\" href=\"https://t.me/durov/563\">VIEW IN TELEGRAM</a>"
    "</body></html>");
  rc = run_source("TELEGRAM_CHANNEL_PREVIEW", "durov");
  ok(rc == 0 && g_ncap == 2, "69b: a channel keeps its own link and its post, not telegram.org's chrome");


  /* 67. A JavaScript literal (hp_source.json_lenient, lib/json5.c). */
  fx_reset();
  fx_add("/point.json5", 200,
    "// road cameras\n"
    "var points = [{point_id:'0101',office_id:'matsue',name:'\xE5\xA4\xA7\xE5\xB7\x9D\xE7\xAB\xAF',"
    "note:'he said \"hi\" it\\'s',lat:35.378334,lng:133.031665,camera_stat:0,},\n"
    " /* second */ {point_id:'0102', name:'B', \"quoted\": \"a: b, c\", lat:+35.5, lng:.5,"
    " hex:0x1F, n:NaN, tags:['x','y',],},\n];\n");
  g_ncap = 0; rc = run_source("T_JSON5", NULL);
  ok(rc == 0 && cap_count("t-json5", NULL) == 2,
     "67a: unquoted keys, single quotes, comments, a trailing comma and `var x =` read as two records");
  ok(g_ncap >= 1 && !strcmp(g_cap[0].title, "\xE5\xA4\xA7\xE5\xB7\x9D\xE7\xAB\xAF") &&
     strstr(g_cap[0].key, "T_JSON5|0101") != NULL &&
     strstr(g_cap[0].props, "\"office_id\":\"matsue\"") != NULL,
     "67a: the record keeps its name, its id and every other field");
  ok(g_ncap >= 1 && strstr(g_cap[0].props, "\"snapshot_url\":\"https://x.test/snapshot/0101.jpg\"") != NULL,
     "67a: link_prop stamps the link the row built into the record");
  ok(g_ncap >= 1 && strstr(g_cap[0].props, "he said \\\"hi\\\" it's") != NULL,
     "67b: a double quote inside a single-quoted string is escaped, an escaped apostrophe is not");
  ok(g_ncap >= 2 && strstr(g_cap[1].props, "\"quoted\":\"a: b, c\"") != NULL &&
     strstr(g_cap[1].props, "\"hex\":31") != NULL && strstr(g_cap[1].props, "\"tags.1\":\"y\"") != NULL,
     "67c: text inside a JSON string is left alone; hex is re-spelled; a nested trailing comma is dropped");
  /* JSON has no NaN: it is stored as null, which the flatten keeps since
   * #143 (a null is a value the upstream sent), and never as a number. */
  ok(g_ncap >= 2 && strstr(g_cap[1].props, "\"n\":null") != NULL,
     "67c: NaN reads as null, not as a number");
  /* 67d. THE CONTROL: the same body on a row that did not declare it is not
   * read, so a strict row cannot start accepting what is not JSON. */
  fx_reset();
  fx_add("/strict.json5", 200, "[{point_id:'0101',name:'A'}]");
  g_ncap = 0; rc = run_source("T_JSON5_OFF", NULL);
  ok(cap_count("t-json5-off", NULL) == 0, "67d: a row that is not declared lenient still refuses a literal");
  /* 67e. A page that is not a literal stays unread on a lenient row too. */
  fx_reset();
  fx_add("/point.json5", 200, "<html><body>Access Denied</body></html>");
  g_ncap = 0; rc = run_source("T_JSON5", NULL);
  ok(cap_count("t-json5", NULL) == 0, "67e: an HTML page served for a lenient row is not data");

  /* 68. A page whose records are its images (hp_source.img_must). */
  fx_reset();
  fx_add("/cam/list/wall.aspx", 200,
    "<html><body><img src=\"/logo.png\" alt=\"site logo\">"
    "<table><tr><td><a href=\"javascript:open('001')\">"
    "<img class=\"Image\" src=\"../../img/cameraImage/20261211/0910/133500000001_M.jpg\" alt=\"\" /></a>"
    "<table><tr><th>\xE5\xB1\x80</th><td>Station One</td></tr><tr><th>river</th><td>Nishiki</td></tr></table></td>"
    "<td><img class=\"Image\" src=\"../../img/cameraImage/20261211/0910/133500000002_M.jpg\" alt=\"\" />"
    "<script>var x = '<b>not text</b>';</script><div>Station Two</div></td>"
    "<td><img src=\"../../img/cameraImage/20261211/0920/133500000001_M.jpg\" alt=\"\" /><div>Station One again</div></td>"
    "</tr></table></body></html>");
  g_ncap = 0; rc = run_source("T_IMG", NULL);
  ok(rc == 0 && cap_count("t-img", NULL) == 2,
     "68a: one record per matching <img>; the logo is not one; a camera seen twice is one record");
  ok(g_ncap >= 1 && strstr(g_cap[0].key, "T_IMG|133500000001_M.jpg") != NULL &&
     strstr(g_cap[0].props, "\"image_url\":\"https://x.test/img/cameraImage/20261211/0910/133500000001_M.jpg\"") != NULL,
     "68a: img_id_basename keys on the file name; the src is resolved against the page");
  ok(g_ncap >= 1 && strstr(g_cap[0].title, "Station One") != NULL && strstr(g_cap[0].title, "Nishiki") != NULL &&
     strstr(g_cap[0].title, "Station Two") == NULL,
     "68b: an image with no alt is titled by the page text that follows it, up to the next camera");
  ok(g_ncap >= 2 && strstr(g_cap[1].props, "Station Two") != NULL && strstr(g_cap[1].props, "not text") == NULL,
     "68b: a script between two images is not the camera's text");
  fx_reset();
  fx_add("/traffic/camera.html", 200,
    "<h2>E5A</h2><figure><img src=\"https://cdn-pic.x.test/l/HN009.jpg\" alt=\"Asari IC - Zenibako IC\"></figure>"
    "<div><h3>Asari IC - Zenibako IC</h3><p>camera: Hariusu</p></div>"
    "<figure><img data-src=\"https://cdn-pic.x.test/l/HN001.jpg\" src=\"data:image/gif;base64,R0lG\"></figure>"
    "<p>camera: Shinkawa</p><a href=\"/other.html\">elsewhere</a>");
  g_ncap = 0; rc = run_source("T_IMG_URL", NULL);
  ok(rc == 0 && cap_count("t-imgurl", NULL) == 2,
     "68c: two stills are two records, and the page's anchor is not a third");
  ok(g_ncap >= 1 && !strcmp(g_cap[0].title, "Asari IC - Zenibako IC") &&
     strstr(g_cap[0].key, "T_IMG_URL|https://cdn-pic.x.test/l/HN009.jpg") != NULL &&
     strstr(g_cap[0].props, "camera: Hariusu") != NULL,
     "68c: the alt text is the title, the url is the identity, the text beside it is kept as context");
  ok(g_ncap >= 2 && strstr(g_cap[1].props, "\"image_url\":\"https://cdn-pic.x.test/l/HN001.jpg\"") != NULL &&
     strstr(g_cap[1].title, "Shinkawa") != NULL,
     "68d: a lazy-loaded image is read from data-src, not from its placeholder");

  /* 71. THE DETAIL BUDGET ROTATES ACROSS RUNS (2026-12-13). Every run used to
   * start its hops at record 0, so a row whose budget ran out part-way
   * deepened the same head for ever: vn-admin-districts 290 of 696 every run.
   * Two hops a run over five records: run 1 reads 1-2, run 2 reads 3-4, run 3
   * reads 5 and wraps, and every record has been deepened once. */
  {
    static const char *rlist =
      "{\"items\":[{\"name\":\"a\",\"num\":\"1\"},{\"name\":\"b\",\"num\":\"2\"},"
      "{\"name\":\"c\",\"num\":\"3\"},{\"name\":\"d\",\"num\":\"4\"},"
      "{\"name\":\"e\",\"num\":\"5\"}]}";
    #define ROT_FX() do { fx_reset(); \
      fx_add("/rdet/1", 200, "{\"who\":\"one\"}");   fx_add("/rdet/2", 200, "{\"who\":\"two\"}"); \
      fx_add("/rdet/3", 200, "{\"who\":\"three\"}"); fx_add("/rdet/4", 200, "{\"who\":\"four\"}"); \
      fx_add("/rdet/5", 200, "{\"who\":\"five\"}");  fx_add("/rlist", 200, rlist); } while (0)
    /* Which of the five records this run deepened, as a 5-char map ("DDPPP"). */
    char map[8];
    #define ROT_MAP() do { memset(map, 0, sizeof map); int mi_ = 0; \
      for (int i = 0; i < g_ncap && mi_ < 5; i++) { \
        if (strcmp(g_cap[i].rtype, "t-rot")) continue; \
        map[mi_++] = strstr(g_cap[i].props, "\"_detail_pending\":true") ? 'P' \
                   : strstr(g_cap[i].props, "\"detail.who\"") ? 'D' : '?'; } } while (0)
    const cap *tn = NULL;

    /* 71a. No stored position: hops 1-2, the rest pending, and the stop is
     * stored as the next run's start. */
    ROT_FX();
    rc = run_source_resume("T_DEEP_ROT", NULL, NULL);
    ROT_MAP();
    tn = NULL;
    cap_count("collector-truncation-notice", &tn);
    ok(rc == 0 && cap_count("t-rot", NULL) == 5 && g_ncalls == 3 && !strcmp(map, "DDPPP"),
       "71a: run 1 deepens records 1-2 and emits 3-5 pending");
    ok(g_res_set && !strcmp(g_res_out, "d=2"),
       "71a: the budget's stopping point is stored as the next run's start (d=2)");
    ok(tn && strstr(tn->props, "\"window_start\":0") && strstr(tn->props, "\"window_end\":2") &&
       strstr(tn->props, "\"next_run_starts_at\":2") &&
       strstr(tn->props, "\"pending_after_window\":3") &&
       strstr(tn->props, "\"detail_budget_hit\":\"count\"") &&
       strstr(tn->title, "deepened 2 of 5 records (3 pending): hops read records 1-2 of 5") &&
       strstr(tn->props, "this run's detail hops read records 1-2 of 5; the per-run "
                         "detail request budget ran out"),
       "71a: the notice names the window it read (records 1-2 of 5) and where the next run starts");

    /* 71b. Resumed at d=2: records 1-2 are emitted pending WITHOUT a request,
     * the hops read 3-4, and 4 is stored. */
    ROT_FX();
    rc = run_source_resume("T_DEEP_ROT", NULL, "d=2");
    ROT_MAP();
    tn = NULL;
    cap_count("collector-truncation-notice", &tn);
    ok(rc == 0 && g_ncalls == 3 && !strcmp(map, "PPDDP") &&
       g_ncap >= 4 && strstr(g_cap[2].props, "\"detail.who\":\"three\"") &&
       strstr(g_cap[3].props, "\"detail.who\":\"four\"") && strstr(g_last_url, "/rdet/4"),
       "71b: run 2 starts its hops at record 3 (no request for 1 or 2) and deepens 3-4");
    ok(g_res_set && !strcmp(g_res_out, "d=4"), "71b: and stores d=4");
    ok(tn && strstr(tn->props, "\"window_start\":2") && strstr(tn->props, "\"window_end\":4") &&
       strstr(tn->props, "\"pending_before_window\":2") &&
       strstr(tn->props, "\"pending_after_window\":1") &&
       strstr(tn->props, "\"detail_pending\":3") &&
       strstr(tn->title, "hops read records 3-4 of 5") &&
       strstr(tn->props, "records 3-4 of 5, starting where the previous run's budget stopped"),
       "71b: the notice counts the 2 records before the window and the 1 after it");

    /* 71c. Resumed at d=4: record 5 is deepened, the list ends with budget
     * left, and the position is CLEARED so run 4 starts again at record 1.
     * The budget did not run out, and the notice says so. */
    ROT_FX();
    rc = run_source_resume("T_DEEP_ROT", NULL, "d=4");
    ROT_MAP();
    tn = NULL;
    cap_count("collector-truncation-notice", &tn);
    ok(rc == 0 && g_ncalls == 2 && !strcmp(map, "PPPPD"),
       "71c: run 3 deepens record 5 only");
    ok(g_res_set && g_res_out[0] == 0,
       "71c: the hops reached the end, so the position is cleared (the rotation starts over)");
    ok(tn && strstr(tn->props, "\"detail_budget_hit\":\"none\"") &&
       strstr(tn->props, "\"next_run_starts_at\":0") &&
       strstr(tn->props, "\"pending_before_window\":4") &&
       strstr(tn->props, "\"pending_after_window\":0") &&
       strstr(tn->props, "the next run's hops start again at the first record"),
       "71c: the notice says the window reached the end and the next run starts at 0");

    /* 71d. A position that is not ours (a page URL, a date window, garbage, a
     * negative) is treated as absent: the hops start at record 1. */
    static const char *foreign[] = { "https://x.test/rlist?page=3", "w=2026-01-01",
                                     "d=abc", "d=-3", "d=2x" };
    int all_from_zero = 1;
    for (size_t f = 0; f < sizeof foreign / sizeof *foreign; f++) {
      ROT_FX();
      rc = run_source_resume("T_DEEP_ROT", NULL, foreign[f]);
      ROT_MAP();
      if (rc != 0 || strcmp(map, "DDPPP") || strcmp(g_res_out, "d=2")) {
        all_from_zero = 0;
        printf("        (token \"%s\": map %s, stored \"%s\")\n", foreign[f], map, g_res_out);
      }
    }
    ok(all_from_zero, "71d: a token of another shape reads as no position (hops start at record 1)");

    /* 71e. A position past the end of a list that SHRANK: no hop this run, and
     * the rotation starts over rather than staying past the end for ever. */
    ROT_FX();
    rc = run_source_resume("T_DEEP_ROT", NULL, "d=40");
    ROT_MAP();
    ok(rc == 0 && g_ncalls == 1 && !strcmp(map, "PPPPP") && g_res_set && g_res_out[0] == 0,
       "71e: a stored start past the end deepens nothing and clears the position");
    tn = NULL;
    cap_count("collector-truncation-notice", &tn);
    ok(tn && strstr(tn->title, "hops read no record (the stored start, record 41, is past "
                               "the end of 5)") &&
       strstr(tn->props, "\"window_start\":5") && strstr(tn->props, "\"window_end\":5") &&
       strstr(tn->props, "\"stored_start\":40") &&
       strstr(tn->props, "\"pending_before_window\":5"),
       "71e: the notice says no record was read and names the stored start past the end");

    /* 71f. Page 1 refused: no record reached the hop, so the run says nothing
     * about the rotation and the stored position is left as it was. */
    fx_reset();
    fx_add("/rlist", 500, "{\"error\":\"down\"}");
    rc = run_source_resume("T_DEEP_ROT", NULL, "d=2");
    ok(!g_res_set, "71f: a run that read no record leaves the stored position untouched");

    /* 71g. A budget that covers the whole list stores nothing, as before. */
    fx_reset();
    fx_add("/rdet/", 200, "{\"who\":\"x\"}");
    fx_add("/rlist", 200, "{\"items\":[{\"name\":\"a\",\"num\":\"1\"},{\"name\":\"b\",\"num\":\"2\"}]}");
    rc = run_source_resume("T_DEEP_ROT", NULL, NULL);
    ok(rc == 0 && g_ncalls == 3 && !g_res_set &&
       cap_count("collector-truncation-notice", NULL) == 0,
       "71g: every record deepened in one run -> no position written, no notice");

    /* 71h. An entity run does not rotate, whatever it is handed. */
    fx_reset();
    fx_add("/detail/1", 200, "{\"role\":\"first\"}");
    fx_add("/detail/", 200, "{\"role\":\"x\"}");
    fx_add("/list?q=", 200, "{\"items\":[{\"name\":\"A\",\"num\":\"1\"},"
                            "{\"name\":\"B\",\"num\":\"2\"},{\"name\":\"C\",\"num\":\"3\"}]}");
    rc = run_source_resume("T_DEEP", "acme", "d=1");
    ok(rc == 0 && g_ncap >= 1 && strstr(g_cap[0].props, "\"detail.role\":\"first\"") &&
       !(g_res_set && !strncmp(g_res_out, "d=", 2)),
       "71h: an entity run starts its hops at record 1 and stores no rotation");

    /* 71i. A page_resume row owns its position: a d= token is not read as a
     * rotation, and none is written. */
    fx_reset();
    fx_add("/rdet/", 200, "{\"who\":\"x\"}");
    fx_add("/rpr", 200, "{\"items\":[{\"name\":\"a\",\"num\":\"1\"},{\"name\":\"b\",\"num\":\"2\"}]}");
    rc = run_source_resume("T_DEEP_ROT_PR", NULL, "d=1");
    {
      int first_deep = g_ncap >= 1 && !strcmp(g_cap[0].rtype, "t-rotpr") &&
                       strstr(g_cap[0].props, "\"detail.who\"") != NULL;
      ok(rc == 0 && first_deep && !(g_res_set && !strncmp(g_res_out, "d=", 2)),
         "71i: on a page_resume row the hops start at record 1 and no d= position is stored");
    }

    /* 71j. The CLOCK, not the count, stops the hops (test 38's fixture): the
     * first record the clock refused is where the next run starts. */
    setenv("JO_HP_DETAIL_SEC", "1", 1);
    fx_reset();
    fx_add("/td/", 200, "{\"ok\":1}");
    fx_add("/tl", 200, "{\"items\":[{\"name\":\"a\",\"num\":\"1\"},"
           "{\"name\":\"b\",\"num\":\"2\"},{\"name\":\"c\",\"num\":\"3\"}]}");
    g_fx_delay_ms = 600;
    rc = run_source_resume("T_DEEP_TIME", NULL, NULL);
    g_fx_delay_ms = 0;
    unsetenv("JO_HP_DETAIL_SEC");
    tn = NULL;
    cap_count("collector-truncation-notice", &tn);
    ok(rc == 0 && g_ncalls == 3 && g_res_set && !strcmp(g_res_out, "d=2") &&
       tn && strstr(tn->props, "\"detail_budget_hit\":\"time\"") &&
       strstr(tn->title, "hops read records 1-2 of 3"),
       "71j: a run the clock stopped stores the first record it refused (d=2) as the next start");
    #undef ROT_FX
    #undef ROT_MAP
  }

  /* 70. Review 2026-12-13 (engine3). */
  /* 70a. The expanded {key} never reaches a stored record: "endpoint" and
   *      "detail_url" carry the literal {key}; the request still sends it. */
  setenv("HP_TEST_RKEY", "S3CRETk3y", 1);
  fx_reset();
  fx_add("/rk?q=", 200, "{\"items\":[{\"id\":\"7\",\"name\":\"Seven\"}]}");
  fx_add("/rkd/7", 200, "{\"extra\":\"x\"}");
  rc = run_source("TR_KEYED", "acme");
  ok(rc == 0 && g_ncap == 1 && strstr(g_full[0], "S3CRETk3y") == NULL &&
     strstr(g_full[0], "\"endpoint\":\"https://x.test/rk?q=acme&api_key={key}\"") != NULL &&
     strstr(g_full[0], "\"detail_url\":\"https://x.test/rkd/7?k={key}\"") != NULL,
     "70a: no API key in endpoint/detail_url; the literal {key} instead");
  ok(strstr(g_last_url, "k=S3CRETk3y") != NULL, "70a: the request itself still carries the key");
  unsetenv("HP_TEST_RKEY");
  /* 70b. A root-level refusal envelope at HTTP 200 is a failed fetch, not a
   *      record; a success envelope with nothing in it is the honest empty;
   *      a real single-object record (with "success": false among its own
   *      fields) is still a record. */
  fx_reset();
  fx_add("/rr?q=", 200, "{\"message\":\"API rate limit exceeded\"}");
  rc = run_source("TR_ROOT", "acme");
  ok(g_ncap == 1 && !strcmp(g_cap[0].rtype, "collector-fetch-failure") &&
     strstr(g_cap[0].props, "API rate limit exceeded") != NULL,
     "70b: {\"message\":…} alone is a refusal, filed as a fetch failure");
  fx_reset();
  fx_add("/rr?q=", 200, "{\"status\":\"error\",\"code\":17}");
  rc = run_source("TR_ROOT", "acme");
  ok(g_ncap == 1 && !strcmp(g_cap[0].rtype, "collector-fetch-failure"),
     "70b: {\"status\":\"error\"} is a refusal");
  fx_reset();
  fx_add("/rr?q=", 200, "{\"status\":\"ok\",\"message\":\"no results\",\"data\":[]}");
  rc = run_source("TR_ROOT", "acme");
  ok(rc == 0 && g_ncap == 0, "70b: an empty success envelope stores nothing and is no failure");
  fx_reset();
  fx_add("/rr?q=", 200, "{\"id\":\"L1\",\"name\":\"Launch one\",\"success\":false}");
  rc = run_source("TR_ROOT", "acme");
  ok(rc == 0 && g_ncap == 1 && !strcmp(g_cap[0].rtype, "t-rr"),
     "70b: control — a record with fields of its own is still a record");
  /* 70c. A detail hop answering an error document, or one whose detail_path
   *      does not resolve, is a failed hop (stamped), never cached data. */
  fx_reset();
  fx_add("/de?q=", 200, "{\"items\":[{\"id\":\"1\",\"name\":\"A\"},{\"id\":\"2\",\"name\":\"B\"}]}");
  fx_add("/ded/1", 200, "{\"error\":{\"code\":403,\"message\":\"quota\"}}");
  fx_add("/ded/2", 200, "{\"other\":{\"k\":1}}");
  rc = run_source("TR_DEEPERR", "acme");
  ok(g_ncap == 2 && strstr(g_cap[0].props, "detail answered an error document") &&
     strstr(g_cap[1].props, "detail_path did not resolve"),
     "70c: detail error document / unresolved detail_path are stamped as failed hops");
  /* 70d. {Q} is JSON-escaped in a JSON body, and an entity that would climb
   *      a URL path is not asked at all (not an empty answer). */
  fx_reset();
  fx_add("/qb", 200, "{\"items\":[]}");
  rc = run_source("TR_QBODY", "a\"b\\c");
  ok(strstr(g_last_body, "{\"q\":\"a\\\"b\\\\c\"}") != NULL, "70d: {Q} is JSON-escaped in a JSON body");
  fx_reset();
  fx_add("/qp/", 200, "{\"items\":[]}");
  rc = run_source("TR_QPATH", "../admin");
  ok(rc == 0 && g_ncalls == 0 && hp_last_not_asked() != NULL,
     "70d: {Q} with '..' in a URL path: not asked, and hp_last_not_asked says why");
  fx_reset();
  fx_add("/qp/owner/repo%2B1/meta", 200, "{\"items\":[{\"id\":\"1\",\"name\":\"x\"}]}");
  rc = run_source("TR_QPATH", "owner/repo+1");
  ok(rc == 0 && g_ncap == 1 && hp_last_not_asked() == NULL,
     "70d: {Q} keeps the path's slash and percent-encodes the rest");
  /* 70e. OAI-PMH <error> is a refusal; noRecordsMatch is the honest empty. */
  fx_reset();
  fx_add("/oai?q=", 200, "<?xml version=\"1.0\"?><OAI-PMH><error code=\"badArgument\">"
                         "bad set</error></OAI-PMH>");
  rc = run_source("TR_XML", "x");
  ok(g_ncap == 1 && !strcmp(g_cap[0].rtype, "collector-fetch-failure") &&
     strstr(g_cap[0].props, "badArgument"), "70e: an OAI-PMH <error> is a fetch failure");
  fx_reset();
  fx_add("/oai?q=", 200, "<?xml version=\"1.0\"?><OAI-PMH><error code=\"noRecordsMatch\">"
                         "none</error></OAI-PMH>");
  rc = run_source("TR_XML", "x");
  ok(rc == 0 && g_ncap == 0, "70e: noRecordsMatch is the honest empty");
  /* 70f. A one-request answer exactly as full as `hitsPerPage` asks is
   *      disclosed; so is Nominatim's 40 under limit=50 (its documented cap). */
  fx_reset();
  fx_add("/hpp?q=", 200, "{\"hits\":[{\"id\":\"1\",\"name\":\"a\"},{\"id\":\"2\",\"name\":\"b\"},"
                         "{\"id\":\"3\",\"name\":\"c\"}]}");
  rc = run_source("TR_HPP", "x");
  ok(g_ncap == 4 && !strcmp(g_cap[3].rtype, "collector-truncation-notice"),
     "70f: hitsPerPage=3 answered with 3 files the full-page notice");
  {
    static char nomi[40 * 64 + 8];
    size_t w = 0;
    w += (size_t)snprintf(nomi + w, sizeof nomi - w, "[");
    for (int i = 0; i < 40; i++)
      w += (size_t)snprintf(nomi + w, sizeof nomi - w, "%s{\"place_id\":%d,\"name\":\"p%d\"}",
                            i ? "," : "", i + 1, i + 1);
    snprintf(nomi + w, sizeof nomi - w, "]");
    fx_reset();
    fx_add("nominatim.openstreetmap.org/search", 200, nomi);
    rc = run_source("TR_NOMI", "x");
    ok(g_ncap == 41 && !strcmp(g_cap[40].rtype, "collector-truncation-notice"),
       "70f: Nominatim limit=50 answered with its cap of 40 files the full-page notice");
  }
  /* 70g. null and "" are stored as the values the upstream sent. */
  fx_reset();
  fx_add("/hpp?q=", 200, "{\"hits\":[{\"id\":\"1\",\"name\":\"a\",\"end\":null,\"mid\":\"\"}]}");
  rc = run_source("TR_HPP", "x");
  ok(g_ncap >= 1 && strstr(g_cap[0].props, "\"end\":null") && strstr(g_cap[0].props, "\"mid\":\"\""),
     "70g: null and \"\" fields are kept");
  /* 70i. {quarter} renders beside {date:%Y} (the SEC daily-index layout). */
  {
    fx_reset();
    fx_add("/di/", 200, "{\"directory\":{\"item\":[{\"name\":\"form.idx\"}]}}");
    rc = run_source("TR_QTR", NULL);
    time_t now = time(NULL); struct tm tmv; gmtime_r(&now, &tmv);
    char want[64];
    snprintf(want, sizeof want, "/di/%04d/QTR%d/index.json", tmv.tm_year + 1900, tmv.tm_mon / 3 + 1);
    if (!(rc == 0 && g_ncap == 1 && strstr(g_last_url, want) != NULL))
      printf("      rc=%d ncap=%d url=%s want=%s\n", rc, g_ncap, g_last_url, want);
    ok(rc == 0 && g_ncap == 1 && strstr(g_last_url, want) != NULL,
       "70i: {date:%Y}/QTR{quarter} renders the current UTC year and quarter");
  }
  /* 70j. A derived pivot pages by the derived endpoint's own offset
   *      (derive_info page_param/page_size), from 0, not by the row's page
   *      number or next link. */
  {
    fx_reset();
    fx_add("start=4", 200, "{\"result\":{\"results\":[]}}");
    fx_add("start=2", 200,
           "{\"result\":{\"results\":[{\"id\":\"c\",\"title\":\"C\"},{\"id\":\"d\",\"title\":\"D\"}]}}");
    fx_add("package_search", 200,
           "{\"result\":{\"results\":[{\"id\":\"a\",\"title\":\"A\"},{\"id\":\"b\",\"title\":\"B\"}]}}");
    hp_run_derived_set("https://x.test/api/3/action/package_search?q={q}&rows=2",
                       "result.results", "id", "title", "start", 2);
    rc = run_source("TR_DRVPG", "tokyo");
    hp_run_derived_set(NULL, NULL, NULL, NULL, NULL, 0);
    if (!(rc == 0 && g_ncap == 4 && strstr(g_last_url, "start=4") && !strstr(g_last_url, "page=")))
      printf("      rc=%d ncap=%d calls=%d url=%s\n", rc, g_ncap, g_ncalls, g_last_url);
    ok(rc == 0 && g_ncap == 4 && strstr(g_last_url, "start=4") != NULL &&
       strstr(g_last_url, "page=") == NULL,
       "70j: derived pivot pages package_search by start=0,2,4 (its own page_param/page_size)");
  }
  /* 70k. An entity-less run of an on-demand row asks nothing and says why
   *      (hp_last_not_asked, read by the dispatcher to judge not_obtained). */
  {
    fx_reset();
    rc = run_source("TR_HPP", NULL);
    ok(rc == 0 && g_ncalls == 0 && hp_last_not_asked() != NULL,
       "70k: an on-demand row with no entity is not asked, with a reason");
    rc = run_source("TR_HPP", "x");
    ok(hp_last_not_asked() == NULL, "70k: an asked run clears the reason");
  }
  /* 70h. VJSON (jsonlist_emit_paged): an OBJECT page 1 with no array at all,
   *      on a "" or "*" path, is a failed fetch; "*" over an empty array is
   *      the honest empty. */
  {
    intel_sink vs = { .ctx = NULL, .emit = cap_emit };
    fx_reset(); g_ncap = 0;
    fx_add("/vj1", 200, "{\"message\":\"API rate limit exceeded\"}");
    int n1 = jsonlist_emit_paged(&vs, "VJ_T", NULL, "https://x.test/vj1", 1000, "",
                                 "t-vj", "en", "[]");
    fx_reset(); g_ncap = 0;
    fx_add("/vj2", 200, "{\"error_code\":5,\"msg\":\"bad key\"}");
    int n2 = jsonlist_emit_paged(&vs, "VJ_T", NULL, "https://x.test/vj2", 1000, "*",
                                 "t-vj", "en", "[]");
    fx_reset(); g_ncap = 0;
    fx_add("/vj3", 200, "{\"results\":[],\"count\":0}");
    int n3 = jsonlist_emit_paged(&vs, "VJ_T", NULL, "https://x.test/vj3", 1000, "*",
                                 "t-vj", "en", "[]");
    ok(n1 == -1 && n2 == -1 && n3 == 0,
       "70h: VJSON object-with-no-array page 1 is -1; \"*\" over an empty array is an honest 0");
  }

  /* 71. SESSIONS AND FORMS (hpengine.h `session`, `form_url`). */
  {
    static const char FORM[] =
      "<html><!-- <input type=\"hidden\" name=\"__VIEWSTATE\" value=\"OLD\"> -->"
      "<form method=\"post\"><input type=\"hidden\" name=\"__VIEWSTATE\" "
      "value=\"dDw+a/b==&amp;\"><INPUT TYPE=HIDDEN NAME=__EVENTVALIDATION VALUE=ev1>"
      "<input type='hidden' name='__RequestVerificationToken' value='rvt 9'>"
      "<input type=\"text\" name=\"q\"></form></html>";
    static const char ITEMS[] = "{\"items\":[{\"id\":\"1\",\"name\":\"A\"}]}";

    /* 71a. the form's GET starts the session; the search POST carries the
     *      cookie, the lifted state URL-encoded, and the form's content type */
    fx_reset();
    int s0 = g_sess_new, f0 = g_sess_free;
    fx_add_cookie("/sform", 200, FORM, "ASP.NET_SessionId=s1");
    fx_add("/ssearch", 200, ITEMS);
    rc = run_source("TS_FORM", "smith");
    ok(rc == 0 && g_ncap == 1 && g_ncalls == 2, "71a: form GET then search POST, one record");
    ok(!g_call_cookie[0][0] && !strcmp(g_call_cookie[1], "ASP.NET_SessionId=s1"),
       "71a: the cookie the form's GET set rides the search POST");
    ok(!strcmp(g_last_body, "__VIEWSTATE=dDw%2Ba%2Fb%3D%3D%26&__EVENTVALIDATION=ev1&q=smith"),
       "71a: {form:NAME} lifted (comment skipped, entities decoded) and URL-encoded");
    ok(strstr(g_last_hdrs, "X-Token: rvt 9\n") != NULL,
       "71a: {form:NAME} expands in a header too, as written (not URL-encoded)");
    ok(strstr(g_last_hdrs, "Content-Type: application/x-www-form-urlencoded") != NULL,
       "71a: a form row posts as the form does, not as JSON");
    ok(strstr(g_call_hdrs[0], "Accept: text/html") && !strstr(g_call_hdrs[0], "Content-Type"),
       "71a: the form page is asked for as HTML, with no body type");
    ok(g_sess_new == s0 + 1 && g_sess_free == f0 + 1,
       "71a: one jar for the run, discarded when the run ends");

    /* 71b. {form} = form_fields, in their order */
    fx_reset();
    fx_add_cookie("/sform", 200, FORM, "S=1");
    fx_add("/ssearch", 200, ITEMS);
    rc = run_source("TS_FORMFF", "x");
    ok(rc == 0 && !strcmp(g_last_body, "__EVENTVALIDATION=ev1&__VIEWSTATE=dDw%2Ba%2Fb%3D%3D%26&q=x"),
       "71b: {form} sends form_fields, in form_fields order");
    /* 71c. {form} with no form_fields = every hidden input, page order */
    fx_reset();
    fx_add("/sform", 200, FORM);
    fx_add("/ssearch", 200, ITEMS);
    rc = run_source("TS_FORMHID", "x");
    ok(rc == 0 && !strcmp(g_last_body, "__VIEWSTATE=dDw%2Ba%2Fb%3D%3D%26&__EVENTVALIDATION=ev1"
                                       "&__RequestVerificationToken=rvt%209&q=x"),
       "71c: {form} alone sends every hidden input, in page order");

    /* 71d. a form page lacking a declared field: a disclosed failure, the
     *      search never sent */
    fx_reset();
    fx_add("/sform", 200, "<form><input type=hidden name=__VIEWSTATE value=v>"
                          "<input type=hidden name=__RequestVerificationToken value=t></form>");
    fx_add("/ssearch", 200, ITEMS);
    rc = run_source("TS_FORM", "smith");
    const cap *ff = NULL;
    ok(rc < 0 && g_ncalls == 1, "71d: missing __EVENTVALIDATION -> rc<0, search not sent");
    ok(cap_count("collector-fetch-failure", &ff) == 1 && ff &&
       strstr(ff->props, "\"missing_fields\":[\"__EVENTVALIDATION\"]") &&
       strstr(ff->props, "\"stage\":\"form_url\"") &&
       strstr(ff->props, "\"url\":\"https://x.test/sform\""),
       "71d: the notice names the form, the stage and the missing field");
    ok(g_ncap == 1, "71d: nothing but the notice is stored");
    /* 71e. {form} alone on a page with no hidden input */
    fx_reset();
    fx_add("/sform", 200, "<form><input name=q></form>");
    rc = run_source("TS_FORMHID", "x");
    ok(rc < 0 && g_ncalls == 1 && cap_count("collector-fetch-failure", NULL) == 1,
       "71e: {form} with no hidden input on the page is a disclosed failure");
    /* 71f. the form page refused */
    fx_reset();
    fx_add("/sform", 503, "<html>busy</html>");
    rc = run_source("TS_FORM", "smith");
    ff = NULL;
    ok(rc < 0 && g_ncalls == 1 && cap_count("collector-fetch-failure", &ff) == 1 && ff &&
       strstr(ff->props, "\"http_status\":503") && !strstr(ff->props, "missing_fields"),
       "71f: a refused form page is a disclosed failure with its status");

    /* 71g. session=1: the cookie the list set rides the detail hop */
    fx_reset();
    fx_add_cookie("/sa?q=", 200, ITEMS, "SID=s1");
    fx_add("/sd/1", 200, "{\"x\":1}");
    rc = run_source("TS_SESS", "a");
    ok(rc == 0 && g_ncalls == 2 && !g_call_cookie[0][0] && !strcmp(g_call_cookie[1], "SID=s1"),
       "71g: session=1 carries request 1's cookie to request 2 (the detail hop)");
    /* 71h. no leakage: another row, and the same row's next run, start empty */
    fx_reset();
    fx_add_cookie("/sa?q=", 200, ITEMS, "SID=s2");
    fx_add("/sd/1", 200, "{\"x\":1}");
    rc = run_source("TS_PLAIN", "a");
    ok(rc == 0 && g_ncalls == 2 && !g_call_cookie[0][0] && !g_call_cookie[1][0],
       "71h: a row without session keeps no cookie, and sees none of TS_SESS's");
    fx_reset();
    fx_add("/sa?q=", 200, ITEMS);
    fx_add("/sd/1", 200, "{\"x\":1}");
    rc = run_source("TS_SESS", "a");
    ok(rc == 0 && !g_call_cookie[0][0] && !g_call_cookie[1][0],
       "71h: the next run of the session row starts with an empty jar");
    ok(g_sess_new == g_sess_free && g_sess_absorb == g_sess_new,
       "71h: every jar was freed and its run folded into the caller's client");
    char *dj = hp_describe_json("TS_FORMFF");
    ok(dj && strstr(dj, "\"form_url\":\"https://x.test/sform\"") &&
       strstr(dj, "\"form_fields\":\"__EVENTVALIDATION, __VIEWSTATE\""),
       "71i: hp_describe_json lists form_url and form_fields");
    free(dj);
  }

  /* 101. empty_when (hpengine.h): the upstream's OWN "nothing matched" page.
   *
   * THE GAP, measured on this engine before the field existed (2026-12-21,
   * the batch-95 FILTER_UNCHECKED rows): the site's no-results page — an
   * HTML document with no record anchor and the words "No results found" —
   * was the honest empty on an HTML row (rc 0, nothing filed), but on a JSON,
   * XML and CSV row it filed a collector-fetch-failure ("the body is an HTML
   * document"), and a JSON `{"message":"No results found","count":0}` filed
   * array-path-missing, whose remedy is to re-point a path that is fine. The
   * (c) cases below are those readings, kept as the controls: a body with
   * neither records nor the declared text is reported exactly as before. */
  {
    static const char *NR_PAGE =
      "<!DOCTYPE html><html><head><title>Search</title></head><body>"
      "<a href=\"/about\">About us</a><p>No results found</p></body></html>";
    static const char *OTHER_PAGE =
      "<!DOCTYPE html><html><head><title>Search</title></head><body>"
      "<a href=\"/about\">About us</a><p>Please refine your query</p></body></html>";
    const char *ids[]  = { "T_EW_JSON", "T_EW_XML", "T_EW_CSV" };
    const char *pats[] = { "/ewj?q=", "/ewx?q=", "/ewc.csv?q=" };
    for (int i = 0; i < 3; i++) {
      char what[256];
      /* (a) the declared text, no records: an honest empty, nothing filed. */
      fx_reset(); fx_add(pats[i], 200, NR_PAGE); g_ncap = 0;
      rc = run_source(ids[i], "zzqx");
      snprintf(what, sizeof what, "101a: %s: the upstream's no-results page is "
               "rc 0, no record, no fetch-failure or shape notice", ids[i]);
      ok(rc == 0 && g_ncap == 0, what);
      /* (c) the control: the same page without the text files as before. */
      fx_reset(); fx_add(pats[i], 200, OTHER_PAGE); g_ncap = 0;
      rc = run_source(ids[i], "zzqx");
      snprintf(what, sizeof what, "101c: %s: an HTML page WITHOUT the text is "
               "still a fetch failure", ids[i]);
      ok(rc == 0 && cap_count("collector-fetch-failure", NULL) == 1, what);
    }

    /* JSON envelope: the message the API answers instead of an array. */
    fx_reset();
    fx_add("/ewj?q=", 200, "{\"message\":\"No matching companies\",\"count\":0}");
    g_ncap = 0; rc = run_source("T_EW_JSON", "zzqx");
    ok(rc == 0 && g_ncap == 0,
       "101a: a JSON {\"message\":<declared text>} is an honest empty, no array-path-missing");
    fx_reset();
    fx_add("/ewj?q=", 200, "{\"message\":\"Index rebuilt\",\"count\":0}");
    g_ncap = 0; rc = run_source("T_EW_JSON", "zzqx");
    { const cap *nt = NULL;
      ok(rc == 0 && cap_count(NOTICE, &nt) == 1 && nt &&
         strstr(nt->key, "shape:array-path-missing:") != NULL,
         "101c: a JSON envelope without the text still files array-path-missing"); }

    /* (b) records AND the text: the field changes nothing. */
    fx_reset();
    fx_add("/ewj?q=", 200, "{\"results\":[{\"id\":\"1\",\"name\":\"Alpha KK\"},"
           "{\"id\":\"2\",\"name\":\"Beta KK\"}],\"hint\":\"No results found? Try kana\"}");
    g_ncap = 0; rc = run_source("T_EW_JSON", "Alpha");
    ok(rc == 0 && cap_count("t-ew", NULL) == 2 && g_ncap == 2,
       "101b: JSON records beside the text are emitted normally");
    fx_reset();
    fx_add("/ewx?q=", 200, "<?xml version=\"1.0\"?><r><note>No results found</note>"
           "<target><ref>1</ref><name>Alpha</name></target>"
           "<target><ref>2</ref><name>Beta</name></target></r>");
    g_ncap = 0; rc = run_source("T_EW_XML", "Alpha");
    ok(rc == 0 && cap_count("t-xml", NULL) == 2,
       "101b: XML records beside the text are emitted normally");
    fx_reset();
    fx_add("/ewc.csv?q=", 200, "id,name\n1,No results found\n2,Beta\n");
    g_ncap = 0; rc = run_source("T_EW_CSV", "Alpha");
    ok(rc == 0 && cap_count("t-csv", NULL) == 2,
       "101b: CSV rows carrying the text are records, emitted normally");

    /* HTML: the no-results page in Japanese, with the first character as a
     * numeric reference (matched after hp_xml_decode). */
    fx_reset();
    fx_add("/ewh?q=", 200,
           "<html><body><a href=\"/about\">About us</a>"
           "<p>&#x8a72;当するデータはありません</p></body></html>");
    g_ncap = 0; rc = run_source("T_EW_HTML", "zzqx");
    ok(rc == 0 && g_ncap == 0,
       "101a: HTML: the Japanese no-results text, entity-encoded, is an honest empty");
    /* HTML whose only /rec/ anchors carry no usable label: anchors-unlabelled
     * without the text (c), taken back with it (a). The text sits in the
     * <title>: in the body the context-label fallback would borrow it as the
     * anchors' label and emit them as records, which (b) leaves alone. */
    fx_reset();
    fx_add("/ewh?q=", 200, "<html><head><title>Search</title></head><body><ul>"
           "<li><a href=\"/rec/1\">1</a></li><li><a href=\"/rec/2\">2</a></li></ul></body></html>");
    g_ncap = 0; rc = run_source("T_EW_HTML", "zzqx");
    { const cap *nt = NULL;
      ok(rc == 0 && cap_count(NOTICE, &nt) == 1 && nt &&
         strstr(nt->key, "anchors-unlabelled") != NULL,
         "101c: HTML without the text still files anchors-unlabelled"); }
    fx_reset();
    fx_add("/ewh?q=", 200, "<html><head><title>No results found</title></head><body><ul>"
           "<li><a href=\"/rec/1\">1</a></li><li><a href=\"/rec/2\">2</a></li></ul></body></html>");
    g_ncap = 0; rc = run_source("T_EW_HTML", "zzqx");
    ok(rc == 0 && g_ncap == 0,
       "101a: HTML with the text: the pager's digit anchors file no notice");
    fx_reset();
    fx_add("/ewh?q=", 200, "<html><a href=\"/rec/1\">Alpha record</a>"
           "<a href=\"/rec/2\">Beta record</a><p>No results found for Gamma</p></html>");
    g_ncap = 0; rc = run_source("T_EW_HTML", "Alpha");
    ok(rc == 0 && cap_count("t-html", NULL) == 2,
       "101b: HTML records beside the text are emitted normally");

    /* A "not found" status carrying the text (some search pages 404 it). */
    fx_reset(); fx_add("/ewj?q=", 404, NR_PAGE); g_ncap = 0;
    rc = run_source("T_EW_JSON", "zzqx");
    ok(rc == 0 && g_ncap == 0, "101a: a 404 carrying the text is an honest empty");
    fx_reset(); fx_add("/ewj?q=", 404, OTHER_PAGE); g_ncap = 0;
    rc = run_source("T_EW_JSON", "zzqx");
    ok(rc == 0 && cap_count("collector-fetch-failure", NULL) == 1,
       "101c: a 404 without the text still files its fetch failure");
    /* A 5xx is a failure whatever it says. */
    fx_reset(); fx_add("/ewj?q=", 503, NR_PAGE); g_ncap = 0;
    rc = run_source("T_EW_JSON", "zzqx");
    ok(rc == -1, "101c: a 503 carrying the text is still a hard error");
    fx_reset(); fx_add("/ewj?q=", 429, NR_PAGE); g_ncap = 0;
    rc = run_source("T_EW_JSON", "zzqx");
    ok(!(rc == 0 && g_ncap == 0),
       "101c: a 429 carrying the text is never an honest empty");

    /* 101d. A REFUSAL wins over the text. A site's search template can print
     * its no-results line on the very page that says the site is down, is
     * rate-limiting, or is a bot wall: that fetch did not happen, and reading
     * it as an honest empty would be fabrication by omission (rule 1). Each
     * body below carries the declared text AND a refusal's own words; each
     * must file its fetch failure exactly as it would without empty_when. */
    {
      static const char *MAINT_NR =
        "<!DOCTYPE html><html><head><title>Site Maintenance</title></head>"
        "<body><a href=\"/about\">About us</a><p>No results found</p></body></html>";
      static const char *MAINT_JA_NR =
        "<!DOCTYPE html><html><head>"
        "<title>\xe3\x83\xa1\xe3\x83\xb3\xe3\x83\x86\xe3\x83\x8a\xe3\x83\xb3"
        "\xe3\x82\xb9\xe4\xb8\xad</title></head><body><p>"
        "\xe8\xa9\xb2\xe5\xbd\x93\xe3\x81\x99\xe3\x82\x8b"
        "\xe3\x83\x87\xe3\x83\xbc\xe3\x82\xbf\xe3\x81\xaf\xe3\x81\x82"
        "\xe3\x82\x8a\xe3\x81\xbe\xe3\x81\x9b\xe3\x82\x93</p></body></html>";
      static const char *WALL_NR =
        "<!DOCTYPE html><html><head><title>Just a moment...</title></head>"
        "<body><p>No results found</p></body></html>";
      static const char *RL_NR =
        "<!DOCTYPE html><html><head><title>Search</title></head>"
        "<body><p>Too Many Requests</p><p>No results found</p></body></html>";
      const char *bodies[] = { MAINT_NR, WALL_NR, RL_NR };
      const char *bname[]  = { "maintenance", "bot wall", "rate limit" };
      for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
          char what[256];
          fx_reset(); fx_add(pats[j], 200, bodies[i]); g_ncap = 0;
          rc = run_source(ids[j], "zzqx");
          snprintf(what, sizeof what, "101d: %s: a %s page carrying the text "
                   "still files its fetch failure", ids[j], bname[i]);
          ok(rc == 0 && cap_count("collector-fetch-failure", NULL) == 1, what);
        }
      }
      /* The HTML row, where a no-anchor page used to be the honest empty: a
       * maintenance page in Japanese with the Japanese no-results text. */
      fx_reset(); fx_add("/ewh?q=", 200, MAINT_JA_NR); g_ncap = 0;
      rc = run_source("T_EW_HTML", "zzqx");
      { const cap *nt = NULL;
        ok(rc == 0 && cap_count("collector-fetch-failure", &nt) == 1 && nt &&
           strstr(nt->props, "SITE IS IN MAINTENANCE") != NULL,
           "101d: HTML: a maintenance page carrying the no-results text is "
           "disclosed as maintenance, not an honest empty"); }
      /* A JSON envelope: the API's own rate-limit message beside the text. */
      fx_reset();
      fx_add("/ewj?q=", 200,
             "{\"message\":\"No results found\",\"error\":\"rate limit exceeded\"}");
      g_ncap = 0; rc = run_source("T_EW_JSON", "zzqx");
      ok(!(rc == 0 && g_ncap == 0),
         "101d: a JSON envelope saying rate limit beside the text is not an honest empty");
      /* A 404 whose body is a maintenance notice that also prints the text. */
      fx_reset(); fx_add("/ewj?q=", 404, MAINT_NR); g_ncap = 0;
      rc = run_source("T_EW_JSON", "zzqx");
      ok(rc == 0 && cap_count("collector-fetch-failure", NULL) == 1,
         "101d: a 404 maintenance page carrying the text still files its fetch failure");
    }

    /* The row's declaration is listed by the source detail API. */
    { char *dj = hp_describe_json("T_EW_JSON");
      ok(dj && strstr(dj, "\"empty_when\":\"No results found,No matching companies\"") != NULL,
         "101: hp_describe_json lists empty_when");
      free(dj); }
  }

  /* 72. OBJECT MAP (hp_source.object_map). Ibaraki's itv.json is an object
   *     keyed by camera number, and its key is the only identity a camera
   *     has; array_path="." made the whole map one record. */
  {
    const char *MAP =
      "{\"26\":{\"an\":\"高橋\",\"lat\":\"36.290277\",\"lng\":\"140.421944\",\"rn\":\"涸沼川\"},"
      "\"27\":{\"an\":\"下石崎\",\"lat\":\"36.294999\",\"lng\":\"140.528611\",\"rn\":\"涸沼川\"},"
      "\"101\":{\"an\":\"水戸\",\"lat\":\"36.37\",\"lng\":\"140.47\",\"rn\":\"那珂川\"}}";
    fx_reset();
    fx_add("/itv.json", 200, MAP);
    rc = run_source("TM_OBJMAP", NULL);
    const cap *c0 = NULL;
    int n72 = cap_count("t-objmap", &c0);
    ok(rc == 0 && n72 == 3 && g_cap_ids_has("26") && g_cap_ids_has("27") && g_cap_ids_has("101"),
       "72: every member of the map is one record, keyed on its member name");
    ok(c0 && !strcmp(c0->title, "高橋") && strstr(c0->props, "\"_key\":\"26\"") &&
       strstr(c0->props, "\"rn\":\"涸沼川\"") && c0->has_geo && fabs(c0->lat - 36.290277) < 1e-6,
       "72: the member's fields, its name as _key, and its coordinates are the record's");
    ok(!strcmp(g_cap[0].key + strlen(g_cap[0].key) - 3, "|26") &&
       !strcmp(g_cap[2].key + strlen(g_cap[2].key) - 4, "|101"),
       "72: records come in the upstream's member order");
    /* 72b. No array_path means the root. */
    rc = run_source("TM_OBJMAP_NOPATH", NULL);
    ok(rc == 0 && cap_count("t-objmap", NULL) == 3,
       "72b: object_map with no array_path reads the root's members");
    /* 72c. THE CONTROL: the same body without object_map is ONE record — the
     *      gap this field closes. */
    rc = run_source("TM_OBJMAP_OFF", NULL);
    ok(rc == 0 && cap_count("t-objmapoff", NULL) == 1,
       "72c: control — without object_map the whole map is one record");
    /* 72d. Under an envelope (Toyama's still is built from the key): a member
     *      with its own _key keeps it (the name goes to _member_key), and a
     *      scalar member is kept as {_key, value}, never dropped. */
    fx_reset();
    fx_add("/omn", 200,
      "{\"updated\":\"2026-12-19T10:00\",\"data\":{\"cams\":{"
      "\"camera_272\":{\"name\":\"魚津市観音堂\",\"lat\":\"36.78506\",\"lng\":\"137.41971\"},"
      "\"camera_273\":{\"name\":\"滑川\",\"_key\":\"own\"},"
      "\"note\":\"maintenance window 02:00\"}}}");
    rc = run_source("TM_OBJMAP_NESTED", NULL);
    int n72d = cap_count("t-objmapn", NULL);
    int has_snap = 0, has_member = 0, has_wrapped = 0;
    for (int i = 0; i < g_ncap; i++) {
      if (strstr(g_cap[i].props, "\"snapshot_url\":\"https://x.test/kl/camimg/camera_272.jpg\"")) has_snap = 1;
      if (strstr(g_cap[i].props, "\"_key\":\"own\"") &&
          strstr(g_cap[i].props, "\"_member_key\":\"camera_273\"")) has_member = 1;
      if (strstr(g_cap[i].props, "\"_key\":\"note\"") &&
          strstr(g_cap[i].props, "\"value\":\"maintenance window 02:00\"")) has_wrapped = 1;
    }
    ok(rc == 0 && n72d == 3 && has_snap && has_member && has_wrapped,
       "72d: nested map — link built from _key, an upstream _key kept, a scalar member kept as {_key, value}");
    /* 72e. RULE 1: a root refusal envelope is a failed fetch, not two records
     *      named "status" and "message". */
    fx_reset();
    fx_add("/itv.json", 200, "{\"status\":\"ng\",\"message\":\"system maintenance\"}");
    rc = run_source("TM_OBJMAP", NULL);
    ok(cap_count("t-objmap", NULL) == 0 && cap_count("collector-fetch-failure", NULL) == 1,
       "72e: a refusal envelope where a map was declared is a fetch failure");
    /* 72f. RULE 1: an object of scalars that is not an envelope is not a map of
     *      records either — a shape notice, no records. */
    fx_reset();
    fx_add("/itv.json", 200, "{\"updated\":\"2026-12-19\",\"cameras\":143}");
    rc = run_source("TM_OBJMAP", NULL);
    const cap *n72f = NULL;
    ok(cap_count("t-objmap", NULL) == 0 && cap_count(NOTICE, &n72f) == 1 && n72f &&
       strstr(n72f->props, "none of whose members is an object"),
       "72f: an object with no object member is the declared shape not resolving, disclosed");
    /* 72g. An empty map is the upstream's own empty: no record, no failure. */
    fx_reset();
    fx_add("/itv.json", 200, "{}");
    rc = run_source("TM_OBJMAP", NULL);
    ok(rc == 0 && cap_count("t-objmap", NULL) == 0 && cap_count("collector-fetch-failure", NULL) == 0,
       "72g: an empty object is an honest empty");
    /* 72h. Never streamed: the tree is rewritten first, at any body size. */
    fx_reset();
    fx_add("/itv.json", 200, MAP);
    setenv("JO_HP_STREAM_MIN_BYTES", "0", 1);
    long s72 = hp_json_streamed_pages();
    rc = run_source("TM_OBJMAP", NULL);
    unsetenv("JO_HP_STREAM_MIN_BYTES");
    ok(rc == 0 && cap_count("t-objmap", NULL) == 3 && hp_json_streamed_pages() == s72,
       "72h: an object_map row reads its map whatever the stream threshold");
  }

  /* 73. JSON IN AN HTML ATTRIBUTE (hp_source.json_attr). Hyogo's root page
   *     carries 375 river cameras as data-river-cameras="[{&quot;id&quot;…". */
  {
    const char *PAGE =
      "<!DOCTYPE html><html><head><title>兵庫県河川監視</title></head><body>"
      "<div x-data-river-cameras=\"[{&quot;id&quot;:99,&quot;camera_name&quot;:&quot;decoy&quot;}]\"></div>"
      "<div id=\"map\"\n   data-river-cameras=\"[{&quot;id&quot;:1,&quot;camera_name&quot;:"
      "&quot;姫路カメラ1&quot;,&quot;latitude&quot;:&quot;34.819634&quot;,&quot;longitude&quot;:"
      "&quot;134.740319&quot;,&quot;note&quot;:&quot;A &amp; B &lt;5m&gt;&quot;},{&quot;id&quot;:2,"
      "&quot;camera_name&quot;:&quot;加古川&#12459;&#x30E1;&#x30E9;&quot;,&quot;latitude&quot;:null}]\""
      " data-dam-cameras=\"[{&quot;id&quot;:7,&quot;camera_name&quot;:&quot;dam&quot;}]\"></div>"
      "<script>var s = el.getAttribute(\"data-river-cameras\");</script></body></html>";
    fx_reset();
    fx_add("/hyogo/", 200, PAGE);
    rc = run_source("TM_ATTR", NULL);
    const cap *a0 = NULL;
    int n73 = cap_count("t-attr", &a0);
    ok(rc == 0 && n73 == 2 && g_cap_ids_has("1") && g_cap_ids_has("2") && !g_cap_ids_has("99") &&
       !g_cap_ids_has("7"),
       "73: the named attribute's JSON array is the records (not a look-alike name, not the sibling attribute)");
    /* The page is asked for as a page: Hyogo answers `Accept: application/json`
     * with HTTP 500 and no attribute (measured 2026-12-19). */
    ok(g_ncalls == 1 && !strstr(g_last_hdrs, "application/json"),
       "73: a json_attr row does not ask the page for JSON");
    ok(a0 && !strcmp(a0->title, "姫路カメラ1") && strstr(a0->props, "\"note\":\"A & B <5m>\"") &&
       a0->has_geo && fabs(a0->lon - 134.740319) < 1e-6 &&
       !strcmp(g_cap[1].title, "加古川カメラ"),
       "73: entities and numeric references are decoded before the JSON is read");
    /* 73b. Several elements carry it: every one is read, arrays concatenated. */
    fx_reset();
    fx_add("/hyogo/", 200,
      "<html><body><div data-river-cameras='[{\"id\":7,\"camera_name\":\"north\"}]'></div>"
      "<div DATA-RIVER-CAMERAS=\"[{&quot;id&quot;:8,&quot;camera_name&quot;:&quot;south&quot;},"
      "{&quot;id&quot;:9,&quot;camera_name&quot;:&quot;east&quot;}]\"></div></body></html>");
    rc = run_source("TM_ATTR", NULL);
    ok(rc == 0 && cap_count("t-attr", NULL) == 3 && g_cap_ids_has("7") && g_cap_ids_has("8") &&
       g_cap_ids_has("9"),
       "73b: two elements carrying the attribute (single-quoted, upper-case) are both read");
    /* 73c. RULE 1: a page without the attribute (redesigned, or a wall) is a
     *      failed fetch, never an empty camera list. */
    fx_reset();
    fx_add("/hyogo/", 200, "<!DOCTYPE html><html><head><title>兵庫県</title></head>"
                           "<body><p>サイトをリニューアルしました</p></body></html>");
    rc = run_source("TM_ATTR", NULL);
    ok(cap_count("t-attr", NULL) == 0 && cap_count("collector-fetch-failure", NULL) == 1,
       "73c: a page with no such attribute is a fetch failure");
    /* 73d. An attribute that holds something other than JSON is too. */
    fx_reset();
    fx_add("/hyogo/", 200, "<html><body><div data-river-cameras=\"loading…\"></div></body></html>");
    rc = run_source("TM_ATTR", NULL);
    ok(cap_count("t-attr", NULL) == 0 && cap_count("collector-fetch-failure", NULL) == 1,
       "73d: an attribute whose value is not JSON is a fetch failure");
  }

  /* 74. RECORDS INSIDE A JSON STRING (hp_source.string_path). */
  {
    /* 74. HKEX: the page's filings serialised into "result". The envelope
     *     beside it still declares the total, so the bound is disclosed. */
    const char *HK =
      "{\"result\":\"[{\\\"NEWS_ID\\\":\\\"12460388\\\",\\\"TITLE\\\":\\\"ANNOUNCEMENT\\\\nEGM\\\","
      "\\\"STOCK_CODE\\\":\\\"01831\\\"},{\\\"NEWS_ID\\\":\\\"12460386\\\",\\\"TITLE\\\":\\\"CCT\\\","
      "\\\"STOCK_CODE\\\":\\\"00005\\\"}]\",\"hasNextRow\":true,\"rowRange\":2,\"recordCnt\":5}";
    fx_reset();
    fx_add("/tss.do", 200, HK);
    rc = run_source("TM_STRJSON", NULL);
    const cap *h0 = NULL;
    ok(rc == 0 && cap_count("t-strjson", &h0) == 2 && g_cap_ids_has("12460388") &&
       g_cap_ids_has("12460386") && h0 && strstr(h0->props, "\"STOCK_CODE\":\"01831\""),
       "74: the JSON array inside the string field is the records");
    ok(cap_count("collector-truncation-notice", NULL) == 1,
       "74: the envelope's recordCnt still reads, so 2 of 5 is disclosed");
    /* 74b. THE CONTROL: without string_path the path holds a string. */
    rc = run_source("TM_STRJSON_OFF", NULL);
    const cap *h1 = NULL;
    ok(cap_count("t-strjsonoff", NULL) == 0 && cap_count(NOTICE, &h1) == 1 && h1 &&
       strstr(h1->props, "a string"),
       "74b: control — without string_path the records are unreachable (path is a string)");
    /* 74c. RULE 1: a string that is not JSON is a failed fetch. */
    fx_reset();
    fx_add("/tss.do", 200, "{\"result\":\"<html><title>Service Unavailable</title></html>\",\"recordCnt\":0}");
    rc = run_source("TM_STRJSON", NULL);
    ok(cap_count("t-strjson", NULL) == 0 && cap_count("collector-fetch-failure", NULL) == 1,
       "74c: a string_path that does not hold JSON is a fetch failure");
    /* 74d. jpaas (MOFCOM, SAMR): the column's list is HTML in data.html. */
    fx_reset();
    fx_add("pageId=a", 200,
      "{\"success\":true,\"message\":\"生成成功\",\"code\":\"200\",\"data\":{\"html\":"
      "\"<style>.x{}</style><ul><li><a href=\\\"/zcfb/blgg/art/2026/art_1.html\\\" "
      "title=\\\"商务部公告2026年第1号\\\">商务部公告2026年第1号</a><span>2026-12-18</span></li>"
      "<li><a href=\\\"/zcfb/blgg/art/2026/art_2.html\\\">商务部公告2026年第2号</a></li>"
      "<li><a href=\\\"/about.html\\\">关于我们</a></li></ul>\"}}");
    rc = run_source("TM_STRHTML", NULL);
    const cap *m0 = NULL;
    ok(rc == 0 && cap_count("t-strhtml", &m0) == 2 && m0 &&
       !strcmp(m0->link, "https://x.test/zcfb/blgg/art/2026/art_1.html") &&
       !strcmp(m0->title, "商务部公告2026年第1号"),
       "74d: the anchors of the HTML string are the records, resolved against the API URL");
    /* 74e. The same fragment holding a table reads through table_must. */
    fx_reset();
    fx_add("pageId=t", 200,
      "{\"success\":true,\"data\":{\"html\":\"<table><tr><th>名称</th><th>日期</th></tr>"
      "<tr><td><a href=\\\"/xfpzh/art/2026/a1.html\\\">召回A</a></td><td>2026-12-01</td></tr>"
      "<tr><td>召回B</td><td>2026-12-02</td></tr></table>\"}}");
    rc = run_source("TM_STRTABLE", NULL);
    const cap *t0 = NULL;
    ok(rc == 0 && cap_count("t-strtable", &t0) == 2 && t0 && !strcmp(t0->title, "召回A") &&
       strstr(t0->props, "\"日期\":\"2026-12-01\""),
       "74e: an HTML table inside the string reads through table_must");
    /* 74f. RULE 1 for the HTML form: a refusal envelope, and a body that is
     *      not JSON, are failed fetches; a success envelope with no payload is
     *      the upstream's own empty. */
    fx_reset();
    fx_add("pageId=a", 200, "{\"success\":false,\"message\":\"系统错误\",\"data\":null}");
    rc = run_source("TM_STRHTML", NULL);
    int f1 = cap_count("collector-fetch-failure", NULL);
    fx_reset();
    fx_add("pageId=a", 200, "<!DOCTYPE html><html><head><title>403 Forbidden</title></head></html>");
    rc = run_source("TM_STRHTML", NULL);
    int f2 = cap_count("collector-fetch-failure", NULL);
    fx_reset();
    fx_add("pageId=a", 200, "{\"success\":true,\"data\":null}");
    rc = run_source("TM_STRHTML", NULL);
    int f3 = cap_count("collector-fetch-failure", NULL) + cap_count("t-strhtml", NULL);
    fx_reset();
    fx_add("pageId=a", 200, "{\"success\":true,\"code\":\"200\",\"data\":{\"other\":1}}");
    rc = run_source("TM_STRHTML", NULL);
    int f4 = cap_count("collector-fetch-failure", NULL);
    ok(f1 == 1 && f2 == 1 && f3 == 0 && f4 == 1,
       "74f: refusal / non-JSON / no string at the path fail; an empty success envelope is empty");
  }

  /* 72L-74L. The live bodies (saved with curl on 2026-12-19) through the same
   * rows. Skipped, and said so, when $HPT_LIVE_DIR is unset. */
  live_case("72L", "TM_LIVE_IBARAKI", "ibaraki_itv.json", "kasen.pref.ibaraki.jp/pc/ajax/itv.json");
  live_case("72L", "TM_LIVE_TOYAMA_CAM", "toyama_camera_master.json", "/json/camera_master.json");
  live_case("72L", "TM_LIVE_TOYAMA_SNOW", "toyama_snow_master.json", "/json/snow_master.json");
  live_case("72L", "TM_LIVE_TOYAMA_FREEZE", "toyama_freeze_master.json", "/json/freeze_master.json");
  live_case("73L", "TM_LIVE_HYOGO_RIVER", "hyogo_root.html", "hyogo.kasenkanshi.info/");
  live_case("73L", "TM_LIVE_HYOGO_DAM", "hyogo_root.html", "hyogo.kasenkanshi.info/");
  live_case("74L", "TM_LIVE_HKEX", "hkex.json", "titleSearchServlet.do");
  live_case("74L", "TM_LIVE_MOFCOM", "mofcom_unit.json", "pageId=e17b35bcd44d43908368d7e92c7bef00");
  live_case("74L", "TM_LIVE_SAMR", "samr_unit.json", "pageId=WECv6bGROQomXvG1juqWU");
  /* 83L. The Hong Kong grids, saved with curl: the Family Court list of
   * 18 Dec 2026 (22 of 50 rows one grid column right of their header) and
   * the Kwun Tong Magistrates' grid of 23 Dec. */
  live_case("83L", "TM_LIVE_FMC18", "hk_fmc_18122026.html", "court=FMC");
  {
    size_t fl = 0;
    char *fb = live_body("hk_fmc_18122026.html", &fl);
    if (fb) {
      fx_reset();
      fx_add_bin("court=FMC", 200, fb, fl);
      g_ncap = 0; rc = run_source("TM_LIVE_FMC18", NULL);
      int under = 0, stray = 0;
      for (int i = 0; i < g_ncap; i++) {
        const char *s = strstr(g_cap[i].props, "\"Suit / Application No.\":\"");
        if (s && (strstr(s, "FCMC") || strstr(s, "FCJA") || strstr(s, "FCMP"))) under++;
        if (strstr(g_cap[i].props, "\"col")) stray++;
      }
      printf("        83L: %d of %d record(s) with a suit number under its column, %d with an unnamed column\n",
             under, g_ncap, stray);
      ok(under >= 40 && stray == 0,
         "83L: the shifted rows read under their headers (no text left in an unnamed column)");
      free(fb);
    }
  }
  live_case("83L", "TM_LIVE_KTMAG", "hk_ktmag_23122026.html", "court=KTMAG");


  /* 75. link_tmpl: a path value keeps its `/`, a query value is encoded. */
  fx_reset();
  fx_add("/lp.json", 200,
    "{\"items\":[{\"id\":\"1\",\"name\":\"A\",\"path\":\"finalpage/2025-12-01/1 2.PDF\"},"
    "{\"id\":\"2\",\"name\":\"B\",\"path\":\"/api/v1/dl?n=x&y=1\"}]}");
  g_ncap = 0; rc = run_source("T_LINKPATH", NULL);
  ok(rc == 0 && g_ncap == 2 &&
     !strcmp(g_cap[0].link, "https://static.x.test/finalpage/2025-12-01/1%202.PDF"),
     "75a: a path value keeps its slashes; only the space is encoded");
  ok(g_ncap >= 2 && !strcmp(g_cap[1].link, "https://static.x.test//api/v1/dl?n=x&y=1"),
     "75a: a value carrying its own path and query keeps them");
  fx_reset();
  fx_add("/lq.json", 200, "{\"items\":[{\"id\":\"1\",\"name\":\"A\",\"path\":\"a/b&c=d\"}]}");
  g_ncap = 0; rc = run_source("T_LINKQ", NULL);
  ok(rc == 0 && g_ncap == 1 && !strcmp(g_cap[0].link, "https://x.test/view?f=a%2Fb%26c%3Dd"),
     "75b: THE CONTROL: a query value is one parameter, fully encoded");

  /* 81. link_digits: {v} is the value's number, zero-padded; no number, no link. */
  fx_reset();
  fx_add("/ld.json", 200,
    "{\"items\":[{\"id\":\"26\",\"name\":\"A\"},{\"id\":\"camera_052\",\"name\":\"B\"},"
    "{\"id\":\"1234\",\"name\":\"C\"},{\"id\":\"none\",\"name\":\"D\"}]}");
  g_ncap = 0; rc = run_source("T_LINKDIG", NULL);
  ok(rc == 0 && g_ncap == 4 && !strcmp(g_cap[0].link, "https://x.test/camData/now_026.jpg"),
     "81a: a short number is zero-padded to link_digits");
  ok(g_ncap == 4 && !strcmp(g_cap[1].link, "https://x.test/camData/now_052.jpg"),
     "81b: the digits are taken out of a prefixed key, their own zeros kept");
  ok(g_ncap == 4 && !strcmp(g_cap[2].link, "https://x.test/camData/now_1234.jpg"),
     "81c: a number longer than link_digits is kept whole, never cut");
  ok(g_ncap == 4 && !g_cap[3].link[0],
     "81d: a value with no number builds no link (not a guessed name)");
  ok(g_ncap == 4 && strstr(g_cap[0].props, "\"image_url\":\"https://x.test/camData/now_026.jpg\"") &&
     !strstr(g_cap[3].props, "image_url"),
     "81e: link_prop carries the built link, and nothing when none was built");

  /* 82. table_follow: one list printed over many tables (the Hong Kong
   * Small Claims Tribunal's shape: a heading, the header, one table per
   * hearing, the next courtroom's heading and header, a trailing note). */
  {
    const char *tf =
      "<html><body>"
      "<table><tr><td>Small Claims Tribunal</td></tr></table>"
      "<table><tr><td>Court No. 13</td></tr></table>"
      "<table><tr><td>Time</td><td>Claim No.</td><td>Claimant</td></tr></table>"
      "<table><tr><td>09:15</td><td>SCTC 1</td><td>Alpha</td></tr></table>"
      "<table><tr><td>14:30</td><td>SCTC 2</td><td>Beta</td></tr></table>"
      "<table><tr><td>Court No. 22</td></tr></table>"
      "<table><tr><td>Time</td><td>Claim No.</td><td>Claimant</td></tr></table>"
      "<table><tr><td>09:30</td><td>SCTC 3</td><td>Gamma</td></tr>"
      "<tr><td>Court of Appeal</td><td></td><td></td></tr>"
      "<tr><td>10:00</td><td>SCTC 4</td><td>Delta</td></tr></table>"
      "<table><tr><td>Listing Officer</td></tr></table>"
      "</body></html>";
    fx_reset();
    fx_add("/tf.html", 200, tf);
    g_ncap = 0; rc = run_source("T_TFOLLOW", NULL);
    ok(rc == 0 && g_ncap == 4 && !strcmp(g_cap[0].title, "Alpha") &&
       !strcmp(g_cap[3].title, "Delta"),
       "82a: every hearing of every later table is a record (4), the header repeat is not");
    ok(g_ncap == 4 && strstr(g_cap[0].props, "\"section\":\"Small Claims Tribunal / Court No. 13\"") &&
       strstr(g_cap[1].props, "Court No. 13"),
       "82b: the headings above the first header reach the first courtroom's hearings");
    ok(g_ncap == 4 && strstr(g_cap[2].props, "\"section\":\"Court No. 22\"") &&
       !strstr(g_cap[2].props, "Court No. 13"),
       "82c: a new heading after a hearing starts a new section");
    ok(g_ncap == 4 && strstr(g_cap[3].props, "\"section\":\"Court of Appeal\""),
       "82d: a row lacking require_keys inside a table is a banner, not a record");
    ok(g_ncap == 4 && !strstr(g_cap[3].props, "Listing Officer"),
       "82e: text after the last hearing heads nothing and is not a section");
    fx_reset();
    fx_add("/tf.html", 200, tf);
    g_ncap = 0; rc = run_source("T_TFOLLOW_OFF", NULL);
    ok(rc == 0 && g_ncap == 0,
       "82f: THE CONTROL: without table_follow the header table alone reads no hearing");
    fx_reset();
    fx_add("/tf.html", 200,
      "<table><tr><td>Time</td><td>Claim No.</td><td>Claimant</td></tr></table>"
      "<table><tr><td>09:30</td><td rowspan=\"2\">SCTC 5</td><td rowspan=\"2\">Eta</td></tr>"
      "<tr><td></td></tr>"
      "<tr><td>11:00</td><td>SCTC 6</td><td>Eta</td></tr></table>");
    g_ncap = 0; rc = run_source("T_TFOLLOW", NULL);
    ok(rc == 0 && g_ncap == 2 && strstr(g_cap[1].props, "SCTC 6"),
       "82g: a rowspan continuation is not a second record; a new row with one equal cell is");
  }

  /* 83. A report-layout grid (the Hong Kong Magistrates' shape): a notice
   * and a courtroom banner above a header found by its text, a header cell
   * spanning two grid columns, the time printed once per block, one row
   * printed a column to the right, a second courtroom with its header again. */
  fx_reset();
  fx_add("/grid.html", 200,
    "<table>"
    "<tr><td colspan=\"6\">Notice text</td></tr>"
    "<tr><td colspan=\"2\">Court :</td><td colspan=\"4\">No.1</td></tr>"
    "<tr><td></td><td>Time</td><td colspan=\"2\">Case No</td><td>Defendant</td><td>Hearing</td></tr>"
    "<tr><td></td><td>09:30</td><td colspan=\"2\">ESCC 1</td>"
    "<td><table><tr><td>Alpha One</td></tr></table></td><td>Mention</td></tr>"
    "<tr><td></td><td></td><td colspan=\"2\">ESCC 2</td><td>B</td><td>Plea</td></tr>"
    "<tr><td></td><td></td><td></td><td>ESCC 3</td><td>C</td><td>Mention</td></tr>"
    "<tr><td colspan=\"2\">Court :</td><td colspan=\"4\">No.2</td></tr>"
    "<tr><td></td><td>Time</td><td colspan=\"2\">Case No</td><td>Defendant</td><td>Hearing</td></tr>"
    "<tr><td></td><td></td><td colspan=\"2\">ESCC 4</td><td>D</td><td>Plea</td></tr>"
    "</table>");
  g_ncap = 0; rc = run_source("T_TGRID", NULL);
  ok(rc == 0 && g_ncap == 4 && !strcmp(g_cap[0].title, "ESCC 1") && !strcmp(g_cap[3].title, "ESCC 4"),
     "83a: the header is found by its text; the four cases are the records, the banners and header repeat are not");
  ok(g_ncap == 4 && strstr(g_cap[0].props, "\"section\":\"Notice text / Court : / No.1\""),
     "83b: the rows above the header head the first block");
  ok(g_ncap == 4 && strstr(g_cap[1].props, "\"Time\":\"09:30\"") &&
     strstr(g_cap[2].props, "\"Time\":\"09:30\""),
     "83c: table_fill_down: a blank time is the time printed above it");
  ok(g_ncap == 4 && !strcmp(g_cap[2].title, "ESCC 3"),
     "83d: table_span_left: a case printed one column right is still the case number");
  ok(g_ncap == 4 && !strstr(g_cap[3].props, "\"Time\"") &&
     strstr(g_cap[3].props, "\"section\":\"Court : / No.2\""),
     "83e: a new banner block resets the filled time (no time is carried across courtrooms)");
  ok(g_ncap == 4 && strstr(g_cap[0].props, "Alpha One") && !strstr(g_cap[1].props, "Alpha One"),
     "83f: a table nested in a cell is that cell's text, never rows or a banner of its own");

  printf(g_fail ? "\n%d FAILURES\n" : "\nall passed\n", g_fail);
  return g_fail ? 1 : 0;
}
