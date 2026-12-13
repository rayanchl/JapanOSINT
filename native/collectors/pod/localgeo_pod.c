/* localgeo_pod.c — the local geocoder's two maintenance pods.
 *
 *   localgeo-datasets  fetch the open datasets core/localgeo.h answers from
 *                      (GeoNames allCountries + postal codes, MLIT 位置参照情報
 *                      街区 and 町字 levels), keep them under localgeo_dir()/src
 *                      and rebuild the index file. Never in git; never in the
 *                      main database. A fetch that fails leaves the previous
 *                      index serving and the run reports the failure.
 *   localgeo-backfill  place EXISTING rows that have no coordinate, in batches,
 *                      resumably: the point the record's own geometry carries in
 *                      a CRS the request declared, else the local geocoder. It
 *                      writes only rows whose lat IS NULL and geom_source IS
 *                      NULL — a coordinate a source gave is never overwritten —
 *                      and records per source what it scanned, placed and why
 *                      it did not place the rest (localgeo_backfill table).
 *
 * New rows are placed on ingest by core/intel.c (the same localgeo_place_record
 * step); this pod is for what was stored before the index existed and is
 * re-walked from the start whenever a new index is built.
 *
 * Knobs: JO_LOCALGEO_BACKFILL_BATCH (rows per run, default 50000),
 * JO_LOCALGEO_BACKFILL_SOURCES (comma list; default every source with pending
 * rows), JO_LOCALGEO_ISJ_A / JO_LOCALGEO_ISJ_B (pin an MLIT version, e.g.
 * "24.0a" / "19.0b"; default: the newest the server answers, probed upward). */
#include "source.h"
#include "core/db.h"
#include "core/intel.h"
#include "core/localgeo.h"
#include "core/localgeo_db.h"
#include "third_party/cJSON.h"
#include "lib/joenv.h"
#include <errno.h>
#include <unistd.h>
#include <math.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include "_timefmt.inc"

/* bounded copy, always NUL-terminated */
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

#define ISJ_BASE "https://nlftp.mlit.go.jp/isj/dls/data/"
#define GN_LIC  "CC BY 4.0"
#define GN_ATTR "GeoNames (geonames.org), CC BY 4.0"
#define ISJ_LIC "政府標準利用規約 / PDL 1.0 (CC BY 4.0 compatible)"
#define ISJ_ATTR "出典：位置参照情報ダウンロードサービス（国土交通省）"

static int mkdirs(const char *path) {
  char t[1024];
  scpy(t, sizeof t, path);
  for (char *p = t + 1; *p; p++) {
    if (*p != '/') continue;
    *p = 0;
    if (mkdir(t, 0755) != 0 && errno != EEXIST) return -1;
    *p = '/';
  }
  return (mkdir(t, 0755) != 0 && errno != EEXIST) ? -1 : 0;
}

/* GET url -> file. 1 written, 0 a 404 (absent), -1 any other failure. */
static int fetch_to(const source_ctx *ctx, const char *url, const char *path,
                    long long *bytes) {
  http_response r = {0};
  int rc = http_request(ctx->http, "GET", url, NULL, NULL, 0, 1800000, 2, &r);
  if (rc || r.status != 200 || !r.body || r.body_len == 0) {
    int absent = (rc == 0 && r.status == 404);
    fprintf(stderr, "[localgeo-datasets] %s: http status=%ld rc=%d\n", url, r.status, rc);
    http_response_free(&r);
    return absent ? 0 : -1;
  }
  /* a 200 that is not a ZIP where a ZIP was asked for is a failed fetch */
  size_t ul = strlen(url);
  if (ul > 4 && !strcmp(url + ul - 4, ".zip") &&
      (r.body_len < 4 || memcmp(r.body, "PK\x03\x04", 4))) {
    fprintf(stderr, "[localgeo-datasets] %s: 200 but not a ZIP archive\n", url);
    http_response_free(&r);
    return -1;
  }
  char tmp[1100];
  SNPF(tmp, sizeof tmp, "%s.part", path);
  FILE *f = fopen(tmp, "wb");
  int ok = f && fwrite(r.body, 1, r.body_len, f) == r.body_len;
  if (f && fclose(f) != 0) ok = 0;
  if (ok) ok = rename(tmp, path) == 0;
  if (!ok) unlink(tmp);
  if (bytes) *bytes = (long long)r.body_len;
  http_response_free(&r);
  return ok ? 1 : -1;
}

