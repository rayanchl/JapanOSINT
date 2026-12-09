/* core/pipeline.h — the OSINT search pipeline (port of
 * server/src/osint/pipeline.js). Phase-1 LLM analyze → task build
 * (handler/entity dedup + always-on JP_CORPUS_LOOKUP per entity) → dispatch
 * round 0 (osint_dispatch → results persist LIVE via the shared intel_sink)
 * → Phase-2 ≤max_rounds entity-pivot chain loop → aggregate. Progress is
 * tracked via core/progress.h (SSE reads its snapshot). On finish a
 * run-summary row is written through the intel_sink (osint-search|run:<id>);
 * per-service rows already persisted live during dispatch (improvement over
 * the JS ingest-at-done). Entities flow into the graph via the sink's
 * standard NER hooks; the explicit seed→discovered pivot_discovered edge
 * (searchIngest.js) IS written — see pipeline.c's es_add_relationship() call.
 * (An older note here claimed this was a follow-up blocked on a missing
 * entity-write API. That was wrong twice over: entitystore.h has always been
 * the write surface, and only entityapi.h — the HTTP READ api — lacked one.
 * Human curation of the graph is tracked separately as roadmap item 20.) */
#ifndef JO_PIPELINE_H
#define JO_PIPELINE_H
#include "db.h"
#include "llm.h"

/* Synchronous full run (caller may run it on a worker thread — searchapi
 * does). request_id must already exist via progress_create(). */
void osint_pipeline_run(db_handle *db, llm_client *llm,
                        const char *request_id, const char *query,
                        int max_rounds);

/* Suggestions path (port of getSuggestions): returns a malloc'd JSON array
 * string of ≤9 strings (or "[]"). Caller frees. Uses the exact-response cache
 * (core/llmcache.h) on `db` when JO_LLM_CACHE_TTL_SEC is set; `db` NULL = no
 * cache. (The cache-less osint_suggest() had no caller; removed 2026-11-07.) */
char *osint_suggest_db(db_handle *db, llm_client *llm, const char *query);

/* Which scheduled sources answer `entity` live as DERIVED pivots
 * (lib/derive_pivot.h): the service index's nearest scheduled cards to
 * "type: entity\nquery", keeping the first k that osint_derived_pivot()
 * accepts. Returns how many (ids malloc'd into *out_ids, free with
 * service_vec_free_ids), or -1 with the index's reason in `why` (no
 * embedding server, index not built, model changed). The search phase adds
 * these as tasks per extracted entity (JO_DERIVED_ROUTE_K, default 3). */
int pipeline_route_derived(db_handle *db, const char *entity,
                           const char *type, const char *query, int k,
                           char ***out_ids, char *why, size_t why_cap);

#endif
