/* collectors/environment/sources/jma_tide_prediction.c
 *
 * JMA tide-table predictions (潮位表, astronomical tide on chart datum).
 * Station list comes from the suisan station.php POST (year form) plus the
 * two island stations linked from the suisan index page (CC 父島, MC 南鳥島);
 * 241 stations measured 2026-12-24. Each station has one fixed-width yearly
 * text file at
 *   https://www.data.jma.go.jp/kaiyou/data/db/tide/suisan/txt/{YYYY}/{STN}.txt
 * Line layout matches the genbo files: 24 x 3-char hourly values (cm), then
 * YYMMDD and station code at 72..79, then high/low prediction times/levels in
 * the remainder (preserved verbatim in each day's raw_line). One record is
 * emitted per station-month with every day and all 24 hourly values. */
#include "source.h"
#include "lib/feedlib.h"
#include "lib/htmlparse.h"
#include "third_party/cJSON.h"
#include "_partial_failure.inc"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define JMA_SUISAN_INDEX \
  "https://www.data.jma.go.jp/kaiyou/db/tide/suisan/index.php"
#define JMA_SUISAN_STATION \
  "https://www.data.jma.go.jp/kaiyou/db/tide/suisan/station.php"
#define JMA_SUISAN_FMT \
  "https://www.data.jma.go.jp/kaiyou/data/db/tide/suisan/txt/%04d/%.3s.txt"

typedef struct { char code[4]; char name[64]; } pred_stn;

static int jst_year(void) {
  time_t t = time(NULL) + 9 * 3600;
  struct tm g;
  if (!gmtime_r(&t, &g)) return 2026;
  return g.tm_year + 1900;
}

static void add_station(pred_stn *out, int *n, int cap,
                        const char *code, const char *name) {
  if (!code || !code[0] || strlen(code) > 3 || *n >= cap) return;
  for (int i = 0; i < *n; i++)
    if (strcmp(out[i].code, code) == 0) return;
  snprintf(out[*n].code, sizeof out[*n].code, "%s", code);
  const char *nm = (name && name[0]) ? name : code;
  snprintf(out[*n].name, sizeof out[*n].name, "%.63s", nm);
  (*n)++;
}

static void parse_station_anchors(const char *html, pred_stn *out, int *n,
                                  int cap) {
  html_anchor a;
  for (const char *p = html_anchor_next(html, &a); p;
       p = html_anchor_next(p, &a)) {
    if (!a.href || !a.href_len) continue;
    const char *q = strstr(a.href, "stn=");
    if (!q || q >= a.href + a.href_len) continue;
    q += 4;
    if (q + 2 > a.href + a.href_len) continue;
    char code[4] = { q[0], q[1], 0 };
    if (code[0] == '&' || code[0] == '#') continue;
    add_station(out, n, cap, code, a.text);
  }
}

static char *fetch_text(http_client *http, const char *url, jo_failset *fs) {
  char *body = feed_get_text(http, url, 30000);
  long st = feed_last_json_status();
  if (!body || !*body) {
    jo_failset_note(fs, url, 0, st, NULL);
    free(body);
    return NULL;
  }
  jo_failset_note(fs, url, 1, st, NULL);
  return body;
}

static int hour_ok(const char *p) {
  char b[4] = { p[0], p[1], p[2], 0 };
  char *end = NULL;
  (void)strtol(b, &end, 10);
  return end != b;
}

