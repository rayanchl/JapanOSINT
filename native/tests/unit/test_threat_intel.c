/* tests/unit/test_threat_intel.c — THREAT_INTEL stores every OTX pulse and
 * invents no verdict.
 *
 * Audit 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). The port kept
 * the first 10 pulses and stamped `is_malicious: true` on each; OTX lists
 * benign infrastructure in pulses too, so membership is not a verdict. Its
 * AbuseIPDB leg sent the key as a bare header line; it is ABUSEIPDB_CHECK's
 * implementation now. Pinned:
 *   1. 15 pulses → 15 records, none asserting is_malicious;
 *   2. a pulse count larger than the list is disclosed;
 *   3. no AbuseIPDB key: a needs-credential notice (it used to be silence). */
#include "../../collectors/sources/threat_intel.c"
#include "core/intel.h"
#include <assert.h>

static int g_fail;
static void ok(int c, const char *what) {
  printf("%s %s\n", c ? "  ok   " : "FAIL   ", what);
  if (!c) g_fail++;
}
static int g_rec, g_trunc, g_cred, g_malicious;
static int cap_emit(intel_sink *s, const intel_item *it) {
  (void)s;
  if (!intel_item_is_notice(it)) {
    g_rec++;
    if (it->body && strstr(it->body, "is_malicious")) g_malicious++;
  } else if (it->record_type && strstr(it->record_type, "truncation")) g_trunc++;
  else g_cred++;
  return 1;
}

int main(void) {
  printf("test_threat_intel\n");
  cJSON *j = cJSON_CreateObject();
  cJSON *pi = cJSON_AddObjectToObject(j, "pulse_info");
  cJSON_AddNumberToObject(pi, "count", 40);
  cJSON *arr = cJSON_AddArrayToObject(pi, "pulses");
  for (int i = 0; i < 15; i++) {
    cJSON *p = cJSON_CreateObject();
    char id[16]; snprintf(id, sizeof id, "p%02d", i);
    cJSON_AddStringToObject(p, "id", id);
    cJSON_AddStringToObject(p, "name", "Campaign write-up");
    cJSON_AddItemToArray(arr, p);
  }
  intel_sink sink = { NULL, cap_emit };
  g_rec = g_trunc = g_malicious = 0;
  int e = otx_emit_pulses(&sink, "8.8.8.8", "IPv4", j);
  ok(e == 15 && g_rec == 15, "every pulse is a record (the port kept 10)");
  ok(g_malicious == 0, "no pulse is stamped is_malicious");
  ok(g_trunc == 1, "40 counted, 15 listed: disclosed");
  cJSON_Delete(j);

  unsetenv("ABUSEIPDB_API_KEY");
  g_rec = g_cred = 0;
  source_ctx ctx = {0};
  ctx.entity = "8.8.8.8"; ctx.source_id = "THREAT_INTEL";
  jo_abuseipdb_check_run(&ctx, &sink);
  ok(g_rec == 0 && g_cred == 1, "no AbuseIPDB key: a needs-credential notice");
  printf("test_threat_intel: %s\n", g_fail ? "FAILED" : "ok");
  return g_fail ? 1 : 0;
}
