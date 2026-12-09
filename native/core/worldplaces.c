/* core/worldplaces.c — the GeoNames place index. Contract in worldplaces.h.
 *
 * Ported from OSIRIS src/lib/places.ts + places-server.ts (MIT) by way of the
 * stale Node port (server/src/world/places/places.js): same ranking rules —
 * nearest town weighs distance against the cube root of population, search
 * ranks exact > prefix > word-inside then size (or size over distance near a
 * point), countries and regions sit at the spherical middle of their towns.
 * The difference: the list is read from the rows the `world-geonames-places`
 * feed stored, so the index exists only once GeoNames has actually been
 * fetched (rule 1), and nothing is shipped in the tree. */
#include "worldplaces.h"
#include "../third_party/sqlite3.h"
#include <ctype.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define WP_SOURCE   "world-geonames-places"
#define WP_TTL_S    (6 * 3600)
#define WP_EMPTY_RETRY_S 60
#define WP_GEOTAG_MIN_POP 100000

typedef struct {
  char  *name, *key, *region, *country;   /* key = folded (ascii) name */
  char   cc[4], fcode[12], kind[12];
  long   geonameid, pop;
  double lat, lon;
  int    capital, skip;                    /* skip: PPLX/PPLH/… (sections, ruins) */
} wp_row;

typedef struct wp_index {
  wp_row *rows; int n;          /* towns first [0, ntowns), then areas       */
  int ntowns;
  int *geotag; int ngeotag;     /* indices usable for text geotagging        */
  time_t built;
  int refs;                     /* readers holding it                        */
  int retired;                  /* replaced: freed when the last reader goes */
} wp_index;

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static wp_index *g_ix;
static int g_dirty;

static void ix_free(wp_index *ix) {
  if (!ix) return;
  for (int i = 0; i < ix->n; i++) {
    free(ix->rows[i].name); free(ix->rows[i].key);
    free(ix->rows[i].region); free(ix->rows[i].country);
  }
  free(ix->rows); free(ix->geotag); free(ix);
}

/* ASCII lower-case copy, apostrophes as spaces; byte offsets are preserved,
 * which geotagging relies on. Non-ASCII bytes are kept (asciiname is the
 * folded spelling GeoNames itself publishes). */
static char *fold_dup(const char *s) {
  size_t n = strlen(s ? s : "");
  char *o = malloc(n + 1);
  if (!o) return NULL;
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)s[i];
    o[i] = (c == '\'' || c == '`') ? ' ' : (char)tolower(c);
  }
  o[n] = 0;
  return o;
}

static const char *col(sqlite3_stmt *st, int i) {
  const unsigned char *t = sqlite3_column_text(st, i);
  return t ? (const char *)t : "";
}

/* Sections of a city and places that no longer exist are not towns to name
 * (OSIRIS SKIP). They stay stored; the index only does not answer with them. */
static int is_skip_code(const char *fc) {
  static const char *S[] = { "PPLX", "PPLH", "PPLQ", "PPLW", "PPLCH", NULL };
  for (int i = 0; S[i]; i++) if (!strcmp(fc, S[i])) return 1;
  return 0;
}

/* Words that are place names AND ordinary English (or a person's name in a
 * headline): never geotag on these. */
static int is_common_word(const char *key) {
  static const char *W[] = { "nice", "mobile", "reading", "split", "bath",
    "sale", "most", "police", "victoria", "university", "college", "union",
    "independence", "liberty", "progress", "opportunity", "deal", "march",
    "august", "orange", "lincoln", "washington", "jackson", "hope",
    "concord", "commerce", "industry", "enterprise", "temple", "mission",
    "aurora", "phoenix", "columbia", "jordan", "chad", "same", "date",
    "male", "goes", "wells", "best", "batman", "bend", "eagle", "sandy",
    "trump", "biden", "price", "media", "boom", "mali", "carmel", "bristol",
    "york", "hamilton", "kingston", "richmond", "salem", NULL };
  for (int i = 0; W[i]; i++) if (!strcmp(key, W[i])) return 1;
  return 0;
}

