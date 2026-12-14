/* core/entitystore.h — THE one entity-graph write surface (faithful port of
 * server/src/utils/entityStore.js write fns). Used by BOTH producers via the
 * SAME path: the LLM NER enricher (collector intel_items) and the OSINT
 * search ingest (pipeline.c). Tables already in core/schema.sql; entities_fts
 * mirror mirrors core/intel.c's fts_write pattern with fts_segment().
 *
 * Tier-1 key is exact: jpnorm_fold() (lib/jpnorm.h — full/half width, kana
 * script, Latin case, whitespace; kanji variants NOT folded). Sameness beyond
 * that is the LLM resolver's job (tier-2 es_record_merge/es_union_entities).
 *
 * name_ja / name_romaji are DERIVED from the canonical, not copied from it:
 * for a CJK canonical they hold the MeCab hiragana reading and its Hepburn
 * romaji (one canonical macron-less form — see jpnorm_hepburn); both are in
 * entities_fts, so `yamada` finds 山田 and `やまだ` finds ヤマダ. A person's
 * two-token romaji is also indexed in swapped order (keywords column). */
#ifndef JO_ENTITYSTORE_H
#define JO_ENTITYSTORE_H
#include "db.h"
#include <stddef.h>

/* Bump when es_norm_key() or the reading derivation changes. es_norm_migrate
 * recomputes every entity once per bump and merges the rows that collapse.
 *   1: jpnorm_fold keys + MeCab readings (was ws-collapse, canonical copied).
 *   2: （株）/(株)/(有)/(同)/(社)/(財) expanded before the fold, so they key
 *      as 株式会社… as ㈱ always did; entities_fts keywords also carry the
 *      un-collapsed romaji (2026-12-13). The boot pass re-keys every entity
 *      and rewrites its entities_fts row (JO_ENTITY_REKEY=0 defers it). */
#define ENTITY_NORM_VERSION 2

/* jpnorm_fold(value) into out (caller-sized; JPNORM_OUT_CAP bytes is safe). */

/* ── the breach quarantine scope ───────────────────────────────────────────
 * A reserved value for entities.tenant_id / entity_mentions.tenant_id. It is
 * NOT a tenant: no tenant can ever be created with this id, and nothing joins
 * it to the tenants table.
 *
 * WHY it exists. breach_index.c materializes every breached identifier into
 * this graph as an entity + a mention whose `surface` is the CLEARTEXT
 * identifier and whose `source_id` names the breach. Those writes used to land
 * with tenant_id NULL, i.e. in the shared, everybody-can-read graph, and were
 * indexed into entities_fts. /api/breach/search, the two /api/intel breach
 * doors and /api/export are all wrapped in httpd.c's breach_gate()
 * (opgate_check == platform operator) — but the /api/entities subtree is only
 * tenant-resolved, and its predicate "tenant_id IS NULL OR tenant_id = :me"
 * matches every NULL-tenant row. So a `viewer` in any tenant could read
 * breached addresses out of /api/entities/search, read which breach an
 * identifier came from out of /:type/:id/mentions, and enumerate an
 * identifier's breaches out of /:type/:id/breaches. That is the whole gate,
 * bypassed, and it was bypassed because the gate lived on the ROUTES while the
 * data lived in a shared table.
 *
 * The fix is at the corpus. A row stamped with this scope is not NULL and is
 * not any tenant's id, so it drops out of "tenant_id IS NULL OR tenant_id = ?"
 * automatically — in entityapi.c and equally in casesapi.c:341,
 * aoiapi.c:639 and exportapi.c:529, which all carry that same predicate and
 * are therefore fixed for free. Only a caller that deliberately binds this
 * sentinel (entityapi's `is_operator` paths) can see them again. A new door
 * onto `entities` is safe by construction rather than by remembering to add a
 * gate — which is exactly what was forgotten twice. */
#define ES_BREACH_TENANT "__breach__"

/* Idempotent, self-healing schema step for the scope above: adds
 * entity_mentions.tenant_id (ensure_column — schema.sql is generated from the
 * live DB and its CREATE TABLE IF NOT EXISTS would never reach a deployed
 * database), creates the partial index the backfill probe rides on, and
 * quarantines rows written by breach ingests that ran BEFORE this change.
 *
 * Called behind a once-guard from every es_* write and from every entityapi
 * read entry point, the way breach_monitor_migrate() does it, so the module is
 * correct even though core/db.c's boot-migration block does not know about it
 * (called from db_open()'s boot-migration block; see entitystore.c). */
