/* collectors/health/sources/idwr_weekly.c
 *
 * NIID/JIHS Infectious Disease Weekly Report (IDWR) weekly provisional CSVs.
 * The weekly report PDFs are PDF-only, but the preliminary surveillance CSVs
 * are published per ISO week at:
 *   https://id-info.jihs.go.jp/surveillance/idwr/provisional/{YYYY}/{WW}/
 *       {YYYY}-{WW}-{zensu|teiten|teiten-ruiseki|teiten-tougai|ari|animal}.csv
 *       week{WW}-trend.csv
 * Files are CP932 and carry 3-4 row multi-level headers (disease × metric).
 * This collector resolves the newest published ISO week (starting two weeks
 * back in JST and stepping back until zensu.csv exists), fetches all seven
 * files and emits every data row with its raw cells, resolved column labels
 * where the matrix has them, and the header text preserved. */
#include "source.h"
#include "lib/feedlib.h"
#include "lib/csv.h"
#include "third_party/cJSON.h"
#include "_partial_failure.inc"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define IDWR_BASE \
  "https://id-info.jihs.go.jp/surveillance/idwr/provisional/%s/%s/%s-%s-%s.csv"
#define IDWR_TREND \
  "https://id-info.jihs.go.jp/surveillance/idwr/provisional/%s/%s/week%s-trend.csv"

static const char *cell(const cJSON *row, int i) {
  const cJSON *c = cJSON_GetArrayItem((cJSON *)row, i);
  return (c && cJSON_IsString(c) && c->valuestring) ? c->valuestring : "";
}

static int row_empty(const cJSON *row) {
  int n = cJSON_GetArraySize((cJSON *)row);
  for (int i = 0; i < n; i++) {
    const char *s = cell(row, i);
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    if (*s) return 0;
  }
  return 1;
}

static int row_width(const cJSON *row) {
  return cJSON_GetArraySize((cJSON *)row);
}

static void add_cells(cJSON *p, const cJSON *row) {
  cJSON *arr = cJSON_CreateArray();
  int n = row_width(row);
  for (int i = 0; i < n; i++) cJSON_AddItemToArray(arr, cJSON_CreateString(cell(row, i)));
  cJSON_AddItemToObject(p, "cells", arr);
}

static void add_columns(cJSON *p, cJSON *cols) {
  cJSON_AddItemToObject(p, "columns", cols);
}

static int emit_row(intel_sink *sink, const char *source_id, int year,
                    int week, const char *kind, const char *title,
                    const char *period, const char *disease,
                    const char *row_label, const cJSON *row, cJSON *cols,
                    int row_index) {
  char key[160], t[300], sum[300];
  snprintf(key, sizeof key, "%04d-W%02d|%s|%s|%d", year, week, kind,
           disease && *disease ? disease : "-", row_index);
  snprintf(t, sizeof t, "%s — %s%s%s", row_label && *row_label ? row_label : kind,
           title ? title : kind,
           disease && *disease ? " / " : "", disease && *disease ? disease : "");
  snprintf(sum, sizeof sum, "IDWR %04d week %02d %s%s%s%s",
           year, week, kind,
           period && *period ? " — " : "", period && *period ? period : "",
           cols ? " (header-mapped matrix)" : " (raw CSV row)");

  cJSON *p = cJSON_CreateObject();
  cJSON_AddNumberToObject(p, "year", year);
  cJSON_AddNumberToObject(p, "week", week);
  cJSON_AddStringToObject(p, "kind", kind);
  if (title) cJSON_AddStringToObject(p, "title", title);
  if (period) cJSON_AddStringToObject(p, "period", period);
  if (row_label) cJSON_AddStringToObject(p, "row_label", row_label);
  if (disease && *disease) cJSON_AddStringToObject(p, "disease", disease);
  cJSON_AddNumberToObject(p, "row_index", row_index);
  if (cols) add_columns(p, cJSON_Duplicate(cols, 1));
  add_cells(p, row);
  char *pj = cJSON_PrintUnformatted(p);

  intel_item it = {0};
  it.remote_key      = key;
  it.title           = t;
  it.summary         = sum;
  it.link            = "https://www.niid.go.jp/niid/ja/idwr.html";
  it.lang            = "ja";
  it.record_type     = "idwr-weekly-provisional";
  it.properties_json = pj ? pj : "{}";
  it.tags_json       = "[\"japan\",\"health\",\"surveillance\",\"idwr\",\"infectious-disease\"]";
  int rc = sink->emit(sink, &it);
  free(pj);
  cJSON_Delete(p);
  return rc >= 0;
}

