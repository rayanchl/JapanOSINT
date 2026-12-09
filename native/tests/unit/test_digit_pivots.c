/* tests/unit/test_digit_pivots.c — pivots that read the DIGITS of whatever
 * they are handed must not answer for a value of another type.
 *
 * Found by the first pivot sweep's shape probes (2026-12-04, finding D),
 * each a confident wrong attribution (rule 1 / 4d):
 *   8.8.8.8          -> RO_ANAF_VAT  the Romanian company with CUI 8888
 *   8.8.8.8          -> CH_POSTAL    Swiss postcode 8888
 *   8.8.8.8          -> mitre-cwe-weakness-api  CWE-8
 *   35.6812,139.7671 -> VN_TAXCODE_LOOKUP  tax code 3568121397671
 *   CVE-2021-44228   -> CARRIER_LOOKUP  phone +202144228 (Egypt), success=1
 *   +14155550132     -> DATA_EXTRACTOR  an "SSN" 141555501
 *   AT_POSTAL, DE_POSTAL asked about six of eight shapes the same way.
 *
 * Each wrong value must cost NO request and emit NO record. The requests are
 * counted on the run's own http_client, and every proxy points at a closed
 * local port, so a collector that does ask fails fast and offline — and the
 * test fails on the count, not on the network. */
#include "source.h"
#include "core/httpclient.h"
#include "core/intel.h"   /* intel_item_is_notice: an implicit declaration is an error under CI's gcc */
#include "core/route_types.h"
#include "third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail;
static void ok(int cond, const char *what) {
  printf("%s %s\n", cond ? "  ok   " : "FAIL   ", what);
  if (!cond) g_fail++;
}

typedef struct { int records, ssn, phone; } cap;
static int cap_emit(intel_sink *s, const intel_item *it) {
  cap *c = (cap *)s->ctx;
  if (!intel_item_is_notice(it)) {
    c->records++;
    if (it->title && !strncmp(it->title, "ssn:", 4)) c->ssn++;
    if (it->title && !strncmp(it->title, "phone_us:", 9)) c->phone++;
  }
  return 1;
}

/* records emitted; *requests gets the request count */
static int run_pivot(const char *id, const char *entity, int *requests, cap *out) {
  const source_def *d = registry_get(id);
  if (!d || !d->run) { printf("FAIL    %s is not registered\n", id); g_fail++; return -1; }
  cap c = {0};
  intel_sink sink = { &c, cap_emit };
  http_client *h = http_client_new();
  source_ctx ctx = {0};
  ctx.source_id = id;
  ctx.entity = entity;
  ctx.http = h;
  d->run(&ctx, &sink);
  *requests = http_client_request_count(h);
  http_client_free(h);
  if (out) *out = c;
  return c.records;
}

int main(void) {
  printf("test_digit_pivots\n");
  /* any request goes to a closed port: fast, offline, and still counted */
  setenv("HTTPS_PROXY", "http://127.0.0.1:9", 1);
  setenv("https_proxy", "http://127.0.0.1:9", 1);
  setenv("HTTP_PROXY", "http://127.0.0.1:9", 1);
  setenv("http_proxy", "http://127.0.0.1:9", 1);
  unsetenv("NO_PROXY"); unsetenv("no_proxy");

  static const struct { const char *id, *entity; } WRONG[] = {
    { "RO_ANAF_VAT", "8.8.8.8" },
    { "RO_ANAF_VAT", "35.6812,139.7671" },
    { "VN_TAXCODE_LOOKUP", "35.6812,139.7671" },
    { "PL_VAT_WHITELIST", "1.2.3.4" },
    { "CH_POSTAL", "8.8.8.8" },
    { "AT_POSTAL", "8.8.8.8" },
    { "AT_POSTAL", "CVE-2021-44228" },
    { "DE_POSTAL", "8.8.8.8" },
    { "DE_POSTAL", "+14155550132" },
    { "mitre-cwe-weakness-api", "8.8.8.8" },
    { "mitre-cwe-weakness-api", "35.6812,139.7671" },
    { "CARRIER_LOOKUP", "CVE-2021-44228" },
    { "CARRIER_LOOKUP", "35.6812,139.7671" },
    { "PHONE_LOOKUP", "CVE-2021-44228" },
    { "RIPE_WHOIS_SEARCH", "320193" },          /* a CIK, not AS320193 */
    { "RIPE_WHOIS_SEARCH", "8.8.8.8" },
    { NULL, NULL } };
  for (int i = 0; WRONG[i].id; i++) {
    int req = -1;
    int n = run_pivot(WRONG[i].id, WRONG[i].entity, &req, NULL);
    char what[200];
    snprintf(what, sizeof what, "%s is not asked about %s (requests %d, records %d)",
             WRONG[i].id, WRONG[i].entity, req, n);
    ok(n == 0 && req == 0, what);
  }

  /* DATA_EXTRACTOR is offline: no SSN out of the middle of a phone number,
   * and an SSN written on its own is still found (SSA's own published
   * example number, 078-05-1120, voided in 1938) */
  cap c;
  int req = 0;
  run_pivot("DATA_EXTRACTOR", "+14155550132", &req, &c);
  ok(c.phone >= 1, "DATA_EXTRACTOR still finds the phone number");
  ok(c.ssn == 0, "…and no SSN out of the middle of it");
  run_pivot("DATA_EXTRACTOR", "card ref 078-05-1120 on file", &req, &c);
  ok(c.ssn == 1, "an SSN written on its own is still extracted");

  /* the helpers, and the values each pivot DOES take */
  char d[16];
  ok(route_digits_exact("D-10115", 5, d, sizeof d) && !strcmp(d, "10115"), "D-10115");
  ok(route_digits_exact("8001", 4, d, sizeof d) && route_digits_exact("CH 8001", 4, d, sizeof d),
     "8001, CH 8001");
  ok(!route_digits_exact("8.8.8.8", 4, d, sizeof d) && !route_digits_exact("80011", 4, d, sizeof d) &&
     !route_digits_exact("35.6812,139.7671", 5, d, sizeof d) && !route_digits_exact("ABCD-1234", 4, d, sizeof d),
     "a dotted quad, a longer number, coordinates, a long prefix are not postcodes");
  ok(route_shape_foreign("8.8.8.8") && route_shape_foreign("CVE-2021-44228") &&
     route_shape_foreign("35.6812,139.7671") && !route_shape_foreign("123-456-32-18") &&
     !route_shape_foreign("1180301018771") && !route_shape_foreign("RO18547290"),
     "foreign shapes: ip, cve, coordinates — not a dashed NIP, a 法人番号 or RO+CUI");

  if (g_fail) { printf("test_digit_pivots: %d FAILED\n", g_fail); return 1; }
  printf("test_digit_pivots: ok\n");
  return 0;
}
