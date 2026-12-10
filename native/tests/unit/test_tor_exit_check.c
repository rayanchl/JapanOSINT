/* tests/unit/test_tor_exit_check.c — no exit list, no "not a Tor exit".
 *
 * Audit 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). OSINTsaas's
 * original answered "not a Tor exit" for every IP without a list (its
 * AUDIT.md §3.5). The port already refused to emit a verdict without the list,
 * but returned 0 — error=no_data, "checked, nothing" — for a list that never
 * downloaded. Pinned, offline: -1 and no record. */
#include "../../collectors/sources/tor_exit_check.c"
#include "_port_audit_helpers.h"

int main(void) {
  printf("test_tor_exit_check\n");
  pa_unreachable();
  http_client *h = http_client_new();
  pa_cap c = {0};
  intel_sink sink = { &c, pa_emit };
  source_ctx ctx = {0};
  ctx.http = h; ctx.entity = "8.8.8.8";
  pa_ok(run_tor(&ctx, &sink) == -1 && c.records == 0, "exit list unreachable: -1, no verdict");
  http_client_free(h);
  printf("test_tor_exit_check: %s\n", pa_fail ? "FAILED" : "ok");
  return pa_fail ? 1 : 0;
}
