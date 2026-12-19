/* collectors/sources/conflict_acled.c
 * ACLED — Armed Conflict Location & Event Data: political violence and
 * protest events worldwide, each with coordinates, date, actors, event type
 * and fatalities, coded by ACLED researchers from reports.
 *
 * API (read 2026-12-09, acleddata.com/api-documentation):
 *   - account login, OAuth password grant:
 *       POST https://acleddata.com/oauth/token
 *       username=<email>&password=<pw>&grant_type=password&client_id=acled&scope=authenticated
 *     → {"access_token":…,"expires_in":86400,…}; the read sends
 *     "Authorization: Bearer <token>". Without a login the read answers 403
 *     {"message":"Access denied: authentication required."} (measured).
 *     ACLED_EMAIL + ACLED_PASSWORD unset → gated, nothing is sent.
 *   - read: https://acleddata.com/api/acled/read?_format=json
 *       &event_date=<from>|<to>&event_date_where=BETWEEN&limit=5000&cursor=0
 *     cursor paging (offset paging was deprecated on 2026-10-27 except for
 *     monadic exports): follow `next_cursor` until it is null.
 *
 * WINDOW. Each run asks the trailing ACLED_WINDOW_DAYS (default 30) of event
 * dates — ACLED revises recent weeks as reports come in, so re-reading a
 * month keeps those rows current; older rows stay stored. The window is
 * written into every record (`acled_window`), not left to a log.
 *
 * Every event is stored whole, as a Point at ACLED's latitude/longitude,
 * keyed by event_id_cnty. `geo_precision` (1 town … 3 region) is kept.
 *
 * Licence: ACLED terms of use — attribution "ACLED, acleddata.com". */
#include "lib/jocore.h"
#include "source.h"
#include "lib/geojson.h"
#include "lib/joenv.h"
#include "third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "_credential_notice.inc"

#define ACLED_ID    "acled-events"
#define ACLED_TOKEN "https://acleddata.com/oauth/token"
#define ACLED_READ  "https://acleddata.com/api/acled/read"
#define ACLED_LIMIT 5000
#define ACLED_PAGE_CEILING 200

static const char *const ACLED_ENV[] = { "ACLED_EMAIL", "ACLED_PASSWORD", NULL };

/* OAuth password grant → malloc'd access token, or NULL. */
static char *acled_login(const source_ctx *ctx, const char *email, const char *pw) {
  char e1[512], e2[512];
  jo_urlencode_buf(email, e1, sizeof e1);
  jo_urlencode_buf(pw, e2, sizeof e2);
  char body[1200];
  snprintf(body, sizeof body,
           "username=%s&password=%s&grant_type=password&client_id=acled&scope=authenticated",
           e1, e2);
  const char *hdrs[] = { "Content-Type: application/x-www-form-urlencoded",
                         "Accept: application/json", NULL };
  http_response r = {0};
  int rc = http_request(ctx->http, "POST", ACLED_TOKEN, hdrs, body, strlen(body),
                        30000, 0, &r);
  char *tok = NULL;
  if (rc == 0 && r.status == 200 && r.body) {
    cJSON *d = cJSON_Parse(r.body);
    const char *t = d ? jo_sv(d, "access_token") : NULL;
    if (t && t[0]) tok = strdup(t);
    cJSON_Delete(d);
  }
  if (!tok) fprintf(stderr, "[" ACLED_ID "] login refused (status %ld)\n", r.status);
  http_response_free(&r);
  return tok;
}

