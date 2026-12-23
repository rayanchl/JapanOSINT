/* collectors/osint/sources/social_platforms.c — per-platform profile lookups,
 * ported from OSINTsaas social_intel.c / social_scanner.c onto the JapanOSINT
 * source ABI. Pivots on a username/handle.
 *
 *   REDDIT_LOOKUP    — Reddit public profile JSON (free)
 *   TWITTER_LOOKUP   — X/Twitter API v2 (requires TWITTER_BEARER_TOKEN)
 *   FACEBOOK_LOOKUP  — Graph API (requires FACEBOOK_ACCESS_TOKEN)
 *   INSTAGRAM_LOOKUP — web profile endpoint (best-effort; often gated)
 *   LINKEDIN_LOOKUP  — no lawful public API → honest-empty
 *
 * Real data only. Each leg returns its count, 0 for the platform's own "no
 * such user" (a 404 whose body is the API's JSON answer, or X's 200 with no
 * `data`), and -1 when the platform refused or broke (401/403/429/5xx, a 404
 * HTML page, a login wall, an unparseable body): a refusal is never "no
 * profile" (rule 1), and every refusal is named in one in-band
 * collector-fetch-failure row (jo_failset). A missing token files a
 * needs-credential note (jo_needs_credential) instead of a silent 0. */
#include "lib/jocore.h"
#include "source.h"
#include "_credential_notice.inc"
#include "social_fuse.h"
#include "_partial_failure.inc"
#include "core/httpclient.h"
#include "third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

static const char *handle(const char *e) {           /* strip a leading @ */
  return (e && e[0] == '@') ? e + 1 : e;
}

/* Is this 404 the platform's own "no such user"? Only when its body is the
 * API's JSON answer (Reddit: {"message":"Not Found","error":404}). A 404
 * HTML page says nothing about the handle: measured 2026-12-23,
 * i.instagram.com/api/v1/users/web_profile_info/ answers 404 with its
 * "Page Not Found" HTML page for nasa and instagram exactly as for an
 * impossible name, so reading the status alone called every real account
 * "no such user" (rule 1: discriminate on body words, never status). */
static int sp_404_is_no_user(long status, const char *body) {
  if (status != 404 || !body) return 0;
  cJSON *j = cJSON_Parse(body);
  int ok = j && cJSON_IsObject(j);
  cJSON_Delete(j);
  return ok;
}

/* The verdict on a non-200 (or bodiless) answer: 0 for the platform's own
 * "no such user", else -1 with the refusal recorded in `fs` for the in-band
 * notice. Frees `hr`. */
static int sp_not_200(jo_failset *fs, const char *url, int hc, http_response *hr) {
  int nouser = hc == 0 && sp_404_is_no_user(hr->status, hr->body);
  long st = hr->status;
  http_response_free(hr);
  if (nouser) { jo_failset_note(fs, url, 1, 0, NULL); return 0; }
  jo_failset_note(fs, url, 0, st > 0 ? st : FEED_ST_TRANSPORT,
                  st == 404 ? "404 page that is not the API's own no-such-user answer" : NULL);
  return -1;
}

static int emit(intel_sink *sink, const char *entity, const char *service,
                const char *tags, const char *src, cJSON *data, const char *link) {
  char *bj = cJSON_PrintUnformatted(data);
  cJSON *props = cJSON_CreateObject();
  cJSON_AddStringToObject(props, "service", service);
  cJSON_AddStringToObject(props, "entity", entity);
  char *pj = cJSON_PrintUnformatted(props);
  char rk[256], title[256];
  snprintf(rk, sizeof rk, "social:%s:%s", service, entity);
  snprintf(title, sizeof title, "%s — %s", service, entity);
  intel_item it = {0};
  it.remote_key = rk; it.title = title; it.body = bj; it.summary = src;
  it.link = link; it.record_type = "osint_service_result";
  it.properties_json = pj; it.tags_json = tags;
  int rc = sink->emit(sink, &it);
  free(bj); free(pj); cJSON_Delete(props);
  return rc >= 0 ? 1 : 0;
}

