/* collectors/osint/sources/social_intel.c
 * OSINT service — faithful port of OSINTsaas osint_tools/social_intel.c
 * (handle_social_intel → social_intel_lookup). Canonical SERVICE name in
 * osint_dispatcher.c service_registry[] bound to handle_social_intel is
 * "SOCIAL_INTEL" (line 350; SERVICE_SOCIAL_ANALYZER). On-demand (interval 0);
 * dispatcher runs it with ctx->entity = a username.
 *
 * Reproduces social_intel_lookup() faithfully: username format is validated
 * (≤64, alnum/_/./-); GitHub (api.github.com/users/<u>), Reddit
 * (reddit.com/user/<u>/about.json) and Keybase (keybase.io lookup) are
 * queried via their full JSON APIs (profile + stats + verified identities);
 * the rest of the original's platform list (a ">1000-byte body is a
 * profile" GET) is not run since 2026-12-07 — see jo_social_intel_run().
 * No key needed; GitHub's call sends GITHUB_TOKEN (or GITHUB_API_TOKEN) when
 * set, for its larger rate budget. Only each platform's own documented "no such user"
 * answer is an honest empty; any other answer of the three (401/403/429, rate limit, challenge, non-JSON) is a failure named in a collector-fetch-failure row
 * (github_verdict, reddit_verdict, keybase_verdict via api_lookup). Invalid username → upstream returns NULL → here -1.
 *
 * PER-RECORD EMIT: emits ONE osint_service_result row per platform where a real
 * profile was actually fetched (remote_key="profile:<platform>:<username>",
 * body = that platform's real fetched profile JSON, link = profile_url). The
 * aggregate cross-platform analysis (presence_level/assessment/statistics) is
 * dropped — only real found profiles are emitted; none found → emit nothing. */
#include "source.h"
#include "social_fuse.h"
#include "lib/feedlib.h"
#include "third_party/cJSON.h"
#include "core/httpclient.h"
#include "_partial_failure.inc"
#include <ctype.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "_timefmt.inc"

static int is_valid_username(const char *u) {
  if (!u || !*u) return 0;
  if (strlen(u) > 64) return 0;
  for (size_t i = 0; u[i]; i++) {
    char c = u[i];
    if (!isalnum((unsigned char)c) && c != '_' && c != '.' && c != '-') return 0;
  }
  return 1;
}

/* The verdict on one api.github.com/users/<u> answer, separate from the fetch
 * so recorded answers can be judged offline (tests/unit/test_social_intel.c).
 *    1  a user: 200 with an object whose `login` is the handle asked;
 *    0  GitHub's own "no such user": 404 {"message":"Not Found",...};
 *   -1  anything else: a 401 "Bad credentials", a 403 "API rate limit
 *       exceeded" or "secondary rate limit", a 429, a 5xx, an HTML page, a
 *       200 that is not a user. The port read ANY body carrying `message` as
 *       "not found", so a rate-limited run said the user did not exist
 *       (2026-12-23). `*out` gets the parsed 200 body on 1 (caller frees). */
static int github_verdict(long status, const char *body, const char *username,
                          cJSON **out) {
  if (out) *out = NULL;
  if (!body) return -1;
  cJSON *j = cJSON_Parse(body);
  if (!j || !cJSON_IsObject(j)) { cJSON_Delete(j); return -1; }
  if (status == 404) {
    const char *m = cJSON_GetStringValue(cJSON_GetObjectItem(j, "message"));
    int nf = m && strcmp(m, "Not Found") == 0;
    cJSON_Delete(j);
    return nf ? 0 : -1;
  }
  if (status == 200) {
    const char *login = cJSON_GetStringValue(cJSON_GetObjectItem(j, "login"));
    if (login && username && strcasecmp(login, username) == 0) {
      if (out) *out = j; else cJSON_Delete(j);
      return 1;
    }
  }
  cJSON_Delete(j);
  return -1;
}

/* The one shape of the three lookups' verdicts (github_verdict,
 * reddit_verdict, keybase_verdict): 1 a user (*out = the parsed body, caller
 * frees), 0 the platform's own documented "no such user", -1 anything else. */
typedef int (*api_verdict_fn)(long status, const char *body, const char *username,
                              cJSON **out);

/* Fetch `url` and judge it with `verdict`. A -1 (a refusal, a rate limit, a
 * challenge page, a non-JSON body, a transport failure) is noted in `fs` and
 * so named in the run's collector-fetch-failure row; never "no user". */
