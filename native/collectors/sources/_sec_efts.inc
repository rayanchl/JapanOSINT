/* collectors/sources/_sec_efts.inc — walk every page of an EDGAR full-text
 * search (efts.sec.gov/LATEST/search-index).
 *
 * EFTS answers one page of hits per request ({"hits":{"total":{"value":N,
 * "relation":"eq"|"gte"},"hits":[...]}}) and takes the offset as `from`.
 * Reading only the first page kept the first hits of a query and dropped the
 * rest silently (rule 2). The index behind it is Elasticsearch, which refuses
 * an offset past 10,000 and reports such totals as relation "gte": a walk that
 * stops there says so in a truncation notice rather than claiming the set.
 *
 * Every page is recorded in the caller's jo_failset, so a refused page 1 makes
 * the walk return NULL (a failure, never "no filings") and a refused later
 * page ends the walk with `*short_walk` set. */
#ifndef JO_SEC_EFTS_INC
#define JO_SEC_EFTS_INC

#include "_partial_failure.inc"
#include "lib/jocore.h"
#include "lib/feedlib.h"
#include "third_party/cJSON.h"
#include <stdio.h>
#include <string.h>

#define SEC_EFTS_MAX_FROM 10000   /* Elasticsearch max_result_window behind EFTS */

typedef struct {
  long total;        /* hits.total.value, -1 when absent */
  int  total_is_lower_bound;   /* relation "gte" */
  int  short_walk;   /* a later page failed, or the offset ceiling stopped it */
  const char *why;   /* words for the notice when short_walk */
} sec_efts_info;

/* Returns a new array of every hit object (caller cJSON_Delete), or NULL when
 * page 1 failed or was not an EFTS answer. `base_url` has a query string. */
static inline cJSON *sec_efts_walk(http_client *http, const char *base_url,
                                   const char *const *headers, jo_failset *fs,
                                   sec_efts_info *info) {
  sec_efts_info z = { -1, 0, 0, NULL };
  if (info) *info = z;
  cJSON *all = cJSON_CreateArray();
  if (!all) return NULL;
  long from = 0;
  for (int page = 0;; page++) {
    char url[1280];
    if (from > 0) snprintf(url, sizeof url, "%s&from=%ld", base_url, from);
    else          snprintf(url, sizeof url, "%s", base_url);
    feed_last_json_status_reset();
    cJSON *json = feed_get_json_h(http, url, headers, 30000);
    long st = feed_last_json_status();
    cJSON *hits = json ? cJSON_GetObjectItem(json, "hits") : NULL;
    cJSON *arr  = hits ? cJSON_GetObjectItem(hits, "hits") : NULL;
    if (!cJSON_IsArray(arr)) {
      jo_failset_note(fs, url, 0, json ? 200 : st,
                      json ? "HTTP 200 whose body is not an EFTS hit list" : NULL);
      cJSON_Delete(json);
      if (page == 0) { cJSON_Delete(all); return NULL; }
      if (info) { info->short_walk = 1; info->why = "a later EFTS page failed"; }
      break;
    }
    jo_failset_note(fs, url, 1, 200, NULL);
    if (page == 0 && info) {
      cJSON *tot = cJSON_GetObjectItem(hits, "total");
      cJSON *v = tot ? cJSON_GetObjectItem(tot, "value") : NULL;
      cJSON *rel = tot ? cJSON_GetObjectItem(tot, "relation") : NULL;
      if (cJSON_IsNumber(v)) info->total = (long)v->valuedouble;
      if (cJSON_IsString(rel) && strcmp(rel->valuestring, "gte") == 0)
        info->total_is_lower_bound = 1;
    }
    int got = cJSON_GetArraySize(arr);
    while (cJSON_GetArraySize(arr) > 0)
      cJSON_AddItemToArray(all, cJSON_DetachItemFromArray(arr, 0));
    cJSON_Delete(json);
    from += got;
    long total = info ? info->total : -1;
    if (got == 0) {
      if (total >= 0 && from < total && info) {
        info->short_walk = 1;
        info->why = "EFTS returned an empty page before its stated total";
      }
      break;
    }
    if (total >= 0 && from >= total && !(info && info->total_is_lower_bound)) break;
    if (total < 0) {                          /* no total: cannot tell if more exists */
      if (info) { info->short_walk = 1; info->why = "EFTS stated no total, so only page 1 was read"; }
      break;
    }
    if (from >= SEC_EFTS_MAX_FROM) {
      if (info) {
        info->short_walk = 1;
        info->why = "EFTS refuses offsets past 10,000 hits";
      }
      break;
    }
  }
  return all;
}

/* File the truncation notice for a short walk. */
static inline void sec_efts_disclose(intel_sink *sink, const char *source_id,
                                     const char *scope, long used,
                                     const sec_efts_info *info) {
  if (!info || !(info->short_walk || info->total_is_lower_bound)) return;
  cJSON *x = cJSON_CreateObject();
  if (x && info->total_is_lower_bound)
    cJSON_AddBoolToObject(x, "total_is_lower_bound", 1);
  jo_truncation_notice_ex(sink, source_id, scope, used,
    info->total_is_lower_bound ? -1 : info->total,
    info->why ? info->why : "EFTS reported its total only as a lower bound",
    "narrow the query (dateRange, forms, ciks) so EFTS can return every hit", x);
}

#endif
