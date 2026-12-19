/* core/entity_enrich.h — the ONE LLM entity enricher (faithful port of the
 * entities scope of server/src/utils/entityExtractor.js, driven like the
 * Node 5-min guarded cron). Drains the SAME intel_items the one sink fills
 * (collector AND osint-search rows) via the entity_extraction_state
 * watermark; writes through the SAME core/entitystore.h surface the OSINT
 * search ingest uses. One path. */
#ifndef JO_ENTITY_ENRICH_H
#define JO_ENTITY_ENRICH_H
#include "db.h"
#include "llm.h"

/* enrichEntities(): drain unextracted intel_items — newest-first and
 * oldest-first on alternate calls, the latter from a persisted keyset that
 * wraps, so a growing corpus does not starve its old items — per-item LLM
 * NER (grammar entity_extraction), upsert entities + 'body' mentions +
 * co_mention edges, advance the watermark. Returns #processed.
 *
 * GROUNDED (2026-12-13): a value is stored only when it is present in the
 * item's own text (title, body, summary) after jpnorm folding (width, kana
 * script, Latin case, whitespace) — for a phone also with spaces, hyphens,
 * dots and brackets removed on both sides. Anything else the model wrote
 * (a translation, a romanisation, a completed or invented name) is dropped
 * and counted: in the tick's log line and in entity_enrich_ungrounded(). */
int entity_enrich_extract(db_handle *db, llm_client *llm, int batch);

/* 1 when `value` (of entity `type`, may be NULL) occurs in `folded_text`,
 * which must already be jpnorm_fold()ed; 0 otherwise or for an empty value. */
int entity_value_grounded(const char *folded_text, const char *value,
                          const char *type);

/* Values dropped as ungrounded since the process started. */
long entity_enrich_ungrounded(void);

/* THE LIST CEILING. grammars/entity_extraction.gbnf admits at most this many
 * entities per item (it was 20, cut off unannounced at 1024 tokens); keep the
 * two in step. An answer AT the ceiling may have had more to name: counted in
 * entity_enrich_lists_at_cap() and logged per item. The token budget for one
 * answer is JO_ENTITY_EXTRACT_MAX_TOKENS (default below: ~100 tokens per
 * entity object, so the ceiling fits). */
#define ENTITY_EXTRACT_MAX         40
#define ENTITY_EXTRACT_MAX_TOKENS  4096
long entity_enrich_lists_at_cap(void);

/* CO-MENTION. One co_mention edge per unordered pair, smaller entity_id
 * first, weighted at the prior "edge_prior_co_mention" (core/thresholds.c)
 * with the item as evidence and origin (noisy-OR across items). An item
 * naming more than JO_CO_MENTION_MAX_ENTITIES (default below) distinct
 * entities gets no edges: a list page is not evidence that every name on it
 * relates to every other. Such items are counted here. */
#define CO_MENTION_MAX_ENTITIES    12
long entity_enrich_cliques_skipped(void);

/* resolveEntities(): tier-2 LLM dedup over candidate pairs → entity_merges
 * (verdict constrained by grammars/entity_dedup.gbnf). A same=1 verdict at or
 * above threshold "entity_merge_verdict_min" goes to entity_merge_decide()
 * (core/entity_review.h): merged only on a shared exact identifier, else
 * queued for review. Returns #merged. */
int entity_enrich_resolve(db_handle *db, llm_client *llm, int batch);

/* runLlmEnricher() entities subset: extract then resolve. Returns 0. */
int entity_enrich_run(db_handle *db, llm_client *llm);

#endif