static int api_lookup(http_client *http, const char *url, const char **headers,
                      api_verdict_fn verdict, const char *username,
                      jo_failset *fs, cJSON **out) {
  *out = NULL;
  http_response hr = {0};
  int hc = http_request(http, "GET", url, headers, NULL, 0, 30000, 1, &hr);
  int v = hc == 0 ? verdict(hr.status, hr.body, username, out) : -1;
  long st = hc == 0 ? hr.status : FEED_ST_TRANSPORT;
  http_response_free(&hr);
  if (v < 0) {
    jo_failset_note(fs, url, 0, st,
                    st == 200 ? "200 that is not the platform's user or no-user answer" : NULL);
    return -1;
  }
  jo_failset_note(fs, url, 1, 0, NULL);
  return v;
}

/* GitHub user API. Sends GITHUB_TOKEN (or GITHUB_API_TOKEN, the pair the
 * other GitHub collectors read) when set: the unauthenticated budget is 60
 * requests an hour per address. Unset, the call is still made: /users/<u>
 * needs no key. A refusal is noted in `fs` and *rc = -1; never "no user". */
static cJSON *query_github(http_client *http, const char *username,
                           jo_failset *fs, int *rc) {
  char url[256];
  snprintf(url, sizeof url, "https://api.github.com/users/%s", username);
  const char *tok = jo_getenv("GITHUB_TOKEN");
  if (!tok || !*tok) tok = jo_getenv("GITHUB_API_TOKEN");
  char auth[320] = {0};
  if (tok && *tok) snprintf(auth, sizeof auth, "Authorization: Bearer %s", tok);
  const char *headers[] = {
    "Accept: application/vnd.github.v3+json",
    auth[0] ? auth : NULL,
    NULL
  };
  cJSON *json = NULL;
  int v = api_lookup(http, url, headers, github_verdict, username, fs, &json);
  *rc = v < 0 ? -1 : 0;
  if (v <= 0) return NULL;                     /* 404 "Not Found" or refused */

  cJSON *result = cJSON_CreateObject();
  cJSON_AddStringToObject(result, "platform", "github");
  cJSON_AddBoolToObject(result, "found", 1);
  cJSON *profile = cJSON_CreateObject();

  cJSON *login = cJSON_GetObjectItem(json, "login");
  cJSON *name = cJSON_GetObjectItem(json, "name");
  cJSON *bio = cJSON_GetObjectItem(json, "bio");
  cJSON *company = cJSON_GetObjectItem(json, "company");
  cJSON *location = cJSON_GetObjectItem(json, "location");
  cJSON *email = cJSON_GetObjectItem(json, "email");
  cJSON *blog = cJSON_GetObjectItem(json, "blog");
  cJSON *avatar = cJSON_GetObjectItem(json, "avatar_url");
  cJSON *followers = cJSON_GetObjectItem(json, "followers");
  cJSON *following = cJSON_GetObjectItem(json, "following");
  cJSON *public_repos = cJSON_GetObjectItem(json, "public_repos");
  cJSON *created_at = cJSON_GetObjectItem(json, "created_at");

  if (login && cJSON_IsString(login)) cJSON_AddStringToObject(profile, "username", login->valuestring);
  if (name && cJSON_IsString(name) && name->valuestring[0]) cJSON_AddStringToObject(profile, "display_name", name->valuestring);
  if (bio && cJSON_IsString(bio) && bio->valuestring[0]) cJSON_AddStringToObject(profile, "bio", bio->valuestring);
  if (company && cJSON_IsString(company) && company->valuestring[0]) cJSON_AddStringToObject(profile, "company", company->valuestring);
  if (location && cJSON_IsString(location) && location->valuestring[0]) cJSON_AddStringToObject(profile, "location", location->valuestring);
  if (email && cJSON_IsString(email) && email->valuestring[0]) cJSON_AddStringToObject(profile, "email", email->valuestring);
  if (blog && cJSON_IsString(blog) && blog->valuestring[0]) cJSON_AddStringToObject(profile, "website", blog->valuestring);
  if (avatar && cJSON_IsString(avatar)) cJSON_AddStringToObject(profile, "avatar_url", avatar->valuestring);
  if (created_at && cJSON_IsString(created_at)) cJSON_AddStringToObject(profile, "account_created", created_at->valuestring);

  cJSON *stats = cJSON_CreateObject();
  if (followers && cJSON_IsNumber(followers)) cJSON_AddNumberToObject(stats, "followers", followers->valueint);
  if (following && cJSON_IsNumber(following)) cJSON_AddNumberToObject(stats, "following", following->valueint);
  if (public_repos && cJSON_IsNumber(public_repos)) cJSON_AddNumberToObject(stats, "public_repos", public_repos->valueint);
  cJSON_AddItemToObject(profile, "stats", stats);

  char profile_url[256];
  snprintf(profile_url, sizeof profile_url, "https://github.com/%s", username);
  cJSON_AddStringToObject(profile, "profile_url", profile_url);
  cJSON_AddItemToObject(result, "profile", profile);
  cJSON_Delete(json);
  return result;
}

