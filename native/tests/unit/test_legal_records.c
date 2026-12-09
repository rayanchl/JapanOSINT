/* tests/unit/test_legal_records.c — a court search that reached no court is
 * not "no court records".
 *
 * Audit 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). LEGAL_SEARCH,
 * BANKRUPTCY_SEARCH and CRIMINAL_RECORDS (ports of OSINTsaas court_records.c)
 * returned 0 on any failure; CourtListener answers this container with a 405
 * verification page, so all three said "nothing" for every name. They now run
 * COURTLISTENER_OPINIONS' implementation. Pinned: with CourtListener
 * unreachable, each of the three returns -1 and emits nothing. */
#include "../../collectors/sources/legal_records.c"
#include "_port_audit_helpers.h"
#include <assert.h>

int main(void) {
  printf("test_legal_records\n");
  pa_unreachable();
  http_client *h = http_client_new();
  int (*fn[3])(const source_ctx *, intel_sink *) = { run_legal, run_bankruptcy, run_criminal };
  static const char *const nm[3] = { "LEGAL_SEARCH", "BANKRUPTCY_SEARCH", "CRIMINAL_RECORDS" };
  for (int i = 0; i < 3; i++) {
    pa_cap c = {0};
    intel_sink sink = { &c, pa_emit };
    source_ctx ctx = {0};
    ctx.http = h; ctx.entity = "Apple"; ctx.source_id = nm[i];
    char what[96]; snprintf(what, sizeof what, "%s, CourtListener unreachable: -1, no record", nm[i]);
    pa_ok(fn[i](&ctx, &sink) == -1 && c.records == 0, what);
  }
  http_client_free(h);
  printf("test_legal_records: %s\n", pa_fail ? "FAILED" : "ok");
  return pa_fail ? 1 : 0;
}