/* ── REDDIT (free public JSON) ──────────────────────────────────────────── */
static int reddit_run(const source_ctx *ctx, intel_sink *sink, jo_failset *fs) {
  const char *u = handle(ctx->entity);
  if (!u || !*u) return 0;
  char url[256]; snprintf(url, sizeof url, "https://www.reddit.com/user/%s/about.json", u);
  http_response hr = {0};
  int hc = http_request(ctx->http, "GET", url, NULL, NULL, 0, 12000, 1, &hr);
  if (hc != 0 || hr.status != 200 || !hr.body)
    return sp_not_200(fs, url, hc, &hr);     /* JSON 404: no such Reddit user */
  cJSON *j = cJSON_Parse(hr.body); http_response_free(&hr);
  cJSON *d = j ? cJSON_GetObjectItem(j, "data") : NULL;
  if (!d) {
    cJSON_Delete(j);
    jo_failset_note(fs, url, 0, FEED_ST_UNPARSED, "200 without the about.json `data` object");
    return -1;
  }
  jo_failset_note(fs, url, 1, 0, NULL);
  cJSON *out = cJSON_CreateObject();
  cJSON_AddStringToObject(out, "source", "reddit.com");
  cJSON_AddStringToObject(out, "username", u);
  const char *keepS[] = {"name", "id", NULL};
  for (int i = 0; keepS[i]; i++) { const char *v = jo_str(d, keepS[i]); if (v) cJSON_AddStringToObject(out, keepS[i], v); }
  cJSON *tk = cJSON_GetObjectItem(d, "total_karma");
  if (tk && cJSON_IsNumber(tk)) cJSON_AddNumberToObject(out, "total_karma", tk->valuedouble);
  cJSON *cu = cJSON_GetObjectItem(d, "created_utc");
  if (cu && cJSON_IsNumber(cu)) cJSON_AddNumberToObject(out, "created_utc", cu->valuedouble);
  cJSON *sr = cJSON_GetObjectItem(d, "subreddit");
  if (sr) { const char *desc = jo_str(sr, "public_description"); if (desc && *desc) cJSON_AddStringToObject(out, "bio", desc); }
  char link[256]; snprintf(link, sizeof link, "https://www.reddit.com/user/%s", u);
  int r = emit(sink, ctx->entity, "REDDIT_LOOKUP", "[\"osint-search\",\"REDDIT_LOOKUP\"]",
               "reddit.com", out, link);
  cJSON_Delete(out); cJSON_Delete(j);
  return r;
}

/* ── TWITTER / X (API v2, key-gated) ────────────────────────────────────── */
static int twitter_run(const source_ctx *ctx, intel_sink *sink, jo_failset *fs) {
  const char *u = handle(ctx->entity);
  if (!u || !*u) return 0;
  const char *tok = jo_getenv("TWITTER_BEARER_TOKEN");
  if (!tok || !*tok)
    return jo_needs_credential(sink, "TWITTER_LOOKUP", "X/Twitter API v2",
                               (const char *[]){ "TWITTER_BEARER_TOKEN", NULL },
                               "https://api.twitter.com/2/users/by/username/", NULL);
  char url[320];
  snprintf(url, sizeof url,
    "https://api.twitter.com/2/users/by/username/%s?user.fields=description,public_metrics,created_at,location,verified", u);
  char auth[320]; snprintf(auth, sizeof auth, "Authorization: Bearer %s", tok);
  const char *headers[] = { auth, NULL };
  http_response hr = {0};
  int hc = http_request(ctx->http, "GET", url, headers, NULL, 0, 12000, 1, &hr);
  if (hc != 0 || hr.status != 200 || !hr.body)
    return sp_not_200(fs, url, hc, &hr);
  cJSON *j = cJSON_Parse(hr.body); http_response_free(&hr);
  if (!j) { jo_failset_note(fs, url, 0, FEED_ST_UNPARSED, NULL); return -1; }
  cJSON *d = cJSON_GetObjectItem(j, "data");
  /* X answers an unknown user with 200 {"errors":[{"title":"Not Found Error"}]}:
   * that is "no such user"; any other shape without data is a failure. */
  if (!d) {
    const cJSON *er = cJSON_GetArrayItem(cJSON_GetObjectItem(j, "errors"), 0);
    const char *et = er ? jo_str(er, "title") : NULL;
    int notfound = et && strstr(et, "Not Found") != NULL;
    cJSON_Delete(j);
    jo_failset_note(fs, url, notfound, FEED_ST_UNPARSED, "200 without `data` or a Not Found error");
    return notfound ? 0 : -1;
  }
  jo_failset_note(fs, url, 1, 0, NULL);
  cJSON_AddStringToObject(d, "source", "api.twitter.com");
  char link[256]; snprintf(link, sizeof link, "https://x.com/%s", u);
  int r = emit(sink, ctx->entity, "TWITTER_LOOKUP", "[\"osint-search\",\"TWITTER_LOOKUP\"]",
               "x.com", d, link);
  cJSON_Delete(j);
  return r;
}

/* ── FACEBOOK (Graph API, key-gated) ────────────────────────────────────── */
static int facebook_run(const source_ctx *ctx, intel_sink *sink, jo_failset *fs) {
  const char *u = handle(ctx->entity);
  if (!u || !*u) return 0;
  const char *tok = jo_getenv("FACEBOOK_ACCESS_TOKEN");
  if (!tok || !*tok)
    return jo_needs_credential(sink, "FACEBOOK_LOOKUP", "Facebook Graph API",
                               (const char *[]){ "FACEBOOK_ACCESS_TOKEN", NULL },
                               "https://graph.facebook.com/", NULL);
  char url[400];
  snprintf(url, sizeof url, "https://graph.facebook.com/v19.0/%s?fields=name,about,link&access_token=%s", u, tok);
  http_response hr = {0};
  int hc = http_request(ctx->http, "GET", url, NULL, NULL, 0, 12000, 1, &hr);
  if (hc != 0 || hr.status != 200 || !hr.body)
    /* Graph answers errors as 4xx with an error object; an unknown object is
     * code 803 at HTTP 404 (JSON). Everything else is a refusal. The url
     * carries the token: jo_failset_note keeps scheme://host/path only. */
    return sp_not_200(fs, url, hc, &hr);
  cJSON *j = cJSON_Parse(hr.body); http_response_free(&hr);
  if (!j || cJSON_GetObjectItem(j, "error")) {
    if (j) cJSON_Delete(j);
    jo_failset_note(fs, url, 0, FEED_ST_UNPARSED, "200 carrying a Graph `error` object");
    return -1;
  }
  jo_failset_note(fs, url, 1, 0, NULL);
  cJSON_AddStringToObject(j, "source", "graph.facebook.com");
  int r = emit(sink, ctx->entity, "FACEBOOK_LOOKUP", "[\"osint-search\",\"FACEBOOK_LOOKUP\"]",
               "facebook.com", j, NULL);
  cJSON_Delete(j);
  return r;
}

