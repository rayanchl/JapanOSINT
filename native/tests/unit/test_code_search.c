/* tests/unit/test_code_search.c — GITHUB_CODE_SEARCH never calls code search
 * unauthenticated, and says when nothing answered.
 *
 * Audit 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). The port read
 * GITHUB_TOKEN and never sent it, so GitHub's code search (which requires
 * auth) refused every request and the refusal read as "no match"; GitLab's
 * /search needed a token too. Pinned, offline (every proxy at a closed port):
 *   1. no token: a needs-credential notice for the code-search legs;
 *   2. nothing reachable: -1, not an empty result. */
#include "../../collectors/sources/code_search.c"
#include "_port_audit_helpers.h"

int main(void) {
  printf("test_code_search\n");
  unsetenv("GITHUB_TOKEN"); unsetenv("GITHUB_API_TOKEN");
  pa_unreachable();
  http_client *h = http_client_new();
  pa_cap c = {0};
  intel_sink sink = { &c, pa_emit };
  source_ctx ctx = {0};
  ctx.http = h; ctx.entity = "japanosint"; ctx.source_id = "GITHUB_CODE_SEARCH";
  int rc = run(&ctx, &sink);
  pa_ok(c.cred == 1 && c.records == 0, "no token: a needs-credential notice, no record");
  pa_ok(rc == -1, "nothing reachable: -1, not an empty result");
  http_client_free(h);
  printf("test_code_search: %s\n", pa_fail ? "FAILED" : "ok");
  return pa_fail ? 1 : 0;
}
