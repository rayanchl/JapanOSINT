/* tests/unit/test_url_analyzer.c — no reputation source, no verdict.
 *
 * Audit 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). With URLScan
 * unreachable the port still stored is_malicious:false, is_phishing:false
 * (never computed by anything), a score and "SAFE"/"LOW_RISK" from the direct
 * fetch alone: a clean bill from no reputation source. Pinned:
 *   1. without URLScan: no is_malicious, no score, no verdict, and the record
 *      says the reputation was not checked;
 *   2. with URLScan: the verdict and the basis of its score. */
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
  url_add_verdict(d, 0, 0, 75, "LOW_RISK");
  ok(!cJSON_GetObjectItem(d, "is_malicious") && !cJSON_GetObjectItem(d, "verdict") &&
     !cJSON_GetObjectItem(d, "score"), "no URLScan: no is_malicious, score or verdict");
  ok(jo_sv(d, "reputation") && strstr(jo_sv(d, "reputation"), "not checked"),
     "…and the record says the reputation was not checked");
  cJSON_Delete(d);
  d = cJSON_CreateObject();
  url_add_verdict(d, 1, 1, 10, "HIGH_RISK");
  ok(cJSON_IsTrue(cJSON_GetObjectItem(d, "is_malicious")) && jo_sv(d, "verdict") &&
     jo_sv(d, "score_basis"), "URLScan answered: its verdict, and the score's basis");
  cJSON_Delete(d);
  printf("test_url_analyzer: %s\n", g_fail ? "FAILED" : "ok");
  return g_fail ? 1 : 0;
}
