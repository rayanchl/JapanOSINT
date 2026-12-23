/* core/progress.c — faithful port of server/src/osint/progressTracker.js.
 * See progress.h for the contract / thread-safety model. */
#include "progress.h"
#include "../third_party/cJSON.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>   /* strcasecmp */
#include <time.h>
#include <pthread.h>
#include <errno.h>
#include "../lib/joclock.h"
#include "hostgate.h"   /* hostgate_url_host: the one host parser */

/* ---- PHASES (order/spelling identical to progressTracker.js) ----
 * plus "cancelled" (2026-12-11): the end of a run its owner stopped at an
 * entity review (progress_review_submit). Not "error" — nothing failed — and
 * not "completed", which would claim the investigation ran its course. */
static const char *const PHASES[] = {
  "queued", "image_analyzing", "gpt_analyzing", "services_assigned",
  "services_launching", "agents_working", "preliminary_results",
  "awaiting_review", "followup_analyzing", "aggregating", "completed", "error",
  "cancelled",
};
static int phase_known(const char *p) {
  for (size_t i = 0; i < sizeof PHASES / sizeof *PHASES; i++)
    if (strcmp(PHASES[i], p) == 0) return 1;
  return 0;
}

/* ---- small dynamic-string helpers (NULL -> "") ---- */
static char *dup_s(const char *s) {
  if (!s) s = "";
  size_t n = strlen(s) + 1;
  char *o = malloc(n);
  if (o) memcpy(o, s, n);
  return o;
}
static void replace_s(char **dst, const char *s) {
  char *n = dup_s(s);
  if (n) { free(*dst); *dst = n; }
}

/* ---- entity / service / phase-history rows ---- */
typedef struct { char *value; char *type; } entity_t;            /* entities[], all_entities[] */
typedef struct { char *value; char *type; char *discovered_by; } disc_t; /* discovered_entities[] */
/* A source the service is querying right now (progress_source_begin). */
typedef struct { char *id; long long wall_ms, mono_ms; } active_src_t;
/* One row of what a service is asking, live (progress.h "SOURCES, LIVE"):
 * a registered source it fanned out to (member) or an HTTP host it called. */
typedef struct {
  char *name;          /* member source id, or the upstream host            */
  char *host;          /* member rows: the last host it called, or NULL     */
  int   member;        /* 1 = fanned-out source, 0 = HTTP host              */
  char  state[16];     /* progress.h lists the vocabulary                   */
  int   inflight;      /* runs (member) / requests (host) outstanding now   */
  long  requests, failed_requests;
  long  records;       /* member rows once it returned; -1 = not measured   */
  long  http_status;   /* last answer's status; 0 = none or transport fail  */
  int   any_ok;        /* host rows: some request answered 2xx/3xx          */
  char *detail;
} src_row_t;
/* Rows kept per service. A family of 230 members plus their hosts can pass
 * it; what is past it is counted, and the count is in the snapshot. */
#define PROGRESS_SOURCE_ROWS_MAX 400
typedef struct {
  char *name; char *status; char *status_message; char *entities;
  long results_count; int is_followup;
  /* The engine's own clock readings for the row's latest dispatch: when it
   * went "running" and when it left it. Wall time is for display; the elapsed
   * figure is taken on the monotonic clock so a wall-clock step cannot show a
   * negative or inflated duration. 0 = not (yet) measured. */
  long long started_wall_ms, finished_wall_ms;
  long long started_mono_ms, finished_mono_ms;
  active_src_t *active; int nactive, active_cap; /* sources in flight now   */
  long sources_finished;              /* sources that returned, this dispatch */
  src_row_t *rows; int nrows, rows_cap;  /* sources, live (this dispatch)   */
  long rows_untracked;                /* rows past PROGRESS_SOURCE_ROWS_MAX  */
} service_t;

static void rows_clear(service_t *s) {
  for (int k = 0; k < s->nrows; k++) {
    free(s->rows[k].name); free(s->rows[k].host); free(s->rows[k].detail);
  }
  s->nrows = 0;
  s->rows_untracked = 0;
}
typedef struct { char *phase; long timestamp; long progress; } phist_t;
/* a stage between the service calls that failed or ran degraded — see
 * progress_stage_error() in progress.h for what this is for */
typedef struct {
  char *stage; char *code; char *detail; char *severity; long timestamp;
} serr_t;

/* generic grow-by-one vector backing the above (manual; bounded by run size) */
#define VEC(T) struct { T *p; int n, cap; }
static int vec_reserve(void **p, int *cap, int need, size_t elt) {
  if (need <= *cap) return 1;
  int nc = *cap ? *cap * 2 : 8;
  while (nc < need) nc *= 2;
  void *np = realloc(*p, (size_t)nc * elt);
  if (!np) return 0;
  *p = np; *cap = nc; return 1;
}

struct osint_request {
  struct osint_request *next;     /* registry singly-linked list */

  char *request_id;
  char *query;
  char *phase;
  long  progress_percent;
  char *gpt_thinking;
  long  total_results;
  char *preliminary_findings;
  long  created_at;
  long  updated_at;

  VEC(entity_t)  entities;
  VEC(char *)    services_assigned;
  VEC(service_t) services;

  long stat_total, stat_active, stat_completed, stat_failed, stat_skipped;
  /* "empty": the service was asked and answered with nothing for this
   * entity (no_data) — an answer, not a failure. "gated": it needs a
   * credential and made no request. Both used to count as failed. */
  long stat_empty, stat_gated;

  VEC(phist_t)  phase_history;
  VEC(serr_t)   stage_errors;
  long current_round;
  long max_rounds;
  int  awaiting_user_action;

  /* Entity review between rounds (progress_review_wait). Opt-in per run:
   * review_enabled 0 is today's behaviour exactly — nothing below is read. */
  int  review_enabled;
  long review_round;                  /* the round whose entities are shown  */
  long long review_deadline_ms;       /* wall ms; 0 when not waiting         */
  cJSON *review_pending;              /* [{value,type,discovered_by,services}] */
  int  review_action;                 /* PROGRESS_REVIEW_*, 0 = undecided    */
  cJSON *review_keep;                 /* what the decision kept (continue)    */
  pthread_cond_t review_cv;

  VEC(disc_t)    discovered_entities;
  VEC(entity_t)  confirmed_entities;   /* always [] — JS never populates it */
  VEC(entity_t)  all_entities;

  char *results_json;   /* serialized results object, or NULL */
  int   done;

  /* Who may read this run (progress_snapshot_for). NULL tenant = ownerless,
   * i.e. an operator job (translate backfill) that carries no tenant data. */
  char *tenant_id;
  char *stream_key;     /* the SSE capability; never the shareable request_id */
};

/* ---- process-global registry + single coarse lock ---- */
static osint_request   *g_head = NULL;
static int              g_count = 0;
static pthread_mutex_t  g_lock = PTHREAD_MUTEX_INITIALIZER;

static long now_secs(void) { return (long)time(NULL); } /* Math.floor(Date.now()/1000) */