static double km_between(double la1, double lo1, double la2, double lo2) {
  double dlo = lo2 - lo1;
  if (dlo > 180) dlo -= 360; else if (dlo < -180) dlo += 360;
  double c = cos(((la1 + la2) / 2) * M_PI / 180);
  return 111.2 * hypot(la2 - la1, dlo * c);
}

typedef struct { double x, y, z; long pop; int n; char cc[4]; char a1[24];
                 char name[128]; char country[96]; } wp_acc;

static void acc_push(wp_acc **v, int *n, int *cap, const wp_acc *a) {
  if (!a->n || !a->name[0]) return;
  if (*n == *cap) {
    int nc = *cap ? *cap * 2 : 4096;
    wp_acc *nv = realloc(*v, sizeof *nv * (size_t)nc);
    if (!nv) return;
    *v = nv; *cap = nc;
  }
  (*v)[(*n)++] = *a;
}

static wp_index *ix_build(db_handle *db) {
  if (!db || !db->h) return NULL;
  sqlite3_stmt *st = NULL;
  /* ORDER BY country, region so the same pass accumulates the areas. */
  const char *sql =
    "SELECT lat, lon, json_extract(properties,'$.name'),"
    " json_extract(properties,'$.asciiname'), json_extract(properties,'$.country_code'),"
    " json_extract(properties,'$.admin1_code'), json_extract(properties,'$.population'),"
    " json_extract(properties,'$.feature_code'), json_extract(properties,'$.geonameid'),"
    " json_extract(properties,'$.country_name'), json_extract(properties,'$.admin1_name')"
    " FROM intel_items WHERE source_id = '" WP_SOURCE "'"
    " AND record_type = 'geonames-place' AND lat IS NOT NULL AND lon IS NOT NULL"
    " ORDER BY 5, 6";
  if (sqlite3_prepare_v2(db->h, sql, -1, &st, NULL) != SQLITE_OK) return NULL;
  wp_index *ix = calloc(1, sizeof *ix);
  if (!ix) { sqlite3_finalize(st); return NULL; }
  int cap = 0;
  wp_acc cur_c, cur_r;
  memset(&cur_c, 0, sizeof cur_c); memset(&cur_r, 0, sizeof cur_r);
  wp_acc *areas = NULL; int na = 0, acap = 0;
  while (sqlite3_step(st) == SQLITE_ROW) {
    if (ix->n == cap) {
      int nc = cap ? cap * 2 : 65536;
      wp_row *nr = realloc(ix->rows, sizeof *nr * (size_t)nc);
      if (!nr) break;
      ix->rows = nr; cap = nc;
    }
    wp_row *r = &ix->rows[ix->n];
    memset(r, 0, sizeof *r);
    r->lat = sqlite3_column_double(st, 0);
    r->lon = sqlite3_column_double(st, 1);
    r->name = strdup(col(st, 2));
    const char *an = col(st, 3);
    r->key = fold_dup(*an ? an : r->name);
    snprintf(r->cc, sizeof r->cc, "%s", col(st, 4));
    const char *a1 = col(st, 5);
    r->pop = atol(col(st, 6));
    snprintf(r->fcode, sizeof r->fcode, "%s", col(st, 7));
    r->geonameid = atol(col(st, 8));
    r->country = strdup(col(st, 9));
    r->region = strdup(col(st, 10));
    r->capital = !strcmp(r->fcode, "PPLC");
    r->skip = is_skip_code(r->fcode);
    snprintf(r->kind, sizeof r->kind, "city");
    ix->n++;
    if (r->skip) continue;
    /* Countries and first-level regions: the spherical middle of their towns,
     * with their towns' people. Derived from stored towns, `kind` says so. */
    if (strcmp(cur_c.cc, r->cc)) {
      acc_push(&areas, &na, &acap, &cur_c); memset(&cur_c, 0, sizeof cur_c);
      snprintf(cur_c.cc, sizeof cur_c.cc, "%s", r->cc);
      snprintf(cur_c.name, sizeof cur_c.name, "%s", r->country);
      snprintf(cur_c.country, sizeof cur_c.country, "%s", r->country);
    }
    if (strcmp(cur_r.cc, r->cc) || strcmp(cur_r.a1, a1)) {
      acc_push(&areas, &na, &acap, &cur_r); memset(&cur_r, 0, sizeof cur_r);
      snprintf(cur_r.cc, sizeof cur_r.cc, "%s", r->cc);
      snprintf(cur_r.a1, sizeof cur_r.a1, "%s", a1);
      snprintf(cur_r.name, sizeof cur_r.name, "%s", *a1 ? r->region : "");
      snprintf(cur_r.country, sizeof cur_r.country, "%s", r->country);
    }
    double la = r->lat * M_PI / 180, lo = r->lon * M_PI / 180;
    wp_acc *g[2] = { &cur_c, &cur_r };
    for (int k = 0; k < 2; k++) {
      g[k]->x += cos(la) * cos(lo); g[k]->y += cos(la) * sin(lo);
      g[k]->z += sin(la); g[k]->pop += r->pop; g[k]->n++;
    }
  }
  sqlite3_finalize(st);
  acc_push(&areas, &na, &acap, &cur_c);
  acc_push(&areas, &na, &acap, &cur_r);
  ix->ntowns = ix->n;
  if (na) {
    wp_row *nr = realloc(ix->rows, sizeof *nr * (size_t)(ix->n + na));
    if (nr) {
      ix->rows = nr;
      for (int i = 0; i < na; i++) {
        wp_row *r = &ix->rows[ix->n++];
        memset(r, 0, sizeof *r);
        r->lon = atan2(areas[i].y, areas[i].x) * 180 / M_PI;
        r->lat = atan2(areas[i].z, hypot(areas[i].x, areas[i].y)) * 180 / M_PI;
        r->name = strdup(areas[i].name);
        r->key = fold_dup(areas[i].name);
        snprintf(r->cc, sizeof r->cc, "%s", areas[i].cc);
        r->country = strdup(areas[i].country);
        int is_region = areas[i].a1[0] != 0;
        r->region = strdup(is_region ? areas[i].name : "");
        r->pop = areas[i].pop;
        snprintf(r->kind, sizeof r->kind, "%s", is_region ? "region" : "country");
      }
    }
  }
  free(areas);

  ix->geotag = malloc(sizeof(int) * (size_t)(ix->n + 1));
  for (int i = 0; ix->geotag && i < ix->n; i++) {
    wp_row *r = &ix->rows[i];
    if (r->skip || !r->key || strlen(r->key) < 4 || is_common_word(r->key)) continue;
    if (!strcmp(r->kind, "country") ||
        (!strcmp(r->kind, "city") && r->pop >= WP_GEOTAG_MIN_POP))
      ix->geotag[ix->ngeotag++] = i;
  }
  ix->built = time(NULL);
  return ix;
}

