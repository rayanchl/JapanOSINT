/* core/pipeline.c — faithful port of server/src/osint/pipeline.js. */
#include "pipeline.h"
#include "prompts.h"
#include "progress.h"
#include "osint_dispatch.h"
#include "service_vec.h"
#include "route_types.h"
#include "source_card.h"
#include "prompt_rank.h"
#include "fewshot.h"
#include "llmcache.h"
#include "intel.h"
#include "entitystore.h"
#include "thresholds.h"       /* the graph writers' priors */
#include "../source.h"
#include "../third_party/cJSON.h"
#include "../third_party/sqlite3.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>          /* strcasecmp */
#include <ctype.h>
#include <time.h>
#include <pthread.h>
#include "lib/joenv.h"
#include "../lib/joclock.h"
#include "intel_attr.h"   /* a workspace's search-derived shared rows are its own */

/* first balanced {...} → cJSON (== JS extractJson). */
static cJSON *extract_json(const char *raw) {
  if (!raw) return NULL;
  const char *s = strchr(raw, '{');
  if (!s) return NULL;
  int depth = 0;
  for (const char *p = s; *p; p++) {
    if (*p == '{') depth++;
    else if (*p == '}') {
      if (--depth == 0) {
        char *sub = strndup(s, (size_t)(p - s + 1));
        cJSON *j = sub ? cJSON_Parse(sub) : NULL;
        free(sub);
        return j;
      }
    }
  }
  return NULL;
}

/* How long a pipeline LLM call may take. It was three hardcoded 60000s, which
 * is a fine budget for a GPU-offloaded llama-server and far too short for a
 * CPU-only one: prompt-eval of the ~18k-token analysis request runs about 100 s
 * at 190 tok/s, so every analysis timed out — and, before the status split in
 * llm.c, reported itself as "llama-server is not running". Env-overridable so
 * the operator can match it to their host without a rebuild. The default is
 * 10 minutes: a model that does not fit the GPU reads the ~26k-token analysis
 * prompt in about a minute and then writes up to 2048 tokens at ~6 tok/s. */
static int llm_timeout_ms(void) {
  return jo_env_int_strict("JO_LLM_TIMEOUT_MS", 600000, 1, INT_MAX);
}

/* A bounded, single-line, printable excerpt of whatever the model DID say, for
 * the `detail` of an "llm_unusable_output" stage error. Without it that verdict
 * is unactionable — "the model returned something we could not parse" and not
 * one byte of what that something was. Newlines and control bytes are folded to
 * spaces so the excerpt cannot break the JSON line it lands in, and it is hard
 * limited so a model that emits 2 KB of dot-spam (the degenerate-reasoning bug
 * this codebase has already seen once) cannot flood the progress record.
 * Writes into `out` and returns it. */
#define LLM_EXCERPT_MAX 160
static char *llm_excerpt(char *out, size_t n, const char *raw) {
  if (!out || n == 0) return out;
  if (!raw) { snprintf(out, n, "(no output)"); return out; }
  while (*raw && isspace((unsigned char)*raw)) raw++;
  size_t w = 0;
  for (; raw[w] && w + 1 < n; w++) {
    unsigned char ch = (unsigned char)raw[w];
    out[w] = (ch < 0x20 || ch == 0x7f) ? ' ' : (char)ch;
  }
  out[w] = '\0';
  if (w == 0) snprintf(out, n, "(empty output)");
  else if (raw[w]) snprintf(out + (w > 3 ? w - 3 : 0),
                            n - (w > 3 ? w - 3 : 0), "...");
  return out;
}

/* One place that turns "this LLM call did not give us what we needed" into a
 * stage error on the progress record, so the analysis call, every follow-up
 * round and the synthesis all report the SAME codes in the SAME shape. Returns
 * 1 when the call was usable (nothing recorded), 0 when it was not.
 *
 * `parsed_ok` is the caller's verdict on the CONTENT (did the JSON we needed
 * come out of it), separate from `st`, the transport's verdict. Both matter and
 * they want different fixes: llm_unreachable is "start llama-server",
 * llm_unusable_output is "this model cannot hold the schema". */
static int note_llm_stage(osint_request *rp, const char *stage,
                          const char *base_url, llm_status st, long http,
                          const char *raw, int parsed_ok) {
  char detail[384];
  if (st != LLM_OK) {
    /* Queue time and HTTP time, separately: "ran out its budget" after 200 s
     * in the queue and 2 s on the wire is a contention problem, not a slow
     * model, and the two used to be one number. */
    long qms = 0, hms = 0;
    llm_last_call_timing(&qms, &hms);
    if (st == LLM_ERR_QUEUE_TIMEOUT || st == LLM_ERR_QUEUE_FULL)
      snprintf(detail, sizeof detail,
               "%s was never asked: %s (waited %ld ms) — other LLM jobs on "
               "this server were ahead of it; fewer concurrent searches, a "
               "second --parallel slot or JO_LLM_QUEUE_MAX/"
               "JO_LLM_QUEUE_WAIT_FACTOR are the levers, not the model",
               base_url ? base_url : "(unset)",
               st == LLM_ERR_QUEUE_FULL ? "its queue was full"
                                        : "its queue deadline passed",
               qms);
    else if (st == LLM_ERR_HTTP)
      snprintf(detail, sizeof detail,
               "llama-server at %s answered HTTP %ld for this stage — if it is "
               "%d, the prompt did not fit the server's --ctx-size; the server "
               "log names the token counts and the pipeline logs the prompt's "
               "byte size",
               base_url ? base_url : "(unset)", http, 400);
    else if (st == LLM_ERR_TIMEOUT)
      snprintf(detail, sizeof detail,
               "the call to %s ran out its %d ms budget "
               "(JO_LLM_TIMEOUT_MS) after %ld ms in HTTP (%ld ms queued "
               "before it) — llama-server is reachable but did not "
               "finish in time; a CPU-only host needs far longer than a "
               "GPU-offloaded one for a prompt this size",
               base_url ? base_url : "(unset)", llm_timeout_ms(), hms, qms);
    else if (st == LLM_ERR_UNREACHABLE)
      snprintf(detail, sizeof detail,
               "no LLM reachable at %s (LLM_BASE_URL) — llama-server is not "
               "running or is not listening there (%ld ms queued, %ld ms "
               "HTTP)", base_url ? base_url : "(unset)", qms, hms);
    else if (st == LLM_ERR_BAD_REQUEST)
      /* Ours, not the model host's — the prompt could not even be built into a
       * request. Saying "llama-server returned no content" here would send an
       * operator to restart a service that was never asked anything. */
      snprintf(detail, sizeof detail,
               "the request for this stage could not be built, so %s was never "
               "asked (prompt assembly failed — out of memory, or an unusable "
               "prompt)", base_url ? base_url : "(unset)");
    else
      snprintf(detail, sizeof detail,
               "llama-server at %s answered but returned no usable content",
               base_url ? base_url : "(unset)");
    progress_stage_error(rp, stage, llm_status_code(st), detail);
    return 0;
  }
  if (!parsed_ok) {
    char ex[LLM_EXCERPT_MAX];
    snprintf(detail, sizeof detail,
             "the model at %s replied, but nothing usable for this stage could "
             "be read out of the reply; it said: %s",
             base_url ? base_url : "(unset)", llm_excerpt(ex, sizeof ex, raw));
    progress_stage_error(rp, stage, "llm_unusable_output", detail);
    return 0;
  }
  return 1;
}

/* Wrap a flat few-shot prompt as a one-message chat array for llm_chat. The
 * analysis/phase-2 prompts run through /v1/chat/completions (not raw
 * /completion) so the served model's chat template + --reasoning-format apply
 * (the main model is a Qwen3 reasoning model: launch.sh defaults to
 * Qwen3.8-27B, models/.choice-main may select Qwen3.5-9B): its reasoning
 * lands in its own field instead of being crammed into the grammar-masked
 * JSON (the degenerate-reasoning failure). cJSON escapes
 * the prompt body. Caller frees; NULL on OOM. */
static char *prompt_to_messages(const char *prompt) {
  cJSON *arr = cJSON_CreateArray();
  if (!arr) return NULL;
  cJSON *msg = cJSON_CreateObject();
  if (!msg) { cJSON_Delete(arr); return NULL; }
  cJSON_AddStringToObject(msg, "role", "user");
  cJSON_AddStringToObject(msg, "content", prompt ? prompt : "");
  cJSON_AddItemToArray(arr, msg);
  char *s = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  return s;
}

static char *lower_dup(const char *s) {
  if (!s) return strdup("");
  char *o = strdup(s);
  for (char *p = o; *p; p++) *p = (char)tolower((unsigned char)*p);
  return o;
}

/* executed-combo set (handlerKey|entityLower) — small dynamic string set. */
typedef struct { char **k; int n, cap; } strset;
static int strset_has(strset *s, const char *k) {
  for (int i = 0; i < s->n; i++) if (!strcmp(s->k[i], k)) return 1;
  return 0;
}
static void strset_add(strset *s, const char *k) {
  if (strset_has(s, k)) return;
  if (s->n == s->cap) {
    int nc = s->cap ? s->cap * 2 : 32;
    char **nk = realloc(s->k, sizeof(char *) * (size_t)nc);
    if (!nk) { fprintf(stderr, "[pipeline] strset: out of memory\n"); return; }
    s->k = nk; s->cap = nc;
  }
  char *d = strdup(k);
  if (!d) { fprintf(stderr, "[pipeline] strset: out of memory\n"); return; }
  s->k[s->n++] = d;
}
static void strset_free(strset *s) {
  for (int i = 0; i < s->n; i++) free(s->k[i]);
  free(s->k);
}

typedef struct { char *service, *entity, *type; } task_t;
typedef struct { task_t *t; int n, cap; } tasklist;
static void task_push(tasklist *tl, const char *svc, const char *ent,
                      const char *ty) {
  if (tl->n == tl->cap) {
    int nc = tl->cap ? tl->cap * 2 : 16;
    task_t *nt = realloc(tl->t, sizeof(task_t) * (size_t)nc);
    if (!nt) {          /* the task is lost: say so rather than crash */
      fprintf(stderr, "[pipeline] out of memory: task %s(%s) not queued\n",
              svc ? svc : "", ent ? ent : "");
      return;
    }
    tl->t = nt; tl->cap = nc;
  }
  tl->t[tl->n].service = strdup(svc);
  tl->t[tl->n].entity  = strdup(ent);
  tl->t[tl->n].type    = strdup(ty ? ty : "unknown");
  tl->n++;
}
static void tasklist_free(tasklist *tl) {
  for (int i = 0; i < tl->n; i++) {
    free(tl->t[i].service); free(tl->t[i].entity); free(tl->t[i].type);
  }
  free(tl->t);
}

/* addTask: canon + handlerKey|entityLower dedup (== JS addTask). */
static void add_task(tasklist *tl, strset *exec, const char *svc,
                     const char *entity, const char *type) {
  if (!svc || !entity || !*entity) return;
  char canon[64];
  if (!osint_canon(svc, canon, sizeof canon)) return;
  char hk[64]; osint_handler_key(canon, hk, sizeof hk);
  char *el = lower_dup(entity);
  size_t kl = strlen(hk) + strlen(el) + 2;
  char *key = malloc(kl);
  snprintf(key, kl, "%s|%s", hk, el);
  free(el);
  if (!strset_has(exec, key)) {
    strset_add(exec, key);
    task_push(tl, canon, entity, type);
  }
  free(key);
}

/* ── entity review between rounds (opt-in; progress.h) ──────────────────
 *
 * The round's proposed tasks are shown as ENTITIES — each with the services
 * it would go to and who discovered it — and the run waits for its owner.
 * Returns the PROGRESS_REVIEW_* action; on CONTINUE `tl` is narrowed in place
 * to the tasks whose entity was kept (a timeout keeps them all). A run whose
 * owner did not opt in never calls this. */
static int review_timeout_sec(void) {
  return jo_env_int("JO_SEARCH_REVIEW_TIMEOUT_SEC", 900, 5, 86400);
}

static int review_round(osint_request *rp, int round, tasklist *tl,
                        const cJSON *discovered, int *kept_out) {
  cJSON *pending = cJSON_CreateArray();
  for (int i = 0; i < tl->n; i++) {
    task_t *t = &tl->t[i];
    cJSON *row = NULL, *e;
    cJSON_ArrayForEach(e, pending) {
      cJSON *v = cJSON_GetObjectItem(e, "value"), *ty = cJSON_GetObjectItem(e, "type");
      if (!strcasecmp(v->valuestring, t->entity) && !strcmp(ty->valuestring, t->type)) {
        row = e; break;
      }
    }
    if (!row) {
      row = cJSON_CreateObject();
      cJSON_AddStringToObject(row, "value", t->entity);
      cJSON_AddStringToObject(row, "type", t->type);
      const char *by = "";
      const cJSON *d;
      cJSON_ArrayForEach(d, discovered) {
        cJSON *dv = cJSON_GetObjectItem(d, "value");
        if (cJSON_IsString(dv) && !strcasecmp(dv->valuestring, t->entity)) {
          cJSON *db = cJSON_GetObjectItem(d, "discovered_by");
          if (cJSON_IsString(db)) by = db->valuestring;
          break;
        }
      }
      cJSON_AddStringToObject(row, "discovered_by", by);
      cJSON_AddArrayToObject(row, "services");
      cJSON_AddItemToArray(pending, row);
    }
    cJSON_AddItemToArray(cJSON_GetObjectItem(row, "services"),
                         cJSON_CreateString(t->service));
  }
  int proposed = cJSON_GetArraySize(pending);
  char *pj = cJSON_PrintUnformatted(pending);
  cJSON_Delete(pending);
  char *keep_json = NULL;
  int action = progress_review_wait(rp, round, pj, review_timeout_sec(), &keep_json);
  free(pj);

  char stage[32], d[300];
  snprintf(stage, sizeof stage, "review_round_%d", round);
  *kept_out = proposed;
  if (action == PROGRESS_REVIEW_CONTINUE) {
    cJSON *keep = keep_json ? cJSON_Parse(keep_json) : NULL;
    tasklist nt = {0};
    for (int i = 0; i < tl->n; i++) {
      task_t *t = &tl->t[i];
      int in = 0;
      const cJSON *k;
      cJSON_ArrayForEach(k, keep) {
        cJSON *v = cJSON_GetObjectItem(k, "value"), *ty = cJSON_GetObjectItem(k, "type");
        if (cJSON_IsString(v) && cJSON_IsString(ty) &&
            !strcasecmp(v->valuestring, t->entity) && !strcmp(ty->valuestring, t->type)) {
          in = 1; break;
        }
      }
      if (in) task_push(&nt, t->service, t->entity, t->type);
    }
    *kept_out = cJSON_GetArraySize(keep);
    cJSON_Delete(keep);
    tasklist_free(tl);
    *tl = nt;
    snprintf(d, sizeof d, "the owner reviewed this round's %d proposed entit%s "
             "and kept %d; %d task(s) dispatched", proposed,
             proposed == 1 ? "y" : "ies", *kept_out, tl->n);
    progress_stage_note(rp, stage, "review_continue", d);
  } else if (action == PROGRESS_REVIEW_FINISH) {
    snprintf(d, sizeof d, "the owner ended the investigation at the review of "
             "round %d: its %d proposed entit%s were not dispatched", round,
             proposed, proposed == 1 ? "y" : "ies");
    progress_stage_note(rp, stage, "review_finish", d);
  } else if (action == PROGRESS_REVIEW_CANCEL) {
    snprintf(d, sizeof d, "the owner cancelled the run at the review of round "
             "%d: nothing further was dispatched and no synthesis was asked "
             "for", round);
    progress_stage_note(rp, stage, "review_cancel", d);
  } else {
    snprintf(d, sizeof d, "no review answer within %d s: the round's %d "
             "proposed entit%s were dispatched as without a review",
             review_timeout_sec(), proposed, proposed == 1 ? "y" : "ies");
    progress_stage_note(rp, stage, "review_timed_out", d);
  }
  free(keep_json);
  return action;
}

