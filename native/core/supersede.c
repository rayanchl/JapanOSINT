#include "supersede.h"
#include "../third_party/sqlite3.h"
#include <stdio.h>
#include <string.h>

#define SUP_BATCH 5000

static int table_exists(sqlite3 *h, const char *t) {
  sqlite3_stmt *s = NULL;
  int ok = 0;
  if (sqlite3_prepare_v2(h, "SELECT 1 FROM sqlite_master WHERE name=?1", -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, t, -1, SQLITE_STATIC);
    ok = sqlite3_step(s) == SQLITE_ROW;
  }
  sqlite3_finalize(s);
  return ok;
}

static int has_col(sqlite3 *h, const char *t, const char *c) {
  char sql[256];
  snprintf(sql, sizeof sql, "SELECT 1 FROM pragma_table_info('%s') WHERE name=?1", t);
  sqlite3_stmt *s = NULL;
  int ok = 0;
  if (sqlite3_prepare_v2(h, sql, -1, &s, NULL) == SQLITE_OK) {
    sqlite3_bind_text(s, 1, c, -1, SQLITE_STATIC);
    ok = sqlite3_step(s) == SQLITE_ROW;
  }
  sqlite3_finalize(s);
  return ok;
}

/* The tables whose rows are an analyst's: a uid they name is never deleted. */
static const struct { const char *t, *c, *extra; } PROTECT[] = {
  { "case_items",   "ref_id",   "ref_type='intel_item'" },
  { "annotations",  "ref_id",   "ref_type='intel_item'" },
  { "alert_events", "item_uid", NULL },
  { "evidence",     "item_uid", NULL },
  { "media_assets", "item_uid", NULL },
};

/* Index and derived rows keyed by the item's uid (deleted with it). Tables
 * with an `item_uid` column that are not in PROTECT are found at run time. */
static const char *UID_KEYED[] = {
  "intel_vec_v2", "intel_vec", "intel_vec_done", "intel_vec_failed",
  /* core/simhash.c's LSH bands (indexed on uid): left behind, a deleted row
   * stayed a near-duplicate candidate for every later record. */
  "simhash_bands",
  /* core/simhash.c's in-band record that a row's candidate walk was capped:
   * about the deleted row, so it goes with it. */
  "simhash_truncation",
  /* core/intel_attr.c's attribution: left behind, a deleted row's uid stays
   * "a workspace's search produced it", and the scheduler storing that uid
   * again later would be hidden from every other workspace. */
  "intel_item_tenant", NULL
};

static int ex(sqlite3 *h, const char *sql) {
  char *err = NULL;
  int rc = sqlite3_exec(h, sql, NULL, NULL, &err);
  if (rc != SQLITE_OK) {
    fprintf(stderr, "[supersede] %s: %s\n", sql, err ? err : sqlite3_errmsg(h));
    sqlite3_free(err);
  }
  return rc == SQLITE_OK;
}

