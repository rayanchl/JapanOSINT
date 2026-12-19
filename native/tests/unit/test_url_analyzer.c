/* tests/unit/test_url_analyzer.c — no reputation source, no verdict; a scan
 * of another URL is not a finding.
 *
 * Audit 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). With URLScan
 * unreachable the port still stored is_malicious:false, is_phishing:false
 * (never computed by anything), a score and "SAFE"/"LOW_RISK" from the direct
 * fetch alone: a clean bill from no reputation source.
 * Audit 2026-12-12: urlscan's free-text search took results[0] without
 * comparing its URL to the queried one, and SAFE was a local score (+10 for a
 * 200, +15 for https). Pinned:
 *   1. without URLScan: no malicious flag, no score, no verdict, and the
 *      record says the reputation was not checked;
 *   2. with URLScan: only URLScan's own verdict, never a local score;
 *   3. the uuid is taken only from a result whose URL is the queried URL. */
#include "../../collectors/sources/url_analyzer.c"
#include <assert.h>

static int g_fail;
static void ok(int c, const char *what) {
  printf("%s %s\n", c ? "  ok   " : "FAIL   ", what);
  if (!c) g_fail++;
}

int main(void) {
  printf("test_url_analyzer\n");
  cJSON *d = cJSON_CreateObject();
  url_add_verdict(d, 0, 0, 0);
  ok(!cJSON_GetObjectItem(d, "urlscan_malicious") && !cJSON_GetObjectItem(d, "verdict") &&
     !cJSON_GetObjectItem(d, "score"), "no URLScan: no malicious flag, score or verdict");
  ok(jo_sv(d, "reputation") && strstr(jo_sv(d, "reputation"), "not checked"),
     "…and the record says the reputation was not checked");
  cJSON_Delete(d);
  d = cJSON_CreateObject();
  url_add_verdict(d, 1, 1, 1);
  ok(cJSON_IsTrue(cJSON_GetObjectItem(d, "urlscan_malicious")) && !jo_sv(d, "verdict") &&
     !cJSON_GetObjectItem(d, "score"), "URLScan answered: its own verdict only, no local score");
  cJSON_Delete(d);
  d = cJSON_CreateObject();
  url_add_verdict(d, 1, 0, 0);
  ok(!cJSON_GetObjectItem(d, "urlscan_malicious") && jo_sv(d, "reputation"),
     "URLScan stated no verdict: none invented");
  cJSON_Delete(d);

  ok(url_same("https://Example.COM/a", "https://example.com/a/"), "url_same: host case and trailing /");
  ok(!url_same("https://example.com/A", "https://example.com/a"), "url_same: path case matters");
  ok(!url_same("https://example.com/a", "https://example.com/b"), "url_same: other path");
  ok(!url_same("https://evil.example/a", "https://example.com/a"), "url_same: other host");

  cJSON *res = cJSON_Parse(
    "[{\"_id\":\"u-other\",\"task\":{\"url\":\"https://example.com/other\"},\"page\":{\"url\":\"https://example.com/other\"}},"
    " {\"_id\":\"u-hit\",\"task\":{\"url\":\"https://example.com/login\"},\"page\":{\"url\":\"https://example.com/login\"}}]");
  char uuid[64] = {0};
  ok(urlscan_pick_uuid(res, "https://example.com/login", uuid, sizeof uuid) && !strcmp(uuid, "u-hit"),
     "results[0] is another URL: the matching scan is taken, not the first");
  uuid[0] = 0;
  ok(!urlscan_pick_uuid(res, "https://example.com/nothing", uuid, sizeof uuid) && !uuid[0],
     "no scan of the queried URL: no uuid, nothing attached");
  cJSON_Delete(res);
  printf("test_url_analyzer: %s\n", g_fail ? "FAILED" : "ok");
  return g_fail ? 1 : 0;
}
