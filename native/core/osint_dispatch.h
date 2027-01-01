/* core/osint_dispatch.h — the OSINT dispatcher, UNIFIED onto source.h.
 * JS port-from: server/src/osint/dispatcher.js — but instead of a second
 * REGISTRY Map, the C dispatcher IS the source registry, UNCONDITIONALLY:
 * ANY registered source (a JapanOSINT collector OR an OSINTsaas service —
 * no code distinguishes them) is dispatchable by id, pivoted on an entity.
 * One ABI, no parallel system, no source_kind branch.
 *
 * Improvement over the JS: a service persists its result LIVE through the
 * shared intel_sink as it runs (FTS/MeCab/entity/alert hooks), so completed
 * service results survive a crash/disconnect mid-run; the dispatcher ALSO
 * captures the emitted JSON so the pipeline's Phase-2 can chain on it. */
#ifndef JO_OSINT_DISPATCH_H
#define JO_OSINT_DISPATCH_H
#include "db.h"
#include "../source.h"
#include "../lib/derive_pivot.h"
#include "../third_party/cJSON.h"

typedef struct {
  char  service[JO_SOURCE_ID_MAX];     /* canonical (upper-cased) id */
  int   success;         /* 1 if the service emitted a usable result */
  /* (No `confidence`, 2026-12-13. It was success ? 70 : 0, a constant that
   *  measured nothing and that the clients printed as "70%". What a reader
   *  weighs an answer by is `outcome` / `outcome_why` and the provenance
   *  block's `obtained` and `is_evidence` — osint_provenance_json().) */
  /* malloc'd JSON string of EVERY record the service emitted, or NULL:
   *   {"record_count":N,"records":[<payload>, …]
   *    [,"notice_count":K,"notices":[<payload>, …]]}
   *
   * EXHAUSTIVE-USE RULE (docs/SOURCE_EXHAUSTIVENESS.md): this used to keep
   * only the LAST emitted payload, so a service that returned 40 records
   * handed exactly one of them to Phase-2 chaining, the synthesis prompt and
   * /api/search/results — 39 records were fetched, persisted, and then thrown
   * away at the seam. The capture layer is never allowed to decide what is
   * interesting; it keeps everything and lets the consumer bound its own view
   * explicitly (see results_view_for_prompt in pipeline.c). */
  char *data;
  int   records;         /* how many records `data` carries                  */
  /* `collector-*-notice` rows the service emitted (needs-credential,
   * truncation, shape). Carried in `data` as {"notice_count","notices"} and
   * NEVER counted in `records`, `success` or fetch_log.records_fetched: a
   * notice is data about the run, not a finding. */
  int   notices;
  char *error;           /* malloc'd; "not_implemented" when no such source */
  /* malloc'd, NULL in the ordinary case: the name the CALLER asked for, when
   * it did not resolve and was matched to a registered service by
   * osint_resolve_near(). The substitution is never silent — the pipeline puts
   * it in the per-service result as `resolved_from`, because answering a
   * question about DOMAIN_WHOIS_LOOKUP with DOMAIN_WHOIS's data and saying
   * nothing is a confident wrong attribution, which house rule 1 forbids even
   * when the guess is right. */
  char *resolved_from;
  /* malloc'd JSON array of the underlying sources/providers the service hit,
   * one entry per distinct attribution: [{ "name", "status", "records",
   * ["requests"], ["detail"] }]. Derived from each emit's sub_source_id /
   * the real HTTP hosts contacted / the service name. Surfaced as
   * results.services[i].sources.
   *
   * `records` is a NUMBER only when the rows were actually attributable to
   * that source (the collector labelled its emits with sub_source_id). When
   * attribution came from the HTTP host log it is NULL and `requests` carries
   * what was really measured — the host log counts requests, not records, and
   * writing the service total into each host row claimed 11,220 records out of
   * 187 for one 60-host service. A consumer must treat null as "not measured",
   * never as zero. */
  char *sources_json;
  /* malloc'd JSON object, NULL in the ordinary case: the run-time relevance
   * check (core/relevance.h) found that nearly none of the records this
   * service returned are about the entity — {"verdict":"relevance-suspect",
   * sampled, carrying_entity, semantically_related, note, …}. The pipeline
   * puts it beside the records as `relevance`. Only ever set with an
   * embedding server configured. */
  char *relevance;
  /* NULL in the ordinary case (and for an edit-distance resolution, which is
   * what resolved_from has always meant); the static string "embedding" when
   * resolved_from was matched by osint_resolve_near_db()'s embedding
   * fallback — a weaker kind of evidence, so it is said. Never freed. */
  const char *resolver;
  /* WHAT THE VERDICT WAS DECIDED FROM (2026-12-04), so a recorded answer can
   * be judged again later: the collector's return value, the records the sink
   * accepted and refused, and the hosts the run contacted with how many of
   * them answered 2xx/3xx. `success`, `error` and fetch_log.status are
   * functions of exactly these plus the emitted rows' record types — see
   * osint_rejudge(). Nothing decides on them here; `--dispatch` prints them.
   * All 0 when the source never ran (not_implemented, quarantined). */
  int   run_rc, emitted, refused, hosts, hosts_ok;
  /* THE OUTCOME (2026-12-07, core/result_judge.h): "data", "empty" or
   * "not_obtained" — a static string, never NULL once dispatched — and the
   * short reason beside it ("link_only", "says_not_found", "refused", …; ""
   * for data). `success` is now `outcome == data`: a pivot whose only record
   * echoed the entity back, linked to a search page, or said {"found":false}
   * used to be success=1 at confidence 70. */
  const char *outcome;
  char  outcome_why[48];
  /* The answer's shape (rj_tally_shape_hex; "" when it cannot be compared):
   * what `pivot_sweep.py template` compares across impossible entities. */
  char  shape[17];
  /* PROVENANCE OF THE ANSWER (2026-12-07) — what osint_provenance_json()
   * builds the per-finding block from: the upstream host that answered (the
   * first host that answered 2xx/3xx, else the first contacted; "" when the
   * run made no request), the last HTTP status that host gave (0: no
   * exchange), when the run finished (ISO-8601 UTC), and how many GENERATION
   * calls the LLM received while the collector ran (llm_generation_count) —
   * any at all makes the answer model_inferred, which is never evidence. */
  char  host[128];
  long  http_status;
  char  observed_at[24];
  int   llm_calls;
} osint_result;

