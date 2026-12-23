/* collectors/environment/sources/jma_tide_hourly.c
 *
 * JMA hourly tide tables. Existing jma-tide reads the current snapshot JSON
 * (one latest level per station). JMA also publishes the complete hourly
 * time series as fixed-width text files:
 *   confirmed month:  /kaiyou/data/db/tide/genbo/{YYYY}/{YYYYMM}/hry{YYYYMM}{STN}.txt
 *   preliminary:      /kaiyou/data/db/tide/sokuho/{YYYYMM}/z_hry{YYYYMM}{STN}.txt
 * Each line is 24 x 3-character hourly values (cm, observation datum) followed
 * by YYMMDD and the station code; the rest of the line (high/low times and
 * levels) is preserved verbatim in raw_line. The station list is read from
 * the genbo page's stn <select> on every run (75 stations measured 2026-12-24),
 * so a station added or retired upstream needs no code change. */
#include "source.h"
#include "lib/feedlib.h"
#include "third_party/cJSON.h"
#include "_partial_failure.inc"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define JMA_STN_PAGE \
  "https://www.data.jma.go.jp/kaiyou/db/tide/genbo/genbo.php"
#define JMA_GENBO_FMT \
  "https://www.data.jma.go.jp/kaiyou/data/db/tide/genbo/%04d/%04d%02d/hry%04d%02d%.3s.txt"
#define JMA_SOKUHO_FMT \
  "https://www.data.jma.go.jp/kaiyou/data/db/tide/sokuho/%04d%02d/z_hry%04d%02d%.3s.txt"

typedef struct { char code[4]; char name[64]; } jma_stn;

static void jst_ym(int back_months, int *year, int *month) {
  time_t t = time(NULL) + 9 * 3600;   /* JST */
  struct tm g;
  if (!gmtime_r(&t, &g)) { *year = 2026; *month = 1; return; }
  int y = g.tm_year + 1900, m = g.tm_mon + 1 - back_months;
  while (m <= 0) { m += 12; y--; }
  *year = y;
  *month = m;
}