/* newest MLIT version answering for Tokyo (13000), probing upward from a floor */
static int isj_version(const source_ctx *ctx, const char *env, int floor_major,
                       char kind, const char *dir, char *out, size_t cap) {
  const char *pin = jo_env_str(env, NULL);
  if (pin) { scpy(out, cap, pin); return 1; }
  int best = 0;
  for (int v = floor_major; v <= floor_major + 4; v++) {
    char url[256], path[1100];
    SNPF(url, sizeof url, ISJ_BASE "%d.0%c/13000-%d.0%c.zip", v, kind, v, kind);
    SNPF(path, sizeof path, "%s/13000-%d.0%c.zip", dir, v, kind);
    int r = fetch_to(ctx, url, path, NULL);
    if (r == 1) best = v;
    else if (r == 0 && best) break;           /* first absent after a hit */
    else if (r < 0) return 0;
  }
  if (!best) return 0;
  SNPF(out, cap, "%d.0%c", best, kind);
  return 1;
}

typedef struct { const char *name, *url, *file, *lic, *attr; } dsrc;

/* Write GeoNames countryInfo / admin1CodesASCII back out, in their own TSV
 * shapes, from the rows world-geonames-places stored (collectors/sources/
 * world_places.c names every column). 0 on success; counts in *nci / *na1. */
static int export_geonames_rows(db_handle *db, const char *ci_path, const char *a1_path,
                                long *nci, long *na1) {
  static const char *CC[19] = {
    "iso", "iso3", "iso_numeric", "fips", "country", "capital", "area_sq_km",
    "population", "continent", "tld", "currency_code", "currency_name", "phone",
    "postal_code_format", "postal_code_regex", "languages", "geonameid",
    "neighbours", "equivalent_fips_code" };
  static const char *AC[4] = { "code", "name", "asciiname", "geonameid" };
  *nci = *na1 = 0;
  if (!db || !db->h) return -1;
  for (int pass = 0; pass < 2; pass++) {
    FILE *f = fopen(pass ? a1_path : ci_path, "wb");
    if (!f) return -1;
    sqlite3_stmt *s = NULL;
    if (sqlite3_prepare_v2(db->h,
          "SELECT properties FROM intel_items WHERE source_id='world-geonames-places'"
          " AND record_type=?1", -1, &s, NULL) != SQLITE_OK) { fclose(f); return -1; }
    sqlite3_bind_text(s, 1, pass ? "geonames-admin1" : "geonames-country", -1, SQLITE_STATIC);
    while (sqlite3_step(s) == SQLITE_ROW) {
      cJSON *p = cJSON_Parse((const char *)sqlite3_column_text(s, 0));
      if (!p) continue;
      int nc = pass ? 4 : 19;
      for (int i = 0; i < nc; i++) {
        const cJSON *v = cJSON_GetObjectItem(p, pass ? AC[i] : CC[i]);
        fprintf(f, "%s%s", i ? "\t" : "",
                (v && cJSON_IsString(v) && v->valuestring) ? v->valuestring : "");
      }
      fputc('\n', f);
      if (pass) (*na1)++; else (*nci)++;
      cJSON_Delete(p);
    }
    sqlite3_finalize(s);
    if (fclose(f) != 0) return -1;
  }
  return 0;
}

