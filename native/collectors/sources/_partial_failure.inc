/* collectors/sources/_partial_failure.inc — a run that stored SOME records
 * while one or more of its fetches failed says so in the data.
 *
 * A collector that calls several endpoints (company profile + filing searches,
 * station + vehicle feeds, one request per road) returns 0 when anything was
 * stored, so the scheduler's and the dispatcher's own fetch-failure disclosure
 * never fires for the legs that were refused. Those legs then read exactly
 * like legs that answered with nothing — rule 1's invisible nothing. This is
 * the in-band record for them: one `collector-fetch-failure` row naming what
 * failed and how, upsert-keyed on (source, scope) so a re-run refreshes it.
 *
 * When EVERY fetch failed the collector returns -1 instead and the scheduler
 * files its own disclosure; this notice is only for the mixed case.
 *
 * Endpoints are logged as scheme://host/path only: a query string can carry a
 * key (CLAUDE.md: HTTP logs never print query strings). */
#ifndef JO_PARTIAL_FAILURE_INC
#define JO_PARTIAL_FAILURE_INC

#include "lib/feedlib.h"
#include "source.h"
#include "third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  int    attempted;   /* fetches made */
  int    failed;      /* fetches that were refused, broke, or were not the feed */
  cJSON *list;        /* [{endpoint, status, outcome}] — owned */
} jo_failset;

/* scheme://host/path of `url`, no userinfo, no query, no fragment. */
static inline void jo_pf_url_redact(const char *url, char *out, size_t cap) {
  if (!out || !cap) return;
  out[0] = 0;
  if (!url) return;
  const char *s = strstr(url, "://");
  const char *host = s ? s + 3 : url;
  const char *at = NULL;
  for (const char *p = host; *p && *p != '/' && *p != '?' && *p != '#'; p++)
    if (*p == '@') at = p;
  if (at) host = at + 1;
  size_t n = 0;
  if (s) {
    size_t sl = (size_t)(s - url) + 3;
    if (sl >= cap) sl = cap - 1;
    memcpy(out, url, sl); n = sl;
  }
  for (const char *p = host; *p && *p != '?' && *p != '#' && n + 1 < cap; p++)
    out[n++] = *p;
  out[n] = 0;
}

static inline void jo_failset_init(jo_failset *f) {
  memset(f, 0, sizeof *f);
}

/* Record one fetch's outcome. `ok` != 0 counts an attempt only. For a failure
 * `status` is the feedlib status (HTTP code, FEED_ST_TRANSPORT,
 * FEED_ST_UNPARSED) or -1 when unknown; `why` is optional words. */
static inline void jo_failset_note(jo_failset *f, const char *url, int ok,
                                   long status, const char *why) {
  if (!f) return;
  f->attempted++;
  if (ok) return;
  f->failed++;
  if (!f->list) f->list = cJSON_CreateArray();
  if (!f->list) return;
  cJSON *e = cJSON_CreateObject();
  if (!e) return;
  char red[512];
  jo_pf_url_redact(url, red, sizeof red);
  cJSON_AddStringToObject(e, "endpoint", red);
  if (status > 0) cJSON_AddNumberToObject(e, "http_status", (double)status);
  char sw[96];
  feed_status_describe(status, sw, sizeof sw);
  cJSON_AddStringToObject(e, "outcome", why && *why ? why : sw);
  cJSON_AddItemToArray(f->list, e);
}

/* Emit the notice when something failed AND something was stored (with
 * nothing stored the run returns -1 through jo_failset_rc and the scheduler /
 * dispatcher file their own disclosure); frees the set either way. `stored`
 * < 0 means "not known here" (a helper that reads one leg of a run whose
 * other legs it does not see): the notice is filed and records_stored is
 * null. */
static inline void jo_failset_flush(jo_failset *f, intel_sink *sink,
                                    const char *source_id, const char *scope,
                                    long stored) {
  if (!f) return;
  if (f->failed > 0 && stored != 0 && sink && sink->emit && source_id) {
    cJSON *p = cJSON_CreateObject();
    if (p) {
      cJSON_AddStringToObject(p, "status", "partial_fetch_failure");
      cJSON_AddStringToObject(p, "source_id", source_id);
      if (scope && *scope) cJSON_AddStringToObject(p, "scope", scope);
      cJSON_AddNumberToObject(p, "fetches_attempted", f->attempted);
      cJSON_AddNumberToObject(p, "fetches_failed", f->failed);
      if (stored >= 0) cJSON_AddNumberToObject(p, "records_stored", (double)stored);
      else             cJSON_AddNullToObject(p, "records_stored");
      if (f->list) { cJSON_AddItemToObject(p, "failed", f->list); f->list = NULL; }
      cJSON_AddStringToObject(p, "meaning",
        "the records stored by this run are NOT everything the upstream holds: "
        "the endpoints listed under `failed` were not obtained");
      char *pj = cJSON_PrintUnformatted(p);
      cJSON_Delete(p);
      char key[320], title[256];
      snprintf(key, sizeof key, "%.150s|fetch-failure:%.120s", source_id,
               scope ? scope : "");
      snprintf(title, sizeof title, "%s: %d of %d fetches failed",
               source_id, f->failed, f->attempted);
      intel_item note = {0};
      note.remote_key      = key;
      note.title           = title;
      note.lang            = "en";
      note.record_type     = "collector-fetch-failure";
      note.properties_json = pj ? pj : "{}";
      note.tags_json       = "[\"fetch-failure\"]";
      sink->emit(sink, &note);
      free(pj);
    }
  }
  cJSON_Delete(f->list);
  f->list = NULL;
}

/* The run's return code from the set (jo_acc's rule): -1 when something
 * failed and nothing was stored — the legs that answered empty do not make
 * the whole answer an honest empty while another leg was refused; else 0. */
static inline int jo_failset_rc(const jo_failset *f, long stored) {
  if (!f) return 0;
  return (f->failed > 0 && stored == 0) ? -1 : 0;
}

#endif
