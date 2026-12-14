/* test_endpoint_redact.c — a truncation notice never stores a collector's key.
 *
 * jo_trunc_notice_scoped() (lib/jocore.h) stores the endpoint a collector
 * passes, and ~100 callers pass the URL they fetched, query string and all.
 * The builder now redacts it itself (jo_endpoint_redact): userinfo dropped,
 * the query cut to "?...", the fragment dropped. */
#include "lib/jocore.h"
#include "source.h"
#include "third_party/cJSON.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char g_props[2048];
static int cap_emit(intel_sink *s, const intel_item *it) {
  (void)s;
  snprintf(g_props, sizeof g_props, "%s", it->properties_json ? it->properties_json : "");
  return 0;
}

int main(void) {
  char b[256];
  assert(!strcmp(jo_endpoint_redact("https://api.x.test/v1/list?api_key=SECRET&q=a", b, sizeof b),
                 "https://api.x.test/v1/list?..."));
  assert(!strcmp(jo_endpoint_redact("https://user:pw@api.x.test:8443/p#frag", b, sizeof b),
                 "https://api.x.test:8443/p"));
  assert(!strcmp(jo_endpoint_redact("https://a@b@h.test?k=1", b, sizeof b), "https://h.test?..."));
  assert(!strcmp(jo_endpoint_redact("h.test/p?token=x", b, sizeof b), "h.test/p?..."));
  assert(!strcmp(jo_endpoint_redact(NULL, b, sizeof b), ""));
  char small[12];
  jo_endpoint_redact("https://api.x.test/long/path?k=SECRET", small, sizeof small);
  assert(strlen(small) == sizeof small - 1 && !strstr(small, "SECRET"));
  printf("  jo_endpoint_redact: userinfo, query, fragment, short buffer: ok\n");

  intel_sink s = { .ctx = NULL, .emit = cap_emit };
  jo_trunc_notice_scoped(&s, "t-src", "p1",
                         "https://u:p@api.x.test/rows?apikey=SECRET&page=3",
                         10, 50, "cap", "raise it");
  assert(g_props[0] && !strstr(g_props, "SECRET") && !strstr(g_props, "u:p@"));
  assert(strstr(g_props, "\"endpoint\":\"https://api.x.test/rows?...\""));
  printf("  truncation notice stores the redacted endpoint: ok\n");
  printf("test_endpoint_redact: all ok\n");
  return 0;
}
