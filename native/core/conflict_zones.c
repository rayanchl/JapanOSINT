/* core/conflict_zones.c — see conflict_zones.h. */
#include "conflict_zones.h"
#include "countrygeo.h"
#include "layertab.h"
#include "../lib/joclock.h"
#include "../third_party/sqlite3.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const CZ_SRC[3] = { "gdelt-events", "ucdp-ged-candidate", "acled-events" };

/* The per-source filter, spelled out once so the method text and the SQL
 * cannot drift apart. ?1 = window start (ISO), all three store ISO times. */
static const char *const CZ_SQL[3] = {
  "SELECT uid, lat, lon, published_at FROM intel_items"
  " WHERE source_id='gdelt-events' AND published_at >= ?1 AND lat IS NOT NULL"
  " AND CAST(json_extract(properties,'$.quad_class') AS INTEGER)=4"
  " AND json_extract(properties,'$.ActionGeo_Type') IN ('3','4',3,4)",
  "SELECT uid, lat, lon, published_at FROM intel_items"
  " WHERE source_id='ucdp-ged-candidate' AND published_at >= ?1 AND lat IS NOT NULL"
  " AND CAST(json_extract(properties,'$.where_prec') AS INTEGER) BETWEEN 1 AND 3",
  "SELECT uid, lat, lon, published_at FROM intel_items"
  " WHERE source_id='acled-events' AND published_at >= ?1 AND lat IS NOT NULL"
  " AND CAST(json_extract(properties,'$.geo_precision') AS INTEGER) BETWEEN 1 AND 2",
};

void cz_params_default(cz_params *p) {
  p->window_days = 7;
  p->cell_deg = 0.5;
  p->min_events = 5;
  p->now = 0;
}

void cz_method(const cz_params *p, char *out, size_t cap) {
  snprintf(out, cap,
    "Events over the %d days before the window end, binned into a %g-degree "
    "lat/lon grid; a cell with >= %d events is hot; touching hot cells "
    "(8-neighbour) form one zone; the geometry is the zone's grid cells. "
    "Events: GDELT 2.0 rows with QuadClass 4 (material conflict) geocoded to a "
    "city or landmark (ActionGeo_Type 3/4); UCDP GED Candidate events with "
    "where_prec 1-3; ACLED events with geo_precision 1-2. Event time is the "
    "row's published_at (GDELT DATEADDED, UCDP/ACLED event date).",
    p->window_days, p->cell_deg, p->min_events);
}

typedef struct { int64_t key; int count, zone; int r, c; } cz_cell;
typedef struct { char *uid; char ts[24]; int src; int64_t key; double lat, lon; } cz_ev;

typedef struct { cz_cell *v; int n, cap; int *slot; int nslot; } cz_map;

static uint64_t hmix(int64_t k) {
  uint64_t x = (uint64_t)k;
  x ^= x >> 33; x *= 0xff51afd7ed558ccdULL; x ^= x >> 33;
  return x;
}
static int64_t cell_key(int r, int c) { return ((int64_t)r << 32) ^ (int64_t)(uint32_t)c; }

static int map_find(const cz_map *m, int64_t k) {
  if (!m->nslot) return -1;
  for (uint64_t i = hmix(k) & (uint64_t)(m->nslot - 1);; i = (i + 1) & (uint64_t)(m->nslot - 1)) {
    int s = m->slot[i];
    if (s < 0) return -1;
    if (m->v[s].key == k) return s;
  }
}
static int map_rehash(cz_map *m, int nslot) {
  int *ns = malloc(sizeof *ns * (size_t)nslot);
  if (!ns) return -1;
  for (int i = 0; i < nslot; i++) ns[i] = -1;
  for (int j = 0; j < m->n; j++) {
    uint64_t i = hmix(m->v[j].key) & (uint64_t)(nslot - 1);
    while (ns[i] >= 0) i = (i + 1) & (uint64_t)(nslot - 1);
    ns[i] = j;
  }
  free(m->slot);
  m->slot = ns; m->nslot = nslot;
  return 0;
}
static int map_add(cz_map *m, int r, int c) {
  int64_t k = cell_key(r, c);
  int s = map_find(m, k);
  if (s >= 0) return s;
  if (m->n == m->cap) {
    int nc = m->cap ? m->cap * 2 : 1024;
    cz_cell *nv = realloc(m->v, sizeof *nv * (size_t)nc);
    if (!nv) return -1;
    m->v = nv; m->cap = nc;
  }
  m->v[m->n] = (cz_cell){ k, 0, -1, r, c };
  m->n++;
  if (m->n * 2 > m->nslot) {                       /* grow: re-slots every cell */
    if (map_rehash(m, m->nslot ? m->nslot * 2 : 2048) != 0) return -1;
  } else {
    uint64_t i = hmix(k) & (uint64_t)(m->nslot - 1);
    while (m->slot[i] >= 0) i = (i + 1) & (uint64_t)(m->nslot - 1);
    m->slot[i] = m->n - 1;
  }
  return m->n - 1;
}

