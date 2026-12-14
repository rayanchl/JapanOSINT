/* tests/unit/test_ioc_lookup.c — a refused IOC lookup is not "clean".
 *
 * Audit 2026-12-12: the CIRCL hash branch returned 0 (the "unknown hash"
 * answer) on a transport failure, a 429 or a 5xx, and the ThreatFox branch
 * kept 7 fields of each hit and dropped the rest. Pinned, offline:
 *   1. CIRCL: 404 is the honest empty; transport/non-200/non-object is -1;
 *      a 200 object is one record;
 *   2. ThreatFox: no_result is the honest empty; ok + array is one record per
 *      hit with EVERY field kept, each keyed on the hit's own id; any other
 *      query_status, a non-200 or a non-JSON body is -1. */
#include "../../collectors/sources/ioc_lookup.c"
#include "_port_audit_helpers.h"

static char g_last_body[4096];
static char g_keys[8][256];
static int g_nkeys;
static int cap(intel_sink *s, const intel_item *it) {
  if (it->body) snprintf(g_last_body, sizeof g_last_body, "%s", it->body);
  if (it->remote_key && g_nkeys < 8) snprintf(g_keys[g_nkeys++], 256, "%s", it->remote_key);
  return pa_emit(s, it);
}

static int circl(int hc, long status, const char *body, pa_cap *c) {
  memset(c, 0, sizeof *c); g_last_body[0] = 0; g_nkeys = 0;
  intel_sink sink = { c, cap };
  return circl_answer(&sink, "d41d8cd98f00b204e9800998ecf8427e", hc, status, body);
}
static int tfox(int hc, long status, const char *body, pa_cap *c) {
  memset(c, 0, sizeof *c); g_last_body[0] = 0; g_nkeys = 0;
  intel_sink sink = { c, cap };
  return threatfox_answer(&sink, "1.2.3.4", hc, status, body);
}

int main(void) {
  printf("test_ioc_lookup\n");
  (void)pa_unreachable;
  pa_cap c;
  pa_ok(circl(0, 404, "{\"message\":\"Non existing MD5\"}", &c) == 0 && c.records == 0,
        "CIRCL 404: honest empty");
  pa_ok(circl(-1, 0, NULL, &c) == -1 && c.records == 0, "CIRCL transport failure: -1");
  pa_ok(circl(0, 429, "", &c) == -1 && c.records == 0, "CIRCL 429: -1, not unknown");
  pa_ok(circl(0, 503, "<html>down</html>", &c) == -1, "CIRCL 503: -1");
  pa_ok(circl(0, 200, "<html>maintenance</html>", &c) == -1, "CIRCL 200 non-JSON: -1");
  pa_ok(circl(0, 200, "[1,2]", &c) == -1, "CIRCL 200 non-object: -1");
  pa_ok(circl(0, 200, "{\"MD5\":\"D41D8CD98F00B204E9800998ECF8427E\",\"FileName\":\"empty\"}", &c) == 1 &&
        c.records == 1 && strstr(g_last_body, "\"FileName\":\"empty\""), "CIRCL 200 object: one record");

  pa_ok(tfox(0, 200, "{\"query_status\":\"no_result\",\"data\":\"Your search did not yield any results\"}", &c) == 0 &&
        c.records == 0, "ThreatFox no_result: honest empty");
  pa_ok(tfox(-1, 0, NULL, &c) == -1, "ThreatFox transport failure: -1");
  pa_ok(tfox(0, 401, "{\"query_status\":\"unknown_auth_key\"}", &c) == -1, "ThreatFox 401: -1");
  pa_ok(tfox(0, 200, "{\"query_status\":\"illegal_search_term\"}", &c) == -1 && c.records == 0,
        "ThreatFox illegal_search_term: -1, not clean");
  pa_ok(tfox(0, 200, "{\"query_status\":\"ok\",\"data\":\"x\"}", &c) == -1, "ThreatFox ok without array: -1");
  pa_ok(tfox(0, 200, "not json", &c) == -1, "ThreatFox 200 non-JSON: -1");
  pa_ok(tfox(0, 200,
             "{\"query_status\":\"ok\",\"data\":[{\"id\":\"41\",\"ioc\":\"1.2.3.4:80\",\"threat_type\":\"botnet_cc\","
             "\"malware\":\"win.x\",\"reporter\":\"someone\",\"reference\":\"https://example.org/r\","
             "\"last_seen\":\"2026-01-02\"},{\"id\":\"42\",\"ioc\":\"1.2.3.4:443\"}]}", &c) == 2 &&
        c.records == 2, "ThreatFox ok + 2 hits: two records");
  pa_ok(strstr(g_last_body, "\"ioc\":\"1.2.3.4:443\"") != NULL, "…the last hit's body is that hit");
  pa_ok(g_nkeys == 2 && strcmp(g_keys[0], g_keys[1]) != 0 && strstr(g_keys[0], "41"),
        "…each hit keyed on its own id (no collapse)");
  tfox(0, 200, "{\"query_status\":\"ok\",\"data\":[{\"id\":\"41\",\"reporter\":\"someone\","
               "\"reference\":\"https://example.org/r\",\"last_seen\":\"2026-01-02\"}]}", &c);
  pa_ok(strstr(g_last_body, "\"reporter\"") && strstr(g_last_body, "\"reference\"") &&
        strstr(g_last_body, "\"last_seen\""), "…every field of a hit is kept (no keep-list)");

  printf("test_ioc_lookup: %s\n", pa_fail ? "FAILED" : "ok");
  return pa_fail ? 1 : 0;
}
