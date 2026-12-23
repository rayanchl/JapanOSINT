/* collectors/sources/platform_families.c — one entity pivot per PLATFORM.
 *
 * The family table, the membership rule and the reasons are in
 * core/source_family.h. This file registers each family as a source and runs
 * it: (1) when the family has a national index, ask it whether it holds
 * ANYTHING for the entity; (2) unless it answered a clean zero, run every
 * member through its own registered run(), several at a time; (3) pass every
 * record and notice through to the run's sink, labelled with its member.
 *
 * WHY THE INDEX GATES AND DOES NOT ROUTE. Measured 2026-12-06 for 山中伸弥:
 * CiNii Research holds 99 IRDB records; the WEKO3 tenants that really answer
 * (osaka-kyoiku, ocu-omu, sophia, naist) are all among the hosts its
 * dc:source fields name — but 10 of the 99 records carry no dc:source and 42
 * name only a hdl.handle.net handle, so a fan-out narrowed to the named hosts
 * cannot be shown to be complete. A ZERO is different: nothing in the
 * national index is ground to ask 158 repositories, which is the common case
 * for a person with no Japanese academic footprint (the 2026-12-06 search
 * that drew eight red WEKO rows). So: total 0 → no member is asked; records
 * that ALL map to member repositories (index_route_cinii_irdb, the owner's
 * "only when provable" of 2026-12-07) → only those members are asked;
 * anything else → every member is asked. The decision is disclosed in-band
 * and JO_FAMILY_INDEX_FIRST=0 turns the index off.
 *
 * WHAT A MEMBER RUN SEES. Exactly what a direct dispatch of that member would:
 * its own source_id (so hp_run finds its row), the same entity and type, the
 * run's cancel flag, the workspace's credential view (the resolver and the
 * hpengine run key are thread-local, so each worker re-sets them from the
 * calling thread's), and evidence / content-change scopes opened on the
 * worker's own connection under the member's id. Each worker owns its HTTP
 * client and folds it into the run's afterwards, so the run line and the
 * fetch-failure disclosure count every request.
 *
 * WHAT IS STORED. Records go to the run's sink under the FAMILY id (the
 * dispatcher binds the sink to the dispatched id). Each is stamped
 * sub_source_id = member id, and its remote_key becomes "<member>|<key>" so
 * that two tenants' record "123" are two rows, never one row overwritten.
 * Emits are serialised: the sink and its connection belong to the calling
 * thread, which is blocked in this run() for the duration. */
#include "source.h"
#include "core/source_family.h"
#include "core/httpclient.h"
#include "core/db.h"
#include "core/evidence.h"
#include "core/content_change.h"
#include "core/scheduler.h"
#include "core/progress.h"      /* the search run view names each member as it runs */
#include "lib/hpengine.h"
#include "lib/jocore.h"
#include "third_party/cJSON.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FAM_DEFAULT_WORKERS 6
#define FAM_MAX_WORKERS     16
#define CINII_TIMEOUT_MS    30000

/* ── the national index ─────────────────────────────────────────────────── */

/* opensearch:totalResults as a count, or -1 when it is absent or not a whole
 * non-negative number. atol() read "" or "n/a" as 0 — a clean zero that gated
 * every repository off — and "12abc" as 12. */
static long cinii_total(const cJSON *tr) {
  if (cJSON_IsNumber(tr))
    return tr->valuedouble >= 0 ? (long)tr->valuedouble : -1;
  if (!cJSON_IsString(tr) || !tr->valuestring[0]) return -1;
  char *end = NULL;
  long v = strtol(tr->valuestring, &end, 10);
  if (!end || *end || v < 0) return -1;
  return v;
}

/* How many IRDB records CiNii Research holds for `entity`, or -1 when that
 * could not be read (`why` says what happened, in one clause). One request:
 * count=1 is enough to read opensearch:totalResults. */
