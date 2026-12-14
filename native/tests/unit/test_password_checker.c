/* tests/unit/test_password_checker.c — PASSWORD_CHECKER reports what Pwned
 * Passwords stated and nothing else.
 *
 * Audit 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv): with the range
 * request failing, the port's verdict fell through to a local strength score
 * and could read "GOOD: Password appears secure". Owner's decision 2026-12-12:
 * no locally computed verdict and no self-declared outcome at all. Pinned,
 * offline:
 *   1. the corpus unreachable: -1 and NO record;
 *   2. a body that is not a range listing (error page): -1, no record, and no
 *      count is parsed out of it;
 *   3. a range listing without the suffix: rc 0, no record (honest empty);
 *   4. a range listing with the suffix: one record with the upstream's count,
 *      and no verdict/rating word in it. */
#include "../../collectors/sources/password_checker.c"
#include "_port_audit_helpers.h"

static char g_body[2048], g_props[1024];
static int g_rec;
static int cap(intel_sink *s, const intel_item *it) {
  (void)s;
  g_rec++;
  snprintf(g_body, sizeof g_body, "%s", it->body ? it->body : "");
  snprintf(g_props, sizeof g_props, "%s", it->properties_json ? it->properties_json : "");
  return 1;
}

/* SHA-1("password") = 5BAA61E4C9B93F3F0682250B6CF8331B7EE68FD8 */
static const char SHA[] = "5BAA61E4C9B93F3F0682250B6CF8331B7EE68FD8";

static int answer(const char *text) {
  char buf[512];
  g_rec = 0; g_body[0] = g_props[0] = 0;
  intel_sink sink = { NULL, cap };
  if (!text) return password_answer(&sink, SHA, NULL);
  snprintf(buf, sizeof buf, "%s", text);
  return password_answer(&sink, SHA, buf);
}

int main(void) {
  printf("test_password_checker\n");
  pa_unreachable();
  http_client *h = http_client_new();
  intel_sink sink = { NULL, cap };
  source_ctx ctx = {0};
  ctx.http = h; ctx.entity = "Tr0ub4dor&3-correct-horse-battery";
  g_rec = 0;
  int rc = run(&ctx, &sink);
  pa_ok(rc == -1 && g_rec == 0, "breach corpus unreachable: -1 and no record");
  http_client_free(h);

  pa_ok(answer(NULL) == -1 && g_rec == 0, "no body: -1, no record");
  pa_ok(answer("<html><body>429 Too Many Requests 12345</body></html>") == -1 && g_rec == 0,
        "an error page is not a range listing: -1, no record");
  pa_ok(answer("Rate limit is exceeded. Try again in 3 seconds.") == -1 && g_rec == 0,
        "a rate-limit sentence is not a range listing");
  pa_ok(answer("0018A45C4D1DEF81644B54AB7F969B88D65:1\r\n"
               "00D4F6E8FA6EECAD2A3AA415EEC418D38EC:2\r\n") == 0 && g_rec == 0,
        "a listing without the suffix: rc 0 and no record");
  pa_ok(answer("0018A45C4D1DEF81644B54AB7F969B88D65:1\r\n"
               "1E4C9B93F3F0682250B6CF8331B7EE68FD8:10434004\r\n") == 0 && g_rec == 1 &&
        strstr(g_body, "\"breach_count\":10434004") != NULL,
        "a listing with the suffix: one record with the upstream's count");
  pa_ok(!strstr(g_body, "GOOD") && !strstr(g_body, "verdict") && !strstr(g_body, "rating") &&
        !strstr(g_body, "jo_outcome") && !strstr(g_props, "jo_outcome") &&
        !strstr(g_props, "rating"),
        "...and no local verdict, rating or self-declared outcome");
  pa_ok(strstr(g_body, SHA + 5) == NULL, "...and the full digest is not stored");
  printf("test_password_checker: %s\n", pa_fail ? "FAILED" : "ok");
  return pa_fail ? 1 : 0;
}
