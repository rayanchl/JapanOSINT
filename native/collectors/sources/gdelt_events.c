/* collectors/intelligence/sources/gdelt_events.c
 * Port of server/src/collectors/gdelt.js (registry id "gdelt-events").
 * GDELT 2.0 raw 15-min export: lastupdate.txt → .export.CSV.zip → unzip
 * (lib/zipread) → tab-separated rows, filter ActionGeo_CountryCode=="JA",
 * geocoded→Point / ungeocoded→geometry:null (the geojson sink routes the
 * latter to the intel store, same as Node mirrorCollectorOutput). _meta
 * dropped per RULE 8. GDELT_SLICES env (1..96, default 1) walks back N
 * consecutive 15-min slices, exactly as JS. */
/* strptime() and timegm() are POSIX/GNU extensions; glibc only declares them
 * under _GNU_SOURCE. Without it strptime is implicitly declared, its char*
 * return is truncated to int, and the pointer we test is garbage. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "source.h"
#include "core/httpclient.h"
#include "lib/zipread.h"
#include "lib/geojson.h"
#include "_timefmt.inc"
#include "_partial_failure.inc"   /* a slice not obtained is said, not skipped */
#include "third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "lib/joenv.h"

#define BUCKET "http://data.gdeltproject.org/gdeltv2"
#define JAPAN_FIPS "JA"
#define MAX_SLICES 96

/* number-or-null cJSON from a CSV cell: "" → null, else parsed (JS parseFloat
 * /parseInt with `s ? ... : null`). is_int truncates like parseInt. */
static cJSON *num_or_null(const char *s, int is_int) {
  if (!s || !*s) return cJSON_CreateNull();
  double d = strtod(s, NULL);
  return cJSON_CreateNumber(is_int ? (double)(long)d : d);
}
static cJSON *str_or_null(const char *s) {
  return (s && *s) ? cJSON_CreateString(s) : cJSON_CreateNull();
}

/* "YYYYMMDDHHMMSS" → "YYYY-MM-DDTHH:MM:SSZ" or JSON null. */
static cJSON *date_added(const char *s) {
  if (!s || strlen(s) < 14) return cJSON_CreateNull();
  char o[24];
  snprintf(o, sizeof o, "%.4s-%.2s-%.2sT%.2s:%.2s:%.2sZ",
           s, s+4, s+6, s+8, s+10, s+12);
  return cJSON_CreateString(o);
}

/* rowsToFeatures: tab-split, need >=61 cols, col53=="JA". */
static void rows_to_features(char *csv, cJSON *features) {
  char *save = NULL;              /* strtok_r: concurrent workers, see jsonlist.c */
  for (char *line = strtok_r(csv, "\n", &save); line;
       line = strtok_r(NULL, "\n", &save)) {
    if (!*line) continue;
    char *col[61]; int n = 0;
    for (char *p = line; n < 61; ) {   /* exhaustive-ok: memory guard on col[61]; a GDELT 2.0 event row has exactly 61 columns */
      col[n++] = p;
      char *t = strchr(p, '\t');
      if (!t) break;
      *t = 0; p = t + 1;
    }
    if (n < 61) continue;
    if (strcmp(col[53], JAPAN_FIPS) != 0) continue;

    char *eptr_lat = NULL, *eptr_lon = NULL;
    double lat = col[56][0] ? strtod(col[56], &eptr_lat) : 0;
    double lon = col[57][0] ? strtod(col[57], &eptr_lon) : 0;
    int geo = (eptr_lat && eptr_lat != col[56]) &&
              (eptr_lon && eptr_lon != col[57]);

    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "type", "Feature");
    if (geo) {
      cJSON *g = cJSON_CreateObject();
      cJSON_AddStringToObject(g, "type", "Point");
      cJSON *c = cJSON_CreateArray();
      cJSON_AddItemToArray(c, cJSON_CreateNumber(lon));
      cJSON_AddItemToArray(c, cJSON_CreateNumber(lat));
      cJSON_AddItemToObject(g, "coordinates", c);
      cJSON_AddItemToObject(f, "geometry", g);
    } else {
      cJSON_AddItemToObject(f, "geometry", cJSON_CreateNull());
    }
    cJSON *avg = num_or_null(col[34], 0);
    cJSON *da  = date_added(col[59]);
    cJSON *p = cJSON_CreateObject();          /* EXACT JS key order */
    cJSON_AddItemToObject(p, "event_id", str_or_null(col[0]));
    cJSON_AddItemToObject(p, "name", str_or_null(col[52]));
    cJSON_AddItemToObject(p, "location_name", str_or_null(col[52]));
    cJSON_AddItemToObject(p, "event_code", str_or_null(col[26]));
    cJSON_AddItemToObject(p, "event_base_code", str_or_null(col[27]));
    cJSON_AddItemToObject(p, "event_root_code", str_or_null(col[28]));
    cJSON_AddItemToObject(p, "goldstein_scale", num_or_null(col[30], 0));
    cJSON_AddItemToObject(p, "num_mentions", num_or_null(col[31], 1));
    cJSON_AddItemToObject(p, "num_sources", num_or_null(col[32], 1));
    cJSON_AddItemToObject(p, "num_articles", num_or_null(col[33], 1));
    cJSON_AddItemToObject(p, "avg_tone", cJSON_Duplicate(avg, 1));
    cJSON_AddItemToObject(p, "tone", avg);
    cJSON_AddStringToObject(p, "country", "JP");
    cJSON_AddItemToObject(p, "country_code", str_or_null(col[53]));
    cJSON_AddItemToObject(p, "date_added", cJSON_Duplicate(da, 1));
    cJSON_AddItemToObject(p, "timestamp", da);
    cJSON_AddItemToObject(p, "url", str_or_null(col[60]));
    cJSON_AddStringToObject(p, "source", "gdelt");
    cJSON_AddItemToObject(f, "properties", p);
    cJSON_AddItemToArray(features, f);
  }
}

