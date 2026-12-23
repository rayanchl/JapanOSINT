/* tests/unit/test_social_intel.c — an impossible username is no Keybase
 * profile, and a GitHub refusal is not "no such user".
 *
 * docs/handwritten-pivot-probe-2026-12-13.md: SOCIAL_USERNAME gave 2 "found"
 * results for the impossible username zqxjv8kw3plm, one of them Keybase
 * `found:true`. Keybase answers an unknown name with 200
 * {"status":{"code":0},"them":[null]}; query_keybase() read the JSON null as a
 * user object (fixed 2026-12-18, e588cbdc, without a test). Pinned offline
 * with keybase_user_of(), the verdict query_keybase() uses:
 *   1. `them:[null]`, an empty `them`, a non-zero status, a user object that
 *      names no user: no profile;
 *   2. a real answer (its shape, cut to the fields read): a profile.
 *
 * GitHub (2026-12-23): query_github() read ANY JSON carrying `message` as "no
 * such user", so a 403 rate-limit refusal said the user did not exist.
 * Pinned with github_verdict():
 *   3. 404 {"message":"Not Found"} (recorded for zqxjv8kw3plm): no user, 0;
 *   4. 403 rate limit, 403 secondary limit, 401 bad credentials, 429, a 404
 *      that is not GitHub's JSON, a 200 for another login: refused, -1;
 *   5. a real user: 1;
 *   6. nothing reachable: jo_social_intel_run returns -1 and files one
 *      collector-fetch-failure naming api.github.com. */
#include "../../collectors/sources/social_intel.c"
#include "_port_audit_helpers.h"

/* recorded 2026-12-23, api.github.com/users/zqxjv8kw3plm, HTTP 404 */
static const char GH_404[] =
  "{\n  \"message\": \"Not Found\",\n  \"documentation_url\": \"https://docs.github.com/rest\",\n"
  "  \"status\": \"404\"\n}";
/* GitHub's documented refusal bodies */
static const char GH_RATE[] =
  "{\"message\":\"API rate limit exceeded for 203.0.113.7. (But here's the good news: "
  "Authenticated requests get a higher rate limit. Check out the documentation for more details.)\","
  "\"documentation_url\":\"https://docs.github.com/rest/overview/resources-in-the-rest-api#rate-limiting\"}";
static const char GH_SECONDARY[] =
  "{\"message\":\"You have exceeded a secondary rate limit. Please wait a few minutes before you try again.\","
  "\"documentation_url\":\"https://docs.github.com/rest/overview/rate-limits-for-the-rest-api\"}";
static const char GH_BADCRED[] =
  "{\"message\":\"Bad credentials\",\"documentation_url\":\"https://docs.github.com/rest\",\"status\":\"401\"}";
static const char GH_USER[] =
  "{\"login\":\"torvalds\",\"id\":1024025,\"name\":\"Linus Torvalds\",\"public_repos\":11,"
  "\"followers\":200000,\"created_at\":\"2011-09-03T15:26:22Z\"}";

typedef struct { int profiles, failure; char props[1024]; } gh_cap;
static int gh_emit(intel_sink *s, const intel_item *it) {
  gh_cap *c = (gh_cap *)s->ctx;
  if (it->record_type && !strcmp(it->record_type, "collector-fetch-failure")) {
    c->failure++;
    snprintf(c->props, sizeof c->props, "%s", it->properties_json ? it->properties_json : "");
  } else if (!intel_item_is_notice(it)) c->profiles++;
  return 1;
}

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

  /* 3 */
  cJSON *o = NULL;
  pa_ok(github_verdict(404, GH_404, "zqxjv8kw3plm", &o) == 0 && !o,
        "GitHub 404 Not Found: no such user (honest empty)");
  /* 4 */
  pa_ok(github_verdict(403, GH_RATE, "torvalds", NULL) == -1, "403 rate limit: refused, not 'no user'");
  pa_ok(github_verdict(403, GH_SECONDARY, "torvalds", NULL) == -1, "403 secondary rate limit: refused");
  pa_ok(github_verdict(429, GH_SECONDARY, "torvalds", NULL) == -1, "429: refused");
  pa_ok(github_verdict(401, GH_BADCRED, "torvalds", NULL) == -1, "401 bad credentials: refused");
  pa_ok(github_verdict(404, "<html><title>404</title></html>", "x", NULL) == -1,
        "a 404 that is not GitHub's JSON: refused");
  pa_ok(github_verdict(404, GH_RATE, "x", NULL) == -1, "a 404 whose message is not 'Not Found': refused");
  pa_ok(github_verdict(200, GH_USER, "someoneelse", NULL) == -1, "a 200 for another login: not this user");
  pa_ok(github_verdict(200, GH_RATE, "torvalds", NULL) == -1, "a 200 with no login: not a user");
  pa_ok(github_verdict(200, NULL, "torvalds", NULL) == -1, "no body: refused");
  /* 5 */
  pa_ok(github_verdict(200, GH_USER, "Torvalds", &o) == 1 && o, "a real user (login case-insensitive): 1");
  cJSON_Delete(o);

  /* 6 */
  unsetenv("GITHUB_TOKEN"); unsetenv("GITHUB_API_TOKEN");
  pa_unreachable();
  http_client *h = http_client_new();
  gh_cap c; memset(&c, 0, sizeof c);
  intel_sink sink = { &c, gh_emit };
  source_ctx ctx = {0};
  ctx.http = h; ctx.entity = "torvalds"; ctx.source_id = "SOCIAL_USERNAME";
  int rc = jo_social_intel_run(&ctx, &sink);
  pa_ok(rc == -1 && c.profiles == 0, "nothing reachable: -1, no profile");
  pa_ok(c.failure == 1 && strstr(c.props, "api.github.com/users/torvalds") &&
        strstr(c.props, "github-user-api"),
        "one collector-fetch-failure naming the GitHub call");
  http_client_free(h);
  printf("test_social_intel: %s\n", pa_fail ? "FAILED" : "ok");
  return pa_fail ? 1 : 0;
}
