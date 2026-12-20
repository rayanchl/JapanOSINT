/* tests/unit/test_db_trace.c — core/db.c's one trace callback per connection,
 * and the refusal to open the live database by default.
 *
 * A connection has ONE trace slot (sqlite3_trace_v2 replaces whatever was
 * there). Three diagnostics want it: the open-statement registry that
 * db_readers_summary() reads, JO_DB_SLOW_MS and JO_DB_LOCK_TRACE_MS. They
 * used to be installed one after another and the registry, installed last,
 * silently replaced the other two. db.c now installs one callback that feeds
 * all three. Holds:
 *   1. THE CONTROL: with neither variable set the slow tracer prints nothing
 *      and the lock tracer counts nothing, while the registry still names an
 *      unfinished statement;
 *   2. with BOTH variables set, on one connection, all three work at once:
 *      a slow statement is printed, a write transaction held 300 ms is
 *      counted as such, and a statement stepped and left un-reset is named by
 *      db_readers_summary() from another connection (and is no longer named
 *      once it is reset);
 *   3. connections opened and closed repeatedly with all three on release
 *      their trace state (run under ASan for the leak half);
 *   4. THE DEFAULT PATH: with JO_DB unset, db_open()/db_attach() given no path
 *      refuse (return 1, no handle) instead of opening the live database;
 *      db_default_path() answers $JO_DB when it is set, and the built-in path
 *      only after db_allow_default_path() (which this test never follows with
 *      an open). */
#include "../../core/db.h"
#include "../../core/dblocktrace.h"
#include "../../third_party/sqlite3.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fails;
#define CHECK(c, m) do { if (c) printf("  ok    %s\n", m); else { printf("  FAIL  %s\n", m); fails++; } } while (0)

static const char *SLOW_SQL =
  "WITH RECURSIVE c(x) AS (SELECT 1 UNION ALL SELECT x+1 FROM c WHERE x<3000000) "
  "SELECT count(*) FROM c";

/* Is a statement of `h` (stepped once, not reset) named from `other`? */
static int named_unfinished(db_handle *h, db_handle *other, const char *marker) {
  sqlite3_stmt *st = NULL;
  char sql[128];
  snprintf(sql, sizeof sql, "SELECT x, '%s' FROM t_trace", marker);
  if (sqlite3_prepare_v2(h->h, sql, -1, &st, NULL) != SQLITE_OK) return -1;
  int stepped = sqlite3_step(st) == SQLITE_ROW;
  char buf[2048];
  int n = db_readers_summary(buf, sizeof buf, other->h, 0);
  int named = stepped && n >= 1 && strstr(buf, marker) != NULL;
  sqlite3_reset(st);
  n = db_readers_summary(buf, sizeof buf, other->h, 0);
  int gone = strstr(buf, marker) == NULL;
  sqlite3_finalize(st);
  return named && gone;
}