/* updated_at = now. (JS _touch() also emits 'update'; in C the SSE polls.) */
static void touch_locked(osint_request *r) { r->updated_at = now_secs(); }

/* ---- registry ---- */
static osint_request *find_locked(const char *id) {
  for (osint_request *r = g_head; r; r = r->next)
    if (strcmp(r->request_id, id) == 0) return r;
  return NULL;
}

osint_request *progress_create(const char *request_id, const char *query,
                               int max_rounds) {
  return progress_create_owned(request_id, query, max_rounds, NULL, NULL);
}

void progress_owner_tenant(const char *request_id, char *out, size_t n) {
  if (!out || !n) return;
  out[0] = 0;
  if (!request_id) return;
  pthread_mutex_lock(&g_lock);
  osint_request *r = find_locked(request_id);
  if (r && r->tenant_id) snprintf(out, n, "%s", r->tenant_id);
  pthread_mutex_unlock(&g_lock);
}

osint_request *progress_create_owned(const char *request_id, const char *query,
                                     int max_rounds, const char *tenant_id,
                                     const char *stream_key) {
  if (!request_id) return NULL;
  pthread_mutex_lock(&g_lock);

  osint_request *r = find_locked(request_id);
  if (r) { pthread_mutex_unlock(&g_lock); return r; }

  r = calloc(1, sizeof *r);
  if (!r) { pthread_mutex_unlock(&g_lock); return NULL; }
  /* Owner first, inside the same critical section as the insert: a run must
   * never be visible, even for an instant, as ownerless (= readable by all). */
  r->tenant_id           = (tenant_id && *tenant_id) ? dup_s(tenant_id) : NULL;
  r->stream_key          = (stream_key && *stream_key) ? dup_s(stream_key) : NULL;
  r->request_id          = dup_s(request_id);
  r->query               = dup_s(query);
  r->phase               = dup_s("queued");
  r->progress_percent    = 0;
  r->gpt_thinking        = dup_s("");
  r->total_results       = 0;
  r->preliminary_findings = dup_s("");
  r->created_at          = now_secs();
  r->updated_at          = r->created_at;
  r->current_round       = 0;
  r->max_rounds          = (max_rounds > 0) ? max_rounds : 5; /* JS default 5 */
  r->awaiting_user_action = 0;
  r->results_json        = NULL;
  r->done                = 0;
  pthread_cond_init(&r->review_cv, NULL);

  r->next = g_head;
  g_head  = r;
  g_count++;

  /* Bounded retention: drop oldest finished request beyond 200 (JS parity). */
  if (g_count > 200) {
    osint_request *oldest = NULL, *oldest_prev = NULL, *prev = NULL;
    for (osint_request *c = g_head; c; prev = c, c = c->next) {
      if (!c->done) continue;
      if (!oldest || c->updated_at < oldest->updated_at) {
        oldest = c; oldest_prev = prev;
      }
    }
    if (oldest) {
      if (oldest_prev) oldest_prev->next = oldest->next;
      else             g_head = oldest->next;
      g_count--;
      /* free the evicted request */
      free(oldest->request_id); free(oldest->query); free(oldest->phase);
      free(oldest->gpt_thinking); free(oldest->preliminary_findings);
      for (int i = 0; i < oldest->entities.n; i++) {
        free(oldest->entities.p[i].value); free(oldest->entities.p[i].type);
      }
      free(oldest->entities.p);
      for (int i = 0; i < oldest->services_assigned.n; i++)
        free(oldest->services_assigned.p[i]);
      free(oldest->services_assigned.p);
      for (int i = 0; i < oldest->services.n; i++) {
        free(oldest->services.p[i].name); free(oldest->services.p[i].status);
        free(oldest->services.p[i].status_message);
        free(oldest->services.p[i].entities);
        for (int k = 0; k < oldest->services.p[i].nactive; k++)
          free(oldest->services.p[i].active[k].id);
        free(oldest->services.p[i].active);
        rows_clear(&oldest->services.p[i]);
        free(oldest->services.p[i].rows);
      }
      free(oldest->services.p);
      for (int i = 0; i < oldest->phase_history.n; i++)
        free(oldest->phase_history.p[i].phase);
      free(oldest->phase_history.p);
      for (int i = 0; i < oldest->stage_errors.n; i++) {
        free(oldest->stage_errors.p[i].stage);
        free(oldest->stage_errors.p[i].code);
        free(oldest->stage_errors.p[i].detail);
        free(oldest->stage_errors.p[i].severity);
      }
      free(oldest->stage_errors.p);
      for (int i = 0; i < oldest->discovered_entities.n; i++) {
        free(oldest->discovered_entities.p[i].value);
        free(oldest->discovered_entities.p[i].type);
        free(oldest->discovered_entities.p[i].discovered_by);
      }
      free(oldest->discovered_entities.p);
      for (int i = 0; i < oldest->confirmed_entities.n; i++) {
        free(oldest->confirmed_entities.p[i].value);
        free(oldest->confirmed_entities.p[i].type);
      }
      free(oldest->confirmed_entities.p);
      for (int i = 0; i < oldest->all_entities.n; i++) {
        free(oldest->all_entities.p[i].value);
        free(oldest->all_entities.p[i].type);
      }
      free(oldest->all_entities.p);
      free(oldest->results_json);
      cJSON_Delete(oldest->review_pending);
      cJSON_Delete(oldest->review_keep);
      pthread_cond_destroy(&oldest->review_cv);
      free(oldest->tenant_id); free(oldest->stream_key);
      free(oldest);
    }
  }

  pthread_mutex_unlock(&g_lock);
  return r;
}

osint_request *progress_get(const char *request_id) {
  if (!request_id) return NULL;
  pthread_mutex_lock(&g_lock);
  osint_request *r = find_locked(request_id);
  pthread_mutex_unlock(&g_lock);
  return r;
}

/* ---- setters ---- */
void progress_set_phase(osint_request *r, const char *phase, int percent) {
  if (!r) return;
  const char *p = (phase && phase_known(phase)) ? phase : "unknown";
  pthread_mutex_lock(&g_lock);
  replace_s(&r->phase, p);
  if (percent >= 0) r->progress_percent = percent; /* JS Number.isFinite guard */
  if (vec_reserve((void **)&r->phase_history.p, &r->phase_history.cap,
                  r->phase_history.n + 1, sizeof(phist_t))) {
    phist_t *h = &r->phase_history.p[r->phase_history.n++];
    h->phase = dup_s(p);
    h->timestamp = now_secs();
    h->progress = r->progress_percent;
  }
  touch_locked(r);
  pthread_mutex_unlock(&g_lock);
}

void progress_set_thinking(osint_request *r, const char *thinking) {
  if (!r) return;
  pthread_mutex_lock(&g_lock);
  replace_s(&r->gpt_thinking, thinking ? thinking : "");
  touch_locked(r);
  pthread_mutex_unlock(&g_lock);
}

