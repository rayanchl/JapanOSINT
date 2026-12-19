/* core/entity_review.{c,h} — when the entity resolver may merge two nodes,
 * and the queue of the merges a person has to decide.
 *
 * WHY (audit 2026-12-12, owner's decision "deterministic corroboration +
 * review queue; companies keyed on 法人番号"). The resolver used to fold every
 * pair the LLM judge called same=1 at confidence >= 0.7: an unconstrained
 * completion's self-reported confidence was the whole decision, and a merge
 * cannot be undone (the loser's row is deleted). Two unrelated people named
 * 田中太郎 were one bad answer away from becoming one node.
 *
 * Now a merge is AUTOMATIC only when the judge says same AND the two
 * entities share an exact identifier — a 法人番号, an email, a phone number,
 * a URL or another exact id — each read beside its entity in a collected
 * item (entity_corroboration). Two companies with DIFFERENT 法人番号 are
 * different legal persons, whatever the judge says: the pair is closed as
 * rejected and never merged. Everything else the judge calls same goes to
 * entity_merge_review as `pending`, for a person: merge_review_approve()
 * performs the union, merge_review_reject() closes it. A person is never
 * merged on a name alone.
 *
 * "Beside its entity" is deliberately narrow: an identifier counts for an
 * entity only in an item where that entity is the ONLY one of its type and
 * the identifier the only one of its type. An item listing 200 companies and
 * their 200 corporate numbers says nothing about which number is whose, so it
 * corroborates nothing. And an identifier counts only when it is not another
 * workspace's: the identifier entity is shared (tenant_id NULL) or the
 * owner's own workspace's, read in an item that is shared ('legacy') or that
 * workspace's. A private identifier of workspace A never decides (or names,
 * in `corroboration`) a merge of shared or workspace-B entities.
 *
 * The verdict that queued a pair is kept with the model that gave it
 * (`model`, what the generation server's /v1/models said, or "" when it
 * could not be read), so verdicts from two models are never mistaken for
 * one. */
#ifndef JO_ENTITY_REVIEW_H
#define JO_ENTITY_REVIEW_H
#include "db.h"

/* The judge's same=1 verdicts at or above this confidence are considered at
 * all (merged when corroborated, else queued); below it they are recorded in
 * entity_merges and nothing else happens. The value in force is the
 * threshold registry's "entity_merge_verdict_min" (core/thresholds.c). */
#define ENTITY_MERGE_VERDICT_MIN_DEFAULT 0.70

/* CREATE TABLE IF NOT EXISTS entity_merge_review (+ index). Idempotent; every
 * function below calls it. */
void entity_review_ensure(db_handle *db);

/* Shared-identifier check for a candidate pair.
 *    1  corroborated: both carry the same exact identifier; `why` names it
 *       ("tax_id 1234567890123" style, type and value)
 *   -1  contradicted: both are companies carrying DIFFERENT 法人番号
 *       (13-digit corporate numbers, 「T」 registration numbers folded to
 *       their 13 digits); `why` names both
 *    0  neither (`why` = "no shared identifier")
 * `why` may be NULL. */
int  entity_corroboration(db_handle *db, const char *a, const char *b,
                          char *why, size_t why_cap);

/* The pair's 13-digit 法人番号 from an identifier value: digits only after
 * width folding, an optional leading T/t (適格請求書発行事業者登録番号) and
 * hyphens/spaces dropped. 1 and `out` (14 bytes) filled when it is exactly 13
 * digits, else 0. */
int  entity_corp_number(const char *value, char out[14]);

/* What the resolver does with one same=1 verdict at or above the floor:
 *   ENTITY_DECIDE_MERGED    corroborated and es_union_entities() folded it
 *   ENTITY_DECIDE_QUEUED    put (or already) pending in the review queue
 *   ENTITY_DECIDE_REJECTED  contradicted by 法人番号: closed as rejected
 *   ENTITY_DECIDE_SKIPPED   an entity no longer exists, or the union refused
 *                           (cross-scope), or a person already decided it */
typedef enum {
  ENTITY_DECIDE_SKIPPED = 0, ENTITY_DECIDE_MERGED, ENTITY_DECIDE_QUEUED,
  ENTITY_DECIDE_REJECTED
} entity_decision;

entity_decision entity_merge_decide(db_handle *db, const char *a,
                                    const char *b, double confidence,
                                    const char *reason, const char *model);

/* ── the review queue (for the HTTP routes) ──────────────────────────────
 *
 * merge_review_list: one page of the queue as JSON, newest first:
 *   {"data":[{entity_a, entity_b, type, canonical_a, canonical_b,
 *             confidence, reason, model, corroboration, status, created_at,
 *             decided_at, decided_by}],
 *    "meta":{"status":…, "total":N, "limit":L, "offset":O}}
 * `status` "pending" | "approved" | "rejected" | NULL (all). `tenant`: NULL
 * for a platform operator (every row); otherwise only pairs whose BOTH sides
 * are that tenant's, or shared (tenant_id NULL) entities that still exist and
 * that the tenant can see (INTEL_ATTR_ENTITY_MENTIONED, core/intel_attr.h: an
 * entity only another workspace's search produced is not shown). `limit` <= 0
 * means 50 and is lowered to MERGE_REVIEW_LIMIT_MAX (meta.limit_asked says
 * so); `total` always says how many rows match, `has_more` whether rows
 * remain past the page. Caller frees. NULL on allocation or database
 * failure (never an empty queue). */
#define MERGE_REVIEW_LIMIT_MAX 500
char *merge_review_list(db_handle *db, const char *status, const char *tenant,
                        int limit, int offset);

/* Decide a pending pair (a, b in either order). `user` is recorded as
 * decided_by. `tenant` as in merge_review_list: a pair the caller may not see
 * is "not found".
 *   approve: es_union_entities(), then status approved.
 *   reject:  status rejected; nothing else changes.
 * Returns 0 done; -1 not found (or not visible); -2 not pending (already
 * decided); -3 the union refused or an entity is gone (the row stays
 * pending, with the reason in `err`); -4 database error. `err` may be NULL. */
int merge_review_approve(db_handle *db, const char *a, const char *b,
                         const char *user, const char *tenant,
                         char *err, size_t err_cap);
int merge_review_reject(db_handle *db, const char *a, const char *b,
                        const char *user, const char *tenant);

#endif
