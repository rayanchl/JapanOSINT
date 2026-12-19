/* collectors/osint/sources/username_osint.c
 * OSINT service — port of OSINTsaas osint_tools/username_osint.c
 * (username_checker_service → handle_sherlock_search). Canonical SERVICE =
 * SHERLOCK_SEARCH — the FIRST registry name bound to handle_sherlock_search
 * (osint_dispatcher.c:149 {SERVICE_SHERLOCK_SEARCH, handle_sherlock_search,
 * "SHERLOCK_SEARCH", true}; WHATSMYNAME_SEARCH / USERNAME_CHECKER alias the
 * same handler/fn, so SHERLOCK_SEARCH is the dedup id). On-demand (interval 0);
 * ctx->entity = a username. No key. Probes the 495-entry platform table.
 *
 * SOFT-404 DIFFERENTIAL DETECTION: ~98% of the table uses `status_code`==200
 * detection, but many sites (Twitter, Instagram, Facebook, LinkedIn, …) return
 * HTTP 200 for ANY username — including ones that don't exist — especially
 * unauthenticated. Trusting status==200 alone yielded ~40% false positives. So
 * for a status_code==200 platform whose target returns 200, we issue a second
 * probe with a known-nonexistent CONTROL username; the hit is kept ONLY if the
 * control does NOT also return 200 (i.e. the site actually distinguishes real
 * users). message_check/response_text/regex checks additionally require a
 * 2xx page so 3xx/404/5xx bodies can't register as hits.
 *
 * THE TEXT CHECKS GET THE SAME CONTROL (audit 2026-12-12). For a
 * response_text/message_check row "found" is the ABSENCE of the site's
 * not-found phrase, so any 200 page that is not the site's own not-found page
 * (a consent page, a login page, an interstitial no marker list names, a
 * redesigned site) read as a profile. A candidate hit is now kept only when
 * the control handle's page, fetched the same way, DOES show the not-found
 * phrase (or, for found_text/regex rows, does NOT show the profile marker):
 * the site has just demonstrated to us that it tells the two apart. Anything
 * else is inconclusive and stores nothing. See control_confirms().
 *
 * CONCURRENCY: a fixed worker pool fans the table across threads (each worker
 * owns its own http_client), turning a ~5-minute sequential scan into seconds.
 * sink->emit() is serialized under a mutex.
 *
 * PER-RECORD EMIT: emits ONE osint_service_result row per CONFIRMED-FOUND
 * profile (keyed "profile:<profile_url>"), carrying
 * platform/url/http_status/response_time_ms with link = the profile URL. No
 * confirmed hits → emits nothing (honest empty — no seeded rows). */
#include "source.h"
#include "social_fuse.h"
#include "third_party/cJSON.h"
#include "core/httpclient.h"
#include "lib/jocore.h"   /* jo_uri_encode_buf */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <regex.h>
#include <time.h>
#include <pthread.h>

typedef struct {
  const char *name;
  const char *url_template;
  const char *check_type;        /* status_code|response_text|message_check|regex_check|found_text */
  int   expected_status;         /* status_code */
  const char *needle;            /* response_text/message_check NOT-FOUND text or regex */
  const char *category;
  int   enabled;
} platform_t;

static const platform_t PLATFORMS[] = {
#include "username_osint_platforms.inc"
};

/* Per-probe timeout. Lower than the old 12s so a few slow sites can't stall a
 * worker; with the pool this bounds total wall-clock to seconds. */
#define PROBE_TIMEOUT_MS 8000
#define NUM_WORKERS 12

/* Build the soft-404 control username: a same-length, same-charset transform of
 * the target (rot13 letters, +5 mod 10 digits) so site-side length/format
 * validation treats it identically — isolating the "does THIS handle exist"
 * signal from "is this a well-formed handle". The transformed string is almost
 * certainly nonexistent. */
static void make_control(char *dst, size_t cap, const char *user) {
  size_t i = 0;
  for (; user[i] && i + 1 < cap; i++) {
    unsigned char c = (unsigned char)user[i];
    if (c >= 'a' && c <= 'z')      dst[i] = 'a' + (c - 'a' + 13) % 26;
    else if (c >= 'A' && c <= 'Z') dst[i] = 'A' + (c - 'A' + 13) % 26;
    else if (c >= '0' && c <= '9') dst[i] = '0' + (c - '0' + 5) % 10;
    else                            dst[i] = c;
  }
  dst[i] = 0;
  /* Guard: if the transform is a no-op (e.g. all punctuation), nudge it so it
   * differs from the real handle. */
  if (strcmp(dst, user) == 0 && i + 1 < cap) { dst[i] = 'q'; dst[i + 1] = 0; }
}