/* The verdict on one www.reddit.com/user/<u>/about.json answer.
 *    1  200 with a `data` object whose `name` is the handle asked;
 *    0  Reddit's own "no such user": 404 JSON {"message":"Not Found",
 *       "error":404};
 *   -1  anything else: the 403 "blocked by network security" HTML page this
 *       host gets for every name (measured 2026-12-23, so the 404 shape is
 *       Reddit's documented one, not a reading from here), a 401, a 429, a
 *       challenge, a 200 that is not this user. The port read any body
 *       without `data` (a refusal included) as "no such user". */
static int reddit_verdict(long status, const char *body, const char *username,
                          cJSON **out) {
  if (out) *out = NULL;
  if (!body) return -1;
  cJSON *j = cJSON_Parse(body);
  if (!j || !cJSON_IsObject(j)) { cJSON_Delete(j); return -1; }
  if (status == 404) {
    const cJSON *e = cJSON_GetObjectItem(j, "error");
    const char *m = cJSON_GetStringValue(cJSON_GetObjectItem(j, "message"));
    int nf = (e && cJSON_IsNumber(e) && e->valueint == 404) ||
             (m && strcmp(m, "Not Found") == 0);
    cJSON_Delete(j);
    return nf ? 0 : -1;
  }
  if (status == 200) {
    cJSON *d = cJSON_GetObjectItem(j, "data");
    const char *name = d ? cJSON_GetStringValue(cJSON_GetObjectItem(d, "name")) : NULL;
    if (name && username && strcasecmp(name, username) == 0) {
      if (out) *out = j; else cJSON_Delete(j);
      return 1;
    }
  }
  cJSON_Delete(j);
  return -1;
}

static cJSON *query_reddit(http_client *http, const char *username,
                           jo_failset *fs, int *rc) {
  char url[256];
  snprintf(url, sizeof url, "https://www.reddit.com/user/%s/about.json", username);
  const char *headers[] = {
    NULL
  };
  cJSON *json = NULL;
  int v = api_lookup(http, url, headers, reddit_verdict, username, fs, &json);
  *rc = v < 0 ? -1 : 0;
  if (v <= 0) return NULL;                     /* JSON 404 or refused */
  cJSON *data = cJSON_GetObjectItem(json, "data");

  cJSON *result = cJSON_CreateObject();
  cJSON_AddStringToObject(result, "platform", "reddit");
  cJSON_AddBoolToObject(result, "found", 1);
  cJSON *profile = cJSON_CreateObject();

  cJSON *name = cJSON_GetObjectItem(data, "name");
  cJSON *created = cJSON_GetObjectItem(data, "created_utc");
  cJSON *link_karma = cJSON_GetObjectItem(data, "link_karma");
  cJSON *comment_karma = cJSON_GetObjectItem(data, "comment_karma");
  cJSON *is_gold = cJSON_GetObjectItem(data, "is_gold");
  cJSON *verified = cJSON_GetObjectItem(data, "verified");
  cJSON *subreddit = cJSON_GetObjectItem(data, "subreddit");

  if (name && cJSON_IsString(name)) cJSON_AddStringToObject(profile, "username", name->valuestring);
  if (created && cJSON_IsNumber(created)) {
    cJSON_AddNumberToObject(profile, "created_timestamp", created->valuedouble);
    time_t ct = (time_t)created->valuedouble;
    char ds[32];
    /* created_timestamp above keeps the raw upstream number either way; only
     * the rendered date is dropped when it cannot be rendered. */
    if (jo_time_fmt(ct, "%Y-%m-%d", ds, sizeof ds))
      cJSON_AddStringToObject(profile, "account_created", ds);
  }
  cJSON *stats = cJSON_CreateObject();
  if (link_karma && cJSON_IsNumber(link_karma)) cJSON_AddNumberToObject(stats, "link_karma", link_karma->valueint);
  if (comment_karma && cJSON_IsNumber(comment_karma)) cJSON_AddNumberToObject(stats, "comment_karma", comment_karma->valueint);
  int total_karma = (link_karma ? link_karma->valueint : 0) + (comment_karma ? comment_karma->valueint : 0);
  cJSON_AddNumberToObject(stats, "total_karma", total_karma);
  cJSON_AddItemToObject(profile, "stats", stats);
  if (is_gold && cJSON_IsBool(is_gold)) cJSON_AddBoolToObject(profile, "has_premium", cJSON_IsTrue(is_gold));
  if (verified && cJSON_IsBool(verified)) cJSON_AddBoolToObject(profile, "verified_email", cJSON_IsTrue(verified));
  if (subreddit && cJSON_IsObject(subreddit)) {
    cJSON *title = cJSON_GetObjectItem(subreddit, "title");
    cJSON *pd = cJSON_GetObjectItem(subreddit, "public_description");
    if (title && cJSON_IsString(title) && title->valuestring[0])
      cJSON_AddStringToObject(profile, "display_name", title->valuestring);
    if (pd && cJSON_IsString(pd) && pd->valuestring[0])
      cJSON_AddStringToObject(profile, "bio", pd->valuestring);
  }
  char profile_url[256];
  snprintf(profile_url, sizeof profile_url, "https://reddit.com/u/%s", username);
  cJSON_AddStringToObject(profile, "profile_url", profile_url);
  cJSON_AddItemToObject(result, "profile", profile);
  cJSON_Delete(json);
  return result;
}

