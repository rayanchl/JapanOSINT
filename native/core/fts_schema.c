#include "fts_schema.h"
#include "fts.h"
#include "../third_party/cJSON.h"
#include "../third_party/sqlite3.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>
#include "../lib/joclock.h"
#include "../lib/joenv.h"
#include "../lib/jpnorm.h"

/* ── JSON → indexable text ────────────────────────────────────────────── */

typedef struct { char *p; size_t n, cap; } sbuf;

static void sb_raw(sbuf *b, const char *s, size_t len) {
  if (b->n >= FTS_FLATTEN_MAX_TOTAL) return;
  if (len > FTS_FLATTEN_MAX_TOTAL - b->n) len = FTS_FLATTEN_MAX_TOTAL - b->n;
  if (b->n + len + 1 > b->cap) {
    size_t nc = b->cap ? b->cap : 256;
    while (nc < b->n + len + 1) nc *= 2;
    char *np = realloc(b->p, nc);
    if (!np) return;                       /* keep what we have, stop growing */
    b->p = np; b->cap = nc;
  }
  if (b->n + len + 1 > b->cap) return;
  memcpy(b->p + b->n, s, len);
  b->n += len;
  b->p[b->n] = '\0';
}

/* One value, space-separated from the previous. Oversized strings are dropped
 * whole rather than truncated: a 40 KB base64 thumbnail contributes no real
 * tokens, and half of one is worse than none. */
static void sb_word(sbuf *b, const char *s) {
  if (!s || !*s) return;
  size_t len = strlen(s);
  if (len > FTS_FLATTEN_MAX_VALUE) return;
  if (b->n) sb_raw(b, " ", 1);
  sb_raw(b, s, len);
}

static void flatten_val(sbuf *b, const cJSON *v, int depth) {
  if (!v || depth > 6 || b->n >= FTS_FLATTEN_MAX_TOTAL) return;
  if (cJSON_IsObject(v) || cJSON_IsArray(v)) {
    /* Members, not keys: nobody searches for the word "discovery_channel". */
    const cJSON *it;
    cJSON_ArrayForEach(it, v) flatten_val(b, it, depth + 1);
    return;
  }
  if (cJSON_IsString(v)) { sb_word(b, v->valuestring); return; }
  if (cJSON_IsNumber(v)) {
    char t[40];
    double d = v->valuedouble;
    if (d == (double)(long long)d) snprintf(t, sizeof t, "%lld", (long long)d);
    else                           snprintf(t, sizeof t, "%g", d);
    sb_word(b, t);
    return;
  }
  /* true/false/null carry nothing a human would type into a search box. */
}

char *fts_flatten_json(const char *json) {
  sbuf b = {NULL, 0, 0};
  if (json && *json) {
    cJSON *j = cJSON_Parse(json);
    if (j) { flatten_val(&b, j, 0); cJSON_Delete(j); }
    else     sb_word(&b, json);          /* not JSON after all: index verbatim */
  }
  if (!b.p) { b.p = malloc(1); if (b.p) b.p[0] = '\0'; }
  return b.p;
}

/* A record body as the index sees it. Hand-written collectors pass the
 * record's own JSON as `body` (205 files did on 2026-10-25), and segmenting
 * that verbatim indexes its KEYS: every record of a register then shares
 * most of its tokens, so core/simhash.c fingerprints them all as
 * near-duplicates of each other — one false cluster, and a band bucket each
 * insert has to scan. San Francisco's business register crawled at 23
 * records a second through that until its collector stopped passing JSON.
 * A body that parses as a JSON object or array is indexed as its VALUES
 * (flatten_val, exactly as properties are); any other body is segmented as
 * it always was. The stored body is not touched. */
char *fts_segment_body(const char *body) {
  if (!body) return fts_segment("");
  const char *p = body;
  while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
  if (*p == '{' || *p == '[') {
    cJSON *j = cJSON_Parse(p);
    if (j && (cJSON_IsObject(j) || cJSON_IsArray(j))) {
      sbuf b = {NULL, 0, 0};
      flatten_val(&b, j, 0);
      cJSON_Delete(j);
      char *seg = fts_segment(b.p ? b.p : "");
      free(b.p);
      return seg;
    }
    cJSON_Delete(j);
  }
  return fts_segment(body);
}

/* ── schema probes ───────────────────────────────────────────────────── */

static int table_exists(sqlite3 *h, const char *name) {
  sqlite3_stmt *s; int found = 0;
  if (sqlite3_prepare_v2(h,
        "SELECT 1 FROM sqlite_master WHERE type IN ('table','view') AND name=?1",
        -1, &s, NULL) != SQLITE_OK)
    return 0;
  sqlite3_bind_text(s, 1, name, -1, SQLITE_TRANSIENT);
  found = (sqlite3_step(s) == SQLITE_ROW);
  sqlite3_finalize(s);
  return found;
}

/* PRAGMA table_info works on fts5 virtual tables and lists the declared
 * columns, which is what tells v1 from v2 apart. */
static int has_col(sqlite3 *h, const char *table, const char *col) {
  char sql[128];
  snprintf(sql, sizeof sql, "PRAGMA table_info(%s)", table);
  sqlite3_stmt *s;
  if (sqlite3_prepare_v2(h, sql, -1, &s, NULL) != SQLITE_OK) return 0;
  int found = 0;
  while (!found && sqlite3_step(s) == SQLITE_ROW) {
    const char *n = (const char *)sqlite3_column_text(s, 1);
    if (n && strcmp(n, col) == 0) found = 1;
  }
  sqlite3_finalize(s);
  return found;
}

/* ── the live index shape, as the WRITE path needs it ─────────────────── */

/* Cached because it is a property of the DATABASE, not of a connection, and
 * intel.c asks once per emitted item. -1 = not probed yet. */
static pthread_mutex_t g_shape_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_shape = -1;

int fts_index_is_v2(sqlite3 *h) {
  pthread_mutex_lock(&g_shape_mu);
  if (g_shape < 0 && h)
    g_shape = has_col(h, "intel_items_fts", FTS_SCHEMA_SENTINEL_COL);
  int v = (g_shape > 0);
  pthread_mutex_unlock(&g_shape_mu);
  return v;
}

const char *fts_insert_sql(sqlite3 *h) {
  /* The v1 statement is not a fallback nobody will hit: it is the state of
   * every database that has not yet completed the rebuild, including one
   * booted with JO_FTS_REBUILD=0. Naming nine columns there fails to prepare,
   * which is precisely how the write path turned into a pure delete. */
  return fts_index_is_v2(h)
    ? "INSERT INTO intel_items_fts"
      "(uid,title,body,summary,keywords,link,author,tags,props)"
      " VALUES(?1,?2,?3,?4,'',?5,?6,?7,?8)"
    : "INSERT INTO intel_items_fts(uid,title,body,summary,keywords)"
      " VALUES(?1,?2,?3,?4,'')";
}