static int ev_newer(const void *a, const void *b) {
  return strcmp(((const cz_ev *)b)->ts, ((const cz_ev *)a)->ts);
}

typedef struct { int count, cells; long by_src[3]; char first[24], last[24];
                 double slat, slon; int nsample; const cz_ev *sample[CZ_SAMPLE_UIDS];
                 double minlat, minlon, maxlat, maxlon;
                 int nhead, headlines; cJSON *heads; } cz_zone;

typedef struct { int count, idx; } cz_ord;
static int zone_by_count(const void *a, const void *b) {
  const cz_ord *x = a, *y = b;
  if (x->count != y->count) return (y->count > x->count) - (y->count < x->count);
  return x->idx - y->idx;
}

static void cell_bounds(const cz_cell *c, double d, double *la0, double *lo0,
                        double *la1, double *lo1) {
  *la0 = c->r * d; *la1 = *la0 + d;
  *lo0 = c->c * d; *lo1 = *lo0 + d;
  if (*la0 < -90) *la0 = -90;
  if (*la1 > 90) *la1 = 90;
  if (*lo0 < -180) *lo0 = -180;
  if (*lo1 > 180) *lo1 = 180;
}

/* Collect the news rows inside the zones' cells. The two news layers'
 * members come from core/layers.def, so a newsroom added there is read here
 * without a change. */
static void cz_headlines(db_handle *db, const cz_params *p, const char *cut,
                         cz_map *m, cz_zone *z) {
  static const char *const NEWS_LAYERS[] = { "news-geotagged", "telegram-geotagged", NULL };
  for (int L = 0; NEWS_LAYERS[L]; L++) {
    int nm = 0;
    char *in = layertab_members_in(NEWS_LAYERS[L], &nm);
    if (!in) continue;
    size_t ql = strlen(in) + 400;
    char *sql = malloc(ql);
    if (!sql) { free(in); continue; }
    snprintf(sql, ql,
      "SELECT uid, source_id, title, link, published_at, lat, lon FROM intel_items"
      " WHERE source_id IN (%s) AND lat IS NOT NULL"
      " AND COALESCE(json_extract(properties,'$.geo_precision'),'') <> 'country'"
      " AND strftime('%%Y-%%m-%%dT%%H:%%M:%%SZ', COALESCE(published_at, fetched_at)) >= ?1",
      in);
    free(in);
    sqlite3_stmt *s = NULL;
    if (sqlite3_prepare_v2(db->h, sql, -1, &s, NULL) == SQLITE_OK) {
      sqlite3_bind_text(s, 1, cut, -1, SQLITE_TRANSIENT);
      while (sqlite3_step(s) == SQLITE_ROW) {
        double la = sqlite3_column_double(s, 5), lo = sqlite3_column_double(s, 6);
        int ci = map_find(m, cell_key((int)floor(la / p->cell_deg), (int)floor(lo / p->cell_deg)));
        if (ci < 0 || m->v[ci].zone < 0) continue;
        cz_zone *zz = &z[m->v[ci].zone];
        zz->headlines++;
        const char *pub = (const char *)sqlite3_column_text(s, 4);
        /* keep the CZ_HEADLINES newest */
        cJSON *h = cJSON_CreateObject();
#define TXT(k, i) do { const char *t_ = (const char *)sqlite3_column_text(s, i); \
        if (t_) cJSON_AddStringToObject(h, k, t_); else cJSON_AddNullToObject(h, k); } while (0)
        TXT("uid", 0); TXT("source_id", 1); TXT("title", 2); TXT("link", 3); TXT("published_at", 4);
#undef TXT
        cJSON_AddNumberToObject(h, "lat", la);
        cJSON_AddNumberToObject(h, "lon", lo);
        if (!zz->heads) zz->heads = cJSON_CreateArray();
        int n = cJSON_GetArraySize(zz->heads), pos = n;
        for (int i = 0; i < n; i++) {
          const char *q = cJSON_GetStringValue(cJSON_GetObjectItem(cJSON_GetArrayItem(zz->heads, i), "published_at"));
          if (!q || (pub && strcmp(pub, q) > 0)) { pos = i; break; }
        }
        if (pos >= CZ_HEADLINES) { cJSON_Delete(h); continue; }
        cJSON_InsertItemInArray(zz->heads, pos, h);
        if (cJSON_GetArraySize(zz->heads) > CZ_HEADLINES)
          cJSON_DeleteItemFromArray(zz->heads, CZ_HEADLINES);
      }
    }
    sqlite3_finalize(s);
    free(sql);
  }
}