/* The verdict on one Keybase lookup.json answer, separate from the fetch so
 * recorded answers can be judged offline (tests/unit/test_social_intel.c).
 * Returns the user object inside `json` (owned by it), or NULL when the
 * answer names no user. An unknown username is 200
 * {"status":{"code":0},"them":[null]}: the array holds JSON null, not an
 * object. Treating that pointer as a user emitted a "found" profile for every
 * impossible name (measured 2026-12-13, fixed 2026-12-18). */
static cJSON *keybase_user_of(cJSON *json) {
  if (!json) return NULL;
  cJSON *status = cJSON_GetObjectItem(json, "status");
  cJSON *code = status ? cJSON_GetObjectItem(status, "code") : NULL;
  if (!code || !cJSON_IsNumber(code) || code->valueint != 0) return NULL;
  cJSON *them = cJSON_GetObjectItem(json, "them");
  if (!them || !cJSON_IsArray(them) || cJSON_GetArraySize(them) == 0) return NULL;
  cJSON *user = cJSON_GetArrayItem(them, 0);  /* exhaustive-ok: Keybase lookup of ONE user */
  if (!user || !cJSON_IsObject(user)) return NULL;
  /* a user object must name the user: basics.username */
  cJSON *basics = cJSON_GetObjectItem(user, "basics");
  cJSON *ku = basics ? cJSON_GetObjectItem(basics, "username") : NULL;
  if (!ku || !cJSON_IsString(ku) || !ku->valuestring[0]) return NULL;
  return user;
}

/* The verdict on one Keybase lookup.json answer (measured 2026-12-23; every
 * answer is HTTP 200, the outcome is in status.code):
 *    1  code 0, them[0] a user object whose basics.username is the handle;
 *    0  Keybase's own "no such user": code 0 with them [null] or [] (an
 *       impossible name), or code 100 INPUT_ERROR "bad list value" (a value
 *       Keybase rejects as a username, e.g. "a--b__": no such user can exist);
 *   -1  anything else: a non-200, a non-JSON body (a challenge, a 5xx page),
 *       another status code (219 MISSING_PARAMETER, a rate limit), a 200 that
 *       names another user. The port read every one of those as "no user". */