int main(void) {
  const char *dbp = getenv("JO_DB");
  if (!dbp || !*dbp) { fprintf(stderr, "set JO_DB to a scratch path\n"); return 2; }
  char path[1024];
  snprintf(path, sizeof path, "%s", dbp);
  long long n0, h0, n1, h1;

  /* 1. control */
  unsetenv("JO_DB_SLOW_MS");
  unsetenv("JO_DB_LOCK_TRACE_MS");
  db_handle a, o;
  if (db_open(&a, path, NULL) != 0 || db_attach(&o, path) != 0) { printf("open failed\n"); return 2; }
  sqlite3_exec(a.h, "CREATE TABLE IF NOT EXISTS t_trace(x); DELETE FROM t_trace;"
                    "INSERT INTO t_trace VALUES(1),(2),(3);", NULL, NULL, NULL);
  long s0 = db_slow_trace_lines();
  dblocktrace_totals(&n0, &h0);
  sqlite3_exec(a.h, SLOW_SQL, NULL, NULL, NULL);
  sqlite3_exec(a.h, "BEGIN IMMEDIATE; INSERT INTO t_trace VALUES(4); COMMIT;", NULL, NULL, NULL);
  dblocktrace_totals(&n1, &h1);
  CHECK(db_slow_trace_lines() == s0 && n1 == n0 && h1 == h0,
        "1: neither variable set: nothing printed, nothing counted");
  CHECK(named_unfinished(&a, &o, "ctl-marker") == 1,
        "1: the registry names an unfinished statement (and forgets it once reset)");
  db_close(&a);
  db_close(&o);

  /* 2. all three on one connection */
  setenv("JO_DB_SLOW_MS", "50", 1);
  setenv("JO_DB_LOCK_TRACE_MS", "100000", 1);   /* count, do not print */
  if (db_attach(&a, path) != 0 || db_attach(&o, path) != 0) { printf("attach failed\n"); return 2; }
  s0 = db_slow_trace_lines();
  sqlite3_exec(a.h, SLOW_SQL, NULL, NULL, NULL);
  CHECK(db_slow_trace_lines() > s0, "2: JO_DB_SLOW_MS: the slow statement is printed");
  dblocktrace_totals(&n0, &h0);
  int ok = sqlite3_exec(a.h, "BEGIN IMMEDIATE", NULL, NULL, NULL) == SQLITE_OK &&
           sqlite3_exec(a.h, "INSERT INTO t_trace VALUES(5)", NULL, NULL, NULL) == SQLITE_OK;
  usleep(300 * 1000);
  ok = ok && sqlite3_exec(a.h, "INSERT INTO t_trace VALUES(6)", NULL, NULL, NULL) == SQLITE_OK &&
       sqlite3_exec(a.h, "COMMIT", NULL, NULL, NULL) == SQLITE_OK;
  dblocktrace_totals(&n1, &h1);
  printf("    lock trace: txn +%lld, hold +%lld ms\n", n1 - n0, h1 - h0);
  CHECK(ok && n1 - n0 == 1 && h1 - h0 >= 290,
        "2: JO_DB_LOCK_TRACE_MS: the 300 ms write transaction is counted as such");
  CHECK(named_unfinished(&a, &o, "both-marker") == 1,
        "2: the registry still names an unfinished statement on the same connection");

  /* 3. repeated open/close with all three on */
  int reopen_ok = 1;
  for (int i = 0; i < 50 && reopen_ok; i++) {
    db_handle t;
    if (db_attach(&t, path) != 0) { reopen_ok = 0; break; }
    sqlite3_exec(t.h, "SELECT count(*) FROM t_trace", NULL, NULL, NULL);
    db_close(&t);
    reopen_ok = t.h == NULL;
  }
  CHECK(reopen_ok, "3: 50 connections opened, traced and closed");
  db_close(&a);
  db_close(&o);
  unsetenv("JO_DB_SLOW_MS");
  unsetenv("JO_DB_LOCK_TRACE_MS");

  /* 4. the default path */
  unsetenv("JO_DB");
  db_handle r = { .h = (sqlite3 *)1 };
  CHECK(db_default_path() == NULL, "4: JO_DB unset: no default database");
  CHECK(db_open(&r, NULL, NULL) == 1 && r.h == NULL, "4: db_open(NULL) refuses");
  r.h = (sqlite3 *)1;
  CHECK(db_attach(&r, NULL) == 1 && r.h == NULL, "4: db_attach(NULL) refuses");
  setenv("JO_DB", path, 1);
  const char *p = db_default_path();
  CHECK(p && !strcmp(p, path), "4: JO_DB set: it is the default");
  unsetenv("JO_DB");
  db_allow_default_path();
  p = db_default_path();
  CHECK(p && strstr(p, "/data/japanmap.db") != NULL,
        "4: after db_allow_default_path() the built-in path is named (not opened here)");
  setenv("JO_DB", path, 1);

  printf(fails ? "\n%d FAILURES\n" : "\nall passed\n", fails);
  return fails ? 1 : 0;
}
