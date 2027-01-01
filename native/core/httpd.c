#include "httpd.h"
#include "loopdl.h"
#include "authcookie.h"
#include "../lib/jocore.h"
#include "auth.h"
#include "clientip.h"
#include "intelapi.h"
#include "respcache.h"
#include "reqcancel.h"
#include "modelsapi.h"
#include "statusapi.h"
#include "sourceapi.h"
#include "source_settings.h"
#include "miscapi.h"
#include "intel_attr.h"   /* an entity run's rows are the caller's workspace's */
#include "countrygeo.h"
#include "entityapi.h"
#include "tenantapi.h"
#include "alertsapi.h"
#include "alert_eval.h"
#include "casesapi.h"
#include "metricsapi.h"
#include "annotationsapi.h"
#include "timelineapi.h"
#include "exportapi.h"
#include "reportapi.h"
#include "savedsearchapi.h"
#include "breach_monitor.h"
#include "evidence.h"
#include "translate.h"
#include "simhash.h"
#include "aoiapi.h"
#include "isochrone.h"
#include "vocabapi.h"
#include "nearapi.h"
#include "cors.h"
#include "semsearchapi.h"
#include "storyapi.h"
#include "alert_sem.h"
#include "qembed.h"        /* qembed_enabled: does /api/search/suggest retrieve? */
#include "sourceindexapi.h"
#include "camera_stills.h"
#include "visualsearchapi.h"   /* GET /api/cameras/visual-search */
#include "camera_dupes.h"      /* GET /api/admin/cameras/duplicates */
#include "cadence.h"           /* GET/PUT /api/sources/cadence */
#include "source_interval.h"   /* GET/PUT/DELETE /api/sources/:id/interval */
#include "thresholds.h"        /* /api/admin/thresholds */
#include "collector_ttl.h"     /* /api/admin/collector-ttls */
#include "station_merges.h"    /* /api/admin/station-merges */
#include "report_template.h"   /* /api/reports/template */
#include "cameraproxy.h"
#include "favicon.h"         /* GET /api/search/icon: a host's icon, via the server */
#include "uploadapi.h"
#include "ffmpeg.h"
#include "docmeta.h"
#include "media.h"
#include "audit.h"
#include "keysapi.h"
#include "operatorgate.h"
#include "ratelimit.h"
#include "dbexplorerapi.h"
#include "maintenanceapi.h"
#include "geoproxyapi.h"
#include "worldmobapi.h"
#include "windapi.h"
#include "sweepapi.h"
#include "searchapi.h"
#include "progress.h"
#include "dataapi.h"
#include "transitapi.h"
#include "worldapi.h"
#include "camera_store.h"
#include "breach_store.h"
#include "breach_jobs.h"
#include "pagination_probe.h"
#include "breach_meta.h"
#include "../lib/jocore.h"   /* jo_iso_now */
#include "breach_adapter.h"
#include "httpsrv.h"
#include "../third_party/sqlite3.h"
#include "../third_party/cJSON.h"
#include "scheduler.h"
#include "routes.h"          /* the route table: gates are enforced from it */
#include "entity_review.h"   /* /api/entities/merge-review */
#include "httpclient.h"      /* http_credential_refusal: a run gated by SEC_CONTACT */
#include "../lib/hpengine.h" /* hp_source_get: a row's key_env, for the /run gate */
#include <limits.h>
#include <errno.h>    /* ?offset= parse on /api/data/:id */
#include <pthread.h>
#include <stdlib.h>
#include <stdio.h>
#include <signal.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include "lib/joenv.h"
#include "../lib/vecindex.h"   /* vecindex_utf8_sanitize: replies are valid UTF-8 */

static db_handle *g_db;


/* Escape `s` for embedding inside a JSON string literal, truncating only on a
 * COMPLETE escape sequence so the result is always valid JSON.
 *
 * Several error/ack bodies below are hand-built with snprintf and interpolate a
 * value that came out of the URL — seg() runs hs_url_decode(), so `%22` arrives
 * as a literal `"` and closed the string. `POST /api/intel/sources/x%22,%22oops
 * %22:%22yes/run` came back as
 *   {"error":"no_collector_registered","source_id":"x","oops":"yes"}
 * i.e. the caller chose the response's shape. Harmless to this server, but it
 * is fabricated content in an API reply, and a client that trusts the envelope
 * has no way to tell. The rest of the tree builds JSON with cJSON; these few
 * sites are on the error path where an allocation is the thing you least want,
 * so they get an escaper instead — the same call reg_ua_prozorro.c makes. */

/* Bodies at or above this go out with hs_send() instead of hs_reply().
 *
 * WHY THERE ARE TWO PATHS. hs_reply() formats the body through printf, which
 * for a 20 MB body is two full passes over it (measure, then write) on the event
 * loop no matter which thread built the string. That is why moving the BUILD to
 * a worker was not enough on its own: measured 2026-09-12, when delivery was
 * formatted a byte at a time, three concurrent /api/status calls still pinned
 * /api/health at 21.3 s, all of it in delivery. The server layer's formatter is
 * a bulk copy, but a straight memcpy of an existing buffer is still the cheaper
 * answer, so the large case keeps its own path.
 *
 * hs_send() is a memcpy into the same buffer with one resize, so the loop
 * spends microseconds instead of seconds. The headers are identical — including
 * Content-Length, which hs_reply back-patches and this writes up front. */
#define REPLY_FAST_MIN 8192

/* The reason phrase comes from the server layer (httpsrv.c). RFC 9110 §15 says
 * clients must not act on the phrase; the code is what matters. */
static const char *reply_reason(int code) { return hs_status_str(code); }

/* This request's CORS verdict lives in the connection's scratch byte
 * c->data[JO_CONN_CORS] (cors.h), set when its headers were parsed. A reply
 * that a worker hands back later through HS_EV_WAKEUP is still for the
 * connection that asked, so it still knows which origin to name. Every reply
 * path below appends cors_h(c): "" when JO_CORS_ORIGINS is unset. These
 * replies used to carry a hard-coded `Access-Control-Allow-Origin: *`. */
#define JO_CONN_CORS 1
static const char *cors_h(hs_conn *c) {
  return cors_headers((unsigned char) c->data[JO_CONN_CORS]);
}
static void cors_mark(hs_conn *c, hs_req *hm) {
  hs_str *o = hs_get_header(hm, "Origin");
  c->data[JO_CONN_CORS] = (char) cors_verdict(o ? o->buf : NULL, o ? o->len : 0);
}

/* ── every JSON reply is valid UTF-8 ──────────────────────────────────────
 * Invalid UTF-8 that reached the store (a case name, a search echoed back, a
 * breach row) went out byte for byte, and strict JSON parsers reject the
 * whole reply (audit 2026-12-12: POST /api/cases, /api/intel/search,
 * /api/breach/search). Every reply path below checks the body and, only when
 * it is invalid, sends a copy with each bad byte replaced by U+FFFD
 * (vecindex_utf8_sanitize: replaced, never dropped). The check is one pass
 * over bytes the loop is about to copy anyway. */
static int utf8_ok(const unsigned char *p, size_t n) {
  size_t i = 0;
  while (i < n) {
    unsigned char b = p[i];
    if (b < 0x80) { i++; continue; }
    size_t k; unsigned cp;
    if      (b >= 0xC2 && b <= 0xDF) { k = 2; cp = b & 0x1F; }
    else if (b >= 0xE0 && b <= 0xEF) { k = 3; cp = b & 0x0F; }
    else if (b >= 0xF0 && b <= 0xF4) { k = 4; cp = b & 0x07; }
    else return 0;
    if (i + k > n) return 0;
    for (size_t j = 1; j < k; j++) {
      if ((p[i + j] & 0xC0) != 0x80) return 0;
      cp = (cp << 6) | (p[i + j] & 0x3F);
    }
    if ((k == 3 && cp < 0x800) || (k == 4 && (cp < 0x10000 || cp > 0x10FFFF)) ||
        (cp >= 0xD800 && cp <= 0xDFFF)) return 0;
    i += k;
  }
  return 1;
}
/* `body` when it is valid, else a repaired copy left in *owned (free it). */
static const char *utf8_reply(const char *body, size_t *len, char **owned) {
  *owned = NULL;
  if (!body || utf8_ok((const unsigned char *) body, *len)) return body;
  *owned = vecindex_utf8_sanitize(body, NULL);
  if (!*owned) return body;
  *len = strlen(*owned);
  return *owned;
}

static void reply_json_bytes(hs_conn *c, int code,
                             const char *body, size_t len) {
  char *fixed = NULL;
  body = utf8_reply(body, &len, &fixed);
  hs_printf(c,
    "HTTP/1.1 %d %s\r\nContent-Type: application/json\r\n"
    "X-Content-Type-Options: nosniff\r\n%sContent-Length: %lu\r\n\r\n",
    code, reply_reason(code), cors_h(c), (unsigned long) len);
  hs_send(c, body, len);
  c->is_resp = 0;                     /* framing is ours, as on the SSE path */
  free(fixed);
}

static void reply_json(hs_conn *c, int code, const char *body) {
  size_t len = body ? strlen(body) : 0;
  if (len >= REPLY_FAST_MIN) { reply_json_bytes(c, code, body, len); return; }
  char *fixed = NULL;
  body = utf8_reply(body, &len, &fixed);
  char hb[CORS_HDR_MAX + 96];
  snprintf(hb, sizeof hb, "Content-Type: application/json\r\n%s", cors_h(c));
  hs_reply(c, code, hb, "%s", body ? body : "");
  free(fixed);
}

/* A failed tenant_resolve(): -403 is an X-Tenant-Id the caller is not a member
 * of (their client is pointed at a workspace it cannot act in), anything else
 * is a server fault. */
static void reply_tenant_err(hs_conn *c, int tr) {
  if (tr == TENANT_NOT_MEMBER)
    reply_json(c, 403, "{\"error\":\"not_a_member\",\"detail\":\"X-Tenant-Id "
               "names a workspace you are not a member of\"}");
  else
    reply_json(c, 500, "{\"error\":\"Tenant resolution failed\"}");
}

/* Copy the request's query string into a fixed buffer, or answer 414.
 *
 * The shape this replaces was `if (len && len < sizeof qsb) memcpy(...)`,
 * repeated at seven routes. One byte over the buffer left qsb EMPTY, so every
 * filter, cursor and limit silently vanished and the handler returned its
 * widest default result set — the caller asked to NARROW and got everything.
 * That is failing open, and it is the same defect /api/export was fixed for
 * (it 414s rather than truncate). There is no way to honour half a filter set.
 *
 * Returns 1 when the request has already been answered and the caller must
 * stop; the caller is responsible for freeing anything it allocated first. */
static int qs_copy_or_414(hs_conn *c, hs_req *hm,
                          char *dst, size_t cap) {
  if (hm->query.len >= cap) {
    reply_json(c, 414, "{\"error\":\"query_string_too_long\",\"detail\":"
                       "\"filters are never silently dropped\"}");
    return 1;
  }
  if (hm->query.len) memcpy(dst, hm->query.buf, hm->query.len);
  dst[hm->query.len] = 0;
  return 0;
}

/* {"error":<err>,"source_id":<id>} with `id` properly escaped and no length
 * ceiling. Path segments reach us URL-DECODED, so an id can contain a quote,
 * a backslash or a newline; formatting one into a fixed char[256] with %s both
 * truncated the body and let the caller inject JSON keys of its own. */
static void reply_json_err_id(hs_conn *c, int code,
                              const char *err, const char *id) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "error", err);
  cJSON_AddStringToObject(o, "source_id", id ? id : "");
  char *j = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  reply_json(c, code, j ? j : "{\"error\":\"internal\"}");
  free(j);
}

/* No export worker could be started (thread or memory exhausted). This used
 * to fall back to running the export INLINE: the walk held the event loop for
 * its whole length — the server answered nothing else — and every chunk piled
 * up in c->send, which only drains on that same loop, so the whole body sat in
 * memory (up to the plan's row cap) before a byte left. A refusal the client
 * can retry is the honest answer; the condition is transient by nature. */
static void reply_export_unstartable(hs_conn *c, const char *what) {
  char hb[CORS_HDR_MAX + 96];
  snprintf(hb, sizeof hb,
    "Content-Type: application/json\r\nRetry-After: 5\r\n%s", cors_h(c));
  hs_reply(c, 503, hb,
    "{\"error\":\"export_worker_unavailable\",\"detail\":\"the server could "
    "not start a worker for this %s; it was refused rather than run on the "
    "event loop, which would stall every other request and hold the whole "
    "file in memory\",\"retry_after_sec\":5}\n", what);
}

/* String field of a cJSON object, or NULL. */
static const char *jget_str(const cJSON *o, const char *k) {
  const cJSON *v = o ? cJSON_GetObjectItem(o, k) : NULL;
  return (v && cJSON_IsString(v)) ? v->valuestring : NULL;
}

/* ── the source pages' routes (core/sourceapi.c) ─────────────────────────
 *
 * /api/sources/search, /api/sources/:id/detail, /api/sources/:id/summary,
 * /api/collectors and /api/collectors/:key are DB reads over the whole
 * registry (or an LLM call, for the summary), so like the fleet routes they
 * build on a worker thread, reply through HS_EV_WAKEUP, and cache the body
 * for a few seconds under a key that is a hash of the request — RC_KEY_MAX is
 * 64 bytes and a source id alone can be 57. */
static void reply_busy(hs_conn *c);
static int  fleet_ttl(void);
static void fleet_reply_cached(hs_conn *c, const char *body, long age_ms);
static void wakeup_reply_big(hs_mgr *mgr, unsigned long cid, int status, char *owned);
static int  worker_admit(void);
static void worker_release(void);
static int  worker_spawn(pthread_t *th, void *(*fn)(void *), void *arg);
typedef enum { SA_DETAIL, SA_SEARCH, SA_COLLECTORS, SA_COLLECTOR, SA_SUMMARY, SA_CATVALUES } sa_kind;
typedef struct {
  hs_mgr *mgr; unsigned long cid;
  sa_kind kind;
  char id[256];                       /* source id, or collector key          */
  char q[256], collector[128], group[64], category[64], engine[32], skind[32],
       status[16], health[16], grade[8], sort[16], credkey[96];
  int has_items, include_also, desc, limit, offset, refresh, fresh;
  /* WHO reads (sourceapi.h): a platform operator sees every disclosure row,
   * a member its workspace's view of the detail page. Both are in the cache
   * key, so one reader's page is never served to another. */
  char tenant[64];
  int op;
  char key[64];                       /* respcache key                        */
} sa_arg;

/* Bumped by sa_drop_detail: a write to one source drops every reader's cached
 * detail page at once (the key carries the reader, so one key per id is no
 * longer enough to name them). */
static unsigned g_sa_detail_gen;

static unsigned long long sa_fnv(unsigned long long h, const char *s) {
  for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++)
    h = (h ^ *p) * 1099511628211ULL;
  return (h ^ 0x1f) * 1099511628211ULL;
}
static void sa_make_key(sa_arg *a);
static void sa_parse(hs_req *hm, sa_arg *a) {
  char v[16];
  hs_get_var(&hm->query, "q", a->q, sizeof a->q);
  hs_get_var(&hm->query, "collector", a->collector, sizeof a->collector);
  hs_get_var(&hm->query, "group", a->group, sizeof a->group);
  hs_get_var(&hm->query, "category", a->category, sizeof a->category);
  hs_get_var(&hm->query, "engine", a->engine, sizeof a->engine);
  hs_get_var(&hm->query, "kind", a->skind, sizeof a->skind);
  hs_get_var(&hm->query, "status", a->status, sizeof a->status);
  hs_get_var(&hm->query, "health", a->health, sizeof a->health);
  hs_get_var(&hm->query, "grade", a->grade, sizeof a->grade);
  hs_get_var(&hm->query, "key", a->credkey, sizeof a->credkey);
  hs_get_var(&hm->query, "sort", a->sort, sizeof a->sort);
  if (hs_get_var(&hm->query, "has_items", v, sizeof v) > 0) a->has_items = v[0] == '1';
  if (hs_get_var(&hm->query, "include_also", v, sizeof v) > 0)
    a->include_also = v[0] == '1' ? 1 : !strcmp(v, "only") ? 2 : 0;
  if (hs_get_var(&hm->query, "desc", v, sizeof v) > 0) a->desc = v[0] == '1';
  if (hs_get_var(&hm->query, "limit", v, sizeof v) > 0) a->limit = atoi(v);
  if (hs_get_var(&hm->query, "offset", v, sizeof v) > 0) a->offset = atoi(v);
  if (hs_get_var(&hm->query, "refresh", v, sizeof v) > 0) a->refresh = v[0] == '1';
  /* `fresh=1`: the client just changed something (Run now, a settings save)
   * and must not be handed the cached page from before it — the detail page
   * read its old run total and old interval for up to 10 s after a write
   * (audit 2026-11-07). The fresh build still refreshes the cache. */
  if (hs_get_var(&hm->query, "fresh", v, sizeof v) > 0) a->fresh = v[0] == '1';
  if (a->limit < 0) a->limit = 0;
  if (a->offset < 0) a->offset = 0;
  sa_make_key(a);
}
static void sa_make_key(sa_arg *a) {
  unsigned long long h = 1469598103934665603ULL;
  h = sa_fnv(h, a->id); h = sa_fnv(h, a->q); h = sa_fnv(h, a->collector); h = sa_fnv(h, a->group);
  h = sa_fnv(h, a->category); h = sa_fnv(h, a->engine); h = sa_fnv(h, a->skind);
  h = sa_fnv(h, a->status); h = sa_fnv(h, a->health); h = sa_fnv(h, a->grade); h = sa_fnv(h, a->sort);
  h = sa_fnv(h, a->credkey);
  h = sa_fnv(h, a->tenant); h = sa_fnv(h, a->op ? "op" : "member");
  if (a->kind == SA_DETAIL) {
    char g[16];
    snprintf(g, sizeof g, "%u", __atomic_load_n(&g_sa_detail_gen, __ATOMIC_RELAXED));
    h = sa_fnv(h, g);
  }
  snprintf(a->key, sizeof a->key, "sa:%d:%016llx:%d%d%d:%d:%d", (int)a->kind, h,
           a->has_items, a->include_also, a->desc, a->limit, a->offset);
}
static char *sa_build(db_handle *db, const sa_arg *a, int *st) {
  sourceapi_query q = {
    .q = a->q, .collector = a->collector, .group = a->group, .category = a->category,
    .engine = a->engine, .kind = a->skind, .status = a->status, .health = a->health,
    .grade = a->grade, .credkey = a->credkey,
    .has_items = a->has_items, .include_also = a->include_also, .sort = a->sort, .desc = a->desc,
    .limit = a->limit, .offset = a->offset, .op = a->op };
  char *b = NULL;
  *st = 200;
  switch (a->kind) {
    case SA_DETAIL:     b = sourceapi_detail_scoped(db, a->id, a->tenant, a->op); break;
    case SA_SEARCH:     b = sourceapi_search(db, &q); break;
    case SA_COLLECTORS: b = sourceapi_collectors_q(db, a->q); break;
    case SA_COLLECTOR:  b = sourceapi_collector(db, a->id, &q); break;
    case SA_SUMMARY:    b = sourceapi_summary(db, a->id, a->refresh); break;
    case SA_CATVALUES:  b = sourceapi_category_values(db, a->q, a->limit, a->offset); break;
  }
  if (!b) { *st = 404; return strdup("{\"error\":\"not_found\"}"); }
  return b;
}
/* The summary is cached by its own table in sourceapi.c (per data
 * fingerprint and model), and a refresh must not be served from here. */
static int sa_cacheable(const sa_arg *a) { return a->kind != SA_SUMMARY; }
static void *sa_thread(void *vp) {
  sa_arg *a = vp;
  reqcancel_bind(a->cid);        /* a read: stop when the page is gone */
  db_handle own;
  db_handle *db = db_worker_open(&own, g_db);
  int st = 200;
  char *body = sa_build(db, a, &st);
  db_worker_close(&own);
  if (st == 200 && sa_cacheable(a)) respcache_put(a->key, body);
  wakeup_reply_big(a->mgr, a->cid, st, body);      /* consumes body */
  free(a);
  worker_release();
  return NULL;
}
static void sa_serve(hs_conn *c, hs_req *hm, sa_kind kind,
                     const char *id, int op, const char *tenant) {
  sa_arg *a = calloc(1, sizeof *a);
  if (!a) { reply_json(c, 500, "{\"error\":\"out_of_memory\"}"); return; }
  a->mgr = c->mgr; a->cid = c->id; a->kind = kind;
  if (id) snprintf(a->id, sizeof a->id, "%s", id);
  a->op = op;                                   /* before sa_parse: in the key */
  snprintf(a->tenant, sizeof a->tenant, "%s", tenant ? tenant : "");
  sa_parse(hm, a);
  /* ?refresh=1 forces an LLM regeneration on every call: operators only
   * (API-08). A non-operator's flag is ignored and gets the cached summary. */
  if (!op) a->refresh = 0;
  if (sa_cacheable(a) && !a->fresh) {
    long age = 0;
    char *hit = respcache_get(a->key, fleet_ttl(), &age);
    if (hit) { fleet_reply_cached(c, hit, age); free(hit); free(a); return; }
  }
  if (!worker_admit()) { free(a); reply_busy(c); return; }
  pthread_t th;
  if (worker_spawn(&th, sa_thread, a) == 0) { pthread_detach(th); return; }
  worker_release();
  /* thread spawn failed (rare): answer inline on the loop's own handle */
  int st = 200;
  char *body = sa_build(g_db, a, &st);
  free(a);
  reply_json(c, st, body ? body : "{\"error\":\"out_of_memory\"}");
  free(body);
}

/* Drop the cached detail page of one source after a write that changes it
 * (settings, interval, schedule, a manual run), so the NEXT reader — not only
 * the writer, who can pass fresh=1 — sees the change. */
static void sa_drop_detail(const char *id) {
  sa_arg a; memset(&a, 0, sizeof a);
  a.kind = SA_DETAIL;
  snprintf(a.id, sizeof a.id, "%s", id ? id : "");
  sa_make_key(&a);
  respcache_drop(a.key);
  /* every other reader's page of every source: retired by the generation
   * (their keys are unreachable and age out of the cache) */
  __atomic_add_fetch(&g_sa_detail_gen, 1, __ATOMIC_RELAXED);
}

/* GET /api/sources/stats — aggregate counts from the sources table. */
static void route_sources_stats(hs_conn *c) {
  int total = 0, online = 0, offline = 0, got = 0;
  sqlite3_stmt *st;
  if (sqlite3_prepare_v2(g_db->h,
        "SELECT COUNT(*),"
        "SUM(status='online'),SUM(status='offline') FROM sources;",
        -1, &st, NULL) == SQLITE_OK && sqlite3_step(st) == SQLITE_ROW) {
    total = sqlite3_column_int(st, 0);
    online = sqlite3_column_int(st, 1);
    offline = sqlite3_column_int(st, 2);
    got = 1;
  }
  sqlite3_finalize(st);
  /* SELECT COUNT(*) always yields a row when it runs at all, so the branch
   * above is purely the error path — SQLITE_BUSY behind the 5 s timeout, an
   * IO error, a corrupt page. It used to fall through to the same 200 body
   * with the zeroed locals, i.e. a fleet of 1,214 sources reported as
   * {"total":0,"online":0,"offline":0}. Zeros we did not measure are not an
   * answer. */
  if (!got) {
    reply_json(c, 500, "{\"error\":\"sources_stats_query_failed\"}");
    return;
  }
  char body[256];
  snprintf(body, sizeof body,
           "{\"total\":%d,\"online\":%d,\"offline\":%d}", total, online, offline);
  reply_json(c, 200, body);
}

/* /api/search/stream/:id — pre-auth SSE (UUID = capability). Port of
 * routes/search.js searchStreamHandler: JS 'update'/'done' events become a
 * polled snapshot on HS_EV_POLL (throttled 500ms), terminal close on done. */
#define SSTREAM_MAX 64
/* Wide enough for the whole :id segment the router extracts, so registering a
 * stream can never key it under a cut-short id: the poller looks the id back
 * up on every tick, and a truncated one misses for ever — the client keeps a
 * 200 + event-stream handshake that then goes silent. Request ids are uuid4
 * (36 chars) today, which is why this never fired, but the router's buffer is
 * what actually bounds the value and the two must not drift apart. */
#define SSTREAM_ID_MAX 64
static struct { hs_conn *c; char id[SSTREAM_ID_MAX]; uint64_t next; }
  g_sstream[SSTREAM_MAX];

/* WHO MAY OPEN A RUN'S STREAM. The route is pre-auth because EventSource
 * cannot send headers, and the unguessable request_id used to be the whole
 * capability. But the request_id is what share links carry, so anyone handed
 * a link — in any workspace — could watch the run. A run now belongs to the
 * tenant that started it, and the stream opens for:
 *   - ?key=<stream_key>: the per-run secret analyze returns to the starter
 *     and /results returns only to the owner tenant (the web client), or
 *   - an Authorization header (+ X-Tenant-Id) resolving to the owner tenant
 *     (the iOS client, whose URLSession stream sends both).
 * Anything else gets the same `not_found` an unknown id gets.
 * `tenant`/`key` are empty strings when absent. */
static void search_stream_open(hs_conn *c, const char *id,
                               const char *tenant, const char *key) {
  hs_printf(c, "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
    "X-Content-Type-Options: nosniff\r\n"
    "Cache-Control: no-cache, no-transform\r\nConnection: keep-alive\r\n"
    "X-Accel-Buffering: no\r\n%s\r\n", cors_h(c));
  c->is_resp = 0;
  /* Look-up + ownership + serialise as one locked step. progress_get() hands
   * back a pointer that progress_create() may free (it evicts the oldest
   * FINISHED request past 200) — and a reconnect to a completed run is
   * exactly the eviction candidate. Ownership never changes after creation,
   * so the polls below need not re-check it. */
  int done = 0;
  char *snap = progress_snapshot_for(id, tenant, key, &done, NULL, 0);
  if (!snap) { hs_printf(c, "event: error\r\ndata: {\"error\":\"not_found\"}\n\n");
               c->is_draining = 1; return; }
  hs_printf(c, "event: progress\r\ndata: %s\n\n", snap); free(snap);
  if (done) {
    hs_printf(c, "event: close\r\ndata: {}\n\n"); c->is_draining = 1; return;
  }
  /* No free slot must NOT leave the connection registered nowhere: it had
   * already been handed 200 + the event-stream headers, so it would hang open
   * for ever waiting for events that can never be polled to it, pinning the fd
   * until the client gave up. Say the stream is unavailable and close. */
  for (int i = 0; i < SSTREAM_MAX; i++) if (!g_sstream[i].c) {
    g_sstream[i].c = c;
    snprintf(g_sstream[i].id, sizeof g_sstream[i].id, "%s", id);
    g_sstream[i].next = hs_millis() + 500;
    return;
  }
  hs_printf(c, "event: error\r\ndata: {\"error\":\"stream_capacity\"}\n\n");
  c->is_draining = 1;
}
static void search_stream_poll(hs_conn *c) {
  for (int i = 0; i < SSTREAM_MAX; i++) {
    if (g_sstream[i].c != c) continue;
    if (hs_millis() < g_sstream[i].next) return;
    g_sstream[i].next = hs_millis() + 500;
    int done = 0;
    char *snap = progress_snapshot_by_id(g_sstream[i].id, &done);
    if (!snap) { g_sstream[i].c = NULL; c->is_draining = 1; return; }
    hs_printf(c, "event: progress\r\ndata: %s\n\n", snap); free(snap);
    if (done) {
      hs_printf(c, "event: close\r\ndata: {}\n\n");
      g_sstream[i].c = NULL; c->is_draining = 1;
    }
    return;
  }
}
static void search_stream_close(hs_conn *c) {
  for (int i = 0; i < SSTREAM_MAX; i++) if (g_sstream[i].c == c) g_sstream[i].c = NULL;
}

static int starts(hs_str s, const char *p) {
  size_t n = strlen(p);
  return s.len >= n && memcmp(s.buf, p, n) == 0;
}
static int eq(hs_str s, const char *p) {
  return hs_strcmp(s, hs_cstr(p)) == 0;
}
static int ends_with(const char *s, const char *suf) {
  if (!s || !suf) return 0;
  size_t n = strlen(s), m = strlen(suf);
  return m <= n && strcmp(s + n - m, suf) == 0;
}

/* Extract one URL-decoded path segment that sits between `pre` and `suf`
 * (suf "" = "to end of path"). e.g. pre="/api/sources/" suf="/logs" on
 * "/api/sources/jma-earthquake/logs" → out="jma-earthquake", returns 1.
 * Fails (0) if `pre` doesn't match, the segment is empty, contains '/'
 * (when suf==""), or the tail isn't exactly `suf`. */
static int seg(hs_str u, const char *pre, const char *suf,
                char *out, size_t cap) {
  size_t pl = strlen(pre), sl = strlen(suf);
  if (u.len < pl || memcmp(u.buf, pre, pl) != 0) return 0;
  size_t rem = u.len - pl;
  if (rem < sl) return 0;
  size_t mid = rem - sl;                       /* segment byte length */
  if (mid == 0) return 0;
  if (sl && memcmp(u.buf + pl + mid, suf, sl) != 0) return 0;
  char enc[1024];
  if (mid >= sizeof enc) return 0;
  memcpy(enc, u.buf + pl, mid);
  enc[mid] = 0;
  if (!suf[0] && memchr(enc, '/', mid)) return 0;   /* must be one segment */
  return hs_url_decode(enc, mid, out, cap, 0) > 0;
}

/* POST /api/intel/sources/:id/run single-flight guard (== Node `inFlight`
 * Set), now also against the scheduler pool via scheduler_claim(): the upsert
 * is idempotent, but two concurrent runs of one pod (a WAL checkpoint, a
 * retention pass) are not. */
static pthread_mutex_t g_runlock = PTHREAD_MUTEX_INITIALIZER;
static char g_running[16][JO_SOURCE_ID_MAX];
static int run_begin(const char *id) {
  int ok = 0, slot = -1;
  pthread_mutex_lock(&g_runlock);
  for (int i = 0; i < 16; i++) {
    if (!strcmp(g_running[i], id)) { slot = -2; break; }
    if (slot < 0 && !g_running[i][0]) slot = i;
  }
  /* ...and against the scheduler pool: a manual run of a source a worker is
   * already running (or has queued) would run it twice at once. */
  if (slot >= 0 && scheduler_claim(id)) { snprintf(g_running[slot], sizeof g_running[slot], "%s", id); ok = 1; }
  pthread_mutex_unlock(&g_runlock);
  return ok;                                  /* 0 = in-flight (or table full) */
}
static void run_end(const char *id) {
  pthread_mutex_lock(&g_runlock);
  for (int i = 0; i < 16; i++)
    if (!strcmp(g_running[i], id)) { g_running[i][0] = 0; scheduler_release(id); break; }
  pthread_mutex_unlock(&g_runlock);
}
/* WHO may run a collector (M13 / API-02 / API-12). A run writes the SHARED
 * corpus and spends the platform's upstream quota, so a plain signed-in user
 * may not: a platform operator, or the owner/admin of the active workspace.
 * A maintenance pod (collector `_*`) writes the shared database directly and
 * is operator-only, and the workspace must be a TEAM one: every user owns an
 * auto-provisioned personal workspace in which they are `owner`
 * (tenant_is_personal() tells it from a workspace someone else has joined), so
 * that role cannot be trusted for a platform-level resource. A non-operator is also held to a per-user budget (rl_key; NULL =
 * the caller charges its own). Returns 0 when allowed, else the HTTP status,
 * with the JSON body in `body`. Safe on a worker thread given its own `db`. */
static int collector_run_gate(db_handle *db, const auth_user *usr,
                              const char *xtid, int is_pod, const char *rl_key,
                              char *body, size_t cap) {
  if (opgate_check(usr) == 0) return 0;
  if (is_pod) {
    snprintf(body, cap, "{\"error\":\"forbidden\",\"detail\":\"running a "
             "maintenance pod requires platform operator\"}");
    return 403;
  }
  tenant_ctx rtc;
  int tr = tenant_resolve(db, usr, (xtid && *xtid) ? xtid : NULL, &rtc);
  if (tr == -401) { snprintf(body, cap, "{\"error\":\"Auth required\"}"); return 401; }
  if (tr == TENANT_NOT_MEMBER) {
    snprintf(body, cap, "{\"error\":\"not_a_member\",\"detail\":"
             "\"X-Tenant-Id is not one of your workspaces\"}");
    return 403;
  }
  if (tr != 0) { snprintf(body, cap, "{\"error\":\"Tenant resolution failed\"}"); return 500; }
  if (strcmp(rtc.role, "owner") != 0 && strcmp(rtc.role, "admin") != 0) {
    snprintf(body, cap, "{\"error\":\"forbidden\",\"detail\":\"running a "
             "collector requires platform operator or workspace owner/admin\"}");
    return 403;
  }
  /* `owner` of an auto-provisioned personal workspace is every user's role in
   * their own workspace, so it proves nothing here (API-02). Only a TEAM
   * workspace — one a second person has joined — vouches for its admins. */
  if (tenant_is_personal(db, rtc.tenant_id)) {
    snprintf(body, cap, "{\"error\":\"forbidden\",\"detail\":\"running a "
             "collector requires platform operator or owner/admin of a team "
             "workspace; a personal workspace does not qualify\"}");
    return 403;
  }
  if (rl_key) {
    int retry = 0;
    if (!ratelimit_allow(RL_COLLECTOR_RUN, rl_key, 10, 60, &retry)) {
      snprintf(body, cap, "{\"error\":\"collector_run_rate_limited\","
               "\"retry_after_sec\":%d}", retry);
      return 429;
    }
  }
  return 0;
}

static long long si_count(db_handle *db, const char *id) {
  sqlite3_stmt *s; long long n = 0;
  if (sqlite3_prepare_v2(db->h,
        "SELECT COUNT(*) FROM intel_items WHERE source_id=?1", -1, &s, NULL)
      == SQLITE_OK) {
    sqlite3_bind_text(s, 1, id, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(s) == SQLITE_ROW) n = sqlite3_column_int64(s, 0);
    sqlite3_finalize(s);
  }
  return n;
}

/* si_count() less the collector's own status rows (collector-*-notice, the
 * fetch-failure disclosure): what a run FOUND, for telling a gated run (only a
 * notice landed) from one that obtained something. */
static long long si_count_findings(db_handle *db, const char *id) {
  sqlite3_stmt *s; long long n = 0;
  if (sqlite3_prepare_v2(db->h,
        "SELECT COUNT(*) FROM intel_items WHERE source_id=?1"
        " AND COALESCE(record_type,'') NOT LIKE 'collector-%'", -1, &s, NULL)
      == SQLITE_OK) {
    sqlite3_bind_text(s, 1, id, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(s) == SQLITE_ROW) n = sqlite3_column_int64(s, 0);
    sqlite3_finalize(s);
  }
  return n;
}

/* ══ POST /api/data/cameras/trigger — camera-discovery fan-out ═════════════
 *
 * In Node this was ONE collector that internally walked ~20 channels. The C
 * port split it into one registered source per channel, so "run the camera
 * collector" is now a fan-out over every source whose `collector` field is
 * "camera-discovery" — the same grouping idiom osint_dispatch.c uses for
 * `collector == "osint"`. Membership is derived, never hardcoded: a new
 * cam_*.c joins the fan-out by existing.
 *
 * SEQUENTIAL, deliberately. run_begin's table is 16 slots; 15 channels plus the
 * outer key plus anything else in flight would overflow it, and 15 concurrent
 * SQLite writers would fight over a busy_timeout=5000 lock for no wall-clock
 * win against sites that are mostly latency-bound anyway. Running one at a time
 * holds at most two keys.
 *
 * Single-flight is two-level. The outer key "camera-discovery" keeps the
 * endpoint's {started, already_running} contract literally true for the fan-out
 * as a whole. The inner per-source run_begin stops the fan-out from
 * double-running a channel the scheduler or POST /api/intel/sources/:id/run
 * already has going — those two paths key on the source id, so the guards
 * interlock correctly. */

#define CAM_COLLECTOR "camera-discovery"
#define CAM_MAX_CHANNELS 64

/* Live progress for GET /api/data/cameras/run-status. Written by the fan-out
 * thread, read by the event loop, so every field moves under g_camlock. */
static pthread_mutex_t g_camlock = PTHREAD_MUTEX_INITIALIZER;
static struct {
  int      running;
  char     run_id[40];
  char     started_at[40];      /* ISO-8601 UTC */
  char     current[80];         /* channel in flight, "" when between */
  int      channels_total, channels_done, channels_skipped;
  long long ingested;
  time_t   last_finished;       /* 0 = never; drives the cooldown */
  long     last_duration_ms;
  long long last_ingested;
} g_cam;

/* Minimum gap between fan-outs. MapPage.jsx fires this POST automatically every
 * time the cameras layer is switched on, for any authenticated user — without a
 * cooldown that is 15 scrapers hammering third-party sites on a UI toggle. */
#define CAM_COOLDOWN_SEC 900

/* Collect the fan-out membership. Returns #found (capped), filling `out`. */
static int cam_channels(const source_def **out, int cap) {
  const source_def **all = registry_all();
  int n = registry_count(), k = 0;
  for (int i = 0; i < n && k < cap; i++)
    if (all[i]->collector && strcmp(all[i]->collector, CAM_COLLECTOR) == 0)
      out[k++] = all[i];
  return k;
}

typedef struct { db_handle *db; } cam_trig_arg;

/* Every detached handler thread holds one admission slot for its lifetime and
 * gives it back here; see the admission block below for why the cap exists and
 * why it is the same number as the reply-parking table. */
static void worker_release(void);

static void *cam_trigger_thread(void *vp) {
  cam_trig_arg *a = vp;
  /* Its own connection, for the reason spelled out on srcrun_thread below:
   * this fan-out runs up to 15 collectors, each emitting through
   * BEGIN/COMMIT, and it was doing so on the event loop's shared handle. */
  db_handle own;
  db_handle *db = db_worker_open(&own, a->db);
  const source_def *ch[CAM_MAX_CHANNELS];
  int n = cam_channels(ch, CAM_MAX_CHANNELS);
  uint64_t t0 = hs_millis();
  long long total = 0;

  for (int i = 0; i < n; i++) {
    const source_def *d = ch[i];
    /* Already running via the scheduler or /api/intel/sources/:id/run → skip
     * this channel rather than run it twice; the rest of the fan-out proceeds. */
    if (!run_begin(d->id)) {
      pthread_mutex_lock(&g_camlock);
      g_cam.channels_skipped++;
      g_cam.channels_done++;
      pthread_mutex_unlock(&g_camlock);
      continue;
    }
    pthread_mutex_lock(&g_camlock);
    snprintf(g_cam.current, sizeof g_cam.current, "%s", d->id);
    pthread_mutex_unlock(&g_camlock);

    long long before = si_count(db, d->id);
    scheduler_run_source(db, d, NULL);
    long long delta = si_count(db, d->id) - before;
    if (delta < 0) delta = 0;
    total += delta;
    run_end(d->id);

    pthread_mutex_lock(&g_camlock);
    g_cam.channels_done++;
    g_cam.ingested += delta;
    g_cam.current[0] = 0;
    pthread_mutex_unlock(&g_camlock);
  }

  db_worker_close(&own);
  long dur = (long)(hs_millis() - t0);
  pthread_mutex_lock(&g_camlock);
  g_cam.running = 0;
  g_cam.current[0] = 0;
  g_cam.last_finished = time(NULL);
  g_cam.last_duration_ms = dur;
  g_cam.last_ingested = total;
  pthread_mutex_unlock(&g_camlock);

  fprintf(stderr, "[cameras] fan-out done: %d channels, %lld ingested, %ldms\n",
          n, total, dur);
  run_end(CAM_COLLECTOR);
  free(a);
  worker_release();
  return NULL;
}

/* GET /api/search/suggest runs an LLM call. Doing it inline would block the
 * single event loop (freezing the whole app per keystroke), so we
 * compute it on a detached thread and deliver the result via hs_wakeup() —
 * HS_EV_WAKEUP fires on the originating connection and sends the reply. The
 * event loop stays free; suggestions appear when they're ready. */
/* Wakeup payloads are "NNN <json>": the 3-digit HTTP status, a space, then the
 * body. Deferred replies would otherwise all be forced to 200. */

/* hs_wakeup() copies its payload into a queue of unbounded size, so a large
 * body would be delivered. It is kept small anyway: a payload sits in the queue
 * until the loop reaches it, and the parking path below already hands big bodies
 * over by ticket without a second copy. (This limit dates from a wakeup channel
 * that silently dropped anything over one datagram; the discipline stays, the
 * silent drop does not.) */
#define WAKEUP_INLINE_MAX 1400
static void wakeup_reply_big(hs_mgr *mgr, unsigned long cid,
                             int status, char *owned);   /* defined below */

/* ── keeping the manager alive under the threads that wake it ──────────────
 *
 * `hs_mgr mgr` is a LOCAL of httpd_serve(). Four kinds of detached
 * thread (suggest, isochrone, source-run, camera-trigger) are handed
 * `c->mgr` and call hs_wakeup() on it whenever they finish — which can be
 * minutes later, because a source-run thread is running a real collector.
 * On SIGTERM httpd_serve() called hs_mgr_free(mgr) and RETURNED, so that
 * frame died while those threads still held a pointer into it; hs_wakeup()
 * dereferences mgr->pipe immediately. main() then spends up to three more
 * seconds draining the scheduler before _exit, which is a wide window.
 *
 * scheduler_stop_background() does not cover these — it drains the collector
 * POOL, and a source-run thread is not in it. So the wakeup path gets its own
 * door: enter/leave brackets every touch of `mgr`, and shutdown closes the
 * door and waits for whoever is already through it. A thread that arrives
 * after the close simply drops its reply, which is correct — the process is
 * on its way out and the client's connection is about to go with it. The wait
 * is bounded by hs_wakeup() itself (one non-blocking send), not by the
 * collector that preceded it. */
static pthread_mutex_t g_wake_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  g_wake_idle = PTHREAD_COND_INITIALIZER;
static int g_wake_active = 0;
static int g_wake_closed = 0;

/* 1 = the caller may touch `mgr`, and MUST pair this with wake_leave(). */
static int wake_enter(void) {
  pthread_mutex_lock(&g_wake_lock);
  if (g_wake_closed) { pthread_mutex_unlock(&g_wake_lock); return 0; }
  g_wake_active++;
  pthread_mutex_unlock(&g_wake_lock);
  return 1;
}
static void wake_leave(void) {
  pthread_mutex_lock(&g_wake_lock);
  if (--g_wake_active == 0) pthread_cond_broadcast(&g_wake_idle);
  pthread_mutex_unlock(&g_wake_lock);
}
/* Close the door, then wait for every wakeup already inside to come out.
 * Call this BEFORE hs_mgr_free(). */
static void wake_shutdown(void) {
  pthread_mutex_lock(&g_wake_lock);
  g_wake_closed = 1;
  while (g_wake_active > 0) pthread_cond_wait(&g_wake_idle, &g_wake_lock);
  pthread_mutex_unlock(&g_wake_lock);
}

static void wakeup_reply(hs_mgr *mgr, unsigned long cid,
                         int status, const char *json) {
  if (reqcancel_cancelled()) return;    /* the connection is gone: no reader */
  size_t jn = strlen(json);
  if (jn > WAKEUP_INLINE_MAX) {
    char *owned = malloc(jn + 1);
    if (!owned) return;
    memcpy(owned, json, jn + 1);
    wakeup_reply_big(mgr, cid, status, owned);      /* consumes `owned` */
    return;
  }
  size_t n = jn + 8;
  char *buf = malloc(n);
  if (!buf) return;
  int len = snprintf(buf, n, "%03d %s", status, json);
  if (len > 0 && wake_enter()) {
    hs_wakeup(mgr, cid, buf, (size_t)len);              /* copied by the server layer */
    wake_leave();
  }
  free(buf);
}

/* ── deferred LARGE replies ────────────────────────────────────────────────
 * hs_wakeup() copies its payload through alloca() and then a NON-BLOCKING
 * send on the manager's socketpair, so it is only safe for the short JSON the
 * suggest and source-run paths hand it. An isochrone FeatureCollection is tens
 * to hundreds of kilobytes: that would put an unbounded alloca on the worker's
 * stack and then be truncated by the pipe.
 *
 * So the worker parks the body here and wakes the loop with a token that is
 * always under 16 bytes; the loop takes the pointer back and replies with it.
 * Slots are freed on delivery, and a park that finds the table full evicts the
 * oldest entry — a wakeup whose connection died before it landed would
 * otherwise hold a slot forever and eventually wedge every large reply.
 *
 * THE TOKEN IS A TICKET, NOT A SLOT INDEX. It used to be the raw index, which
 * made eviction actively dangerous rather than merely lossy: with 17 large
 * replies in flight, request A's slot is evicted and immediately re-used by
 * request B, and A's wakeup — still queued — then takes B's body and sends
 * B's response, HTTP 200, on A's connection. Silent cross-request delivery.
 * A monotonic ticket makes a stale token match nothing, so the evicted
 * request degrades to the "reply_lost" 500 it was always meant to get. */
#define WBODY_SLOTS 16
static pthread_mutex_t g_wbody_mu = PTHREAD_MUTEX_INITIALIZER;
static struct { char *body; uint64_t at; unsigned tick; } g_wbody[WBODY_SLOTS];
static unsigned g_wbody_tick;           /* 0 is reserved for "no ticket"      */

/* Takes ownership of `owned`; returns its ticket (never 0). */
static unsigned wbody_park(char *owned) {
  int slot = -1;
  pthread_mutex_lock(&g_wbody_mu);
  for (int i = 0; i < WBODY_SLOTS; i++)
    if (!g_wbody[i].body) { slot = i; break; }
  if (slot < 0) {                       /* evict the coldest */
    slot = 0;
    for (int i = 1; i < WBODY_SLOTS; i++)
      if (g_wbody[i].at < g_wbody[slot].at) slot = i;
    free(g_wbody[slot].body);
    g_wbody[slot].tick = 0;             /* the evicted token is now stale */
  }
  if (++g_wbody_tick == 0) g_wbody_tick = 1;
  g_wbody[slot].body = owned;
  g_wbody[slot].at   = hs_millis();
  g_wbody[slot].tick = g_wbody_tick;
  unsigned tk = g_wbody_tick;
  pthread_mutex_unlock(&g_wbody_mu);
  return tk;
}
static char *wbody_take(unsigned tick) {
  char *b = NULL;
  if (!tick) return NULL;
  pthread_mutex_lock(&g_wbody_mu);
  for (int i = 0; i < WBODY_SLOTS; i++)
    if (g_wbody[i].body && g_wbody[i].tick == tick) {
      b = g_wbody[i].body;
      g_wbody[i].body = NULL;
      g_wbody[i].tick = 0;
      break;
    }
  pthread_mutex_unlock(&g_wbody_mu);
  return b;
}
/* Deferred reply for a body too big for the wakeup pipe. Consumes `owned`. */
static void wakeup_reply_big(hs_mgr *mgr, unsigned long cid,
                             int status, char *owned) {
  if (!owned) { wakeup_reply(mgr, cid, 500, "{\"error\":\"server_error\"}"); return; }
  /* A body parked for a closed connection is never redeemed: it sat in one of
   * the WBODY_SLOTS until something evicted it. Free it here instead. */
  if (reqcancel_cancelled()) { free(owned); return; }
  unsigned tk = wbody_park(owned);
  char tok[24];
  int len = snprintf(tok, sizeof tok, "%03d \x01%u", status, tk);
  if (len > 0) {
    if (!wake_enter()) { free(wbody_take(tk)); return; }
    int woke = hs_wakeup(mgr, cid, tok, (size_t) len);
    wake_leave();
    if (!woke) free(wbody_take(tk));
  }
}

/* ── parking a BINARY reply ────────────────────────────────────────────────
 *
 * The table above carries JSON: the loop redeems a ticket and answers with
 * hs_reply. /api/data/cameras/proxy answers with image BYTES and its own
 * headers (nosniff, the upstream's content type, a 30 s cache), so it needs the
 * same ticket discipline over a different delivery. Same reasoning throughout:
 * a monotonic ticket rather than a slot index, because a slot index lets an
 * evicted request's stale wakeup hand its connection SOMEONE ELSE'S bytes.
 *
 * Eight slots: an image is hundreds of KB and this route is a cached 30 s
 * proxy, so many in flight at once is already pathological — and the worker
 * admission cap (16) bounds it from the other side. */
#define WRAW_SLOTS 8
#define WRAW_HDR_MAX 1024
static pthread_mutex_t g_wraw_mu = PTHREAD_MUTEX_INITIALIZER;
static struct {
  unsigned char *buf; size_t len; char hdr[WRAW_HDR_MAX];
  uint64_t at; unsigned tick;
} g_wraw[WRAW_SLOTS];
static unsigned g_wraw_seq;

/* `hdr` is the complete header block for this body, each line CRLF-terminated
 * and WITHOUT Content-Length — the loop adds that, since only it knows the
 * length it is actually sending. */
static unsigned wraw_park(unsigned char *buf, size_t len, const char *hdr) {
  pthread_mutex_lock(&g_wraw_mu);
  int slot = -1;
  for (int i = 0; i < WRAW_SLOTS; i++) if (!g_wraw[i].buf) { slot = i; break; }
  if (slot < 0) {                       /* full: evict the coldest */
    slot = 0;
    for (int i = 1; i < WRAW_SLOTS; i++)
      if (g_wraw[i].at < g_wraw[slot].at) slot = i;
    free(g_wraw[slot].buf);
    g_wraw[slot].buf = NULL;
  }
  unsigned tick = ++g_wraw_seq;
  if (!tick) tick = ++g_wraw_seq;       /* 0 is "no ticket" */
  g_wraw[slot].buf = buf;
  g_wraw[slot].len = len;
  snprintf(g_wraw[slot].hdr, sizeof g_wraw[slot].hdr, "%s",
           (hdr && *hdr) ? hdr : "Content-Type: application/octet-stream\r\n");
  g_wraw[slot].at = hs_millis();
  g_wraw[slot].tick = tick;
  pthread_mutex_unlock(&g_wraw_mu);
  return tick;
}

static unsigned char *wraw_take(unsigned tick, size_t *len, char *hdr,
                                size_t hdr_cap) {
  unsigned char *out = NULL;
  pthread_mutex_lock(&g_wraw_mu);
  for (int i = 0; i < WRAW_SLOTS; i++) {
    if (!g_wraw[i].buf || g_wraw[i].tick != tick) continue;
    out = g_wraw[i].buf; *len = g_wraw[i].len;
    snprintf(hdr, hdr_cap, "%s", g_wraw[i].hdr);
    g_wraw[i].buf = NULL; g_wraw[i].len = 0; g_wraw[i].tick = 0;
    break;
  }
  pthread_mutex_unlock(&g_wraw_mu);
  return out;
}

/* Hand parked BYTES to the loop with their own header block. "\x02<ticket>",
 * the binary sibling of the "\x01<ticket>" the JSON path uses. */
static void wakeup_reply_hdr_status(hs_mgr *mgr, unsigned long cid, int status,
                                    unsigned char *buf, size_t len, const char *hdr) {
  if (!buf) { wakeup_reply(mgr, cid, 500, "{\"error\":\"empty_reply\"}"); return; }
  unsigned tick = wraw_park(buf, len, hdr);
  char tok[32];
  int n = snprintf(tok, sizeof tok, "%03d \x02%u", status, tick);
  /* Through the same door as every other wakeup (wake_enter/wake_leave).
   * This was the one path that called hs_wakeup() bare, so a camera-proxy or
   * export worker finishing during shutdown dereferenced `mgr` after
   * httpd_serve() had freed it and returned. A closed door drops the reply,
   * exactly as wakeup_reply_big() does. */
  int woke = 0;
  if (n > 0 && wake_enter()) {
    woke = hs_wakeup(mgr, cid, tok, (size_t) n);
    wake_leave();
  }
  if (!woke) {
    size_t dl = 0; char dh[WRAW_HDR_MAX];
    unsigned char *drop = wraw_take(tick, &dl, dh, sizeof dh);
    free(drop);                        /* connection gone: do not leak it */
  }
}

static void wakeup_reply_hdr(hs_mgr *mgr, unsigned long cid,
                             unsigned char *buf, size_t len, const char *hdr) {
  wakeup_reply_hdr_status(mgr, cid, 200, buf, len, hdr);
}

/* The camera proxy's flavour: the upstream's content type, never sniffed, and
 * the same 30 s cache the inline version served. */
static void wakeup_reply_raw(hs_mgr *mgr, unsigned long cid,
                             unsigned char *buf, size_t len, const char *ct) {
  if (!buf) { wakeup_reply(mgr, cid, 502, "{\"error\":\"proxy_failed\"}"); return; }
  char hdr[WRAW_HDR_MAX];
  snprintf(hdr, sizeof hdr,
    "Content-Type: %s\r\nX-Content-Type-Options: nosniff\r\n"
    "Cache-Control: public, max-age=30\r\n",   /* CORS: added at delivery */
    (ct && *ct) ? ct : "image/jpeg");
  wakeup_reply_hdr(mgr, cid, buf, len, hdr);
}

/* ── admission control for detached handler threads ────────────────────────
 *
 * Every route that leaves the event loop does it the same way: pthread_create
 * a worker, park the reply, return. Nothing counted them. Measured shape of
 * the gap (2026-09-11): 50 concurrent cold /api/data/<layer> requests spawn 50
 * threads AND 50 fresh SQLite connections (db_worker_open has no pool), each
 * with its own 64 MB page-cache setting — and the first thing that actually
 * breaks is not memory but the reply path, because wakeup_reply_big() parks
 * bodies in a table of WBODY_SLOTS entries and EVICTS the coldest when full.
 * Past 16 in flight, the 17th worker's reply silently costs the oldest pending
 * request its body (it gets `reply_lost` 500).
 *
 * So the cap here is deliberately the SAME number: admit at most WBODY_SLOTS
 * workers, and answer the one that does not fit with an honest 503 plus
 * Retry-After rather than starting work that will push someone else's finished
 * answer out of the table. A refusal a client can retry is a better outcome
 * than a request that was served and then lost.
 *
 * Not a queue: queueing here would hold the connection open behind work that
 * has not started, which is the stall this whole mechanism exists to avoid.
 *
 * JO_HTTP_MAX_WORKERS raises or lowers it for an operator who has measured
 * their own box; going above WBODY_SLOTS reopens the eviction above, and is
 * logged once as the trade it is. */
static pthread_mutex_t g_wk_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_wk_live = 0;
static int g_wk_peak = 0;
static long long g_wk_refused = 0;

static int worker_cap(void) {
  static int cap = -1;
  if (cap >= 0) return cap;
  cap = jo_env_int("JO_HTTP_MAX_WORKERS", WBODY_SLOTS, 1, INT_MAX);
  if (cap > WBODY_SLOTS)
    fprintf(stderr, "[httpd] JO_HTTP_MAX_WORKERS=%d exceeds the %d reply-parking "
                    "slots: past that a finished reply can be evicted before it "
                    "is delivered\n", cap, WBODY_SLOTS);
  return cap;
}

/* ── per-user fairness (API-08) ────────────────────────────────────────────
 *
 * The pool above is global: one signed-in user keeping 16 slow requests in
 * flight (geocode, a cold /api/data layer, summary?refresh=1) used to turn
 * every OTHER user's off-loop route into a 503. So each admitted worker is also
 * charged to the user whose request asked for it, and one user may hold at most
 * JO_HTTP_USER_WORKERS (default 4, 0 = no per-user cap) at a time; the next
 * one is a 429, not a 503, because the refusal is about that caller.
 *
 * worker_admit() takes no argument, which is deliberate: it is called from 12
 * places on the loop thread while a request is being dispatched, and the one
 * request in dispatch is the one to charge — `g_req_uid` is set from the
 * verified token before any handler runs. The release is the hard part: it is
 * called from ~25 worker threads that do not know the user. So a worker is
 * started through worker_spawn(), whose trampoline records the charged slot in
 * a thread-local, and worker_release() reads it from there. An admit whose
 * spawn never happens (allocation or thread-creation failure) is released on
 * the loop thread, where the slot is still `g_wk_pending`. */
#define WK_USER_SLOTS 32
static struct { char uid[128]; int n; } g_wk_user[WK_USER_SLOTS];
static char g_req_uid[128];          /* loop thread only: caller of this request */
static int  g_wk_pending = -1;       /* loop thread only: slot of the last admit */
static int  g_wk_refused_user;       /* loop thread only: why admit said no      */
static __thread int t_wk_slot = -1;  /* worker thread: slot to give back         */
static __thread int t_wk_worker;     /* 1 on a thread started by worker_spawn    */

static int user_worker_cap(void) {
  static int cap = -1;
  if (cap >= 0) return cap;
  cap = jo_env_int("JO_HTTP_USER_WORKERS", 4, 0, INT_MAX);
  return cap;
}

/* Reserve a worker slot. 1 = admitted (caller MUST worker_release()), 0 = full
 * or this user is at their own cap (reply_busy says which). */
static int worker_admit(void) {
  int ok = 0, slot = -1;
  pthread_mutex_lock(&g_wk_mu);
  g_wk_refused_user = 0;
  if (g_wk_live < worker_cap()) {
    int ucap = user_worker_cap();
    if (g_req_uid[0] && ucap > 0) {
      int free_slot = -1;
      for (int i = 0; i < WK_USER_SLOTS; i++) {
        if (g_wk_user[i].n > 0 && !strcmp(g_wk_user[i].uid, g_req_uid)) { slot = i; break; }
        if (g_wk_user[i].n == 0 && free_slot < 0) free_slot = i;
      }
      if (slot >= 0 && g_wk_user[slot].n >= ucap) {
        g_wk_refused_user = 1; g_wk_refused++;
        pthread_mutex_unlock(&g_wk_mu);
        return 0;
      }
      if (slot < 0 && free_slot >= 0) {
        slot = free_slot;
        snprintf(g_wk_user[slot].uid, sizeof g_wk_user[slot].uid, "%s", g_req_uid);
      }
      if (slot >= 0) g_wk_user[slot].n++;
    }
    g_wk_live++;
    if (g_wk_live > g_wk_peak) g_wk_peak = g_wk_live;
    g_wk_pending = slot;
    ok = 1;
  } else {
    g_wk_refused++;
  }
  pthread_mutex_unlock(&g_wk_mu);
  return ok;
}

static void worker_release(void) {
  /* Every worker ends here, on its own thread: drop its tie to the connection
   * (a no-op for a worker that never bound, and on the loop thread when a
   * spawn failed). */
  reqcancel_unbind();
  pthread_mutex_lock(&g_wk_mu);
  if (g_wk_live > 0) g_wk_live--;
  int slot;
  if (t_wk_worker) { slot = t_wk_slot; t_wk_slot = -1; }
  else             { slot = g_wk_pending; g_wk_pending = -1; }
  if (slot >= 0 && slot < WK_USER_SLOTS && g_wk_user[slot].n > 0) {
    if (--g_wk_user[slot].n == 0) g_wk_user[slot].uid[0] = 0;
  }
  pthread_mutex_unlock(&g_wk_mu);
}

typedef struct { void *(*fn)(void *); void *arg; int slot; } wk_tramp;
static void *wk_tramp_main(void *vp) {
  wk_tramp t = *(wk_tramp *) vp;
  free(vp);
  t_wk_worker = 1;
  t_wk_slot = t.slot;
  return t.fn(t.arg);
}
/* pthread_create for a thread that follows a successful worker_admit(): hands
 * the per-user charge to the thread. On failure nothing is handed over and the
 * caller's worker_release() gives the pending slot back. */
static int worker_spawn(pthread_t *th, void *(*fn)(void *), void *arg) {
  wk_tramp *t = malloc(sizeof *t);
  if (!t) return 12;                                           /* ENOMEM */
  t->fn = fn; t->arg = arg; t->slot = g_wk_pending;
  int rc = pthread_create(th, NULL, wk_tramp_main, t);
  if (rc != 0) { free(t); return rc; }
  g_wk_pending = -1;
  return 0;
}

/* The refusal. Retry-After is 1 s: these workers are seconds-scale, not
 * minutes-scale, and a client that backs off for a minute on a transient burst
 * is a worse experience than one that tries again shortly. */
static void reply_busy(hs_conn *c) {
  char hb[CORS_HDR_MAX + 96];
  snprintf(hb, sizeof hb,
    "Content-Type: application/json\r\nRetry-After: 1\r\n%s", cors_h(c));
  if (g_wk_refused_user) {
    hs_reply(c, 429, hb,
      "{\"error\":\"too_many_requests_in_flight\",\"detail\":\"you already have "
      "%d long-running requests in flight; this one was refused rather than "
      "queued behind them\",\"limit\":%d,\"retry_after_sec\":1}\n",
      user_worker_cap(), user_worker_cap());
    return;
  }
  hs_reply(c, 503, hb,
    "{\"error\":\"server_busy\",\"detail\":\"too many long-running requests in "
    "flight (%d); this one was refused rather than queued behind them\","
    "\"retry_after_sec\":1}\n", worker_cap());
}

/* ── exports on a worker, streamed to the socket ───────────────────────────
 *
 * /api/export/<kind> and POST /api/cases/<id>/report walk up to the plan's row
 * cap (2,000,000 rows on the enterprise plan) formatting CSV/JSON/GeoJSON
 * through export_write_fn. Both used to do it inline, holding the event loop
 * for the whole walk; they moved onto a worker so the loop stays free.
 *
 * STREAMING. The worker then built the WHOLE body in a growable buffer and
 * parked it, and the loop hs_send()-ed it — which copies it once more into
 * c->send. Peak memory was that buffer's capacity plus the copy: measured
 * 817 MB peak RSS for one 347 MB JSON export (46 MB idle), and nothing reached
 * the client until the last row had been formatted. Now the worker hands the
 * loop one batch (<= 64 KB, framed as an HTTP chunk) at a time through an
 * xstream, and the loop moves batches into c->send as the socket drains. The
 * worker waits while XS_HIGH_WATER bytes are queued or unsent, so a slow
 * client paces the walk instead of growing memory: the cost is O(high water)
 * per export, not O(body).
 *
 * STATUS. Headers cannot be taken back once sent. The loop commits to a 200
 * only once it holds XS_COMMIT_BYTES of output or the worker has finished with
 * 200. Every refusal export_run/report_run make (400/404/500/501) comes before
 * they write a full batch, so a known failure is still answered with its real
 * status and the body the run wrote — never shipped as a 200 attachment, which
 * is what the earlier audit fixed here. A failure AFTER the commit (out of
 * memory, a stalled peer) closes the connection without the terminating
 * zero-length chunk: the client sees a truncated transfer, never a file that
 * looks complete.
 *
 * ABORT AND SHUTDOWN. The worker never touches the connection, and touches
 * `mgr` only through hs_wakeup() bracketed by wake_enter()/wake_leave() — the
 * door that keeps a finishing worker off a freed manager at shutdown (the
 * use-after-free fixed earlier in the binary reply path; this path keeps that
 * discipline). HS_EV_CLOSE — including the closes hs_mgr_free() performs at
 * shutdown, after the door is shut — cancels the stream and wakes a worker
 * waiting on the high-water mark; its writer then returns non-zero and the run
 * stops, exactly as a hung-up client used to stop it. The xstream is
 * reference counted (loop + worker), so whichever side lets go last frees it,
 * and the loop's registry of live streams is touched on the loop thread only.
 * The loop also pumps every live stream on HS_EV_POLL and HS_EV_WRITE, so a
 * lost wakeup datagram costs one poll interval, never a stalled export. */
#define XS_HIGH_WATER   (1u << 20)    /* queued + unsent bytes before the worker waits */
/* The moment in xs_pump between detaching the queue and the batch reaching
 * c->send, with x->mu released — where a worker's xs_write can land. A no-op
 * here; test_export_stream.c defines it to act as that worker. */
#ifndef XS_PUMP_WINDOW
#define XS_PUMP_WINDOW(x) ((void) 0)
#endif
/* How export_offload starts its worker; test_export_stream.c makes it fail to
 * reach the "no worker" refusal without exhausting the machine's threads. */
#ifndef XS_THREAD_CREATE
#define XS_THREAD_CREATE(th, fn, arg) worker_spawn((th), (fn), (arg))
#endif
#define XS_COMMIT_BYTES 65536u        /* one exportapi/reportapi batch (OB_CAP) */
#define XS_STALL_SEC    120           /* no drain at all for this long: the peer is gone */

typedef struct xs_chunk {
  struct xs_chunk *next;
  size_t len;                         /* framed bytes in buf */
  size_t hl;                          /* length of the "<hex>\r\n" prefix */
  char buf[];                         /* "<hex>\r\n" <data> "\r\n" */
} xs_chunk;

typedef struct xstream {
  pthread_mutex_t mu;
  pthread_cond_t cv;
  int refs;                           /* loop registry + worker */
  hs_mgr *mgr;
  unsigned long cid;
  xs_chunk *head, *tail;
  size_t queued;                      /* framed bytes waiting in the queue */
  size_t unsent;                      /* bytes the LOOP holds: in flight into
                                       * c->send, then its last c->send.len */
  size_t body_bytes;                  /* payload bytes the worker produced */
  int wake_pending;                   /* a wakeup is in flight; the loop clears it */
  int cancel;                         /* peer gone, or stalled */
  int stalled, oom, done, status, incomplete;
  char hdr[640];                      /* the plan's own header lines */
  /* loop thread only */
  int headers_sent;
  struct xstream *next_live;
} xstream;

static xstream *g_xs_live;            /* live streams; loop thread only */

static void xs_free_queue(xstream *x) {           /* caller holds x->mu or owns x */
  for (xs_chunk *c = x->head, *n; c; c = n) { n = c->next; free(c); }
  x->head = x->tail = NULL;
  x->queued = 0;
}
static void xs_release(xstream *x) {
  pthread_mutex_lock(&x->mu);
  int last = --x->refs == 0;
  pthread_mutex_unlock(&x->mu);
  if (!last) return;
  xs_free_queue(x);
  pthread_cond_destroy(&x->cv);
  pthread_mutex_destroy(&x->mu);
  free(x);
}
static xstream *xs_find(unsigned long cid) {
  for (xstream *x = g_xs_live; x; x = x->next_live) if (x->cid == cid) return x;
  return NULL;
}
static void xs_unlink(xstream *x) {
  for (xstream **p = &g_xs_live; *p; p = &(*p)->next_live)
    if (*p == x) { *p = x->next_live; x->next_live = NULL; return; }
}

/* Worker side: nudge the loop. Through the shutdown door like every wakeup;
 * a closed door drops the nudge, and the HS_EV_CLOSE that hs_mgr_free() is
 * about to deliver cancels the stream. */
static void xs_wake(xstream *x) {
  if (!wake_enter()) return;
  hs_wakeup(x->mgr, x->cid, "200 \x03", 5);
  wake_leave();
}

/* export_write_fn / report_write_fn for a worker. Frames the batch as one HTTP
 * chunk, waits while the high-water mark is reached, queues it. Non-zero =
 * stop the walk (peer gone, stalled, or out of memory). */
static int xs_write(void *ctx, const char *buf, size_t len) {
  xstream *x = ctx;
  if (len == 0) return 0;                         /* 0 would read as the terminator */
  char head[24];
  int hl = snprintf(head, sizeof head, "%zx\r\n", len);
  xs_chunk *ch = (hl > 0) ? malloc(sizeof *ch + (size_t) hl + len + 2) : NULL;
  if (!ch) {
    pthread_mutex_lock(&x->mu); x->oom = 1; pthread_mutex_unlock(&x->mu);
    return 1;
  }
  memcpy(ch->buf, head, (size_t) hl);
  memcpy(ch->buf + hl, buf, len);
  memcpy(ch->buf + hl + len, "\r\n", 2);
  ch->hl = (size_t) hl;
  ch->len = (size_t) hl + len + 2;
  ch->next = NULL;

  int wake = 0;
  time_t stall_from = 0;
  pthread_mutex_lock(&x->mu);
  /* No nudge while waiting: anything still queued already has a wakeup in
   * flight (wake_pending), and a drain is seen by the loop's HS_EV_WRITE /
   * HS_EV_POLL pump, which broadcasts. Nudging here would ping-pong the
   * worker and the loop for as long as a slow reader keeps the socket full. */
  while (!x->cancel && x->queued + x->unsent >= XS_HIGH_WATER) {
    size_t before = x->unsent;
    struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts); ts.tv_sec += 1;
    pthread_cond_timedwait(&x->cv, &x->mu, &ts);
    if (x->unsent < before) { stall_from = 0; continue; }   /* the socket drained */
    if (!stall_from) stall_from = time(NULL);
    else if (time(NULL) - stall_from >= XS_STALL_SEC) { x->stalled = 1; x->cancel = 1; }
  }
  if (x->cancel) { pthread_mutex_unlock(&x->mu); free(ch); return 1; }
  if (x->tail) x->tail->next = ch; else x->head = ch;
  x->tail = ch;
  x->queued += ch->len;
  x->body_bytes += len;
  if (!x->wake_pending) { x->wake_pending = 1; wake = 1; }
  pthread_mutex_unlock(&x->mu);
  if (wake) xs_wake(x);
  return 0;
}

/* Loop side: a non-200 answered before any byte was sent. The body is what
 * the run wrote (export_run writes the reason for a refused sort into its
 * output), or a generic code. Consumes `list`. */
static void xs_reply_refusal(hs_conn *c, int status, int oom,
                             xs_chunk *list) {
  size_t n = 0;
  for (xs_chunk *ch = list; ch; ch = ch->next) n += ch->len - ch->hl - 2;
  char *body = (n && !oom) ? malloc(n + 1) : NULL;
  if (body) {
    size_t o = 0;
    for (xs_chunk *ch = list; ch; ch = ch->next) {
      memcpy(body + o, ch->buf + ch->hl, ch->len - ch->hl - 2);
      o += ch->len - ch->hl - 2;
    }
    body[o] = 0;
  }
  for (xs_chunk *ch = list, *nx; ch; ch = nx) { nx = ch->next; free(ch); }
  if (oom)
    reply_json(c, 500, "{\"error\":\"export_out_of_memory\",\"detail\":\"the "
                       "server could not allocate the next batch; narrow the "
                       "filters\"}");
  else if (body && body[0] == '{')
    reply_json(c, status, body);
  else
    reply_json(c, status, "{\"error\":\"export_failed\"}");
  free(body);
}

/* Loop side: move what the worker produced into c->send, and finish the
 * response once the worker is done. */
static void xs_pump(hs_conn *c, xstream *x) {
  pthread_mutex_lock(&x->mu);
  if (!x->headers_sent && !x->done && x->queued < XS_COMMIT_BYTES) {
    x->wake_pending = 0;            /* not committed yet: wait for more, or the end */
    pthread_mutex_unlock(&x->mu);
    return;
  }
  xs_chunk *list = x->head;
  x->head = x->tail = NULL;
  /* The bytes leave `queued` and are about to enter c->send, so they move to
   * `unsent` HERE rather than at the c->send.len reading below. Zeroing queued
   * and only re-reading c->send.len after the hs_send loop opened a window in
   * which the worker's gate (queued + unsent) saw neither: queued was 0 and
   * unsent still held the PREVIOUS pump's reading. A worker racing ahead of the
   * first pump saw 0 + 0, and so queued a second full high-water mark while the
   * first was still in flight — a 2x overshoot of the bound this whole path
   * exists to hold, transient but real, and the reason
   * tests/unit/test_export_stream.c's backpressure assertion failed about 40%
   * of the time under ASan (2 of 30 without it). c->send grows by exactly
   * `taking`, so this is the same number the reading below would report, minus
   * whatever the socket drains in between. */
  x->unsent += x->queued;
  x->queued = 0;
  x->wake_pending = 0;
  int done = x->done, status = x->status, oom = x->oom;
  int incomplete = x->incomplete || x->cancel || oom;
  pthread_mutex_unlock(&x->mu);
  XS_PUMP_WINDOW(x);                /* test seam; the worker may run here */

  if (!x->headers_sent) {
    if (done && (status != 200 || incomplete)) {
      if (status != 200 || oom) xs_reply_refusal(c, status != 200 ? status : 500, oom, list);
      else { for (xs_chunk *ch = list, *nx; ch; ch = nx) { nx = ch->next; free(ch); }
             c->is_draining = 1; }            /* peer gone or stalled: nothing to say */
      xs_unlink(x); xs_release(x);
      return;
    }
    hs_printf(c, "HTTP/1.1 200 OK\r\n%s%s%sTransfer-Encoding: chunked\r\n\r\n",
              x->hdr, hs_nosniff(x->hdr), cors_h(c));
    x->headers_sent = 1;
  }
  for (xs_chunk *ch = list, *nx; ch; ch = nx) {
    nx = ch->next;
    if (!hs_send(c, ch->buf, ch->len)) {      /* c->send could not grow */
      pthread_mutex_lock(&x->mu); x->oom = 1; x->cancel = 1;
      pthread_cond_broadcast(&x->cv); pthread_mutex_unlock(&x->mu);
      done = 1; incomplete = 1;
      for (; ch; ch = nx) { nx = ch->next; free(ch); }
      break;
    }
    free(ch);
  }
  if (done) {
    if (incomplete || status != 200) {
      fprintf(stderr, "[export] connection %lu closed WITHOUT the final chunk "
                      "(%s): the client sees a truncated transfer\n",
              c->id, oom ? "out of memory" : status != 200 ? "run failed"
                                           : "walk stopped early");
      c->is_draining = 1;
    } else {
      hs_write_chunk(c, "", 0);          /* terminator; ends the response */
    }
    xs_unlink(x); xs_release(x);
    return;
  }
  pthread_mutex_lock(&x->mu);
  x->unsent = c->send.len;
  pthread_cond_broadcast(&x->cv);
  pthread_mutex_unlock(&x->mu);
}

/* Loop: HS_EV_POLL / HS_EV_WRITE / the "\x03" wakeup. */
static void xs_on_io(hs_conn *c) {
  if (!g_xs_live) return;
  xstream *x = xs_find(c->id);
  if (x) xs_pump(c, x);
}
/* Loop: HS_EV_CLOSE. The worker stops at its next batch. */
static void xs_on_close(unsigned long cid) {
  if (!g_xs_live) return;
  xstream *x = xs_find(cid);
  if (!x) return;
  xs_unlink(x);
  pthread_mutex_lock(&x->mu);
  x->cancel = 1;
  xs_free_queue(x);
  pthread_cond_broadcast(&x->cv);
  pthread_mutex_unlock(&x->mu);
  xs_release(x);
}

typedef struct {
  xstream *xs;
  int is_report;                  /* 0 = /api/export, 1 = case report */
  tenant_ctx tc;
  char kind[64], fmt[16], qs[2048];        /* export */
  char case_id[128]; char *body;           /* report (body is malloc'd JSON) */
  char ctype[128], fname[256];
} exp_arg;

/* Spawn an export worker. Takes ownership of `ea` on success. Returns 1 when
 * the reply is deferred; 0 leaves `ea` freed and the caller serving inline. */
static int export_offload(hs_conn *c, exp_arg *ea);

static void *export_thread(void *vp) {
  exp_arg *a = vp;
  xstream *x = a->xs;
  db_handle own;
  db_handle *db = db_worker_open(&own, g_db);
  int status = 200, rc;
  long rows = 0, bytes = 0;
  if (a->is_report)
    rc = report_run(db, &a->tc, a->case_id, a->body, xs_write, x, &bytes, &status);
  else
    rc = export_run(db, &a->tc, a->kind, a->fmt, a->qs, xs_write, x, &rows, &status);

  pthread_mutex_lock(&x->mu);
  int oom = x->oom, stalled = x->stalled, cancelled = x->cancel;
  size_t streamed = x->body_bytes;
  pthread_mutex_unlock(&x->mu);
  if (oom) {
    /* export_run's own audit row says aborted:true, which reads as "the
     * client went away". Record what actually happened, distinctly. */
    char pj[192];
    snprintf(pj, sizeof pj, "{\"reason\":\"out_of_memory\",\"bytes_streamed\":%zu,"
             "\"rows\":%ld}", streamed, rows);
    audit_write(db, a->tc.tenant_id, a->tc.user_id,
                a->is_report ? "report.oom" : "export.oom",
                a->is_report ? a->case_id : a->kind, pj);
  }
  db_worker_close(&own);
  if (oom)
    fprintf(stderr, "[export] %s FAILED: out of memory after %zu bytes\n",
            a->is_report ? "report" : a->kind, streamed);
  else if (stalled)
    fprintf(stderr, "[export] %s abandoned after %zu bytes: the peer read "
            "nothing for %d s\n", a->is_report ? "report" : a->kind, streamed,
            XS_STALL_SEC);
  else if (cancelled)
    fprintf(stderr, "[export] %s abandoned after %zu bytes (peer gone)\n",
            a->is_report ? "report" : a->kind, streamed);

  pthread_mutex_lock(&x->mu);
  x->done = 1;
  x->status = status;
  /* A 200 run that returned non-zero stopped its walk early (its writer said
   * stop): the output is short, so it must not end with the terminator. */
  x->incomplete = (status == 200 && rc != 0);
  int wake = !x->cancel && !x->wake_pending;
  if (wake) x->wake_pending = 1;
  pthread_mutex_unlock(&x->mu);
  if (wake) xs_wake(x);
  xs_release(x);
  free(a->body);
  free(a);
  worker_release();
  return NULL;
}

/* OWNERSHIP OF ea->body. Deferred (1): the worker owns it and frees it.
 * Refused busy (1): freed here, the request is answered. Thread could not be
 * started (0): NOT freed — the caller still owns it, frees it, and answers
 * 503 (reply_export_unstartable). It once ran the report inline with it, and
 * before that this freed it too, so the inline report_run got NULL: the
 * caller's own sections and options silently replaced by the defaults. */
static int export_offload(hs_conn *c, exp_arg *ea) {
  if (!worker_admit()) { free(ea->body); free(ea); reply_busy(c); return 1; }
  xstream *x = calloc(1, sizeof *x);
  if (!x) { worker_release(); free(ea); return 0; }   /* ea->body stays the caller's */
  pthread_mutex_init(&x->mu, NULL);
  pthread_cond_init(&x->cv, NULL);
  x->refs = 2;                                        /* registry + worker */
  x->mgr = c->mgr;
  x->cid = c->id;
  x->status = 200;
  snprintf(x->hdr, sizeof x->hdr,
    "Content-Type: %s\r\nContent-Disposition: attachment; filename=\"%s\"\r\n"
    "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n"
    "X-Accel-Buffering: no\r\n",           /* CORS: added at delivery */
    ea->ctype[0] ? ea->ctype : "application/json", ea->fname);
  ea->xs = x;
  x->next_live = g_xs_live;
  g_xs_live = x;
  pthread_t th;
  if (XS_THREAD_CREATE(&th, export_thread, ea) == 0) {
    pthread_detach(th);
    return 1;                      /* streamed from HS_EV_WAKEUP / HS_EV_POLL */
  }
  xs_unlink(x);
  x->refs = 1;                     /* no worker will ever release its share */
  xs_release(x);
  worker_release();
  free(ea);                        /* ea->body stays the caller's */
  return 0;                        /* caller refuses: reply_export_unstartable */
}

/* ── handlers that call SOMEBODY ELSE, off the loop ────────────────────────
 *
 * Five routes made an outbound HTTP request while holding the single event
 * loop, so the whole server waited on a third party's latency:
 *
 *   /api/geocode           up to THREE providers in sequence, 8 s each  (~24 s)
 *   /api/geocode/reverse   two Nominatim calls, 8 s each                (~16 s)
 *   /api/plateau/tilesets  one GraphQL POST, 8 s
 *   /api/status/<id>/probe one GET of the source's own endpoint, 10 s
 *   /api/data/cameras/proxy one image fetch, 5 s
 *
 * None needed to be inline; they were simply written before the worker pattern
 * existed in this file. Each runs on a detached thread now and parks its reply,
 * exactly like the isochrone and layer routes. The measured justification is in
 * docs/concurrency-plan-2026-09-11.md: an inline route that waits on the
 * network is indistinguishable, from every other client's point of view, from
 * a server that has stopped.
 *
 * The probe additionally WRITES (the probe_* columns and an audit row), so it
 * takes its own connection like every other off-loop writer. */
/* OB_BREACH_SEARCH / OB_BREACH_RESCAN are not network waits but corpus walks:
 * an FTS JOIN + COUNT over breach_items, and a monitor rescan that walks all
 * of it (plus the value_domain backfill). Same stall, same remedy. */
/* OB_EVIDENCE_RAW / OB_STILL_RAW read a blob of up to 256 MB off disk and
 * re-hash it before a byte is served; OB_BREACH_VERIFY asks a DNS-over-HTTPS
 * resolver for a TXT record. All three ran inline until 2026-12-05. */
typedef enum { OB_GEOCODE, OB_REVERSE, OB_PLATEAU, OB_PROBE, OB_CAMPROXY,
               OB_BREACH_SEARCH, OB_BREACH_RESCAN, OB_WORLDMOB, OB_WIND,
               OB_EVIDENCE_RAW, OB_STILL_RAW, OB_BREACH_VERIFY,
               OB_FAVICON } ob_kind;

typedef struct {
  hs_mgr *mgr; unsigned long cid;
  ob_kind kind;
  char s1[256], s2[256];     /* q / qAlt, source id, camera uid, monitor id */
  char who[128];             /* authenticated user id, for the audit row */
  double lat, lon;
  int lod;                   /* also: breach search limit */
  long long off;             /* breach search offset */
  tenant_ctx tc;             /* breach rescan / verify: the resolved tenant */
  auth_user usr;             /* raw downloads: the gate is re-checked by the builder */
  int email_verified;        /* auth_email_verified() of the request thread, for that re-check */
  char *body;                /* breach verify: the request body, owned (freed by the worker) */
} ob_arg;

/* A raw blob download: the builder gates, reads, re-hashes and audits; this
 * only frames the bytes. `what` names the header and the file ("Evidence" /
 * "evidence" / "bin"). Never inline, never sniffed, never cached. */
static void ob_reply_blob(const ob_arg *a, char *errj, int status,
                          unsigned char *bytes, size_t blen, const char *sha,
                          const char *hname, const char *fstem, const char *ext) {
  if (errj) { wakeup_reply_big(a->mgr, a->cid, status, errj); return; }  /* consumes errj */
  if (!bytes) {
    wakeup_reply(a->mgr, a->cid, 500, "{\"error\":\"server_error\"}"); return; }
  /* The id goes into a quoted header value: keep only characters that cannot
   * end the quote or the line. */
  char safe[128]; size_t n = 0;
  for (const char *p = a->s1; *p && n < sizeof safe - 1; p++)
    if (isalnum((unsigned char) *p) || *p == '-' || *p == '_' || *p == '.')
      safe[n++] = *p;
  safe[n] = 0;
  char hdr[WRAW_HDR_MAX];
  snprintf(hdr, sizeof hdr,
    "Content-Type: application/octet-stream\r\n"
    "X-JO-%s-SHA256: %s\r\n"
    "Content-Disposition: attachment; filename=\"%s-%s.%s\"\r\n"
    "X-Content-Type-Options: nosniff\r\n"
    "Cache-Control: no-store\r\n",
    hname, sha, fstem, safe, ext);
  wakeup_reply_hdr(a->mgr, a->cid, bytes, blen, hdr);       /* takes the bytes */
}

extern int  auth_email_verified(void);
extern void auth_email_verified_set(int verified);

/* /api/geocode's status: a body whose top-level "error" says every provider
 * failed is a failed upstream (502), never a 200 that reads as "no match";
 * "partial_error" (some answered) stays 200. */
static int geocode_status(const char *body) {
  if (!body) return 500;
  cJSON *j = cJSON_Parse(body);
  int st = (j && cJSON_GetObjectItem(j, "error")) ? 502 : 200;
  cJSON_Delete(j);
  return st;
}

static void *ob_thread(void *vp) {
  ob_arg *a = vp;
  auth_email_verified_set(a->email_verified);
  /* The three proxied lookups are reads against someone else's server; the
   * probe, the camera proxy and the breach kinds write (audit, cache, rescan)
   * and run to the end. */
  if (a->kind == OB_GEOCODE || a->kind == OB_REVERSE || a->kind == OB_PLATEAU)
    reqcancel_bind(a->cid);
  switch (a->kind) {
    case OB_GEOCODE: {
      char *gb = geoproxy_geocode_forward(a->s1, a->s2);
      wakeup_reply_big(a->mgr, a->cid, geocode_status(gb), gb);
      break;
    }
    case OB_REVERSE: {
      /* every provider failed: 502 (an upstream failure), never 200 */
      char *rb = geoproxy_geocode_reverse(a->lat, a->lon);
      wakeup_reply_big(a->mgr, a->cid, geocode_status(rb), rb);
      break;
    }
    case OB_PLATEAU: {
      int st = 200;
      char *b = geoproxy_plateau_tilesets(a->lod, &st);
      wakeup_reply_big(a->mgr, a->cid, st, b);
      break;
    }
    case OB_PROBE: {
      db_handle own;
      db_handle *db = db_worker_open(&own, g_db);
      int st = 200;
      char *b = statusapi_probe(db, a->s1, &st);
      if (b) audit_write(db, "platform", a->who[0] ? a->who : NULL,
                         "source.probe", a->s1, NULL);
      db_worker_close(&own);
      if (b) wakeup_reply_big(a->mgr, a->cid, st, b);
      else   wakeup_reply(a->mgr, a->cid, 500, "{\"error\":\"probe_failed\"}");
      break;
    }
    case OB_CAMPROXY: {
      db_handle own;
      db_handle *db = db_worker_open(&own, g_db);
      unsigned char *img = NULL; size_t ilen = 0;
      char ict[64] = {0}; int ist = 400;
      char *ej = camera_proxy_fetch(db, a->s1, &img, &ilen,
                                    ict, sizeof ict, &ist);
      db_worker_close(&own);
      if (ej) wakeup_reply_big(a->mgr, a->cid, ist, ej);   /* consumes ej */
      else    wakeup_reply_raw(a->mgr, a->cid, img, ilen, ict);
      break;
    }
    case OB_FAVICON: {           /* s1 = host (core/favicon.h) */
      unsigned char *img = NULL; size_t ilen = 0;
      char ict[24] = {0};
      int st = favicon_get(a->s1, &img, &ilen, ict, sizeof ict);
      if (st == 200 && img) {
        char hdr[WRAW_HDR_MAX];
        /* A sniffed raster type only (never SVG), nosniff, and a private
         * cache: the client asks once per host per day at most. */
        snprintf(hdr, sizeof hdr,
          "Content-Type: %s\r\nX-Content-Type-Options: nosniff\r\n"
          "Content-Security-Policy: default-src 'none'\r\n"
          "Cache-Control: private, max-age=86400\r\n", ict);
        wakeup_reply_hdr(a->mgr, a->cid, img, ilen, hdr);   /* takes img */
      } else {
        free(img);
        wakeup_reply(a->mgr, a->cid, st == 400 ? 400 : 404,
                     st == 400 ? "{\"error\":\"bad_host\"}" : "{\"error\":\"no_icon\"}");
      }
      break;
    }
    case OB_WORLDMOB: {          /* s1 = live|aircraft|route|resolve, s2 = arg */
      int st = 500;
      char *b = worldmob_lookup(a->s1, a->s2, &st);
      if (b) wakeup_reply_big(a->mgr, a->cid, st, b);
      else   wakeup_reply(a->mgr, a->cid, 500, "{\"error\":\"server_error\"}");
      break;
    }
    case OB_BREACH_SEARCH: {
      db_handle own;
      db_handle *db = db_worker_open(&own, g_db);
      char *b = breach_search(db, a->s1[0] ? a->s1 : NULL,
                              a->s2[0] ? a->s2 : NULL, a->lod, a->off);
      db_worker_close(&own);
      if (b) wakeup_reply_big(a->mgr, a->cid, 200, b);
      else   wakeup_reply(a->mgr, a->cid, 400, "{\"error\":\"invalid breach query\"}");
      break;
    }
    case OB_WIND: {              /* NOMADS download + GRIB2 decode, up to 30 s */
      int st = 200;
      char *b = a->s2[0] ? windapi_at(a->s1, a->s2, &st)
                                     : windapi_index(&st);
      if (b) wakeup_reply_big(a->mgr, a->cid, st, b);
      else   wakeup_reply(a->mgr, a->cid, 500, "{\"error\":\"server_error\"}");
      break;
    }
    case OB_BREACH_RESCAN: {
      db_handle own;
      db_handle *db = db_worker_open(&own, g_db);
      int st = 200;
      char *b = breach_monitors_api(db, &a->tc, "POST", a->s1, "rescan",
                                    NULL, NULL, 0, &st);
      db_worker_close(&own);
      if (b) wakeup_reply_big(a->mgr, a->cid, st, b);
      else   wakeup_reply(a->mgr, a->cid, st >= 400 ? st : 500,
                          "{\"error\":\"server_error\"}");
      break;
    }
    case OB_EVIDENCE_RAW:
    case OB_STILL_RAW: {
      db_handle own;
      db_handle *db = db_worker_open(&own, g_db);
      unsigned char *bytes = NULL; size_t blen = 0;
      char sha[72] = {0}; int st = 200;
      int ev = a->kind == OB_EVIDENCE_RAW;
      char *errj = ev
        ? evidence_raw(db, &a->usr, a->s1, &bytes, &blen, sha, &st)
        : camera_stills_raw(db, &a->usr, a->s1, &bytes, &blen, sha, &st);
      db_worker_close(&own);
      ob_reply_blob(a, errj, st, bytes, blen, sha,
                    ev ? "Evidence" : "Still", ev ? "evidence" : "still",
                    ev ? "bin" : "jpg");
      break;
    }
    case OB_BREACH_VERIFY: {
      db_handle own;
      db_handle *db = db_worker_open(&own, g_db);
      int st = 200;
      char *b = breach_monitors_api(db, &a->tc, "POST", "domains", "verify",
                                    a->body, NULL, 0, &st);
      db_worker_close(&own);
      if (b) wakeup_reply_big(a->mgr, a->cid, st, b);
      else   wakeup_reply(a->mgr, a->cid, st >= 400 ? st : 500,
                          "{\"error\":\"server_error\"}");
      break;
    }
  }
  free(a->body);
  free(a);
  worker_release();
  return NULL;
}

/* Spawn, or fall back to running inline when a thread cannot be created —
 * the same trade every other worker route in this file makes. Returns 1 when
 * the reply is deferred (caller returns), 0 when the caller must serve it. */
static int ob_offload(hs_conn *c, const ob_arg *tmpl) {
  /* Returning 1 means the request is answered or will be, so an owned body
   * is ours to free on the refusal path too. */
  if (!worker_admit()) { free(tmpl->body); reply_busy(c); return 1; }
  ob_arg *a = malloc(sizeof *a);
  if (a) {
    *a = *tmpl;
    a->mgr = c->mgr; a->cid = c->id;
    a->email_verified = auth_email_verified();
    pthread_t th;
    if (worker_spawn(&th, ob_thread, a) == 0) {
      pthread_detach(th);
      return 1;
    }
    free(a);
  }
  worker_release();
  return 0;
}

/* ── /api/status and /api/intel/sources: cached, bounded, off-loop ─────────
 *
 * These two build a fleet-wide snapshot — every registered source joined to an
 * unbounded `GROUP BY source_id` over intel_items — and they were the two
 * worst things on the event loop. Measured 2026-09-11 against a 129 MB
 * database with 16,367 sources (docs/concurrency-plan-2026-09-11.md):
 *
 *     3 concurrent /api/status         20.5 MB each, 24.9 s each,
 *                                      /api/health blocked for 24.8 s
 *     3 concurrent /api/intel/sources  10.1 MB each, 11.7 s each,
 *                                      /api/health blocked for 7.8 s
 *
 * Both clients call /api/status on startup, so two people opening the app at
 * the same time already produced the first line. Three things fix it, and each
 * is useful without the others:
 *
 *   1. A TTL cache (core/respcache.h). The answer changes at SCHEDULER
 *      cadence — item_count moves when a collector stores rows — so
 *      recomputing per request is waste. A hit is a memcpy on the loop and
 *      never spawns a worker. Staleness is disclosed, not hidden: `X-Cache`
 *      and `Age` on every hit.
 *   2. A bounded projection (?limit=, ?offset=, ?summary=1) with the bound
 *      stated in-band. NOT the default: both clients fetch the whole list and
 *      filter it themselves, and the iOS one cannot be rebuilt from this
 *      checkout — flipping the default would silently show a client 200 of
 *      16,367 sources. Opt-in now, default once the clients ask for less.
 *   3. The build itself on a worker. Even cached-cold and bounded, an 8 s
 *      build must not hold the only thread that can answer /api/health.
 *
 * The cache key covers everything that changes the body: route, operator
 * variant, and the window. So an operator's payload is never served to a
 * plain user, and a page is never served as the whole list. */
typedef enum { FLEET_STATUS, FLEET_INTEL_SOURCES } fleet_kind;
#define FLEET_PAGE_MAX 500    /* rows per page unless an operator passes ?all=1 */

typedef struct {
  hs_mgr *mgr; unsigned long cid;
  fleet_kind kind;
  int op;                       /* operator variant (status only)            */
  int limit, offset, summary;   /* the requested window                      */
  char key[64];
} fleet_arg;

/* How long a fleet snapshot may be reused. Deliberately short: this is a
 * dashboard, and the numbers move on collector runs. 10 s collapses the
 * thundering herd of app-start requests without anyone noticing the age. */
static int fleet_ttl(void) {
  int v = jo_env_int("JO_FLEET_CACHE_SEC", 10, 0, INT_MAX);
  return v;                      /* 0 disables the cache */
}

static void fleet_params(hs_req *hm, fleet_arg *fa) {
  char v[32];
  if (hs_get_var(&hm->query, "limit", v, sizeof v) > 0)   fa->limit  = atoi(v);
  if (hs_get_var(&hm->query, "offset", v, sizeof v) > 0)  fa->offset = atoi(v);
  if (hs_get_var(&hm->query, "summary", v, sizeof v) > 0) fa->summary = (v[0] == '1');
  if (fa->limit < 0) fa->limit = 0;
  if (fa->offset < 0) fa->offset = 0;
  /* BOUNDED BY DEFAULT (API-02 / the full-registry dumps). With no ?limit these
   * two routes used to build every registered source — 16,000+ rows, 20 MB, 8 s
   * of worker time — for any signed-in user, and a stated limit was honoured
   * however large. Neither client asks for that any more (they read
   * ?summary=1, /api/sources/search and /api/status/:id). So: no limit, or a
   * limit above FLEET_PAGE_MAX, is a page of FLEET_PAGE_MAX rows with
   * page{limit,offset,total,has_more} saying so. The unbounded form is an
   * operator's, asked for in so many words: ?all=1. fa->op is the operator
   * flag the caller set before this call (opgate_check()==0). */
  { char av[8];
    int all = hs_get_var(&hm->query, "all", av, sizeof av) > 0 && av[0] == '1';
    if (all && fa->op) fa->limit = 0;
    else if (!fa->summary && (fa->limit <= 0 || fa->limit > FLEET_PAGE_MAX))
      fa->limit = FLEET_PAGE_MAX;
  }
  /* Normalise what the builders ignore BEFORE it reaches the cache key. Both
   * views force limit=0 under ?summary=1 and walk the whole catalogue when
   * limit<=0, so offset (and, under summary, limit) cannot change the body —
   * but they changed the KEY, so ?offset=1, ?offset=2 … each missed the cache
   * and paid a full 20 MB / 8 s build: a cache-busting knob on the two most
   * expensive routes in the server. */
  if (fa->summary) fa->limit = 0;
  if (fa->limit <= 0) fa->offset = 0;
  snprintf(fa->key, sizeof fa->key, "%s:%d:%d:%d:%d",
           fa->kind == FLEET_STATUS ? "status" : "intelsrc",
           fa->op, fa->limit, fa->offset, fa->summary);
}

static char *fleet_build(db_handle *db, const fleet_arg *fa) {
  return fa->kind == FLEET_STATUS
    ? statusapi_build_view(db, fa->op, fa->limit, fa->offset, fa->summary)
    : intelapi_intel_sources_view(db, fa->limit, fa->offset, fa->summary);
}

/* A cache hit says so. `Age` is the standard header for exactly this, and
 * X-Cache carries the same number for a human reading curl output — a client
 * must be able to tell a four-second-old fleet snapshot from a live one. */
static void fleet_reply_cached(hs_conn *c, const char *body,
                               long age_ms) {
  /* hs_send, not hs_reply: a cached hit is the LARGE case by definition
   * (that is why it is worth caching), and hs_reply would format 20 MB
   * one byte at a time on this thread — the very stall the cache exists to
   * avoid. Same reasoning as reply_json_bytes(); the extra headers are why
   * this does not just call it. */
  size_t len = strlen(body);
  hs_printf(c,
    "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
    "X-Content-Type-Options: nosniff\r\n"
    "%sAge: %ld\r\nX-Cache: hit; age=%ldms\r\n"
    "Content-Length: %lu\r\n\r\n",
    cors_h(c), age_ms / 1000, age_ms, (unsigned long) len);
  hs_send(c, body, len);
  c->is_resp = 0;
}

static void *fleet_thread(void *vp) {
  fleet_arg *a = vp;
  reqcancel_bind(a->cid);
  db_handle own;
  db_handle *db = db_worker_open(&own, g_db);
  char *body = fleet_build(db, a);
  db_worker_close(&own);
  if (body) {
    respcache_put(a->key, body);
    wakeup_reply_big(a->mgr, a->cid, 200, body);      /* consumes body */
  } else {
    wakeup_reply(a->mgr, a->cid, 500,
                 "{\"error\":\"failed_to_build_fleet_snapshot\"}");
  }
  free(a);
  worker_release();
  return NULL;
}

static void fleet_serve(hs_conn *c, const fleet_arg *tmpl) {
  long age = 0;
  char *hit = respcache_get(tmpl->key, fleet_ttl(), &age);
  if (hit) { fleet_reply_cached(c, hit, age); free(hit); return; }

  if (!worker_admit()) { reply_busy(c); return; }
  fleet_arg *a = malloc(sizeof *a);
  if (a) {
    *a = *tmpl;
    a->mgr = c->mgr; a->cid = c->id;
    pthread_t th;
    if (worker_spawn(&th, fleet_thread, a) == 0) {
      pthread_detach(th);
      return;                  /* reply deferred to HS_EV_WAKEUP */
    }
    free(a);
  }
  worker_release();
  /* Thread spawn failed (rare): build inline rather than drop the request —
   * the old behaviour, stall included, which is the right trade for an
   * allocation failure that should not happen. */
  {
    char *body = fleet_build(g_db, tmpl);
    if (!body) { reply_json(c, 500, "{\"error\":\"failed_to_build_fleet_snapshot\"}"); return; }
    respcache_put(tmpl->key, body);
    reply_json(c, 200, body);
    free(body);
  }
}

/* GET /api/isochrone — GTFS reachability. Seconds of CPU and ~1500 timetable
 * queries on a cache miss (core/isochrone.h), so it runs off-loop on its own
 * DB connection: a transaction belongs to a connection, and more to the point
 * a multi-second query on the shared handle stalls every other request. */
typedef struct {
  hs_mgr *mgr; unsigned long cid; db_handle *db; char qs[1024];
} iso_arg;

static void *iso_thread(void *vp) {
  iso_arg *a = vp;
  reqcancel_bind(a->cid);
  db_handle own;
  db_handle *db = db_worker_open(&own, a->db);
  int status = 200;
  char *body = isochrone_run(db, a->qs, &status);
  db_worker_close(&own);
  wakeup_reply_big(a->mgr, a->cid, status, body);
  free(a);
  worker_release();
  return NULL;
}

/* GET /api/intel/semantic — off the event loop, like suggest. It makes two
 * network calls (GET /v1/models, POST /v1/embeddings) and the embedding
 * server's worker is shared with the backfill pod, whose batches run for up
 * to 120 s; inline, a query queued behind one held the whole HTTP server
 * (measured: /api/health took 7 s during an 8 s embed). Its own connection,
 * for the same reason as iso_thread's. Every route that ranks by the vector
 * index goes through this one job (semsearch_route_fn): a KNN over a large
 * index is a scan, and the ones that embed a query make network calls. */
typedef struct {
  hs_mgr *mgr; unsigned long cid;
  semsearch_route_fn fn;
  char tenant[128], id[600], qs[4096];
  int op;
  int cancellable;   /* a GET: nothing is lost by stopping when the client leaves */
} sem_arg;

static void *sem_thread(void *vp) {
  sem_arg *a = vp;
  if (a->cancellable) reqcancel_bind(a->cid);
  db_handle own;
  db_handle *db = db_worker_open(&own, g_db);
  int st = 500;
  char *body = a->fn(db, a->tenant[0] ? a->tenant : NULL, a->id, a->qs, a->op, &st);
  db_worker_close(&own);
  if (body) wakeup_reply_big(a->mgr, a->cid, st, body);   /* consumes body */
  else      wakeup_reply(a->mgr, a->cid, 500, "{\"error\":\"server_error\"}");
  free(a);
  worker_release();
  return NULL;
}

/* GET /api/audit/verify as a semsearch_route_fn, so sem_spawn runs it. */
static char *audit_verify_route(db_handle *db, const char *tenant,
                                const char *id, const char *qs,
                                int is_operator, int *status) {
  (void)id; (void)qs; (void)is_operator;
  char *body = tenantapi_audit_verify(db, tenant ? tenant : "");
  *status = body ? 200 : 500;
  return body;
}

/* GET /api/admin/models (op 0) and PUT /api/admin/models/:role?model= (op 1)
 * as a semsearch_route_fn. `tenant` carries the operator's user id for the
 * audit row — these routes are platform-wide, there is no tenant. */
static char *models_route(db_handle *db, const char *who, const char *role,
                          const char *qs, int op, int *status) {
  if (op == 0) {
    char *b = modelsapi_list();
    *status = b ? 200 : 500;
    return b;
  }
  char model[256] = {0};
  hs_str q = hs_cstr(qs ? qs : "");
  if (hs_get_var(&q, "model", model, sizeof model) <= 0) model[0] = 0;
  int started = 0;
  char *b = modelsapi_switch(role, model, status, &started);
  if (started) {
    char payload[400];
    cJSON *pj = cJSON_CreateObject();
    cJSON_AddStringToObject(pj, "model", model);
    char *ps = pj ? cJSON_PrintUnformatted(pj) : NULL;
    snprintf(payload, sizeof payload, "%s", ps ? ps : "{}");
    free(ps); cJSON_Delete(pj);
    audit_write(db, "platform", who, "model.switch", role, payload);
  }
  return b;
}

/* ── Inline handlers moved off the event loop (audit of 2026-12-03) ──────────
 * Each of these ran its builder on the loop and each builder scans, counts or
 * sorts a large table (intel_items, fetch_log, entity_mentions,
 * collector_repair, the 110k-row sources table), so one request held every
 * other connection for as long as the query took. They are the same calls,
 * with the same arguments and the same error replies, run by sem_spawn on a
 * worker with its own database handle. The request's query string is parsed
 * here, on the worker, by the same hs_get_var the inline code used. */
static int qv_get(const char *qs, const char *k, char *out, size_t cap) {
  hs_str q = hs_cstr(qs ? qs : "");
  out[0] = 0;
  return hs_get_var(&q, k, out, cap);
}
static int qv_int(const char *qs, const char *k, int dflt) {
  char v[24];
  return qv_get(qs, k, v, sizeof v) > 0 ? atoi(v) : dflt;
}
static char *route_err(int *status, int code, const char *json) {
  *status = code;
  return strdup(json);
}

/* GET /api/db/tables (op 0), /api/db/scheduler (op 1), /api/db/tables/:name
 * (op 2, id = the table). */
static char *dbexplorer_route(db_handle *db, const char *who, const char *id,
                              const char *qs, int op, int *status) {
  (void)who;
  *status = 200;
  if (op == 0) return dbexplorer_tables(db);
  if (op == 1) return dbexplorer_scheduler(db);
  char qv[256], obv[64], odv[8];
  qv_get(qs, "q", qv, sizeof qv);
  qv_get(qs, "orderBy", obv, sizeof obv);
  qv_get(qs, "orderDir", odv, sizeof odv);
  char *b = dbexplorer_table(db, id, qv_int(qs, "limit", 0), qv_int(qs, "offset", 0),
                             qv, obv, odv);
  return b ? b : route_err(status, 400, "{\"error\":\"unknown table\"}");
}

/* GET /api/status/:id (op 0) and GET /api/sources/:id/logs (op 1). */
static char *source_detail_route(db_handle *db, const char *tenant, const char *id,
                                 const char *qs, int op, int *status) {
  (void)tenant;
  *status = 200;
  char *b = op == 0 ? statusapi_one(db, id)
                    : miscapi_source_logs(db, id, qv_int(qs, "limit", 0),
                                          qv_int(qs, "offset", 0));
  return b ? b : route_err(status, 404, "{\"error\":\"Source not found\"}");
}

/* GET /api/entities/stats (id ""), /api/entities/search in its default
 * full-text mode (id "search"), /api/entities/:type/:id/mentions (id =
 * "m" 0x1f type 0x1f entity id). op = the caller is a platform operator. */
static char *entities_route(db_handle *db, const char *tenant, const char *id,
                            const char *qs, int is_operator, int *status) {
  *status = 200;
  const char *t = tenant ? tenant : "";
  if (!id[0]) {
    char *b = entityapi_stats_scoped(db, t, is_operator);
    return b ? b : route_err(status, 500, "{\"error\":\"server_error\"}");
  }
  if (id[0] == 'm' && id[1] == 0x1f) {
    char type[256];
    const char *sep = strchr(id + 2, 0x1f);
    if (!sep) return route_err(status, 500, "{\"error\":\"server_error\"}");
    snprintf(type, sizeof type, "%.*s", (int)(sep - (id + 2)), id + 2);
    char *b = entityapi_mentions_scoped(db, type, sep + 1, qv_int(qs, "limit", 0),
                                        qv_int(qs, "offset", 0), t, is_operator);
    return b ? b : route_err(status, 404, "{\"error\":\"not_found\"}");
  }
  char qv[512], tv[128];
  qv_get(qs, "q", qv, sizeof qv);
  int ht = qv_get(qs, "type", tv, sizeof tv);
  char *q = qv;                       /* trimmed, as the inline code did */
  while (*q == ' ') q++;
  size_t ql = strlen(q);
  while (ql && q[ql - 1] == ' ') q[--ql] = 0;
  char *b = entityapi_search_scoped(db, q, ht > 0 ? tv : NULL, qv_int(qs, "limit", 0),
                                    qv_int(qs, "offset", 0), t, is_operator);
  return b ? b : route_err(status, 500, "{\"error\":\"search_failed\"}");
}

/* GET /api/entities/merge-review?status=&limit=&offset= as a
 * semsearch_route_fn. A platform operator sees every pair (tenant NULL);
 * a member its workspace's view (merge_review_list). */
static char *merge_review_list_route(db_handle *db, const char *tenant,
                                     const char *id, const char *qs, int op,
                                     int *status) {
  (void)id;
  char sv[16] = {0}, lv[16] = {0}, ov[16] = {0};
  int hs = qv_get(qs, "status", sv, sizeof sv);
  int hl = qv_get(qs, "limit", lv, sizeof lv);
  int ho = qv_get(qs, "offset", ov, sizeof ov);
  const char *st = hs > 0 && sv[0] ? sv : NULL;
  if (st && strcmp(st, "pending") && strcmp(st, "approved") &&
      strcmp(st, "rejected"))
    return route_err(status, 400, "{\"error\":\"bad_status\",\"detail\":"
                     "\"status is pending, approved or rejected\"}");
  char *b = merge_review_list(db, st, op ? NULL : (tenant ? tenant : ""),
                              hl > 0 ? atoi(lv) : 0, ho > 0 ? atoi(ov) : 0);
  if (!b) return route_err(status, 500, "{\"error\":\"server_error\"}");
  *status = 200;
  return b;
}

/* POST /api/entities/merge-review/approve (op 0) and .../reject (op 1) as a
 * semsearch_route_fn: an approve runs es_union_entities(), which re-points
 * every mention and edge of the loser, so it is not an event-loop job. `id`
 * is "<entity_a>\x1f<entity_b>", `tenant` the deciding operator's user id
 * (decided_by; an operator sees every pair, so the visibility tenant is NULL).
 * merge_review_* codes: 0 -> 200, -1 -> 404, -2 -> 409, -3 -> 409 with the
 * reason, -4 -> 500. */
static char *merge_review_route(db_handle *db, const char *who, const char *id,
                                const char *qs, int op, int *status) {
  (void)qs;
  char a[300] = {0}, b[300] = {0};
  const char *sep = strchr(id, '\x1f');
  if (!sep || (size_t)(sep - id) >= sizeof a || strlen(sep + 1) >= sizeof b)
    return route_err(status, 400, "{\"error\":\"entity_a_and_entity_b_required\"}");
  memcpy(a, id, (size_t)(sep - id));
  snprintf(b, sizeof b, "%s", sep + 1);
  char err[256] = {0};
  int rc = op == 0 ? merge_review_approve(db, a, b, who ? who : "", NULL, err, sizeof err)
                   : merge_review_reject(db, a, b, who ? who : "", NULL);
  cJSON *o = cJSON_CreateObject();
  switch (rc) {
  case 0:
    *status = 200;
    cJSON_AddBoolToObject(o, "ok", 1);
    cJSON_AddStringToObject(o, "entity_a", a);
    cJSON_AddStringToObject(o, "entity_b", b);
    cJSON_AddStringToObject(o, "status", op == 0 ? "approved" : "rejected");
    { cJSON *pl = cJSON_CreateObject();
      cJSON_AddStringToObject(pl, "entity_a", a);
      cJSON_AddStringToObject(pl, "entity_b", b);
      char *pj = cJSON_PrintUnformatted(pl);
      cJSON_Delete(pl);
      audit_write(db, "platform", who, op == 0 ? "entity.merge.approve"
                                               : "entity.merge.reject", a, pj);
      free(pj); }
    break;
  case -1: *status = 404; cJSON_AddStringToObject(o, "error", "not_found"); break;
  case -2: *status = 409; cJSON_AddStringToObject(o, "error", "not_pending"); break;
  case -3: *status = 409;
    cJSON_AddStringToObject(o, "error", err[0] ? err : "merge_refused"); break;
  default: *status = 500; cJSON_AddStringToObject(o, "error", "database_error"); break;
  }
  char *s = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return s ? s : route_err(status, 500, "{\"error\":\"server_error\"}");
}

/* GET /api/follow/recent?limit=&before= — collector run history, newest
 * first, from fetch_log (the scheduler writes one row per run). It answered a
 * permanent 501 ("collector-tap history is not supported"): the per-REQUEST
 * tap ring of the Node server does not exist here, but every run is recorded,
 * so the history a follow panel seeds from is real at RUN granularity, and the
 * envelope says that is what it is. Events carry the FollowEvent keys the
 * clients decode; per-request fields (method, url, status) are null because
 * they were never recorded, not because they were empty. Paged: `limit`
 * (default 500, at most 5000) and `before` = the oldest event_id seen;
 * `has_more` says whether older runs exist. */
static char *follow_recent_route(db_handle *db, const char *tenant, const char *id,
                                 const char *qs, int op, int *status) {
  (void)tenant; (void)id; (void)op;
  int lim = qv_int(qs, "limit", 500);
  if (lim <= 0) lim = 500;
  if (lim > 5000) lim = 5000;
  long long before = 0;
  { char bv[32] = {0};
    if (qv_get(qs, "before", bv, sizeof bv) > 0) {
      const char *bp = strncmp(bv, "fetch_log:", 10) == 0 ? bv + 10 : bv;
      before = atoll(bp);
    } }
  sqlite3_stmt *s = NULL;
  if (sqlite3_prepare_v2(db->h,
        "SELECT id, source_id, timestamp, status, records_fetched, duration_ms,"
        "       error FROM fetch_log WHERE (?1 <= 0 OR id < ?1)"
        " ORDER BY id DESC LIMIT ?2", -1, &s, NULL) != SQLITE_OK)
    return route_err(status, 500, "{\"error\":\"fetch_log_unreadable\"}");
  sqlite3_bind_int64(s, 1, before);
  sqlite3_bind_int(s, 2, lim + 1);              /* one more: is there an older page */
  cJSON *o = cJSON_CreateObject();
  cJSON *ev = cJSON_CreateArray();
  int n = 0, more = 0;
  long long oldest = 0;
  while (sqlite3_step(s) == SQLITE_ROW) {
    if (n == lim) { more = 1; break; }
    long long fid = sqlite3_column_int64(s, 0);
    const char *src = (const char *)sqlite3_column_text(s, 1);
    const char *ts  = (const char *)sqlite3_column_text(s, 2);
    const char *stv = (const char *)sqlite3_column_text(s, 3);
    const char *err = (const char *)sqlite3_column_text(s, 6);
    cJSON *e = cJSON_CreateObject();
    char eid[40]; snprintf(eid, sizeof eid, "fetch_log:%lld", fid);
    cJSON_AddStringToObject(e, "event_id", eid);
    cJSON_AddStringToObject(e, "phase",
      stv && !strcmp(stv, "ok") ? "response" : "error");
    cJSON_AddStringToObject(e, "run_status", stv ? stv : "unknown");
    cJSON_AddNullToObject(e, "method");
    cJSON_AddNullToObject(e, "url");
    cJSON_AddNullToObject(e, "status");
    cJSON_AddStringToObject(e, "collector", src ? src : "");
    cJSON_AddNumberToObject(e, "record_count", sqlite3_column_int(s, 4));
    if (sqlite3_column_type(s, 5) == SQLITE_NULL) cJSON_AddNullToObject(e, "duration_ms");
    else cJSON_AddNumberToObject(e, "duration_ms", sqlite3_column_double(s, 5));
    if (err && *err) cJSON_AddStringToObject(e, "error", err);
    /* fetch_log.timestamp is datetime('now'): UTC, "YYYY-MM-DD HH:MM:SS". */
    if (ts && strlen(ts) == 19 && ts[10] == ' ') {
      char iso[24]; snprintf(iso, sizeof iso, "%.10sT%sZ", ts, ts + 11);
      cJSON_AddStringToObject(e, "timestamp", iso);
    } else if (ts) cJSON_AddStringToObject(e, "timestamp", ts);
    else cJSON_AddNullToObject(e, "timestamp");
    cJSON_AddItemToArray(ev, e);
    oldest = fid; n++;
  }
  sqlite3_finalize(s);
  cJSON_AddNumberToObject(o, "count", n);
  cJSON_AddStringToObject(o, "granularity", "run");
  cJSON_AddStringToObject(o, "note", "one event per collector run (fetch_log); "
    "per-request traffic is not recorded, so method/url/status are null");
  cJSON_AddNumberToObject(o, "limit", lim);
  cJSON_AddBoolToObject(o, "has_more", more);
  if (more) {
    char nb[40]; snprintf(nb, sizeof nb, "fetch_log:%lld", oldest);
    cJSON_AddStringToObject(o, "next_before", nb);
  }
  cJSON_AddItemToObject(o, "events", ev);
  char *js = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  *status = js ? 200 : 500;
  return js ? js : route_err(status, 500, "{\"error\":\"server_error\"}");
}

/* GET /api/vocab (op 0), GET /api/camera-stills/capabilities (op 1),
 * GET /api/evidence/verify (op 2), POST /api/evidence/gc (op 3, audited under
 * the operator id carried in `tenant`), GET /api/admin/translate/backfill
 * (op 4), GET /api/data/cameras/discovery-feed (op 5). */
static char *misc_scan_route(db_handle *db, const char *tenant, const char *id,
                             const char *qs, int op, int *status) {
  (void)id;
  *status = 200;
  char *b = NULL;
  if (op == 0) {
    char rv[8];
    b = vocabapi_get(db, tenant ? tenant : "",
                     qv_get(qs, "refresh", rv, sizeof rv) > 0 && rv[0] == '1');
  } else if (op == 1) b = camera_stills_capabilities(db);
  else if (op == 2)   b = evidence_verify(db);
  else if (op == 3) {
    b = evidence_gc(db);
    if (b) audit_write(db, "platform", tenant, "evidence.gc.run", NULL, b);
  } else if (op == 4) b = translate_backfill_status(db);
  else if (op == 6) {
    /* POST /api/admin/translate/backfill: probes the model first, which
     * waited out its timeout ON the loop (5 s) when the model was down. */
    b = translate_backfill_start(db, qv_int(qs, "max_items", 0), status);
    if (!b) return route_err(status, 500, "{\"error\":\"server_error\"}");
    return b;
  } else {
    char cv[1024], chv[256];
    int hc = qv_get(qs, "cursor", cv, sizeof cv);
    int hh = qv_get(qs, "channel", chv, sizeof chv);
    b = camera_discovery_feed(db, qv_int(qs, "limit", 500), hc > 0 ? cv : NULL,
                              hh > 0 ? chv : NULL);
    if (!b) return route_err(status, 500, "{\"error\":\"Failed to load discovery feed\"}");
  }
  return b ? b : route_err(status, 500, "{\"error\":\"server_error\"}");
}

/* /api/admin/maintenance: the digest (op 0), one digest list (op 1, id = its
 * name), one source's pipeline detail (op 2, id = the source), and that
 * source's fetch_log / anomalies / repairs lists (op 3 / 4 / 5). */
static char *maintenance_route(db_handle *db, const char *tenant, const char *id,
                               const char *qs, int op, int *status) {
  (void)tenant;
  *status = 200;
  int hours = qv_int(qs, "hours", 24);
  int lim = qv_int(qs, "limit", 0), off = qv_int(qs, "offset", 0);
  if (op == 0) {
    char *b = maintenance_digest(db, hours);
    return b ? b : route_err(status, 500, "{\"error\":\"server_error\"}");
  }
  if (op == 2) {
    char *b = maintenance_source_detail(db, id);
    return b ? b : route_err(status, 404, "{\"error\":\"source_not_found\"}");
  }
  static const char *const SUB[] = { "fetch_log", "anomalies", "repairs" };
  char *b = op == 1 ? maintenance_list(db, id, NULL, hours, lim, off, status)
                    : maintenance_list(db, SUB[op - 3], id, 0, lim, off, status);
  return b ? b : route_err(status, 500, "{\"error\":\"server_error\"}");
}

/* Three heavy builders that ran ON the event loop, so one request held every
 * other connection, /api/health included (probed 2026-11-07): GET /api/layers
 * (31 s, an O(n^2) scan since fixed — still a 61,527-row build), GET
 * /api/sources (48.6 MB, 0.67 s, 8 concurrent held /api/health 5.2 s) and GET
 * /api/layers/:id/geojson (up to 50,000 features, 23 MB). They run through
 * sem_spawn's worker like every other heavy read now. */
/* GET /api/layers took 50.7 s of CPU and returned 10.6 MB (audit 2026-12-12):
 * a GROUP BY over every geocoded row, rebuilt on every request, so a client
 * with a 60 s timeout saw a hang. The listing changes only as rows land, so it
 * is CACHED for JO_LAYERS_CACHE_SEC (default 300) and rebuilt single-flight:
 * while one worker builds, a caller with an older copy gets that copy, and a
 * caller with none waits for the build rather than starting another 50 s one.
 * Invalidation: the TTL, and a platform operator's ?refresh=1.
 *
 * In-band (rule 1, what we display is what we obtained): every layer object
 * carries `counts_as_of`, the time its record counts were measured, so a
 * cached listing never passes for a fresh count. */
static struct {
  pthread_mutex_t mu;
  pthread_cond_t cv;
  char *body;                    /* the last good listing, or NULL */
  time_t built;
  int building;
} g_layers = { PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, NULL, 0, 0 };

static char *layers_build_stamped(db_handle *db) {
  char *raw = miscapi_list_layers(db);
  if (!raw) return NULL;
  cJSON *arr = cJSON_Parse(raw);
  if (!cJSON_IsArray(arr)) { cJSON_Delete(arr); return raw; }
  char ts[40]; jo_iso_now(ts, sizeof ts);
  cJSON *l;
  cJSON_ArrayForEach(l, arr)
    if (cJSON_IsObject(l)) cJSON_AddStringToObject(l, "counts_as_of", ts);
  char *out = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  if (!out) return raw;
  free(raw);
  return out;
}

/* The cached listing is the SHARED corpus only (miscapi.h, TENANCY); the
 * caller's own part is added per request by miscapi_layers_overlay: 1 = the
 * caller's listing, 0 = no row of its own (the shared listing as is), -1 = the
 * listing could not be rebuilt (500, never the shared counts passed off as the
 * caller's). Takes ownership of `base`. */
static char *layers_for_tenant(db_handle *db, const char *tenant, char *base,
                               int *status) {
  if (!base) {
    *status = 500;
    return strdup("{\"error\":\"Failed to list layers\"}");
  }
  char *mine = NULL;
  int ov = (tenant && *tenant) ? miscapi_layers_overlay(db, tenant, base, NULL, &mine) : 0;
  if (ov == 1 && mine) { free(base); *status = 200; return mine; }
  if (ov == 0) { *status = 200; return base; }
  free(mine);
  free(base);
  *status = 500;
  return strdup("{\"error\":\"Failed to list layers\","
                "\"detail\":\"the workspace's own layer counts could not be added\"}");
}

static char *layers_list_route(db_handle *db, const char *tenant, const char *id,
                               const char *qs, int op, int *status) {
  (void)id;
  long ttl = jo_env_int("JO_LAYERS_CACHE_SEC", 300, 0, 86400);
  char rv[8] = {0};
  int refresh = op && qv_get(qs, "refresh", rv, sizeof rv) > 0 && rv[0] == '1';
  time_t now = time(NULL);
  char *b = NULL;
  pthread_mutex_lock(&g_layers.mu);
  for (;;) {
    int fresh = g_layers.body && !refresh && ttl > 0 && now - g_layers.built < ttl;
    if (fresh || (g_layers.building && g_layers.body)) {
      b = strdup(g_layers.body);            /* fresh, or stale while rebuilding */
      pthread_mutex_unlock(&g_layers.mu);
      return layers_for_tenant(db, tenant, b, status);
    }
    if (!g_layers.building) break;
    pthread_cond_wait(&g_layers.cv, &g_layers.mu);   /* first build: wait for it */
    refresh = 0;
  }
  g_layers.building = 1;
  pthread_mutex_unlock(&g_layers.mu);

  b = layers_build_stamped(db);

  pthread_mutex_lock(&g_layers.mu);
  if (b) {
    char *keep = strdup(b);
    if (keep) { free(g_layers.body); g_layers.body = keep; g_layers.built = time(NULL); }
  }
  g_layers.building = 0;
  pthread_cond_broadcast(&g_layers.cv);
  pthread_mutex_unlock(&g_layers.mu);
  return layers_for_tenant(db, tenant, b, status);
}

/* GET /api/sources/categories (5.0 s cold, on the loop) and GET
 * /api/admin/ffmpeg/capabilities (2.5 s: it runs the tools) as
 * semsearch_route_fns, so sem_spawn takes them off the event loop. */
static char *categories_route(db_handle *db, const char *tenant, const char *id,
                              const char *qs, int op, int *status) {
  (void)tenant; (void)id; (void)qs; (void)op;
  char *b = sourceindexapi_categories(db);
  *status = b ? 200 : 500;
  return b ? b : strdup("{\"error\":\"server_error\"}");
}
static char *ffmpeg_caps_route(db_handle *db, const char *tenant, const char *id,
                               const char *qs, int op, int *status) {
  (void)db; (void)tenant; (void)id; (void)qs; (void)op;
  char *b = ffmpeg_capabilities();
  *status = b ? 200 : 500;
  return b ? b : strdup("{\"error\":\"server_error\"}");
}
static char *sources_list_route(db_handle *db, const char *tenant, const char *id,
                                const char *qs, int op, int *status) {
  (void)tenant; (void)id; (void)qs; (void)op;
  /* Bounded by default (FLEET_PAGE_MAX rows, page{} in-band — rule 2); the
   * bare full array is a platform operator's, asked for with ?all=1. */
  char lv[16] = {0}, ov[16] = {0}, av[8] = {0};
  hs_str q = hs_nstr(qs ? qs : "", qs ? strlen(qs) : 0);
  int hl = hs_get_var(&q, "limit", lv, sizeof lv);
  int ho = hs_get_var(&q, "offset", ov, sizeof ov);
  int all = op && hs_get_var(&q, "all", av, sizeof av) > 0 && av[0] == '1';
  int lim = hl > 0 ? atoi(lv) : 0;
  if (lim <= 0 || lim > FLEET_PAGE_MAX) lim = FLEET_PAGE_MAX;
  char *b = all ? api_sources_list(db)
                : api_sources_list_page(db, lim, ho > 0 ? atoi(ov) : 0);
  *status = b ? 200 : 500;
  return b ? b : strdup("{\"error\":\"Failed to list sources\"}");
}
/* GET /api/layers/:id/geojson as a semsearch_route_fn (see sem_spawn). */
static char *layer_geojson_route(db_handle *db, const char *tenant, const char *id,
                                 const char *qs, int is_operator, int *status) {
  (void)is_operator;
  hs_str q = hs_nstr(qs, strlen(qs));
  int lim = 0, off = 0;
  char v[32] = {0};
  if (hs_get_var(&q, "limit", v, sizeof v) > 0) lim = atoi(v);
  v[0] = 0;
  if (hs_get_var(&q, "offset", v, sizeof v) > 0) off = atoi(v);
  /* ?fuse=0: the stored rows one by one (an entity layer is otherwise served
   * one feature per entity — core/entity_fusion.h). */
  int fuse = 1;
  v[0] = 0;
  if (hs_get_var(&q, "fuse", v, sizeof v) > 0 && (v[0] == '0' || v[0] == 'f')) fuse = 0;
  /* ?window=<seconds>: the time window (0 = every stored record); absent =
   * the layer's declared default (core/layers.def LAYER_WINDOW). */
  long win = -1;
  v[0] = 0;
  if (hs_get_var(&q, "window", v, sizeof v) > 0) {
    char *end = NULL;
    long w = strtol(v, &end, 10);
    if (end && end != v && *end == 0 && w >= 0) win = w;
  }
  /* The caller's own rows plus the shared corpus, never another tenant's. */
  char *body = dataapi_layer_fc_win(db, id, tenant, lim, off, fuse, win);
  if (!body) {
    *status = 404;
    return strdup("{\"error\":\"Layer not found\"}");
  }
  *status = 200;
  return body;
}

/* GET /api/transit* as a semsearch_route_fn: `id` is the path after
 * /api/transit, `qs` the query. Off the event loop (API-07).
 *
 * transitapi() reports every failure as a body, never a status:
 * {"error":"station not found"}, "trip not found", "bad tripId …", "internal".
 * Sent as HTTP 200 those read as SUCCESS, and the web client's station and
 * vehicle popups dereferenced `data.station` on them and took the whole app
 * down (audit 2026-11-07). A body that is an error object and nothing else
 * gets the status it describes; unported routes keep their 501. Only a body
 * that can BE an error object is parsed: every one transitapi() writes is a
 * few dozen bytes, while a successful timetable or feed body runs to
 * megabytes. */
static char *transit_route(db_handle *db, const char *tenant, const char *id,
                           const char *qs, int is_operator, int *status) {
  (void)tenant; (void)is_operator;
  char tq[512];
  snprintf(tq, sizeof tq, "%s", qs ? qs : "");
  char *body = transitapi(db, id, tq);
  if (!body) { *status = 404; return strdup("{\"error\":\"not_found\"}"); }
  int code = 200;
  cJSON *ej = (strnlen(body, 4096) < 4096 && strstr(body, "\"error\""))
              ? cJSON_Parse(body) : NULL;
  const cJSON *ev = ej ? cJSON_GetObjectItem(ej, "error") : NULL;
  if (cJSON_IsString(ev) && ev->valuestring) {
    const char *m = ev->valuestring;
    size_t ml = strlen(m);
    code = !strcmp(m, "not_implemented") ? 501
         : !strcmp(m, "internal")         ? 500
         : (ml >= 9 && !strcmp(m + ml - 9, "not found")) ? 404
         : (cJSON_GetArraySize(ej) == 1)  ? 400 : 200;
  }
  cJSON_Delete(ej);
  *status = code;
  return body;
}

/* POST /api/docmeta and POST /api/uploads/:id/commit, off-loop (API-07).
 * docmeta sniffs and parses up to a 2.5 MiB document; commit assembles up to
 * JO_UPLOAD_MAX_BYTES, hashes it, extracts and writes custody evidence. Both
 * need the request body past this handler's return, so each carries its own
 * copy, and commit runs on its OWN connection (a transaction belongs to a
 * connection; see srcrun_thread). */
typedef struct {
  hs_mgr *mgr; unsigned long cid;
  char *body; size_t len; char fn[256]; int has_fn; char ct[192];
} dm_arg;
static void *dm_thread(void *vp) {
  dm_arg *a = vp;
  char *m = docmeta_extract(a->body, a->len, a->has_fn ? a->fn : NULL,
                            a->ct[0] ? a->ct : NULL);
  if (!m) {
    wakeup_reply(a->mgr, a->cid, 500, "{\"error\":\"server_error\"}");
  } else {
    size_t need = strlen(m) + 16;
    char *out = malloc(need);
    if (!out) {
      free(m);
      wakeup_reply(a->mgr, a->cid, 500, "{\"error\":\"server_error\"}");
    } else {
      snprintf(out, need, "{\"data\":%s}", m);
      free(m);
      wakeup_reply_big(a->mgr, a->cid, 200, out);          /* consumes out */
    }
  }
  free(a->body); free(a);
  worker_release();
  return NULL;
}
typedef struct {
  hs_mgr *mgr; unsigned long cid;
  tenant_ctx tc; char meth[12], uid[128], act[32], qs[256];
  char *body; size_t len;
} upl_arg;
static void *upl_thread(void *vp) {
  upl_arg *a = vp;
  db_handle own;
  db_handle *db = db_worker_open(&own, g_db);
  int st = 200;
  char *body = uploadapi(db, &a->tc, a->meth, a->uid, a->act, a->qs,
                         a->body, a->len, &st);
  db_worker_close(&own);
  if (!body && st == 204) wakeup_reply(a->mgr, a->cid, 204, "");
  else if (!body) wakeup_reply(a->mgr, a->cid, st, "{\"error\":\"server_error\"}");
  else wakeup_reply_big(a->mgr, a->cid, st, body);         /* consumes body */
  free(a->body); free(a);
  worker_release();
  return NULL;
}

/* /api/alerts requests that reach the network: saving a rule resolves every
 * webhook host, and the test action delivers to each channel (a webhook has 15 s,
 * SMTP 30 s). On the event loop one unresponsive webhook held every client. */
typedef struct {
  hs_mgr *mgr; unsigned long cid;
  char tenant[64], user[64], meth[12], aid[128], act[32];
  char *body;
} alr_arg;
static void *alr_thread(void *vp) {
  alr_arg *a = vp;
  db_handle own;
  db_handle *db = db_worker_open(&own, g_db);
  int st = 200;
  char *body = alertsapi(db, a->tenant, a->user, a->meth, a->aid, a->act,
                         a->body, 0, NULL, &st);
  db_worker_close(&own);
  if (!body && st == 204) wakeup_reply(a->mgr, a->cid, 204, "");
  else if (!body) wakeup_reply(a->mgr, a->cid, st, "{\"error\":\"server_error\"}");
  else wakeup_reply_big(a->mgr, a->cid, st, body);         /* consumes body */
  free(a->body); free(a);
  worker_release();
  return NULL;
}
/* 1 = this alerts request does network work and belongs on a worker. */
static int alerts_needs_worker(const char *meth, const char *act) {
  if (!strcmp(meth, "POST")) return !act[0] || !strcmp(act, "test");
  return !strcmp(meth, "PATCH") && !act[0];
}

/* Run `fn` on a worker; always replies (now, or deferred to HS_EV_WAKEUP). */
static void sem_spawn(hs_conn *c, hs_req *hm,
                      semsearch_route_fn fn, const char *tenant, const char *id,
                      int op) {
  if (hm->query.len >= sizeof ((sem_arg *)0)->qs) {
    reply_json(c, 414, "{\"error\":\"query_string_too_long\"}"); return; }
  if (!worker_admit()) { reply_busy(c); return; }
  sem_arg *sa = calloc(1, sizeof *sa);
  if (sa) {
    sa->mgr = c->mgr; sa->cid = c->id; sa->fn = fn; sa->op = op;
    sa->cancellable = hm->method.len == 3 && memcmp(hm->method.buf, "GET", 3) == 0;
    snprintf(sa->tenant, sizeof sa->tenant, "%s", tenant ? tenant : "");
    snprintf(sa->id, sizeof sa->id, "%s", id ? id : "");
    memcpy(sa->qs, hm->query.buf, hm->query.len);
    pthread_t th;
    if (worker_spawn(&th, sem_thread, sa) == 0) {
      pthread_detach(th);
      return;          /* reply deferred to HS_EV_WAKEUP — loop stays free */
    }
    free(sa);
  }
  worker_release();
  /* No thread (allocation failure): refuse rather than run a network call
   * or an index scan on the event loop, which is the stall this moved off. */
  reply_busy(c);
}

/* POST /api/alerts/preview for a semantic rule: sem_spawn's job, but the
 * predicate arrives in the BODY, so it carries its own copy. */
typedef struct {
  hs_mgr *mgr; unsigned long cid;
  char tenant[128]; char *pj, *since;
} apv_arg;
static void *apv_thread(void *vp) {
  apv_arg *a = vp;
  reqcancel_bind(a->cid);        /* a preview: evaluates, stores nothing */
  db_handle own;
  db_handle *db = db_worker_open(&own, g_db);
  int st = 500;
  char *body = alert_eval_preview(db, a->tenant, a->pj, a->since, &st);
  db_worker_close(&own);
  if (body) wakeup_reply_big(a->mgr, a->cid, st, body);
  else      wakeup_reply(a->mgr, a->cid, 500, "{\"error\":\"server_error\"}");
  free(a->pj); free(a->since); free(a);
  worker_release();
  return NULL;
}
static void apv_spawn(hs_conn *c, const char *tenant,
                      const char *pj, const char *since) {
  if (!worker_admit()) { reply_busy(c); return; }
  apv_arg *a = calloc(1, sizeof *a);
  if (a) {
    a->mgr = c->mgr; a->cid = c->id;
    snprintf(a->tenant, sizeof a->tenant, "%s", tenant ? tenant : "");
    a->pj = pj ? strdup(pj) : NULL;
    a->since = since ? strdup(since) : NULL;
    pthread_t th;
    if (worker_spawn(&th, apv_thread, a) == 0) { pthread_detach(th); return; }
    free(a->pj); free(a->since); free(a);
  }
  worker_release();
  reply_busy(c);
}

typedef struct {
  hs_mgr *mgr; unsigned long cid; char *q;
  char tenant[64];        /* "" = no workspace resolved: no history arm */
  int expand;             /* ?expand=1: also ask the LLM (core/suggest.h) */
} suggest_arg;
static void *suggest_thread(void *vp) {
  suggest_arg *a = vp;
  /* Typeahead is the request most often abandoned: every further keystroke
   * aborts the one before it, and an abandoned one used to hold its place in
   * the suggest model's queue all the same. */
  reqcancel_bind(a->cid);
  /* Its own connection: the retrieval arm reads history and the router's
   * index, and the response cache writes (core/llmcache.h). */
  db_handle own;
  db_handle *db = db_worker_open(&own, g_db);
  char *body = searchapi_suggest_ex(db, a->tenant, a->q, a->expand);
  db_worker_close(&own);                             /* blocks on suggest worker */
  wakeup_reply(a->mgr, a->cid, 200, body ? body : "{\"suggestions\":[]}");
  free(body); free(a->q); free(a);
  worker_release();
  return NULL;
}

/* POST /api/intel/sources/:id/run — the collector runs on a detached thread and
 * the reply is delivered through HS_EV_WAKEUP, so the response contract is
 * unchanged while the event loop stays free. Running it inline froze the entire
 * server for the collector's duration (minutes, for a tiled Overpass source):
 * no /api/health, and every open SSE stream stalled because HS_EV_POLL could
 * not fire. */
typedef struct {
  hs_mgr *mgr; unsigned long cid;
  db_handle *db; const source_def *d; char id[128];
  char entity[520];              /* "" = none (a scheduled source) */
  char tenant[64];               /* the caller's workspace, for an entity run */
} srcrun_arg;

/* An ENTITY run writes the shared corpus exactly as a search's pivot does, so
 * its rows are attributed to the caller's workspace (core/intel_attr.h) on the
 * run's own connection. A scheduled-source run (no entity) is the shared
 * corpus and is never attributed. Fails closed: 0 = bound or nothing to bind;
 * -1 = the run must not store (no own connection, or the bind failed). */
static int srcrun_attr_bind(db_handle *db, db_handle *shared, const char *entity,
                            const char *tenant) {
  if (!entity || !*entity || !intel_attr_is_workspace(tenant)) return 0;
  if (db == shared) return -1;
  return intel_attr_bind(db, tenant) < 0 ? -1 : 0;
}

/* A run that a missing credential stops is GATED, and the /run reply must say
 * so. It used to answer 200 {"ran":true,"ingested":0}: byte-identical to a
 * source that ran, asked and found nothing (audit 2026-12-12, SHODAN_HOST_BY_IP
 * with no key), while the CLI said not_configured. The engine itself stores a
 * collector-status-notice and returns 0 (_credential_notice.inc), which is the
 * right thing for the scheduler and invisible here.
 *
 * run_gate_before(): an hpengine row whose key_env is unset is gated before
 * anything runs (hpengine would refuse it the same way: no request is spent).
 * The /run route has no workspace, so the key is the environment's. */
static const char *run_gate_before(const source_def *d) {
  const hp_source *h = d ? hp_source_get(d->id) : NULL;
  if (!h || !h->key_env || !*h->key_env) return NULL;
  const char *k = jo_getenv(h->key_env);
  return (k && *k) ? NULL : h->key_env;
}

/* The gated reply: not a failure (500) and not a result (ran:true,
 * ingested:0). `ran` says whether the collector was entered at all. */
static char *run_gated_json(const char *id, const char *need, int ran) {
  cJSON *r = cJSON_CreateObject();
  cJSON_AddBoolToObject(r, "ran", ran);
  cJSON_AddStringToObject(r, "source_id", id);
  cJSON_AddStringToObject(r, "state", "gated");
  cJSON_AddStringToObject(r, "outcome", "not_obtained");
  cJSON *n = cJSON_AddArrayToObject(r, "needs_credential");
  cJSON_AddItemToArray(n, cJSON_CreateString(need));
  cJSON_AddStringToObject(r, "detail", "a required credential is not "
    "configured, so nothing was fetched; this is not an empty result");
  char *s = cJSON_PrintUnformatted(r);
  cJSON_Delete(r);
  return s;
}

static void *srcrun_thread(void *vp) {
  srcrun_arg *a = vp;
  /* Its OWN connection, like iso_thread above and the scheduler pool.
   *
   * This ran the collector on `a->db`, which is g_db — the handle the event
   * loop is serving every other request on. A collector run reaches
   * core/intel.c emit(), and emit() wraps each item in an explicit
   * BEGIN/COMMIT. SQLite serialises ACCESS to a shared handle but not
   * TRANSACTIONS: a BEGIN issued here lands inside whatever transaction an
   * event-loop handler (an upload, a tenant write) already opened on the same
   * connection, so this thread's COMMIT publishes their half-finished write
   * and their ROLLBACK discards the rows this collector just ingested. That is
   * the exact hazard the pipeline and isochrone paths were converted away
   * from; this endpoint and the camera fan-out below were simply missed. */
  db_handle own;
  db_handle *db = db_worker_open(&own, a->db);
  if (srcrun_attr_bind(db, a->db, a->entity, a->tenant) < 0) {
    db_worker_close(&own);
    run_end(a->id);
    wakeup_reply(a->mgr, a->cid, 503,
                 "{\"ran\":false,\"error\":\"attribution_unavailable\","
                 "\"detail\":\"the records this entity run would store could "
                 "not be attributed to your workspace, so nothing was run\"}");
    free(a);
    worker_release();
    return NULL;
  }
  uint64_t t0 = hs_millis();
  long long before = si_count(db, a->id);
  long long fbefore = si_count_findings(db, a->id);
  http_credential_refusal_reset();
  int rc = scheduler_run_source(db, a->d, a->entity[0] ? a->entity : NULL);
  /* Read on THIS thread, the one the run's requests were refused on. */
  const char *refused_for = http_credential_refusal();
  long long delta = si_count(db, a->id) - before;
  if (delta < 0) delta = 0;
  int found = si_count_findings(db, a->id) > fbefore;
  db_worker_close(&own);
  run_end(a->id);
  if (rc >= 0 && refused_for && !found) {
    char *gj = run_gated_json(a->id, refused_for, 1);
    wakeup_reply(a->mgr, a->cid, 200,
                 gj ? gj : "{\"ran\":true,\"state\":\"gated\"}");
    free(gj);
    free(a);
    worker_release();
    return NULL;
  }

  /* The THREADED half of the same /run reply the inline fallback below builds
   * with cJSON. It was left on snprintf with an `%.80s`, which is the quiet
   * version of the bug: a->id holds up to 127 bytes (the handler refuses
   * anything longer rather than truncating it — see the note by
   * "source_id_too_long"), so an id past 80 characters would be answered with
   * a reply naming a DIFFERENT source than the one that was run. It also
   * re-opened the quote injection this file closed for the other three
   * replies, since a path segment arrives URL-DECODED and may contain a `"`.
   * Both are gone the same way: cJSON sizes itself and escapes. */
  cJSON *r = cJSON_CreateObject();
  cJSON_AddBoolToObject(r, "ran", rc >= 0);
  cJSON_AddStringToObject(r, "source_id", a->id);
  if (rc < 0) {
    cJSON_AddStringToObject(r, "error", "collector_run_failed");
  } else {
    cJSON_AddNumberToObject(r, "ingested", (double)delta);
    cJSON_AddNumberToObject(r, "duration_ms", (double)(hs_millis() - t0));
    cJSON_AddNullToObject(r, "kind");
    cJSON_AddNullToObject(r, "meta");
  }
  char *rj = cJSON_PrintUnformatted(r);
  cJSON_Delete(r);
  wakeup_reply(a->mgr, a->cid, rc < 0 ? 500 : 200,
               rj ? rj : "{\"ran\":false,\"error\":\"internal\"}");
  free(rj);
  free(a);
  worker_release();
  return NULL;
}

/* THE CLIENT'S ADDRESS, for per-IP limits and audit rows: the socket's peer,
 * or — only when that peer is a proxy named in $JO_TRUSTED_PROXIES — the first
 * untrusted address in X-Forwarded-For, read from the right (core/clientip.h).
 * Every X-Forwarded-For header is joined, because a client can send its own
 * and a proxy appends another; the rightmost entries are the ones a proxy
 * wrote. One function, so no per-IP limit can read the address another way. */
static void req_client_ip(hs_conn *c, hs_req *hm,
                          char *out, size_t n) {
  char peer[64] = {0};
  hs_peer_str(c, peer, sizeof peer);
  char xff[1024]; size_t xl = 0; xff[0] = 0;
  for (int i = 0; hm && i < HS_MAX_HEADERS && hm->headers[i].name.len; i++) {
    hs_str nm = hm->headers[i].name, v = hm->headers[i].value;
    if (hs_strcasecmp(nm, hs_cstr("X-Forwarded-For"))) continue;
    if (xl + v.len + 2 >= sizeof xff) { xl = 0; xff[0] = 0; break; }  /* too long: peer */
    if (xl) xff[xl++] = ',';
    memcpy(xff + xl, v.buf, v.len); xl += v.len; xff[xl] = 0;
  }
  clientip_resolve(peer, xl ? xff : NULL, out, n);
}

/* GET /api/data/<layerId> on a WORKER — the same conversion srcrun_thread got,
 * for a route that needed it just as badly and was simply missed.
 *
 * dataapi_layer() serves a TTL cache and RUNS THE LAYER'S COLLECTOR inline on
 * every miss (dataapi.c: cache_status "miss"), so on a cold cache this route
 * does a live upstream fetch — and it was doing it on the event loop. Measured
 * 2026-09-07 against one cold `/api/data/castles`: while it was in flight
 * `/api/health` went from 0.0007s to a >20s TIMEOUT and a malformed-path 404
 * from 0.001s to 6.45s, both recovering the instant the collector finished.
 * That is precisely the freeze this file already documents for the /run route
 * ("no /api/health, and every open SSE stream stalled because HS_EV_POLL could
 * not fire") — one user opening one uncached map layer made the server
 * unreachable for every other user, and for the health check a load balancer
 * uses to decide the instance is alive.
 *
 * Its OWN db_handle, for the reason spelled out on srcrun_thread: the collector
 * reaches core/intel.c emit(), which wraps each item in an explicit
 * BEGIN/COMMIT, and SQLite serialises ACCESS to a shared handle but not
 * TRANSACTIONS — a BEGIN issued here would land inside whatever transaction an
 * event-loop handler already had open on g_db.
 *
 * The reply goes through wakeup_reply_big()'s parking path, not the inline
 * wakeup: a fused FeatureCollection is routinely megabytes, and the wakeup pipe
 * is one UDP datagram that DISCARDS anything past WAKEUP_INLINE_MAX while still
 * returning true (a body that never arrives and a connection never closed). */
typedef struct {
  hs_mgr *mgr; unsigned long cid;
  db_handle *db; char id[256];
  char uid[128];                 /* the caller, for the run budget below */
  int retry;                     /* filled by data_allow_run on a refusal */
  /* The run gate, evaluated only when the read becomes a live collector run
   * (a cache miss). The handler captures the caller; the worker evaluates it
   * on its OWN db handle, so the common cached read never costs a tenant
   * lookup. */
  auth_user usr; char xtid[128];
  int email_verified;            /* the request thread's auth_email_verified() */
  db_handle *wdb;                /* db to resolve the tenant on; NULL = a->db */
  int denied;                    /* HTTP status of a gate refusal, 0 = none */
  char deny_body[256];
  int claimed;                   /* run_begin(a->id) is held: run_end after */
  char tenant[64];               /* the caller's resolved tenant: rows read are
                                  * its own plus the shared corpus (dataapi.h) */
  long long offset;              /* ?offset= : a capped cold sweep layer's next
                                  * page (sweepapi_data_at, _meta.next_offset) */
} datarun_arg;

/* Per-user budget for live collector runs reached through GET /api/data/<id>
 * (M13): any signed-in user could make the server run a collector by naming a
 * cold layer, and nothing stopped one account walking all ~18,000 registered
 * ids. Charged only on the cache-miss path (dataapi_layer_admit), so ordinary
 * map loads served from cache are never counted. Sized for a full cold map
 * load — the layer picker opens dozens at once — not for a crawl. */
#define DATA_RUN_LIMIT       60
#define DATA_RUN_WINDOW_SEC  300
static int data_allow_run(void *vp) {
  datarun_arg *a = vp;
  /* GET /api/data/<id> on a cold layer runs the collector; that is the same
   * act as POST /api/intel/sources/:id/run and takes the same gate (API-02),
   * and the same single-flight, so it cannot run beside the scheduler's or a
   * manual copy of one source. */
  a->denied = collector_run_gate(a->wdb ? a->wdb : a->db, &a->usr, a->xtid, 0,
                                 NULL, a->deny_body, sizeof a->deny_body);
  if (a->denied) return 0;
  if (!run_begin(a->id)) {
    a->denied = 409;
    snprintf(a->deny_body, sizeof a->deny_body,
             "{\"error\":\"run_in_flight\"}");
    return 0;
  }
  a->claimed = 1;
  char key[160];
  snprintf(key, sizeof key, "data:%s", a->uid);
  if (!ratelimit_allow(RL_COLLECTOR_RUN, key, DATA_RUN_LIMIT,
                       DATA_RUN_WINDOW_SEC, &a->retry)) {
    run_end(a->id); a->claimed = 0;
    return 0;
  }
  return 1;
}

static void *datarun_thread(void *vp) {
  datarun_arg *a = vp;
  auth_email_verified_set(a->email_verified);
  db_handle own;
  db_handle *db = db_worker_open(&own, a->db);
  /* An entity layer (core/fusion_keys.def) is served by the fused layer
   * builder on BOTH routes, so /api/data/<id> (the app's first page) and
   * /api/layers/<id>/geojson (the site, and the app's next pages) are one
   * collection with one cursor. Before this, /api/data/cameras served the
   * camera keyspace and /api/data/unified-flights only the re-emit source.
   * The fused builder serves the caller's tenant view and honours ?offset=
   * (in groups); anything else is the paged sweep. */
  int foff = a->offset > 2147483647LL ? 2147483647 : (int)a->offset;
  char *body = dataapi_layer_is_fused(a->id)
                 ? dataapi_layer_fc(db, a->id, a->tenant, 0, foff) : NULL;
  if (!body) body = sweepapi_data_at(db, a->id, a->offset);
  int refused = 0;
  a->wdb = db;
  if (!body) body = dataapi_layer_admit(db, a->id, a->tenant, data_allow_run, a,
                                        &refused);
  a->wdb = NULL;
  if (a->claimed) { run_end(a->id); a->claimed = 0; }
  db_worker_close(&own);
  if (refused && a->denied) {
    wakeup_reply(a->mgr, a->cid, a->denied, a->deny_body);
    free(a);
    worker_release();
    return NULL;
  }
  if (refused) {
    char rb[192];
    snprintf(rb, sizeof rb, "{\"error\":\"collector_run_rate_limited\","
             "\"detail\":\"this layer is not cached and you have used your "
             "live-run allowance\",\"retry_after_sec\":%d}", a->retry);
    wakeup_reply(a->mgr, a->cid, 429, rb);
    free(a);
    worker_release();
    return NULL;
  }
  /* Unknown id answers 404 rather than falling through, which is what the
   * inline version's fall-through reached anyway: the generic /api/data/
   * matcher is the LAST handler for this prefix (the explicit ones —
   * cameras/discovery-feed, cameras/trigger — are matched earlier), so a miss
   * ended at the catch-all 404 regardless. */
  if (body) wakeup_reply_big(a->mgr, a->cid, 200, body);   /* consumes body */
  else      wakeup_reply(a->mgr, a->cid, 404, "{\"error\":\"Layer not found\"}");
  free(a);
  worker_release();
  return NULL;
}

/* Parse the /api/intel/items|search query string into intel_items_query and
 * run it. Locals outlive the call (SQLITE_TRANSIENT copies bound values, the
 * envelope is malloc'd). hs_get_var > 0 == present & non-empty → NULL
 * means "filter not applied" (== Node `req.query.x ? String(x) : null`). */

/* hs_get_var returns -4 when the parameter is ABSENT and -3 when the
 * value would not fit the destination (hs_url_decode gives up as soon as
 * `j + 1 >= dst_len`). Both are `!(n > 0)`, so an over-long value used to be
 * indistinguishable from a missing one: `?q=` with 256+ decoded bytes — about
 * 86 Japanese characters, an ordinary pasted phrase — dropped the filter and
 * returned the ENTIRE unfiltered feed under HTTP 200, and an over-long
 * `?cursor=` silently restarted pagination at page 1. Half a filter set cannot
 * be honoured; /api/export already refuses that case with a 414 and this is
 * the same call. */
static int qvar(hs_req *hm, const char *k, char *out,
                size_t cap, int *too_long) {
  int n = hs_get_var(&hm->query, k, out, cap);
  if (n == -3) *too_long = 1;
  return n > 0;
}

/* Resolve the caller's tenant from the X-Tenant-Id header. The ONE place
 * that header is read (2026-11-07: it was read inline in ~27 routes, each with
 * its own copy of the error mapping). A header too long for any tenant id is
 * kept truncated rather than dropped, so it names no workspace and fails as a
 * non-member: dropping it used to read as "no header" and pick the first
 * workspace, the very fallback tenant_resolve() no longer makes. */
static int tenant_resolve_hm(hs_req *hm, const auth_user *usr,
                             tenant_ctx *tc, int lenient) {
  hs_str *xt = hs_get_header(hm, "X-Tenant-Id");
  char xtid[128] = {0};
  if (xt) {
    size_t n = xt->len < sizeof xtid ? xt->len : sizeof xtid - 1;
    memcpy(xtid, xt->buf, n); xtid[n] = 0;
  }
  return lenient ? tenant_resolve_lenient(g_db, usr, xt ? xtid : NULL, tc)
                 : tenant_resolve(g_db, usr, xt ? xtid : NULL, tc);
}

/* Resolve the caller's tenant, or reply and return -1: -401 -> 401,
 * TENANT_NOT_MEMBER -> 403 not_a_member (the header names a workspace the
 * caller does not belong to), anything else -> 500. `lenient` is for GET
 * /api/me only (tenant_resolve_lenient). */
static int tenant_or_reply_ex(hs_conn *c, hs_req *hm,
                              const auth_user *usr, tenant_ctx *tc, int lenient) {
  int tr = tenant_resolve_hm(hm, usr, tc, lenient);
  if (tr == 0) return 0;
  if (tr == -401) reply_json(c, 401, "{\"error\":\"Auth required\"}");
  else reply_tenant_err(c, tr);
  return -1;
}

static int tenant_or_reply(hs_conn *c, hs_req *hm,
                           const auth_user *usr, tenant_ctx *tc) {
  return tenant_or_reply_ex(c, hm, usr, tc, 0);
}

static char *intel_items_run_db(db_handle *qdb, hs_req *hm,
                                const char *tenant, int *too_long, int *st) {
  char src[160]={0}, q[256]={0}, qalt[256]={0}, lang[16]={0}, since[40]={0},
       until[40]={0}, rt[48]={0}, ssid[120]={0}, hg[8]={0}, tag[120]={0},
       cur[768]={0}, lim[16]={0}, sortv[16]={0}, tot[4]={0}, col[4]={0};
  int tl = 0;
  intel_items_query Q = {0};
  if (qvar(hm, "source",        src,  sizeof src,  &tl)) Q.source = src;
  if (qvar(hm, "q",             q,    sizeof q,    &tl)) Q.q = q;
  /* The iOS client has always sent qAlt (the translated counterpart of q) and
   * this parser has always ignored it, so bilingual search was a no-op and the
   * "Also searching:" banner it drives was dead UI. intelapi_list_items() ORs
   * the two. */
  if (qvar(hm, "qAlt",          qalt, sizeof qalt, &tl)) Q.q_alt = qalt;
  if (qvar(hm, "lang",          lang, sizeof lang, &tl)) Q.lang = lang;
  if (qvar(hm, "since",         since,sizeof since,&tl)) Q.since = since;
  if (qvar(hm, "until",         until,sizeof until,&tl)) Q.until = until;
  if (qvar(hm, "record_type",   rt,   sizeof rt,   &tl)) Q.record_type = rt;
  if (qvar(hm, "sub_source_id", ssid, sizeof ssid, &tl)) Q.sub_source_id = ssid;
  if (qvar(hm, "has_geom",      hg,   sizeof hg,   &tl)) Q.has_geom = hg;
  if (qvar(hm, "tag",           tag,  sizeof tag,  &tl)) Q.tag = tag;
  if (qvar(hm, "cursor",        cur,  sizeof cur,  &tl)) Q.cursor = cur;
  if (qvar(hm, "limit",         lim,  sizeof lim,  &tl)) Q.limit = atoi(lim);
  if (qvar(hm, "sort",          sortv,sizeof sortv,&tl)) Q.sort = sortv;
  if (qvar(hm, "total",         tot,  sizeof tot,  &tl)) Q.want_total = tot[0] == '1';
  if (qvar(hm, "collapse",      col,  sizeof col,  &tl)) Q.collapse = col[0] == '1';
  if (too_long) *too_long = tl;
  if (tl) return NULL;
  Q.tenant = tenant;   /* rows of this tenant plus the shared 'legacy' corpus */
  return intelapi_list_items_st(qdb, &Q, st);
}
static char *intel_items_run(hs_req *hm, const char *tenant,
                             int *too_long, int *st) {
  return intel_items_run_db(g_db, hm, tenant, too_long, st);
}

/* ?lang_view=en|both — attach each row's machine translation (roadmap 29).
 * ONE copy for every route that answers an intel_items envelope: the feed,
 * its /api/intel/search alias and the ?near= proximity mode. The alias and the
 * near mode both used to return before this step, so the web client's 原文/EN
 * toggle on full-text search, and any translation in Nearby, changed nothing.
 * Returns the body to send: the shaped one, or `body` itself for the default
 * (no lang_view, or "ja") so existing clients get the original bytes. */
static char *intel_lang_view_db(db_handle *qdb, hs_req *hm,
                                char *body) {
  char lv[16] = {0};
  if (!body || hs_get_var(&hm->query, "lang_view", lv, sizeof lv) <= 0)
    return body;
  char *sh = translate_shape_items(qdb, body, translate_view_parse(lv));
  if (!sh) return body;
  free(body);
  return sh;
}
static char *intel_lang_view(hs_req *hm, char *body) {
  return intel_lang_view_db(g_db, hm, body);
}

/* GET /api/intel/items|search with sort=relevance|trust, as a
 * semsearch_route_fn so sem_spawn runs it off-loop (API-07): the BM25/trust
 * ranking sorts every full-text hit, which JO_TOTAL_CAP does not bound. The
 * worker rebuilds an http message around the raw query string so the one
 * parser (intel_items_run_db) is the only copy of the filter set. */
static int intel_sort_is_ranked(hs_req *hm) {
  char sv[16] = {0}, qv[8] = {0};
  if (hs_get_var(&hm->query, "sort", sv, sizeof sv) <= 0) return 0;
  if (strcmp(sv, "relevance") != 0 && strcmp(sv, "trust") != 0) return 0;
  int qn = hs_get_var(&hm->query, "q", qv, sizeof qv);
  return qn > 0 || qn == -3;
}
/* The date-ordered feed is an index walk and stays on the loop — unless it
 * carries ?q= (every full-text hit is scored before the date sort) or ?tag=
 * (a json_each per row until the page fills). Those two go to a worker, like
 * the ranked sorts above. */
static int intel_feed_scans(hs_req *hm) {
  char v[8] = {0};
  int n = hs_get_var(&hm->query, "q", v, sizeof v);
  if (n > 0 || n == -3) return 1;
  n = hs_get_var(&hm->query, "tag", v, sizeof v);
  return n > 0 || n == -3;
}
static char *intel_items_route(db_handle *db, const char *tenant, const char *id,
                               const char *qs, int is_operator, int *status) {
  (void)id; (void)is_operator;
  hs_req fake;
  memset(&fake, 0, sizeof fake);
  fake.query = hs_nstr(qs, strlen(qs));
  int tl = 0, ist = 200;
  char *body = intel_items_run_db(db, &fake, tenant, &tl, &ist);
  if (tl) {
    *status = 414;
    return strdup("{\"error\":\"filter_too_long\",\"detail\":\"a query "
      "parameter exceeded its maximum length; half a filter set cannot be "
      "honoured\"}");
  }
  if (!body) { *status = 500; return strdup("{\"error\":\"failed_to_list_intel_items\"}"); }
  if (ist != 200) { *status = ist; return body; }
  *status = 200;
  return intel_lang_view_db(db, &fake, body);
}

/* ── breach corpus gate ────────────────────────────────────────────────────
 * /api/breach/search gates identical data behind opgate_check with the comment
 * "Breach data is sensitive, so gate it like /api/admin." — but the SAME rows
 * were reachable with plain auth through two other doors, because
 * intelapi_list_items() reroutes ?source=<breach slug> into
 * breach_adapter_list() and intelapi_item_by_uid() reroutes a "breach:" uid
 * into breach_adapter_item_by_uid(). Those adapters redact the leaked SECRET
 * but emit the breached IDENTIFIER in cleartext, which is the part that names
 * a person. A gate on one of four doors is not a gate.
 *
 * The check lives here rather than inside the adapters because the adapters
 * take no caller identity — they are also called from the alert inbox, where
 * the redacted preview is legitimate and already authorised. This is where
 * `usr` exists, and it covers both remaining HTTP entry points.
 *
 * Returns 1 when it has already replied and the caller must return. */
static int breach_gate(hs_conn *c, const auth_user *usr) {
  int oc = opgate_check(usr);
  if (oc == 0) return 0;
  if (oc == -401) reply_json(c, 401, "{\"error\":\"Auth required\"}");
  else if (oc == -1403)
    reply_json(c, 403, "{\"error\":\"Platform operator access not configured\"}");
  else
    reply_json(c, 403, "{\"error\":\"Platform operator role required\"}");
  return 1;
}

/* ?sort=hybrid on the feed: it embeds q, so it is answered by
 * semsearchapi_items_hybrid on a worker (sem_spawn). 1 = handled (replied or
 * deferred); 0 = not a hybrid request, carry on. */
static int intel_sort_hybrid(hs_conn *c, hs_req *hm,
                             const auth_user *usr) {
  char sv[16] = {0};
  if (hs_get_var(&hm->query, "sort", sv, sizeof sv) <= 0 || strcmp(sv, "hybrid"))
    return 0;
  tenant_ctx tc;
  if (tenant_or_reply(c, hm, usr, &tc) != 0) return 1;
  sem_spawn(c, hm, semsearchapi_items_hybrid, tc.tenant_id, "", opgate_check(usr) == 0);
  return 1;
}

/* True when this /api/intel/items request is really a breach-corpus read. */
static int intel_query_is_breach(hs_req *hm) {
  char src[160] = {0};
  if (hs_get_var(&hm->query, "source", src, sizeof src) <= 0) return 0;
  return breach_meta_is_source(g_db, src);
}

/* ── request body ceiling ──────────────────────────────────────────────────
 * The server layer (httpsrv.c) enforces it: a body that declares, or
 * accumulates, more than JO_MAX_BODY_BYTES raises HS_EV_OVERSIZE on a
 * connection that is still alive, so the client gets a real 413 and a size it
 * can act on instead of a reset it cannot tell from a crashed server.
 *
 * It sits ABOVE the largest body any route legitimately takes: uploadapi.h
 * caps one chunk part at JO_UPLOAD_PART_MAX_BYTES, whose own hard maximum is
 * 2 MiB, and every other route takes JSON. */
#define JO_MAX_BODY_BYTES (2u * 1024u * 1024u + 512u * 1024u)   /* 2.5 MiB */

/* `got` is the declared Content-Length, or the bytes accumulated so far for a
 * chunked body. The layer discards the rest of the upload and closes once the
 * 413 has gone out. */
static void reject_oversize_body(hs_conn *c, long long got) {
  char body[192];
  if (got > 0)
    snprintf(body, sizeof body,
      "{\"error\":\"payload_too_large\",\"limit_bytes\":%lu,"
      "\"received_bytes\":%lld}", (unsigned long) JO_MAX_BODY_BYTES, got);
  else
    snprintf(body, sizeof body,
      "{\"error\":\"payload_too_large\",\"limit_bytes\":%lu}",
      (unsigned long) JO_MAX_BODY_BYTES);
  reply_json(c, 413, body);
  c->is_draining = 1;   /* close once the 413 has actually gone out */
}

/* ── central authorization (core/routes.c) ─────────────────────────────────
 *
 * The one place a route's declared gate is enforced. fn() matches the request
 * against the route table, and after authentication calls this before any
 * handler runs; the replies are the same JSON shapes the handlers have always
 * sent, so a client cannot tell which layer refused it. The gate is a floor: a
 * handler may still demand more (a role for one method, the operator for a
 * breach uid) and those finer checks stay where they are.
 *
 * Returns 1 when it has replied and the caller must return. */
static int route_gate_enforce(hs_conn *c, hs_req *hm,
                              const auth_user *usr, const route_row *rt) {
  switch (rt->gate) {
    case RG_PUBLIC:
    case RG_AUTH:
      return 0;
    case RG_OPERATOR: {
      int oc = opgate_check(usr);
      if (oc == 0) return 0;
      if (rt->deny403) { reply_json(c, 403, rt->deny403); return 1; }
      if (oc == -401)
        reply_json(c, 401, "{\"error\":\"Auth required\"}");
      else if (oc == -1403)
        reply_json(c, 403, "{\"error\":\"Platform operator access not configured\"}");
      else
        reply_json(c, 403, "{\"error\":\"Platform operator role required\"}");
      return 1;
    }
    case RG_TENANT:
    case RG_ROLE_ANALYST:
    case RG_ROLE_ADMIN:
    case RG_RUN: {
      hs_str *xt = hs_get_header(hm, "X-Tenant-Id");
      char xtid[128] = {0};
      if (xt && xt->len < sizeof xtid) { memcpy(xtid, xt->buf, xt->len); xtid[xt->len] = 0; }
      if (rt->gate == RG_RUN) {
        char gb[256];
        int gs = collector_run_gate(g_db, usr, xtid, 0, NULL, gb, sizeof gb);
        if (gs) { reply_json(c, gs, gb); return 1; }
        return 0;
      }
      tenant_ctx tc;
      int tr = tenant_resolve(g_db, usr, xt ? xtid : NULL, &tc);
      if (tr == -401) { reply_json(c, 401, "{\"error\":\"Auth required\"}"); return 1; }
      if (tr != 0)    { reply_tenant_err(c, tr); return 1; }
      int need = rt->gate == RG_ROLE_ANALYST ? 2 : rt->gate == RG_ROLE_ADMIN ? 3 : 0;
      if (need && routes_role_rank(tc.role) < need) {
        reply_json(c, 403, "{\"error\":\"forbidden\"}");
        return 1;
      }
      return 0;
    }
  }
  reply_json(c, 500, "{\"error\":\"server_error\"}");   /* unknown gate: fail closed */
  return 1;
}

/* ── /api/auth/...: refresh token as an httpOnly cookie (WEB-13) ───────────── */
typedef struct {
  hs_mgr *mgr; unsigned long cid;
  ac_kind kind; int secure; unsigned char verdict;
  char cookie_tok[AC_TOKEN_MAX + 1];
  char bearer[2048];
  char *body;
} acx_arg;

/* Immediate answers (guard refusals, throttle, 405, 501): same header shape as
 * the deferred one — no-store, credentialed CORS for a listed origin only. */
static void reply_auth(hs_conn *c, int code, const char *body,
                       const char *extra) {
  char hb[CORS_HDR_MAX + 512];
  snprintf(hb, sizeof hb,
    "Content-Type: application/json\r\nCache-Control: no-store\r\n%s%s%s",
    extra ? extra : "", cors_h(c),
    cors_credentials_headers((unsigned char) c->data[JO_CONN_CORS]));
  hs_reply(c, code, hb, "%s", body);
}

static void *acx_thread(void *vp) {
  acx_arg *a = vp;
  ac_result r;
  ac_run(a->kind, a->body, a->cookie_tok[0] ? a->cookie_tok : NULL,
         a->bearer[0] ? a->bearer : NULL, a->secure, &r);
  char hdr[WRAW_HDR_MAX];
  int n = snprintf(hdr, sizeof hdr, "Content-Type: application/json\r\nCache-Control: no-store\r\n%s",
                   cors_credentials_headers(a->verdict));
  if (r.set_cookie[0] && n > 0 && (size_t) n < sizeof hdr)
    snprintf(hdr + n, sizeof hdr - (size_t) n, "Set-Cookie: %s\r\n", r.set_cookie);
  wakeup_reply_hdr_status(a->mgr, a->cid, r.status, (unsigned char *) r.body,
                          strlen(r.body), hdr);                /* takes r.body */
  free(a->body); free(a);
  worker_release();
  return NULL;
}

static void hdr_copy(hs_req *hm, const char *name, char *dst, size_t cap) {
  dst[0] = 0;
  hs_str *h = hs_get_header(hm, name);
  if (h && h->len < cap) { memcpy(dst, h->buf, h->len); dst[h->len] = 0; }
}

static void auth_cookie_route(hs_conn *c, hs_req *hm,
                              hs_str u) {
  ac_kind kind = ac_kind_of(u.buf, u.len);
  if (kind == AC_NONE) { reply_json(c, 404, "{\"error\":\"not_found\"}"); return; }
  if (hm->method.len != 4 || memcmp(hm->method.buf, "POST", 4) != 0) {
    reply_auth(c, 405, "{\"error\":\"method_not_allowed\"}", "Allow: POST\r\n");
    return;
  }
  char origin[CORS_ORIGIN_MAX + 8], host[256], sfs[32], csrf[16], cookie[2048], xfp[64], xff[512];
  hdr_copy(hm, "Origin", origin, sizeof origin);
  hdr_copy(hm, "Host", host, sizeof host);
  hdr_copy(hm, "Sec-Fetch-Site", sfs, sizeof sfs);
  hdr_copy(hm, AC_CSRF_HEADER, csrf, sizeof csrf);
  hdr_copy(hm, "Cookie", cookie, sizeof cookie);
  hdr_copy(hm, "X-Forwarded-Proto", xfp, sizeof xfp);
  hdr_copy(hm, "X-Forwarded-For", xff, sizeof xff);
  char ip[64] = {0};
  hs_peer_str(c, ip, sizeof ip);

  acx_arg *a = calloc(1, sizeof *a);
  if (!a) { reply_auth(c, 500, "{\"error\":\"out_of_memory\"}", NULL); return; }
  a->mgr = c->mgr; a->cid = c->id; a->kind = kind;
  a->verdict = (unsigned char) c->data[JO_CONN_CORS];
  a->secure = ac_secure(ip, xfp, 0 /* TLS ends at the proxy */);
  if (hm->body.len > 8192) { free(a); reply_auth(c, 413, "{\"error\":\"body_too_large\"}", NULL); return; }
  a->body = malloc(hm->body.len + 1);
  if (!a->body) { free(a); reply_auth(c, 500, "{\"error\":\"out_of_memory\"}", NULL); return; }
  memcpy(a->body, hm->body.buf, hm->body.len); a->body[hm->body.len] = 0;
  int has_cookie = ac_cookie_get(cookie, a->cookie_tok, sizeof a->cookie_tok);

  /* A refresh that presents no cookie is a native client's body-token refresh:
   * nothing ambient, so no CSRF defence applies. Everything else is guarded. */
  if (kind != AC_REFRESH || has_cookie || ac_wants_cookie(a->body)) {
    ac_req rq = { origin[0] ? origin : NULL, host, sfs[0] ? sfs : NULL, csrf[0] ? csrf : NULL };
    const char *why = NULL;
    if (ac_guard(&rq, &why)) {
      char b[128];
      snprintf(b, sizeof b, "{\"error\":\"%s\"}", why);
      free(a->body); free(a);
      reply_auth(c, 403, b, NULL);
      return;
    }
  }
  { const int cred = kind == AC_LOGIN || kind == AC_SIGNUP || kind == AC_OAUTH;
    char key[64], k2[68];
    ratelimit_client_key(ip, xff[0] ? xff : NULL, key, sizeof key);
    snprintf(k2, sizeof k2, "%s%s", cred ? "c:" : "r:", key);
    int retry = 0;
    if (!ratelimit_allow(RL_AUTH_EXCHANGE, k2, cred ? 20 : 120, 60, &retry)) {
      char b[96], rh[48];
      snprintf(b, sizeof b, "{\"error\":\"too_many_attempts\",\"retry_after_sec\":%d}", retry);
      snprintf(rh, sizeof rh, "Retry-After: %d\r\n", retry);
      free(a->body); free(a);
      reply_auth(c, 429, b, rh);
      return;
    } }
  { hs_str *ah = hs_get_header(hm, "Authorization");
    if (ah && ah->len > 7 && !strncasecmp(ah->buf, "Bearer ", 7)) {
      if (ah->len - 7 >= sizeof a->bearer) {   /* sent, too long: not "absent" */
        free(a->body); free(a);
        reply_auth(c, 431, "{\"error\":\"header_too_large\",\"detail\":"
                   "\"the Authorization header is 2048 bytes or longer\"}", NULL);
        return;
      }
      memcpy(a->bearer, ah->buf + 7, ah->len - 7); a->bearer[ah->len - 7] = 0; } }

  if (!worker_admit()) { free(a->body); free(a); reply_busy(c); return; }
  pthread_t th;
  if (worker_spawn(&th, acx_thread, a) == 0) { pthread_detach(th); return; }
  worker_release();
  free(a->body); free(a);
  reply_busy(c);
}

static void fn(hs_conn *c, int ev, void *ev_data) {
  if (ev == HS_EV_POLL) { search_stream_poll(c); xs_on_io(c); return; }
  if (ev == HS_EV_WRITE) { xs_on_io(c); return; }   /* a streamed export drained */
  if (ev == HS_EV_CLOSE) {
    search_stream_close(c); xs_on_close(c->id);
    reqcancel_fire(c->id);             /* stop a read still working for it */
    return;
  }

  /* A body past JO_MAX_BODY_BYTES: the headers are parsed and the body is not
   * buffered — the last point at which it can still be answered rather than
   * reset. hm->body.len carries the declared (or accumulated) size. */
  if (ev == HS_EV_OVERSIZE) {
    hs_req *h = ev_data;
    cors_mark(c, h);                   /* the 413 names the origin too */
    reject_oversize_body(c, (long long) h->body.len);
    return;
  }
  if (ev == HS_EV_WAKEUP) {            /* deferred reply from an off-loop thread */
    hs_str *d = (hs_str *) ev_data;
    int status = 200;
    const char *body = d->buf; int blen = (int) d->len;
    if (d->len > 4 && d->buf[0] >= '0' && d->buf[0] <= '9' &&
        d->buf[1] >= '0' && d->buf[1] <= '9' &&
        d->buf[2] >= '0' && d->buf[2] <= '9' && d->buf[3] == ' ') {
      status = (d->buf[0]-'0')*100 + (d->buf[1]-'0')*10 + (d->buf[2]-'0');
      body = d->buf + 4; blen = (int) d->len - 4;
    }
    /* "\x03" == a streamed export has output queued, or has finished
     * (xs_pump). Carries no payload: the stream is found by connection id. */
    if (blen >= 1 && body[0] == '\x03') { xs_on_io(c); return; }
    /* "\x02<ticket>" == parked IMAGE bytes (camera proxy). Same ticket
     * discipline as the JSON path below; different delivery, because these
     * carry the upstream's content type and must not be sniffed. */
    if (blen > 1 && body[0] == '\x02') {
      char sb[16] = {0};
      int sl = blen - 1 < (int) sizeof sb - 1 ? blen - 1 : (int) sizeof sb - 1;
      memcpy(sb, body + 1, (size_t) sl);
      size_t ilen = 0; char ihdr[WRAW_HDR_MAX] = {0};
      unsigned char *img = wraw_take((unsigned) strtoul(sb, NULL, 10),
                                     &ilen, ihdr, sizeof ihdr);
      if (!img) { reply_json(c, 500, "{\"error\":\"reply_lost\"}"); return; }
      /* Content-Length is added here, not parked: only the loop knows what it
       * is about to send. */
      hs_printf(c, "HTTP/1.1 %d %s\r\n%s%s%sContent-Length: %lu\r\n\r\n",
                status, reply_reason(status), ihdr, hs_nosniff(ihdr), cors_h(c),
                (unsigned long) ilen);
      hs_send(c, img, ilen);
      c->is_resp = 0;
      free(img);
      return;
    }
    /* "\x01<ticket>" == the body is parked (too big for the wakeup pipe). */
    if (blen > 1 && body[0] == '\x01') {
      char sb[16] = {0};
      int sl = blen - 1 < (int) sizeof sb - 1 ? blen - 1 : (int) sizeof sb - 1;
      memcpy(sb, body + 1, (size_t) sl);
      char *big = wbody_take((unsigned) strtoul(sb, NULL, 10));
      if (!big) { reply_json(c, 500, "{\"error\":\"reply_lost\"}"); return; }
      /* The parked bodies are the large ones by definition — that is why they
       * were parked — so this is exactly the case reply_json_bytes() exists
       * for. Going through hs_reply() here is what kept /api/status
       * blocking the loop for 21 s after its build had already moved off it. */
      reply_json_bytes(c, status, big, strlen(big));
      free(big);
      return;
    }
    { char hb[CORS_HDR_MAX + 96];
      size_t fl = (size_t) blen;
      char *fixed = NULL;
      /* The wakeup payload is NUL-terminated by hs_wakeup(). */
      const char *fb = utf8_reply(body, &fl, &fixed);
      snprintf(hb, sizeof hb, "Content-Type: application/json\r\n%s", cors_h(c));
      hs_reply(c, status, hb, "%.*s", (int) fl, fb);
      free(fixed); }
    return;
  }
  if (ev != HS_EV_HTTP_MSG) return;
  hs_req *hm = ev_data;
  hs_str u = hm->uri;

  /* One request in dispatch: the tenant memo and the per-user worker charge
   * are scoped to it (tenantapi.h, worker_admit). Both start clean. */
  tenant_resolve_scope_begin();
  g_req_uid[0] = 0;

  /* CORS (cors.h). The verdict is recorded for every reply this request
   * gets, and with JO_CORS_ORIGINS set an OPTIONS preflight is answered HERE,
   * before the auth gate: a browser never attaches Authorization to a
   * preflight, so letting it reach the gate is a 401 that blocks every
   * authenticated cross-origin call. Unset, OPTIONS is not special. */
  cors_mark(c, hm);
  if (cors_enabled() && hm->method.len == 7 &&
      memcmp(hm->method.buf, "OPTIONS", 7) == 0) {
    int pst = 204;
    const char *pr = cors_preflight_response(
      (unsigned char) c->data[JO_CONN_CORS],
      hs_get_header(hm, "Origin") != NULL, &pst);
    /* /api/auth/...: the refresh cookie is credentialed CORS, listed origin only. */
    if (ac_kind_of(u.buf, u.len) != AC_NONE)
      pr = cors_preflight_response_creds((unsigned char) c->data[JO_CONN_CORS],
             hs_get_header(hm, "Origin") != NULL, &pst);
    hs_printf(c, "%s", pr);
    c->is_resp = 0;
    return;
  }

  /* A JSON request body that is not valid UTF-8 is refused, not stored: a
   * case name with a stray byte went into the database and came back out in
   * every later reply that carried it (audit 2026-12-12). Bodies that are
   * not JSON (uploads, form posts) are the route's business. */
  if (hm->body.len) {
    hs_str *cth = hs_get_header(hm, "Content-Type");
    int is_json = cth && cth->len >= 4 &&
                  memmem(cth->buf, cth->len, "json", 4) != NULL;
    if (is_json && !utf8_ok((const unsigned char *) hm->body.buf, hm->body.len)) {
      reply_json(c, 400, "{\"error\":\"invalid_utf8\",\"detail\":\"the "
                 "request body is not valid UTF-8\"}");
      return;
    }
  }

  /* ---- the route table (core/routes.c) ----
   * Every request under /api/ is matched against the table first (nothing is
   * served outside /api/: the break-glass mount was removed 2026-12-12). The pre-auth handlers below are reachable ONLY through a
   * PUBLIC row, and after authentication a request that matches no row never
   * reaches the dispatch chain, so a matcher added to the chain without a row
   * cannot be served. Unauthenticated callers are told 401 either way: the
   * 404/405 is decided after the token check, not before it. */
  const route_row *rt = NULL;
  route_status rs = ROUTE_NOT_FOUND;
  if (starts(u, "/api/"))
    rs = routes_lookup(hm->method.buf, hm->method.len, u.buf, u.len, &rt);
  const int pub = rs == ROUTE_OK && rt->gate == RG_PUBLIC;

  /* ---- pre-auth ---- */
  if (pub && eq(u, "/api/health")) {
    char ts[40]; jo_iso_now(ts, sizeof ts);
    char body[96];
    snprintf(body, sizeof body, "{\"status\":\"ok\",\"timestamp\":\"%s\"}", ts);
    reply_json(c, 200, body);
    return;
  }
  /* SSE search stream is pre-auth: EventSource can't send Authorization;
   * the unguessable request_id is the capability (== routes/search.js). */
  { char sid[SSTREAM_ID_MAX];
    if (pub && seg(u, "/api/search/stream/", "", sid, sizeof sid)) {
      char skey[64] = {0}, stid[64] = {0};
      if (hs_get_var(&hm->query, "key", skey, sizeof skey) <= 0) skey[0] = 0;
      hs_str *ah = hs_get_header(hm, "Authorization");
      if (ah) {                         /* a client that CAN authenticate */
        char hdr[2048] = {0};
        if (ah->len >= sizeof hdr) {    /* sent, too long: never "anonymous" */
          reply_json(c, 431, "{\"error\":\"header_too_large\",\"detail\":"
                     "\"the Authorization header is 2048 bytes or longer\"}");
          return;
        }
        memcpy(hdr, ah->buf, ah->len); hdr[ah->len] = 0;
        auth_user su;
        if (auth_check(hdr, &su) == AUTH_ALLOW) {
          tenant_ctx sc;
          if (tenant_resolve_hm(hm, &su, &sc, 0) == 0)
            snprintf(stid, sizeof stid, "%s", sc.tenant_id);
        }
      }
      search_stream_open(c, sid, stid, skey); return; } }

  /* /api/auth/...: the httpOnly refresh-cookie token exchange (authcookie.h).
   * Pre-auth by nature; guarded by ac_guard instead of a bearer token. */
  if (pub && ac_kind_of(u.buf, u.len) != AC_NONE) { auth_cookie_route(c, hm, u); return; }

  /* ---- everything else under /api/\* passes the auth gate ---- */
  if (starts(u, "/api/")) {
    hs_str *h = hs_get_header(hm, "Authorization");
    char hdr[2048] = {0};
    /* An Authorization header too long to hold is refused as such (431), not
     * read as missing: a 401 "no token" for a token that was sent is wrong. */
    if (h && h->len >= sizeof hdr) {
      reply_json(c, 431, "{\"error\":\"header_too_large\",\"detail\":"
                 "\"the Authorization header is 2048 bytes or longer\"}");
      return;
    }
    if (h) { memcpy(hdr, h->buf, h->len); hdr[h->len] = 0; }
    auth_user usr;
    auth_result r = auth_check(h ? hdr : NULL, &usr);
    if (r != AUTH_ALLOW) { reply_json(c, auth_status(r), auth_body(r)); return; }
    snprintf(g_req_uid, sizeof g_req_uid, "%s", usr.id);   /* worker_admit charges this */

    /* No row, no route: the chain below is never reached for a path the table
     * does not name. A row whose method set excludes this method is a 405. */
    if (rs == ROUTE_NOT_FOUND) { reply_json(c, 404, "{\"error\":\"not_found\"}"); return; }
    if (rs == ROUTE_METHOD_NOT_ALLOWED) {
      reply_json(c, 405, "{\"error\":\"method_not_allowed\"}"); return; }
    /* THE gate: enforced here, once, from the row. */
    if (route_gate_enforce(c, hm, &usr, rt)) return;

    /* ---- /api/search (port of routes/search.js; stream is pre-auth above) */
    if (eq(u, "/api/search/analyze")) {
      char *bdy = NULL;
      if (hm->body.len) { bdy = malloc(hm->body.len + 1);
        /* Unchecked malloc was a NULL-pointer memcpy on every one of these
         * request bodies (up to JO_MAX_BODY_BYTES, attacker-sized) — an
         * allocation failure under memory pressure crashed the whole server
         * instead of degrading to "no body", which every callee here already
         * treats bdy==NULL as. */
        if (bdy) { memcpy(bdy, hm->body.buf, hm->body.len); bdy[hm->body.len] = 0; } }
      cJSON *jb = bdy ? cJSON_Parse(bdy) : NULL; free(bdy);
      cJSON *qj = jb ? cJSON_GetObjectItem(jb, "query") : NULL;
      cJSON *mr = jb ? cJSON_GetObjectItem(jb, "max_rounds") : NULL;
      /* Opt-in entity review between rounds; anything but `true` is off. */
      cJSON *rvw = jb ? cJSON_GetObjectItem(jb, "review") : NULL;
      int review = cJSON_IsTrue(rvw);
      /* Clamp as a DOUBLE before the narrowing cast. searchapi_analyze()
       * enforces SEARCH_MAX_ROUNDS_CEILING, but it takes an int, and
       * converting a double that is outside int range — {"max_rounds":1e300},
       * or a NaN — is undefined behaviour that happens on the way in, before
       * any clamp inside the callee can run. Bounding the double first makes
       * the cast total. */
      int rounds = 0;
      if (mr && cJSON_IsNumber(mr)) {
        double d = mr->valuedouble;
        if (!(d > 0))                             rounds = 0;   /* also NaN */
        else if (d > (double) SEARCH_MAX_ROUNDS_CEILING)
                                                  rounds = SEARCH_MAX_ROUNDS_CEILING;
        else                                      rounds = (int) d;
      }
      /* The run is owned by the caller's tenant: results and the stream are
       * scoped to it (searchapi.h). */
      tenant_ctx stc;
      if (tenant_or_reply(c, hm, &usr, &stc) != 0) {
        if (jb) cJSON_Delete(jb);
        return;
      }
      int ast = 200;
      char *body = searchapi_analyze_ex(g_db, stc.tenant_id, stc.user_id,
        (qj && cJSON_IsString(qj)) ? qj->valuestring : NULL,
        rounds, review, &ast);
      if (jb) cJSON_Delete(jb);
      if (!body && ast == 429) {
        reply_json(c, 429,
          "{\"error\":\"too_many_searches\",\"detail\":\"concurrent search limit "
          "reached; retry shortly\"}"); return;
      }
      if (!body && ast == 413) {
        reply_json(c, 413, "{\"error\":\"query_too_long\",\"limit_bytes\":16384}");
        return; }
      if (!body && ast == 500) {
        reply_json(c, 500, "{\"error\":\"search_not_started\"}"); return; }
      if (!body) { reply_json(c, 400, "{\"error\":\"query_required\"}"); return; }
      reply_json(c, 200, body); free(body); return;
    }
    if (eq(u, "/api/search/suggest")) {
      char q[512] = {0}, ex[8] = {0};
      hs_get_var(&hm->query, "q", q, sizeof q);
      hs_get_var(&hm->query, "expand", ex, sizeof ex);
      /* The workspace is resolved only when the retrieval arm can run (an
       * embedding server is configured): without one this route does exactly
       * what it did before, provisioning included. A failure to resolve is
       * not an error here — the arm then simply has no history to read. */
      tenant_ctx sgt;
      int have_t = 0;
      if (qembed_enabled()) {
        have_t = tenant_resolve_hm(hm, &usr, &sgt, 0) == 0;
      }
      if (!worker_admit()) { reply_busy(c); return; }
      suggest_arg *a = calloc(1, sizeof *a);
      if (a) {
        a->mgr = c->mgr; a->cid = c->id; a->q = strdup(q);
        if (have_t) snprintf(a->tenant, sizeof a->tenant, "%s", sgt.tenant_id);
        a->expand = ex[0] == '1';
        pthread_t th;
        if (a->q && worker_spawn(&th, suggest_thread, a) == 0) {
          pthread_detach(th);
          return;        /* reply deferred to HS_EV_WAKEUP — loop stays free */
        }
        free(a->q); free(a);
      }
      worker_release();          /* never spawned; the slot is not ours */
      /* fallback: thread spawn failed (rare) → reply inline */
      char *body = searchapi_suggest(q);
      reply_json(c, 200, body ? body : "{\"suggestions\":[]}"); free(body); return;
    }
    /* GET /api/search/runs — every run in the caller's workspace, with its
     * author (searchapi.h). Workspace-visible by decision of 2026-10-05; the
     * client used to know only the runs its own tab had started. */
    if (eq(u, "/api/search/runs")) {
      tenant_ctx rtc;
      if (tenant_or_reply(c, hm, &usr, &rtc) != 0) return;
      char lv[16] = {0}, mv[8] = {0}, cv[160] = {0};
      int tl = 0;
      qvar(hm, "limit", lv, sizeof lv, &tl);
      qvar(hm, "mine", mv, sizeof mv, &tl);
      qvar(hm, "cursor", cv, sizeof cv, &tl);
      if (tl) { reply_json(c, 414, "{\"error\":\"filter_too_long\"}"); return; }
      int rst = 500;
      char *body = searchapi_runs(g_db, rtc.tenant_id, rtc.user_id, atoi(lv),
                                  mv[0] == '1' || mv[0] == 't', cv, &rst);
      if (!body) { reply_json(c, 500, "{\"error\":\"server_error\"}"); return; }
      reply_json(c, rst, body); free(body); return;
    }
    /* GET /api/search/icon?host=<name> — the host's own icon, fetched by the
     * server so the browser never contacts the host or a favicon service
     * (core/favicon.h); 404 when it has none. Off-loop: a cache miss is up to
     * two fetches at a 10 s timeout. */
    if (eq(u, "/api/search/icon")) {
      char hv[256] = {0};
      int hl = hs_get_var(&hm->query, "host", hv, sizeof hv);
      if (hl < 0 || !favicon_valid_host(hv)) {
        reply_json(c, 400, "{\"error\":\"bad_host\"}"); return; }
      ob_arg oa = {0};
      oa.kind = OB_FAVICON;
      snprintf(oa.s1, sizeof oa.s1, "%s", hv);
      if (ob_offload(c, &oa)) return;
      reply_busy(c); return;
    }
    /* POST /api/search/:id/review — {action: continue|finish|cancel,
     * entities?: [{value,type}], skip?: [{value,type}]}: the owner's answer to
     * a run paused for entity review. Only the run's own workspace; a run that
     * is not waiting answers 409 (core/progress.h progress_review_submit). */
    { char rid[64];
      if (seg(u, "/api/search/", "/review", rid, sizeof rid) && !strchr(rid, '/')) {
        tenant_ctx vtc;
        if (tenant_or_reply(c, hm, &usr, &vtc) != 0) return;
        char *bdy = NULL;
        if (hm->body.len) { bdy = malloc(hm->body.len + 1);
          if (bdy) { memcpy(bdy, hm->body.buf, hm->body.len); bdy[hm->body.len] = 0; } }
        char *out = NULL;
        int st = progress_review_submit(rid, vtc.tenant_id, bdy, &out);
        free(bdy);
        if (st == 200 || st == 409) {
          reply_json(c, st, out ? out : "{}"); free(out); return; }
        free(out);
        if (st == 400) { reply_json(c, 400, "{\"error\":\"bad_review\",\"detail\":\"action must be continue, finish or cancel; entities and skip, when given, are arrays of {value,type}\"}"); return; }
        reply_json(c, 404, "{\"error\":\"not_found\"}"); return;
      } }
    { char rid[64];
      if (seg(u, "/api/search/results/", "", rid, sizeof rid)) {
        tenant_ctx rtc;
        if (tenant_or_reply(c, hm, &usr, &rtc) != 0) return;
        char *body = searchapi_results(g_db, rtc.tenant_id, rid);
        if (!body) { reply_json(c, 404, "{\"error\":\"not_found\"}"); return; }
        reply_json(c, 200, body); free(body); return;
      } }

    /* GET /api/sources/cadence — the system-wide cadence policy, its
     * provenance and what it costs in runs/day; PUT (platform operator) sets
     * it: {"global_interval_sec":N,"min_interval_sec":N,"max_interval_sec":N},
     * 0 clears a field, a field left out keeps its value. Takes effect in the
     * running scheduler without a restart (cadence.h). */
    if (eq(u, "/api/sources/cadence")) {
      int is_put = (hm->method.len == 3 && memcmp(hm->method.buf, "PUT", 3) == 0) ||
                   (hm->method.len == 4 && memcmp(hm->method.buf, "POST", 4) == 0);
      if (is_put) {
        /* operator: enforced by the route table (cadence-set) */
        char b[512] = {0};
        if (hm->body.len && hm->body.len < sizeof b) memcpy(b, hm->body.buf, hm->body.len);
        cadence_policy cur = cadence_get(), np; const char *err = NULL;
        /* Recorded by user id, never the operator's email (settings row,
         * reply and log). */
        if (cadence_parse(b, &cur, &np, &err) != 0 || cadence_set(g_db, &np, usr.id, &err) != 0) {
          char eb[256]; snprintf(eb, sizeof eb, "{\"error\":\"%s\"}", err ? err : "invalid policy");
          reply_json(c, 400, eb); return;
        }
        /* A fleet-wide cadence change was the one operator write here that
         * left no row in the audit chain (audit 2026-11-07). Old and new. */
        { char payload[256];
          snprintf(payload, sizeof payload,
                   "{\"old\":{\"global\":%ld,\"min\":%ld,\"max\":%ld},"
                   "\"new\":{\"global\":%ld,\"min\":%ld,\"max\":%ld}}",
                   (long)cur.global_sec, (long)cur.min_sec, (long)cur.max_sec,
                   (long)np.global_sec, (long)np.min_sec, (long)np.max_sec);
          audit_write(g_db, "platform", usr.id, "sched.cadence.put", "cadence", payload); }
      }
      char *body = cadence_json(g_db);
      /* `can_write` from the gate that enforces it, as /settings does: the web
       * page guessed from a client-side flag that does not exist
       * (`isPlatformOperator`) and offered nearly everyone a form this route
       * refuses (audit 2026-11-07). */
      { cJSON *cj = body ? cJSON_Parse(body) : NULL;
        if (cj) {
          cJSON_AddBoolToObject(cj, "can_write", opgate_check(&usr) == 0);
          char *nb = cJSON_PrintUnformatted(cj);
          cJSON_Delete(cj);
          if (nb) { free(body); body = nb; }
        } }
      reply_json(c, body ? 200 : 500, body ? body : "{\"error\":\"server_error\"}"); free(body); return;
    }
    if (eq(u, "/api/sources/stats")) { route_sources_stats(c); return; }
    /* GET /api/sources/semantic?q=&kind=&k= — the registry by MEANING
     * (core/sourceindexapi.h). Embeds the query: off the loop. It was
     * registered as /api/sources/search, which shadowed the Sources page's
     * filtered, paged search of the same name (sourceapi.c, below) — two
     * sessions, one path. The semantic route lives beside /api/intel/semantic
     * now; the page keeps the name its filters are documented under. */
    if (eq(u, "/api/sources/semantic")) {
      sem_spawn(c, hm, sourceindexapi_search, "", "", opgate_check(&usr) == 0);
      return;
    }
    if (eq(u, "/api/sources/categories")) {
      sem_spawn(c, hm, categories_route, "", "", 0);
      return;
    }

    /* ---- the source pages (core/sourceapi.c): searched and paged on the
     * server, one source in full, the registry grouped by collector. These
     * precede the bare /api/sources/:id matcher below, which would otherwise
     * take "search" for an id. */
    /* `op`: a platform operator's health reads every disclosure row; anyone
     * else's the shared corpus (sourceapi.h, sourceapi_query.op). */
    const int sa_op = opgate_check(&usr) == 0;
    if (eq(u, "/api/sources/search"))  { sa_serve(c, hm, SA_SEARCH, NULL, sa_op, NULL); return; }
    if (eq(u, "/api/sources/category-values")) { sa_serve(c, hm, SA_CATVALUES, NULL, sa_op, NULL); return; }
    if (eq(u, "/api/collectors"))      { sa_serve(c, hm, SA_COLLECTORS, NULL, sa_op, NULL); return; }
    { char ck[128];
      if (seg(u, "/api/collectors/", "", ck, sizeof ck)) { sa_serve(c, hm, SA_COLLECTOR, ck, sa_op, NULL); return; }
      char sid[256];
      if (seg(u, "/api/sources/", "/detail", sid, sizeof sid))  {
        /* A member's page reads its workspace's rows and the shared corpus;
         * a workspace that cannot be resolved (none, or not a member of the
         * one named) gets the shared corpus only: never wider. */
        tenant_ctx dtc = {0};
        if (!sa_op && tenant_resolve_hm(hm, &usr, &dtc, 0) != 0) dtc.tenant_id[0] = 0;
        sa_serve(c, hm, SA_DETAIL, sid, sa_op, sa_op ? NULL : dtc.tenant_id);
        return;
      }
      if (seg(u, "/api/sources/", "/summary", sid, sizeof sid)) { sa_serve(c, hm, SA_SUMMARY, sid, sa_op, NULL); return; }

      /* ---- per-source operator settings (core/source_settings.c).
       * GET is plain-auth: the page shows what is configured, and the key set,
       * bounds and defaults are not secrets. WRITING is operator-gated and
       * audited, because these knobs decide how much memory and how large a
       * transfer one collector run may spend on this deployment's machine. */
      if (seg(u, "/api/sources/", "/settings", sid, sizeof sid)) {
        if (hm->method.len == 3 && memcmp(hm->method.buf, "GET", 3) == 0) {
          char *body = source_settings_json(g_db, sid,
                                            opgate_check(&usr) == 0);
          reply_json(c, body ? 200 : 500,
                     body ? body : "{\"error\":\"server_error\"}");
          free(body);
          return;
        }
        if (hm->method.len == 3 && memcmp(hm->method.buf, "PUT", 3) == 0) {
          /* operator: enforced by the route table (source-settings-put),
           * which answers with the same {"error":"operator_required"}. */
          char *bdy = NULL;
          if (hm->body.len) { bdy = malloc(hm->body.len + 1);
            if (bdy) { memcpy(bdy, hm->body.buf, hm->body.len);
                       bdy[hm->body.len] = 0; } }
          cJSON *jb = bdy ? cJSON_Parse(bdy) : NULL;
          free(bdy);
          const cJSON *kj = jb ? cJSON_GetObjectItem(jb, "key") : NULL;
          const cJSON *vj = jb ? cJSON_GetObjectItem(jb, "value") : NULL;
          const cJSON *ej = jb ? cJSON_GetObjectItem(jb, "enabled") : NULL;
          /* The value arrives as a JSON number or a string; both are rendered
           * to decimal text so source_settings_put() does one validation of
           * one representation rather than two of two. A double is used for
           * the number form because that is what cJSON stores, and a ceiling
           * in bytes is exact well past 512 MB in a double. */
          char vbuf[64] = {0};
          if (cJSON_IsNumber(vj))
            snprintf(vbuf, sizeof vbuf, "%lld", (long long)vj->valuedouble);
          else if (cJSON_IsString(vj) && vj->valuestring)
            snprintf(vbuf, sizeof vbuf, "%s", vj->valuestring);
          int enabled = cJSON_IsTrue(ej) ? 1 : 0;
          int rc = source_settings_put(
              g_db, sid,
              cJSON_IsString(kj) ? kj->valuestring : NULL,
              vbuf[0] ? vbuf : NULL, enabled,
              usr.id[0] ? usr.id : NULL);
          cJSON_Delete(jb);
          if (rc != 0) {
            const char *msg = rc == -1 ? "{\"error\":\"unknown_key\"}"
                            : rc == -2 ? "{\"error\":\"value_out_of_range\"}"
                            : rc == -3 ? "{\"error\":\"no_such_source\"}"
                                       : "{\"error\":\"server_error\"}";
            reply_json(c, rc == -3 ? 404 : rc == -4 ? 500 : 400, msg);
            return;
          }
          { char payload[256];
            snprintf(payload, sizeof payload,
                     "{\"key\":\"%s\",\"value\":\"%s\",\"enabled\":%s}",
                     cJSON_IsString(kj) ? kj->valuestring : "",
                     vbuf, enabled ? "true" : "false");
            /* "platform", usr.id — the convention every other
             * operator-gated write in this file uses: these knobs are a
             * deployment decision, not a tenant's data. */
            audit_write(g_db, "platform", usr.id,
                        "source.setting.put", sid, payload); }
          sa_drop_detail(sid);
          char *body = source_settings_json(g_db, sid, 1);  /* just passed the gate */
          reply_json(c, body ? 200 : 500,
                     body ? body : "{\"error\":\"server_error\"}");
          free(body);
          return;
        }
        reply_json(c, 405, "{\"error\":\"method_not_allowed\"}");
        return;
      }
    }

    /* GET /api/sources — full source registry/probe rows. */
    if (eq(u, "/api/sources")) {
      sem_spawn(c, hm, sources_list_route, "", "", opgate_check(&usr) == 0);
      return;
    }

    /* GET /api/layers — the layer TAXONOMY (v2): curated rows from
     * core/layers.def (data_type + modality declared), declared layers from
     * source .layer fields, and the generated per-record_type catch-all that
     * keeps every geocoded intel_items row reachable. Bare array (v1 shape);
     * contract fixture tests/contract/_api_layers_v2.json. */
    if (eq(u, "/api/layers")) {
      /* The cached listing is the shared corpus; the caller's workspace adds
       * its own rows (layers_for_tenant), so the tenant is resolved here. */
      tenant_ctx lytc;
      if (tenant_or_reply(c, hm, &usr, &lytc) != 0) return;
      sem_spawn(c, hm, layers_list_route, lytc.tenant_id, "",
                opgate_check(&usr) == 0);
      return;
    }

    /* GET /api/countries/at?lat=&lon= — the ACTIVE country for a map centre
     * (core/countrygeo.h's point rule: inside a polygon, else the nearest
     * coast within 200 nmi, else none) + its neighbours and the layer-panel
     * scope. GET /api/countries — the whole neighbour table
     * (data/geo/country_neighbours.tsv). Offline, compiled-in data; cheap. */
    if (eq(u, "/api/countries/at")) {
      char la[32] = {0}, lo[32] = {0};
      if (hs_get_var(&hm->query, "lat", la, sizeof la) <= 0 ||
          hs_get_var(&hm->query, "lon", lo, sizeof lo) <= 0) {
        reply_json(c, 400, "{\"error\":\"lat and lon are required\"}");
        return;
      }
      char *e1 = NULL, *e2 = NULL;
      double dla = strtod(la, &e1), dlo = strtod(lo, &e2);
      char *b = (e1 && !*e1 && e2 && !*e2) ? countrygeo_at_json(dla, dlo) : NULL;
      if (!b) { reply_json(c, 400, "{\"error\":\"lat/lon out of range\"}"); return; }
      reply_json(c, 200, b); free(b);
      return;
    }
    if (eq(u, "/api/countries")) {
      char *b = countrygeo_table_json();
      if (!b) { reply_json(c, 500, "{\"error\":\"country table unavailable\"}"); return; }
      reply_json(c, 200, b); free(b);
      return;
    }

    /* GET /api/status — per-source health + credential configuration.
     * Plain-auth, but operators additionally get the breach catalog inlined so
     * the Sources screen can show breaches beside real collectors. Ordinary
     * users get exactly the payload they always got (no 403, and none of the
     * ~1k extra rows), so this is a silent widening rather than a new gate. */
    if (eq(u, "/api/status")) {
      fleet_arg fa = {0};
      fa.kind = FLEET_STATUS;
      fa.op   = (opgate_check(&usr) == 0);
      fleet_params(hm, &fa);
      fleet_serve(c, &fa);
      return;
    }

    /* GET /api/metrics — Prometheus text exposition (OPS-14), platform
     * operator only: registry shape and run volume are operational detail,
     * and the route is meant for a scraper holding an operator token. Two
     * indexed one-hour COUNTs over fetch_log; no sem_spawn needed. */
    if (eq(u, "/api/metrics")) {
      if (hm->method.len != 3 || memcmp(hm->method.buf, "GET", 3) != 0) {
        reply_json(c, 405, "{\"error\":\"method_not_allowed\"}"); return; }
      /* operator: enforced by the route table (metrics) */
      char *mb = metricsapi_render(g_db);
      if (!mb) { reply_json(c, 500, "{\"error\":\"server_error\"}"); return; }
      char hb[CORS_HDR_MAX + 96];
      snprintf(hb, sizeof hb, "Content-Type: text/plain; version=0.0.4; "
               "charset=utf-8\r\n%s", cors_h(c));
      hs_reply(c, 200, hb, "%s", mb);
      free(mb);
      return;
    }

    /* GET /api/intel/sources — registry × intel_items aggregates. Same shape
     * and the same reasons as /api/status above. */
    if (eq(u, "/api/intel/sources")) {
      fleet_arg fa = {0};
      fa.kind = FLEET_INTEL_SOURCES;
      fa.op   = (opgate_check(&usr) == 0);      /* only gates ?all=1 here */
      fleet_params(hm, &fa);
      fleet_serve(c, &fa);
      return;
    }

    /* GET /api/intel/items — paginated feed; honors source/q/lang/since/
     * until/tag/record_type/sub_source_id/has_geom/cursor (intelStore
     * .listItems parity). Per-source drill-down depends on ?source=. */
    if (eq(u, "/api/intel/items")) {
      if (intel_query_is_breach(hm) && breach_gate(c, &usr)) return;
      /* roadmap 32 — ?near=lat,lon[&radius_m=]. A distinct query MODE, not a
       * filter on the existing one: it orders by distance, so it cannot share
       * the published_at keyset cursor. Dispatched before intel_items_run so
       * the two never half-apply each other's semantics. Tenant-resolved
       * because nearapi_items() scopes rows to the caller's tenant. */
      { char nv[128] = {0};
        if (hs_get_var(&hm->query, "near", nv, sizeof nv) > 0) {
          tenant_ctx tc;
          if (tenant_or_reply(c, hm, &usr, &tc) != 0) return;
          /* With q it ranks the radius by similarity to q, which embeds:
           * off-loop (nearapi_items_route; FTS fallback inside). */
          /* Without q it is still a bounding-box scan of up to 200,000 rows
           * and then a lookup per result — a worker's job either way. The
           * 1023-byte limit the inline path put on the query string is kept. */
          if (hm->query.len >= 1024) {
            reply_json(c, 414, "{\"error\":\"query_string_too_long\"}"); return; }
          sem_spawn(c, hm, nearapi_items_route, tc.tenant_id, nv,
                    opgate_check(&usr) == 0);
          return;
        } }
      if (intel_sort_hybrid(c, hm, &usr)) return;
      int qtl = 0, ist = 200;
      tenant_ctx itc;
      if (tenant_or_reply(c, hm, &usr, &itc) != 0) return;
      if (intel_sort_is_ranked(hm) || intel_feed_scans(hm)) {
        sem_spawn(c, hm, intel_items_route, itc.tenant_id, "", 0);
        return;
      }
      char *body = intel_items_run(hm, itc.tenant_id, &qtl, &ist);
      if (qtl) { reply_json(c, 414,
        "{\"error\":\"filter_too_long\",\"detail\":\"a query parameter exceeded "
        "its maximum length; half a filter set cannot be honoured\"}"); return; }
      if (!body) { reply_json(c, 500, "{\"error\":\"failed_to_list_intel_items\"}"); return; }
      if (ist != 200) { reply_json(c, ist, body); free(body); return; }
      /* Post-passes over the envelope intelapi already built, so every filter,
       * the FTS branch and the keyset cursor keep working untouched. Both
       * return NULL for the default/no-op case, in which case the original
       * bytes ship unchanged — existing clients see no difference. */
      /* collapse=1 is now applied inside intelapi_list_items (rank-aware). */
      body = intel_lang_view(hm, body);                      /* roadmap 29 */
      reply_json(c, 200, body);
      free(body);
      return;
    }

    /* Item sub-routes — must precede the /:uid catch-all so the suffix isn't
     * swallowed into the uid. Own buffer since `p` is declared further down. */
    {
      char pe[600];   /* seg() URL-decodes the segment into pe — already decoded */
      /* Every sub-route below answers about ONE item, so it must first be an
       * item the caller may see — the same "this tenant + the shared corpus"
       * rule as GET /api/intel/items/:uid. These were plain-auth reads keyed
       * only on the uid, so /evidence listed another workspace's
       * `upload:<id>` custody rows and /entities a private search run's
       * entities to anyone who could name the uid. Breach uids keep their
       * own operator gate; operators are unscoped as everywhere else. */
      int item_sub = seg(u, "/api/intel/items/", "/evidence", pe, sizeof pe) ||
                     seg(u, "/api/intel/items/", "/entities", pe, sizeof pe) ||
                     seg(u, "/api/intel/items/", "/media", pe, sizeof pe);
      /* A breach uid skips the tenant check below because the breach corpus
       * has its own gate — so /media and /evidence must APPLY that gate, or
       * any signed-in user could list a breach record's media and custody
       * rows. (/entities answers breach chips only to operators itself.) */
      if (item_sub && strncmp(pe, "breach:", 7) == 0) {
        char pe2[600];
        if (!seg(u, "/api/intel/items/", "/entities", pe2, sizeof pe2) &&
            breach_gate(c, &usr)) return;
      }
      if (item_sub && strncmp(pe, "breach:", 7) != 0 && opgate_check(&usr) != 0) {
        tenant_ctx vtc;
        if (tenant_or_reply(c, hm, &usr, &vtc) != 0) return;
        int visible = 0;
        if (strncmp(pe, "upload:", 7) == 0) {
          sqlite3_stmt *vs;
          if (sqlite3_prepare_v2(g_db->h, "SELECT 1 FROM uploads WHERE id=?1 "
                                 "AND tenant_id=?2", -1, &vs, NULL) == SQLITE_OK) {
            sqlite3_bind_text(vs, 1, pe + 7, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(vs, 2, vtc.tenant_id, -1, SQLITE_TRANSIENT);
            visible = sqlite3_step(vs) == SQLITE_ROW;
            sqlite3_finalize(vs);
          }
        } else {
          char *vb = intelapi_item_by_uid_tenant(g_db, pe, vtc.tenant_id);
          visible = vb != NULL;
          free(vb);
        }
        /* The same 404 as a missing item: whether another workspace holds
         * this uid is not this caller's to learn. */
        if (!visible) { reply_json(c, 404, "{\"error\":\"not_found\"}"); return; }
      }
      /* GET /api/intel/items/:uid/entities — entities mentioned in an item
       * (works for both breach records and normal intel items). Plain-auth read. */
      if (seg(u, "/api/intel/items/", "/entities", pe, sizeof pe)) {
        /* Breach-derived entity chips are operator-only: the sibling route
         * GET /api/intel/items/breach:<keyid> is breach_gate()d, and this one
         * returns the same cleartext identifier as a chip. */
        char *body = entityapi_item_entities_scoped(g_db, pe,
                                                    opgate_check(&usr) == 0);
        if (!body) { reply_json(c, 500, "{\"error\":\"failed_to_list_item_entities\"}"); return; }
        reply_json(c, 200, body); free(body); return;
      }
      /* GET /api/intel/items/:uid/media — EXIF / pHash / OCR for the item's
       * images (roadmap 27). Plain-auth read; returns derived metadata only,
       * never the image bytes (those live in the evidence blob store). */
      if (seg(u, "/api/intel/items/", "/media", pe, sizeof pe)) {
        char lv[16] = {0};
        int hl = hs_get_var(&hm->query, "limit", lv, sizeof lv);
        char *body = media_list_for_item(g_db, pe, hl > 0 ? atoi(lv) : 0);
        if (!body) { reply_json(c, 500, "{\"error\":\"failed_to_list_media\"}"); return; }
        reply_json(c, 200, body); free(body); return;
      }
      /* GET /api/intel/items/:uid/evidence?limit=&offset= — chain of custody
       * for the item (roadmap 17), offset-paged with a measured total. 100
       * per page by default, as before. Plain-auth read; raw bytes stay
       * operator-gated. */
      if (seg(u, "/api/intel/items/", "/evidence", pe, sizeof pe)) {
        char lv[16] = {0}, ov[16] = {0};
        int hl = hs_get_var(&hm->query, "limit", lv, sizeof lv);
        int ho = hs_get_var(&hm->query, "offset", ov, sizeof ov);
        char *body = evidence_list_for_item(g_db, pe, hl > 0 ? atoi(lv) : 100,
                                            ho > 0 ? atoi(ov) : 0);
        if (!body) { reply_json(c, 500, "{\"error\":\"failed_to_list_evidence\"}"); return; }
        reply_json(c, 200, body); free(body); return;
      }
      /* GET /api/intel/items/:uid/reveal — decrypt a breach record's leaked
       * secret(s). Operator-gated like /api/breach/search; breach uids only. */
      if (seg(u, "/api/intel/items/", "/reveal", pe, sizeof pe)) {
        if (breach_gate(c, &usr)) return;
        /* Audited, with a required ?reason= — breach_adapter_reveal_audited
         * writes the breach.reveal row before it decrypts anything. */
        char rsn[640] = {0}, ip[64] = {0};
        if (hs_get_var(&hm->query, "reason", rsn, sizeof rsn) == -3) {
          reply_json(c, 400, "{\"error\":\"reason_too_long\"}"); return; }
        req_client_ip(c, hm, ip, sizeof ip);
        int st = 500;
        char *body = breach_adapter_reveal_audited(g_db, pe, usr.id, usr.email,
                                                   rsn, ip, &st);
        reply_json(c, st, body ? body : "{\"error\":\"server_error\"}");
        free(body); return;
      }
      /* GET /api/intel/items/:uid/similar?k= — nearest rows to the item's
       * stored vector (semsearchapi_similar; no embedding call). Off-loop:
       * the KNN is an index scan. */
      if (seg(u, "/api/intel/items/", "/similar", pe, sizeof pe)) {
        tenant_ctx tc;
        if (tenant_or_reply(c, hm, &usr, &tc) != 0) return;
        sem_spawn(c, hm, semsearchapi_similar, tc.tenant_id, pe, opgate_check(&usr) == 0);
        return;
      }
    }

    /* GET /api/stories/:id — members of one story (core/storyapi.c). */
    if (starts(u, "/api/stories/") && u.len > 13 && u.len - 13 < 64) {
      char sid[64] = {0};
      memcpy(sid, u.buf + 13, u.len - 13);
      tenant_ctx tc;
      if (tenant_or_reply(c, hm, &usr, &tc) != 0) return;
      sem_spawn(c, hm, storyapi_get, tc.tenant_id, sid, opgate_check(&usr) == 0);
      return;
    }

    /* GET /api/intel/items/:uid  (uid is URL-encoded; may contain '|',':') */
    if (starts(u, "/api/intel/items/") && u.len > 17) {
      char enc[600] = {0}, uid[600] = {0};
      size_t n = u.len - 17;
      if (n >= sizeof enc) n = sizeof enc - 1;
      memcpy(enc, u.buf + 17, n);
      hs_url_decode(enc, strlen(enc), uid, sizeof uid, 0);
      /* "breach:<keyid>" reroutes into breach_adapter_item_by_uid() — same
       * corpus as /api/breach/search, so the same gate. */
      if (strncmp(uid, "breach:", 7) == 0 && breach_gate(c, &usr)) return;
      tenant_ctx itc;
      if (tenant_or_reply(c, hm, &usr, &itc) != 0) return;
      char *body = intelapi_item_by_uid_tenant(g_db, uid, itc.tenant_id);
      if (!body) { reply_json(c, 404, "{\"error\":\"not_found\"}"); return; }
      translate_note_view(g_db, uid);   /* scopes the translate pod (M3) */
      reply_json(c, 200, body);
      free(body);
      return;
    }
    /* ---- P7 Wave 1: self-contained DB-read routes ---- */
    char p[1024];

    /* GET /api/sources/:id/interval — how often THIS source runs and what
     * decided it (declared, measured, policy, override); PUT (platform
     * operator) {"interval_sec":N,"enabled":true|false} sets an interval for
     * this one source that outranks the system-wide policy; DELETE clears
     * it. Takes effect in the running scheduler without a restart
     * (core/source_interval.h). */
    if (seg(u, "/api/sources/", "/interval", p, sizeof p)) {
      int is_put = (hm->method.len == 3 && memcmp(hm->method.buf, "PUT", 3) == 0) ||
                   (hm->method.len == 4 && memcmp(hm->method.buf, "POST", 4) == 0);
      int is_del = hm->method.len == 6 && memcmp(hm->method.buf, "DELETE", 6) == 0;
      int oc = opgate_check(&usr);
      if (is_put || is_del) {
        /* operator: enforced by the route table (interval-set) */
        const char *err = NULL; int rc;
        if (is_del) rc = source_interval_clear(g_db, p, &err);
        else {
          char b[512] = {0};
          if (hm->body.len && hm->body.len < sizeof b) memcpy(b, hm->body.buf, hm->body.len);
          cJSON *j = cJSON_Parse(b);
          cJSON *iv = j ? cJSON_GetObjectItemCaseSensitive(j, "interval_sec") : NULL;
          cJSON *en = j ? cJSON_GetObjectItemCaseSensitive(j, "enabled") : NULL;
          cJSON *cl = j ? cJSON_GetObjectItemCaseSensitive(j, "clear") : NULL;
          if (cl && cJSON_IsTrue(cl)) rc = source_interval_clear(g_db, p, &err);
          else if (!iv || !cJSON_IsNumber(iv)) { err = "interval_sec (seconds, a number) is required"; rc = -1; }
          else if (!(iv->valuedouble >= 0 && iv->valuedouble <= 1e9) ||
                   iv->valuedouble != (double)(long)iv->valuedouble) {
            err = "interval_sec must be a whole number of seconds"; rc = -1;   /* 0.5 used to truncate to 0 */
          }
          else rc = source_interval_set(g_db, p, (long)iv->valuedouble, en ? cJSON_IsTrue(en) : 1, usr.email, &err);
          cJSON_Delete(j);
        }
        if (rc != 0) {
          char eb[320]; snprintf(eb, sizeof eb, "{\"error\":\"%s\"}", err ? err : "invalid interval");
          reply_json(c, registry_get(p) ? 400 : 404, eb); return;
        }
        /* The same change through /settings was audited and through this
         * route was not; one convention now (audit 2026-11-07). */
        { char payload[160];
          long nv = 0;
          if (!is_del) {
            cJSON *j = hm->body.len < 512
                       ? cJSON_ParseWithLength(hm->body.buf, hm->body.len) : NULL;
            cJSON *iv = j ? cJSON_GetObjectItemCaseSensitive(j, "interval_sec") : NULL;
            if (iv && cJSON_IsNumber(iv)) nv = (long)iv->valuedouble;
            cJSON_Delete(j);
          }
          snprintf(payload, sizeof payload, "{\"interval_sec\":%ld}", nv);
          audit_write(g_db, "platform", usr.id,
                      is_del || nv == 0 ? "source.interval.clear" : "source.interval.put",
                      p, payload); }
        sa_drop_detail(p);
      }
      char *body = source_interval_json(g_db, p, oc == 0);
      if (!body) { reply_json(c, 404, "{\"error\":\"Source not found\"}"); return; }
      reply_json(c, 200, body); free(body); return;
    }

    /* PUT /api/sources/:id/schedule  {"mode":"map_cron"|"search_only"} */
    if (seg(u, "/api/sources/", "/schedule", p, sizeof p)) {
      /* Per-source schedule mode sets server-wide collection cadence (not a
       * per-tenant setting), so it's a platform-operator decision — gate it
       * like /api/admin and /api/db rather than leaving it plain-auth. */
      /* operator: enforced by the route table (schedule-set) */
      char b[256] = {0};
      if (hm->body.len && hm->body.len < sizeof b)
        memcpy(b, hm->body.buf, hm->body.len);
      char *body = miscapi_set_schedule(g_db, p, b);
      if (!body) { reply_json(c, 404, "{\"error\":\"Source not found\"}"); return; }
      if (!strcmp(body, "\1bad")) { free(body);
        reply_json(c, 400, "{\"error\":\"mode must be map_cron or search_only\"}"); return; }
      if (!strcmp(body, "\1err")) { free(body);
        reply_json(c, 500, "{\"error\":\"schedule_update_failed\"}"); return; }
      /* The audit payload is a JSON object built from the accepted mode, not
       * the raw client body (which may not be JSON, and was "" for a body of
       * 256+ bytes) — review 2026-11-07. miscapi_set_schedule() has just
       * accepted the mode, so it is one of the two known values. */
      { char payload[96];
        cJSON *j = cJSON_Parse(b);
        const cJSON *mo = j ? cJSON_GetObjectItemCaseSensitive(j, "mode") : NULL;
        const char *mv = (cJSON_IsString(mo) && mo->valuestring) ? mo->valuestring : "";
        snprintf(payload, sizeof payload, "{\"mode\":\"%s\"}",
                 !strcmp(mv, "search_only") ? "search_only"
               : !strcmp(mv, "map_cron")    ? "map_cron" : "unknown");
        cJSON_Delete(j);
        audit_write(g_db, "platform", usr.id, "source.schedule.put", p, payload); }
      sa_drop_detail(p);
      reply_json(c, 200, body); free(body); return;
    }

    /* GET /api/sources/:id/logs  (before /:id) */
    if (seg(u, "/api/sources/", "/logs", p, sizeof p)) {
      /* Off-loop: a COUNT and a sort over every fetch_log row of the source.
       * An id longer than the worker's id field is refused, not truncated. */
      if (strlen(p) >= sizeof ((sem_arg *)0)->id) {
        reply_json(c, 414, "{\"error\":\"source_id_too_long\"}"); return; }
      sem_spawn(c, hm, source_detail_route, "", p, 1);
      return;
    }
    /* GET /api/sources/:id */
    if (seg(u, "/api/sources/", "", p, sizeof p)) {
      char *body = miscapi_source_by_id(g_db, p);
      if (!body) { reply_json(c, 404, "{\"error\":\"Source not found\"}"); return; }
      reply_json(c, 200, body); free(body); return;
    }

    /* GET /api/status/:id */
    /* POST /api/status/:id/probe and /consent. These two routes did not exist:
     * the probe_* columns and probe_consent have been in the schema and served
     * by statusapi since the Node port, but nothing ever wrote them, so the
     * iOS client's two probe controls 404'd unconditionally.
     *
     * Operator-only, and deliberately so: a probe makes the server issue an
     * outbound request and then persists a snippet of the reply into a row
     * every authenticated user can read. The URL is the source's own
     * registered endpoint, so this is not an SSRF primitive — but "which
     * source do I make the server fetch, and store the answer of" is still an
     * operator's decision, not a viewer's. These MUST precede the bare
     * /api/status/:id matcher below, which would otherwise swallow the tail. */
    if (seg(u, "/api/status/", "/probe", p, sizeof p)) {
      if (hm->method.len != 4 || memcmp(hm->method.buf, "POST", 4) != 0) {
        reply_json(c, 405, "{\"error\":\"method_not_allowed\"}"); return;
      }
      /* operator: enforced by the route table (status-probe) */
      /* Off-loop: this makes a live request to the source's own endpoint at a
       * 10 s timeout, and it writes (probe_* columns + the audit row), so the
       * worker takes its own connection. */
      {
        ob_arg oa = {0};
        oa.kind = OB_PROBE;
        /* Refuse rather than truncate — `p` is a decoded path segment of up to
         * 1023 bytes and oa.s1 is 256. A truncated id would probe (and write
         * probe_* columns on) whichever source happens to share the prefix,
         * and report it under the name the caller asked for. The /run route
         * next door refuses for exactly this reason. */
        if (snprintf(oa.s1, sizeof oa.s1, "%s", p) >= (int) sizeof oa.s1) {
          reply_json_err_id(c, 414, "source_id_too_long", p); return;
        }
        snprintf(oa.who, sizeof oa.who, "%s", usr.id);   /* fixed array */
        if (ob_offload(c, &oa)) return;
      }
      int st = 200;
      char *body = statusapi_probe(g_db, p, &st);
      if (!body) { reply_json(c, 500, "{\"error\":\"probe_failed\"}"); return; }
      audit_write(g_db, "platform", usr.id, "source.probe", p, NULL);
      reply_json(c, st, body); free(body); return;
    }
    if (seg(u, "/api/status/", "/consent", p, sizeof p)) {
      if (hm->method.len != 4 || memcmp(hm->method.buf, "POST", 4) != 0) {
        reply_json(c, 405, "{\"error\":\"method_not_allowed\"}"); return;
      }
      /* operator: enforced by the route table (status-consent) */
      cJSON *jb = hm->body.len ? cJSON_ParseWithLength(hm->body.buf, hm->body.len) : NULL;
      cJSON *jc = jb ? cJSON_GetObjectItem(jb, "consent") : NULL;
      int consent = cJSON_IsBool(jc) ? cJSON_IsTrue(jc) : 0;
      if (!cJSON_IsBool(jc)) {
        if (jb) cJSON_Delete(jb);
        reply_json(c, 400, "{\"error\":\"body must be {\\\"consent\\\":true|false}\"}");
        return;
      }
      cJSON_Delete(jb);
      int st = 200;
      char *body = statusapi_set_consent(g_db, p, consent, &st);
      if (!body) { reply_json(c, 500, "{\"error\":\"consent_failed\"}"); return; }
      audit_write(g_db, "platform", usr.id, "source.probe.consent", p, NULL);
      reply_json(c, st, body); free(body); return;
    }
    if (seg(u, "/api/status/", "", p, sizeof p)) {
      /* Off-loop: answering for ONE source runs the whole-corpus aggregates
       * (intel_items GROUP BY source_id, 30 days of fetch_log). */
      if (strlen(p) >= sizeof ((sem_arg *)0)->id) {
        reply_json(c, 414, "{\"error\":\"source_id_too_long\"}"); return; }
      sem_spawn(c, hm, source_detail_route, "", p, 0);
      return;
    }

    /* GET /api/layers/:layerId/geojson?limit=&offset= — the REAL fused
     * FeatureCollection for a layer (this was a permanent-[] stub while the
     * point data hid behind per-source /api/data ids). Bounded with in-band
     * records_available/truncated/next_offset meta; limit/offset page the
     * rest (dataapi.h). */
    if (seg(u, "/api/layers/", "/geojson", p, sizeof p)) {
      /* Off-loop (API-07): a COUNT(*) over the layer predicate plus up to
       * 50,000 features of per-row JSON parsing is not an event-loop job. */
      tenant_ctx ltc;
      if (tenant_or_reply(c, hm, &usr, &ltc) != 0) return;
      sem_spawn(c, hm, layer_geojson_route, ltc.tenant_id, p, 0);
      return;
    }

    /* GET /api/intel/semantic?q=&mode=hybrid|vector&limit=&k=[&source=a,b
     * &record_type=&since=&until=&lang=&bbox=w,s,e,n] — vector /
     * hybrid (RRF) search over the sqlite-vec index (core/semsearchapi.c),
     * which parses the query string itself. Tenant-resolved: the KNN runs
     * inside the caller's tenant partitions + the shared corpus. */
    if (eq(u, "/api/intel/semantic")) {
      tenant_ctx tc;
      if (tenant_or_reply(c, hm, &usr, &tc) != 0) return;
      sem_spawn(c, hm, semsearchapi_http, tc.tenant_id, "", opgate_check(&usr) == 0);
      return;
    }

    /* GET /api/intel/search — alias of /api/intel/items */
    if (eq(u, "/api/intel/search")) {
      if (intel_query_is_breach(hm) && breach_gate(c, &usr)) return;
      if (intel_sort_hybrid(c, hm, &usr)) return;
      int qtl = 0, ist = 200;
      tenant_ctx itc;
      if (tenant_or_reply(c, hm, &usr, &itc) != 0) return;
      if (intel_sort_is_ranked(hm) || intel_feed_scans(hm)) {
        sem_spawn(c, hm, intel_items_route, itc.tenant_id, "", 0);
        return;
      }
      char *body = intel_items_run(hm, itc.tenant_id, &qtl, &ist);
      if (qtl) { reply_json(c, 414,
        "{\"error\":\"filter_too_long\",\"detail\":\"a query parameter exceeded "
        "its maximum length; half a filter set cannot be honoured\"}"); return; }
      if (!body) { reply_json(c, 500, "{\"error\":\"failed_to_list_intel_items\"}"); return; }
      if (ist != 200) { reply_json(c, ist, body); free(body); return; }
      body = intel_lang_view(hm, body);
      reply_json(c, 200, body); free(body); return;
    }

    /* POST /api/intel/sources/:id/run — port of routes/intel.js: trigger a
     * registered source NOW; its output upserts via the real intel_sink
     * (== Node mirrorCollectorOutput). registry_get→404 no_collector_
     * registered; single-flight→409 run_in_flight; run rc<0→500. `ingested`
     * = new-row delta (lower bound — idempotent upsert-updates aren't
     * counted; the C sink returns no per-run counts). */
    if (seg(u, "/api/intel/sources/", "/run", p, sizeof p)) {
      /* POST only. This route is a write — one observed GET ingested 474 rows
       * — and without the guard any link-prefetching client, crawler or
       * browser history restore mutates the corpus. 14 sibling routes already
       * carry this exact guard; this was simply not among them. */
      if (hm->method.len != 4 || memcmp(hm->method.buf, "POST", 4) != 0) {
        reply_json(c, 405, "{\"error\":\"method_not_allowed\"}"); return;
      }
      const source_def *d = registry_get(p);
      /* Optional body {"entity": "..."} — what an entity pivot is asked about.
       * Bounded; a pivot with no entity is refused rather than run, because
       * hpengine answers it with rc=0 and a stderr line, which the caller
       * would read as "ran, found nothing" (house rule 1's invisible nothing). */
      char ent[520] = {0};
      if (d) {
        if (hm->body.len > 4096) {
          reply_json_err_id(c, 413, "body_too_large", p); return;
        }
        if (hm->body.len) {
          char *bb = malloc(hm->body.len + 1);
          if (!bb) { reply_json(c, 500, "{\"error\":\"oom\"}"); return; }
          memcpy(bb, hm->body.buf, hm->body.len); bb[hm->body.len] = 0;
          cJSON *jb = cJSON_Parse(bb);
          free(bb);
          if (!jb || !cJSON_IsObject(jb)) {
            if (jb) cJSON_Delete(jb);
            reply_json_err_id(c, 400, "invalid_json_body", p); return;
          }
          cJSON *je = cJSON_GetObjectItem(jb, "entity");
          if (je && !cJSON_IsNull(je)) {
            if (!cJSON_IsString(je) || !je->valuestring) {
              cJSON_Delete(jb);
              reply_json_err_id(c, 400, "entity_must_be_a_string", p); return;
            }
            size_t el = strlen(je->valuestring);
            if (el >= 512) {
              cJSON_Delete(jb);
              reply_json_err_id(c, 400, "entity_too_long", p); return;
            }
            memcpy(ent, je->valuestring, el + 1);
          }
          cJSON_Delete(jb);
        }
        /* trim: an all-blank entity is no entity */
        size_t el = strlen(ent), st0 = 0;
        while (el > 0 && (ent[el-1]==' '||ent[el-1]=='\t'||ent[el-1]=='\r'||ent[el-1]=='\n')) ent[--el] = 0;
        while (ent[st0]==' '||ent[st0]=='\t'||ent[st0]=='\r'||ent[st0]=='\n') st0++;
        if (st0) memmove(ent, ent + st0, strlen(ent + st0) + 1);
        const int pivot = registry_is_entity_pivot(d);
        if (sched_is_pod(d) && ent[0]) {
          reply_json_err_id(c, 400, "entity_not_accepted", p); return;
        }
        if (pivot && !ent[0]) {
          cJSON *e = cJSON_CreateObject();
          cJSON_AddStringToObject(e, "error", "needs_entity");
          cJSON_AddStringToObject(e, "source_id", p);
          cJSON_AddStringToObject(e, "detail", "this source is an entity pivot: "
            "POST {\"entity\":\"...\"} to run it for one subject");
          char *eb = cJSON_PrintUnformatted(e); cJSON_Delete(e);
          reply_json(c, 422, eb ? eb : "{\"error\":\"needs_entity\"}");
          free(eb); return;
        }
        if (!pivot && ent[0]) {
          reply_json_err_id(c, 400, "entity_not_accepted", p); return;
        }
      }
      {
        hs_str *xt = hs_get_header(hm, "X-Tenant-Id");
        char xtid[128] = {0};
        if (xt && xt->len < sizeof xtid) { memcpy(xtid, xt->buf, xt->len); xtid[xt->len] = 0; }
        char rk[160], gb[256];
        snprintf(rk, sizeof rk, "run:%s", usr.id);
        int gs = collector_run_gate(g_db, &usr, xtid, sched_is_pod(d), rk, gb, sizeof gb);
        if (gs) { reply_json(c, gs, gb); return; }
      }
      /* An entity run's rows belong to the caller's workspace (srcrun_attr_bind). */
      tenant_ctx rtc = {0};
      if (ent[0] && tenant_or_reply(c, hm, &usr, &rtc) != 0) return;
      /* Who ran what, in the chain: a run writes the shared corpus. */
      if (d) audit_write(g_db, "platform", usr.id, "collector.run", p, NULL);
      /* `p` is a URL-DECODED path segment of up to 1023 bytes, so it can carry
       * a literal '"' (from %22) and it can outrun any fixed body buffer. The
       * snprintf pair that used to build these two replies did neither escape
       * nor check its return: %22 injected attacker-chosen keys into the JSON,
       * and a 206-byte id truncated the body mid-string. Build it with cJSON,
       * which escapes and sizes itself. */
      if (!d) { reply_json_err_id(c, 404, "no_collector_registered", p); return; }
      {
        const char *need = run_gate_before(d);
        if (need) {
          char *gj = run_gated_json(p, need, 0);
          reply_json(c, 200, gj ? gj : "{\"ran\":false,\"state\":\"gated\"}");
          free(gj);
          return;
        }
      }
      if (!run_begin(p)) { reply_json_err_id(c, 409, "run_in_flight", p); return; }
      /* Admission comes AFTER run_begin so the single-flight slot is released
       * on refusal (run_end below), and before the allocation so a refused
       * request costs nothing. */
      if (!worker_admit()) { run_end(p); reply_busy(c); return; }
      srcrun_arg *ra = calloc(1, sizeof *ra);
      if (ra) {
        ra->mgr = c->mgr; ra->cid = c->id; ra->db = g_db; ra->d = d;
        snprintf(ra->entity, sizeof ra->entity, "%s", ent);
        snprintf(ra->tenant, sizeof ra->tenant, "%s", rtc.tenant_id);
        /* `p` is up to 1023 bytes and ra->id is 128. registry_get() has
         * already matched it against a real registration (the longest id in
         * the tree is under 40 chars), so this cannot fire — but refusing
         * beats truncating: run_begin() took the FULL id, run_end() would
         * then release a DIFFERENT one and leak the single-flight guard for
         * the life of the process, and si_count() would measure the ingest
         * delta of whatever source shares the truncated prefix. */
        if (snprintf(ra->id, sizeof ra->id, "%s", p) >= (int)sizeof ra->id) {
          free(ra); run_end(p); worker_release();
          reply_json_err_id(c, 414, "source_id_too_long", p);
          return;
        }
        pthread_t th;
        if (worker_spawn(&th, srcrun_thread, ra) == 0) {
          pthread_detach(th);
          return;      /* reply deferred to HS_EV_WAKEUP — loop stays free */
        }
        free(ra);
      }
      worker_release();          /* never spawned; the slot is not ours */
      /* Thread spawn failed (rare): fall back to running inline rather than
       * dropping the request, and release the single-flight slot either way. */
      {
        /* Its own connection, for srcrun_thread's reason (emit()'s
         * BEGIN/COMMIT must not interleave with the loop's transactions on
         * g_db) and so an entity run's rows can be attributed to the
         * caller's workspace, which is never done on the shared handle. */
        db_handle rown;
        db_handle *rdb = db_worker_open(&rown, g_db);
        if (srcrun_attr_bind(rdb, g_db, ent, rtc.tenant_id) < 0) {
          db_worker_close(&rown);
          run_end(p);
          reply_json(c, 503, "{\"ran\":false,\"error\":\"attribution_unavailable\","
                     "\"detail\":\"the records this entity run would store could "
                     "not be attributed to your workspace, so nothing was run\"}");
          return;
        }
        uint64_t t0 = hs_millis();
        long long before = si_count(rdb, p);
        long long fbefore = si_count_findings(rdb, p);
        http_credential_refusal_reset();
        int rc = scheduler_run_source(rdb, d, ent[0] ? ent : NULL);
        const char *refused_for = http_credential_refusal();
        long long delta = si_count(rdb, p) - before;
        if (delta < 0) delta = 0;
        int found = si_count_findings(rdb, p) > fbefore;
        db_worker_close(&rown);
        run_end(p);
        if (rc < 0) {
          reply_json_err_id(c, 500, "collector_run_failed", p); return;
        }
        if (refused_for && !found) {
          char *gj = run_gated_json(p, refused_for, 1);
          reply_json(c, 200, gj ? gj : "{\"ran\":true,\"state\":\"gated\"}");
          free(gj);
          return;
        }
        /* Same reason as the two replies above: `p` is decoded, so it is
         * neither guaranteed JSON-safe nor guaranteed to fit a fixed body. */
        cJSON *ok = cJSON_CreateObject();
        cJSON_AddBoolToObject(ok, "ran", 1);
        cJSON_AddStringToObject(ok, "source_id", p);
        cJSON_AddNumberToObject(ok, "ingested", (double)delta);
        cJSON_AddNumberToObject(ok, "duration_ms",
                                (double)(hs_millis() - t0));
        cJSON_AddNullToObject(ok, "kind");
        cJSON_AddNullToObject(ok, "meta");
        char *b = cJSON_PrintUnformatted(ok);
        cJSON_Delete(ok);
        reply_json(c, 200, b ? b : "{\"ran\":true}");
        free(b);
      }
      return;
    }

    /* GET /api/follow/recent — platform-operator only. DIVERGES from Node
     * (index.js mounts /api/follow with NO requirePlatformOperator); gated
     * here by product decision, same opgate triad as /api/db,/api/admin. */
    if (eq(u, "/api/follow/recent")) {
      /* operator: enforced by the route table (follow-recent). Run history
       * from fetch_log, off the loop (follow_recent_route). */
      sem_spawn(c, hm, follow_recent_route, "", "", 1);
      return;
    }

    /* ---- /api/admin/\* and /api/db/\* — requirePlatformOperator ---- */
    if (starts(u,"/api/admin/") ||
        eq(u,"/api/db/tables") || starts(u,"/api/db/tables/") ||
        eq(u,"/api/db/scheduler")) {
      /* operator: enforced by the route table. Every /api/admin/(any) and
       * /api/db/(any) row is RG_OPERATOR (tests/unit/test_routes.c pins it), and a
       * path with no row never gets here, so the check that used to open this
       * block is redundant and gone. */

      /* GET /api/admin/routes — the route table itself: method, path, gate,
       * where it runs. Answers "which door has which lock" without reading
       * the chain. */
      if (eq(u,"/api/admin/routes")) {
        char *b = routes_json();
        if (!b) { reply_json(c, 500, "{\"error\":\"server_error\"}"); return; }
        reply_json(c, 200, b); free(b); return;
      }

      /* Roadmap 29 — corpus-wide JA→EN backfill. Deliberately behind the
       * PLATFORM OPERATOR gate, not a tenant owner/admin check: translate_run
       * has no tenant predicate (it is background maintenance over the whole
       * intel_items table), so letting any one tenant's owner start a global
       * job would be a privilege error. The 202 carries a request_id that
       * streams over the existing pre-auth SSE route /api/search/stream/:id,
       * since the job reports through core/progress.h. Never automatic. */
      if (eq(u,"/api/admin/translate/backfill")) {
        int status = 200; char *body = NULL;
        if (hm->method.len == 3 && memcmp(hm->method.buf, "GET", 3) == 0) {
          /* Off-loop: counts the whole untranslated backlog. */
          sem_spawn(c, hm, misc_scan_route, "", "", 4);
          return;
        } else if (hm->method.len == 4 && memcmp(hm->method.buf, "POST", 4) == 0) {
          /* Off-loop too: the start probes the model (misc_scan_route op 6).
           * The request is audited here, on the loop, where the caller is. */
          audit_write(g_db, "platform", usr.id, "translate.backfill.start", "translate", NULL);
          sem_spawn(c, hm, misc_scan_route, "", "", 6);
          return;
        } else if (hm->method.len == 6 && memcmp(hm->method.buf, "DELETE", 6) == 0) {
          body = translate_backfill_cancel(&status);
          audit_write(g_db, "platform", usr.id, "translate.backfill.cancel", "translate", NULL);
        } else {
          reply_json(c, 405, "{\"error\":\"method_not_allowed\"}"); return;
        }
        if (!body) { reply_json(c, status, "{\"error\":\"server_error\"}"); return; }
        reply_json(c, status, body); free(body); return;
      }

      /* Which ffmpeg answered, and whether it ran at all. "available: true"
       * is not much help when two are installed, and the honest answer to
       * "why is RTSP capture failing" is usually here. */
      /* Layer-assignment proposals (core/sourceindexapi.h): an index scan,
       * off the loop. Read-only. */
      if (eq(u,"/api/admin/layers/review")) {
        sem_spawn(c, hm, sourceindexapi_layers_review, "", "", 1);
        return;
      }
      /* Proposed duplicate camera feeds (core/camera_dupes.h): every camera's
       * latest frame and some vectors, off the loop. Read-only. */
      if (eq(u,"/api/admin/cameras/duplicates")) {
        sem_spawn(c, hm, camera_dupes_route, "", "", 1);
        return;
      }
      if (eq(u,"/api/admin/ffmpeg/capabilities")) {
        sem_spawn(c, hm, ffmpeg_caps_route, "", "", 1);
        return;
      }

      /* Embedding-similarity thresholds (core/thresholds.h): list every
       * registered cut-off with the value in force and where it came from,
       * and set or reset an operator override. Applies on the next
       * threshold_get() — no restart. Audited ("threshold.set"/".reset"). */
      if (eq(u,"/api/admin/thresholds")) {
        if (hs_strcmp(hm->method, hs_cstr("GET")) != 0) {
          reply_json(c,405,"{\"error\":\"method_not_allowed\"}"); return; }
        char *b = threshold_list_json();
        if (!b) { reply_json(c,500,"{\"error\":\"server_error\"}"); return; }
        reply_json(c,200,b); free(b); return;
      }
      {
        char tkey[64] = {0};
        if (seg(u,"/api/admin/thresholds/","",tkey,sizeof tkey)) {
          if (hs_strcmp(hm->method, hs_cstr("PUT")) != 0) {
            reply_json(c,405,"{\"error\":\"method_not_allowed\"}"); return; }
          int st = 200;
          char *b = thresholds_api_put(g_db, tkey, hm->body.buf, hm->body.len,
                                       usr.id, &st);
          if (!b) { reply_json(c,500,"{\"error\":\"server_error\"}"); return; }
          reply_json(c,st,b); free(b); return;
        }
      }

      /* collector_ttls (core/collector_ttl.h): the per-source cache TTL the
       * /api/data and source-list readers use, which nothing wrote. Same gate
       * as the thresholds above (this whole block); every write audited. */
      if (eq(u,"/api/admin/collector-ttls")) {
        if (hs_strcmp(hm->method, hs_cstr("GET")) != 0) {
          reply_json(c,405,"{\"error\":\"method_not_allowed\"}"); return; }
        int st = 200;
        char *b = collector_ttl_api_list(g_db, &st);
        if (!b) { reply_json(c,500,"{\"error\":\"server_error\"}"); return; }
        reply_json(c,st,b); free(b); return;
      }
      {
        char ckey[256] = {0};
        if (seg(u,"/api/admin/collector-ttls/","",ckey,sizeof ckey)) {
          int st = 200; char *b = NULL;
          if (hs_strcmp(hm->method, hs_cstr("GET")) == 0)
            b = collector_ttl_api_get(g_db, ckey, &st);
          else if (hs_strcmp(hm->method, hs_cstr("PUT")) == 0)
            b = collector_ttl_api_put(g_db, ckey, hm->body.buf, hm->body.len,
                                      usr.id, &st);
          else if (hs_strcmp(hm->method, hs_cstr("DELETE")) == 0)
            b = collector_ttl_api_delete(g_db, ckey, usr.id, &st);
          else { reply_json(c,405,"{\"error\":\"method_not_allowed\"}"); return; }
          if (!b) { reply_json(c,500,"{\"error\":\"server_error\"}"); return; }
          reply_json(c,st,b); free(b); return;
        }
      }

      /* llm_station_merges review queue (core/station_merges.h): the LLM
       * judge records 'pending' verdicts; only an approved same=1 row merges
       * on the clusterer's next run. Decisions audited. */
      if (eq(u,"/api/admin/station-merges")) {
        if (hs_strcmp(hm->method, hs_cstr("GET")) != 0) {
          reply_json(c,405,"{\"error\":\"method_not_allowed\"}"); return; }
        char sv[16]={0}, lv[16]={0}, ov[16]={0};
        hs_get_var(&hm->query,"status",sv,sizeof sv);
        int hl = hs_get_var(&hm->query,"limit",lv,sizeof lv);
        int ho = hs_get_var(&hm->query,"offset",ov,sizeof ov);
        int st = 200;
        char *b = station_merges_api_list(g_db, sv, hl>0?atoi(lv):0,
                                          ho>0?atoi(ov):0, &st);
        if (!b) { reply_json(c,500,"{\"error\":\"server_error\"}"); return; }
        reply_json(c,st,b); free(b); return;
      }
      {
        char mid[72] = {0}; int appr = -1;
        if (seg(u,"/api/admin/station-merges/","/approve",mid,sizeof mid)) appr = 1;
        else if (seg(u,"/api/admin/station-merges/","/reject",mid,sizeof mid)) appr = 0;
        if (appr >= 0) {
          if (hs_strcmp(hm->method, hs_cstr("POST")) != 0) {
            reply_json(c,405,"{\"error\":\"method_not_allowed\"}"); return; }
          int st = 200;
          char *b = station_merges_api_review(g_db, mid, appr, hm->body.buf,
                                              hm->body.len, usr.id, &st);
          if (!b) { reply_json(c,500,"{\"error\":\"server_error\"}"); return; }
          reply_json(c,st,b); free(b); return;
        }
      }

      /* Model picker (core/modelsapi.h). Off the loop: it lists a directory
       * that may sit on a slow mount, and a switch forks. */
      if (eq(u,"/api/admin/models")) {
        if (hs_strcmp(hm->method, hs_cstr("GET")) != 0) {
          reply_json(c,405,"{\"error\":\"method_not_allowed\"}"); return; }
        sem_spawn(c, hm, models_route, usr.id, "", 0);
        return;
      }
      {
        char mrole[32] = {0};
        if (seg(u,"/api/admin/models/","",mrole,sizeof mrole)) {
          if (hs_strcmp(hm->method, hs_cstr("PUT")) != 0) {
            reply_json(c,405,"{\"error\":\"method_not_allowed\"}"); return; }
          sem_spawn(c, hm, models_route, usr.id, mrole, 1);
          return;
        }
      }
      /* Kept 501, with the precise reason: the server never re-executes
       * itself (a self-restart from a request would drop every in-flight
       * collector run and SSE stream, and has nothing to come back with if
       * the new start fails). The service manager restarts it. */
      if (eq(u,"/api/admin/restart")) {
        reply_json(c,501,"{\"error\":\"not_implemented\",\"detail\":"
          "\"the native server does not restart itself; restart it through its "
          "service manager (systemctl restart japanosint, deploy/japanosint.service)\"}");
        return;
      }
      if (eq(u,"/api/admin/maintenance")) {
        /* Off-loop (maintenance_route): ~18 statements, each a scan of
         * collector_repair. NULL is a failed build, not an empty digest: 500,
         * never a 200 with no body (audit 2026-11-07; the same below). */
        sem_spawn(c, hm, maintenance_route, "", "", 0);
        return;
      }
      /* The next pages of the digest's and the pipeline view's lists:
       *   GET /api/admin/maintenance/lists/:name?hours=&limit=&offset=
       *   GET /api/admin/maintenance/source/:id/{fetch_log,anomalies,repairs}
       * Both answer {data, page:{limit,offset,count,total,has_more}, meta}. */
      {
        char lname[64]={0}, sid[128]={0};
        int mop = 0;
        if (seg(u,"/api/admin/maintenance/lists/","",lname,sizeof lname)) mop = 1;
        else if (seg(u,"/api/admin/maintenance/source/","/fetch_log",sid,sizeof sid)) mop = 3;
        else if (seg(u,"/api/admin/maintenance/source/","/anomalies",sid,sizeof sid)) mop = 4;
        else if (seg(u,"/api/admin/maintenance/source/","/repairs",sid,sizeof sid))   mop = 5;
        /* GET /api/admin/maintenance/source/:id — per-source pipeline detail */
        else if (seg(u,"/api/admin/maintenance/source/","",sid,sizeof sid))           mop = 2;
        if (mop) {
          sem_spawn(c, hm, maintenance_route, "", mop == 1 ? lname : sid, mop);
          return;
        }
      }
      /* POST repair/anomaly/source operator actions */
      {
        int is_post = (hs_strcmp(hm->method,hs_cstr("POST"))==0);
        char idb[128]={0}; int st=200; char *b=NULL;
        if (seg(u,"/api/admin/repairs/","/approve",idb,sizeof idb)) {
          if (!is_post){ reply_json(c,405,"{\"error\":\"method_not_allowed\"}"); return; }
          b=maintenance_repair_action(g_db,atol(idb),1,&st);
          /* Approve installs a URL override that steers collector fetches;
           * the revert below was audited and this was not (audit 2026-11-07). */
          if (st == 200) audit_write(g_db,"platform",usr.id,"collector.repair.approve",idb,b);
          reply_json(c,st,b); free(b); return;
        }
        if (seg(u,"/api/admin/repairs/","/reject",idb,sizeof idb)) {
          if (!is_post){ reply_json(c,405,"{\"error\":\"method_not_allowed\"}"); return; }
          b=maintenance_repair_action(g_db,atol(idb),0,&st);
          if (st == 200) audit_write(g_db,"platform",usr.id,"collector.repair.reject",idb,NULL);
          reply_json(c,st,b); free(b); return;
        }
        /* DELETE /api/admin/repairs/:id — undo an APPLIED url_swap. Approval
         * installs a runtime rewrite that steers every outbound fetch matching
         * the old URL; until now nothing called url_override_remove(), so a
         * repair merged onto the wrong endpoint could only be undone by hand-
         * editing the table and restarting. Audited like the approve path,
         * because it changes where collectors fetch from. */
        if (seg(u,"/api/admin/repairs/","",idb,sizeof idb)) {
          if (hm->method.len != 6 || memcmp(hm->method.buf,"DELETE",6) != 0) {
            reply_json(c,405,"{\"error\":\"method_not_allowed\"}"); return; }
          long rid = atol(idb);
          b = maintenance_repair_revert(g_db, rid, &st);
          if (st == 200) {
            char tgt[32];
            snprintf(tgt,sizeof tgt,"%ld",rid);
            audit_write(g_db,"platform",usr.id,"collector.repair.revert",tgt,b);
          }
          reply_json(c,st,b); free(b); return;
        }
        if (seg(u,"/api/admin/sources/","/unquarantine",idb,sizeof idb)) {
          if (!is_post){ reply_json(c,405,"{\"error\":\"method_not_allowed\"}"); return; }
          b=maintenance_unquarantine(g_db,idb,&st);
          if (st == 200) audit_write(g_db,"platform",usr.id,"source.unquarantine",idb,NULL);
          reply_json(c,st,b); free(b); return;
        }
        /* Roadmap 17 — the switch that makes evidence capture reachable.
         * sources.capture_evidence defaults to 0 and the capture hook fails
         * closed, so without this endpoint the whole chain-of-custody feature
         * is unreachable by any operator: correct-but-inert. Operator-gated
         * (we are inside the opgate block) and audited, because turning on
         * capture starts writing third-party content to local disk.
         *   POST   /api/admin/sources/:id/capture-evidence  → on
         *   DELETE /api/admin/sources/:id/capture-evidence  → off */
        if (seg(u,"/api/admin/sources/","/capture-evidence",idb,sizeof idb)) {
          int on;
          if (is_post) on = 1;
          else if (hm->method.len == 6 &&
                   memcmp(hm->method.buf, "DELETE", 6) == 0) on = 0;
          else { reply_json(c,405,"{\"error\":\"method_not_allowed\"}"); return; }
          sqlite3_stmt *cs;
          if (sqlite3_prepare_v2(g_db->h,
                "UPDATE sources SET capture_evidence=?1 WHERE id=?2",
                -1,&cs,NULL) != SQLITE_OK) {
            reply_json(c,500,"{\"error\":\"server_error\"}"); return; }
          sqlite3_bind_int(cs,1,on);
          sqlite3_bind_text(cs,2,idb,-1,SQLITE_TRANSIENT);
          int urc = sqlite3_step(cs);
          int ch = sqlite3_changes(g_db->h);
          sqlite3_finalize(cs);
          /* after a refused write sqlite3_changes() is the PREVIOUS statement's */
          if (urc != SQLITE_DONE) { reply_json(c,503,"{\"error\":\"database_busy\"}"); return; }
          if (ch == 0) { reply_json(c,404,"{\"error\":\"not_found\"}"); return; }
          /* The AUDIT payload has the same defect the reply below it was fixed
           * for, and it is worse here because an audit row is the record of
           * what an operator did: `%.80s` does not overflow and does not warn,
           * it silently cuts a 127-byte id (seg() decodes into char idb[128])
           * at 80 — so the audit trail names a DIFFERENT source than the one
           * whose evidence capture was just toggled. Built with cJSON for the
           * same reasons as the reply: it sizes itself and it escapes, and a
           * decoded %22 in the path segment would otherwise inject JSON keys
           * into the stored payload. */
          cJSON *ap = cJSON_CreateObject();
          cJSON_AddStringToObject(ap, "source_id", idb);
          cJSON_AddBoolToObject(ap, "enabled", on);
          char *pj = cJSON_PrintUnformatted(ap);
          cJSON_Delete(ap);
          audit_write(g_db, "platform", usr.id, "evidence.capture.toggle", idb,
                      pj ? pj : "{}");
          free(pj);
          /* Built with cJSON, not snprintf into char[128]: the fixed part of
           * this body is 45 characters and idb takes 127, so a source id past
           * 77 chars ran off the end and the client got JSON cut mid-token.
           * The %.80s cap was no answer either — that silently returns a
           * DIFFERENT source_id than the one just toggled. cJSON sizes itself
           * and escapes, which also closes the quote-injection the same file
           * fixed for the /run replies (a decoded %22 in the segment). */
          cJSON *ok = cJSON_CreateObject();
          cJSON_AddBoolToObject(ok,"ok",1);
          cJSON_AddStringToObject(ok,"source_id",idb);
          cJSON_AddBoolToObject(ok,"capture_evidence",on);
          char *okj = cJSON_PrintUnformatted(ok);
          cJSON_Delete(ok);
          reply_json(c,200,okj ? okj : "{\"error\":\"internal\"}");
          free(okj); return;
        }
        /* Roadmap 28 — the same reachability problem as capture-evidence:
         * capture_stills defaults to 0, so without a switch the feature is
         * inert. Cameras are intel_items rows with no tenant_id to authorize
         * against, hence operator-gated rather than tenant-scoped.
         *   POST   /api/admin/cameras/:uid/capture-stills  → on
         *   DELETE /api/admin/cameras/:uid/capture-stills  → off */
        if (seg(u,"/api/admin/cameras/","/capture-stills",idb,sizeof idb)) {
          int on;
          if (is_post) on = 1;
          else if (hm->method.len == 6 &&
                   memcmp(hm->method.buf, "DELETE", 6) == 0) on = 0;
          else { reply_json(c,405,"{\"error\":\"method_not_allowed\"}"); return; }
          sqlite3_stmt *cs;
          if (sqlite3_prepare_v2(g_db->h,
                "UPDATE intel_items SET capture_stills=?1 WHERE uid=?2",
                -1,&cs,NULL) != SQLITE_OK) {
            reply_json(c,500,"{\"error\":\"server_error\"}"); return; }
          sqlite3_bind_int(cs,1,on);
          sqlite3_bind_text(cs,2,idb,-1,SQLITE_TRANSIENT);
          int urc = sqlite3_step(cs);
          int ch = sqlite3_changes(g_db->h);
          sqlite3_finalize(cs);
          /* after a refused write sqlite3_changes() is the PREVIOUS statement's */
          if (urc != SQLITE_DONE) { reply_json(c,503,"{\"error\":\"database_busy\"}"); return; }
          if (ch == 0) { reply_json(c,404,"{\"error\":\"not_found\"}"); return; }
          /* Same fix as the evidence-capture audit payload above: a camera uid
           * reaches us decoded in a char[128], and `%.80s` would silently
           * record a different camera than the one that was toggled. */
          cJSON *ap = cJSON_CreateObject();
          cJSON_AddStringToObject(ap, "camera_id", idb);
          cJSON_AddBoolToObject(ap, "enabled", on);
          char *pj = cJSON_PrintUnformatted(ap);
          cJSON_Delete(ap);
          audit_write(g_db, "platform", usr.id, "camera.stills.toggle", idb,
                      pj ? pj : "{}");
          free(pj);
          /* Frames are only PRESERVED if the camera-stills source is also
           * opted into evidence capture — the module reuses that blob store
           * rather than building a second one, so the byte budget still
           * applies. Say so in the reply instead of leaving it to be
           * discovered when blob_path comes back NULL. */
          /* And the reply itself — the note text alone is 78 characters, so
           * char[256] plus a 127-byte uid was already tight, and the `%.80s`
           * that kept it inside the buffer told the caller it had toggled a
           * camera_id it had not named. cJSON sizes and escapes; identical to
           * how the capture-evidence reply above was resolved. */
          cJSON *ok = cJSON_CreateObject();
          cJSON_AddBoolToObject(ok,"ok",1);
          cJSON_AddStringToObject(ok,"camera_id",idb);
          cJSON_AddBoolToObject(ok,"capture_stills",on);
          cJSON_AddStringToObject(ok,"note",
            "raw frames also require capture_evidence on source 'camera-stills'");
          char *okj = cJSON_PrintUnformatted(ok);
          cJSON_Delete(ok);
          reply_json(c,200,okj ? okj : "{\"error\":\"internal\"}");
          free(okj); return;
        }
        if (seg(u,"/api/admin/anomalies/","/requeue",idb,sizeof idb)) {
          if (!is_post){ reply_json(c,405,"{\"error\":\"method_not_allowed\"}"); return; }
          b=maintenance_requeue_anomaly(g_db,atol(idb),&st);
          if (st == 200) audit_write(g_db,"platform",usr.id,"anomaly.requeue",idb,NULL);
          reply_json(c,st,b); free(b); return;
        }
      }
      /* ---- /api/admin/breach/\* — one-shot corpus fetch / ingest (async jobs)
       * + job status. Ingest/fetch run on detached threads (own DB connection),
       * so a multi-GB job never blocks the event loop. Operator-gated above. */
      if (eq(u,"/api/admin/breach/ingest") || eq(u,"/api/admin/breach/fetch")) {
        if (hs_strcmp(hm->method,hs_cstr("POST"))!=0) {
          reply_json(c,405,"{\"error\":\"method_not_allowed\"}"); return; }
        char *body=NULL;
        if (hm->body.len) { body=malloc(hm->body.len+1);
          if (body){ memcpy(body,hm->body.buf,hm->body.len); body[hm->body.len]=0; } }
        cJSON *j = body ? cJSON_Parse(body) : NULL;
        free(body);
        int st=200; char *rb=NULL;
        if (eq(u,"/api/admin/breach/ingest")) {
          int mat = j && cJSON_IsTrue(cJSON_GetObjectItem(j,"materialize"));
          int dry = j && cJSON_IsTrue(cJSON_GetObjectItem(j,"dry_run"));
          rb = breach_job_ingest(jget_str(j,"source_id"), jget_str(j,"path"),
                                 jget_str(j,"type"), mat, dry, &st);
        } else {
          rb = breach_job_fetch(jget_str(j,"source_id"), jget_str(j,"url"), &st);
        }
        audit_write(g_db, "platform", usr.id,
                    eq(u,"/api/admin/breach/ingest") ? "breach.ingest" : "breach.fetch",
                    jget_str(j,"source_id") ? jget_str(j,"source_id") : "", NULL);
        if (j) cJSON_Delete(j);
        reply_json(c,st,rb); free(rb); return;
      }
      /* GET /api/admin/breach/catalog/preview?path=&limit= — parse the seed and
       * report what came out WITHOUT writing a single row. This is what lets the
       * console show the operator the normalized result (and how many rows are
       * new vs already catalogued) before they commit to a load. */
      if (eq(u,"/api/admin/breach/catalog/preview")) {
        if (hs_strcmp(hm->method,hs_cstr("GET"))!=0) {
          reply_json(c,405,"{\"error\":\"method_not_allowed\"}"); return; }
        char pv[512]={0}, lv[16]={0};
        hs_get_var(&hm->query,"path",pv,sizeof pv);
        int hl = hs_get_var(&hm->query,"limit",lv,sizeof lv);
        int limit = hl>0 ? atoi(lv) : 50;
        if (limit < 1)   limit = 1;
        if (limit > 200) limit = 200;   /* the sample is for eyeballing, not export */

        /* ?path= went straight to the seed parser, whose output this route
         * then returns in `sample[]` — so ?path=/etc/passwd answered 200 with
         * the file's lines in the JSON body. Confine it to the breach data
         * directory and parse the RESOLVED path, never the caller's spelling.
         * An omitted path still means "the committed seed" and is not checked,
         * because it never came from the network. */
        char safe_pv[PATH_MAX];
        if (pv[0] && breach_path_confine(pv, safe_pv, sizeof safe_pv) != 0) {
          reply_json(c,400,breach_path_confine_error()); return; }

        breach_seed_row *rows=NULL; int nr=0;
        breach_seed_stats stt;
        int parsed = breach_meta_parse_seed(g_db, pv[0]?safe_pv:NULL, limit,
                                            &rows, &nr, &stt);
        if (parsed < 0) {
          free(rows);
          reply_json(c,400,"{\"error\":\"breach_seed_unreadable\"}"); return; }

        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o,"path", stt.path);
        cJSON_AddStringToObject(o,"format", stt.format);
        cJSON_AddNumberToObject(o,"rows_read", stt.rows_read);
        cJSON_AddNumberToObject(o,"rows_parsed", stt.rows_parsed);
        cJSON_AddNumberToObject(o,"rows_skipped", stt.rows_skipped);
        cJSON_AddNumberToObject(o,"rows_new", stt.rows_new);
        cJSON_AddNumberToObject(o,"rows_existing", stt.rows_existing);
        cJSON *arr = cJSON_CreateArray();
        for (int i=0;i<nr;i++) {
          cJSON *jrow = cJSON_CreateObject();
          cJSON_AddStringToObject(jrow,"breach_id", rows[i].breach_id);
          cJSON_AddStringToObject(jrow,"name", rows[i].name);
          if (rows[i].pwn_count >= 0)
            cJSON_AddNumberToObject(jrow,"pwn_count",(double)rows[i].pwn_count);
          else cJSON_AddNullToObject(jrow,"pwn_count");
          cJSON_AddStringToObject(jrow,"added_date", rows[i].added_date);
          cJSON_AddStringToObject(jrow,"breach_date", rows[i].breach_date);
          cJSON_AddItemToArray(arr,jrow);
        }
        cJSON_AddItemToObject(o,"sample",arr);
        free(rows);
        char *rb = cJSON_PrintUnformatted(o);
        cJSON_Delete(o);
        if (!rb) { reply_json(c,500,"{\"error\":\"server_error\"}"); return; }
        reply_json(c,200,rb); free(rb); return;
      }
      /* POST /api/admin/breach/catalog/load {path?,format?} — (re)load the breach
       * catalog into breach_meta so breaches surface as intel sources. `format` is
       * "tsv" | "json" | "auto" (default): auto reads the committed seed TSV unless
       * an explicit non-.tsv path says otherwise. Also run best-effort at startup;
       * this is the manual hook. */
      if (eq(u,"/api/admin/breach/catalog/load")) {
        if (hs_strcmp(hm->method,hs_cstr("POST"))!=0) {
          reply_json(c,405,"{\"error\":\"method_not_allowed\"}"); return; }
        char *body=NULL;
        if (hm->body.len) { body=malloc(hm->body.len+1);
          if (body){ memcpy(body,hm->body.buf,hm->body.len); body[hm->body.len]=0; } }
        cJSON *j = body ? cJSON_Parse(body) : NULL;
        free(body);
        const char *path = jget_str(j,"path");
        const char *fmt  = jget_str(j,"format");
        if (path && !*path) path = NULL;

        /* Same unconfined read as preview, minus the echo: this one parses
         * whatever file it is pointed at and writes the rows into breach_meta,
         * where they surface as intel sources. Confined for the same reason
         * and against the same base; `path` becomes the resolved string so the
         * checked name and the opened name cannot diverge. */
        char safe_lp[PATH_MAX];
        if (path) {
          if (breach_path_confine(path, safe_lp, sizeof safe_lp) != 0) {
            if (j) cJSON_Delete(j);
            reply_json(c,400,breach_path_confine_error()); return; }
          path = safe_lp;
        }

        int use_tsv;
        if      (fmt && strcmp(fmt,"tsv")  == 0) use_tsv = 1;
        else if (fmt && strcmp(fmt,"json") == 0) use_tsv = 0;
        else use_tsv = !path || ends_with(path, ".tsv");

        breach_seed_stats stt;
        memset(&stt, 0, sizeof stt);
        int n = use_tsv ? breach_meta_load_seed_tsv(g_db, path, &stt)
                        : breach_meta_load_manifest(g_db, path);
        if (j) cJSON_Delete(j);
        if (n < 0) { reply_json(c,500,"{\"error\":\"breach_catalog_load_failed\"}"); return; }

        char rb[256];
        if (use_tsv)
          snprintf(rb,sizeof rb,
            "{\"loaded\":%d,\"format\":\"tsv\",\"rows_read\":%d,\"rows_skipped\":%d,"
            "\"rows_new\":%d,\"rows_existing\":%d}",
            n, stt.rows_read, stt.rows_skipped, stt.rows_new, stt.rows_existing);
        else
          snprintf(rb,sizeof rb,"{\"loaded\":%d,\"format\":\"json\"}", n);
        audit_write(g_db, "platform", usr.id, "breach.catalog.load", "breach_meta", rb);
        reply_json(c,200,rb); return;
      }
      if (eq(u,"/api/admin/breach/jobs")) {
        char *b=breach_job_status(NULL); reply_json(c,200,b); free(b); return;
      }
      { char jid[32]={0};
        if (seg(u,"/api/admin/breach/jobs/","",jid,sizeof jid)) {
          /* An unknown job id answered 200 {"jobs":[]}: a client polling a
           * mistyped or expired id read "no jobs" rather than "no such job". */
          char *b=breach_job_status(jid);
          cJSON *bj = b ? cJSON_Parse(b) : NULL;
          const cJSON *ja = bj ? cJSON_GetObjectItem(bj,"jobs") : NULL;
          int none = cJSON_IsArray(ja) && cJSON_GetArraySize(ja) == 0;
          cJSON_Delete(bj);
          if (!b) { reply_json(c,500,"{\"error\":\"server_error\"}"); return; }
          if (none) { free(b); reply_json(c,404,"{\"error\":\"job_not_found\"}"); return; }
          reply_json(c,200,b); free(b); return;
        }
      }
      /* ---- /api/admin/pagination — the pagination survey ----------------
       * 2,898 registered sources declare a page size and no offset, so
       * lib/pagewalk.c fetches page 1 and stops; those caps sum to ~531k
       * records against upstreams holding far more. Blindly appending an
       * offset would make pagewalk re-fetch page 1 forever wherever the guess
       * was wrong, so this MEASURES instead: page 1 vs page 2, compared by
       * record set. Proven sources become url_swap repairs for the existing
       * approval route — this never changes a URL by itself. Minutes of work
       * and thousands of requests, hence a detached job, never inline. */
      if (eq(u,"/api/admin/pagination/probe")) {
        if (hm->method.len != 4 || memcmp(hm->method.buf, "POST", 4) != 0) {
          reply_json(c,405,"{\"error\":\"method_not_allowed\"}"); return;
        }
        char lv[16]={0}, av[8]={0};
        int hl = hs_get_var(&hm->query,"limit",lv,sizeof lv);
        int lim = hl > 0 ? atoi(lv) : 0;
        /* An empty POST used to start the WHOLE survey: thousands of sources,
         * thousands of outbound requests (audit 2026-12-12). The full run is
         * asked for by name; anything else names its limit. */
        if (lim <= 0 && !(hs_get_var(&hm->query,"all",av,sizeof av) > 0 &&
                          av[0]=='1' && !av[1])) {
          reply_json(c,400,"{\"error\":\"scope_required\",\"detail\":"
                     "\"POST ?limit=N to probe the first N candidates, or ?all=1 "
                     "for every candidate (thousands of outbound requests)\"}");
          return;
        }
        int st=202;
        char *b = pagination_probe_start(g_db, lim, &st);
        if (st==202) audit_write(g_db,"platform",usr.id,"pagination.probe",NULL,NULL);
        reply_json(c,st,b?b:"{\"error\":\"server_error\"}"); free(b); return;
      }
      if (eq(u,"/api/admin/pagination/jobs")) {
        char *b=pagination_probe_status(NULL); reply_json(c,200,b); free(b); return;
      }
      { char pjid[32]={0};
        if (seg(u,"/api/admin/pagination/jobs/","",pjid,sizeof pjid)) {
          /* DELETE /api/admin/pagination/jobs/:id — stop a running survey
           * (there was no way to, short of restarting the server). */
          if (hm->method.len == 6 && memcmp(hm->method.buf, "DELETE", 6) == 0) {
            int cst = 500;
            char *cb = pagination_probe_cancel(pjid, &cst);
            if (cst == 202)
              audit_write(g_db,"platform",usr.id,"pagination.probe.cancel",pjid,NULL);
            reply_json(c, cb ? cst : 500, cb ? cb : "{\"error\":\"server_error\"}");
            free(cb); return;
          }
          char *b=pagination_probe_status(pjid);
          cJSON *bj = b ? cJSON_Parse(b) : NULL;
          const cJSON *dj = bj ? cJSON_GetObjectItem(bj,"data") : NULL;
          int none = bj && (!dj || cJSON_IsNull(dj));
          cJSON_Delete(bj);
          if (!b) { reply_json(c,500,"{\"error\":\"server_error\"}"); return; }
          if (none) { free(b); reply_json(c,404,"{\"error\":\"job_not_found\"}"); return; }
          reply_json(c,200,b); free(b); return;
        }
      }

      /* The database explorer runs off the loop (dbexplorer_route): a
       * COUNT(*) of every big table, all 110k sources rows, or a LIKE scan. */
      if (eq(u,"/api/db/tables")) {
        sem_spawn(c, hm, dbexplorer_route, "", "", 0); return;
      }
      if (eq(u,"/api/db/scheduler")) {
        sem_spawn(c, hm, dbexplorer_route, "", "", 1); return;
      }
      /* /api/db/tables/:name
       *
       * This is the tail of the block, so anything that entered it and matched
       * no route above lands here — including every unmatched /api/admin/\*
       * path. The offset arithmetic below is blind, so `GET /api/admin/xxxsources`
       * used to slice out "sources" and dump that table. Only real
       * /api/db/tables/ URIs may reach the explorer. */
      if (!starts(u,"/api/db/tables/")) {
        reply_json(c,404,"{\"error\":\"not_found\"}"); return;
      }
      char tn[64]={0}, enc[128]={0};
      size_t off=strlen("/api/db/tables/");
      if (u.len>off){ size_t sl=u.len-off; if(sl<sizeof enc){
        memcpy(enc,u.buf+off,sl); hs_url_decode(enc,sl,tn,sizeof tn,0);} }
      sem_spawn(c, hm, dbexplorer_route, "", tn, 2);
      return;
    }

    /* ---- P7 Wave 4: /api/geocode + /api/plateau (under /api auth) ---- */
    if (eq(u,"/api/geocode")) {
      char qv[256]={0},av[256]={0};
      int hq=hs_get_var(&hm->query,"q",qv,sizeof qv);
      hs_get_var(&hm->query,"qAlt",av,sizeof av);
      char *qs=qv; while(*qs==' ')qs++; size_t ql=strlen(qs);
      while(ql&&qs[ql-1]==' ')qs[--ql]=0;
      char *as=av; while(*as==' ')as++; size_t al=strlen(as);
      while(al&&as[al-1]==' ')as[--al]=0;
      if (hq<=0||!*qs) { reply_json(c,400,"{\"error\":\"missing q parameter\"}"); return; }
      /* Off-loop: up to three providers at 8 s each (see ob_thread). */
      ob_arg oa = {0};
      oa.kind = OB_GEOCODE;
      snprintf(oa.s1, sizeof oa.s1, "%s", qs);
      snprintf(oa.s2, sizeof oa.s2, "%s", as);
      if (ob_offload(c, &oa)) return;
      char *b=geoproxy_geocode_forward(qs,as);
      reply_json(c,geocode_status(b),b?b:"{\"error\":\"server_error\"}"); free(b); return;
    }
    if (eq(u,"/api/geocode/reverse")) {
      char la[32]={0},lo[32]={0};
      int hla=hs_get_var(&hm->query,"lat",la,sizeof la);
      int hlo=hs_get_var(&hm->query,"lon",lo,sizeof lo);
      char *e1,*e2; double lat=strtod(la,&e1), lon=strtod(lo,&e2);
      if (hla<=0||hlo<=0||e1==la||e2==lo) { reply_json(c,400,"{\"error\":\"lat and lon required\"}"); return; }
      ob_arg oa = {0};
      oa.kind = OB_REVERSE; oa.lat = lat; oa.lon = lon;
      if (ob_offload(c, &oa)) return;
      char *b=geoproxy_geocode_reverse(lat,lon);
      reply_json(c,geocode_status(b),b ? b : "{\"error\":\"server_error\"}"); free(b); return;
    }
    /* GET /api/world/weather/wind — NOAA GFS 10 m wind (core/windapi.c).
     * No params: {run, times[]}; ?run=&time= (or ?time=): the decoded grid,
     * u/v in tenths of m/s. Off-loop: a miss downloads from NOMADS. */
    if (eq(u,"/api/world/weather/wind")) {
      ob_arg oa = {0};
      oa.kind = OB_WIND;
      int ht = hs_get_var(&hm->query,"time",oa.s2,sizeof oa.s2);
      if (ht <= 0) ht = hs_get_var(&hm->query,"t",oa.s2,sizeof oa.s2);
      hs_get_var(&hm->query,"run",oa.s1,sizeof oa.s1);
      if (ht <= 0) oa.s2[0] = 0;
      if (oa.s1[0] && !oa.s2[0]) {
        reply_json(c,400,"{\"error\":\"time is required with run\"}"); return;
      }
      if (ob_offload(c, &oa)) return;
      int st = 200;
      char *b = oa.s2[0] ? windapi_at(oa.s1, oa.s2, &st) : windapi_index(&st);
      reply_json(c, st, b ? b : "{\"error\":\"server_error\"}"); free(b); return;
    }
    if (eq(u,"/api/plateau/tilesets")) {
      char lv[16]={0}; int hl=hs_get_var(&hm->query,"lod",lv,sizeof lv);
      ob_arg oa = {0};
      oa.kind = OB_PLATEAU; oa.lod = hl>0?atoi(lv):1;
      if (ob_offload(c, &oa)) return;
      int status=200; char *b=geoproxy_plateau_tilesets(hl>0?atoi(lv):1,&status);
      reply_json(c,status,b); free(b); return;
    }

    /* ---- roadmap 32: GET /api/isochrone — GTFS travel-time reachability.
     *
     * Plain-auth, deliberately: gtfs_* is shared reference data with no
     * tenant column, exactly like /api/transit, /api/data and /api/geocode
     * beside it. There is nothing here to tenant-scope, and inventing a
     * tenant predicate over a table that has no tenant would be theatre.
     *
     * Rate-limited because it is the most expensive read in the server: a
     * cache miss is seconds of CPU and ~1500 timetable queries. 12/minute per
     * client leaves an analyst dragging a pin on the map room to work while
     * making a scripted sweep of the country pointless. The reply is deferred
     * to a worker thread (see iso_thread) so none of that runs on the loop. */
    if (eq(u, "/api/isochrone")) {
      if (hm->method.len != 3 || memcmp(hm->method.buf, "GET", 3) != 0) {
        reply_json(c, 405, "{\"error\":\"method_not_allowed\"}"); return;
      }
      char ip[64] = {0};
      req_client_ip(c, hm, ip, sizeof ip);
      { int retry = 0;
        if (!ratelimit_allow(RL_ISOCHRONE, ip, 12, 60, &retry)) {
          char rb[96];
          snprintf(rb, sizeof rb,
            "{\"error\":\"too_many_requests\",\"retry_after_sec\":%d}", retry);
          reply_json(c, 429, rb); return;
        } }
      if (hm->query.len >= 1024) {
        reply_json(c, 414, "{\"error\":\"query_string_too_long\"}"); return; }
      if (!worker_admit()) { reply_busy(c); return; }
      iso_arg *ia = calloc(1, sizeof *ia);
      if (!ia) { worker_release(); reply_json(c, 500, "{\"error\":\"oom\"}"); return; }
      ia->mgr = c->mgr; ia->cid = c->id; ia->db = g_db;
      memcpy(ia->qs, hm->query.buf, hm->query.len);
      pthread_t th;
      if (worker_spawn(&th, iso_thread, ia) == 0) {
        pthread_detach(th);
        return;            /* reply deferred to HS_EV_WAKEUP */
      }
      free(ia);
      worker_release();
      reply_json(c, 503, "{\"error\":\"isochrone_worker_unavailable\"}");
      return;
    }

    /* ---- GET /api/vocab — the server's own enumerations (audit §8 item 9 /
     * recommendation 19). Tenant-resolved because the counted vocabularies
     * (record_type, entity type) are scoped to the caller's rows; the closed
     * lists are the same for everyone. Read-only, so GET only. */
    if (eq(u, "/api/vocab")) {
      if (hm->method.len != 3 || memcmp(hm->method.buf, "GET", 3) != 0) {
        reply_json(c, 405, "{\"error\":\"method_not_allowed\"}"); return;
      }
      tenant_ctx tc;
      if (tenant_or_reply(c, hm, &usr, &tc) != 0) return;
      /* Off-loop: on a cache miss (or ?refresh=1, which anyone may send) it
       * groups the whole of intel_items by record_type. */
      sem_spawn(c, hm, misc_scan_route, tc.tenant_id, "", 0);
      return;
    }

    /* GET /api/breach/search?q=&type=&limit=&offset= — search materialized breach
     * datapoints. Breach data is sensitive, so gate it like /api/admin (platform
     * operator). Returns metadata only; leaked secrets never cross this path. */
    if (eq(u,"/api/breach/search")) {
      /* operator: enforced by the route table (breach-search) */
      char qv[256]={0}, tv[32]={0}, lv[16]={0}, ov[24]={0};
      int hq = hs_get_var(&hm->query,"q",qv,sizeof qv);
      int ht = hs_get_var(&hm->query,"type",tv,sizeof tv);
      int hl = hs_get_var(&hm->query,"limit",lv,sizeof lv);
      int ho = hs_get_var(&hm->query,"offset",ov,sizeof ov);
      if (hq<=0 && ht<=0) { reply_json(c,400,"{\"error\":\"q or type required\"}"); return; }
      /* Off-loop: an FTS join + a bounded COUNT over the whole corpus. */
      ob_arg oa = {0};
      oa.kind = OB_BREACH_SEARCH;
      if (hq > 0) snprintf(oa.s1, sizeof oa.s1, "%s", qv);
      if (ht > 0) snprintf(oa.s2, sizeof oa.s2, "%s", tv);
      oa.lod = hl > 0 ? atoi(lv) : 0;
      oa.off = ho > 0 ? strtoll(ov, NULL, 10) : 0;
      if (ob_offload(c, &oa)) return;
      char *b = breach_search(g_db, hq>0?qv:NULL, ht>0?tv:NULL, oa.lod, oa.off);
      if (!b) { reply_json(c,400,"{\"error\":\"invalid breach query\"}"); return; }
      reply_json(c,200,b); free(b); return;
    }

    /* ---- roadmap 10: POST /api/alerts/preview — backtest a predicate over
     * history WITHOUT writing alert_events. Shares alert_eval.c's matcher
     * with the live ingest path, so what you preview is what will fire.
     * Must precede the /api/alerts/\* block, which would otherwise treat
     * "preview" as a rule id. ---- */
    if (eq(u, "/api/alerts/preview")) {
      if (hs_strcmp(hm->method, hs_cstr("POST")) != 0) {
        reply_json(c, 405, "{\"error\":\"method_not_allowed\"}"); return; }
      tenant_ctx tc;
      if (tenant_or_reply(c, hm, &usr, &tc) != 0) return;
      /* Reads tenant intel, so viewer is not enough: the route table
       * (alerts-preview, RG_ROLE_ANALYST) refuses a viewer with the same
       * {"error":"forbidden"} before the handler runs. */
      char *bdy = NULL;
      if (hm->body.len) { bdy = malloc(hm->body.len + 1);
        /* Unchecked malloc was a NULL-pointer memcpy on every one of these
         * request bodies (up to JO_MAX_BODY_BYTES, attacker-sized) — an
         * allocation failure under memory pressure crashed the whole server
         * instead of degrading to "no body", which every callee here already
         * treats bdy==NULL as. */
        if (bdy) { memcpy(bdy, hm->body.buf, hm->body.len); bdy[hm->body.len] = 0; } }
      cJSON *b = bdy ? cJSON_Parse(bdy) : NULL;
      free(bdy);
      /* A body that is not a JSON object, or a predicate carrying a term the
       * matcher does not know, is refused: it used to preview an empty
       * predicate (everything) with 200. */
      if (hm->body.len && !cJSON_IsObject(b)) {
        if (b) cJSON_Delete(b);
        reply_json(c, 400, "{\"error\":\"invalid_json\",\"detail\":"
                   "\"the body must be a JSON object\"}");
        return;
      }
      cJSON *pred = b ? cJSON_GetObjectItem(b, "predicate") : NULL;
      if (pred && !cJSON_IsNull(pred) && !cJSON_IsObject(pred)) {
        cJSON_Delete(b);
        reply_json(c, 400, "{\"error\":\"predicate must be an object\"}");
        return;
      }
      { char eb[160];
        const char *ue = alertsapi_predicate_keys_check(pred, eb, sizeof eb);
        if (ue) {
          cJSON *er = cJSON_CreateObject();
          cJSON_AddStringToObject(er, "error", ue);
          char *es = cJSON_PrintUnformatted(er);
          cJSON_Delete(er);
          cJSON_Delete(b);
          reply_json(c, 400, es ? es : "{\"error\":\"unknown predicate term\"}");
          free(es);
          return;
        } }
      cJSON *sn = b ? cJSON_GetObjectItem(b, "since") : NULL;
      char *pj = pred ? cJSON_PrintUnformatted(pred) : NULL;
      /* Every preview runs off the event loop (apv_spawn). A semantic rule
       * embeds its description and scans the vector index; any other rule
       * replays the predicate over the tenant's stored history, which is a
       * walk of intel_items. Only the semantic kind used to be moved. */
      apv_spawn(c, tc.tenant_id, pj,
                (sn && cJSON_IsString(sn)) ? sn->valuestring : NULL);
      free(pj);
      if (b) cJSON_Delete(b);
      return;
    }
    /* ---- /api/alert-events[...] — notification inbox (roadmap item 11).
     * "/api/alert-events" does not share the "/api/alerts" prefix, but the
     * two are kept adjacent so the ordering is obvious to the next reader. */
    /* GET /api/alert-events/:id/deliveries — per-channel delivery attempts.
     * MUST precede the /api/alert-events block below, whose segment parser
     * drops everything after the first '/' (it exists to make POST :id/read
     * and POST :id the same call) and would swallow this tail. */
    { char evid[160] = {0};
      if (seg(u, "/api/alert-events/", "/deliveries", evid, sizeof evid)) {
        if (hs_strcmp(hm->method, hs_cstr("GET")) != 0) {
          reply_json(c, 405, "{\"error\":\"method_not_allowed\"}"); return; }
        tenant_ctx tc;
        if (tenant_or_reply(c, hm, &usr, &tc) != 0) return;
        int status = 200;
        char *body = alertdeliveriesapi(g_db, tc.tenant_id, tc.user_id,
                                        evid, &status);
        if (!body) { reply_json(c, status, "{\"error\":\"server_error\"}"); return; }
        reply_json(c, status, body); free(body); return;
      } }

    if (eq(u, "/api/alert-events") || starts(u, "/api/alert-events/")) {
      tenant_ctx tc;
      if (tenant_or_reply(c, hm, &usr, &tc) != 0) return;

      /* One segment after "/api/alert-events/" (18 chars). A trailing
       * "/read" on an event id is stripped — POST :id/read and POST :id are
       * the same operation, and accepting both keeps the client simple. */
      char seg1[160] = {0};
      if (u.len > 18) {
        char rest[256] = {0};
        size_t rl = u.len - 18; if (rl >= sizeof rest) rl = sizeof rest - 1;
        memcpy(rest, u.buf + 18, rl);
        char *sl = strchr(rest, '/');
        if (sl) *sl = 0;                 /* drop "/read" */
        hs_url_decode(rest, strlen(rest), seg1, sizeof seg1, 0);
      }
      char meth[12] = {0};
      size_t ml = hm->method.len < sizeof meth - 1 ? hm->method.len : sizeof meth - 1;
      memcpy(meth, hm->method.buf, ml);
      char qsb[512] = {0};
      if (qs_copy_or_414(c, hm, qsb, sizeof qsb)) { return; }
      int status = 200;
      char *body = alerteventsapi(g_db, tc.tenant_id, tc.user_id, meth,
                                  seg1, qsb, &status);
      if (!body) { reply_json(c, status, "{\"error\":\"server_error\"}"); return; }
      reply_json(c, status, body); free(body); return;
    }

    /* ---- P7 Wave 3b: /api/alerts/\* (tenant-scoped rule CRUD) ---- */
    if (eq(u, "/api/alerts") || starts(u, "/api/alerts/")) {
      tenant_ctx tc;
      if (tenant_or_reply(c, hm, &usr, &tc) != 0) return;

      char aid[128] = {0}, act[32] = {0};
      if (u.len > 12) {                         /* after "/api/alerts/" */
        char rest[256] = {0};
        size_t rl = u.len - 12; if (rl >= sizeof rest) rl = sizeof rest - 1;
        memcpy(rest, u.buf + 12, rl);
        char *sl = strchr(rest, '/');
        if (sl) { *sl = 0; snprintf(act, sizeof act, "%s", sl + 1); }
        hs_url_decode(rest, strlen(rest), aid, sizeof aid, 0);
      }
      char meth[12] = {0};
      size_t ml = hm->method.len < sizeof meth - 1 ? hm->method.len : sizeof meth - 1;
      memcpy(meth, hm->method.buf, ml);
      char *bdy = NULL;
      if (hm->body.len) { bdy = malloc(hm->body.len + 1);
        /* Unchecked malloc was a NULL-pointer memcpy on every one of these
         * request bodies (up to JO_MAX_BODY_BYTES, attacker-sized) — an
         * allocation failure under memory pressure crashed the whole server
         * instead of degrading to "no body", which every callee here already
         * treats bdy==NULL as. */
        if (bdy) { memcpy(bdy, hm->body.buf, hm->body.len); bdy[hm->body.len] = 0; } }
      char lv[16] = {0};
      int hl = hs_get_var(&hm->query, "limit", lv, sizeof lv);
      /* ?cursor= for GET /:id/events. That route used to cap at 500 rows with
       * no total and no cursor, so rows past the cap could not be reached at
       * all (house rule 2); the cursor is the half of the fix that keeps them
       * reachable. Sized like the other keyset cursors in this file. */
      char cv[768] = {0};
      hs_get_var(&hm->query, "cursor", cv, sizeof cv);
      if (alerts_needs_worker(meth, act)) {
        if (!worker_admit()) { free(bdy); reply_busy(c); return; }
        alr_arg *wa = calloc(1, sizeof *wa);
        if (wa) {
          wa->mgr = c->mgr; wa->cid = c->id; wa->body = bdy;
          snprintf(wa->tenant, sizeof wa->tenant, "%s", tc.tenant_id);
          snprintf(wa->user, sizeof wa->user, "%s", tc.user_id);
          snprintf(wa->meth, sizeof wa->meth, "%s", meth);
          snprintf(wa->aid, sizeof wa->aid, "%s", aid);
          snprintf(wa->act, sizeof wa->act, "%s", act);
          pthread_t th;
          if (worker_spawn(&th, alr_thread, wa) == 0) { pthread_detach(th); return; }
          free(wa);
        }
        worker_release(); free(bdy);
        reply_busy(c); return;
      }
      int status = 200;
      char *body = alertsapi(g_db, tc.tenant_id, tc.user_id, meth,
                             aid, act, bdy, hl > 0 ? atoi(lv) : 0,
                             cv[0] ? cv : NULL, &status);
      free(bdy);
      if (!body && status == 204) { hs_reply(c, 204, cors_h(c), "%s", ""); return; }
      if (!body) { reply_json(c, status, "{\"error\":\"server_error\"}"); return; }
      reply_json(c, status, body); free(body); return;
    }

    /* ---- GET /api/export/:kind — streaming row export (roadmap item 7).
     * Highest-risk egress path in the product: plan row caps, mandatory
     * ?source= for breach, and an audit_events row per run all live inside
     * exportapi.c. Headers must go out BEFORE the first chunk — after that
     * there is no error status left to send. ---- */
    if (starts(u, "/api/export/") && u.len > 12) {
      if (hm->method.len != 3 || memcmp(hm->method.buf, "GET", 3) != 0) {
        reply_json(c, 405, "{\"error\":\"method_not_allowed\"}"); return;
      }
      tenant_ctx tc;
      if (tenant_or_reply(c, hm, &usr, &tc) != 0) return;

      char kind[32] = {0};
      { size_t kl = u.len - 12;
        if (kl >= sizeof kind) kl = sizeof kind - 1;
        memcpy(kind, u.buf + 12, kl); }
      /* The fifth breach door. exportapi.c already demands ?source= and
       * analyst-or-better, but this streams the same cleartext identifiers
       * /api/breach/search gates on the platform operator — and in bulk. The
       * corpus decides the gate, not the route. */
      if (strcmp(kind, "breach") == 0 && breach_gate(c, &usr)) return;
      /* REJECT an over-long query string; do NOT truncate it. `format` is read
       * from the untruncated hs_str while every FILTER is read from this
       * fixed buffer, so padding the URL past 2048 bytes used to drop the
       * filters silently and hand back a correctly-named CSV containing the
       * whole dataset. A 414 is the only safe answer: there is no way to
       * honour half a filter set. */
      char qs[2048] = {0};
      if (hm->query.len >= sizeof qs) {
        reply_json(c, 414,
          "{\"error\":\"query_string_too_long\",\"detail\":\"export filters "
          "must fit in 2047 bytes; they are never silently dropped\"}");
        return;
      }
      memcpy(qs, hm->query.buf, hm->query.len);
      char fmt[16] = {0};
      if (hs_get_var(&hm->query, "format", fmt, sizeof fmt) <= 0)
        snprintf(fmt, sizeof fmt, "json");

      export_plan plan; int status = 200;
      if (export_plan_request(g_db, &tc, kind, fmt, qs, &plan, &status) != 0) {
        char eb[96];
        snprintf(eb, sizeof eb, "{\"error\":\"%s\"}", plan.error);
        reply_json(c, status, eb); return;
      }
      /* Off-loop (see export_thread): the walk is up to the plan's row cap and
       * the chunks only drained on this thread anyway, so inline meant the
       * server stopped answering anything else for the length of the export. */
      {
        exp_arg *ea = calloc(1, sizeof *ea);
        if (ea) {
          ea->is_report = 0;
          ea->tc = tc;
          snprintf(ea->kind, sizeof ea->kind, "%s", kind);
          snprintf(ea->fmt,  sizeof ea->fmt,  "%s", fmt);
          snprintf(ea->qs,   sizeof ea->qs,   "%s", qs);
          snprintf(ea->ctype, sizeof ea->ctype, "%s", plan.content_type);
          snprintf(ea->fname, sizeof ea->fname, "%s", plan.filename);
          if (export_offload(c, ea)) return;
        }
      }
      /* No worker (export_offload freed `ea`, or calloc failed): refuse. */
      reply_export_unstartable(c, "export");
      return;
    }

    /* ---- roadmap 18: GET /api/timeline (tenant-scoped unified timeline) ---- */
    if (eq(u, "/api/timeline")) {
      if (hs_strcmp(hm->method, hs_cstr("GET")) != 0) {
        reply_json(c, 405, "{\"error\":\"method_not_allowed\"}"); return; }
      tenant_ctx tc;
      if (tenant_or_reply(c, hm, &usr, &tc) != 0) return;
      /* Always off-loop: ?q= embeds the query, and without it the histogram
       * still counts every row of a window of up to 366 days. The query
       * string IS the filter set (kinds, window, cursor, limit), so one too
       * long for the worker is refused by sem_spawn (414), never truncated —
       * a caller that asked to narrow must not be given everything instead. */
      sem_spawn(c, hm, timelineapi_route, tc.tenant_id, "", 0);
      return;
    }


    /* ---- GET/PUT /api/reports/template — the workspace's report branding
     * (core/report_template.h), which reportapi.c reads and nothing wrote.
     * Any member reads; the owner/admin role check is inside the PUT, as
     * tenantapi_members does it, so the unit test reaches the gate. ---- */
    if (eq(u, "/api/reports/template")) {
      tenant_ctx tc;
      if (tenant_or_reply(c, hm, &usr, &tc) != 0) return;
      int st = 200; char *b = NULL;
      if (hs_strcmp(hm->method, hs_cstr("GET")) == 0)
        b = report_template_api_get(g_db, &tc, &st);
      else if (hs_strcmp(hm->method, hs_cstr("PUT")) == 0)
        b = report_template_api_put(g_db, &tc, hm->body.buf, hm->body.len, &st);
      else { reply_json(c, 405, "{\"error\":\"method_not_allowed\"}"); return; }
      if (!b) { reply_json(c, 500, "{\"error\":\"server_error\"}"); return; }
      reply_json(c, st, b); free(b); return;
    }

    /* ---- Roadmap 16: POST /api/cases/:id/report — streaming report.
     * MUST precede the /api/cases block, which matches "/api/cases/" and
     * would otherwise swallow this route and 404 on act="report". ---- */
    if (starts(u, "/api/cases/") && u.len > 18 &&
        memcmp(u.buf + u.len - 7, "/report", 7) == 0) {
      if (hm->method.len != 4 || memcmp(hm->method.buf, "POST", 4) != 0) {
        reply_json(c, 405, "{\"error\":\"method_not_allowed\"}"); return;
      }
      tenant_ctx tc;
      if (tenant_or_reply(c, hm, &usr, &tc) != 0) return;
      char cid[128] = {0};
      { char raw[256] = {0};
        size_t rl = u.len - 11 - 7;      /* between "/api/cases/" and "/report" */
        if (rl >= sizeof raw) rl = sizeof raw - 1;
        memcpy(raw, u.buf + 11, rl);
        hs_url_decode(raw, strlen(raw), cid, sizeof cid, 0); }
      char *bdy = NULL;
      if (hm->body.len) { bdy = malloc(hm->body.len + 1);
        /* Unchecked malloc was a NULL-pointer memcpy on every one of these
         * request bodies (up to JO_MAX_BODY_BYTES, attacker-sized) — an
         * allocation failure under memory pressure crashed the whole server
         * instead of degrading to "no body", which every callee here already
         * treats bdy==NULL as. */
        if (bdy) { memcpy(bdy, hm->body.buf, hm->body.len); bdy[hm->body.len] = 0; } }
      report_plan plan; int status = 200;
      if (report_plan_request(g_db, &tc, cid, bdy, &plan, &status) != 0) {
        char eb[96];
        snprintf(eb, sizeof eb, "{\"error\":\"%s\"}", plan.error);
        free(bdy); reply_json(c, status, eb); return;
      }
      /* Off-loop, like /api/export: same writer contract, same reason. The
       * worker takes ownership of `bdy`. */
      {
        exp_arg *ea = calloc(1, sizeof *ea);
        if (ea) {
          ea->is_report = 1;
          ea->tc = tc;
          snprintf(ea->case_id, sizeof ea->case_id, "%s", cid);
          ea->body = bdy;                       /* freed by export_thread */
          snprintf(ea->ctype, sizeof ea->ctype, "%s", plan.content_type);
          snprintf(ea->fname, sizeof ea->fname, "%s", plan.filename);
          if (export_offload(c, ea)) return;
          /* 0 = no thread: export_offload handed `bdy` back to us. */
        }
      }
      free(bdy);
      reply_export_unstartable(c, "report");
      return;
    }

    /* ---- Roadmap 14: /api/cases subtree (tenant-scoped analyst workspace) ---- */
    if (eq(u, "/api/cases") || starts(u, "/api/cases/")) {
      tenant_ctx tc;
      if (tenant_or_reply(c, hm, &usr, &tc) != 0) return;

      char cid[128] = {0}, act[32] = {0};
      if (u.len > 11) {                          /* after "/api/cases/" */
        char rest[256] = {0};
        size_t rl = u.len - 11; if (rl >= sizeof rest) rl = sizeof rest - 1;
        memcpy(rest, u.buf + 11, rl);
        char *sl = strchr(rest, '/');
        if (sl) { *sl = 0; snprintf(act, sizeof act, "%s", sl + 1); }
        hs_url_decode(rest, strlen(rest), cid, sizeof cid, 0);
      }
      /* GET /api/cases/:id/related?k= — rows nearest the case's pinned items
       * (semsearchapi_case_related; a KNN scan, so off-loop). */
      if (cid[0] && !strcmp(act, "related") && hm->method.len == 3 &&
          !memcmp(hm->method.buf, "GET", 3)) {
        sem_spawn(c, hm, semsearchapi_case_related, tc.tenant_id, cid,
                  opgate_check(&usr) == 0);
        return;
      }
      char meth[12] = {0};
      size_t ml = hm->method.len < sizeof meth - 1 ? hm->method.len : sizeof meth - 1;
      memcpy(meth, hm->method.buf, ml);
      char *bdy = NULL;
      if (hm->body.len) { bdy = malloc(hm->body.len + 1);
        /* Unchecked malloc was a NULL-pointer memcpy on every one of these
         * request bodies (up to JO_MAX_BODY_BYTES, attacker-sized) — an
         * allocation failure under memory pressure crashed the whole server
         * instead of degrading to "no body", which every callee here already
         * treats bdy==NULL as. */
        if (bdy) { memcpy(bdy, hm->body.buf, hm->body.len); bdy[hm->body.len] = 0; } }

      char qst[32]={0}, qrt[32]={0}, qri[512]={0}, qcu[512]={0}, qli[16]={0};
      hs_get_var(&hm->query, "status",   qst, sizeof qst);
      hs_get_var(&hm->query, "ref_type", qrt, sizeof qrt);
      hs_get_var(&hm->query, "ref_id",   qri, sizeof qri);
      hs_get_var(&hm->query, "cursor",   qcu, sizeof qcu);
      int hl = hs_get_var(&hm->query, "limit", qli, sizeof qli);
      cases_query cq;
      cq.status   = qst[0] ? qst : NULL;
      cq.ref_type = qrt[0] ? qrt : NULL;
      cq.ref_id   = qri[0] ? qri : NULL;
      cq.cursor   = qcu[0] ? qcu : NULL;
      cq.limit    = hl > 0 ? atoi(qli) : 0;

      int status = 200;
      char *body = casesapi_ex(g_db, &tc, meth, cid, act, bdy, &cq, &status,
                               opgate_check(&usr) == 0);
      free(bdy);
      if (!body && status == 204) { hs_reply(c, 204, cors_h(c), "%s", ""); return; }
      if (!body) { reply_json(c, status, "{\"error\":\"server_error\"}"); return; }
      reply_json(c, status, body); free(body); return;
    }

    /* ---- Roadmap 15: /api/annotations subtree. Passes the raw query string
     * through (six params, two free-text) rather than pre-extracting. ---- */
    if (eq(u, "/api/annotations") || starts(u, "/api/annotations/")) {
      tenant_ctx tc;
      if (tenant_or_reply(c, hm, &usr, &tc) != 0) return;

      char aid[160] = {0};
      if (u.len > 17) {                          /* after "/api/annotations/" */
        char rest[256] = {0};
        size_t rl = u.len - 17; if (rl >= sizeof rest) rl = sizeof rest - 1;
        memcpy(rest, u.buf + 17, rl);
        char *sl = strchr(rest, '/');
        if (sl) *sl = 0;
        hs_url_decode(rest, strlen(rest), aid, sizeof aid, 0);
      }
      char meth[12] = {0};
      size_t ml = hm->method.len < sizeof meth - 1 ? hm->method.len : sizeof meth - 1;
      memcpy(meth, hm->method.buf, ml);
      char *bdy = NULL;
      if (hm->body.len) { bdy = malloc(hm->body.len + 1);
        /* Unchecked malloc was a NULL-pointer memcpy on every one of these
         * request bodies (up to JO_MAX_BODY_BYTES, attacker-sized) — an
         * allocation failure under memory pressure crashed the whole server
         * instead of degrading to "no body", which every callee here already
         * treats bdy==NULL as. */
        if (bdy) { memcpy(bdy, hm->body.buf, hm->body.len); bdy[hm->body.len] = 0; } }
      char qsb[768] = {0};
      if (qs_copy_or_414(c, hm, qsb, sizeof qsb)) { free(bdy); return; }

      int status = 200;
      char *body = annotationsapi(g_db, &tc, meth, aid, qsb, bdy, &status);
      free(bdy);
      if (!body && status == 204) { hs_reply(c, 204, cors_h(c), "%s", ""); return; }
      if (!body) { reply_json(c, status, "{\"error\":\"server_error\"}"); return; }
      reply_json(c, status, body); free(body); return;
    }

    /* ---- Roadmap 17: chain of custody ----
     * GET  /api/intel/items/:uid/evidence — custody records (plain auth)
     * GET  /api/evidence/verify           — re-walk the hash chain (operator)
     * GET  /api/evidence/:id/raw          — the captured bytes (operator)
     * POST /api/evidence/gc               — run the reaper now (operator)
     * Raw evidence is whatever a source returned: untrusted bytes, served as
     * octet-stream with nosniff so it can never execute as markup. */

    /* POST /api/evidence/gc — evidence.h:156 documents this route and nothing
     * ever registered it, so the byte-budget reaper could only be run by the
     * background pod's own timer. Deleting stored evidence on demand is an
     * operator action, hence the same gate as the rest of the admin surface,
     * and it is audited: this destroys custody bytes. */
    if (eq(u, "/api/evidence/gc")) {
      if (hs_strcmp(hm->method, hs_cstr("POST")) != 0) {
        reply_json(c, 405, "{\"error\":\"method_not_allowed\"}"); return; }
      /* operator: enforced by the route table (evidence-gc).
       * Off-loop: groups up to 200,000 evidence rows and stats their blobs.
       * The audit row is written by the worker, under this operator. */
      sem_spawn(c, hm, misc_scan_route, usr.id, "", 3);
      return;
    }
    if (eq(u, "/api/evidence/verify")) {
      /* operator: enforced by the route table (evidence-verify), which
       * answers with the same {"error":"forbidden"}.
       * Off-loop: re-hashes up to 100,000 chain rows. */
      sem_spawn(c, hm, misc_scan_route, "", "", 2);
      return;
    }
    { char eid[128] = {0};
      if (seg(u, "/api/evidence/", "/raw", eid, sizeof eid)) {
        /* Off-loop: reads and re-hashes a blob of up to 256 MB. No inline
         * fallback — ob_offload answers 503 itself when it cannot start. */
        ob_arg oa = {0};
        oa.kind = OB_EVIDENCE_RAW;
        snprintf(oa.s1, sizeof oa.s1, "%s", eid);
        oa.usr = usr;
        if (!ob_offload(c, &oa)) reply_busy(c);
        return;
      } }

    /* GET /api/media/capabilities — which external tools this host actually
     * has (exiftool, an OCR engine, ffmpeg). media.h:353 documented the route
     * and ffmpeg.h:168 called it "the existing route"; neither was true — it
     * was never registered, so the one question the module can answer ("why is
     * every media field NULL") had no answer short of an SSH session.
     * Operator-gated: it is host inventory, not tenant data. */
    if (eq(u, "/api/media/capabilities")) {
      /* operator: enforced by the route table (media-capabilities) */
      char *body = media_capabilities();
      if (!body) { reply_json(c, 500, "{\"error\":\"server_error\"}"); return; }
      reply_json(c, 200, body); free(body); return;
    }

    /* ---- Roadmap 28: camera stills. Raw frames are untrusted bytes from
     * arbitrary internet cameras, so the raw route is operator-gated and
     * served as octet-stream + nosniff, never inline. ---- */

    /* GET /api/camera-stills/capabilities — same purpose, same gate, for the
     * stills pod (camera_stills.h:343). Must precede the /:id/raw matcher
     * below, which would otherwise never see it anyway but the ordering is
     * what makes that obvious. */
    if (eq(u, "/api/camera-stills/capabilities")) {
      /* operator: enforced by the route table (camera-stills-capabilities).
       * Off-loop: an unindexed COUNT over intel_items plus two aggregates
       * over camera_stills. */
      sem_spawn(c, hm, misc_scan_route, "", "", 1);
      return;
    }
    /* GET /api/cameras/visual-search?q=&bbox=&since=&k= — cameras by what
     * their frames show (core/visualsearchapi.h). Embeds q via the vision
     * sidecar: off the loop. Corpus data, plain auth, like .../stills. */
    if (eq(u, "/api/cameras/visual-search")) {
      sem_spawn(c, hm, visualsearchapi_route, "", "", opgate_check(&usr) == 0);
      return;
    }
    /* POST .../by-image {still_id|upload_id} — image→image. The body is
     * parsed (and an upload's role checked) here; the KNN, the blob read and
     * the sidecar call run off the loop. Tenant: an upload is one tenant's. */
    if (eq(u, "/api/cameras/visual-search/by-image")) {
      if (hs_strcmp(hm->method, hs_cstr("POST")) != 0) {
        reply_json(c, 405, "{\"error\":\"method_not_allowed\"}"); return; }
      tenant_ctx tc;
      if (tenant_or_reply(c, hm, &usr, &tc) != 0) return;
      char va[VS_BYIMAGE_ARGS_MAX];
      int vst = 400;
      char *ve = visualsearchapi_by_image_args(hm->body.buf, hm->body.len, tc.role,
                                               va, sizeof va, &vst);
      if (ve) { reply_json(c, vst, ve); free(ve); return; }
      sem_spawn(c, hm, visualsearchapi_by_image_route, tc.tenant_id, va,
                opgate_check(&usr) == 0);
      return;
    }
    { char cid2[640] = {0};   /* a view target id is uid + "#view=" + suffix */
      if (seg(u, "/api/cameras/", "/stills", cid2, sizeof cid2)) {
        char lv[16] = {0}, cv2[512] = {0};
        int hl2 = hs_get_var(&hm->query, "limit", lv, sizeof lv);
        hs_get_var(&hm->query, "cursor", cv2, sizeof cv2);
        char *body = camera_stills_list_as(g_db, cid2, hl2 > 0 ? atoi(lv) : 0,
                                           cv2[0] ? cv2 : NULL,
                                           opgate_check(&usr) == 0);
        if (!body) { reply_json(c, 404, "{\"error\":\"not_found\"}"); return; }
        reply_json(c, 200, body); free(body); return;
      } }
    { char sid2[128] = {0};
      if (seg(u, "/api/camera-stills/", "/raw", sid2, sizeof sid2)) {
        /* Off-loop, as /api/evidence/:id/raw above. */
        ob_arg oa = {0};
        oa.kind = OB_STILL_RAW;
        snprintf(oa.s1, sizeof oa.s1, "%s", sid2);
        oa.usr = usr;
        if (!ob_offload(c, &oa)) reply_busy(c);
        return;
      } }

    /* ---- Roadmap 9: /api/aoi — named geofence shapes. One shape can back
     * several rules and is resolved tenant-scoped at match time, so a rule
     * can never geofence on another tenant's area. ---- */
    if (eq(u, "/api/aoi") || starts(u, "/api/aoi/")) {
      tenant_ctx tc;
      if (tenant_or_reply(c, hm, &usr, &tc) != 0) return;
      char aid[160] = {0};
      if (u.len > 9) {                            /* after "/api/aoi/" */
        char rest[256] = {0};
        size_t rl = u.len - 9; if (rl >= sizeof rest) rl = sizeof rest - 1;
        memcpy(rest, u.buf + 9, rl);
        char *sl = strchr(rest, '/');
        if (sl) *sl = 0;
        hs_url_decode(rest, strlen(rest), aid, sizeof aid, 0);
      }
      char meth[12] = {0};
      size_t ml = hm->method.len < sizeof meth - 1 ? hm->method.len : sizeof meth - 1;
      memcpy(meth, hm->method.buf, ml);
      char *bdy = NULL;
      if (hm->body.len) { bdy = malloc(hm->body.len + 1);
        /* Unchecked malloc was a NULL-pointer memcpy on every one of these
         * request bodies (up to JO_MAX_BODY_BYTES, attacker-sized) — an
         * allocation failure under memory pressure crashed the whole server
         * instead of degrading to "no body", which every callee here already
         * treats bdy==NULL as. */
        if (bdy) { memcpy(bdy, hm->body.buf, hm->body.len); bdy[hm->body.len] = 0; } }
      char qsb[512] = {0};
      if (qs_copy_or_414(c, hm, qsb, sizeof qsb)) { free(bdy); return; }
      int status = 200;
      char *body = aoiapi(g_db, &tc, meth, aid, qsb, bdy, &status);
      free(bdy);
      if (!body && status == 204) { hs_reply(c, 204, cors_h(c), "%s", ""); return; }
      if (!body) { reply_json(c, status, "{\"error\":\"server_error\"}"); return; }
      reply_json(c, status, body); free(body); return;
    }

    /* ---- Roadmap 21: /api/watchlists — sugar over an alert rule carrying an
     * entity predicate, so there is one engine, one delivery path, one inbox. */
    if (eq(u, "/api/watchlists") || starts(u, "/api/watchlists/")) {
      tenant_ctx tc;
      if (tenant_or_reply(c, hm, &usr, &tc) != 0) return;
      char wid[160] = {0};
      if (u.len > 16) {                           /* after "/api/watchlists/" */
        char rest[256] = {0};
        size_t rl = u.len - 16; if (rl >= sizeof rest) rl = sizeof rest - 1;
        memcpy(rest, u.buf + 16, rl);
        char *sl = strchr(rest, '/');
        if (sl) *sl = 0;
        hs_url_decode(rest, strlen(rest), wid, sizeof wid, 0);
      }
      char meth[12] = {0};
      size_t ml = hm->method.len < sizeof meth - 1 ? hm->method.len : sizeof meth - 1;
      memcpy(meth, hm->method.buf, ml);
      char *bdy = NULL;
      if (hm->body.len) { bdy = malloc(hm->body.len + 1);
        /* Unchecked malloc was a NULL-pointer memcpy on every one of these
         * request bodies (up to JO_MAX_BODY_BYTES, attacker-sized) — an
         * allocation failure under memory pressure crashed the whole server
         * instead of degrading to "no body", which every callee here already
         * treats bdy==NULL as. */
        if (bdy) { memcpy(bdy, hm->body.buf, hm->body.len); bdy[hm->body.len] = 0; } }
      char qsb[512] = {0};
      if (qs_copy_or_414(c, hm, qsb, sizeof qsb)) { free(bdy); return; }
      int status = 200;
      char *body = watchlistsapi(g_db, &tc, meth, wid, qsb, bdy, &status);
      free(bdy);
      if (!body && status == 204) { hs_reply(c, 204, cors_h(c), "%s", ""); return; }
      if (!body) { reply_json(c, status, "{\"error\":\"server_error\"}"); return; }
      reply_json(c, status, body); free(body); return;
    }

    /* ---- POST /api/docmeta — forensic attribution of a document's bytes.
     *
     * core/docmeta.c is 1,246 lines of PDF/OOXML/text metadata extraction that
     * linked in with ZERO callers; docmeta.h:169 documented this route and
     * nothing registered it. It is a pure function over a byte buffer — no db,
     * no network, no state — so plain auth is the right gate: it touches no
     * tenant data and returns facts about the bytes the caller just sent.
     *
     * The body is BINARY (same rule as the upload part path below): pass
     * hm->body.buf/len straight through, never a NUL-terminated copy. Size is
     * bounded by JO_MAX_BODY_BYTES (2.5 MiB), which rejects the request
     * before this handler runs — so the buffer here is always whole, never a
     * silent prefix. Larger documents go through /api/uploads, whose commit
     * now runs the same extraction. ---- */
    if (eq(u, "/api/docmeta")) {
      if (hs_strcmp(hm->method, hs_cstr("POST")) != 0) {
        reply_json(c, 405, "{\"error\":\"method_not_allowed\"}"); return; }
      if (hm->body.len == 0) {
        reply_json(c, 400, "{\"error\":\"empty_body\",\"detail\":"
          "\"POST the document bytes as the request body\"}"); return; }
      char fnv[256] = {0};
      int hf = hs_get_var(&hm->query, "filename", fnv, sizeof fnv);
      hs_str *cth = hs_get_header(hm, "Content-Type");
      char ctv[192] = {0};
      if (cth && cth->len < sizeof ctv) { memcpy(ctv, cth->buf, cth->len); ctv[cth->len] = 0; }
      /* Both are HINTS, echoed and diffed against the magic bytes; they never
       * steer the parser (docmeta.h:284). Parsed off-loop. */
      if (!worker_admit()) { reply_busy(c); return; }
      dm_arg *da = calloc(1, sizeof *da);
      if (da) da->body = malloc(hm->body.len);
      if (da && da->body) {
        memcpy(da->body, hm->body.buf, hm->body.len);
        da->len = hm->body.len; da->mgr = c->mgr; da->cid = c->id;
        da->has_fn = hf > 0;
        if (hf > 0) snprintf(da->fn, sizeof da->fn, "%s", fnv);
        snprintf(da->ct, sizeof da->ct, "%s", ctv);
        pthread_t th;
        if (worker_spawn(&th, dm_thread, da) == 0) {
          pthread_detach(th);
          return;      /* reply deferred to HS_EV_WAKEUP — loop stays free */
        }
      }
      if (da) { free(da->body); free(da); }
      worker_release();
      reply_busy(c);
      return;
    }

    /* ---- Chunked upload: begin / part / commit / status / abort.
     *
     * The ONE deviation from every neighbouring block: this passes
     * hm->body.buf and hm->body.len straight through instead of the usual
     * malloc(len+1) NUL-terminated copy. A part body is BINARY — it contains
     * NUL bytes and is up to a megabyte — so treating it as a C string would
     * silently truncate the file at the first zero byte. ---- */
    if (eq(u, "/api/uploads") || starts(u, "/api/uploads/")) {
      tenant_ctx tc;
      if (tenant_or_reply(c, hm, &usr, &tc) != 0) return;

      char uid2[128] = {0}, act[32] = {0};
      if (u.len > 13) {                          /* after "/api/uploads/" */
        char rest[256] = {0};
        size_t rl = u.len - 13; if (rl >= sizeof rest) rl = sizeof rest - 1;
        memcpy(rest, u.buf + 13, rl);
        char *sl = strchr(rest, '/');
        if (sl) { *sl = 0; snprintf(act, sizeof act, "%s", sl + 1); }
        hs_url_decode(rest, strlen(rest), uid2, sizeof uid2, 0);
      }
      char meth[12] = {0};
      size_t ml = hm->method.len < sizeof meth - 1 ? hm->method.len : sizeof meth - 1;
      memcpy(meth, hm->method.buf, ml);
      char qsb[256] = {0};
      if (qs_copy_or_414(c, hm, qsb, sizeof qsb)) { return; }
      /* Every /api/uploads verb runs off-loop on its own connection (API-07).
       * A part is up to 2 MiB written to disk with an fsync and a rename, then
       * a BEGIN IMMEDIATE that waits on the shared database's busy timeout --
       * seconds on a loaded box, on the only thread that answers /api/health.
       * status walks every part row of the upload and abort purges the part
       * directory and deletes the part rows: bounded by the part count, but
       * file and write-lock work all the same, and routes.c declares the whole
       * prefix RR_WORKER. The worker takes its own handle (db_worker_open, see
       * upl_thread), so its transaction cannot be left open on the shared one,
       * and the body is copied for it. */
      if (!worker_admit()) { reply_busy(c); return; }
      upl_arg *ua = calloc(1, sizeof *ua);
      if (ua) ua->body = hm->body.len ? malloc(hm->body.len) : NULL;
      if (ua && (ua->body || !hm->body.len)) {
        if (hm->body.len) memcpy(ua->body, hm->body.buf, hm->body.len);
        ua->len = hm->body.len; ua->mgr = c->mgr; ua->cid = c->id;
        ua->tc = tc;
        snprintf(ua->meth, sizeof ua->meth, "%s", meth);
        snprintf(ua->uid, sizeof ua->uid, "%s", uid2);
        snprintf(ua->act, sizeof ua->act, "%s", act);
        snprintf(ua->qs, sizeof ua->qs, "%s", qsb);
        pthread_t th;
        if (worker_spawn(&th, upl_thread, ua) == 0) {
          pthread_detach(th);
          return;    /* reply deferred to HS_EV_WAKEUP -- loop stays free */
        }
      }
      if (ua) { free(ua->body); free(ua); }
      worker_release();
      reply_busy(c);
      return;
    }

    /* ---- Roadmap 24: /api/breach-monitors — standing breach exposure
     * orders. Only the SHA-1 of the identifier is ever stored; nothing here
     * echoes a plaintext address back, including audit payloads. ---- */
    if (eq(u, "/api/breach-monitors") || starts(u, "/api/breach-monitors/")) {
      tenant_ctx tc;
      if (tenant_or_reply(c, hm, &usr, &tc) != 0) return;

      char mid[128] = {0}, act[32] = {0};
      if (u.len > 21) {                        /* after "/api/breach-monitors/" */
        char rest[256] = {0};
        size_t rl = u.len - 21; if (rl >= sizeof rest) rl = sizeof rest - 1;
        memcpy(rest, u.buf + 21, rl);
        char *sl = strchr(rest, '/');
        if (sl) { *sl = 0; snprintf(act, sizeof act, "%s", sl + 1); }
        hs_url_decode(rest, strlen(rest), mid, sizeof mid, 0);
      }
      char meth[12] = {0};
      size_t ml = hm->method.len < sizeof meth - 1 ? hm->method.len : sizeof meth - 1;
      memcpy(meth, hm->method.buf, ml);
      char *bdy = NULL;
      if (hm->body.len) { bdy = malloc(hm->body.len + 1);
        /* Unchecked malloc was a NULL-pointer memcpy on every one of these
         * request bodies (up to JO_MAX_BODY_BYTES, attacker-sized) — an
         * allocation failure under memory pressure crashed the whole server
         * instead of degrading to "no body", which every callee here already
         * treats bdy==NULL as. */
        if (bdy) { memcpy(bdy, hm->body.buf, hm->body.len); bdy[hm->body.len] = 0; } }
      char cv[512] = {0}, lv[16] = {0};
      hs_get_var(&hm->query, "cursor", cv, sizeof cv);
      int hl = hs_get_var(&hm->query, "limit", lv, sizeof lv);
      /* POST .../rescan walks the whole corpus: on a worker, never the loop. */
      if (!strcmp(meth, "POST") && !strcmp(act, "rescan") && mid[0]) {
        ob_arg oa = {0};
        oa.kind = OB_BREACH_RESCAN;
        snprintf(oa.s1, sizeof oa.s1, "%s", mid);
        oa.tc = tc;
        if (ob_offload(c, &oa)) { free(bdy); return; }
      }
      /* POST domains/verify waits on a DNS-over-HTTPS lookup: on a worker too.
       * The worker owns the body; if no thread could be started ob_offload
       * hands it back and the request is served inline as before. */
      if (!strcmp(meth, "POST") && !strcmp(mid, "domains") && !strcmp(act, "verify")) {
        ob_arg oa = {0};
        oa.kind = OB_BREACH_VERIFY;
        oa.tc = tc;
        oa.body = bdy;
        if (ob_offload(c, &oa)) return;
      }
      int status = 200;
      char *body = breach_monitors_api(g_db, &tc, meth, mid, act, bdy,
                                       cv[0] ? cv : NULL,
                                       hl > 0 ? atoi(lv) : 0, &status);
      free(bdy);
      if (!body && status == 204) { hs_reply(c, 204, cors_h(c), "%s", ""); return; }
      if (!body) { reply_json(c, status, "{\"error\":\"server_error\"}"); return; }
      reply_json(c, status, body); free(body); return;
    }

    /* ---- Roadmap 38: /api/saved-searches subtree ---- */
    if (eq(u, "/api/saved-searches") || starts(u, "/api/saved-searches/")) {
      tenant_ctx tc;
      if (tenant_or_reply(c, hm, &usr, &tc) != 0) return;
      char sid[160] = {0}, act[64] = {0};
      if (u.len > 20) {                          /* after "/api/saved-searches/" */
        char rest[256] = {0};
        size_t rl = u.len - 20; if (rl >= sizeof rest) rl = sizeof rest - 1;
        memcpy(rest, u.buf + 20, rl);
        char *sl = strchr(rest, '/');
        if (sl) { *sl = 0; snprintf(act, sizeof act, "%s", sl + 1); }
        hs_url_decode(rest, strlen(rest), sid, sizeof sid, 0);
      }
      char meth[12] = {0};
      size_t ml = hm->method.len < sizeof meth - 1 ? hm->method.len : sizeof meth - 1;
      memcpy(meth, hm->method.buf, ml);
      char *bdy = NULL;
      if (hm->body.len) { bdy = malloc(hm->body.len + 1);
        /* Unchecked malloc was a NULL-pointer memcpy on every one of these
         * request bodies (up to JO_MAX_BODY_BYTES, attacker-sized) — an
         * allocation failure under memory pressure crashed the whole server
         * instead of degrading to "no body", which every callee here already
         * treats bdy==NULL as. */
        if (bdy) { memcpy(bdy, hm->body.buf, hm->body.len); bdy[hm->body.len] = 0; } }
      char qsb[512] = {0};
      if (qs_copy_or_414(c, hm, qsb, sizeof qsb)) { free(bdy); return; }
      int status = 200;
      char *body = savedsearchapi(g_db, &tc, meth, sid, act, qsb, bdy, &status);
      free(bdy);
      if (!body && status == 204) { hs_reply(c, 204, cors_h(c), "%s", ""); return; }
      if (!body) { reply_json(c, status, "{\"error\":\"server_error\"}"); return; }
      reply_json(c, status, body); free(body); return;
    }

    /* ---- Roadmap 38: /api/search-history (collection only). Workspace-wide
     * read since 2026-10-05 (every member sees every member's entries, each
     * naming its author; ?mine=1 narrows); clearing removes only the caller's
     * own. Both rules live inside the module. ---- */
    if (eq(u, "/api/search-history")) {
      tenant_ctx tc;
      if (tenant_or_reply(c, hm, &usr, &tc) != 0) return;
      char meth[12] = {0};
      size_t ml = hm->method.len < sizeof meth - 1 ? hm->method.len : sizeof meth - 1;
      memcpy(meth, hm->method.buf, ml);
      char qsb[512] = {0};
      if (qs_copy_or_414(c, hm, qsb, sizeof qsb)) { return; }
      /* POST carries {kind,params,result_count}; params is capped at
       * SS_PARAMS_MAX, so anything much larger is refused, never cut. */
      char *in = NULL;
      if (hm->body.len) {
        if (hm->body.len > SS_PARAMS_MAX + 1024) {
          reply_json(c, 413, "{\"error\":\"body_too_large\"}"); return;
        }
        in = malloc(hm->body.len + 1);
        if (!in) { reply_json(c, 500, "{\"error\":\"server_error\"}"); return; }
        memcpy(in, hm->body.buf, hm->body.len); in[hm->body.len] = 0;
      }
      int status = 200;
      char *body = searchhistoryapi(g_db, &tc, meth, qsb, in, &status);
      free(in);
      if (!body) { reply_json(c, status, "{\"error\":\"server_error\"}"); return; }
      reply_json(c, status, body); free(body); return;
    }

    /* ---- Roadmap 38: /api/permalink — stateless view-state codec. No
     * tenant_resolve: the token carries VIEW STATE ONLY and must never carry
     * authorization. It stays inside the authenticated region anyway, so an
     * anonymous scanner can't use it as a free JSON parser. ---- */
    if (eq(u, "/api/permalink") || starts(u, "/api/permalink/")) {
      static char tok[PL_TOKEN_MAX + 8];         /* 4 KB — too big for stack */
      tok[0] = 0;
      if (u.len > 15) {                          /* after "/api/permalink/" */
        size_t rl = u.len - 15;
        if (rl <= PL_TOKEN_MAX)
          hs_url_decode(u.buf + 15, rl, tok, sizeof tok, 0);
        else tok[0] = 0;                         /* over-long → 400 below */
      }
      char meth[12] = {0};
      size_t ml = hm->method.len < sizeof meth - 1 ? hm->method.len : sizeof meth - 1;
      memcpy(meth, hm->method.buf, ml);
      char *bdy = NULL;
      if (hm->body.len) { bdy = malloc(hm->body.len + 1);
        /* Unchecked malloc was a NULL-pointer memcpy on every one of these
         * request bodies (up to JO_MAX_BODY_BYTES, attacker-sized) — an
         * allocation failure under memory pressure crashed the whole server
         * instead of degrading to "no body", which every callee here already
         * treats bdy==NULL as. */
        if (bdy) { memcpy(bdy, hm->body.buf, hm->body.len); bdy[hm->body.len] = 0; } }
      int status = 200;
      char *body = permalinkapi(meth, tok, bdy, &status);
      free(bdy);
      if (!body) { reply_json(c, status, "{\"error\":\"server_error\"}"); return; }
      reply_json(c, status, body); free(body); return;
    }

    /* ---- /api/members[/\*] — member roster + invites (tenant-scoped) ---- */
    if (eq(u, "/api/members") || starts(u, "/api/members/")) {
      tenant_ctx tc;
      if (tenant_or_reply(c, hm, &usr, &tc) != 0) return;

      char seg[128] = {0}, act[128] = {0};
      if (u.len > 13) {                          /* after "/api/members/" */
        char rest[256] = {0};
        size_t rl = u.len - 13; if (rl >= sizeof rest) rl = sizeof rest - 1;
        memcpy(rest, u.buf + 13, rl);
        char *sl = strchr(rest, '/');
        if (sl) { *sl = 0; hs_url_decode(sl + 1, strlen(sl + 1), act, sizeof act, 0); }
        hs_url_decode(rest, strlen(rest), seg, sizeof seg, 0);
      }
      char meth[12] = {0};
      size_t ml = hm->method.len < sizeof meth - 1 ? hm->method.len : sizeof meth - 1;
      memcpy(meth, hm->method.buf, ml);
      char *bdy = NULL;
      if (hm->body.len) { bdy = malloc(hm->body.len + 1);
        /* Unchecked malloc was a NULL-pointer memcpy on every one of these
         * request bodies (up to JO_MAX_BODY_BYTES, attacker-sized) — an
         * allocation failure under memory pressure crashed the whole server
         * instead of degrading to "no body", which every callee here already
         * treats bdy==NULL as. */
        if (bdy) { memcpy(bdy, hm->body.buf, hm->body.len); bdy[hm->body.len] = 0; } }
      int status = 200;
      char *body = tenantapi_members(g_db, &tc, meth, seg, act, bdy, &status);
      free(bdy);
      if (!body) { reply_json(c, status, "{\"error\":\"server_error\"}"); return; }
      reply_json(c, status, body); free(body); return;
    }

    /* ---- P7 Wave 3c: /api/keys + /api/tenant-keys (tenant-resolved) ---- */
    if (eq(u,"/api/keys") || starts(u,"/api/keys/") ||
        eq(u,"/api/tenant-keys") || starts(u,"/api/tenant-keys/")) {
      /* Platform keys (/api/keys*) → platform-operator only (product
       * decision; DIVERGES from Node, which mounts /api/keys with NO
       * requirePlatformOperator). /api/tenant-keys* keeps its existing
       * tenant-resolution guard so tenant admins retain BYOK self-service. */
      /* (the operator gate for the /api/keys family is the route table's: keys / key) */
      tenant_ctx tc;
      if (tenant_or_reply(c, hm, &usr, &tc) != 0) return;
      char meth[12] = {0};
      size_t ml = hm->method.len < 11 ? hm->method.len : 11;
      memcpy(meth, hm->method.buf, ml);
      char *bdy = NULL;
      if (hm->body.len) { bdy = malloc(hm->body.len+1);
        /* See the identical guard on the other bdy = malloc() sites above:
         * unchecked, this was a NULL-pointer memcpy on an attacker-sized body. */
        if (bdy) { memcpy(bdy, hm->body.buf, hm->body.len); bdy[hm->body.len]=0; } }
      int status = 200; char *body;
      int tenantk = starts(u,"/api/tenant-keys");
      const char *base = tenantk ? "/api/tenant-keys" : "/api/keys";
      char seg[128] = {0};
      if (u.len > strlen(base) + 1) {
        size_t sl = u.len - strlen(base) - 1;
        char enc[256] = {0};
        if (sl < sizeof enc) { memcpy(enc, u.buf + strlen(base) + 1, sl);
          hs_url_decode(enc, sl, seg, sizeof seg, 0); }
      }
      /* GET /api/tenant-keys/:NAME returns the DECRYPTED key. keysapi.c now
       * requires owner/admin for it, and this is the second half of that fix:
       * the same platform-operator gate the breach corpus carries, for the
       * same reason — a stored third-party credential in cleartext is not an
       * ordinary tenant read. Listing (/api/tenant-keys) and writing (PUT)
       * are untouched, so BYOK self-service still works for tenant admins. */
      if (tenantk && seg[0] && strcmp(seg,"policy") != 0 &&
          strcmp(meth,"GET") == 0) {
        int oc = opgate_check(&usr);
        if (oc != 0) {
          free(bdy);
          if (oc == -401) reply_json(c,401,"{\"error\":\"Auth required\"}");
          else if (oc == -1403)
            reply_json(c,403,"{\"error\":\"Platform operator access not configured\"}");
          else reply_json(c,403,"{\"error\":\"Platform operator role required\"}");
          return;
        }
      }
      /* /api/keys is the PLATFORM credential store — one JSON overlay that
       * every tenant's collectors resolve before getenv. keysapi_platform()
       * guards it with is_admin_role(t->role), which is the caller's role
       * inside their OWN workspace, and creating a workspace makes you its
       * owner. So any user could read every stored third-party credential in
       * cleartext and PUT a replacement that takes effect for everyone. Its
       * own header says "requirePlatformAdmin"; nothing implemented that.
       * The whole family is operator-gated here, GET and PUT alike — a write
       * to this store is if anything the more dangerous half. */
      /* (enforced by the route table: keys / key are RG_OPERATOR, GET and PUT
       * alike, so this handler no longer repeats the gate.) */
      if (tenantk) body = keysapi_tenant(g_db,&tc,meth,seg,bdy,&status);
      else         body = keysapi_platform(g_db,&tc,meth,seg,bdy,&status);
      /* A platform key read (GET /api/keys/:name returns it in cleartext) or
       * write is a credential event; the workspace-key reveal was audited and
       * these were not (audit 2026-11-07). The value is never logged. */
      if (!tenantk && seg[0] && status >= 200 && status < 300 &&
          (strcmp(meth,"GET") == 0 || strcmp(meth,"PUT") == 0 ||
           strcmp(meth,"POST") == 0 || strcmp(meth,"DELETE") == 0))
        audit_write(g_db, "platform", usr.id,
                    strcmp(meth,"GET") == 0 ? "platform.key.reveal" : "platform.key.write",
                    seg, NULL);
      free(bdy);
      if (!body) { reply_json(c,status,"{\"error\":\"server_error\"}"); return; }
      reply_json(c,status,body); free(body); return;
    }

    /* ---- P7 Wave 3a: tenant-resolved routes (/api/me, /api/audit) ---- */
    if (eq(u, "/api/me") || eq(u, "/api/audit") || eq(u, "/api/audit/verify")) {
      /* GET /api/me resolves LENIENTLY: a stale X-Tenant-Id falls back to
       * the first workspace and the reply names the one used, so a client
       * can recover. /api/audit[/verify] are strict like every other route. */

      /* ?scope=platform (2026-11-12): the operator chain — rows written under
       * the reserved "platform" tenant (cadence/schedule/threshold
       * edits, collector runs, raw evidence reads) — had no reader. Platform
       * operator only, decided BEFORE tenant resolution so an operator with no
       * workspace membership can still read it; a
       * workspace owner/admin gets 403. The decision is
       * tenantapi_audit_chain(), pinned in tests/unit/test_audit_chain.c. */
      if (!eq(u, "/api/me")) {
        char scv[24] = {0};
        int hs = hs_get_var(&hm->query, "scope", scv, sizeof scv);
        /* -4 is "no such parameter" (httpsrv.c), which is the documented
         * default, the workspace chain. Treating every negative as bad made
         * the route answer 400 bad_scope to a request with no ?scope= at all
         * (audit 2026-12-12). Only a scope that is present and unreadable
         * (too long, bad escape) is refused. */
        if (hs < 0 && hs != -4) { reply_json(c, 400, "{\"error\":\"bad_scope\"}"); return; }
        if (hs > 0 && strcmp(scv, "workspace") != 0) {
          int oc = opgate_check(&usr);
          if (oc == -401) { reply_json(c, 401, "{\"error\":\"Auth required\"}"); return; }
          const char *chain = NULL;
          int ast = tenantapi_audit_chain(scv, oc == 0, NULL, &chain);
          if (ast == 400) {
            reply_json(c, 400, "{\"error\":\"bad_scope\",\"detail\":\"scope is "
                       "'workspace' (the default) or 'platform'\"}");
            return;
          }
          if (ast != 0 || !chain) {
            reply_json(c, 403, "{\"error\":\"forbidden\",\"detail\":\"the "
                       "platform audit chain requires the platform operator role\"}");
            return;
          }
          if (eq(u, "/api/audit/verify")) {
            sem_spawn(c, hm, audit_verify_route, chain, "", 1);
            return;
          }
          char lv[16] = {0}, ov[16] = {0};
          int hl = hs_get_var(&hm->query, "limit", lv, sizeof lv);
          int ho = hs_get_var(&hm->query, "offset", ov, sizeof ov);
          char *pb = tenantapi_audit_list(g_db, chain,
                                          hl > 0 ? atoi(lv) : 100, ho > 0 ? atoi(ov) : 0);
          if (!pb) { reply_json(c, 500, "{\"error\":\"server_error\"}"); return; }
          reply_json(c, 200, pb); free(pb); return;
        }
      }

      tenant_ctx tc;
      if (tenant_or_reply_ex(c, hm, &usr, &tc, eq(u, "/api/me")) != 0) return;

      /* The audit log names members, the actions they took and on what. It
       * was readable by ANY member of the workspace — a viewer included —
       * while every write it records is owner/admin- or operator-gated
       * (flagged 2026-11-07). Owner/admin of the workspace, or the platform
       * operator; /api/me stays open to every member. */
      if (!eq(u, "/api/me") && opgate_check(&usr) != 0 &&
          strcmp(tc.role, "owner") != 0 && strcmp(tc.role, "admin") != 0) {
        reply_json(c, 403, "{\"error\":\"forbidden\",\"detail\":\"the audit "
                   "log requires workspace owner/admin or platform operator\"}");
        return;
      }
      /* The chain walk is the whole log, streamed: off the event loop. */
      if (eq(u, "/api/audit/verify")) {
        sem_spawn(c, hm, audit_verify_route, tc.tenant_id, "", 0);
        return;
      }
      char *body;
      if (eq(u, "/api/me"))                body = tenantapi_me(g_db, &tc);
      else {
        char lv[16] = {0}, ov[16] = {0};
        int hl = hs_get_var(&hm->query, "limit", lv, sizeof lv);
        int ho = hs_get_var(&hm->query, "offset", ov, sizeof ov);
        body = tenantapi_audit_list(g_db, tc.tenant_id,
                                    hl > 0 ? atoi(lv) : 100, ho > 0 ? atoi(ov) : 0);
      }
      if (!body) { reply_json(c, 500, "{\"error\":\"server_error\"}"); return; }
      reply_json(c, 200, body); free(body); return;
    }

    /* ---- P7 Wave 2: /api/entities/\* (entity graph, pure SQLite) ----
     * These routes reached entityapi without ever resolving a tenant, and
     * entityapi had no tenant predicate — the whole subtree was cross-tenant
     * readable. Resolve once here, at the top of the subtree, and pass the id
     * down; casesapi/aoiapi/exportapi all do exactly this. */
    if (eq(u, "/api/entities/stats") || eq(u, "/api/entities/search") ||
        starts(u, "/api/entities/")) {
      tenant_ctx etc;
      if (tenant_or_reply(c, hm, &usr, &etc) != 0) return;
      /* Breach-derived rows live under a reserved tenant sentinel and are
       * invisible to the ordinary shared-graph predicate; only a platform
       * operator sees them. Evaluated once for the whole subtree. */
      const int e_op = (opgate_check(&usr) == 0);

    if (eq(u, "/api/entities/stats")) {
      /* Off-loop (entities_route): six uncached COUNTs, one of them over
       * effectively the whole of intel_items. */
      sem_spawn(c, hm, entities_route, etc.tenant_id, "", e_op);
      return;
    }
    if (eq(u, "/api/entities/search")) {
      char qv[512] = {0}, tv[128] = {0}, lv[16] = {0}, ov[16] = {0};
      hs_get_var(&hm->query, "q", qv, sizeof qv);
      int ht = hs_get_var(&hm->query, "type", tv, sizeof tv);
      int hl = hs_get_var(&hm->query, "limit", lv, sizeof lv);
      int ho = hs_get_var(&hm->query, "offset", ov, sizeof ov);
      /* trim q; empty → the empty envelope (matches entities.js) */
      char *qs = qv; while (*qs == ' ') qs++;
      size_t ql = strlen(qs);
      while (ql && qs[ql-1] == ' ') qs[--ql] = 0;
      /* ?mode=hybrid embeds the query: off the event loop (entityapi.h). */
      char mv[16] = {0};
      if (*qs && hs_get_var(&hm->query, "mode", mv, sizeof mv) > 0 &&
          !strcmp(mv, "hybrid")) {
        sem_spawn(c, hm, entityapi_search_route, etc.tenant_id, "", e_op);
        return;
      }
      /* This used to answer the bare literal {"results":[]}, which is now the
       * one reply on this route without the page/meta envelope every other
       * reply carries — a client would have to special-case it. Left to
       * entityapi_search_scoped, which emits the empty envelope itself.
       * Scoped, like the populated call below it: the operator flag is what
       * decides whether breach-quarantined nodes are reachable at all. */
      if (!*qs) {
        char *eb = entityapi_search_scoped(g_db, "", ht > 0 ? tv : NULL,
                                           hl > 0 ? atoi(lv) : 0,
                                           ho > 0 ? atoi(ov) : 0,
                                           etc.tenant_id, e_op);
        if (!eb) { reply_json(c, 500, "{\"error\":\"search_failed\"}"); return; }
        reply_json(c, 200, eb); free(eb); return;
      }
      /* A real query goes off-loop (entities_route): an unbounded COUNT of
       * the full-text matches and a sort of all of them by mention count,
       * fired once per keystroke by the search box. */
      sem_spawn(c, hm, entities_route, etc.tenant_id, "search", e_op);
      return;
    }
    /* GET /api/entities/merge-review?status=&limit=&offset= — the merges a
     * person has to decide (core/entity_review.h). A member sees the pairs
     * of its own workspace and the shared graph; an operator every pair. */
    if (eq(u, "/api/entities/merge-review")) {
      /* Off-loop (routes.c RR_WORKER): the tenant view checks every shared
       * entity's mentions against the item attribution, per row. */
      sem_spawn(c, hm, merge_review_list_route, etc.tenant_id, "", e_op);
      return;
    }
    /* POST /api/entities/merge-review/approve|reject {"entity_a","entity_b"}:
     * a platform operator's decision (the route table gates it). */
    if (eq(u, "/api/entities/merge-review/approve") ||
        eq(u, "/api/entities/merge-review/reject")) {
      if (!e_op) { reply_json(c, 403, "{\"error\":\"operator_required\"}"); return; }
      const int rej = eq(u, "/api/entities/merge-review/reject");
      char ea[300] = {0}, eb2[300] = {0};
      int okb = 0;
      if (hm->body.len && hm->body.len < 4096) {
        cJSON *jb = cJSON_ParseWithLength(hm->body.buf, hm->body.len);
        const cJSON *ja = jb ? cJSON_GetObjectItem(jb, "entity_a") : NULL;
        const cJSON *jbb = jb ? cJSON_GetObjectItem(jb, "entity_b") : NULL;
        if (cJSON_IsString(ja) && cJSON_IsString(jbb) && ja->valuestring[0] &&
            jbb->valuestring[0] && strlen(ja->valuestring) < sizeof ea &&
            strlen(jbb->valuestring) < sizeof eb2 &&
            !strchr(ja->valuestring, '\x1f') && !strchr(jbb->valuestring, '\x1f')) {
          snprintf(ea, sizeof ea, "%s", ja->valuestring);
          snprintf(eb2, sizeof eb2, "%s", jbb->valuestring);
          okb = 1;
        }
        cJSON_Delete(jb);
      }
      if (!okb) {
        reply_json(c, 400, "{\"error\":\"entity_a_and_entity_b_required\"}");
        return;
      }
      char pid[600];
      snprintf(pid, sizeof pid, "%s\x1f%s", ea, eb2);
      sem_spawn(c, hm, merge_review_route, usr.id, pid, rej);
      return;
    }
    if (starts(u, "/api/entities/")) {
      /* parse "/api/entities/<type>/<id>[/graph|/mentions]" */
      char raw[1024] = {0};
      size_t rl = u.len - 14;                 /* after "/api/entities/" */
      if (rl >= sizeof raw) rl = sizeof raw - 1;
      memcpy(raw, u.buf + 14, rl);
      char type[256] = {0}, eid[512] = {0}, tail[32] = {0};
      char *sl1 = strchr(raw, '/');
      if (sl1) {
        *sl1 = 0;
        char *rest = sl1 + 1;
        char *sl2 = strchr(rest, '/');
        if (sl2) { *sl2 = 0; snprintf(tail, sizeof tail, "%s", sl2 + 1); }
        hs_url_decode(raw, strlen(raw), type, sizeof type, 0);
        hs_url_decode(rest, strlen(rest), eid, sizeof eid, 0);
        char *body = NULL; int notfound = 0;
        if (tail[0] == 0) {
          body = entityapi_get_scoped(g_db, type, eid, etc.tenant_id, e_op);
          notfound = !body;
        } else if (strcmp(tail, "graph") == 0) {
          char dv[16] = {0}, rtv[256] = {0}, xhv[16] = {0}, mnv[16] = {0};
          int hd = hs_get_var(&hm->query, "depth", dv, sizeof dv);
          int hr = hs_get_var(&hm->query, "rel_types", rtv, sizeof rtv);
          int hx = hs_get_var(&hm->query, "exclude_hubs", xhv, sizeof xhv);
          int hmn = hs_get_var(&hm->query, "max_nodes", mnv, sizeof mnv);
          body = entityapi_graph_scoped(g_db, type, eid, hd > 0 ? atoi(dv) : 1,
                                        hr > 0 ? rtv : NULL,
                                        hx > 0 ? atoi(xhv) : 0,
                                        hmn > 0 ? atoi(mnv) : 0,
                                        etc.tenant_id, e_op);
          notfound = !body;
        } else if (strcmp(tail, "mentions") == 0) {
          /* Off-loop (entities_route): for a hub entity this counts, joins
           * and sorts millions of mention rows. The type and id travel in
           * the worker's one id field; a pair too long for it is answered
           * inline below rather than cut short. */
          { char mid[sizeof ((sem_arg *)0)->id];
            if (snprintf(mid, sizeof mid, "m\x1f%s\x1f%s", type, eid) < (int)sizeof mid) {
              sem_spawn(c, hm, entities_route, etc.tenant_id, mid, e_op);
              return;
            } }
          char lv[16] = {0}, ov[16] = {0};
          int hl = hs_get_var(&hm->query, "limit", lv, sizeof lv);
          int ho = hs_get_var(&hm->query, "offset", ov, sizeof ov);
          body = entityapi_mentions_scoped(g_db, type, eid,
                                           hl > 0 ? atoi(lv) : 0,
                                           ho > 0 ? atoi(ov) : 0,
                                           etc.tenant_id, e_op);
          notfound = !body;
        } else if (strcmp(tail, "merges") == 0) {
          /* Why this node is (or is not) the same as another. Same tenant +
           * breach scoping as every sibling: the counterpart entity is joined
           * under the same disjunct, so a quarantined node is never named. */
          char lv[16] = {0}, ov[16] = {0};
          int hl = hs_get_var(&hm->query, "limit", lv, sizeof lv);
          int ho = hs_get_var(&hm->query, "offset", ov, sizeof ov);
          body = entityapi_merges_scoped(g_db, type, eid,
                                         hl > 0 ? atoi(lv) : 0,
                                         ho > 0 ? atoi(ov) : 0,
                                         etc.tenant_id, e_op);
          notfound = !body;
        } else if (strcmp(tail, "breaches") == 0) {
          /* roadmap item 23 — entity → its breaches (catalog metadata only;
           * secrets stay behind breach_adapter's operator reveal path). */
          char lv[16] = {0}, ov[16] = {0};
          int hl = hs_get_var(&hm->query, "limit", lv, sizeof lv);
          int ho = hs_get_var(&hm->query, "offset", ov, sizeof ov);
          /* Operator-only, and DENIED rather than emptied. Every row this
           * can return is breach-derived by construction, so there is no
           * partial view to serve — and an empty list is indistinguishable
           * from the truthful "this identifier appears in no breach", a false
           * negative an analyst would act on. Worse, if clean entities
           * answered 0 and breached ones refused, the difference between the
           * two responses would itself be the exposure oracle. So the denial
           * is uniform across every entity. */
          if (!e_op) {
            reply_json(c, 403, "{\"error\":\"Platform operator role required\"}");
            return;
          }
          body = entityapi_breaches_scoped(g_db, type, eid, hl > 0 ? atoi(lv) : 0,
                                           ho > 0 ? atoi(ov) : 0,
                                           etc.tenant_id, 1);
          notfound = !body;
        }
        if (notfound) { reply_json(c, 404, "{\"error\":\"not_found\"}"); return; }
        if (body) { reply_json(c, 200, body); free(body); return; }
      }
      reply_json(c, 404, "{\"error\":\"not_found\"}");
      return;
    }
    }   /* end /api/entities/\* tenant-resolved block */

    /* GET /api/data/cameras/discovery-feed — port of data.js getDiscoveryFeed
     * route. Explicit (the generic /api/data/ matcher below rejects a
     * 2-segment tail). Plain-auth, not operator-gated (== Node data router). */
    if (eq(u, "/api/data/cameras/discovery-feed")) {
      /* Off-loop: sorts every camera row on a JSON field no index covers. */
      sem_spawn(c, hm, misc_scan_route, "", "", 5);
      return;
    }

    /* GET /api/world/{aviation,cameras}/... — OSIRIS aircraft card + camera
     * viewer lookups (core/worldmobapi.c). Upstream lookups run off-loop. */
    if (eq(u, "/api/world/cameras/details")) {
      char *ids = NULL;
      {
        size_t cap = 8192;
        ids = calloc(1, cap);
        if (ids) hs_get_var(&hm->query, "ids", ids, cap);
      }
      int st = 500;
      char *body = ids ? worldmob_camera_details(g_db, ids, &st) : NULL;
      free(ids);
      if (!body) { reply_json(c, 500, "{\"error\":\"camera details failed\"}"); return; }
      reply_json(c, st, body); free(body); return;
    }
    if (eq(u, "/api/world/aviation/live") || eq(u, "/api/world/aviation/aircraft") ||
        eq(u, "/api/world/aviation/route") || eq(u, "/api/world/cameras/resolve")) {
      ob_arg oa = {0};
      oa.kind = OB_WORLDMOB;
      const char *what = eq(u, "/api/world/aviation/live") ? "live"
                       : eq(u, "/api/world/aviation/aircraft") ? "aircraft"
                       : eq(u, "/api/world/aviation/route") ? "route" : "resolve";
      const char *param = !strcmp(what, "route") ? "callsign"
                        : !strcmp(what, "resolve") ? "url" : "hex";
      snprintf(oa.s1, sizeof oa.s1, "%s", what);
      int got = hs_get_var(&hm->query, param, oa.s2, sizeof oa.s2);
      if (got < 0 || (size_t)got >= sizeof oa.s2 - 1) {
        reply_json(c, 400, "{\"error\":\"missing or over-long parameter\"}");
        return;
      }
      if (ob_offload(c, &oa)) return;
      int st = 500;
      char *body = worldmob_lookup(oa.s1, oa.s2, &st);
      if (!body) { reply_json(c, 500, "{\"error\":\"server_error\"}"); return; }
      reply_json(c, st, body); free(body); return;
    }

    /* GET /api/data/cameras/proxy?camera_uid= — port of data.js cameras/proxy.
     * Serves the upstream camera image over our own origin so iOS doesn't need
     * an ATS exception per discovered IP. Bytes are from an arbitrary internet
     * camera, so: nosniff, and the content type is echoed only after it was
     * checked to be image/\*. Explicit route — the generic /api/data/ matcher
     * below would treat "cameras/proxy" as a layer id. */
    if (eq(u, "/api/data/cameras/proxy")) {
      char cu[192] = {0};
      hs_get_var(&hm->query, "camera_uid", cu, sizeof cu);
      /* Off-loop: on a cache miss this fetches from an arbitrary internet
       * camera at a 5 s timeout. The image comes back through the binary
       * parking path (wakeup_reply_raw), since the wakeup pipe carries text. */
      {
        ob_arg oa = {0};
        oa.kind = OB_CAMPROXY;
        snprintf(oa.s1, sizeof oa.s1, "%s", cu);
        if (ob_offload(c, &oa)) return;
      }
      unsigned char *img = NULL; size_t ilen = 0;
      char ictype[64] = {0}; int istatus = 400;
      char *ej = camera_proxy_fetch(g_db, cu, &img, &ilen,
                                    ictype, sizeof ictype, &istatus);
      if (ej) { reply_json(c, istatus, ej); free(ej); return; }
      hs_printf(c,
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %lu\r\n"
        "X-Content-Type-Options: nosniff\r\n"
        "Cache-Control: public, max-age=30\r\n%s\r\n",
        ictype[0] ? ictype : "image/jpeg", (unsigned long)ilen, cors_h(c));
      hs_send(c, img, ilen);
      c->is_resp = 0;
      free(img);
      return;
    }

    /* GET /api/data/cameras/run-status — live fan-out progress. Plain-auth,
     * beside discovery-feed. The clients' progress UI (useCameraDiscoveryStream
     * / LayersTab's `triggering`) was written against WebSocket events the C
     * backend has never emitted — there is no /ws server here at all — so this
     * poll endpoint is what makes a running fan-out observable. */
    if (eq(u, "/api/data/cameras/run-status")) {
      pthread_mutex_lock(&g_camlock);
      int running = g_cam.running, tot = g_cam.channels_total,
          done = g_cam.channels_done, skip = g_cam.channels_skipped;
      long long ing = g_cam.ingested, lastIng = g_cam.last_ingested;
      long lastDur = g_cam.last_duration_ms;
      time_t fin = g_cam.last_finished;
      char rid[40], sat[40], cur[80];
      snprintf(rid, sizeof rid, "%s", g_cam.run_id);
      snprintf(sat, sizeof sat, "%s", g_cam.started_at);
      snprintf(cur, sizeof cur, "%s", g_cam.current);
      pthread_mutex_unlock(&g_camlock);

      long cooldown = 0;
      if (fin) {
        long since = (long)(time(NULL) - fin);
        cooldown = since >= CAM_COOLDOWN_SEC ? 0 : CAM_COOLDOWN_SEC - since;
      }
      cJSON *o = cJSON_CreateObject();
      cJSON_AddBoolToObject(o, "running", running);
      if (rid[0]) cJSON_AddStringToObject(o, "run_id", rid);
      else        cJSON_AddNullToObject(o, "run_id");
      if (sat[0]) cJSON_AddStringToObject(o, "started_at", sat);
      else        cJSON_AddNullToObject(o, "started_at");
      if (cur[0]) cJSON_AddStringToObject(o, "current_channel", cur);
      else        cJSON_AddNullToObject(o, "current_channel");
      cJSON_AddNumberToObject(o, "channels_total",   tot);
      cJSON_AddNumberToObject(o, "channels_done",    done);
      cJSON_AddNumberToObject(o, "channels_skipped", skip);
      cJSON_AddNumberToObject(o, "cameras_ingested", (double)ing);
      cJSON_AddNumberToObject(o, "cooldown_remaining_sec", (double)cooldown);
      if (fin) {
        cJSON_AddNumberToObject(o, "last_duration_ms", (double)lastDur);
        cJSON_AddNumberToObject(o, "last_ingested",    (double)lastIng);
      } else {
        cJSON_AddNullToObject(o, "last_duration_ms");
        cJSON_AddNullToObject(o, "last_ingested");
      }
      char *body = cJSON_PrintUnformatted(o);
      cJSON_Delete(o);
      if (!body) { reply_json(c, 500, "{\"error\":\"oom\"}"); return; }
      reply_json(c, 200, body); free(body); return;
    }

    /* POST /api/data/cameras/trigger — fan out over every camera-discovery
     * channel on a detached thread (== Node withCollectorRun, not awaited).
     * Keeps the {started, already_running} contract both clients parse;
     * run_id / channels_total / skipped are additive. */
    if (eq(u, "/api/data/cameras/trigger")) {
      /* POST only — this fans out over every camera-discovery channel (16
       * scrapers) on a detached thread. A GET that does that is a write path
       * any prefetch can fire. */
      if (hm->method.len != 4 || memcmp(hm->method.buf, "POST", 4) != 0) {
        reply_json(c, 405, "{\"error\":\"method_not_allowed\"}"); return;
      }
      /* Same gate as POST /api/intel/sources/:id/run (API-12): this fans out
       * over 16 scrapers on the platform's egress and a worker slot, so a
       * plain signed-in user may not fire it. */
      {
        hs_str *xt = hs_get_header(hm, "X-Tenant-Id");
        char xtid[128] = {0};
        if (xt && xt->len < sizeof xtid) { memcpy(xtid, xt->buf, xt->len); xtid[xt->len] = 0; }
        char rk[160], gb[256];
        snprintf(rk, sizeof rk, "run:%s", usr.id);
        int gs = collector_run_gate(g_db, &usr, xtid, 0, rk, gb, sizeof gb);
        if (gs) { reply_json(c, gs, gb); return; }
      }
      audit_write(g_db, "platform", usr.id, "collector.run", "camera-discovery", NULL);
      const source_def *ch[CAM_MAX_CHANNELS];
      int nch = cam_channels(ch, CAM_MAX_CHANNELS);
      /* No channels registered is a real fault, not a quiet no-op — the old
       * code returned started:false here and both clients read that as "fine",
       * which is how a dead trigger went unnoticed. */
      if (nch == 0) {
        reply_json(c, 500,
          "{\"started\":false,\"already_running\":false,"
          "\"error\":\"no_camera_channels_registered\"}");
        return;
      }
      /* Cooldown before the single-flight check: a caller inside the window
       * gets told why, not just "not started". */
      pthread_mutex_lock(&g_camlock);
      time_t fin = g_cam.last_finished;
      pthread_mutex_unlock(&g_camlock);
      if (fin) {
        long since = (long)(time(NULL) - fin);
        if (since < CAM_COOLDOWN_SEC) {
          char b[160];
          snprintf(b, sizeof b,
            "{\"started\":false,\"already_running\":false,"
            "\"skipped\":\"cooldown\",\"retry_after_sec\":%ld}",
            CAM_COOLDOWN_SEC - since);
          reply_json(c, 200, b);
          return;
        }
      }
      if (!run_begin(CAM_COLLECTOR)) {
        reply_json(c, 200,
          "{\"started\":false,\"already_running\":true}"); return;
      }
      if (!worker_admit()) { run_end(CAM_COLLECTOR); reply_busy(c); return; }
      cam_trig_arg *ta = calloc(1, sizeof *ta);
      if (!ta) {
        run_end(CAM_COLLECTOR); worker_release();
        reply_json(c, 500,
          "{\"started\":false,\"already_running\":false}"); return;
      }
      ta->db = g_db;

      /* Arm the progress block BEFORE the thread exists, so a run-status poll
       * that lands between the reply and the thread's first tick already sees
       * running:true rather than a stale idle snapshot. */
      pthread_mutex_lock(&g_camlock);
      g_cam.running = 1;
      g_cam.channels_total = nch;
      g_cam.channels_done = 0;
      g_cam.channels_skipped = 0;
      g_cam.ingested = 0;
      g_cam.current[0] = 0;
      jo_iso_now(g_cam.started_at, sizeof g_cam.started_at);
      snprintf(g_cam.run_id, sizeof g_cam.run_id, "cam-%llu",
               (unsigned long long)hs_millis());
      char run_id[40];
      snprintf(run_id, sizeof run_id, "%s", g_cam.run_id);
      pthread_mutex_unlock(&g_camlock);

      pthread_t th;
      if (worker_spawn(&th, cam_trigger_thread, ta) == 0) {
        pthread_detach(th);
        char b[192];
        snprintf(b, sizeof b,
          "{\"started\":true,\"already_running\":false,"
          "\"run_id\":\"%.38s\",\"channels_total\":%d}", run_id, nch);
        reply_json(c, 200, b);
      } else {
        pthread_mutex_lock(&g_camlock);
        g_cam.running = 0;
        pthread_mutex_unlock(&g_camlock);
        run_end(CAM_COLLECTOR); free(ta); worker_release();
        reply_json(c, 500,
          "{\"started\":false,\"already_running\":false}");
      }
      return;
    }

    /* GET /api/data/<sweep-layer> — unified-* / cameras / unified-stations /
     * unified-station-footprints served from the sweep stores, then the
     * generic collector layer. An id neither of them can answer falls through
     * to the 404 at the bottom of this function — there is no 501 here (there
     * once was; the sentence saying so outlived it). */
    if (starts(u, "/api/data/")) {
      char did[256];
      if (seg(u, "/api/data/", "", did, sizeof did)) {
        /* A maintenance pod (collector `_*`) is not a map layer: it writes the
         * shared database directly and returns no features. This route never
         * runs one (API-02); the operator-gated /run route does. */
        {
          const source_def *pd = registry_get(did);
          if (pd && sched_is_pod(pd)) {
            reply_json(c, 403, "{\"error\":\"forbidden\",\"detail\":"
                       "\"maintenance pods are not served as layers\"}");
            return;
          }
        }
        /* The layer reads intel_items: scope it to the caller's tenant (own
         * rows + the shared corpus), as every other intel read is. */
        tenant_ctx dtc;
        if (tenant_or_reply(c, hm, &usr, &dtc) != 0) return;
        /* ?offset=N: the next page of a capped cold sweep layer, as its
         * _meta.next_offset names it. Anything but a non-negative integer is
         * refused rather than read as 0 (that would serve page 1 again). */
        long long doff = 0;
        { char ov[32] = {0};
          if (hs_get_var(&hm->query, "offset", ov, sizeof ov) > 0) {
            char *oe = NULL;
            errno = 0;
            doff = strtoll(ov, &oe, 10);
            if (errno || !oe || *oe || oe == ov || doff < 0) {
              reply_json(c, 400, "{\"error\":\"bad_offset\",\"detail\":"
                         "\"offset must be a non-negative integer\"}");
              return;
            }
          } }
        /* Deferred to a worker: this can run a collector (see datarun_thread
         * for the measurement that forced it). */
        if (!worker_admit()) { reply_busy(c); return; }
        datarun_arg *da = calloc(1, sizeof *da);
        if (da) {
          da->mgr = c->mgr; da->cid = c->id; da->db = g_db;
          da->offset = doff;
          snprintf(da->tenant, sizeof da->tenant, "%s", dtc.tenant_id);
          snprintf(da->uid, sizeof da->uid, "%s", usr.id);
          da->usr = usr;
          da->email_verified = auth_email_verified();
          { hs_str *xt = hs_get_header(hm, "X-Tenant-Id");
            if (xt && xt->len < sizeof da->xtid) { memcpy(da->xtid, xt->buf, xt->len); da->xtid[xt->len] = 0; } }
          /* Refuse rather than truncate, like the /run route: a truncated id
           * would serve the layer that happens to share the prefix. `did` and
           * da->id are both 256, so this cannot fire today; it stays as the
           * guard for whichever of the two is resized first. */
          if (snprintf(da->id, sizeof da->id, "%s", did) < (int)sizeof da->id) {
            pthread_t th;
            if (worker_spawn(&th, datarun_thread, da) == 0) {
              pthread_detach(th);
              return;    /* reply deferred to HS_EV_WAKEUP — loop stays free */
            }
          }
          free(da);
        }
        worker_release();        /* never spawned; the slot is not ours */
        /* Thread spawn failed (rare): run inline rather than drop the request.
         * This is the old behaviour, freeze included, and it is the right
         * trade for an allocation failure that should not happen. */
        int foff = doff > 2147483647LL ? 2147483647 : (int)doff;
        char *body = dataapi_layer_is_fused(did)
                       ? dataapi_layer_fc(g_db, did, dtc.tenant_id, 0, foff) : NULL;
        if (!body) body = sweepapi_data_at(g_db, did, doff);
        datarun_arg ia = {0};
        snprintf(ia.uid, sizeof ia.uid, "%s", usr.id);
        snprintf(ia.id, sizeof ia.id, "%s", did);
        ia.db = g_db; ia.usr = usr;
        { hs_str *xt = hs_get_header(hm, "X-Tenant-Id");
          if (xt && xt->len < sizeof ia.xtid) { memcpy(ia.xtid, xt->buf, xt->len); ia.xtid[xt->len] = 0; } }
        int refused = 0;
        if (!body) body = dataapi_layer_admit(g_db, did, dtc.tenant_id,
                                              data_allow_run, &ia,
                                              &refused);  /* generic layer */
        if (ia.claimed) run_end(ia.id);
        if (refused && ia.denied) { reply_json(c, ia.denied, ia.deny_body); return; }
        if (refused) { reply_json(c, 429,
          "{\"error\":\"collector_run_rate_limited\"}"); return; }
        if (body) { reply_json(c, 200, body); free(body); return; }
      }
    }

    /* /api/world/{places,sanctions,dossier} — core/worldapi.h (OSIRIS places,
     * sanctions screen and region dossier). Off-loop: each may call one
     * upstream (Wikidata, OSRM/Valhalla, OpenSanctions) or scan a radius. */
    if (starts(u, "/api/world/places/") || starts(u, "/api/world/sanctions") ||
        starts(u, "/api/world/dossier") || starts(u, "/api/world/digest")) {
      char wp[256] = {0};
      size_t pre = strlen("/api/world");
      size_t sl = u.len - pre;
      if (sl >= sizeof wp) {
        reply_json(c, 414, "{\"error\":\"uri_too_long\"}");
        return;
      }
      memcpy(wp, u.buf + pre, sl); wp[sl] = 0;
      /* dossier and digest read intel_items, which is tenant-scoped */
      if (starts(u, "/api/world/dossier") || starts(u, "/api/world/digest")) {
        tenant_ctx tc;
        if (tenant_or_reply(c, hm, &usr, &tc) != 0) return;
        sem_spawn(c, hm, worldapi_route, tc.tenant_id, wp, opgate_check(&usr) == 0);
      } else {
        sem_spawn(c, hm, worldapi_route, "", wp, opgate_check(&usr) == 0);
      }
      return;
    }

    /* /api/transit* — port of routes/transit.js (transport sweep + gtfs_*). */
    if (starts(u, "/api/transit")) {
      char tp[512] = {0}, tq[512] = {0};
      size_t pre = strlen("/api/transit");
      size_t sl = u.len - pre;            /* starts() already proved u.len>=pre */
      /* Both halves refuse rather than truncate, for the same reason.
       *
       * The QUERY is the filter set (bbox, mode, limit, cursor); a clamp that
       * drops its tail leaves transitapi() reading a mangled — or, on a
       * boundary, empty — filter and answering with its widest default. That is
       * failing open, which is exactly what qs_copy_or_414 exists to stop.
       *
       * The PATH is worse than a lost filter: a truncated path is a DIFFERENT
       * route. "/api/transit/<long id>/departures" cut at 511 bytes becomes
       * some other transit sub-route, or an unknown one, and the caller is
       * answered as though nothing was dropped. Refusing keeps routing exactly
       * as it was for every path that fits — nothing that used to reach a
       * handler stops reaching it. */
      if (sl >= sizeof tp) {
        reply_json(c, 414, "{\"error\":\"uri_too_long\",\"detail\":"
                           "\"the transit path is never silently truncated\"}");
        return;
      }
      memcpy(tp, u.buf + pre, sl); tp[sl] = 0;
      if (qs_copy_or_414(c, hm, tq, sizeof tq)) return;
      /* Off-loop (API-07): trip x stop_times x shapes interpolation is a
       * multi-second query. Unported routes still answer 501, an unknown
       * path 404 — both decided inside transit_route(). */
      sem_spawn(c, hm, transit_route, "", tp, 0);
      return;
    }


    reply_json(c, 404, "{\"error\":\"not_found\"}");
    return;
  }
  reply_json(c, 404, "{\"error\":\"not_found\"}");
}

/* Set by the signal handler, read by the poll loop. `volatile sig_atomic_t` is
 * the only object type a handler may portably write. */
static volatile sig_atomic_t g_shutdown_signal = 0;

static void on_shutdown_signal(int sig) { g_shutdown_signal = sig; }

static void httpd_install_signal_handlers(void) {
  /* sigaction, not signal(): no SA_RESTART, so a poll already in progress
   * returns EINTR promptly instead of waiting out its timeout, and the
   * disposition does not reset on some platforms. SIGPIPE is ignored because a
   * client vanishing mid-response must not kill the server — the server layer already
   * handles the short write. */
  struct sigaction sa;
  memset(&sa, 0, sizeof sa);
  sa.sa_handler = on_shutdown_signal;
  sigemptyset(&sa.sa_mask);
  sa.sa_flags = 0;
  sigaction(SIGTERM, &sa, NULL);
  sigaction(SIGINT, &sa, NULL);
  struct sigaction ign;
  memset(&ign, 0, sizeof ign);
  ign.sa_handler = SIG_IGN;
  sigaction(SIGPIPE, &ign, NULL);
}

/* ── how long one request held the event loop ──────────────────────────────
 *
 * Every handler that does not hand its work to a thread runs on the one thread
 * that also answers /api/health, pumps every SSE stream and delivers every
 * worker's reply. This measures it for every request, always: a handler that
 * holds the loop for JO_HTTP_SLOW_MS (default 100; 0 = off) or longer is named
 * in the log with how long it held it. A route that shows up here is a route
 * to move onto a worker (sem_spawn and friends). Throttled to a few lines a
 * second so a polled slow route cannot flood the log; the count of suppressed
 * lines is carried on the next one. */
static void loop_slow_note(const char *what, uint64_t dt) {
  static int lim = -1;
  if (lim < 0) lim = jo_env_int("JO_HTTP_SLOW_MS", 100, 0, INT_MAX);
  if (lim <= 0 || dt < (uint64_t) lim) return;
  static uint64_t win_start; static int win_lines; static long suppressed;
  uint64_t now = hs_millis();              /* loop thread only: no lock */
  if (now - win_start >= 1000) { win_start = now; win_lines = 0; }
  if (win_lines >= 5) { suppressed++; return; }
  win_lines++;
  if (suppressed) {
    fprintf(stderr, "[httpd] slow on the event loop: %s held it %llu ms "
                    "(%ld more not logged)\n", what, (unsigned long long)dt, suppressed);
    suppressed = 0;
  } else {
    fprintf(stderr, "[httpd] slow on the event loop: %s held it %llu ms\n",
            what, (unsigned long long)dt);
  }
}

/* The event-loop entry. A request that runs SQLite on this thread is bounded by
 * JO_LOOP_QUERY_MS (core/loopdl.c): an overrun is interrupted, whatever the
 * route made of the failed query is withdrawn from the send buffer, and the
 * client is told 503 and why, rather than every client waiting behind it. */
static void fn_deadline(hs_conn *c, int ev, void *ev_data) {
  if (ev != HS_EV_HTTP_MSG) { fn(c, ev, ev_data); return; }
  /* Copied first: the handler may consume the receive buffer these point at. */
  hs_req *hm = ev_data;
  char what[176];
  snprintf(what, sizeof what, "%.*s %.*s",
           (int)(hm->method.len > 8 ? 8 : hm->method.len), hm->method.buf,
           (int)(hm->uri.len > 160 ? 160 : hm->uri.len), hm->uri.buf);
  uint64_t t0 = hs_millis();
  size_t sent0 = c->send.len;
  loopdl_arm();
  fn(c, ev, ev_data);
  if (loopdl_disarm() && c->send.len >= sent0) {
    c->send.len = sent0;
    /* The handler may have handed the request to a worker before the overrun
     * was noticed. Its late reply would answer the NEXT request on a kept-alive
     * connection, so this connection ends with the 503. */
    c->close_after = 1;
    fprintf(stderr, "[httpd] request exceeded JO_LOOP_QUERY_MS (%ld ms): 503\n", loopdl_ms());
    char hb[CORS_HDR_MAX + 96];
    snprintf(hb, sizeof hb, "Content-Type: application/json\r\nRetry-After: 5\r\n%s", cors_h(c));
    hs_reply(c, 503, hb, "%s", loopdl_body());
    c->is_draining = 1;
  }
  loop_slow_note(what, hs_millis() - t0);
}

int httpd_serve(db_handle *db, int port) {
  g_db = db;
  loopdl_install(db->h);   /* armed per request by fn() */
  auth_init();
  hs_mgr *mgr = hs_mgr_new(fn_deadline);
  if (!mgr) { fprintf(stderr, "[httpd] cannot create the event loop\n"); return 1; }
  hs_mgr_limits(mgr, JO_MAX_BODY_BYTES,
                jo_env_int("JO_HTTP_READ_TIMEOUT_SEC", 15, 1, 3600) * 1000L,
                jo_env_int("JO_HTTP_HEADER_TIMEOUT_SEC", 30, 1, 3600) * 1000L,
                jo_env_int("JO_HTTP_IDLE_TIMEOUT_SEC", 120, 1, 86400) * 1000L,
                jo_env_int("JO_HTTP_MAX_CONNS", 1024, 1, 100000));
  /* Total body deadline (slow-body DoS: a byte per read gap kept a connection
   * and its body buffer forever). The edge in front of this server enforces
   * its own, tighter limits too: docs/deploy/reverse-proxy.md. */
  hs_mgr_body_deadline(mgr,
                jo_env_int("JO_HTTP_BODY_TIMEOUT_SEC", 120, 1, 86400) * 1000L);
  /* At most JO_HTTP_PEER_MAX open connections per non-loopback peer (0 = no
   * cap). Loopback is the reverse proxy and is exempt (httpsrv.h). */
  hs_mgr_peer_cap(mgr, jo_env_int("JO_HTTP_PEER_MAX", 64, 0, 100000), 0);
  /* Loopback by default. There is no TLS anywhere in this server — no
   * SSL_CTX, nothing to switch on — and every authenticated request carries
   * a Supabase bearer and X-Tenant-Id, while GET /api/tenant-keys/:name returns
   * a PLAINTEXT upstream API key (Shodan, Censys, HIBP) in its body. Binding
   * 0.0.0.0 unconditionally put all of that on the wire for anyone on the same
   * network, which is also what let an mDNS squatter answer for the shipping
   * iOS default host.
   *
   * Exposing the server is now a decision someone makes explicitly, and the
   * only correct way to make it is behind a TLS-terminating proxy:
   *
   *     JO_BIND=127.0.0.1   (default) loopback only
   *     JO_BIND=0.0.0.0     every interface — proxy MUST terminate TLS
   *     JO_BIND=10.0.0.5    one interface
   */
  const char *bind_addr = getenv("JO_BIND");
  if (!bind_addr || !*bind_addr) bind_addr = "127.0.0.1";
  char url[128];
  snprintf(url, sizeof url, "http://%s:%d", bind_addr, port);
  if (strcmp(bind_addr, "127.0.0.1") != 0 && strcmp(bind_addr, "localhost") != 0)
    fprintf(stderr, "[httpd] WARNING: bound %s in cleartext — bearer tokens and "
                    "plaintext upstream API keys traverse this socket. Put a "
                    "TLS-terminating proxy in front of it.\n", url);
  if (hs_listen(mgr, url) < 0) {
    fprintf(stderr, "[httpd] cannot bind %s\n", url);
    hs_mgr_free(mgr);
    return 1;
  }
  fprintf(stderr, "[httpd] listening on %s\n", url);
  { int nco = cors_init();
    if (nco) fprintf(stderr, "[httpd] CORS: %d allowed origin(s) from "
                             "JO_CORS_ORIGINS\n", nco);
    else     fprintf(stderr, "[httpd] CORS: off (JO_CORS_ORIGINS unset) — "
                             "same-origin clients only\n"); }

  /* This loop used to be `for (;;)`, i.e. httpd_serve never returned and the
   * process could only ever die by signal — SIGTERM's default action, taken
   * while ~8-16 scheduler workers were mid-fetch and possibly mid-emit(). The
   * shutdown sequence main() carefully performs after this call (drain the
   * collector pool, stop the pods, close the DB) was unreachable dead code.
   * Measured before this change: `kill -TERM` gave exit status 143, i.e.
   * death by signal, with collectors in flight.
   *
   * A flag written by a handler and read here is the whole mechanism; it must
   * be `volatile sig_atomic_t`, the only type the C standard permits a handler
   * to touch. The 100 ms poll bounds how long the flag goes unnoticed. */
  httpd_install_signal_handlers();
  while (!g_shutdown_signal) hs_mgr_poll(mgr, 100);

  fprintf(stderr, "[httpd] signal %d received; shutting down\n",
          (int)g_shutdown_signal);
  /* Tell a running pagination survey to stop first: it is a detached thread
   * that can run for the better part of an hour, and db_worker_open() falls
   * back to handing out the SHARED handle — which db_close() would close from
   * under it. Setting the flag before wake_shutdown() gives it the whole
   * drain window to notice. */
  pagination_probe_stop_all();

  /* Shut the wakeup door and let the threads already inside finish BEFORE the
   * manager (a local of this frame) is freed and this function returns. */
  wake_shutdown();
  hs_mgr_free(mgr);
  return 0;
}
