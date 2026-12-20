/* test_intel_attr.c — search-derived shared rows are attributed to the
 * workspace whose search stored them, and the read predicate shows them to
 * that workspace only (core/intel_attr.h, audit 2026-12-12).
 *
 * Pinned:
 *   - a connection bound to workspace A attributes every 'legacy' row it
 *     inserts, and every row it updates that a search already produced, in
 *     the same statement's transaction; a scheduled (unattributed) row it
 *     rewrites stays shared;
 *   - a row stored under a workspace's own tenant is not attributed;
 *   - unbinding stops it, and a NULL / 'legacy' / 'platform' tenant binds
 *     nothing;
 *   - INTEL_ATTR_VISIBLE: A sees its own search's row, B does not; both see
 *     the unattributed shared corpus; each sees its own private rows only. */
#include "../../core/intel_attr.c"
#include <assert.h>
#include <stdlib.h>

static void exec_ok(db_handle *db, const char *sql) {
  char *err = NULL;
  if (sqlite3_exec(db->h, sql, NULL, NULL, &err) != SQLITE_OK) {
    fprintf(stderr, "sql failed: %s\n  %s\n", err ? err : "?", sql);
    exit(1);
  }
}
static int count(db_handle *db, const char *sql, const char *p) {
  sqlite3_stmt *s = NULL;
  int n = -1;
  assert(sqlite3_prepare_v2(db->h, sql, -1, &s, NULL) == SQLITE_OK);
  if (p) sqlite3_bind_text(s, 1, p, -1, SQLITE_TRANSIENT);
  if (sqlite3_step(s) == SQLITE_ROW) n = sqlite3_column_int(s, 0);
  sqlite3_finalize(s);
  return n;
}
static int visible(db_handle *db, const char *tenant, const char *uid) {
  char sql[1024];
  snprintf(sql, sizeof sql, "SELECT COUNT(*) FROM intel_items WHERE uid='%s' AND "
           INTEL_ATTR_VISIBLE("intel_items.tenant_id", "intel_items.uid", "?1"), uid);
  return count(db, sql, tenant);
}

#define INS(uid, tenant) \
  "INSERT INTO intel_items(uid,source_id,title,fetched_at,tenant_id) VALUES('" \
  uid "','attr_src','t','2026-12-13T00:00:00Z','" tenant "')"

int main(void) {
  const char *dbp = getenv("JO_DB");
  if (!dbp || !*dbp) { fprintf(stderr, "set JO_DB to a scratch path\n"); return 2; }
  db_handle db = {0};
  assert(db_open(&db, NULL, NULL) == 0);

  /* the scheduled, shared corpus: no search produced it */
  exec_ok(&db, INS("feed-row", "legacy"));

  assert(intel_attr_bind(&db, NULL) == 0);
  assert(intel_attr_bind(&db, "legacy") == 0 && intel_attr_bind(&db, "platform") == 0);

  /* workspace A's search */
  assert(intel_attr_bind(&db, "ws-a") == 1);
  exec_ok(&db, INS("pivot-a", "legacy"));
  exec_ok(&db, INS("own-key-a", "ws-a"));       /* a workspace-key row: already A's */
  assert(count(&db, "SELECT COUNT(*) FROM intel_item_tenant WHERE uid='pivot-a' AND tenant_id='ws-a'", NULL) == 1);
  assert(count(&db, "SELECT COUNT(*) FROM intel_item_tenant WHERE uid='own-key-a'", NULL) == 0);
  intel_attr_unbind(&db);

  /* workspace B's search re-stores a shared row A's search produced: B is
   * attributed too (an upsert is an UPDATE) */
  assert(intel_attr_bind(&db, "ws-a") == 1);
  exec_ok(&db, INS("pivot-both", "legacy"));
  intel_attr_unbind(&db);
  assert(intel_attr_bind(&db, "ws-b") == 1);
  exec_ok(&db, "UPDATE intel_items SET title='t2' WHERE uid='pivot-both'");
  /* ...but a SCHEDULED row (no attribution) B's search rewrites stays shared */
  exec_ok(&db, "UPDATE intel_items SET title='t2' WHERE uid='feed-row'");
  intel_attr_unbind(&db);
  assert(count(&db, "SELECT COUNT(*) FROM intel_item_tenant WHERE uid='feed-row'", NULL) == 0);
  assert(intel_attr_add(&db, "pivot-both", "ws-a") == 0);
  assert(intel_attr_add(&db, "pivot-both", "legacy") == 0 && "not a workspace: no row");

  /* unbound: nothing more is attributed */
  exec_ok(&db, INS("feed-row-2", "legacy"));
  assert(count(&db, "SELECT COUNT(*) FROM intel_item_tenant WHERE uid='feed-row-2'", NULL) == 0);
  assert(count(&db, "SELECT COUNT(*) FROM intel_item_tenant WHERE tenant_id IN ('legacy','platform')", NULL) == 0);

  /* the read rule */
  assert(visible(&db, "ws-a", "feed-row") == 1 && visible(&db, "ws-b", "feed-row") == 1);
  assert(visible(&db, "ws-a", "pivot-a") == 1 && "A sees its own search's row");
  assert(visible(&db, "ws-b", "pivot-a") == 0 && "B does not see A's search");
  assert(visible(&db, "ws-a", "pivot-both") == 1 && visible(&db, "ws-b", "pivot-both") == 1);
  assert(visible(&db, "ws-c", "pivot-both") == 0);
  assert(visible(&db, "ws-a", "own-key-a") == 1 && visible(&db, "ws-b", "own-key-a") == 0);

  db_close(&db);
  printf("test_intel_attr: ok\n");
  return 0;
}
