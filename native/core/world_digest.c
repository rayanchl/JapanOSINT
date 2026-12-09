/* core/world_digest.c — see world_digest.h. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "world_digest.h"
#include "countrygeo.h"
#include "layertab.h"
#include "jo_codec.h"
#include "../lib/joclock.h"
#include "../third_party/cJSON.h"
#include "../third_party/sqlite3.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WD_SCAN_MAX 200000          /* rows read per layer per scope country */
#define WD_MAX_LAYERS 8

typedef struct { const char *id, *label; const char *layers[WD_MAX_LAYERS]; } wd_section;

static const wd_section SECTIONS[] = {
  { "alerts",   "Alerts",   { "disaster-alerts", "weather-alerts", "emergency", "jp-jpcert", NULL } },
  { "hazards",  "Hazards",  { "earthquakes", "natural-events", "volcanoes", "wildfires", "floods",
                              "jma-hazard-data", "jma-seismic-data", NULL } },
  { "conflict", "Conflict", { "conflict-zones", "conflict-events", "conflict-frontlines", NULL } },
  { "news",     "News",     { "news-geotagged", "telegram-geotagged", "jp-local-news", NULL } },
};
#define NSEC ((int)(sizeof SECTIONS / sizeof SECTIONS[0]))

typedef struct { char *uid, *src, *title, *link, *ts, *rt; const char *layer;
                 double lat, lon; const char *cc; } wd_item;

typedef struct { const char *layer; int count; char newest[32]; wd_item *top; int ntop; } wd_layer;

static char *errj(int *st, int code, const char *msg) {
  *st = code;
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "error", msg);
  char *s = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return s;
}

static int qget(const char *qs, const char *k, char *out, size_t cap) {
  int tl = 0;
  out[0] = 0;
  int r = jo_qs_get_tl(qs ? qs : "", k, out, cap, JO_QS_DECODE, &tl);
  if (tl) { out[0] = 0; return -1; }
  return r > 0 && out[0];
}

static void item_free(wd_item *it) {
  free(it->uid); free(it->src); free(it->title); free(it->link); free(it->ts); free(it->rt);
  memset(it, 0, sizeof *it);
}

/* Insert into a newest-first list of at most `cap`; takes ownership. */
static void top_push(wd_item *top, int *n, int cap, wd_item *it) {
  int pos = *n;
  for (int i = 0; i < *n; i++)
    if (strcmp(it->ts ? it->ts : "", top[i].ts ? top[i].ts : "") > 0) { pos = i; break; }
  if (pos >= cap) { item_free(it); return; }
  if (*n == cap) { item_free(&top[cap - 1]); (*n)--; }
  memmove(&top[pos + 1], &top[pos], sizeof *top * (size_t)(*n - pos));
  top[pos] = *it;
  (*n)++;
}

static wd_item item_dup(const wd_item *s) {
  wd_item d = *s;
  d.uid = s->uid ? strdup(s->uid) : NULL;
  d.src = s->src ? strdup(s->src) : NULL;
  d.title = s->title ? strdup(s->title) : NULL;
  d.link = s->link ? strdup(s->link) : NULL;
  d.ts = s->ts ? strdup(s->ts) : NULL;
  d.rt = s->rt ? strdup(s->rt) : NULL;
  return d;
}

/* "24h" / "7d" / "36" (hours) → hours, or -1. */
static int parse_window(const char *w) {
  if (!w || !*w) return 24;
  char *e = NULL;
  long v = strtol(w, &e, 10);
  if (e == w || v <= 0) return -1;
  if (*e == 'd' && !e[1]) v *= 24;
  else if (!(*e == 0 || (*e == 'h' && !e[1]))) return -1;
  return (v > 24 * 30) ? -1 : (int)v;
}

static cJSON *item_json(const wd_item *it) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "uid", it->uid ? it->uid : "");
  cJSON_AddStringToObject(o, "source_id", it->src ? it->src : "");
  cJSON_AddStringToObject(o, "layer", it->layer);
#define S_(k, v) do { if (v) cJSON_AddStringToObject(o, k, v); else cJSON_AddNullToObject(o, k); } while (0)
  S_("title", it->title); S_("link", it->link); S_("published_at", it->ts);
  S_("record_type", it->rt); S_("country", it->cc);
#undef S_
  cJSON_AddNumberToObject(o, "lat", it->lat);
  cJSON_AddNumberToObject(o, "lon", it->lon);
  return o;
}