/* assignServices = unique task service names → progress. */
static void assign_services(osint_request *rp, tasklist *tl) {
  const char **names = malloc(sizeof(char *) * (tl->n ? tl->n : 1));
  int nn = 0;
  for (int i = 0; i < tl->n; i++) {
    int dup = 0;
    for (int j = 0; j < nn; j++) if (!strcmp(names[j], tl->t[i].service)) { dup = 1; break; }
    if (!dup) names[nn++] = tl->t[i].service;
  }
  progress_assign_services(rp, names, nn);
  free(names);
}

/* runTasks: dispatch each (persisting LIVE via the per-worker sink), collect
 * into per-task slots, update progress.
 *
 * WHY THIS IS NO LONGER SEQUENTIAL. It was, and the comment here used to say
 * "faithful" — meaning faithful to the Node original's serial loop. Every task
 * is a network round trip to a different provider, so an investigation touching
 * 15 services paid the SUM of 15 latencies for work that shares no state. On a
 * fleet where single services routinely take 5-30 s that is minutes of wall
 * clock per query, which is the difference between an investigation tool and a
 * batch job. Fidelity to a JS loop is not worth that; the observable contract
 * (which services ran, in what order they appear in `results`) is preserved.
 *
 * WHAT IS PRESERVED. Results are written into PREALLOCATED PER-TASK SLOTS and
 * appended to `results` in task order after the join, so the array is
 * byte-identical to the serial version regardless of completion order. That
 * matters beyond tidiness: `results` is serialised straight into the Phase-2
 * prompt, so a completion-order array would make the same query produce
 * different follow-up rounds run to run.
 *
 * WHAT EACH WORKER MUST OWN. Three things are NOT shareable across threads and
 * each worker therefore builds its own:
 *   - db_handle. A sqlite transaction belongs to a connection, and core/intel.c
 *     wraps every emit in BEGIN/COMMIT; sharing one handle would interleave
 *     transactions so one worker's ROLLBACK could discard another's rows.
 *   - intel_sink. It closes over that db_handle, so it has to be per-worker
 *     too (same source_id/tenant, so the persisted rows are identical).
 *   - http_client + llm_client. http_client carries a CURLSH share handle with
 *     no CURLSHOPT_LOCKFUNC installed and a host_log array that log_host()
 *     reallocs unlocked — sharing one across threads corrupts both. Note
 *     osint_dispatch() already makes its own http_client per call for the
 *     source itself; this is for ctx->llm, which it does not.
 * progress_service_status is safe to call concurrently (core/progress.c is
 * mutex-guarded so httpd's SSE reader can poll while the worker writes).
 *
 * JO_OSINT_FANOUT=1 restores the exact serial behaviour. */

typedef struct {
  task_t *t;
  cJSON  *slot;          /* this task's result object, appended in order later */
} disp_job;

typedef struct {
  disp_job       *jobs;
  int             n;
  int             next;            /* next unclaimed job index */
  pthread_mutex_t mu;
  osint_request  *rp;
  const char     *tenant;          /* the run's owner workspace ("" = none) */
} disp_pool;

/* Builds one task's result object. Runs on a worker; touches only `job`,
 * `rp` (thread-safe) and the resources passed in, all worker-owned. */
/* The run view's status for one finished dispatch. A service that ANSWERED
 * with nothing for this entity ("no_data") is "empty", not "failed": the
 * screen used to draw "Konan University's repository holds no thesis by this
 * name" in the same red as "the host is down", so a person search with no
 * academic footprint read as a wall of broken collectors. "gated" is a
 * service that needs a credential and made no request. "failed" is kept for
 * what really failed: service_error, fetch_failed and anything else the
 * dispatcher names. */
static const char *pipeline_service_status(const osint_result *r) {
  if (r->success) return "completed";
  if (r->run_rc < 0) return "failed";          /* the run itself failed */
  /* From the judged outcome first (core/result_judge.h), so every spelling
   * of "answered, nothing matched" (no_data, not_found, says_not_found,
   * declared_empty) is empty and every spelling of "no key" (needs_credential,
   * no_api_key, not_configured) is gated — not_found and no_api_key used to
   * fall through to "failed". */
  if (r->outcome && !strcmp(r->outcome, "empty")) return "empty";
  if (!strcmp(r->outcome_why, "not_configured")) return "gated";
  if (r->error && (!strcmp(r->error, "no_data") || !strcmp(r->error, "not_found")))
    return "empty";
  if (r->error && (!strcmp(r->error, "needs_credential") ||
                   !strcmp(r->error, "no_api_key") ||
                   !strcmp(r->error, "not_configured")))
    return "gated";
  return "failed";
}

static void dispatch_one(disp_pool *p, disp_job *job, db_handle *db,
                         llm_client *llm, intel_sink *sink) {
  task_t *t = job->t;
  char msg[256];
  snprintf(msg, sizeof msg, "querying %s", t->entity);
  progress_service_status(p->rp, t->service, "running", msg, -1, t->entity);

  osint_result r;
  /* On behalf of the run's owner workspace, so a pivot resolves its key_env
   * from that workspace's saved key before the environment (the owner's
   * decision of 2026-11-12; core/osint_dispatch.h). An ownerless run is
   * exactly osint_dispatch(). The scope lets the dispatcher and a platform
   * family's fan-out name the source being queried on this row (progress.h). */
  progress_scope_bind(p->rp, t->service);
  osint_dispatch_tenant(db, llm, t->service, t->entity, t->type, sink, &r,
                        p->tenant);
  progress_scope_bind(NULL, NULL);

  cJSON *sr = cJSON_CreateObject();
  /* `name` is what actually RAN. When the dispatcher resolved a name the
   * registry does not have (a retired or misspelled service) onto a registered
   * one, the name asked for rides alongside as `resolved_from` — an answer
   * attributed to a service that was never run is a confident wrong
   * attribution even when the guess was right. One key, set once: a second
   * cJSON_AddStringToObject with the same name would emit a DUPLICATE key,
   * which is the defect class that broke the iOS build twice. */
  cJSON_AddStringToObject(sr, "name", r.resolved_from ? r.service : t->service);
  if (r.resolved_from)
    cJSON_AddStringToObject(sr, "resolved_from", r.resolved_from);
  /* Only when the match was by meaning rather than spelling: a weaker kind
   * of evidence, so it is named (core/osint_dispatch.h). */
  if (r.resolved_from && r.resolver)
    cJSON_AddStringToObject(sr, "resolver", r.resolver);
  cJSON_AddStringToObject(sr, "entity", t->entity);
  /* The type the pivot was asked for — what the graph needs to name the
   * entity a finding is about (record_findings_graph). */
  cJSON_AddStringToObject(sr, "entity_type", t->type ? t->type : "unknown");
  cJSON_AddBoolToObject(sr, "success", r.success);
  /* No "confidence" (2026-12-13): it was the constant success ? 70 : 0. The
   * answer's weight is `outcome` and provenance.is_evidence below. */
  /* data | empty | not_obtained, and why (core/result_judge.h). `success`
   * stays — every client reads it — and now means outcome == data. */
  cJSON_AddStringToObject(sr, "outcome", r.outcome ? r.outcome : "not_obtained");
  if (r.outcome_why[0]) cJSON_AddStringToObject(sr, "outcome_why", r.outcome_why);
  /* How this answer was obtained, from where, with what status, when, and
   * whether it is evidence (osint_provenance_json). */
  cJSON_AddItemToObject(sr, "provenance", osint_provenance_json(&r));
  if (r.data) {
    cJSON *d = cJSON_Parse(r.data);              /* keep structure if JSON */
    cJSON_AddItemToObject(sr, "data", d ? d : cJSON_CreateString(r.data));
  } else cJSON_AddItemToObject(sr, "data", cJSON_CreateNull());
  /* Every record the service emitted is inside data.records; carry the count
   * up here too so a client can see at a glance that nothing was dropped. */
  cJSON_AddNumberToObject(sr, "record_count", r.records);
  /* Rule 4d, in-band: the records are kept, and the reader (model or human)
   * is told they look like an unfiltered collection. Absent in the ordinary
   * case and always without an embedding server (core/relevance.h). */
  if (r.relevance) {
    cJSON *rv = cJSON_Parse(r.relevance);
    if (rv) cJSON_AddItemToObject(sr, "relevance", rv);
  }
  cJSON_AddItemToObject(sr, "error",
    r.error ? cJSON_CreateString(r.error) : cJSON_CreateNull());
  /* underlying sources the service hit (provider/endpoint/corpus-source) */
  cJSON *sj = r.sources_json ? cJSON_Parse(r.sources_json) : NULL;
  cJSON_AddItemToObject(sr, "sources", sj ? sj : cJSON_CreateArray());
  job->slot = sr;

  if (!osint_is_implemented(t->service))
    progress_service_status(p->rp, t->service, "skipped", "not_implemented",
                            0, t->entity);
  else
    progress_service_status(p->rp, t->service, pipeline_service_status(&r),
                            r.error ? r.error : "done",
                            r.success ? r.records : 0, t->entity);
  osint_result_free(&r);
}

static void *dispatch_worker(void *arg) {
  disp_pool *p = (disp_pool *)arg;
  db_handle own = {0};
  if (db_attach(&own, NULL) != 0) return NULL;   /* jobs fall to other workers */
  db_set_busy_ms(own.h, 30000);
  /* Every shared ('legacy') row this connection stores is attributed to the
   * run's workspace, so the search routes show it to that workspace and not
   * to every other one (core/intel_attr.h). Dies with the connection. FAILS
   * CLOSED: a worker that cannot attribute stores nothing (its jobs fall to
   * the other workers, or to the run's own bound connection), since an
   * unattributed search row would be shown to every workspace. */
  if (intel_attr_bind(&own, p->tenant) < 0) {
    fprintf(stderr, "[pipeline] dispatch worker: attribution could not be "
                    "bound; this worker takes no job\n");
    db_close(&own);
    return NULL;
  }
  http_client *http = http_client_new();
  llm_client llm; llm_init(&llm, http);
  intel_sink sink = intel_sink_make(&own, "osint-search", "legacy");

  for (;;) {
    pthread_mutex_lock(&p->mu);
    int i = (p->next < p->n) ? p->next++ : -1;
    pthread_mutex_unlock(&p->mu);
    if (i < 0) break;
    dispatch_one(p, &p->jobs[i], &own, &llm, &sink);
  }

  intel_sink_free(&sink);
  http_client_free(http);
  db_close(&own);
  return NULL;
}

/* An LLM prompt is the ONE place in this pipeline that physically cannot take
 * every record a service returned — context is finite. The exhaustive-use rule
 * (docs/SOURCE_EXHAUSTIVENESS.md) does not say "never bound"; it says a bound
 * must be the consumer's, explicit, and visible. So the stored result and
 * /api/search/results keep every record, and the prompt gets a labelled view —
 * `records` trimmed to JO_PROMPT_RECORDS_PER_SERVICE (default 8) with
 * `records_shown`, `record_count` and `prompt_truncated` stated in-band, so the
 * model knows what it is not being shown instead of assuming it saw it all. */
static int prompt_records_per_service(void) {
  return jo_env_int_strict("JO_PROMPT_RECORDS_PER_SERVICE", 8, 1, INT_MAX);
}

/* WHICH records fill the bound: the first ones (positional, the upstream's
 * order) unless `pr` is a live ranker (core/prompt_rank.h), in which case the
 * ones most similar to the query — and the view says which rule chose them.
 * `pr` NULL is the positional path byte for byte. */
static cJSON *results_view_tree(const cJSON *results, prompt_rank *pr, int keep) {
  cJSON *svcs = cJSON_Duplicate(results, 1);
  cJSON *svc;
  cJSON_ArrayForEach(svc, svcs) {
    cJSON *data = cJSON_GetObjectItem(svc, "data");
    cJSON *recs = data ? cJSON_GetObjectItem(data, "records") : NULL;
    if (!recs || !cJSON_IsArray(recs)) continue;
    int total = cJSON_GetArraySize(recs);
    cJSON_AddNumberToObject(data, "records_shown", total > keep ? keep : total);
    if (total > keep) {
      int ranked = 0;
      int by_sim = keep > 0 ? prompt_rank_select(pr, recs, keep, &ranked) : 0;
      for (int i = cJSON_GetArraySize(recs) - 1; i >= keep; i--)
        cJSON_DeleteItemFromArray(recs, i);
      cJSON_AddBoolToObject(data, "prompt_truncated", 1);
      if (by_sim) {
        cJSON_AddStringToObject(data, "records_selected_by", "similarity_to_query");
        cJSON_AddNumberToObject(data, "records_ranked", ranked);
        cJSON_AddStringToObject(data, "prompt_truncated_note",
          ranked < total
            ? "the records shown are the most similar to the query among the "
              "first records_ranked, best first; ALL record_count records were "
              "fetched, stored and are served by /api/search/results"
            : "the records shown are the most similar to the query, best "
              "first; ALL record_count records were fetched, stored and are "
              "served by /api/search/results");
      } else
        cJSON_AddStringToObject(data, "prompt_truncated_note",
          keep == 0
            ? "no records are shown here, for lack of room in the prompt; ALL "
              "record_count records were fetched, stored and are served by "
              "/api/search/results"
            : "only the first records are shown here; ALL record_count records "
              "were fetched, stored and are served by /api/search/results");
    }
  }
  return svcs;
}

/* What results_view_for_prompt() had to give up to fit, for the stage note. */
typedef struct {
  int keep;          /* records per service actually shown */
  int keep_wanted;   /* JO_PROMPT_RECORDS_PER_SERVICE */
  int omitted;       /* services left out of the view entirely */
  int services;      /* services in the results */
  size_t bytes, max_bytes;
} view_fit;

/* The per-service bound alone does not bound the VIEW: every follow-up round
 * adds services, and 8 records of each grew past the server's context by round
 * 2 — the round's menu was squeezed to its 2,048-byte floor, the prompt still
 * did not fit, and llama-server answered 400 for the round and for the
 * synthesis (seen 2026-12-09). So with a measured `max_bytes` the view is
 * fitted to it, giving up in this order, each step stated in-band:
 *   1. fewer records per service (8, 4, 2, 1);
 *   2. no records, only each service's own counts and status;
 *   3. services left out, the latest first, with how many were left out.
 * max_bytes 0 = unknown context: the per-service bound only, as before. */
static char *results_view_for_prompt(const cJSON *results, prompt_rank *pr,
                                     size_t max_bytes, view_fit *fit) {
  view_fit lf;
  if (!fit) fit = &lf;
  memset(fit, 0, sizeof *fit);
  fit->keep_wanted = prompt_records_per_service();
  fit->services = cJSON_GetArraySize(results);
  fit->max_bytes = max_bytes;
  char *out = NULL;
  for (int keep = fit->keep_wanted;; keep = keep > 1 ? keep / 2 : 0) {
    cJSON *wrap = cJSON_CreateObject();
    cJSON *svcs = results_view_tree(results, pr, keep);
    cJSON_AddItemToObject(wrap, "services", svcs);
    int omitted = 0;
    for (;;) {
      if (omitted) {
        cJSON_DeleteItemFromObject(wrap, "services_not_shown");
        cJSON_DeleteItemFromObject(wrap, "services_not_shown_note");
        cJSON_AddNumberToObject(wrap, "services_not_shown", omitted);
        cJSON_AddStringToObject(wrap, "services_not_shown_note",
          "the prompt has no room for every service that ran: the most recent "
          "ones are left out of this view; ALL their records were fetched, "
          "stored and are served by /api/search/results");
      }
      free(out);
      out = cJSON_PrintUnformatted(wrap);
      if (!out || max_bytes == 0 || strlen(out) <= max_bytes) break;
      if (keep > 0) break;                       /* shrink records first */
      int n = cJSON_GetArraySize(svcs);
      if (n == 0) break;                         /* nothing left to give up */
      cJSON_DeleteItemFromArray(svcs, n - 1);
      omitted++;
    }
    cJSON_Delete(wrap);
    fit->keep = keep;
    fit->omitted = omitted;
    if (!out || max_bytes == 0 || strlen(out) <= max_bytes || keep == 0) break;
  }
  fit->bytes = out ? strlen(out) : 0;
  return out;
}