long long intel_supersede(db_handle *db, const char *source_id, const char *before_iso) {
  if (!db || !db->h || !source_id || !*source_id || !before_iso || !*before_iso) return -1;
  sqlite3 *h = db->h;
  if (!ex(h, "CREATE TEMP TABLE IF NOT EXISTS sup_uids(uid TEXT PRIMARY KEY)")) return -1;

  /* The candidate query: this source, shared corpus, not seen this cycle, and
   * referenced by nothing an analyst made. */
  char where_prot[1024] = "";
  size_t wl = 0;
  for (size_t i = 0; i < sizeof PROTECT / sizeof *PROTECT; i++) {
    if (!table_exists(h, PROTECT[i].t) || !has_col(h, PROTECT[i].t, PROTECT[i].c)) continue;
    int n = snprintf(where_prot + wl, sizeof where_prot - wl,
                     " AND i.uid NOT IN (SELECT %s FROM %s%s%s)", PROTECT[i].c, PROTECT[i].t,
                     PROTECT[i].extra ? " WHERE " : "", PROTECT[i].extra ? PROTECT[i].extra : "");
    if (n < 0 || (size_t)n >= sizeof where_prot - wl) return -1;
    wl += (size_t)n;
  }
  /* TWO PHASES, so the source's rows are never scanned while the writer lock
   * is held (audit 2026-12-12: the scan ran inside BEGIN IMMEDIATE, outside
   * the writer gate, once per batch, and a 278k-row source with nothing stale
   * held the lock for the whole scan on every run).
   *
   *   scan   one pass over the source's rows (idx_intel_items_source) in a READ
   *          transaction, the candidates numbered into a TEMP table. Writing
   *          to temp takes no lock on the main database.
   *   batch  per SUP_BATCH candidates, inside the writer gate and one short
   *          write transaction: re-check each by primary key (it may have been
   *          seen, or referenced by an analyst, since the scan), then delete.
   * The predicate is the same in both, so the re-check only ever narrows. */
  const char *scan =
    "INSERT INTO temp.sup_all(uid) SELECT i.uid FROM intel_items i WHERE i.source_id=?1"
    " AND COALESCE(i.tenant_id,'legacy')='legacy'"
    " AND (i.last_seen_at IS NULL OR i.last_seen_at < ?2)";
  char pick[2048];
  {
    int n = snprintf(pick, sizeof pick,
      "INSERT INTO temp.sup_uids(uid) SELECT i.uid FROM temp.sup_all a"
      " JOIN intel_items i ON i.uid=a.uid WHERE a.n > ?3 AND a.n <= ?4"
      " AND i.source_id=?1 AND COALESCE(i.tenant_id,'legacy')='legacy'"
      " AND (i.last_seen_at IS NULL OR i.last_seen_at < ?2)%s", where_prot);
    if (n < 0 || (size_t)n >= sizeof pick) return -1;
  }

  /* The derived tables, resolved once. */
  char side[32][128];
  int nside = 0;
  int fts = table_exists(h, "intel_items_fts");
  int fts_map = fts && table_exists(h, "intel_items_fts_uid_map");
  for (int i = 0; UID_KEYED[i] && nside < 32; i++)
    if (table_exists(h, UID_KEYED[i]))
      snprintf(side[nside++], sizeof side[0], "DELETE FROM \"%s\" WHERE uid IN (SELECT uid FROM sup_uids)", UID_KEYED[i]);
  {
    sqlite3_stmt *s = NULL;
    if (sqlite3_prepare_v2(h,
          "SELECT m.name FROM sqlite_master m, pragma_table_info(m.name) p "
          "WHERE m.type='table' AND p.name='item_uid'", -1, &s, NULL) == SQLITE_OK) {
      while (sqlite3_step(s) == SQLITE_ROW && nside < 32) {
        const char *t = (const char *)sqlite3_column_text(s, 0);
        int prot = 0;
        for (size_t i = 0; i < sizeof PROTECT / sizeof *PROTECT; i++)
          if (!strcmp(t, PROTECT[i].t)) prot = 1;
        if (!prot && strlen(t) < 64)
          snprintf(side[nside++], sizeof side[0],
                   "DELETE FROM \"%s\" WHERE item_uid IN (SELECT uid FROM sup_uids)", t);
      }
    }
    sqlite3_finalize(s);
  }

  /* Phase 1: the scan. */
  if (!ex(h, "CREATE TEMP TABLE IF NOT EXISTS sup_all(n INTEGER PRIMARY KEY, uid TEXT NOT NULL)") ||
      !ex(h, "DELETE FROM temp.sup_all"))
    return -1;
  long long nall = 0;
  {
    sqlite3_stmt *s = NULL;
    int ok = sqlite3_prepare_v2(h, scan, -1, &s, NULL) == SQLITE_OK;
    if (ok) {
      sqlite3_bind_text(s, 1, source_id, -1, SQLITE_STATIC);
      sqlite3_bind_text(s, 2, before_iso, -1, SQLITE_STATIC);
      ok = sqlite3_step(s) == SQLITE_DONE;
    }
    if (!ok) fprintf(stderr, "[supersede] %s: scan failed: %s\n", source_id, sqlite3_errmsg(h));
    sqlite3_finalize(s);
    if (!ok) return -1;
    s = NULL;
    if (sqlite3_prepare_v2(h, "SELECT COALESCE(MAX(n),0) FROM temp.sup_all", -1, &s, NULL) == SQLITE_OK &&
        sqlite3_step(s) == SQLITE_ROW)
      nall = sqlite3_column_int64(s, 0);
    sqlite3_finalize(s);
  }

  /* Phase 2: the batches, each one gated write transaction. */
  long long total = 0;
  for (long long lo = 0; lo < nall; lo += SUP_BATCH) {
    db_writer_enter();                    /* queue with the other bulk writers (db.c) */
    if (!ex(h, "BEGIN IMMEDIATE")) { db_writer_leave(); ex(h, "DELETE FROM temp.sup_all"); return total ? total : -1; }
    int ok = ex(h, "DELETE FROM temp.sup_uids");
    sqlite3_stmt *s = NULL;
    int picked = 0;
    if (ok && sqlite3_prepare_v2(h, pick, -1, &s, NULL) == SQLITE_OK) {
      sqlite3_bind_text(s, 1, source_id, -1, SQLITE_STATIC);
      sqlite3_bind_text(s, 2, before_iso, -1, SQLITE_STATIC);
      sqlite3_bind_int64(s, 3, lo);
      sqlite3_bind_int64(s, 4, lo + SUP_BATCH);
      ok = sqlite3_step(s) == SQLITE_DONE;
      picked = sqlite3_changes(h);
    } else ok = 0;
    sqlite3_finalize(s);
    if (ok && picked > 0) {
      if (fts_map) {
        ok = ok && ex(h, "DELETE FROM intel_items_fts WHERE rowid IN (SELECT m.rowid FROM "
                         "intel_items_fts_uid_map m JOIN sup_uids u ON u.uid=m.uid)");
        ok = ok && ex(h, "DELETE FROM intel_items_fts_uid_map WHERE uid IN (SELECT uid FROM sup_uids)");
      } else if (fts) {
        ok = ok && ex(h, "DELETE FROM intel_items_fts WHERE uid IN (SELECT uid FROM sup_uids)");
      }
      /* A side table this build cannot write (a vec0 table without its module
       * loaded) costs orphan index rows, never the deletion itself. */
      for (int i = 0; ok && i < nside; i++) (void)ex(h, side[i]);
      ok = ok && ex(h, "DELETE FROM intel_items WHERE uid IN (SELECT uid FROM sup_uids)");
    }
    long long n = ok ? (long long)picked : 0;
    if (!ex(h, ok ? "COMMIT" : "ROLLBACK") || !ok) {
      if (ok) ex(h, "ROLLBACK");
      db_writer_leave();
      ex(h, "DELETE FROM temp.sup_all");
      return total ? total : -1;
    }
    db_writer_leave();
    total += n;
  }
  ex(h, "DELETE FROM temp.sup_all");
  return total;
}
