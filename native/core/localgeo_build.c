/* core/localgeo_build.c — build the local geocoder's index (localgeo_db.h).
 *
 * Streams every input once: the 1.6 GB GeoNames text is inflated through
 * zip_stream_lines()'s window, never whole. Tables are filled without
 * indexes and indexed at the end (one sort each), in a file of its own.
 *
 * What is kept from GeoNames: feature class P (populated places) and A
 * (administrative divisions, which include the countries, PCL*). Classes H,
 * T, S, L, R, U, V (water, terrain, spots, areas, roads, undersea,
 * vegetation) are not places an address names; they stay in the download. */
#include "localgeo.h"
#include "localgeo_db.h"
#include "crs.h"
#include "../lib/zipread.h"
#include "../third_party/sqlite3.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <iconv.h>
#include <math.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* bounded copy; truncates on a UTF-8 boundary-agnostic byte limit, always NUL-terminates */
/* snprintf whose truncation is intended (a bounded field): the result is
 * read, which is what -Wformat-truncation asks of a deliberate cut */
__attribute__((format(printf, 3, 4)))
static void SNPF(char *d, size_t cap, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(d, cap, fmt, ap);
  va_end(ap);
}

static void scpy(char *d, size_t cap, const char *s) {
  if (!cap) return;
  size_t n = s ? strlen(s) : 0;
  if (n >= cap) n = cap - 1;
  if (n) memcpy(d, s, n);
  d[n] = 0;
}

static const char *SCHEMA =
  "PRAGMA journal_mode=OFF; PRAGMA synchronous=OFF; PRAGMA cache_size=-262144;"
  "PRAGMA temp_store=FILE;"
  "CREATE TABLE meta(k TEXT PRIMARY KEY, v TEXT);"
  "CREATE TABLE dataset(name TEXT PRIMARY KEY, url TEXT, licence TEXT,"
  "  attribution TEXT, bytes INTEGER, rows INTEGER, last_modified TEXT, built_at TEXT);"
  "CREATE TABLE country(cc TEXT PRIMARY KEY, iso3 TEXT, name TEXT, postal_regex TEXT);"
  "CREATE TABLE cname(key TEXT, cc TEXT);"
  "CREATE TABLE place(id INTEGER PRIMARY KEY, cc TEXT, fclass TEXT, fcode TEXT,"
  "  a1 TEXT, a2 TEXT, a3 TEXT, a4 TEXT, pop INTEGER, lat REAL, lon REAL, name TEXT);"
  "CREATE TABLE pname(key TEXT, cc TEXT, pid INTEGER);"
  "CREATE TABLE admin_name(cc TEXT, level INTEGER, code TEXT, key TEXT, name TEXT);"
  "CREATE TABLE postal(cc TEXT, key TEXT, code TEXT, place TEXT, pkey TEXT,"
  "  a1name TEXT, a1code TEXT, a2name TEXT, a2code TEXT, lat REAL, lon REAL, acc INTEGER);"
  "CREATE TABLE jp_city(pref TEXT, city TEXT, ckey TEXT);"
  "CREATE TABLE jp_town(pref TEXT, city TEXT, tkey TEXT, town TEXT, lat REAL, lon REAL, code TEXT);"
  "CREATE TABLE jp_block(pref TEXT, city TEXT, tkey TEXT, town TEXT, koaza TEXT,"
  "  block TEXT, lat REAL, lon REAL, rsdt INTEGER);";

static const char *INDEXES =
  "CREATE INDEX pname_k ON pname(key, cc);"
  "CREATE INDEX place_code ON place(cc, fcode, a1, a2, a4);"
  "CREATE INDEX admin_k ON admin_name(cc, level, key);"
  "CREATE INDEX admin_k2 ON admin_name(level, key);"
  "CREATE INDEX cname_k ON cname(key);"
  "CREATE INDEX postal_k ON postal(key, cc);"
  "CREATE INDEX jp_city_k ON jp_city(pref, ckey);"
  "CREATE INDEX jp_city_k2 ON jp_city(ckey);"
  "CREATE INDEX jp_block_k ON jp_block(pref, city, tkey, block);"
  "ANALYZE;";

typedef struct { char *p; size_t n; int mapped; } fbuf;

