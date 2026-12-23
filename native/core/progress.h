/* core/progress.h — faithful port of server/src/osint/progressTracker.js.
 *
 * In-memory per-request OSINT-search progress. A process-global registry
 * keyed by request_id holds one `osint_request` per in-flight search; the
 * pipeline (worker thread) mutates it through the setters below and the SSE
 * handler (httpd thread) snapshots it with progress_to_json().
 *
 * THREAD SAFETY: a single global pthread_mutex guards the registry AND every
 * field of every request (one lock, coarse — the mutation rate is low and the
 * critical sections are tiny). progress_get() returns a stable pointer (entries
 * are never freed for the process lifetime, only the oldest *finished* one is
 * dropped past a 200-cap exactly like the JS Map eviction), so callers may hold
 * it across calls; all access goes back through the lock inside each function.
 *
 * NO EVENT EMITTER. The JS RequestProgress is an EventEmitter that emits
 * 'update'/'done'. In C there is no push: the SSE request handler polls
 * progress_to_json() on HS_EV_POLL and diffs/streams the fresh snapshot
 * itself (and treats the snapshot's `done` flag as the JS 'done'/close event).
 *
 * progress_to_json() output matches progressTracker.js toJSON() field-for-
 * field (request_id, query, phase, progress_percent, gpt_thinking,
 * total_results, preliminary_findings, created_at, updated_at, entities,
 * services_assigned, services, stats, phase_history, current_round,
 * max_rounds, awaiting_user_action, discovered_entities, confirmed_entities,
 * all_entities, and `results` ONLY when set) — the exact shape the SSE route
 * and utils/searchIngest.js consume. Returned string is heap-allocated; the
 * caller frees() it.
 *
 * Two fields are ADDITIVE to that shape and have no JS counterpart:
 * `degraded` (bool) and `stage_errors` (array). They exist because the JS
 * original had no way to say "a stage of this run did not happen" either, and
 * inheriting that hole is not parity worth keeping — see progress_stage_error
 * below. Both are always present, so a consumer never has to distinguish
 * "not degraded" from "this server is too old to tell you". */
#ifndef JO_PROGRESS_H
#define JO_PROGRESS_H
#include <stddef.h>

typedef struct osint_request osint_request;

/* createRequest(requestId, query, maxRounds). max_rounds<=0 -> default 5
 * (mirrors the JS `maxRounds = 5` default). If request_id already exists the
 * existing request is returned unchanged. Never returns NULL except OOM. */
osint_request *progress_create(const char *request_id, const char *query,
                               int max_rounds);

/* getRequest(requestId) -> the request, or NULL if unknown. */
osint_request *progress_get(const char *request_id);
/* Copy the owner tenant of `request_id` into out (empty when ownerless or
 * unknown). Locked copy: the record may be evicted after the call returns. */
void progress_owner_tenant(const char *request_id, char *out, size_t n);

/* setPhase(phase, percent): unknown phase -> "unknown"; pass percent<0 to
 * skip the percent update (JS `Number.isFinite(percent)` guard). Appends a
 * phase_history entry. */
void progress_set_phase(osint_request *r, const char *phase, int percent);

/* setThinking(t): NULL -> "" (JS `String(t || '')`). */
void progress_set_thinking(osint_request *r, const char *thinking);

/* setEntities(list): replaces entities[] with `n` {value,type} pairs. The
 * arrays are borrowed (copied internally). */
void progress_set_entities(osint_request *r, const char *const *values,
                           const char *const *types, int n);

/* assignServices(names): sets services_assigned[] and adds any missing
 * service rows (status="pending", is_followup = current_round>0). */
void progress_assign_services(osint_request *r, const char *const *names,
                              int n);

/* serviceStatus(name, status, message, results_count, entities): updates (or
 * creates) the service row, then recomputes stats. Pass message/entities
 * NULL to leave them unchanged; results_count<0 to leave it unchanged
 * (JS `!= null` / `Number.isFinite` guards). */
void progress_service_status(osint_request *r, const char *name,
                             const char *status, const char *message,
                             int results_count, const char *entities);

