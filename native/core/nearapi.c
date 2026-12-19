/* core/nearapi.c — proximity search over intel_items (roadmap item 32).
 * Contract, index rationale and the row-shape argument are in nearapi.h. */
#include "nearapi.h"
#include "jo_codec.h"
#include "intelapi.h"
#include "embed_pod.h"
#include "semsearchapi.h"
#include "translate.h"
#include "intel_attr.h"   /* INTEL_ATTR_VISIBLE: a workspace's search rows */
#include "../third_party/cJSON.h"
#include "../third_party/sqlite3.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../lib/joclock.h"

#define NEAR_RADIUS_DEF   2000.0
#define NEAR_RADIUS_MAX   200000.0     /* 200 km — beyond this the bbox
                                        * prefilter stops filtering anything */
#define NEAR_LIMIT_DEF    50
#define NEAR_LIMIT_MAX    200
/* Ceiling on rows the refine pass will inspect. A 200 km bbox over a corpus
 * with millions of geocoded rows would otherwise turn one request into a
 * full-index walk; when this trips the response says so instead of silently
 * returning the nearest of an arbitrary prefix. */
#define NEAR_SCAN_MAX     200000
/* Ceiling on in-radius rows whose stored vector is read to rank them by
 * similarity to q (one primary-key read each). The nearest NEAR_SEM_MAX by
 * distance are ranked; the rest follow by distance and meta.semantic says how
 * many that was — a bounded view stated in-band, never a silent one. */
#define NEAR_SEM_MAX      5000

/* Append to a bounded buffer, clamping the cursor. snprintf returns what it
 * WOULD have written, so an unclamped cursor can walk past the end and make
 * the next `cap - cursor` wrap to a huge size_t — writing far outside the
 * allocation. The fragments appended below are short literals and the buffer
 * is ample, so this cannot currently overflow; it is clamped anyway because
 * this is the exact shape the 2026-08-07 audit found unguarded in 12
 * collectors, and `make lint-sources` checks for it. */
static void sql_append(char *buf, size_t cap, int *o, const char *fmt, ...) {
  if (*o < 0 || (size_t) *o >= cap) return;
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(buf + *o, cap - (size_t) *o, fmt, ap);
  va_end(ap);
  if (n < 0) return;
  *o = ((size_t) *o + (size_t) n >= cap) ? (int) cap - 1 : *o + n;
}

/* Query parameters go through jo_qs_get_tl() (core/jo_codec.h): 1 = present,
 * 0 = absent, and a value too long for `out` sets *too_long — a truncated
 * filter is a DIFFERENT filter (a clipped `since`, a clipped source id, half
 * a phrase), and httpd.c's intel_items_run() answers the same case with a 414
 * rather than honour half of what was asked. This used to clip silently. */
static char *errj(int *st, int code, const char *msg) {
  *st = code;
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "error", msg);
  char *j = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return j;
}
/* The ONE Earth radius of this file: the refine (hav_m) and the bbox below
 * both use it. The bbox used 111,320 m a degree — the EQUATORIAL radius
 * (6,378,137 m) — against the haversine's mean 6,371,000 m, so its latitude
 * band was 0.11% narrower than the circle it prefilters, and a row at the
 * north or south edge of the radius was never read (audit 2026-12-12). */
#define NEAR_EARTH_R      6371000.0
#define NEAR_M_PER_DEG    (NEAR_EARTH_R * M_PI / 180.0)

/* Same formula as alert_eval.c's circle refine. */
static double hav_m(double la1, double lo1, double la2, double lo2) {
  const double R = NEAR_EARTH_R, D = M_PI / 180.0;
  double p1 = la1 * D, p2 = la2 * D;
  double dp = (la2 - la1) * D, dl = (lo2 - lo1) * D;
  double a = sin(dp / 2) * sin(dp / 2) +
             cos(p1) * cos(p2) * sin(dl / 2) * sin(dl / 2);
  if (a > 1.0) a = 1.0;
  return 2.0 * R * asin(sqrt(a));
}

