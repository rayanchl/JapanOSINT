/* tests/unit/test_stopforumspam_ip.c — no "clean lookup" the upstream never
 * gave.
 *
 * Audit 2026-12-12: an answer without `appears` printed "not listed
 * (clean lookup)", and a 4xx or a missing ip object returned 0 (no data).
 * Pinned, offline:
 *   1. appears:0 is StopForumSpam's own "not listed": one record, rc 0, and
 *      the summary does not say "clean";
 *   2. appears absent, success:0, no ip object, no body, non-JSON: -1, no
 *      record;
 *   3. appears>0: one record, listed. */
#include "../../collectors/sources/cyi_stopforumspam_ip.c"
#include "_port_audit_helpers.h"

static char g_sum[512], g_props[1024];
static int cap(intel_sink *s, const intel_item *it) {
  snprintf(g_sum, sizeof g_sum, "%s", it->summary ? it->summary : "");
  snprintf(g_props, sizeof g_props, "%s", it->properties_json ? it->properties_json : "");
  return pa_emit(s, it);
}
static int answer(const char *body, pa_cap *c) {
  memset(c, 0, sizeof *c); g_sum[0] = 0; g_props[0] = 0;
  intel_sink sink = { c, cap };
  return sfs_answer(&sink, "192.0.2.1", "https://api.stopforumspam.org/api?ip=192.0.2.1&json", body);
}

int main(void) {
  printf("test_stopforumspam_ip\n");
  (void)pa_unreachable;
  pa_cap c;
  pa_ok(answer("{\"success\":1,\"ip\":{\"value\":\"192.0.2.1\",\"appears\":0,\"frequency\":0}}", &c) == 0 &&
        c.records == 1 && !strstr(g_sum, "clean") && strstr(g_props, "\"listed\":false"),
        "appears 0: the upstream's not-listed, one record, no 'clean'");
  pa_ok(answer("{\"success\":1,\"ip\":{\"value\":\"192.0.2.1\",\"frequency\":0}}", &c) == -1 && c.records == 0,
        "appears absent: not obtained (-1), no record");
  pa_ok(answer("{\"success\":0,\"error\":\"rate limit\"}", &c) == -1 && c.records == 0, "success 0: -1");
  pa_ok(answer("{\"success\":1}", &c) == -1 && c.records == 0, "no ip object: -1");
  pa_ok(answer(NULL, &c) == -1 && c.records == 0, "no body (transport or 4xx): -1");
  pa_ok(answer("<html>blocked</html>", &c) == -1, "non-JSON: -1");
  pa_ok(answer("{\"success\":1,\"ip\":{\"value\":\"192.0.2.1\",\"appears\":1,\"frequency\":12,"
               "\"confidence\":88.5,\"lastseen\":\"2026-11-01 10:00:00\",\"torexit\":1}}", &c) == 0 &&
        c.records == 1 && strstr(g_props, "\"listed\":true") && strstr(g_sum, "12 reports"),
        "appears 1: listed record");
  printf("test_stopforumspam_ip: %s\n", pa_fail ? "FAILED" : "ok");
  return pa_fail ? 1 : 0;
}