static int datasets_run(const source_ctx *ctx, intel_sink *sink) {
  (void)sink;
  char dir[1024], src[1100];
  scpy(dir, sizeof dir, localgeo_dir());
  SNPF(src, sizeof src, "%s/src", dir);
  if (mkdirs(src) != 0) {
    fprintf(stderr, "[localgeo-datasets] cannot create %s: %s\n", src, strerror(errno));
    return -1;
  }
  /* countryInfo.txt and admin1CodesASCII.txt are NOT fetched again: the
   * world-geonames-places feed already fetches and stores them (every
   * column), so they are written back out of its rows (one service per
   * upstream file; lint-sources dup-endpoint). */
  char ci_path[1200], a1_path[1200];
  SNPF(ci_path, sizeof ci_path, "%s/countryInfo.from-db.txt", src);
  SNPF(a1_path, sizeof a1_path, "%s/admin1CodesASCII.from-db.txt", src);
  long nci = 0, na1 = 0;
  if (export_geonames_rows(ctx->db, ci_path, a1_path, &nci, &na1) != 0 || nci == 0 || na1 == 0) {
    fprintf(stderr, "[localgeo-datasets] world-geonames-places has stored %ld countries and "
                    "%ld regions: run it first (it owns countryInfo/admin1); index not rebuilt\n",
            nci, na1);
    return -1;
  }
  static const dsrc FILES[] = {
    { "geonames", "https://download.geonames.org/export/dump/allCountries.zip", "allCountries.zip", GN_LIC, GN_ATTR },
    { "geonames-admin2", "https://download.geonames.org/export/dump/admin2Codes.txt", "admin2Codes.txt", GN_LIC, GN_ATTR },
    { "geonames-postal", "https://download.geonames.org/export/zip/allCountries.zip", "postal_allCountries.zip", GN_LIC, GN_ATTR },
    { "geonames-postal-gb", "https://download.geonames.org/export/zip/GB_full.csv.zip", "GB_full.csv.zip", GN_LIC, GN_ATTR },
    { "geonames-postal-nl", "https://download.geonames.org/export/zip/NL_full.csv.zip", "NL_full.csv.zip", GN_LIC, GN_ATTR },
    { "geonames-postal-ca", "https://download.geonames.org/export/zip/CA_full.csv.zip", "CA_full.csv.zip", GN_LIC, GN_ATTR },
  };
  enum { NF = sizeof FILES / sizeof *FILES };
  lg_dataset_meta meta[NF + 4];
  char paths[NF][1100];
  for (int i = 0; i < NF; i++) {
    SNPF(paths[i], sizeof paths[i], "%s/%s", src, FILES[i].file);
    long long bytes = 0;
    if (fetch_to(ctx, FILES[i].url, paths[i], &bytes) != 1) {
      fprintf(stderr, "[localgeo-datasets] %s failed: index not rebuilt\n", FILES[i].url);
      return -1;
    }
    meta[i] = (lg_dataset_meta){ FILES[i].name, FILES[i].url, FILES[i].lic,
                                 FILES[i].attr, NULL, bytes };
    if (ctx->cancel && *ctx->cancel) return 0;
  }
  /* MLIT 位置参照情報: 47 prefectures x (街区 a, 町字 b) */
  char isj_dir[1100], va[16], vb[16];
  SNPF(isj_dir, sizeof isj_dir, "%s/isj", src);
  if (mkdirs(isj_dir) != 0) return -1;
  if (!isj_version(ctx, "JO_LOCALGEO_ISJ_A", 24, 'a', isj_dir, va, sizeof va) ||
      !isj_version(ctx, "JO_LOCALGEO_ISJ_B", 19, 'b', isj_dir, vb, sizeof vb)) {
    fprintf(stderr, "[localgeo-datasets] MLIT 位置参照情報: no version answered; index not rebuilt\n");
    return -1;
  }
  static char apaths[47][1100], bpaths[47][1100];
  long long abytes = 0, bbytes = 0;
  for (int p = 1; p <= 47; p++) {
    for (int k = 0; k < 2; k++) {
      const char *v = k ? vb : va;
      char url[256];
      char *path = k ? bpaths[p - 1] : apaths[p - 1];
      SNPF(url, 256, ISJ_BASE "%s/%02d000-%s.zip", v, p, v);
      SNPF(path, 1100, "%s/%02d000-%s.zip", isj_dir, p, v);
      long long bytes = 0;
      if (fetch_to(ctx, url, path, &bytes) != 1) {
        fprintf(stderr, "[localgeo-datasets] %s failed: index not rebuilt\n", url);
        return -1;
      }
      if (k) bbytes += bytes; else abytes += bytes;
      if (ctx->cancel && *ctx->cancel) return 0;
    }
  }
  static char urla[128], urlb[128];
  SNPF(urla, sizeof urla, ISJ_BASE "%s/NN000-%s.zip (47 files)", va, va);
  SNPF(urlb, sizeof urlb, ISJ_BASE "%s/NN000-%s.zip (47 files)", vb, vb);
  meta[NF] = (lg_dataset_meta){ "mlit-isj-a", urla, ISJ_LIC, ISJ_ATTR, va, abytes };
  meta[NF + 1] = (lg_dataset_meta){ "mlit-isj-b", urlb, ISJ_LIC, ISJ_ATTR, vb, bbytes };
  meta[NF + 2] = (lg_dataset_meta){ "geonames-countryinfo",
    "stored rows of world-geonames-places (geonames-country)", GN_LIC, GN_ATTR, NULL, 0 };
  meta[NF + 3] = (lg_dataset_meta){ "geonames-admin1",
    "stored rows of world-geonames-places (geonames-admin1)", GN_LIC, GN_ATTR, NULL, 0 };

  lg_build_in in;
  memset(&in, 0, sizeof in);
  in.geonames_zip = paths[0]; in.country_info = ci_path;
  in.admin1 = a1_path; in.admin2 = paths[1]; in.postal_all = paths[2];
  in.postal_full[0] = paths[3]; in.postal_full[1] = paths[4]; in.postal_full[2] = paths[5];
  in.npostal_full = 3;
  for (int p = 0; p < 47; p++) { in.isj_a[p] = apaths[p]; in.isj_b[p] = bpaths[p]; }
  in.nisj_a = in.nisj_b = 47;
  in.datasets = meta; in.ndatasets = NF + 4;
  lg_build_stats st;
  char err[512];
  if (localgeo_build(localgeo_db_path(), &in, &st, err, sizeof err) != 0) {
    fprintf(stderr, "[localgeo-datasets] build failed: %s\n", err);
    return -1;
  }
  localgeo_reopen();
  fprintf(stderr, "[localgeo-datasets] built %s in %.0f s: places=%ld names=%ld "
          "countries=%ld admin_names=%ld postal=%ld jp_cities=%ld jp_towns=%ld "
          "jp_blocks=%ld bad_lines=%ld crs_check rows=%ld within_1m=%ld "
          "(max %.3f m, mean %.4f m) source_y_sign_missing=%ld other_mismatch=%ld "
          "(MLIT %s / %s)\n",
          localgeo_db_path(), st.seconds, st.places, st.names, st.countries,
          st.admin_names, st.postal, st.jp_cities, st.jp_towns, st.jp_blocks,
          st.bad_lines, st.crs_checked, st.crs_ok_1m, st.crs_max_err_m,
          st.crs_mean_err_m, st.crs_y_sign, st.crs_other, va, vb);
  return 0;
}