static void fill_url(char *dst, size_t cap, const char *tmpl, const char *raw_user) {
  /* The handle goes into a URL path or host label: percent-encode it, so a
   * '/', '?', '#' or space in the entity cannot re-point the request. */
  char user[768];
  jo_uri_encode_buf(raw_user, user, sizeof user);
  const char *ph = strstr(tmpl, "{}");
  if (ph) {
    size_t pre = (size_t)(ph - tmpl);
    if (pre >= cap) pre = cap - 1;
    memcpy(dst, tmpl, pre);
    dst[pre] = 0;
    strncat(dst, user, cap - strlen(dst) - 1);
    strncat(dst, ph + 2, cap - strlen(dst) - 1);
  } else {
    strncpy(dst, tmpl, cap - 1);
    dst[cap - 1] = 0;
  }
}

/* Emit one intel row for a single confirmed-found profile. Returns 1 if emitted. */
static int emit_profile(intel_sink *sink, const char *user,
                        const platform_t *p, const char *url,
                        long status, double ms) {
  /* Per-record body: the actual platform hit. */
  cJSON *data = cJSON_CreateObject();
  cJSON_AddStringToObject(data, "platform", p->name);
  cJSON_AddStringToObject(data, "category", p->category);
  cJSON_AddStringToObject(data, "profile_url", url);
  cJSON_AddNumberToObject(data, "http_status", (double)status);
  cJSON_AddNumberToObject(data, "response_time_ms", ms);
  cJSON_AddStringToObject(data, "username", user);
  char *bj = cJSON_PrintUnformatted(data);

  cJSON *props = cJSON_CreateObject();
  cJSON_AddStringToObject(props, "service", "SHERLOCK_SEARCH");
  cJSON_AddStringToObject(props, "entity", user);
  cJSON_AddStringToObject(props, "platform", p->name);
  cJSON_AddStringToObject(props, "category", p->category);
  char *pj = cJSON_PrintUnformatted(props);

  /* Stable per-profile key = the profile URL: platform names repeat in the
   * table (Venmo, Imgur) and a name-based key collapsed their hits
   * (UID-COLLISION, measured 2026-12-13). */
  char rk[1100]; snprintf(rk, sizeof rk, "profile:%s", url);
  char title[400]; snprintf(title, sizeof title, "%s: %s", p->name, user);
  char summary[400]; snprintf(summary, sizeof summary, "%s on %s", user, p->name);

  intel_item it = {0};
  it.remote_key      = rk;
  it.title           = title;
  it.body            = bj;
  it.summary         = summary;
  it.link            = url;
  it.record_type     = "osint_service_result";
  it.properties_json = pj;
  it.tags_json       = "[\"osint-search\",\"SHERLOCK_SEARCH\"]";
  int rc = sink->emit(sink, &it);

  free(bj); free(pj);
  cJSON_Delete(data); cJSON_Delete(props);
  return rc >= 0 ? 1 : 0;
}

/* A login wall or a bot wall is not a profile (2026-12-09). The redirects
 * are followed, so a profile URL a site answers with "log in first" comes
 * back as a 200 login page — www.facebook.com/<anything> 302s to
 * /login/?next=… for a real handle and an impossible one alike — and a
 * "NOT-FOUND text absent" check reads that page as a hit. These markers are
 * the walls' own, never profile content. Pinned with recorded pages by
 * tests/unit/test_username_osint.c. */
static int page_is_wall(const char *body) {
  static const char *const WALL[] = {
    "<title>Log into Facebook", "<title>Log in to Facebook", "id=\"login_form\"",
    "<title>Login \xe2\x80\xa2 Instagram", "<title>Just a moment...",
    "cf_chl_opt", "<title>Attention Required! | Cloudflare",
    "<title>DDoS-Guard", "px-captcha", NULL };
  if (!body) return 0;
  for (int i = 0; WALL[i]; i++) if (strstr(body, WALL[i])) return 1;
  return 0;
}

