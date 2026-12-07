/* tests/unit/test_overpass_remark.c — an Overpass mirror that FAILED a query
 * must not read as a mirror that found nothing.
 *
 * Overpass answers a timed-out or out-of-memory query with HTTP 200, an empty
 * `elements` and the cause in a root `remark` (measured 2026-11-29 on
 * maps.mail.ru's mirror; the bytes below are that reply). lib/overpass.c read
 * `elements` alone, so such a reply set fetched_ok and the run returned 0 —
 * "0 elements (honest empty)" for a query no mirror had finished.
 *
 * lib/overpass.c is compiled INTO this test with http_request renamed, so the
 * mirrors' replies are scripted and no socket is opened. Checked against
 * the pre-change overpass_post(): assertion 1 fails there (it is the fix); 2
 * pins the shared helper on the measured bytes; 3, 4 and 5 pass both ways
 * (they are the controls).
 */
#include "source.h"
#include "third_party/cJSON.h"
#include "core/httpclient.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ── scripted replies, one per call ─────────────────────────────────────── */
static const char *g_reply[8];
static long        g_status[8];
static int         g_nreply, g_calls;

static int ovt_http_request(http_client *c, const char *method, const char *url,
                            const char *const *headers, const char *body, size_t body_len,
                            int timeout_ms, int retries, http_response *out) {
  (void)c; (void)method; (void)url; (void)headers; (void)body; (void)body_len;
  (void)timeout_ms; (void)retries;
  int i = g_calls++;
  if (i >= g_nreply || !g_reply[i]) { out->status = 0; out->body = NULL; return 1; }
  out->status = g_status[i];
  out->body = strdup(g_reply[i]);
  out->body_len = strlen(g_reply[i]);
  return 0;
}
#define http_request ovt_http_request
#include "../../lib/overpass.c"
#undef http_request

#define TIMEOUT_BODY \
  "{\"version\":0.6,\"generator\":\"Overpass API 0.7.62.4 2390de5a\"," \
  "\"osm3s\":{\"timestamp_osm_base\":\"2026-11-29T21:34:43Z\"},\"elements\":[]," \
  "\"remark\":\"runtime error: Query timed out in \\\"query\\\" at line 1 after 2 seconds.\"}"
#define OOM_BODY \
  "{\"version\":0.6,\"elements\":[],\"remark\":\"runtime error: Query ran out of memory in " \
  "\\\"query\\\" at line 1. It would need at least 32 MB of RAM to continue.\"}"
#define EMPTY_BODY \
  "{\"version\":0.6,\"generator\":\"Overpass API 0.7.62.4 2390de5a\",\"elements\":[]}"
#define ONE_BODY \
  "{\"version\":0.6,\"elements\":[{\"type\":\"node\",\"id\":42,\"lat\":35.68,\"lon\":139.76," \
  "\"tags\":{\"name\":\"Unit Cafe\"}}]}"

typedef struct { int n; } count_ctx;
static int count_emit(intel_sink *s, const intel_item *it) {
  (void)it; ((count_ctx *)s->ctx)->n++; return 1;
}

static cJSON *map_one(cJSON *el, int idx, double lon, double lat, void *ud) {
  (void)idx; (void)ud;
  cJSON *f = cJSON_CreateObject();
  cJSON_AddStringToObject(f, "type", "Feature");
  cJSON *g = cJSON_CreateObject();
  cJSON_AddStringToObject(g, "type", "Point");
  cJSON *c = cJSON_CreateArray();
  cJSON_AddItemToArray(c, cJSON_CreateNumber(lon));
  cJSON_AddItemToArray(c, cJSON_CreateNumber(lat));
  cJSON_AddItemToObject(g, "coordinates", c);
  cJSON_AddItemToObject(f, "geometry", g);
  cJSON *p = cJSON_CreateObject();
  const char *nm = ov_tag(el, "name");
  cJSON_AddStringToObject(p, "title", nm ? nm : "unit");
  cJSON_AddItemToObject(f, "properties", p);
  return f;
}

static int run(int *emitted, int n, const char *const *bodies) {
  g_calls = 0; g_nreply = n;
  for (int i = 0; i < n; i++) { g_reply[i] = bodies[i]; g_status[i] = 200; }
  count_ctx cc = { 0 };
  intel_sink sink = { &cc, count_emit };
  source_ctx ctx;
  memset(&ctx, 0, sizeof ctx);
  ctx.source_id = "unit-overpass";
  int rc = overpass_collect(&ctx, &sink, "node[amenity=cafe](area.jp);", 25, 1000, map_one, NULL);
  *emitted = cc.n;
  return rc;
}

