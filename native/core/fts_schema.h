/* core/fts_schema.h — the column set of intel_items_fts, and the boot
 * migration that widens it on an already-deployed database.
 *
 * ── WHY v2 EXISTS ─────────────────────────────────────────────────────────
 *
 * v1 was fts5(uid UNINDEXED, title, body, summary, keywords). Everything else
 * on an intel_items row — link, author, tags, and the whole `properties` JSON
 * blob — was unindexed, so `/api/intel/items?q=` could not find an item by its
 * URL, its author, a tag, or any structured field a collector emitted.
 *
 * The worst case was cameras. core/camera_store.c writes ONLY `title` (the
 * merged camera name); the discovery channel, operator, camera_uid, stream and
 * snapshot URLs all live in `properties`. So the entire camera corpus — the
 * largest record_type in the table — was searchable by name and by literally
 * nothing else. v2 indexes link/author/tags/props and fixes that.
 *
 * ── ANSWERING translate.h's OBJECTION ─────────────────────────────────────
 *
 * translate.h option (a) rejected exactly this change, on the grounds that a
 * full-corpus FTS rebuild is "NOT resumable — a rebuild interrupted at 40%
 * leaves an FTS index that silently answers every query, alert predicate,
 * export and corpus lookup with a fraction of the corpus." That objection is
 * correct and it is the reason this migration is written the way it is:
 *
 *   - The whole rebuild is ONE transaction. It is not resumable, but it is
 *     ATOMIC, which is the property that objection actually needs. An
 *     interruption at 40% rolls back to the intact v1 index and the migration
 *     simply runs again on the next boot. There is no window in which a
 *     partial index answers a query. Cost of a crash is time, never silence.
 *
 *   - It runs inside db_open(), BEFORE the HTTP server and the collector
 *     scheduler exist, so there is no concurrent writer to race and no
 *     catch-up pass to get subtly wrong.
 *
 *   - `keywords` is CARRIED OVER, not recomputed. That column is not written
 *     by the ingest path (intel.c hardcodes ''): it holds machine-translated
 *     English (translate.c fts_put_en) and burned-in OCR text (media.c). A
 *     rebuild that dropped it would silently un-translate the corpus and the
 *     only repair would be re-running the LLM over every row. The old values
 *     are copied into a temp table before the old index is dropped.
 *
 *   - `_fts_meta` (present in schema.sql, dead since the Node import) finally
 *     gets a writer: it records the column set, tokenizer and version that
 *     produced the live index.
 *
 * WHAT IT COSTS. One MeCab segmentation pass over every Japanese title/body/
 * summary in the corpus, single-writer, at boot. On a large corpus that is
 * minutes. Set JO_FTS_REBUILD=0 to skip it for one boot if you need the
 * process up immediately; the migration re-arms on the next boot without the
 * flag. Search keeps working against the v1 index, without the new columns.
 *
 * ── THAT LAST SENTENCE USED TO BE A LIE ───────────────────────────────────
 *
 * It said the same thing, and it was exactly backwards. intel.c's write path
 * DELETEd the item's FTS row and then prepared an INSERT naming all nine
 * columns. On a v1 index that prepare fails, so the row was deleted and never
 * put back — and scheduled collectors re-emit continuously, so the index bled
 * rows for as long as the flag was set, with no error surfaced to any API.
 * "JO_FTS_REBUILD=0 keeps search working" named the one state in which every
 * write was a net delete.
 *
 * Two things make the sentence true now, and both are needed:
 *   - fts_insert_sql() below returns the statement matching the LIVE index, so
 *     a v1 database indexes its five columns rather than nothing;
 *   - intel.c orders the DELETE after a successful prepare of that statement,
 *     so any future column drift degrades to a stale row instead of no row.
 */
#ifndef JO_FTS_SCHEMA_H
#define JO_FTS_SCHEMA_H
#include "db.h"

/* Bumped whenever FTS_SCHEMA_COLUMNS changes — OR whenever what goes INTO
 * the columns changes. Recorded in _fts_meta.version, and a live index whose
 * recorded version is lower than this is rebuilt at boot even when its column
 * set already matches.
 *
 *   v2: widened to link/author/tags/props.
 *   v3: same columns; every text now passes through jpnorm_fold() before
 *       MeCab (lib/jpnorm.h — width, kana script, Latin case). The query path
 *       folds the same way, so an index segmented the OLD way would not match
 *       a query segmented the new way (「ドコモ」 stored as ドコモ, asked for
 *       as どこも). The rebuild re-segments every row FROM intel_items, not
 *       from the old index, so nothing is copied forward except `keywords`.
 *
 * COST of a v2→v3 boot: one MeCab pass over the corpus in a single
 * transaction. Measured 2026-08-29 (WSL2, one core, 200-char Japanese
 * bodies): 200,000 rows in 13.5 s ≈ 15k rows/s, so a 13M-row database is
 * ~15 minutes with the process not yet serving — longer if bodies are
 * bigger. Atomic, not resumable: an interrupted run rolls back to the v2
 * index and retries next boot; JO_FTS_REBUILD=0 defers it for one boot.
 *
 *   v4: same columns; the kana fold moved AFTER MeCab (core/fts.c
 *       fts_segment: compat fold → MeCab → jpnorm_fold), on the write and
 *       the query path alike, because a katakana word folded to hiragana
 *       before MeCab was segmented differently in a document and in a query.
 *
 * A CONTENT-ONLY bump (the column set already right, _fts_meta.version lower
 * or missing) no longer drops the index. It is RE-INDEXED IN PLACE, off the
 * boot path: fts_schema_migrate() only notes that it is due, and the serving
 * process's fts_reindex_start() walks intel_items by uid on its own connection,
 * re-segmenting each row and UPDATEing its index row by rowid (uid_map and
 * keywords untouched; a row missing from the index is inserted). Segmentation
 * runs with no transaction open; each batch of FTS_REBUILD_BATCH rows is then
 * written in one short BEGIN IMMEDIATE behind the writer gate, with its
 * progress row (_fts_reindex) in the same commit, so an interrupted run
 * resumes where it stopped. The old index answers queries throughout: every
 * row is either the old or the new form, and fts_query_expr() asks the old
 * form too, so search loses nothing it had; /api/intel/items says so
 * (meta.fts_index) while the pass runs. A corpus of at most one batch is
 * re-indexed synchronously at boot. JO_FTS_REBUILD=0 defers it. */