void progress_set_entities(osint_request *r, const char *const *values,
                           const char *const *types, int n) {
  if (!r) return;
  if (n < 0) n = 0;
  pthread_mutex_lock(&g_lock);
  for (int i = 0; i < r->entities.n; i++) {
    free(r->entities.p[i].value); free(r->entities.p[i].type);
  }
  r->entities.n = 0;
  if (vec_reserve((void **)&r->entities.p, &r->entities.cap, n,
                  sizeof(entity_t))) {
    for (int i = 0; i < n; i++) {
      r->entities.p[i].value = dup_s(values ? values[i] : NULL);
      r->entities.p[i].type  = dup_s(types  ? types[i]  : NULL);
      r->entities.n++;
    }
  }
  touch_locked(r);
  pthread_mutex_unlock(&g_lock);
}

/* find/create a service row (caller holds g_lock) */
static service_t *svc_find_locked(osint_request *r, const char *name) {
  for (int i = 0; i < r->services.n; i++)
    if (strcmp(r->services.p[i].name, name) == 0) return &r->services.p[i];
  return NULL;
}
static service_t *svc_push_locked(osint_request *r, const char *name) {
  if (!vec_reserve((void **)&r->services.p, &r->services.cap,
                   r->services.n + 1, sizeof(service_t)))
    return NULL;
  service_t *s = &r->services.p[r->services.n++];
  memset(s, 0, sizeof *s);
  s->name           = dup_s(name);
  s->status         = dup_s("pending");
  s->status_message = dup_s("");
  s->entities       = dup_s("");
  s->results_count  = 0;
  s->is_followup    = r->current_round > 0;
  return s;
}

void progress_assign_services(osint_request *r, const char *const *names,
                              int n) {
  if (!r) return;
  if (n < 0) n = 0;
  pthread_mutex_lock(&g_lock);
  /* services_assigned = [...names] */
  for (int i = 0; i < r->services_assigned.n; i++)
    free(r->services_assigned.p[i]);
  r->services_assigned.n = 0;
  if (vec_reserve((void **)&r->services_assigned.p,
                  &r->services_assigned.cap, n, sizeof(char *))) {
    for (int i = 0; i < n; i++)
      r->services_assigned.p[r->services_assigned.n++] =
          dup_s(names ? names[i] : NULL);
  }
  for (int i = 0; i < n; i++) {
    const char *nm = names ? names[i] : "";
    if (!svc_find_locked(r, nm)) svc_push_locked(r, nm);
  }
  r->stat_total = r->services.n;
  touch_locked(r);
  pthread_mutex_unlock(&g_lock);
}

static void recompute_stats_locked(osint_request *r) {
  long a = 0, c = 0, f = 0, s = 0, e = 0, g = 0;
  for (int i = 0; i < r->services.n; i++) {
    const char *st = r->services.p[i].status;
    if      (strcmp(st, "running")   == 0) a++;
    else if (strcmp(st, "completed") == 0) c++;
    else if (strcmp(st, "failed")    == 0) f++;
    else if (strcmp(st, "skipped")   == 0) s++;
    else if (strcmp(st, "empty")     == 0) e++;
    else if (strcmp(st, "gated")     == 0) g++;
  }
  r->stat_active = a; r->stat_completed = c;
  r->stat_failed = f; r->stat_skipped  = s;
  r->stat_empty  = e; r->stat_gated    = g;
}

void progress_service_status(osint_request *r, const char *name,
                             const char *status, const char *message,
                             int results_count, const char *entities) {
  if (!r || !name) return;
  pthread_mutex_lock(&g_lock);
  service_t *s = svc_find_locked(r, name);
  if (!s) s = svc_push_locked(r, name);
  if (s) {
    /* The row's clock: a dispatch starts when it goes "running" and ends when
     * it leaves it for anything else. "pending" is not an end — nothing ran. */
    if (status) {
      int was_running = s->status && !strcmp(s->status, "running");
      int is_running = !strcmp(status, "running");
      if (is_running && !was_running) {
        s->started_wall_ms = jo_wall_ms();
        s->started_mono_ms = jo_mono_ms();
        s->finished_wall_ms = s->finished_mono_ms = 0;
        s->sources_finished = 0;
        rows_clear(s);                  /* a new dispatch: its own sources */
      } else if (!is_running && was_running && strcmp(status, "pending") != 0) {
        s->finished_wall_ms = jo_wall_ms();
        s->finished_mono_ms = jo_mono_ms();
        for (int k = 0; k < s->nactive; k++) free(s->active[k].id);
        s->nactive = 0;
        /* A member still waiting when the service ended was never asked:
         * "not_run", never an outcome it did not give. A member that ran
         * but reported no outcome "returned". Nothing is in flight now. */
        for (int k = 0; k < s->nrows; k++) {
          src_row_t *w = &s->rows[k];
          if (!strcmp(w->state, "waiting"))
            snprintf(w->state, sizeof w->state, "not_run");
          else if (!strcmp(w->state, "running"))
            snprintf(w->state, sizeof w->state, "%s", w->member ? "returned"
                     : w->any_ok ? "answered" : "http_error");
          w->inflight = 0;
        }
      }
    }
    if (status) replace_s(&s->status, status);
    if (message != NULL) replace_s(&s->status_message, message);
    if (results_count >= 0) s->results_count = results_count;
    if (entities != NULL) replace_s(&s->entities, entities);
    recompute_stats_locked(r);
  }
  touch_locked(r);
  pthread_mutex_unlock(&g_lock);
}

/* rebuild all_entities: dedup case-insensitively on `type|lower(value)` over
 * entities ++ discovered_entities, preserving first-seen order (JS parity). */
static void rebuild_unified_locked(osint_request *r) {
  for (int i = 0; i < r->all_entities.n; i++) {
    free(r->all_entities.p[i].value); free(r->all_entities.p[i].type);
  }
  r->all_entities.n = 0;

  int total = r->entities.n + r->discovered_entities.n;
  for (int idx = 0; idx < total; idx++) {
    const char *value, *type;
    if (idx < r->entities.n) {
      value = r->entities.p[idx].value;
      type  = r->entities.p[idx].type;
    } else {
      disc_t *d = &r->discovered_entities.p[idx - r->entities.n];
      value = d->value; type = d->type;
    }
    if (!value) value = "";
    if (!type)  type  = "";

    int dup = 0;
    for (int j = 0; j < r->all_entities.n && !dup; j++) {
      const char *ev = r->all_entities.p[j].value;
      const char *et = r->all_entities.p[j].type;
      if (strcmp(et ? et : "", type) == 0 &&
          strcasecmp(ev ? ev : "", value) == 0)
        dup = 1;
    }
    if (dup) continue;
    if (!vec_reserve((void **)&r->all_entities.p, &r->all_entities.cap,
                     r->all_entities.n + 1, sizeof(entity_t)))
      break;
    entity_t *e = &r->all_entities.p[r->all_entities.n++];
    e->value = dup_s(value);
    e->type  = dup_s(type);
  }
}

