/* test_fts_rebuild.c — the intel_items_fts rebuild commits in batches and
 * resumes after an interruption.
 *
 * It used to be ONE transaction over the whole corpus (while db.c's comment
 * described per-batch commits). Holds, with a batch of 7 over 50 rows:
 *   1. a full rebuild indexes every row exactly once, carries translate.c's
 *      keywords over, stamps _fts_meta with FTS_SCHEMA_VERSION and leaves no
 *      progress/snapshot table behind;
 *   2. a rebuild that fails mid-way keeps the batches it committed (a whole
 *      number of batches, never a partial one) and a progress row naming the
 *      last committed uid; the snapshot of keywords survives with it;
 *   3. the next run RESUMES from there — no row indexed twice, none missing,
 *      keywords on both sides of the interruption intact;
 *   4. JO_FTS_REBUILD=0 leaves a pending rebuild pending.
 * Those four run the DROP-AND-REFILL path, which a wrong column set (v1)
 * takes; mark_stale() makes the index v1-shaped to ask for it.
 *
 * A CONTENT-ONLY bump (FTS_SCHEMA_VERSION 3 -> 4: same columns, the kana fold
 * moved after MeCab) is re-indexed IN PLACE instead:
 *   5. db_open's migration only notes it (the corpus is more than one batch):
 *      nothing is rewritten at boot, the state says pending;
 *   6. JO_FTS_REBUILD=0 says deferred and leaves it;
 *   7. a pass stopped after 3 batches commits exactly 21 rows, names r20 in
 *      its progress row, re-inserts a row missing from the index, and leaves
 *      the version alone;
 *   8. a row ingest rewrote in between is not touched again, and the resumed
 *      pass finishes: every row in the new form once, rowids and keywords
 *      kept, meta at FTS_SCHEMA_VERSION, no progress row, state current;
 *   9. the re-indexed row is found in full-width, half-width, katakana,
 *      hiragana and upper case. */
#define FTS_REBUILD_BATCH 7
#include "../../core/fts_schema.c"
#include "../../core/db.h"
#include "../../core/intel.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static db_handle db;

static void sql(const char *q) {
  char *e = NULL;
  if (sqlite3_exec(db.h, q, NULL, NULL, &e) != SQLITE_OK) {
    fprintf(stderr, "sql failed: %s\n  %s\n", e ? e : "?", q);
    exit(1);
  }
}

static long long n(const char *q) { return scalar_i64(db.h, q); }

static void rerun(void) {
  pthread_mutex_lock(&g_mu); g_ran = 0; pthread_mutex_unlock(&g_mu);
  fts_schema_migrate(&db);
}

/* The v1 column set, keeping every row's rowid and translate.c's keywords:
 * what the drop-and-refill path is for. */
static void mark_stale(void) {
  sql("DROP TABLE intel_items_fts");
  sql("CREATE VIRTUAL TABLE intel_items_fts USING fts5(uid UNINDEXED, title, "
      "body, summary, keywords, tokenize='unicode61 remove_diacritics 1')");
  sql("INSERT INTO intel_items_fts(rowid,uid,title,body,summary,keywords) "
      "SELECT m.rowid, m.uid, '', '', '', CASE m.uid WHEN 'rb|r03' THEN 'kw-r03' "
      "WHEN 'rb|r47' THEN 'kw-r47' ELSE '' END FROM intel_items_fts_uid_map m");
  pthread_mutex_lock(&g_shape_mu); g_shape = -1; pthread_mutex_unlock(&g_shape_mu);
}

static long long hits(const char *typed) {
  char *q = fts_query_expr(typed);
  long long c = -1;
  sqlite3_stmt *s;
  if (q && sqlite3_prepare_v2(db.h, "SELECT count(*) FROM intel_items_fts "
                              "WHERE intel_items_fts MATCH ?1", -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, q, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(s) == SQLITE_ROW) c = sqlite3_column_int64(s, 0);
    sqlite3_finalize(s);
  }
  printf("    %-28s -> %s : %lld\n", typed, q ? q : "(null)", c);
  free(q);
  return c;
}