static long index_total_cinii_irdb(http_client *h, const char *entity,
                                   char *why, size_t why_cap) {
  char *q = jo_urlencode(entity);
  if (!q) { snprintf(why, why_cap, "out of memory"); return -1; }
  const char *appid = jo_env("CINII_APPID");
  char url[1024];
  snprintf(url, sizeof url,
           "https://cir.nii.ac.jp/opensearch/all?q=%s&dataSourceType=IRDB"
           "&format=json&count=1%s%s", q, appid ? "&appid=" : "",
           appid ? appid : "");
  free(q);
  http_response r = {0};
  int hc = http_request(h, "GET", url, NULL, NULL, 0, CINII_TIMEOUT_MS, 1, &r);
  if (hc != 0 || r.status != 200 || !r.body) {
    snprintf(why, why_cap, "CiNii Research could not be read (%s %ld)",
             hc != 0 ? "no HTTP exchange, status" : "HTTP", r.status);
    http_response_free(&r);
    return -1;
  }
  cJSON *doc = cJSON_Parse(r.body);
  http_response_free(&r);
  cJSON *tr = doc ? cJSON_GetObjectItem(doc, "opensearch:totalResults") : NULL;
  long total = cinii_total(tr);
  cJSON_Delete(doc);
  if (total < 0)
    snprintf(why, why_cap, "CiNii Research's answer had no readable totalResults");
  else
    snprintf(why, why_cap, "CiNii Research holds %ld IRDB record%s for this "
                           "entity", total, total == 1 ? "" : "s");
  return total;
}

/* ── routing by the index, only when provable ───────────────────────────
 *
 * The owner's rule (2026-12-07): ask only the repositories the index points
 * at, but ONLY when that is provably every repository that holds something.
 * Proof here means: every IRDB record CiNii returns for the entity (all of
 * them — at most ROUTE_PAGES × 200, a larger set is not routed) names, in its
 * dc:source, a URL whose host IS one of this family's members — directly
 * (https://<tenant>.repo.nii.ac.jp/records/…) or through a handle that the
 * Handle.net API resolves to such a URL. One record with no dc:source, with
 * only a publisher or library link, or with a handle that does not resolve to
 * a member, and the run is not routed: every member is asked, as before.
 * Handles are resolved one by one (never inferred from their prefix), at most
 * ROUTE_MAX_HANDLES per run. */
#define ROUTE_PAGES        5   /* exhaustive-ok: bounds the CiNii routing proof only; past it the run is not routed and every member is asked */
#define ROUTE_PAGE_SIZE    200
#define ROUTE_MAX_HANDLES  40  /* exhaustive-ok: bounds handle resolution for routing only; past it every member is asked */

static void url_host(const char *url, char *out, size_t cap) {
  out[0] = 0;
  if (!url) return;
  const char *p = strstr(url, "://");
  p = p ? p + 3 : url;
  if (!strncmp(p, "www.", 4)) p += 4;
  size_t k = 0;
  while (*p && *p != '/' && *p != ':' && *p != '?' && k + 1 < cap) {
    char c = *p++;
    out[k++] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
  }
  out[k] = 0;
}

/* Mark in sel[] EVERY member whose row's host is `host` (a tenant can have
 * several rows on one host — records and items endpoints — and picking the
 * first left the others unasked); returns how many matched. */
static int members_of_host(const char *const *ids, int n, const char *host,
                           char *sel) {
  int k = 0;
  for (int i = 0; host[0] && i < n; i++) {
    const hp_source *hs = hp_spec_get(ids[i]);
    char mh[256];
    url_host(hs ? hs->url : NULL, mh, sizeof mh);
    if (mh[0] && !strcmp(mh, host)) { sel[i] = 1; k++; }
  }
  return k;
}

/* The URL a handle ("11094/23611") resolves to, into out; 0 on success. */
static int handle_url(http_client *h, const char *handle, char *out, size_t cap) {
  char url[512];
  snprintf(url, sizeof url, "https://hdl.handle.net/api/handles/%s", handle);
  http_response r = {0};
  int hc = http_request(h, "GET", url, NULL, NULL, 0, CINII_TIMEOUT_MS, 1, &r);
  int rc = -1;
  if (hc == 0 && r.status == 200 && r.body) {
    cJSON *doc = cJSON_Parse(r.body);
    cJSON *v;
    cJSON *vals = doc ? cJSON_GetObjectItem(doc, "values") : NULL;
    cJSON_ArrayForEach(v, vals) {
      cJSON *t = cJSON_GetObjectItem(v, "type");
      cJSON *d = cJSON_GetObjectItem(v, "data");
      cJSON *val = d ? cJSON_GetObjectItem(d, "value") : NULL;
      if (cJSON_IsString(t) && !strcmp(t->valuestring, "URL") &&
          cJSON_IsString(val)) {
        snprintf(out, cap, "%s", val->valuestring);
        rc = 0;
        break;
      }
    }
    cJSON_Delete(doc);
  }
  http_response_free(&r);
  return rc;
}

