/* test_repair_advisory.c — the repair pod is advisory only (owner's decision
 * 2026-12-12): it records proposals and verdicts, applies nothing, never
 * records "merged" and leaves the anomaly open for an operator.
 *
 * Pinned, offline (no source has a URL, no LLM call is reached):
 *   1. a transient anomaly whose source has not run since is deferred: no
 *      collector_repair row, no escalation, not resolved — three ticks used
 *      to exhaust a weekly source in ten minutes (audit 2026-12-12);
 *   2. once the source ran and failed, await_recovery is recorded;
 *   3. a needs-human class is recorded once, left OPEN, and not re-processed;
 *   4. no tick writes collector_url_overrides or a 'merged' row, and no
 *      source is quarantined;
 *   5. count_records: {"error":"not found"} is 0 records, not 1. */
#include "../../collectors/pod/collector_repair.c"
#include "core/db.h"

#include <assert.h>

static int g_fail;
static void ok(int c, const char *what) {
  printf("%s %s\n", c ? "  ok   " : "FAIL   ", what);
  if (!c) g_fail++;
}
static void exec_ok(db_handle *db, const char *sql) {
  char *err = NULL;
  if (sqlite3_exec(db->h, sql, NULL, NULL, &err) != SQLITE_OK) {
    fprintf(stderr, "exec failed: %s\n  %s\n", err ? err : "?", sql);
    assert(0);
  }
}
static long count(db_handle *db, const char *sql) {
  sqlite3_stmt *s; long n = -1;
  assert(sqlite3_prepare_v2(db->h, sql, -1, &s, NULL) == SQLITE_OK);
  if (sqlite3_step(s) == SQLITE_ROW) n = sqlite3_column_int64(s, 0);
  sqlite3_finalize(s);
  return n;
}
static void tick(db_handle *db) {
  http_client *http = http_client_new();
  llm_client llm; llm_init(&llm, http);
  volatile int cancel = 0;
  source_ctx ctx; memset(&ctx, 0, sizeof ctx);
  ctx.source_id = "collector-repair";
  ctx.db = db; ctx.http = http; ctx.llm = &llm; ctx.cancel = &cancel;
  run(&ctx, NULL);
  http_client_free(http);
}

int main(void) {
  printf("test_repair_advisory\n");
  ok(count_records("{\"error\":\"not found\"}") == 0, "count_records: an error object is 0 records");
  ok(count_records("{\"items\":[1,2,3]}") == 3 && count_records("[1,2]") == 2 &&
     count_records("not json") == 0, "count_records: arrays counted, non-JSON 0");

  const char *dbp = getenv("JO_DB");
  if (!dbp || !*dbp) { fprintf(stderr, "set JO_DB to a scratch path\n"); return 2; }
  db_handle db = {0};
  assert(db_open(&db, NULL, NULL) == 0);
  setenv("LLM_ENABLED", "true", 1);
  setenv("LLM_REPAIR_TIMEOUT_MS", "1000", 1);
  exec_ok(&db,
    "INSERT OR IGNORE INTO sources(id,name,type,category) VALUES"
    " ('UNIT_ADV_T','t','api','test'),('UNIT_ADV_H','h','api','test');"
    "INSERT INTO collector_anomaly(id,source_id,verdict,created_at,triaged_at,triage_class)"
    " VALUES (1,'UNIT_ADV_T','status_bad',datetime('now','-5 minutes'),datetime('now'),'transient'),"
    "        (2,'UNIT_ADV_H','status_bad',datetime('now','-5 minutes'),datetime('now'),'selector_drift');");

  for (int i = 0; i < 4; i++) {
    tick(&db);
    exec_ok(&db, "UPDATE collector_anomaly SET repair_next_at=NULL WHERE id=1");
  }
  ok(count(&db, "SELECT COUNT(*) FROM collector_repair WHERE anomaly_id=1") == 0 &&
     count(&db, "SELECT escalation_level FROM collector_anomaly WHERE id=1") == 0 &&
     count(&db, "SELECT resolved_at IS NULL FROM collector_anomaly WHERE id=1") == 1,
     "transient, source not run since: deferred, nothing counted, not escalated, open");

  exec_ok(&db, "INSERT INTO fetch_log(source_id,status,records_fetched,timestamp)"
               " VALUES ('UNIT_ADV_T','error',0,datetime('now'))");
  exec_ok(&db, "UPDATE collector_anomaly SET repair_next_at=NULL WHERE id=1");
  tick(&db);
  ok(count(&db, "SELECT COUNT(*) FROM collector_repair WHERE anomaly_id=1"
                " AND action='await_recovery'") == 1,
     "transient, source ran and failed: await_recovery recorded");

  ok(count(&db, "SELECT COUNT(*) FROM collector_repair WHERE anomaly_id=2"
                " AND status='needs_human'") == 1 &&
     count(&db, "SELECT resolved_at IS NULL FROM collector_anomaly WHERE id=2") == 1,
     "needs-human class: recorded once and left open (not resolved by the pod)");

  ok(count(&db, "SELECT COUNT(*) FROM collector_repair WHERE status='merged'") == 0 &&
     count(&db, "SELECT COUNT(*) FROM collector_url_overrides") == 0 &&
     count(&db, "SELECT COUNT(*) FROM sources WHERE id LIKE 'UNIT_ADV_%'"
                " AND quarantined_until IS NOT NULL") == 0,
     "nothing applied: no merged row, no override, no quarantine");

  db_close(&db);
  printf("test_repair_advisory: %s\n", g_fail ? "FAILED" : "ok");
  return g_fail ? 1 : 0;
}