/* The `provenance` object for one dispatch result (caller owns it):
 *   {"obtained": "live_query" | "from_cache" | "model_inferred" |
 *                "link_only" | "refused" | "not_configured" | "unknown",
 *    "host": S|null, "http_status": N|null, "observed_at": S|null,
 *    "is_evidence": B}
 * Decided by osint_obtained(). `from_cache` is in the vocabulary because the
 * sibling project's cache needs it; no cache sits between a pivot and its
 * upstream in this tree (core/respcache.c caches OUR responses, not theirs),
 * so a pivot answer is never labelled from it today. `is_evidence` is true
 * only for a successful run (rc >= 0) whose outcome is data obtained by a
 * live query — a host that answered 2xx/3xx. */
cJSON *osint_provenance_json(const osint_result *r);

/* "live_query" | "model_inferred" | "link_only" | "refused" |
 * "not_configured" | "unknown" — see osint_provenance_json(). */
const char *osint_obtained(const osint_result *r);

void osint_result_free(osint_result *r);

/* Best registered id for a name the registry does not have, or 0 when there
 * is none or when two candidates are equally near (a tie is "we do not know",
 * not "pick one"). `canon` is expected upper-cased by osint_canon(). Writes
 * the resolved id into `out`. Callers MUST report the substitution — see
 * osint_result.resolved_from. */
int osint_resolve_near(const char *canon, char *out, size_t n);

/* osint_resolve_near(), and — only when it finds nothing or a tie — the
 * embedding fallback: the name (as words) is asked of the service router
 * (service_vec_catalogue) for its RESOLVE_EMB_K nearest pivots, each is
 * scored by cosine to the name, and the best is accepted only when it clears
 * resolve_emb_min_cos AND beats the runner-up by resolve_emb_margin (both
 * core/thresholds.c, defaults 0.60 / 0.10). *by_emb
 * (may be NULL) is set to 1 when the embedding path chose. Without an
 * embedding server or a ready service index this IS osint_resolve_near(). */