static int parse_line(const char *line, const char *code, int year, int month,
                      int day, const char *date, cJSON **out_day) {
  if (strlen(line) < 80) return 0;
  char yb[3] = { line[72], line[73], 0 };
  char mb[3] = { line[74], line[75], 0 };
  char db[3] = { line[76], line[77], 0 };
  char sb[3] = { line[78], line[79], 0 };
  if (strcmp(sb, code) != 0) return 0;
  int y2 = atoi(yb), mo = atoi(mb), da = atoi(db);
  if (y2 <= 0 || mo < 1 || mo > 12 || da < 1 || da > 31) return 0;
  int full_year = 2000 + y2;
  if (full_year != year || mo != month || da != day) return 0;

  cJSON *hours = cJSON_CreateArray();
  int numeric = 0;
  for (int h = 0; h < 24; h++) {
    const char *f = line + h * 3;
    if (hour_ok(f)) {
      char b[4] = { f[0], f[1], f[2], 0 };
      cJSON_AddItemToArray(hours,
                           cJSON_CreateNumber((double)strtol(b, NULL, 10)));
      numeric++;
    } else {
      cJSON_AddItemToArray(hours, cJSON_CreateNull());
    }
  }
  if (numeric == 0) { cJSON_Delete(hours); return 0; }

  cJSON *d = cJSON_CreateObject();
  cJSON_AddStringToObject(d, "date", date);
  cJSON_AddNumberToObject(d, "day", da);
  cJSON_AddItemToObject(d, "hourly_cm", hours);
  cJSON_AddStringToObject(d, "raw_line", line);
  *out_day = d;
  return 1;
}