static long long scalar_i64(sqlite3 *h, const char *sql) {
  sqlite3_stmt *s; long long v = 0;
  if (sqlite3_prepare_v2(h, sql, -1, &s, NULL) != SQLITE_OK) return 0;
  if (sqlite3_step(s) == SQLITE_ROW) v = sqlite3_column_int64(s, 0);
  sqlite3_finalize(s);
  return v;
}

/* FNV-1a over columns+tokenizer — _fts_meta.fingerprint, so a future version
 * can tell "same v2 number, different columns" from a real match. */
static void schema_fingerprint(char out[17]) {
  const char *src = FTS_SCHEMA_COLUMNS "|" FTS_SCHEMA_TOKENIZER;
  unsigned long long hsh = 1469598103934665603ULL;
  for (const unsigned char *p = (const unsigned char *)src; *p; p++) {
    hsh ^= *p; hsh *= 1099511628211ULL;
  }
  snprintf(out, 17, "%016llx", hsh);
}

static double now_ms(void) { return (double)jo_wall_ms(); }

/* ── the rebuild ─────────────────────────────────────────────────────── */

/* BATCHED AND RESUMABLE. The rebuild used to be ONE transaction over the
 * whole corpus — drop the index, re-segment every row, commit at the end —
 * while db.c's journal_size_limit comment described "per-batch commits" that
 * did not exist. On the 4.3M-row repair that comment cites, one transaction
 * means every rewritten page of the index sits in the WAL until the final
 * COMMIT (the -wal file grows to the size of the new index, and
 * journal_size_limit cannot truncate a WAL that is still being written), and a
 * crash or kill at row 4.2M throws the whole pass away and starts over.
 *
 * Now three phases, each its own transaction(s):
 *   1. SETUP, one transaction: snapshot non-empty keywords into a PERSISTENT
 *      table (it must survive a restart, so not TEMP), drop and recreate the
 *      index, clear uid_map, and write the progress row in _fts_rebuild.
 *   2. FILL, FTS_REBUILD_BATCH rows per commit, walking intel_items by uid
 *      (the PRIMARY KEY's index — rowids of a table without an INTEGER PRIMARY
 *      KEY can be renumbered by VACUUM, uids cannot). The progress row's
 *      last_uid advances in the same transaction as the batch it describes.
 *   3. FINISH, one transaction: drop the snapshot, recreate the uid_map rowid
 *      index, re-point translate.c's watermark, stamp _fts_meta, delete the
 *      progress row.
 * A boot that finds a progress row skips straight to FILL from last_uid. A
 * failed batch rolls back only itself. A row already in uid_map when FILL
 * reaches it was written by ingest after SETUP — newer than anything the
 * rebuild would write — and is left alone. Until FINISH, search sees a
 * partial index (rows past last_uid are missing); that is logged, and it is
 * the price of not holding the whole corpus in one transaction. */
#ifndef FTS_REBUILD_BATCH
#define FTS_REBUILD_BATCH 5000
#endif
#define FTS_STR_(x) #x
#define FTS_STR(x) FTS_STR_(x)

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_ran = 0;

/* Resume point: 1 and `last_uid` filled when a rebuild TO THIS VERSION is in
 * progress. One left by a build with a different FTS_SCHEMA_VERSION is not
 * resumed — its half-index holds the old segmentation — so the version check
 * below sees a stale index and SETUP starts over. */
static int rebuild_pending(sqlite3 *h, char *last_uid, size_t n) {
  if (!table_exists(h, "_fts_rebuild")) return 0;
  sqlite3_stmt *s; int found = 0;
  if (sqlite3_prepare_v2(h, "SELECT last_uid FROM _fts_rebuild WHERE id=1 AND target_version="
                         FTS_STR(FTS_SCHEMA_VERSION),
                         -1, &s, NULL) != SQLITE_OK)
    return 0;
  if (sqlite3_step(s) == SQLITE_ROW) {
    const char *u = (const char *)sqlite3_column_text(s, 0);
    snprintf(last_uid, n, "%s", u ? u : "");
    found = 1;
  }
  sqlite3_finalize(s);
  return found;
}

/* _fts_meta has been in schema.sql (inherited from the Node database) with
 * zero readers and zero writers since the C port. The rebuild and the
 * re-index are its writers: what the live index actually is, and when it was
 * built. Inside the caller's transaction. */