/* Take a reference to the current index, (re)building it when absent,
 * invalidated, older than WP_TTL_S, or empty for more than a minute. NULL
 * only when the database cannot be read. */
static wp_index *ix_acquire(db_handle *db) {
  pthread_mutex_lock(&g_mu);
  time_t now = time(NULL);
  int need = !g_ix || g_dirty || now - g_ix->built > WP_TTL_S ||
             (g_ix->ntowns == 0 && now - g_ix->built > WP_EMPTY_RETRY_S);
  if (need) {
    wp_index *nx = ix_build(db);
    if (nx) {
      if (g_ix) { if (g_ix->refs == 0) ix_free(g_ix); else g_ix->retired = 1; }
      g_ix = nx; g_dirty = 0;
    }
  }
  wp_index *ix = g_ix;
  if (ix) ix->refs++;
  pthread_mutex_unlock(&g_mu);
  return ix;
}

static void ix_release(wp_index *ix) {
  if (!ix) return;
  pthread_mutex_lock(&g_mu);
  ix->refs--;
  if (ix->retired && ix->refs == 0) ix_free(ix);
  pthread_mutex_unlock(&g_mu);
}

void worldplaces_invalidate(void) {
  pthread_mutex_lock(&g_mu);
  g_dirty = 1;
  pthread_mutex_unlock(&g_mu);
}