/* Fill sel[0..n) with the members the index proves are the only ones that
 * hold anything. Returns how many were selected, or -1 when the run cannot
 * be routed (`why` says why). */
static int index_route_cinii_irdb(http_client *h, const char *entity,
                                  const char *const *ids, int n, char *sel,
                                  char *why, size_t why_cap) {
  memset(sel, 0, (size_t)n);
  char *q = jo_urlencode(entity);
  if (!q) return -1;
  const char *appid = jo_env("CINII_APPID");
  long total = -1, read = 0;
  int handles = 0, ok = 1;
  for (int page = 0; ok && page < ROUTE_PAGES; page++) {
    char url[1024];
    snprintf(url, sizeof url,
             "https://cir.nii.ac.jp/opensearch/all?q=%s&dataSourceType=IRDB"
             "&format=json&count=%d&start=%ld%s%s", q, ROUTE_PAGE_SIZE,
             read + 1, appid ? "&appid=" : "", appid ? appid : "");
    http_response r = {0};
    int hc = http_request(h, "GET", url, NULL, NULL, 0, CINII_TIMEOUT_MS, 1, &r);
    cJSON *doc = (hc == 0 && r.status == 200 && r.body) ? cJSON_Parse(r.body) : NULL;
    http_response_free(&r);
    cJSON *items = doc ? cJSON_GetObjectItem(doc, "items") : NULL;
    cJSON *tr = doc ? cJSON_GetObjectItem(doc, "opensearch:totalResults") : NULL;
    if (!doc || !cJSON_IsArray(items)) {
      snprintf(why, why_cap, "page %d of CiNii's IRDB records could not be "
               "read", page + 1);
      cJSON_Delete(doc); ok = 0; break;
    }
    total = cinii_total(tr);
    if (total < 0) {
      /* Without a total nothing proves the pages read are all there is. */
      snprintf(why, why_cap, "page %d of CiNii's IRDB records stated no "
               "readable totalResults", page + 1);
      cJSON_Delete(doc); ok = 0; break;
    }
    if (total > (long)ROUTE_PAGES * ROUTE_PAGE_SIZE) {
      snprintf(why, why_cap, "%ld IRDB records is more than one run routes",
               total);
      cJSON_Delete(doc); ok = 0; break;
    }
    int cnt = cJSON_GetArraySize(items);
    for (int i = 0; ok && i < cnt; i++) {
      cJSON *it = cJSON_GetArrayItem(items, i);
      cJSON *src = cJSON_GetObjectItem(it, "dc:source"), *s;
      int mapped = 0;
      cJSON_ArrayForEach(s, src) {
        cJSON *id = cJSON_GetObjectItem(s, "@id");
        if (!cJSON_IsString(id)) continue;
        const char *u = id->valuestring;
        char host[256], resolved[1024];
        url_host(u, host, sizeof host);
        if (!strcmp(host, "hdl.handle.net")) {
          const char *hd = strstr(u, "hdl.handle.net/");
          hd = hd ? hd + strlen("hdl.handle.net/") : NULL;
          if (!hd || ++handles > ROUTE_MAX_HANDLES ||
              handle_url(h, hd, resolved, sizeof resolved) != 0) continue;
          url_host(resolved, host, sizeof host);
        }
        if (members_of_host(ids, n, host, sel) > 0) mapped = 1;
      }
      if (!mapped) {
        cJSON *t = cJSON_GetObjectItem(it, "title");
        snprintf(why, why_cap, "an IRDB record (\"%.60s\") names no WEKO3 "
                 "repository this platform serves",
                 cJSON_IsString(t) ? t->valuestring : "untitled");
        ok = 0;
      }
    }
    read += cnt;
    cJSON_Delete(doc);
    if (read >= total) break;                     /* every record was read */
    if (cnt == 0) {
      /* An empty page before the stated total is not "all records": the
       * proof is incomplete, so the run is not routed. */
      snprintf(why, why_cap, "page %d of CiNii's IRDB records was empty after "
               "%ld of %ld records", page + 1, read, total);
      ok = 0; break;
    }
  }
  if (ok && read < total) {
    snprintf(why, why_cap, "only %ld of %ld IRDB records were read", read, total);
    ok = 0;
  }
  free(q);
  if (!ok) return -1;
  int k = 0;
  for (int i = 0; i < n; i++) k += sel[i];
  snprintf(why, why_cap, "all %ld IRDB record%s for this entity are held by "
           "%d WEKO3 repositor%s", total, total == 1 ? "" : "s", k,
           k == 1 ? "y" : "ies");
  return k;
}

