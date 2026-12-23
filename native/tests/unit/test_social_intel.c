/* tests/unit/test_social_intel.c — an impossible username is no Keybase
 * profile.
 *
 * docs/handwritten-pivot-probe-2026-12-13.md: SOCIAL_USERNAME gave 2 "found"
 * results for the impossible username zqxjv8kw3plm, one of them Keybase
 * `found:true`. Keybase answers an unknown name with 200
 * {"status":{"code":0},"them":[null]}; query_keybase() read the JSON null as a
 * user object (fixed 2026-12-18, e588cbdc, without a test). Pinned offline
 * with keybase_user_of(), the verdict query_keybase() uses:
 *   1. `them:[null]`, an empty `them`, a non-zero status, a user object that
 *      names no user: no profile;
 *   2. a real answer (its shape, cut to the fields read): a profile. */
#include "../../collectors/sources/social_intel.c"
#include "_port_audit_helpers.h"

static int verdict(const char *body) {
  cJSON *j = cJSON_Parse(body);
  int found = keybase_user_of(j) != NULL;
  cJSON_Delete(j);
  return found;
}

int main(void) {
  printf("test_social_intel\n");
  /* 1 — the answer e588cbdc records for an unknown name */
  pa_ok(!verdict("{\"status\":{\"code\":0,\"name\":\"OK\"},\"them\":[null]}"),
        "Keybase them:[null] (impossible name): no profile");
  pa_ok(!verdict("{\"status\":{\"code\":0},\"them\":[]}"), "empty them: no profile");
  pa_ok(!verdict("{\"status\":{\"code\":100,\"desc\":\"bad list value\"}}"),
        "a Keybase error status: no profile");
  pa_ok(!verdict("{\"status\":{\"code\":0},\"them\":[{}]}"),
        "a user object naming no user: no profile");
  pa_ok(!verdict("{\"them\":[{\"basics\":{\"username\":\"torvalds\"}}]}"),
        "no status: no profile");
  pa_ok(!keybase_user_of(NULL), "no JSON at all: no profile");
  /* 2 */
  pa_ok(verdict("{\"status\":{\"code\":0},\"them\":[{\"id\":\"x\","
                "\"basics\":{\"username\":\"torvalds\"},"
                "\"profile\":{\"full_name\":\"Linus Torvalds\"}}]}"),
        "a real Keybase user: a profile");
  /* the format gate in front of all three lookups */
  pa_ok(is_valid_username("torvalds") && !is_valid_username("a/b") && !is_valid_username(""),
        "username format check");
  printf("test_social_intel: %s\n", pa_fail ? "FAILED" : "ok");
  return pa_fail ? 1 : 0;
}