static char *trim_dup(const char *s, size_t n) {
  while (n && (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')) { s++; n--; }
  while (n && (s[n - 1] == ' ' || s[n - 1] == '\t' ||
               s[n - 1] == '\r' || s[n - 1] == '\n')) n--;
  char *o = malloc(n + 1);
  if (!o) return NULL;
  memcpy(o, s, n);
  o[n] = 0;
  return o;
}

/* Parse the station <select name="stn"> options from the genbo page. */
static int parse_stations(const char *html, jma_stn *out, int cap) {
  const char *sel = strstr(html, "name=\"stn\"");
  if (!sel) sel = strstr(html, "name='stn'");
  if (!sel) return 0;
  const char *end = strstr(sel, "</select>");
  if (!end) return 0;
  int n = 0;
  const char *p = sel;
  while (p < end && n < cap) {
    const char *o = strstr(p, "<option");
    if (!o || o >= end) break;
    const char *gt = strchr(o, '>');
    if (!gt || gt >= end) break;
    const char *val = strstr(o, "value=\"");
    if (!val || val >= gt) val = strstr(o, "value='");
    if (!val || val >= gt) { p = gt + 1; continue; }
    char quote = val[6];
    const char *vs = val + 7;
    const char *ve = strchr(vs, quote);
    if (!ve || ve >= gt) { p = gt + 1; continue; }
    const char *close = strstr(gt + 1, "</option>");
    if (!close || close > end) close = end;
    char *code = trim_dup(vs, (size_t)(ve - vs));
    char *name = trim_dup(gt + 1, (size_t)(close - gt - 1));
    if (code && name && code[0] && strlen(code) <= 3) {
      snprintf(out[n].code, sizeof out[n].code, "%s", code);
      snprintf(out[n].name, sizeof out[n].name, "%s", name);
      n++;
    }
    free(code);
    free(name);
    p = close < end ? close + 9 : end;
  }
  return n;
}

static char *fetch_url(http_client *http, const char *url, jo_failset *fs,
                       long timeout_ms) {
  char *body = feed_get_text(http, url, (int)timeout_ms);
  long st = feed_last_json_status();
  if (!body || !*body) {
    jo_failset_note(fs, url, 0, st, NULL);
    free(body);
    return NULL;
  }
  jo_failset_note(fs, url, 1, st, NULL);
  return body;
}

static int parse_hour_field(const char *p) {
  char b[4] = { p[0], p[1], p[2], 0 };
  char *end = NULL;
  long v = strtol(b, &end, 10);
  if (end == b) return 0;
  (void)v;
  return 1;
}

static int emit_day(intel_sink *sink, const char *station_code,
                    const char *station_name, const char *kind,
                    const char *line, const char *url, int want_year,
                    int want_month) {
  if (strlen(line) < 78) return 0;
  char yb[3] = { line[72], line[73], 0 };
  char mb[3] = { line[74], line[75], 0 };
  char db[3] = { line[76], line[77], 0 };
  char sb[3] = { line[78], line[79], 0 };
  if (strcmp(sb, station_code) != 0) return 0;
  int y2 = atoi(yb), mo = atoi(mb), da = atoi(db);
  if (y2 <= 0 || mo < 1 || mo > 12 || da < 1 || da > 31) return 0;
  int year = 2000 + y2;
  if (year != want_year || mo != want_month) return 0;

  cJSON *hours = cJSON_CreateArray();
  int numeric = 0;
  for (int h = 0; h < 24; h++) {
    const char *f = line + h * 3;
    if (parse_hour_field(f)) {
      char b[4] = { f[0], f[1], f[2], 0 };
      cJSON_AddItemToArray(hours, cJSON_CreateNumber((double)strtol(b, NULL, 10)));
      numeric++;
    } else {
      cJSON_AddItemToArray(hours, cJSON_CreateNull());
    }
  }
  if (numeric == 0) { cJSON_Delete(hours); return 0; }

  char date[16];
  struct tm dtm;
  memset(&dtm, 0, sizeof dtm);
  dtm.tm_year = year - 1900;
  dtm.tm_mon = mo - 1;
  dtm.tm_mday = da;
  if (!strftime(date, sizeof date, "%Y-%m-%d", &dtm)) return 0;
  char key[96];
  snprintf(key, sizeof key, "%s|%s", station_code, date);

  cJSON *p = cJSON_CreateObject();
  cJSON_AddStringToObject(p, "station_code", station_code);
  cJSON_AddStringToObject(p, "station_name", station_name);
  cJSON_AddStringToObject(p, "kind", kind);
  cJSON_AddStringToObject(p, "date", date);
  cJSON_AddNumberToObject(p, "year", year);
  cJSON_AddNumberToObject(p, "month", mo);
  cJSON_AddNumberToObject(p, "day", da);
  cJSON_AddItemToObject(p, "hourly_cm", hours);
  cJSON_AddStringToObject(p, "raw_line", line);
  char *pj = cJSON_PrintUnformatted(p);

  char title[256], summary[256];
  snprintf(title, sizeof title, "%s (%s) tide hourly %s", station_name,
           station_code, date);
  snprintf(summary, sizeof summary,
           "JMA %s hourly tide values for %s at %s, 24 hours (cm); raw high/low tail preserved.",
           kind, station_name, date);

  intel_item it = {0};
  it.remote_key      = key;
  it.title           = title;
  it.summary         = summary;
  it.link            = url;
  it.lang            = "ja";
  it.published_at    = NULL;
  it.record_type     = "tide-hourly";
  it.properties_json = pj ? pj : "{}";
  it.tags_json       = "[\"japan\",\"tide\",\"ocean\",\"jma\",\"hourly\"]";
  int rc = sink->emit(sink, &it);
  free(pj);
  cJSON_Delete(p);
  return rc >= 0;
}

static int run_station_month(const source_ctx *ctx, intel_sink *sink,
                             const jma_stn *st, const char *url,
                             const char *kind, int year, int month,
                             jo_failset *fs) {
  char *body = fetch_url(ctx->http, url, fs, 30000);
  if (!body) return 0;
  int n = 0;
  char *save = NULL;
  for (char *line = strtok_r(body, "\n", &save); line;
       line = strtok_r(NULL, "\n", &save)) {
    size_t L = strlen(line);
    while (L && line[L - 1] == '\r') line[--L] = 0;
    if (n == 0 && L == 0) continue;
    if (emit_day(sink, st->code, st->name, kind, line, url, year, month))
      n++;
  }
  free(body);
  return n;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  jo_failset fs;
  jo_failset_init(&fs);

  char *page = fetch_url(ctx->http, JMA_STN_PAGE, &fs, 30000);
  jma_stn stns[160];
  int ns = page ? parse_stations(page, stns, 160) : 0;
  free(page);
  if (ns <= 0) {
    fprintf(stderr, "[jma-tide-hourly] no station list parsed\n");
    jo_failset_flush(&fs, sink, ctx->source_id, "station list", 0);
    return -1;
  }

  int cy, cm, gy, gm;
  jst_ym(0, &cy, &cm);
  jst_ym(1, &gy, &gm);

  /* Confirmed monthly file: normally last month; early in a month the latest
   * confirmed edition may still be two months back, so probe the first station
   * once and step back one more month if the first file is not served. */
  int back = 1;
  char url[300];
  snprintf(url, sizeof url, JMA_GENBO_FMT, gy, gy, gm, gy, gm, stns[0].code);
  char *probe = fetch_url(ctx->http, url, &fs, 30000);
  if (!probe) {
    int gy2, gm2;
    jst_ym(2, &gy2, &gm2);
    snprintf(url, sizeof url, JMA_GENBO_FMT, gy2, gy2, gm2, gy2, gm2,
             stns[0].code);
    char *probe2 = fetch_url(ctx->http, url, &fs, 30000);
    if (probe2) {
      free(probe2);
      gy = gy2;
      gm = gm2;
      back = 2;
    }
  } else {
    free(probe);
  }
  (void)back;

  int total = 0, failed_stations = 0;
  for (int i = 0; i < ns; i++) {
    char gurl[300], surl[300];
    snprintf(gurl, sizeof gurl, JMA_GENBO_FMT, gy, gy, gm, gy, gm, stns[i].code);
    snprintf(surl, sizeof surl, JMA_SOKUHO_FMT, cy, cm, cy, cm, stns[i].code);

    int before_fail = fs.failed;
    int ng = run_station_month(ctx, sink, &stns[i], gurl, "confirmed",
                               gy, gm, &fs);
    int nsu = run_station_month(ctx, sink, &stns[i], surl, "preliminary",
                                cy, cm, &fs);
    total += ng + nsu;
    if (fs.failed > before_fail) failed_stations++;
    fprintf(stderr, "[jma-tide-hourly] %s %s: %d confirmed + %d preliminary\n",
            stns[i].code, stns[i].name, ng, nsu);
  }

  fprintf(stderr, "[jma-tide-hourly] emitted %d over %d stations "
                  "(%d with a failed fetch)\n", total, ns, failed_stations);
  int rc = jo_failset_rc(&fs, total);
  jo_failset_flush(&fs, sink, ctx->source_id, "station monthly files", total);
  return rc;
}

static const source_def jma_tide_hourly_def = {
  .id = "jma-tide-hourly", .collector = "environment",
  .name = "JMA Tide Levels — hourly observations",
  .name_ja = "気象庁 潮位 毎時観測値",
  .category = "environment", .type = "dataset",
  .url = "https://www.data.jma.go.jp/kaiyou/db/tide/",
  .description = "JMA hourly tide observations (cm) for every station in the genbo station list: latest confirmed month plus current preliminary month, one record per station-day with all 24 hourly values and raw line tail.",
  .free_tier = 1,
  .update_interval_sec = 21600, .run = run,
};
REGISTER_SOURCE(jma_tide_hourly_def)