static int fmap(const char *path, fbuf *b) {
  memset(b, 0, sizeof *b);
  if (!path) return -1;
  int fd = open(path, O_RDONLY);
  if (fd < 0) return -1;
  struct stat sb;
  if (fstat(fd, &sb) != 0 || sb.st_size <= 0) { close(fd); return -1; }
  void *m = mmap(NULL, (size_t)sb.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
  close(fd);
  if (m == MAP_FAILED) return -1;
  b->p = m; b->n = (size_t)sb.st_size; b->mapped = 1;
  return 0;
}
static void funmap(fbuf *b) { if (b->mapped) munmap(b->p, b->n); memset(b, 0, sizeof *b); }

static int tsv_split(char *line, char **f, int cap) {
  int n = 0;
  char *p = line;
  while (n < cap) {
    f[n++] = p;
    char *t = strchr(p, '\t');
    if (!t) break;
    *t = 0; p = t + 1;
  }
  return n;
}

/* one CSV line (RFC-4180 quotes, no embedded newlines in these files) */
static int csv_split(char *line, char **f, int cap) {
  int n = 0;
  char *p = line, *w;
  while (n < cap) {
    if (*p == '"') {
      p++;
      f[n++] = w = p;
      for (;;) {
        if (!*p) break;
        if (*p == '"' && p[1] == '"') { *w++ = '"'; p += 2; continue; }
        if (*p == '"') { p++; break; }
        *w++ = *p++;
      }
      *w = 0;
      while (*p && *p != ',') p++;
    } else {
      f[n++] = p;
      while (*p && *p != ',') p++;
    }
    if (*p != ',') { if (*p) *p = 0; break; }
    *p++ = 0;
  }
  return n;
}

typedef struct {
  sqlite3 *h;
  sqlite3_stmt *place, *pname, *cname, *admin, *postal, *city, *town, *block;
  lg_build_stats *st;
  const char *skip_postal_cc[8];     /* countries the *_full files replace */
  int nskip;
  iconv_t cv;
  char line_utf8[8192];
  int isj_kind;                      /* 'a' or 'b' */
  long long rows_this_file;
} bctx;

static void bt(sqlite3_stmt *s, int i, const char *v) {
  if (v && *v) sqlite3_bind_text(s, i, v, -1, SQLITE_TRANSIENT);
  else sqlite3_bind_null(s, i);
}
static void bt0(sqlite3_stmt *s, int i, const char *v) {    /* "" kept */
  sqlite3_bind_text(s, i, v ? v : "", -1, SQLITE_TRANSIENT);
}
static int step_reset(sqlite3_stmt *s) {
  int rc = sqlite3_step(s);
  sqlite3_reset(s);
  return rc == SQLITE_DONE ? 0 : -1;
}

/* ── GeoNames allCountries ─────────────────────────────────────────────── */
typedef struct { char k[16][160]; int n; } keyset;
static void ks_add(keyset *ks, const char *name) {
  if (ks->n >= 16 || !name || !*name) return;
  char k[160];
  lg_key(name, k, sizeof k);
  if (!k[0]) return;
  for (int i = 0; i < ks->n; i++) if (!strcmp(ks->k[i], k)) return;
  scpy(ks->k[ks->n++], sizeof ks->k[0], k);
}

static int alt_ok(const char *a, size_t L) {
  if (L < 2 || L > 100) return 0;
  if (memchr(a, ':', L) || memchr(a, '/', L)) return 0;
  int digits = 1;
  for (size_t i = 0; i < L; i++) if (!isdigit((unsigned char)a[i])) { digits = 0; break; }
  return !digits;
}

static int gn_line(char *line, size_t n, void *ud) {
  (void)n;
  bctx *b = ud;
  char *f[19];
  int nf = tsv_split(line, f, 19);
  if (nf < 15) { b->st->bad_lines++; return 0; }
  const char *fc = f[6];
  if (strcmp(fc, "P") && strcmp(fc, "A")) return 0;
  char *e1, *e2;
  double lat = strtod(f[4], &e1), lon = strtod(f[5], &e2);
  if (e1 == f[4] || e2 == f[5] || !isfinite(lat) || !isfinite(lon)) { b->st->bad_lines++; return 0; }
  long long id = atoll(f[0]);
  sqlite3_stmt *s = b->place;
  sqlite3_bind_int64(s, 1, id);
  bt(s, 2, f[8]); bt(s, 3, fc); bt(s, 4, f[7]);
  bt(s, 5, f[10]); bt(s, 6, f[11]); bt(s, 7, f[12]); bt(s, 8, f[13]);
  sqlite3_bind_int64(s, 9, atoll(f[14]));
  sqlite3_bind_double(s, 10, lat); sqlite3_bind_double(s, 11, lon);
  bt(s, 12, f[1]);
  if (step_reset(s) != 0) { b->st->bad_lines++; return 0; }
  b->st->places++;
  keyset ks; ks.n = 0;
  ks_add(&ks, f[1]); ks_add(&ks, f[2]);
  /* alternate names: comma-separated, unlabeled */
  for (char *a = f[3]; a && *a; ) {
    char *c = strchr(a, ',');
    size_t L = c ? (size_t)(c - a) : strlen(a);
    if (alt_ok(a, L)) { char t[128]; SNPF(t, sizeof t, "%.*s", (int)L, a); ks_add(&ks, t); }
    a = c ? c + 1 : NULL;
  }
  for (int i = 0; i < ks.n; i++) {
    bt0(b->pname, 1, ks.k[i]); bt0(b->pname, 2, f[8]);
    sqlite3_bind_int64(b->pname, 3, id);
    if (step_reset(b->pname) == 0) b->st->names++;
  }
  /* country names (PCL*, TERR) and admin names for the code tables */
  int pcl = !strncmp(f[7], "PCL", 3) || !strcmp(f[7], "TERR");
  int adm1 = !strcmp(f[7], "ADM1"), adm2 = !strcmp(f[7], "ADM2");
  for (int i = 0; i < ks.n; i++) {
    if (pcl) { bt0(b->cname, 1, ks.k[i]); bt0(b->cname, 2, f[8]); step_reset(b->cname); }
    if ((adm1 && f[10][0]) || (adm2 && f[10][0] && f[11][0])) {
      char code[64];
      if (adm1) scpy(code, sizeof code, f[10]);
      else SNPF(code, sizeof code, "%s.%s", f[10], f[11]);
      bt0(b->admin, 1, f[8]); sqlite3_bind_int(b->admin, 2, adm1 ? 1 : 2);
      bt0(b->admin, 3, code); bt0(b->admin, 4, ks.k[i]); bt0(b->admin, 5, f[1]);
      if (step_reset(b->admin) == 0) b->st->admin_names++;
    }
  }
  return 0;
}

/* ── small text files ──────────────────────────────────────────────────── */
static char *slurp(const char *path, size_t *len) {
  fbuf fb;
  if (fmap(path, &fb) != 0) return NULL;
  char *o = malloc(fb.n + 1);
  if (o) { memcpy(o, fb.p, fb.n); o[fb.n] = 0; if (len) *len = fb.n; }
  funmap(&fb);
  return o;
}

static void admin_insert(bctx *b, const char *cc, int level, const char *code,
                         const char *name) {
  char k[160];
  lg_key(name, k, sizeof k);
  if (!k[0]) return;
  bt0(b->admin, 1, cc); sqlite3_bind_int(b->admin, 2, level);
  bt0(b->admin, 3, code); bt0(b->admin, 4, k); bt0(b->admin, 5, name);
  if (step_reset(b->admin) == 0) b->st->admin_names++;
}

static int load_country_info(bctx *b, const char *path) {
  char *t = slurp(path, NULL);
  if (!t) return -1;
  sqlite3_stmt *s = NULL;
  sqlite3_prepare_v2(b->h, "INSERT OR REPLACE INTO country VALUES(?1,?2,?3,?4)", -1, &s, NULL);
  char *save = NULL;
  for (char *ln = strtok_r(t, "\n", &save); ln; ln = strtok_r(NULL, "\n", &save)) {
    if (ln[0] == '#' || !ln[0]) continue;
    size_t L = strlen(ln);
    if (L && ln[L - 1] == '\r') ln[L - 1] = 0;
    char *f[19];
    int nf = tsv_split(ln, f, 19);
    if (nf < 15 || strlen(f[0]) != 2) continue;
    bt(s, 1, f[0]); bt(s, 2, f[1]); bt(s, 3, f[4]); bt(s, 4, f[14]);
    if (step_reset(s) == 0) b->st->countries++;
    const char *names[3] = { f[0], f[1], f[4] };
    for (int i = 0; i < 3; i++) {
      char k[160];
      lg_key(names[i], k, sizeof k);
      if (!k[0]) continue;
      bt0(b->cname, 1, k); bt0(b->cname, 2, f[0]);
      step_reset(b->cname);
    }
  }
  sqlite3_finalize(s);
  free(t);
  return 0;
}

/* admin1CodesASCII: "US.OR\tOregon\tOregon\t5744337";
 * admin2Codes:      "US.CA.001\tAlameda County\tAlameda County\t5322745" */
static int load_admin(bctx *b, const char *path, int level) {
  char *t = slurp(path, NULL);
  if (!t) return -1;
  char *save = NULL;
  for (char *ln = strtok_r(t, "\n", &save); ln; ln = strtok_r(NULL, "\n", &save)) {
    size_t L = strlen(ln);
    if (L && ln[L - 1] == '\r') ln[L - 1] = 0;
    char *f[4];
    int nf = tsv_split(ln, f, 4);
    if (nf < 3) continue;
    char *dot = strchr(f[0], '.');
    if (!dot || dot - f[0] != 2) continue;
    char cc[3] = { f[0][0], f[0][1], 0 };
    const char *code = dot + 1;
    admin_insert(b, cc, level, code, f[1]);
    if (strcmp(f[1], f[2])) admin_insert(b, cc, level, code, f[2]);
    if (level == 1) {
      /* an alphabetic code IS how rows spell it (US "OR", CA "ON") */
      int alpha = strlen(code) >= 2;
      for (const char *p = code; *p; p++) if (!isalpha((unsigned char)*p)) alpha = 0;
      if (alpha) admin_insert(b, cc, 1, code, code);
    } else {
      /* "Alameda County" is "ALAMEDA" in a row's COUNTY field */
      static const char *SUF[] = { " County", " Parish", " Borough", " Census Area",
        " Municipality", " City and Borough", " Département", " District", NULL };
      for (int i = 0; SUF[i]; i++) {
        size_t nl = strlen(f[1]), sl = strlen(SUF[i]);
        if (nl > sl && !strcmp(f[1] + nl - sl, SUF[i])) {
          char shortn[160];
          SNPF(shortn, sizeof shortn, "%.*s", (int)(nl - sl), f[1]);
          admin_insert(b, cc, 2, code, shortn);
        }
      }
    }
  }
  free(t);
  return 0;
}

/* ── GeoNames postal ───────────────────────────────────────────────────── */
static void postcode_key(const char *in, char *out, size_t cap) {
  size_t o = 0;
  for (const unsigned char *p = (const unsigned char *)in; *p && o + 1 < cap; p++)
    if (isalnum(*p)) out[o++] = (char)toupper(*p);
  out[o] = 0;
}

static int postal_line(char *line, size_t n, void *ud) {
  (void)n;
  bctx *b = ud;
  char *f[12];
  int nf = tsv_split(line, f, 12);
  if (nf < 11) { b->st->bad_lines++; return 0; }
  for (int i = 0; i < b->nskip; i++) if (!strcmp(f[0], b->skip_postal_cc[i])) return 0;
  char *e1, *e2;
  double lat = strtod(f[9], &e1), lon = strtod(f[10], &e2);
  if (e1 == f[9] || e2 == f[10] || !isfinite(lat) || !isfinite(lon) ||
      (lat == 0 && lon == 0)) { b->st->bad_lines++; return 0; }
  char key[40], pk[160];
  postcode_key(f[1], key, sizeof key);
  if (!key[0]) return 0;
  lg_key(f[2], pk, sizeof pk);
  sqlite3_stmt *s = b->postal;
  bt(s, 1, f[0]); bt(s, 2, key); bt(s, 3, f[1]); bt(s, 4, f[2]); bt(s, 5, pk);
  bt(s, 6, f[3]); bt(s, 7, f[4]); bt(s, 8, f[5]); bt(s, 9, f[6]);
  sqlite3_bind_double(s, 10, lat); sqlite3_bind_double(s, 11, lon);
  sqlite3_bind_int(s, 12, nf > 11 ? atoi(f[11]) : 0);
  if (step_reset(s) == 0) b->st->postal++;
  return 0;
}

/* ── MLIT 位置参照情報 (CP932 CSV) ─────────────────────────────────────── */
static const char *to_utf8(bctx *b, const char *in, size_t n) {
  iconv(b->cv, NULL, NULL, NULL, NULL);
  char *ip = (char *)in, *op = b->line_utf8;
  size_t il = n, ol = sizeof b->line_utf8 - 1;
  if (iconv(b->cv, &ip, &il, &op, &ol) == (size_t)-1) return NULL;
  *op = 0;
  return b->line_utf8;
}

static void block_norm(const char *in, char *out, size_t cap) {
  char t[96];
  lg_norm_jp(in, t, sizeof t);
  size_t o = 0;
  for (const char *p = t; *p && o + 1 < cap; p++) {
    if (isdigit((unsigned char)*p)) out[o++] = *p;
    else break;                    /* "12番地" -> "12"; a non-numeric 地番 stays whole */
  }
  out[o] = 0;
  if (!o) scpy(out, cap, t);
}

static int isj_line(char *line, size_t n, void *ud) {
  bctx *b = ud;
  if (b->rows_this_file++ == 0) return 0;              /* the header */
  const char *u = to_utf8(b, line, n);
  if (!u) { b->st->bad_lines++; return 0; }
  char buf[8192];
  scpy(buf, sizeof buf, u);
  char *f[16];
  int nf = csv_split(buf, f, 16);
  if (b->isj_kind == 'b') {
    /* 都道府県コード,都道府県名,市区町村コード,市区町村名,大字町丁目コード,
     * 大字町丁目名,緯度,経度,原典資料コード,大字・字・丁目区分コード */
    if (nf < 8) { b->st->bad_lines++; return 0; }
    double lat = atof(f[6]), lon = atof(f[7]);
    if (!lat || !lon) { b->st->bad_lines++; return 0; }
    char tk[256];
    lg_norm_jp(f[5], tk, sizeof tk);
    sqlite3_stmt *s = b->town;
    bt0(s, 1, f[1]); bt0(s, 2, f[3]); bt0(s, 3, tk); bt0(s, 4, f[5]);
    sqlite3_bind_double(s, 5, lat); sqlite3_bind_double(s, 6, lon); bt(s, 7, f[4]);
    if (step_reset(s) == 0) b->st->jp_towns++;
  } else {
    /* 都道府県名,市区町村名,大字・丁目名,小字・通称名,街区符号・地番,座標系番号,
     * Ｘ座標,Ｙ座標,緯度,経度,住居表示フラグ,代表フラグ,更新前履歴フラグ,更新後履歴フラグ */
    if (nf < 12) { b->st->bad_lines++; return 0; }
    if (strcmp(f[11], "1")) return 0;     /* the block's representative point only */
    if (nf >= 14 && !strcmp(f[12], "1")) return 0;   /* a superseded record */
    double lat = atof(f[8]), lon = atof(f[9]);
    if (!lat || !lon) { b->st->bad_lines++; return 0; }
    /* projection self-check against the published pair */
    int zone = atoi(f[5]);
    double X = atof(f[6]), Y = atof(f[7]), la, lo;
    if (zone >= 1 && zone <= 19 && crs_to_wgs84(crs_jgd2011_zone_epsg(zone), Y, X, &la, &lo)) {
      double cl = cos(lat * M_PI / 180);
      double dy = (la - lat) * 111320.0, dx = (lo - lon) * 111320.0 * cl;
      double e = sqrt(dx * dx + dy * dy);
      b->st->crs_checked++;
      if (e <= 1.0) {
        b->st->crs_ok_1m++;
        b->st->crs_mean_err_m += e;
        if (e > b->st->crs_max_err_m) b->st->crs_max_err_m = e;
      } else {
        /* Measured 2026-12-09 on 24.0a: some municipalities publish Y (the
         * easting) WITHOUT its minus sign while their latitude/longitude are
         * right — the inverse then matches the latitude exactly and mirrors
         * the longitude about the zone meridian. Counted as a source-data
         * finding; the index stores the published latitude/longitude, never
         * a point derived from X/Y. */
        double la2, lo2;
        if (crs_to_wgs84(crs_jgd2011_zone_epsg(zone), -Y, X, &la2, &lo2) &&
            sqrt(pow((la2 - lat) * 111320.0, 2) + pow((lo2 - lon) * 111320.0 * cl, 2)) <= 1.0)
          b->st->crs_y_sign++;
        else b->st->crs_other++;
      }
    }
    char tk[256], kz[160], bl[64];
    lg_norm_jp(f[2], tk, sizeof tk);
    lg_norm_jp(f[3], kz, sizeof kz);
    block_norm(f[4], bl, sizeof bl);
    sqlite3_stmt *s = b->block;
    bt0(s, 1, f[0]); bt0(s, 2, f[1]); bt0(s, 3, tk); bt0(s, 4, f[2]); bt0(s, 5, kz);
    bt0(s, 6, bl); sqlite3_bind_double(s, 7, lat); sqlite3_bind_double(s, 8, lon);
    sqlite3_bind_int(s, 9, atoi(f[10]));
    if (step_reset(s) == 0) b->st->jp_blocks++;
  }
  return 0;
}

static int load_isj(bctx *b, const char *path, int kind, char *err, size_t ecap) {
  fbuf fb;
  if (fmap(path, &fb) != 0) { SNPF(err, ecap, "cannot read %s", path); return -1; }
  zip_iter it;
  char name[512] = "", csv[512] = "";
  if (zip_iter_open(&it, fb.p, fb.n) == 0) {
    char *data; size_t dn; int rc;
    /* the member names are all we need; skip reading their bytes */
    while ((rc = zip_iter_next(&it, name, sizeof name, &data, &dn)) != 0) {
      if (rc > 0) free(data);
      size_t L = strlen(name);
      if (L > 4 && !strcasecmp(name + L - 4, ".csv")) { scpy(csv, sizeof csv, name); break; }
    }
  }
  if (!csv[0]) { funmap(&fb); SNPF(err, ecap, "%s: no .csv member", path); return -1; }
  b->isj_kind = kind;
  b->rows_this_file = 0;
  long long n = zip_stream_lines(fb.p, fb.n, csv, isj_line, b);
  funmap(&fb);
  if (n < 0) { SNPF(err, ecap, "%s: %s did not inflate", path, csv); return -1; }
  return 0;
}

static double now_s(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec + t.tv_nsec / 1e9;
}

static int exec(sqlite3 *h, const char *sql, char *err, size_t ecap) {
  char *e = NULL;
  if (sqlite3_exec(h, sql, NULL, NULL, &e) != SQLITE_OK) {
    SNPF(err, ecap, "sqlite: %s", e ? e : "?");
    sqlite3_free(e);
    return -1;
  }
  return 0;
}

int localgeo_build(const char *out_path, const lg_build_in *in,
                   lg_build_stats *st, char *err, size_t errcap) {
  lg_build_stats dummy;
  if (!st) st = &dummy;
  memset(st, 0, sizeof *st);
  if (err && errcap) err[0] = 0;
  double t0 = now_s();
  char tmp[1100];
  SNPF(tmp, sizeof tmp, "%s.tmp", out_path);
  unlink(tmp);
  bctx b;
  memset(&b, 0, sizeof b);
  b.st = st;
  b.cv = (iconv_t)-1;
  if (sqlite3_open(tmp, &b.h) != SQLITE_OK) { SNPF(err, errcap, "cannot create %s", tmp); return -1; }
  int rc = -1;
  if (exec(b.h, SCHEMA, err, errcap)) goto done;
  if (exec(b.h, "BEGIN", err, errcap)) goto done;
  sqlite3_prepare_v2(b.h, "INSERT OR IGNORE INTO place VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12)", -1, &b.place, NULL);
  sqlite3_prepare_v2(b.h, "INSERT INTO pname VALUES(?1,?2,?3)", -1, &b.pname, NULL);
  sqlite3_prepare_v2(b.h, "INSERT INTO cname VALUES(?1,?2)", -1, &b.cname, NULL);
  sqlite3_prepare_v2(b.h, "INSERT INTO admin_name VALUES(?1,?2,?3,?4,?5)", -1, &b.admin, NULL);
  sqlite3_prepare_v2(b.h, "INSERT INTO postal VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12)", -1, &b.postal, NULL);
  sqlite3_prepare_v2(b.h, "INSERT INTO jp_town VALUES(?1,?2,?3,?4,?5,?6,?7)", -1, &b.town, NULL);
  sqlite3_prepare_v2(b.h, "INSERT INTO jp_block VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9)", -1, &b.block, NULL);
  if (!b.place || !b.pname || !b.cname || !b.admin || !b.postal || !b.town || !b.block) {
    SNPF(err, errcap, "prepare failed: %s", sqlite3_errmsg(b.h)); goto done; }

  if (in->country_info && load_country_info(&b, in->country_info)) {
    SNPF(err, errcap, "cannot read %s", in->country_info); goto done; }
  if (in->admin1 && load_admin(&b, in->admin1, 1)) {
    SNPF(err, errcap, "cannot read %s", in->admin1); goto done; }
  if (in->admin2 && load_admin(&b, in->admin2, 2)) {
    SNPF(err, errcap, "cannot read %s", in->admin2); goto done; }
  if (in->geonames_zip) {
    fbuf fb;
    if (fmap(in->geonames_zip, &fb)) { SNPF(err, errcap, "cannot read %s", in->geonames_zip); goto done; }
    long long n = zip_stream_lines(fb.p, fb.n, "allCountries.txt", gn_line, &b);
    funmap(&fb);
    if (n < 0) { SNPF(err, errcap, "%s: allCountries.txt did not inflate", in->geonames_zip); goto done; }
  }
  fprintf(stderr, "[localgeo-build] geonames: %ld places, %ld names, %ld admin names (%.0f s)\n",
          st->places, st->names, st->admin_names, now_s() - t0);
  /* postal: the full national files first, then allCountries without them */
  for (int i = 0; i < in->npostal_full; i++) {
    const char *pth = in->postal_full[i];
    const char *base = strrchr(pth, '/');
    base = base ? base + 1 : pth;
    char member[64];
    SNPF(member, sizeof member, "%.2s_full.txt", base);
    fbuf fb;
    if (fmap(pth, &fb)) { SNPF(err, errcap, "cannot read %s", pth); goto done; }
    long long n = zip_stream_lines(fb.p, fb.n, member, postal_line, &b);
    funmap(&fb);
    if (n < 0) { SNPF(err, errcap, "%s: %s did not inflate", pth, member); goto done; }
    if (b.nskip < 8) {
      static char ccs[8][3];
      SNPF(ccs[b.nskip], 3, "%.2s", base);
      b.skip_postal_cc[b.nskip] = ccs[b.nskip];
      b.nskip++;
    }
  }
  if (in->postal_all) {
    fbuf fb;
    if (fmap(in->postal_all, &fb)) { SNPF(err, errcap, "cannot read %s", in->postal_all); goto done; }
    long long n = zip_stream_lines(fb.p, fb.n, "allCountries.txt", postal_line, &b);
    funmap(&fb);
    if (n < 0) { SNPF(err, errcap, "%s: allCountries.txt did not inflate", in->postal_all); goto done; }
  }
  fprintf(stderr, "[localgeo-build] postal: %ld rows (%.0f s)\n", st->postal, now_s() - t0);
  if (in->nisj_a || in->nisj_b) {
    b.cv = iconv_open("UTF-8", "CP932");
    if (b.cv == (iconv_t)-1) { SNPF(err, errcap, "iconv CP932 unavailable"); goto done; }
  }
  for (int i = 0; i < in->nisj_b; i++) if (load_isj(&b, in->isj_b[i], 'b', err, errcap)) goto done;
  for (int i = 0; i < in->nisj_a; i++) if (load_isj(&b, in->isj_a[i], 'a', err, errcap)) goto done;
  if (st->crs_ok_1m) st->crs_mean_err_m /= (double)st->crs_ok_1m;
  fprintf(stderr, "[localgeo-build] MLIT: %ld towns, %ld blocks (%.0f s)\n", st->jp_towns, st->jp_blocks, now_s() - t0);

  /* towns the 街区 file names but the 町字 file does not: matchable, no point */
  /* (the town index first: the NOT EXISTS probe is per 街区 row) */
  if (exec(b.h,
      "CREATE INDEX jp_town_k ON jp_town(pref, city, tkey);"
      "INSERT INTO jp_town(pref,city,tkey,town,lat,lon,code)"
      " SELECT DISTINCT pref,city,tkey,town,NULL,NULL,NULL FROM jp_block jb"
      " WHERE NOT EXISTS (SELECT 1 FROM jp_town t WHERE t.pref=jb.pref AND t.city=jb.city AND t.tkey=jb.tkey);"
      "INSERT INTO jp_city(pref,city,ckey) SELECT DISTINCT pref, city, city FROM jp_town;",
      err, errcap)) goto done;
  {
    /* ckey = the normalised name, plus an alias without its 郡 ("西多摩郡瑞穂町"
     * is written "瑞穂町" as often as not) */
    sqlite3_stmt *q = NULL, *u = NULL, *a = NULL;
    sqlite3_prepare_v2(b.h, "SELECT rowid, pref, city FROM jp_city", -1, &q, NULL);
    sqlite3_prepare_v2(b.h, "UPDATE jp_city SET ckey=?1 WHERE rowid=?2", -1, &u, NULL);
    sqlite3_prepare_v2(b.h, "INSERT INTO jp_city VALUES(?1,?2,?3)", -1, &a, NULL);
    typedef struct { long long rid; char pref[32], city[128]; } crow;
    crow *rows = NULL;
    int nr = 0, cap = 0;
    while (sqlite3_step(q) == SQLITE_ROW) {
      if (nr == cap) { cap = cap ? cap * 2 : 2048; rows = realloc(rows, sizeof *rows * (size_t)cap); }
      rows[nr].rid = sqlite3_column_int64(q, 0);
      scpy(rows[nr].pref, sizeof rows[nr].pref, (const char *)sqlite3_column_text(q, 1));
      scpy(rows[nr].city, sizeof rows[nr].city, (const char *)sqlite3_column_text(q, 2));
      nr++;
    }
    sqlite3_finalize(q);
    for (int i = 0; i < nr; i++) {
      char k[256];
      lg_norm_jp(rows[i].city, k, sizeof k);
      sqlite3_bind_text(u, 1, k, -1, SQLITE_TRANSIENT);
      sqlite3_bind_int64(u, 2, rows[i].rid);
      step_reset(u);
      st->jp_cities++;
      const char *gun = strstr(k, "\xe9\x83\xa1");          /* 郡 */
      if (gun && gun[3]) {
        bt0(a, 1, rows[i].pref); bt0(a, 2, rows[i].city); bt0(a, 3, gun + 3);
        step_reset(a);
      }
    }
    free(rows);
    sqlite3_finalize(u); sqlite3_finalize(a);
  }
  {
    sqlite3_stmt *m = NULL;
    sqlite3_prepare_v2(b.h, "INSERT OR REPLACE INTO meta VALUES(?1,?2)", -1, &m, NULL);
    char v[64], when[40];
    time_t now = time(NULL);
    struct tm tmv;
    gmtime_r(&now, &tmv);
    strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%SZ", &tmv);
    const char *kv[][2] = { { "schema", NULL }, { "built_at", when } };
    SNPF(v, sizeof v, "%d", LOCALGEO_SCHEMA_VERSION);
    kv[0][1] = v;
    for (int i = 0; i < 2; i++) { bt(m, 1, kv[i][0]); bt(m, 2, kv[i][1]); step_reset(m); }
    char num[64];
    SNPF(num, sizeof num, "%ld", st->crs_checked);
    bt(m, 1, "crs_check_rows"); bt(m, 2, num); step_reset(m);
    SNPF(num, sizeof num, "%ld", st->crs_ok_1m);
    bt(m, 1, "crs_check_within_1m"); bt(m, 2, num); step_reset(m);
    SNPF(num, sizeof num, "%ld", st->crs_y_sign);
    bt(m, 1, "crs_check_source_y_sign_missing"); bt(m, 2, num); step_reset(m);
    SNPF(num, sizeof num, "%ld", st->crs_other);
    bt(m, 1, "crs_check_other_mismatch"); bt(m, 2, num); step_reset(m);
    SNPF(num, sizeof num, "%.4f", st->crs_max_err_m);
    bt(m, 1, "crs_check_max_err_m"); bt(m, 2, num); step_reset(m);
    SNPF(num, sizeof num, "%.4f", st->crs_mean_err_m);
    bt(m, 1, "crs_check_mean_err_m"); bt(m, 2, num); step_reset(m);
    sqlite3_finalize(m);
    sqlite3_stmt *d = NULL;
    sqlite3_prepare_v2(b.h, "INSERT OR REPLACE INTO dataset VALUES(?1,?2,?3,?4,?5,NULL,?6,?7)", -1, &d, NULL);
    for (int i = 0; i < in->ndatasets; i++) {
      const lg_dataset_meta *x = &in->datasets[i];
      bt(d, 1, x->name); bt(d, 2, x->url); bt(d, 3, x->licence); bt(d, 4, x->attribution);
      sqlite3_bind_int64(d, 5, x->bytes); bt(d, 6, x->last_modified); bt(d, 7, when);
      step_reset(d);
    }
    sqlite3_finalize(d);
  }
  if (exec(b.h, "COMMIT", err, errcap)) goto done;
  fprintf(stderr, "[localgeo-build] rows written (%.0f s); indexing\n", now_s() - t0);
  if (exec(b.h, INDEXES, err, errcap)) goto done;
  if (exec(b.h, "PRAGMA journal_mode=DELETE", err, errcap)) goto done;
  rc = 0;
done:
  sqlite3_finalize(b.place); sqlite3_finalize(b.pname); sqlite3_finalize(b.cname);
  sqlite3_finalize(b.admin); sqlite3_finalize(b.postal); sqlite3_finalize(b.town);
  sqlite3_finalize(b.block);
  if (b.cv != (iconv_t)-1) iconv_close(b.cv);
  sqlite3_close(b.h);
  if (rc == 0) {
    if (rename(tmp, out_path) != 0) {
      SNPF(err, errcap, "rename %s -> %s: %s", tmp, out_path, strerror(errno));
      rc = -1;
    }
  }
  if (rc != 0) unlink(tmp);
  st->seconds = now_s() - t0;
  return rc;
}