/* 600, matching lib/geojson.c's feature_uid() buffer — the widest uid the fleet
 * can mint. At 512 a longer uid was truncated here, intelapi_item_by_uid() then
 * found nothing, and the row was dropped from `data` while still being counted
 * in `page.total`: a proximity hit that exists, is in range, and is invisible. */
typedef struct { char uid[600]; double d; double sim; int has_sim; } near_hit;
static int cmp_hit(const void *a, const void *b) {
  double da = ((const near_hit *) a)->d, db = ((const near_hit *) b)->d;
  return da < db ? -1 : (da > db ? 1 : 0);
}
/* Semantic order: rows with a similarity first, most similar first; then the
 * rest by distance (they were already distance-sorted, ties keep it). */
static int cmp_sim(const void *a, const void *b) {
  const near_hit *x = a, *y = b;
  if (x->has_sim != y->has_sim) return x->has_sim ? -1 : 1;
  if (x->has_sim && x->sim != y->sim) return x->sim > y->sim ? -1 : 1;
  return x->d < y->d ? -1 : (x->d > y->d ? 1 : 0);
}

/* 1 when `v` is empty (no filter) or a time SQLite's datetime() reads. */
static int near_time_ok(db_handle *db, const char *v) {
  if (!v || !*v) return 1;
  sqlite3_stmt *s = NULL;
  int ok = 0;
  if (sqlite3_prepare_v2(db->h, "SELECT datetime(?1) IS NOT NULL", -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, v, -1, SQLITE_TRANSIENT);
    ok = sqlite3_step(s) == SQLITE_ROW && sqlite3_column_int(s, 0);
  }
  sqlite3_finalize(s);
  return ok;
}