static int emit_month(intel_sink *sink, const pred_stn *st,
                      const char *kind, int year, int month,
                      cJSON *days, const char *url) {
  int nd = cJSON_GetArraySize(days);
  if (nd == 0) { cJSON_Delete(days); return 0; }
  char ym[16], title[256], summary[256], key[96];
  struct tm dtm;
  memset(&dtm, 0, sizeof dtm);
  dtm.tm_year = year - 1900;
  dtm.tm_mon = month - 1;
  dtm.tm_mday = 1;
  if (!strftime(ym, sizeof ym, "%Y-%m", &dtm)) return 0;
  snprintf(key, sizeof key, "%.3s|%s", st->code, ym);
  snprintf(title, sizeof title, "%.63s (%.3s) tide table %s", st->name,
           st->code, ym);
  snprintf(summary, sizeof summary,
           "JMA astronomical tide-table predictions for %.63s (%.3s), %s: %d day(s) x 24 hourly values (cm) with high/low raw tail.",
           st->name, st->code, ym, nd);

  cJSON *p = cJSON_CreateObject();
  cJSON_AddStringToObject(p, "station_code", st->code);
  cJSON_AddStringToObject(p, "station_name", st->name);
  cJSON_AddStringToObject(p, "month", ym);
  cJSON_AddNumberToObject(p, "year", year);
  cJSON_AddNumberToObject(p, "month_number", month);
  cJSON_AddStringToObject(p, "kind", kind);
  cJSON_AddItemToObject(p, "days", days);
  char *pj = cJSON_PrintUnformatted(p);

  intel_item it = {0};
  it.remote_key      = key;
  it.title           = title;
  it.summary         = summary;
  it.link            = url;
  it.lang            = "ja";
  it.record_type     = "tide-prediction-month";
  it.properties_json = pj ? pj : "{}";
  it.tags_json       = "[\"japan\",\"tide\",\"prediction\",\"jma\",\"astronomical\"]";
  int rc = sink->emit(sink, &it);
  free(pj);
  cJSON_Delete(p);
  return rc >= 0;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  jo_failset fs;
  jo_failset_init(&fs);
  int year = jst_year();

  char body[32];
  snprintf(body, sizeof body, "ys=%d", year);
  const char *hdrs[] = { "Content-Type: application/x-www-form-urlencoded",
                         "Accept: text/html,*/*", NULL };
  http_response hr = {0};
  int rc = http_request(ctx->http, "POST", JMA_SUISAN_STATION, hdrs, body,
                        strlen(body), 30000, 1, &hr);
  pred_stn stns[300];
  int ns = 0;
  if (rc == 0 && hr.status == 200 && hr.body) {
    jo_failset_note(&fs, JMA_SUISAN_STATION, 1, hr.status, NULL);
    parse_station_anchors(hr.body, stns, &ns, 300);
  } else {
    jo_failset_note(&fs, JMA_SUISAN_STATION, 0,
                    rc == 0 ? hr.status : -1, NULL);
  }
  http_response_free(&hr);

  char *idx = fetch_text(ctx->http, JMA_SUISAN_INDEX, &fs);
  if (idx) {
    parse_station_anchors(idx, stns, &ns, 300);
    free(idx);
  }
  if (ns <= 0) {
    fprintf(stderr, "[jma-tide-prediction] no stations parsed\n");
    jo_failset_flush(&fs, sink, ctx->source_id, "station list", 0);
    return -1;
  }

  int total = 0, failed_stations = 0;
  for (int i = 0; i < ns; i++) {
    char url[300];
    snprintf(url, sizeof url, JMA_SUISAN_FMT, year, stns[i].code);
    int before = fs.failed;
    char *csv = fetch_text(ctx->http, url, &fs);
    if (!csv) {
      failed_stations++;
      fprintf(stderr, "[jma-tide-prediction] %s fetch failed\n",
              stns[i].code);
      continue;
    }
    cJSON *months[12];
    for (int m = 0; m < 12; m++) months[m] = cJSON_CreateArray();
    char *save = NULL;
    for (char *line = strtok_r(csv, "\n", &save); line;
         line = strtok_r(NULL, "\n", &save)) {
      size_t L = strlen(line);
      while (L && line[L - 1] == '\r') line[--L] = 0;
      if (L < 80) continue;
      char yb[3] = { line[72], line[73], 0 };
      char mb[3] = { line[74], line[75], 0 };
      char db[3] = { line[76], line[77], 0 };
      char sb[3] = { line[78], line[79], 0 };
      if (strcmp(sb, stns[i].code) != 0) continue;
      int y2 = atoi(yb), mo = atoi(mb), da = atoi(db);
      if (y2 <= 0 || (2000 + y2) != year || mo < 1 || mo > 12 ||
          da < 1 || da > 31) continue;
      char date[16];
      struct tm dtm;
      memset(&dtm, 0, sizeof dtm);
      dtm.tm_year = year - 1900;
      dtm.tm_mon = mo - 1;
      dtm.tm_mday = da;
      if (!strftime(date, sizeof date, "%Y-%m-%d", &dtm)) continue;
      cJSON *day = NULL;
      if (!parse_line(line, stns[i].code, year, mo, da, date, &day)) continue;
      cJSON_AddItemToArray(months[mo - 1], day);
    }
    free(csv);
    int got = 0;
    for (int m = 0; m < 12; m++) { /* exhaustive-ok: 12 calendar months in a year */
      if (emit_month(sink, &stns[i], "astronomical_prediction",
                     year, m + 1, months[m], url))
        got++;
      months[m] = NULL;
    }
    total += got;
    if (fs.failed > before) failed_stations++;
    fprintf(stderr, "[jma-tide-prediction] %s %s: %d month(s)\n",
            stns[i].code, stns[i].name, got);
  }

  fprintf(stderr, "[jma-tide-prediction] emitted %d over %d stations "
                  "(%d with failed fetch)\n", total, ns, failed_stations);
  int frc = jo_failset_rc(&fs, total);
  jo_failset_flush(&fs, sink, ctx->source_id, "station yearly tide tables",
                   total);
  return frc;
}

static const source_def jma_tide_prediction_def = {
  .id = "jma-tide-prediction", .collector = "environment",
  .name = "JMA Tide Predictions — astronomical hourly tables",
  .name_ja = "気象庁 潮位表（天文潮位・毎時）",
  .category = "environment", .type = "dataset",
  .url = "https://www.data.jma.go.jp/kaiyou/db/tide/suisan/",
  .description = "JMA tide-table predictions for every suisan station (241 stations, 2026-12-24) read from the fixed-width yearly text files; one record per station-month with every day, all 24 hourly cm values and the raw high/low tail.",
  .free_tier = 1,
  .update_interval_sec = 604800, .run = run,
};
REGISTER_SOURCE(jma_tide_prediction_def)
