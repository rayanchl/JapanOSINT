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
  "intel_vec_v2", "intel_vec", "intel_vec_done", "intel_vec_failed", NULL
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
  char pick[2048];
  snprintf(pick, sizeof pick,
           "INSERT INTO sup_uids(uid) SELECT i.uid FROM intel_items i WHERE i.source_id=?1"
           " AND COALESCE(i.tenant_id,'legacy')='legacy'"
           " AND (i.last_seen_at IS NULL OR i.last_seen_at < ?2)%s LIMIT %d",
           where_prot, SUP_BATCH);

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

  long long total = 0;
  for (;;) {
    if (!ex(h, "BEGIN IMMEDIATE")) return total ? total : -1;
    int ok = ex(h, "DELETE FROM sup_uids");
    sqlite3_stmt *s = NULL;
    int picked = 0;
    if (ok && sqlite3_prepare_v2(h, pick, -1, &s, NULL) == SQLITE_OK) {
      sqlite3_bind_text(s, 1, source_id, -1, SQLITE_STATIC);
      sqlite3_bind_text(s, 2, before_iso, -1, SQLITE_STATIC);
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
      return total ? total : -1;
    }
    total += n;
    if (picked < SUP_BATCH) break;
  }
  return total;
}