cJSON *cz_build(db_handle *db, const cz_params *pin, cz_stats *st) {
  cz_params p = *pin;
  if (p.window_days <= 0) p.window_days = 7;
  if (!(p.cell_deg > 0)) p.cell_deg = 0.5;
  if (p.min_events <= 0) p.min_events = 1;
  if (!p.now) p.now = time(NULL);
  cz_stats S = {0};
  if (!db || !db->h) return NULL;
  char cut[32], end[32];
  jo_iso_fmt(p.now - (time_t)p.window_days * 86400, -1, cut, sizeof cut);
  jo_iso_fmt(p.now, -1, end, sizeof end);

  cz_ev *ev = NULL; long nev = 0, cap = 0;
  cz_map m = {0};
  for (int si = 0; si < 3; si++) {
    sqlite3_stmt *s = NULL;
    if (sqlite3_prepare_v2(db->h, CZ_SQL[si], -1, &s, NULL) != SQLITE_OK) {
      fprintf(stderr, "[conflict-zones] %s: %s\n", CZ_SRC[si], sqlite3_errmsg(db->h));
      continue;
    }
    sqlite3_bind_text(s, 1, cut, -1, SQLITE_TRANSIENT);
    while (sqlite3_step(s) == SQLITE_ROW) {
      const char *ts = (const char *)sqlite3_column_text(s, 3);
      if (!ts || strcmp(ts, end) > 0) continue;        /* future-dated: not in the window */
      double la = sqlite3_column_double(s, 1), lo = sqlite3_column_double(s, 2);
      if (!(la >= -90 && la <= 90 && lo >= -180 && lo <= 180)) continue;
      if (nev == cap) {
        long nc = cap ? cap * 2 : 4096;
        cz_ev *ne = realloc(ev, sizeof *ne * (size_t)nc);
        if (!ne) break;
        ev = ne; cap = nc;
      }
      int r = (int)floor(la / p.cell_deg), c = (int)floor(lo / p.cell_deg);
      int ci = map_add(&m, r, c);
      if (ci < 0) break;
      m.v[ci].count++;
      cz_ev *e = &ev[nev++];
      const char *u = (const char *)sqlite3_column_text(s, 0);
      e->uid = strdup(u ? u : "");
      snprintf(e->ts, sizeof e->ts, "%s", ts);
      e->src = si; e->key = m.v[ci].key; e->lat = la; e->lon = lo;
      S.by_source[si]++;
    }
    sqlite3_finalize(s);
  }
  S.events_read = nev;

  /* hot cells → zones by flood fill over the 8 neighbours */
  int nz = 0;
  int *stack = malloc(sizeof *stack * (size_t)(m.n + 1));
  for (int i = 0; i < m.n && stack; i++) {
    if (m.v[i].count < p.min_events || m.v[i].zone >= 0) continue;
    S.hot_cells++;
    int sp = 0;
    stack[sp++] = i;
    m.v[i].zone = nz;
    while (sp) {
      cz_cell *c = &m.v[stack[--sp]];
      for (int dr = -1; dr <= 1; dr++) for (int dc = -1; dc <= 1; dc++) {
        if (!dr && !dc) continue;
        int nc = c->c + dc;
        int span = (int)llround(360.0 / p.cell_deg);
        int lo_min = (int)floor(-180.0 / p.cell_deg);
        if (nc < lo_min) nc += span; else if (nc >= lo_min + span) nc -= span;  /* antimeridian */
        int j = map_find(&m, cell_key(c->r + dr, nc));
        if (j < 0 || m.v[j].zone >= 0 || m.v[j].count < p.min_events) continue;
        m.v[j].zone = nz;
        S.hot_cells++;
        stack[sp++] = j;
      }
    }
    nz++;
  }
  free(stack);
  S.zones = nz;

  cz_zone *z = calloc((size_t)(nz ? nz : 1), sizeof *z);
  for (int i = 0; i < nz; i++) { z[i].minlat = z[i].minlon = 1e9; z[i].maxlat = z[i].maxlon = -1e9; }
  for (int i = 0; i < m.n; i++) if (m.v[i].zone >= 0) {
    cz_zone *zz = &z[m.v[i].zone];
    zz->cells++;
    double a, b, c, d;
    cell_bounds(&m.v[i], p.cell_deg, &a, &b, &c, &d);
    if (a < zz->minlat) zz->minlat = a;
    if (b < zz->minlon) zz->minlon = b;
    if (c > zz->maxlat) zz->maxlat = c;
    if (d > zz->maxlon) zz->maxlon = d;
  }
  if (nev > 1) qsort(ev, (size_t)nev, sizeof *ev, ev_newer);
  for (long i = 0; i < nev; i++) {
    int ci = map_find(&m, ev[i].key);
    if (ci < 0 || m.v[ci].zone < 0) continue;
    cz_zone *zz = &z[m.v[ci].zone];
    zz->count++;
    zz->by_src[ev[i].src]++;
    zz->slat += ev[i].lat; zz->slon += ev[i].lon;
    if (!zz->last[0]) snprintf(zz->last, sizeof zz->last, "%s", ev[i].ts);   /* newest first */
    snprintf(zz->first, sizeof zz->first, "%s", ev[i].ts);
    if (zz->nsample < CZ_SAMPLE_UIDS) zz->sample[zz->nsample++] = &ev[i];
  }
  char cut_s[32];
  snprintf(cut_s, sizeof cut_s, "%s", cut);
  cz_headlines(db, &p, cut_s, &m, z);

  char method[900];
  cz_method(&p, method, sizeof method);
  cz_ord *order = malloc(sizeof *order * (size_t)(nz ? nz : 1));
  for (int i = 0; i < nz; i++) { order[i].count = z[i].count; order[i].idx = i; }
  if (nz > 1) qsort(order, (size_t)nz, sizeof *order, zone_by_count);

  cJSON *feats = cJSON_CreateArray();
  for (int oi = 0; oi < nz; oi++) {
    int zi = order[oi].idx;
    cz_zone *zz = &z[zi];
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "type", "Feature");
    cJSON *g = cJSON_AddObjectToObject(f, "geometry");
    cJSON_AddStringToObject(g, "type", "MultiPolygon");
    cJSON *mp = cJSON_AddArrayToObject(g, "coordinates");
    cJSON *cells = cJSON_CreateArray();
    cJSON *countries = cJSON_CreateArray();
    char anchor[64] = {0};
    for (int i = 0; i < m.n; i++) if (m.v[i].zone == zi) {
      double a, b, c, d;
      cell_bounds(&m.v[i], p.cell_deg, &a, &b, &c, &d);
      double ring[5][2] = { {b, a}, {d, a}, {d, c}, {b, c}, {b, a} };
      cJSON *poly = cJSON_CreateArray(), *rg = cJSON_CreateArray();
      for (int k = 0; k < 5; k++) {
        cJSON *pt = cJSON_CreateArray();
        cJSON_AddItemToArray(pt, cJSON_CreateNumber(ring[k][0]));
        cJSON_AddItemToArray(pt, cJSON_CreateNumber(ring[k][1]));
        cJSON_AddItemToArray(rg, pt);
      }
      cJSON_AddItemToArray(poly, rg);
      cJSON_AddItemToArray(mp, poly);
      cJSON *co = cJSON_CreateObject();
      cJSON_AddNumberToObject(co, "south", a);
      cJSON_AddNumberToObject(co, "west", b);
      cJSON_AddNumberToObject(co, "events", m.v[i].count);
      cJSON_AddItemToArray(cells, co);
      char k[64];
      snprintf(k, sizeof k, "%d:%d", m.v[i].r, m.v[i].c);
      if (!anchor[0] || strcmp(k, anchor) < 0) snprintf(anchor, sizeof anchor, "%s", k);
      cg_hit h;
      if (countrygeo_at((a + c) / 2, (b + d) / 2, &h) && h.cc) {
        int have = 0; cJSON *x;
        cJSON_ArrayForEach(x, countries) if (!strcmp(x->valuestring, h.cc)) have = 1;
        if (!have) cJSON_AddItemToArray(countries, cJSON_CreateString(h.cc));
      }
    }
    cJSON *pr = cJSON_CreateObject();
    char uid[160];
    /* Identity: the grid and the zone's lowest cell, so a zone that persists
     * from run to run is the same row, updated in place. */
    snprintf(uid, sizeof uid, "conflict-zone|%gdeg|%dd|%s", p.cell_deg, p.window_days, anchor);
    cJSON_AddStringToObject(pr, "uid", uid);
    double clat = zz->count ? zz->slat / zz->count : (zz->minlat + zz->maxlat) / 2;
    double clon = zz->count ? zz->slon / zz->count : (zz->minlon + zz->maxlon) / 2;
    cg_hit ch;
    const char *ccc = countrygeo_at(clat, clon, &ch) ? ch.cc : NULL;
    char title[300];
    snprintf(title, sizeof title, "Conflict events: %d in %d cell%s%s%s (%d days to %.10s)",
             zz->count, zz->cells, zz->cells == 1 ? "" : "s",
             ccc ? ", " : "", ccc ? countrygeo_name(ccc) : "", p.window_days, end);
    cJSON_AddStringToObject(pr, "title", title);
    cJSON_AddStringToObject(pr, "record_type", "conflict-zone");
    cJSON_AddNumberToObject(pr, "event_count", zz->count);
    cJSON_AddNumberToObject(pr, "cell_count", zz->cells);
    cJSON_AddNumberToObject(pr, "events_per_cell", zz->cells ? (double)zz->count / zz->cells : 0);
    cJSON *bs = cJSON_AddObjectToObject(pr, "events_by_source");
    for (int si = 0; si < 3; si++) cJSON_AddNumberToObject(bs, CZ_SRC[si], (double)zz->by_src[si]);
    cJSON *srcs = cJSON_AddArrayToObject(pr, "sources");
    for (int si = 0; si < 3; si++) if (zz->by_src[si]) cJSON_AddItemToArray(srcs, cJSON_CreateString(CZ_SRC[si]));
    cJSON_AddStringToObject(pr, "first_event_at", zz->first);
    cJSON_AddStringToObject(pr, "last_event_at", zz->last);
    cJSON_AddStringToObject(pr, "published_at", zz->last);
    cJSON *w = cJSON_AddObjectToObject(pr, "window");
    cJSON_AddStringToObject(w, "from", cut);
    cJSON_AddStringToObject(w, "to", end);
    cJSON_AddNumberToObject(w, "days", p.window_days);
    cJSON *pa = cJSON_AddObjectToObject(pr, "parameters");
    cJSON_AddNumberToObject(pa, "cell_deg", p.cell_deg);
    cJSON_AddNumberToObject(pa, "min_events_per_cell", p.min_events);
    cJSON_AddStringToObject(pr, "method", method);
    cJSON *ce = cJSON_AddObjectToObject(pr, "centroid");
    cJSON_AddNumberToObject(ce, "lat", round(clat * 1e4) / 1e4);
    cJSON_AddNumberToObject(ce, "lon", round(clon * 1e4) / 1e4);
    cJSON_AddStringToObject(ce, "basis", "mean of the zone's event coordinates");
    if (ccc) cJSON_AddStringToObject(pr, "country_iso2", ccc);
    else cJSON_AddNullToObject(pr, "country_iso2");
    cJSON_AddItemToObject(pr, "countries", countries);
    cJSON_AddItemToObject(pr, "cells", cells);
    cJSON *su = cJSON_AddArrayToObject(pr, "sample_event_uids");
    for (int k = 0; k < zz->nsample; k++) cJSON_AddItemToArray(su, cJSON_CreateString(zz->sample[k]->uid));
    cJSON_AddStringToObject(pr, "sample_basis", "the zone's newest events");
    cJSON_AddNumberToObject(pr, "headline_count", zz->headlines);
    cJSON_AddItemToObject(pr, "headlines", zz->heads ? zz->heads : cJSON_CreateArray());
    zz->heads = NULL;
    cJSON_AddStringToObject(pr, "headline_basis",
      "stored news-geotagged / telegram-geotagged rows placed inside one of the "
      "zone's cells within the window, newest first; rows placed only at a "
      "country centroid are not counted");
    cJSON_AddStringToObject(pr, "geo_precision", "grid-cell");
    cJSON_AddStringToObject(pr, "link", "https://www.gdeltproject.org/");
    cJSON_AddItemToObject(f, "properties", pr);
    cJSON_AddItemToArray(feats, f);
  }
  for (long i = 0; i < nev; i++) free(ev[i].uid);
  for (int i = 0; i < nz; i++) cJSON_Delete(z[i].heads);
  free(ev); free(m.v); free(m.slot); free(z); free(order);
  if (st) *st = S;
  return feats;
}
