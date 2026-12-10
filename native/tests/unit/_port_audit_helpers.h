/* tests/unit/_port_audit_helpers.h — shared by the 2026-12-07 OSINTsaas
 * port-audit tests (docs/osintsaas-port-audit-2026-12-07.tsv): a capturing
 * sink that counts records and notices, and a way to make every outbound
 * request a transport failure without a network (all proxy variables at a
 * closed local port). Not a test itself: run.sh only builds test_*.c. */
#ifndef JO_PORT_AUDIT_HELPERS_H
#define JO_PORT_AUDIT_HELPERS_H
#include "core/intel.h"
#include "core/httpclient.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int pa_fail;
static void pa_ok(int c, const char *what) {
  printf("%s %s\n", c ? "  ok   " : "FAIL   ", what);
  if (!c) pa_fail++;
}
typedef struct { int records, notices, cred; } pa_cap;
static int pa_emit(intel_sink *s, const intel_item *it) {
  pa_cap *c = (pa_cap *)s->ctx;
  if (intel_item_is_notice(it)) {
    c->notices++;
    if (it->properties_json && strstr(it->properties_json, "\"needs_credential\"")) c->cred++;
  } else c->records++;
  return 1;
}
static void pa_unreachable(void) {
  static const char *const px[] = { "https_proxy", "HTTPS_PROXY", "http_proxy",
                                    "HTTP_PROXY", "ALL_PROXY", "all_proxy", NULL };
  for (int i = 0; px[i]; i++) setenv(px[i], "http://127.0.0.1:9", 1);
  unsetenv("no_proxy"); unsetenv("NO_PROXY");
}
#endif