static int keybase_verdict(long status, const char *body, const char *username,
                           cJSON **out) {
  if (out) *out = NULL;
  if (status != 200 || !body) return -1;
  cJSON *j = cJSON_Parse(body);
  if (!j || !cJSON_IsObject(j)) { cJSON_Delete(j); return -1; }
  cJSON *st = cJSON_GetObjectItem(j, "status");
  cJSON *code = st ? cJSON_GetObjectItem(st, "code") : NULL;
  int v = -1;
  if (code && cJSON_IsNumber(code)) {
    const char *name = cJSON_GetStringValue(cJSON_GetObjectItem(st, "name"));
    if (code->valueint == 100 && name && !strcmp(name, "INPUT_ERROR")) v = 0;
    else if (code->valueint == 0) {
      cJSON *them = cJSON_GetObjectItem(j, "them");
      cJSON *first = them && cJSON_IsArray(them) ? cJSON_GetArrayItem(them, 0) : NULL;  /* exhaustive-ok: Keybase lookup of ONE user */
      if (them && cJSON_IsArray(them) && (!first || cJSON_IsNull(first))) v = 0;
      else {
        cJSON *user = keybase_user_of(j);
        const char *ku = user ? cJSON_GetStringValue(cJSON_GetObjectItem(
                                  cJSON_GetObjectItem(user, "basics"), "username")) : NULL;
        if (ku && username && strcasecmp(ku, username) == 0) v = 1;
      }
    }
  }
  if (v == 1 && out) *out = j; else cJSON_Delete(j);
  return v;
}

static cJSON *query_keybase(http_client *http, const char *username,
                            jo_failset *fs, int *rc) {
  char url[256];
  snprintf(url, sizeof url,
    "https://keybase.io/_/api/1.0/user/lookup.json?usernames=%s", username);
  const char *headers[] = { NULL };
  cJSON *json = NULL;
  int v = api_lookup(http, url, headers, keybase_verdict, username, fs, &json);
  *rc = v < 0 ? -1 : 0;
  if (v <= 0) return NULL;                     /* them:[null] / INPUT_ERROR, or refused */
  cJSON *user = keybase_user_of(json);

  cJSON *result = cJSON_CreateObject();
  cJSON_AddStringToObject(result, "platform", "keybase");
  cJSON_AddBoolToObject(result, "found", 1);
  cJSON *profile = cJSON_CreateObject();

  cJSON *basics = cJSON_GetObjectItem(user, "basics");
  if (basics) {
    cJSON *ku = cJSON_GetObjectItem(basics, "username");
    if (ku && cJSON_IsString(ku)) cJSON_AddStringToObject(profile, "username", ku->valuestring);
  }
  cJSON *pd = cJSON_GetObjectItem(user, "profile");
  if (pd) {
    cJSON *fn = cJSON_GetObjectItem(pd, "full_name");
    cJSON *loc = cJSON_GetObjectItem(pd, "location");
    cJSON *bio = cJSON_GetObjectItem(pd, "bio");
    if (fn && cJSON_IsString(fn)) cJSON_AddStringToObject(profile, "display_name", fn->valuestring);
    if (loc && cJSON_IsString(loc)) cJSON_AddStringToObject(profile, "location", loc->valuestring);
    if (bio && cJSON_IsString(bio)) cJSON_AddStringToObject(profile, "bio", bio->valuestring);
  }
  cJSON *ps = cJSON_GetObjectItem(user, "proofs_summary");
  if (ps) {
    cJSON *all = cJSON_GetObjectItem(ps, "all");
    if (all && cJSON_IsArray(all)) {
      cJSON *vp = cJSON_CreateArray();
      int pc = cJSON_GetArraySize(all);
      for (int i = 0; i < pc; i++) {
        cJSON *proof = cJSON_GetArrayItem(all, i);
        cJSON *pt = cJSON_GetObjectItem(proof, "proof_type");
        cJSON *nt = cJSON_GetObjectItem(proof, "nametag");
        cJSON *stt = cJSON_GetObjectItem(proof, "state");
        if (pt && nt && stt && cJSON_IsNumber(stt) && stt->valueint == 1 &&
            cJSON_IsString(pt) && cJSON_IsString(nt)) {
          cJSON *v = cJSON_CreateObject();
          cJSON_AddStringToObject(v, "platform", pt->valuestring);
          cJSON_AddStringToObject(v, "username", nt->valuestring);
          cJSON_AddItemToArray(vp, v);
        }
      }
      if (cJSON_GetArraySize(vp) > 0) cJSON_AddItemToObject(profile, "verified_identities", vp);
      else cJSON_Delete(vp);
    }
  }
  char profile_url[256];
  snprintf(profile_url, sizeof profile_url, "https://keybase.io/%s", username);
  cJSON_AddStringToObject(profile, "profile_url", profile_url);
  cJSON_AddItemToObject(result, "profile", profile);
  cJSON_Delete(json);
  return result;
}

/* Emit ONE intel row for a single real, found profile. `result` is the object
 * returned by a query_* / check_platform_simple ({platform,found,profile}); its
 * "profile" object (real fetched data) becomes the body verbatim. link =
 * profile_url. Consumes (frees) `result`. Returns 1 if emitted. */