/* binary GET → malloc'd buffer + *len (zip is binary; feed_get_text would
 * NUL-truncate). Caller frees. */
static char *http_bytes(http_client *h, const char *url, size_t *len) {
  http_response r = {0};
  if (http_request(h, "GET", url, NULL, NULL, 0, 20000, 1, &r) != 0 ||
      r.status < 200 || r.status >= 300) { http_response_free(&r); return NULL; }
  char *b = r.body; *len = r.body_len; r.body = NULL;   /* take ownership */
  http_response_free(&r);
  return b;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  int slices = jo_env_int("GDELT_SLICES", 1, 1, MAX_SLICES);

  /* index: first non-empty line "<size> <md5> <url>" */
  http_response ir = {0};
  if (http_request(ctx->http, "GET", BUCKET "/lastupdate.txt", NULL, NULL, 0,
                   20000, 1, &ir) != 0 || ir.status != 200 || !ir.body) {
    /* No index, no slice to read: a failed fetch, never "no events". */
    fprintf(stderr, "[gdelt-events] lastupdate.txt http status=%ld\n", ir.status);
    http_response_free(&ir);
    return -1;
  }
  char latest[512] = {0};
  char *lsave = NULL;             /* strtok_r: concurrent workers, see jsonlist.c */
  for (char *ln = strtok_r(ir.body, "\n", &lsave); ln;
       ln = strtok_r(NULL, "\n", &lsave)) {
    if (!*ln) continue;
    char *parts[4]; int pn = 0;
    for (char *p = ln; pn < 3 && p; ) {
      while (*p == ' ' || *p == '\t') p++;
      parts[pn++] = p;
      while (*p && *p != ' ' && *p != '\t') p++;
      if (*p) *p++ = 0;
    }
    if (pn >= 3) snprintf(latest, sizeof latest, "%s", parts[2]);
    break;
  }
  http_response_free(&ir);
  size_t L = strlen(latest);
  if (L < 15 || strcmp(latest + L - 15, ".export.CSV.zip") != 0) {
    fprintf(stderr, "[gdelt-events] lastupdate.txt names no export slice\n");
    return -1;                       /* an index we cannot read is no answer */
  }

  /* priorSliceUrls: latest + walk back i*15min on the 14-digit stamp. */
  cJSON *features = cJSON_CreateArray();
  jo_failset fs;
  jo_failset_init(&fs);
  char *stamp = latest + L - 15 - 14;          /* 14 digits before .export */
  struct tm tm0; memset(&tm0, 0, sizeof tm0);
  int have_t0 = (strptime(stamp, "%Y%m%d%H%M%S", &tm0) != NULL);
  time_t t0 = have_t0 ? timegm(&tm0) : 0;

  for (int i = 0; i < slices; i++) {
    char url[512];
    if (i == 0) snprintf(url, sizeof url, "%s", latest);
    else if (have_t0) {
      time_t t = t0 - (time_t)i * 15 * 60;
      char st[16];
      /* No stamp, no slice URL: skip this 15-minute slice rather than fetch a
       * path assembled from stack contents. The other slices still run. */
      if (!jo_time_fmt(t, "%Y%m%d%H%M%S", st, sizeof st)) continue;
      snprintf(url, sizeof url, "%s/%s.export.CSV.zip", BUCKET, st);
    } else break;
    size_t zl = 0;
    char *zip = http_bytes(ctx->http, url, &zl);
    if (!zip) { jo_failset_note(&fs, url, 0, -1, "the slice was not fetched"); continue; }
    size_t cl = 0;
    char *csv = zip_first_entry(zip, zl, &cl);
    free(zip);
    if (!csv) { jo_failset_note(&fs, url, 0, 200, "the slice is not a readable ZIP"); continue; }
    jo_failset_note(&fs, url, 1, 200, NULL);
    rows_to_features(csv, features);
    free(csv);
  }

  int n = geojson_emit_features(sink, "gdelt-events", features);
  cJSON_Delete(features);
  fprintf(stderr, "[gdelt-events] emitted %d\n", n);
  if (n < 0) { jo_failset_flush(&fs, NULL, NULL, NULL, 0); return -1; }
  /* every slice failed and nothing came: -1; some failed: named in-band */
  int rc = jo_failset_rc(&fs, n);
  jo_failset_flush(&fs, sink, "gdelt-events", "slices", n);
  return rc;
}

static const source_def gdelt_events_def = {
  .id = "gdelt-events", .collector = "intelligence",
  .name = "GDELT Global Events", .name_ja = "GDELT グローバル・イベント",
   .update_interval_sec = 900, .run = run };
REGISTER_SOURCE(gdelt_events_def)