/* Record that a NON-SERVICE stage of the run failed or ran degraded, and mark
 * the whole request degraded.
 *
 * WHY THIS EXISTS. A service that fails already has somewhere to say so: its
 * row goes status="failed" with a status_message, and stats.failed_services
 * counts it. The stages BETWEEN the service calls had nowhere. When
 * llama-server was not running, core/pipeline.c's phase-1 analysis call
 * returned NULL, the pipeline extracted zero entities, fell back to a single
 * JP_CORPUS_LOOKUP on the raw query string — and then walked the whole normal
 * phase ladder (gpt_analyzing → services_assigned → agents_working →
 * aggregating → completed) and finished at 100%. Nothing in the snapshot, the
 * SSE stream or /api/search/results said the analysis had never happened; a
 * dead model host and a model that ran and found nothing produced an
 * identical, confidently-complete-looking payload. That is precisely the
 * silent success house rule 1 forbids.
 *
 * `stage` is where it happened ("analysis", "followup_round_2", "synthesis"),
 * `code` is a stable machine token the client can branch on (e.g.
 * "llm_unreachable", "llm_unusable_output", "no_entities_extracted"), `detail`
 * is human prose. NULL fields become "". Duplicates are kept: three rounds
 * failing the same way is a different fact from one round failing.
 *
 * The run may still PROCEED after one of these — a corpus lookup is better
 * than nothing — but it is then reported as `degraded:true` with these rows
 * attached, never as a completed investigation. */
void progress_stage_error(osint_request *r, const char *stage,
                          const char *code, const char *detail);

/* Same array, severity "notice": something the consumer must be told but that
 * did NOT stop the stage from doing its job — the canonical case being a
 * prompt that could only show the model part of the service catalogue
 * (docs/SOURCE_EXHAUSTIVENESS.md: a bounded view must state its bound).
 *
 * It is deliberately NOT an error, and does not set `degraded`. Every run on
 * this registry bounds its catalogue, so folding that into the degraded flag
 * would raise it on every single search — and a flag that is always on is one
 * nobody reads when a real failure happens. Same reasoning as the `stored=`
 * metric in CLAUDE.md rule 4b: a metric that cries wolf on every ordinary run
 * stops carrying information. */
void progress_stage_note(osint_request *r, const char *stage,
                         const char *code, const char *detail);

/* 1 once any stage row of severity "error" has been recorded. A run carrying
 * only notices is NOT degraded. */
int progress_is_degraded(osint_request *r);

/* The recorded stage errors as a JSON array string ("[]" when none), for
 * embedding in the results payload and the persisted run row so the
 * reconstructed-from-store answer is not a rosier account of the run than the
 * live one was. CALLER FREES. NULL only on OOM / r==NULL. */
char *progress_stage_errors_json(osint_request *r);

/* setRound(r). */
void progress_set_round(osint_request *r, int round);

/* addDiscovered(value, type, discoveredBy): dedup on (value,type) — exact
 * match like the JS — then rebuilds all_entities (case-insensitive dedup on
 * `type|lower(value)` over entities ++ discovered_entities). discovered_by
 * NULL -> "". */
void progress_add_discovered(osint_request *r, const char *value,
                             const char *type, const char *discovered_by);

/* setResults(obj_json): `obj_json` is a JSON document string (the results
 * object). It is parsed/stored; total_results = obj.services.length when
 * that is an array, else 0. Invalid JSON clears results (JS try/catch). */
void progress_set_results(osint_request *r, const char *obj_json);

/* finish(phase): setPhase(phase, phase=="completed"?100:current) then marks
 * done. phase NULL -> "completed". */
void progress_finish(osint_request *r, const char *phase);

/* toJSON() snapshot. Heap-allocated JSON; CALLER FREES with free(). NULL on
 * OOM or r==NULL. */
char *progress_to_json(osint_request *r);