void progress_add_discovered(osint_request *r, const char *value,
                             const char *type, const char *discovered_by) {
  if (!r) return;
  if (!value) value = "";
  if (!type)  type  = "";
  pthread_mutex_lock(&g_lock);
  /* dedup: exact (value,type) match — same as JS .find() */
  for (int i = 0; i < r->discovered_entities.n; i++) {
    disc_t *d = &r->discovered_entities.p[i];
    if (strcmp(d->value ? d->value : "", value) == 0 &&
        strcmp(d->type  ? d->type  : "", type)  == 0) {
      pthread_mutex_unlock(&g_lock);
      return;
    }
  }
  if (vec_reserve((void **)&r->discovered_entities.p,
                  &r->discovered_entities.cap,
                  r->discovered_entities.n + 1, sizeof(disc_t))) {
    disc_t *d = &r->discovered_entities.p[r->discovered_entities.n++];
    d->value = dup_s(value);
    d->type  = dup_s(type);
    d->discovered_by = dup_s(discovered_by ? discovered_by : "");
    rebuild_unified_locked(r);
  }
  touch_locked(r);
  pthread_mutex_unlock(&g_lock);
}

/* Build the stage_errors array. Caller holds g_lock (both the snapshot path
 * and progress_stage_errors_json() need it and neither may drop the lock
 * between reading the vector and copying out of it). */
static cJSON *stage_errors_array_locked(osint_request *r) {
  cJSON *a = cJSON_CreateArray();
  if (!a) return NULL;
  for (int i = 0; i < r->stage_errors.n; i++) {
    serr_t *e = &r->stage_errors.p[i];
    cJSON *o = cJSON_CreateObject();
    if (!o) continue;
    cJSON_AddStringToObject(o, "stage",  e->stage  ? e->stage  : "");
    cJSON_AddStringToObject(o, "code",   e->code   ? e->code   : "");
    cJSON_AddStringToObject(o, "detail", e->detail ? e->detail : "");
    cJSON_AddStringToObject(o, "severity", e->severity ? e->severity : "error");
    cJSON_AddNumberToObject(o, "timestamp", (double)e->timestamp);
    cJSON_AddItemToArray(a, o);
  }
  return a;
}

/* 1 when any recorded row is severity "error" (caller holds g_lock). */
static int degraded_locked(osint_request *r) {
  for (int i = 0; i < r->stage_errors.n; i++) {
    const char *sv = r->stage_errors.p[i].severity;
    if (!sv || strcmp(sv, "error") == 0) return 1;
  }
  return 0;
}

static void stage_row(osint_request *r, const char *stage, const char *code,
                      const char *detail, const char *severity) {
  if (!r) return;
  pthread_mutex_lock(&g_lock);
  if (vec_reserve((void **)&r->stage_errors.p, &r->stage_errors.cap,
                  r->stage_errors.n + 1, sizeof(serr_t))) {
    serr_t *e = &r->stage_errors.p[r->stage_errors.n++];
    e->stage     = dup_s(stage);
    e->code      = dup_s(code);
    e->detail    = dup_s(detail);
    e->severity  = dup_s(severity);
    e->timestamp = now_secs();
  }
  touch_locked(r);
  pthread_mutex_unlock(&g_lock);
  /* Also on stderr, where an operator watching the server sees it without
   * having to fish the request id out of the client. */
  fprintf(stderr, "[pipeline] %s %s at %s: %s (%s)\n",
          r->request_id ? r->request_id : "?",
          (severity && strcmp(severity, "notice") == 0) ? "NOTICE" : "DEGRADED",
          stage ? stage : "?", code ? code : "?", detail ? detail : "");
}

void progress_stage_error(osint_request *r, const char *stage,
                          const char *code, const char *detail) {
  stage_row(r, stage, code, detail, "error");
}

void progress_stage_note(osint_request *r, const char *stage,
                         const char *code, const char *detail) {
  stage_row(r, stage, code, detail, "notice");
}

int progress_is_degraded(osint_request *r) {
  if (!r) return 0;
  pthread_mutex_lock(&g_lock);
  int d = degraded_locked(r);
  pthread_mutex_unlock(&g_lock);
  return d;
}

char *progress_stage_errors_json(osint_request *r) {
  if (!r) return NULL;
  pthread_mutex_lock(&g_lock);
  cJSON *a = stage_errors_array_locked(r);
  pthread_mutex_unlock(&g_lock);
  if (!a) return NULL;
  char *out = cJSON_PrintUnformatted(a);
  cJSON_Delete(a);
  return out;
}

void progress_set_round(osint_request *r, int round) {
  if (!r) return;
  pthread_mutex_lock(&g_lock);
  r->current_round = round;
  touch_locked(r);
  pthread_mutex_unlock(&g_lock);
}

void progress_set_results(osint_request *r, const char *obj_json) {
  if (!r) return;
  pthread_mutex_lock(&g_lock);
  free(r->results_json);
  r->results_json = NULL;
  r->total_results = 0;
  if (obj_json) {
    cJSON *obj = cJSON_Parse(obj_json);
    if (obj) {
      /* re-serialize canonically (JS stores JSON.stringify(obj)) */
      char *ser = cJSON_PrintUnformatted(obj);
      if (ser) r->results_json = ser;
      cJSON *svcs = cJSON_GetObjectItem(obj, "services");
      if (svcs && cJSON_IsArray(svcs))
        r->total_results = cJSON_GetArraySize(svcs);
      cJSON_Delete(obj);
    }
  }
  touch_locked(r);
  pthread_mutex_unlock(&g_lock);
}

void progress_finish(osint_request *r, const char *phase) {
  if (!r) return;
  const char *ph = phase ? phase : "completed";
  int is_completed = strcmp(ph, "completed") == 0;
  /* progress_set_phase locks internally; capture current percent first */
  pthread_mutex_lock(&g_lock);
  long cur = r->progress_percent;
  pthread_mutex_unlock(&g_lock);
  progress_set_phase(r, ph, is_completed ? 100 : (int)cur);
  pthread_mutex_lock(&g_lock);
  r->done = 1;
  pthread_mutex_unlock(&g_lock);
}

/* ---- toJSON() ---- */
static cJSON *ent_array(entity_t *p, int n) {
  cJSON *a = cJSON_CreateArray();
  if (!a) return NULL;
  for (int i = 0; i < n; i++) {
    cJSON *o = cJSON_CreateObject();
    if (!o) continue;
    cJSON_AddStringToObject(o, "value", p[i].value ? p[i].value : "");
    cJSON_AddStringToObject(o, "type",  p[i].type  ? p[i].type  : "");
    cJSON_AddItemToArray(a, o);
  }
  return a;
}

/* Body of the snapshot, with g_lock ALREADY held by the caller. Split out so
 * progress_snapshot_by_id() can do find + serialise inside ONE critical
 * section: looking the request up, dropping the lock and only then serialising
 * is a use-after-free, because progress_create() evicts and frees the oldest
 * FINISHED request once more than 200 are tracked — exactly the entry an SSE
 * reader attached to a completed run is holding. */