/* The verdict on one fetched page, separate from the fetch so recorded pages
 * can be judged offline. `found_text` is the one check where the needle is a
 * marker of a REAL profile (found = present); `response_text` and
 * `message_check` name the NOT-FOUND text (found = absent). Telegram was
 * listed as response_text with `tgme_page_title` — the element only a real
 * profile has — so every handle that does not exist was a hit. */
static int judge_page(const platform_t *p, long status, const char *body) {
  /* 2xx only: an unfollowed 3xx's body is a redirect stub, and "the not-found
   * phrase is absent from it" says nothing about the handle. */
  int ok_page = (status >= 200 && status < 300 && body && body[0]);
  if (!ok_page || page_is_wall(body)) return 0;
  if (strcmp(p->check_type, "found_text") == 0)
    return (p->needle && *p->needle) ? strstr(body, p->needle) != NULL : 0;
  if (strcmp(p->check_type, "response_text") == 0 ||
      strcmp(p->check_type, "message_check") == 0)
    return (p->needle && *p->needle) ? strstr(body, p->needle) == NULL : 0;
  if (strcmp(p->check_type, "regex_check") == 0) {
    regex_t re;
    int found = 0;
    if (p->needle && regcomp(&re, p->needle, REG_EXTENDED) == 0) {
      found = (regexec(&re, body, 0, NULL, 0) == 0);
      regfree(&re);
    }
    return found;
  }
  return 0;
}

/* Does the CONTROL handle's page show that this site, answering us now, tells
 * a missing user from a real one? Asked only after judge_page() called the
 * target a hit. 1 = yes, keep the hit; 0 = inconclusive, store nothing.
 *   response_text / message_check: the control page must carry the site's
 *     not-found phrase (whatever its status: many sites say it on a 404).
 *     A control page without it means the phrase's absence on the target
 *     proves nothing: a wall, a consent page, or a site that changed.
 *   found_text / regex_check: the control page must have been answered
 *     (2xx or 404/410) and must NOT show the profile marker.
 * A transport failure, a wall, a 403/429/5xx control is inconclusive. */
static int control_confirms(const platform_t *p, int chc, long cstatus, const char *cbody) {
  if (chc != 0 || !cbody || !cbody[0]) return 0;
  if (page_is_wall(cbody)) return 0;
  if (cstatus == 403 || cstatus == 429 || cstatus >= 500 || cstatus < 200) return 0;
  if (strcmp(p->check_type, "response_text") == 0 ||
      strcmp(p->check_type, "message_check") == 0)
    return (p->needle && *p->needle) ? strstr(cbody, p->needle) != NULL : 0;
  if (!((cstatus >= 200 && cstatus < 300) || cstatus == 404 || cstatus == 410)) return 0;
  /* the marker checks: the same verdict function must say "no profile" */
  return !judge_page(p, 200, cbody);
}

/* Probe one platform for `user` using worker-private http_client `h`.
 * Returns 1 if the username is confirmed present, 0 otherwise. On a hit,
 * fills `url` (caller-owned, urlcap bytes) and *out_status / *out_ms. */
static int detect_platform(http_client *h, const platform_t *p, const char *user,
                           char *url, size_t urlcap, long *out_status, double *out_ms) {
  fill_url(url, urlcap, p->url_template, user);

  struct timespec t0, t1;
  clock_gettime(CLOCK_MONOTONIC, &t0);
  http_response hr = {0};
  int hc = http_request(h, "GET", url, NULL, NULL, 0, PROBE_TIMEOUT_MS, 0, &hr);
  clock_gettime(CLOCK_MONOTONIC, &t1);
  *out_ms = (t1.tv_sec - t0.tv_sec) * 1000.0 + (t1.tv_nsec - t0.tv_nsec) / 1e6;

  if (hc != 0 || !hr.body) { *out_status = hr.status; http_response_free(&hr); return 0; }
  long status = hr.status;
  *out_status = status;
  int found = 0;

  if (strcmp(p->check_type, "status_code") == 0) {
    if (status == p->expected_status && !page_is_wall(hr.body)) {
      if (p->expected_status == 200) {
        /* Differential soft-404 guard: a site that returns 200 for a
         * known-nonexistent control username can't distinguish users, so a
         * 200 here is meaningless. Keep the hit only if the control differs. */
        char control[256]; make_control(control, sizeof control, user);
        char curl[1024];
        fill_url(curl, sizeof curl, p->url_template, control);
        http_response cr = {0};
        int chc = http_request(h, "GET", curl, NULL, NULL, 0, PROBE_TIMEOUT_MS, 0, &cr);
        long cstatus = (chc == 0) ? cr.status : 0;
        http_response_free(&cr);
        /* Keep the hit only if the control got a CLEAN NEGATIVE — a redirect or
         * client error that means "no such user" (3xx/4xx). A control that also
         * returns 200 (soft-404), or that was throttled / blocked / errored
         * (429, 0/transport, 5xx, 403), is inconclusive → suppress. */
        found = (cstatus >= 300 && cstatus < 500 && cstatus != 429 && cstatus != 403);
      } else {
        found = 1; /* a specific non-200 expected status is already discriminating */
      }
    }
  } else {
    found = judge_page(p, status, hr.body);
    if (found) {
      char control[256]; make_control(control, sizeof control, user);
      char curl[1024];
      fill_url(curl, sizeof curl, p->url_template, control);
      http_response cr = {0};
      int chc = http_request(h, "GET", curl, NULL, NULL, 0, PROBE_TIMEOUT_MS, 0, &cr);
      found = control_confirms(p, chc, cr.status, cr.body);
      http_response_free(&cr);
    }
  }

  http_response_free(&hr);
  return found;
}

