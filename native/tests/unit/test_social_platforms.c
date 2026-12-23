/* tests/unit/test_social_platforms.c — SOCIAL_USERNAME's per-platform deep
 * lookups: a refusal is never "no such user", and it is said in-band.
 *
 * 2026-12-23. Re-measuring the 2026-12-13 report (SOCIAL_USERNAME, impossible
 * username zqxjv8kw3plm -> 2 "found") on main: 0 profiles stored (the keybase
 * `them:[null]` fix of 2026-12-18 and the Sherlock wall/control checks of
 * 2026-12-09/12 hold). Two defects of the same family remained in this leg:
 *   - i.instagram.com/api/v1/users/web_profile_info/ answered 404 with its
 *     "Page Not Found • Instagram" HTML page for nasa and instagram exactly as
 *     for an impossible name, and the leg read any 404 as "no such user", so
 *     every real account was an honest empty;
 *   - the run on an impossible name returned -1 (Reddit's 403 block page)
 *     and stored only the Facebook needs-credential notice, which stops the
 *     scheduler's fetch-failure disclosure: the refusal was told nowhere.
 * Pinned offline (recorded excerpts; every request a transport failure):
 *   1. a 404 is "no such user" only when its body is the API's JSON answer;
 *   2. an HTML 404, a 403 block page, a 429, a transport failure are not;
 *   3. nothing reachable: -1, no profile record, and one in-band
 *      collector-fetch-failure naming the refused endpoints without their
 *      query strings, beside the credential notices. */
#include "../../collectors/sources/social_platforms.c"
#include "_port_audit_helpers.h"

/* recorded 2026-12-23, i.instagram.com, username=nasa (status 404) */
static const char IG_404_HTML[] =
  "<!DOCTYPE html>\n<html lang=\"None\" class=\"no-js not-logged-in \">\n"
  "    <head>\n        <meta charset=\"utf-8\">\n"
  "        <title>\n                  Page Not Found &bull; Instagram\n"
  "                </title>\n";
/* recorded 2026-12-23, www.reddit.com/user/<any>/about.json (status 403) */
static const char REDDIT_403_HTML[] =
  "<body class=theme-beta><div><p>You've been blocked by network security.</p>"
  "<p>If you think you've been blocked by mistake, file a ticket below and "
  "we'll look into it.</p></div></body>";
/* Reddit's about.json answer for an unknown user (its API's JSON 404 shape;
 * not measurable from this host on 2026-12-23, which Reddit blocks). */
static const char REDDIT_404_JSON[] = "{\"message\": \"Not Found\", \"error\": 404}";
/* Graph API: an unknown object is code 803 at HTTP 404 */
static const char GRAPH_404_JSON[] =
  "{\"error\":{\"message\":\"(#803) Some of the aliases you requested do not exist: zqxjv8kw3plm\","
  "\"type\":\"OAuthException\",\"code\":803}}";

typedef struct { int profiles, cred, failure; char fail_props[2048]; } cap_t;
static int cap_emit(intel_sink *s, const intel_item *it) {
  cap_t *c = (cap_t *)s->ctx;
  if (it->record_type && !strcmp(it->record_type, "collector-fetch-failure")) {
    c->failure++;
    snprintf(c->fail_props, sizeof c->fail_props, "%s",
             it->properties_json ? it->properties_json : "");
  } else if (intel_item_is_notice(it)) {
    if (it->properties_json && strstr(it->properties_json, "\"needs_credential\"")) c->cred++;
  } else c->profiles++;
  return 1;
}

int main(void) {
  printf("test_social_platforms\n");

  /* 1, 2 */
  pa_ok(sp_404_is_no_user(404, REDDIT_404_JSON), "Reddit JSON 404: no such user");
  pa_ok(sp_404_is_no_user(404, GRAPH_404_JSON), "Graph JSON 404 (code 803): no such user");
  pa_ok(!sp_404_is_no_user(404, IG_404_HTML),
        "Instagram 404 HTML page (served for real accounts too): not a verdict");
  pa_ok(!sp_404_is_no_user(403, REDDIT_403_HTML), "Reddit 403 block page: not a verdict");
  pa_ok(!sp_404_is_no_user(404, REDDIT_403_HTML), "a 404 HTML page: not a verdict");
  pa_ok(!sp_404_is_no_user(429, REDDIT_404_JSON), "a 429, whatever its body: not a verdict");
  pa_ok(!sp_404_is_no_user(404, NULL), "a bodiless 404: not a verdict");
  pa_ok(!sp_404_is_no_user(404, "[]"), "a 404 whose JSON is not an object: not a verdict");

  /* sp_not_200 on a recorded Instagram 404: -1 and one failure noted */
  {
    jo_failset fs; jo_failset_init(&fs);
    http_response hr = {0};
    hr.status = 404; hr.body = strdup(IG_404_HTML);
    int rc = sp_not_200(&fs, "https://i.instagram.com/api/v1/users/web_profile_info/?username=nasa", 0, &hr);
    pa_ok(rc == -1 && fs.failed == 1, "Instagram 404 HTML: -1, recorded as a refusal");
    char *lj = fs.list ? cJSON_PrintUnformatted(fs.list) : NULL;
    pa_ok(lj && !strstr(lj, "username=nasa") && strstr(lj, "web_profile_info"),
          "the noted endpoint carries no query string");
    free(lj);
    jo_failset_flush(&fs, NULL, NULL, NULL, 0);
  }
  {
    jo_failset fs; jo_failset_init(&fs);
    http_response hr = {0};
    hr.status = 404; hr.body = strdup(REDDIT_404_JSON);
    int rc = sp_not_200(&fs, "https://www.reddit.com/user/zqxjv8kw3plm/about.json", 0, &hr);
    pa_ok(rc == 0 && fs.failed == 0 && fs.attempted == 1, "Reddit JSON 404: 0, an answered fetch");
    jo_failset_flush(&fs, NULL, NULL, NULL, 0);
  }

  /* 3 */
  unsetenv("TWITTER_BEARER_TOKEN"); unsetenv("FACEBOOK_ACCESS_TOKEN");
  pa_unreachable();
  http_client *h = http_client_new();
  cap_t c; memset(&c, 0, sizeof c);
  intel_sink sink = { &c, cap_emit };
  source_ctx ctx = {0};
  ctx.http = h; ctx.entity = "zqxjv8kw3plm"; ctx.source_id = "SOCIAL_USERNAME";
  int rc = jo_social_platforms_run(&ctx, &sink);
  pa_ok(rc == -1, "nothing reachable: -1, not 'no profiles'");
  pa_ok(c.profiles == 0, "no profile record");
  pa_ok(c.cred == 2, "two needs-credential notices (X, Facebook)");
  pa_ok(c.failure == 1, "one in-band collector-fetch-failure beside them");
  pa_ok(strstr(c.fail_props, "reddit.com") && strstr(c.fail_props, "instagram.com"),
        "it names the refused Reddit and Instagram endpoints");
  pa_ok(!strstr(c.fail_props, "zqxjv8kw3plm/about.json?") && !strstr(c.fail_props, "username="),
        "and no query string");
  http_client_free(h);

  printf("test_social_platforms: %s\n", pa_fail ? "FAILED" : "ok");
  return pa_fail ? 1 : 0;
}