/* ── the status notice ──────────────────────────────────────────────────── */

/* One collector-status-notice per run, saying how the fan-out was decided —
 * the record rule 1 requires of every "asked fewer than all". `status` is
 * what the dispatcher reports when no member stored a record. */
/* Per-run member outcome counts. `asked` is the members selected to run;
 * of those, `answered` ran and were read (data or an honest empty), `failed`
 * ran and could not be read, `quarantined` were benched by the circuit
 * breaker and not run, and `not_run` never ran at all (cancel, no HTTP client,
 * no registered run()). answered + failed + quarantined + not_run == asked. */
typedef struct {
  int asked, answered, failed, quarantined, not_run;
  cJSON *failed_ids, *quarantined_ids, *not_run_ids;   /* borrowed */
} fam_counts;

static void family_notice(intel_sink *sink, const source_family *f,
                          const char *status, const char *index_name,
                          const char *index_why, int members,
                          const fam_counts *c) {
  if (!sink || !sink->emit) return;
  cJSON *p = cJSON_CreateObject();
  if (!p) return;
  fam_counts z = {0};
  if (!c) c = &z;
  cJSON_AddStringToObject(p, "status", status);
  cJSON_AddStringToObject(p, "source_id", f->id);
  cJSON_AddStringToObject(p, "platform", f->platform);
  cJSON_AddNumberToObject(p, "members", members);
  cJSON_AddNumberToObject(p, "members_asked", c->asked);
  cJSON_AddNumberToObject(p, "members_answered", c->answered);
  cJSON_AddNumberToObject(p, "members_failed", c->failed);
  cJSON_AddNumberToObject(p, "members_quarantined", c->quarantined);
  cJSON_AddNumberToObject(p, "members_not_run", c->not_run);
  cJSON_AddNumberToObject(p, "members_not_asked", members - c->asked);
  if (cJSON_GetArraySize(c->failed_ids) > 0)
    cJSON_AddItemToObject(p, "failed_members", cJSON_Duplicate(c->failed_ids, 1));
  if (cJSON_GetArraySize(c->quarantined_ids) > 0)
    cJSON_AddItemToObject(p, "quarantined_members",
                          cJSON_Duplicate(c->quarantined_ids, 1));
  if (cJSON_GetArraySize(c->not_run_ids) > 0)
    cJSON_AddItemToObject(p, "not_run_members", cJSON_Duplicate(c->not_run_ids, 1));
  if (index_name) cJSON_AddStringToObject(p, "index", index_name);
  if (index_why)  cJSON_AddStringToObject(p, "index_outcome", index_why);
  char *pj = cJSON_PrintUnformatted(p);
  cJSON_Delete(p);
  char title[256], summary[1024], idx[400] = "";
  snprintf(title, sizeof title, "%s — asked %d of %d member services",
           f->name, c->asked, members);
  if (index_name || index_why)
    snprintf(idx, sizeof idx, "%s%s%s. ", index_name ? index_name : "",
             index_name && index_why ? ": " : "", index_why ? index_why : "");
  char what[160];
  if (f->hosted)        /* a leg of a hand-written service, not a platform */
    snprintf(what, sizeof what, "member services");
  else
    snprintf(what, sizeof what, "member services on the %s platform",
             f->platform);
  snprintf(summary, sizeof summary,
           "%s fans out to %d %s. %s"
           "%d %s asked: %d answered, %d failed, %d quarantined (not run), "
           "%d not run; %d %s not asked%s.",
           f->name, members, what, idx, c->asked,
           c->asked == 1 ? "was" : "were", c->answered, c->failed,
           c->quarantined, c->not_run, members - c->asked,
           members - c->asked == 1 ? "was" : "were",
           c->failed ? " (the failed members' own fetch-failure notices "
                       "follow)" : "");
  intel_item note = {0};
  note.remote_key      = "family-fanout";
  note.title           = title;
  note.summary         = summary;
  note.lang            = "en";
  note.record_type     = "collector-status-notice";
  note.sub_source_id   = f->id;
  note.properties_json = pj ? pj : "{}";
  note.tags_json       = "[\"collector-status\",\"platform-family\"]";
  sink->emit(sink, &note);
  free(pj);
}

