/* collectors/government/sources/edinet_filings.c
 * Port of server/src/collectors/edinetFilings.js (intelEnvelope).
 * FSA EDINET documents.json (Subscription-Key) → one intel row/filing.
 * Gated on EDINET_API_KEY (JS: no key → seed, which we drop → 0 rows).
 * uid = edinet-filings|<d.docID || idx_<i>> (intelUid first non-empty).
 * published_at mirrors d.submitDateTime (source string passthrough; JS does
 * new Date(x).toISOString() — server-tz-coupled, not in uid/props). */
#include "source.h"
#include "lib/feedlib.h"
#include "third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "_credential_notice.inc"  /* key gates file a needs-credential notice */

/* JS truthy string. */
static const char *sv(const cJSON *o, const char *k) {
  const cJSON *v = cJSON_GetObjectItem(o, k);
  return (v && cJSON_IsString(v) && v->valuestring && v->valuestring[0])
           ? v->valuestring : NULL;
}

/* EDINET v2 answers HTTP 200 even for an authentication error: the body
 * carries StatusCode 401 and no results. Read the body-level status before
 * treating an absent results array as an honest empty day. */
static int body_status(const cJSON *data) {
  const cJSON *v = cJSON_GetObjectItem(data, "StatusCode");
  if (!v) v = cJSON_GetObjectItem(data, "statusCode");
  if (!v) {
    const cJSON *meta = cJSON_GetObjectItem(data, "metadata");
    v = meta ? cJSON_GetObjectItem(meta, "status") : NULL;
  }
  if (!v) return 0;
  if (cJSON_IsNumber(v)) return (int)v->valuedouble;
  if (cJSON_IsString(v) && v->valuestring && v->valuestring[0]) {
    char *end = NULL;
    long n = strtol(v->valuestring, &end, 10);
    if (end && end != v->valuestring) return (int)n;
  }
  return 0;
}