/* A stage note when the view had to give up more than the per-service bound. */
static void note_view_fit(osint_request *rp, const char *stage,
                          const view_fit *f) {
  if (f->keep >= f->keep_wanted && !f->omitted) return;
  char d[400];
  snprintf(d, sizeof d,
    "the gathered results did not fit the model's context (%zu-byte budget): "
    "the prompt shows %d record%s per service instead of %d%s%d of %d "
    "services left out; every record is still stored and shown in the results",
    f->max_bytes, f->keep, f->keep == 1 ? "" : "s", f->keep_wanted,
    f->omitted ? ", and " : ", ", f->omitted, f->services);
  progress_stage_note(rp, stage, "results_view_bounded", d);
  fprintf(stderr, "[pipeline] %s: %s\n", stage, d);
}

/* The byte budget for the results view inside a prompt built by `build` with
 * an empty view: what the server's context leaves after that preamble, times
 * `share` percent (a round keeps the rest for its menu). 0 = unknown. */
static size_t results_view_budget(llm_client *llm, int reserve_tokens,
                                  size_t preamble, int share) {
  size_t ctx_chars = llm_ctx_chars(llm, reserve_tokens);
  if (ctx_chars == 0) return 0;
  long room = (long)ctx_chars - (long)preamble - 512;
  if (room < 1024) room = 1024;     /* tiny, but the view says what it left out */
  return (size_t)(room * share / 100);
}

static void run_tasks(osint_request *rp, db_handle *db, llm_client *llm,
                      intel_sink *sink, tasklist *tl, cJSON *results,
                      const char *tenant) {
  if (tl->n <= 0) return;

  int fanout = 6;
  fanout = jo_env_int("JO_OSINT_FANOUT", fanout, 1, 16);
  if (fanout > tl->n) fanout = tl->n;

  disp_pool p = {0};
  p.jobs = calloc((size_t)tl->n, sizeof *p.jobs);
  if (!p.jobs) return;
  p.n = tl->n;
  p.rp = rp;
  p.tenant = tenant;
  for (int i = 0; i < tl->n; i++) p.jobs[i].t = &tl->t[i];
  pthread_mutex_init(&p.mu, NULL);

  if (fanout == 1) {
    /* Serial: reuse the caller's db/llm/sink exactly as before, so a fanout of
     * 1 is not merely equivalent to the old path but literally is it. */
    for (int i = 0; i < tl->n; i++) dispatch_one(&p, &p.jobs[i], db, llm, sink);
  } else {
    /* The threads that ACTUALLY started are collected contiguously, so the
     * join walks exactly them.
     *
     * It used to join th[0..started) where `started` was a COUNT, not the set
     * of successful indices: one EAGAIN at i=0 meant joining a calloc-zeroed
     * pthread_t (undefined behaviour) and, worse, never joining the worker
     * that DID start — leaving it running dispatch_one() against p.jobs after
     * this function had freed it and returned off its own stack frame. */
    pthread_t *th = calloc((size_t)fanout, sizeof *th);
    int started = 0;
    if (th) {
      for (int i = 0; i < fanout; i++)
        if (pthread_create(&th[started], NULL, dispatch_worker, &p) == 0)
          started++;
    }
    /* If not a single worker could start, run the queue inline rather than
     * returning an empty result set — a thread-creation failure must degrade
     * to "slow", never to "this investigation found nothing". */
    if (started == 0) {
      for (int i = 0; i < tl->n; i++) dispatch_one(&p, &p.jobs[i], db, llm, sink);
    } else {
      /* Every started worker is joined before the shared state below is
       * touched — a partial failure must not free p.jobs / p.mu out from
       * under a worker that is still draining the queue. */
      for (int i = 0; i < started; i++) pthread_join(th[i], NULL);
      /* A worker that could not open its DB (or bind attribution) takes no
       * job and returns; when EVERY worker did, the queue was left untouched
       * and the run reported nothing at all for its services. Whatever no
       * worker claimed runs here, inline on the run's own connection — which
       * osint_pipeline_run() has already bound to the run's workspace
       * (intel_attr_bind; a run that could not bind stopped there with
       * attribution_unavailable before any dispatch), so these rows are
       * attributed exactly as a worker's would be. */
      if (p.next < p.n) {
        fprintf(stderr, "[pipeline] %d of %d dispatch job(s) unclaimed by the "
                        "workers (DB attach or attribution bind failed); "
                        "running them inline on the run's bound connection\n",
                p.n - p.next, p.n);
        for (int i = p.next; i < p.n; i++)
          dispatch_one(&p, &p.jobs[i], db, llm, sink);
        p.next = p.n;
      }
    }
    free(th);
  }

  /* Append in TASK order, not completion order — see the note above. */
  for (int i = 0; i < tl->n; i++)
    if (p.jobs[i].slot) cJSON_AddItemToArray(results, p.jobs[i].slot);

  pthread_mutex_destroy(&p.mu);
  free(p.jobs);
}

/* ── the follow-up round's menu ─────────────────────────────────────────
 *
 * A follow-up round used to be briefed with the PHASE-1 catalogue and sent
 * with NO schema. Both were wrong for the same reason: phase 1's menu was
 * chosen for the query as typed, and the whole point of a follow-up is that
 * the investigation now knows things it did not — an email found in a breach
 * row, a domain from a WHOIS answer. A "company" query's menu has no
 * DOMAIN_WHOIS on it, so the model either could not chain to it or, with no
 * schema, named it (or anything else, scheduled bulk feeds included) without
 * having been shown what it does.
 *
 * So each round rebuilds the menu from the original query PLUS every entity
 * known so far, falls back to registry order exactly as phase 1 does, sends
 * the schema whose chain_services[].service enum is that menu's ids, and says
 * in-band — to the model and on the run record — what drove it. */
typedef struct {
  char *menu;                 /* prefix line + catalogue, what the prompt gets */
  char *schema;               /* NULL: no enum could be built (said on record) */
  int semantic;               /* 1: ranked by the embedding index */
  int derived;                /* derived pivots listed (-1: index could not) */
  osint_catalogue_note cat;
} round_menu;

/* "query\nentities known so far: type: value; type: value…" — what the
 * service index is asked about. Entities are listed once each, query
 * entities first. Bounded: embed_bound_text cuts it again at
 * JO_EMBED_MAX_CHARS, and a list that long has stopped describing a topic. */
static char *round_drive_text(const char *query, cJSON *qents,
                              cJSON *discovered, int *n_out) {
  size_t cap = (query ? strlen(query) : 0) + 2048;
  char *b = malloc(cap);
  if (!b) return NULL;
  int w = snprintf(b, cap, "%s\nentities known so far:", query ? query : "");
  if (w < 0 || w >= (int)cap) { free(b); return NULL; }
  const char *ents_at = b + w;          /* dedupe within the list, not the query */
  int n = 0;
  cJSON *lists[2] = { qents, discovered };
  for (int l = 0; l < 2; l++) {
    cJSON *e;
    if (!lists[l] || !cJSON_IsArray(lists[l])) continue;
    cJSON_ArrayForEach(e, lists[l]) {
      cJSON *v = cJSON_GetObjectItem(e, "value");
      cJSON *t = cJSON_GetObjectItem(e, "type");
      if (!cJSON_IsString(v) || !v->valuestring[0]) continue;
      const char *ty = cJSON_IsString(t) ? t->valuestring : "unknown";
      if (strstr(ents_at, v->valuestring)) continue;   /* once each */
      int k = snprintf(b + w, cap - (size_t)w, "%s %s: %s", n ? ";" : "", ty,
                       v->valuestring);
      if (k < 0 || k >= (int)cap - w) { b[w] = 0; break; }   /* bounded, see above */
      w += k;
      n++;
    }
  }
  *n_out = n;
  return b;
}

/* The SC_ET_* types a round's menu must stay compatible with: one bit per
 * known entity, from the analysis schema's type words. Returns 0 — no
 * constraint — as soon as ANY entity's type maps to no bit (username, hash,
 * crypto, iban, …): a pivot for that entity may carry a label this function
 * cannot predict, and dropping it would be a guess. Only a fully mapped set
 * narrows the menu, and then only by svec_compatible's rule (labelled, no
 * free text, none of these types). */
static unsigned round_compat_mask(cJSON *qents, cJSON *discovered) {
  static const struct { const char *w; unsigned bit; } MAP[] = {
    { "person", SC_ET_PERSON }, { "company", SC_ET_COMPANY },
    { "email", SC_ET_EMAIL }, { "phone", SC_ET_PHONE },
    { "ip", SC_ET_DOMAIN_IP }, { "domain", SC_ET_DOMAIN_IP },
    { "url", SC_ET_DOMAIN_IP }, { "dns", SC_ET_DOMAIN_IP },
    { "asn", SC_ET_DOMAIN_IP }, { "subnet", SC_ET_DOMAIN_IP },
    { "address", SC_ET_PLACE }, { "coordinates", SC_ET_PLACE },
    { "vessel", SC_ET_VESSEL }, { "flight", SC_ET_AIRCRAFT },
  };
  unsigned m = 0;
  int any = 0;
  cJSON *lists[2] = { qents, discovered };
  for (int l = 0; l < 2; l++) {
    cJSON *e;
    if (!lists[l] || !cJSON_IsArray(lists[l])) continue;
    cJSON_ArrayForEach(e, lists[l]) {
      cJSON *t = cJSON_GetObjectItem(e, "type");
      if (!cJSON_IsString(t)) return 0;
      unsigned bit = 0;
      for (size_t i = 0; i < sizeof MAP / sizeof *MAP && !bit; i++)
        if (!strcmp(MAP[i].w, t->valuestring)) bit = MAP[i].bit;
      if (!bit) return 0;
      m |= bit;
      any = 1;
    }
  }
  return any ? m : 0;
}

static size_t derived_share(long allow);

/* Does `ents` hold an entity with no shape — a name, a word — that a search
 * over words (the derived pivots' platforms) could hold? See
 * osint_phase1_menu for the measurement behind it. */
static int has_word_entity(cJSON *ents) {
  cJSON *e;
  if (!ents || !cJSON_IsArray(ents)) return 0;
  cJSON_ArrayForEach(e, ents) {
    cJSON *v = cJSON_GetObjectItem(e, "value");
    if (cJSON_IsString(v) && v->valuestring[0] && !route_shape_type(v->valuestring))
      return 1;
  }
  return 0;
}

static void round_menu_build(round_menu *m, db_handle *db, llm_client *llm,
                             const char *request_id, int round,
                             const char *query, const char *rj,
                             cJSON *qents, cJSON *discovered) {
  memset(m, 0, sizeof *m);
  int nent = 0;
  char *drive = round_drive_text(query, qents, discovered, &nent);

  /* The same measured budget phase 1 uses, against THIS prompt: the results
   * block is in the preamble now, so the menu gets what is left after it. */
  long allow = 0;
  size_t ctx_chars = llm_ctx_chars(llm, 2048);
  if (ctx_chars > 0) {
    char *probe = prompt_phase2(query, rj, "");
    size_t preamble = probe ? strlen(probe) : 0;
    free(probe);
    long room = (long)ctx_chars - (long)preamble - 512;   /* 512: prefix line */
    allow = room > 0 ? (room * 9) / 10 : 0;
    if (allow < 2048) allow = 2048;
  }

  char **ids = NULL; int nids = 0;
  service_vec_filter vf = { .kind = "pivot",
                            .compatible_with = round_compat_mask(qents, discovered) };
  size_t dshare = derived_share(allow);
  size_t pivot_allow = allow > 0 ? (size_t)allow - dshare : 0;
  char *svcs = drive ? service_vec_catalogue_filtered(db, drive, 0, pivot_allow,
                                                      &vf, &m->cat, &ids, &nids)
                     : NULL;
  if (svcs && nids > 0) {
    m->semantic = 1;
    /* The entities found so far are in `drive`, so this is where an entity
     * discovered in a later round reaches a derived pivot. */
    char why[160];
    if (has_word_entity(qents) || has_word_entity(discovered))
      m->derived = pipeline_menu_add_derived(db, drive, dshare, &svcs, &ids,
                                             &nids, why, sizeof why);
    m->schema = osint_phase2_schema_dynamic_ids((const char *const *)ids, nids);
  } else {
    free(svcs);
    service_vec_free_ids(ids, nids);
    ids = NULL; nids = 0;
    memset(&m->cat, 0, sizeof m->cat);
    if (allow > 0) osint_set_catalogue_budget((int)allow);
    svcs = osint_services_list_bounded(&m->cat);
    m->schema = osint_phase2_schema_dynamic_limited(m->cat.shown);
  }
  service_vec_free_ids(ids, nids);

  char prefix[512];
  if (m->semantic)
    snprintf(prefix, sizeof prefix,
      "[MENU FOR FOLLOW-UP ROUND %d: %d of %d entity-pivot services, chosen by "
      "embedding similarity to the original query plus the %d entit%s found "
      "so far. Only services listed here may be named in chain_services.]\n",
      round, m->cat.shown, m->cat.total, nent, nent == 1 ? "y" : "ies");
  else
    snprintf(prefix, sizeof prefix,
      "[MENU FOR FOLLOW-UP ROUND %d: %d of %d entity-pivot services in "
      "registry order — the service index was unavailable, so this menu was "
      "NOT chosen from the entities found so far. Only services listed here "
      "may be named in chain_services.]\n",
      round, m->cat.shown, m->cat.total);
  size_t pl = strlen(prefix), sl = svcs ? strlen(svcs) : 0;
  m->menu = malloc(pl + sl + 1);
  if (m->menu) {
    memcpy(m->menu, prefix, pl);
    if (sl) memcpy(m->menu + pl, svcs, sl);
    m->menu[pl + sl] = 0;
  }
  free(svcs);
  free(drive);
  fprintf(stderr, "[pipeline] %s round %d menu: %d of %d services (%s, %d "
                  "entities) + %d derived pivot%s, %s\n", request_id, round,
          m->cat.shown, m->cat.total, m->semantic ? "semantic" : "registry order",
          nent, m->derived > 0 ? m->derived : 0, m->derived == 1 ? "" : "s",
          m->schema ? "enum-constrained" : "UNCONSTRAINED (no schema)");
}

/* ── derived pivots (lib/derive_pivot.h) ────────────────────────────────
 *
 * A scheduled row on a search platform whose filter was MEASURED to be
 * honoured (CKAN, OpenDataSoft, Socrata, WordPress, MediaWiki, Japan Search)
 * can answer an entity live: the dispatcher runs its own URL with the search
 * parameter set to the entity. Its STORED records already reach the entity
 * through JP_CORPUS_LOOKUP; this adds the live question, for the sources
 * closest in meaning to the entity and the query.
 *
 * 58,869 rows fit no menu, so the service index does for them what it does
 * for the pivots: each menu (phase 1, and every follow-up round, whose drive
 * text carries the entities found so far) gets a section of its own listing
 * the derivable rows closest to that menu's drive text, with their
 * descriptions, and their ids join the schema enum
 * (osint_dispatch.c schema_may_name). The MODEL then decides whether any of
 * them is worth asking, exactly as for a pivot. JO_DERIVED_ROUTE_K (default
 * 8, 0 disables, clamped to 20) is how many a menu lists; the section gets
 * DERIVED_MENU_SHARE of the menu's byte budget. A similarity floor is
 * deliberately not applied: route_min_cos was measured on 2026-10-23 to
 * admit every unrelated pair, so a floor here would reject nothing. */
/* Over-fetch: most scheduled cards are not derivable (feeds, files, keyed
 * APIs), so the K derivable ones are read out of a wider candidate list, and
 * that bound is part of what the menu header discloses. */
#define DERIVED_ROUTE_SCAN(k) ((k) * 20 < 200 ? (k) * 20 : 200)
#define DERIVED_MENU_SHARE_PCT 15

