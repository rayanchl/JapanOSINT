/* tests/unit/test_gdelt_refused.c — GDELT_GEO / GDELT_DOC: a refused query is
 * not "no articles" (2026-12-11).
 *
 * Both returned 0 ("honest empty is not an error") whatever the fetch met.
 * Measured 2026-12-11: api.gdeltproject.org/api/v2/geo/geo answers 404 with an
 * empty body for every query — the endpoint is gone — and GDELT_GEO reported
 * "no points" for every entity. http_request is renamed for the collector
 * compiled into this test, so replies are scripted.
 *   1. GEO, the recorded 404                         → -1 (was 0)
 *   2. DOC, a 429                                    → -1 (was 0)
 *   3. GEO, a 200 FeatureCollection with no features → 0 (an honest empty)
 *   4. DOC, a 200 with one article                   → 0, one record */
#include "core/httpclient.h"
#include <string.h>

static long g_status;
static const char *g_body;
static int gt_http_request(http_client *c, const char *method, const char *url,
                           const char *const *headers, const char *body, size_t body_len,
                           int timeout_ms, int retries, http_response *out) {
  (void)c; (void)method; (void)url; (void)headers; (void)body; (void)body_len;
  (void)timeout_ms; (void)retries;
  memset(out, 0, sizeof *out);
  out->status = g_status;
  out->body = strdup(g_body ? g_body : "");
  out->body_len = strlen(out->body);
  return 0;
}
#define http_request gt_http_request
#include "../../collectors/sources/gdelt_world.c"
#undef http_request
#include "_port_audit_helpers.h"

static int go(const char *sid, long st, const char *body, pa_cap *c) {
  g_status = st; g_body = body;
  memset(c, 0, sizeof *c);
  intel_sink sink = { c, pa_emit };
  source_ctx ctx = {0};
  ctx.entity = "Toyota"; ctx.source_id = sid;
  return run(&ctx, &sink);
}

int main(void) {
  printf("test_gdelt_refused\n");
  pa_cap c;
  int rc = go("GDELT_GEO", 404, "", &c);
  printf("        GEO 404: rc=%d records=%d\n", rc, c.records);
  pa_ok(rc == -1 && c.records == 0, "GEO, the recorded 404: -1 (was 0)");
  rc = go("GDELT_DOC", 429, "Please limit requests to one every 5 seconds", &c);
  pa_ok(rc == -1 && c.records == 0, "DOC, 429: -1 (was 0)");
  rc = go("GDELT_GEO", 200, "{\"type\":\"FeatureCollection\",\"features\":[]}", &c);
  pa_ok(rc == 0 && c.records == 0, "GEO, an empty FeatureCollection: 0");
  rc = go("GDELT_DOC", 200, "{\"articles\":[{\"url\":\"https://example.org/a\","
          "\"title\":\"Toyota recalls\",\"seendate\":\"20261211T000000Z\","
          "\"domain\":\"example.org\",\"language\":\"English\"}]}", &c);
  pa_ok(rc == 0 && c.records == 1, "DOC, one article: 0, one record");
  printf("test_gdelt_refused: %s\n", pa_fail ? "FAILED" : "ok");
  return pa_fail ? 1 : 0;
}