static void inplace(void) {
  printf("-- content-only bump: in place\n");
  intel_sink ks = intel_sink_make(&db, "rb", NULL);
  intel_sink *k = &ks;
  /* The corpus as a v3 database holds it: same columns, older content. A
   * marker title stands for "segmented by the old code"; rowids are recorded
   * to show the pass keeps them; one row is missing from the index. */
  sql("UPDATE _fts_meta SET version=3 WHERE name='intel_items_fts'");
  sql("UPDATE intel_items_fts SET title='stale'");
  sql("CREATE TEMP TABLE rid0 AS SELECT uid, rowid AS rid FROM intel_items_fts_uid_map");
  sql("DELETE FROM intel_items_fts WHERE uid='rb|r10'");
  sql("DELETE FROM intel_items_fts_uid_map WHERE uid='rb|r10'");

  /* 5 */
  rerun();
  long long d = 0, t = 0;
  const char *st = fts_index_search_state(&d, &t);
  assert(st && strcmp(st, "pending") == 0);
  assert(n("SELECT count(*) FROM intel_items_fts WHERE title='stale'") == 49 &&
         "nothing rewritten at boot");
  printf("  5. boot notes the bump (state=%s), rewrites nothing: ok\n", st);

  /* 6 */
  setenv("JO_FTS_REBUILD", "0", 1);
  rerun();
  st = fts_index_search_state(NULL, NULL);
  assert(st && strcmp(st, "deferred") == 0);
  unsetenv("JO_FTS_REBUILD");
  rerun();
  printf("  6. JO_FTS_REBUILD=0: state=deferred: ok\n");

  /* 7 */
  assert(fts_reindex_run(&db, NULL, 3) == 0 && "stopped early, progress kept");
  assert(n("SELECT done FROM _fts_reindex") == 21);
  {
    sqlite3_stmt *s;
    assert(sqlite3_prepare_v2(db.h, "SELECT last_uid FROM _fts_reindex", -1, &s, NULL) == 0);
    assert(sqlite3_step(s) == SQLITE_ROW);
    assert(strcmp((const char *)sqlite3_column_text(s, 0), "rb|r20") == 0);
    sqlite3_finalize(s);
  }
  assert(n("SELECT count(*) FROM intel_items_fts WHERE title='stale'") == 29);
  assert(n("SELECT count(*) FROM intel_items_fts WHERE uid='rb|r10'") == 1 &&
         "missing row re-inserted");
  assert(n("SELECT count(*) FROM intel_items_fts_uid_map m JOIN intel_items_fts f"
           " ON f.rowid=m.rowid WHERE m.uid='rb|r10'") == 1);
  assert(n("SELECT version FROM _fts_meta WHERE name='intel_items_fts'") == 3);
  st = fts_index_search_state(&d, &t);
  assert(st && strcmp(st, "pending") == 0 && d == 21 && t == 50);
  {
    cJSON *js = (cJSON *)fts_index_status_json(&db);
    char *p = cJSON_PrintUnformatted(js);
    printf("    status: %s\n", p);
    assert(strstr(p, "\"reindexed\":21") && strstr(p, "\"lastUid\":\"rb|r20\""));
    free(p); cJSON_Delete(js);
  }
  printf("  7. stopped after 3 batches: 21 rows, progress=rb|r20, r10 re-inserted, "
         "meta still v3: ok\n");

  /* 8: ingest rewrites r40 meanwhile (new rowid, current code's form). */
  intel_item it = {0};
  it.remote_key = "r40"; it.title = "ソフトバンクグループの決算";
  assert(k->emit(k, &it) >= 0);
  assert(n("SELECT count(*) FROM intel_items_fts_uid_map m JOIN temp.rid0 r"
           " USING(uid) WHERE m.uid='rb|r40' AND m.rowid<>r.rid") == 1);
  assert(fts_reindex_run(&db, NULL, 0) == 1 && "resumed to the end");
  assert(n("SELECT count(*) FROM intel_items_fts") == 50 && "every row, once");
  assert(n("SELECT count(*) FROM intel_items_fts_uid_map") == 50);
  assert(n("SELECT count(*) FROM intel_items_fts WHERE title='stale'") == 0);
  assert(n("SELECT count(*) FROM intel_items_fts_uid_map m JOIN temp.rid0 r"
           " USING(uid) WHERE m.rowid=r.rid") == 48 && "rowids kept (not r10, r40)");
  assert(n("SELECT count(*) FROM intel_items_fts WHERE keywords='kw-r03'") == 1);
  assert(n("SELECT count(*) FROM intel_items_fts WHERE keywords='kw-r47'") == 1);
  assert(n("SELECT version FROM _fts_meta WHERE name='intel_items_fts'") ==
         FTS_SCHEMA_VERSION);
  assert(!table_exists(db.h, "_fts_reindex"));
  assert(fts_index_search_state(NULL, NULL) == NULL && "current");
  printf("  8. resumed: 50/50 in the new form, rowids and keywords kept, "
         "meta=v%d, state current: ok\n", FTS_SCHEMA_VERSION);

  /* 9: one document, every spelling. r40 is the ingest-written row. */
  it.remote_key = "r41"; it.title = "ＮＴＴドコモとトヨタ、東京スカイツリーの新サービス";
  assert(k->emit(k, &it) >= 0);
  const char *forms[] = {
    "ＮＴＴドコモ", "NTTドコモ", "nttどこも", "ﾄﾞｺﾓ", "ドコモ", "どこも",
    "トヨタ", "とよた", "ﾄﾖﾀ", "スカイツリー", "すかいつりー", "ｽｶｲﾂﾘｰ",
    "ＳＫＹ", /* no match expected: guards the counter */
  };
  for (size_t i = 0; i + 1 < sizeof forms / sizeof *forms; i++)
    assert(hits(forms[i]) == 1);
  assert(hits(forms[sizeof forms / sizeof *forms - 1]) == 0);
  assert(hits("ソフトバンク") == 1 && hits("そふとばんく") == 1 &&
         hits("ｿﾌﾄﾊﾞﾝｸ") == 1);
  printf("  9. found in full-width, half-width, katakana, hiragana, any case: ok\n");
  intel_sink_free(k);
}