static int derived_route_k(void) {
  int v = jo_env_int("JO_DERIVED_ROUTE_K", 8, 0, INT_MAX);
  if (v > 20) {
    fprintf(stderr, "[pipeline] JO_DERIVED_ROUTE_K=%d clamped to 20\n", v);
    v = 20;
  }
  return v;
}

static int route_derived_text(db_handle *db, const char *drive, int k,
                              char ***out_ids, char *why, size_t why_cap);

int pipeline_route_derived(db_handle *db, const char *entity,
                           const char *type, const char *query, int k,
                           char ***out_ids, char *why, size_t why_cap) {
  if (out_ids) *out_ids = NULL;
  if (why && why_cap) why[0] = 0;
  if (!db || !entity || !*entity || !out_ids || k <= 0) return -1;
  const char *ety = (type && *type) ? type : "unknown";
  size_t dl = strlen(entity) + strlen(ety) + (query ? strlen(query) : 0) + 8;
  char *drive = malloc(dl);
  if (!drive) return -1;
  snprintf(drive, dl, "%s: %s\n%s", ety, entity, query ? query : "");
  int n = route_derived_text(db, drive, k, out_ids, why, why_cap);
  free(drive);
  return n;
}

static int route_derived_text(db_handle *db, const char *drive, int k,
                              char ***out_ids, char *why, size_t why_cap) {
  if (out_ids) *out_ids = NULL;
  if (why && why_cap) why[0] = 0;
  if (!db || !drive || !*drive || !out_ids || k <= 0) return -1;
  const int scan = DERIVED_ROUTE_SCAN(k);
  service_vec_filter f = { .kind = "scheduled" };
  service_vec_hit *hits = NULL;
  service_vec_info info;
  memset(&info, 0, sizeof info);
  int nh = service_vec_search(db, drive, &f, scan, &hits, &info);
  if (nh < 0) {
    if (why && why_cap)
      snprintf(why, why_cap, "%s", info.reason[0] ? info.reason : "unavailable");
    return -1;
  }
  char **ids = calloc((size_t)k, sizeof *ids);
  if (!ids) { service_vec_hits_free(hits, nh); return -1; }
  int got = 0;
  for (int h = 0; h < nh && got < k; h++) {
    const source_def *d = registry_get(hits[h].id);
    char url[4096];
    if (!d || !osint_derived_pivot(d, url, sizeof url, NULL)) continue;
    ids[got++] = strdup(d->id);
  }
  service_vec_hits_free(hits, nh);
  *out_ids = ids;
  return got;
}

int pipeline_menu_add_derived(db_handle *db, const char *drive, size_t budget,
                              char **menu, char ***ids, int *n,
                              char *why, size_t why_cap) {
  if (why && why_cap) why[0] = 0;
  int k = derived_route_k();
  if (k == 0) {
    if (why && why_cap) snprintf(why, why_cap, "JO_DERIVED_ROUTE_K=0");
    return 0;
  }
  if (!menu || !ids || !n) return -1;
  char **dids = NULL;
  int got = route_derived_text(db, drive, k, &dids, why, why_cap);
  if (got <= 0) { service_vec_free_ids(dids, got > 0 ? got : 0); return got; }

  char head[400];
  int hl = snprintf(head, sizeof head,
    "\n[SCHEDULED SOURCES THAT ALSO ANSWER A SEARCH (derived pivots): each runs "
    "its own published search, filtered by the entity you give it, on a "
    "platform whose search parameter was measured to filter. Listed: the "
    "closest of the %d scheduled sources nearest this query by embedding "
    "similarity that can do this. Name one like any service, only if its "
    "collection could hold the entity.]\n", DERIVED_ROUTE_SCAN(k));
  size_t cap = (size_t)hl + 1, len = 0;
  char *sec = malloc(cap);
  char **nids = realloc(*ids, sizeof(char *) * (size_t)(*n + got));
  if (!sec || !nids) {
    free(sec);
    if (nids) *ids = nids;
    service_vec_free_ids(dids, got);
    return -1;
  }
  *ids = nids;
  memcpy(sec, head, (size_t)hl + 1);
  len = (size_t)hl;
  int added = 0;
  for (int i = 0; i < got; i++) {
    const source_def *d = registry_get(dids[i]);
    const char *ds = (d && d->description) ? d->description : "";
    size_t need = strlen(dids[i]) + strlen(ds) + 4;
    if (budget && len + need > budget) break;            /* the section's share */
    char *ns = realloc(sec, len + need + 1);
    if (!ns) break;
    sec = ns;
    int w = snprintf(sec + len, need + 1, "%s: %s\n", dids[i], ds);
    if (w < 0 || (size_t)w > need) { sec[len] = 0; break; }   /* never past the line's room */
    len += (size_t)w;
    (*ids)[(*n)++] = dids[i];
    dids[i] = NULL;                                       /* handed over */
    added++;
  }
  service_vec_free_ids(dids, got);
  if (added == 0) { free(sec); return 0; }
  size_t ml = *menu ? strlen(*menu) : 0;
  char *nm = realloc(*menu, ml + len + 1);
  if (!nm) { free(sec); return added; }    /* ids stay valid enum entries */
  memcpy(nm + ml, sec, len + 1);
  *menu = nm;
  free(sec);
  return added;
}

/* The share of a menu's byte budget the derived section gets. */
static size_t derived_share(long allow) {
  if (allow <= 0) return 0;                  /* no measured budget: no cap */
  size_t s = (size_t)allow * DERIVED_MENU_SHARE_PCT / 100;
  return s < 1024 ? 1024 : s;
}

static void round_menu_free(round_menu *m) {
  free(m->menu); free(m->schema);
  m->menu = m->schema = NULL;
}

/* ── what can be decided without a model, decided without one ───────────
 *
 * The analysis model is asked two questions at once — what is in the query,
 * and which pivots suit it — and its JSON used to go straight to dispatch:
 * no check that a value OCCURS in the query, no check that a value typed
 * "ip" parses as one, and nothing stopping an IP being sent to a WHOIS or a
 * people search. None of that needs judgement. In order:
 *
 *  1. GROUNDING. An entity whose value does not occur in the query (lower-
 *     cased, whitespace and "-()" ignored — route_value_in_text) is dropped
 *     as invented. Not one of the 76 routing examples the model is taught
 *     from has such an entity (pinned by tests/unit/test_route_types.c), so
 *     this refuses nothing the prompt asks for. House rule 2 is about never
 *     discarding DATA; a value the query does not contain is not data, it is
 *     the model's guess — and a pivot run on it would attribute somebody
 *     else's records to this search (rule 4d).
 *  2. The same value twice is folded, its services unioned.
 *  3. A query that is ONE shaped entity is that entity; whatever the model
 *     split it into is folded back, keeping the pivots it chose — and when
 *     the analysis produced no entity at all (the model down, or silent), the
 *     query is taken as the entity and rule 5 gives it its type's pivots.
 *  4. An authoritative shape (email, ip, cve, asn, subnet, mac, coordinates)
 *     sets the type. domain and url only swap with each other: `john.smith`
 *     is a valid hostname and a perfectly good username.
 *  5. A pivot is not dispatched for a shaped entity its label does not take
 *     (route_pivot_accepts: hpengine's own gate, then the labels). Only when
 *     the entity's type IS its shape's — otherwise the label would be judging
 *     the model's guess — and only for a LABELLED pivot; the 1,934 unlabelled
 *     ones are never refused. An entity left with nothing gets the pivots its
 *     type is primary for.
 *
 * Names, companies and free words have no shape and are left entirely to the
 * model: there is no test for "is this a person", and inventing one would
 * discard real entities.
 *
 * EVERY change is put on the run record through `note` (a stage NOTICE: said,
 * visible in stage_errors, and not `degraded` — a model's stray entity being
 * caught is the run working, not failing). `note` gets (code, detail, user).
 * `rec` is the analysis' recommended_services, which the pipeline uses for an
 * entity that names none; a shaped entity's copy is materialised so the same
 * gate covers it. Mutates `ents` in place. */
typedef void (*recon_note_fn)(const char *code, const char *detail, void *user);
#define RECON_ASSIGN_MAX 4 /* exhaustive-ok: pivots offered to an entity left with none, not records; disclosed by pivots_assigned_by_entity_type */

static const char *ent_str(const cJSON *e, const char *k) {
  const cJSON *v = cJSON_GetObjectItem(e, k);
  return (v && cJSON_IsString(v) && v->valuestring) ? v->valuestring : "";
}
static void ent_set_str(cJSON *e, const char *k, const char *v) {
  if (cJSON_GetObjectItem(e, k)) cJSON_ReplaceItemInObject(e, k, cJSON_CreateString(v));
  else cJSON_AddStringToObject(e, k, v);
}
static cJSON *ent_services(cJSON *e, int create) {
  cJSON *sv = cJSON_GetObjectItem(e, "services");
  if (sv && !cJSON_IsArray(sv)) { cJSON_DeleteItemFromObject(e, "services"); sv = NULL; }
  if (!sv && create) sv = cJSON_AddArrayToObject(e, "services");
  return sv;
}
static void svc_union(cJSON *into, const cJSON *from) {
  const cJSON *s;
  if (!into || !from || !cJSON_IsArray(from)) return;
  cJSON_ArrayForEach(s, from) {
    if (!cJSON_IsString(s)) continue;
    int dup = 0;
    const cJSON *h;
    cJSON_ArrayForEach(h, into)
      if (cJSON_IsString(h) && !strcmp(h->valuestring, s->valuestring)) { dup = 1; break; }
    if (!dup) cJSON_AddItemToArray(into, cJSON_CreateString(s->valuestring));
  }
}
/* Same entity: equal once case, whitespace and "-()" are ignored. */
static int ent_same_value(const char *a, const char *b) {
  return a && b && *a && *b && route_value_in_text(a, b) && route_value_in_text(b, a);
}

static void reconcile_entities(const char *query, cJSON *ents, const cJSON *rec,
                               recon_note_fn note, void *user) {
  if (!query || !ents || !cJSON_IsArray(ents)) return;
  char d[640];

  /* 1. grounding */
  for (int i = cJSON_GetArraySize(ents) - 1; i >= 0; i--) {
    cJSON *e = cJSON_GetArrayItem(ents, i);
    const char *v = ent_str(e, "value");
    if (*v && route_value_in_text(v, query)) continue;
    snprintf(d, sizeof d,
      "the analysis model returned the entity \"%.120s\" (%.24s), which does "
      "not occur in the query; it was dropped as invented and no pivot was "
      "dispatched on it", v, ent_str(e, "type"));
    if (note) note("entity_not_in_query", d, user);
    cJSON_DeleteItemFromArray(ents, i);
  }

  /* 2. the same value twice */
  for (int i = 0; i < cJSON_GetArraySize(ents); i++) {
    cJSON *a = cJSON_GetArrayItem(ents, i);
    for (int j = cJSON_GetArraySize(ents) - 1; j > i; j--) {
      cJSON *b = cJSON_GetArrayItem(ents, j);
      if (!ent_same_value(ent_str(a, "value"), ent_str(b, "value"))) continue;
      if (ent_services(b, 0)) svc_union(ent_services(a, 1), ent_services(b, 0));
      snprintf(d, sizeof d,
        "the analysis model returned \"%.120s\" twice (as %.24s and %.24s); "
        "the two were folded into one entity with the pivots of both",
        ent_str(a, "value"), ent_str(a, "type"), ent_str(b, "type"));
      if (note) note("entity_duplicate_folded", d, user);
      cJSON_DeleteItemFromArray(ents, j);
    }
  }

  /* 3. a query that is one shaped entity */
  const char *whole = route_shape_type(query);
  if (whole) {
    const char *qs = query;
    while (isspace((unsigned char)*qs)) qs++;
    size_t ql = strlen(qs);
    while (ql > 0 && isspace((unsigned char)qs[ql - 1])) ql--;
    char *qv = strndup(qs, ql);
    int ne = cJSON_GetArraySize(ents);
    cJSON *first = ne ? cJSON_GetArrayItem(ents, 0) : NULL; /* exhaustive-ok: read only when ne == 1 (the next line) */
    int already = ne == 1 && qv && ent_same_value(ent_str(first, "value"), qv);
    if (!already && qv) {
      cJSON *one = cJSON_CreateObject();
      cJSON_AddStringToObject(one, "value", qv);
      cJSON_AddStringToObject(one, "type", whole);
      cJSON_AddStringToObject(one, "confidence", "high");
      cJSON *sv = cJSON_AddArrayToObject(one, "services");
      for (int i = 0; i < ne; i++) {
        cJSON *es = ent_services(cJSON_GetArrayItem(ents, i), 0);
        svc_union(sv, es && cJSON_GetArraySize(es) > 0 ? es : rec);
      }
      if (ne > 0)
        snprintf(d, sizeof d,
          "the query is a single %s by shape; the %d entit%s the analysis "
          "model split it into %s folded back into \"%.120s\", keeping the "
          "pivots chosen", whole, ne, ne == 1 ? "y" : "ies",
          ne == 1 ? "was" : "were", qv);
      else
        /* No entity at all — the model returned none, or never answered. The
         * query is still what the user typed, and its shape still says what
         * it is; one keyword lookup on an IP is not the best that can be
         * done without a model. */
        snprintf(d, sizeof d,
          "the analysis stage produced no entity; the query is a single %s by "
          "shape, so \"%.120s\" was taken as the entity", whole, qv);
      if (note) note(ne > 0 ? "entities_folded_to_query" : "entity_taken_from_query_shape",
                     d, user);
      while (cJSON_GetArraySize(ents) > 0) cJSON_DeleteItemFromArray(ents, 0);
      cJSON_AddItemToArray(ents, one);
    }
    free(qv);
  }

  for (int i = 0; i < cJSON_GetArraySize(ents); i++) {
    cJSON *e = cJSON_GetArrayItem(ents, i);
    const char *shape = route_shape_type(ent_str(e, "value"));
    if (!shape) {
      /* 4a. a type the characters would show, on a value that does not show
       * it. Measured 2026-12-07 with Qwen2.5-1.5B through this path: the VIN
       * 1HGCM82633A004352 came back as an ip, routed to IP_GEOLOCATION,
       * REVERSE_DNS and ASN_LOOKUP, and nothing here contradicted it — a
       * value with no shape was left entirely to the model. But ip, email,
       * cve, asn, subnet, mac and coordinates are decided by shape
       * (route_shape_authoritative), so a value without that shape is NOT
       * one: the type becomes unknown and the pivots labelled only for
       * shaped types are not called; unlabelled and free-text ones stay. */
      const char *ty = ent_str(e, "type");
      if (*ty && route_shape_authoritative(ty)) {
        char had[32], dropped[300] = "";
        snprintf(had, sizeof had, "%s", ty);
        size_t dl = 0;
        int nd = 0;
        cJSON *sv = ent_services(e, 0);
        for (int j = sv ? cJSON_GetArraySize(sv) - 1 : -1; j >= 0; j--) {
          cJSON *sj = cJSON_GetArrayItem(sv, j);
          if (!cJSON_IsString(sj)) continue;
          int any = 0;
          if (!route_pivot_types(sj->valuestring, NULL, &any) || any) continue;
          if (dl < sizeof dropped - 1) {
            dl += (size_t)snprintf(dropped + dl, sizeof dropped - dl, "%s%s",
                                   nd ? ", " : "", sj->valuestring);
            if (dl >= sizeof dropped) dl = sizeof dropped - 1;
          }
          nd++;
          cJSON_DeleteItemFromArray(sv, j);
        }
        ent_set_str(e, "type", "unknown");
        snprintf(d, sizeof d,
          "the analysis model typed \"%.100s\" as %s, but it does not have "
          "the shape of one; its type was set to unknown%s%s", ent_str(e, "value"),
          had, nd ? " and it was NOT sent to the pivots labelled for typed "
          "values: " : "", nd ? dropped : "");
        if (note) note("entity_type_contradicted_by_shape", d, user);
      }
      continue;                                 /* a name, a word: the model's */
    }

    /* 4. type by shape */
    char had[32];
    snprintf(had, sizeof had, "%s", ent_str(e, "type"));
    int swap = route_shape_authoritative(shape) ||
               (!strcmp(shape, "domain") && !strcmp(had, "url")) ||
               (!strcmp(shape, "url") && !strcmp(had, "domain"));
    if (swap && strcmp(had, shape)) {
      snprintf(d, sizeof d,
        "the analysis model typed \"%.120s\" as %s; by shape it is %s %s, and "
        "that type was used", ent_str(e, "value"), had[0] ? had : "(nothing)",
        strchr("aeiou", shape[0]) ? "an" : "a", shape);
      if (note) note("entity_type_set_by_shape", d, user);
      ent_set_str(e, "type", shape);
    }
    const char *v = ent_str(e, "value");

    /* 5. pivots against their labels — only when the type is the shape's */
    if (strcmp(ent_str(e, "type"), shape)) continue;
    cJSON *sv = ent_services(e, 1);
    if (cJSON_GetArraySize(sv) == 0) svc_union(sv, rec);
    char refused[400] = "";
    size_t rl = 0;
    int nref = 0;
    for (int j = cJSON_GetArraySize(sv) - 1; j >= 0; j--) {
      cJSON *sj = cJSON_GetArrayItem(sv, j);
      if (!cJSON_IsString(sj)) continue;
      char why[200];
      if (route_pivot_accepts(sj->valuestring, shape, v, why, sizeof why) != 0) continue;
      if (rl < sizeof refused - 1) {
        rl += (size_t)snprintf(refused + rl, sizeof refused - rl, "%s%s (%s)",
                               nref ? "; " : "", sj->valuestring, why);
        if (rl >= sizeof refused) rl = sizeof refused - 1;
      }
      nref++;
      cJSON_DeleteItemFromArray(sv, j);
    }
    if (nref) {
      snprintf(d, sizeof d,
        "\"%.80s\" is %s %s and was NOT sent to %d pivot%s the analysis model "
        "chose for it: %s", v, strchr("aeiou", shape[0]) ? "an" : "a", shape,
        nref, nref == 1 ? "" : "s", refused);
      if (note) note("pivot_refused_for_entity_type", d, user);
    }
    if (cJSON_GetArraySize(sv) == 0) {
      const char **prim = NULL;
      int np = 0, nall = route_pivots_for(shape, &prim, &np), added = 0;
      char names[240] = "";
      size_t nl = 0;
      for (int j = 0; j < np && j < nall && added < RECON_ASSIGN_MAX; j++) {
        cJSON_AddItemToArray(sv, cJSON_CreateString(prim[j]));
        if (nl < sizeof names - 1) {
          nl += (size_t)snprintf(names + nl, sizeof names - nl, "%s%s",
                                 added ? ", " : "", prim[j]);
          if (nl >= sizeof names) nl = sizeof names - 1;
        }
        added++;
      }
      free((void *)prim);
      if (added) {
        snprintf(d, sizeof d,
          "\"%.80s\" (%s) was left with no pivot that takes it, so it was "
          "given the first %d its type is primary for: %s — chosen by rule, "
          "not by the analysis model", v, shape, added, names);
        if (note) note("pivots_assigned_by_entity_type", d, user);
      }
    }
  }
}

