/* tests/unit/test_company_search_refused.c — COMPANY_SEARCH: registers that
 * refused, or were never asked, are not "no such company" (2026-12-11).
 *
 * COMPANY_SEARCH asks two registers, UK Companies House and OpenCorporates,
 * and returned 0 with no record in every case below — the dispatcher's
 * "looked, found nothing" for a search that reached nothing. Measured
 * 2026-12-11 from this container (the replies scripted here):
 *   - api.company-information.service.gov.uk without a key: 401
 *     {"error":"Empty Authorization header","type":"ch:service"};
 *   - api.opencorporates.com/v0.4/officers/search without a token: 401
 *     {"error":{"message":"Invalid Api Token. Please check your OpenCorporates
 *     account"}} — the collector's "keyless public tier" no longer exists.
 *
 * http_request is renamed for the collector compiled into this test, so the
 * replies are scripted per host and no socket is opened.
 *   1. no keys: two needs-credential notices, NO request, no record, rc 0
 *      (judged not_obtained / not_configured);
 *   2. keys, both registers refuse (401 / 429)           → -1, no record;
 *   3. keys, no response at all                          → -1;
 *   4. keys, both answer with nothing                    → 0, no record (empty);
 *   5. keys, one refuses and one answers an officer      → 0, one record;
 *   6. PERSON_SEARCH's Wikipedia leg: a 404 on the article PATH is "no such
 *      article" (0), a 503 is a failed leg (-1).
 * 1-3 fail on the old code (it returned 0 and called OpenCorporates keyless);
 * 4-6 are the controls that keep a real empty empty. */
#include "core/httpclient.h"
#include <string.h>

typedef struct { const char *host; long status; const char *body; } cs_reply;
static const cs_reply *g_script;
static int g_calls;

static int cst_http_request(http_client *c, const char *method, const char *url,
                            const char *const *headers, const char *body, size_t body_len,
                            int timeout_ms, int retries, http_response *out) {
  (void)c; (void)method; (void)headers; (void)body; (void)body_len;
  (void)timeout_ms; (void)retries;
  g_calls++;
  memset(out, 0, sizeof *out);
  for (const cs_reply *r = g_script; r && r->host; r++) {
    if (!strstr(url, r->host)) continue;
    if (r->status == 0) return 1;                     /* no response */
    out->status = r->status;
    out->body = strdup(r->body ? r->body : "");
    out->body_len = strlen(out->body);
    return 0;
  }
  return 1;
}
#define http_request cst_http_request
#include "../../collectors/sources/people_finder.c"
#undef http_request
#include "_port_audit_helpers.h"

#define CH_401 "{\"error\":\"Empty Authorization header\",\"type\":\"ch:service\"}"
#define OC_401 "{\"error\":{\"message\":\"Invalid Api Token. Please check your OpenCorporates account\"}}"

static int run_with(const cs_reply *script, pa_cap *c) {
  g_script = script; g_calls = 0;
  memset(c, 0, sizeof *c);
  intel_sink sink = { c, pa_emit };
  source_ctx ctx = {0};
  ctx.entity = "Example Holdings";
  return company_run(&ctx, &sink);
}

int main(void) {
  printf("test_company_search_refused\n");
  pa_cap c;

  unsetenv("COMPANIES_HOUSE_API_KEY");
  unsetenv("OPENCORPORATES_API_KEY");
  static const cs_reply keyless[] = {
    { "company-information.service.gov.uk", 401, CH_401 },
    { "opencorporates.com", 401, OC_401 },
    { NULL, 0, NULL } };
  int rc = run_with(keyless, &c);
  printf("        no keys: rc=%d records=%d notices=%d cred=%d calls=%d\n",
         rc, c.records, c.notices, c.cred, g_calls);
  pa_ok(rc == 0 && c.records == 0 && c.cred == 2,
        "no keys: two needs-credential notices, no record");
  pa_ok(g_calls == 0, "no keys: no request (OpenCorporates was called keyless)");

  setenv("COMPANIES_HOUSE_API_KEY", "unit-test-not-a-key", 1);
  setenv("OPENCORPORATES_API_KEY", "unit-test-not-a-key", 1);
  static const cs_reply refused[] = {
    { "company-information.service.gov.uk", 401, CH_401 },
    { "opencorporates.com", 429, "{\"error\":{\"message\":\"rate limit\"}}" },
    { NULL, 0, NULL } };
  rc = run_with(refused, &c);
  pa_ok(rc == -1 && c.records == 0, "keys, both registers refused: -1 (was 0)");

  static const cs_reply silent[] = { { NULL, 0, NULL } };
  rc = run_with(silent, &c);
  pa_ok(rc == -1 && c.records == 0, "keys, no response at all: -1 (was 0)");

  static const cs_reply empty[] = {
    { "company-information.service.gov.uk", 200, "{\"items\":[],\"total_results\":0}" },
    { "opencorporates.com", 200, "{\"results\":{\"officers\":[],\"total_count\":0}}" },
    { NULL, 0, NULL } };
  rc = run_with(empty, &c);
  pa_ok(rc == 0 && c.records == 0 && c.notices == 0,
        "keys, both answered nothing: 0, an honest empty");

  static const cs_reply one[] = {
    { "company-information.service.gov.uk", 503, "" },
    { "opencorporates.com", 200,
      "{\"results\":{\"officers\":[{\"officer\":{\"name\":\"JANE EXAMPLE\","
      "\"position\":\"director\",\"company\":{\"name\":\"EXAMPLE HOLDINGS LTD\"}}}]}}" },
    { NULL, 0, NULL } };
  rc = run_with(one, &c);
  pa_ok(rc == 0 && c.records == 1, "one register refused, one answered: 0, the record kept");

  /* the Wikipedia leg PERSON_SEARCH shares the status rule with */
  intel_sink sink = { &c, pa_emit };
  source_ctx ctx = {0};
  static const cs_reply wiki404[] = {
    { "wikipedia.org", 404, "{\"type\":\"https://mediawiki.org/wiki/HyperSwitch/errors/not_found\"}" },
    { NULL, 0, NULL } };
  g_script = wiki404; memset(&c, 0, sizeof c);
  pa_ok(ps_wikipedia(&ctx, &sink, "Nobody Example", "PERSON_SEARCH") == 0,
        "Wikipedia 404 on the article path: no such article, 0");
  static const cs_reply wiki503[] = { { "wikipedia.org", 503, "" }, { NULL, 0, NULL } };
  g_script = wiki503;
  pa_ok(ps_wikipedia(&ctx, &sink, "Nobody Example", "PERSON_SEARCH") == -1,
        "Wikipedia 503: a failed leg, -1");

  printf("test_company_search_refused: %s\n", pa_fail ? "FAILED" : "ok");
  return pa_fail ? 1 : 0;
}