static char *to_json_locked(osint_request *r) {
  cJSON *o = cJSON_CreateObject();
  if (!o) return NULL;
  long long now_mono = jo_mono_ms(), now_wall = jo_wall_ms();

  cJSON_AddStringToObject(o, "request_id", r->request_id ? r->request_id : "");
  cJSON_AddStringToObject(o, "query", r->query ? r->query : "");
  cJSON_AddStringToObject(o, "phase", r->phase ? r->phase : "");
  cJSON_AddNumberToObject(o, "progress_percent", (double)r->progress_percent);
  cJSON_AddStringToObject(o, "gpt_thinking",
                          r->gpt_thinking ? r->gpt_thinking : "");
  cJSON_AddNumberToObject(o, "total_results", (double)r->total_results);
  cJSON_AddStringToObject(o, "preliminary_findings",
                          r->preliminary_findings ? r->preliminary_findings : "");
  cJSON_AddNumberToObject(o, "created_at", (double)r->created_at);
  cJSON_AddNumberToObject(o, "updated_at", (double)r->updated_at);

  cJSON_AddItemToObject(o, "entities",
                        ent_array(r->entities.p, r->entities.n));

  cJSON *sa = cJSON_CreateArray();
  for (int i = 0; i < r->services_assigned.n; i++)
    cJSON_AddItemToArray(sa, cJSON_CreateString(
        r->services_assigned.p[i] ? r->services_assigned.p[i] : ""));
  cJSON_AddItemToObject(o, "services_assigned", sa);

  cJSON *sv = cJSON_CreateArray();
  for (int i = 0; i < r->services.n; i++) {
    service_t *s = &r->services.p[i];
    cJSON *so = cJSON_CreateObject();
    cJSON_AddStringToObject(so, "name", s->name ? s->name : "");
    cJSON_AddStringToObject(so, "status", s->status ? s->status : "");
    cJSON_AddNumberToObject(so, "results_count", (double)s->results_count);
    cJSON_AddStringToObject(so, "status_message",
                            s->status_message ? s->status_message : "");
    cJSON_AddBoolToObject(so, "is_followup", s->is_followup ? 1 : 0);
    cJSON_AddStringToObject(so, "entities", s->entities ? s->entities : "");
    /* Measured, or null: never a figure the engine did not take. */
    if (s->started_mono_ms) {
      cJSON_AddNumberToObject(so, "started_at_ms", (double)s->started_wall_ms);
      if (s->finished_mono_ms) {
        cJSON_AddNumberToObject(so, "finished_at_ms", (double)s->finished_wall_ms);
        cJSON_AddNumberToObject(so, "elapsed_ms",
                                (double)(s->finished_mono_ms - s->started_mono_ms));
      } else {
        cJSON_AddNullToObject(so, "finished_at_ms");
        cJSON_AddNumberToObject(so, "elapsed_ms", (double)(now_mono - s->started_mono_ms));
      }
    } else {
      cJSON_AddNullToObject(so, "started_at_ms");
      cJSON_AddNullToObject(so, "finished_at_ms");
      cJSON_AddNullToObject(so, "elapsed_ms");
    }
    cJSON *qa = cJSON_AddArrayToObject(so, "querying");
    for (int k = 0; qa && k < s->nactive; k++) {
      cJSON *qo = cJSON_CreateObject();
      if (!qo) continue;
      cJSON_AddStringToObject(qo, "source_id", s->active[k].id ? s->active[k].id : "");
      cJSON_AddNumberToObject(qo, "started_at_ms", (double)s->active[k].wall_ms);
      cJSON_AddNumberToObject(qo, "elapsed_ms", (double)(now_mono - s->active[k].mono_ms));
      cJSON_AddItemToArray(qa, qo);
    }
    cJSON_AddNumberToObject(so, "sources_finished", (double)s->sources_finished);
    cJSON *la = cJSON_AddArrayToObject(so, "sources_live");
    for (int k = 0; la && k < s->nrows; k++) {
      src_row_t *w = &s->rows[k];
      cJSON *lo = cJSON_CreateObject();
      if (!lo) continue;
      cJSON_AddStringToObject(lo, "name", w->name ? w->name : "");
      cJSON_AddStringToObject(lo, "kind", w->member ? "source" : "host");
      cJSON_AddStringToObject(lo, "state", w->state);
      cJSON_AddNumberToObject(lo, "requests", (double)w->requests);
      cJSON_AddNumberToObject(lo, "failed_requests", (double)w->failed_requests);
      if (w->member && w->records >= 0)
        cJSON_AddNumberToObject(lo, "records", (double)w->records);
      else
        cJSON_AddNullToObject(lo, "records");
      if (w->http_status > 0)
        cJSON_AddNumberToObject(lo, "http_status", (double)w->http_status);
      if (w->host) cJSON_AddStringToObject(lo, "host", w->host);
      if (w->detail) cJSON_AddStringToObject(lo, "detail", w->detail);
      cJSON_AddItemToArray(la, lo);
    }
    cJSON_AddNumberToObject(so, "sources_live_untracked", (double)s->rows_untracked);
    cJSON_AddItemToArray(sv, so);
  }
  cJSON_AddItemToObject(o, "services", sv);
  cJSON_AddNumberToObject(o, "snapshot_at_ms", (double)now_wall);

  cJSON *st = cJSON_CreateObject();
  cJSON_AddNumberToObject(st, "total_services",     (double)r->stat_total);
  cJSON_AddNumberToObject(st, "active_services",    (double)r->stat_active);
  cJSON_AddNumberToObject(st, "completed_services", (double)r->stat_completed);
  cJSON_AddNumberToObject(st, "failed_services",    (double)r->stat_failed);
  cJSON_AddNumberToObject(st, "skipped_services",   (double)r->stat_skipped);
  cJSON_AddNumberToObject(st, "empty_services",     (double)r->stat_empty);
  cJSON_AddNumberToObject(st, "gated_services",     (double)r->stat_gated);
  cJSON_AddItemToObject(o, "stats", st);

  cJSON *ph = cJSON_CreateArray();
  for (int i = 0; i < r->phase_history.n; i++) {
    phist_t *h = &r->phase_history.p[i];
    cJSON *ho = cJSON_CreateObject();
    cJSON_AddStringToObject(ho, "phase", h->phase ? h->phase : "");
    cJSON_AddNumberToObject(ho, "timestamp", (double)h->timestamp);
    cJSON_AddNumberToObject(ho, "progress", (double)h->progress);
    cJSON_AddItemToArray(ph, ho);
  }
  cJSON_AddItemToObject(o, "phase_history", ph);

  /* Additive to the JS shape, and ALWAYS present (never omitted when empty) so
   * a client can treat a missing `degraded` key as "this server predates the
   * field" rather than as "this run was fine". */
  cJSON_AddBoolToObject(o, "degraded", degraded_locked(r));
  cJSON_AddItemToObject(o, "stage_errors", stage_errors_array_locked(r));

  cJSON_AddNumberToObject(o, "current_round", (double)r->current_round);
  cJSON_AddNumberToObject(o, "max_rounds", (double)r->max_rounds);
  cJSON_AddBoolToObject(o, "awaiting_user_action",
                        r->awaiting_user_action ? 1 : 0);
  /* Additive: whether this run pauses for an entity review, and — only while
   * it is paused — what it is waiting on (progress.h). */
  cJSON_AddBoolToObject(o, "review_enabled", r->review_enabled ? 1 : 0);
  if (r->awaiting_user_action && r->review_pending) {
    cJSON *rv = cJSON_AddObjectToObject(o, "review");
    if (rv) {
      cJSON_AddNumberToObject(rv, "round", (double)r->review_round);
      cJSON_AddItemToObject(rv, "entities", cJSON_Duplicate(r->review_pending, 1));
      cJSON_AddNumberToObject(rv, "deadline_at_ms", (double)r->review_deadline_ms);
      cJSON *acts = cJSON_AddArrayToObject(rv, "actions");
      static const char *const A[] = { "continue", "finish", "cancel" };
      for (int i = 0; acts && i < 3; i++)
        cJSON_AddItemToArray(acts, cJSON_CreateString(A[i]));
    }
  }

  cJSON *de = cJSON_CreateArray();
  for (int i = 0; i < r->discovered_entities.n; i++) {
    disc_t *d = &r->discovered_entities.p[i];
    cJSON *eo = cJSON_CreateObject();
    cJSON_AddStringToObject(eo, "value", d->value ? d->value : "");
    cJSON_AddStringToObject(eo, "type",  d->type  ? d->type  : "");
    cJSON_AddStringToObject(eo, "discovered_by",
                            d->discovered_by ? d->discovered_by : "");
    cJSON_AddItemToArray(de, eo);
  }
  cJSON_AddItemToObject(o, "discovered_entities", de);

  cJSON_AddItemToObject(o, "confirmed_entities",
                        ent_array(r->confirmed_entities.p,
                                  r->confirmed_entities.n));
  cJSON_AddItemToObject(o, "all_entities",
                        ent_array(r->all_entities.p, r->all_entities.n));

  /* `results` is present ONLY when set (JS spread `...(results ? {results}:{})`) */
  if (r->results_json) {
    cJSON *res = cJSON_Parse(r->results_json);
    if (res) cJSON_AddItemToObject(o, "results", res);
  }

  char *out = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  return out;
}