char *world_digest(db_handle *db, const char *tenant, const char *qs, time_t now, int *st) {
  char cc_in[8], scope_s[24], win_s[16], ps[16];
  if (qget(qs, "country", cc_in, sizeof cc_in) <= 0)
    return errj(st, 400, "country is required (ISO 3166-1 alpha-2)");
  for (char *p = cc_in; *p; p++) *p = (char)toupper((unsigned char)*p);
  const char *cc = countrygeo_canon(cc_in);
  if (!cc) return errj(st, 400, "unknown country code");
  int neighbours = 0;
  if (qget(qs, "scope", scope_s, sizeof scope_s) > 0) {
    if (!strcmp(scope_s, "neighbours") || !strcmp(scope_s, "neighbors")) neighbours = 1;
    else if (strcmp(scope_s, "country")) return errj(st, 400, "scope must be country or neighbours");
  }
  qget(qs, "window", win_s, sizeof win_s);
  int hours = parse_window(win_s[0] ? win_s : NULL);
  if (hours < 0) return errj(st, 400, "window must be <N>h or <N>d, at most 30 days");
  int per = 5;
  if (qget(qs, "per_section", ps, sizeof ps) > 0) per = atoi(ps);
  if (per < 1) per = 1;
  if (per > 50) per = 50;
  if (!now) now = time(NULL);
  int bucket_h = hours <= 48 ? 1 : 24;
  int nb = (hours + bucket_h - 1) / bucket_h;
  char from[32], to[32];
  jo_iso_fmt(now - (time_t)hours * 3600, -1, from, sizeof from);
  jo_iso_fmt(now, -1, to, sizeof to);

  /* scope: the country, plus its neighbours on request */
  const char *scope[64];
  int nscope = 0;
  scope[nscope++] = cc;
  if (neighbours) {
    const char *nbs = countrygeo_neighbours(cc);
    for (const char *p = nbs ? nbs : ""; *p && nscope < 64;) {
      const char *c = strchr(p, ',');
      size_t l = c ? (size_t)(c - p) : strlen(p);
      char b[8];
      if (l > 0 && l < sizeof b) {
        memcpy(b, p, l); b[l] = 0;
        const char *k = countrygeo_canon(b);
        if (k) scope[nscope++] = k;
      }
      if (!c) break;
      p = c + 1;
    }
  }

  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "country", cc);
  cJSON_AddStringToObject(o, "country_name", countrygeo_name(cc));
  cJSON *sa = cJSON_AddArrayToObject(o, "scope");
  for (int i = 0; i < nscope; i++) cJSON_AddItemToArray(sa, cJSON_CreateString(scope[i]));
  cJSON_AddStringToObject(o, "scope_mode", neighbours ? "neighbours" : "country");
  cJSON *wo = cJSON_AddObjectToObject(o, "window");
  cJSON_AddStringToObject(wo, "from", from);
  cJSON_AddStringToObject(wo, "to", to);
  cJSON_AddNumberToObject(wo, "hours", hours);
  cJSON_AddStringToObject(wo, "bucket", bucket_h == 1 ? "hour" : "day");

  long derived = 0, scanned = 0;
  int trunc = 0;
  cJSON *secs = cJSON_CreateArray();
  for (int si = 0; si < NSEC; si++) {
    const wd_section *S = &SECTIONS[si];
    wd_layer L[WD_MAX_LAYERS] = {0};
    int nl = 0, scount = 0;
    int *buckets = calloc((size_t)nb, sizeof *buckets);
    wd_item *stop = calloc((size_t)per, sizeof *stop);
    int nstop = 0;
    for (int li = 0; S->layers[li]; li++) {
      wd_layer *ly = &L[nl++];
      ly->layer = S->layers[li];
      ly->top = calloc((size_t)per, sizeof *ly->top);
      int nm = 0;
      char *in = layertab_members_in(ly->layer, &nm);
      if (!in || !db || !db->h) { free(in); continue; }
      size_t ql = strlen(in) + 600;
      char *sql = malloc(ql);
      snprintf(sql, ql,
        "SELECT uid, source_id, title, link, record_type, lat, lon,"
        " strftime('%%Y-%%m-%%dT%%H:%%M:%%SZ', COALESCE(published_at, fetched_at)) AS ts"
        " FROM intel_items WHERE source_id IN (%s) AND lat BETWEEN ?1 AND ?2"
        " AND lon BETWEEN ?3 AND ?4 AND tenant_id IN (?5,'legacy')"
        " AND ts >= ?6 AND ts <= ?7", in);
      free(in);
      for (int k = 0; k < nscope; k++) {
        double a, b, c, d;
        if (!countrygeo_bbox(scope[k], &a, &b, &c, &d)) continue;
        /* the 200 nmi nearest-coast rule reaches past the outline */
        double m = COUNTRYGEO_EEZ_KM / 110.574 + 0.01;
        double ml = m / fmax(0.05, cos(fmin(fabs(a), fabs(c)) * M_PI / 180.0));
        sqlite3_stmt *s = NULL;
        if (sqlite3_prepare_v2(db->h, sql, -1, &s, NULL) != SQLITE_OK) continue;
        sqlite3_bind_double(s, 1, a - m); sqlite3_bind_double(s, 2, c + m);
        sqlite3_bind_double(s, 3, b - ml < -180 ? -180 : b - ml);
        sqlite3_bind_double(s, 4, d + ml > 180 ? 180 : d + ml);
        sqlite3_bind_text(s, 5, tenant && *tenant ? tenant : "legacy", -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(s, 6, from, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(s, 7, to, -1, SQLITE_TRANSIENT);
        long readn = 0;
        while (sqlite3_step(s) == SQLITE_ROW) {
          if (++readn > WD_SCAN_MAX) { trunc = 1; break; }
          scanned++;
          double la = sqlite3_column_double(s, 5), lo = sqlite3_column_double(s, 6);
          cg_hit h;
          if (!countrygeo_at(la, lo, &h) || !h.cc || strcmp(h.cc, scope[k])) continue;
          const char *ts = (const char *)sqlite3_column_text(s, 7);
          if (!ts) continue;
          derived++; scount++; ly->count++;
          if (strcmp(ts, ly->newest) > 0) snprintf(ly->newest, sizeof ly->newest, "%s", ts);
          struct tm tm = {0};
          if (sscanf(ts, "%d-%d-%dT%d:%d:%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday,
                     &tm.tm_hour, &tm.tm_min, &tm.tm_sec) == 6) {
            tm.tm_year -= 1900; tm.tm_mon -= 1;
            time_t t = timegm(&tm);
            long bi = (long)((t - (now - (time_t)hours * 3600)) / (bucket_h * 3600));
            if (bi >= 0 && bi < nb) buckets[bi]++;
          }
          wd_item it = {0};
#define D(i) (sqlite3_column_text(s, i) ? strdup((const char *)sqlite3_column_text(s, i)) : NULL)
          it.uid = D(0); it.src = D(1); it.title = D(2); it.link = D(3); it.rt = D(4);
          it.ts = strdup(ts);
#undef D
          it.layer = ly->layer; it.lat = la; it.lon = lo; it.cc = scope[k];
          wd_item cp = item_dup(&it);
          top_push(ly->top, &ly->ntop, per, &it);
          top_push(stop, &nstop, per, &cp);
        }
        sqlite3_finalize(s);
      }
      free(sql);
    }
    cJSON *so = cJSON_CreateObject();
    cJSON_AddStringToObject(so, "id", S->id);
    cJSON_AddStringToObject(so, "label", S->label);
    cJSON_AddNumberToObject(so, "count", scount);
    cJSON *la = cJSON_AddArrayToObject(so, "layers");
    for (int i = 0; i < nl; i++) {
      cJSON *lo = cJSON_CreateObject();
      cJSON_AddStringToObject(lo, "layer", L[i].layer);
      const layer_row *lr = layertab_get(L[i].layer);
      cJSON_AddStringToObject(lo, "name", lr ? lr->name : L[i].layer);
      cJSON_AddNumberToObject(lo, "count", L[i].count);
      if (L[i].newest[0]) cJSON_AddStringToObject(lo, "newest_at", L[i].newest);
      else cJSON_AddNullToObject(lo, "newest_at");
      cJSON *u = cJSON_AddArrayToObject(lo, "uids");
      for (int k = 0; k < L[i].ntop; k++) {
        cJSON_AddItemToArray(u, cJSON_CreateString(L[i].top[k].uid ? L[i].top[k].uid : ""));
        item_free(&L[i].top[k]);
      }
      free(L[i].top);
      cJSON_AddItemToArray(la, lo);
    }
    cJSON *ba = cJSON_AddArrayToObject(so, "buckets");
    for (int b = 0; b < nb; b++) {
      cJSON *bo = cJSON_CreateObject();
      char bs[32];
      jo_iso_fmt(now - (time_t)hours * 3600 + (time_t)b * bucket_h * 3600, -1, bs, sizeof bs);
      cJSON_AddStringToObject(bo, "start", bs);
      cJSON_AddNumberToObject(bo, "count", buckets[b]);
      cJSON_AddItemToArray(ba, bo);
    }
    cJSON *ia = cJSON_AddArrayToObject(so, "items");
    for (int k = 0; k < nstop; k++) { cJSON_AddItemToArray(ia, item_json(&stop[k])); item_free(&stop[k]); }
    free(stop); free(buckets);
    cJSON_AddItemToArray(secs, so);
  }
  cJSON_AddNumberToObject(o, "derived_from", (double)derived);
  char basis[160];
  snprintf(basis, sizeof basis, "derived from %ld stored records", derived);
  cJSON_AddStringToObject(o, "basis", basis);
  cJSON_AddStringToObject(o, "method",
    "counts of stored rows of the named map layers whose point falls in a scope "
    "country (inside its Natural Earth outline, else the nearest coast within 200 nmi) "
    "and whose time (published_at, else fetched_at) is inside the window; items are "
    "the newest rows. Nothing is classified by keyword.");
  cJSON_AddItemToObject(o, "sections", secs);
  cJSON_AddNumberToObject(o, "scanned", (double)scanned);
  cJSON_AddBoolToObject(o, "scan_truncated", trunc);
  if (trunc) cJSON_AddStringToObject(o, "note",
    "a layer had more rows in the scope's bounding box than one digest reads; "
    "the counts are lower bounds — narrow the window");
  char ts[32];
  jo_iso_now_s(ts, sizeof ts);
  cJSON_AddStringToObject(o, "generated", ts);
  *st = 200;
  char *js = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return js;
}
