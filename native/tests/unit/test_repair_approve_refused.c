/* tests/unit/test_repair_approve_refused.c — core/maintenanceapi.c approve.
 *
 * An operator's approve of a url_swap writes collector_url_overrides and then
 * reloads the live map. url_override_reload() skips a pair the SSRF policy
 * refuses, so writing such a pair and answering {"status":"merged"} claimed a
 * swap that never went live. Pinned: the pair is judged BEFORE the INSERT —
 * 422 override_refused with the reason, no override row, the repair stays
 * 'verified' — and an acceptable pair still merges. IP literals only: no DNS. */
#include "../../core/maintenanceapi.c"
#include <assert.h>

static int count(db_handle *db, const char *sql) {
  sqlite3_stmt *s; int n = -1;
  if (sqlite3_prepare_v2(db->h, sql, -1, &s, NULL) != SQLITE_OK) return -1;
  if (sqlite3_step(s) == SQLITE_ROW) n = sqlite3_column_int(s, 0);
  sqlite3_finalize(s);
  return n;
}

int main(void) {
  db_handle db; memset(&db, 0, sizeof db);
  assert(sqlite3_open(":memory:", &db.h) == SQLITE_OK);
  assert(sqlite3_exec(db.h,
    "CREATE TABLE collector_anomaly(id INTEGER PRIMARY KEY, status TEXT, resolution TEXT,"
    "  resolved_at TEXT);"
    "CREATE TABLE collector_repair(id INTEGER PRIMARY KEY, anomaly_id INTEGER, source_id TEXT,"
    "  status TEXT, action TEXT, patch TEXT, gate TEXT, model TEXT, pr_url TEXT,"
    "  created_at TEXT DEFAULT (datetime('now')), triage_class TEXT);"
    "CREATE TABLE collector_url_overrides(source_id TEXT PRIMARY KEY, old_url TEXT NOT NULL,"
    "  new_url TEXT NOT NULL, anomaly_id INTEGER, created_at TEXT);"
    "INSERT INTO collector_repair(id,anomaly_id,source_id,status,action,patch) VALUES"
    " (1,NULL,'SRC_A','verified','url_swap',"
    "  '{\"old_url\":\"http://8.8.8.8/old\",\"new_url\":\"http://169.254.169.254/latest/\"}'),"
    " (2,NULL,'SRC_B','verified','url_swap',"
    "  '{\"old_url\":\"http://8.8.8.8/old2\",\"new_url\":\"https://8.8.4.4/new2?key=SECRET\"}');",
    0, 0, 0) == SQLITE_OK);

  int st = 0;
  char *j = maintenance_repair_action(&db, 1, 1, &st);
  assert(j);
  printf("refused approve: %d %s\n", st, j);
  assert(st == 422 && strstr(j, "override_refused") && strstr(j, "reason"));
  free(j);
  assert(count(&db, "SELECT COUNT(*) FROM collector_url_overrides") == 0);
  assert(count(&db, "SELECT COUNT(*) FROM collector_repair WHERE id=1 AND status='verified'") == 1);

  j = maintenance_repair_action(&db, 2, 1, &st);
  assert(j);
  printf("accepted approve: %d %s\n", st, j);
  assert(st == 200 && strstr(j, "\"merged\""));
  free(j);
  assert(count(&db, "SELECT COUNT(*) FROM collector_url_overrides WHERE source_id='SRC_B'") == 1);
  printf("test_repair_approve_refused: OK\n");
  sqlite3_close(db.h);
  return 0;
}