/* ── INSTAGRAM (web profile endpoint, best-effort) ──────────────────────── */
static int instagram_run(const source_ctx *ctx, intel_sink *sink, jo_failset *fs) {
  const char *u = handle(ctx->entity);
  if (!u || !*u) return 0;
  char url[320];
  snprintf(url, sizeof url,
    "https://i.instagram.com/api/v1/users/web_profile_info/?username=%s", u);
  const char *headers[] = { "X-IG-App-ID: 936619743392459", NULL };
  http_response hr = {0};
  int hc = http_request(ctx->http, "GET", url, headers, NULL, 0, 12000, 1, &hr);
  if (hc != 0 || hr.status != 200 || !hr.body)
    /* 401/429 login wall, 404 HTML page for every name: not "no profile" */
    return sp_not_200(fs, url, hc, &hr);
  cJSON *j = cJSON_Parse(hr.body); http_response_free(&hr);
  cJSON *data = j ? cJSON_GetObjectItem(j, "data") : NULL;
  if (!data) {
    if (j) cJSON_Delete(j);
    jo_failset_note(fs, url, 0, FEED_ST_UNPARSED, "200 without the `data` object");
    return -1;
  }
  jo_failset_note(fs, url, 1, 0, NULL);
  cJSON *user = cJSON_GetObjectItem(data, "user");
  if (!user || cJSON_IsNull(user)) { cJSON_Delete(j); return 0; }  /* {"data":{"user":null}}: no such user */
  cJSON *out = cJSON_CreateObject();
  cJSON_AddStringToObject(out, "source", "instagram.com");
  cJSON_AddStringToObject(out, "username", u);
  const char *full = jo_str(user, "full_name"), *bio = jo_str(user, "biography");
  if (full && *full) cJSON_AddStringToObject(out, "full_name", full);
  if (bio && *bio) cJSON_AddStringToObject(out, "bio", bio);
  cJSON *ec = cJSON_GetObjectItem(user, "edge_followed_by");
  if (ec) { cJSON *cnt = cJSON_GetObjectItem(ec, "count"); if (cnt && cJSON_IsNumber(cnt)) cJSON_AddNumberToObject(out, "followers", cnt->valuedouble); }
  char link[256]; snprintf(link, sizeof link, "https://www.instagram.com/%s/", u);
  int r = emit(sink, ctx->entity, "INSTAGRAM_LOOKUP", "[\"osint-search\",\"INSTAGRAM_LOOKUP\"]",
               "instagram.com", out, link);
  cJSON_Delete(out); cJSON_Delete(j);
  return r;
}

/* ── LINKEDIN (no lawful public API → honest-empty) ─────────────────────── */
static int linkedin_run(const source_ctx *ctx, intel_sink *sink) {
  (void)ctx; (void)sink;
  return 0;   /* honest-empty: LinkedIn has no public profile API */
}

/* Fused into SOCIAL_USERNAME — the per-platform deep lookups no longer
 * register standalone services. Exposed via social_fuse.h: one pass runs every
 * platform for the handle, key-gated platforms honest-empty without their key. */
int jo_social_platforms_run(const source_ctx *ctx, intel_sink *sink) {
  int t = 0, failed = 0;
  jo_failset fs;
  jo_failset_init(&fs);
  jo_acc(reddit_run(ctx, sink, &fs), &t, &failed);
  jo_acc(twitter_run(ctx, sink, &fs), &t, &failed);
  jo_acc(facebook_run(ctx, sink, &fs), &t, &failed);
  jo_acc(instagram_run(ctx, sink, &fs), &t, &failed);
  jo_acc(linkedin_run(ctx, sink), &t, &failed);
  /* A refused platform is said in-band whether or not this leg stored
   * anything (2026-12-23). The scheduler's own disclosure fires only on a run
   * that left NOTHING behind, and a key-gated platform's needs-credential
   * notice is something: measured on an impossible name, the run returned -1
   * (Reddit 403) and the only row it stored was the Facebook credential
   * notice, so the refusal was told nowhere. With nothing stored here the
   * count is "not known" (-1): the other SOCIAL_USERNAME legs may store. */
  jo_failset_flush(&fs, sink, "SOCIAL_USERNAME", "platform-lookups", t > 0 ? t : -1);
  return (failed && t == 0) ? -1 : t;
}
