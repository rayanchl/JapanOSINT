/* test_alert_predicate_keys.c — a predicate term the matcher does not know is
 * refused with 400, never stored.
 *
 * A misspelt term ("tag_any", "sources") used to save a rule whose predicate
 * matched everything the remaining terms allowed, with nothing to say the term
 * was ignored. Create and update both validate; POST /api/alerts/preview uses
 * the same check (alertsapi_predicate_keys_check). */
#include "core/alertsapi.h"
#include "core/db.h"
#include "third_party/cJSON.h"
#include "third_party/sqlite3.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void exec_ok(db_handle *db, const char *sql) {
  char *e = NULL;
  if (sqlite3_exec(db->h, sql, NULL, NULL, &e) != SQLITE_OK) {
    fprintf(stderr, "sql failed: %s\n  %s\n", e ? e : "?", sql); exit(1); }
}
static int count(db_handle *db, const char *sql) {
  sqlite3_stmt *s; int n = -1;
  assert(sqlite3_prepare_v2(db->h, sql, -1, &s, NULL) == SQLITE_OK);
  if (sqlite3_step(s) == SQLITE_ROW) n = sqlite3_column_int(s, 0);
  sqlite3_finalize(s);
  return n;
}

int main(void) {
  /* the check itself */
  char eb[160];
  cJSON *p = cJSON_Parse("{\"q\":\"kobe\",\"tags_any\":[\"port\"],\"record_types\":[]}");
  assert(alertsapi_predicate_keys_check(p, eb, sizeof eb) == NULL && "known terms pass");
  cJSON_Delete(p);
  p = cJSON_Parse("{\"q\":\"kobe\",\"tag_any\":[\"port\"]}");
  const char *e = alertsapi_predicate_keys_check(p, eb, sizeof eb);
  assert(e && strstr(e, "predicate.tag_any") && "a misspelt term is named");
  cJSON_Delete(p);
  assert(alertsapi_predicate_keys_check(NULL, eb, sizeof eb) == NULL);
  printf("  predicate key check: known pass, unknown named: ok\n");

  const char *dbp = getenv("JO_DB");
  if (!dbp || !*dbp) { fprintf(stderr, "set JO_DB to a scratch path\n"); return 2; }
  db_handle db = {0};
  assert(db_open(&db, NULL, NULL) == 0);
  exec_ok(&db, "INSERT INTO tenants(id,slug,name) VALUES ('tA','ta','A')");
  exec_ok(&db, "INSERT INTO users(id,email) VALUES ('uA','a@x.test')");
  exec_ok(&db, "INSERT INTO memberships(tenant_id,user_id,role) VALUES ('tA','uA','owner')");

  int st = 0;
  char *b = alertsapi(&db, "tA", "uA", "POST", "", "",
    "{\"name\":\"bad\",\"predicate\":{\"q\":\"kobe\",\"sources\":[\"x\"]},"
    "\"channels\":[{\"type\":\"inbox\",\"target\":\"inbox\"}]}", 0, NULL, &st);
  assert(st == 400 && "an unknown term is a 400");
  assert(b && strstr(b, "predicate.sources") && "and the reply names it");
  free(b);
  assert(count(&db, "SELECT COUNT(*) FROM alert_rules") == 0 && "nothing stored");
  printf("  create with an unknown predicate term: 400, nothing stored: ok\n");

  db_close(&db);
  printf("test_alert_predicate_keys: all ok\n");
  return 0;
}
