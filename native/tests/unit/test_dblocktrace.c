/* test_dblocktrace.c — $JO_DB_LOCK_TRACE_MS times write-lock holds.
 *
 * Holds:
 *   1. THE CONTROL: with the variable unset nothing is installed and a write
 *      transaction is not counted;
 *   2. with it set, a BEGIN IMMEDIATE … COMMIT whose holder sleeps 300 ms
 *      between statements is counted as one transaction of at least 300 ms —
 *      the hold is the span between statements, not the SQL time alone;
 *   3. a transaction that only reads is not a hold. */
#include "../../core/dblocktrace.c"
#include "../../core/db.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int main(void) {
  if (!getenv("JO_DB")) { fprintf(stderr, "set JO_DB to a scratch path\n"); return 2; }
  long long n0, h0, n1, h1;

  /* 1. off */
  unsetenv("JO_DB_LOCK_TRACE_MS");
  db_handle a;
  assert(db_open(&a, NULL, NULL) == 0);
  sqlite3_exec(a.h, "CREATE TABLE IF NOT EXISTS t_dblock(x)", NULL, NULL, NULL);
  dblocktrace_totals(&n0, &h0);
  assert(sqlite3_exec(a.h, "BEGIN IMMEDIATE; INSERT INTO t_dblock VALUES(1); COMMIT;",
                      NULL, NULL, NULL) == SQLITE_OK);
  dblocktrace_totals(&n1, &h1);
  assert(n1 == n0 && h1 == h0);
  printf("  unset: nothing is traced: ok\n");

  /* 2. on: a connection opened after the variable is set is traced */
  setenv("JO_DB_LOCK_TRACE_MS", "100000", 1);   /* count, do not print */
  db_handle b;
  assert(db_attach(&b, NULL) == 0);
  dblocktrace_totals(&n0, &h0);
  assert(sqlite3_exec(b.h, "BEGIN IMMEDIATE", NULL, NULL, NULL) == SQLITE_OK);
  assert(sqlite3_exec(b.h, "INSERT INTO t_dblock VALUES(2)", NULL, NULL, NULL) == SQLITE_OK);
  usleep(300 * 1000);
  assert(sqlite3_exec(b.h, "INSERT INTO t_dblock VALUES(3)", NULL, NULL, NULL) == SQLITE_OK);
  assert(sqlite3_exec(b.h, "COMMIT", NULL, NULL, NULL) == SQLITE_OK);
  dblocktrace_totals(&n1, &h1);
  printf("    txn +%lld, hold +%lld ms\n", n1 - n0, h1 - h0);
  assert(n1 - n0 == 1 && h1 - h0 >= 290);
  printf("  set: one write transaction held >= 300 ms is counted as such: ok\n");

  /* 3. a read-only transaction is not a hold */
  dblocktrace_totals(&n0, &h0);
  assert(sqlite3_exec(b.h, "BEGIN; SELECT count(*) FROM t_dblock; COMMIT;", NULL, NULL, NULL) == SQLITE_OK);
  dblocktrace_totals(&n1, &h1);
  assert(n1 == n0);
  printf("  a read transaction is not counted: ok\n");

  db_close(&b);
  db_close(&a);
  printf("\nall passed\n");
  return 0;
}