/* Look up `request_id` and serialise it in ONE critical section, also
 * reporting its `done` flag. Returns NULL when no such request is tracked.
 * CALLER FREES.
 *
 * This is what an off-thread reader (httpd's SSE poll) must use. The
 * "entries are never freed" note above is not quite true: progress_create()
 * evicts the oldest FINISHED request past 200, so a progress_get() pointer
 * held across the unlock can be freed underneath the caller. */
char *progress_snapshot_by_id(const char *request_id, int *out_done);

/* A RUN BELONGS TO THE TENANT THAT STARTED IT.
 *
 * progress_create_owned() is progress_create() plus an owner: the tenant that
 * started the run and a random `stream_key`. progress_snapshot_for() is
 * progress_snapshot_by_id() with that ownership enforced: it returns the
 * snapshot only when the run is ownerless (an operator job such as the
 * translate backfill — no tenant data), or `tenant_id` is the owner, or
 * `stream_key` matches. Otherwise NULL — exactly what an unknown id returns,
 * so a refusal does not confirm that the run exists.
 *
 * Why a separate stream key: the request_id travels in share links
 * (/api/permalink tokens carry it so a recipient can reopen the run), and the
 * SSE stream is pre-auth because EventSource cannot send headers. With the
 * request_id as the stream's only capability, any recipient of a link — in any
 * workspace — could read the run, while the share sheet promises the server
 * re-checks their workspace. The stream key is handed only to the owner
 * (analyze, and tenant-checked /results). `key_out` receives it when the
 * caller is allowed and the run has one. Caller frees the snapshot. */
osint_request *progress_create_owned(const char *request_id, const char *query,
                                     int max_rounds, const char *tenant_id,
                                     const char *stream_key);
char *progress_snapshot_for(const char *request_id, const char *tenant_id,
                            const char *stream_key, int *out_done,
                            char *key_out, size_t key_out_n);

/* One line of a run, for a LIST of runs (searchapi_runs): phase, percent,
 * done and degraded, copied under the lock — without serialising the whole
 * snapshot, which carries the run's full results. Returns 1 when the record
 * is live in memory AND belongs to `tenant_id`, else 0 (outputs untouched). */
int progress_brief_for(const char *request_id, const char *tenant_id,
                       char *phase, size_t phase_n, int *percent, int *done,
                       int *degraded);

/* ── WHAT A SERVICE IS DOING, MEASURED (2026-12-11) ─────────────────────
 *
 * Every services[] row carries the engine's own clock readings for its latest
 * dispatch — `started_at_ms` (wall, when it went "running"), `finished_at_ms`
 * (when it left "running"; null while running) and `elapsed_ms` (monotonic:
 * finished - started, or snapshot time - started while running; null before
 * it ran) — plus `querying`: the sources it is asking at this instant, each
 * with its own `started_at_ms` / `elapsed_ms`, and `sources_finished`. The
 * snapshot's top level carries `snapshot_at_ms`, the wall time it was taken,
 * so a client can tick the elapsed figures forward from the engine's reading
 * instead of from its own clock. Nothing here is estimated: a row that never
 * ran has nulls, and `querying` lists only sources between a begin and an end.
 *
 * WHO IS QUERYING. The dispatch thread binds itself to (run, service) with
 * progress_scope_bind(); osint_dispatch's run of the resolved source and a
 * platform family's member runs report progress_source_begin/_end. A family
 * runs its members on threads of its own, so it carries the binding across
 * with progress_scope_capture()/_adopt() (a heap copy, released by the
 * capturer). With nothing bound, begin/end do nothing: a scheduled or direct
 * run is not a search and has no row to report on. */
void  progress_scope_bind(osint_request *r, const char *service);
void *progress_scope_capture(void);            /* NULL when unbound          */
void  progress_scope_adopt(const void *cap);   /* NULL unbinds this thread   */
void  progress_scope_release(void *cap);
void  progress_source_begin(const char *source_id);
void  progress_source_end(const char *source_id);

