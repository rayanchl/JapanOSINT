/* test_intel_attr_sched.c — a row a workspace's search produced first, and the
 * scheduler later stored, becomes shared corpus (core/intel.c,
 * intel_sink_set_shared_store).
 *
 * Pinned:
 *   - a scheduled store (shared_store) of an existing row clears its search
 *     attribution, whether the content changed or the re-fetch was unchanged;
 *   - an ordinary store (no shared_store) leaves the attribution alone;
 *   - shared_store is refused on a connection a search bound
 *     (intel_attr_bind) and for a workspace's own sink.
 *
 * Offline; a scratch DB (JO_DB). */
#include "core/intel.h"
#include "core/intel_attr.h"
#include "core/db.h"
#include "source.h"
#include "third_party/sqlite3.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_fail;
#define CHECK(cond, msg) do { if (cond) printf("  ok   %s\n", msg); \
  else { printf("  FAIL %s\n", msg); g_fail = 1; } } while (0)

static long count_sql(db_handle *db, const char *sql) {
  sqlite3_stmt *s = NULL; long n = -1;
  if (sqlite3_prepare_v2(db->h, sql, -1, &s, NULL) == SQLITE_OK &&
      sqlite3_step(s) == SQLITE_ROW) n = sqlite3_column_int64(s, 0);
  sqlite3_finalize(s);
  return n;
}

static void store(db_handle *db, int shared, const char *key, const char *title) {
  intel_sink k = intel_sink_make(db, "t-sched-src", "legacy");
  if (shared) assert(intel_sink_set_shared_store(&k, 1) == 0);
  intel_item it = {0};
  it.remote_key = key;
  it.title = title;
  it.record_type = "t-rec";
  it.properties_json = "{}";
  it.tags_json = "[]";
  k.emit(&k, &it);
  intel_sink_free(&k);
}

int main(void) {
  const char *dbp = getenv("JO_DB");
  if (!dbp || !*dbp) { fprintf(stderr, "set JO_DB to a scratch path\n"); return 2; }
  db_handle db = {0};
  assert(db_open(&db, NULL, NULL) == 0);
  assert(intel_attr_ensure(&db) == 0);

  const char *uid = "t-sched-src|k1";
  /* A workspace's search stored it first: the row and its attribution. */
  store(&db, 0, "k1", "first title");
  assert(intel_attr_add(&db, uid, "tA") == 0);
  CHECK(count_sql(&db, "SELECT COUNT(*) FROM intel_item_tenant WHERE uid='t-sched-src|k1'") == 1,
        "the search's row is attributed to its workspace");

  /* An ordinary store keeps the attribution. */
  store(&db, 0, "k1", "second title");
  CHECK(count_sql(&db, "SELECT COUNT(*) FROM intel_item_tenant WHERE uid='t-sched-src|k1'") == 1,
        "a store that is not a scheduled one leaves the attribution");

  /* The scheduler stores it (unchanged content): shared corpus now. */
  store(&db, 1, "k1", "second title");
  CHECK(count_sql(&db, "SELECT COUNT(*) FROM intel_item_tenant WHERE uid='t-sched-src|k1'") == 0,
        "a scheduled unchanged re-fetch makes the row shared corpus");

  /* Again with changed content. */
  assert(intel_attr_add(&db, uid, "tB") == 0);
  store(&db, 1, "k1", "third title");
  CHECK(count_sql(&db, "SELECT COUNT(*) FROM intel_item_tenant WHERE uid='t-sched-src|k1'") == 0,
        "a scheduled rewrite makes the row shared corpus");

  /* Refused on a search-bound connection and for a workspace's sink. */
  db_handle own = {0};
  assert(db_attach(&own, NULL) == 0);
  assert(intel_attr_bind(&own, "tA") == 1);
  intel_sink kb = intel_sink_make(&own, "t-sched-src", "legacy");
  CHECK(intel_sink_set_shared_store(&kb, 1) == -1,
        "shared_store is refused on a connection a search bound");
  intel_sink_free(&kb);
  db_close(&own);
  intel_sink kw = intel_sink_make(&db, "t-sched-src", "tA");
  CHECK(intel_sink_set_shared_store(&kw, 1) == -1,
        "shared_store is refused for a workspace's own sink");
  intel_sink_free(&kw);

  db_close(&db);
  printf(g_fail ? "test_intel_attr_sched: FAILED\n" : "test_intel_attr_sched: all ok\n");
  return g_fail;
}