/* ── the fan-out ────────────────────────────────────────────────────────── */

typedef struct {
  const source_family *f;
  const source_ctx *ctx;        /* the family run's context                 */
  intel_sink *sink;             /* the family run's sink                    */
  const char *const *ids;       /* members to run                           */
  int n;
  int next;                     /* guarded by mu                            */
  int ok, failed, records;      /* guarded by mu                            */
  int quarantined, not_run;     /* guarded by mu                            */
  cJSON *failed_ids, *quarantined_ids, *not_run_ids;   /* guarded by mu     */
  pthread_mutex_t mu;           /* guards the counters and every emit       */
  jo_env_resolver_fn rfn; void *rctx;     /* the caller's credential view   */
  const char *key_name, *key_val;
  http_memo *memo;              /* answers already fetched in this run      */
  void *scope;                  /* the search row this family reports to    */
} fan_t;

typedef struct {
  intel_sink base;
  fan_t *w;
  const char *member;
  int fetch_failed;             /* the member disclosed a fetch failure     */
  int gated;                    /* the member said it needs a credential    */
  int records;                  /* records it emitted (notices excluded)    */
} member_sink;

/* Label a member's item and hand it to the run's sink, one at a time. */
static int member_emit(intel_sink *self, const intel_item *it) {
  member_sink *ms = (member_sink *)self->ctx;
  intel_item copy = *it;
  char key[1024];
  /* hpengine already keys most rows "<own id>|…"; prefix only what is not,
   * so the uid reads FAMILY|member|key and never FAMILY|member|member|key. */
  size_t ml = strlen(ms->member);
  if (it->remote_key && *it->remote_key &&
      !(strncmp(it->remote_key, ms->member, ml) == 0 && it->remote_key[ml] == '|')) {
    snprintf(key, sizeof key, "%s|%s", ms->member, it->remote_key);
    copy.remote_key = key;
  }
  if (it->record_type && !strcmp(it->record_type, "collector-fetch-failure"))
    ms->fetch_failed = 1;
  if (it->remote_key && !strcmp(it->remote_key, "collector-needs-credential"))
    ms->gated = 1;                /* jo_needs_credential's own record      */
  if (!copy.sub_source_id || !*copy.sub_source_id) copy.sub_source_id = ms->member;
  int notice = it->record_type && !strncmp(it->record_type, "collector-", 10);
  pthread_mutex_lock(&ms->w->mu);
  int rc = ms->w->sink->emit(ms->w->sink, &copy);
  if (!notice && rc >= 0) { ms->w->records++; ms->records++; }
  pthread_mutex_unlock(&ms->w->mu);
  return rc;
}

/* The caller's credential resolver, called under the fan-out's lock. The
 * dispatcher's resolver (core/osint_dispatch.c ws_key_resolve) caches into
 * the run's struct and reads the workspace's key through the CALLING thread's
 * connection; neither is safe from several workers at once, and serialising
 * it costs one lookup per key name per run. The same lock guards every emit,
 * whose scrub chain reads that cache. */
static const char *locked_resolve(void *vctx, const char *name) {
  fan_t *w = (fan_t *)vctx;
  if (!w->rfn) return NULL;
  pthread_mutex_lock(&w->mu);
  const char *v = w->rfn(w->rctx, name);
  pthread_mutex_unlock(&w->mu);
  return v;
}