static int g_fail;
static void ok(int cond, const char *what) {
  printf("  %s  %s\n", cond ? "ok  " : "FAIL", what);
  if (!cond) g_fail++;
}

int main(void) {
  int em = 0, rc;

  /* 1. Every mirror times the query out. Was rc=0 "honest empty". */
  { const char *b[] = { TIMEOUT_BODY, TIMEOUT_BODY, OOM_BODY, TIMEOUT_BODY, TIMEOUT_BODY };
    rc = run(&em, 5, b);
    ok(rc == -1 && em == 0 && g_calls == 5,
       "1: every mirror answering a runtime-error remark is a failed fetch (-1), not an honest empty"); }

  /* 2. The helper itself, on the measured bytes. */
  { cJSON *d = cJSON_Parse(TIMEOUT_BODY);
    const char *rm = jo_overpass_runtime_error(d);
    ok(rm && !strncmp(rm, "runtime error: Query timed out", 30),
       "2: the remark is read off the measured reply");
    cJSON_Delete(d); }

  /* 3. CONTROL: a mirror that fails is skipped and the next one's data is used. */
  { const char *b[] = { TIMEOUT_BODY, ONE_BODY };
    rc = run(&em, 2, b);
    ok(rc == 1 && em == 1 && g_calls == 2,
       "3 control: the next mirror's elements are emitted after one mirror's runtime error"); }

  /* 4. CONTROL: the same envelope with no remark is still an honest empty. */
  { const char *b[] = { EMPTY_BODY, EMPTY_BODY, EMPTY_BODY, EMPTY_BODY };
    rc = run(&em, 4, b);
    ok(rc == 0 && em == 0, "4 control: empty elements with no remark stays rc=0"); }

  /* 5. CONTROL: one mirror really answered empty, the others failed the query
   *    — a mirror DID answer, so the run is an honest empty, as before. */
  { const char *b[] = { TIMEOUT_BODY, EMPTY_BODY, TIMEOUT_BODY, TIMEOUT_BODY };
    rc = run(&em, 4, b);
    ok(rc == 0 && em == 0, "5 control: one clean empty answer among failures is an honest empty"); }

  /* 6-8. The exported spelling (lib/overpass.h) is the same rule. A partial
   *      element list beside the remark is still a failed query for a walk
   *      that has another mirror to ask; a remark of another kind, a
   *      non-string remark and a NULL document are not failures. */
  { cJSON *d = cJSON_Parse("{\"elements\":[{\"type\":\"node\",\"id\":1,\"lat\":1,\"lon\":2}],"
                           "\"remark\":\"runtime error: Query timed out\"}");
    ok(overpass_doc_runtime_error(d) != NULL,
       "6: a partial element list beside a runtime-error remark is a failed query");
    cJSON_Delete(d);
    d = cJSON_Parse("{\"elements\":[],\"remark\":\"served from a replica\"}");
    cJSON *e = cJSON_Parse("{\"elements\":[],\"remark\":42}");
    ok(!overpass_doc_runtime_error(d) && !overpass_doc_runtime_error(e) && !overpass_doc_runtime_error(NULL),
       "7 control: another remark, a non-string remark and a NULL document are fine");
    cJSON_Delete(d); cJSON_Delete(e);
    const char *b[] = { "{\"elements\":[{\"type\":\"node\",\"id\":1,\"lat\":1,\"lon\":2}],"
                        "\"remark\":\"runtime error: Query timed out\"}", ONE_BODY };
    rc = run(&em, 2, b);
    ok(rc == 1 && em == 1 && g_calls == 2,
       "8: a mirror's partial answer is dropped for the next mirror's whole one"); }

  /* 9. The budget split (main #104): a later mirror always keeps its share. */
  ok(overpass_attempt_budget(180000, 300000, 4) == 180000 &&  /* first mirror: its full attempt */
     overpass_attempt_budget(180000, 120000, 3) == 30000 &&   /* 120 s left, three behind */
     overpass_attempt_budget(180000, 225000, 3) == 135000 &&  /* a quick failure leaves more */
     overpass_attempt_budget(180000, 30000, 0) == 30000 &&    /* the last one takes what is left */
     overpass_attempt_budget(180000, 12000, 2) == 12000 &&    /* never more than is left */
     overpass_attempt_budget(60000, 300000, 0) == 60000,      /* never more than the attempt cap */
     "9: every later mirror keeps a share of the budget");

  printf(g_fail ? "\n%d FAILURES\n" : "\ntest_overpass_remark: all passed\n", g_fail);
  return g_fail ? 1 : 0;
}