int osint_resolve_near_db(db_handle *db, const char *canon, char *out, size_t n,
                          int *by_emb);

/* Canonical service name: trimmed, upper-cased into out (or 0 if empty). */
int  osint_canon(const char *name, char *out, size_t n);

/* True if a source with this (canonical) id is registered (any source). */
int  osint_is_implemented(const char *name);

/* What osint_services_list_bounded() actually put in the prompt. `total` is
 * how many entity-pivot services are registered, `shown` how many are listed,
 * `descriptions` whether each line carries its description or is a bare id,
 * `truncated` == (shown < total). The pipeline reports these to the client, so
 * a routing decision made from a partial menu is never presented as one made
 * from the whole registry. */
typedef struct {
  int total;
  int shown;
  int descriptions;
  int truncated;
} osint_catalogue_note;

/* The service catalogue fed to the analysis / phase-2 prompts: one ON-DEMAND
 * entity-pivot service per line (collector=="osint" AND
 * update_interval_sec==0 — scheduled bulk feeds cannot pivot on an entity and
 * are excluded), bounded to a character budget
 * (JO_PROMPT_SERVICE_CATALOGUE_CHARS, default 32768) with the bound STATED
 * in-band at the end of the text. `note` may be NULL. Caller frees.
 *
 * Unbounded, this text was 207,353 tokens and llama-server rejected every
 * analysis request outright — see the long comment in osint_dispatch.c. */
char *osint_services_list_bounded(osint_catalogue_note *note);

/* Tell the next osint_services_list_bounded() how many bytes it may spend,
 * computed from the LLM server's real context minus the measured preamble
 * (core/pipeline.c). 0 clears it. JO_PROMPT_SERVICE_CATALOGUE_CHARS still
 * wins — an operator who names a number means it.
 *
 * Exists because a byte constant cannot know what the prompt around it costs:
 * the previous default, 32 KB, was justified against a preamble that has since
 * tripled, and the result was an HTTP 400 that degraded every search. */
void osint_set_catalogue_budget(int chars);

/* osint_services_list_bounded(NULL). */
char *osint_services_list(void);

/* The osint_analysis JSON schema with its service-name enums (recommended_
 * services + per-entity services) rebuilt from the LIVE registry, so the
 * analysis LLM can recommend exactly the services that exist — no manual enum
 * maintenance on registry changes. malloc'd; caller frees. NULL → fall back to
 * the static schema_load("osint_analysis").
 *
 * The enums hold only the first `limit` entity-pivot services — pass
 * osint_catalogue_note.shown so what the model is ALLOWED to answer is
 * exactly what it was SHOWN. `limit` <= 0 means no limit. (The unlimited
 * osint_analysis_schema_dynamic() had no caller; removed 2026-11-07.) */
char *osint_analysis_schema_dynamic_limited(int limit);

/* The first `limit` entity-pivot ids in the order osint_services_list_bounded()
 * lists them (limit <= 0: all) — pass osint_catalogue_note.shown to get
 * exactly the ids that menu printed. Caller frees each string and the array.
 * Returns the count. */
int osint_service_ids_first(int limit, char ***out);

/* Same, but the enums hold exactly these ids — the counterpart to the semantic
 * router (core/service_vec.h), which chooses services by relevance rather than
 * registry order. Pair it with the ids service_vec_catalogue() returned, so
 * what the model may ANSWER is what it was SHOWN. Ids that are not registered
 * entity pivots are dropped. NULL when none survive; caller falls back. */
char *osint_analysis_schema_dynamic_ids(const char *const *ids, int n);

/* The FOLLOW-UP round's schema — {needs_newphase, reason, chain_services[]} —
 * with chain_services[].service constrained to exactly these ids (the menu
 * that round was shown), or to the first `limit` entity pivots in registry
 * order for the fallback menu. A follow-up round used to be sent with NO
 * schema at all, so the model could name any service, including ones it was
 * never shown and scheduled feeds that cannot pivot. NULL when no id
 * survives; the caller then sends the round unconstrained and says so. */
char *osint_phase2_schema_dynamic_ids(const char *const *ids, int n);
char *osint_phase2_schema_dynamic_limited(int limit);