char *progress_to_json(osint_request *r) {
  if (!r) return NULL;
  pthread_mutex_lock(&g_lock);
  char *out = to_json_locked(r);
  pthread_mutex_unlock(&g_lock);
  return out;
}

/* Length-independent compare for the stream key: it is a capability, so how
 * long a wrong guess took to reject must not say how much of it was right. */
static int key_equal(const char *a, const char *b) {
  size_t la = strlen(a), lb = strlen(b);
  unsigned char d = (unsigned char)(la != lb);
  for (size_t i = 0; i < la && i < lb; i++) d |= (unsigned char)(a[i] ^ b[i]);
  return d == 0;
}

char *progress_snapshot_for(const char *request_id, const char *tenant_id,
                            const char *stream_key, int *out_done,
                            char *key_out, size_t key_out_n) {
  if (out_done) *out_done = 0;
  if (key_out && key_out_n) key_out[0] = 0;
  if (!request_id) return NULL;
  pthread_mutex_lock(&g_lock);
  osint_request *r = find_locked(request_id);
  int allowed = r && (!r->tenant_id ||
                      (tenant_id && *tenant_id && !strcmp(tenant_id, r->tenant_id)) ||
                      (stream_key && *stream_key && r->stream_key &&
                       key_equal(stream_key, r->stream_key)));
  char *out = allowed ? to_json_locked(r) : NULL;
  if (out && out_done) *out_done = r->done;
  if (out && key_out && key_out_n && r->stream_key)
    snprintf(key_out, key_out_n, "%s", r->stream_key);
  pthread_mutex_unlock(&g_lock);
  return out;
}

int progress_brief_for(const char *request_id, const char *tenant_id,
                       char *phase, size_t phase_n, int *percent, int *done,
                       int *degraded) {
  if (!request_id || !tenant_id || !*tenant_id) return 0;
  pthread_mutex_lock(&g_lock);
  osint_request *r = find_locked(request_id);
  int ok = r && r->tenant_id && !strcmp(r->tenant_id, tenant_id);
  if (ok) {
    if (phase && phase_n) snprintf(phase, phase_n, "%s", r->phase ? r->phase : "");
    if (percent)  *percent  = (int) r->progress_percent;
    if (done)     *done     = r->done;
    if (degraded) *degraded = degraded_locked(r);
  }
  pthread_mutex_unlock(&g_lock);
  return ok;
}

char *progress_snapshot_by_id(const char *request_id, int *out_done) {
  if (out_done) *out_done = 0;
  if (!request_id) return NULL;
  pthread_mutex_lock(&g_lock);
  osint_request *r = find_locked(request_id);
  char *out = r ? to_json_locked(r) : NULL;
  if (r && out_done) *out_done = r->done;
  pthread_mutex_unlock(&g_lock);
  return out;
}

/* ---- who is querying what (progress.h) ---- */

typedef struct { osint_request *rp; char svc[160]; } scope_t;
static __thread scope_t t_scope;

/* The record behind a binding, if it is still tracked (caller holds g_lock).
 * A binding outlives nothing in practice — a run is not evicted before it is
 * done — but a pointer is only trusted after it is found in the registry. */
static osint_request *alive_locked(osint_request *r) {
  for (osint_request *c = g_head; c; c = c->next) if (c == r) return c;
  return NULL;
}

/* The planned member this thread is running (sources, live): its requests
 * are counted on its row rather than as host rows of their own. */
static __thread char t_member[160];

/* The bound (run, service) row, if still tracked (caller holds g_lock). */
static service_t *scope_svc_locked(osint_request **out_r) {
  osint_request *r = t_scope.rp ? alive_locked(t_scope.rp) : NULL;
  if (out_r) *out_r = r;
  return r ? svc_find_locked(r, t_scope.svc) : NULL;
}

static src_row_t *row_find(service_t *s, const char *name, int member) {
  for (int k = 0; k < s->nrows; k++)
    if (s->rows[k].member == member && s->rows[k].name &&
        !strcmp(s->rows[k].name, name)) return &s->rows[k];
  return NULL;
}

/* Find or add; NULL (and counted) once the service holds the maximum. */
static src_row_t *row_get(service_t *s, const char *name, int member,
                          const char *state) {
  src_row_t *w = row_find(s, name, member);
  if (w) return w;
  if (s->nrows >= PROGRESS_SOURCE_ROWS_MAX ||
      !vec_reserve((void **)&s->rows, &s->rows_cap, s->nrows + 1,
                   sizeof(src_row_t))) {
    s->rows_untracked++;
    return NULL;
  }
  w = &s->rows[s->nrows];
  memset(w, 0, sizeof *w);
  w->name = dup_s(name);
  if (!w->name) { s->rows_untracked++; return NULL; }
  w->member = member;
  w->records = -1;
  snprintf(w->state, sizeof w->state, "%s", state);
  s->nrows++;
  return w;
}

