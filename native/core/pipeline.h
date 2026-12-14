/* core/pipeline.h — the OSINT search pipeline (port of
 * server/src/osint/pipeline.js). Phase-1 LLM analyze (shown a type-first
 * menu — osint_phase1_menu) → deterministic checks on what it returned
 * (reconcile_entities: grounding, folding, type by shape, pivot labels —
 * every change a stage notice; 2026-12-04) → task build
 * (handler/entity dedup + always-on JP_CORPUS_LOOKUP per entity) → dispatch
 * round 0 (osint_dispatch → results persist LIVE via the shared intel_sink)
 * → Phase-2 ≤max_rounds entity-pivot chain loop (an entity a round proposes
 * must occur in the results it was shown) → aggregate. Progress is
 * tracked via core/progress.h (SSE reads its snapshot). On finish a
 * run-summary row is written through the intel_sink (osint-search|run:<id>);
 * per-service rows already persisted live during dispatch (improvement over
 * the JS ingest-at-done). Entities flow into the graph via the sink's
 * standard NER hooks; the per-finding reported_by edge (record_findings_graph; it
 * replaced searchIngest.js's seed→discovered pivot_discovered edge on
 * 2026-12-07) is written there.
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

#include "osint_dispatch.h"

/* How osint_phase1_menu() chose what it listed. */
typedef struct {
  int semantic;        /* 1: the service index ranked it; 0: registry order */
  int typed;           /* entries listed because they take the type the query
                        * shows (core/route_types.h); 0 on the registry path */
  char types[96];      /* "ip" / "person, company or username"; "" = none    */
  int bare;            /* the query IS the entity                            */
  int guessed;         /* the types are a guess from plain words, not a shape */
  int derived;         /* derived pivots appended (pipeline_menu_add_derived);
                        * -1: the index could not route scheduled sources   */
  char derived_why[160]; /* why none, when derived <= 0                      */
  int ja_sentence;     /* a Japanese sentence: not taken as a bare name      */
} osint_menu_info;

/* THE QUERY AS ROUTING READS IT (2026-12-13). A query typed with a Japanese
 * IME arrives full-width: ０９０－１２３４－５６７８, ｊｏｈｎ＠ｅｘａｍｐｌｅ．ｃｏｍ,
 * １９２．１６８．０．１. None of them has a shape until it is folded, so each was
 * guessed a person, company or username and routed as one.
 *
 * pipeline_query_fold() is the WIDTH fold only, nothing else: full-width ASCII
 * U+FF01–FF5E to ASCII, the ideographic space U+3000 to ' ', the dashes
 * U+2010–2015 and U+2212 to '-', and the long-vowel mark ー/ｰ to '-' only
 * between two digits (an IME's phone-number dash). No case fold (a base58
 * address is case-sensitive), no kana fold (the model reads the query). Never
 * longer than its input; malloc'd; NULL only when out of memory. */
char *pipeline_query_fold(const char *query);

/* 1 when `query` reads as a JAPANESE SENTENCE rather than a name: it has
 * sentence punctuation (。、？！) next to Japanese text, or at least two runs
 * of hiragana that follow kanji or katakana (particles and okurigana:
 * トヨタ|の|最近|の|リコール情報|を|調べて). A name has at most one
 * (山田さん). route_types tokenises on ASCII spaces with English function
 * words, so without this a whole Japanese sentence was one "word" and guessed
 * a bare name. */
int pipeline_ja_sentence(const char *query);

/* The service menu the phase-1 analysis model is shown for `query`, cut to
 * `max_bytes` (0 = no measured budget), with the ids on it in `ids`/`n`
 * (service_vec_free_ids). The pipeline calls this; so does `japanosint
 * --route-eval`, which is the point of it being one function. `cat`, `ids`,
 * `n` and `info` may each be NULL. Caller frees the text. Embeds the query
 * when an embedding server is configured: call it off the event loop. */
char *osint_phase1_menu(db_handle *db, const char *query, size_t max_bytes,
                        osint_catalogue_note *cat, char ***ids, int *n,
                        osint_menu_info *info);

/* The byte budget osint_pipeline_run() gives that menu for a server whose
 * usable context is `ctx_chars` (llm_ctx_chars); 0 when ctx_chars is 0.
 * `fsblock` is the few-shot block the prompt will carry (NULL = all of them);
 * *preamble_out (may be NULL) receives the measured fixed part. */
long osint_phase1_menu_budget(size_t ctx_chars, const char *query,
                              const char *fsblock, size_t *preamble_out);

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
 * embedding server, index not built, model changed). */
int pipeline_route_derived(db_handle *db, const char *entity,
                           const char *type, const char *query, int k,
                           char ***out_ids, char *why, size_t why_cap);

/* Append a "derived pivots" section to a menu: the JO_DERIVED_ROUTE_K
 * (default 8) derivable scheduled sources nearest `drive`, with their
 * descriptions, cut to `budget` bytes (0 = no cap). Their ids are appended to
 * *ids / *n (the menu's enum vocabulary; the schema builders admit them).
 * Returns how many were listed, 0 when none (or K=0), -1 when the index could
 * not route scheduled sources (`why` says why). The phase-1 menu and every
 * follow-up round's menu call it, so a later round's entities reach them. */
int pipeline_menu_add_derived(db_handle *db, const char *drive, size_t budget,
                              char **menu, char ***ids, int *n,
                              char *why, size_t why_cap);

#endif