static void fill(const wp_row *r, worldplaces_hit *o, double km) {
  memset(o, 0, sizeof *o);
  snprintf(o->name, sizeof o->name, "%s", r->name ? r->name : "");
  snprintf(o->region, sizeof o->region, "%s", r->region ? r->region : "");
  snprintf(o->country, sizeof o->country, "%s", r->country ? r->country : "");
  snprintf(o->country_code, sizeof o->country_code, "%s", r->cc);
  snprintf(o->kind, sizeof o->kind, "%s", r->kind);
  snprintf(o->feature_code, sizeof o->feature_code, "%s", r->fcode);
  o->geonameid = r->geonameid; o->population = r->pop;
  o->lat = round(r->lat * 1e5) / 1e5; o->lon = round(r->lon * 1e5) / 1e5;
  o->distance_km = km; o->capital = r->capital;
}

int worldplaces_size(db_handle *db) {
  wp_index *ix = ix_acquire(db);
  int n = ix ? ix->ntowns : 0;
  ix_release(ix);
  return n;
}

int worldplaces_nearest(db_handle *db, double lat, double lon, double max_km,
                        worldplaces_hit *out) {
  if (!out || !isfinite(lat) || !isfinite(lon) || fabs(lat) > 90 || fabs(lon) > 180)
    return 0;
  if (max_km <= 0) max_km = 50;
  wp_index *ix = ix_acquire(db);
  if (!ix) return 0;
  double band = max_km / 111.0, best = INFINITY, bkm = 0;
  int bi = -1;
  for (int i = 0; i < ix->ntowns; i++) {
    const wp_row *t = &ix->rows[i];
    if (t->skip) continue;
    double dl = t->lat - lat;
    if (dl > band || dl < -band) continue;
    double km = km_between(lat, lon, t->lat, t->lon);
    if (km > max_km) continue;
    double s = km / cbrt(t->pop > 1 ? (double)t->pop : 1.0);
    if (s < best) { best = s; bi = i; bkm = km; }
  }
  if (bi >= 0) fill(&ix->rows[bi], out, round(bkm * 100) / 100);
  ix_release(ix);
  return bi >= 0;
}

typedef struct { int i, rank, kind; double w; } wp_cand;
static int cand_cmp(const void *a, const void *b) {
  const wp_cand *x = a, *y = b;
  if (x->rank != y->rank) return x->rank - y->rank;
  if (x->kind != y->kind) return x->kind - y->kind;
  return (y->w > x->w) - (y->w < x->w);
}