static int emit_profile(intel_sink *sink, const char *username, cJSON *result) {
  if (!result) return 0;
  cJSON *plat = cJSON_GetObjectItem(result, "platform");
  cJSON *prof = cJSON_GetObjectItem(result, "profile");
  const char *platform = (plat && cJSON_IsString(plat)) ? plat->valuestring : "?";

  /* body = this platform's real fetched profile JSON. */
  char *bj = prof ? cJSON_PrintUnformatted(prof) : NULL;

  const char *link = NULL;
  if (prof) {
    cJSON *u = cJSON_GetObjectItem(prof, "profile_url");
    if (u && cJSON_IsString(u)) link = u->valuestring;
  }

  cJSON *props = cJSON_CreateObject();
  cJSON_AddStringToObject(props, "service", "SOCIAL_INTEL");
  cJSON_AddStringToObject(props, "entity", username);
  cJSON_AddStringToObject(props, "platform", platform);
  cJSON_AddBoolToObject(props, "found", 1);
  cJSON_AddBoolToObject(props, "success", 1);
  char *pj = cJSON_PrintUnformatted(props);

  char rk[300];
  snprintf(rk, sizeof rk, "profile:%s:%s", platform, username);
  char title[320];
  snprintf(title, sizeof title, "%s: @%s", platform, username);
  char summary[256];
  snprintf(summary, sizeof summary, "%s profile found for %s", platform, username);

  intel_item it = {0};
  it.remote_key      = rk;
  it.title           = title;
  it.body            = bj ? bj : "{}";
  it.summary         = summary;
  it.link            = link;
  it.record_type     = "osint_service_result";
  it.properties_json = pj;
  it.tags_json       = "[\"osint-search\",\"SOCIAL_INTEL\"]";
  int rc = sink->emit(sink, &it);

  if (bj) free(bj);
  free(pj);
  cJSON_Delete(props);
  cJSON_Delete(result);
  return rc >= 0 ? 1 : 0;
}

int jo_social_intel_run(const source_ctx *ctx, intel_sink *sink) {
  const char *username = ctx->entity;
  if (!username || !*username) return -1;
  if (!is_valid_username(username)) return -1;   /* upstream returns NULL */

  /* PER-RECORD EMIT: one row per platform where a real profile was found.
   * No aggregate / presence_level / assessment row. None found → emit nothing. */
  int n = 0, gh_rc = 0, rd_rc = 0, kb_rc = 0;
  jo_failset fs;
  jo_failset_init(&fs);
  n += emit_profile(sink, username, query_github(ctx->http, username, &fs, &gh_rc));
  n += emit_profile(sink, username, query_reddit(ctx->http, username, &fs, &rd_rc));
  n += emit_profile(sink, username, query_keybase(ctx->http, username, &fs, &kb_rc));

  /* AUDIT 2026-12-07 (docs/osintsaas-port-audit-2026-12-07.tsv). The rest of
   * PLATFORMS[] went through check_platform_simple(): "a page over 1,000
   * bytes is a profile". A login wall, a cookie banner or a soft-404 page is
   * over 1,000 bytes, so a handle that exists nowhere was "found" on every
   * site that serves one — the false-presence class OSINTsaas's audit names
   * for its own social lookups (§0g). All fourteen of those sites are in the
   * Sherlock table SOCIAL_USERNAME also runs (username_osint_platforms.inc),
   * whose check asks a control handle and keeps a hit only when the site
   * answers it differently. One reading per site, the better one: the shallow
   * loop and its table are gone. The three API lookups above are kept — they read the
   * platform's own user API, not a page size. */
  /* A refused lookup (GitHub, Reddit, Keybase) is said in-band (one
   * collector-fetch-failure row), whatever the others stored; nothing stored
   * and something refused: -1, never "no
   * profiles" (jo_acc in the hosts counts the failure). */
  jo_failset_flush(&fs, sink, "SOCIAL_USERNAME", "user-apis", n > 0 ? n : -1);
  if ((gh_rc < 0 || rd_rc < 0 || kb_rc < 0) && n == 0) return -1;
  return n;   /* emitted count: jo_acc in SOCIAL_USERNAME counts hits, not 0 */
}

/* Fused into SOCIAL_USERNAME (social_username.c) — no standalone registration.
 * Entry point exposed via social_fuse.h as jo_social_intel_run. */