/* Shared work-queue + emit guard for the worker pool. */
typedef struct {
  const int *idx;            /* indices into PLATFORMS[] of enabled rows */
  int n;
  int next;                  /* protected by mu */
  pthread_mutex_t mu;        /* guards `next` and sink->emit */
  const char *user;
  intel_sink *sink;
  volatile int *cancel;
  http_client *http;         /* the run's client; workers absorb into it */
  int emitted;               /* protected by mu */
} work_t;

static void *worker(void *arg) {
  work_t *w = (work_t *)arg;
  http_client *h = http_client_new();
  if (!h) return NULL;

  for (;;) {
    if (w->cancel && *w->cancel) break;
    pthread_mutex_lock(&w->mu);
    int i = (w->next < w->n) ? w->next++ : -1;
    pthread_mutex_unlock(&w->mu);
    if (i < 0) break;

    const platform_t *p = &PLATFORMS[w->idx[i]];
    char url[1024]; long status = 0; double ms = 0;
    if (detect_platform(h, p, w->user, url, sizeof url, &status, &ms)) {
      pthread_mutex_lock(&w->mu);
      if (emit_profile(w->sink, w->user, p, url, status, ms)) w->emitted++;
      pthread_mutex_unlock(&w->mu);
    }
  }

  /* Fold this worker's requests into the run's client, so the run line and
   * the fetch-failure disclosure count them (http_client_absorb). */
  pthread_mutex_lock(&w->mu);
  http_client_absorb(w->http, h);
  pthread_mutex_unlock(&w->mu);
  http_client_free(h);
  return NULL;
}

int jo_sherlock_run(const source_ctx *ctx, intel_sink *sink) {
  const char *user = ctx->entity;
  if (!user || !*user) return -1;

  int total = (int)(sizeof PLATFORMS / sizeof PLATFORMS[0]);
  int idx[sizeof PLATFORMS / sizeof PLATFORMS[0]];
  int n = 0;
  for (int i = 0; i < total; i++) if (PLATFORMS[i].enabled) idx[n++] = i;
  if (n == 0) return 0;

  work_t w = { .idx = idx, .n = n, .next = 0, .user = user,
               .sink = sink, .cancel = ctx->cancel,
               .http = ctx->http };
  pthread_mutex_init(&w.mu, NULL);

  int nt = NUM_WORKERS < n ? NUM_WORKERS : n;
  pthread_t th[NUM_WORKERS];
  int spawned = 0;
  for (int i = 0; i < nt; i++)
    if (pthread_create(&th[i], NULL, worker, &w) == 0) spawned++;

  if (spawned == 0) {
    /* Fallback: run inline on this thread if no worker could start. */
    worker(&w);
  } else {
    for (int i = 0; i < spawned; i++) pthread_join(th[i], NULL);
  }

  int emitted = w.emitted;
  pthread_mutex_destroy(&w.mu);
  /* Emitted count: jo_acc in SOCIAL_USERNAME counts this leg's hits (a 0 here
   * made a run with Sherlock profiles and one failed leg look like a failure). */
  return emitted;
}

/* Fused into SOCIAL_USERNAME — exposed via social_fuse.h as jo_sherlock_run. */