static int run(const source_ctx *ctx, intel_sink *sink) {
  const char *key = jo_getenv("EDINET_API_KEY");
  if (!key || !*key) {
    fprintf(stderr, "[edinet-filings] gated (no EDINET_API_KEY)\n");
    return jo_needs_credential(sink, ctx->source_id ? ctx->source_id : "edinet-filings", "edinet-filings", (const char *const[]){"EDINET_API_KEY", NULL}, NULL, NULL);
  }

  /* today() = new Date().toISOString().slice(0,10) (UTC date).
   * strftime rather than snprintf("%04d-%02d-%02d", tm_year + 1900, …): tm_year
   * is an int the compiler cannot bound, so that form can emit up to 33 bytes
   * into this 11-byte buffer and -Wformat-truncation says so. strftime is
   * bounded by construction — it writes nothing and returns 0 rather than
   * cutting a date in half. The rendering is identical for every year this can
   * see. gmtime_r's NULL return is checked too; it was not before, and reading
   * an unset `struct tm` would have queried EDINET for a garbage date. */
  time_t now = time(NULL);
  struct tm g;
  char day[11];
  if (!gmtime_r(&now, &g) || !strftime(day, sizeof day, "%Y-%m-%d", &g)) {
    fprintf(stderr, "[edinet-filings] cannot render today as a date\n");
    return -1;
  }

  char url[512];
  snprintf(url, sizeof url,
    "https://api.edinet-fsa.go.jp/api/v2/documents.json"
    "?date=%s&type=2&Subscription-Key=%s", day, key);

  cJSON *data = feed_get_json(ctx->http, url, 10000);
  if (!data) return -1;

  /* HTTP 200 + StatusCode 401 (invalid/missing subscription key) used to fall
   * through to "results absent → honest empty", hiding a rejected credential. */
  int bst = body_status(data);
  if (bst && bst != 200) {
    const char *msg = sv(data, "message");
    if (msg) fprintf(stderr, "[edinet-filings] upstream body status %d: %.200s\n",
                     bst, msg);
    cJSON_Delete(data);
    if (bst == 401 || bst == 403) {
      return jo_needs_credential(sink,
        ctx->source_id ? ctx->source_id : "edinet-filings", "EDINET API v2",
        (const char *const[]){"EDINET_API_KEY", NULL},
        "https://api.edinet-fsa.go.jp/api/v2/documents.json",
        "a valid EDINET API v2 subscription key");
    }
    return -1;
  }

  cJSON *list = cJSON_GetObjectItem(data, "results");
  int n = 0, i = 0;
  if (cJSON_IsArray(list)) {
    cJSON *d;
    cJSON_ArrayForEach(d, list) {
      /* (cap removed: every record of the fetched array is emitted —
       * docs/SOURCE_EXHAUSTIVENESS.md) */
      const char *docID  = sv(d, "docID");
      const char *filer  = sv(d, "filerName");
      const char *ddesc  = sv(d, "docDescription");
      const char *fcode  = sv(d, "formCode");
      const char *dtcode = sv(d, "docTypeCode");
      const char *seccode= sv(d, "secCode");
      const char *edcode = sv(d, "edinetCode");
      const char *subdt  = sv(d, "submitDateTime");

      /* uid: intelUid(SOURCE_ID, d.docID, 'idx_'+i) → first non-empty */
      char idxbuf[24];
      snprintf(idxbuf, sizeof idxbuf, "idx_%d", i);
      const char *rk = docID ? docID : idxbuf;

      /* title = d.filerName
       *   ? `${filerName} — ${docDescription||formCode||'filing'}`
       *   : (docDescription || `Filing ${i}`) */
      char title[512];
      if (filer) {
        const char *tail = ddesc ? ddesc : (fcode ? fcode : "filing");
        snprintf(title, sizeof title, "%s — %s", filer, tail);
      } else if (ddesc) {
        snprintf(title, sizeof title, "%s", ddesc);
      } else {
        snprintf(title, sizeof title, "Filing %d", i);
      }

      /* link = d.docID ? disclosure2 URL : null */
      char *link = NULL;
      if (docID) {
        size_t need = strlen(docID) + 64;
        link = malloc(need);
        snprintf(link, need,
          "https://disclosure2.edinet-fsa.go.jp/WEEK0010.aspx?docID=%s",
          docID);
      }

      /* tags = ['filing', formCode ? 'form:'+formCode : null].filter */
      cJSON *tags = cJSON_CreateArray();
      cJSON_AddItemToArray(tags, cJSON_CreateString("filing"));
      if (fcode) {
        char tb[96];
        snprintf(tb, sizeof tb, "form:%s", fcode);
        cJSON_AddItemToArray(tags, cJSON_CreateString(tb));
      }
      char *tj = cJSON_PrintUnformatted(tags);

      /* properties — EXACT JS key order, each is `X || null` */
      cJSON *p = cJSON_CreateObject();
      cJSON_AddItemToObject(p, "doc_id",
        docID ? cJSON_CreateString(docID) : cJSON_CreateNull());
      cJSON_AddItemToObject(p, "form",
        fcode ? cJSON_CreateString(fcode) : cJSON_CreateNull());
      cJSON_AddItemToObject(p, "doc_type_code",
        dtcode ? cJSON_CreateString(dtcode) : cJSON_CreateNull());
      cJSON_AddItemToObject(p, "sec_code",
        seccode ? cJSON_CreateString(seccode) : cJSON_CreateNull());
      cJSON_AddItemToObject(p, "edinet_code",
        edcode ? cJSON_CreateString(edcode) : cJSON_CreateNull());
      cJSON_AddItemToObject(p, "submit_date",
        subdt ? cJSON_CreateString(subdt) : cJSON_CreateNull());
      char *pj = cJSON_PrintUnformatted(p);

      intel_item it = {0};
      it.remote_key     = rk;
      it.title          = title;
      it.summary        = ddesc;            /* d.docDescription || null */
      it.author         = filer;            /* d.filerName || null */
      it.lang           = "ja";
      it.published_at   = subdt;            /* d.submitDateTime (passthrough) */
      it.link           = link;
      it.record_type    = "edinet-filings";
      it.properties_json = pj;
      it.tags_json      = tj;
      if (sink->emit(sink, &it) >= 0) n++;

      free(pj); free(tj); free(link);
      cJSON_Delete(p); cJSON_Delete(tags);
      i++;
    }
  }
  cJSON_Delete(data);
  fprintf(stderr, "[edinet-filings] emitted %d\n", n);
  /* Every failure path already returned before here: no key → 0 (gated), and
   * a failed/unparseable fetch → -1 at `if (!data)`. Reaching this line means
   * EDINET answered and listed nothing for today — which is the normal state
   * every weekend and public holiday, since filings land on business days.
   * The old `n > 0 ? 0 : -1` reported that as a failure, so the scheduler
   * recorded an error and anomaly_detect quarantined a source that had just
   * told the truth. */
  return 0;      /* honest empty is not an error */
}

static const source_def edinet_filings_def = {
  .id = "edinet-filings", .collector = "government",
  .name = "FSA EDINET Corporate Filings", .name_ja = "EDINET 有価証券報告書",
   .update_interval_sec = 3600, .run = run,
};
REGISTER_SOURCE(edinet_filings_def)