static void *fan_worker(void *arg) {
  fan_t *w = (fan_t *)arg;
  http_client *h = http_client_new();
  if (!h) return NULL;
  if (w->memo) http_client_set_memo(h, w->memo);
  db_handle own;
  db_handle *db = w->ctx->db ? db_worker_open(&own, w->ctx->db) : NULL;
  if (w->rfn) jo_env_resolver_set(locked_resolve, w);
  progress_scope_adopt(w->scope);     /* the dispatch thread's (run, service) */
  hp_run_key_set(w->key_name, w->key_val);

  for (;;) {
    if (w->ctx->cancel && *w->ctx->cancel) break;
    pthread_mutex_lock(&w->mu);
    int i = (w->next < w->n) ? w->next++ : -1;
    pthread_mutex_unlock(&w->mu);
    if (i < 0) break;

    const source_def *d = registry_get(w->ids[i]);
    if (!d || !d->run) {
      pthread_mutex_lock(&w->mu);
      w->not_run++;
      if (w->not_run_ids) cJSON_AddItemToArray(w->not_run_ids, cJSON_CreateString(w->ids[i]));
      pthread_mutex_unlock(&w->mu);
      progress_source_outcome(w->ids[i], "skipped", -1, "not runnable (no registered run)");
      continue;
    }
    /* A member the circuit breaker has benched is not run, as a direct
     * dispatch of it would not be (core/osint_dispatch.c honours the same
     * answer); the family notice names it. */
    if (db && sched_is_quarantined(db, d->id)) {
      pthread_mutex_lock(&w->mu);
      w->quarantined++;
      if (w->quarantined_ids)
        cJSON_AddItemToArray(w->quarantined_ids, cJSON_CreateString(d->id));
      pthread_mutex_unlock(&w->mu);
      progress_source_outcome(d->id, "skipped", -1, "benched by the circuit breaker");
      continue;
    }
    source_ctx sub = *w->ctx;
    sub.source_id = d->id;
    sub.http = h;
    sub.db = db;
    sub.resume_in = NULL;
    sub.resume_out = NULL;
    member_sink ms = { .base = { .ctx = &ms, .emit = member_emit },
                       .w = w, .member = d->id };
    if (db) {
      evidence_scope_begin(db, d->id, w->ctx->entity);
      content_change_scope_begin(db, d->id);
    }
    progress_source_begin(d->id);
    int rc = d->run(&sub, &ms.base);
    progress_source_end(d->id);
    if (db) {
      content_change_scope_end();
      evidence_scope_end();
    }
    /* A member that returned 0 but disclosed a fetch failure (a 403, a bot
     * wall) was not read: it counts as failed, not as an honest empty. */
    pthread_mutex_lock(&w->mu);
    int mrecs = ms.records;
    if (rc < 0 || ms.fetch_failed) {
      w->failed++;
      if (w->failed_ids) cJSON_AddItemToArray(w->failed_ids, cJSON_CreateString(d->id));
    } else {
      w->ok++;
    }
    pthread_mutex_unlock(&w->mu);
    /* The search run view's row for this member: what it actually gave.
     * Records first (any data is data, as for the family); a credential
     * gate is "gated" (no request was made), never failed or empty. */
    progress_source_outcome(d->id,
      mrecs > 0 ? "data"
      : ms.gated ? "gated"
      : (rc < 0 || ms.fetch_failed) ? "failed" : "empty",
      mrecs, ms.fetch_failed ? "disclosed a fetch failure" : NULL);
  }

  hp_run_key_set(NULL, NULL);
  jo_env_resolver_set(NULL, NULL);
  if (db) db_worker_close(&own);
  pthread_mutex_lock(&w->mu);
  if (w->ctx->http) http_client_absorb(w->ctx->http, h);
  pthread_mutex_unlock(&w->mu);
  http_client_free(h);
  return NULL;
}

static int env_off(const char *name) {
  const char *v = jo_env(name);
  return v && v[0] == '0' && v[1] == 0;
}