static cJSON *make_simple_columns(const cJSON *hdr_group, const cJSON *hdr_metric,
                                  int maxc) {
  cJSON *cols = cJSON_CreateArray();
  char last[256] = "";
  for (int c = 0; c < maxc; c++) {
    const char *g = hdr_group ? cell(hdr_group, c) : "";
    const char *m = hdr_metric ? cell(hdr_metric, c) : "";
    if (*g) snprintf(last, sizeof last, "%s", g);
    char combined[512];
    if (c == 0) {
      snprintf(combined, sizeof combined, "%s", *g ? g : "label");
    } else if (*m) {
      snprintf(combined, sizeof combined, "%s_%s", last, m);
    } else {
      snprintf(combined, sizeof combined, "%s", last);
    }
    cJSON_AddItemToArray(cols, cJSON_CreateString(combined));
  }
  return cols;
}

static int emit_simple_file(intel_sink *sink, const char *source_id, int year,
                            int week, const char *kind, cJSON *rows) {
  int n = cJSON_GetArraySize(rows);
  if (n < 5) return 0;
  cJSON *r0 = cJSON_GetArrayItem(rows, 0); /* exhaustive-ok: row 0 is the file title above the data rows, all data rows are iterated below */
  cJSON *r1 = cJSON_GetArrayItem(rows, 1);
  cJSON *hdr_group = cJSON_GetArrayItem(rows, 2);
  cJSON *hdr_metric = cJSON_GetArrayItem(rows, 3);
  int maxc = row_width(hdr_metric);
  if (row_width(hdr_group) > maxc) maxc = row_width(hdr_group);
  cJSON *cols = make_simple_columns(hdr_group, hdr_metric, maxc);
  const char *title = cell(r0, 0);
  const char *period = cell(r1, 0);
  int emitted = 0;
  for (int i = 4; i < n; i++) {
    cJSON *row = cJSON_GetArrayItem(rows, i);
    if (row_empty(row)) continue;
    const char *label = cell(row, 0);
    if (emit_row(sink, source_id, year, week, kind, title, period, NULL,
                 label, row, cols, i))
      emitted++;
  }
  cJSON_Delete(cols);
  return emitted;
}

static int emit_tougai_file(intel_sink *sink, const char *source_id, int year,
                            int week, cJSON *rows) {
  int n = cJSON_GetArraySize(rows);
  if (n < 3) return 0;
  cJSON *r0 = cJSON_GetArrayItem(rows, 0); /* exhaustive-ok: row 0 is the file title above the data rows, all data rows are iterated below */
  cJSON *r1 = cJSON_GetArrayItem(rows, 1);
  const char *title = cell(r0, 0);
  const char *period = cell(r1, 0);
  int emitted = 0, i = 2;
  while (i < n) {
    cJSON *row = cJSON_GetArrayItem(rows, i);
    if (row_empty(row)) { i++; continue; }
    const char *first = cell(row, 0);
    int rest_empty = 1;
    for (int c = 1; c < row_width(row); c++) {
      const char *s = cell(row, c);
      while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
      if (*s) { rest_empty = 0; break; }
    }
    if (!*first || !rest_empty) { i++; continue; }
    const char *disease = first;
    if (i + 2 >= n) break;
    cJSON *hdr_weeks = cJSON_GetArrayItem(rows, i + 1);
    cJSON *hdr_metrics = cJSON_GetArrayItem(rows, i + 2);
    int maxc = row_width(hdr_weeks);
    if (row_width(hdr_metrics) > maxc) maxc = row_width(hdr_metrics);
    cJSON *cols = make_simple_columns(hdr_weeks, hdr_metrics, maxc);
    i += 3;
    while (i < n) {
      cJSON *drow = cJSON_GetArrayItem(rows, i);
      if (row_empty(drow)) break;
      const char *label = cell(drow, 0);
      if (emit_row(sink, source_id, year, week, "teiten-tougai", title,
                   period, disease, label, drow, cols, i))
        emitted++;
      i++;
    }
    cJSON_Delete(cols);
    i++;
  }
  return emitted;
}

static int emit_trend_file(intel_sink *sink, const char *source_id, int year,
                           int week, cJSON *rows) {
  int n = cJSON_GetArraySize(rows), emitted = 0;
  if (n == 0) return 0;
  const char *title = cell(cJSON_GetArrayItem(rows, 0), 0); /* exhaustive-ok: row 0 is the file title above the trend rows, all rows are iterated below */
  for (int i = 0; i < n; i++) {
    cJSON *row = cJSON_GetArrayItem(rows, i);
    if (row_empty(row)) continue;
    const char *label = cell(row, 0);
    if (emit_row(sink, source_id, year, week, "trend", title,
                 i == 0 ? "notes/header" : NULL, NULL, label, row, NULL, i))
      emitted++;
  }
  return emitted;
}