/* GRAPH EDGES FROM FINDINGS (2026-12-07). The graph used to link EVERY query
 * entity to EVERY entity a follow-up round discovered, as `pivot_discovered`
 * at weight 1.0 — so a search for a person and a phone number, whose second
 * round found a company in the phone lookup's answer, recorded the company
 * as related to the PERSON as firmly as to the phone, on no evidence at all.
 *
 * An edge is now recorded per FINDING: `src --[reported_by]--> dst` where
 * src is the entity a pivot was asked about, dst a discovered entity, and
 * only when that pivot's own result (a) is the one the round named as the
 * discovery's source, (b) has outcome `data`, (c) was obtained — provenance
 * not link_only / refused / not_configured — and (d) contains the value in
 * its records (route_value_in_text, the grounding rule the follow-up round
 * already applies to the whole view). The weight is that finding's
 * confidence by how it was obtained; the evidence is the run row, which
 * carries every finding's provenance, and its origin is the pivot — so the
 * edge's weight (noisy-OR over distinct origins, core/entitystore.h) is the
 * same however many times the search is re-run, and rises only when a
 * DIFFERENT pivot reports the value too. A discovery no result backs gets no
 * edge and is counted in *unbacked — the entity and its mention stay, the
 * claim of a relationship does not.
 *
 * `reported_by` claims only what happened: this value was in what that
 * pivot returned about that entity. Not that they are the same person, not
 * that one owns the other. Returns edges written. */
/* The weights are stated priors (core/thresholds.c "edge_prior_*"), not
 * measurements; they were literals here. */
static double edge_confidence(const char *obtained) {
  if (!obtained || !*obtained)              return threshold_get("edge_prior_unknown");
  if (!strcmp(obtained, "live_query"))      return threshold_get("edge_prior_live_query");
  if (!strcmp(obtained, "from_cache"))      return threshold_get("edge_prior_from_cache");
  if (!strcmp(obtained, "model_inferred"))  return threshold_get("edge_prior_model_inferred");
  if (!strcmp(obtained, "unknown"))         return threshold_get("edge_prior_unknown");
  return -1;                  /* link_only, refused, not_configured: nothing */
}

static int record_findings_graph(db_handle *db, const cJSON *results,
                                 const cJSON *discovered, const char *run_uid,
                                 int *unbacked) {
  int written = 0;
  if (unbacked) *unbacked = 0;
  const cJSON *d;
  cJSON_ArrayForEach(d, discovered) {
    const cJSON *v = cJSON_GetObjectItem(d, "value");
    const cJSON *ty = cJSON_GetObjectItem(d, "type");
    const cJSON *by = cJSON_GetObjectItem(d, "discovered_by");
    if (!cJSON_IsString(v) || !v->valuestring[0]) continue;
    const char *dtype = cJSON_IsString(ty) ? ty->valuestring : "unknown";
    int backed = 0;
    const cJSON *r;
    cJSON_ArrayForEach(r, results) {
      const cJSON *nm = cJSON_GetObjectItem(r, "name");
      const cJSON *rf = cJSON_GetObjectItem(r, "resolved_from");
      if (!cJSON_IsString(by) || !cJSON_IsString(nm)) continue;
      /* the round names a service as it was shown; a resolved name counts */
      if (strcasecmp(nm->valuestring, by->valuestring) &&
          !(cJSON_IsString(rf) && !strcasecmp(rf->valuestring, by->valuestring)))
        continue;
      const cJSON *oc = cJSON_GetObjectItem(r, "outcome");
      if (!cJSON_IsString(oc) || strcmp(oc->valuestring, "data")) continue;
      const cJSON *pv = cJSON_GetObjectItem(r, "provenance");
      const cJSON *how = pv ? cJSON_GetObjectItem(pv, "obtained") : NULL;
      double conf = edge_confidence(cJSON_IsString(how) ? how->valuestring : NULL);
      if (conf < 0) continue;
      const cJSON *ent = cJSON_GetObjectItem(r, "entity");
      if (!cJSON_IsString(ent) || !ent->valuestring[0]) continue;
      const cJSON *dat = cJSON_GetObjectItem(r, "data");
      const cJSON *recs = dat ? cJSON_GetObjectItem(dat, "records") : NULL;
      char *txt = recs ? cJSON_PrintUnformatted(recs) : NULL;
      int found = txt && route_value_in_text(v->valuestring, txt);
      free(txt);
      if (!found) continue;
      const cJSON *et = cJSON_GetObjectItem(r, "entity_type");
      char *src = es_upsert_entity(db, cJSON_IsString(et) ? et->valuestring : "unknown",
                                   ent->valuestring);
      char *dst = es_upsert_entity(db, dtype, v->valuestring);
      /* origin = the pivot: the same pivot reporting the same value in a
       * later run is the same witness, not a second one (entitystore.h) */
      if (src && dst && es_add_relationship_from(db, src, dst, "reported_by", conf,
                                                 run_uid, nm->valuestring) > 0) {
        written++;
        backed = 1;
      }
      free(src); free(dst);
    }
    if (!backed) {
      if (unbacked) (*unbacked)++;
      fprintf(stderr, "[pipeline] %s: no edge for \"%.80s\" — no result of %s "
                      "that obtained data contains it\n", run_uid,
              v->valuestring, cJSON_IsString(by) ? by->valuestring : "(unnamed)");
    }
  }
  return written;
}

/* PHASE-2 GROUNDING. A follow-up round is shown the results so far and asked
 * what to pivot on next; the entity it names went straight to dispatch and
 * into the entity graph as `pivot_discovered` — with no check that it came
 * from those results at all. It must occur in the text the round was SHOWN
 * (`shown`: the bounded results view, exactly the bytes in the prompt) or in
 * the original query (re-pivoting a query entity on another service is a
 * legitimate chain). Same normalisation as phase 1, so the model tidying
 * "+1 (415) 555-0132" into "+14155550132" or lower-casing a hostname still
 * matches; a substring matches too, so the registrable domain out of a URL in
 * the results is grounded. What it cannot ground is a value the model
 * composed, which is the point. */
static int chain_entity_grounded(const char *value, const char *shown,
                                 const char *query) {
  if (!value || !*value) return 0;
  return route_value_in_text(value, shown) || route_value_in_text(value, query);
}

/* What the phase-1 menu may spend, in bytes: 90% of what the server's context
 * leaves after the prompt's own fixed part, which is MEASURED by building the
 * prompt once with an empty catalogue (see the note at the call site). 0 when
 * the context is unknown — the menu then keeps its own default. Never below
 * 2048: a menu that short is useless, but the bounded-catalogue notice says
 * so honestly. Shared with `japanosint --route-eval`, so the menu it scores
 * is cut where a real search's would be. */
long osint_phase1_menu_budget(size_t ctx_chars, const char *query,
                              const char *fsblock, size_t *preamble_out) {
  if (preamble_out) *preamble_out = 0;
  if (ctx_chars == 0) return 0;
  char *probe = prompt_analysis_with(query, "", fsblock);
  size_t preamble = probe ? strlen(probe) : 0;
  free(probe);
  if (preamble_out) *preamble_out = preamble;
  /* 90% of what is left, so a tokenizer that does slightly worse than the
   * pessimistic bytes-per-token estimate still fits. */
  long room = (long)ctx_chars - (long)preamble;
  long allow = room > 0 ? (room * 9) / 10 : 0;
  return allow < 2048 ? 2048 : allow;
}

/* ── the phase-1 menu ────────────────────────────────────────────────────
 *
 * ONE function builds the menu the analysis model is shown, and returns the
 * ids on it, so the pipeline and `japanosint --route-eval` (main.c) cannot
 * measure two different things. It used to be inline in osint_pipeline_run(),
 * where the only way to learn what a query was offered was to run a search
 * and read the model's prompt.
 *
 * Route by RELEVANCE when an embedding index is available, else by registry
 * order. The registry-order path has to truncate at the prompt budget; the
 * semantic path lists the K closest services WITH their descriptions instead,
 * cut to the same budget. It returns NULL whenever it cannot do that honestly
 * (no JO_EMBED_URL, no index, embed failure, model/dim mismatch), and this
 * falls straight back. See core/service_vec.h.
 *
 * `max_bytes` 0 = no measured budget (the registry-order path then uses its
 * own default). `ids`/`n` receive exactly the ids listed, whichever path
 * listed them (service_vec_free_ids). */
/* JO_ROUTE_TYPED=0 turns the type-first share off (the menu is then pure
 * similarity, as before 2026-12-04) — for the A/B `--route-eval` prints and
 * as the way back if a deployment's labels turn out wrong. */
static int route_typed_enabled(void) {
  const char *e = getenv("JO_ROUTE_TYPED");
  return !(e && e[0] == '0' && e[1] == 0);
}

/* The pivots labelled for the types the query shows, ONE PER TYPE IN TURN —
 * so "John Smith" (a person? a company? an account?) is offered some of each
 * rather than twenty people-search engines — the ones each type is primary
 * for first, then the ones that merely accept it. Returns the count; *out is
 * malloc'd (the strings are the registry's). */
static int menu_typed_candidates(const route_query *rq, const char ***out,
                                 int *n_primary) {
  *out = NULL; *n_primary = 0;
  const char **lists[ROUTE_QTYPES_MAX] = {0};
  int ln[ROUTE_QTYPES_MAX] = {0}, lp[ROUTE_QTYPES_MAX] = {0}, total = 0;
  for (int t = 0; t < rq->count; t++) {
    ln[t] = route_pivots_for(rq->types[t], &lists[t], &lp[t]);
    total += ln[t];
  }
  const char **ids = total ? calloc((size_t)total, sizeof *ids) : NULL;
  int k = 0;
  for (int pass = 0; ids && pass < 2; pass++) {
    int cur[ROUTE_QTYPES_MAX], progressed = 1;
    for (int t = 0; t < rq->count; t++) cur[t] = pass ? lp[t] : 0;
    while (progressed) {
      progressed = 0;
      for (int t = 0; t < rq->count; t++) {
        int end = pass ? ln[t] : lp[t];
        while (cur[t] < end) {
          const char *id = lists[t][cur[t]++];
          int dup = 0;
          for (int j = 0; j < k && !dup; j++) dup = !strcmp(ids[j], id);
          if (dup) continue;
          ids[k++] = id;
          progressed = 1;
          break;
        }
      }
    }
    if (pass == 0) *n_primary = k;
  }
  for (int t = 0; t < rq->count; t++) free((void *)lists[t]);
  if (!k) { free(ids); return 0; }
  *out = ids;
  return k;
}

/* One UTF-8 code point at s: its value in *cp, its length returned (1 for a
 * byte that does not start a valid sequence, passed through as itself). */