static int family_fanout(const source_family *f, const source_ctx *ctx,
                         intel_sink *sink, int *records_out) {
  if (records_out) *records_out = 0;
  if (!f) return -1;
  if (!ctx->entity || !*ctx->entity) {
    fprintf(stderr, "[family:%s] on-demand pivot and no entity was given — "
                    "nothing was fetched\n", f->id);
    return 0;
  }
  const char *const *ids = NULL;
  int n = source_family_members(f, &ids);
  if (n <= 0) {
    family_notice(sink, f, "no_data", NULL, "this platform has no registered "
                  "member services", 0, NULL);
    return 0;
  }

  /* 1. the index gate */
  const char **run_ids = NULL;      /* NULL → every member (ids, n)       */
  int nrun = 0;
  const char *index_name = NULL;
  char why[320] = "";
  if (f->index == SF_INDEX_CINII_IRDB && !env_off("JO_FAMILY_INDEX_FIRST")) {
    index_name = "CiNii Research (IRDB)";
    http_client *ih = ctx->http ? ctx->http : http_client_new();
    long total = ih ? index_total_cinii_irdb(ih, ctx->entity, why, sizeof why) : -1;
    if (ih && ih != ctx->http) http_client_free(ih);
    if (total == 0) {
      size_t wl = strlen(why);
      snprintf(why + wl, sizeof why - wl, ", so no repository was asked "
               "(JO_FAMILY_INDEX_FIRST=0 asks them all)");
      fprintf(stderr, "[family:%s] %s: index holds nothing, 0 of %d members "
                      "asked\n", f->id, ctx->entity, n);
      family_notice(sink, f, "no_data", index_name, why, n, NULL);
      return 0;
    }
    /* Records exist: route to the repositories that hold them, when the
     * index proves which ones those are. */
    char rwhy[320] = "";
    char *sel = malloc((size_t)n);
    int k = -1;
    if (sel) {
      http_client *rh = ctx->http ? ctx->http : http_client_new();
      if (rh) k = index_route_cinii_irdb(rh, ctx->entity, ids, n, sel, rwhy,
                                         sizeof rwhy);
      if (rh && rh != ctx->http) http_client_free(rh);
    }
    if (k > 0 && (run_ids = malloc((size_t)k * sizeof *run_ids))) {
      for (int i = 0; i < n; i++) if (sel[i]) run_ids[nrun++] = ids[i];
      snprintf(why, sizeof why, "%s, so only those were asked", rwhy);
    } else {
      size_t wl = strlen(why);
      snprintf(why + wl, sizeof why - wl, "; not routed (%s), so every "
               "repository was asked", rwhy[0] ? rwhy : "the index could not "
               "be read");
    }
    free(sel);
  }
  /* 1b. the suffix selector: a domain goes only to the members that serve
   * its suffix (the RDAP registry of its TLD); none is a clean no_data. */
  if (!run_ids && f->select == SF_SELECT_SUFFIX) {
    index_name = "the entity's suffix";
    run_ids = malloc((size_t)n * sizeof *run_ids);
    if (!run_ids) return -1;
    nrun = source_family_select(f, ctx->entity, run_ids, n);
    if (nrun == 0) {
      free(run_ids);
      snprintf(why, sizeof why, "no member serves the suffix of %s, so none "
               "was asked", ctx->entity);
      fprintf(stderr, "[family:%s] %s: no member serves its suffix, 0 of %d "
                      "members asked\n", f->id, ctx->entity, n);
      family_notice(sink, f, "no_data", index_name, why, n, NULL);
      return 0;
    }
    snprintf(why, sizeof why, "%d of %d members serve the suffix of %s, so "
             "only %s asked", nrun, n, ctx->entity, nrun == 1 ? "it was" :
             "those were");
  }
  if (!run_ids) { run_ids = (const char **)ids; nrun = n; }
  /* The search run view lists every member about to be asked as waiting. */
  progress_sources_plan(run_ids, nrun);

  /* 2. the fan-out */
  fan_t w = { .f = f, .ctx = ctx, .sink = sink, .ids = run_ids, .n = nrun };
  w.failed_ids = cJSON_CreateArray();
  w.quarantined_ids = cJSON_CreateArray();
  w.not_run_ids = cJSON_CreateArray();
  pthread_mutex_init(&w.mu, NULL);
  jo_env_resolver_get(&w.rfn, &w.rctx);
  hp_run_key_get(&w.key_name, &w.key_val);
  /* One memo per run: a member that asks what another member already asked
   * (fused twins call ONE endpoint) is answered without a second request.
   * Twins run one after another so the second always finds the first's
   * answer; platform tenants run in parallel (different hosts, no overlap). */
  w.memo = http_memo_new();
  /* Members run on threads of their own: carry the dispatch thread's
   * search binding across (identical when a worker runs inline). */
  w.scope = progress_scope_capture();
  int nt = f->member_ids ? 1
         : (f->workers > 0 ? f->workers : FAM_DEFAULT_WORKERS);
  if (nt > FAM_MAX_WORKERS) nt = FAM_MAX_WORKERS;
  if (nt > nrun) nt = nrun;
  pthread_t th[FAM_MAX_WORKERS];
  int started = 0;
  for (int i = 0; i < nt; i++)
    if (pthread_create(&th[started], NULL, fan_worker, &w) == 0) started++;
  if (started == 0) fan_worker(&w);                /* degrade, never drop */
  for (int i = 0; i < started; i++) pthread_join(th[i], NULL);
  pthread_mutex_destroy(&w.mu);
  progress_scope_release(w.scope);
  w.scope = NULL;
  int memo_hits = http_memo_hits(w.memo);
  http_memo_free(w.memo);
  w.memo = NULL;

  /* The caller's own resolver and run key: fan_worker cleared the ones it set
   * on ITS thread, and when it ran on this one (started == 0) that cleared
   * the dispatcher's too. Put them back. */
  if (started == 0) {
    jo_env_resolver_set(w.rfn, w.rctx);
    hp_run_key_set(w.key_name, w.key_val);
  }

  /* Members no worker ever claimed (cancelled, or no worker could build an
   * HTTP client) were not run: they are counted, never folded into "ok". */
  for (int i = w.next; i < w.n; i++) {
    w.not_run++;
    if (w.not_run_ids) cJSON_AddItemToArray(w.not_run_ids, cJSON_CreateString(w.ids[i]));
  }

  fprintf(stderr, "[family:%s] %s: asked %d of %d members, %d ok, %d failed, "
                  "%d quarantined, %d not run, %d record(s), %d answer(s) "
                  "reused\n", f->id, ctx->entity, nrun, n, w.ok, w.failed,
          w.quarantined, w.not_run, w.records, memo_hits);
  /* Status with no record: "no_data" only when every asked member answered;
   * a member that failed, was benched or never ran means the platform was not
   * fully read ("members_failed"), and nothing answered at all is
   * "fetch_failed". With records, "ok" (any data means data) and the counts
   * still say who failed. */
  int unread = w.failed + w.quarantined + w.not_run;
  const char *status = w.records ? "ok"
                     : unread == 0 ? "no_data"
                     : w.ok ? "members_failed" : "fetch_failed";
  fam_counts c = { .asked = nrun, .answered = w.ok, .failed = w.failed,
                   .quarantined = w.quarantined, .not_run = w.not_run,
                   .failed_ids = w.failed_ids,
                   .quarantined_ids = w.quarantined_ids,
                   .not_run_ids = w.not_run_ids };
  family_notice(sink, f, status, index_name, why[0] ? why : NULL, n, &c);
  cJSON_Delete(w.failed_ids);
  cJSON_Delete(w.quarantined_ids);
  cJSON_Delete(w.not_run_ids);
  if (run_ids != (const char **)ids) free(run_ids);
  if (records_out) *records_out = w.records;
  /* Any data means data (owner, 2026-12-12): a run that stored records
   * returns 0 even when some members failed — the notice carries the counts.
   * Non-zero only when nothing was stored and nothing answered. */
  if (w.records > 0) return 0;
  return (w.ok == 0 && unread > 0) ? -1 : 0;
}