static int emit_one_file(intel_sink *sink, const char *source_id, int year,
                         int week, const char *kind, const char *body,
                         size_t len) {
  char *text = csv_decode_charset(body, len, "CP932");
  if (!text) {
    fprintf(stderr, "[idwr-weekly] %s decode failed\n", kind);
    return -1;
  }
  cJSON *rows = csv_parse(text, 0);
  free(text);
  if (!rows) {
    fprintf(stderr, "[idwr-weekly] %s parse failed\n", kind);
    return -1;
  }
  int n;
  if (!strcmp(kind, "teiten-tougai"))
    n = emit_tougai_file(sink, source_id, year, week, rows);
  else if (!strcmp(kind, "trend"))
    n = emit_trend_file(sink, source_id, year, week, rows);
  else
    n = emit_simple_file(sink, source_id, year, week, kind, rows);
  cJSON_Delete(rows);
  return n;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  jo_failset fs;
  jo_failset_init(&fs);
  time_t now = time(NULL) + 9 * 3600;   /* JST */
  char year[16] = {0}, week[8] = {0};

  for (int attempt = 0; attempt < 12; attempt++) {
    time_t t = now - (time_t)(14 + attempt * 7) * 86400;
    struct tm g;
    if (!gmtime_r(&t, &g)) continue;
    char y[16], w[8];
    if (!strftime(y, sizeof y, "%G", &g) ||
        !strftime(w, sizeof w, "%V", &g)) continue;
    char probe[512];
    snprintf(probe, sizeof probe, IDWR_BASE, y, w, y, w, "zensu");
    char *body = feed_get_text(ctx->http, probe, 30000);
    long st = feed_last_json_status();
    if (body && *body) {
      jo_failset_note(&fs, probe, 1, st, NULL);
      snprintf(year, sizeof year, "%s", y);
      snprintf(week, sizeof week, "%s", w);
      /* process zensu with the body already fetched */
      int n = 0;
      if (st == 200) n = emit_one_file(sink, ctx->source_id, atoi(year), atoi(week),
                                       "zensu", body, strlen(body));
      free(body);
      int total = n > 0 ? n : 0;
      static const char *const kinds[] = {
        "teiten", "teiten-ruiseki", "teiten-tougai", "ari", "animal", NULL
      };
      for (int k = 0; kinds[k]; k++) {
        char u[512];
        snprintf(u, sizeof u, IDWR_BASE, year, week, year, week, kinds[k]);
        char *b = feed_get_text(ctx->http, u, 30000);
        long s2 = feed_last_json_status();
        if (!b || !*b) {
          jo_failset_note(&fs, u, 0, s2, NULL);
          free(b);
          continue;
        }
        jo_failset_note(&fs, u, 1, s2, NULL);
        int got = emit_one_file(sink, ctx->source_id, atoi(year), atoi(week),
                                kinds[k], b, strlen(b));
        if (got > 0) total += got;
        free(b);
      }
      {
        char u[512];
        snprintf(u, sizeof u, IDWR_TREND, year, week, week);
        char *b = feed_get_text(ctx->http, u, 30000);
        long s2 = feed_last_json_status();
        if (!b || !*b) {
          jo_failset_note(&fs, u, 0, s2, NULL);
          free(b);
        } else {
          jo_failset_note(&fs, u, 1, s2, NULL);
          int got = emit_one_file(sink, ctx->source_id, atoi(year), atoi(week),
                                  "trend", b, strlen(b));
          if (got > 0) total += got;
          free(b);
        }
      }
      fprintf(stderr, "[idwr-weekly] %s-W%s emitted %d\n", year, week, total);
      int frc = jo_failset_rc(&fs, total);
      jo_failset_flush(&fs, sink, ctx->source_id, "weekly provisional CSVs",
                       total);
      return frc;
    }
    jo_failset_note(&fs, probe, 0, st, NULL);
    free(body);
  }

  fprintf(stderr, "[idwr-weekly] no published week found in 12-week window\n");
  jo_failset_flush(&fs, sink, ctx->source_id, "weekly provisional CSVs", 0);
  return -1;
}

static const source_def idwr_weekly_def = {
  .id = "idwr-weekly-provisional", .collector = "health",
  .name = "NIID IDWR weekly provisional surveillance CSVs",
  .name_ja = "感染症発生動向調査週報 速報CSV",
  .category = "health", .type = "dataset",
  .url = "https://www.niid.go.jp/niid/ja/idwr.html",
  .description = "Weekly provisional infectious-disease surveillance matrices from NIID/JIHS: zensu, teiten, teiten-ruiseki, teiten-tougai, ari, animal and trend CSVs for the newest published ISO week (CP932, multi-row disease x metric headers), every data row preserved with raw cells and resolved column labels.",
  .free_tier = 1,
  .update_interval_sec = 43200, .run = run,
};
REGISTER_SOURCE(idwr_weekly_def)