/* `semantic` = may embed q and rank by similarity (a worker thread only). */
static char *near_run(db_handle *db, const char *tenant, const char *near,
                      const char *qs, int semantic, int *status) {
  *status = 200;

  double lat = 0, lon = 0;
  { char buf[128];
    snprintf(buf, sizeof buf, "%s", near ? near : "");
    char *comma = strchr(buf, ',');
    if (!comma) return errj(status, 400, "near_must_be_lat,lon");
    *comma = 0;
    char *e1 = NULL, *e2 = NULL;
    lat = strtod(buf, &e1);
    lon = strtod(comma + 1, &e2);
    if (e1 == buf || e2 == comma + 1) return errj(status, 400, "near_must_be_lat,lon");
    if (!(lat >= -90 && lat <= 90))   return errj(status, 400, "near_lat_invalid");
    if (!(lon >= -180 && lon <= 180)) return errj(status, 400, "near_lon_invalid"); }

  char v[256];
  int too_long = 0;
  double radius = NEAR_RADIUS_DEF;
  if (jo_qs_get_tl(qs, "radius_m", v, sizeof v, JO_QS_DECODE | JO_QS_BARE_KEY, &too_long) && *v) radius = strtod(v, NULL);
  if (!(radius > 0)) radius = NEAR_RADIUS_DEF;
  if (radius > NEAR_RADIUS_MAX) radius = NEAR_RADIUS_MAX;

  int limit = NEAR_LIMIT_DEF;
  if (jo_qs_get_tl(qs, "limit", v, sizeof v, JO_QS_DECODE | JO_QS_BARE_KEY, &too_long) && *v) limit = atoi(v);
  if (limit < 1) limit = NEAR_LIMIT_DEF;
  if (limit > NEAR_LIMIT_MAX) limit = NEAR_LIMIT_MAX;

  /* Buffer sizes match httpd.c's intel_items_run() where the two share a
   * parameter (q/qAlt 256, source 160), so a value one mode accepts the other
   * does not refuse. */
  char f_source[160] = {0}, f_rtype[64] = {0}, f_since[48] = {0}, f_until[48] = {0},
       f_q[256] = {0}, f_qalt[256] = {0};
  jo_qs_get_tl(qs, "source", f_source, sizeof f_source, JO_QS_DECODE | JO_QS_BARE_KEY, &too_long);
  jo_qs_get_tl(qs, "record_type", f_rtype, sizeof f_rtype, JO_QS_DECODE | JO_QS_BARE_KEY, &too_long);
  jo_qs_get_tl(qs, "since", f_since, sizeof f_since, JO_QS_DECODE | JO_QS_BARE_KEY, &too_long);
  jo_qs_get_tl(qs, "until", f_until, sizeof f_until, JO_QS_DECODE | JO_QS_BARE_KEY, &too_long);
  jo_qs_get_tl(qs, "q", f_q, sizeof f_q, JO_QS_DECODE | JO_QS_BARE_KEY, &too_long);
  jo_qs_get_tl(qs, "qAlt", f_qalt, sizeof f_qalt, JO_QS_DECODE | JO_QS_BARE_KEY, &too_long);
  if (too_long) {
    *status = 414;
    return strdup("{\"error\":\"filter_too_long\",\"detail\":\"a query parameter "
                  "exceeded its maximum length; half a filter set cannot be "
                  "honoured\"}");
  }
  /* since/until are compared as TIMES, not text (timelineapi.c does the
   * same): "2026-12-13T05:00:00Z", "2026-12-13 05:00:00" and
   * "2026-12-13T14:00:00+09:00" are one instant to datetime() and three
   * orderings to strcmp. A value datetime() cannot read is refused, never
   * turned into an empty answer. */
  if (!near_time_ok(db, f_since)) return errj(status, 400, "bad_since");
  if (!near_time_ok(db, f_until)) return errj(status, 400, "bad_until");

  /* ?q= (and its translated counterpart ?qAlt=) — the same MATCH expression
   * the plain feed builds (intelapi_fts_match), applied as a uid filter on the
   * bbox candidates. This mode used to read only source/record_type/since/
   * until, so a text filter the client sent was dropped without a word and
   * every row in the radius came back as if it had matched. A q with no
   * searchable token degrades to "no text filter" exactly as on the feed, and
   * meta.q_applied=false says so. */
  char *matchq = intelapi_fts_match(f_q, f_qalt);

  /* SEMANTIC MODE. With q and a usable index, q RANKS the radius instead of
   * filtering it: every in-radius row is listed, ordered by the cosine of its
   * stored vector with q's embedding. Without an embedding server (or with no
   * index, a refused one, a failed embed) this falls back to the FTS filter
   * above, and meta.q_mode / meta.semantic_unavailable say which ran. */
  float *qv = NULL;
  int qdim = 0;
  long embed_ms = 0;
  cJSON *sem_err = NULL;
  if (semantic && f_q[0]) {
    int est = 0;
    char *eb = semsearch_embed(db, f_q, &qv, &qdim, &embed_ms, &est);
    if (eb) { sem_err = cJSON_Parse(eb); free(eb); qv = NULL; }
  }
  int sem_on = qv != NULL;
  if (sem_on) { free(matchq); matchq = NULL; }

  /* bbox prefilter, a superset of the circle: the refine pass does the real
   * work. The longitudinal half-width is the one at the circle's widest
   * point, the latitude nearer a pole; a circle that reaches a pole takes
   * every longitude. A box that crosses the antimeridian is TWO ranges of
   * longitude: Tokyo-to-Fiji used to be one range past ±180 that no stored
   * longitude falls in, and the far half of the circle was never read. */
  double dlat = radius / NEAR_M_PER_DEG;
  double lo1, hi1, lo2 = 1, hi2 = 0;          /* lo2 > hi2: second range off */
  if (lat + dlat >= 90.0 || lat - dlat <= -90.0) {
    lo1 = -180.0; hi1 = 180.0;
  } else {
    double wide = fabs(lat) + dlat;            /* < 90 here */
    double c = cos(wide * M_PI / 180.0);
    double dlon = (c > 1e-9) ? radius / (NEAR_M_PER_DEG * c) : 180.0;
    if (dlon >= 180.0) { lo1 = -180.0; hi1 = 180.0; }
    else {
      lo1 = lon - dlon; hi1 = lon + dlon;
      if (lo1 < -180.0) { lo2 = lo1 + 360.0; hi2 = 180.0; lo1 = -180.0; }
      else if (hi1 > 180.0) { lo2 = -180.0; hi2 = hi1 - 360.0; hi1 = 180.0; }
    }
  }

  char sql[1600];
  int o = snprintf(sql, sizeof sql,
    "SELECT uid, lat, lon FROM intel_items "
    "WHERE lat IS NOT NULL AND lat BETWEEN ?1 AND ?2"
    " AND (lon BETWEEN ?3 AND ?4 OR lon BETWEEN ?6 AND ?7) "
    /* intel_items.tenant_id is NOT NULL DEFAULT 'legacy', so the shared
     * pre-tenancy corpus is the literal 'legacy' — not NULL. This is
     * exportapi.c:461's predicate for the same table; the "IS NULL OR"
     * form used for `entities` (which IS nullable) would silently return
     * nothing here. The shared rows are narrowed by INTEL_ATTR_VISIBLE
     * (core/intel_attr.h): a 'legacy' row another workspace's search
     * produced is that workspace's, not the caller's. */
    "AND " INTEL_ATTR_VISIBLE("intel_items.tenant_id", "intel_items.uid", "?5"));
  int bi = 8;
  /* `until` is INCLUSIVE. A bare date (YYYY-MM-DD) compared as text against
   * a timestamp ("2026-12-13T05:00:00Z" > "2026-12-13") dropped the whole of
   * the named day; it now means "up to the end of that day (UTC)". */
  int until_date = strlen(f_until) == 10 && f_until[4] == '-' && f_until[7] == '-';
  for (int k = 0; until_date && k < 10; k++)
    if (k != 4 && k != 7 && (f_until[k] < '0' || f_until[k] > '9')) until_date = 0;
  int b_source = 0, b_rtype = 0, b_since = 0, b_until = 0, b_q = 0;
  if (f_source[0]) { b_source = bi++; sql_append(sql, sizeof sql, &o, " AND source_id=?%d", b_source); }
  if (f_rtype[0])  { b_rtype  = bi++; sql_append(sql, sizeof sql, &o, " AND record_type=?%d", b_rtype); }
  /* An item's time: its published_at when datetime() reads it, else its
   * fetched_at (timelineapi.c TSCOL), both as datetime() text. */
#define NEAR_TS "COALESCE(datetime(published_at),datetime(fetched_at))"
  if (f_since[0])  { b_since  = bi++; sql_append(sql, sizeof sql, &o, " AND " NEAR_TS ">=datetime(?%d)", b_since); }
  if (f_until[0])  { b_until  = bi++;
                     if (until_date)
                       sql_append(sql, sizeof sql, &o, " AND " NEAR_TS "<datetime(?%d,'+1 day')", b_until);
                     else
                       sql_append(sql, sizeof sql, &o, " AND " NEAR_TS "<=datetime(?%d)", b_until); }
#undef NEAR_TS
  if (matchq)      { b_q      = bi++; sql_append(sql, sizeof sql, &o,
                       " AND uid IN (SELECT uid FROM intel_items_fts"
                       " WHERE intel_items_fts MATCH ?%d)", b_q); }
  sql_append(sql, sizeof sql, &o, " LIMIT %d", NEAR_SCAN_MAX);

  sqlite3_stmt *st = NULL;
  if (sqlite3_prepare_v2(db->h, sql, -1, &st, NULL) != SQLITE_OK) {
    free(matchq);
    return errj(status, 500, "query_failed");
  }
  sqlite3_bind_double(st, 1, lat - dlat);
  sqlite3_bind_double(st, 2, lat + dlat);
  sqlite3_bind_double(st, 3, lo1);
  sqlite3_bind_double(st, 4, hi1);
  sqlite3_bind_text(st, 5, tenant ? tenant : "", -1, SQLITE_TRANSIENT);
  sqlite3_bind_double(st, 6, lo2);
  sqlite3_bind_double(st, 7, hi2);
  if (b_source) sqlite3_bind_text(st, b_source, f_source, -1, SQLITE_TRANSIENT);
  if (b_rtype)  sqlite3_bind_text(st, b_rtype,  f_rtype,  -1, SQLITE_TRANSIENT);
  if (b_since)  sqlite3_bind_text(st, b_since,  f_since,  -1, SQLITE_TRANSIENT);
  if (b_until)  sqlite3_bind_text(st, b_until,  f_until,  -1, SQLITE_TRANSIENT);
  if (b_q)      sqlite3_bind_text(st, b_q,      matchq,   -1, SQLITE_TRANSIENT);
  int q_asked = f_q[0] != 0, q_applied = matchq != NULL || qv != NULL;
  free(matchq);

  int cap = 1024, n = 0, scanned = 0;
  near_hit *hits = malloc((size_t) cap * sizeof *hits);
  if (!hits) { sqlite3_finalize(st); return errj(status, 500, "oom"); }
  while (sqlite3_step(st) == SQLITE_ROW) {
    scanned++;
    const char *uid = (const char *) sqlite3_column_text(st, 0);
    if (!uid) continue;
    double d = hav_m(lat, lon, sqlite3_column_double(st, 1),
                     sqlite3_column_double(st, 2));
    if (d > radius) continue;
    if (n >= cap) {
      int nc = cap * 2;
      near_hit *nv = realloc(hits, (size_t) nc * sizeof *hits);
      if (!nv) break;
      hits = nv; cap = nc;
    }
    snprintf(hits[n].uid, sizeof hits[n].uid, "%s", uid);
    hits[n].d = d;
    n++;
  }
  sqlite3_finalize(st);
  qsort(hits, (size_t) n, sizeof *hits, cmp_hit);
  int sem_ranked = 0, sem_unembedded = 0, sem_beyond = 0;
  if (qv) {
    const vecindex_spec *vs = embed_query_spec(db);
    for (int i = 0; i < n; i++) {
      hits[i].has_sim = 0;
      if (i >= NEAR_SEM_MAX) { sem_beyond++; continue; }
      float *v = NULL; int vd = 0;
      if (vecindex_load(db, vs, hits[i].uid, &v, &vd) == 0 && vd == qdim) {
        hits[i].sim = vec_cosine(qv, v, qdim);
        hits[i].has_sim = 1;
        sem_ranked++;
      } else sem_unembedded++;
      free(v);
    }
    qsort(hits, (size_t) n, sizeof *hits, cmp_sim);
    free(qv);
  }

  cJSON *data = cJSON_CreateArray();
  int emitted = n < limit ? n : limit;
  for (int i = 0; i < emitted; i++) {
    /* One canonical row builder for the whole product — see nearapi.h. */
    char *one = intelapi_item_by_uid(db, hits[i].uid);
    if (!one) continue;
    cJSON *env = cJSON_Parse(one);
    free(one);
    if (!env) continue;
    cJSON *row = cJSON_DetachItemFromObject(env, "data");
    cJSON_Delete(env);
    if (!row) continue;
    cJSON_AddNumberToObject(row, "distance_m", floor(hits[i].d + 0.5));
    if (sem_on) {
      if (hits[i].has_sim)
        cJSON_AddNumberToObject(row, "similarity", floor(hits[i].sim * 10000 + 0.5) / 10000);
      else cJSON_AddNullToObject(row, "similarity");
    }
    cJSON_AddItemToArray(data, row);
  }
  free(hits);

  cJSON *page = cJSON_CreateObject();
  cJSON_AddNullToObject(page, "next_cursor");        /* see nearapi.h on paging */
  cJSON_AddNumberToObject(page, "limit", limit);
  cJSON_AddNumberToObject(page, "total", n);

  cJSON *filters = cJSON_CreateObject();
  cJSON *ctr = cJSON_CreateObject();
  cJSON_AddNumberToObject(ctr, "lat", lat);
  cJSON_AddNumberToObject(ctr, "lon", lon);
  cJSON_AddItemToObject(filters, "near", ctr);
  cJSON_AddNumberToObject(filters, "radius_m", radius);
  if (f_source[0]) cJSON_AddStringToObject(filters, "source", f_source);
  if (f_rtype[0])  cJSON_AddStringToObject(filters, "record_type", f_rtype);
  if (f_since[0])  cJSON_AddStringToObject(filters, "since", f_since);
  if (f_until[0])  cJSON_AddStringToObject(filters, "until", f_until);
  if (f_q[0])      cJSON_AddStringToObject(filters, "q", f_q);
  if (f_q[0] && f_qalt[0]) cJSON_AddStringToObject(filters, "q_alt", f_qalt);

  cJSON *meta = cJSON_CreateObject();
  char ts[40];
  jo_iso_now_s(ts, sizeof ts);
  cJSON_AddStringToObject(meta, "fetched_at", ts);
  cJSON_AddItemToObject(meta, "filters", filters);
  int sem_mode = sem_on;
  cJSON_AddStringToObject(meta, "order", sem_mode
    ? "similarity DESC (cosine of the row's stored vector with q), then "
      "distance_m ASC for rows without one"
    : "distance_m ASC");
  cJSON_AddNumberToObject(meta, "bbox_scanned", scanned);
  if (q_asked) {
    cJSON_AddStringToObject(meta, "q_mode", sem_mode ? "semantic" : "fts");
    if (sem_mode) {
      cJSON *sm = cJSON_CreateObject();
      cJSON_AddNumberToObject(sm, "ranked", sem_ranked);
      cJSON_AddNumberToObject(sm, "unembedded", sem_unembedded);
      cJSON_AddNumberToObject(sm, "beyond_cap", sem_beyond);
      cJSON_AddNumberToObject(sm, "cap", NEAR_SEM_MAX);
      cJSON_AddNumberToObject(sm, "embed_ms", (double)embed_ms);
      cJSON_AddStringToObject(sm, "note",
        "q ranks the radius, it does not filter it: every in-radius row is "
        "counted in page.total; rows without a vector (not embedded yet, or "
        "past the cap) follow by distance with similarity null");
      cJSON_AddItemToObject(sm, "coverage", embed_coverage_json(db));
      cJSON_AddItemToObject(meta, "semantic", sm);
    } else if (sem_err) {
      cJSON_AddItemToObject(meta, "semantic_unavailable", sem_err);
      sem_err = NULL;
    } else if (!semantic) {
      cJSON_AddStringToObject(meta, "semantic_unavailable_reason",
                              "served inline: the FTS filter only");
    }
  }
  cJSON_Delete(sem_err);
  /* Same disclosure as the feed (intelapi.c): present whenever a q was sent,
   * false when it sanitised to nothing and the rows are therefore unfiltered
   * by text. Omitted when no q was sent, which keeps the plain proximity
   * envelope unchanged. */
  if (q_asked) {
    cJSON_AddBoolToObject(meta, "q_applied", q_applied);
    if (!q_applied) {
      cJSON *notes = cJSON_CreateArray();
      cJSON_AddItemToArray(notes, cJSON_CreateString("q_ignored_no_searchable_token"));
      cJSON_AddItemToObject(meta, "notes", notes);
    }
  }
  if (scanned >= NEAR_SCAN_MAX)
    cJSON_AddStringToObject(meta, "note",
      "bbox prefilter hit its scan ceiling; narrow the radius or add a filter "
      "— results are the nearest of an incomplete candidate set");

  cJSON *env = cJSON_CreateObject();
  cJSON_AddItemToObject(env, "data", data);
  cJSON_AddItemToObject(env, "page", page);
  cJSON_AddItemToObject(env, "meta", meta);
  char *out = cJSON_PrintUnformatted(env);
  cJSON_Delete(env);
  if (!out) return errj(status, 500, "oom");
  return out;
}

char *nearapi_items(db_handle *db, const char *tenant, const char *near,
                    const char *qs, int *status) {
  return near_run(db, tenant, near, qs, 0, status);
}

char *nearapi_items_route(db_handle *db, const char *tenant, const char *near,
                          const char *qs, int is_operator, int *status) {
  char *out = near_run(db, tenant, near, qs, 1, status);
  if (!out || *status != 200) return out;
  /* ?lang_view= — the same shaping httpd.c's intel_lang_view applies to the
   * inline path, done here because this runs on a worker. */
  char lv[16];
  if (jo_qs_get_tl(qs, "lang_view", lv, sizeof lv, JO_QS_DECODE | JO_QS_BARE_KEY, NULL) && lv[0]) {
    char *sh = translate_shape_items(db, out, translate_view_parse(lv));
    if (sh) { free(out); out = sh; }
  }
  return out;
}