static int family_run(const source_ctx *ctx, intel_sink *sink) {
  return family_fanout(source_family_get(ctx->source_id), ctx, sink, NULL);
}

/* core/source_family.h: the same fan-out for a HOSTED family's host. */
int platform_family_fanout(const source_ctx *ctx, intel_sink *sink,
                           const char *family_id, int *records_out) {
  return family_fanout(source_family_get(family_id), ctx, sink, records_out);
}

/* ── registration ───────────────────────────────────────────────────────── */

/* One source_def per family, filled from the table at load time. */
#define FAM_MAX 64
static source_def g_defs[FAM_MAX];

__attribute__((constructor)) static void reg_platform_families(void) {
  int n = source_family_count();
  for (int i = 0; i < n; i++) {
    const source_family *f = source_family_at(i);
    if (i >= FAM_MAX) {
      fprintf(stderr, "[family] NOT REGISTERED '%s': more than %d families\n",
              f->id, FAM_MAX);
      continue;
    }
    /* a HOSTED family's id is registered by its own hand-written collector,
     * which calls platform_family_fanout() as one of its legs */
    if (f->hosted) continue;
    g_defs[i] = (source_def){
      .id                  = f->id,
      .collector           = "osint_platform",
      .name                = f->name,
      .name_ja             = f->name_ja,
      .update_interval_sec = 0,
      .run                 = family_run,
      .category            = f->category,
      .type                = "api",
      .url                 = NULL,
      .description         = f->description,
      .free_tier           = 1,
      .engine              = "family",
      .accepts             = f->accepts,
    };
    registry_add(&g_defs[i]);
  }
}