/* Is this registered SCHEDULED row answerable as a derived pivot
 * (lib/derive_pivot.h)? The one rule the dispatcher and the pipeline's
 * derived routing both use: a scheduled hp row whose URL derives to an
 * ENABLED family (measured to honour its filter). On 1 the derived URL is in
 * `url` and the family's overrides in *di (may be NULL). 0 for an entity
 * pivot, a non-hp row, a POST row or an unmeasured family. */
int osint_derived_pivot(const source_def *def, char *url, size_t cap,
                        derive_info *di);

/* Handler-dedup key (== JS handlerKey). Unified model: the canonical id IS
 * the key (distinct source_def per service); alias-grouping is an additive
 * refinement. Writes into out. */
int  osint_handler_key(const char *name, char *out, size_t n);

/* Dispatch one (service,entity) against the registry. Builds a source_ctx
 * (shared http/llm/db like scheduler_run_source), runs the source through a
 * dual sink that BOTH persists via `persist` (the real intel_sink → live
 * intel_items) AND captures the emitted result JSON into *out. Never throws;
 * unregistered id → success=0, error="not_implemented" (graceful, == JS).
 * A registered id that is NOT an entity pivot (a scheduled bulk feed, a
 * `_probe`/`_maint` source, a detail endpoint of another collector) →
 * success=0, error="not_a_pivot": it fetches the same collection whatever
 * entity it is handed, so running it would attribute that collection to the
 * entity (house rule 4d). Returns 0 always (result in *out). */
int  osint_dispatch(db_handle *db, llm_client *llm, const char *service,
                    const char *entity, const char *entity_type,
                    intel_sink *persist, osint_result *out);

/* osint_dispatch() on behalf of a WORKSPACE (2026-11-12): the pivot's key_env
 * resolves from that workspace's saved key (core/keysapi.c,
 * keysapi_tenant_secret) before the process environment, and the key is
 * scrubbed from every record the run emits. tenant_id NULL, "" or "legacy" is
 * exactly osint_dispatch(). For a search or run started in a tenant
 * (core/pipeline.c passes the run's owner tenant). */
int  osint_dispatch_tenant(db_handle *db, llm_client *llm, const char *service,
                           const char *entity, const char *entity_type,
                           intel_sink *persist, osint_result *out,
                           const char *tenant_id);

/* osint_dispatch() for a LOCAL OPERATOR (main.c --dispatch): also runs a
 * registered source that is not an entity pivot, e.g. `--dispatch
 * PORT_SCANNER <host>` or an exhaustiveness check on a scheduled row. Never
 * reachable from a request path. */
int  osint_dispatch_operator(db_handle *db, llm_client *llm, const char *service,
                             const char *entity, const char *entity_type,
                             intel_sink *persist, osint_result *out);

/* THE OFFLINE RE-JUDGE (2026-12-04): what the dispatcher would decide TODAY
 * about an answer recorded earlier — no source is run, no request is made, no
 * database is opened. `rec` is
 *
 *   {"entity":S, "rc":N, "hosts":N, "hosts_ok":N,
 *    "items":[{"record_type":S, "title":S, "summary":S, "body":S,
 *              "properties":S, "sub_source_id":S, "n":N}, …]}
 *
 * each item one emitted row as it was stored (`n`, default 1, repeats it: a
 * recording keeps the first rows whole and the rest as a count per record
 * type, which is all the verdict reads past the relevance sample). The rows
 * go through dual_emit() — the function that decides what is a record, a
 * notice or a fetch-failure disclosure on a live dispatch — and the result
 * through dispatch_verdict() and sched_run_status(), the same three the live
 * path calls. Returns a new object the caller owns:
 *
 *   {"success":B, "error":S|null, "records":N, "notices":N,
 *    "status":"ok"|"error", "why":S|null,
 *    "lexical":{"sampled":N,"carrying":N}|null}
 *
 * `lexical` is relevance.h's DETERMINISTIC step only — the embedding half
 * needs a server, so this never says relevance-suspect; null when the step
 * cannot judge. NULL on a malformed `rec`. Pinned by tests/unit/
 * test_rejudge.c, which also proves a live dispatch and its own replay agree. */
cJSON *osint_rejudge(const cJSON *rec);

#endif