static int acled_emit(intel_sink *sink, cJSON *rows, const char *window) {
  cJSON *feats = cJSON_CreateArray();
  cJSON *e;
  cJSON_ArrayForEach(e, rows) {
    const char *la = jo_sv(e, "latitude"), *lo = jo_sv(e, "longitude");
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "type", "Feature");
    char *ea = NULL, *eo = NULL;
    double lat = la ? strtod(la, &ea) : 0, lon = lo ? strtod(lo, &eo) : 0;
    if (la && lo && ea != la && eo != lo) {
      cJSON *g = cJSON_AddObjectToObject(f, "geometry");
      cJSON_AddStringToObject(g, "type", "Point");
      cJSON *c = cJSON_AddArrayToObject(g, "coordinates");
      cJSON_AddItemToArray(c, cJSON_CreateNumber(lon));
      cJSON_AddItemToArray(c, cJSON_CreateNumber(lat));
    } else {
      cJSON_AddNullToObject(f, "geometry");
    }
    cJSON *p = cJSON_Duplicate(e, 1);
    const char *id = jo_sv(e, "event_id_cnty");
    if (id) {
      char uid[160];
      snprintf(uid, sizeof uid, "acled|%s", id);
      cJSON_AddStringToObject(p, "uid", uid);
    }
    const char *et = jo_sv(e, "event_type"), *loc = jo_sv(e, "location");
    const char *cty = jo_sv(e, "country"), *a1 = jo_sv(e, "actor1");
    char title[512];
    snprintf(title, sizeof title, "%s%s%s, %s%s%s", et ? et : "Event",
             a1 ? ": " : "", a1 ? a1 : "", loc ? loc : "", cty ? ", " : "", cty ? cty : "");
    cJSON_AddStringToObject(p, "title", title);
    const char *d = jo_sv(e, "event_date");
    if (d && strlen(d) >= 10) {
      char pub[32];
      snprintf(pub, sizeof pub, "%.10sT00:00:00Z", d);
      cJSON_AddStringToObject(p, "published_at", pub);
    }
    cJSON_AddStringToObject(p, "record_type", "conflict-event");
    cJSON_AddStringToObject(p, "dataset", "ACLED");
    /* ACLED codes its own geo_precision (1 town, 2 near a town, 3 region);
     * a row without one says so rather than looking exact. */
    if (!cJSON_GetObjectItem(p, "geo_precision")) cJSON_AddNullToObject(p, "geo_precision");
    cJSON_AddStringToObject(p, "acled_window", window);
    cJSON_AddStringToObject(p, "link", "https://acleddata.com/");
    cJSON_AddStringToObject(p, "attribution", "ACLED, acleddata.com");
    cJSON_AddItemToObject(f, "properties", p);
    cJSON_AddItemToArray(feats, f);
  }
  int n = geojson_emit_features(sink, ACLED_ID, feats);
  cJSON_Delete(feats);
  return n;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  const char *email = jo_env("ACLED_EMAIL"), *pw = jo_env("ACLED_PASSWORD");
  if (!email || !pw)
    return jo_needs_credential(sink, ACLED_ID, "ACLED API", ACLED_ENV, ACLED_READ,
                               "a myACLED account (email + password, OAuth password grant)");
  char *tok = acled_login(ctx, email, pw);
  if (!tok) return -1;
  int days = jo_env_int("ACLED_WINDOW_DAYS", 30, 1, 3650);
  time_t now = time(NULL), from = now - (time_t)days * 86400;
  char d0[32], d1[32], window[80];
  jo_iso_fmt(from, -1, d0, sizeof d0);
  jo_iso_fmt(now, -1, d1, sizeof d1);
  d0[10] = 0; d1[10] = 0;
  snprintf(window, sizeof window, "%s..%s", d0, d1);

  char auth[4096];
  snprintf(auth, sizeof auth, "Authorization: Bearer %s", tok);
  free(tok);
  const char *hdrs[] = { auth, "Accept: application/json", NULL };
  char cursor[256] = "0";
  int emitted = 0, pages = 0, complete = 0;
  char url[768];
  while (pages < ACLED_PAGE_CEILING) {
    char ec[600];
    jo_urlencode_buf(cursor, ec, sizeof ec);
    snprintf(url, sizeof url, ACLED_READ "?_format=json&event_date=%s%%7C%s"
             "&event_date_where=BETWEEN&limit=%d&cursor=%s", d0, d1, ACLED_LIMIT, ec); /* exhaustive-ok: limit is the cursor page size; the walk follows next_cursor to null */
    char *body = jo_get_t(ctx, url, hdrs, ACLED_ID, 90000);
    cJSON *doc = body ? cJSON_Parse(body) : NULL;
    free(body);
    cJSON *data = doc ? cJSON_GetObjectItem(doc, "data") : NULL;
    if (!cJSON_IsArray(data)) {
      cJSON_Delete(doc);
      fprintf(stderr, "[" ACLED_ID "] page %d failed (status %ld)\n", pages, jo_last_status());
      if (pages == 0) return -1;
      jo_trunc_notice(sink, ACLED_ID, url, emitted, -1,
                      "a later page of the ACLED cursor walk failed",
                      "the next run re-reads the window from cursor 0");
      break;
    }
    pages++;
    int n = acled_emit(sink, data, window);
    if (n > 0) emitted += n;
    cJSON *nc = cJSON_GetObjectItem(doc, "next_cursor");
    if (!nc || cJSON_IsNull(nc) || n <= 0) { complete = 1; cJSON_Delete(doc); break; }
    if (cJSON_IsNumber(nc)) snprintf(cursor, sizeof cursor, "%.0f", nc->valuedouble);
    else if (cJSON_IsString(nc) && nc->valuestring[0]) snprintf(cursor, sizeof cursor, "%s", nc->valuestring);
    else { complete = 1; cJSON_Delete(doc); break; }
    cJSON_Delete(doc);
  }
  if (!complete && pages >= ACLED_PAGE_CEILING)
    jo_trunc_notice(sink, ACLED_ID, url, emitted, -1,
                    "the window has more pages than one run walks",
                    "lower ACLED_WINDOW_DAYS or raise ACLED_PAGE_CEILING");
  fprintf(stderr, "[" ACLED_ID "] window %s: emitted %d in %d pages\n", window, emitted, pages);
  return 0;
}

static const source_def conflict_acled_def = {
  .id = ACLED_ID, .collector = "intelligence",
  .name = "ACLED — political violence and protest events",
  .name_ja = "ACLED 政治的暴力・抗議イベント",
  .update_interval_sec = 86400, .run = run,
  .category = "defense", .type = "api", .url = ACLED_READ,
  .description = "ACLED's coded political-violence, protest and strategic-development events "
                 "worldwide for the trailing window (default 30 days): location with its "
                 "precision, date, actors, event and sub-event type, fatalities and the "
                 "report's notes. Needs ACLED_EMAIL and ACLED_PASSWORD (a myACLED account).",
  .license = "ACLED terms of use; attribution \"ACLED, acleddata.com\".",
  .free_tier = 1,
};
REGISTER_SOURCE(conflict_acled_def)