void  es_breach_scope_migrate(db_handle *db);

/* nfkcCollapse(value): ws-collapse + trim into out (caller-sized). */
void  es_norm_key(const char *value, char *out, size_t n);

/* One-shot boot pass (see ENTITY_NORM_VERSION). Call from db_open() after
 * schema.sql has run and before the server starts. Re-runnable: the version
 * stamp is written last, so an interrupted pass repeats next boot. Returns
 * the number of entity pairs merged (also logged); JO_ENTITY_REKEY=0 defers. */
int   es_norm_migrate(db_handle *db);

/* upsertEntity({type,value}). Returns a malloc'd entity_id (caller frees) or
 * NULL on empty value. Idempotent on UNIQUE(type,norm_key); appends new
 * surface to aliases; keeps entities_fts in sync.
 *
 * This is the SHARED-graph writer: es_upsert_entity_scoped(..., NULL). */
char *es_upsert_entity(db_handle *db, const char *type, const char *value);

/* upsertEntity with an explicit corpus scope. `scope` is NULL for the ordinary
 * shared graph or ES_BREACH_TENANT for the breach corpus.
 *
 * Two asymmetries are deliberate:
 *
 *  - A breach write NEVER re-scopes an entity that already exists as shared.
 *    That value is already attested by the ordinary corpus (an NER hit on a
 *    published article); quarantining it would delete real intel from every
 *    tenant's graph to hide something that is not secret.
 *
 *  - A shared write PROMOTES a quarantined entity back to the shared graph
 *    (tenant_id NULL) and indexes it into entities_fts for the first time.
 *    Without this, an identifier first seen in a breach would swallow every
 *    later intel mention of the same value into an invisible node — the
 *    breach fix would start discarding non-breach data, which is house rule 2.
 *    It leaks nothing: the promotion is triggered by a non-breach source
 *    independently naming the value, and the breach MENTIONS stay quarantined,
 *    so "which breach" is still operator-only.
 *
 * A quarantined entity is never written to entities_fts: keeping it out of the
 * index means a future FTS reader that forgets to join back to entities.tenant_id
 * cannot leak it, and it keeps hundreds of millions of breach rows out of the
 * search index. Operators reach quarantined nodes by exact identifier instead
 * (entityapi_search_scoped's operator probe). */
char *es_upsert_entity_scoped(db_handle *db, const char *type,
                              const char *value, const char *scope);

/* ── identity (2026-12-13, owner's decision: companies keyed on 法人番号;
 * a person never merged on a name alone) ─────────────────────────────────
 *
 * es_upsert_entity_ident is es_upsert_entity_scoped with an exact
 * IDENTIFIER beside the value (NULL = none):
 *   - a company (company / organization / corporation) whose identifier —
 *     or whose value itself — is a valid 法人番号 (entity_corp_number) is
 *     keyed "jcn:<13 digits>": one legal person whatever it is called, and
 *     two names with different numbers are never one node. The value stays
 *     the canonical; properties.corporate_number holds the number.
 *   - a person WITH an identifier (an email, a phone, an account id) is keyed
 *     on name AND identifier, so two people sharing a name do not share a
 *     node; properties.identity = "name+identifier".
 *   - a person WITHOUT one is keyed on the name as before, and the node says
 *     what it is: properties.identity = "name_only" — a NAME, shared by every
 *     namesake mentioned without an identifier. Graph readers must present
 *     it as such (namesake disambiguation is theirs and the merge review's,
 *     core/entity_review.h), never as one resolved person. A node written
 *     before this gets the statement the next time it is named.
 *   - every other type: the folded value, as before.
 * es_norm_migrate leaves identity keys as they are. */
char *es_upsert_entity_ident(db_handle *db, const char *type, const char *value,
                             const char *ident, const char *scope);

/* The key es_upsert_entity_ident would use: *key_out (malloc'd) and
 * *props_out (malloc'd JSON, or NULL: nothing to state). Returns 2 for a
 * 法人番号 key, 1 for a person (either kind), 0 for a plain folded key, -1 out
 * of memory. */
int es_identity_key(const char *type, const char *value, const char *ident,
                    char **key_out, char **props_out);