#define FTS_SCHEMA_VERSION 4

/* The single source of truth for the column set. schema.sql repeats it
 * verbatim for the fresh-database case (CREATE ... IF NOT EXISTS cannot widen
 * an existing table, which is the entire reason this module exists); if you
 * change one, change the other. */
#define FTS_SCHEMA_COLUMNS \
  "uid UNINDEXED, title, body, summary, keywords, link, author, tags, props"
#define FTS_SCHEMA_TOKENIZER "unicode61 remove_diacritics 1"

/* The column added by v2 that is probed to decide whether a rebuild is due.
 * Must be a column name that exists in FTS_SCHEMA_COLUMNS and did NOT exist in
 * the previous version. */
#define FTS_SCHEMA_SENTINEL_COL "props"

/* Flatten a JSON document into indexable text: object → VALUES only (keys are
 * schema noise — nobody searches for the word "discovery_channel"), array →
 * elements, nested containers recursed, scalars stringified, all space-joined.
 * Non-JSON / empty input yields "". Individual strings longer than
 * FTS_FLATTEN_MAX_VALUE and output past FTS_FLATTEN_MAX_TOTAL are dropped, so
 * a base64 thumbnail or an inline GeoJSON ring cannot bloat the index.
 * Returns malloc'd; caller frees. Never returns NULL. */
#define FTS_FLATTEN_MAX_VALUE 512
#define FTS_FLATTEN_MAX_TOTAL 4096
char *fts_flatten_json(const char *json);

/* fts_segment() for a record BODY: a body that is a JSON object or array is
 * segmented as its values (fts_flatten_json's walk), never its keys; any
 * other body exactly as fts_segment() would. Returns malloc'd. */
char *fts_segment_body(const char *body);

/* Idempotent. No-op when intel_items_fts already carries FTS_SCHEMA_COLUMNS
 * at FTS_SCHEMA_VERSION. A wrong column set (v1) is rebuilt here, drop and
 * refill in resumable batches, and intel_items_fts_uid_map rewritten to
 * match; a content-only bump is only NOTED here (re-indexed in place by
 * fts_reindex_start, or at once when the corpus is one batch or less). Call from db_open()'s boot
 * migration block, AFTER translate_migrate() (whose translate_state table this
 * rewinds) and before the server starts. Failures are logged and leave the
 * existing index untouched. */
void fts_schema_migrate(db_handle *db);

/* Does the LIVE intel_items_fts carry the v2 column set? Probed once per
 * process (the answer is a property of the database, not of a connection) and
 * re-probed after a successful rebuild. */
int fts_index_is_v2(sqlite3 *h);

/* The INSERT statement that matches the live index, so the write path can
 * never fail to prepare against a database it is otherwise happy to read.
 * Static storage; do not free.
 *
 *   v2: (uid,title,body,summary,keywords,link,author,tags,props)
 *       VALUES(?1,?2,?3,?4,'',?5,?6,?7,?8)
 *   v1: (uid,title,body,summary,keywords) VALUES(?1,?2,?3,?4,'')
 *
 * ?1..?4 mean the same thing in both; ?5..?8 exist only in the v2 form. Ask
 * fts_index_is_v2() before binding them. `keywords` is literal '' in both —
 * see the header comment: it is translate.c's and media.c's column, not the
 * ingest path's. */
const char *fts_insert_sql(sqlite3 *h);

/* ── the in-place re-index (content-only version bumps; see v4 above) ───── */

/* Serve path only, after the server's other workers are up: starts the
 * background re-index if fts_schema_migrate() found one due (no-op
 * otherwise, and under JO_FTS_REBUILD=0). Opens its own connection.
 * fts_reindex_stop() asks it to stop after the current row and joins it;
 * call before db_close(). Progress already committed is kept. */
void fts_reindex_start(db_handle *db);
void fts_reindex_stop(void);

/* The pass itself, synchronously, on `db` (which must be a connection this
 * thread owns). At most `max_batches` batches (<= 0: until done). Returns 1
 * when the index is current (meta stamped, progress row gone), 0 when it
 * stopped early with its progress committed, -1 on an error (the failed
 * batch rolled back, earlier ones kept). For the worker and the tests. */
int fts_reindex_run(db_handle *db, const volatile int *cancel, long long max_batches);

/* The index's state for /api/status: {"version","target","state",
 * "reindexed","total","lastUid","startedAt","rowsPerSec","etaSec","note"}.
 * state: current | pending | rebuilding | deferred | failed. Point reads
 * only. Caller owns the returned cJSON (void * keeps cJSON out of this
 * header; cast to cJSON *). */
void *fts_index_status_json(db_handle *db);

/* For a search answer: NULL while the index is current, else the state word
 * above, with the rows re-indexed so far and the corpus size at the start of
 * the pass (-1 when not known). No database access; safe on the event loop. */
const char *fts_index_search_state(long long *done, long long *total);

#endif