/* ── SOURCES, LIVE (2026-12-23) ─────────────────────────────────────────
 *
 * Each services[] row also carries `sources_live`: what that dispatch is
 * asking, while it asks, so the run view can show it before the results
 * exist. Two kinds of row:
 *
 *   kind "source" — a registered source a platform family fanned out to.
 *     progress_sources_plan() lists the members it WILL ask ("waiting");
 *     progress_source_begin() of a planned id makes it "running" (and its
 *     thread's HTTP requests count on its row, with the last `host`);
 *     progress_source_outcome() records what it gave: data | empty | failed
 *     | gated | skipped (+ records, + detail). A member that ran and reported
 *     no outcome is "returned"; one still waiting when the service ended is
 *     "not_run".
 *   kind "host" — an HTTP host the service called directly (core/httpclient.c
 *     calls progress_http_begin/_end around every request it sends; a memo
 *     answer sent nothing and is not counted). "running" while a request is
 *     in flight, then what the transport saw: "answered" (some request got a
 *     2xx/3xx), "http_error" (`http_status` names it) or "unreachable".
 *     A host's answer is NOT the service's data or emptiness: records are not
 *     attributed per host, so `records` is null on host rows.
 *
 * Every row has `requests` and `failed_requests`. At most
 * PROGRESS_SOURCE_ROWS_MAX rows are kept per dispatch; `sources_live_untracked`
 * counts the rows past it (rule 2: bounded and said so). With nothing bound
 * (a scheduled run) all of these return at once. */
void  progress_sources_plan(const char *const *ids, int n);
void  progress_source_outcome(const char *source_id, const char *state,
                              long records, const char *detail);
void  progress_http_begin(const char *url);
void  progress_http_end(const char *url, long status, int hard);

/* ── ENTITY REVIEW BETWEEN ROUNDS (2026-12-11; OSINTsaas EntityReviewPanel) ─
 *
 * Opt-in per search (`"review": true` on POST /api/search/analyze). When on,
 * the pipeline stops after a follow-up round has proposed its entities and
 * BEFORE it dispatches them: phase "awaiting_review", awaiting_user_action
 * true, and the snapshot's `review` object lists the proposed entities (each
 * with the services it would be dispatched to), the round, and the deadline.
 * POST /api/search/:id/review answers with one of
 *   continue  — dispatch the round; `entities` (keep only these) and/or
 *               `skip` (drop these) narrow it to a subset of what was proposed;
 *   finish    — dispatch nothing more and aggregate what was gathered;
 *   cancel    — stop the run: no further dispatch and no synthesis call; the
 *               run ends in phase "cancelled" with what it had gathered.
 * Nothing can be ADDED at review: an entity has to come with a service, and
 * only the round's own proposals have one. With no answer by the deadline
 * (JO_SEARCH_REVIEW_TIMEOUT_SEC, default 900) the round runs as it would have
 * without the opt-in, and a stage note says so.
 *
 * review off (the default) never reaches any of this: the run is exactly what
 * it was before the feature existed. */
enum {
  PROGRESS_REVIEW_CONTINUE = 1,
  PROGRESS_REVIEW_FINISH   = 2,
  PROGRESS_REVIEW_CANCEL   = 3,
  PROGRESS_REVIEW_TIMEOUT  = 4,
};
void progress_set_review(osint_request *r, int enabled);
int  progress_review_enabled(osint_request *r);
/* Blocks the calling (pipeline) thread until a decision or the timeout.
 * `pending_json` is the array described above. Returns a PROGRESS_REVIEW_*;
 * for CONTINUE *keep_json gets the kept entities' array (caller frees), for
 * TIMEOUT it is NULL (= all). */
int  progress_review_wait(osint_request *r, int round, const char *pending_json,
                          int timeout_sec, char **keep_json);
/* The HTTP side. `body` is the request's JSON object ({action, entities?,
 * skip?}). Returns the HTTP status (200; 400 bad action/body; 404 unknown run
 * or not the caller's workspace — same answer, so a refusal does not confirm
 * a run exists; 409 the run is not waiting for a review) and, on 200, a JSON
 * body in *out (caller frees). */
int  progress_review_submit(const char *request_id, const char *tenant_id,
                            const char *body, char **out);

#endif
