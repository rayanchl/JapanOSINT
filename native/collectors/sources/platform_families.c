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
 * that drew eight red WEKO rows). So: total 0 → no member is asked and the
 * notice says so; total > 0, or no readable answer → every member is asked.
 * The gate is disclosed in-band and JO_FAMILY_INDEX_FIRST=0 turns it off.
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
  long total = -1;
  if (cJSON_IsNumber(tr)) total = (long)tr->valuedouble;
  else if (cJSON_IsString(tr) && tr->valuestring[0]) total = atol(tr->valuestring);
  cJSON_Delete(doc);
  if (total < 0)
    snprintf(why, why_cap, "CiNii Research's answer had no totalResults");
  else
    snprintf(why, why_cap, "CiNii Research holds %ld IRDB record%s for this "
                           "entity", total, total == 1 ? "" : "s");
  return total;
}

/* ── the status notice ──────────────────────────────────────────────────── */

/* One collector-status-notice per run, saying how the fan-out was decided —
 * the record rule 1 requires of every "asked fewer than all". `status` is
 * what the dispatcher reports when no member stored a record. */
static void family_notice(intel_sink *sink, const source_family *f,
                          const char *status, const char *index_name,
                          const char *index_why, int members, int asked,
                          int failed) {
  if (!sink || !sink->emit) return;
  cJSON *p = cJSON_CreateObject();
  if (!p) return;
  cJSON_AddStringToObject(p, "status", status);
  cJSON_AddStringToObject(p, "source_id", f->id);
  cJSON_AddStringToObject(p, "platform", f->platform);
  cJSON_AddNumberToObject(p, "members", members);
  cJSON_AddNumberToObject(p, "members_asked", asked);
  cJSON_AddNumberToObject(p, "members_failed", failed);
  if (index_name) cJSON_AddStringToObject(p, "index", index_name);
  if (index_why)  cJSON_AddStringToObject(p, "index_outcome", index_why);
  char *pj = cJSON_PrintUnformatted(p);
  cJSON_Delete(p);
  char title[256], summary[768], idx[400] = "";
  snprintf(title, sizeof title, "%s — asked %d of %d member services",
           f->name, asked, members);
  if (index_name || index_why)
    snprintf(idx, sizeof idx, "%s%s%s. ", index_name ? index_name : "",
             index_name && index_why ? ": " : "", index_why ? index_why : "");
  snprintf(summary, sizeof summary,
           "%s fans out to %d member services on the %s platform. %s"
           "%d %s asked%s.",
           f->name, members, f->platform, idx, asked,
           asked == 1 ? "was" : "were",
           failed ? "; some could not be read (their own fetch-failure "
                    "notices follow)" : "");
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
  pthread_mutex_t mu;           /* guards the counters and every emit       */
  jo_env_resolver_fn rfn; void *rctx;     /* the caller's credential view   */
  const char *key_name, *key_val;
} fan_t;

typedef struct {
  intel_sink base;
  fan_t *w;
  const char *member;
  int fetch_failed;             /* the member disclosed a fetch failure     */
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
  if (!copy.sub_source_id || !*copy.sub_source_id) copy.sub_source_id = ms->member;
  int notice = it->record_type && !strncmp(it->record_type, "collector-", 10);
  pthread_mutex_lock(&ms->w->mu);
  int rc = ms->w->sink->emit(ms->w->sink, &copy);
  if (!notice && rc >= 0) ms->w->records++;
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
  db_handle own;
  db_handle *db = w->ctx->db ? db_worker_open(&own, w->ctx->db) : NULL;
  if (w->rfn) jo_env_resolver_set(locked_resolve, w);
  hp_run_key_set(w->key_name, w->key_val);

  for (;;) {
    if (w->ctx->cancel && *w->ctx->cancel) break;
    pthread_mutex_lock(&w->mu);
    int i = (w->next < w->n) ? w->next++ : -1;
    pthread_mutex_unlock(&w->mu);
    if (i < 0) break;

    const source_def *d = registry_get(w->ids[i]);
    if (!d || !d->run) continue;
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
    int rc = d->run(&sub, &ms.base);
    if (db) {
      content_change_scope_end();
      evidence_scope_end();
    }
    /* A member that returned 0 but disclosed a fetch failure (a 403, a bot
     * wall) was not read: it counts as failed, not as an honest empty. */
    pthread_mutex_lock(&w->mu);
    if (rc < 0 || ms.fetch_failed) w->failed++; else w->ok++;
    pthread_mutex_unlock(&w->mu);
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
  const char *v = getenv(name);
  return v && v[0] == '0' && v[1] == 0;
}

static int family_run(const source_ctx *ctx, intel_sink *sink) {
  const source_family *f = source_family_get(ctx->source_id);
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
                  "member services", 0, 0, 0);
    return 0;
  }

  /* 1. the index gate */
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
      family_notice(sink, f, "no_data", index_name, why, n, 0, 0);
      return 0;
    }
    size_t wl = strlen(why);
    snprintf(why + wl, sizeof why - wl, ", so every repository was asked");
  }

  /* 2. the fan-out */
  fan_t w = { .f = f, .ctx = ctx, .sink = sink, .ids = ids, .n = n };
  pthread_mutex_init(&w.mu, NULL);
  jo_env_resolver_get(&w.rfn, &w.rctx);
  hp_run_key_get(&w.key_name, &w.key_val);
  int nt = f->workers > 0 ? f->workers : FAM_DEFAULT_WORKERS;
  if (nt > FAM_MAX_WORKERS) nt = FAM_MAX_WORKERS;
  if (nt > n) nt = n;
  pthread_t th[FAM_MAX_WORKERS];
  int started = 0;
  for (int i = 0; i < nt; i++)
    if (pthread_create(&th[started], NULL, fan_worker, &w) == 0) started++;
  if (started == 0) fan_worker(&w);                /* degrade, never drop */
  for (int i = 0; i < started; i++) pthread_join(th[i], NULL);
  pthread_mutex_destroy(&w.mu);

  /* The caller's own resolver and run key: fan_worker cleared the ones it set
   * on ITS thread, and when it ran on this one (started == 0) that cleared
   * the dispatcher's too. Put them back. */
  if (started == 0) {
    jo_env_resolver_set(w.rfn, w.rctx);
    hp_run_key_set(w.key_name, w.key_val);
  }

  fprintf(stderr, "[family:%s] %s: asked %d members, %d ok, %d failed, "
                  "%d record(s)\n", f->id, ctx->entity, n, w.ok, w.failed,
          w.records);
  family_notice(sink, f, w.records ? "ok" : (w.ok ? "no_data" : "fetch_failed"),
                index_name, why[0] ? why : NULL, n, n, w.failed);
  /* Non-zero only when nothing could be read at all — the convention
   * PERSON_SEARCH's jo_acc() follows. */
  return (w.ok == 0 && w.failed > 0) ? -1 : 0;
}

/* ── registration ───────────────────────────────────────────────────────── */

/* One source_def per family, filled from the table at load time. */
#define FAM_MAX 32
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