int worldplaces_search(db_handle *db, const char *q, int has_near,
                       double near_lat, double near_lon,
                       worldplaces_hit *out, int cap) {
  if (!q || !out || cap <= 0) return 0;
  char *f = fold_dup(q);
  if (!f) return 0;
  char *s = f; while (*s == ' ') s++;
  size_t L = strlen(s); while (L && s[L - 1] == ' ') s[--L] = 0;
  if (L < 2 || L > 120) { free(f); return 0; }
  wp_index *ix = ix_acquire(db);
  if (!ix) { free(f); return 0; }
  wp_cand *c = NULL; int nc = 0, ccap = 0;
  char sp[128], dash[128];
  snprintf(sp, sizeof sp, " %s", s); snprintf(dash, sizeof dash, "-%s", s);
  for (int i = 0; i < ix->n; i++) {
    const wp_row *p = &ix->rows[i];
    if (p->skip || !p->key) continue;
    int rank = !strcmp(p->key, s) ? 0 : !strncmp(p->key, s, L) ? 1
             : (strstr(p->key, sp) || strstr(p->key, dash)) ? 2 : -1;
    if (rank < 0) continue;
    if (nc == ccap) {
      int ncap = ccap ? ccap * 2 : 256;
      wp_cand *nv = realloc(c, sizeof *nv * (size_t)ncap);
      if (!nv) break;
      c = nv; ccap = ncap;
    }
    double w = (double)p->pop;
    if (has_near) {
      double d = km_between(near_lat, near_lon, p->lat, p->lon);
      w = (w + 1) / (1 + (d / 300) * (d / 300));
    }
    /* Two places of one name, no `near`: a country, then a city, then a
     * region (OSIRIS KIND_ORDER: "Lisbon" is the city, not its district). */
    int kind = (!has_near && rank == 0)
      ? (!strcmp(p->kind, "country") ? 0 : !strcmp(p->kind, "city") ? 1 : 2) : 0;
    c[nc++] = (wp_cand){ i, rank, kind, w };
  }
  if (nc) qsort(c, (size_t)nc, sizeof *c, cand_cmp);
  int n = nc < cap ? nc : cap;
  for (int k = 0; k < n; k++) {
    const wp_row *p = &ix->rows[c[k].i];
    fill(p, &out[k], has_near
         ? round(km_between(near_lat, near_lon, p->lat, p->lon) * 100) / 100 : 0);
  }
  free(c);
  ix_release(ix);
  free(f);
  return n;
}

int worldplaces_geotag_text(db_handle *db, const char *text,
                            worldplaces_hit *out) {
  if (!text || !*text || !out) return 0;
  char *ft = fold_dup(text);
  if (!ft) return 0;
  wp_index *ix = ix_acquire(db);
  if (!ix) { free(ft); return 0; }
  int best_town = -1, best_country = -1;
  for (int k = 0; k < ix->ngeotag; k++) {
    const wp_row *p = &ix->rows[ix->geotag[k]];
    size_t kl = strlen(p->key);
    for (const char *h = strstr(ft, p->key); h; h = strstr(h + 1, p->key)) {
      size_t off = (size_t)(h - ft);
      unsigned char before = off ? (unsigned char)ft[off - 1] : ' ';
      unsigned char after = (unsigned char)ft[off + kl];
      if (isalnum(before) || isalnum(after) || after >= 0x80 || before >= 0x80)
        continue;                                   /* whole word only */
      if (!isupper((unsigned char)text[off])) continue;  /* a proper noun */
      int *slot = !strcmp(p->kind, "country") ? &best_country : &best_town;
      if (*slot < 0 || ix->rows[*slot].pop < p->pop) *slot = ix->geotag[k];
      break;
    }
  }
  int pick = best_town >= 0 ? best_town : best_country;
  if (pick >= 0) fill(&ix->rows[pick], out, 0);
  ix_release(ix);
  free(ft);
  return pick >= 0;
}

char *worldplaces_country_info_json(db_handle *db, const char *iso2) {
  if (!db || !db->h || !iso2 || strlen(iso2) != 2) return NULL;
  sqlite3_stmt *st = NULL;
  if (sqlite3_prepare_v2(db->h,
      "SELECT properties FROM intel_items WHERE source_id = '" WP_SOURCE "'"
      " AND record_type = 'geonames-country'"
      " AND json_extract(properties,'$.iso') = upper(?) LIMIT 1",
      -1, &st, NULL) != SQLITE_OK) return NULL;
  sqlite3_bind_text(st, 1, iso2, -1, SQLITE_TRANSIENT);
  char *out = NULL;
  if (sqlite3_step(st) == SQLITE_ROW) {
    const unsigned char *t = sqlite3_column_text(st, 0);
    if (t) out = strdup((const char *)t);
  }
  sqlite3_finalize(st);
  return out;
}