static const source_def localgeo_datasets_def = {
  .id = "localgeo-datasets", .collector = "_maint", .kind = SOURCE_KIND_POD,
  .name = "Local geocoder datasets (GeoNames, GeoNames postal, MLIT 位置参照情報)",
  .name_ja = "ローカルジオコーダ用データセット",
  .update_interval_sec = 7 * 86400, .run = datasets_run,
  .category = "maintenance",
  .url = "internal://localgeo-datasets",
  .license = "GeoNames CC BY 4.0; MLIT 位置参照情報 PDL 1.0" };
REGISTER_SOURCE(localgeo_datasets_def)

/* ── backfill ──────────────────────────────────────────────────────────── */
static int exec_sql(sqlite3 *h, const char *sql) {
  char *e = NULL;
  int rc = sqlite3_exec(h, sql, NULL, NULL, &e);
  if (rc != SQLITE_OK) { fprintf(stderr, "[localgeo-backfill] %s: %s\n", sql, e ? e : "?"); sqlite3_free(e); }
  return rc == SQLITE_OK ? 0 : -1;
}

/* the index's build stamp: a new index restarts every cursor (rows it missed
 * before may be placeable now) */
static void index_built_at(char *out, size_t cap) {
  out[0] = 0;
  sqlite3 *h = NULL;
  if (sqlite3_open_v2(localgeo_db_path(), &h, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK) {
    sqlite3_stmt *s = NULL;
    if (sqlite3_prepare_v2(h, "SELECT v FROM meta WHERE k='built_at'", -1, &s, NULL) == SQLITE_OK &&
        sqlite3_step(s) == SQLITE_ROW)
      scpy(out, cap, (const char *)sqlite3_column_text(s, 0));
    sqlite3_finalize(s);
  }
  sqlite3_close(h);
}

int localgeo_backfill_source(db_handle *db, const char *sid, long long *cursor,
                             long budget, lg_backfill_stat *bs, volatile int *cancel) {
  sqlite3 *h = db->h;
  sqlite3_stmt *sel = NULL, *upd = NULL;
  if (sqlite3_prepare_v2(h,
        "SELECT rowid, uid, properties, tags, record_type FROM intel_items"
        " INDEXED BY idx_intel_items_geom_pending"
        " WHERE source_id=?1 AND lat IS NULL AND geom_source IS NULL AND rowid>?2"
        " ORDER BY rowid LIMIT ?3", -1, &sel, NULL) != SQLITE_OK ||
      sqlite3_prepare_v2(h,
        "UPDATE intel_items SET lat=?1, lon=?2, geometry=?3, geom_source=?4,"
        " geom_at=?5, properties=?6"
        " WHERE rowid=?7 AND lat IS NULL AND lon IS NULL AND geom_source IS NULL",
        -1, &upd, NULL) != SQLITE_OK) {
    fprintf(stderr, "[localgeo-backfill] prepare: %s\n", sqlite3_errmsg(h));
    sqlite3_finalize(sel); sqlite3_finalize(upd);
    return -1;
  }
  const char *url = NULL;
  const source_def *d = registry_get(sid);
  if (d) url = d->url;
  char now[40];
  if (!jo_now_iso(now, sizeof now)) SNPF(now, sizeof now, "1970-01-01T00:00:00Z");
  long left = budget;
  int rc = 0;
  while (left > 0 && !(cancel && *cancel)) {
    long chunk = left < 500 ? left : 500;
    sqlite3_bind_text(sel, 1, sid, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(sel, 2, *cursor);
    sqlite3_bind_int64(sel, 3, chunk);
    /* read the chunk, then write it in one transaction */
    typedef struct { long long rid; char *uid; lg_place pl; int placed; } item;
    item *v = calloc((size_t)chunk, sizeof *v);
    int n = 0;
    while (v && n < chunk && sqlite3_step(sel) == SQLITE_ROW) {
      item *x = &v[n++];
      x->rid = sqlite3_column_int64(sel, 0);
      x->uid = strdup((const char *)sqlite3_column_text(sel, 1));
      const char *props = (const char *)sqlite3_column_text(sel, 2);
      const char *tags = (const char *)sqlite3_column_text(sel, 3);
      const char *rt = (const char *)sqlite3_column_text(sel, 4);
      x->placed = localgeo_place_record(props, tags, rt, sid, url, &x->pl);
    }
    sqlite3_reset(sel);
    if (!v) { rc = -1; break; }
    if (n == 0) { free(v); break; }
    int began = exec_sql(h, "BEGIN IMMEDIATE") == 0;
    for (int i = 0; i < n; i++) {
      item *x = &v[i];
      bs->scanned++;
      int si = -x->pl.status;              /* 1 ok -> -1; refusals 0..5 */
      if (x->placed) {
        char geom[128];
        SNPF(geom, sizeof geom, "{\"type\":\"Point\",\"coordinates\":[%.7f,%.7f]}",
                 x->pl.lon, x->pl.lat);
        sqlite3_bind_double(upd, 1, x->pl.lat);
        sqlite3_bind_double(upd, 2, x->pl.lon);
        sqlite3_bind_text(upd, 3, geom, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(upd, 4, x->pl.geom_source, -1, SQLITE_STATIC);
        sqlite3_bind_text(upd, 5, now, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(upd, 6, x->pl.props, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(upd, 7, x->rid);
        int ok = sqlite3_step(upd) == SQLITE_DONE && sqlite3_changes(h) == 1;
        sqlite3_reset(upd);
        if (ok) {
          /* properties is mirrored into the search index (intel.h) */
          intel_fts_remirror(db, x->uid);
          if (!strcmp(x->pl.geom_source, "record-crs")) bs->crs++;
          else { bs->geo++; if (x->pl.precision < 8) bs->by_prec[x->pl.precision]++; }
        }
      } else if (si >= 0 && si < 8) bs->by_status[si]++;
      *cursor = x->rid;
      free(x->uid);
      free(x->pl.props);
    }
    if (began && exec_sql(h, "COMMIT") != 0) { exec_sql(h, "ROLLBACK"); rc = -1; }
    free(v);
    left -= n;
    if (n < chunk) break;                  /* the source is drained */
  }
  sqlite3_finalize(sel); sqlite3_finalize(upd);
  return rc;
}

/* The per-source address check (localgeo.h, localgeo_check_pair): over the
 * first LG_CHECK_ROWS pending rows, every row that has BOTH its own point and
 * geocodable address fields is placed both ways. Sets the process-wide refusal
 * when the fields disagree; returns the evidence for the detail column. */
#define LG_CHECK_ROWS 3000
#define LG_CHECK_MIN_PAIRS 20
#define LG_CHECK_FAR_KM 50.0
#define LG_CHECK_MAX_FAR_SHARE 0.05
cJSON *localgeo_address_check(db_handle *db, const char *sid) {
  cJSON *o = cJSON_CreateObject();
  sqlite3_stmt *s = NULL;
  long pairs = 0, far = 0;
  double worst = 0;
  const source_def *d = registry_get(sid);
  if (sqlite3_prepare_v2(db->h,
        "SELECT properties, tags, record_type FROM intel_items"
        " INDEXED BY idx_intel_items_geom_pending"
        " WHERE source_id=?1 AND lat IS NULL AND geom_source IS NULL LIMIT ?2",
        -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, sid, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(s, 2, LG_CHECK_ROWS);
    while (sqlite3_step(s) == SQLITE_ROW) {
      double km = 0;
      if (localgeo_check_pair((const char *)sqlite3_column_text(s, 0),
                              (const char *)sqlite3_column_text(s, 1),
                              (const char *)sqlite3_column_text(s, 2),
                              d ? d->url : NULL, &km)) {
        pairs++;
        if (km > LG_CHECK_FAR_KM) far++;
        if (km > worst) worst = km;
      }
    }
  }
  sqlite3_finalize(s);
  const char *verdict = pairs < LG_CHECK_MIN_PAIRS ? "unchecked"
                      : (double)far / (double)pairs > LG_CHECK_MAX_FAR_SHARE ? "disagree" : "agree";
  cJSON_AddNumberToObject(o, "pairs", pairs);
  cJSON_AddNumberToObject(o, "over_50km", far);
  cJSON_AddNumberToObject(o, "worst_km", round(worst * 10) / 10);
  cJSON_AddStringToObject(o, "verdict", verdict);
  localgeo_set_source_refused(sid, !strcmp(verdict, "disagree"));
  return o;
}

static int backfill_run(const source_ctx *ctx, intel_sink *sink) {
  (void)sink;
  if (!ctx || !ctx->db || !ctx->db->h) return 0;
  if (!localgeo_available()) {
    fprintf(stderr, "[localgeo-backfill] no index at %s yet (localgeo-datasets builds it)\n",
            localgeo_db_path());
    return 0;
  }
  sqlite3 *h = ctx->db->h;
  long budget = jo_env_long("JO_LOCALGEO_BACKFILL_BATCH", 50000, 1, 100000000);
  char built[40];
  index_built_at(built, sizeof built);

  /* the source list: once per index build, from the pending-geometry index */
  sqlite3_stmt *s = NULL;
  int fresh = 0;
  if (sqlite3_prepare_v2(h, "SELECT COUNT(*) FROM localgeo_backfill WHERE index_built_at=?1",
                         -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, built, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(s) == SQLITE_ROW) fresh = sqlite3_column_int(s, 0) == 0;
  }
  sqlite3_finalize(s);
  if (fresh) {
    const char *only = jo_env_str("JO_LOCALGEO_BACKFILL_SOURCES", NULL);
    exec_sql(h, "DELETE FROM localgeo_backfill");
    sqlite3_stmt *ins = NULL;
    sqlite3_prepare_v2(h, "INSERT OR IGNORE INTO localgeo_backfill(source_id, last_rowid,"
                          " scanned, placed_crs, placed_geocoded, index_built_at, detail)"
                          " VALUES(?1,0,0,0,0,?2,'{}')", -1, &ins, NULL);
    if (only) {
      char buf[4096];
      scpy(buf, sizeof buf, only);
      char *save = NULL;
      for (char *t = strtok_r(buf, ",", &save); t; t = strtok_r(NULL, ",", &save)) {
        sqlite3_bind_text(ins, 1, t, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(ins, 2, built, -1, SQLITE_TRANSIENT);
        sqlite3_step(ins); sqlite3_reset(ins);
      }
    } else {
      sqlite3_stmt *q = NULL;
      if (sqlite3_prepare_v2(h, "SELECT DISTINCT source_id FROM intel_items"
                                " INDEXED BY idx_intel_items_geom_pending"
                                " WHERE lat IS NULL AND geom_source IS NULL", -1, &q, NULL) == SQLITE_OK) {
        exec_sql(h, "BEGIN");
        while (sqlite3_step(q) == SQLITE_ROW) {
          sqlite3_bind_text(ins, 1, (const char *)sqlite3_column_text(q, 0), -1, SQLITE_TRANSIENT);
          sqlite3_bind_text(ins, 2, built, -1, SQLITE_TRANSIENT);
          sqlite3_step(ins); sqlite3_reset(ins);
        }
        exec_sql(h, "COMMIT");
      }
      sqlite3_finalize(q);
    }
    sqlite3_finalize(ins);
  }

  /* the sources whose address check failed, for this process (the ingest
   * hook reads the same set) */
  {
    sqlite3_stmt *r = NULL;
    if (sqlite3_prepare_v2(h, "SELECT source_id FROM localgeo_backfill WHERE"
                              " json_extract(detail,'$.address_check.verdict')='disagree'",
                           -1, &r, NULL) == SQLITE_OK)
      while (sqlite3_step(r) == SQLITE_ROW)
        localgeo_set_source_refused((const char *)sqlite3_column_text(r, 0), 1);
    sqlite3_finalize(r);
  }

  /* walk the unfinished sources until the budget is spent */
  sqlite3_stmt *next = NULL, *save = NULL;
  sqlite3_prepare_v2(h, "SELECT source_id, last_rowid, detail FROM localgeo_backfill"
                        " WHERE done_at IS NULL ORDER BY source_id LIMIT 1", -1, &next, NULL);
  sqlite3_prepare_v2(h, "UPDATE localgeo_backfill SET last_rowid=?2, scanned=scanned+?3,"
                        " placed_crs=placed_crs+?4, placed_geocoded=placed_geocoded+?5,"
                        " detail=?6, done_at=?7, updated_at=?8 WHERE source_id=?1", -1, &save, NULL);
  if (!next || !save) { sqlite3_finalize(next); sqlite3_finalize(save); return -1; }
  long left = budget, tot_scan = 0, tot_crs = 0, tot_geo = 0;
  int nsrc = 0;
  time_t t0 = time(NULL);
  while (left > 0 && !(ctx->cancel && *ctx->cancel)) {
    if (sqlite3_step(next) != SQLITE_ROW) { sqlite3_reset(next); break; }
    char sid[256];
    scpy(sid, sizeof sid, (const char *)sqlite3_column_text(next, 0));
    long long cur = sqlite3_column_int64(next, 1);
    cJSON *det = cJSON_Parse((const char *)sqlite3_column_text(next, 2));
    sqlite3_reset(next);
    if (!det) det = cJSON_CreateObject();
    if (!cJSON_GetObjectItem(det, "address_check"))
      cJSON_AddItemToObject(det, "address_check", localgeo_address_check(ctx->db, sid));
    lg_backfill_stat bs;
    memset(&bs, 0, sizeof bs);
    long before = left;
    int rc = localgeo_backfill_source(ctx->db, sid, &cur, left, &bs, ctx->cancel);
    left -= bs.scanned;
    int done = rc == 0 && bs.scanned < before && !(ctx->cancel && *ctx->cancel);
    /* the per-source record of WHY rows were not placed */
    for (int i = 0; i < 8; i++) {
      if (!bs.by_status[i]) continue;
      const char *k = localgeo_status_name(-i);
      cJSON *o = cJSON_GetObjectItem(det, k);
      double prev = o ? o->valuedouble : 0;
      cJSON_DeleteItemFromObject(det, k);
      cJSON_AddNumberToObject(det, k, prev + bs.by_status[i]);
    }
    for (int i = 1; i < 8; i++) {
      if (!bs.by_prec[i]) continue;
      char k[40];
      SNPF(k, sizeof k, "precision_%s", localgeo_precision_name((lg_precision)i));
      cJSON *o = cJSON_GetObjectItem(det, k);
      double prev = o ? o->valuedouble : 0;
      cJSON_DeleteItemFromObject(det, k);
      cJSON_AddNumberToObject(det, k, prev + bs.by_prec[i]);
    }
    char *dj = cJSON_PrintUnformatted(det);
    cJSON_Delete(det);
    char now[40];
    if (!jo_now_iso(now, sizeof now)) SNPF(now, sizeof now, "1970-01-01T00:00:00Z");
    sqlite3_bind_text(save, 1, sid, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(save, 2, cur);
    sqlite3_bind_int64(save, 3, bs.scanned);
    sqlite3_bind_int64(save, 4, bs.crs);
    sqlite3_bind_int64(save, 5, bs.geo);
    sqlite3_bind_text(save, 6, dj ? dj : "{}", -1, SQLITE_TRANSIENT);
    if (done) sqlite3_bind_text(save, 7, now, -1, SQLITE_TRANSIENT);
    else sqlite3_bind_null(save, 7);
    sqlite3_bind_text(save, 8, now, -1, SQLITE_TRANSIENT);
    sqlite3_step(save); sqlite3_reset(save);
    free(dj);
    tot_scan += bs.scanned; tot_crs += bs.crs; tot_geo += bs.geo;
    nsrc++;
    if (rc != 0) break;
  }
  sqlite3_finalize(next); sqlite3_finalize(save);
  double secs = difftime(time(NULL), t0);
  fprintf(stderr, "[localgeo-backfill] sources=%d scanned=%ld placed_record_crs=%ld "
                  "placed_geocoded=%ld in %.0f s (%.0f rows/s)\n",
          nsrc, tot_scan, tot_crs, tot_geo, secs, secs > 0 ? tot_scan / secs : (double)tot_scan);
  return 0;
}

static const source_def localgeo_backfill_def = {
  .id = "localgeo-backfill", .collector = "_maint", .kind = SOURCE_KIND_POD,
  .name = "Local geocoder backfill (rows stored without a coordinate)",
  .name_ja = "ローカルジオコーダ遡及処理",
  .update_interval_sec = 600, .run = backfill_run,
  .category = "maintenance" };
REGISTER_SOURCE(localgeo_backfill_def)
