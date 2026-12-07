/* tests/unit/test_supersede.c — core/supersede.c, the store half of a
 * snapshot row (hpengine.h `snapshot`): when a whole edition has been read,
 * the source's records not seen since the cycle began are deleted.
 *
 * WHAT IS BEING PROTECTED.
 *   1. Only THIS source's rows older than the cycle start go; a row seen during
 *      the cycle, and every other source's rows, stay.
 *   2. A row an analyst referenced (a case item) is never deleted.
 *   3. Its search-index row goes with it: a search must not find a record the
 *      store no longer holds.
 *   4. Batching: more rows than one batch are all deleted. */
#include "../../core/supersede.h"
#include "../../core/intel.h"
#include "../../core/db.h"
#include "../../third_party/sqlite3.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static db_handle g_db;

static long long q1(const char *sql) {
  sqlite3_stmt *s = NULL;
  long long v = -1;
  if (sqlite3_prepare_v2(g_db.h, sql, -1, &s, NULL) == SQLITE_OK && sqlite3_step(s) == SQLITE_ROW)
    v = sqlite3_column_int64(s, 0);
  sqlite3_finalize(s);
  return v;
}

static void put(intel_sink *k, const char *key, const char *title) {
  intel_item it = { .remote_key = key, .title = title, .record_type = "t-sup" };
  k->emit(k, &it);
}

int main(void) {
  const char *dbp = getenv("JO_DB");
  assert(dbp && "run.sh sets JO_DB to a scratch database");
  if (db_open(&g_db, dbp, NULL) != 0) return 2;
  int fails = 0;
#define CHECK(c, m) do { if (c) printf("  ok    %s\n", m); else { printf("  FAIL  %s\n", m); fails++; } } while (0)

  intel_sink a = intel_sink_make(&g_db, "SUP_A", NULL);
  intel_sink b = intel_sink_make(&g_db, "SUP_B", NULL);
  char key[32];
  for (int i = 0; i < 6100; i++) { snprintf(key, sizeof key, "old%d", i); put(&a, key, "old edition"); }
  put(&a, "kept-by-case", "old but referenced");
  put(&b, "other", "another source");
  intel_sink_flush(&a); intel_sink_flush(&b);
  /* The old edition was seen long ago. */
  sqlite3_exec(g_db.h, "UPDATE intel_items SET last_seen_at='2020-01-01T00:00:00.000Z'", NULL, NULL, NULL);
  put(&a, "new1", "new edition");
  intel_sink_flush(&a);
  /* The real schema: a case belongs to a tenant, a case item to a case. */
  int rc = sqlite3_exec(g_db.h,
    "INSERT OR IGNORE INTO tenants(id,slug,name) VALUES('t-sup','t-sup','t');"
    "INSERT INTO cases(id,tenant_id,name) VALUES('c-sup','t-sup','c');"
    "INSERT INTO case_items(case_id,ref_type,ref_id) VALUES('c-sup','intel_item','SUP_A|kept-by-case');",
    NULL, NULL, NULL);
  CHECK(rc == SQLITE_OK && q1("SELECT COUNT(*) FROM case_items WHERE ref_id='SUP_A|kept-by-case'") == 1,
        "fixture: a case references one old row");
  long long fts_before = q1("SELECT COUNT(*) FROM intel_items_fts_uid_map WHERE uid LIKE 'SUP_A|old%'");

  long long n = intel_supersede(&g_db, "SUP_A", "2025-01-01T00:00:00.000Z");
  CHECK(n == 6100, "1: every unreferenced row of the previous edition is deleted, across batches");
  CHECK(q1("SELECT COUNT(*) FROM intel_items WHERE uid='SUP_A|new1'") == 1, "1: a row seen this cycle stays");
  CHECK(q1("SELECT COUNT(*) FROM intel_items WHERE source_id='SUP_B'") == 1, "1: another source's rows stay");
  CHECK(q1("SELECT COUNT(*) FROM intel_items WHERE uid='SUP_A|kept-by-case'") == 1, "2: a row a case references stays");
  CHECK(fts_before >= 6100 && q1("SELECT COUNT(*) FROM intel_items_fts_uid_map WHERE uid LIKE 'SUP_A|old%'") == 0,
        "3: the deleted rows' search-index entries go with them");
  CHECK(intel_supersede(&g_db, "SUP_A", "2025-01-01T00:00:00.000Z") == 0, "4: a second call has nothing left to delete");

  intel_sink_free(&a); intel_sink_free(&b);
  db_close(&g_db);
  printf(fails ? "\n%d FAILURES\n" : "\nall passed\n", fails);
  return fails ? 1 : 0;
}
