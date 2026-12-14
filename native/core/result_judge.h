/* core/result_judge.{c,h} — THREE OUTCOMES for one pivot's answer (2026-12-07).
 *
 * WHY. The dispatcher's verdict was `rc >= 0 && records > 0`, confidence a flat
 * 70. A pivot that emitted ONE record saying nothing — the entity echoed back,
 * a bare link to a search page, `{"found":false}`, `{"status":"INVALID"}` —
 * was a success at 70, exactly like a registry that returned forty filings.
 * The pivot sweep already flagged those (`link_only`, `says_failed`) as
 * heuristics for a human; nothing the dispatcher decided with knew about them.
 * The sibling project measured the same question over 76 "successes" and found
 * 17 that had obtained nothing (OSINTsaas AUDIT.md §0g, `result_judge()`).
 *
 * WHAT IT DECIDES, per dispatch:
 *   data          at least one record says something the caller did not send
 *   empty         the upstream answered, and the answer is "nothing": no
 *                 records, a declared `no_data`, or records that only say
 *                 "not found" / `found:false`
 *   not_obtained  nothing was obtained at all: the run failed, the upstream
 *                 refused (fetch-failure disclosure), no key is configured,
 *                 or every record is only links, the request echoed back,
 *                 engine bookkeeping, or an error the upstream reported
 *
 * THE CONTRACT (the structural judgement is the rule; two things outrank it):
 *   - a `collector-status-notice` whose status is `no_data` (or `not_found`)
 *     and no records → empty; `needs_credential` / `no_api_key` →
 *     not_obtained (not_configured); a `collector-fetch-failure` → not_obtained
 *     (refused). These notices already existed; they now decide the outcome.
 *   - an hpengine ROW may declare `outcome_when = "path=value:outcome"`
 *     (lib/hpengine.h). The dispatcher hands the row's declaration to the
 *     judge (rj_tally_add_declared), which reads it against the stored
 *     record. Nothing is written into the record for it.
 *
 * A COLLECTOR DOES NOT JUDGE ITSELF (owner's decision 2026-12-12). Records
 * used to be able to carry `"jo_outcome"`, taken at its word — and a value
 * the judge did not know ("failed", "gated") was taken as DATA at confidence
 * 70. The key is gone: it is not read, and a record that still carries it is
 * judged on what it says like any other. A collector stays honest by
 * structure: an honest empty is no record, a refusal is a failure (return
 * <0, or the fetch-failure disclosure), a missing key is jo_needs_credential.
 *
 * WHAT IT DOES NOT DO. It never drops, edits or reorders a record (rule 2):
 * every record is still stored, captured and served; the outcome is a verdict
 * beside them. It cannot recognise a STATIC TEMPLATE it has not been told
 * about — a page that says the same paragraph for every entity reads as data
 * unless its text is engine bookkeeping. A payload cut mid-JSON is read as
 * text and counted as data: the judge may fail to demote, it must never
 * demote what it could not read. A record with NOTHING in it (no title, no
 * summary, no payload) is not that case: it is not_obtained, "blank_record".
 *
 * Pure: no database, no network. Called by dual_emit() (live) and
 * osint_rejudge() (offline replay) through the same tally, so the replay
 * measures exactly the live rule. Pinned by tests/unit/test_result_judge.c. */
#ifndef JO_RESULT_JUDGE_H
#define JO_RESULT_JUDGE_H

#include "../source.h"

typedef enum { RJ_DATA = 0, RJ_EMPTY = 1, RJ_NOT_OBTAINED = 2 } rj_outcome;

/* "data" | "empty" | "not_obtained" */
const char *rj_outcome_name(rj_outcome o);

/* One record (never a notice). Returns its class and sets *why (static string,
 * may be NULL) to the reason when the class is not RJ_DATA:
 *   "declared", "says_not_found", "says_failed", "link_only", "search_link",
 *   "echo_only", "no_content", "blank_record". `entity` may be NULL. */
rj_outcome rj_judge_record(const intel_item *it, const char *entity,
                           const char **why);

/* The same, for a record emitted by a row that declares `outcome_when`
 * (NULL or "" = no declaration: exactly rj_judge_record). A matching entry
 * decides the record ("declared" when it is not data). */
rj_outcome rj_judge_record_declared(const intel_item *it, const char *entity,
                                    const char *outcome_when, const char **why);

/* 1 and *out set when an entry of `outcome_when` matches the record whose
 * JSON payload is `payload` (the flattened record hpengine stores: `path` is
 * a top-level key, matched exactly, and `value` the field as the engine
 * renders a scalar). 0 when nothing matches, the payload is not a JSON
 * object, or the spec is malformed. */
int rj_declared(const char *outcome_when, const char *payload, rj_outcome *out);

typedef struct {
  int data, empty, not_obtained;
  const char *why_empty, *why_not;      /* first reason seen of each class */
  /* THE ANSWER'S SHAPE (2026-12-11): an order-independent hash of every
   * record's text with the entity blanked (rj_record_shape). Two answers with
   * the same shape for two DIFFERENT entities said the same thing about both
   * — a page template, not a finding (core/answer_template.h). `shape_unread`
   * counts records it could not read (a replay's counted-only rows): any
   * such record and the shape is not compared with anything. */
  unsigned long long shape;
  int shape_n, shape_unread;
} rj_tally;

void rj_tally_add(rj_tally *t, const intel_item *it, const char *entity);
void rj_tally_add_declared(rj_tally *t, const intel_item *it, const char *entity,
                           const char *outcome_when);

/* One record's shape: FNV-1a over its title, summary and every string or
 * number leaf of its JSON payload, skipping the request-echo / engine keys
 * judged above and every value that is only a link (an http(s) URL — a
 * session token in a download link must not make two template answers
 * differ), with each occurrence of `entity` (ASCII case-insensitive) replaced
 * by one marker. 0 when there is nothing to read (*h untouched). */
int rj_record_shape(const intel_item *it, const char *entity, unsigned long long *h);

/* The tally's shape as 16 hex digits into out[17]; "" when it cannot be
 * compared (no records, or a record that could not be read). */
void rj_tally_shape_hex(const rj_tally *t, char out[17]);

/* The run's outcome from what it returned (`rc`), how many RECORDS the sink
 * accepted (`n_records`, notices excluded), the per-record tally, and the
 * first notice status (`notice_status`: "needs_credential", "fetch_failed",
 * "no_data", … or NULL/""). *why (may be NULL) receives a short reason:
 *   data: NULL; empty: "no_records" | "declared_empty" | "says_not_found" |
 *   "declared"; not_obtained: "service_error" | "refused" | "not_configured" |
 *   "link_only" | "search_link" | "echo_only" | "says_failed" | "no_content" |
 *   "blank_record" | "declared" | the notice's own status. */
rj_outcome rj_verdict(const rj_tally *t, int rc, int n_records,
                      const char *notice_status, const char **why);

#endif
