/* tests/unit/test_breach_checker.c — a refused HIBP lookup is not "no
 * breaches".
 *
 * Audit 2026-12-12: a 401, 429, 5xx or timeout returned rc 0 with nothing
 * emitted, byte-identical to HIBP's 404 "account not in any breach". Pinned,
 * offline:
 *   1. 404 is the honest empty: rc 0, no record;
 *   2. transport failure, 401, 403, 429, 503, and a 200 that is not a JSON
 *      array are -1 with no record;
 *   3. a 200 array is one record per breach;
 *   4. no HIBP_API_KEY: needs-credential notice, no request;
 *   5. with a key and no reachable upstream the run is -1 AND files a
 *      fetch-failure notice (it is a leg of the SOCIAL_EMAIL fusion, whose
 *      other legs would otherwise hide the refusal). */
#include "../../collectors/sources/breach_checker.c"
#include "_port_audit_helpers.h"

static int g_failnote;
static int cap(intel_sink *s, const intel_item *it) {
  if (it->record_type && !strcmp(it->record_type, "collector-fetch-failure")) {
    g_failnote++;
    return 1;
  }
  return pa_emit(s, it);
}

static int answer(int hc, long status, const char *body, pa_cap *c) {
  memset(c, 0, sizeof *c);
  intel_sink sink = { c, cap };
  return breach_answer(&sink, "someone@example.com", hc, status, body);
}

int main(void) {
  printf("test_breach_checker\n");
  pa_cap c;
  pa_ok(answer(0, 404, "", &c) == 0 && c.records == 0, "404: honest empty, rc 0");
  pa_ok(answer(-1, 0, NULL, &c) == -1 && c.records == 0, "transport failure: -1");
  pa_ok(answer(0, 401, "{\"statusCode\":401,\"message\":\"Access denied due to invalid hibp-api-key.\"}", &c) == -1 &&
        c.records == 0, "401 invalid key: -1, not a clean answer");
  pa_ok(answer(0, 403, "<html>Just a moment...</html>", &c) == -1, "403 wall: -1");
  pa_ok(answer(0, 429, "{\"statusCode\":429,\"message\":\"Rate limit is exceeded. Try again in 6 seconds.\"}", &c) == -1,
        "429 rate limit: -1");
  pa_ok(answer(0, 503, "", &c) == -1, "503: -1");
  pa_ok(answer(0, 200, "<html>maintenance</html>", &c) == -1 && c.records == 0,
        "a 200 that is not a JSON array: -1");
  pa_ok(answer(0, 200, "{\"statusCode\":429}", &c) == -1, "a 200 JSON object is not the breach list");
  pa_ok(answer(0, 200,
               "[{\"Name\":\"Adobe\",\"Title\":\"Adobe\",\"Domain\":\"adobe.com\","
               "\"BreachDate\":\"2013-10-04\",\"PwnCount\":152445165},"
               "{\"Name\":\"LinkedIn\",\"Title\":\"LinkedIn\",\"Domain\":\"linkedin.com\","
               "\"BreachDate\":\"2012-05-05\",\"PwnCount\":164611595}]", &c) == 2 && c.records == 2,
        "a 200 array: one record per breach");

  pa_unreachable();
  unsetenv("HIBP_API_KEY");
  http_client *h = http_client_new();
  pa_cap cap1 = {0};
  intel_sink sink = { &cap1, cap };
  source_ctx ctx = {0};
  ctx.http = h; ctx.entity = "someone@example.com";
  g_failnote = 0;
  pa_ok(jo_breach_checker_run(&ctx, &sink) == 0 && cap1.records == 0 && cap1.cred == 1 &&
        http_client_host_count(h) == 0 && g_failnote == 0,
        "no key: needs-credential, no record, no request");
  setenv("HIBP_API_KEY", "unit-test-key", 1);
  memset(&cap1, 0, sizeof cap1);
  pa_ok(jo_breach_checker_run(&ctx, &sink) == -1 && cap1.records == 0 && g_failnote == 1,
        "a key and an unreachable upstream: -1 and one fetch-failure notice");
  unsetenv("HIBP_API_KEY");
  http_client_free(h);
  printf("test_breach_checker: %s\n", pa_fail ? "FAILED" : "ok");
  return pa_fail ? 1 : 0;
}