void progress_scope_bind(osint_request *r, const char *service) {
  if (!r || !service) { memset(&t_scope, 0, sizeof t_scope); return; }
  t_scope.rp = r;
  snprintf(t_scope.svc, sizeof t_scope.svc, "%s", service);
}

void *progress_scope_capture(void) {
  if (!t_scope.rp) return NULL;
  scope_t *c = malloc(sizeof *c);
  if (c) *c = t_scope;
  return c;
}

void progress_scope_adopt(const void *cap) {
  if (cap) t_scope = *(const scope_t *)cap;
  else memset(&t_scope, 0, sizeof t_scope);
}

void progress_scope_release(void *cap) { free(cap); }

void progress_source_begin(const char *source_id) {
  if (!t_scope.rp || !source_id || !*source_id) return;
  pthread_mutex_lock(&g_lock);
  osint_request *r = alive_locked(t_scope.rp);
  service_t *s = r ? svc_find_locked(r, t_scope.svc) : NULL;
  if (s && vec_reserve((void **)&s->active, &s->active_cap, s->nactive + 1,
                       sizeof(active_src_t))) {
    active_src_t *a = &s->active[s->nactive];
    a->id = dup_s(source_id);
    if (a->id) {
      a->wall_ms = jo_wall_ms();
      a->mono_ms = jo_mono_ms();
      s->nactive++;
      touch_locked(r);
    }
  }
  /* A planned member starts running and owns this thread's requests. */
  src_row_t *w = s ? row_find(s, source_id, 1) : NULL;
  if (w) {
    w->inflight++;
    snprintf(w->state, sizeof w->state, "running");
    snprintf(t_member, sizeof t_member, "%s", source_id);
  }
  pthread_mutex_unlock(&g_lock);
}

void progress_source_end(const char *source_id) {
  if (!t_scope.rp || !source_id || !*source_id) return;
  pthread_mutex_lock(&g_lock);
  osint_request *r = alive_locked(t_scope.rp);
  service_t *s = r ? svc_find_locked(r, t_scope.svc) : NULL;
  if (s) {
    /* the most recent begin of this id: a source run twice is two entries */
    for (int k = s->nactive - 1; k >= 0; k--) {
      if (strcmp(s->active[k].id, source_id) != 0) continue;
      free(s->active[k].id);
      memmove(&s->active[k], &s->active[k + 1],
              (size_t)(s->nactive - k - 1) * sizeof *s->active);
      s->nactive--;
      s->sources_finished++;
      touch_locked(r);
      break;
    }
    src_row_t *w = row_find(s, source_id, 1);
    if (w && w->inflight > 0) w->inflight--;
  }
  if (!strcmp(t_member, source_id)) t_member[0] = 0;
  pthread_mutex_unlock(&g_lock);
}

void progress_sources_plan(const char *const *ids, int n) {
  if (!t_scope.rp || !ids || n <= 0) return;
  pthread_mutex_lock(&g_lock);
  osint_request *r = NULL;
  service_t *s = scope_svc_locked(&r);
  for (int i = 0; s && i < n; i++)
    if (ids[i] && *ids[i]) row_get(s, ids[i], 1, "waiting");
  if (s) touch_locked(r);
  pthread_mutex_unlock(&g_lock);
}

static int outcome_known(const char *st) {
  static const char *const K[] = { "data", "empty", "failed", "gated",
                                   "skipped", NULL };
  for (int i = 0; K[i]; i++) if (!strcmp(st, K[i])) return 1;
  return 0;
}

void progress_source_outcome(const char *source_id, const char *state,
                             long records, const char *detail) {
  if (!t_scope.rp || !source_id || !*source_id || !state ||
      !outcome_known(state))
    return;
  pthread_mutex_lock(&g_lock);
  osint_request *r = NULL;
  service_t *s = scope_svc_locked(&r);
  src_row_t *w = s ? row_get(s, source_id, 1, state) : NULL;
  if (w) {
    snprintf(w->state, sizeof w->state, "%s", state);
    w->records = records;
    w->inflight = 0;
    if (detail) replace_s(&w->detail, detail);
    touch_locked(r);
  }
  pthread_mutex_unlock(&g_lock);
}

void progress_http_begin(const char *url) {
  if (!t_scope.rp || !url) return;          /* not a search: nothing to say */
  char host[256];
  if (!hostgate_url_host(url, host, sizeof host) || !host[0]) return;
  pthread_mutex_lock(&g_lock);
  osint_request *r = NULL;
  service_t *s = scope_svc_locked(&r);
  if (s) {
    src_row_t *m = t_member[0] ? row_find(s, t_member, 1) : NULL;
    if (m) {
      replace_s(&m->host, host);
    } else {
      src_row_t *w = row_get(s, host, 0, "running");
      if (w) { w->inflight++; snprintf(w->state, sizeof w->state, "running"); }
    }
    touch_locked(r);
  }
  pthread_mutex_unlock(&g_lock);
}

void progress_http_end(const char *url, long status, int hard) {
  if (!t_scope.rp || !url) return;
  char host[256];
  if (!hostgate_url_host(url, host, sizeof host) || !host[0]) return;
  int ok = !hard && status >= 200 && status < 400;
  pthread_mutex_lock(&g_lock);
  osint_request *r = NULL;
  service_t *s = scope_svc_locked(&r);
  if (s) {
    src_row_t *m = t_member[0] ? row_find(s, t_member, 1) : NULL;
    src_row_t *w = m ? m : row_find(s, host, 0);
    if (w) {
      w->requests++;
      if (!ok) w->failed_requests++;
      w->http_status = hard ? 0 : status;
      if (!m) {
        if (ok) w->any_ok = 1;
        if (w->inflight > 0) w->inflight--;
        /* What the transport saw, nothing more: a host's answer is not the
         * service's data or emptiness (records are not attributed per host). */
        if (w->inflight > 0)
          snprintf(w->state, sizeof w->state, "running");
        else
          snprintf(w->state, sizeof w->state, "%s",
                   w->any_ok ? "answered" : hard ? "unreachable" : "http_error");
      }
    }
    touch_locked(r);
  }
  pthread_mutex_unlock(&g_lock);
}

/* ---- entity review between rounds (progress.h) ---- */

void progress_set_review(osint_request *r, int enabled) {
  if (!r) return;
  pthread_mutex_lock(&g_lock);
  r->review_enabled = enabled ? 1 : 0;
  pthread_mutex_unlock(&g_lock);
}

int progress_review_enabled(osint_request *r) {
  if (!r) return 0;
  pthread_mutex_lock(&g_lock);
  int on = r->review_enabled;
  pthread_mutex_unlock(&g_lock);
  return on;
}

/* confirmed_entities = the kept list (caller holds g_lock). The field was
 * always [] — the JS never filled it; this is what OSINTsaas meant it for. */
