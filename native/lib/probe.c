/* lib/probe.c — port of _liveHelpers.fetchHead + ISO timestamp. See header. */
#include "probe.h"
#include <stdio.h>
#include <time.h>
#include <sys/time.h>
#include "joclock.h"

int probe_head(http_client *http, const char *url) {
  if (!http || !url || !*url) return 0;
  const char *h[] = {
    /* The project identity (core/httpclient.h), not a person's handle. */
    "User-Agent: " JO_USER_AGENT,
    NULL };
  http_response r = {0};
  int rc = http_request(http, "HEAD", url, h, NULL, 0, 8000, 0, &r);
  long st = r.status;
  http_response_free(&r);
  if (rc != 0) return 0;                 /* transport error → false */
  return (st >= 200 && st < 400) ? 1 : 0; /* res.ok || 3xx redirect */
}

void probe_iso_now(char *out, size_t n) {
  const long long ms = jo_wall_ms();
  jo_iso_fmt((time_t)(ms / 1000), (int)(ms % 1000), out, n);
}