/* addMention: INSERT ON CONFLICT(entity_id,item_uid,field); bumps
 * mention_count only on a genuinely new (entity,item,field) edge.
 * Shared-graph writer: es_add_mention_scoped(..., NULL). */
void  es_add_mention(db_handle *db, const char *entity_id,
                     const char *item_uid, const char *source_id,
                     const char *surface, const char *field,
                     double confidence, const char *extractor);

/* addMention with an explicit corpus scope (NULL | ES_BREACH_TENANT).
 *
 * The mention is the row that actually carries the disclosure: `surface` is the
 * cleartext identifier and `source_id` is the breach it came out of. It is
 * scoped SEPARATELY from its entity because the two are not the same claim —
 * a shared entity (public email, seen in an article) can still have breach
 * mentions, and those must stay operator-only.
 *
 * Quarantine is sticky on conflict: a later shared write onto the same
 * (entity,item,field) can raise the confidence and refresh the surface but can
 * never clear the scope. */
void  es_add_mention_scoped(db_handle *db, const char *entity_id,
                            const char *item_uid, const char *source_id,
                            const char *surface, const char *field,
                            double confidence, const char *extractor,
                            const char *scope);

/* addRelationship: skip self-edge; one row per (src,dst,rel_type). Returns 1
 * when the edge was written, 0 for a self-edge (skipped), -1 when it was
 * REFUSED or failed.
 *
 * WEIGHT IS DERIVED, NOT SUMMED (2026-12-12). Each call records its evidence
 * in entity_edge_evidence — (edge, evidence_uid) with its `origin` and its
 * own weight clamped to 0..1 — and the edge's weight is the noisy-OR over
 * DISTINCT ORIGINS: 1 − Π(1 − max weight from that origin). Bounded 0..1;
 * the same evidence written again changes nothing; every evidence id is
 * kept. `origin` names what independently produced the evidence (the pivot
 * that reported a finding, the item a co-mention was read in); NULL or ""
 * means the evidence is its own origin. The same origin under a new
 * evidence_uid (the same search re-run) is stored and does NOT raise the
 * weight. A NaN weight is stored as unknown (NULL) and counts for nothing.
 * The edge row's evidence_uid stays the first one seen. Edges stored before
 * this, and tools/migrate_edge_evidence.py: see entitystore.c.
 *
 * An edge with no evidence_uid (NULL or "") is refused (2026-12-07): it is
 * counted (es_edges_refused) and logged, and nothing is written. Rows stored
 * before that with a NULL evidence_uid stay readable as they were. */
int   es_add_relationship(db_handle *db, const char *src_id,
                          const char *dst_id, const char *rel_type,
                          double weight, const char *evidence_uid);
int   es_add_relationship_from(db_handle *db, const char *src_id,
                               const char *dst_id, const char *rel_type,
                               double weight, const char *evidence_uid,
                               const char *origin);

/* 1 − Π(1 − w[i]), each w clamped to 0..1, NaN skipped. The one formula. */
double es_noisy_or(const double *w, int n);

/* How many edges es_add_relationship() has refused for want of a source
 * since the process started. */
long  es_edges_refused(void);

/* tier-2 resolver helpers (entity_merges + union). */
int   es_merge_pair_exists(db_handle *db, const char *a, const char *b);
void  es_record_merge(db_handle *db, const char *a, const char *b,
                      int same, double confidence, const char *reason);
/* Fold loser into survivor; repoint mentions + relationships, append loser
 * canonical to survivor aliases, delete loser, recount, fix FTS. Returns 1 on
 * success.
 *
 * The survivor is chosen deterministically (2026-12-13): the node with an
 * identity key (法人番号 / name+identifier) first, then more mentions, then
 * the earlier first_seen_at, then the smaller id. The loser's properties are
 * json_patch'ed into the survivor's, and a loser's identity key moves to a
 * survivor that has none (its properties then win a conflict), so a merge
 * never drops a 法人番号. A caller that needs to know which id remains reads
 * the entities table afterwards.
 *
 * Returns 0 (refuses) when exactly one side is ES_BREACH_TENANT-scoped: the
 * union appends the loser's canonical to the survivor's aliases and rewrites
 * the survivor's FTS row, so merging a quarantined identifier into a shared
 * node would publish that identifier into entity search — the union is a
 * back door into the very disjunct the scope exists to close. The resolver
 * treats a refusal like any other non-merge. */
int   es_union_entities(db_handle *db, const char *id_a, const char *id_b);

#endif