static void set_confirmed_locked(osint_request *r, const cJSON *keep) {
  for (int i = 0; i < r->confirmed_entities.n; i++) {
    free(r->confirmed_entities.p[i].value); free(r->confirmed_entities.p[i].type);
  }
  r->confirmed_entities.n = 0;
  const cJSON *e;
  cJSON_ArrayForEach(e, keep) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(e, "value");
    const cJSON *t = cJSON_GetObjectItemCaseSensitive(e, "type");
    if (!cJSON_IsString(v)) continue;
    if (!vec_reserve((void **)&r->confirmed_entities.p, &r->confirmed_entities.cap,
                     r->confirmed_entities.n + 1, sizeof(entity_t))) break;
    entity_t *c = &r->confirmed_entities.p[r->confirmed_entities.n++];
    c->value = dup_s(v->valuestring);
    c->type = dup_s(cJSON_IsString(t) ? t->valuestring : "");
  }
}

int progress_review_wait(osint_request *r, int round, const char *pending_json,
                         int timeout_sec, char **keep_json) {
  if (keep_json) *keep_json = NULL;
  if (!r) return PROGRESS_REVIEW_TIMEOUT;
  cJSON *pending = pending_json ? cJSON_Parse(pending_json) : NULL;
  if (!cJSON_IsArray(pending)) { cJSON_Delete(pending); return PROGRESS_REVIEW_TIMEOUT; }
  if (timeout_sec < 1) timeout_sec = 1;

  progress_set_phase(r, "awaiting_review", -1);
  pthread_mutex_lock(&g_lock);
  cJSON_Delete(r->review_pending);
  r->review_pending = pending;
  cJSON_Delete(r->review_keep);
  r->review_keep = NULL;
  r->review_round = round;
  r->review_action = 0;
  r->review_deadline_ms = jo_wall_ms() + (long long)timeout_sec * 1000;
  r->awaiting_user_action = 1;
  touch_locked(r);

  /* The wait is on CLOCK_REALTIME (pthread_cond_timedwait's default), the
   * same clock as the deadline the snapshot shows. */
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  ts.tv_sec += timeout_sec;
  int rc = 0;
  while (!r->review_action && rc != ETIMEDOUT)
    rc = pthread_cond_timedwait(&r->review_cv, &g_lock, &ts);
  int action = r->review_action ? r->review_action : PROGRESS_REVIEW_TIMEOUT;
  if (action == PROGRESS_REVIEW_CONTINUE && keep_json && r->review_keep)
    *keep_json = cJSON_PrintUnformatted(r->review_keep);
  r->awaiting_user_action = 0;
  r->review_deadline_ms = 0;
  cJSON_Delete(r->review_pending);
  r->review_pending = NULL;
  touch_locked(r);
  pthread_mutex_unlock(&g_lock);
  return action;
}

/* Is (value,type) in arr? Case-insensitive on the value, exact on the type
 * when the caller gave one — the same identity all_entities dedups on. */
static int ent_in(const cJSON *arr, const char *value, const char *type) {
  const cJSON *e;
  cJSON_ArrayForEach(e, arr) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(e, "value");
    const cJSON *t = cJSON_GetObjectItemCaseSensitive(e, "type");
    if (!cJSON_IsString(v) || strcasecmp(v->valuestring, value) != 0) continue;
    if (cJSON_IsString(t) && t->valuestring[0] && type && strcmp(t->valuestring, type) != 0)
      continue;
    return 1;
  }
  return 0;
}

int progress_review_submit(const char *request_id, const char *tenant_id,
                           const char *body, char **out) {
  if (out) *out = NULL;
  if (!request_id || !tenant_id || !*tenant_id) return 404;
  cJSON *b = body ? cJSON_Parse(body) : NULL;
  const cJSON *a = b ? cJSON_GetObjectItemCaseSensitive(b, "action") : NULL;
  int action = 0;
  if (cJSON_IsString(a)) {
    if (!strcmp(a->valuestring, "continue")) action = PROGRESS_REVIEW_CONTINUE;
    else if (!strcmp(a->valuestring, "finish")) action = PROGRESS_REVIEW_FINISH;
    else if (!strcmp(a->valuestring, "cancel")) action = PROGRESS_REVIEW_CANCEL;
  }
  const cJSON *only = b ? cJSON_GetObjectItemCaseSensitive(b, "entities") : NULL;
  const cJSON *skip = b ? cJSON_GetObjectItemCaseSensitive(b, "skip") : NULL;
  if (!action || (only && !cJSON_IsArray(only)) || (skip && !cJSON_IsArray(skip))) {
    cJSON_Delete(b);
    return 400;
  }

  pthread_mutex_lock(&g_lock);
  osint_request *r = find_locked(request_id);
  if (!r || !r->tenant_id || strcmp(r->tenant_id, tenant_id) != 0) {
    pthread_mutex_unlock(&g_lock);
    cJSON_Delete(b);
    return 404;
  }
  if (!r->awaiting_user_action || !r->review_pending || r->review_action) {
    char ph[64];
    snprintf(ph, sizeof ph, "%s", r->phase ? r->phase : "");
    pthread_mutex_unlock(&g_lock);
    cJSON_Delete(b);
    if (out) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddStringToObject(o, "error", "not_awaiting_review");
      cJSON_AddStringToObject(o, "phase", ph);
      *out = cJSON_PrintUnformatted(o);
      cJSON_Delete(o);
    }
    return 409;
  }
  cJSON *keep = cJSON_CreateArray();
  int proposed = 0, kept = 0;
  const cJSON *e;
  cJSON_ArrayForEach(e, r->review_pending) {
    proposed++;
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(e, "value");
    const cJSON *t = cJSON_GetObjectItemCaseSensitive(e, "type");
    const char *vs = cJSON_IsString(v) ? v->valuestring : "";
    const char *ts = cJSON_IsString(t) ? t->valuestring : "";
    if (action != PROGRESS_REVIEW_CONTINUE) continue;
    if (only && !ent_in(only, vs, ts)) continue;
    if (skip && ent_in(skip, vs, ts)) continue;
    cJSON *k = cJSON_CreateObject();
    cJSON_AddStringToObject(k, "value", vs);
    cJSON_AddStringToObject(k, "type", ts);
    cJSON_AddItemToArray(keep, k);
    kept++;
  }
  r->review_action = action;
  if (action == PROGRESS_REVIEW_CONTINUE) {
    set_confirmed_locked(r, keep);
    r->review_keep = keep;
    keep = NULL;
  }
  long round = r->review_round;
  touch_locked(r);
  pthread_cond_broadcast(&r->review_cv);
  pthread_mutex_unlock(&g_lock);
  cJSON_Delete(keep);
  cJSON_Delete(b);
  if (out) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "success", 1);
    cJSON_AddStringToObject(o, "request_id", request_id);
    cJSON_AddStringToObject(o, "action", action == PROGRESS_REVIEW_CONTINUE ? "continue"
                            : action == PROGRESS_REVIEW_FINISH ? "finish" : "cancel");
    cJSON_AddNumberToObject(o, "round", (double)round);
    cJSON_AddNumberToObject(o, "entities_proposed", proposed);
    cJSON_AddNumberToObject(o, "entities_kept", kept);
    *out = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
  }
  return 200;
}