static void stamp_meta(sqlite3 *h) {
  sqlite3_stmt *met;
  if (!table_exists(h, "_fts_meta") ||
      sqlite3_prepare_v2(h,
        "INSERT INTO _fts_meta(name,fingerprint,columns,tokenizer,version,rebuilt_at)"
        " VALUES('intel_items_fts',?1,?2,?3,?4,"
        "        strftime('%Y-%m-%dT%H:%M:%SZ','now'))"
        " ON CONFLICT(name) DO UPDATE SET fingerprint=excluded.fingerprint,"
        "   columns=excluded.columns, tokenizer=excluded.tokenizer,"
        "   version=excluded.version, rebuilt_at=excluded.rebuilt_at",
        -1, &met, NULL) != SQLITE_OK)
    return;
  char fp[17]; schema_fingerprint(fp);
  sqlite3_bind_text(met, 1, fp, -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(met, 2, FTS_SCHEMA_COLUMNS, -1, SQLITE_STATIC);
  sqlite3_bind_text(met, 3, FTS_SCHEMA_TOKENIZER, -1, SQLITE_STATIC);
  sqlite3_bind_int(met, 4, FTS_SCHEMA_VERSION);
  sqlite3_step(met);
  sqlite3_finalize(met);
}

/* ── the in-place re-index: state ─────────────────────────────────────── */

enum { RX_UNKNOWN, RX_CURRENT, RX_PENDING, RX_RUNNING, RX_DEFERRED, RX_FAILED };
static const char *const rx_names[] = {
  "unknown", "current", "pending", "rebuilding", "deferred", "failed" };

/* What this process knows; /api/status adds the persisted progress row. */
static struct {
  pthread_mutex_t mu;
  int state;
  long long live_ver;          /* _fts_meta.version when the state was set   */
  long long done, total;       /* rows re-indexed (cumulative) / corpus size */
  long long done0;             /* `done` when this process's pass began      */
  double t0;                   /* when it began (ms); 0 = not running here   */
  double wmax_ms;              /* longest write transaction of this pass     */
} g_rx = { PTHREAD_MUTEX_INITIALIZER, RX_UNKNOWN, 0, 0, -1, 0, 0, 0 };

static void rx_set_state(int st, long long live_ver) {
  pthread_mutex_lock(&g_rx.mu);
  g_rx.state = st;
  g_rx.live_ver = live_ver;
  pthread_mutex_unlock(&g_rx.mu);
}

const char *fts_index_search_state(long long *done, long long *total) {
  pthread_mutex_lock(&g_rx.mu);
  int st = g_rx.state;
  if (done)  *done = g_rx.done;
  if (total) *total = g_rx.total;
  pthread_mutex_unlock(&g_rx.mu);
  /* UNKNOWN: this process never ran the migration (it opened no primary
   * handle), so it has nothing to say rather than a guess. */
  return (st == RX_CURRENT || st == RX_UNKNOWN) ? NULL : rx_names[st];
}

void fts_schema_migrate(db_handle *db) {
  if (!db || !db->h) return;
  pthread_mutex_lock(&g_mu);
  if (g_ran) { pthread_mutex_unlock(&g_mu); return; }
  g_ran = 1;
  pthread_mutex_unlock(&g_mu);

  sqlite3 *h = db->h;
  if (!table_exists(h, "intel_items_fts")) return;   /* schema.sql owns create */
  char last_uid[1024] = "";
  int resuming = rebuild_pending(h, last_uid, sizeof last_uid);
  /* Two reasons to rebuild: the column set is old (v1: sentinel missing), or
   * the columns are right but the CONTENT was produced by an older
   * segmentation (v3 folds before MeCab; see fts_schema.h). The second is
   * read from _fts_meta.version; a v2-shaped index with no _fts_meta row
   * (a database created fresh from schema.sql before this module wrote
   * meta) counts as unknown and is rebuilt once, which then records it. */
  int shape_ok = has_col(h, "intel_items_fts", FTS_SCHEMA_SENTINEL_COL);
  long long live_ver = table_exists(h, "_fts_meta")
    ? scalar_i64(h, "SELECT version FROM _fts_meta WHERE name='intel_items_fts'")
    : 0;
  if (!resuming && shape_ok && live_ver >= FTS_SCHEMA_VERSION) {
    rx_set_state(RX_CURRENT, live_ver);
    return;
  }

  int allow = jo_env_bool("JO_FTS_REBUILD", 1);

  /* CONTENT-ONLY (the columns are right; what is in them is older, or not
   * recorded): re-indexed in place, never dropped, and — unless the corpus is
   * at most one batch — not here. db_open() is every process's boot, tools
   * and tests included; the serving process runs the pass in the background
   * (fts_reindex_start), and the old index answers queries until it ends. */
  if (!resuming && shape_ok) {
    if (!allow) {
      rx_set_state(RX_DEFERRED, live_ver);
      fprintf(stderr, "[fts] intel_items_fts content is v%lld (< v%d) and "
                      "JO_FTS_REBUILD=0 — re-index deferred; search keeps using "
                      "the v%lld rows (queries also ask that form), and "
                      "width/kana variants that only the v%d segmentation "
                      "joins stay unmatched until a boot without the flag\n",
              live_ver, FTS_SCHEMA_VERSION, live_ver, FTS_SCHEMA_VERSION);
      return;
    }
    long long small = scalar_i64(h, "SELECT COUNT(*) FROM (SELECT 1 FROM intel_items"
                                    " LIMIT " FTS_STR(FTS_REBUILD_BATCH) " + 1)");
    if (small <= FTS_REBUILD_BATCH) {
      rx_set_state(RX_PENDING, live_ver);
      fts_reindex_run(db, NULL, 0);           /* one batch: done before serving */
      return;
    }
    rx_set_state(RX_PENDING, live_ver);
    fprintf(stderr, "[fts] intel_items_fts content is v%lld, target v%d: "
                    "re-indexing in place in the background once the server is "
                    "up (%d rows per commit, resumable; JO_FTS_REBUILD=0 defers "
                    "it; progress in /api/status ftsIndex)\n",
            live_ver, FTS_SCHEMA_VERSION, FTS_REBUILD_BATCH);
    return;
  }

  if (!allow) {
    if (resuming)
      fprintf(stderr, "[fts] an interrupted intel_items_fts rebuild is pending "
                      "(resume after uid '%s') and JO_FTS_REBUILD=0 — skipping; "
                      "rows past that point are NOT in the search index until a "
                      "boot without the flag finishes it\n", last_uid);
    else
      fprintf(stderr, "[fts] intel_items_fts is v1 and JO_FTS_REBUILD=0 — skipping "
                      "rebuild; link/author/tags/properties stay UNSEARCHABLE "
                      "(ingest writes the five v1 columns and does NOT drain the "
                      "index; re-run without the flag to widen it)\n");
    rx_set_state(RX_DEFERRED, live_ver);
    return;
  }

  long long nrows = scalar_i64(h, "SELECT COUNT(*) FROM intel_items");
  double t0 = now_ms();
  sqlite3_stmt *sel = NULL, *ins = NULL, *map = NULL, *have = NULL,
               *prog = NULL;
  char *e = NULL;
  int in_txn = 0;

#define EXEC(sql) do {                                                        \
    if (sqlite3_exec(h, (sql), NULL, NULL, &e) != SQLITE_OK) {                \
      fprintf(stderr, "[fts] rebuild failed (%s): %s\n", (sql), e ? e : "?"); \
      sqlite3_free(e); e = NULL; goto fail;                                   \
    }                                                                         \
  } while (0)

  if (resuming) {
    fprintf(stderr, "[fts] resuming intel_items_fts rebuild -> v%d after uid "
                    "'%s' (%lld items in corpus, %d per commit)\n",
            FTS_SCHEMA_VERSION, last_uid, nrows, FTS_REBUILD_BATCH);
  } else {
    fprintf(stderr, "[fts] rebuilding intel_items_fts -> v%d over %lld items "
                    "(%d per commit; an interrupted run resumes next boot)\n",
            FTS_SCHEMA_VERSION, nrows, FTS_REBUILD_BATCH);

    /* ── 1. SETUP ── */
    EXEC("BEGIN IMMEDIATE");
    in_txn = 1;

    /* keywords is NOT derivable from intel_items: the ingest path writes ''
     * and the real content is pushed in later by translate.c (machine
     * English) and media.c (OCR text). Dropping the index without saving it
     * would silently un-translate the corpus, repairable only by re-running
     * the LLM over every row. Snapshot the non-empty ones first — on an
     * untranslated corpus this table is empty and costs nothing. */
    EXEC("DROP TABLE IF EXISTS _fts_rebuild_kw");
    EXEC("CREATE TABLE _fts_rebuild_kw (uid TEXT PRIMARY KEY, keywords TEXT)"
         " WITHOUT ROWID");
    EXEC("INSERT OR IGNORE INTO _fts_rebuild_kw(uid,keywords) "
         "SELECT m.uid, f.keywords "
         "  FROM intel_items_fts_uid_map m "
         "  JOIN intel_items_fts f ON f.rowid = m.rowid "
         " WHERE f.keywords IS NOT NULL AND f.keywords <> ''");

    /* One INSERT per corpus row into uid_map is cheaper without this index;
     * it is recreated in FINISH, so either ordering against
     * translate_migrate() (which also creates it) ends with it present. */
    EXEC("DROP INDEX IF EXISTS idx_intel_items_fts_uid_map_rowid");

    EXEC("DROP TABLE intel_items_fts");
    EXEC("CREATE VIRTUAL TABLE intel_items_fts USING fts5("
         FTS_SCHEMA_COLUMNS ", tokenize='" FTS_SCHEMA_TOKENIZER "')");
    EXEC("DELETE FROM intel_items_fts_uid_map");
    EXEC("CREATE TABLE IF NOT EXISTS _fts_rebuild ("
         " id INTEGER PRIMARY KEY CHECK (id = 1),"
         " target_version INTEGER NOT NULL, last_uid TEXT NOT NULL,"
         " started_at TEXT NOT NULL)");
    EXEC("INSERT OR REPLACE INTO _fts_rebuild(id,target_version,last_uid,started_at)"
         " VALUES(1," FTS_STR(FTS_SCHEMA_VERSION) ",'',"
         " strftime('%Y-%m-%dT%H:%M:%SZ','now'))");
    EXEC("COMMIT");
    in_txn = 0;
    last_uid[0] = '\0';
    /* The index the write path binds against just changed shape. */
    pthread_mutex_lock(&g_shape_mu); g_shape = -1; pthread_mutex_unlock(&g_shape_mu);
  }

  /* ── 2. FILL ── */
  if (sqlite3_prepare_v2(h,
        "SELECT i.uid,i.title,i.body,i.summary,i.link,i.author,i.tags,"
        "       i.properties,k.keywords"
        "  FROM intel_items i"
        "  LEFT JOIN _fts_rebuild_kw k ON k.uid = i.uid"
        " WHERE i.uid > ?1 ORDER BY i.uid LIMIT ?2", -1, &sel, NULL) != SQLITE_OK ||
      sqlite3_prepare_v2(h,
        "INSERT INTO intel_items_fts"
        "(uid,title,body,summary,keywords,link,author,tags,props)"
        " VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9)", -1, &ins, NULL) != SQLITE_OK ||
      sqlite3_prepare_v2(h,
        "INSERT INTO intel_items_fts_uid_map(uid,rowid) VALUES(?1,?2)",
        -1, &map, NULL) != SQLITE_OK ||
      sqlite3_prepare_v2(h,
        "SELECT 1 FROM intel_items_fts_uid_map WHERE uid=?1",
        -1, &have, NULL) != SQLITE_OK ||
      sqlite3_prepare_v2(h,
        "UPDATE _fts_rebuild SET last_uid=?1 WHERE id=1", -1, &prog, NULL)
        != SQLITE_OK) {
    fprintf(stderr, "[fts] rebuild prepare failed: %s\n", sqlite3_errmsg(h));
    goto fail;
  }

  long long done = 0, batches = 0;
  for (;;) {
    EXEC("BEGIN IMMEDIATE");
    in_txn = 1;
    sqlite3_reset(sel);
    sqlite3_bind_text(sel, 1, last_uid, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(sel, 2, FTS_REBUILD_BATCH);
    int n = 0, scan_rc;
    while ((scan_rc = sqlite3_step(sel)) == SQLITE_ROW) {
      const char *uid = (const char *)sqlite3_column_text(sel, 0);
      if (!uid) continue;
      n++;
      snprintf(last_uid, sizeof last_uid, "%s", uid);
      if (!*uid) continue;

      sqlite3_reset(have);
      sqlite3_bind_text(have, 1, uid, -1, SQLITE_TRANSIENT);
      int already = sqlite3_step(have) == SQLITE_ROW;
      sqlite3_reset(have);
      if (already) continue;              /* ingest wrote it after SETUP */

      /* Everything goes through fts_segment for MeCab parity with the write
       * path; Latin (URLs, ids, English) passes straight through, so this is
       * only a real cost on Japanese text. */
      char *v_title = fts_segment((const char *)sqlite3_column_text(sel, 1));
      char *v_body  = fts_segment_body((const char *)sqlite3_column_text(sel, 2));
      char *v_summ  = fts_segment((const char *)sqlite3_column_text(sel, 3));
      char *v_link  = fts_segment((const char *)sqlite3_column_text(sel, 4));
      char *v_auth  = fts_segment((const char *)sqlite3_column_text(sel, 5));
      char *f_tags  = fts_flatten_json((const char *)sqlite3_column_text(sel, 6));
      char *f_prop  = fts_flatten_json((const char *)sqlite3_column_text(sel, 7));
      char *v_tags  = fts_segment(f_tags);
      char *v_prop  = fts_segment(f_prop);
      const char *kw = (const char *)sqlite3_column_text(sel, 8);

      sqlite3_reset(ins);
      sqlite3_bind_text(ins, 1, uid,     -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(ins, 2, v_title, -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(ins, 3, v_body,  -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(ins, 4, v_summ,  -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(ins, 5, kw ? kw : "", -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(ins, 6, v_link,  -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(ins, 7, v_auth,  -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(ins, 8, v_tags,  -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(ins, 9, v_prop,  -1, SQLITE_TRANSIENT);
      int rc = sqlite3_step(ins);

      free(v_title); free(v_body); free(v_summ); free(v_link); free(v_auth);
      free(f_tags); free(f_prop); free(v_tags); free(v_prop);

      if (rc != SQLITE_DONE) {
        fprintf(stderr, "[fts] rebuild insert failed at %s: %s\n",
                uid, sqlite3_errmsg(h));
        goto fail;
      }

      sqlite3_int64 rid = sqlite3_last_insert_rowid(h);
      sqlite3_reset(map);
      sqlite3_bind_text(map, 1, uid, -1, SQLITE_TRANSIENT);
      sqlite3_bind_int64(map, 2, rid);
      if (sqlite3_step(map) != SQLITE_DONE) {
        fprintf(stderr, "[fts] rebuild uid_map failed at %s: %s\n",
                uid, sqlite3_errmsg(h));
        goto fail;
      }
      done++;
    }
    /* `while (step() == ROW)` cannot tell DONE from IOERR/CORRUPT/BUSY/
     * INTERRUPT. Committing a short batch as if it were complete would
     * advance last_uid past rows that were never indexed — and the next batch
     * would start after them, leaving them permanently unsearchable. So a
     * short scan rolls back this batch only; the progress row still points at
     * the last batch that did commit. */
    if (scan_rc != SQLITE_DONE) {
      fprintf(stderr, "[fts] REBUILD BATCH ABORTED after %lld/%lld items: %s\n",
              done, nrows, sqlite3_errmsg(h));
      goto fail;
    }
    sqlite3_reset(sel);
    if (n == 0) { EXEC("COMMIT"); in_txn = 0; break; }
    sqlite3_reset(prog);
    sqlite3_bind_text(prog, 1, last_uid, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(prog) != SQLITE_DONE) {
      fprintf(stderr, "[fts] rebuild progress write failed: %s\n", sqlite3_errmsg(h));
      goto fail;
    }
    sqlite3_reset(prog);
    EXEC("COMMIT");
    in_txn = 0;
    if (++batches % 5 == 0)
      fprintf(stderr, "[fts]   %lld/%lld items reindexed (%.0fs)\n",
              done, nrows, (now_ms() - t0) / 1000.0);
    if (n < FTS_REBUILD_BATCH) break;
  }
  sqlite3_finalize(sel);  sel = NULL;
  sqlite3_finalize(ins);  ins = NULL;
  sqlite3_finalize(map);  map = NULL;
  sqlite3_finalize(have); have = NULL;
  sqlite3_finalize(prog); prog = NULL;

  /* ── 3. FINISH ── */
  EXEC("BEGIN IMMEDIATE");
  in_txn = 1;
  EXEC("DROP TABLE IF EXISTS _fts_rebuild_kw");
  EXEC("CREATE INDEX IF NOT EXISTS idx_intel_items_fts_uid_map_rowid"
       "  ON intel_items_fts_uid_map(rowid)");

  /* Every rowid in the index is new, so translate.c's resync watermark now
   * points into the old numbering. Re-point it at the new MAX: keywords were
   * carried over, so nothing above it is stale and the next pass correctly
   * scans nothing. */
  if (table_exists(h, "translate_state"))
    EXEC("INSERT INTO translate_state(k,v) VALUES('fts_rowid_watermark',"
         " (SELECT COALESCE(MAX(rowid),0) FROM intel_items_fts_uid_map))"
         " ON CONFLICT(k) DO UPDATE SET v=excluded.v");

  stamp_meta(h);
  EXEC("DROP TABLE IF EXISTS _fts_rebuild");

  EXEC("COMMIT");
  in_txn = 0;
  pthread_mutex_lock(&g_shape_mu); g_shape = -1; pthread_mutex_unlock(&g_shape_mu);
  rx_set_state(RX_CURRENT, FTS_SCHEMA_VERSION);
  fprintf(stderr, "[fts] intel_items_fts rebuilt: %lld items indexed in %.1fs "
                  "(%lld batches)\n", done, (now_ms() - t0) / 1000.0, batches);
#undef EXEC
  return;

fail:
  if (sel)  sqlite3_finalize(sel);
  if (ins)  sqlite3_finalize(ins);
  if (map)  sqlite3_finalize(map);
  if (have) sqlite3_finalize(have);
  if (prog) sqlite3_finalize(prog);
  if (in_txn) sqlite3_exec(h, "ROLLBACK", NULL, NULL, NULL);
  pthread_mutex_lock(&g_shape_mu); g_shape = -1; pthread_mutex_unlock(&g_shape_mu);
  rx_set_state(RX_FAILED, live_ver);
  fprintf(stderr, "[fts] rebuild step rolled back — batches already committed "
                  "are kept; the next boot resumes after the last of them, or "
                  "retries from scratch if setup itself failed\n");
}

/* ── the in-place re-index: the pass ──────────────────────────────────────
 *
 * For a content-only version bump (see FTS_SCHEMA_VERSION in the header).
 * Per batch of FTS_REBUILD_BATCH uids, in uid order:
 *   READ, no transaction open: each row's columns, its index rowid (uid_map)
 *     and its keywords, re-segmented with the CURRENT fts_segment() — MeCab is
 *     the whole cost, and it runs without the write lock.
 *   WRITE, one BEGIN IMMEDIATE behind the writer gate: per row, the index row
 *     is UPDATEd by rowid only if uid_map still points at the rowid read — any
 *     FTS write since (ingest, intel_fts_remirror) deletes and re-inserts, so a
 *     changed rowid means the row was already written by the current code and
 *     is left alone. A row with no index row is inserted (and mapped), unless
 *     one appeared meanwhile. keywords (translate.c / media.c) are kept, with
 *     jpnorm_fold applied so pre-v3 keywords fold like everything else. The
 *     progress row advances in the same commit.
 * Rows deleted from intel_items between the two phases are not touched (their
 * index row, if any, is the deleter's to remove). uid_map and translate.c's
 * rowid watermark are not disturbed: rowids are kept. */

typedef struct {
  char *uid;
  long long rid;               /* -1: not in the index when read */
  char *v[8];                  /* title body summary link author tags props kw */
} rx_row;

static void rx_rows_free(rx_row *r, int n) {
  for (int i = 0; i < n; i++) {
    free(r[i].uid);
    for (int k = 0; k < 8; k++) free(r[i].v[k]);
  }
  free(r);
}

static void rx_seg_row(rx_row *r, sqlite3_stmt *sel) {
  const char *c;
#define COL(i) ((const char *)sqlite3_column_text(sel, (i)))
  r->v[0] = fts_segment((c = COL(1)) ? c : "");
  r->v[1] = fts_segment_body(COL(2));
  r->v[2] = fts_segment((c = COL(3)) ? c : "");
  r->v[3] = fts_segment((c = COL(4)) ? c : "");
  r->v[4] = fts_segment((c = COL(5)) ? c : "");
  char *ft = fts_flatten_json(COL(6));
  char *fp = fts_flatten_json(COL(7));
  r->v[5] = fts_segment(ft ? ft : "");
  r->v[6] = fts_segment(fp ? fp : "");
  free(ft); free(fp);
  /* keywords are already segmented text; only the fold is re-applied. NULL
   * when the row had none (or no index row): the writer fills it then. */
  r->v[7] = (c = COL(9)) ? jpnorm_fold_dup(c) : NULL;
#undef COL
}

static void rx_log_progress(const char *what) {
  pthread_mutex_lock(&g_rx.mu);
  long long done = g_rx.done, total = g_rx.total, d0 = g_rx.done0;
  double el = g_rx.t0 > 0 ? (now_ms() - g_rx.t0) / 1000.0 : 0;
  double wmax = g_rx.wmax_ms;
  pthread_mutex_unlock(&g_rx.mu);
  double rate = el > 0 ? (double)(done - d0) / el : 0;
  double eta = (rate > 0 && total > done) ? (double)(total - done) / rate : 0;
  fprintf(stderr, "[fts] %s: %lld/%lld items re-indexed (%.1f%%), %.0f rows/s, "
                  "ETA %.0f min, longest write transaction %.0f ms\n", what, done,
          total, total > 0 ? 100.0 * (double)done / (double)total : 100.0, rate,
          eta / 60.0, wmax);
}

int fts_reindex_run(db_handle *db, const volatile int *cancel, long long max_batches) {
  if (!db || !db->h) return -1;
  sqlite3 *h = db->h;
  char *e = NULL;
  if (sqlite3_exec(h,
        "CREATE TABLE IF NOT EXISTS _fts_reindex ("
        " id INTEGER PRIMARY KEY CHECK (id = 1),"
        " target_version INTEGER NOT NULL, last_uid TEXT NOT NULL,"
        " done INTEGER NOT NULL DEFAULT 0, started_at TEXT NOT NULL)",
        NULL, NULL, &e) != SQLITE_OK) {
    fprintf(stderr, "[fts] re-index: progress table: %s\n", e ? e : "?");
    sqlite3_free(e);
    rx_set_state(RX_FAILED, 0);
    return -1;
  }
  /* A progress row for another target is stale (a later bump overtook it):
   * its rows were written by older code, so the walk starts over. */
  char last_uid[1024] = "";
  long long done = 0;
  {
    sqlite3_stmt *s; int have = 0;
    if (sqlite3_prepare_v2(h, "SELECT last_uid, done FROM _fts_reindex WHERE id=1"
                              " AND target_version=" FTS_STR(FTS_SCHEMA_VERSION),
                           -1, &s, NULL) == SQLITE_OK) {
      if (sqlite3_step(s) == SQLITE_ROW) {
        const char *u = (const char *)sqlite3_column_text(s, 0);
        snprintf(last_uid, sizeof last_uid, "%s", u ? u : "");
        done = sqlite3_column_int64(s, 1);
        have = 1;
      }
      sqlite3_finalize(s);
    }
    if (!have &&
        sqlite3_exec(h, "INSERT OR REPLACE INTO _fts_reindex"
                        "(id,target_version,last_uid,done,started_at) VALUES(1,"
                        FTS_STR(FTS_SCHEMA_VERSION) ",'',0,"
                        " strftime('%Y-%m-%dT%H:%M:%SZ','now'))",
                     NULL, NULL, NULL) != SQLITE_OK) {
      fprintf(stderr, "[fts] re-index: progress row: %s\n", sqlite3_errmsg(h));
      rx_set_state(RX_FAILED, 0);
      return -1;
    }
  }
  long long total = scalar_i64(h, "SELECT COUNT(*) FROM intel_items");
  pthread_mutex_lock(&g_rx.mu);
  g_rx.state = RX_RUNNING;
  g_rx.done = g_rx.done0 = done;
  g_rx.total = total;
  g_rx.t0 = now_ms();
  g_rx.wmax_ms = 0;
  pthread_mutex_unlock(&g_rx.mu);
  fprintf(stderr, "[fts] re-indexing intel_items_fts in place -> v%d: %lld items, "
                  "%s'%s' (%lld already done), %d per commit\n",
          FTS_SCHEMA_VERSION, total, *last_uid ? "resuming after " : "from ",
          last_uid, done, FTS_REBUILD_BATCH);

  /* A drop-and-refill rebuild for an older target, interrupted, left its
   * keyword snapshot behind: rows it had not refilled yet are missing from
   * the index and get their keywords back from it here. */
  int kw_snap = table_exists(h, "_fts_rebuild_kw");
  sqlite3_stmt *sel = NULL, *mapget = NULL, *upd = NULL, *ins = NULL,
               *mapput = NULL, *kwget = NULL, *prog = NULL;
  rx_row *rows = NULL;
  int nrows = 0, rc = -1, in_txn = 0, gated = 0;
  long long batches = 0;
  if (sqlite3_prepare_v2(h,
        "SELECT i.uid,i.title,i.body,i.summary,i.link,i.author,i.tags,"
        "       i.properties,m.rowid,f.keywords"
        "  FROM intel_items i"
        "  LEFT JOIN intel_items_fts_uid_map m ON m.uid = i.uid"
        "  LEFT JOIN intel_items_fts f ON f.rowid = m.rowid"
        " WHERE i.uid > ?1 ORDER BY i.uid LIMIT ?2", -1, &sel, NULL) != SQLITE_OK ||
      sqlite3_prepare_v2(h, "SELECT rowid FROM intel_items_fts_uid_map WHERE uid=?1",
                         -1, &mapget, NULL) != SQLITE_OK ||
      sqlite3_prepare_v2(h,
        "UPDATE intel_items_fts SET title=?1,body=?2,summary=?3,link=?4,author=?5,"
        " tags=?6,props=?7,keywords=COALESCE(?8,keywords) WHERE rowid=?9",
        -1, &upd, NULL) != SQLITE_OK ||
      sqlite3_prepare_v2(h,
        "INSERT INTO intel_items_fts"
        "(uid,title,body,summary,link,author,tags,props,keywords)"
        " VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9)", -1, &ins, NULL) != SQLITE_OK ||
      sqlite3_prepare_v2(h, "INSERT INTO intel_items_fts_uid_map(uid,rowid)"
                            " VALUES(?1,?2)", -1, &mapput, NULL) != SQLITE_OK ||
      (kw_snap && sqlite3_prepare_v2(h,
        "SELECT keywords FROM _fts_rebuild_kw WHERE uid=?1", -1, &kwget, NULL)
        != SQLITE_OK) ||
      sqlite3_prepare_v2(h, "UPDATE _fts_reindex SET last_uid=?1, done=done+?2"
                            " WHERE id=1", -1, &prog, NULL) != SQLITE_OK) {
    fprintf(stderr, "[fts] re-index prepare failed: %s\n", sqlite3_errmsg(h));
    goto out;
  }

  for (;;) {
    /* READ + SEGMENT — no transaction, no write lock. */
    rows = calloc(FTS_REBUILD_BATCH, sizeof *rows);
    if (!rows) goto out;
    nrows = 0;
    sqlite3_reset(sel);
    sqlite3_bind_text(sel, 1, last_uid, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(sel, 2, FTS_REBUILD_BATCH);
    int scan_rc;
    while ((scan_rc = sqlite3_step(sel)) == SQLITE_ROW) {
      if (cancel && *cancel) break;
      const char *uid = (const char *)sqlite3_column_text(sel, 0);
      if (!uid) continue;
      rx_row *r = &rows[nrows++];
      r->uid = strdup(uid);
      r->rid = sqlite3_column_type(sel, 8) == SQLITE_NULL
             ? -1 : sqlite3_column_int64(sel, 8);
      rx_seg_row(r, sel);
    }
    sqlite3_reset(sel);
    if (cancel && *cancel) { rc = 0; goto out; }   /* nothing of it written */
    if (scan_rc != SQLITE_DONE) {
      fprintf(stderr, "[fts] re-index read aborted after %lld items: %s\n",
              done, sqlite3_errmsg(h));
      goto out;
    }
    if (nrows == 0) break;

    /* WRITE — one short transaction. */
    db_writer_enter(); gated = 1;
    double tw = now_ms();
    if (sqlite3_exec(h, "BEGIN IMMEDIATE", NULL, NULL, NULL) != SQLITE_OK) {
      fprintf(stderr, "[fts] re-index BEGIN failed: %s\n", sqlite3_errmsg(h));
      goto out;
    }
    in_txn = 1;
    int wrote = 0;
    for (int i = 0; i < nrows; i++) {
      rx_row *r = &rows[i];
      long long cur = -1;
      sqlite3_reset(mapget);
      sqlite3_bind_text(mapget, 1, r->uid, -1, SQLITE_TRANSIENT);
      if (sqlite3_step(mapget) == SQLITE_ROW) cur = sqlite3_column_int64(mapget, 0);
      sqlite3_reset(mapget);
      if (cur != r->rid) continue;      /* rewritten (or indexed) since the read */
      if (r->rid >= 0) {
        sqlite3_reset(upd);
        for (int k = 0; k < 7; k++)
          sqlite3_bind_text(upd, k + 1, r->v[k] ? r->v[k] : "", -1, SQLITE_TRANSIENT);
        if (r->v[7]) sqlite3_bind_text(upd, 8, r->v[7], -1, SQLITE_TRANSIENT);
        else         sqlite3_bind_null(upd, 8);
        sqlite3_bind_int64(upd, 9, r->rid);
        if (sqlite3_step(upd) != SQLITE_DONE) {
          fprintf(stderr, "[fts] re-index update failed at %s: %s\n",
                  r->uid, sqlite3_errmsg(h));
          goto out;
        }
        sqlite3_reset(upd);
      } else {
        char *kw = NULL;
        if (kwget) {
          sqlite3_reset(kwget);
          sqlite3_bind_text(kwget, 1, r->uid, -1, SQLITE_TRANSIENT);
          if (sqlite3_step(kwget) == SQLITE_ROW) {
            const char *k = (const char *)sqlite3_column_text(kwget, 0);
            if (k) kw = jpnorm_fold_dup(k);
          }
          sqlite3_reset(kwget);
        }
        sqlite3_reset(ins);
        sqlite3_bind_text(ins, 1, r->uid, -1, SQLITE_TRANSIENT);
        for (int k = 0; k < 7; k++)
          sqlite3_bind_text(ins, k + 2, r->v[k] ? r->v[k] : "", -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(ins, 9, kw ? kw : "", -1, SQLITE_TRANSIENT);
        int irc = sqlite3_step(ins);
        sqlite3_reset(ins);
        free(kw);
        if (irc != SQLITE_DONE) {
          fprintf(stderr, "[fts] re-index insert failed at %s: %s\n",
                  r->uid, sqlite3_errmsg(h));
          goto out;
        }
        sqlite3_reset(mapput);
        sqlite3_bind_text(mapput, 1, r->uid, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(mapput, 2, sqlite3_last_insert_rowid(h));
        if (sqlite3_step(mapput) != SQLITE_DONE) {
          fprintf(stderr, "[fts] re-index uid_map failed at %s: %s\n",
                  r->uid, sqlite3_errmsg(h));
          goto out;
        }
        sqlite3_reset(mapput);
      }
      wrote++;
    }
    snprintf(last_uid, sizeof last_uid, "%s", rows[nrows - 1].uid);
    sqlite3_reset(prog);
    sqlite3_bind_text(prog, 1, last_uid, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(prog, 2, nrows);
    if (sqlite3_step(prog) != SQLITE_DONE) {
      fprintf(stderr, "[fts] re-index progress write failed: %s\n", sqlite3_errmsg(h));
      goto out;
    }
    sqlite3_reset(prog);
    if (sqlite3_exec(h, "COMMIT", NULL, NULL, NULL) != SQLITE_OK) {
      fprintf(stderr, "[fts] re-index COMMIT failed: %s\n", sqlite3_errmsg(h));
      goto out;
    }
    in_txn = 0;
    db_writer_leave(); gated = 0;
    (void)wrote;
    tw = now_ms() - tw;

    done += nrows;
    batches++;
    pthread_mutex_lock(&g_rx.mu);
    g_rx.done = done;
    if (tw > g_rx.wmax_ms) g_rx.wmax_ms = tw;
    pthread_mutex_unlock(&g_rx.mu);
    int last = nrows < FTS_REBUILD_BATCH;
    rx_rows_free(rows, nrows); rows = NULL; nrows = 0;
    if (last) break;
    if (batches % 20 == 0) rx_log_progress("re-index");
    if (max_batches > 0 && batches >= max_batches) { rc = 0; goto out; }
    if (cancel && *cancel) { rc = 0; goto out; }
  }

  /* FINISH: stamp the version, drop the progress row and any leftovers of an
   * older drop-and-refill rebuild this pass has now completed. */
  db_writer_enter(); gated = 1;
  if (sqlite3_exec(h, "BEGIN IMMEDIATE", NULL, NULL, NULL) != SQLITE_OK) goto out;
  in_txn = 1;
  stamp_meta(h);
  if (sqlite3_exec(h, "DROP TABLE IF EXISTS _fts_reindex;"
                      "DROP TABLE IF EXISTS _fts_rebuild;"
                      "DROP TABLE IF EXISTS _fts_rebuild_kw;"
                      "CREATE INDEX IF NOT EXISTS idx_intel_items_fts_uid_map_rowid"
                      "  ON intel_items_fts_uid_map(rowid)",
                   NULL, NULL, &e) != SQLITE_OK ||
      sqlite3_exec(h, "COMMIT", NULL, NULL, NULL) != SQLITE_OK) {
    fprintf(stderr, "[fts] re-index finish failed: %s\n", e ? e : sqlite3_errmsg(h));
    sqlite3_free(e);
    goto out;
  }
  in_txn = 0;
  db_writer_leave(); gated = 0;
  rx_log_progress("re-index finished");
  rx_set_state(RX_CURRENT, FTS_SCHEMA_VERSION);
  pthread_mutex_lock(&g_rx.mu); g_rx.t0 = 0; pthread_mutex_unlock(&g_rx.mu);
  rc = 1;

out:
  if (in_txn) sqlite3_exec(h, "ROLLBACK", NULL, NULL, NULL);
  if (gated) db_writer_leave();
  if (rows) rx_rows_free(rows, nrows);
  sqlite3_finalize(sel); sqlite3_finalize(mapget); sqlite3_finalize(upd);
  sqlite3_finalize(ins); sqlite3_finalize(mapput); sqlite3_finalize(kwget);
  sqlite3_finalize(prog);
  if (rc == 0) {
    rx_log_progress("re-index paused (resumes from its progress row)");
    pthread_mutex_lock(&g_rx.mu);
    g_rx.state = RX_PENDING; g_rx.t0 = 0;
    pthread_mutex_unlock(&g_rx.mu);
  } else if (rc < 0) {
    fprintf(stderr, "[fts] re-index stopped on an error after %lld items; the "
                    "failed batch rolled back, earlier ones are kept, and the "
                    "next server start resumes after '%s'\n", done, last_uid);
    pthread_mutex_lock(&g_rx.mu);
    g_rx.state = RX_FAILED; g_rx.t0 = 0;
    pthread_mutex_unlock(&g_rx.mu);
  }
  return rc;
}

/* ── the in-place re-index: the serving process's worker ──────────────── */

static pthread_t g_rx_thr;
static int g_rx_thr_on;
static volatile int g_rx_cancel;

static void *rx_worker(void *arg) {
  (void)arg;
  db_handle own = {0};
  if (db_attach(&own, NULL) != 0) {
    /* Never the shared handle: this pass runs its own transactions. */
    fprintf(stderr, "[fts] re-index: no connection of its own; not started "
                    "(retried at the next server start)\n");
    rx_set_state(RX_FAILED, 0);
    return NULL;
  }
  db_set_busy_ms(own.h, jo_env_long("JO_SCHED_DB_BUSY_MS", 120000, 1000, 3600000));
  fts_reindex_run(&own, &g_rx_cancel, 0);
  db_close(&own);
  return NULL;
}

void fts_reindex_start(db_handle *db) {
  (void)db;
  pthread_mutex_lock(&g_rx.mu);
  int due = g_rx.state == RX_PENDING;
  pthread_mutex_unlock(&g_rx.mu);
  if (!due || g_rx_thr_on) return;
  g_rx_cancel = 0;
  if (pthread_create(&g_rx_thr, NULL, rx_worker, NULL) == 0) g_rx_thr_on = 1;
  else fprintf(stderr, "[fts] re-index: thread not started (retried at the next "
                       "server start)\n");
}

void fts_reindex_stop(void) {
  if (!g_rx_thr_on) return;
  g_rx_cancel = 1;
  pthread_join(g_rx_thr, NULL);
  g_rx_thr_on = 0;
}

/* ── the in-place re-index: what /api/status shows ────────────────────── */

void *fts_index_status_json(db_handle *db) {
  cJSON *o = cJSON_CreateObject();
  if (!o) return NULL;
  sqlite3 *h = db ? db->h : NULL;
  long long live = -1, pdone = -1, ptarget = -1;
  char plast[256] = "", pstart[40] = "";
  if (h && table_exists(h, "_fts_meta"))
    live = scalar_i64(h, "SELECT version FROM _fts_meta WHERE name='intel_items_fts'");
  if (h && table_exists(h, "_fts_reindex")) {
    sqlite3_stmt *s;
    if (sqlite3_prepare_v2(h, "SELECT target_version, last_uid, done, started_at"
                              " FROM _fts_reindex WHERE id=1", -1, &s, NULL) == SQLITE_OK) {
      if (sqlite3_step(s) == SQLITE_ROW) {
        ptarget = sqlite3_column_int64(s, 0);
        const char *u = (const char *)sqlite3_column_text(s, 1);
        const char *t = (const char *)sqlite3_column_text(s, 3);
        snprintf(plast, sizeof plast, "%s", u ? u : "");
        snprintf(pstart, sizeof pstart, "%s", t ? t : "");
        pdone = sqlite3_column_int64(s, 2);
      }
      sqlite3_finalize(s);
    }
  }
  pthread_mutex_lock(&g_rx.mu);
  int st = g_rx.state;
  long long done = g_rx.done, total = g_rx.total, d0 = g_rx.done0;
  double t0 = g_rx.t0;
  pthread_mutex_unlock(&g_rx.mu);
  if (st == RX_UNKNOWN)                 /* this process did not migrate: read it */
    st = live >= FTS_SCHEMA_VERSION ? RX_CURRENT : RX_PENDING;
  /* Rows re-indexed: this process's live counter while it runs the pass,
   * else the committed count in the progress row (0 when there is none). */
  if (st != RX_RUNNING)
    done = (ptarget == FTS_SCHEMA_VERSION && pdone >= 0) ? pdone : 0;
  if (live >= 0) cJSON_AddNumberToObject(o, "version", (double)live);
  else           cJSON_AddNullToObject(o, "version");   /* not recorded */
  cJSON_AddNumberToObject(o, "target", FTS_SCHEMA_VERSION);
  cJSON_AddStringToObject(o, "state", rx_names[st]);
  if (st != RX_CURRENT) {
    cJSON_AddNumberToObject(o, "reindexed", (double)done);
    if (total > 0) cJSON_AddNumberToObject(o, "total", (double)total);
    else           cJSON_AddNullToObject(o, "total");
    if (ptarget == FTS_SCHEMA_VERSION) {
      cJSON_AddStringToObject(o, "lastUid", plast);
      cJSON_AddStringToObject(o, "startedAt", pstart);
    }
    if (st == RX_RUNNING && t0 > 0) {
      double el = (now_ms() - t0) / 1000.0;
      double rate = el > 0 ? (double)(done - d0) / el : 0;
      cJSON_AddNumberToObject(o, "rowsPerSec", (double)(long long)rate);
      if (rate > 0 && total > done)
        cJSON_AddNumberToObject(o, "etaSec", (double)(long long)((double)(total - done) / rate));
    }
  }
  static const char *const notes[] = {
    [RX_CURRENT]  = "the index holds every row in the current segmentation",
    [RX_PENDING]  = "a re-index to the current segmentation is due; it runs in "
                    "the background of the serving process",
    [RX_RUNNING]  = "re-indexing in place: rows not yet reached keep the previous "
                    "segmentation, which queries also ask, so nothing that matched "
                    "before is lost; width/kana variants only the new segmentation "
                    "joins match only re-indexed rows until it ends",
    [RX_DEFERRED] = "re-index deferred by JO_FTS_REBUILD=0; the previous "
                    "segmentation keeps answering",
    [RX_FAILED]   = "the re-index stopped on an error (see the server log); "
                    "committed batches are kept and the next server start resumes",
  };
  if (st > RX_UNKNOWN && st <= RX_FAILED && notes[st])
    cJSON_AddStringToObject(o, "note", notes[st]);
  return o;
}