static size_t q_u8(const unsigned char *s, unsigned *cp) {
  if (s[0] < 0x80) { *cp = s[0]; return 1; }
  if ((s[0] & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80) {
    *cp = ((s[0] & 0x1Fu) << 6) | (s[1] & 0x3Fu); return 2;
  }
  if ((s[0] & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
    *cp = ((s[0] & 0x0Fu) << 12) | ((s[1] & 0x3Fu) << 6) | (s[2] & 0x3Fu);
    return 3;
  }
  if ((s[0] & 0xF8) == 0xF0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80 &&
      (s[3] & 0xC0) == 0x80) {
    *cp = ((s[0] & 0x07u) << 18) | ((s[1] & 0x3Fu) << 12) |
          ((s[2] & 0x3Fu) << 6) | (s[3] & 0x3Fu);
    return 4;
  }
  *cp = s[0];
  return 1;
}

static int q_is_digit_cp(unsigned cp) {
  return (cp >= '0' && cp <= '9') || (cp >= 0xFF10 && cp <= 0xFF19);
}

char *pipeline_query_fold(const char *query) {
  const unsigned char *s = (const unsigned char *)(query ? query : "");
  size_t n = strlen((const char *)s);
  char *out = malloc(n + 1);           /* every rewrite shrinks: 3 bytes → 1 */
  if (!out) return NULL;
  size_t o = 0;
  unsigned prev = 0;                   /* the previous code point, as written */
  while (*s) {
    unsigned cp;
    size_t l = q_u8(s, &cp);
    unsigned w = 0;                    /* the ASCII it folds to, 0 = none */
    if (cp >= 0xFF01 && cp <= 0xFF5E) w = cp - 0xFEE0;
    else if (cp == 0x3000) w = ' ';
    else if ((cp >= 0x2010 && cp <= 0x2015) || cp == 0x2212) w = '-';
    else if ((cp == 0x30FC || cp == 0xFF70) && q_is_digit_cp(prev)) {
      unsigned next = 0;
      if (s[l]) q_u8(s + l, &next);
      if (q_is_digit_cp(next)) w = '-';
    }
    if (w) { out[o++] = (char)w; prev = w; }
    else { memcpy(out + o, s, l); o += l; prev = cp; }
    s += l;
  }
  out[o] = 0;
  return out;
}

static int q_is_kana_kanji(unsigned cp) {
  return (cp >= 0x30A0 && cp <= 0x30FF) ||      /* katakana */
         (cp >= 0x31F0 && cp <= 0x31FF) ||
         (cp >= 0xFF66 && cp <= 0xFF9F) ||      /* half-width katakana */
         (cp >= 0x3400 && cp <= 0x4DBF) ||      /* CJK ext A */
         (cp >= 0x4E00 && cp <= 0x9FFF) ||      /* CJK unified */
         (cp >= 0xF900 && cp <= 0xFAFF) ||
         cp == 0x3005;                          /* 々 */
}
static int q_is_hira(unsigned cp) { return cp >= 0x3041 && cp <= 0x309F; }

/* A hiragana run that is a particle BETWEEN two kanji/katakana words
 * (トヨタのリコール, 日立の不祥事) or a postpositional phrase ENDING the query
 * (田中太郎について) reads as a sentence even with one run: a name keeps its
 * hiragana at the start (ほけんの窓口) or as an honorific (山田さん). */
static int q_particle(const char *run, size_t len, int at_end) {
  static const char *const BETWEEN[] = { "の", "を", "は", "が", "に", "で", "と",
    "へ", "から", "まで", "より", "について", "に関する", "における", NULL };
  static const char *const ENDING[] = { "について", "とは", "に関して",
    "に関する", "の件", "を調べて", "を教えて", NULL };
  const char *const *set = at_end ? ENDING : BETWEEN;
  for (int i = 0; set[i]; i++)
    if (strlen(set[i]) == len && !memcmp(set[i], run, len)) return 1;
  return 0;
}

int pipeline_ja_sentence(const char *query) {
  const unsigned char *s = (const unsigned char *)(query ? query : "");
  int runs = 0, japanese = 0, punct = 0, particle = 0;
  unsigned prev = 0;
  const unsigned char *run = NULL;    /* hiragana run after kanji/katakana */
  while (*s) {
    unsigned cp;
    const unsigned char *at = s;
    s += q_u8(s, &cp);
    if (q_is_hira(cp) || q_is_kana_kanji(cp)) japanese = 1;
    if (cp == 0x3002 || cp == 0x3001 || cp == 0xFF1F || cp == 0xFF01) punct = 1;
    if (q_is_hira(cp) && q_is_kana_kanji(prev)) { runs++; run = at; }
    if (run && !q_is_hira(cp)) {
      if (q_is_kana_kanji(cp) && q_particle((const char *)run, (size_t)(at - run), 0))
        particle = 1;
      run = NULL;
    }
    prev = cp;
  }
  if (run && q_particle((const char *)run, (size_t)(s - run), 1)) particle = 1;
  return japanese && (punct || runs >= 2 || particle);
}

/* The text route_query_types() reads: the width fold, plus a space where
 * ASCII meets Japanese, because its tokens are split on ASCII whitespace and
 * "090-1234-5678の持ち主" was one token with no shape. Only for detecting
 * types; the model and the similarity ranking see the folded query as it is. */
static char *q_route_text(const char *folded) {
  size_t n = strlen(folded);
  char *out = malloc(n * 2 + 1);
  if (!out) return NULL;
  const unsigned char *s = (const unsigned char *)folded;
  size_t o = 0;
  int prev_kind = 0;                   /* 0 none/space, 1 ASCII, 2 Japanese */
  while (*s) {
    unsigned cp;
    size_t l = q_u8(s, &cp);
    int kind = (cp == ' ') ? 0 : (cp < 0x80) ? 1
             : (q_is_hira(cp) || q_is_kana_kanji(cp) ||
                (cp >= 0x3000 && cp <= 0x303F) || (cp >= 0xFF00 && cp <= 0xFFEF)) ? 2 : 3;
    if (kind && prev_kind && kind != prev_kind &&
        ((kind == 1 && prev_kind == 2) || (kind == 2 && prev_kind == 1)))
      out[o++] = ' ';
    memcpy(out + o, s, l); o += l;
    prev_kind = kind;
    s += l;
  }
  out[o] = 0;
  return out;
}

char *osint_phase1_menu(db_handle *db, const char *query_in, size_t max_bytes,
                        osint_catalogue_note *cat, char ***ids, int *n,
                        osint_menu_info *info) {
  /* What routing reads is the width-folded query (pipeline_query_fold): the
   * same call --route-eval makes, so the eval measures the fold too. */
  char *qfold = pipeline_query_fold(query_in);
  const char *query = qfold ? qfold : (query_in ? query_in : "");
  char *rtext = q_route_text(query);
  osint_catalogue_note local;
  osint_menu_info linfo;
  if (!cat) cat = &local;
  if (!info) info = &linfo;
  memset(cat, 0, sizeof *cat);
  memset(info, 0, sizeof *info);
  if (ids) *ids = NULL;
  if (n) *n = 0;

  /* TYPE FIRST (2026-12-04). What the query's shape shows decides most of the
   * menu; the rest stays similarity, so the words around an entity still
   * count. A GUESSED type (a short run of plain words: a name, probably) gets
   * a third of the menu, a shape two thirds. See core/route_types.h for why,
   * and docs/routing-eval-2026-12-04.md for what it measured. */
  route_query rq;
  route_query_types(route_typed_enabled() ? (rtext ? rtext : query) : NULL, &rq);
  free(rtext);
  /* A Japanese sentence is not a name: route_types reads it as one "word"
   * (it splits on ASCII spaces) and guesses person/company/username. Without
   * a shape in it, it is routed by similarity alone, like an English
   * question. A shape found inside it (a phone number) still counts. */
  if (rq.guessed && pipeline_ja_sentence(query)) {
    rq.count = 0; rq.guessed = 0; rq.bare = 0;
    info->ja_sentence = 1;
  }
  const char **cand = NULL;
  int ncand = 0, nprim = 0;
  if (rq.count > 0) ncand = menu_typed_candidates(&rq, &cand, &nprim);
  size_t wl = 0;
  for (int t = 0; t < rq.count && wl < sizeof info->types - 1; t++) {
    wl += (size_t)snprintf(info->types + wl, sizeof info->types - wl, "%s%s",
                           t ? (t == rq.count - 1 ? " or " : ", ") : "",
                           rq.types[t]);
    if (wl >= sizeof info->types) wl = sizeof info->types - 1;
  }
  info->bare = rq.bare;
  info->guessed = rq.guessed;
  char why[200];
  snprintf(why, sizeof why, "%s%s", info->types,
           rq.guessed ? " — guessed: a short run of plain words has no shape"
                      : ", by shape");
  service_vec_typed typed = {
    .ids = cand, .n = ncand, .n_primary = nprim,
    .share_num = rq.guessed ? 1 : 2, .share_den = 3,
    .by_similarity = !rq.bare, .why = why };

  int ntyped = 0;
  size_t dshare = max_bytes ? derived_share((long)max_bytes) : 0;
  if (dshare >= max_bytes) dshare = 0;        /* a tiny budget: pivots only */
  char *svcs = service_vec_catalogue_typed(db, query, 0, max_bytes - dshare,
                                           ncand > 0 ? &typed : NULL, cat, ids,
                                           n, &ntyped);
  free((void *)cand);
  if (svcs) {
    info->semantic = 1;
    info->typed = ntyped;
    /* Derived pivots (see pipeline_menu_add_derived): only on this path,
     * because the enum that admits them is built from `ids` — and only when
     * the query is not an identifier recognised by its SHAPE. Measured
     * 2026-12-10 over docs/routing-eval.tsv: for an IP, hash, email, phone or
     * URL the "nearest" derivable rows are unrelated open-data tables, since a
     * CKAN/Socrata/WordPress search holds words, not identifiers. */
    if (rq.count > 0 && !rq.guessed)
      snprintf(info->derived_why, sizeof info->derived_why,
               "the query is an identifier by its shape (%.60s), which "
               "open-data and site searches do not hold", info->types);
    else if (ids && n && (max_bytes == 0 || dshare > 0))   /* 0: no budget */
      info->derived = pipeline_menu_add_derived(db, query, dshare, &svcs, ids,
                                                n, info->derived_why,
                                                sizeof info->derived_why);
    free(qfold);
    return svcs;
  }
  free(qfold);
  /* Registry order. NOT typed, and it does not need to be for a pivot to be
   * OFFERED: this path lists hand-written pivots first and falls back to bare
   * ids, and measured 2026-12-04 at a 16,384-token context it listed a mean
   * of 642 ids — every pivot docs/routing-eval.tsv expects, 63 of 63. What it
   * lacks is descriptions, which a typed head could restore; not done. */
  if (ids) *ids = NULL;
  if (n) *n = 0;
  memset(cat, 0, sizeof *cat);
  if (max_bytes > 0) osint_set_catalogue_budget((int)max_bytes);
  svcs = osint_services_list_bounded(cat);
  if (svcs && ids && n) *n = osint_service_ids_first(cat->shown, ids);
  return svcs;
}

static void recon_note_progress(const char *code, const char *detail, void *user) {
  progress_stage_note((osint_request *)user, "analysis", code, detail);
  fprintf(stderr, "[pipeline] analysis %s: %s\n", code, detail);
}

void osint_pipeline_run(db_handle *shared_db, llm_client *llm,
                        const char *request_id, const char *query_typed,
                        int max_rounds) {
  osint_request *rp = progress_get(request_id);
  if (!rp) return;
  /* The run reads the WIDTH-FOLDED query (pipeline_query_fold): the model,
   * the menu, the shape checks and the grounding all see "090-1234-5678"
   * where the user typed "０９０－１２３４－５６７８", so an entity the model
   * copies out of it is found in it again. What the user typed is what the
   * stored run says they asked; the fold is stated beside it. */
  char *query_fold = pipeline_query_fold(query_typed);
  const char *query = query_fold ? query_fold : query_typed;
  int query_folded = query && query_typed && strcmp(query, query_typed) != 0;
  if (query_folded) {
    char d[2400];
    snprintf(d, sizeof d, "the query was width-folded for routing and analysis "
             "(full-width letters, digits and dashes to ASCII): \"%.1000s\" was "
             "read as \"%.1000s\"", query_typed, query);
    progress_stage_note(rp, "analysis", "query_width_folded", d);
  }
  /* The workspace this run belongs to, read once: its pivots use that
   * workspace's saved keys (dispatch_one). Empty for an ownerless run. */
  char run_tenant[64];
  progress_owner_tenant(request_id, run_tenant, sizeof run_tenant);
  /* This function IS the off-loop thread (searchapi.c spawns it detached), and
   * everything below writes through emit()'s BEGIN/COMMIT. On the caller's
   * shared handle those transactions interleave with the event loop's own
   * BEGIN IMMEDIATE handlers — a concurrent upload's ROLLBACK would discard
   * this investigation's rows, its COMMIT would publish them half-written. The
   * dispatch workers below already each own a connection (db_attach in
   * dispatch_worker); this is the same rule applied to the thread that owns
   * the serial path, the run-summary row and the entity-graph writes. */
  db_handle own;
  db_handle *db = db_worker_open(&own, shared_db);
  /* As in dispatch_worker: attribute this run's shared rows to its workspace
   * (core/intel_attr.h). Never on the shared fallback handle, which other
   * threads write through; dies with the connection.
   *
   * FAILS CLOSED. A workspace's run whose rows cannot be attributed (no own
   * connection, so only the shared fallback handle, or the bind failed) would
   * store its pivot records as unattributed shared rows, readable by every
   * workspace: the leak intel_attr exists to stop. Such a run stores nothing
   * and ends in "error" with the reason stated, never as an empty answer. */
  int attr_rc = db != shared_db ? intel_attr_bind(db, run_tenant)
                                : (intel_attr_is_workspace(run_tenant) ? -1 : 0);
  if (attr_rc < 0) {
    progress_stage_error(rp, "analysis", "attribution_unavailable",
      db == shared_db
        ? "this workspace's search could not open its own database connection, "
          "so the records it would store could not be attributed to the "
          "workspace; nothing was fetched or stored (retry the search)"
        : "the workspace attribution of this search's records could not be "
          "set up on its database connection; nothing was fetched or stored "
          "(retry the search)");
    progress_finish(rp, "error");
    db_worker_close(&own);
    free(query_fold);
    return;
  }
  intel_sink sink = intel_sink_make(db, "osint-search", "legacy");
  if (max_rounds <= 0) max_rounds = 5;

  progress_set_phase(rp, "queued", 5);
  /* One ranker per run: phase-2 rounds and the synthesis reuse the vectors
   * the first view embedded. NULL (no embedding server) = positional views,
   * exactly as before. See core/prompt_rank.h. */
  prompt_rank *prank = prompt_rank_new(query);

  /* ── Phase 1: analysis ─────────────────────────────────────────────── */
  progress_set_phase(rp, "gpt_analyzing", 15);
  osint_catalogue_note cat = {0};
  char **sem_ids = NULL; int sem_n = 0;
  /* BUDGET THE CATALOGUE AGAINST THE SERVER, AND MEASURE THE REST — for BOTH
   * paths. The semantic menu used to go in unbudgeted (60 cards with their
   * descriptions, against a 16k context), so only the fallback could not
   * overflow it.
   *
   * osint_services_list_bounded()'s own budget is a byte constant whose
   * justifying arithmetic went stale: it assumes a "~9 KB few-shot preamble"
   * that is now ~32 KB, so the finished prompt reached 64,674 bytes against
   * an n_ctx of 16,384 tokens and llama-server answered 400 — the failure
   * the user sees as "Degraded investigation ... no entities extracted".
   *
   * Rather than replace one guess with another, this MEASURES: build the
   * prompt once with an EMPTY catalogue to learn what the preamble actually
   * costs today, then hand the catalogue whatever the server's real context
   * leaves over. The measurement is done on every call, so the preamble can
   * grow again without anyone having to remember this comment exists. */
  /* The routing examples nearest this query (plus the spine) when an
   * embedding server is up, else NULL = all of them, as before. Chosen first
   * so the preamble measured below is the preamble actually sent: whatever
   * the retrieval saves goes to the service catalogue. See core/fewshot.h. */
  fewshot_note fsn;
  char *fsblock = fewshot_select(db, query, &fsn);
  if (fsblock) {
    char d[300];
    snprintf(d, sizeof d,
      "the analysis model was shown %d of %d routing examples: %d always "
      "included first (one per main entity type, multi-entity, typos), then "
      "the %d whose query is nearest this one by embedding similarity",
      fsn.chosen, fsn.total, fsn.spine, fsn.by_similarity);
    progress_stage_note(rp, "analysis", "fewshot_examples_selected", d);
    fprintf(stderr, "[pipeline] %s %s\n", request_id, d);
  }
  size_t ctx_chars = llm_ctx_chars(llm, 2048);     /* 2048 reserved for the answer */
  size_t preamble = 0;
  long allow = osint_phase1_menu_budget(ctx_chars, query, fsblock, &preamble);
  osint_menu_info minfo;
  char *svcs = osint_phase1_menu(db, query, (size_t)allow, &cat, &sem_ids,
                                 &sem_n, &minfo);
  if (minfo.ja_sentence)
    progress_stage_note(rp, "analysis", "query_japanese_sentence",
      "the query reads as a Japanese sentence, not a name, and shows no "
      "identifier by its shape: no entity type was guessed for the menu");
  fprintf(stderr, "[pipeline] %s %s catalogue %zu bytes of a %ld-byte budget "
                  "(server ctx ~%zu bytes, preamble %zu measured)\n",
          request_id, minfo.semantic ? "semantic" : "registry-order",
          svcs ? strlen(svcs) : (size_t)0, allow, ctx_chars, preamble);
  { /* What the derived-pivot section of the menu held, on the record. */
    char d[320];
    if (minfo.derived > 0)
      snprintf(d, sizeof d,
        "the analysis model was also shown %d scheduled source%s that answer a "
        "search live (derived pivots), the closest to this query among those on "
        "a platform whose search filter is measured", minfo.derived,
        minfo.derived == 1 ? "" : "s");
    else if (minfo.semantic)
      snprintf(d, sizeof d, "no derived pivot was offered to the analysis "
               "model: %s", minfo.derived < 0 ? minfo.derived_why
               : minfo.derived_why[0] ? minfo.derived_why
               : "none of the nearest scheduled sources is on a measured "
                 "search platform");
    else
      snprintf(d, sizeof d, "no derived pivot was offered to the analysis "
               "model: the service index is unavailable (registry-order menu)");
    progress_stage_note(rp, "analysis", "derived_pivots", d);
    fprintf(stderr, "[pipeline] %s %s\n", request_id, d);
  }
  char *p1 = prompt_analysis_with(query, svcs ? svcs : "", fsblock);
  free(fsblock);
  /* The size of the request we are about to make, on the record. The analysis
   * call failed for months with "request (207353 tokens) exceeds the available
   * context size (16384 tokens)" and the only place that number existed was
   * llama-server's own log, which nobody was reading — the C side saw a NULL
   * and moved on. A byte count next to the outcome makes a context overflow
   * legible from the server log alone. */
  fprintf(stderr, "[pipeline] %s analysis prompt %zu bytes "
                  "(service catalogue: %d of %d entity-pivot services, %s)\n",
          request_id, p1 ? strlen(p1) : (size_t)0, cat.shown, cat.total,
          cat.descriptions ? "with descriptions" : "ids only");
  /* Routing from a partial menu is a bounded view, and rule 2 says a bounded
   * view states its bound where the consumer can see it — the model gets it
   * in-band inside the catalogue text, and the USER gets it here. */
  /* cat.total == 0 means the catalogue could not be built at all (OOM), not
   * that it was bounded — reporting "shown 0 of 0 services" would be a
   * confident statement about a measurement that never happened. */
  if (cat.total > 0 && (cat.truncated || !cat.descriptions)) {
    char d[480];
    if (minfo.semantic)
      /* Still a subset, so still disclosed — but say HOW it was chosen. "the
       * 60 closest to your query" and "the first 60 in registry order" are
       * both bounded views and a reader must not have to guess which one
       * produced the answer. */
      if (minfo.typed > 0)
        snprintf(d, sizeof d,
          "the analysis model was shown %d of %d registered entity-pivot "
          "services, with their descriptions: %d because they are labelled "
          "as taking the entity type the query shows (%s%s), the other %d "
          "selected by embedding similarity to the query; routing was chosen "
          "from that subset",
          cat.shown, cat.total, minfo.typed, minfo.types,
          minfo.guessed ? " — a guess from a short run of plain words" : "",
          cat.shown - minfo.typed);
      else
      snprintf(d, sizeof d,
        "the analysis model was shown %d of %d registered entity-pivot "
        "services, selected by embedding similarity to this query (not "
        "registry order) and listed with their descriptions; routing was "
        "chosen from that subset",
        cat.shown, cat.total);
    else
      snprintf(d, sizeof d,
        "the analysis model was shown %d of %d registered entity-pivot services%s "
        "(prompt budget, JO_PROMPT_SERVICE_CATALOGUE_CHARS); routing was chosen "
        "from that subset",
        cat.shown, cat.total,
        cat.descriptions ? "" : " as bare ids, descriptions omitted");
    progress_stage_note(rp, "analysis", "service_catalogue_bounded", d);
  }
  char *m1 = prompt_to_messages(p1);
  free(p1);
  /* Constrain routing to the LIVE registry: the schema's service enums are
   * rebuilt from the registered services every run, so newly-added collectors
   * are immediately recommendable and removed ones can't be hallucinated —
   * and bounded to the SAME set the catalogue above printed (see
   * osint_service_id_array()). The enum is the model's permitted vocabulary
   * and the catalogue is its briefing; if the budget trimmed the briefing, the
   * vocabulary is trimmed with it rather than inviting a name we never
   * explained. */
  /* The vocabulary must be the set that was BRIEFED, whichever path produced
   * it — an enum of the first `cat.shown` in registry order would not overlap
   * the semantically-chosen menu at all. */
  char *dynschema = sem_n > 0
      ? osint_analysis_schema_dynamic_ids((const char *const *)sem_ids, sem_n)
      : NULL;
  if (!dynschema) dynschema = osint_analysis_schema_dynamic_limited(cat.shown);
  const char *aschema = dynschema ? dynschema : schema_load("osint_analysis");
  llm_status ast = LLM_ERR_BAD_REQUEST;
  long ahttp = 0;
  /* Pinned to its own slot when the server runs two or more (launch.sh
   * --parallel): the analysis prompt's fixed head is identical for every
   * search (core/prompts.c), and a slot that only ever holds it keeps that
   * head cached between searches. */
  char *araw = m1 ? llm_chat_slot(llm, m1, aschema, 2048, 0.2, llm_timeout_ms(),
                                  &ast, &ahttp, llm_analysis_slot(llm))
                  : NULL;
  free(dynschema);
  free(m1);
  cJSON *analysis = extract_json(araw);
  /* THE WHOLE POINT OF THIS BLOCK. `analysis == NULL` used to flow straight on
   * into "zero entities", one fallback corpus lookup and a run that reported
   * every phase as though it had happened. It is now named on the record
   * before anything downstream consumes it, so an unreachable llama-server and
   * a model that ran and found nothing are never again the same payload. The
   * run DOES continue — the corpus lookup below is real data and worth having
   * — but it continues as an explicitly degraded run. */
  note_llm_stage(rp, "analysis", llm->base_url, ast, ahttp, araw,
                 analysis != NULL);
  free(araw);
  cJSON *qents = analysis ? cJSON_GetObjectItem(analysis, "entities") : NULL;
  if (!qents || !cJSON_IsArray(qents)) qents = NULL;
  cJSON *rec = analysis ? cJSON_GetObjectItem(analysis, "recommended_services") : NULL;
  int chain_reason = analysis &&
    cJSON_IsTrue(cJSON_GetObjectItem(analysis, "chain_reason"));

  /* Deterministic checks BEFORE anything reads the entities — the progress
   * record, the task list, the round menus, the entity graph and the stored
   * run row all take them from `qents`, so an invented entity dropped here
   * reaches none of them. See reconcile_entities(). */
  /* A bare shaped query with no usable analysis (the model is down, or said
   * nothing) still has an entity: reconcile_entities() needs a list to put
   * it in. The stage error recorded above stands — the run is still
   * degraded; it is just no longer reduced to one keyword lookup. */
  if (!qents && route_shape_type(query)) {
    if (!analysis) analysis = cJSON_CreateObject();
    if (analysis) {
      cJSON_DeleteItemFromObject(analysis, "entities");
      qents = cJSON_AddArrayToObject(analysis, "entities");
    }
  }
  if (qents) reconcile_entities(query, qents, rec, recon_note_progress, rp);
  int ne = qents ? cJSON_GetArraySize(qents) : 0;
  if (ne > 0) {
    const char **vals = malloc(sizeof(char *) * ne);
    const char **tys  = malloc(sizeof(char *) * ne);
    for (int i = 0; i < ne; i++) {
      cJSON *e = cJSON_GetArrayItem(qents, i);
      cJSON *v = cJSON_GetObjectItem(e, "value");
      cJSON *ty = cJSON_GetObjectItem(e, "type");
      vals[i] = (v && cJSON_IsString(v)) ? v->valuestring : "";
      tys[i]  = (ty && cJSON_IsString(ty)) ? ty->valuestring : "unknown";
    }
    progress_set_entities(rp, vals, tys, ne);
    free(vals); free(tys);
  }
  cJSON *an = analysis ? cJSON_GetObjectItem(analysis, "analysis") : NULL;
  progress_set_thinking(rp, (an && cJSON_IsString(an)) ? an->valuestring : "");

  /* ── Phase 2: assign services ──────────────────────────────────────── */
  progress_set_phase(rp, "services_assigned", 20);
  strset executed = {0};
  tasklist tasks = {0};
  for (int i = 0; i < ne; i++) {
    cJSON *e = cJSON_GetArrayItem(qents, i);
    cJSON *v = cJSON_GetObjectItem(e, "value");
    const char *ev = (v && cJSON_IsString(v)) ? v->valuestring : NULL;
    cJSON *et = cJSON_GetObjectItem(e, "type");
    const char *ety = (et && cJSON_IsString(et)) ? et->valuestring : "unknown";
    cJSON *esv = cJSON_GetObjectItem(e, "services");
    cJSON *use = (esv && cJSON_IsArray(esv) && cJSON_GetArraySize(esv) > 0)
                 ? esv : rec;
    if (use && cJSON_IsArray(use)) {
      cJSON *s;
      cJSON_ArrayForEach(s, use)
        if (cJSON_IsString(s)) add_task(&tasks, &executed, s->valuestring, ev, ety);
    }
    add_task(&tasks, &executed, "JP_CORPUS_LOOKUP", ev, ety);
  }
  /* The fallback that made "services are not attributed" look like a routing
   * bug. With no entities there is nothing to route, so the investigation
   * collapses to ONE keyword lookup on the raw query string — and that is a
   * materially different thing from the multi-service entity pivot the UI
   * advertises. Whether we got here because the analysis failed or because a
   * working model genuinely found no entity, the user is owed the distinction
   * between "one service was the right answer" and "one service is all we
   * could manage". */
  /* Type "question": JP_CORPUS_LOOKUP then routes it through the service index
   * to EVERY scheduled source related by meaning (no count cap, a similarity
   * floor) and reads those sources' stored records — scheduled feeds cannot
   * be dispatched on a question, but their records answer it. Without an
   * embedding server it is the same single keyword search as before. */
  if (tasks.n == 0 && query && *query) {
    add_task(&tasks, &executed, "JP_CORPUS_LOOKUP", query, "question");
    progress_stage_error(rp, "services_assigned", "no_entities_extracted",
      "no entities came out of the analysis stage, so no pivot could be "
      "dispatched; falling back to JP_CORPUS_LOOKUP over the stored corpus, "
      "routed to the related sources by meaning when the service index can "
      "answer, else a keyword search on the raw query text");
  }
  assign_services(rp, &tasks);

  /* ── Phase 3: dispatch round 0 ─────────────────────────────────────── */
  progress_set_phase(rp, "agents_working", 25);
  cJSON *results = cJSON_CreateArray();
  cJSON *discovered = cJSON_CreateArray();   /* for searchIngest step-2 */
  run_tasks(rp, db, llm, &sink, &tasks, results, run_tenant);
  progress_set_phase(rp, "preliminary_results", 60);
  tasklist_free(&tasks);

  /* ── Phases 4+: recursive follow-up rounds ─────────────────────────── */
  int need_more = chain_reason, round = 0;
  /* Opt-in entity review (progress.h): read once; off = today's run. */
  int review_on = progress_review_enabled(rp), cancelled = 0;
  while (need_more && round < max_rounds) {
    round++;
    progress_set_round(rp, round);
    int pct = 60 + round * 6; if (pct > 85) pct = 85;
    progress_set_phase(rp, "followup_analyzing", pct);

    /* The results take at most 60% of what the context leaves, so the
     * round's menu (measured against this view in round_menu_build) keeps
     * the rest. */
    char stage_r[32];
    snprintf(stage_r, sizeof stage_r, "followup_round_%d", round);
    char *rprobe = prompt_phase2(query, "", "");
    size_t rbudget = results_view_budget(llm, 2048, rprobe ? strlen(rprobe) : 0, 60);
    free(rprobe);
    view_fit rfit;
    char *rj = results_view_for_prompt(results, prank, rbudget, &rfit);
    note_view_fit(rp, stage_r, &rfit);
    round_menu rm;
    round_menu_build(&rm, db, llm, request_id, round, query, rj, qents,
                     discovered);
    char *p2 = prompt_phase2(query, rj, rm.menu ? rm.menu : "");
    /* rj is kept: it is what this round was SHOWN, and what an entity the
     * round proposes has to be found in (chain_entity_grounded). */
    char *m2 = prompt_to_messages(p2);
    free(p2);
    { char stage[32], d[400];
      snprintf(stage, sizeof stage, "followup_round_%d", round);
      snprintf(d, sizeof d,
        rm.semantic
          ? "the model was shown %d of %d entity-pivot services for this round, "
            "selected by embedding similarity to the original query plus the "
            "entities discovered so far; it could only chain to those%s"
          : "the model was shown %d of %d entity-pivot services for this round "
            "in registry order (the service index was unavailable), not a menu "
            "chosen from the entities discovered so far%s",
        rm.cat.shown, rm.cat.total,
        rm.schema ? "" : " — and no schema could be built, so its choice was "
                         "not constrained to that menu");
      progress_stage_note(rp, stage, "followup_menu", d); }
    llm_status p2st = LLM_ERR_BAD_REQUEST;
    long p2http = 0;
    char *p2raw = m2 ? llm_chat_ex(llm, m2, rm.schema, 2048, 0.2, llm_timeout_ms(),
                                   &p2st, &p2http) : NULL;
    free(m2);
    round_menu_free(&rm);
    cJSON *ph2 = extract_json(p2raw);
    /* Per ROUND, not once for the loop. A run that pivots successfully for two
     * rounds and then loses the model has done two thirds of an investigation,
     * and reporting that as a clean stop at round 2 would overstate it exactly
     * as badly as the phase-1 hole did. The stage name carries the round so
     * three failures read as three, not as one repeated. */
    { char stage[32];
      snprintf(stage, sizeof stage, "followup_round_%d", round);
      note_llm_stage(rp, stage, llm->base_url, p2st, p2http, p2raw,
                     ph2 != NULL); }
    free(p2raw);
    cJSON *chain = ph2 ? cJSON_GetObjectItem(ph2, "chain_services") : NULL;

    strset rexec = {0};
    tasklist rtasks = {0};
    if (chain && cJSON_IsArray(chain)) {
      cJSON *c;
      cJSON_ArrayForEach(c, chain) {
        cJSON *ce = cJSON_GetObjectItem(c, "entity");
        const char *cev = (ce && cJSON_IsString(ce)) ? ce->valuestring : NULL;
        cJSON *cet = cJSON_GetObjectItem(c, "entity_type");
        const char *cety = (cet && cJSON_IsString(cet)) ? cet->valuestring : "unknown";
        cJSON *cs = cJSON_GetObjectItem(c, "source_service");
        const char *csrc = (cs && cJSON_IsString(cs)) ? cs->valuestring : "phase2";
        if (cev && !chain_entity_grounded(cev, rj, query)) {
          char stage[32], d[400];
          snprintf(stage, sizeof stage, "followup_round_%d", round);
          snprintf(d, sizeof d,
            "the model proposed pivoting on \"%.120s\" (%.24s), which occurs "
            "neither in the results this round was shown nor in the query; it "
            "was dropped as invented — not dispatched, and not recorded as "
            "discovered", cev, cety);
          progress_stage_note(rp, stage, "chained_entity_not_in_results", d);
          fprintf(stderr, "[pipeline] %s %s: %s\n", request_id, stage, d);
          continue;
        }
        progress_add_discovered(rp, cev ? cev : "", cety, csrc);
        if (cev) {
          cJSON *de = cJSON_CreateObject();
          cJSON_AddStringToObject(de, "value", cev);
          cJSON_AddStringToObject(de, "type", cety);
          cJSON_AddStringToObject(de, "discovered_by", csrc);
          cJSON_AddItemToArray(discovered, de);
        }
        cJSON *csv = cJSON_GetObjectItem(c, "service");
        if (csv && cJSON_IsString(csv) && cev) {
          int before = rtasks.n;
          add_task(&rtasks, &executed, csv->valuestring, cev, cety);
          if (rtasks.n > before) {
            char *el = lower_dup(cev);
            char jk[256]; snprintf(jk, sizeof jk, "JP_CORPUS_LOOKUP|%s", el);
            free(el);
            if (!strset_has(&executed, jk)) {
              strset_add(&executed, jk);
              task_push(&rtasks, "JP_CORPUS_LOOKUP", cev, cety);
            }
          }
        }
      }
    }
    strset_free(&rexec);
    free(rj);
    if (rtasks.n == 0) { tasklist_free(&rtasks); cJSON_Delete(ph2); break; }
    if (review_on) {
      int kept = 0;
      int act = review_round(rp, round, &rtasks, discovered, &kept);
      if (act == PROGRESS_REVIEW_FINISH || act == PROGRESS_REVIEW_CANCEL ||
          rtasks.n == 0) {
        cancelled = act == PROGRESS_REVIEW_CANCEL;
        tasklist_free(&rtasks); cJSON_Delete(ph2); break;
      }
      progress_set_phase(rp, "followup_analyzing", pct);
    }
    assign_services(rp, &rtasks);
    run_tasks(rp, db, llm, &sink, &rtasks, results, run_tenant);
    tasklist_free(&rtasks);
    need_more = ph2 && cJSON_IsTrue(cJSON_GetObjectItem(ph2, "needs_newphase"));
    cJSON_Delete(ph2);
  }
  free(svcs);
  service_vec_free_ids(sem_ids, sem_n);

  /* ── Aggregate + complete ──────────────────────────────────────────── */
  progress_set_phase(rp, "aggregating", 90);
  int total = cJSON_GetArraySize(results), ok = 0;
  cJSON *r;
  cJSON_ArrayForEach(r, results)
    if (cJSON_IsTrue(cJSON_GetObjectItem(r, "success"))) ok++;
  int uniq = ne;                       /* query entities in scope (approx) */
  /* Counts template — kept only as a fallback so `synthesis` is never blank
   * when the LLM call below is unavailable (offline) or returns nothing.
   *
   * It USED TO BE INDISTINGUISHABLE from a real narrative conclusion: same
   * field, same prose register, no marker. A reader of /api/search/results had
   * no way to know whether "0 returned data" was an analyst's finding or the
   * string we print when the analyst never showed up. The banner below is
   * appended when — and only when — the synthesis call failed, and it names
   * which of the two this is. */
  char synth_fallback[640];
  snprintf(synth_fallback, sizeof synth_fallback,
    "Investigated \"%s\". Ran %d service call(s) across %d round(s); "
    "%d returned data. %d unique entit%s in scope.",
    query, total, round + 1, ok, uniq, uniq == 1 ? "y" : "ies");

  /* Final analysis: hand the full gathered results to the LLM and let it write
   * a narrative conclusion that answers the query from the data actually
   * collected (replaces the old static counts string). Plain prose, so no
   * schema. Any failure falls back to the counts template. */
  char *synth_llm = NULL;
  if (cancelled) {
    /* Stopped by its owner at a review: no synthesis was asked for, and the
     * summary says so instead of reading as an analysis. */
    size_t used = strlen(synth_fallback);
    snprintf(synth_fallback + used, sizeof synth_fallback - used,
      " [CANCELLED: the owner stopped this run at the entity review of round "
      "%d; no narrative analysis was asked for.]", round);
  } else {
    /* The synthesis had no budget at all: the same view as the rounds, sent
     * whatever its size. Fitted to the context now, 1024 tokens kept for the
     * answer (the max_tokens below). */
    char *sprobe = prompt_synthesis(query, "");
    size_t sbudget = results_view_budget(llm, 1024, sprobe ? strlen(sprobe) : 0, 90);
    free(sprobe);
    view_fit sfit;
    char *rj = results_view_for_prompt(results, prank, sbudget, &sfit);
    note_view_fit(rp, "synthesis", &sfit);
    char *ps = rj ? prompt_synthesis(query, rj) : NULL;
    free(rj);
    char *ms = ps ? prompt_to_messages(ps) : NULL;
    free(ps);
    llm_status sst = LLM_ERR_BAD_REQUEST;
    long shttp = 0;
    char *raw = ms ? llm_chat_ex(llm, ms, NULL, 1024, 0.3, llm_timeout_ms(), &sst, &shttp)
                   : NULL;
    free(ms);
    if (raw) {                                   /* trim; keep if non-empty */
      char *t = raw;
      while (*t && isspace((unsigned char)*t)) t++;
      size_t L = strlen(t);
      while (L > 0 && isspace((unsigned char)t[L - 1])) t[--L] = '\0';
      if (*t) synth_llm = strdup(t);
      free(raw);
    }
    if (!synth_llm) {
      note_llm_stage(rp, "synthesis", llm->base_url, sst, shttp, NULL,
                     0 /* nothing usable came back either way */);
      /* Say it IN the field a reader actually reads. A degradation flag they
       * have to go looking for is not the same as the summary itself admitting
       * it is a row count and not an analysis. */
      size_t used = strlen(synth_fallback);
      snprintf(synth_fallback + used, sizeof synth_fallback - used,
        " [DEGRADED: no narrative analysis was produced — the LLM synthesis "
        "step failed (%s). This is a generated count of what ran, not a "
        "conclusion drawn from the data.]", llm_status_code(sst));
    }
  }
  const char *synth = synth_llm ? synth_llm : synth_fallback;

  /* The degradation record travels with the RESULTS too, not just on the
   * progress envelope. /api/search/results/:id is what a client reads once the
   * SSE stream has closed, and searchapi.c's restart path rebuilds a payload
   * from the stored row alone — so the flag has to be inside `results` or the
   * answer gets rosier the further you are from the run. */
  char *serr_json = progress_stage_errors_json(rp);
  int degraded = progress_is_degraded(rp);

  cJSON *res = cJSON_CreateObject();
  cJSON_AddStringToObject(res, "query", query_typed);
  if (query_folded) cJSON_AddStringToObject(res, "query_routed", query);
  cJSON_AddItemToObject(res, "services", cJSON_Duplicate(results, 1));
  cJSON_AddStringToObject(res, "synthesis", synth);   /* cJSON copies it */
  cJSON_AddBoolToObject(res, "degraded", degraded);
  { cJSON *se = serr_json ? cJSON_Parse(serr_json) : NULL;
    cJSON_AddItemToObject(res, "stage_errors", se ? se : cJSON_CreateArray()); }
  char *rjson = cJSON_PrintUnformatted(res);
  cJSON_Delete(res);
  progress_set_results(rp, rjson);
  free(rjson);
  progress_finish(rp, cancelled ? "cancelled" : "completed");

  /* Run-summary row → intel_sink (port of searchIngest item[0]; per-service
   * rows already persisted live by osint_dispatch's dual sink). */
  char uid[128];
  snprintf(uid, sizeof uid, "osint-search|run:%s", request_id);
  char title[320];
  snprintf(title, sizeof title, "OSINT search: %s", query_typed);
  char nowiso[32];
  jo_iso_now_s(nowiso, sizeof nowiso);
  cJSON *props = cJSON_CreateObject();
  cJSON_AddStringToObject(props, "query", query_typed);
  if (query_folded) cJSON_AddStringToObject(props, "query_routed", query);
  cJSON_AddStringToObject(props, "phase", cancelled ? "cancelled" : "completed");
  cJSON_AddNumberToObject(props, "rounds", round);
  if (qents) cJSON_AddItemToObject(props, "entities", cJSON_Duplicate(qents, 1));
  /* Persisted alongside the run so the from-store reconstruction in
   * searchapi_results() can still say the run was degraded after a restart has
   * dropped the in-memory progress record. */
  cJSON_AddBoolToObject(props, "degraded", degraded);
  { cJSON *se = serr_json ? cJSON_Parse(serr_json) : NULL;
    cJSON_AddItemToObject(props, "stage_errors", se ? se : cJSON_CreateArray()); }
  free(serr_json);
  /* EVERY FINDING'S PROVENANCE, on the stored run row (2026-12-07): which
   * pivot, about which entity, what came of it and how it was obtained. The
   * pivots' own rows are the upstream's records and are stored as they came;
   * this row is the one the run's graph edges name as their evidence, so it
   * is where "how do we know" has to be readable after the in-memory results
   * are gone. One entry per service result, none dropped. */
  { cJSON *fs = cJSON_AddArrayToObject(props, "findings");
    const cJSON *r;
    cJSON_ArrayForEach(r, results) {
      cJSON *f = cJSON_CreateObject();
      static const char *const K[] = { "name", "entity", "entity_type", "outcome",
                                        "outcome_why", "record_count", "provenance" };
      for (size_t k = 0; k < sizeof K / sizeof *K; k++) {
        const cJSON *x = cJSON_GetObjectItem(r, K[k]);
        if (x) cJSON_AddItemToObject(f, K[k], cJSON_Duplicate(x, 1));
      }
      cJSON_AddItemToArray(fs, f);
    } }
  char *pj = cJSON_PrintUnformatted(props);
  cJSON_Delete(props);

  /* The run row IS the investigation — the query, the entities it was about
   * and the synthesis — so it is written under the tenant that started it, not
   * the shared corpus tenant. Under 'legacy' every workspace could list it
   * through /api/intel/items. Its uid is unique per run, so scoping it cannot
   * make two tenants' rows collide at the upsert (which never rewrites
   * tenant_id). Pivot records stay in the shared corpus: their uid is
   * source|key and is shared between tenants by construction. */
  char owner[64];
  progress_owner_tenant(request_id, owner, sizeof owner);
  intel_sink run_sink = intel_sink_make(db, "osint-search", owner[0] ? owner : "legacy");
  intel_item it = {0};
  it.uid = uid;
  it.title = title;
  it.summary = synth;
  it.body = synth;
  it.record_type = "osint_search_run";
  it.published_at = nowiso;
  it.properties_json = pj;
  it.tags_json = "[\"osint-search\"]";
  run_sink.emit(&run_sink, &it);
  intel_sink_free(&run_sink);
  free(pj);
  /* Only now. `synth` aliases synth_llm, and it is still the summary/body of
   * the run-summary row emitted just above. Freeing it at the cJSON copy —
   * where it used to happen — left it.summary/it.body pointing into freed
   * heap, so the row persisted for this run carried whatever the allocator
   * had since put there instead of the synthesis. */
  free(synth_llm);

  /* searchIngest.js step-2: entity graph via the SAME es_* surface the NER
   * enricher uses (one path). seeds = query entities (field 'query', 0.9);
   * discovered = phase-2 pivots (field service:<by>, 0.6); edges are
   * recorded per finding — record_findings_graph(), which replaced the
   * seed x discovered `pivot_discovered` links on 2026-12-07. */
  {
    char **seeds = NULL; int nseed = 0, cseed = 0;
    for (int i = 0; i < ne; i++) {
      cJSON *e = cJSON_GetArrayItem(qents, i);
      cJSON *v = cJSON_GetObjectItem(e, "value");
      cJSON *ty = cJSON_GetObjectItem(e, "type");
      if (!v || !cJSON_IsString(v) || !v->valuestring[0]) continue;
      char *id = es_upsert_entity(db,
        (ty && cJSON_IsString(ty)) ? ty->valuestring : "unknown",
        v->valuestring);
      if (!id) continue;
      es_add_mention(db, id, uid, "osint-search", v->valuestring,
                     "query", threshold_get("mention_prior_query"), "osint-search");
      if (nseed == cseed) {
        int nc = cseed ? cseed * 2 : 8;
        char **ns = realloc(seeds, sizeof(char *) * (size_t)nc);
        if (!ns) { free(id); continue; }   /* the mention above is stored */
        seeds = ns; cseed = nc;
      }
      seeds[nseed++] = id;
    }
    int nd = cJSON_GetArraySize(discovered);
    for (int i = 0; i < nd; i++) {
      cJSON *e = cJSON_GetArrayItem(discovered, i);
      cJSON *v = cJSON_GetObjectItem(e, "value");
      if (!v || !cJSON_IsString(v) || !v->valuestring[0]) continue;
      cJSON *ty = cJSON_GetObjectItem(e, "type");
      cJSON *by = cJSON_GetObjectItem(e, "discovered_by");
      char fld[160];
      snprintf(fld, sizeof fld, "service:%s",
               (by && cJSON_IsString(by)) ? by->valuestring : "phase2");
      char *id = es_upsert_entity(db,
        (ty && cJSON_IsString(ty)) ? ty->valuestring : "unknown",
        v->valuestring);
      if (!id) continue;
      es_add_mention(db, id, uid, "osint-search", v->valuestring,
                     fld, threshold_get("mention_prior_discovered"), "osint-search");
      free(id);
    }
    for (int sx = 0; sx < nseed; sx++) free(seeds[sx]);
    free(seeds);
    /* Edges per finding, not seed x discovered (record_findings_graph). */
    int unbacked = 0;
    int edges = record_findings_graph(db, results, discovered, uid, &unbacked);
    fprintf(stderr, "[pipeline] %s graph: %d reported_by edge(s), %d "
                    "discovered entit%s with no backing finding (no edge)\n",
            request_id, edges, unbacked, unbacked == 1 ? "y" : "ies");
  }
  cJSON_Delete(discovered);
  cJSON_Delete(results);
  if (analysis) cJSON_Delete(analysis);
  strset_free(&executed);
  intel_sink_free(&sink);          /* make() heap-allocates; nothing freed it */
  if (prank)
    fprintf(stderr, "[pipeline] %s prompt record selection: %s, %ld text(s) "
                    "embedded\n", request_id,
            prompt_rank_active(prank) ? "similarity to query"
                                      : "positional (embedding failed)",
            prompt_rank_sent(prank));
  prompt_rank_free(prank);
  db_worker_close(&own);           /* no-op if we fell back to shared_db */
  fprintf(stderr, "[pipeline] %s done: %d svc, %d ok, %d round(s)%s\n",
          request_id, total, ok, round + 1,
          degraded ? " DEGRADED (see stage_errors)" : "");
  free(query_fold);
}

char *osint_suggest_db(db_handle *db, llm_client *llm, const char *query) {
  /* Native /completion path (raw few-shot prompt + GBNF), NOT llm_chat:
     prompt_suggestions() is a completion-style few-shot prompt. Routed
     through a chat template, the template's scaffolding (role markers, and
     a reasoning model's thinking block) primes tokens that the suggestions
     grammar masks away, collapsing generation into dot-spam. Raw
     /completion has no template wrapper, so the grammar agrees with the
     model's natural continuation (launch.sh's suggest server runs
     qwen2.5-1.5b-instruct, models/.choice-suggest). */
  char *p = prompt_suggestions(query);
  const char *grammar = grammar_load("suggestions");
  /* The exact-response cache (core/llmcache.h): off unless
   * JO_LLM_CACHE_TTL_SEC is set, and then keyed on the model the server says
   * it serves plus every byte of the request that shapes the answer. */
  char model[256], key[65] = "";
  int cacheable = db && p && llmcache_ttl() > 0 &&
                  llmcache_model(llm, model, sizeof model) == 0;
  char *out = NULL;
  if (cacheable) {
    char params[160];
    snprintf(params, sizeof params,
             "completion|max_tokens=1024|temperature=0.3|grammar=%016llx",
             vecindex_hash(grammar ? grammar : ""));
    llmcache_key_prompt(p, params, key);
    cacheable = key[0] != 0;
    if (cacheable) out = llmcache_get(db, model, key);
  }
  int hit = out != NULL;
  if (!out) out = llm_complete(llm, p, grammar, 1024, 0.3, 20000);
  free(p);
  cJSON *arr = extract_json(out);            /* tolerant; may be [...] too */
  if (!arr && out) arr = cJSON_Parse(out);
  /* Only an answer that parsed into suggestions is worth reusing; a broken
   * one cached would be served broken for the whole TTL. */
  if (cacheable && !hit && arr && cJSON_IsArray(arr) && cJSON_GetArraySize(arr) > 0)
    llmcache_put(db, model, key, out);
  free(out);
  cJSON *result = cJSON_CreateArray();
  if (arr && cJSON_IsArray(arr)) {
    int i = 0; cJSON *s;
    cJSON_ArrayForEach(s, arr) {
      if (i++ >= 9) break;  /* exhaustive-ok: LLM-generated query suggestions for the search box, not collected records */
      if (cJSON_IsString(s)) cJSON_AddItemToArray(result, cJSON_CreateString(s->valuestring));
    }
  }
  if (arr) cJSON_Delete(arr);
  char *rs = cJSON_PrintUnformatted(result);
  cJSON_Delete(result);
  return rs ? rs : strdup("[]");
}
