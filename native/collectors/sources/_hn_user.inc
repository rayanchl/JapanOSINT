/* _hn_user.inc — the one Hacker News user-profile request.
 *
 * Measured 2026-12-17: the official HN Firebase API answers 200 `null` for an
 * unknown user and 200 object for a real one, while
 * hn.algolia.com/api/v1/users/<u> answers an invented name with HTTP 500 and
 * Google Frontend's generic error page (indistinguishable from an outage).
 * One definition shared by HN_USER (osint_extras2.c) and the person finder's
 * HackerNews leg (people_finder.c) so the endpoint is fetched by one helper.
 *
 * Returns the parsed JSON (a cJSON object, or a cJSON null for no such user)
 * and writes the HTTP status to *status_out (0 = no response, -2 = 200 that
 * was not JSON), or NULL on a refused/failed request. */
#ifndef JO_HN_USER_INC
#define JO_HN_USER_INC

#include "core/httpclient.h"
#include "third_party/cJSON.h"
#include <stdio.h>

static inline cJSON *jo_hn_user_json(http_client *http, const char *enc,
                                     long *status_out) {
  char url[256];
  snprintf(url, sizeof url,
           "https://hacker-news.firebaseio.com/v0/user/%s.json", enc);
  http_response hr = {0};
  int rc = http_request(http, "GET", url, NULL, NULL, 0, 15000, 1, &hr);
  long st = rc != 0 ? 0 : hr.status;
  if (status_out) *status_out = st;
  if (rc != 0 || hr.status != 200 || !hr.body) {
    http_response_free(&hr);
    return NULL;
  }
  cJSON *j = cJSON_Parse(hr.body);
  http_response_free(&hr);
  if (!j && status_out) *status_out = -2;
  return j;
}

#endif /* JO_HN_USER_INC */