static void check_complete(const char *what) {
  assert(n("SELECT count(*) FROM intel_items_fts") == 50 && "every row, once");
  assert(n("SELECT count(*) FROM intel_items_fts_uid_map") == 50);
  assert(n("SELECT count(*) FROM intel_items_fts_uid_map m JOIN intel_items_fts f"
           " ON f.rowid=m.rowid AND f.uid=m.uid") == 50 && "map points at its row");
  assert(n("SELECT count(*) FROM intel_items_fts WHERE keywords='kw-r03'") == 1);
  assert(n("SELECT count(*) FROM intel_items_fts WHERE keywords='kw-r47'") == 1);
  assert(n("SELECT version FROM _fts_meta WHERE name='intel_items_fts'") ==
         FTS_SCHEMA_VERSION);
  assert(!table_exists(db.h, "_fts_rebuild") && !table_exists(db.h, "_fts_rebuild_kw"));
  assert(n("SELECT count(*) FROM intel_items_fts WHERE intel_items_fts MATCH "
           "'\"観測\"'") == 50 && "content is searchable");
  printf("  %s: 50/50 indexed once, keywords kept, meta=v%d, no leftovers: ok\n",
         what, FTS_SCHEMA_VERSION);
}

int main(void) {
  const char *dbp = getenv("JO_DB");
  if (!dbp || !*dbp) { fprintf(stderr, "set JO_DB to a scratch path\n"); return 2; }
  assert(db_open(&db, NULL, NULL) == 0);

  /* emit()'s per-record answer (1 = new) is the JO_SINK_BATCH=1 contract. */
  setenv("JO_SINK_BATCH", "1", 1);
  intel_sink k = intel_sink_make(&db, "rb", NULL);
  for (int i = 0; i < 50; i++) {
    char key[16], title[64];
    snprintf(key, sizeof key, "r%02d", i);
    snprintf(title, sizeof title, "観測点 %d", i);
    intel_item it = {0};
    it.remote_key = key; it.title = title;
    assert(k.emit(&k, &it) == 1);
  }
  intel_sink_free(&k);
  sql("UPDATE intel_items_fts SET keywords='kw-r03' WHERE uid='rb|r03'");
  sql("UPDATE intel_items_fts SET keywords='kw-r47' WHERE uid='rb|r47'");

  /* 1 */
  mark_stale();
  rerun();
  check_complete("full rebuild");

  /* 2: fail on the uid_map insert of r30 — batches r00..r06, …, r21..r27
   * commit (4 x 7 = 28 rows); the batch holding r30 rolls back. */
  mark_stale();
  sql("CREATE TEMP TRIGGER boom BEFORE INSERT ON intel_items_fts_uid_map "
      "WHEN NEW.uid='rb|r30' BEGIN SELECT RAISE(ABORT,'injected'); END");
  rerun();
  assert(table_exists(db.h, "_fts_rebuild") && "progress row kept");
  long long kept = n("SELECT count(*) FROM intel_items_fts_uid_map");
  assert(kept == 28 && "whole batches only");
  assert(n("SELECT count(*) FROM intel_items_fts") == 28);
  char *last = NULL;
  {
    sqlite3_stmt *s;
    assert(sqlite3_prepare_v2(db.h, "SELECT last_uid FROM _fts_rebuild", -1, &s, NULL) == 0);
    assert(sqlite3_step(s) == SQLITE_ROW);
    last = strdup((const char *)sqlite3_column_text(s, 0));
    sqlite3_finalize(s);
  }
  assert(strcmp(last, "rb|r27") == 0 && "progress names the last committed uid");
  assert(n("SELECT count(*) FROM _fts_rebuild_kw") == 2 && "keyword snapshot survives");
  free(last);
  printf("  interrupted at r30: 28 rows in 4 committed batches, progress=rb|r27: ok\n");

  /* 4 */
  sql("DROP TRIGGER boom");
  setenv("JO_FTS_REBUILD", "0", 1);
  rerun();
  assert(n("SELECT count(*) FROM intel_items_fts") == 28 && table_exists(db.h, "_fts_rebuild"));
  unsetenv("JO_FTS_REBUILD");
  printf("  JO_FTS_REBUILD=0 leaves the pending rebuild pending: ok\n");

  /* 3 */
  rerun();
  check_complete("resumed rebuild");

  inplace();

  db_close(&db);
  printf("\nall passed\n");
  return 0;
}
